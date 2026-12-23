// デバッグ用諸元のペイロードプログラム（Raspberry Pi Pico）
// 上昇確認 → 1段目の燃焼終了検知 → 分離検知 → 点火（ばねで離れ、上昇中で姿勢が安定しているときだけ） → 頂点検知 → パラシュート開傘
// 姿勢は分離まで機体のプログラムが制御し、分離後は尾翼の静安定に任せる
// 開傘は高度の低下で行う。タイマーは予備で、点火できたかどうかで時刻を変える
#include <Wire.h>
#include <SPI.h>
#include <SD.h>
#include <Servo.h>
#include <math.h>
#include <Adafruit_BME280.h>
#include <LSM6DSV16XSensor.h>
#include <TinyGPSPlus.h>

// ---- ピン（GPSとSDはB1roke2026_GPS.inoと同じ） ----
const uint8_t PIN_GPS_TX     = 0;    // GPSのRXDへ
const uint8_t PIN_GPS_RX     = 1;    // GPSのTXDから
const uint8_t PIN_BME_SDA    = 4;    // BME280: I2C0
const uint8_t PIN_BME_SCL    = 5;
const uint8_t PIN_SEPARATION = 13;   // 結合中=LOW、分離したらHIGH（仮のピン）
const uint8_t PIN_IGNITION   = 15;   // 点火出力。HIGHで点火（仮のピン）
const uint8_t PIN_SD_MISO    = 16;
const uint8_t PIN_SD_SCK     = 18;
const uint8_t PIN_SD_MOSI    = 19;
const uint8_t PIN_SD_CS      = 20;
const uint8_t PIN_PARACHUTE  = 22;   // パラシュートのサーボ（仮のピン）
const uint8_t PIN_IMU_SDA    = 26;   // LSM6DSV16X: I2C1。センサーの+Zを機首へ、+Xをフィン1へ向ける（仮のピン）
const uint8_t PIN_IMU_SCL    = 27;

// ---- サーボの角度 [deg] ----
const int PARACHUTE_CLOSE = 0, PARACHUTE_OPEN = 90;

// ---- 1段目の離床と燃焼終了 ----
const float    LAUNCH_ACCEL = 20.0f;    // 離床とみなす機首向きの加速度 [m/s^2]
const uint32_t LAUNCH_HOLD_MS = 50;     // 加速度が続く時間
const float    BURNOUT_ACCEL = 0.0f;    // 機首向きの加速度がこれを下回ると1段目の燃焼終了とみなす [m/s^2]（機体のプログラムと同じ条件）
const uint32_t BURNOUT_HOLD_MS = 100;   // その状態が続く時間
const uint32_t BURNOUT_LOCK_MS = 1000;  // 離床後、燃焼終了を判定しない時間

// ---- 判定 ----
const uint32_t SAMPLE_MS        = 20;      // センサーの読み取り周期
const uint32_t IMU_MS           = 5;       // 加速度と角速度の読み取り周期
const uint32_t LOG_MS           = 50;      // 記録の周期
const uint32_t FLUSH_MS         = 1000;    // SDへ書き出す周期
const float    ARM_ALTITUDE     = 20.0f;   // この高度を超えるまで分離と点火を受け付けない [m]
const int      ARM_COUNT        = 5;       // 連続回数
const uint32_t BURNOUT_BACKUP_MS = 10000;  // 1段目の燃焼終了を検知できないときの時刻（上昇確認後）
const uint32_t JOINED_BACKUP_MS = 25000;   // 分離を検知できないとき、頂点も検知できなければ開傘する時刻（上昇確認後）
const uint32_t PIN_HOLD_MS      = 50;      // 分離ピンが抜け続ける時間
const uint32_t IGNITION_MS      = 1000;    // 分離から点火まで。分離速度3 m/sで約5 m離れる
const uint32_t IGNITION_END_MS  = 2000;    // 姿勢が安定しなければ点火を見送る時刻（分離後）
const float    MAX_TILT         = 30.0f;   // 点火してよい鉛直からの傾き [deg]
const float    MAX_RATE         = 15.0f;   // 点火してよい首振りの角速度 [deg/s]（ロールは含めない）
const uint32_t STEADY_MS        = 200;     // 姿勢の安定が続く時間
const uint32_t IMU_LOST_MS      = 100;     // 測定値が変わらないとき故障とみなす時間
const uint32_t IGNITION_ON_MS   = 1000;    // 点火の通電時間
const uint32_t APOGEE_LOCK_MS   = 1500;    // 点火後、頂点を判定しない時間
const float    BOOST_ACCEL      = 15.0f;   // 機首向きの加速度がこれを超えたら点火成功とみなす [m/s^2]
const uint32_t BOOST_HOLD_MS    = 100;     // 加速度が続く時間
// 頂点を検知できないときに開傘する時刻（分離ピンが抜けてから）。計算した頂点＋約3秒
const uint32_t BACKUP_BOOST_MS   = 21600;  // 点火した場合
const uint32_t BACKUP_NOBOOST_MS = 16400;  // 点火しなかった場合
const float    FALL_HPA         = 0.4f;    // 最低気圧からの上昇量
const int      FALL_COUNT       = 5;       // 連続回数

