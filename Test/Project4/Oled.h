// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef OLED_H
#define OLED_H

// 小型カラーOLED（96x64、SSD1332、書き込み専用のSPI）に、曲名（上の行）と10本のスペクトラムを表示する。音量を変えた直後は音量の棒グラフ、
// 一時停止中は PAUSE を、スリープの前は SLEEP を、スペクトラムに重ねた枠の中に出す。曲名は日本語フォント（TitleFont12.h）、PAUSE と SLEEP は Font5x7.h。
// 次の曲のスイッチの長押し（Buttons.h）で、時刻の画面（上段に7セグメント風の HH:MM、下段に左右の音の大きさの横のバー）に切り替わる。
// 時刻の画面で出す枠は音量と SLEEP だけで、出ている間は下段のバーを消す。
// FFT はしない（WS2812 のタスクが求めたバーを spectrumWebRead() で、左右の大きさを spectrumLevelsRead() で読むだけ）。
// SPI を使うのは oledTask だけ。OLED からの応答は待たないので、つながっていなくても動作は変わらない。

#include <Arduino.h>
#include <SPI.h>
#include <algorithm>
#include "config.h"
#include "Player.h"
#include "Spectrum.h"
#include "Buttons.h"
#include "Font5x7.h"
#include "TitleFont12.h"

const uint32_t OLED_SPI_HZ = 4000000;          // SSD1332 のクロック周期は 250ns 以上
const uint32_t OLED_FRAME_MS = 33;             // 約30fps
const uint32_t OLED_TASK_STACK = 4096;
const UBaseType_t OLED_TASK_PRIORITY = 1;      // 音声(6)・再生(5)・スイッチ(6)より低い

const int OLED_WIDTH = 96;
const int OLED_HEIGHT = 64;
const int OLED_BARS = 10;                      // spectrumWebRead() の隣り合う2本を1本にする
const int OLED_BAR_WIDTH = 7;
const int OLED_BAR_PITCH = OLED_BAR_WIDTH + 2;
const int OLED_BLOCK_HEIGHT = 3;
const int OLED_BLOCK_PITCH = OLED_BLOCK_HEIGHT + 1;
const int OLED_ROWS = 10;
const int OLED_BARS_BOTTOM = 60;               // 一番下の段の下端
const int OLED_DEAD_ROW = 33;                  // このパネルは33行目が光らない。ブロックのすき間に入れて隠す（良品のパネルでも、このままでよい）
const int OLED_LEFT = (OLED_WIDTH - (OLED_BARS * OLED_BAR_PITCH - 2)) / 2;
static_assert(OLED_BARS * 2 == SPECTRUM_WEB_BARS, "OLED bars do not match the spectrum");
static_assert((OLED_BARS_BOTTOM - OLED_DEAD_ROW) % OLED_BLOCK_PITCH >= OLED_BLOCK_HEIGHT, "OLED dead row is not in a gap");

// 曲名。文字と枠の色は灰色だけ
const size_t OLED_TITLE_MAX = 256;             // 曲名の最大の文字数（超えた分は表示しない）
const int OLED_TITLE_Y = 4;                    // 画面の上端と最上段のブロックの中央
static_assert(OLED_TITLE_Y + TITLE_FONT_ROWS <= OLED_BARS_BOTTOM - (OLED_ROWS - 1) * OLED_BLOCK_PITCH - OLED_BLOCK_HEIGHT + 1, "OLED title overlaps the top block");
const uint8_t OLED_TITLE_GREY = 0xE0;
const int OLED_TITLE_GAP = 24;                 // 流れる曲名の、終わりと次の頭の間隔
const unsigned long OLED_TITLE_HOLD_MS = 2000; // 曲名の頭で止まる時間
const unsigned long OLED_TITLE_READ_MS = 500;  // 曲が変わったかを調べる間隔

