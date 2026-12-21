// Project12: LM92CIM 温度測定（ESP32 DevKit / ESP32-WROOM-32）
//
// 配線
//   LM92CIM  SDA  -> GPIO21（プルアップ抵抗 3.3V）
//   LM92CIM  SCL  -> GPIO22（プルアップ抵抗 3.3V）
//   LM92CIM  A0/A1 -> GND（I2Cアドレス 0x48）
//   LM92CIM  VCC -> 3.3V、GND -> GND
//   GPIO16 -> 抵抗 -> LED(状態) -> GND（測定成功ごとに 50ms 点灯）
//   GPIO17 -> 抵抗 -> LED(警報) -> GND（高温で点灯、読み取りエラーで点滅）
//   LED は 2 つとも PWM で減光（明るさは LED_BRIGHTNESS）

#include <Wire.h>

// ピン
const int PIN_SDA    = 21;
const int PIN_SCL    = 22;
const int LED_STATUS = 16;
const int LED_ALARM  = 17;

// LED の明るさ（PWM）
const uint8_t  LED_BRIGHTNESS = 20;     // 0〜255、2 つの LED 共通
const uint32_t LED_PWM_FREQ   = 5000;   // Hz
const uint8_t  LED_PWM_BITS   = 8;      // 分解能

// LM92
const uint8_t  LM92_ADDR      = 0x48;   // A0/A1=GND
const uint8_t  REG_TEMP       = 0x00;   // 温度レジスタ
const uint8_t  REG_MANUF_ID   = 0x07;   // Manufacturer ID レジスタ
const uint16_t LM92_MANUF_ID  = 0x8001;

// 動作設定
const unsigned long MEASURE_INTERVAL_MS = 1000;  // 測定周期
const unsigned long STATUS_ON_MS        = 50;    // 状態LEDの点灯時間
const unsigned long ERROR_BLINK_MS      = 250;   // エラー時の点滅間隔
const int   ERROR_COUNT_LIMIT = 3;               // 連続失敗でエラー表示
const float TEMP_ALARM_C      = 30.0f;           // 警報温度
const float TEMP_HYST_C       = 0.5f;            // ヒステリシス

// 状態
unsigned long lastMeasureMs  = 0;
unsigned long statusOnMs     = 0;
bool          statusLedOn    = false;
unsigned long lastBlinkMs    = 0;
bool          blinkState     = false;
int           errorCount     = 0;
bool          alarmOn        = false;

// LED の点灯/消灯（PWM で減光）
void setLed(int pin, bool on) {
  ledcWrite(pin, on ? LED_BRIGHTNESS : 0);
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

// 温度を読む（℃）。失敗なら false
bool readTemperature(float &tempC) {
  uint16_t v;
  if (!readReg16(REG_TEMP, v)) return false;
  int16_t raw = (int16_t)v;
  tempC = (raw >> 3) * 0.0625f;  // 下位3ビットはステータス。算術シフトで符号保持
  return true;
}

void setup() {
  Serial.begin(115200);
  delay(100);

  ledcAttach(LED_STATUS, LED_PWM_FREQ, LED_PWM_BITS);
  ledcAttach(LED_ALARM, LED_PWM_FREQ, LED_PWM_BITS);
  setLed(LED_STATUS, false);
  setLed(LED_ALARM, false);

  Wire.begin(PIN_SDA, PIN_SCL, 100000);

  Serial.println("Project12: LM92 温度測定");

  // Manufacturer ID の確認
  uint16_t id;
  Wire.beginTransmission(LM92_ADDR);
  Wire.write(REG_MANUF_ID);
  if (Wire.endTransmission(false) != 0) {
    Serial.println("LM92が見つからない");
  } else if (Wire.requestFrom(LM92_ADDR, (uint8_t)2) != 2) {
    Serial.println("LM92が見つからない");
  } else {
    id = ((uint16_t)Wire.read() << 8);
    id |= Wire.read();
    if (id == LM92_MANUF_ID) {
      Serial.printf("LM92 OK (ID=0x%04X)\n", id);
    } else {
      Serial.printf("警告: Manufacturer ID が違う (0x%04X)\n", id);
    }
  }

  lastMeasureMs = millis() - MEASURE_INTERVAL_MS;  // 最初の測定をすぐ行う
}

void loop() {
  unsigned long now = millis();

  // 1秒ごとに測定
  if (now - lastMeasureMs >= MEASURE_INTERVAL_MS) {
    lastMeasureMs = now;
    float t;
    if (readTemperature(t)) {
      errorCount = 0;
      Serial.printf("Temp: %.2f C\n", t);

      // 状態LEDを 50ms 点灯
      setLed(LED_STATUS, true);
      statusLedOn = true;
      statusOnMs = now;

      // 警報（ヒステリシス）
      if (!alarmOn && t >= TEMP_ALARM_C) {
        alarmOn = true;
      } else if (alarmOn && t < TEMP_ALARM_C - TEMP_HYST_C) {
        alarmOn = false;
      }
      setLed(LED_ALARM, alarmOn);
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

  // 連続失敗時は警報LEDを点滅
  if (errorCount >= ERROR_COUNT_LIMIT) {
    if (now - lastBlinkMs >= ERROR_BLINK_MS) {
      lastBlinkMs = now;
      blinkState = !blinkState;
      setLed(LED_ALARM, blinkState);
    }
  }
}
