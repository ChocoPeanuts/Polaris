//B1ロケット2026 プログラム
//フェーズ5移行条件に時間追加

#ifdef POLARIS_SIL
#include "B1RocketProgram_sil.hpp"
#else
#include <Wire.h>
#include <SPI.h>
#include <SD.h>
#include <Servo.h>
#include <math.h>
#include <Adafruit_BME280.h>
#include <LSM6DSV16XSensor.h>
#endif

// ピン配置
const uint8_t PIN_SD_CS    = 17;
const uint8_t PIN_SD_MOSI  = 19;
const uint8_t PIN_SD_CLK   = 18;
const uint8_t PIN_SD_MISO  = 16;
const uint8_t PIN_SD_SWB   = 20;   // カード検出スイッチ（状態表示のみ）
const uint8_t PIN_IMU_SDA  = 26;   // LSM6DSV16X: I2C1 (Wire1)
const uint8_t PIN_IMU_SCL  = 27;
const uint8_t PIN_BME_SDA  = 4;    // BME280: I2C0 (Wire)
const uint8_t PIN_BME_SCL  = 5;
const uint8_t PIN_UART_TX  = 0;    // TWELITE 通信 (Serial1)
const uint8_t PIN_UART_RX  = 1;
const uint8_t PIN_FLIGHT   = 13;   // フライトピン (INPUT_PULLUP: LOW=IN(挿入), HIGH=OUT(抜けた))
const uint8_t PIN_SERVO    = 22;


// 各種パラメータ
const int   SERVO_CLOSE_DEG = 180;
const int   SERVO_OPEN_DEG  = 0;
const int   SERVO_MIN_US    = 500;    // サーボのパルス幅範囲（機種に合わせて調整）
const int   SERVO_MAX_US    = 2400;

const float    ACC_FS_G         = 16;      // 加速度フルスケール [g]
const float    ACC_ODR_HZ       = 480.0f;  // 加速度 480 Hz
const float    GYRO_ODR_HZ      = 480.0f;  // ジャイロ内部ODR（SFLP用）
const float    GYRO_BDR_HZ      = 60.0f;   // ジャイロのFIFO書き込みレート（負荷軽減）
const float    SFLP_ODR_HZ      = 120.0f;  // Game Rotation Vector の出力レート
const float    ACC_THRESH       = 17.0f;   // 離床加速度閾値 [m/s^2]
const uint32_t ACC_HOLD_SAMPLES = 144;     // 0.3 s x 480 Hz
const uint32_t PIN_LOW_HOLD_MS  = 200;     // フライトピン離脱の継続時間
const uint32_t LIFTOFF_RESET_MS = 5000;    // 片方成立後の待ち時間
const uint32_t BURNOUT_MS       = 4695;    // 燃焼終了タイマー
const uint32_t APEX_MS          = 6120;    // 頂点時間タイマー

const uint32_t PERIOD_SLOW_MS   = 5000;    // 保存/ダウンリンク周期（遅）
const uint32_t PERIOD_FAST_MS   = 50;      // 保存/ダウンリンク周期（速）
const uint32_t BME_INTERVAL_MS  = 50;      // BME280 取得間隔

// 気圧による落下判定・安定判定（推奨値に変更）
const float    FALL_DELTA_HPA   = 0.4f;    // 最低気圧からの上昇量（約3.5 m相当）
const int      FALL_COUNT       = 4;       // 4回連続 = 200 ms継続
const float    STABLE_DIFF_HPA  = 0.15f;   // 過去5 s平均との差
const int      STABLE_COUNT     = 20;      // 20回連続 = 1 s継続
const int      HIST_N           = 100;     // 5 s / 50 ms
const uint32_t STABLE_MIN_MS    = APEX_MS + 3000;  // フェーズ5遷移開始(頂点＋3)
const uint32_t PHASE5_TIMEOUT_MS = 60000;          // ★フェーズ4移行後この時間(ms)でフェーズ5へ移行（安定判定失敗時の保険）

