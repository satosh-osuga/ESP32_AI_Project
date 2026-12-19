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

static bool displayInit() {
  bus = new Arduino_ESP32QSPI(TFT_CS_PIN, TFT_SCK_PIN, TFT_D0_PIN, TFT_D1_PIN, TFT_D2_PIN, TFT_D3_PIN);
  panel = new Arduino_RM67162(bus, TFT_RST_PIN, DISPLAY_ROTATION);
  canvas = new Arduino_Canvas(SCREEN_WIDTH, SCREEN_HEIGHT, panel);
  if (!canvas->begin()) return false;
  panel->setBrightness(BRIGHTNESS_NORMAL);
  return true;
}

// キャンバスの top 行から下だけを、画面へ送る。top は偶数にする（送る範囲の決まり）
static void flushFrom(int top) {
  panel->draw16bitRGBBitmap(0, top, canvas->getFramebuffer() + top * SCREEN_WIDTH, SCREEN_WIDTH, SCREEN_HEIGHT - top);
}

#endif  // DISPLAY_H
