// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef DIAG_H
#define DIAG_H

// 診断画面に出す値（CPUの負荷、電波強度、日付と時刻、FATFSの空き容量など）を集める。
// 描画は Display.h が行う。表示用のタスク（core 0）から呼ぶ。

#include <Arduino.h>
#include <FFat.h>
#include <WiFi.h>
#include <esp_timer.h>
#include <time.h>
#include "Battery.h"

const unsigned long DIAG_CPU_INTERVAL_MS = 1000;    // CPUの負荷を求め直す間隔
const unsigned long DIAG_FATFS_INTERVAL_MS = 10000;  // FATFSの空き容量を調べ直す間隔

struct DiagData {
  int cpu[2] = { 0, 0 };    // 各コアの負荷（%）
  int batteryMv = 0;        // バッテリー電圧
  int rssi = 0;             // 電波強度（dBm）。未接続は 0
  uint32_t freeKb = 0;      // FATFS の空き容量
  uint32_t totalKb = 0;     // FATFS の全容量
  char datetime[24] = "";   // 日付と時刻（NTPで合うまでは「--」）

  bool operator==(const DiagData& o) const {
    return cpu[0] == o.cpu[0] && cpu[1] == o.cpu[1] && batteryMv == o.batteryMv && rssi == o.rssi &&
           freeKb == o.freeKb && totalKb == o.totalKb && strcmp(datetime, o.datetime) == 0;
  }
};

// 各コアの負荷を、アイドルタスクが動いた時間（FreeRTOSの実行時間の統計。単位はマイクロ秒）から求める
static void diagCpuLoad(int* load) {
  static int shown[2] = { 0, 0 };
  static uint32_t lastIdle[2];
  static uint32_t lastUs = 0;
  static unsigned long lastMs = 0;
  if (lastUs == 0 || millis() - lastMs >= DIAG_CPU_INTERVAL_MS) {
    const uint32_t nowUs = (uint32_t)esp_timer_get_time();
    const uint32_t elapsed = nowUs - lastUs;
    // 前回の測定が古い（診断画面を閉じていた）ときは、基準を取り直すだけにする
    const bool usable = lastUs != 0 && millis() - lastMs < DIAG_CPU_INTERVAL_MS * 3;
    for (int core = 0; core < 2; core++) {
      TaskStatus_t status;
      vTaskGetInfo(xTaskGetIdleTaskHandleForCore(core), &status, pdFALSE, eReady);
      const uint32_t idle = (uint32_t)status.ulRunTimeCounter;
      if (usable && elapsed > 0) {
        const int idlePercent = (int)((uint64_t)(idle - lastIdle[core]) * 100 / elapsed);
        shown[core] = 100 - constrain(idlePercent, 0, 100);
      }
      lastIdle[core] = idle;
    }
    lastUs = nowUs;
    lastMs = millis();
  }
  load[0] = shown[0];
  load[1] = shown[1];
}

static void diagCollect(DiagData& d) {
  diagCpuLoad(d.cpu);
  d.batteryMv = (batteryMilliVolts() + 5) / 10 * 10;  // 0.01V単位に丸める
  d.rssi = WiFi.status() == WL_CONNECTED ? WiFi.RSSI() : 0;

  static uint32_t freeKb = 0, totalKb = 0;
  static unsigned long fatfsMs = 0;
  if (totalKb == 0 || millis() - fatfsMs >= DIAG_FATFS_INTERVAL_MS) {
    fatfsMs = millis();
    totalKb = FFat.totalBytes() / 1024;
    freeKb = FFat.freeBytes() / 1024;
  }
  d.freeKb = freeKb;
  d.totalKb = totalKb;

  struct tm t;
  const time_t now = time(nullptr);
  localtime_r(&now, &t);
  if (t.tm_year >= 120) strftime(d.datetime, sizeof(d.datetime), "%Y-%m-%d %H:%M:%S", &t);
  else strcpy(d.datetime, "----/--/-- --:--:--");
}

#endif  // DIAG_H
