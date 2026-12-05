// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef BOOT_LOG_H
#define BOOT_LOG_H

// 起動ログ。起動のたびに、起動した時刻・起動の理由・電池の電圧を FATFS の /Log/boot.log に追記する。
// フォルダとファイルは無ければ作る。メインループから呼ぶ。

#include <Arduino.h>
#include <FFat.h>
#include <esp_system.h>
#include <time.h>
#include "Battery.h"

#define BOOT_LOG_DIR "/Log"
#define BOOT_LOG_FILE BOOT_LOG_DIR "/boot.log"
const unsigned long BOOT_LOG_TIME_WAIT_MS = 60000;  // 時刻が合うのを待つ時間。過ぎたら時刻なしで記録する

static const char* bootReasonName() {
  switch (esp_reset_reason()) {
    case ESP_RST_POWERON: return "PowerOn";  // 電源投入、または RST ボタン（区別できない）
    case ESP_RST_DEEPSLEEP: return "DeepSleep";
    case ESP_RST_SW: return "Software";
    case ESP_RST_PANIC: return "Panic";
    case ESP_RST_INT_WDT: return "IntWatchdog";
    case ESP_RST_TASK_WDT: return "TaskWatchdog";
    case ESP_RST_WDT: return "Watchdog";
    case ESP_RST_BROWNOUT: return "Brownout";
    case ESP_RST_USB: return "USB";
    case ESP_RST_JTAG: return "JTAG";
    default: return "Other";
  }
}

// 起動ログを1回だけ書く。時刻が合うまで（最長 BOOT_LOG_TIME_WAIT_MS）待つ。
// now を true にすると、待たずに書く（スリープする前に使う）
static void bootLogWrite(bool now = false) {
  static bool written = false;
  if (written) return;
  const time_t current = time(nullptr);
  struct tm t;
  localtime_r(&current, &t);
  const bool timeValid = t.tm_year >= 120;  // 2020年以降なら、時刻が合っているとみなす
  const int mv = batteryCachedMv();         // 0 は未測定
  if (!now && millis() < BOOT_LOG_TIME_WAIT_MS && (!timeValid || mv == 0)) return;
  written = true;

  char when[24] = "----/--/-- --:--:--";
  if (timeValid) {
    const time_t booted = current - (time_t)(millis() / 1000);  // 起動した時刻に戻す
    localtime_r(&booted, &t);
    strftime(when, sizeof(when), "%Y-%m-%d %H:%M:%S", &t);
  }

  if (!FFat.exists(BOOT_LOG_DIR) && !FFat.mkdir(BOOT_LOG_DIR)) {
    Serial.println("Failed to create " BOOT_LOG_DIR);
    return;
  }
  File f = FFat.open(BOOT_LOG_FILE, "a");  // 無ければ作られる
  if (!f) {
    Serial.println("Failed to open " BOOT_LOG_FILE);
    return;
  }
  char line[80];
  snprintf(line, sizeof(line), "%s  boot  %-12s  BAT %.2fV", when, bootReasonName(), mv / 1000.0f);
  f.print(line);
  f.print("\r\n");
  f.close();
  Serial.println(line);
}

#endif  // BOOT_LOG_H
