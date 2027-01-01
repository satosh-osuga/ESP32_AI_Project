// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef OLED_H
#define OLED_H

// 小型カラーOLED（96x64、SSD1332、書き込み専用のSPI）に、曲名（1行目）、10本のスペクトラム、IPアドレス（最下行。一時停止中は PAUSE、
// 音量を変えた直後は音量の棒グラフ）を表示する。文字は ASCII だけ。
// FFT はしない（WS2812 のタスクが求めたバーを spectrumWebRead() で読むだけ）。
// SPI を使うのは oledTask だけ。OLED からの応答は待たないので、つながっていなくても動作は変わらない。

#include <Arduino.h>
#include <SPI.h>
#include <WiFi.h>
#include "config.h"
#include "Player.h"
#include "Spectrum.h"
#include "Font5x7.h"
#include "OledText.h"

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
const int OLED_ROWS = 11;
const int OLED_BARS_BOTTOM = 52;               // 一番下の段の下端
const int OLED_DEAD_ROW = 33;                  // このパネルは33行目が光らない。ブロックのすき間に入れて隠す（良品のパネルでも、このままでよい）
const int OLED_LEFT = (OLED_WIDTH - (OLED_BARS * OLED_BAR_PITCH - 2)) / 2;
static_assert(OLED_BARS * 2 == SPECTRUM_WEB_BARS, "OLED bars do not match the spectrum");
static_assert((OLED_BARS_BOTTOM - OLED_DEAD_ROW) % OLED_BLOCK_PITCH >= OLED_BLOCK_HEIGHT, "OLED dead row is not in a gap");

// 文字の行（高さ8ドット、1文字6ドット）。色は灰色だけ
const int OLED_TEXT_HEIGHT = 8;
const int OLED_CHAR_PITCH = 6;
const int OLED_TITLE_Y = 0;
const int OLED_BOTTOM_Y = OLED_HEIGHT - OLED_TEXT_HEIGHT;
const uint8_t OLED_TITLE_GREY = 0xE0;
const uint8_t OLED_IP_GREY = 0x80;             // 動かない文字なので、焼き付きを減らすために暗くする
const uint8_t OLED_PAUSE_GREY = 0xE0;
const uint8_t OLED_VOLUME_GREY = 0xE0;
const uint8_t OLED_VOLUME_OFF_GREY = 0x48;     // 音量の、点いていないブロック
const int OLED_TITLE_GAP = 24;                 // 流れる曲名の、終わりと次の頭の間隔
const unsigned long OLED_TITLE_HOLD_MS = 2000; // 曲名の頭で止まる時間
const unsigned long OLED_TITLE_READ_MS = 500;  // 曲が変わったかを調べる間隔
const unsigned long OLED_IP_READ_MS = 1000;
const int OLED_VOLUME_BLOCKS = 20;             // 1ブロックが 5%（スイッチの1回分）。幅3、すき間1
const int OLED_VOLUME_PITCH = 4;
const unsigned long OLED_VOLUME_SHOW_MS = 3000; // 最後に音量を変えてから、棒グラフを出しておく時間

// バーの動き。高さは 0〜255（全高）。Project9 の速さ（全高162画素、40ms ごとに 8 / 12画素）を、全高と更新間隔の割合でそろえた値
const int OLED_BAR_FALL = 10;                  // 1コマで下がる量
const int OLED_PEAK_FALL = 16;                 // ピークが1コマで下がる量
const unsigned long OLED_PEAK_HOLD_MS = 200;   // ピークを残す時間

// 段ごとの色（0xRRGGBB。下から順）。Web 画面（IndexHtml.h の SPEC_COL）の20段の配色を11段にしたもの。最上段とピークは白
const uint32_t OLED_WHITE = 0xFFFFFF;
static const uint32_t OLED_ROW_COLORS[OLED_ROWS] = {
  0x1432A0, 0x315AB2, 0x4E81C4, 0x6BA9D6, 0x88D0E8, 0xB0D6B4, 0xD7DB81, 0xFFE14D, 0xFFAA43, 0xFF723A, OLED_WHITE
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
static uint8_t oledGammaTable[256];                              // 0〜255 の色の値 → OLED に送る 0〜63。oledTask が最初に作る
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
  oledFillRect(0, 0, OLED_WIDTH - 1, OLED_HEIGHT - 1, 0);
  delay(10);  // 塗りつぶしが終わるのを待つ
}

