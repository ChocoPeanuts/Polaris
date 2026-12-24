// デバッグ用諸元の機体プログラム（Raspberry Pi Pico 2）
// 離床検知 → 燃焼中はTVCで姿勢を制御 → 燃焼終了検知（TVCを中立へ戻す） → ペイロード分離 → 頂点検知 → パラシュート開傘
// TVCはロールを制御できない。燃焼中のロールと、燃焼終了後の姿勢は、ペイロードのプログラムが制御フィンで制御する
#include <Wire.h>
#include <SPI.h>
#include <SD.h>
#include <Servo.h>
#include <math.h>
#include <Adafruit_BME280.h>
#include <LSM6DSV16XSensor.h>

// ---- ピン（分離サーボ以外はB1rocket2026.inoと同じ） ----
const uint8_t PIN_TWELITE_TX = 0;
const uint8_t PIN_TWELITE_RX = 1;
const uint8_t PIN_BME_SDA    = 4;    // BME280: I2C0
const uint8_t PIN_BME_SCL    = 5;
const uint8_t PIN_TVC[2]     = {6, 7};   // TVCのサーボ X、Y（仮のピン）
const uint8_t PIN_FLIGHT     = 13;   // 挿入=LOW、抜けたらHIGH
const uint8_t PIN_SD_MISO    = 16;
const uint8_t PIN_SD_CS      = 17;
const uint8_t PIN_SD_SCK     = 18;
const uint8_t PIN_SD_MOSI    = 19;
const uint8_t PIN_SEPARATION = 21;   // 分離サーボ（仮のピン）
const uint8_t PIN_PARACHUTE  = 22;   // パラシュートのサーボ
const uint8_t PIN_IMU_SDA    = 26;   // LSM6DSV16X: I2C1。センサーの+Zを機首へ、+Xをフィン1へ向ける
const uint8_t PIN_IMU_SCL    = 27;

// ---- サーボの角度 [deg] ----
const int SEPARATION_CLOSE = 0,   SEPARATION_OPEN = 90;
const int PARACHUTE_CLOSE  = 180, PARACHUTE_OPEN  = 0;

// ---- 姿勢制御（燃焼中だけ） ----
// TVC角が正のとき、推力はXでは機体の+X、Yでは+Yの向きへ傾く。発射台上の姿勢を基準とするPD制御
const float SERVO_NEUTRAL = 90.0f;    // TVC角0度のサーボ角 [deg]（Polarisの「中立サーボ角」と同じ値）
const float TVC_PER_SERVO = 0.1f;     // サーボ1度あたりのTVC角（Polarisの「サーボ1°あたりのTVC角」と同じ値）
const float MAX_TVC       = 5.0f;     // 使うTVC角の上限 [deg]
const float KP_TVC = 1.0f, KD_TVC = 0.3f;   // TVC角[deg] / 傾き[deg]、TVC角[deg] / 角速度[deg/s]
const uint32_t IMU_LOST_MS = 100;     // 角速度を読めないとき、TVCを中立へ戻すまでの時間

// ---- 判定 ----
const uint32_t IMU_MS            = 5;       // 加速度と角速度の読み取り周期
const uint32_t SAMPLE_MS         = 20;      // 気圧の読み取り周期
const uint32_t LOG_MS            = 50;      // 記録の周期
const uint32_t PIN_HOLD_MS       = 200;     // フライトピンが抜け続ける時間
const float    LIFTOFF_ACCEL     = 20.0f;   // 離床とみなす加速度 [m/s^2]
const uint32_t ACCEL_HOLD_MS     = 100;     // 加速度が続く時間
const float    BURNOUT_ACCEL     = 0.0f;    // 機首向きの加速度がこれを下回ると燃焼終了とみなす [m/s^2]（推力 < 抗力）
const uint32_t BURNOUT_LOCK_MS   = 1000;    // 離床後、燃焼終了を判定しない時間
const uint32_t BURNOUT_BACKUP_MS = 10000;   // 燃焼終了を検知できないときの時刻（離床後）
const uint32_t SEPARATION_MS     = 2200;    // 燃焼終了（推力 < 抗力）から分離まで。残りの推力がなくなるのを待つ
const uint32_t PARACHUTE_LOCK_MS = 500;     // 分離後、頂点を判定しない時間
const uint32_t APOGEE_BACKUP_MS  = 26200;   // 頂点を検知できないときに開傘する時刻（離床後）。計算した頂点＋約3秒
const float    FALL_HPA          = 0.4f;    // 最低気圧からの上昇量
const int      FALL_COUNT        = 5;       // 連続回数

