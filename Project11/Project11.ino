// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
//
// Project11 : 時計・天気と WiFi 電波強度（LILYGO T-Display-S3 AMOLED V1.0）
//
// WiFi に自動で接続し、NTP で合わせた時刻と、選んだ地点の今日と明日の天気・気温・降水確率（30秒ごとに交互）を表示する（起動時の画面）。
// 画面の文字は、SFTP で FATFS に置いた日本語フォント（NotoSansJP24.vlw）で描く。地点の一覧も、SFTP で置ける。
// 震度4以上か M5.8 以上の地震があると、どの画面からでも、地震情報の画面に自動で切り替わる（5分間）。
// 決定ボタンの長押しで、2.4GHz の AP ごとの電波強度を台形の線で描く画面と切り替える。
//
//   Net.h            WiFi の接続と時刻の同期
//   SleepStore.h     起動した直後に表示する、時刻と天気の記録（RTC メモリと NVS）
//   TransferBar.h    SFTP で転送している間の、進捗のバー
//   SftpServer.h     SFTP サーバーの受け付けと ipconfig.txt（Sftp.h、SshServer.h、Activity.h を使う）
//   DiskTool.h       FATFS の点検とフォーマット（シリアルの df と format yes）
//   ClockConfig.h    画面の設定（ClockConfig.txt。減光するまでの時間）
//   Places.h         地点の表（locations.txt）
//   FileFont.h       日本語フォントのファイルから、必要な文字だけを読み込み、大きさを変える
//   UiFonts.h        画面の文字のフォント（日本語フォントのファイルから、大きさごとに作る）
//   FetchTask.h      天気と地震情報を取得するタスク
//   Weather.h        天気の取得
//   Quake.h          地震情報の取得（QuakeParser.h: 応答の解析、QuakeTracker.h: 続報のまとめと、表示するかの判定）
//   QuakeScreen.h    地震情報の画面
//   WeatherScreen.h  時計・天気の画面と地点リスト
//   WeatherIcons.h   天気アイコン
//   WeatherTest.h    天気アイコンのテスト（シリアルの weather test）
//   RssiScreen.h     電波強度のスキャンとグラフ
//   Display.h        画面の初期化と描画の補助

#include <Arduino_GFX_Library.h>
#include <FFat.h>
#include <WiFi.h>
#include <driver/rtc_io.h>
#include <esp_sleep.h>
#include <esp_task_wdt.h>
#include "config.h"
#include "Settings.h"
#include "Button.h"
#include "Display.h"
#include "SleepStore.h"
#include "Net.h"
#include "SftpServer.h"
#include "DiskTool.h"
#include "ClockConfig.h"
#include "Places.h"
#include "UiFonts.h"
#include "Weather.h"
#include "WeatherScreen.h"
#include "Quake.h"
#include "QuakeScreen.h"
#include "FetchTask.h"
#include "RssiScreen.h"

// ---------- ボタン ----------
static Button upButton = { UP_PINS, sizeof(UP_PINS), false, false, 0 };
static Button downButton = { DOWN_PINS, sizeof(DOWN_PINS), false, false, 0 };
static Button okButton = { OK_PINS, sizeof(OK_PINS), false, false, 0 };
static Button powerButton = { POWER_PINS, sizeof(POWER_PINS), false, false, 0 };

