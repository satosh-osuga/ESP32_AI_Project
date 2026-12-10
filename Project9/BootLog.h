// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef BOOT_LOG_H
#define BOOT_LOG_H

// 起動ログ。起動とスリープのたびに、時刻・理由・電池の電圧を FATFS の /Log/boot.log に追記する。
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
    case ESP_RST_INT_WDT: return "IntWDT";
    case ESP_RST_TASK_WDT: return "TaskWDT";
    case ESP_RST_WDT: return "Watchdog";
    case ESP_RST_BROWNOUT: return "Brownout";
    case ESP_RST_USB: return "USB";
    case ESP_RST_JTAG: return "JTAG";
    default: return "Other";
  }
}

static bool bootLogTimeValid(time_t at) {
  struct tm t;
  localtime_r(&at, &t);
  return t.tm_year >= 120;  // 2020年以降なら、時刻が合っているとみなす
}

// 1行を追記する。at はその出来事の時刻（時刻が合っていなければ「----」と記録する）
static void bootLogAppend(time_t at, const char* event, const char* reason) {
  char when[24] = "----/--/-- --:--:--";
  if (bootLogTimeValid(at)) {
    struct tm t;
    localtime_r(&at, &t);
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
  snprintf(line, sizeof(line), "%s  %-5s %-12s  BAT %.2fV", when, event, reason,
           batteryCachedMv() / 1000.0f);  // 電圧の 0.00V は未測定
  f.print(line);
  f.print("\r\n");
  f.close();
  Serial.println(line);
}

// 起動ログを1回だけ書く。時刻が合うまで（最長 BOOT_LOG_TIME_WAIT_MS）待つ。
// now を true にすると、待たずに書く（スリープする前に使う）
static void bootLogWrite(bool now = false) {
  static bool written = false;
  if (written) return;
  const time_t current = time(nullptr);
  const bool timeValid = bootLogTimeValid(current);
  if (!now && millis() < BOOT_LOG_TIME_WAIT_MS && (!timeValid || batteryCachedMv() == 0)) return;
  written = true;
  // 起動した時刻に戻す（時刻が合っていないときは、そのまま渡して「----」にする）
  bootLogAppend(timeValid ? current - (time_t)(millis() / 1000) : current, "boot", bootReasonName());
}

// スリープする前に、寝た理由を記録する。起動の記録がまだなら、先に書く
static void bootLogSleep(bool lowBattery) {
  bootLogWrite(true);
  bootLogAppend(time(nullptr), "sleep", lowBattery ? "LowBattery" : "Manual");
}

#endif  // BOOT_LOG_H
