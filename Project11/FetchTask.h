// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef FETCH_TASK_H
#define FETCH_TASK_H

// 地震情報と天気を取得するタスク。1つのタスクで順番に処理し、TLS の接続を同時に2本開かない（メモリを多く使うため）。
// 両方を頼まれたときは、地震を先にする。ただし、起動後の最初だけは、天気アイコンを早く出すために、天気が終わってから地震を頼む。

#include "Quake.h"
#include "Settings.h"
#include "Weather.h"

static const uint32_t FETCH_QUAKE = 1;
static const uint32_t FETCH_WEATHER = 2;

static TaskHandle_t fetchTaskHandle = nullptr;

static void fetchTask(void*) {
  while (true) {
    uint32_t jobs = 0;
    xTaskNotifyWait(0, UINT32_MAX, &jobs, portMAX_DELAY);
    if (jobs & FETCH_QUAKE) runQuakeFetch();
    if (jobs & FETCH_WEATHER) runWeatherFetch();
  }
}

// weatherBegin() の後に呼ぶ
static void fetchBegin() {
  quakeMutex = xSemaphoreCreateMutex();
  if (quakeMutex == nullptr || weatherMutex == nullptr ||
      xTaskCreatePinnedToCore(fetchTask, "fetch", FETCH_TASK_STACK, nullptr, 1, &fetchTaskHandle, 0) != pdPASS) {
    fetchTaskHandle = nullptr;
    Serial.println("Fetch task failed");
  }
}

// 必要なときに取得を始める。loop() から呼ぶ。
// ready は、WiFi につながっていて時刻も合っていること（TLS の検証と、日付の確認に時刻を使う）。
// weather は、天気も取得すること（電波強度画面では false）。scanning は、電波強度のスキャン中（終わるまで地震の取得を待つ）。
// transferring は、SFTP の操作・転送中（CPU0 の負荷が重なるので、新しい取得を待たせる。待たせるのは SFTP_FETCH_HOLD_MS まで）。
// 戻り値は、地震の取得中か、取得の順番が来ていること（この間は、次のスキャンを始めない）
static bool fetchUpdate(bool ready, bool weather, bool scanning, bool transferring) {
  static bool wasReady = false;
  static unsigned long quakeHoldMs = 0, weatherHoldMs = 0;  // 待たせる時間の起点（転送の開始か、転送中に最後に取得を始めた時刻）
  if (!transferring) quakeHoldMs = weatherHoldMs = millis();
  if (fetchTaskHandle == nullptr) return false;
  if (ready && !wasReady) quakeNetworkReady();
  wasReady = ready;
  if (!ready) return quakeBusy;

  const bool due = !quakeBusy && quakeFetchIn() == 0;
  const bool quakeHeld = transferring && millis() - quakeHoldMs < SFTP_FETCH_HOLD_MS;
  const bool weatherFirst = weather && weatherFirstPending();  // 天気を取得しない画面では、待たない
  if (due && !scanning && !quakeHeld && !weatherFirst) {
    quakeBusy = true;
    quakeStartMs = quakeHoldMs = millis();
    xTaskNotify(fetchTaskHandle, FETCH_QUAKE, eSetBits);
  }
  const bool weatherHeld = transferring && millis() - weatherHoldMs < SFTP_FETCH_HOLD_MS;
  if (weather && !weatherHeld) {
    // 天気の定期の取得と再試行は、地震の取得を待たせないように、次の地震の取得まで余裕のあるときだけ始める
    const bool spare = !due && !quakeBusy && quakeFetchIn() >= QUAKE_WEATHER_MARGIN_MS;
    if (weatherRequest(spare)) {
      weatherHoldMs = millis();
      xTaskNotify(fetchTaskHandle, FETCH_WEATHER, eSetBits);
    }
  }
  return due || quakeBusy;
}

#endif  // FETCH_TASK_H
