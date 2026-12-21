// Project12: LM92CIM 温度測定（ESP32 DevKit / ESP32-WROOM-32）
//
// 配線
//   LM92CIM  SDA  -> GPIO21（プルアップ抵抗 3.3V）
//   LM92CIM  SCL  -> GPIO22（プルアップ抵抗 3.3V）
//   LM92CIM  A0/A1 -> GND（I2Cアドレス 0x48）
//   LM92CIM  VCC -> 3.3V、GND -> GND
//   LM92CIM  INT      -> GPIO12（オープンドレイン、アクティブ Low。内蔵プルアップ使用）
//                        レジスタを読むたびに解除されるため参考表示のみ（LED 判定には使わない）
//   LM92CIM  T_CRIT_A -> GPIO13（オープンドレイン、アクティブ Low。内蔵プルアップ使用）
//   データシート推奨は INT / T_CRIT_A に外付け 10kΩ プルアップ。GPIO13 は外付け可、GPIO12 は禁止
//   GPIO16 -> 抵抗 -> LED(状態) -> GND（測定成功ごとに 50ms 点灯）
//   GPIO17 -> 抵抗 -> LED(警報) -> GND（HIGH/LOW フラグで点灯、CRIT で速い点滅、読み取りエラーで点滅）
//   LED は 2 つとも PWM で減光（明るさは LED_BRIGHTNESS）
//
// 注意: GPIO12 は起動時のストラップピン（フラッシュ電圧の選択）。
//       起動時に High だとフラッシュ電圧が 1.8V になり起動しないため、外付けプルアップ禁止。
//
// シリアル（115200）のコマンド（1 行ずつ、大文字小文字は区別しない）
//   HIGH <℃> / LOW <℃> / CRIT <℃> : しきい値を変更（NVS に保存し、次回起動時も使う）
//   SHOW : 現在の値を表示（LM92 から読み戻し）
//   HELP または ? : コマンド一覧

#include <Wire.h>
#include <Preferences.h>
#include <math.h>
#include <string.h>
#include <strings.h>
#include <stdlib.h>
#include <ctype.h>

// ピン
const int PIN_SDA      = 21;
const int PIN_SCL      = 22;
const int PIN_INT      = 12;   // LM92 INT（アクティブ Low）
const int PIN_T_CRIT_A = 13;   // LM92 T_CRIT_A（アクティブ Low）
const int LED_STATUS   = 16;
const int LED_ALARM    = 17;

// LED の明るさ（PWM）
const uint8_t  LED_BRIGHTNESS = 20;     // 0〜255、2 つの LED 共通
const uint32_t LED_PWM_FREQ   = 5000;   // Hz
const uint8_t  LED_PWM_BITS   = 8;      // 分解能

// LM92
const uint8_t  LM92_ADDR      = 0x48;   // A0/A1=GND
const uint8_t  REG_TEMP       = 0x00;   // 温度レジスタ
const uint8_t  REG_CONFIG     = 0x01;   // 設定レジスタ（1バイト）
const uint8_t  REG_T_HYST     = 0x02;   // ヒステリシス
const uint8_t  REG_T_CRIT     = 0x03;   // T_CRIT
const uint8_t  REG_T_LOW      = 0x04;   // T_LOW
const uint8_t  REG_T_HIGH     = 0x05;   // T_HIGH
const uint8_t  REG_MANUF_ID   = 0x07;   // Manufacturer ID レジスタ
const uint16_t LM92_MANUF_ID  = 0x8001;
const uint8_t  CONFIG_INT_MODE_BIT = 0x02;  // bit1: 0=コンパレータ、1=イベント
// 温度レジスタ下位3ビットの状態フラグ（読んでも消えない。ヒステリシスも LM92 が処理済み）
const uint16_t TEMP_FLAG_CRIT = 0x04;   // bit2
const uint16_t TEMP_FLAG_HIGH = 0x02;   // bit1
const uint16_t TEMP_FLAG_LOW  = 0x01;   // bit0