enum Phase { WAITING, ASCENT, COAST, SEPARATED, DESCENT };
const char* const PHASE_NAME[] = {"待機", "燃焼", "慣性飛行", "分離", "降下"};

Adafruit_BME280 bme;
LSM6DSV16XSensor imu(&Wire1, LSM6DSV16X_I2C_ADD_L);
Servo separationServo, parachuteServo, tvcServo[2];
File logFile;
bool bmeOK = false, imuOK = false, sdOK = false;

Phase phase = WAITING;
uint32_t liftoffMs = 0, burnoutMs = 0, separationMs = 0, lowMs = 0, pinMs = 0, accelMs = 0, sampleMs = 0, logMs = 0, imuMs = 0;
bool pinOut = false, accelOver = false, accelLow = false, accelerated = false;
float pressure = 0, temperature = 0, groundPressure = 0, minPressure = 0, accel = 0, axial = 0;
int fallCount = 0;

// 姿勢。turn は発射台上の姿勢から今の姿勢への回転（クォータニオン）、error はその角度
float gyro[3] = {0, 0, 0}, bias[3] = {0, 0, 0}, turn[4] = {1, 0, 0, 0}, error[3] = {0, 0, 0}, tvc[2] = {0, 0};   // [deg/s]、[deg]
uint32_t imuUs = 0, imuGoodMs = 0, stillMs = 0;
bool still = false, biased = false;

float altitude() {
  if (groundPressure <= 0 || pressure <= 0) return 0;
  return 44330.0f * (1.0f - powf(pressure / groundPressure, 0.190295f));
}

void event(const char* text) {
  Serial.printf("[%lu ms] %s 高度=%.1f m\n", (unsigned long)millis(), text, altitude());
}

void readPressure() {
  if (bmeOK) {
    float p = bme.readPressure() / 100.0f;
    if (isfinite(p) && p > 300 && p < 1100) { pressure = p; temperature = bme.readTemperature(); }
  }
}

void moveTvc(float x, float y) {
  const float wanted[2] = {x, y};
  for (int i = 0; i < 2; i++) {
    tvc[i] = constrain(wanted[i], -MAX_TVC, MAX_TVC);
    tvcServo[i].writeMicroseconds(500 + lroundf((SERVO_NEUTRAL + tvc[i] / TVC_PER_SERVO) * 2000.0f / 180.0f));
  }
}

// 発射台で静止している間は角速度の零点を測り、その後は角速度を積分して姿勢を追う
void trackAttitude(uint32_t now, const int32_t mdps[3]) {
  uint32_t us = micros();
  float dt = imuUs ? (us - imuUs) * 1e-6f : 0, w[3], rate = 0;
  imuUs = us;
  for (int i = 0; i < 3; i++) {
    float value = mdps[i] * 0.001f;
    w[i] = ((value + gyro[i]) / 2 - bias[i]) * 0.01745329f;
    gyro[i] = value;
    rate += w[i] * w[i];
  }
  bool quiet = phase == WAITING && fabsf(accel - 9.80665f) < 0.8f && rate < 0.01f;
  if (quiet && !still) stillMs = now;
  still = quiet;
  if (still) {
    if (now - stillMs >= 500) {
      for (int i = 0; i < 3; i++) bias[i] = biased ? bias[i] + 0.01f * (gyro[i] - bias[i]) : gyro[i];
      biased = true;
    }
    turn[0] = 1; turn[1] = turn[2] = turn[3] = 0;
  } else {
    float x = w[0] * dt / 2, y = w[1] * dt / 2, z = w[2] * dt / 2, q[4];
    q[0] = turn[0] - turn[1] * x - turn[2] * y - turn[3] * z;
    q[1] = turn[1] + turn[0] * x + turn[2] * z - turn[3] * y;
    q[2] = turn[2] + turn[0] * y + turn[3] * x - turn[1] * z;
    q[3] = turn[3] + turn[0] * z + turn[1] * y - turn[2] * x;
    float n = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    for (int i = 0; i < 4; i++) turn[i] = q[i] / n;
  }
  float side = turn[0] < 0 ? -114.59156f : 114.59156f;
  for (int i = 0; i < 3; i++) error[i] = side * turn[i + 1];
}

