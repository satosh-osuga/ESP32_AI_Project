// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef FETCH_TASK_H
#define FETCH_TASK_H

// 地震情報と天気を取得するタスク。1つのタスクで順番に処理し、TLS の接続を同時に2本開かない（メモリを多く使うため）。
// 両方を頼まれたときは、地震を先にする。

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
// 戻り値は、地震の取得中か、取得の順番が来ていること（この間は、次のスキャンを始めない）
static bool fetchUpdate(bool ready, bool weather, bool scanning) {
  static bool wasReady = false;
  if (fetchTaskHandle == nullptr) return false;
  if (ready && !wasReady) quakeNetworkReady();
  wasReady = ready;
  if (!ready) return quakeBusy;

  const bool due = !quakeBusy && quakeFetchIn() == 0;
  if (due && !scanning) {
    quakeBusy = true;
    quakeStartMs = millis();
    xTaskNotify(fetchTaskHandle, FETCH_QUAKE, eSetBits);
  }
  if (weather) {
    // 天気の定期の取得と再試行は、地震の取得を待たせないように、次の地震の取得まで余裕のあるときだけ始める
    const bool spare = !due && !quakeBusy && quakeFetchIn() >= QUAKE_WEATHER_MARGIN_MS;
    if (weatherRequest(spare)) xTaskNotify(fetchTaskHandle, FETCH_WEATHER, eSetBits);
  }
  return due || quakeBusy;
}

#endif  // FETCH_TASK_H