// 動作設定
// 測定周期。LM92 の変換時間は最大 1 秒で、レジスタを読むと変換が再スタートするため 1 秒より長くする
const unsigned long MEASURE_INTERVAL_MS = 3000;
const unsigned long STATUS_ON_MS        = 50;    // 状態LEDの点灯時間
const unsigned long ERROR_BLINK_MS      = 250;   // エラー時の点滅間隔
const unsigned long CRIT_BLINK_MS       = 100;   // CRIT 時の点滅間隔
const int   ERROR_COUNT_LIMIT = 3;               // 連続失敗でエラー表示
// しきい値の初期値（NVS に保存値が無いときに使う）
const float TEMP_HIGH_DEFAULT = 30.0f;           // 警報温度（T_HIGH）の初期値
const float TEMP_LOW_DEFAULT  = 10.0f;           // 低温警報（T_LOW）の初期値
const float TEMP_CRIT_DEFAULT = 40.0f;           // 危険温度（T_CRIT）の初期値
const float TEMP_HYST_C       = 0.5f;            // ヒステリシス（T_HYST）。コマンドでは変えない
const float LIMIT_MIN_C       = -55.0f;          // 設定できる範囲
const float LIMIT_MAX_C       = 150.0f;
const float TEMP_STEP_C       = 0.0625f;         // LM92 の分解能

// シリアルコマンド
const size_t CMD_BUF_SIZE = 32;
const char  *PREF_NAMESPACE = "lm92";

// しきい値（起動時に NVS から読み込む）
float limitHigh = TEMP_HIGH_DEFAULT;
float limitLow  = TEMP_LOW_DEFAULT;
float limitCrit = TEMP_CRIT_DEFAULT;

Preferences prefs;
char   cmdBuf[CMD_BUF_SIZE];
size_t cmdLen      = 0;
bool   cmdOverflow = false;   // 1 行が長すぎて捨てている途中

// 状態
unsigned long lastMeasureMs  = 0;
unsigned long statusOnMs     = 0;
bool          statusLedOn    = false;
int           errorCount     = 0;
bool          intActive      = false;   // INT ピン（参考表示のみ）
bool          critActive     = false;   // T_CRIT_A ピン
bool          statusHigh     = false;   // 温度レジスタの HIGH フラグ
bool          statusLow      = false;   // 温度レジスタの LOW フラグ
bool          statusCrit     = false;   // 温度レジスタの CRIT フラグ
bool          statusKnown    = false;   // フラグを 1 回でも読めたか

// 警報LEDの動作
enum AlarmMode { ALARM_OFF, ALARM_ON, ALARM_CRIT_BLINK, ALARM_ERROR_BLINK };
AlarmMode     alarmMode      = ALARM_OFF;
unsigned long lastBlinkMs    = 0;
bool          blinkState     = false;

// LED の点灯/消灯（PWM で減光）
void setLed(int pin, bool on) {
  ledcWrite(pin, on ? LED_BRIGHTNESS : 0);
}

// 温度（℃）→ レジスタ値（13ビット、下位3ビットは 0）
uint16_t tempToReg(float tempC) {
  int16_t raw = (int16_t)lroundf(tempC / 0.0625f);
  return (uint16_t)(raw * 8);  // <<3 と同じ（負の値も符号を保つ）
}

// レジスタ値 → 温度（℃）
float regToTemp(uint16_t value) {
  int16_t raw = (int16_t)value;
  return (raw >> 3) * 0.0625f;  // 下位3ビットはステータス。算術シフトで符号保持
}

// レジスタから 2 バイト読む（MSB 先）。失敗なら false
bool readReg16(uint8_t reg, uint16_t &value) {
  Wire.beginTransmission(LM92_ADDR);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom(LM92_ADDR, (uint8_t)2) != 2) return false;
  uint8_t msb = Wire.read();
  uint8_t lsb = Wire.read();
  value = ((uint16_t)msb << 8) | lsb;
  return true;
}

// レジスタに 2 バイト書く（MSB 先）。失敗なら false
bool writeReg16(uint8_t reg, uint16_t value) {
  Wire.beginTransmission(LM92_ADDR);
  Wire.write(reg);
  Wire.write((uint8_t)(value >> 8));
  Wire.write((uint8_t)(value & 0xFF));
  return Wire.endTransmission() == 0;
}

// レジスタから 1 バイト読む。失敗なら false
bool readReg8(uint8_t reg, uint8_t &value) {
  Wire.beginTransmission(LM92_ADDR);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom(LM92_ADDR, (uint8_t)1) != 1) return false;
  value = Wire.read();
  return true;
}

// レジスタに 1 バイト書く。失敗なら false
bool writeReg8(uint8_t reg, uint8_t value) {
  Wire.beginTransmission(LM92_ADDR);
  Wire.write(reg);
  Wire.write(value);
  return Wire.endTransmission() == 0;
}

// 温度（℃）と状態フラグ（下位3ビット）を読む。失敗なら false
bool readTemperature(float &tempC, uint8_t &flags) {
  uint16_t v;
  if (!readReg16(REG_TEMP, v)) return false;
  tempC = regToTemp(v);
  flags = (uint8_t)(v & 0x07);
  return true;
}