// ---------- 文字の行 ----------
// 1行は 96列 x 8ドット。1列を1バイトで持ち（ビット0が上。フォントと同じ並び）、明るさは列ごとに決める
struct OledLine {
  uint8_t cols[OLED_WIDTH];
  uint8_t greys[OLED_WIDTH];
};

// text を左端 x から line に描き足す（画面の外に出る分は描かない）
static void oledTextColumns(const char* text, int x, uint8_t grey, OledLine& line) {
  for (; *text; text++, x += OLED_CHAR_PITCH) {
    for (int i = 0; i < 5; i++) {
      if (x + i < 0 || x + i >= OLED_WIDTH) continue;
      line.cols[x + i] = FONT_5X7[*text - 0x20][i];
      line.greys[x + i] = grey;
    }
  }
}

static void oledTextCentered(const char* text, uint8_t grey, OledLine& line) {
  oledTextColumns(text, (OLED_WIDTH - ((int)strlen(text) * OLED_CHAR_PITCH - 1)) / 2, grey, line);
}

// line が表示中の内容（drawn）と違うときだけ、上端 y の行を送る
static void oledUpdateLine(int y, const OledLine& line, OledLine& drawn) {
  if (memcmp(&line, &drawn, sizeof(line)) == 0) return;
  drawn = line;
  const uint8_t window[] = { 0x15, 0, OLED_WIDTH - 1, 0x75, (uint8_t)y, (uint8_t)(y + OLED_TEXT_HEIGHT - 1) };
  oledCommand(window, sizeof(window));
  digitalWrite(OLED_DC_PIN, HIGH);  // ここからは画素
  digitalWrite(OLED_CS_PIN, LOW);
  for (int row = 0; row < OLED_TEXT_HEIGHT; row++) {
    uint8_t pixels[OLED_WIDTH * 2];
    for (int i = 0; i < OLED_WIDTH; i++) {
      const uint8_t level = line.cols[i] >> row & 1 ? oledGammaTable[line.greys[i]] : 0;  // 0〜63
      const uint16_t pixel = (level >> 1) << 11 | level << 5 | level >> 1;
      pixels[i * 2] = pixel >> 8;
      pixels[i * 2 + 1] = pixel & 0xFF;
    }
    oledSpi.writeBytes(pixels, sizeof(pixels));
  }
  digitalWrite(OLED_CS_PIN, HIGH);
  digitalWrite(OLED_DC_PIN, LOW);
}

// 再生中の曲が変わっていれば、表示する曲名を title に入れて true を返す。
// ロックは待たず（ほかで使用中なら次の回に読む）、比べることと、変わったときのコピーの間だけ持つ
static bool oledReadTitle(char* title, size_t size) {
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
  if (!titleToAscii(name.c_str(), url, title, size)) {  // 日本語だけの曲名は「番号 / 曲数」
    if (entry.length()) snprintf(title, size, "%d / %d", index + 1, count);
    else title[0] = '\0';
  }
  return true;
}

// 曲名の行。入りきらないときは左へ流し、頭に戻るたびに少し止める
static void oledDrawTitle() {
  static char title[256];
  static OledLine drawn;
  static unsigned long readMs, holdMs;
  static int offset;
  const unsigned long now = millis();
  if (now - readMs >= OLED_TITLE_READ_MS) {
    readMs = now;
    if (oledReadTitle(title, sizeof(title))) {
      offset = 0;
      holdMs = now;
    }
  }
  OledLine line = {};
  const int width = (int)strlen(title) * OLED_CHAR_PITCH - 1;
  if (width <= OLED_WIDTH) {
    oledTextCentered(title, OLED_TITLE_GREY, line);
  } else {
    const int cycle = width + OLED_TITLE_GAP;
    if (offset > 0 || now - holdMs >= OLED_TITLE_HOLD_MS) offset++;
    if (offset == cycle) {
      offset = 0;
      holdMs = now;
    }
    oledTextColumns(title, -offset, OLED_TITLE_GREY, line);
    oledTextColumns(title, cycle - offset, OLED_TITLE_GREY, line);
  }
  oledUpdateLine(OLED_TITLE_Y, line, drawn);
}

