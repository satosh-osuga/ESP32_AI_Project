// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef SLEEP_H
#define SLEEP_H

// スリープ（ESP32のディープスリープ）。画面モード切替スイッチの長押しで入り、同じスイッチを押すと復帰する。
// 復帰は再起動と同じで、setup() から始まる（音量・再生モード・再生中の曲は Player.h で引き継ぐ）。
// Buttons.h の後に include する。

#include <WiFi.h>
#include <esp_sleep.h>
#include <driver/rtc_io.h>
#include "config.h"
#include "Player.h"
#include "Display.h"

// スイッチが離され、その状態が 50 ms 続くまで待つ（押したままスリープすると、すぐに復帰してしまう）
static void waitForRelease(uint8_t pin) {
  unsigned long pressedMs = millis();
  while (millis() - pressedMs < 50) {
    if (digitalRead(pin) == LOW) pressedMs = millis();
    delay(5);
  }
}

// メインループから呼ぶ。戻らない
void enterSleep() {
  Serial.println("Entering sleep");
  if (!playerPaused) playerTogglePause();  // 音を止める
  playerRequestStop();                     // 曲の通信を閉じて、再生タスクを止める
  displaySleep();
  digitalWrite(WIFI_LED_PIN, LOW);
  const bool stopped = playerWaitStopped(3000);
  playerSaveForSleep();  // 音量・再生モード・曲を引き継ぐ
  displaySaveIfDirty();  // 未保存の表示設定を書き込む
  // 通信を閉じている途中でWiFiを切ると異常終了するので、再生タスクが止まったときだけ切る。
  // 止まらない場合（接続の待ち時間中など）も、ディープスリープに入れば無線の電源は切れる
  if (stopped) {
    WiFi.disconnect(true);
    WiFi.mode(WIFI_OFF);
  }
  waitForRelease(SW_MODE_PIN);

  // スリープ中も内蔵プルアップを効かせ、スイッチが押されて LOW になったら復帰する
  const gpio_num_t wakePin = (gpio_num_t)SW_MODE_PIN;
  esp_sleep_pd_config(ESP_PD_DOMAIN_RTC_PERIPH, ESP_PD_OPTION_ON);
  rtc_gpio_pullup_en(wakePin);
  rtc_gpio_pulldown_dis(wakePin);
  esp_sleep_enable_ext0_wakeup(wakePin, 0);
  Serial.flush();
  esp_deep_sleep_start();
}

#endif  // SLEEP_H