// ---------- スリープ ----------
// ディープスリープに入る。電源ボタンのどれかを押すと復帰する（復帰は再起動と同じで setup() から始まる）。
// 時計は進み続け、時刻の同期と天気の記録（SleepStore.h）も残る
static void enterSleep() {
  Serial.println("Entering sleep");
  closeSftpSessions();  // 開いているファイルを閉じる
  WiFi.scanDelete();
  WiFi.mode(WIFI_OFF);
  canvas->fillScreen(RGB565_BLACK);
  if (fontReady()) {
    sleepFont.draw(canvas, "SLEEP", (SCREEN_WIDTH - sleepFont.width("SLEEP")) / 2, topForBottom(sleepFont, "E", 131), RGB565_LIGHTGREY);
  } else {
    drawPlainText("SLEEP", SCREEN_WIDTH / 2 - 60, 104, 4, RGB565_LIGHTGREY);
  }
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

// ---------- 監視 ----------
// タスクウォッチドッグの監視時間を延ばす。監視するのは、コアの初期設定と同じ CPU0 のアイドルタスクで、時間切れなら再起動する
static void extendTaskWatchdog() {
  esp_task_wdt_config_t config = {};
  config.timeout_ms = TASK_WDT_TIMEOUT_MS;
  config.idle_core_mask = 1 << 0;
  config.trigger_panic = true;
  const esp_err_t err = esp_task_wdt_reconfigure(&config);
  if (err != ESP_OK) Serial.printf("Task watchdog reconfigure failed (%d)\n", (int)err);
}

// ---------- メイン ----------
static unsigned long operationMs = 0;  // 最後にボタンを操作した時刻
static bool dimmed = false;

static bool rssiMode = false;         // true: 電波強度画面、false: 時計・天気の画面
static bool listOpen = false;         // 時計・天気の画面で、地点リストを開いている
static int listCursor = 0;            // 地点リストで選んでいる行
static unsigned long listMs = 0;      // 地点リストで最後に操作した時刻
static bool redraw = true;            // 描き直しが必要
static bool okHandled = true;         // 決定ボタンの今の押下を、すでに処理した（起動時から押されていれば、離すまで無視する）

static QuakeAlerts quakeAlerts;
static bool quakeOpen = false;        // 地震の画面を出している（閉じると、rssiMode の画面に戻る）
static Quake shownQuake;              // 表示している地震
static unsigned long quakeOpenMs = 0; // 表示し始めた時刻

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

// ---------- 地震の画面 ----------
// 地震の画面を出す。すでに出ていれば、その地震に替えて、表示時間を数え直す
static void openQuake(const Quake& q) {
  weatherTestStop();
  if (!quakeOpen) {
    if (rssiMode) rssiLeave();  // 表示している間は、スキャンしない
    listOpen = false;
    okHandled = true;           // 押している途中の決定ボタンを、働かせない
    quakeOpen = true;
  }
  shownQuake = q;
  quakeOpenMs = millis();
  updateQuakeName(q.name);
  wakeScreen();
  redraw = true;
}

// 元の画面に戻る
static void closeQuake() {
  quakeOpen = false;
  okHandled = true;
  if (rssiMode) rssiEnter();
  else weatherDayReset();
  wakeScreen();
  redraw = true;
}

// 地震の画面でボタンを押したときは、閉じるだけにする。地震の画面でなければ false
static bool quakeKeyPressed() {
  if (!quakeOpen) return false;
  if (millis() - quakeOpenMs >= QUAKE_KEY_GUARD_MS) closeQuake();
  return true;
}

// ---------- 天気アイコンのテスト ----------
// テストを終えて、普通の表示に戻る。テスト中でなければ false
static bool endWeatherTest() {
  if (!weatherTestStop()) return false;
  weatherDayReset();
  redraw = true;
  return true;
}

// 天気の画面に移って、テストを始める。テスト中なら終える
static void toggleWeatherTest() {
  wakeScreen();
  if (endWeatherTest()) return;
  if (quakeOpen) closeQuake();
  if (rssiMode) toggleMode();
  if (listOpen) closeList();
  okHandled = true;  // 押している途中の決定ボタンを、働かせない
  weatherTestStart();
  redraw = true;
}

// 地震の画面やテストを閉じるだけの押下か（true なら、ボタンの本来の動作をさせない）
static bool closingKeyPressed() { return endWeatherTest() || quakeKeyPressed(); }

// 新しい地震や続報があれば、画面を切り替える
static void quakeScreenUpdate() {
  static Quake quakes[QUAKE_HISTORY_MAX];
  static unsigned long checkMs = 0;
  if (timeSynced() && millis() - checkMs >= 500) {
    checkMs = millis();
    Quake q;
    const QuakeAction action = quakeAlerts.decide(quakes, copyQuakes(quakes), time(nullptr), quakeOpen ? &shownQuake : nullptr, q);
    if (action == QUAKE_OPEN) {
      printQuake("Quake: show", q);
      openQuake(q);
    } else if (action != QUAKE_KEEP) {
      shownQuake = q;
      if (action == QUAKE_EXTEND) quakeOpenMs = millis();
      redraw = true;
    }
  }
  if (!quakeOpen) return;
  if (updateQuakeName(shownQuake.name)) redraw = true;
  if (millis() - quakeOpenMs >= QUAKE_SHOW_MS) closeQuake();
  else operationMs = millis();  // 表示中は、減光も自動スリープもしない
}

// 動作確認用：条件に合う最新の地震（無ければ最新の地震）を、発生からの時間によらず表示する
static void showLatestQuake() {
  static Quake quakes[QUAKE_HISTORY_MAX];
  const int count = copyQuakes(quakes);
  int index = newestQuake(quakes, count, true);
  if (index < 0) index = newestQuake(quakes, count, false);
  if (index < 0) {
    Serial.println("Quake: no data yet");
    return;
  }
  printQuake("Quake: test", quakes[index]);
  quakeAlerts.record(quakes[index], tsunamiAlert(quakes[index]));
  openQuake(quakes[index]);
}

// シリアルから1行を読んで、コマンドを実行する。
//   quake         地震の画面を出す
//   df            FATFS の容量とファイルの一覧を出す
//   format yes    FATFS をフォーマットして再起動する（ファイルはすべて消える）
//   weather test  天気アイコンの全種類を順に表示する（もう一度送るか、ボタンを押すと終わる）
static void handleSerial() {
  static char line[16];
  static size_t length = 0;  // line より長い行は、改行まで読み捨てる
  while (Serial.available() > 0) {
    const char c = (char)Serial.read();
    if (c != '\n' && c != '\r') {
      if (length < sizeof(line)) line[length] = c;
      if (length <= sizeof(line)) length++;
      continue;
    }
    const String command = length <= sizeof(line) ? String(line, length) : String();
    length = 0;
    if (command == "quake") showLatestQuake();
    else if (command == "df") printDiskUsage();
    else if (command == "format yes") formatDisk();
    else if (command == "weather test") toggleWeatherTest();
    else if (command == "format") Serial.println("format: this erases ALL files. Type \"format yes\" to run it");
  }
}

// ---------- 操作 ----------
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
  static bool okShortAllowed = false;  // 減光中の押下は、短押しの機能を働かせない

  if (buttonChanged(upButton)) {
    const bool wasDimmed = dimmed;
    wakeScreen();
    if (upButton.pressed && !closingKeyPressed() && !wasDimmed) moveCursor(-1);
  }
  if (buttonChanged(downButton)) {
    const bool wasDimmed = dimmed;
    wakeScreen();
    if (downButton.pressed && !closingKeyPressed() && !wasDimmed) moveCursor(1);
  }

  if (buttonChanged(okButton)) {
    const bool wasDimmed = dimmed;
    wakeScreen();
    if (okButton.pressed) {
      okHandled = closingKeyPressed();  // 地震の画面やテストを閉じた押下は、戻った先の操作にしない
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
    if (powerButton.pressed) endWeatherTest();
  }
  if (powerButton.pressed && !powerHandled && millis() - powerButton.changedMs >= LONG_PRESS_MS) {
    enterSleep();
  }
}

void setup() {
  Serial.begin(SERIAL_BAUDRATE);
  extendTaskWatchdog();
  sleepStoreBegin();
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
  clearResults();

  // マウントできないときだけフォーマットする（Project9 と同じパーティションなので、置いてあるファイルはそのまま使える）
  const bool fsOk = FFat.begin(true);
  if (fsOk) loadIpConfig();
  else Serial.println("FATFS mount failed. SFTP is disabled");
  netBegin();  // 接続を待つ間に、残りの準備を進める
  clockConfigInit(fsOk);
  placesInit(fsOk);
  uiFontsBegin(fsOk);
  labelLayout();
  if (fsOk) sftpServerBegin();
  weatherBegin();
  fetchBegin();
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
  handleSerial();
  if (uiFontsUpdate(sftpBusy())) {  // 日本語フォントが置かれた
    labelLayout();
    redraw = true;
  }

  // 地震情報は、どの画面でも取得する。取得中は、次のスキャンを始めない
  const bool scanning = rssiMode && !quakeOpen && WiFi.scanComplete() == WIFI_SCAN_RUNNING;
  const bool fetching = fetchUpdate(netConnected() && timeSynced(), !rssiMode, scanning, sftpBusy());
  quakeScreenUpdate();

  if (quakeOpen) {
    // 地震の画面の間は、スキャンも「今日」「明日」の切り替えもしない
  } else if (rssiMode) {
    if (rssiUpdate(sftpBusy() || fetching)) redraw = true;
  } else {
    if (listOpen && millis() - listMs >= LIST_TIMEOUT_MS) closeList();
    if (weatherTesting()) {
      weatherTestUpdate();
      operationMs = millis();  // テスト中は減光しない。終わったら、その時点から数え直す
    } else if (!listOpen) {
      weatherDayUpdate();
    }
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

  if (!dimmed && dimMs > 0 && millis() - operationMs >= dimMs) {
    dimmed = true;
    panel->setBrightness(BRIGHTNESS_DIM);
  }
  // 時計・天気の画面は、時計として使うため自動ではスリープしない
  if (rssiMode && AUTO_SLEEP_MS > 0 && millis() - operationMs >= AUTO_SLEEP_MS && !activityWithin(AUTO_SLEEP_MS)) {
    enterSleep();
  }

  // 転送の進捗。地震の画面と地点リストには出さない
  const TransferChange transfer = transferBarUpdate();
  if (!quakeOpen && !listOpen) {
    if (transfer == TRANSFER_SCREEN) redraw = true;
    else if (transfer == TRANSFER_BAR && !redraw) refreshTransferBar(rssiMode ? TRANSFER_RSSI : TRANSFER_WEATHER);
  }

  if (quakeOpen) {
    if (redraw) drawQuakeScreen(shownQuake);
  } else if (rssiMode) {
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