// 最下行：音量を変えた直後は棒グラフ、一時停止中は PAUSE、ほかは IPアドレス
static void oledDrawBottom() {
  static OledLine drawn;
  static char ipText[16] = "";
  static unsigned long ipMs, volumeMs;
  static uint8_t volume = playerVolume;  // 最初の値は、起動時に戻した音量（oledBegin() より前に戻してある）
  static bool volumeShown = false;
  const unsigned long now = millis();

  if (playerVolume != volume) {
    volume = playerVolume;
    volumeMs = now;
    volumeShown = true;
  } else if (now - volumeMs >= OLED_VOLUME_SHOW_MS) {
    volumeShown = false;
  }
  if (now - ipMs >= OLED_IP_READ_MS) {
    ipMs = now;
    if (WiFi.status() == WL_CONNECTED) {
      const IPAddress ip = WiFi.localIP();
      snprintf(ipText, sizeof(ipText), "%u.%u.%u.%u", ip[0], ip[1], ip[2], ip[3]);
    } else {
      strlcpy(ipText, "No WiFi", sizeof(ipText));
    }
  }

  OledLine line = {};
  if (volumeShown) {
    const int lit = volume > 0 ? max(volume * OLED_VOLUME_BLOCKS / 100, 1) : 0;
    const int left = (OLED_WIDTH - (OLED_VOLUME_BLOCKS * OLED_VOLUME_PITCH - 1)) / 2;
    for (int i = 0; i < OLED_VOLUME_BLOCKS * OLED_VOLUME_PITCH; i++) {
      if (i % OLED_VOLUME_PITCH == OLED_VOLUME_PITCH - 1) continue;  // すき間
      line.cols[left + i] = 0x7F;
      line.greys[left + i] = i / OLED_VOLUME_PITCH < lit ? OLED_VOLUME_GREY : OLED_VOLUME_OFF_GREY;
    }
  } else if (playerState == PLAYER_PAUSED) {  // Web 画面（/api/status）の paused と同じ
    oledTextCentered("PAUSE", OLED_PAUSE_GREY, line);
  } else {
    oledTextCentered(ipText, OLED_IP_GREY, line);
  }
  oledUpdateLine(OLED_BOTTOM_Y, line, drawn);
}

// ---------- スペクトラム ----------
// 1コマ分：バーとピークを動かし、描いてある色と違うブロックだけを送る
static void oledDrawBars() {
  static uint8_t bars[OLED_BARS];   // 表示中の高さ（0〜255）
  static uint8_t peaks[OLED_BARS];
  static unsigned long peakMs[OLED_BARS];
  static uint32_t drawn[OLED_BARS][OLED_ROWS];  // 描いてある色（消灯は 0）

  uint8_t targets[SPECTRUM_WEB_BARS] = {};
  if (playerState == PLAYER_PLAYING && !playerPaused) spectrumWebRead(targets);

  const unsigned long now = millis();
  for (int i = 0; i < OLED_BARS; i++) {
    bars[i] = max((int)max(targets[i * 2], targets[i * 2 + 1]), bars[i] - OLED_BAR_FALL);  // 上がるときはすぐ、下がるときは少しずつ
    if (bars[i] >= peaks[i]) {
      peaks[i] = bars[i];
      peakMs[i] = now;
    } else if (now - peakMs[i] > OLED_PEAK_HOLD_MS) {
      peaks[i] = max((int)bars[i], peaks[i] - OLED_PEAK_FALL);
    }

    const int blocks = bars[i] * OLED_ROWS / 255;
    const int peak = peaks[i] > 0 ? min(peaks[i] * OLED_ROWS / 255, OLED_ROWS - 1) : -1;
    const int x = OLED_LEFT + i * OLED_BAR_PITCH;
    for (int k = 0; k < OLED_ROWS; k++) {
      const uint32_t color = k == peak ? OLED_WHITE : k < blocks ? OLED_ROW_COLORS[k] : 0;
      if (color == drawn[i][k]) continue;
      drawn[i][k] = color;
      const int bottom = OLED_BARS_BOTTOM - k * OLED_BLOCK_PITCH;
      oledFillRect(x, bottom - OLED_BLOCK_HEIGHT + 1, x + OLED_BAR_WIDTH - 1, bottom, color);
    }
  }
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
        oledDrawTitle();
        oledDrawBottom();
        oledDrawBars();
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
  digitalWrite(OLED_DC_PIN, LOW);  // ふだんは LOW（コマンド）。文字の画素を送る間だけ HIGH にする
  oledRunning = true;
  if (xTaskCreatePinnedToCore(oledTask, "oled", OLED_TASK_STACK, nullptr, OLED_TASK_PRIORITY, nullptr, 0) != pdPASS) {
    oledRunning = false;
    Serial.println("OLED task creation failed");
  }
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