enum Phase { WAITING, ARMED, SEPARATED, IGNITED, DESCENT };
const char* const PHASE_NAME[] = {"待機", "上昇", "分離", "点火", "降下"};

Adafruit_BME280 bme;
LSM6DSV16XSensor imu(&Wire1, LSM6DSV16X_I2C_ADD_L);
TinyGPSPlus gps;
Servo parachuteServo;
File logFile;
bool bmeOK = false, imuOK = false, sdOK = false;

Phase phase = WAITING;
uint32_t armedMs = 0, separationMs = 0, ignitionMs = 0, pinMs = 0, flushMs = 0, sampleMs = 0, logMs = 0;
bool pinOut = false, pinFault = false, gpsFixed = false, ignited = false, boosted = false;
float pressure = 0, temperature = 0, groundPressure = 0, minPressure = 0, separationAltitude = 0;
int armCount = 0, fallCount = 0;

// 姿勢。up は機体から見た鉛直上向き
int32_t accelRaw[3] = {0, 0, 0}, gyroRaw[3] = {0, 0, 0};
float accel[3] = {0, 0, 0}, gyro[3] = {0, 0, 0}, bias[3] = {0, 0, 0}, up[3] = {0, 0, 1};   // [m/s^2]、[deg/s]
uint32_t imuMs = 0, imuUs = 0, imuChangeMs = 0, stillMs = 0, steadyMs = 0, boostMs = 0;
bool still = false, aligned = false, steady = false;
uint32_t launchMs = 0, thrustMs = 0;
bool launched = false, burnedOut = false;

float altitude() {
  if (groundPressure <= 0 || pressure <= 0) return 0;
  return 44330.0f * (1.0f - powf(pressure / groundPressure, 0.190295f));
}

void event(const char* text) {
  Serial.printf("[%lu ms] %s 高度=%.1f m\n", (unsigned long)millis(), text, altitude());
}

void readPressure() {
  if (!bmeOK) return;
  float p = bme.readPressure() / 100.0f;
  if (isfinite(p) && p > 300 && p < 1100) { pressure = p; temperature = bme.readTemperature(); }
}

float tilt() { return !aligned ? NAN : 57.29578f * acosf(fmaxf(-1.0f, fminf(1.0f, up[2]))); }

void normalizeUp() {
  float n = sqrtf(up[0] * up[0] + up[1] * up[1] + up[2] * up[2]);
  if (n > 0) for (float& v : up) v /= n;
}

// 1段目の離床と燃焼終了。燃焼中に抜けた分離ピンを、分離とみなさないために使う
void watchBooster(uint32_t now) {
  if (!launched && (!aligned || accel[2] < LAUNCH_ACCEL)) launchMs = now;
  if (!launched && now - launchMs >= LAUNCH_HOLD_MS) { launched = true; event("離床"); }
  if (!launched || accel[2] >= BURNOUT_ACCEL) thrustMs = now;
  if (launched && !burnedOut && now - thrustMs >= BURNOUT_HOLD_MS && now - launchMs >= BURNOUT_LOCK_MS) { burnedOut = true; event("1段目の燃焼終了"); }
}