// 音量と PAUSE・SLEEP の枠。スペクトラムに重ねる。端はブロックのすき間に置き、光らない行を避ける
const int OLED_BOX_X0 = 12, OLED_BOX_X1 = 83;  // 両端を含む
const int OLED_BOX_Y0 = 37, OLED_BOX_Y1 = 57;
const int OLED_BOX_WIDTH = OLED_BOX_X1 - OLED_BOX_X0 + 1;
const int OLED_BOX_HEIGHT = OLED_BOX_Y1 - OLED_BOX_Y0 + 1;
const int OLED_BOX_RADIUS = 4;                 // 角の丸み
static_assert((OLED_BOX_X0 - OLED_LEFT) % OLED_BAR_PITCH >= OLED_BAR_WIDTH && (OLED_BOX_X1 - OLED_LEFT) % OLED_BAR_PITCH >= OLED_BAR_WIDTH, "OLED box side is not in a gap");
static_assert((OLED_BARS_BOTTOM - OLED_BOX_Y0) % OLED_BLOCK_PITCH >= OLED_BLOCK_HEIGHT && (OLED_BARS_BOTTOM - OLED_BOX_Y1) % OLED_BLOCK_PITCH >= OLED_BLOCK_HEIGHT, "OLED box top or bottom is not in a gap");
static_assert(OLED_DEAD_ROW < OLED_BOX_Y0 || OLED_DEAD_ROW > OLED_BOX_Y1, "OLED dead row is in the box");
const uint8_t OLED_BOX_GREY = 0x80;
const uint8_t OLED_BOX_TEXT_GREY = 0xE0;       // PAUSE と SLEEP の文字
const uint8_t OLED_VOLUME_GREY = 0xE0;
const uint8_t OLED_VOLUME_OFF_GREY = 0x48;     // 音量の、点いていないブロック
const int OLED_VOLUME_BLOCKS = 20;             // 1ブロックが 5%（スイッチの1回分）。幅2、すき間1
const int OLED_VOLUME_PITCH = 3;
const int OLED_VOLUME_HEIGHT = 9;
const unsigned long OLED_VOLUME_SHOW_MS = 3000; // 最後に音量を変えてから、棒グラフを出しておく時間
const unsigned long OLED_SLEEP_SHOW_MS = 2000; // スリープの前に SLEEP を出しておく時間

// 時刻（7セグメント風の HH:MM）。色は Project9 と同じ
const uint32_t OLED_CLOCK_ON = 0x87CEEB;
const uint32_t OLED_CLOCK_OFF = 0x303030;      // 消灯したセグメント
const int OLED_CLOCK_DIGIT_WIDTH = 19;
const int OLED_CLOCK_GAP = 3;                  // 桁とコロンの間隔
const int OLED_CLOCK_COLON = 4;                // コロンの点の一辺
constexpr int OLED_CLOCK_COLON_Y[2] = { 7, 21 };  // コロンの点の上端
const int OLED_CLOCK_SHIFTS = 5;               // 焼き付きを減らすため、左端を時の値で 0〜4 ドットずらす
const int OLED_CLOCK_THICKNESS = 4;            // セグメントの太さ
// セグメント a b c d e f g を囲む四角（x0, y0, x1, y1。両端を含む。桁の左端と画面の上端から）
static constexpr uint8_t OLED_CLOCK_SEGMENTS[7][4] = {
  { 3, 2, 15, 5 }, { 15, 5, 18, 14 }, { 15, 17, 18, 26 }, { 3, 26, 15, 29 }, { 0, 17, 3, 26 }, { 0, 5, 3, 14 }, { 3, 14, 15, 17 }
};
static constexpr bool oledClockAvoidsRow(int row) {
  for (const auto& segment : OLED_CLOCK_SEGMENTS) if (row >= segment[1] && row <= segment[3]) return false;
  for (int y : OLED_CLOCK_COLON_Y) if (row >= y && row < y + OLED_CLOCK_COLON) return false;
  return true;
}
static_assert(oledClockAvoidsRow(OLED_DEAD_ROW), "OLED dead row is in the clock");
static_assert(4 * (OLED_CLOCK_DIGIT_WIDTH + OLED_CLOCK_GAP) + OLED_CLOCK_COLON + OLED_CLOCK_SHIFTS - 1 <= OLED_WIDTH, "OLED clock is too wide");

// 時刻の画面の下段（光らない行より下）の、左右のレベルバー。色はスペクトラムの1段分を2ブロックずつ使う
constexpr int OLED_METER_Y[2] = { 37, 51 };    // 左（L）、右（R）のバーの上端
const int OLED_METER_HEIGHT = 9;
const int OLED_METER_X = 14;
const int OLED_METER_BLOCKS = OLED_ROWS * 2;
const int OLED_METER_BLOCK_WIDTH = 3;
const int OLED_METER_PITCH = 4;
const int OLED_METER_LETTER_X = 4;             // L / R の文字（Font5x7）の左端。上端はバーの上端 + 1
const uint8_t OLED_METER_LETTER_GREY = 0xE0;
static_assert(OLED_METER_Y[0] > OLED_DEAD_ROW && OLED_METER_Y[1] >= OLED_METER_Y[0] + OLED_METER_HEIGHT && OLED_METER_Y[1] + OLED_METER_HEIGHT <= OLED_HEIGHT, "OLED meters do not fit below the dead row");
static_assert(OLED_METER_X + (OLED_METER_BLOCKS - 1) * OLED_METER_PITCH + OLED_METER_BLOCK_WIDTH <= OLED_WIDTH, "OLED meters are too wide");

// バーの動き。高さは 0〜255（全高）。Project9 の速さ（全高162画素、40ms ごとに 8 / 12画素）を、全高と更新間隔の割合でそろえた値
const int OLED_BAR_FALL = 10;                  // 1コマで下がる量
const int OLED_PEAK_FALL = 16;                 // ピークが1コマで下がる量
const unsigned long OLED_PEAK_HOLD_MS = 200;   // ピークを残す時間