const float SEA_LEVEL_HPA    = 1013.25f;
const float SITE_ELEVATION_M = 0.0f;   // 固定（基準気圧を0mとするため0.0f）

// 起動後の基準気圧サンプリング用設定
const int   GROUND_CALIB_SAMPLES = 20; // 50ms × 20回 = 約1秒間のデータを平均
int         groundSampleCount = 0;
float       groundSampleSum = 0.0f;
bool        groundPFixed = false;      // 基準気圧が確定したかどうか

// LSM6DSV16X FIFOタグ
const uint8_t FIFO_TAG_GYRO     = 0x01;
const uint8_t FIFO_TAG_ACC      = 0x02;
const uint8_t FIFO_TAG_GAME_ROT = 0x13;

// 離床前後1 s の加速度保存用
const int RING_N  = 481;                 // 離床前1 s + 離床時点
const int POST_N  = 480;                 // 離床後1 s
const int EV_MAX  = RING_N + POST_N;


// グローバル変数
Servo servo;
Adafruit_BME280 bme;
LSM6DSV16XSensor imu(&Wire1, LSM6DSV16X_I2C_ADD_L);   // アドレス0x6A

bool imuOK = false, bmeOK = false, sdOK = false;
File logFile;
char logName[32];
int  flightIndex = 0;

int  phase = 1;
bool liftoff = false;
uint32_t t0ms = 0;

// 最新センサ値
float ax = 0, ay = 0, az = 0;           // [m/s^2]
float gx = 0, gy = 0, gz = 0;           // [deg/s]
float qx = 0, qy = 0, qz = 0, qw = 1;   // Quaternion
float pressure = 0;                     // [hPa]
float maxAlt = 0;                       // 離床後の最高高度 [m]
bool  maxAltValid = false;
float groundP = 0;                      // 発射地点の基準気圧 [hPa]（起動後数回の平均で確定）

// 離床判定用
float    zBuf[5] = {0, 0, 0, 0, 0};
int      zIdx = 0;
uint32_t accelCnt = 0;
bool     accelOK = false, accelShown = false;
bool     pinArmed = false, pinOK = false;
uint32_t pinLowStart = 0;
uint32_t pinOKTime = 0;     // ピン離脱が成立した時刻
uint32_t candStart = 0;
uint32_t phase4Ms = 0;      // フェーズ4に入った時刻
bool     burnEvt = false, apexEvt = false;

// 気圧判定用
float pHist[HIST_N];
int   pHistCnt = 0, pHistIdx = 0;
float minP = 0;
bool  minPValid = false;
int   fallCnt = 0, stableCnt = 0;
bool  fallDetected = false;

// 加速度イベントバッファ
int16_t ringBuf[RING_N][3];
int     ringHead = 0, ringCount = 0;
int16_t evBuf[EV_MAX][3];
int     evCount = 0, evT0Index = 0;
bool    evActive = false;
bool    accelSaved = false;

uint32_t lastBme = 0, lastLog = 0;
bool    forceLog = true;


// ユーティリティ
const char* phaseName(int p) {
  switch (p) {
    case 1: return "待機状態";
    case 2: return "離床判定後状態";
    case 3: return "燃焼終了状態";
    case 4: return "減速装置放出状態";
    case 5: return "飛行終了状態";
  }
  return "不明";
}

uint32_t logPeriod() {
  return (phase == 1 || phase == 5) ? PERIOD_SLOW_MS : PERIOD_FAST_MS;
}

void timeStr(char* buf, size_t n) {
  if (liftoff) snprintf(buf, n, "%ld", (long)(millis() - t0ms));
  else snprintf(buf, n, "--");
}

// 相対高度計算（確定したgroundPを基準に0mとする）
float calcAltitude(float p) {
  if (p <= 0) return 0;
  if (!groundPFixed || groundP <= 0) return 44330.0f * (1.0f - powf(p / SEA_LEVEL_HPA, 0.190295f));
  return SITE_ELEVATION_M + 44330.0f * (1.0f - powf(p / groundP, 0.190295f));
}