// 状態フラグを更新し、変化したらシリアルに出す（最初の 1 回は初期状態として必ず出す）
void updateStatusFlags(uint8_t flags) {
  bool h = (flags & TEMP_FLAG_HIGH) != 0;
  bool l = (flags & TEMP_FLAG_LOW)  != 0;
  bool c = (flags & TEMP_FLAG_CRIT) != 0;
  bool force = !statusKnown;
  if (force || h != statusHigh) Serial.printf("HIGH: %s\n", h ? "ON" : "OFF");
  if (force || l != statusLow)  Serial.printf("LOW: %s\n",  l ? "ON" : "OFF");
  if (force || c != statusCrit) Serial.printf("CRIT: %s\n", c ? "ON" : "OFF");
  statusHigh  = h;
  statusLow   = l;
  statusCrit  = c;
  statusKnown = true;
}

// しきい値を書く（失敗はシリアルに出して続行）
void writeLimit(uint8_t reg, const char *name, float tempC) {
  if (!writeReg16(reg, tempToReg(tempC))) {
    Serial.printf("%s の書き込み失敗\n", name);
  }
}

// しきい値の読み戻し用。失敗なら NAN
float readLimit(uint8_t reg) {
  uint16_t v;
  if (!readReg16(reg, v)) return NAN;
  return regToTemp(v);
}

// LM92 のしきい値と INT モードを設定
void setupLimits() {
  // INT をコンパレータモード（bit1=0）に。極性などほかのビットはそのまま
  uint8_t cfg;
  if (readReg8(REG_CONFIG, cfg)) {
    if (!writeReg8(REG_CONFIG, cfg & ~CONFIG_INT_MODE_BIT)) {
      Serial.println("設定レジスタの書き込み失敗");
    }
  } else {
    Serial.println("設定レジスタの読み取り失敗");
  }

  writeLimit(REG_T_HYST, "T_HYST", TEMP_HYST_C);
  writeLimit(REG_T_CRIT, "T_CRIT", limitCrit);
  writeLimit(REG_T_LOW,  "T_LOW",  limitLow);
  writeLimit(REG_T_HIGH, "T_HIGH", limitHigh);

  printLimits();
}

// しきい値を LM92 から読み戻して表示（読めないものは nan と出る）
void printLimits() {
  Serial.printf("T_HIGH=%.2f T_LOW=%.2f T_CRIT=%.2f T_HYST=%.2f\n",
                readLimit(REG_T_HIGH), readLimit(REG_T_LOW),
                readLimit(REG_T_CRIT), readLimit(REG_T_HYST));
}

// 0.0625℃ 単位に丸める
float roundToStep(float tempC) {
  return roundf(tempC / TEMP_STEP_C) * TEMP_STEP_C;
}

// しきい値の組み合わせを確認。問題なければ nullptr、あればエラー文
const char *checkLimits(float high, float low, float crit) {
  if (high < LIMIT_MIN_C || high > LIMIT_MAX_C ||
      low  < LIMIT_MIN_C || low  > LIMIT_MAX_C ||
      crit < LIMIT_MIN_C || crit > LIMIT_MAX_C) {
    return "範囲は -55〜150℃";
  }
  if (!(low < high && high < crit)) {
    return "T_LOW < T_HIGH < T_CRIT にする";
  }
  // データシートの注意: ヒステリシスが重ならないようにする
  if (!(high - low > 2.0f * TEMP_HYST_C)) {
    return "T_HIGH - T_LOW は 2×T_HYST より大きくする";
  }
  return nullptr;
}

// NVS からしきい値を読む。無いときや不正なときは初期値
void loadLimits() {
  float h = TEMP_HIGH_DEFAULT, l = TEMP_LOW_DEFAULT, c = TEMP_CRIT_DEFAULT;
  if (prefs.begin(PREF_NAMESPACE, true)) {   // 読み取り専用
    h = prefs.getFloat("high", TEMP_HIGH_DEFAULT);
    l = prefs.getFloat("low",  TEMP_LOW_DEFAULT);
    c = prefs.getFloat("crit", TEMP_CRIT_DEFAULT);
    prefs.end();
  }
  if (!isfinite(h) || !isfinite(l) || !isfinite(c) || checkLimits(h, l, c) != nullptr) {
    Serial.println("保存値が不正なため初期値を使う");
    h = TEMP_HIGH_DEFAULT;
    l = TEMP_LOW_DEFAULT;
    c = TEMP_CRIT_DEFAULT;
  }
  limitHigh = h;
  limitLow  = l;
  limitCrit = c;
}