void control(uint32_t now) {
  if (phase == ASCENT && biased && now - imuGoodMs < IMU_LOST_MS)
    moveTvc(KP_TVC * error[1] + KD_TVC * (gyro[1] - bias[1]), -(KP_TVC * error[0] + KD_TVC * (gyro[0] - bias[0])));
  else moveTvc(0, 0);
}

void readImu(uint32_t now) {
  int32_t mg[3], mdps[3];
  if (!imuOK || imu.Get_X_Axes(mg) != LSM6DSV16X_OK || imu.Get_G_Axes(mdps) != LSM6DSV16X_OK) return;
  imuGoodMs = now;
  accel = 0.00980665f * sqrtf((float)mg[0] * mg[0] + (float)mg[1] * mg[1] + (float)mg[2] * mg[2]);
  axial = 0.00980665f * mg[2];
  trackAttitude(now, mdps);
}

void waitForLiftoff(uint32_t now) {
  if (pressure > 0) groundPressure = groundPressure > 0 ? groundPressure + 0.02f * (pressure - groundPressure) : pressure;
  bool out = digitalRead(PIN_FLIGHT) == HIGH;
  if (out && !pinOut) pinMs = now;
  pinOut = out;
  bool over = accel > LIFTOFF_ACCEL;
  if (over && !accelOver) accelMs = now;
  accelOver = over;
  if (over && now - accelMs >= ACCEL_HOLD_MS) accelerated = true;
  if (!out) accelerated = false;
  if (out && now - pinMs >= PIN_HOLD_MS && (accelerated || !imuOK)) {
    phase = ASCENT;
    liftoffMs = pinMs;
    minPressure = pressure;
    event("離床");
  }
}

void waitForBurnout(uint32_t now) {
  bool low = axial < BURNOUT_ACCEL;
  if (low && !accelLow) lowMs = now;
  accelLow = low;
  bool burnout = imuOK && low && now - lowMs >= ACCEL_HOLD_MS && now - liftoffMs >= BURNOUT_LOCK_MS;
  bool backup = now - liftoffMs >= BURNOUT_BACKUP_MS;
  if (!burnout && !backup) return;
  phase = COAST;
  burnoutMs = now;
  event(burnout ? "燃焼終了（加速度）" : "燃焼終了（タイマー）");
}

void waitForApogee(uint32_t now) {
  if (now - separationMs < PARACHUTE_LOCK_MS) return;
  fallCount = pressure > minPressure + FALL_HPA ? fallCount + 1 : 0;
  bool backup = now - liftoffMs >= APOGEE_BACKUP_MS;
  if (fallCount < FALL_COUNT && !backup) return;
  parachuteServo.write(PARACHUTE_OPEN);
  phase = DESCENT;
  event(backup ? "パラシュート開傘（タイマー）" : "パラシュート開傘（頂点検知）");
}