void calcEuler(float& roll, float& pitch, float& yaw) {
  float sinp = 2.0f * (qw * qy - qz * qx);
  if (sinp > 1.0f) sinp = 1.0f;
  if (sinp < -1.0f) sinp = -1.0f;
  roll  = atan2f(2.0f * (qw * qx + qy * qz), 1.0f - 2.0f * (qx * qx + qy * qy));
  pitch = asinf(sinp);
  yaw   = atan2f(2.0f * (qw * qz + qx * qy), 1.0f - 2.0f * (qy * qy + qz * qz));
  const float R2D = 57.29578f;
  roll *= R2D; pitch *= R2D; yaw *= R2D;
}

float median5(const float* v) {
  float t[5];
  for (int i = 0; i < 5; i++) t[i] = v[i];
  for (int i = 1; i < 5; i++) {
    float k = t[i];
    int j = i - 1;
    while (j >= 0 && t[j] > k) { t[j + 1] = t[j]; j--; }
    t[j + 1] = k;
  }
  return t[2];
}

uint32_t txCount = 0;
void sendDownlink(const char* s) {
  size_t len = strlen(s);
  size_t w = Serial1.print(s);
  Serial1.flush();
  txCount++;
  Serial.print("[無線送信 #");
  Serial.print(txCount);
  Serial.print(" ");
  Serial.print((unsigned)w);
  Serial.print("/");
  Serial.print((unsigned)len);
  Serial.print("byte] ");
  Serial.print(s);
  if (w != len) Serial.println("[警告] 送信バイト数が不足しています");
}

void printEvent(const char* msg) {
  char tb[16];
  timeStr(tb, sizeof(tb));
  Serial.print("[イベント] t=");
  Serial.print(tb);
  Serial.print("ms ");
  Serial.println(msg);
}

void sendEvent(const char* msg) {
  printEvent(msg);
  char buf[96];
  snprintf(buf, sizeof(buf), "%s\n", msg);
  sendDownlink(buf);
}

void changePhase(int p) {
  uint32_t oldPeriod = logPeriod();
  int old = phase;
  phase = p;
  char buf[96];
  snprintf(buf, sizeof(buf), "フェーズ移行 %d(%s) -> %d(%s)", old, phaseName(old), p, phaseName(p));
  printEvent(buf);

  if (p == 4) {
    phase4Ms = millis();
    servo.write(SERVO_OPEN_DEG);
    printEvent("サーボopen(0度)");
  }
  if (logPeriod() != oldPeriod) {
    snprintf(buf, sizeof(buf), "保存/ダウンリンク周期変更 %lums -> %lums",
             (unsigned long)oldPeriod, (unsigned long)logPeriod());
    printEvent(buf);
  }
  forceLog = true;
}

void writeBom(File& f) {
  const uint8_t bom[3] = {0xEF, 0xBB, 0xBF};
  f.write(bom, 3);
}

bool openLogFile() {
  for (int i = 1; i < 1000; i++) {
    snprintf(logName, sizeof(logName), "flight_%03d.csv", i);
    if (!SD.exists(logName)) {
      flightIndex = i;
      logFile = SD.open(logName, FILE_WRITE);
      if (!logFile) return false;
      writeBom(logFile);
      logFile.print("時間[ms],起動後[ms],フェーズ,気圧[hPa],相対高度[m],"
                    "加速度X[m/s2],加速度Y[m/s2],加速度Z[m/s2],"
                    "Qw,Qx,Qy,Qz,Roll[deg],Pitch[deg],Yaw[deg],フライトピン,最高高度[m]\n");
      logFile.flush();
      return true;
    }
  }
  return false;
}

