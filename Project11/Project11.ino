// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
//
// Project11 : 時計・天気と WiFi 電波強度（LILYGO T-Display-S3 AMOLED V1.0）
//
// WiFi に自動で接続し、NTP で合わせた時刻と、選んだ地点の今日と明日の天気・降水確率（30秒ごとに交互）を表示する（起動時の画面）。
// 地点の一覧と日本語フォントは、SFTP で FATFS に置ける。
// 決定ボタンの長押しで、2.4GHz の AP ごとの電波強度を台形の線で描く画面と切り替える。
//
//   Net.h            WiFi の接続と時刻の同期
//   SftpServer.h     SFTP サーバーの受け付けと ipconfig.txt（Sftp.h、SshServer.h、Activity.h を使う）
//   Places.h         地点の表（locations.txt）
//   PlaceFont.h      地点名のフォント（日本語フォントのファイルと内蔵フォント）
//   Weather.h        天気の取得（別タスク）
//   WeatherScreen.h  時計・天気の画面と地点リスト
//   WeatherIcons.h   天気アイコン
//   RssiScreen.h     電波強度のスキャンとグラフ
//   Display.h        画面の初期化と描画の補助

#include <Arduino_GFX_Library.h>
#include <FFat.h>
#include <WiFi.h>
#include <driver/rtc_io.h>
#include <esp_sleep.h>
#include "config.h"
#include "Settings.h"
#include "Button.h"
#include "Display.h"
#include "Net.h"
#include "SftpServer.h"
#include "Places.h"
#include "PlaceFont.h"
#include "Weather.h"
#include "WeatherScreen.h"
#include "RssiScreen.h"

// ---------- ボタン ----------
static Button upButton = { UP_PINS, sizeof(UP_PINS), false, false, 0 };
static Button downButton = { DOWN_PINS, sizeof(DOWN_PINS), false, false, 0 };
static Button okButton = { OK_PINS, sizeof(OK_PINS), false, false, 0 };
static Button powerButton = { POWER_PINS, sizeof(POWER_PINS), false, false, 0 };

// ---------- スリープ ----------
// ディープスリープに入る。電源ボタンのどれかを押すと復帰する（復帰は再起動と同じで setup() から始まる）
static void enterSleep() {
  Serial.println("Entering sleep");
  closeSftpSessions();  // 開いているファイルを閉じる
  WiFi.scanDelete();
  WiFi.mode(WIFI_OFF);
  canvas->fillScreen(RGB565_BLACK);
  drawCentered("SLEEP", SCREEN_WIDTH / 2, 104, 4, RGB565_LIGHTGREY);
  canvas->flush();
  delay(800);
  panel->displayOff();

  // 押したままスリープすると、すぐに復帰してしまうので、離されるまで待つ
  unsigned long pressedMs = millis();
  while (millis() - pressedMs < 50) {
    if (anyLow(powerButton)) pressedMs = millis();
    delay(5);
  }

  uint64_t mask = 0;
  esp_sleep_pd_config(ESP_PD_DOMAIN_RTC_PERIPH, ESP_PD_OPTION_ON);  // スリープ中も内蔵プルアップを効かせる
  for (int i = 0; i < powerButton.count; i++) {
    const gpio_num_t pin = (gpio_num_t)powerButton.pins[i];
    rtc_gpio_pullup_en(pin);
    rtc_gpio_pulldown_dis(pin);
    mask |= 1ULL << pin;
  }
  esp_sleep_enable_ext1_wakeup(mask, ESP_EXT1_WAKEUP_ANY_LOW);
  Serial.flush();
  esp_deep_sleep_start();
}

// ---------- メイン ----------
static unsigned long operationMs = 0;  // 最後にボタンを操作した時刻
static bool dimmed = false;

static bool rssiMode = false;         // true: 電波強度画面、false: 時計・天気の画面
static bool listOpen = false;         // 時計・天気の画面で、地点リストを開いている
static int listCursor = 0;            // 地点リストで選んでいる行
static unsigned long listMs = 0;      // 地点リストで最後に操作した時刻
static bool redraw = true;            // 描き直しが必要

static void wakeScreen() {
  operationMs = millis();
  if (dimmed) {
    dimmed = false;
    panel->setBrightness(BRIGHTNESS_NORMAL);
  }
}

// 時計・天気の画面と電波強度画面を切り替える
static void toggleMode() {
  rssiMode = !rssiMode;
  if (rssiMode) {
    netPause();  // 接続を試している間はスキャンできないので、再接続を止める
    rssiEnter();
  } else {
    rssiLeave();
    netResume();
    weatherDayReset();
  }
  redraw = true;
}

// 地点リストを閉じて、時計・天気の画面に戻る
static void closeList() {
  listOpen = false;
  weatherDayReset();
  redraw = true;
}

// 地点リストの選択を上下に動かす（端は反対側へ回る）
static void moveCursor(int step) {
  if (!listOpen) return;
  listCursor = (listCursor + step + placeCount) % placeCount;
  listMs = millis();
  redraw = true;
}

