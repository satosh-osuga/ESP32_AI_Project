// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT

// ESP32-S3 の内蔵温度センサーの値を、小型カラーOLED（96x64、SSD1332）に7セグメント風の数字で表示する。
// 測るのはチップの内部の温度で、室温ではない。回路は Project4 と同じ（WiFi、ファイル、スイッチは使わない）。
//
// 配線（OLED → ESP32-S3 DevKit N16R8）
//   RES → GPIO8、DC → GPIO9、CS → GPIO10、MOSI → GPIO11、CLK → GPIO12
// 起動時に消す LED：WS2812（GPIO48）、GPIO1 と GPIO2（LOW で点灯）

#include <Arduino.h>
#include <SPI.h>

const int OLED_RES_PIN = 8;
const int OLED_DC_PIN = 9;
const int OLED_CS_PIN = 10;
const int OLED_MOSI_PIN = 11;
const int OLED_CLK_PIN = 12;
const uint8_t RGB_LED_PIN = 48;
const uint8_t LED_PINS[] = { 1, 2 };

const uint32_t OLED_SPI_HZ = 4000000;  // SSD1332 のクロック周期は 250ns 以上
const int OLED_WIDTH = 96;
const int OLED_HEIGHT = 64;
const int OLED_DEAD_ROW = 33;          // このパネルは33行目が光らない。縦のセグメントと中央の横棒のすき間に入れて隠す
const int OLED_BRIGHTNESS_PERCENT = 50;
const float OLED_GAMMA = 2.2f;

const int SAMPLES = 10;                // 平均する回数
const uint32_t SAMPLE_MS = 100;        // 測る間隔。SAMPLES 回で1秒

// ---------- 表示の配置（座標は両端を含む） ----------
struct Rect { uint8_t x0, y0, x1, y1; };
struct Digits { uint8_t d[3]; };      // 各桁の PATTERNS の番号。自動で作られる関数宣言より前に置く

const uint32_t COLOR_ON = 0x87CEEB;    // スカイブルー
const uint32_t COLOR_OFF = 0x303030;   // 消灯したセグメント
const int THICKNESS = 5;               // セグメントの太さ
constexpr int DIGIT_X[3] = { 1, 24, 55 };  // 桁の左端
// セグメント a b c d e f g を囲む四角（x は桁の左端から）
constexpr Rect SEGMENTS[7] = {
  { 4, 9, 15, 13 }, { 15, 13, 19, 32 }, { 15, 40, 19, 59 }, { 4, 59, 15, 63 }, { 0, 40, 4, 59 }, { 0, 13, 4, 32 }, { 4, 34, 15, 38 }
};
// いつも点灯する部分
constexpr Rect FIXED_PARTS[] = {
  { 47, 59, 51, 63 },                                                        // 小数点
  { 78, 9, 83, 10 }, { 78, 13, 83, 14 }, { 78, 11, 79, 12 }, { 82, 11, 83, 12 },  // °
  { 86, 9, 94, 10 }, { 86, 23, 94, 24 }, { 86, 11, 87, 22 }                     // C
};

constexpr bool rectFits(const Rect& r, int x) {
  return r.x0 <= r.x1 && r.y0 <= r.y1 && x + r.x1 < OLED_WIDTH && r.y1 < OLED_HEIGHT && (r.y1 < OLED_DEAD_ROW || r.y0 > OLED_DEAD_ROW);
}
constexpr bool layoutFits() {
  for (int x : DIGIT_X) for (const Rect& r : SEGMENTS) if (!rectFits(r, x)) return false;
  for (const Rect& r : FIXED_PARTS) if (!rectFits(r, 0)) return false;
  return true;
}
static_assert(layoutFits(), "Layout is off the screen or on the dead row");

// ---------- 温度 → 桁 ----------
const int TENTHS_NONE = -1000;         // 読み取り失敗
const uint8_t DASH = 10, BLANK = 11;
// ビット0〜6 = a(上) b(右上) c(右下) d(下) e(左下) f(左上) g(中)。並びは 0〜9、DASH、BLANK
constexpr uint8_t PATTERNS[] = { 63, 6, 91, 79, 102, 109, 125, 7, 127, 111, 64, 0 };