void saveAccelCsv() {
  if (accelSaved || !sdOK || evCount == 0) return;
  accelSaved = true;
  char name[40];
  snprintf(name, sizeof(name), "flight_%03d_accel.csv", flightIndex);
  File f = SD.open(name, FILE_WRITE);
  if (!f) {
    printEvent("加速度専用CSVを開けません");
    return;
  }
  writeBom(f);
  f.print("時間[ms],加速度X[m/s2],加速度Y[m/s2],加速度Z[m/s2]\n");
  char buf[96];
  const float k = 0.00980665f;
  for (int i = 0; i < evCount; i++) {
    float t = (float)(i - evT0Index) * 1000.0f / ACC_ODR_HZ;
    snprintf(buf, sizeof(buf), "%.3f,%.3f,%.3f,%.3f\n", t,
             evBuf[i][0] * k, evBuf[i][1] * k, evBuf[i][2] * k);
    f.print(buf);
  }
  f.close();
  snprintf(buf, sizeof(buf), "加速度専用CSV保存完了 %s (%d点)", name, evCount);
  printEvent(buf);
}

void logAndDownlink() {
  uint32_t now = millis();
  bool pinOut = (digitalRead(PIN_FLIGHT) == HIGH);
  float alt = calcAltitude(pressure);
  float roll, pitch, yaw;
  calcEuler(roll, pitch, yaw);
  char tb[16];
  timeStr(tb, sizeof(tb));
  char buf[400];

  if (sdOK) {
    snprintf(buf, sizeof(buf),
             "%s,%lu,%d,%.2f,%.2f,%.3f,%.3f,%.3f,%.4f,%.4f,%.4f,%.4f,%.2f,%.2f,%.2f,%s,%.2f\n",
             liftoff ? tb : "", (unsigned long)now, phase, pressure, alt,
             ax, ay, az, qw, qx, qy, qz, roll, pitch, yaw, pinOut ? "OUT" : "IN", maxAltValid ? maxAlt : 0.0f);
    logFile.print(buf);
    logFile.flush();
  }

  snprintf(buf, sizeof(buf),
           "[BME=%d IMU=%d SD=%d] [基準P=%.1fhPa] フェーズ%d(%s) 時間=%sms 気圧=%.2fhPa 相対=%.1fm 最高=%.1fm",
           bmeOK, imuOK, sdOK, groundP, phase, phaseName(phase), tb, pressure, alt, maxAltValid ? maxAlt : 0.0f);
  Serial.println(buf);

  snprintf(buf, sizeof(buf),
           "フェーズ%d 時間%sms 気圧%.2f 加速度%.1f,%.1f,%.1f 最高%.1fm\n",
           phase, tb, pressure, ax, ay, az, maxAltValid ? maxAlt : 0.0f);
  sendDownlink(buf);
}

void onAccelSample(const int32_t* a_mg) {
  const float k = 0.00980665f;
  ax = a_mg[0] * k;
  ay = a_mg[1] * k;
  az = a_mg[2] * k;

  ringBuf[ringHead][0] = (int16_t)a_mg[0];
  ringBuf[ringHead][1] = (int16_t)a_mg[1];
  ringBuf[ringHead][2] = (int16_t)a_mg[2];
  ringHead = (ringHead + 1) % RING_N;
  if (ringCount < RING_N) ringCount++;

  if (evActive && evCount < EV_MAX) {
    evBuf[evCount][0] = (int16_t)a_mg[0];
    evBuf[evCount][1] = (int16_t)a_mg[1];
    evBuf[evCount][2] = (int16_t)a_mg[2];
    evCount++;
  }

  zBuf[zIdx] = az;
  zIdx = (zIdx + 1) % 5;
  if (phase <= 2 && !liftoff && !accelOK) {
    float zf = median5(zBuf);
    if (zf >= ACC_THRESH) {
      if (!accelShown) {
        printEvent("閾値以上加速度を検出(0.3 s継続の判定開始)");
        accelShown = true;
      }
      accelCnt++;
      if (accelCnt >= ACC_HOLD_SAMPLES) {
        accelOK = true;
        printEvent("加速度条件成立(0.3 s継続)");
      }
    } else {
      accelCnt = 0;
    }
  }
}