// 段ごとの色（0xRRGGBB。下から順。レベルバーは左から2ブロックずつ）。Web 画面（IndexHtml.h の SPEC_COL）の20段の配色を10段にしたもの。最上段とピークは白
const uint32_t OLED_WHITE = 0xFFFFFF;
static const uint32_t OLED_ROW_COLORS[OLED_ROWS] = {
  0x1432A0, 0x345EB4, 0x548AC8, 0x75B6DC, 0x9AD3D1, 0xC6D998, 0xF2DF5E, 0xFFB645, 0xFF783B, OLED_WHITE
};

// 初期化コマンド（メーカーの PDF の OLED_Init から。0xA0 と 0x26 だけ違う。コントラストは明るさの設定に合わせて別に送る）
static const uint8_t OLED_INIT[] = {
  0xAE,                         // 表示OFF
  0x15, 0, OLED_WIDTH - 1,      // 列の範囲
  0x75, 0, OLED_HEIGHT - 1,     // 行の範囲
  0xA0, 0x70,                   // 向きとデータ形式（65k色）。PDF は 0x74 だが、そのビットは PDF の表で予約のため 0 にする（青は正しく出る）
  0xA1, 0x00,                   // 表示開始行
  0xA2, 0x00,                   // 表示オフセット
  0xA4,                         // 通常表示
  0xA8, 0x3F,                   // マルチプレックス比（64）
  0xAD, 0x8F,                   // 外部VCC
  0xB0, 0x1A,                   // 省電力モード
  0xB1, 0x74,                   // フェーズ1・2の期間
  0xB3, 0xD0,                   // 表示クロック
  0x8A, 0x81, 0x8B, 0x82, 0x8C, 0x83,  // 2回目のプリチャージ（A・B・C）
  0xBB, 0x3E,                   // プリチャージ電圧。以前の 0x80 は色が白っぽくなる原因と推定
  0xBE, 0x3E,                   // VCOMH
  0x87, 0x0F,                   // 全体の電流
  0x26, 0x01                    // 四角形の塗りつぶしを有効にする（PDF には無い。oledFillRect() に必要）
};

static SPIClass oledSpi(FSPI);
static uint8_t oledBrightnessPercent = OLED_BRIGHTNESS_PERCENT;  // 起動時に LedConfig.txt の値にする
static float oledGamma = OLED_GAMMA;                             // 同上
static float oledLevelFloorDb = LEVEL_FLOOR_DB;                  // 同上
static float oledLevelTopDb = LEVEL_TOP_DB;                      // 同上
static uint8_t oledGammaTable[256];                              // 0〜255 の色の値 → OLED に送る 0〜63。oledTask が最初に作る
static volatile bool oledTimeSynced = false;  // NTP で時刻が合ったか（Project4.ino の onTimeSync() が true にする）
static volatile bool oledSleepShown = false;  // SLEEP を出す（スリープの前。元には戻らない）
static volatile bool oledStopRequested = false;
static volatile bool oledRunning = false;  // タスクが SPI を使う可能性がある間は true

// コマンドを送る（引数もコマンドと同じく DC=LOW）
static void oledCommand(const uint8_t* data, size_t size) {
  digitalWrite(OLED_CS_PIN, LOW);
  oledSpi.writeBytes(data, size);
  digitalWrite(OLED_CS_PIN, HIGH);
}

// 四角形を塗りつぶす（両端の座標を含む）。色は 0xRRGGBB で、ガンマ補正した6ビットの値を青・緑・赤の順に送る
static void oledFillRect(int x0, int y0, int x1, int y1, uint32_t rgb) {
  const uint8_t r = oledGammaTable[(rgb >> 16) & 0xFF], g = oledGammaTable[(rgb >> 8) & 0xFF], b = oledGammaTable[rgb & 0xFF];
  const uint8_t command[] = { 0x22, (uint8_t)x0, (uint8_t)y0, (uint8_t)x1, (uint8_t)y1, b, g, r, b, g, r };
  oledCommand(command, sizeof(command));
}

// 画面全体を黒にする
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
  // PDF のコントラスト（A・B・C とも 0x80）を 100% とする
  const uint8_t contrast[] = {
    0x81, (uint8_t)((0x80 * oledBrightnessPercent + 50) / 100),
    0x82, (uint8_t)((0x80 * oledBrightnessPercent + 50) / 100),
    0x83, (uint8_t)((0x80 * oledBrightnessPercent + 50) / 100)
  };
  oledCommand(contrast, sizeof(contrast));
  oledClear();
}

