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
static int vsysMv = 0;                      // VSYS の電圧（mV）
static int batteryNowMv = 0;                // 平滑化していない電池の電圧（mV）。バッテリー診断画面用

// バッテリー診断画面のグラフ用の記録。測るたびに追加し、古いものから捨てる（起動してからの分だけ）
static const int BATTERY_HISTORY = 360;      // 3秒間隔で18分間分
static const unsigned long BATTERY_GRAPH_INTERVAL_MS = 3000;
static uint16_t batteryHistory[BATTERY_HISTORY];
static uint16_t vsysHistory[BATTERY_HISTORY];
static int batteryHistoryNext = 0;           // 次に書く位置
static int batteryHistoryCount = 0;          // 記録した数
static uint32_t batteryHistorySerial = 0;    // 追加するたびに増える（画面の描き直しの判定用）

// ADC を何回か読んで平均し、分圧を戻して、個体差を補正した電圧（mV）を返す
static int batteryReadMv() {
  uint32_t sum = 0;
  for (int i = 0; i < BATTERY_SAMPLES; i++) sum += analogReadMilliVolts(BATTERY_ADC_PIN);
  return (int)(sum / BATTERY_SAMPLES) * 2 * BATTERY_ADC_SCALE_PERMILLE / 1000;
}

// VSYS の電圧（mV）。給電元の切り替わりがすぐ分かるように、平滑化しない
static int vsysReadMv() {
  uint32_t sum = 0;
  for (int i = 0; i < BATTERY_SAMPLES; i++) sum += analogReadMilliVolts(VSYS_ADC_PIN);
  return (int)(sum / BATTERY_SAMPLES) * 2 * VSYS_ADC_SCALE_PERMILLE / 1000;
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

// 3秒ごとに電池と VSYS の電圧を測って、グラフの記録に追加する（表示タスクから繰り返し呼ぶ）
static void batterySampleGraph() {
  static unsigned long lastMs = 0;
  if (batteryHistoryCount && millis() - lastMs < BATTERY_GRAPH_INTERVAL_MS) return;
  lastMs = millis();
  batteryNowMv = batteryReadMv();
  vsysMv = vsysReadMv();
  batteryHistory[batteryHistoryNext] = (uint16_t)batteryNowMv;
  vsysHistory[batteryHistoryNext] = (uint16_t)vsysMv;
  batteryHistoryNext = (batteryHistoryNext + 1) % BATTERY_HISTORY;
  if (batteryHistoryCount < BATTERY_HISTORY) batteryHistoryCount++;
  batteryHistorySerial++;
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
