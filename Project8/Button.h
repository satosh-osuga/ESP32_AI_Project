// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef BUTTON_H
#define BUTTON_H

// 押しボタン（内蔵プルアップ、押下でLOW）。複数のピンをまとめて1つのボタンとして扱う（どれかが押されていれば押下）

#include <Arduino.h>
#include "Settings.h"

struct Button {
  const uint8_t* pins;
  int count;
  bool pressed;             // チャタリング除去後の状態
  bool raw;                 // 直前に読んだ状態
  unsigned long changedMs;  // 直前に読んだ状態が変わった時刻
};

static bool anyLow(const Button& b) {
  for (int i = 0; i < b.count; i++) {
    if (digitalRead(b.pins[i]) == LOW) return true;
  }
  return false;
}

// 起動時に押されているボタン（復帰に使ったボタンなど）は、離すまで入力にしない
static void buttonInit(Button& b) {
  for (int i = 0; i < b.count; i++) pinMode(b.pins[i], INPUT_PULLUP);
  delay(5);
  b.pressed = b.raw = anyLow(b);
}

// 状態が確定して変わったときに true
static bool buttonChanged(Button& b) {
  const bool now = anyLow(b);
  if (now != b.raw) {
    b.raw = now;
    b.changedMs = millis();
  }
  if (b.raw == b.pressed || millis() - b.changedMs < DEBOUNCE_MS) return false;
  b.pressed = b.raw;
  return true;
}

#endif  // BUTTON_H