// 四捨五入した 0.1℃ 単位の整数（-9.9〜99.9℃ に収める）
constexpr int toTenths(float celsius) {
  if (celsius != celsius) return TENTHS_NONE;  // NaN
  if (celsius <= -9.9f) return -99;
  if (celsius >= 99.9f) return 999;
  return (int)(celsius * 10 + (celsius < 0 ? -0.5f : 0.5f));
}

constexpr Digits toDigits(int tenths) {
  if (tenths == TENTHS_NONE) return { { DASH, DASH, DASH } };
  const int n = tenths < 0 ? -tenths : tenths;
  return { { tenths < 0 ? DASH : n < 100 ? BLANK : (uint8_t)(n / 100), (uint8_t)(n / 10 % 10), (uint8_t)(n % 10) } };
}

constexpr bool shows(float celsius, int d0, int d1, int d2) {
  const Digits digits = toDigits(toTenths(celsius));
  return digits.d[0] == d0 && digits.d[1] == d1 && digits.d[2] == d2;
}
static_assert(shows(45.3f, 4, 5, 3));
static_assert(shows(5.0f, BLANK, 5, 0));
static_assert(shows(-3.2f, DASH, 3, 2));
static_assert(shows(-0.04f, BLANK, 0, 0));
static_assert(shows(9.96f, 1, 0, 0));
static_assert(shows(120, 9, 9, 9));
static_assert(shows(-20, DASH, 9, 9));
static_assert(shows(NAN, DASH, DASH, DASH));

// ---------- OLED（Project4 の Oled.h から） ----------
// 初期化コマンド（コントラストは明るさに合わせて別に送る）
static const uint8_t OLED_INIT[] = {
  0xAE,                         // 表示OFF
  0x15, 0, OLED_WIDTH - 1,      // 列の範囲
  0x75, 0, OLED_HEIGHT - 1,     // 行の範囲
  0xA0, 0x70,                   // 向きとデータ形式（65k色）
  0xA1, 0x00,                   // 表示開始行
  0xA2, 0x00,                   // 表示オフセット
  0xA4,                         // 通常表示
  0xA8, 0x3F,                   // マルチプレックス比（64）
  0xAD, 0x8F,                   // 外部VCC
  0xB0, 0x1A,                   // 省電力モード
  0xB1, 0x74,                   // フェーズ1・2の期間
  0xB3, 0xD0,                   // 表示クロック
  0x8A, 0x81, 0x8B, 0x82, 0x8C, 0x83,  // 2回目のプリチャージ（A・B・C）
  0xBB, 0x3E,                   // プリチャージ電圧
  0xBE, 0x3E,                   // VCOMH
  0x87, 0x0F,                   // 全体の電流
  0x26, 0x01                    // 四角形の塗りつぶしを有効にする（oledFillRect() に必要）
};

static SPIClass oledSpi(FSPI);
static uint8_t oledGammaTable[256];  // 0〜255 の色の値 → OLED に送る 0〜63

// コマンドを送る（引数もコマンドと同じく DC=LOW）
static void oledCommand(const uint8_t* data, size_t size) {
  digitalWrite(OLED_CS_PIN, LOW);
  oledSpi.writeBytes(data, size);
  digitalWrite(OLED_CS_PIN, HIGH);
}

// 四角形を塗りつぶす。色は 0xRRGGBB で、ガンマ補正した6ビットの値を青・緑・赤の順に送る
static void oledFillRect(int x0, int y0, int x1, int y1, uint32_t rgb) {
  const uint8_t r = oledGammaTable[(rgb >> 16) & 0xFF], g = oledGammaTable[(rgb >> 8) & 0xFF], b = oledGammaTable[rgb & 0xFF];
  const uint8_t command[] = { 0x22, (uint8_t)x0, (uint8_t)y0, (uint8_t)x1, (uint8_t)y1, b, g, r, b, g, r };
  oledCommand(command, sizeof(command));
  delayMicroseconds(100);  // 塗りつぶしが終わるのを待つ（画面全体は oledClear() でさらに待つ）
}