// 決定ボタンの短押し
static void okShortPress() {
  if (rssiMode) return;
  if (listOpen) {
    weatherSelect(listCursor);
    closeList();
  } else {
    listCursor = weatherLocation();
    listMs = millis();
    listOpen = true;
  }
  redraw = true;
}

// 決定ボタンの長押し
static void okLongPress() {
  if (listOpen) {
    closeList();  // 変更せずに閉じるだけ
  } else {
    toggleMode();
  }
}

static void updateButtons() {
  static bool powerHandled = true;   // 起動時から押されているボタンは、離すまで無視する
  static bool okHandled = true;      // 今の押下をすでに処理した（長押しが成立した）
  static bool okShortAllowed = false;  // 減光中の押下は、短押しの機能を働かせない

  if (buttonChanged(upButton)) {
    const bool wasDimmed = dimmed;
    wakeScreen();
    if (upButton.pressed && !wasDimmed) moveCursor(-1);
  }
  if (buttonChanged(downButton)) {
    const bool wasDimmed = dimmed;
    wakeScreen();
    if (downButton.pressed && !wasDimmed) moveCursor(1);
  }

  if (buttonChanged(okButton)) {
    const bool wasDimmed = dimmed;
    wakeScreen();
    if (okButton.pressed) {
      okHandled = false;
      okShortAllowed = !wasDimmed;
    } else if (!okHandled) {
      okHandled = true;
      if (okShortAllowed) okShortPress();
    }
  }
  if (okButton.pressed && !okHandled && millis() - okButton.changedMs >= LONG_PRESS_MS) {
    okHandled = true;
    okLongPress();
  }

  if (buttonChanged(powerButton)) {
    powerHandled = false;
    wakeScreen();
  }
  if (powerButton.pressed && !powerHandled && millis() - powerButton.changedMs >= LONG_PRESS_MS) {
    enterSleep();
  }
}

void setup() {
  Serial.begin(SERIAL_BAUDRATE);
  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, LOW);

  // スリープで RTC 側に切り替えたピンを、通常の GPIO に戻す
  for (uint8_t pin : POWER_PINS) rtc_gpio_deinit((gpio_num_t)pin);
  buttonInit(upButton);
  buttonInit(downButton);
  buttonInit(okButton);
  buttonInit(powerButton);

  if (!displayInit()) {
    Serial.println("Display init failed");
    while (true) delay(1000);
  }
  labelLayout();
  clearResults();

  // マウントできないときだけフォーマットする（Project9 と同じパーティションなので、置いてあるファイルはそのまま使える）
  const bool fsOk = FFat.begin(true);
  if (fsOk) loadIpConfig();
  else Serial.println("FATFS mount failed. SFTP is disabled");
  netBegin();  // 接続を待つ間に、残りの準備を進める
  placesInit(fsOk);
  placeFontInit(fsOk);
  if (fsOk) sftpServerBegin();
  weatherBegin();
  weatherDayReset();
  operationMs = millis();
}

void loop() {
  static unsigned long shiftMs = 0;
  static int shiftStep = 0;
  static WeatherView shown;  // 画面に出ている内容

  updateButtons();
  netUpdate();
  sftpServerUpdate();

  if (rssiMode) {
    if (rssiUpdate(sftpBusy())) redraw = true;
  } else {
    weatherUpdate(netConnected() && timeSynced());
    if (listOpen && millis() - listMs >= LIST_TIMEOUT_MS) closeList();
    if (!listOpen) weatherDayUpdate();
  }

  // 焼き付き対策：表示位置を少しずつ動かす
  if (millis() - shiftMs >= SHIFT_INTERVAL_MS) {
    shiftMs = millis();
    static const int8_t OFFSETS[][2] = { { 0, 0 }, { 6, 0 }, { 6, 6 }, { 0, 6 } };
    shiftStep = (shiftStep + 1) % 4;
    shiftX = OFFSETS[shiftStep][0];
    shiftY = OFFSETS[shiftStep][1];
    redraw = true;
  }

  if (!dimmed && millis() - operationMs >= DIM_MS) {
    dimmed = true;
    panel->setBrightness(BRIGHTNESS_DIM);
  }
  // 時計・天気の画面は、時計として使うため自動ではスリープしない
  if (rssiMode && AUTO_SLEEP_MS > 0 && millis() - operationMs >= AUTO_SLEEP_MS && !activityWithin(AUTO_SLEEP_MS)) {
    enterSleep();
  }

  if (rssiMode) {
    if (redraw) drawRssiScreen();
  } else if (listOpen) {
    if (redraw) drawLocationList(listCursor);
  } else {
    // 分・天気・接続状態などの表示内容が変わったときも描き直す
    const WeatherView view = currentWeatherView();
    if (redraw || !sameView(view, shown)) {
      shown = view;
      drawWeatherScreen(view);
    }
  }
  redraw = false;
  delay(activityWithin(SFTP_BUSY_MS) ? 1 : 5);  // 転送中は、待ち時間を短くする
}