void readImuFifo() {
  if (!imuOK) return;
  uint16_t n = 0;
  if (imu.FIFO_Get_Num_Samples(&n) != LSM6DSV16X_OK) return;
  for (uint16_t i = 0; i < n; i++) {
    uint8_t tag = 0;
    if (imu.FIFO_Get_Tag(&tag) != LSM6DSV16X_OK) return;
    if (tag == FIFO_TAG_ACC) {
      int32_t a[3];
      if (imu.FIFO_Get_X_Axes(a) == LSM6DSV16X_OK) onAccelSample(a);
    } else if (tag == FIFO_TAG_GYRO) {
      int32_t g[3];
      if (imu.FIFO_Get_G_Axes(g) == LSM6DSV16X_OK) {
        gx = g[0] / 1000.0f;
        gy = g[1] / 1000.0f;
        gz = g[2] / 1000.0f;
      }
    } else if (tag == FIFO_TAG_GAME_ROT) {
      float q[4];
      if (imu.FIFO_Get_Rotation_Vector(q) == LSM6DSV16X_OK) {
        qx = q[0]; qy = q[1]; qz = q[2]; qw = q[3];
      }
    } else {
      uint8_t dummy[6];
      imu.FIFO_Get_Data(dummy);
    }
  }
}

void onPressureSample(float p) {
  // 落下判定: 最低気圧から FALL_DELTA_HPA 以上の上昇が FALL_COUNT 回連続
  if (phase >= 3 && !fallDetected) {
    if (!minPValid || p < minP) {
      minP = p;
      minPValid = true;
    }
    if (p >= minP + FALL_DELTA_HPA) fallCnt++;
    else fallCnt = 0;
    if (fallCnt >= FALL_COUNT) {
      fallDetected = true;
      char eb[64];
      snprintf(eb, sizeof(eb), "気圧による落下判定 最高高度%.1fm", maxAltValid ? maxAlt : 0.0f);
      sendEvent(eb);
      if (phase == 3) changePhase(4);
    }
  }

  // 安定判定: 離床から STABLE_MIN_MS 経過後、過去5 s平均との差が小さい状態が継続
  if (phase == 4 && fallDetected && liftoff &&
      (millis() - t0ms) >= STABLE_MIN_MS && pHistCnt >= HIST_N) {
    float sum = 0;
    for (int i = 0; i < HIST_N; i++) sum += pHist[i];
    float avg = sum / HIST_N;
    if (fabsf(p - avg) < STABLE_DIFF_HPA) stableCnt++;
    else stableCnt = 0;
    if (stableCnt >= STABLE_COUNT) {
      printEvent("気圧安定を検出");
      changePhase(5);
      char eb[64];
      snprintf(eb, sizeof(eb), "飛行終了 最高高度%.1fm", maxAltValid ? maxAlt : 0.0f);
      sendEvent(eb);
      saveAccelCsv();   // 保存済みなら accelSaved により何もしない
    }
  }

  pHist[pHistIdx] = p;
  pHistIdx = (pHistIdx + 1) % HIST_N;
  if (pHistCnt < HIST_N) pHistCnt++;
}

void readBme() {
  if (!bmeOK) return;
  float p = bme.readPressure() / 100.0f;
  if (isnan(p) || p <= 0) return;
  pressure = p;

  // --- 起動後の最初の数回（約1秒間）の気圧を平均して基準気圧(groundP)とする ---
  if (!groundPFixed && phase == 1 && !liftoff) {
    groundSampleSum += p;
    groundSampleCount++;
    if (groundSampleCount >= GROUND_CALIB_SAMPLES) {
      groundP = groundSampleSum / GROUND_CALIB_SAMPLES;
      groundPFixed = true;
      char buf[64];
      snprintf(buf, sizeof(buf), "基準気圧確定: %.2f hPa (ここを 0m とします)", groundP);
      printEvent(buf);
    }
  }

  if (liftoff) {
    float a = calcAltitude(p);
    if (!maxAltValid || a > maxAlt) {
      maxAlt = a;
      maxAltValid = true;
    }
  }
  onPressureSample(p);
}

