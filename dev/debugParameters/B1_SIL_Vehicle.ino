// デバッグ用諸元の機体プログラム（Raspberry Pi Pico 2）
// 離床検知 → 燃焼中: 傾きをTVC、ロールを制御フィンで制御 → 燃焼終了検知 → 傾きとロールを制御フィンで制御 → 姿勢が整ったらペイロードを分離 → 頂点検知 → パラシュート開傘
// 基板、センサー、制御フィンと分離のサーボは、段間部のすぐ下の電装部にある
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
const uint8_t PIN_FIN[4]     = {8, 9, 10, 11};   // 制御フィン1〜4のサーボ（仮のピン）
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

// ---- 姿勢制御（離床から分離まで） ----
// TVC角が正のとき、推力はXでは機体の+X、Yでは+Yの向きへ傾く。発射台上の姿勢を基準とするPD制御
const float SERVO_NEUTRAL = 90.0f;    // TVC角0度のサーボ角 [deg]（Polarisの「中立サーボ角」と同じ値）
const float TVC_PER_SERVO = 0.1f;     // サーボ1度あたりのTVC角（Polarisの「サーボ1°あたりのTVC角」と同じ値）
const float MAX_TVC       = 5.0f;     // 使うTVC角の上限 [deg]
const float KP_TVC = 1.0f, KD_TVC = 0.3f;   // TVC角[deg] / 傾き[deg]、TVC角[deg] / 角速度[deg/s]
// フィン1=+X、2=+Y、3=-X、4=-Y側。舵角が正のとき、1は+Y、2は-X、3は-Y、4は+Xの向きへ押す
const float FIN_PER_SERVO   = 0.5f;     // サーボ1度あたりの舵角（Polarisの「サーボ1°あたりの舵角」と同じ値）
const float MAX_FIN         = 12.0f;    // 使う舵角の上限 [deg]
const float MAX_ROLL_FIN    = 4.0f;     // ロールに使う舵角の上限 [deg]
const float REFERENCE_SPEED = 125.0f;   // ゲインを決めた速度 [m/s]。舵の効きは速度の2乗に比例するので割り戻す
const float MIN_SPEED       = 35.0f;    // これより遅いときは、この速度のゲインを使う [m/s]
const float KP_TILT = 1.50f, KD_TILT = 0.27f;   // 舵角[deg] / 傾き[deg]、舵角[deg] / 角速度[deg/s]
const float KP_ROLL = 0.15f, KD_ROLL = 0.027f;
const uint32_t IMU_LOST_MS = 100;     // 加速度と角速度を読めないとき、故障とみなす時間（TVCとフィンは中立へ戻す）

// ---- 判定 ----
const uint32_t IMU_MS            = 5;       // 加速度と角速度の読み取り周期
const uint32_t SAMPLE_MS         = 20;      // 気圧の読み取り周期
const uint32_t LOG_MS            = 50;      // 記録の周期
const uint32_t CONTROL_LOG_MS    = 20;      // 制御履歴の周期。サーボの更新周期と同じ
const uint32_t CONTROL_END_MS    = 500;     // 分離後、制御履歴を続ける時間（中立へ戻る様子まで残す）
const uint32_t FLUSH_MS          = 1000;    // SDへ書き出す周期。書き出しは制御を止めるので、毎回は行わない
const uint32_t PIN_HOLD_MS       = 200;     // フライトピンが抜け続ける時間
const float    LIFTOFF_ACCEL     = 20.0f;   // 離床とみなす加速度 [m/s^2]
const uint32_t ACCEL_HOLD_MS     = 100;     // 加速度が続く時間
const float    BURNOUT_ACCEL     = 0.0f;    // 機首向きの加速度がこれを下回ると燃焼終了とみなす [m/s^2]（推力 < 抗力）
const uint32_t BURNOUT_LOCK_MS   = 1000;    // 離床後、燃焼終了を判定しない時間
const uint32_t BURNOUT_BACKUP_MS = 10000;   // 燃焼終了を検知できないときの時刻（離床後）
const uint32_t SEPARATION_MS     = 2200;    // 燃焼終了（推力 < 抗力）から分離まで。残りの推力がなくなるのを待つ
const uint32_t SEPARATION_END_MS = 3200;    // 姿勢が整わなくても分離する時刻（燃焼終了後）
const float    SEPARATION_TILT   = 3.0f;    // 分離してよい、発射台上の姿勢からの傾き [deg]
const float    SEPARATION_RATE   = 5.0f;    // 分離してよい首振りの角速度 [deg/s]
const uint32_t STEADY_MS         = 200;     // その状態が続く時間
const uint32_t PARACHUTE_LOCK_MS = 500;     // 分離後、頂点を判定しない時間
const uint32_t APOGEE_BACKUP_MS  = 25300;   // 頂点を検知できないときに開傘する時刻（離床後）。計算した頂点＋約3秒
const float    FALL_HPA          = 0.4f;    // 最低気圧からの上昇量
const int      FALL_COUNT        = 5;       // 連続回数

