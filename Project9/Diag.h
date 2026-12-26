// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef DIAG_H
#define DIAG_H

// 診断画面に出す値（CPUの負荷、電波強度、日付と時刻、FATFSの空き容量など）を集める。
// 描画は Display.h が行う。測定と収集は表示用のタスク（core 0）から呼び、測定結果は Web の /api/diag も読む。

#include <Arduino.h>
#include <FFat.h>
#include <WiFi.h>
#include <esp_timer.h>
#include <time.h>
#include "Battery.h"
#include "Spectrum.h"

const unsigned long DIAG_CPU_INTERVAL_MS = 1000;    // CPUの負荷とスペクトラムの計算時間を求め直す間隔
const unsigned long DIAG_FATFS_INTERVAL_MS = 10000;  // FATFSの空き容量を調べ直す間隔
const unsigned long DIAG_BT_TIMEOUT_MS = 3500;       // この時間届かなければ、子機の負荷は不明（BT_LINK_TIMEOUT_MS と同じ）

struct DiagData {
  int cpu[2] = { 0, 0 };    // 各コアの負荷（%）
  int btCpu[2] = { -1, -1 };  // 子機（Bluetooth 受信係）の各コアの負荷（%）。不明は -1
  int batteryMv = 0;        // バッテリー電圧
  int rssi = 0;             // 電波強度（dBm）。未接続は 0
  uint32_t freeKb = 0;      // FATFS の空き容量
  uint32_t totalKb = 0;     // FATFS の全容量
  char datetime[24] = "";   // 日付と時刻（NTPで合うまでは「--」）

  bool operator==(const DiagData& o) const {
    return cpu[0] == o.cpu[0] && cpu[1] == o.cpu[1] && btCpu[0] == o.btCpu[0] && btCpu[1] == o.btCpu[1] &&
           batteryMv == o.batteryMv && rssi == o.rssi && freeKb == o.freeKb && totalKb == o.totalKb &&
           strcmp(datetime, o.datetime) == 0;
  }
};

// diagSample() の測定結果。書くのは描画タスクだけで、ほかのタスク（Web API）は読むだけ
static volatile int diagCpu[2] = { 0, 0 };        // 各コアの負荷（%）
static volatile uint32_t diagSpectrumUs = 0;      // スペクトラムなどの計算1回の時間（マイクロ秒）。計算が無ければ 0
static volatile uint32_t diagSpectrumLoad = 0;    // その計算が CPU0 に占める割合（0.1%単位）

// 子機から届いた各コアの負荷（%）と、届いた時刻。書くのは BtVolume.h（メインループ）だけ
static volatile int diagBtCpu[2] = { -1, -1 };
static volatile uint32_t diagBtCpuMs = 0;

// 子機のコアの負荷（%）。届いていない（子機が無い、待機中、ファームが古い）ときは -1
static int diagBtCpuLoad(int core) {
  const uint32_t receivedMs = diagBtCpuMs;  // millis() より先に読む（後だと、間に届いたときに差が負になる）
  return millis() - receivedMs < DIAG_BT_TIMEOUT_MS ? diagBtCpu[core] : -1;
}

// DIAG_CPU_INTERVAL_MS ごとに測る。描画タスクが、どの表示モードでも繰り返し呼ぶ。
// 各コアの負荷は、アイドルタスクが動いた時間（FreeRTOSの実行時間の統計。単位はマイクロ秒）から求める
static void diagSample() {
  static uint32_t lastIdle[2];
  static uint32_t lastUs = 0;
  const uint32_t nowUs = (uint32_t)esp_timer_get_time();
  const uint32_t elapsed = nowUs - lastUs;
  if (lastUs != 0 && elapsed < DIAG_CPU_INTERVAL_MS * 1000) return;
  const bool usable = lastUs != 0;  // 最初の1回は、基準を取るだけにする
  for (int core = 0; core < 2; core++) {
    TaskStatus_t status;
    vTaskGetInfo(xTaskGetIdleTaskHandleForCore(core), &status, pdFALSE, eReady);
    const uint32_t idle = (uint32_t)status.ulRunTimeCounter;
    if (usable) {
      const int idlePercent = (int)((uint64_t)(idle - lastIdle[core]) * 100 / elapsed);
      diagCpu[core] = 100 - constrain(idlePercent, 0, 100);
    }
    lastIdle[core] = idle;
  }
  if (usable) {
    diagSpectrumUs = spectrumRuns ? spectrumBusyUs / spectrumRuns : 0;
    diagSpectrumLoad = (uint32_t)(((uint64_t)spectrumBusyUs * 1000 + elapsed / 2) / elapsed);
  }
  spectrumBusyUs = 0;
  spectrumRuns = 0;
  lastUs = nowUs;
}

// 日付と時刻（NTPで合うまでは「--」）
static void diagDatetime(char* out, size_t size) {
  struct tm t;
  const time_t now = time(nullptr);
  localtime_r(&now, &t);
  if (t.tm_year >= 120) strftime(out, size, "%Y-%m-%d %H:%M:%S", &t);
  else strlcpy(out, "----/--/-- --:--:--", size);
}

static void diagCollect(DiagData& d) {
  d.cpu[0] = diagCpu[0];
  d.cpu[1] = diagCpu[1];
  d.btCpu[0] = diagBtCpuLoad(0);
  d.btCpu[1] = diagBtCpuLoad(1);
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

  diagDatetime(d.datetime, sizeof(d.datetime));
}

#endif  // DIAG_H
