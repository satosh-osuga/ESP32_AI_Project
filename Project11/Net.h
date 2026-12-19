// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef NET_H
#define NET_H

// WiFi の接続（固定 IP）と時刻の同期。待たずに戻るので、画面やボタンは止まらない。
// 切れたときの再接続は、電波強度画面の間だけ止められるように、ライブラリの自動再接続を使わず netUpdate() で行う。
// SSID・パスワード・IP アドレスはシリアルに出さない。

#include <WiFi.h>
#include <esp_sntp.h>
#include <esp_wifi.h>
#include <time.h>
#include "config.h"
#include "Settings.h"
#include "SleepStore.h"

static IPAddress localIp = LOCAL_IP;             // 使う IP アドレス（ipconfig.txt があれば、その値に変わる。SftpServer.h）
static volatile bool ntpSynced = false;          // 起動後に一度でも時刻を合わせた
static volatile unsigned long ntpSyncedMs = 0;   // 最後に時刻を合わせた時刻（millis）
static uint32_t restoredSyncTime = 0;            // スリープから復帰したときの、最後に時刻を合わせた時刻（UNIX 時間の秒）。無ければ 0
static bool netWasConnected = false;
static bool netPaused = false;
static unsigned long netAttemptMs = 0;           // 最後に接続を始めた時刻

static bool netConnected() { return netWasConnected; }

// 起動後に時刻の同期が済んでいるか。天気と地震情報の取得は、これを待つ（スリープ中も時計は進むが、ずれるため）
static bool timeSynced() { return ntpSynced; }

// 時刻を表示してよいか。同期の前でも、スリープから復帰したときは、最後の同期から CLOCK_KEEP_S 秒までは表示する
static bool clockUsable() { return ntpSynced || savedAge(time(nullptr), restoredSyncTime, CLOCK_KEEP_S) >= 0; }

static void onTimeSync(struct timeval* tv) {
  saveSync(time(nullptr));
  ntpSyncedMs = millis();
  ntpSynced = true;
}

static void netConnect() {
  netAttemptMs = millis();
  WiFi.disconnectAsync();  // 前の接続の試行が残っていれば取り消す
  if (!WiFi.config(localIp, GATEWAY, SUBNET, PRIMARY_DNS, SECONDARY_DNS)) Serial.println("Static IP configuration failed");
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
}

static void netBegin() {
  setenv("TZ", NTP_TIMEZONE, 1);  // 同期の前から、日本時間で表示できるようにする
  tzset();
  restoredSyncTime = loadSync();
  if (restoredSyncTime != 0) Serial.println(clockUsable() ? "Clock restored after sleep" : "Clock not restored (last sync is too old)");
  WiFi.persistent(false);  // 認証情報を NVS に書かない
  WiFi.setAutoReconnect(false);
  WiFi.mode(WIFI_STA);
  const esp_err_t err = esp_wifi_set_country_code(WIFI_COUNTRY, false);
  if (err != ESP_OK) Serial.printf("Country code failed: %d\n", (int)err);
  sntp_set_time_sync_notification_cb(onTimeSync);
  sntp_set_sync_interval(NTP_SYNC_INTERVAL_MS);
  netConnect();
}

static void netUpdate() {
  const bool connected = WiFi.status() == WL_CONNECTED;
  if (connected != netWasConnected) {
    netWasConnected = connected;
    Serial.println(connected ? "WiFi connected" : "WiFi disconnected");
    if (connected) {
      // 以後の再同期は自動。まだ合っていないときと、切れている間に間隔を過ぎたときは、すぐに問い合わせる
      if (!ntpSynced || millis() - ntpSyncedMs >= NTP_SYNC_INTERVAL_MS) {
        configTzTime(NTP_TIMEZONE, NTP_SERVER1, NTP_SERVER2);
      }
    } else {
      netAttemptMs = millis() - WIFI_RETRY_INTERVAL_MS + WIFI_RECONNECT_DELAY_MS;
    }
  }
  if (!connected && !netPaused && millis() - netAttemptMs >= WIFI_RETRY_INTERVAL_MS) netConnect();
}

// 再接続を止める（電波強度画面に入るとき）。接続済みならそのまま保ち、接続の試行中なら取り消す
static void netPause() {
  netPaused = true;
  if (WiFi.status() != WL_CONNECTED) WiFi.disconnectAsync();
}

// 再接続を再開する（電波強度画面から出るとき）
static void netResume() {
  netPaused = false;
  if (WiFi.status() != WL_CONNECTED) netConnect();
}

#endif  // NET_H