// ---------- 曲名と枠 ----------
// 曲名・枠・スペクトラムの関数の cleared は、画面全体を消した直後か（描いてある内容の記録も黒に戻す）
// 灰色の明るさ（1画素1バイト）の長方形を、表示中の内容（drawn）と違うときだけ送る
static void oledUpdateRect(int x, int y, int width, int height, const uint8_t* greys, uint8_t* drawn) {
  if (memcmp(greys, drawn, width * height) == 0) return;
  memcpy(drawn, greys, width * height);
  const uint8_t window[] = { 0x15, (uint8_t)x, (uint8_t)(x + width - 1), 0x75, (uint8_t)y, (uint8_t)(y + height - 1) };
  oledCommand(window, sizeof(window));
  digitalWrite(OLED_DC_PIN, HIGH);  // ここからは画素
  digitalWrite(OLED_CS_PIN, LOW);
  for (int row = 0; row < height; row++) {
    uint8_t pixels[OLED_WIDTH * 2];
    for (int i = 0; i < width; i++) {
      const uint8_t level = oledGammaTable[*greys++];  // 0〜63
      const uint16_t pixel = (level >> 1) << 11 | level << 5 | level >> 1;
      pixels[i * 2] = pixel >> 8;
      pixels[i * 2 + 1] = pixel & 0xFF;
    }
    oledSpi.writeBytes(pixels, width * 2);
  }
  digitalWrite(OLED_CS_PIN, HIGH);
  digitalWrite(OLED_DC_PIN, LOW);
}