enum Phase { WAITING, ASCENT, COAST, SEPARATED, DESCENT };
const char* const PHASE_NAME[] = {"待機", "燃焼", "慣性飛行", "分離", "降下"};

Adafruit_BME280 bme;
LSM6DSV16XSensor imu(&Wire1, LSM6DSV16X_I2C_ADD_L);
Servo separationServo, parachuteServo, tvcServo[2], finServo[4];
File logFile, controlFile;   // 全体の記録、制御履歴
bool bmeOK = false, imuOK = false, sdOK = false;

Phase phase = WAITING;
uint32_t liftoffMs = 0, burnoutMs = 0, separationMs = 0, lowMs = 0, pinMs = 0, accelMs = 0, sampleMs = 0, logMs = 0, imuMs = 0;
bool pinOut = false, accelOver = false, accelLow = false, accelerated = false;
float pressure = 0, temperature = 0, groundPressure = 0, minPressure = 0, accel = 0, axial = 0;
int fallCount = 0;

// 姿勢。turn は発射台上の姿勢から今の姿勢への回転（クォータニオン）、error はその角度
float gyro[3] = {0, 0, 0}, bias[3] = {0, 0, 0}, turn[4] = {1, 0, 0, 0}, error[3] = {0, 0, 0}, tvc[2] = {0, 0};   // [deg/s]、[deg]
uint32_t imuUs = 0, imuGoodMs = 0, stillMs = 0, unsteadyMs = 0, flushMs = 0, controlLogMs = 0, controlFlushMs = 0;
bool still = false, biased = false;
float up[3] = {0, 0, 1}, speed = 0, fin[4] = {0, 0, 0, 0};   // 発射台上の鉛直上向き（機体軸）、機首向きの推定速度 [m/s]、舵角 [deg]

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

void moveFins(const float wanted[4]) {
  for (int i = 0; i < 4; i++) {
    fin[i] = constrain(wanted[i], -MAX_FIN, MAX_FIN);
    finServo[i].writeMicroseconds(500 + lroundf((SERVO_NEUTRAL + fin[i] / FIN_PER_SERVO) * 2000.0f / 180.0f));
  }
}

bool imuHealthy(uint32_t now) { return imuOK && now - imuGoodMs < IMU_LOST_MS; }