void record(uint32_t now) {
  char line[240];
  snprintf(line, sizeof(line), "%lu,%s,%.2f,%.2f,%.1f,%.2f,%d,%.2f,%.2f,%.2f,%.2f,%.2f\n", (unsigned long)now, PHASE_NAME[phase], pressure, temperature, altitude(), accel, digitalRead(PIN_FLIGHT), error[0], error[1], error[2], tvc[0], tvc[1]);
  if (sdOK) { logFile.print(line); logFile.flush(); }
  Serial1.print(line);
}

void setup() {
  Serial.begin(115200);
  Serial1.setTX(PIN_TWELITE_TX);
  Serial1.setRX(PIN_TWELITE_RX);
  Serial1.begin(115200);
  pinMode(LED_BUILTIN, OUTPUT);
  pinMode(PIN_FLIGHT, INPUT_PULLUP);

  separationServo.attach(PIN_SEPARATION, 500, 2400);
  separationServo.write(SEPARATION_CLOSE);
  parachuteServo.attach(PIN_PARACHUTE, 500, 2400);
  parachuteServo.write(PARACHUTE_CLOSE);

  for (int i = 0; i < 2; i++) tvcServo[i].attach(PIN_TVC[i], 500, 2500);
  moveTvc(0, 0);

  Wire.setSDA(PIN_BME_SDA);
  Wire.setSCL(PIN_BME_SCL);
  Wire.begin();
  bmeOK = bme.begin(0x76, &Wire);

  Wire1.setSDA(PIN_IMU_SDA);
  Wire1.setSCL(PIN_IMU_SCL);
  Wire1.begin();
  imuOK = imu.begin() == LSM6DSV16X_OK && imu.Set_X_FS(16) == LSM6DSV16X_OK &&
          imu.Set_G_FS(2000) == LSM6DSV16X_OK &&
          imu.Set_X_ODR(480) == LSM6DSV16X_OK && imu.Set_G_ODR(480) == LSM6DSV16X_OK && imu.Enable_X() == LSM6DSV16X_OK && imu.Enable_G() == LSM6DSV16X_OK;

  SPI.setRX(PIN_SD_MISO);
  SPI.setTX(PIN_SD_MOSI);
  SPI.setSCK(PIN_SD_SCK);
  SPI.setCS(PIN_SD_CS);
  sdOK = SD.begin(PIN_SD_CS);
  if (sdOK) {
    char name[20];
    for (int i = 1; i < 1000; i++) {
      snprintf(name, sizeof(name), "veh%03d.csv", i);
      if (!SD.exists(name)) break;
    }
    logFile = SD.open(name, FILE_WRITE);
    sdOK = logFile;
    if (sdOK) {
      logFile.print("\xEF\xBB\xBF");   // Excelで文字化けしないための目印（BOM）
      logFile.print("時刻[ms],状態,気圧[hPa],温度[℃],高度[m],加速度[m/s2],フライトピン,傾きX[deg],傾きY[deg],ロール[deg],TVC角X[deg],TVC角Y[deg]\n");
    }
  }
  Serial.printf("BME280=%d LSM6DSV16X=%d SD=%d\n", bmeOK, imuOK, sdOK);
  digitalWrite(LED_BUILTIN, bmeOK && imuOK && sdOK);
}

void loop() {
  uint32_t now = millis();
  if (now - imuMs >= IMU_MS) {
    imuMs = now;
    readImu(now);
    control(now);
  }
  if (now - sampleMs >= SAMPLE_MS) {
    sampleMs = now;
    readPressure();
    if (phase == WAITING) waitForLiftoff(now);
    else {
      if (pressure > 0 && (pressure < minPressure || minPressure <= 0)) minPressure = pressure;
      if (phase == ASCENT) waitForBurnout(now);
      else if (phase == SEPARATED) waitForApogee(now);
    }
  }
  if (phase == COAST && now - burnoutMs >= SEPARATION_MS) {
    separationServo.write(SEPARATION_OPEN);
    phase = SEPARATED;
    separationMs = now;
    event("ペイロード分離");
  }
  if (now - logMs >= (phase == WAITING ? 1000 : LOG_MS)) {
    logMs = now;
    record(now);
  }
}