// 16進の1文字の値（16進でなければ -1）
static constexpr int oledHexValue(char c) {
  return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

// UTF-8 の in を文字コードにして out（size 個まで）に入れ、個数を返す。percentEncoded なら %XX を戻す。
// 壊れた並びと、16ビットに収まらない文字（絵文字など。フォントに無い）は捨てる
static constexpr size_t oledDecodeUtf8(const char* in, bool percentEncoded, uint16_t* out, size_t size) {
  size_t n = 0;
  uint32_t code = 0;
  int need = 0;  // 続きのバイト数
  while (*in && n < size) {
    uint8_t byte = (uint8_t)*in++;
    if (percentEncoded && byte == '%' && oledHexValue(in[0]) >= 0 && oledHexValue(in[1]) >= 0) {
      byte = (uint8_t)(oledHexValue(in[0]) * 16 + oledHexValue(in[1]));
      in += 2;
    }
    if ((byte & 0xC0) == 0x80) {
      if (need == 0) continue;
      code = code << 6 | (byte & 0x3F);
      if (--need > 0) continue;
    } else if (byte >= 0xC0) {
      need = byte >= 0xF0 ? 3 : byte >= 0xE0 ? 2 : 1;
      code = byte & (0x3F >> need);
      continue;
    } else {
      need = 0;
      code = byte;
    }
    if (code <= 0xFFFF) out[n++] = (uint16_t)code;
  }
  return n;
}

// oledDecodeUtf8() の確認（コンパイル時だけ。本体では動かない）
template <size_t SIZE = 64>
static constexpr bool oledDecodesTo(const char* in, const char16_t* expected, bool percentEncoded = false) {
  uint16_t out[SIZE] = {};
  const size_t n = oledDecodeUtf8(in, percentEncoded, out, SIZE);
  for (size_t i = 0; i < n; i++) if (out[i] != expected[i]) return false;  // 終わりの 0 とは一致しないので、expected の外は読まない
  return expected[n] == 0;
}
static_assert(oledDecodesTo("竹内まりや", u"竹内まりや"));
static_assert(oledDecodesTo("時(instrumental)", u"時(instrumental)"));
static_assert(oledDecodesTo("", u""));
static_assert(oledDecodesTo("Abc\xE9\xA7", u"Abc"));           // 途中で終わる
static_assert(oledDecodesTo("\xE9" "Abc\x80" "d", u"Abcd"));    // 続きのバイトが無い、余分にある
static_assert(oledDecodesTo("A\xF0\x9F\x8E\xB5" "B", u"AB"));   // 絵文字（4バイト）
static_assert(oledDecodesTo("%E9%A7%85%20A%2", u"駅 A%2", true));
static_assert(oledDecodesTo("100%20", u"100%20"));
static_assert(oledDecodesTo<3>("竹内まりや", u"竹内ま"));       // out に入る分だけ

// 表示する曲名。フォントの中の番号（TITLE_FONT_CODES の何番目か）の並びで持つ
struct OledTitle {
  uint16_t glyphs[OLED_TITLE_MAX];
  size_t length;
  int width;  // 全体の幅（ドット）
};

// UTF-8 の曲名を title に入れる。フォントに無い文字はとばす
static void oledSetTitle(const char* text, bool percentEncoded, OledTitle& title) {
  const size_t count = oledDecodeUtf8(text, percentEncoded, title.glyphs, OLED_TITLE_MAX);
  const uint16_t* const end = TITLE_FONT_CODES + TITLE_FONT_COUNT;
  title.length = 0;
  title.width = 0;
  for (size_t i = 0; i < count; i++) {
    const uint16_t code = title.glyphs[i];
    const uint16_t* found = std::lower_bound(TITLE_FONT_CODES, end, code);
    if (found == end || *found != code) continue;
    const uint16_t glyph = found - TITLE_FONT_CODES;
    title.glyphs[title.length++] = glyph;
    title.width += TITLE_FONT_WIDTHS[glyph];
  }
}

// title を左端 x から greys（曲名の行全体）に描き足す（画面の外に出る分は描かない）
static void oledTitlePixels(const OledTitle& title, int x, uint8_t* greys) {
  for (size_t k = 0; k < title.length && x < OLED_WIDTH; k++) {
    const uint16_t glyph = title.glyphs[k];
    const int width = TITLE_FONT_WIDTHS[glyph];
    for (int i = 0; i < width; i++) {
      if (x + i < 0 || x + i >= OLED_WIDTH) continue;
      const uint16_t column = TITLE_FONT_COLUMNS[glyph][i];  // ビット0が上
      for (int y = 0; y < TITLE_FONT_ROWS; y++) if (column >> y & 1) greys[y * OLED_WIDTH + x + i] = OLED_TITLE_GREY;
    }
    x += width;
  }
}

// 再生中の曲が変わっていれば、表示する曲名を title に入れて true を返す（曲が無ければ空）。
// ロックは待たず（ほかで使用中なら次の回に読む）、比べることと、変わったときのコピーの間だけ持つ
static bool oledReadTitle(OledTitle& title) {
  static String entry;
  static int index = -1, count = 0;
  if (!playerMutex || xSemaphoreTake(playerMutex, 0) != pdTRUE) return false;
  const bool changed = currentIndex != index || (int)playlist.size() != count || currentUrl != entry;
  if (changed) {
    index = currentIndex;
    count = (int)playlist.size();
    entry = currentUrl;
  }
  xSemaphoreGive(playerMutex);
  if (!changed) return false;

  // Web 画面の trackName() と同じ取り出し方
  String name = entryLabel(entry);
  const bool url = strncasecmp(name.c_str(), "http://", 7) == 0 || strncasecmp(name.c_str(), "https://", 8) == 0;
  if (url) name.remove(strcspn(name.c_str(), "?#"));
  while (name.endsWith("/")) name.remove(name.length() - 1);
  name = name.substring(name.lastIndexOf('/') + 1);
  stripAudioExtension(name);
  oledSetTitle(name.c_str(), url, title);
  return true;
}

// 曲名の行。入りきらないときは左へ流し、頭に戻るたびに少し止める
static void oledDrawTitle(bool cleared) {
  static OledTitle title;
  static uint8_t greys[OLED_WIDTH * TITLE_FONT_ROWS], drawn[sizeof(greys)];
  static unsigned long readMs, holdMs;
  static int offset;
  if (cleared) memset(drawn, 0, sizeof(drawn));
  const unsigned long now = millis();
  if (now - readMs >= OLED_TITLE_READ_MS) {
    readMs = now;
    if (oledReadTitle(title)) {
      offset = 0;
      holdMs = now;
    }
  }
  memset(greys, 0, sizeof(greys));
  if (title.width <= OLED_WIDTH) {
    oledTitlePixels(title, (OLED_WIDTH - title.width) / 2, greys);
  } else {
    const int cycle = title.width + OLED_TITLE_GAP;
    if (offset > 0 || now - holdMs >= OLED_TITLE_HOLD_MS) offset++;
    if (offset == cycle) {
      offset = 0;
      holdMs = now;
    }
    oledTitlePixels(title, -offset, greys);
    oledTitlePixels(title, cycle - offset, greys);
  }
  oledUpdateRect(0, OLED_TITLE_Y, OLED_WIDTH, TITLE_FONT_ROWS, greys, drawn);
}

// スリープの前は SLEEP、音量を変えた直後は棒グラフ、一時停止中は PAUSE を、この優先順で枠の中に出す（時刻の画面では PAUSE は出さない）。
// 出している間は true を返す
static bool oledDrawBox(bool cleared, bool clockShown) {
  static uint8_t greys[OLED_BOX_WIDTH * OLED_BOX_HEIGHT], drawn[sizeof(greys)];
  static unsigned long volumeMs;
  static uint8_t volume = playerVolume;  // 最初の値は、起動時に戻した音量（oledBegin() より前に戻してある）
  static bool volumeShown = false;
  if (cleared) memset(drawn, 0, sizeof(drawn));
  const unsigned long now = millis();

  if (playerVolume != volume) {
    volume = playerVolume;
    volumeMs = now;
    volumeShown = true;
  } else if (now - volumeMs >= OLED_VOLUME_SHOW_MS) {
    volumeShown = false;
  }

  const char* text = nullptr;
  if (oledSleepShown) {
    text = "SLEEP";
    volumeShown = false;
  } else if (!volumeShown && !clockShown && playerState == PLAYER_PAUSED) {  // PAUSED は Web 画面（/api/status）の paused と同じ
    text = "PAUSE";
  }
  const bool shown = volumeShown || text;
  memset(greys, 0, sizeof(greys));  // 枠を出さないときは全部黒（消した後の跡が残らない）
  if (shown) {
    // 枠線：角の丸みの中心からの距離が半径と同じになる画素
    for (int y = 0; y < OLED_BOX_HEIGHT; y++) {
      for (int x = 0; x < OLED_BOX_WIDTH; x++) {
        const int dx = max(max(OLED_BOX_RADIUS - x, x - (OLED_BOX_WIDTH - 1 - OLED_BOX_RADIUS)), 0);
        const int dy = max(max(OLED_BOX_RADIUS - y, y - (OLED_BOX_HEIGHT - 1 - OLED_BOX_RADIUS)), 0);
        const int distance = dx * dx + dy * dy;
        if (distance > (OLED_BOX_RADIUS - 1) * (OLED_BOX_RADIUS - 1) && distance <= OLED_BOX_RADIUS * OLED_BOX_RADIUS) greys[y * OLED_BOX_WIDTH + x] = OLED_BOX_GREY;
      }
    }
  }
  if (volumeShown) {
    const int lit = volume > 0 ? max(volume * OLED_VOLUME_BLOCKS / 100, 1) : 0;
    const int width = OLED_VOLUME_BLOCKS * OLED_VOLUME_PITCH - 1;
    uint8_t* const origin = greys + (OLED_BOX_HEIGHT - OLED_VOLUME_HEIGHT) / 2 * OLED_BOX_WIDTH + (OLED_BOX_WIDTH - width) / 2;
    for (int x = 0; x < width; x++) {
      if (x % OLED_VOLUME_PITCH == OLED_VOLUME_PITCH - 1) continue;  // すき間
      for (int y = 0; y < OLED_VOLUME_HEIGHT; y++) origin[y * OLED_BOX_WIDTH + x] = x / OLED_VOLUME_PITCH < lit ? OLED_VOLUME_GREY : OLED_VOLUME_OFF_GREY;
    }
  } else if (text) {
    // Font5x7（1文字は5列と、すき間1列。高さ7）
    const int width = strlen(text) * 6 - 1, height = 7;
    uint8_t* const origin = greys + (OLED_BOX_HEIGHT - height) / 2 * OLED_BOX_WIDTH + (OLED_BOX_WIDTH - width) / 2;
    for (int x = 0; x < width; x++) {
      if (x % 6 == 5) continue;
      const uint8_t column = FONT_5X7[text[x / 6] - 0x20][x % 6];
      for (int y = 0; y < height; y++) if (column >> y & 1) origin[y * OLED_BOX_WIDTH + x] = OLED_BOX_TEXT_GREY;
    }
  }
  oledUpdateRect(OLED_BOX_X0, OLED_BOX_Y0, OLED_BOX_WIDTH, OLED_BOX_HEIGHT, greys, drawn);
  return shown;
}

// ---------- スペクトラム ----------
struct OledBar {
  uint8_t level;  // 表示中の高さ（0〜255）
  uint8_t peak;
  unsigned long peakMs;
};

// 1コマ分：バーとピークを target に向けて動かす。上がるときはすぐ、下がるときは少しずつ
static void oledMoveBar(OledBar& bar, int target, unsigned long now) {
  bar.level = max(target, bar.level - OLED_BAR_FALL);
  if (bar.level >= bar.peak) {
    bar.peak = bar.level;
    bar.peakMs = now;
  } else if (now - bar.peakMs > OLED_PEAK_HOLD_MS) {
    bar.peak = max((int)bar.level, bar.peak - OLED_PEAK_FALL);
  }
}

// 全部で blocks 個のうち、k 番目のブロックの色。off は点いていないブロックの色
static uint32_t oledBlockColor(const OledBar& bar, int k, int blocks, uint32_t off) {
  const int peak = bar.peak > 0 ? min(bar.peak * blocks / 255, blocks - 1) : -1;
  return k == peak ? OLED_WHITE : k < bar.level * blocks / 255 ? OLED_ROW_COLORS[k * OLED_ROWS / blocks] : off;
}

// 1コマ分：バーとピークを動かし、描いてある色と違うブロックだけを送る。boxShown の間、枠に隠れるブロックは送らない
static void oledDrawBars(bool cleared, bool boxShown) {
  static OledBar bars[OLED_BARS];
  static uint32_t drawn[OLED_BARS][OLED_ROWS];  // 描いてある色（消灯は 0）
  if (cleared) memset(drawn, 0, sizeof(drawn));

  uint8_t targets[SPECTRUM_WEB_BARS] = {};
  if (playerState == PLAYER_PLAYING && !playerPaused) spectrumWebRead(targets);

  const unsigned long now = millis();
  for (int i = 0; i < OLED_BARS; i++) {
    oledMoveBar(bars[i], max(targets[i * 2], targets[i * 2 + 1]), now);
    const int x = OLED_LEFT + i * OLED_BAR_PITCH;
    for (int k = 0; k < OLED_ROWS; k++) {
      const uint32_t color = oledBlockColor(bars[i], k, OLED_ROWS, 0);
      const int bottom = OLED_BARS_BOTTOM - k * OLED_BLOCK_PITCH;
      if (boxShown && x > OLED_BOX_X0 && x < OLED_BOX_X1 && bottom > OLED_BOX_Y0 && bottom < OLED_BOX_Y1) {
        drawn[i][k] = 0;  // 枠が上から描いた。枠を消した後は黒
        continue;
      }
      if (color == drawn[i][k]) continue;
      drawn[i][k] = color;
      oledFillRect(x, bottom - OLED_BLOCK_HEIGHT + 1, x + OLED_BAR_WIDTH - 1, bottom, color);
    }
  }
}

// ---------- 時刻 ----------
// 変わったセグメントだけを送る。redraw なら全部を描き直す（画面を消した後）
static void oledDrawClock(bool redraw) {
  static uint32_t drawn[4][7];  // 描いてある色
  static int left = 0;
  // ビット0〜6 = a(上) b(右上) c(右下) d(下) e(左下) f(左上) g(中)。最後は、時刻が合うまでの横棒
  static const uint8_t patterns[] = { 63, 6, 91, 79, 102, 109, 125, 7, 127, 111, 64 };
  int digits[4] = { 10, 10, 10, 10 };
  int shift = 0;
  if (oledTimeSynced) {
    struct tm t;
    const time_t now = time(nullptr);
    localtime_r(&now, &t);
    digits[0] = t.tm_hour / 10;
    digits[1] = t.tm_hour % 10;
    digits[2] = t.tm_min / 10;
    digits[3] = t.tm_min % 10;
    shift = t.tm_hour % OLED_CLOCK_SHIFTS;
  }
  if (shift != left) {
    left = shift;
    oledFillRect(0, 0, OLED_WIDTH - 1, OLED_DEAD_ROW, 0);  // 下段のバーと枠は消さない
    delay(10);  // 塗りつぶしが終わるのを待つ
    redraw = true;
  }

  const int pitch = OLED_CLOCK_DIGIT_WIDTH + OLED_CLOCK_GAP;
  if (redraw) {
    memset(drawn, 0, sizeof(drawn));
    const int x = left + 2 * pitch;
    for (int y : OLED_CLOCK_COLON_Y) oledFillRect(x, y, x + OLED_CLOCK_COLON - 1, y + OLED_CLOCK_COLON - 1, OLED_CLOCK_ON);
  }
  for (int i = 0; i < 4; i++) {
    const int x = left + i * pitch + (i >= 2 ? OLED_CLOCK_COLON + OLED_CLOCK_GAP : 0);
    for (int k = 0; k < 7; k++) {
      const uint32_t color = patterns[digits[i]] >> k & 1 ? OLED_CLOCK_ON : OLED_CLOCK_OFF;
      if (color == drawn[i][k]) continue;
      drawn[i][k] = color;
      const uint8_t* const segment = OLED_CLOCK_SEGMENTS[k];
      const int x0 = x + segment[0], y0 = segment[1], x1 = x + segment[2], y1 = segment[3];
      for (int d = 0; d < OLED_CLOCK_THICKNESS; d++) {
        const int cut = d == 0 || d == OLED_CLOCK_THICKNESS - 1 ? 1 : 0;  // 外側の線だけ短くして、両端を斜めにする
        if (x1 - x0 < y1 - y0) oledFillRect(x0 + d, y0 + cut, x0 + d, y1 - cut, color);
        else oledFillRect(x0 + cut, y0 + d, x1 - cut, y0 + d, color);
      }
    }
  }
}

// 左右のレベルバー。変わったブロックだけを送る。boxShown の間は下段を枠だけにし、枠が消えたら全部を描き直す
static void oledDrawMeters(bool cleared, bool boxShown, const uint8_t* levels) {
  static OledBar bars[2];
  static uint32_t drawn[2][OLED_METER_BLOCKS];  // 描いてある色
  static uint8_t lettersDrawn[2][5 * 7];
  static bool hidden = false;
  if (boxShown && !hidden) {
    // 枠は描いた後なので、その外側（左・右・下）だけを消す。大きい塗りつぶしは、終わるのを待つ
    oledFillRect(0, OLED_DEAD_ROW + 1, OLED_BOX_X0 - 1, OLED_HEIGHT - 1, 0);
    delay(2);
    oledFillRect(OLED_BOX_X1 + 1, OLED_DEAD_ROW + 1, OLED_WIDTH - 1, OLED_HEIGHT - 1, 0);
    delay(2);
    oledFillRect(OLED_BOX_X0, OLED_BOX_Y1 + 1, OLED_BOX_X1, OLED_HEIGHT - 1, 0);
    delay(2);
  }
  hidden = boxShown;
  if (cleared || boxShown) {
    memset(drawn, 0, sizeof(drawn));
    memset(lettersDrawn, 0, sizeof(lettersDrawn));
  }

  const unsigned long now = millis();
  for (int ch = 0; ch < 2; ch++) {
    oledMoveBar(bars[ch], levels[ch], now);
    if (boxShown) continue;
    const int y = OLED_METER_Y[ch];
    uint8_t greys[5 * 7];
    for (int i = 0; i < 5 * 7; i++) greys[i] = FONT_5X7["LR"[ch] - 0x20][i % 5] >> i / 5 & 1 ? OLED_METER_LETTER_GREY : 0;
    oledUpdateRect(OLED_METER_LETTER_X, y + 1, 5, 7, greys, lettersDrawn[ch]);
    for (int k = 0; k < OLED_METER_BLOCKS; k++) {
      const uint32_t color = oledBlockColor(bars[ch], k, OLED_METER_BLOCKS, OLED_CLOCK_OFF);
      if (color == drawn[ch][k]) continue;
      drawn[ch][k] = color;
      const int x = OLED_METER_X + k * OLED_METER_PITCH;
      oledFillRect(x, y, x + OLED_METER_BLOCK_WIDTH - 1, y + OLED_METER_HEIGHT - 1, color);
      delayMicroseconds(100);  // スペクトラムのブロックより広いので、塗りつぶしが終わるのを待つ
    }
  }
}

// 1コマ分。表示の切り替えが指示されていれば、画面を消してから描く
static void oledDrawFrame() {
  static bool clockShown = false;
  uint8_t levels[2];
  spectrumLevelsRead(levels, oledLevelFloorDb, oledLevelTopDb);  // 通常の画面でも読む（時刻の画面に切り替えたとき、古い音が混ざらない）
  if (playerState != PLAYER_PLAYING || playerPaused) levels[0] = levels[1] = 0;
  const bool cleared = buttonClockMode != clockShown;
  if (cleared) {
    clockShown = !clockShown;
    oledClear();
  }
  if (!clockShown) {
    oledDrawTitle(cleared);
    oledDrawBars(cleared, oledDrawBox(cleared, false));
    return;
  }
  oledDrawClock(cleared);
  oledDrawMeters(cleared, oledDrawBox(cleared, true), levels);
}

static void oledTask(void*) {
  // OLED の明るさは値にほぼ比例するので、Web 画面用の色（sRGB）のままだと薄く見える
  for (int i = 0; i < 256; i++) oledGammaTable[i] = (uint8_t)lroundf(63.0f * powf(i / 255.0f, oledGamma));
  if (oledSpi.begin(OLED_CLK_PIN, -1, OLED_MOSI_PIN, -1)) {
    oledSpi.setFrequency(OLED_SPI_HZ);  // モード0・MSBファーストは begin() の初期値
    oledInitPanel();
    if (oledBrightnessPercent > 0) {  // 0 なら表示OFFのまま終わる
      const uint8_t on = 0xAF, off = 0xAE;
      oledCommand(&on, 1);
      while (!oledStopRequested) {
        oledDrawFrame();
        vTaskDelay(pdMS_TO_TICKS(OLED_FRAME_MS));
      }
      oledCommand(&off, 1);
    }
  } else {
    Serial.println("OLED SPI initialization failed");
  }
  oledRunning = false;  // これより後は SPI を使わない
  vTaskDelete(nullptr);
}

// 表示を始める。明るさとガンマの設定を読んだ後に呼ぶ
static void oledBegin() {
  pinMode(OLED_RES_PIN, OUTPUT);
  pinMode(OLED_DC_PIN, OUTPUT);
  pinMode(OLED_CS_PIN, OUTPUT);
  digitalWrite(OLED_CS_PIN, HIGH);
  digitalWrite(OLED_DC_PIN, LOW);  // ふだんは LOW（コマンド）。曲名と枠の画素を送る間だけ HIGH にする
  oledRunning = true;
  if (xTaskCreatePinnedToCore(oledTask, "oled", OLED_TASK_STACK, nullptr, OLED_TASK_PRIORITY, nullptr, 0) != pdPASS) {
    oledRunning = false;
    Serial.println("OLED task creation failed");
  }
}

// スリープの前：SLEEP を出して、OLED_SLEEP_SHOW_MS 待つ。OLED を使っていなければ（明るさが 0、初期化に失敗）、待たない
static void oledShowSleep() {
  if (!oledRunning) return;
  oledSleepShown = true;
  delay(OLED_SLEEP_SHOW_MS);
}

// スリープの前：表示OFFはタスク自身が送る（SPI を2つのタスクで同時に使わないため）。終わるまで最大 500ms 待つ
static void oledShutdown() {
  oledStopRequested = true;
  const unsigned long start = millis();
  while (oledRunning && millis() - start < 500) delay(5);
  if (oledRunning) {
    digitalWrite(OLED_RES_PIN, LOW);  // 応答しないときは、SPI を使わずリセットで消す
    Serial.println("OLED task did not stop");
  }
}

#endif  // OLED_H