// 射点で静止している間は加速度の向きに合わせ、その後は角速度だけで追う（推力中の加速度は鉛直を示さない）
void readImu(uint32_t now) {
  int32_t mg[3], mdps[3];
  if (!imuOK || imu.Get_X_Axes(mg) != LSM6DSV16X_OK || imu.Get_G_Axes(mdps) != LSM6DSV16X_OK) return;
  uint32_t us = micros();
  float dt = imuUs ? (us - imuUs) * 1e-6f : 0;
  imuUs = us;
  if (memcmp(mg, accelRaw, sizeof(mg)) || memcmp(mdps, gyroRaw, sizeof(mdps))) imuChangeMs = now;
  memcpy(accelRaw, mg, sizeof(mg));
  memcpy(gyroRaw, mdps, sizeof(mdps));
  float w[3];
  for (int i = 0; i < 3; i++) {
    accel[i] = mg[i] * 0.00980665f;
    float value = mdps[i] * 0.001f;
    w[i] = ((value + gyro[i]) / 2 - bias[i]) * 0.01745329f;
    gyro[i] = value;
  }
  float g = sqrtf(accel[0] * accel[0] + accel[1] * accel[1] + accel[2] * accel[2]);
  float rate = sqrtf(w[0] * w[0] + w[1] * w[1] + w[2] * w[2]);
  bool quiet = phase == WAITING && fabsf(g - 9.80665f) < 0.8f && rate < 0.1f;
  if (quiet && !still) stillMs = now;
  still = quiet;
  if (still && now - stillMs >= 500) {
    for (int i = 0; i < 3; i++) {
      bias[i] += 0.01f * (gyro[i] - bias[i]);
      up[i] = aligned ? up[i] + 0.02f * (accel[i] / g - up[i]) : accel[i] / g;
    }
    aligned = true;
  } else {
    float x = up[0], y = up[1], z = up[2];
    up[0] += (y * w[2] - z * w[1]) * dt;
    up[1] += (z * w[0] - x * w[2]) * dt;
    up[2] += (x * w[1] - y * w[0]) * dt;
  }
  normalizeUp();

  bool good = aligned && now - imuChangeMs < IMU_LOST_MS && tilt() <= MAX_TILT && hypotf(gyro[0] - bias[0], gyro[1] - bias[1]) <= MAX_RATE;
  if (good && !steady) steadyMs = now;
  steady = good;
  watchBooster(now);
}

void waitForAscent(uint32_t now) {
  if (altitude() > ARM_ALTITUDE) armCount++;
  else {
    armCount = 0;
    if (pressure > 0) groundPressure = groundPressure > 0 ? groundPressure + 0.02f * (pressure - groundPressure) : pressure;
  }
  if (armCount >= ARM_COUNT) { phase = ARMED; armedMs = now; minPressure = pressure; event("上昇確認"); }
}

// 気圧が最低値から上がり続けたか
bool falling() {
  if (pressure < minPressure) minPressure = pressure;
  fallCount = pressure > minPressure + FALL_HPA ? fallCount + 1 : 0;
  return fallCount >= FALL_COUNT;
}

void openParachute(const char* text) {
  parachuteServo.write(PARACHUTE_OPEN);
  phase = DESCENT;
  event(text);
}

void waitForSeparation(uint32_t now) {
  // 分離を検知できないまま頂点を過ぎたとき
  if (falling()) { openParachute("パラシュート開傘（頂点検知・分離の検知なし）"); return; }
  if (now - armedMs >= JOINED_BACKUP_MS) { openParachute("パラシュート開傘（タイマー・分離の検知なし）"); return; }
  bool out = digitalRead(PIN_SEPARATION) == HIGH, burned = burnedOut || now - armedMs >= BURNOUT_BACKUP_MS;
  if (out && !pinOut) pinMs = now;
  pinOut = out;
  if (!out || now - pinMs < PIN_HOLD_MS) return;
  if (!burned) {   // 燃焼中に抜けたピンは、分離したかどうかを示さない。このときは点火しない
    if (!pinFault) event("分離ピンの異常（点火しない）");
    pinFault = true;
    return;
  }
  phase = SEPARATED;
  separationMs = pinFault ? now : pinMs;
  separationAltitude = altitude();
  event(pinFault ? "1段目の燃焼終了（分離は不明）" : "分離検知");
}

void waitForApogee(uint32_t now) {
  if (!ignited || accel[2] < BOOST_ACCEL) boostMs = now;
  if (!boosted && now - boostMs >= BOOST_HOLD_MS) { boosted = true; event("点火確認"); }
  if (ignited && now - ignitionMs < APOGEE_LOCK_MS) { minPressure = pressure; return; }
  bool fell = falling(), backup = now - separationMs >= (boosted ? BACKUP_BOOST_MS : BACKUP_NOBOOST_MS);
  if (fell || backup) openParachute(fell ? "パラシュート開傘（頂点検知）" : boosted ? "パラシュート開傘（タイマー・点火あり）" : "パラシュート開傘（タイマー・点火なし）");
}

void record(uint32_t now) {
  if (!sdOK) return;
  char line[400];
  snprintf(line, sizeof(line), "%lu,%s,%.2f,%.2f,%.1f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.1f,%d,%.6f,%.6f,%.1f,%.2f,%lu\n", (unsigned long)now, phase == IGNITED && !ignited ? "点火見送り" : PHASE_NAME[phase], pressure, temperature, altitude(),
           accel[0], accel[1], accel[2], gyro[0], gyro[1], gyro[2], tilt(),
           gpsFixed, gps.location.lat(), gps.location.lng(), gps.altitude.meters(), gps.speed.mps(), (unsigned long)gps.satellites.value());
  logFile.print(line);
  if (now - flushMs >= FLUSH_MS) { flushMs = now; logFile.flush(); }
}

