// B1 SILテスト用 機体プログラム（Raspberry Pi Pico 2）
// 離床検知 → 燃焼終了検知 → ペイロード分離 → 頂点検知 → パラシュート開傘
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
const uint8_t PIN_FLIGHT     = 13;   // 挿入=LOW、抜けたらHIGH
const uint8_t PIN_SD_MISO    = 16;
const uint8_t PIN_SD_CS      = 17;
const uint8_t PIN_SD_SCK     = 18;
const uint8_t PIN_SD_MOSI    = 19;
const uint8_t PIN_SEPARATION = 21;   // 分離サーボ（仮のピン）
const uint8_t PIN_PARACHUTE  = 22;   // パラシュートのサーボ
const uint8_t PIN_IMU_SDA    = 26;   // LSM6DSV16X: I2C1
const uint8_t PIN_IMU_SCL    = 27;

// ---- サーボの角度 [deg] ----
const int SEPARATION_CLOSE = 0,   SEPARATION_OPEN = 90;
const int PARACHUTE_CLOSE  = 180, PARACHUTE_OPEN  = 0;

// ---- 判定 ----
const uint32_t SAMPLE_MS         = 20;      // センサーの読み取り周期
const uint32_t LOG_MS            = 50;      // 記録の周期
const uint32_t PIN_HOLD_MS       = 200;     // フライトピンが抜け続ける時間
const float    LIFTOFF_ACCEL     = 20.0f;   // 離床とみなす加速度 [m/s^2]
const uint32_t ACCEL_HOLD_MS     = 100;     // 加速度が続く時間
const float    BURNOUT_ACCEL     = 2.0f;    // 燃焼終了とみなす加速度 [m/s^2]。推力の終わりかけより小さくする
const uint32_t BURNOUT_LOCK_MS   = 1000;    // 離床後、燃焼終了を判定しない時間
const uint32_t BURNOUT_BACKUP_MS = 5000;    // 燃焼終了を検知できないときの時刻（離床後）
const uint32_t SEPARATION_MS     = 300;     // 燃焼終了から分離まで
const uint32_t PARACHUTE_LOCK_MS = 500;     // 分離後、頂点を判定しない時間
const uint32_t APOGEE_BACKUP_MS  = 10000;   // 頂点を検知できないときに開傘する時刻（離床後）
const float    FALL_HPA          = 0.4f;    // 最低気圧からの上昇量
const int      FALL_COUNT        = 5;       // 連続回数

enum Phase { WAITING, ASCENT, COAST, SEPARATED, DESCENT };
const char* const PHASE_NAME[] = {"待機", "燃焼", "慣性飛行", "分離", "降下"};

Adafruit_BME280 bme;
LSM6DSV16XSensor imu(&Wire1, LSM6DSV16X_I2C_ADD_L);
Servo separationServo, parachuteServo;
File logFile;
bool bmeOK = false, imuOK = false, sdOK = false;

Phase phase = WAITING;
uint32_t liftoffMs = 0, burnoutMs = 0, separationMs = 0, lowMs = 0, pinMs = 0, accelMs = 0, sampleMs = 0, logMs = 0;
bool pinOut = false, accelOver = false, accelLow = false, accelerated = false;
float pressure = 0, temperature = 0, groundPressure = 0, minPressure = 0, accel = 0;
int fallCount = 0;

float altitude() {
  if (groundPressure <= 0 || pressure <= 0) return 0;
  return 44330.0f * (1.0f - powf(pressure / groundPressure, 0.190295f));
}

void event(const char* text) {
  Serial.printf("[%lu ms] %s 高度=%.1f m\n", (unsigned long)millis(), text, altitude());
}

void readSensors() {
  if (bmeOK) {
    float p = bme.readPressure() / 100.0f;
    if (isfinite(p) && p > 300 && p < 1100) { pressure = p; temperature = bme.readTemperature(); }
  }
  int32_t mg[3];
  if (imuOK && imu.Get_X_Axes(mg) == LSM6DSV16X_OK)
    accel = 0.00980665f * sqrtf((float)mg[0] * mg[0] + (float)mg[1] * mg[1] + (float)mg[2] * mg[2]);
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
  bool low = accel < BURNOUT_ACCEL;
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
  char line[160];
  snprintf(line, sizeof(line), "%lu,%s,%.2f,%.2f,%.1f,%.2f,%d\n", (unsigned long)now, PHASE_NAME[phase], pressure, temperature, altitude(), accel, digitalRead(PIN_FLIGHT));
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

  Wire.setSDA(PIN_BME_SDA);
  Wire.setSCL(PIN_BME_SCL);
  Wire.begin();
  bmeOK = bme.begin(0x76, &Wire);

  Wire1.setSDA(PIN_IMU_SDA);
  Wire1.setSCL(PIN_IMU_SCL);
  Wire1.begin();
  imuOK = imu.begin() == LSM6DSV16X_OK && imu.Set_X_FS(16) == LSM6DSV16X_OK && imu.Enable_X() == LSM6DSV16X_OK;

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
      logFile.print("時刻[ms],状態,気圧[hPa],温度[℃],高度[m],加速度[m/s2],フライトピン\n");
    }
  }
  Serial.printf("BME280=%d LSM6DSV16X=%d SD=%d\n", bmeOK, imuOK, sdOK);
  digitalWrite(LED_BUILTIN, bmeOK && imuOK && sdOK);
}

void loop() {
  uint32_t now = millis();
  if (now - sampleMs >= SAMPLE_MS) {
    sampleMs = now;
    readSensors();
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
