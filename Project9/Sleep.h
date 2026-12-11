// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef SLEEP_H
#define SLEEP_H

// スリープ（ESP32のディープスリープ）。画面モード切替スイッチの長押し、電池の電圧低下、または無音が
// AUTO_SLEEP_MS（3分）続いたときに入り、画面モード切替スイッチを押すと復帰する。
// 無音には、一時停止、停止、再生できる曲が無い、音が届かない、届く音が無音、音量が最小で出力が 0、がある。
// どのモード（NAS、DLNA、playlist.txt、Bluetooth 入力）でも同じ。操作や SFTP の要求があれば、数え直す（Activity.h）。
// 受信係のファーム更新中、診断画面の表示中、起動して最初の曲の一覧を作っている間は、寝ない。
// 復帰は再起動と同じで、setup() から始まる（音量・再生モード・再生中の曲・Bluetooth 入力モードは Player.h で引き継ぐ）。
// 受信係のESP32には、スリープに入ることを知らせて、すぐに待機させる（BtVolume.h）。
// Buttons.h の後に include する。

#include <WiFi.h>
#include <HWCDC.h>
#include <esp_sleep.h>
#include <driver/rtc_io.h>
#include "config.h"
#include "Activity.h"
#include "Player.h"
#include "Display.h"
#include "BtVolume.h"

// スイッチが離され、その状態が 50 ms 続くまで待つ（押したままスリープすると、すぐに復帰してしまう）
static void waitForRelease(uint8_t pin) {
  unsigned long pressedMs = millis();
  while (millis() - pressedMs < 50) {
    if (digitalRead(pin) == LOW) pressedMs = millis();
    delay(5);
  }
}

// 電池の電圧が BATTERY_SLEEP_MV 以下の状態が BATTERY_SLEEP_HOLD_MS 続いたら true。メインループから呼ぶ。
// USB給電中はスリープしない（PCとの接続は直接調べる。充電器だけの場合は、電圧が高くなることで除く）
static bool batteryNeedsSleep() {
  static unsigned long lowSinceMs = 0;
  static bool low = false;
  const int mv = batteryCachedMv();  // 0 は未測定
  if (BATTERY_SLEEP_MV <= 0 || mv == 0 || mv > BATTERY_SLEEP_MV || HWCDC::isPlugged()) {
    low = false;
    return false;
  }
  if (!low) {
    low = true;
    lowSinceMs = millis();
  }
  if (millis() - lowSinceMs < BATTERY_SLEEP_HOLD_MS) return false;
  Serial.printf("Low battery: %d mV\n", mv);
  return true;
}

// 無音の状態が AUTO_SLEEP_MS 続いたら true。メインループから呼ぶ
static bool silenceNeedsSleep() {
  if (AUTO_SLEEP_MS == 0) return false;
  // 寝ると困る間は、数え直す（終わってから、あらためて AUTO_SLEEP_MS 待つ）
  const bool updating = btFwBusy() || btFwHoldsBt();  // 受信係のファーム更新
  // 起動して最初の一覧を作っている（NAS の列挙は時間がかかることがある）。WiFi につながらない間は数える
  const bool listing = playerIsStarting() && !playerBtMode() && WiFi.status() == WL_CONNECTED;
  if (updating || listing || displayDiag) activityNote();  // 診断画面は、見ている間（バッテリー診断は一時停止する）
  const uint32_t last = activityMs;  // millis() より先に読む（別のタスクが書き換えるため）
  if (millis() - last < AUTO_SLEEP_MS) return false;
  Serial.println("Auto sleep: silent");
  return true;
}

// メインループから、audioOutMute() で音を消した後に呼ぶ。戻らない
void enterSleep() {
  Serial.println("Entering sleep");
  btNotifySleep();                         // 受信係のESP32を待機させる（スマートフォンを切断する）
  if (!playerPaused) playerTogglePause();  // 再生を一時停止する
  playerRequestStop();                     // 曲の通信を閉じて、再生タスクを止める
  displaySleep();
  digitalWrite(WIFI_LED_PIN, LOW);
  const bool stopped = playerWaitStopped(3000);
  playerSaveForSleep();  // 音量・再生モード・曲・Bluetooth 入力モードを引き継ぐ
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
  audioOutStop();  // I2Sを止めてからスリープする
  Serial.flush();
  esp_deep_sleep_start();
}

#endif  // SLEEP_H
