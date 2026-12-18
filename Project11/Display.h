// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef DISPLAY_H
#define DISPLAY_H

// 画面の初期化と、どの画面からも使う描画先・描画の補助

#include <Arduino_GFX_Library.h>
#include "Settings.h"

static const int SCREEN_WIDTH = 536;
static const int SCREEN_HEIGHT = 240;

static Arduino_DataBus* bus = nullptr;
static Arduino_RM67162* panel = nullptr;
static Arduino_Canvas* canvas = nullptr;  // 全画面分をメモリに描いてから転送する（ちらつき防止）

static int shiftX = 0, shiftY = 0;  // 焼き付き対策で表示位置をずらす量（右と下に 0〜6 ドット）

// 中央寄せで文字を描く（内蔵フォントは 1文字が 6x8 ドット × size）
static void drawCentered(const char* text, int centerX, int y, int size, uint16_t color) {
  canvas->setTextSize(size);
  canvas->setTextColor(color);
  canvas->setCursor(centerX - (int)strlen(text) * 6 * size / 2, y);
  canvas->print(text);
}

static bool displayInit() {
  bus = new Arduino_ESP32QSPI(TFT_CS_PIN, TFT_SCK_PIN, TFT_D0_PIN, TFT_D1_PIN, TFT_D2_PIN, TFT_D3_PIN);
  panel = new Arduino_RM67162(bus, TFT_RST_PIN, DISPLAY_ROTATION);
  canvas = new Arduino_Canvas(SCREEN_WIDTH, SCREEN_HEIGHT, panel);
  if (!canvas->begin()) return false;
  panel->setBrightness(BRIGHTNESS_NORMAL);
  return true;
}

#endif  // DISPLAY_H