static void oledClear() {
  oledFillRect(0, 0, OLED_WIDTH - 1, OLED_HEIGHT - 1, 0);
  delay(10);  // 塗りつぶしが終わるのを待つ
}

static void oledInitPanel() {
  digitalWrite(OLED_RES_PIN, LOW);
  delay(10);
  digitalWrite(OLED_RES_PIN, HIGH);
  delay(2);
  oledCommand(OLED_INIT, sizeof(OLED_INIT));
  // メーカーの PDF のコントラスト（A・B・C とも 0x80）を 100% とする
  const uint8_t level = (0x80 * OLED_BRIGHTNESS_PERCENT + 50) / 100;
  const uint8_t contrast[] = { 0x81, level, 0x82, level, 0x83, level };
  oledCommand(contrast, sizeof(contrast));
  oledClear();
}

// 変わったセグメントだけを送る
static void drawDigits(const Digits& digits) {
  static uint32_t drawn[3][7];  // 描いてある色
  for (int i = 0; i < 3; i++) {
    for (int k = 0; k < 7; k++) {
      const uint32_t color = PATTERNS[digits.d[i]] >> k & 1 ? COLOR_ON : COLOR_OFF;
      if (color == drawn[i][k]) continue;
      drawn[i][k] = color;
      const Rect& s = SEGMENTS[k];
      const int x0 = DIGIT_X[i] + s.x0, x1 = DIGIT_X[i] + s.x1;
      for (int d = 0; d < THICKNESS; d++) {
        const int cut = d == 0 || d == THICKNESS - 1 ? 1 : 0;  // 外側の線だけ短くして、両端を斜めにする
        if (x1 - x0 < s.y1 - s.y0) oledFillRect(x0 + d, s.y0 + cut, x0 + d, s.y1 - cut, color);
        else oledFillRect(x0 + cut, s.y0 + d, x1 - cut, s.y0 + d, color);
      }
    }
  }
}

void setup() {
  Serial.begin(115200);
  // WS2812 はリセットしても最後の色を保つので、前に書き込んだ Project4 の点灯が残らないように消す
  rgbLedWrite(RGB_LED_PIN, 0, 0, 0);
  for (uint8_t pin : LED_PINS) {
    pinMode(pin, OUTPUT);
    digitalWrite(pin, HIGH);
  }

  pinMode(OLED_RES_PIN, OUTPUT);
  pinMode(OLED_DC_PIN, OUTPUT);
  pinMode(OLED_CS_PIN, OUTPUT);
  digitalWrite(OLED_CS_PIN, HIGH);
  digitalWrite(OLED_DC_PIN, LOW);  // コマンドだけを送るので、ずっと LOW
  // OLED の明るさは値にほぼ比例するので、sRGB の色のままだと薄く見える
  for (int i = 0; i < 256; i++) oledGammaTable[i] = (uint8_t)lroundf(63.0f * powf(i / 255.0f, OLED_GAMMA));
  if (!oledSpi.begin(OLED_CLK_PIN, -1, OLED_MOSI_PIN, -1)) Serial.println("OLED SPI initialization failed");
  oledSpi.setFrequency(OLED_SPI_HZ);  // モード0・MSBファーストは begin() の初期値
  oledInitPanel();
  for (const Rect& r : FIXED_PARTS) oledFillRect(r.x0, r.y0, r.x1, r.y1, COLOR_ON);
  drawDigits(toDigits(TENTHS_NONE));  // 最初の測定が終わるまで
  const uint8_t on = 0xAF;
  oledCommand(&on, 1);
}

void loop() {
  float sum = 0;  // どれかが NaN なら、合計も NaN になる
  for (int i = 0; i < SAMPLES; i++) {
    sum += temperatureRead();
    delay(SAMPLE_MS);
  }
  const int tenths = toTenths(sum / SAMPLES);
  drawDigits(toDigits(tenths));
  if (tenths == TENTHS_NONE) Serial.println("Temp: --.- C");
  else Serial.printf("Temp: %.1f C\n", tenths / 10.0);
}