// 発射台で静止している間は角速度の零点を測り、その後は角速度を積分して姿勢を追う
void trackAttitude(uint32_t now, const int32_t mg[3], const int32_t mdps[3]) {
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
      for (int i = 0; i < 3; i++) {
        float a = mg[i] * 0.00980665f / accel;
        bias[i] = biased ? bias[i] + 0.01f * (gyro[i] - bias[i]) : gyro[i];
        up[i] = biased ? up[i] + 0.02f * (a - up[i]) : a;
      }
      biased = true;
    }
    turn[0] = 1; turn[1] = turn[2] = turn[3] = 0;
    speed = 0;
  } else {
    float x = w[0] * dt / 2, y = w[1] * dt / 2, z = w[2] * dt / 2, q[4];
    q[0] = turn[0] - turn[1] * x - turn[2] * y - turn[3] * z;
    q[1] = turn[1] + turn[0] * x + turn[2] * z - turn[3] * y;
    q[2] = turn[2] + turn[0] * y + turn[3] * x - turn[1] * z;
    q[3] = turn[3] + turn[0] * z + turn[1] * y - turn[2] * x;
    float n = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    for (int i = 0; i < 4; i++) turn[i] = q[i] / n;
    // 機首の軸と鉛直の内積（発射台上の鉛直を今の機体軸へ移したときのZ成分）
    float rise = 2 * (turn[1] * turn[3] + turn[0] * turn[2]) * up[0] + 2 * (turn[2] * turn[3] - turn[0] * turn[1]) * up[1] + (1 - 2 * (turn[1] * turn[1] + turn[2] * turn[2])) * up[2];
    speed = fmaxf(0, speed + (axial - 9.80665f * rise) * dt);
  }
  float side = turn[0] < 0 ? -114.59156f : 114.59156f;
  for (int i = 0; i < 3; i++) error[i] = side * turn[i + 1];
}

void control(uint32_t now) {
  bool ready = biased && imuHealthy(now);
  float rate[3];
  for (int i = 0; i < 3; i++) rate[i] = gyro[i] - bias[i];

  if (ready && phase == ASCENT) moveTvc(KP_TVC * error[1] + KD_TVC * rate[1], -(KP_TVC * error[0] + KD_TVC * rate[0]));
  else moveTvc(0, 0);

  float wanted[4] = {0, 0, 0, 0};
  if (ready && (phase == ASCENT || phase == COAST)) {   // 分離後は中立へ戻し、尾翼の静安定に任せる
    float scale = REFERENCE_SPEED / fmaxf(speed, MIN_SPEED);
    scale *= scale;
    // ロールは回転を止めることを優先し、戻す角度は±30度までとする
    float roll = -scale * (KP_ROLL * constrain(2 * RAD_TO_DEG * atan2f(turn[3], turn[0]), -30.0f, 30.0f) + KD_ROLL * rate[2]);
    roll = constrain(roll, -MAX_ROLL_FIN, MAX_ROLL_FIN);
    bool steer = phase == COAST;   // 燃焼中の傾きはTVCに任せる
    float pitch = steer ? scale * (KP_TILT * error[0] + KD_TILT * rate[0]) : 0;   // X軸まわり
    float yaw   = steer ? scale * (KP_TILT * error[1] + KD_TILT * rate[1]) : 0;   // Y軸まわり
    wanted[0] = roll + pitch;
    wanted[1] = roll + yaw;
    wanted[2] = roll - pitch;
    wanted[3] = roll - yaw;
  }
  moveFins(wanted);
  if (!ready || hypotf(error[0], error[1]) > SEPARATION_TILT || hypotf(rate[0], rate[1]) > SEPARATION_RATE) unsteadyMs = now;
}

void readImu(uint32_t now) {
  int32_t mg[3], mdps[3];
  if (!imuOK || imu.Get_X_Axes(mg) != LSM6DSV16X_OK || imu.Get_G_Axes(mdps) != LSM6DSV16X_OK) return;
  imuGoodMs = now;
  accel = 0.00980665f * sqrtf((float)mg[0] * mg[0] + (float)mg[1] * mg[1] + (float)mg[2] * mg[2]);
  axial = 0.00980665f * mg[2];
  trackAttitude(now, mg, mdps);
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
  if (out && now - pinMs >= PIN_HOLD_MS && (accelerated || !imuHealthy(now))) {
    phase = ASCENT;
    liftoffMs = pinMs;
    minPressure = pressure;
    event("離床");
  }
}