// NVS にしきい値を保存
bool saveLimits() {
  if (!prefs.begin(PREF_NAMESPACE, false)) return false;
  bool ok = prefs.putFloat("high", limitHigh) > 0 &&
            prefs.putFloat("low",  limitLow)  > 0 &&
            prefs.putFloat("crit", limitCrit) > 0;
  prefs.end();
  return ok;
}

void printHelp() {
  Serial.println("コマンド一覧");
  Serial.println("  HIGH <℃>  T_HIGH を変更（例: HIGH 32.5）");
  Serial.println("  LOW <℃>   T_LOW を変更（例: LOW 5）");
  Serial.println("  CRIT <℃>  T_CRIT を変更（例: CRIT 45）");
  Serial.println("  SHOW      現在の値を表示");
  Serial.println("  HELP / ?  この一覧");
  Serial.println("  範囲 -55〜150℃、0.0625℃ 単位に丸める。T_LOW < T_HIGH < T_CRIT");
}

// HIGH / LOW / CRIT の処理。arg は数値の文字列
void setLimitCommand(const char *name, uint8_t reg, float &target, const char *arg) {
  if (*arg == '\0') {
    Serial.printf("エラー: 値が無い（例: %s 30）\n", name);
    return;
  }
  char *end;
  float v = strtof(arg, &end);
  while (isspace((unsigned char)*end)) end++;
  if (end == arg || *end != '\0' || !isfinite(v)) {
    Serial.printf("エラー: 数値でない (%s)\n", arg);
    return;
  }
  v = roundToStep(v);

  // 変更後の組み合わせで確認
  float h = limitHigh, l = limitLow, c = limitCrit;
  if (&target == &limitHigh) h = v;
  else if (&target == &limitLow) l = v;
  else c = v;
  const char *err = checkLimits(h, l, c);
  if (err != nullptr) {
    Serial.printf("エラー: %s（書き込まない）\n", err);
    return;
  }

  if (!writeReg16(reg, tempToReg(v))) {
    Serial.printf("エラー: %s の書き込み失敗\n", name);
    return;
  }
  target = v;
  if (!saveLimits()) {
    Serial.println("警告: NVS への保存失敗（LM92 には設定済み）");
  }
  Serial.println("OK");
  printLimits();
}

// 1 行分のコマンドを処理
void handleCommand(char *line) {
  // 前後の空白を除く
  while (isspace((unsigned char)*line)) line++;
  size_t n = strlen(line);
  while (n > 0 && isspace((unsigned char)line[n - 1])) line[--n] = '\0';
  if (n == 0) return;   // 空行（CRLF の LF など）は無視

  // コマンドと引数に分ける
  char *arg = line;
  while (*arg != '\0' && !isspace((unsigned char)*arg)) arg++;
  if (*arg != '\0') {
    *arg++ = '\0';
    while (isspace((unsigned char)*arg)) arg++;
  }

  if (strcasecmp(line, "HIGH") == 0) {
    setLimitCommand("T_HIGH", REG_T_HIGH, limitHigh, arg);
  } else if (strcasecmp(line, "LOW") == 0) {
    setLimitCommand("T_LOW", REG_T_LOW, limitLow, arg);
  } else if (strcasecmp(line, "CRIT") == 0) {
    setLimitCommand("T_CRIT", REG_T_CRIT, limitCrit, arg);
  } else if (strcasecmp(line, "SHOW") == 0) {
    printLimits();
  } else if (strcasecmp(line, "HELP") == 0 || strcmp(line, "?") == 0) {
    printHelp();
  } else {
    Serial.println("不明なコマンド（HELP で一覧）");
  }
}

// シリアル受信（ノンブロッキング）。改行（CR / LF）で 1 行を処理
void pollSerial() {
  while (Serial.available() > 0) {
    char ch = (char)Serial.read();
    if (ch == '\r' || ch == '\n') {
      if (cmdOverflow) {
        Serial.printf("エラー: 1 行が長すぎる（%u 文字まで）\n", (unsigned)(CMD_BUF_SIZE - 1));
        cmdOverflow = false;
      } else {
        cmdBuf[cmdLen] = '\0';
        handleCommand(cmdBuf);
      }
      cmdLen = 0;
    } else if (cmdOverflow) {
      // 改行まで捨てる
    } else if (cmdLen < CMD_BUF_SIZE - 1) {
      cmdBuf[cmdLen++] = ch;
    } else {
      cmdOverflow = true;
      cmdLen = 0;
    }
  }
}

