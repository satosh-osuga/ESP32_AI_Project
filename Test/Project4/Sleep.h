// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef SLEEP_H
#define SLEEP_H

// スリープ（ESP32のディープスリープ）。再生/一時停止スイッチの長押し、または無音が AUTO_SLEEP_MS 続いたときに入り、
// 再生/一時停止スイッチを押すと復帰する。
// 無音には、一時停止、停止、再生できる曲が無い、音が届かない、届く音が無音、音量が最小で出力が 0、がある。
// 操作（スイッチ、Web 画面）、診断画面の表示、SFTP の要求があれば、数え直す（Activity.h）。
// 起動して最初の曲の一覧を作っている間は、寝ない。
// 手順（手動も自動も同じ。loop() から順に呼ぶ）：OLED に SLEEP を2秒出す（音は鳴ったまま）→ 音をフェードアウト → LED を消灯 → OLED を OFF
// → SFTP・曲・WiFi を閉じる（OFF から1秒待つのを含む）→ スイッチが離されるのを待つ → ディープスリープ。手順に入ったら、スイッチの操作は受け付けない（Buttons.h）。
// 復帰は再起動と同じで、setup() から始まる（音量・再生モード・曲は Player.h が NVS に保存して引き継ぎ、曲は頭から）。
// Buttons.h の後に include する。

#include <WiFi.h>
#include <esp_sleep.h>
#include <driver/rtc_io.h>
#include "config.h"
#include "Activity.h"
#include "Player.h"

const unsigned long SLEEP_SCREEN_OFF_MS = 1000;  // OLED を OFF にしてから、スリープするまでの時間の目安

// スイッチが離され、その状態が 50 ms 続くまで待つ（押したままスリープすると、すぐに復帰してしまう）
static void waitForRelease(uint8_t pin) {
  unsigned long pressedMs = millis();
  while (millis() - pressedMs < 50) {
    if (digitalRead(pin) == LOW) pressedMs = millis();
    delay(5);
  }
}

// 無音の状態が AUTO_SLEEP_MS 続いたら true。メインループから呼ぶ
static bool silenceNeedsSleep() {
  if (AUTO_SLEEP_MS == 0) return false;
  // 寝ると困る間は、数え直す（終わってから、あらためて AUTO_SLEEP_MS 待つ）。
  // 起動して最初の一覧を作っている（NAS の列挙は時間がかかることがある）。WiFi につながらない間は数える
  if (playerIsStarting() && WiFi.status() == WL_CONNECTED) activityNote();
  const uint32_t last = activityMs;  // millis() より先に読む（別のタスクが書き換えるため）
  if (millis() - last < AUTO_SLEEP_MS) return false;
  Serial.println("Auto sleep: silent");
  return true;
}

// メインループから、audioOutMute() で音を消して、SFTP を閉じ、起動ログを書いた後に呼ぶ。戻らない。
// screenOffMs は OLED を OFF にした時刻
void enterSleep(unsigned long screenOffMs) {
  Serial.println("Entering sleep");
  if (!playerPaused) playerTogglePause();  // 再生を一時停止する
  playerRequestStop();                     // 曲の通信を閉じて、再生タスクを止める
  const bool stopped = playerWaitStopped(3000);
  while (millis() - screenOffMs < SLEEP_SCREEN_OFF_MS) delay(10);  // ここまでの処理の時間も含めて待つ
  // 音量・再生モードが変わっていれば書く（音は消してあるので、書き込みで途切れても聞こえない）。曲は、再生を始めるときに保存してある
  playerSaveSettings();
  // 通信を閉じている途中でWiFiを切ると異常終了するので、再生タスクが止まったときだけ切る。
  // 止まらない場合（接続の待ち時間中など）も、ディープスリープに入れば無線の電源は切れる
  if (stopped) {
    WiFi.disconnect(true);
    WiFi.mode(WIFI_OFF);
  }
  waitForRelease(SW_PLAY_PIN);

  // スリープ中も内蔵プルアップを効かせ、スイッチが押されて LOW になったら復帰する
  const gpio_num_t wakePin = (gpio_num_t)SW_PLAY_PIN;
  esp_sleep_pd_config(ESP_PD_DOMAIN_RTC_PERIPH, ESP_PD_OPTION_ON);
  rtc_gpio_pullup_en(wakePin);
  rtc_gpio_pulldown_dis(wakePin);
  esp_sleep_enable_ext0_wakeup(wakePin, 0);
  audioOutStop();  // I2Sを止めてからスリープする
  Serial.flush();
  esp_deep_sleep_start();
}

#endif  // SLEEP_H