void waitForBurnout(uint32_t now) {
  bool low = imuHealthy(now) && axial < BURNOUT_ACCEL;
  if (low && !accelLow) lowMs = now;
  accelLow = low;
  bool burnout = low && now - lowMs >= ACCEL_HOLD_MS && now - liftoffMs >= BURNOUT_LOCK_MS;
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
  char line[300];
  snprintf(line, sizeof(line), "%lu,%s,%.2f,%.2f,%.1f,%.2f,%d,%.2f,%.2f,%.2f,%.2f,%.2f,%.1f,%.2f,%.2f,%.2f,%.2f\n", (unsigned long)now, PHASE_NAME[phase], pressure, temperature, altitude(), accel, digitalRead(PIN_FLIGHT), error[0], error[1], error[2], tvc[0], tvc[1], speed, fin[0], fin[1], fin[2], fin[3]);
  if (sdOK) {
    logFile.print(line);
    if (now - flushMs >= FLUSH_MS) { flushMs = now; logFile.flush(); }
  }
  Serial1.print(line);
}

// 離床から分離までの制御履歴。TVC角と舵角は、サーボへ送った指令値
void recordControl(uint32_t now) {
  if (!controlFile || phase == WAITING) return;
  char line[240];
  snprintf(line, sizeof(line), "%.3f,%lu,%s,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.1f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f\n", (now - liftoffMs) * 0.001f, (unsigned long)now, PHASE_NAME[phase], error[0], error[1], error[2],
           gyro[0] - bias[0], gyro[1] - bias[1], gyro[2] - bias[2], speed, tvc[0], tvc[1], fin[0], fin[1], fin[2], fin[3]);
  controlFile.print(line);
  if (phase >= SEPARATED && now - separationMs >= CONTROL_END_MS) controlFile.close();
  else if (now - controlFlushMs >= FLUSH_MS) { controlFlushMs = now; controlFile.flush(); }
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
  for (int i = 0; i < 4; i++) finServo[i].attach(PIN_FIN[i], 500, 2500);
  const float neutral[4] = {0, 0, 0, 0};
  moveFins(neutral);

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
    char name[20], controlName[20];
    for (int i = 1; i < 1000; i++) {   // 2つのファイルは同じ番号にする
      snprintf(name, sizeof(name), "veh%03d.csv", i);
      snprintf(controlName, sizeof(controlName), "ctl%03d.csv", i);
      if (!SD.exists(name) && !SD.exists(controlName)) break;
    }
    logFile = SD.open(name, FILE_WRITE);
    sdOK = logFile;
    if (sdOK) {
      logFile.print("\xEF\xBB\xBF");   // Excelで文字化けしないための目印（BOM）
      logFile.print("時刻[ms],状態,気圧[hPa],温度[℃],高度[m],加速度[m/s2],フライトピン,傾きX[deg],傾きY[deg],ロール[deg],TVC角X[deg],TVC角Y[deg],推定速度[m/s],舵角1[deg],舵角2[deg],舵角3[deg],舵角4[deg]\n");
    }
    controlFile = SD.open(controlName, FILE_WRITE);
    if (controlFile) controlFile.print("\xEF\xBB\xBF離床からの時間[s],時刻[ms],状態,傾きX[deg],傾きY[deg],ロール[deg],角速度X[deg/s],角速度Y[deg/s],角速度Z[deg/s],推定速度[m/s],TVC角X指令[deg],TVC角Y指令[deg],舵角1指令[deg],舵角2指令[deg],舵角3指令[deg],舵角4指令[deg]\n");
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
  bool steady = now - unsteadyMs >= STEADY_MS;
  if (phase == COAST && ((now - burnoutMs >= SEPARATION_MS && steady) || now - burnoutMs >= SEPARATION_END_MS)) {
    separationServo.write(SEPARATION_OPEN);
    phase = SEPARATED;
    separationMs = now;
    event(steady ? "ペイロード分離" : "ペイロード分離（姿勢が整わないまま）");
    Serial.printf("発射台上の姿勢からの傾き=%.2f deg 首振り=%.2f deg/s\n", hypotf(error[0], error[1]), hypotf(gyro[0] - bias[0], gyro[1] - bias[1]));
  }
  if (now - controlLogMs >= CONTROL_LOG_MS) {
    controlLogMs = now;
    recordControl(now);
  }
  if (now - logMs >= (phase == WAITING ? 1000 : LOG_MS)) {
    logMs = now;
    record(now);
  }
}