void updateFlightPin(uint32_t now) {
  if (phase > 2 || liftoff || pinOK) return;
  bool pinOut = (digitalRead(PIN_FLIGHT) == HIGH);
  if (!pinOut) {
    pinArmed = true;
    pinLowStart = 0;
  } else if (pinArmed) {
    if (pinLowStart == 0) {
      pinLowStart = now;
      if (pinLowStart == 0) pinLowStart = 1;
    }
    if (now - pinLowStart >= PIN_LOW_HOLD_MS) {
      pinOK = true;
      pinOKTime = now;
      printEvent("フライトピン離脱(抜けた状態 0.2 s継続)");
    }
  }
}

void updatePhaseLogic(uint32_t now) {
  if (phase == 1 && accelOK) {
    candStart = now;
    changePhase(2);
  }

  if (phase == 1 && pinOK && !accelOK && now - pinOKTime >= LIFTOFF_RESET_MS) {
    pinOK = false;
    pinArmed = false;
    pinLowStart = 0;
    printEvent("ピン離脱リセット(5 s以内に加速度条件が揃わず)");
  }

  if (phase == 2 && !liftoff) {
    if (pinOK && accelOK) {
      liftoff = true;
      t0ms = now;

      int start = (ringCount < RING_N) ? 0 : ringHead;
      for (int k = 0; k < ringCount; k++) {
        int idx = (start + k) % RING_N;
        evBuf[k][0] = ringBuf[idx][0];
        evBuf[k][1] = ringBuf[idx][1];
        evBuf[k][2] = ringBuf[idx][2];
      }
      evCount = ringCount;
      evT0Index = ringCount - 1;
      evActive = true;

      sendEvent("離床判定 t=0ms");
      printEvent("燃焼終了タイマー・頂点時間タイマー開始");
      forceLog = true;
    } else if (now - candStart >= LIFTOFF_RESET_MS) {
      pinOK = false;
      accelOK = false;
      accelCnt = 0;
      accelShown = false;
      pinArmed = false;
      pinLowStart = 0;
      printEvent("離床判定リセット(5 s以内に両条件が揃わず)");
      changePhase(1);
    }
  }

  if (liftoff) {
    uint32_t t = now - t0ms;
    if (!burnEvt && t >= BURNOUT_MS) {
      burnEvt = true;
      sendEvent("燃焼終了タイマー終了");
      if (phase == 2) changePhase(3);
    }
    if (!apexEvt && t >= APEX_MS) {
      apexEvt = true;
      sendEvent("頂点時間タイマー終了");
      if (phase < 4) changePhase(4);
    }
  }

  // 気圧安定判定が成立しなかった場合の保険: フェーズ4移行後一定時間でフェーズ5へ
  if (phase == 4 && (now - phase4Ms) >= PHASE5_TIMEOUT_MS) {
    printEvent("フェーズ4タイムアウト");
    changePhase(5);
    char eb[64];
    snprintf(eb, sizeof(eb), "飛行終了(タイムアウト) 最高高度%.1fm", maxAltValid ? maxAlt : 0.0f);
    sendEvent(eb);
    saveAccelCsv();
  }

  // 離床後1 s分の加速度が溜まったらCSVを保存（飛行終了を待たない）
  if (evActive && evCount >= EV_MAX) {
    evActive = false;
    saveAccelCsv();
  }
}

bool initBme() {
  bool ok = bme.begin(0x76, &Wire);
  if (!ok) ok = bme.begin(0x77, &Wire);
  if (ok) {
    bme.setSampling(Adafruit_BME280::MODE_NORMAL,
                    Adafruit_BME280::SAMPLING_X1,
                    Adafruit_BME280::SAMPLING_X16,
                    Adafruit_BME280::SAMPLING_NONE,
                    Adafruit_BME280::FILTER_X4,
                    Adafruit_BME280::STANDBY_MS_0_5);
    printEvent("BME280 初期化OK");
    return true;
  }
  const uint8_t addrs[2] = {0x76, 0x77};
  for (int i = 0; i < 2; i++) {
    Serial.print("BME診断: 0x"); Serial.print(addrs[i], HEX);
    Wire.beginTransmission(addrs[i]);
    Wire.write(0xD0);
    if (Wire.endTransmission(false) != 0) {
      Serial.println(" 応答なし");
      continue;
    }
    Wire.requestFrom(addrs[i], (uint8_t)1);
    Serial.print(" チップID=0x");
    Serial.println(Wire.available() ? Wire.read() : 0xFF, HEX);
  }
  printEvent("BME280 初期化失敗");
  return false;
}