void setup() {
  digitalWrite(PIN_IGNITION, LOW);
  pinMode(PIN_IGNITION, OUTPUT);
  Serial.begin(115200);
  pinMode(LED_BUILTIN, OUTPUT);
  pinMode(PIN_SEPARATION, INPUT_PULLUP);

  parachuteServo.attach(PIN_PARACHUTE, 500, 2400);
  parachuteServo.write(PARACHUTE_CLOSE);

  Serial1.setTX(PIN_GPS_TX);
  Serial1.setRX(PIN_GPS_RX);
  Serial1.setFIFOSize(1024);
  Serial1.begin(9600);

  Wire.setSDA(PIN_BME_SDA);
  Wire.setSCL(PIN_BME_SCL);
  Wire.begin();
  bmeOK = bme.begin(0x76, &Wire);

  Wire1.setSDA(PIN_IMU_SDA);
  Wire1.setSCL(PIN_IMU_SCL);
  Wire1.begin();
  imuOK = imu.begin() == LSM6DSV16X_OK && imu.Set_X_FS(16) == LSM6DSV16X_OK && imu.Set_G_FS(2000) == LSM6DSV16X_OK &&
          imu.Set_X_ODR(480) == LSM6DSV16X_OK && imu.Set_G_ODR(480) == LSM6DSV16X_OK && imu.Enable_X() == LSM6DSV16X_OK && imu.Enable_G() == LSM6DSV16X_OK;

  SPI.setRX(PIN_SD_MISO);
  SPI.setTX(PIN_SD_MOSI);
  SPI.setSCK(PIN_SD_SCK);
  SPI.setCS(PIN_SD_CS);
  sdOK = SD.begin(PIN_SD_CS);
  if (sdOK) {
    char name[20];
    for (int i = 1; i < 1000; i++) {
      snprintf(name, sizeof(name), "pay%03d.csv", i);
      if (!SD.exists(name)) break;
    }
    logFile = SD.open(name, FILE_WRITE);
    sdOK = logFile;
    if (sdOK) {
      logFile.print("\xEF\xBB\xBF");   // Excelで文字化けしないための目印（BOM）
      logFile.print("時刻[ms],状態,気圧[hPa],温度[℃],高度[m],加速度X[m/s2],加速度Y[m/s2],加速度Z[m/s2],角速度X[deg/s],角速度Y[deg/s],角速度Z[deg/s],傾き[deg],測位,緯度,経度,GPS高度[m],GPS速度[m/s],衛星数\n");
    }
  }
  Serial.printf("BME280=%d LSM6DSV16X=%d SD=%d\n", bmeOK, imuOK, sdOK);
  digitalWrite(LED_BUILTIN, bmeOK && imuOK && sdOK);
}

void loop() {
  uint32_t now = millis();
  while (Serial1.available()) gps.encode(Serial1.read());
  bool fixed = gps.location.isValid() && gps.location.age() < 1500;
  if (fixed != gpsFixed) { gpsFixed = fixed; event(fixed ? "GPS 測位" : "GPS 測位なし"); }

  if (now - imuMs >= IMU_MS) {
    imuMs = now;
    readImu(now);
  }
  if (now - sampleMs >= SAMPLE_MS) {
    sampleMs = now;
    readPressure();
    if (phase == WAITING) waitForAscent(now);
    else if (phase == ARMED) waitForSeparation(now);
    else if (phase == IGNITED) waitForApogee(now);
  }
  if (phase == SEPARATED && now - separationMs >= IGNITION_MS) {
    bool rising = altitude() > separationAltitude;   // 降下中は下向きに点火しない
    ignited = !pinFault && rising && steady && now - steadyMs >= STEADY_MS;
    if (ignited || pinFault || !rising || now - separationMs >= IGNITION_END_MS) {
      if (ignited) digitalWrite(PIN_IGNITION, HIGH);
      phase = IGNITED;
      ignitionMs = boostMs = now;
      minPressure = pressure;
      event(ignited ? "点火" : pinFault ? "点火見送り（分離ピンの異常）" : rising ? "点火見送り（姿勢）" : "点火見送り（降下中）");
      Serial.printf("傾き=%.1f deg 首振り=%.1f deg/s\n", tilt(), hypotf(gyro[0] - bias[0], gyro[1] - bias[1]));
    }
  }
  if (ignitionMs && now - ignitionMs >= IGNITION_ON_MS) digitalWrite(PIN_IGNITION, LOW);
  if (now - logMs >= (phase == WAITING ? 1000 : LOG_MS)) {
    logMs = now;
    record(now);
  }
}