// INT / T_CRIT_A を読む。T_CRIT_A は変化したらシリアルに出す
// INT は読むたびに解除されて毎回変化するため、ログは出さない
void updateLm92Pins(bool force) {
  intActive = (digitalRead(PIN_INT) == LOW);
  bool c = (digitalRead(PIN_T_CRIT_A) == LOW);
  if (force || c != critActive) {
    critActive = c;
    Serial.printf("T_CRIT_A: %s\n", c ? "ON" : "OFF");
  }
}

// 警報LED（GPIO17）の制御。状態から毎ループ決める
// 優先順位: 読み取りエラー > CRIT（T_CRIT_A ピンか CRIT フラグ）> HIGH/LOW フラグ > 消灯
void updateAlarmLed(unsigned long now) {
  AlarmMode mode;
  if (errorCount >= ERROR_COUNT_LIMIT)  mode = ALARM_ERROR_BLINK;
  else if (critActive || statusCrit)    mode = ALARM_CRIT_BLINK;
  else if (statusHigh || statusLow)     mode = ALARM_ON;
  else                                  mode = ALARM_OFF;

  if (mode != alarmMode) {
    // 動作が変わったら点滅を点灯から始める
    alarmMode   = mode;
    blinkState  = true;
    lastBlinkMs = now;
    setLed(LED_ALARM, mode != ALARM_OFF);
    return;
  }

  if (mode == ALARM_ERROR_BLINK || mode == ALARM_CRIT_BLINK) {
    unsigned long interval = (mode == ALARM_ERROR_BLINK) ? ERROR_BLINK_MS : CRIT_BLINK_MS;
    if (now - lastBlinkMs >= interval) {
      lastBlinkMs = now;
      blinkState = !blinkState;
      setLed(LED_ALARM, blinkState);
    }
  }
}

void setup() {
  Serial.begin(115200);
  delay(100);

  ledcAttach(LED_STATUS, LED_PWM_FREQ, LED_PWM_BITS);
  ledcAttach(LED_ALARM, LED_PWM_FREQ, LED_PWM_BITS);
  setLed(LED_STATUS, false);
  setLed(LED_ALARM, false);

  pinMode(PIN_INT, INPUT_PULLUP);
  pinMode(PIN_T_CRIT_A, INPUT_PULLUP);

  Wire.begin(PIN_SDA, PIN_SCL, 100000);

  Serial.println("Project12: LM92 温度測定");

  // Manufacturer ID の確認
  uint16_t id;
  if (!readReg16(REG_MANUF_ID, id)) {
    Serial.println("LM92が見つからない");
  } else if (id == LM92_MANUF_ID) {
    Serial.printf("LM92 OK (ID=0x%04X)\n", id);
  } else {
    Serial.printf("警告: Manufacturer ID が違う (0x%04X)\n", id);
  }

  loadLimits();
  setupLimits();
  Serial.println("HELP でコマンド一覧");

  delay(1);                // プルアップが効くのを待つ
  updateLm92Pins(true);    // 初期状態を 1 回出す

  lastMeasureMs = millis() - MEASURE_INTERVAL_MS;  // 最初の測定をすぐ行う
}

void loop() {
  unsigned long now = millis();

  // シリアルコマンド
  pollSerial();

  // INT / T_CRIT_A のポーリング
  updateLm92Pins(false);

  // MEASURE_INTERVAL_MS ごとに測定
  if (now - lastMeasureMs >= MEASURE_INTERVAL_MS) {
    lastMeasureMs = now;
    // INT は読み取りで解除されるので、読む直前のピン状態を参考として表示する
    bool intBefore = (digitalRead(PIN_INT) == LOW);
    float t;
    uint8_t flags;
    if (readTemperature(t, flags)) {
      errorCount = 0;
      updateStatusFlags(flags);
      Serial.printf("Temp: %.2f C  HIGH=%d LOW=%d CRIT=%d  INT=%d T_CRIT_A=%d\n", t,
                    statusHigh ? 1 : 0, statusLow ? 1 : 0, statusCrit ? 1 : 0,
                    intBefore ? 1 : 0, critActive ? 1 : 0);

      // 状態LEDを 50ms 点灯
      setLed(LED_STATUS, true);
      statusLedOn = true;
      statusOnMs = now;
    } else {
      if (errorCount < ERROR_COUNT_LIMIT) errorCount++;
      Serial.printf("LM92 読み取り失敗 (%d回連続)\n", errorCount);
    }
  }

  // 状態LEDの消灯
  if (statusLedOn && now - statusOnMs >= STATUS_ON_MS) {
    setLed(LED_STATUS, false);
    statusLedOn = false;
  }

  // 警報LED
  updateAlarmLed(now);
}
