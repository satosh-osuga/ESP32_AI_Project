// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef BATTERY_H
#define BATTERY_H

// バッテリー電圧の測定（T-Display-S3 AMOLED V1.0 は、バッテリー電圧が 1/2 に分圧されて GPIO4 の ADC に入る）。
// 電圧を平滑化して、残量（%）と4段階のブロック数を求める。バッテリーが無いとき（電圧が低すぎるとき）は
// 残量を -1 にして、画面に表示しない。表示用のタスク（core 0）から呼ぶ。

#include <Arduino.h>
#include "config.h"

static int batteryMv = 0;                   // 平滑化した電圧（mV）。0 は未測定
static unsigned long batteryMeasuredMs = 0;  // 最後に測った時刻

// ADC を何回か読んで平均し、分圧を戻した電圧（mV）を返す
static int batteryReadMv() {
  uint32_t sum = 0;
  for (int i = 0; i < BATTERY_SAMPLES; i++) sum += analogReadMilliVolts(BATTERY_ADC_PIN);
  return (int)(sum / BATTERY_SAMPLES) * 2;
}

// 一定間隔で測り直し、電圧を平滑化する（急な変化を抑える）
static void batteryUpdate() {
  if (batteryMv != 0 && millis() - batteryMeasuredMs < BATTERY_INTERVAL_MS) return;
  batteryMeasuredMs = millis();
  int mv = batteryReadMv();
  if (batteryMv == 0) Serial.printf("Battery: %d mV\n", mv);
  batteryMv = batteryMv == 0 ? mv : (batteryMv * 7 + mv) / 8;
  if (batteryMv == 0) batteryMv = 1;  // 測定済みの印（0 は未測定）
}

// 残量（0-100）。バッテリーが無いとき（電圧が BATTERY_MIN_VALID_MV 未満）は -1
static int batteryPercent() {
  batteryUpdate();
  if (batteryMv < BATTERY_MIN_VALID_MV) return -1;
  long p = ((long)batteryMv - BATTERY_EMPTY_MV) * 100 / (BATTERY_FULL_MV - BATTERY_EMPTY_MV);
  return (int)constrain(p, 0L, 100L);
}

// 残量を4段階のブロック数（0-4）にする。1〜25% が1個、76〜100% が4個
static int batteryBlocks(int percent) { return percent < 0 ? 0 : (percent + 24) / 25; }

#endif