void setup() {
  Serial.begin(115200);
  { uint32_t w = millis(); while (!Serial && millis() - w < 3000) {} }

  Serial1.setTX(PIN_UART_TX);
  Serial1.setRX(PIN_UART_RX);
  Serial1.begin(115200);

  servo.attach(PIN_SERVO, SERVO_MIN_US, SERVO_MAX_US);
  servo.write(SERVO_CLOSE_DEG);
  printEvent("サーボclose(180度)");

  pinMode(PIN_FLIGHT, INPUT_PULLUP);
  pinMode(PIN_SD_SWB, INPUT_PULLUP);
  Serial.print("SDカード検出スイッチ(GP20)状態: ");
  Serial.println(digitalRead(PIN_SD_SWB) ? "HIGH" : "LOW");

  Wire.setSDA(PIN_BME_SDA);
  Wire.setSCL(PIN_BME_SCL);
  Wire.begin();
  bmeOK = initBme();

  Wire1.setSDA(PIN_IMU_SDA);
  Wire1.setSCL(PIN_IMU_SCL);
  Wire1.begin();
  Wire1.setClock(400000);
  uint8_t st = 0;
  #define CHK(x) do { int r = (x); if (r != LSM6DSV16X_OK) { Serial.print("IMU失敗: " #x " = "); Serial.println(r); st |= 1; } } while (0)
  CHK(imu.begin());
  CHK(imu.Enable_X());
  CHK(imu.Enable_G());
  CHK(imu.Set_X_FS((int32_t)ACC_FS_G));
  CHK(imu.Set_G_FS(2000));
  CHK(imu.Set_X_ODR(ACC_ODR_HZ));
  CHK(imu.Set_G_ODR(GYRO_ODR_HZ));
  CHK(imu.FIFO_Set_X_BDR(ACC_ODR_HZ));
  CHK(imu.FIFO_Set_G_BDR(GYRO_BDR_HZ));
  CHK(imu.Set_SFLP_ODR(SFLP_ODR_HZ));
  CHK(imu.Enable_Rotation_Vector());
  CHK(imu.FIFO_Set_Mode(LSM6DSV16X_STREAM_MODE));
  imuOK = (st == LSM6DSV16X_OK);
  printEvent(imuOK ? "LSM6DSV16X 初期化OK" : "LSM6DSV16X 初期化失敗");

  SPI.setRX(PIN_SD_MISO);
  SPI.setTX(PIN_SD_MOSI);
  SPI.setSCK(PIN_SD_CLK);
  SPI.setCS(PIN_SD_CS);
  if (SD.begin(PIN_SD_CS) && openLogFile()) {
    sdOK = true;
    char buf[64];
    snprintf(buf, sizeof(buf), "SD保存開始 %s", logName);
    printEvent(buf);
  } else {
    printEvent("SDカード初期化失敗（保存なしで続行）");
    sdOK = false;
  }

  printEvent("フェーズ1 待機開始(最初の約1秒間の気圧を平均して基準0mに設定します)");
  lastBme = millis();
}

void loop() {
  uint32_t now = millis();

  readImuFifo();

  static uint32_t lastBmeRetry = 0;
  if (!bmeOK && phase == 1 && !liftoff && now - lastBmeRetry >= 2000) {
    lastBmeRetry = now;
    bmeOK = initBme();
  }

  if (now - lastBme >= BME_INTERVAL_MS) {
    lastBme = now;
    readBme();
  }

  updateFlightPin(now);
  updatePhaseLogic(now);

  if (forceLog || (now - lastLog >= logPeriod())) {
    lastLog = now;
    forceLog = false;
    logAndDownlink();
  }
}
