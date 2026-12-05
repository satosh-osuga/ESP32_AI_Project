// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef BATTERY_H
#define BATTERY_H

// バッテリー電圧の測定（T-Display-S3 AMOLED V1.0 は、バッテリー電圧が 1/2 に分圧されて GPIO4 の ADC に入る）。
// 電圧を平滑化して、残量（%）と4段階のブロック数を求める。バッテリーが無くても充電ICから電圧が出るので、
// バッテリーの有無は判定せず、測った電圧をそのまま表示する。表示用のタスク（core 0）から呼ぶ。

#include <Arduino.h>
#include "config.h"

static int batteryMv = 0;                   // 平滑化した電圧（mV）。0 は未測定
static unsigned long batteryMeasuredMs = 0;  // 最後に測った時刻

// ADC を何回か読んで平均し、分圧を戻して、個体差を補正した電圧（mV）を返す
static int batteryReadMv() {
  uint32_t sum = 0;
  for (int i = 0; i < BATTERY_SAMPLES; i++) sum += analogReadMilliVolts(BATTERY_ADC_PIN);
  return (int)(sum / BATTERY_SAMPLES) * 2 * BATTERY_ADC_SCALE_PERMILLE / 1000;
}

// 一定間隔で測り直し、電圧を平滑化して返す（急な変化を抑える）。単位は mV
static int batteryMilliVolts() {
  if (batteryMv != 0 && millis() - batteryMeasuredMs < BATTERY_INTERVAL_MS) return batteryMv;
  batteryMeasuredMs = millis();
  int mv = batteryReadMv();
  if (batteryMv == 0) Serial.printf("Battery: %d mV\n", mv);
  batteryMv = batteryMv == 0 ? mv : (batteryMv * 7 + mv) / 8;
  if (batteryMv == 0) batteryMv = 1;  // 測定済みの印（0 は未測定）
  return batteryMv;
}

// 最後に測った電圧（mV）。測り直さないので、表示タスク以外（Web API など）から呼べる。未測定なら 0
static int batteryCachedMv() { return batteryMv; }

// 残量（0-100）。BATTERY_EMPTY_MV を 0%、BATTERY_FULL_MV を 100% とする直線換算
static int batteryPercent(int mv) {
  long p = ((long)mv - BATTERY_EMPTY_MV) * 100 / (BATTERY_FULL_MV - BATTERY_EMPTY_MV);
  return (int)constrain(p, 0L, 100L);
}

// 4段階のブロック数（0-4）。BATTERY_BLOCKS_OFF_MV 以下は 0（□□□□）。
// それより高ければ最低1個で、残量が 1〜25% なら1個、76〜100% なら4個
static int batteryBlocks(int mv) {
  if (mv <= BATTERY_BLOCKS_OFF_MV) return 0;
  int blocks = (batteryPercent(mv) + 24) / 25;
  return blocks < 1 ? 1 : blocks;
}

#endif
