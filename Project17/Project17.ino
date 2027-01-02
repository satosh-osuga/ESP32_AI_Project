// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT

// ESP32-S3 の内蔵温度センサーの値を、小型カラーOLED（96x64、SSD1332）に右に傾いた7セグメント風の数字で表示する。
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
const int OLED_DEAD_ROW = 33;          // このパネルは33行目が光らない。セグメントのすき間に入れて隠す
const int OLED_BRIGHTNESS_PERCENT = 50;
const float OLED_GAMMA = 2.2f;

const int SAMPLES = 10;                // 1秒分の測定の回数
const uint32_t SAMPLE_MS = 100;        // 測る間隔。SAMPLES 回で1秒
const int AVERAGE_SECONDS = 20;        // 表示するのは、直近のこの秒数の平均

// ---------- 表示の配置（座標は両端を含む） ----------
struct Rect { uint8_t x0, y0, x1, y1; };
struct Shape { int width, height, thickness, center, half, top; };  // center は中央の横棒の行、half はその太さの半分
struct Digits { uint8_t d[3]; };       // 各桁の PATTERNS の番号。構造体は、自動で作られる関数宣言より前に置く

const uint32_t COLOR_ON = 0x87CEEB;    // スカイブルー
const uint32_t COLOR_OFF = 0x303030;   // 消灯したセグメント
constexpr int DIGIT_X[3] = { 4, 29, 62 };  // 桁の左端（傾ける前）
// 整数の桁と、小数の桁（°C の下に置く）。光らない行は、整数の桁では中央の横棒のすぐ上のすき間に入れ、小数の桁はその下に置く
constexpr Shape SHAPES[2] = { { 22, 55, 6, 28, 3, 9 }, { 15, 30, 4, 15, 2, 34 } };
// いつも点灯する部分（傾ける前）
constexpr Rect FIXED_PARTS[] = {
  { 55, 59, 59, 63 },  // 小数点
  // °
  { 63, 9, 66, 9 }, { 62, 10, 67, 10 }, { 62, 11, 63, 12 }, { 66, 11, 67, 12 }, { 62, 13, 67, 13 }, { 63, 14, 66, 14 },
  // C
  { 71, 9, 74, 9 }, { 70, 10, 76, 10 }, { 69, 11, 71, 11 }, { 75, 11, 76, 11 }, { 69, 12, 70, 17 },
  { 69, 18, 71, 18 }, { 75, 18, 76, 18 }, { 70, 19, 76, 19 }, { 71, 20, 75, 20 }
};

// 右への傾き：y の行を右へずらすドット数
constexpr int slant(int y) { return (OLED_HEIGHT - 1 - y) / 6; }

// 桁の左上から (u, v) の画素が入るセグメント（0〜6 = a〜g、すき間は -1）。端からの距離を比べて、角を斜めに切る
constexpr int seg(int u, int v, const Shape& s) {
  const bool upper = v < s.center;
  const int side = u < s.width - 1 - u ? u : s.width - 1 - u;  // 左右の近い方の端から
  const int bottom = s.height - 1 - v;
  const int middle = upper ? s.center - v : v - s.center;
  const int y = s.top + v;
  if (y == OLED_DEAD_ROW) return -1;
  if (v < s.thickness && side > v) return 0;
  if (bottom < s.thickness && side > bottom) return 3;
  if (middle <= s.half && side > middle + 1) return 6;
  if (side >= s.thickness || side >= (upper ? v : bottom) || (middle <= side && middle <= s.half + 1)) return -1;
  if (upper && s.top < OLED_DEAD_ROW && y > OLED_DEAD_ROW) return -1;  // 整数の桁の b と f は、光らない行の上で終わる
  return u == side ? (upper ? 5 : 4) : (upper ? 1 : 2);
}

constexpr bool rowFits(int x1, int y) { return x1 + slant(y) < OLED_WIDTH && y < OLED_HEIGHT && y != OLED_DEAD_ROW; }
constexpr bool layoutFits() {
  for (int i = 0; i < 3; i++) {
    const Shape& s = SHAPES[i == 2];
    for (int v = 0; v < s.height; v++) for (int u = 0; u < s.width; u++) if (seg(u, v, s) >= 0 && !rowFits(DIGIT_X[i] + u, s.top + v)) return false;
  }
  for (const Rect& r : FIXED_PARTS) for (int y = r.y0; y <= r.y1; y++) if (!rowFits(r.x1, y)) return false;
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

// 横線を、傾きの分だけ右にずらして描く
static void drawRow(int x0, int x1, int y, uint32_t rgb) {
  oledFillRect(x0 + slant(y), y, x1 + slant(y), y, rgb);
}

// 変わったセグメントだけを、行ごとの横線で送る
static void drawDigits(const Digits& digits) {
  static int drawn[3] = { -1, -1, -1 };  // 描いてある PATTERNS の値（-1 はまだ描いていない）
  for (int i = 0; i < 3; i++) {
    const int pattern = PATTERNS[digits.d[i]];
    const int changed = drawn[i] < 0 ? 127 : drawn[i] ^ pattern;
    drawn[i] = pattern;
    if (!changed) continue;
    const Shape& s = SHAPES[i == 2];
    for (int v = 0; v < s.height; v++) {
      for (int u = 0; u < s.width;) {
        const int start = u, k = seg(u, v, s);
        while (++u < s.width && seg(u, v, s) == k) {}
        if (k >= 0 && changed >> k & 1) drawRow(DIGIT_X[i] + start, DIGIT_X[i] + u - 1, s.top + v, pattern >> k & 1 ? COLOR_ON : COLOR_OFF);
      }
    }
  }
}

// 1秒分の値を加えて、直近 AVERAGE_SECONDS 個（たまるまでは、たまった分）の平均を返す。NaN なら、ためた値を捨てる
static float movingAverage(float celsius) {
  static float values[AVERAGE_SECONDS];
  static int count = 0;  // 加えた数
  if (isnan(celsius)) {
    count = 0;
    return NAN;
  }
  values[count++ % AVERAGE_SECONDS] = celsius;
  const int n = min(count, AVERAGE_SECONDS);
  float sum = 0;  // 誤差がたまらないように、毎回足し直す
  for (int i = 0; i < n; i++) sum += values[i];
  return sum / n;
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
  for (const Rect& r : FIXED_PARTS) for (int y = r.y0; y <= r.y1; y++) drawRow(r.x0, r.x1, y, COLOR_ON);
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
  const int tenths = toTenths(movingAverage(sum / SAMPLES));
  drawDigits(toDigits(tenths));
  if (tenths == TENTHS_NONE) Serial.println("Temp: --.- C");
  else Serial.printf("Temp: %.1f C\n", tenths / 10.0);
}
