// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef OLED_H
#define OLED_H

// 小型カラーOLED（96x64、SSD1332、書き込み専用のSPI）に、Web 画面と同じ20本のスペクトラムを表示する。
// FFT はしない（WS2812 のタスクが求めたバーを spectrumWebRead() で読むだけ）。
// SPI を使うのは oledTask だけ。OLED からの応答は待たないので、つながっていなくても動作は変わらない。

#include <Arduino.h>
#include <SPI.h>
#include "config.h"
#include "Player.h"
#include "Spectrum.h"

const uint32_t OLED_SPI_HZ = 4000000;          // SSD1332 のクロック周期は 250ns 以上
const uint32_t OLED_FRAME_MS = 33;             // 約30fps
const uint32_t OLED_TEST_MS = 2000;            // 起動時の表示テストで1色を出す時間
const uint32_t OLED_TASK_STACK = 3072;
const UBaseType_t OLED_TASK_PRIORITY = 1;      // 音声(6)・再生(5)・スイッチ(6)より低い

const int OLED_WIDTH = 96;
const int OLED_HEIGHT = 64;
const int OLED_BAR_WIDTH = 3;
const int OLED_BAR_PITCH = OLED_BAR_WIDTH + 1;
const int OLED_BLOCK_HEIGHT = 3;
const int OLED_BLOCK_PITCH = OLED_BLOCK_HEIGHT + 1;
const int OLED_ROWS = 16;
const int OLED_DEAD_ROW = 33;                  // このパネルは33行目が光らない。良品のパネルなら、ここを -1、OLED_SHIFT_Y を 0 に戻せる
const int OLED_SHIFT_Y = 1;                    // ブロックを下へずらす量。光らない行をブロックのすき間に隠す（一番下の段だけ高さ2になる）
const int OLED_LEFT = (OLED_WIDTH - (SPECTRUM_WEB_BARS * OLED_BAR_PITCH - 1)) / 2;
static_assert(OLED_LEFT >= 0 && OLED_LEFT + SPECTRUM_WEB_BARS * OLED_BAR_PITCH - 1 <= OLED_WIDTH, "OLED bars exceed the width");
static_assert(OLED_SHIFT_Y >= 0 && OLED_SHIFT_Y < OLED_BLOCK_HEIGHT, "OLED shift hides the bottom block");
static_assert((OLED_ROWS - 1) * OLED_BLOCK_PITCH + OLED_BLOCK_HEIGHT <= OLED_HEIGHT + OLED_SHIFT_Y, "OLED blocks exceed the height");
static_assert(OLED_DEAD_ROW < 0 || (OLED_HEIGHT - 1 + OLED_SHIFT_Y - OLED_DEAD_ROW) % OLED_BLOCK_PITCH >= OLED_BLOCK_HEIGHT, "OLED dead row is not in a gap");

// バーの動き。高さは 0〜255（全高）。Project9 の速さ（全高162画素、40ms ごとに 8 / 12画素）を、全高と更新間隔の割合でそろえた値
const int OLED_BAR_FALL = 10;                  // 1コマで下がる量
const int OLED_PEAK_FALL = 16;                 // ピークが1コマで下がる量
const unsigned long OLED_PEAK_HOLD_MS = 200;   // ピークを残す時間

// 段ごとの色（0xRRGGBB。下から順）。Web 画面（IndexHtml.h の SPEC_COL）の20段の配色を16段にしたもの。最上段とピークは白
const uint32_t OLED_WHITE = 0xFFFFFF;
static const uint32_t OLED_ROW_COLORS[OLED_ROWS] = {
  0x1432A0, 0x274CAC, 0x3B67B8, 0x4E81C4, 0x619BD0, 0x75B6DC, 0x88D0E8, 0xA2D4C6,
  0xBDD8A3, 0xD7DB81, 0xF2DF5E, 0xFFCF4A, 0xFFAA43, 0xFF853D, 0xFF6036, OLED_WHITE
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

static void oledFillScreen(uint32_t rgb) {
  oledFillRect(0, 0, OLED_WIDTH - 1, OLED_HEIGHT - 1, rgb);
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
  oledFillScreen(0);
}

// 起動時の表示テスト：全画面を赤・緑・青の順に塗り、黒に戻す。停止の要求が来たら途中でやめる
static void oledColorTest() {
  for (uint32_t rgb : { 0xFF0000, 0x00FF00, 0x0000FF }) {
    oledFillScreen(rgb);
    for (uint32_t ms = 0; ms < OLED_TEST_MS && !oledStopRequested; ms += 50) vTaskDelay(pdMS_TO_TICKS(50));
    if (oledStopRequested) return;
  }
  oledFillScreen(0);
}

// 1コマ分：バーとピークを動かし、描いてある色と違うブロックだけを送る
static void oledDrawFrame() {
  static uint8_t bars[SPECTRUM_WEB_BARS];   // 表示中の高さ（0〜255）
  static uint8_t peaks[SPECTRUM_WEB_BARS];
  static unsigned long peakMs[SPECTRUM_WEB_BARS];
  static uint32_t drawn[SPECTRUM_WEB_BARS][OLED_ROWS];  // 描いてある色（消灯は 0）

  uint8_t targets[SPECTRUM_WEB_BARS] = {};
  if (playerState == PLAYER_PLAYING && !playerPaused) spectrumWebRead(targets);

  const unsigned long now = millis();
  for (int i = 0; i < SPECTRUM_WEB_BARS; i++) {
    bars[i] = max((int)targets[i], bars[i] - OLED_BAR_FALL);  // 上がるときはすぐ、下がるときは少しずつ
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
      const int bottom = OLED_HEIGHT - 1 + OLED_SHIFT_Y - k * OLED_BLOCK_PITCH;
      oledFillRect(x, bottom - OLED_BLOCK_HEIGHT + 1, x + OLED_BAR_WIDTH - 1, min(bottom, OLED_HEIGHT - 1), color);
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
      oledColorTest();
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
  digitalWrite(OLED_DC_PIN, LOW);  // 送るのはコマンドだけなので、LOW のまま使う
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
