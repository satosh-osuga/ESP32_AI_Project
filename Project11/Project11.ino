// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
//
// Project11 : WiFi 電波強度測定器（LILYGO T-Display-S3 AMOLED V1.0）
//
// 2.4GHz の WiFi を繰り返しスキャンし、チャンネル（1-14ch）ごとに、見つかった AP の最大 RSSI をバーで表示する。
// AP には接続しない。スキャンは非同期で行い、約3秒ごとに表示を更新する。

#include <Arduino_GFX_Library.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include <driver/rtc_io.h>
#include <esp_sleep.h>
#include "Settings.h"
#include "Button.h"

// ---------- ボタン ----------
static Button wakeButton = { WAKE_PINS, sizeof(WAKE_PINS), false, false, 0 };
static Button powerButton = { POWER_PINS, sizeof(POWER_PINS), false, false, 0 };

// ---------- スキャン結果 ----------
static const int CHANNEL_COUNT = 14;
static int maxRssi[CHANNEL_COUNT];       // チャンネルごとの最大 RSSI（AP が無ければ RSSI_MIN）
static int apCount[CHANNEL_COUNT];       // チャンネルごとの AP 数
static float shownRssi[CHANNEL_COUNT];   // 表示中のバーの値（目標値に少しずつ近づける）
static int totalAps = 0;

static void clearResults() {
  for (int i = 0; i < CHANNEL_COUNT; i++) {
    maxRssi[i] = RSSI_MIN;
    apCount[i] = 0;
    shownRssi[i] = RSSI_MIN;
  }
}

static void startScan() {
  WiFi.scanNetworks(true, SCAN_SHOW_HIDDEN, false, SCAN_MS_PER_CHANNEL);
}

// スキャン結果を集計する。結果はここで捨てる
static void collectResults(int count) {
  for (int i = 0; i < CHANNEL_COUNT; i++) {
    maxRssi[i] = RSSI_MIN;
    apCount[i] = 0;
  }
  totalAps = 0;
  for (int n = 0; n < count; n++) {
    const int ch = WiFi.channel(n);
    if (ch < 1 || ch > CHANNEL_COUNT) continue;
    const int rssi = WiFi.RSSI(n);
    apCount[ch - 1]++;
    if (rssi > maxRssi[ch - 1]) maxRssi[ch - 1] = rssi;
    totalAps++;
  }
  WiFi.scanDelete();

  // シリアルにはチャンネルごとの最大 RSSI と AP 数だけを出す（SSID は出さない）
  Serial.printf("Scan: %d APs |", totalAps);
  for (int i = 0; i < CHANNEL_COUNT; i++) {
    if (apCount[i] > 0) {
      Serial.printf(" %d:%d/%d", i + 1, maxRssi[i], apCount[i]);
    } else {
      Serial.printf(" %d:--/0", i + 1);
    }
  }
  Serial.println();
}

// バーを目標値に近づける。まだ動いていれば true
static bool stepBars() {
  bool moving = false;
  for (int i = 0; i < CHANNEL_COUNT; i++) {
    const float target = (float)maxRssi[i];
    const float diff = target - shownRssi[i];
    if (fabsf(diff) < 0.5f) {
      shownRssi[i] = target;
    } else {
      shownRssi[i] += diff * BAR_SMOOTHING;
      moving = true;
    }
  }
  return moving;
}

// ---------- 画面 ----------
static const int SCREEN_WIDTH = 536;
static const int SCREEN_HEIGHT = 240;

// バーの配置（焼き付き対策のずらし分 6 ドットを残す）
static const int BAR_WIDTH = 36;         // 1本の幅
static const int BAR_SPACING = 1;        // 隣のバーとの間隔
static const int COLUMN_LEFT = 6;        // 1ch の左端（14本で 517 ドット）
static const int DBM_LABEL_Y = 2;        // バーの上の最大 RSSI（size 2 で高さ 16）
static const int BLOCK_HEIGHT = 6;       // 1ブロックの高さ
static const int BLOCK_GAP = 2;          // ブロック間の縦のすき間
static const int BLOCK_COUNT = 24;       // 1本のブロック数
static const int BAR_BOTTOM = 212;       // バーの下端（この1つ上の行まで描く）
static const int BAR_TOP = BAR_BOTTOM - (BLOCK_COUNT * (BLOCK_HEIGHT + BLOCK_GAP) - BLOCK_GAP);  // = 22
static const int CH_LABEL_Y = 216;       // チャンネル番号（size 2 で高さ 16）

static const uint16_t COLOR_BLOCK_OFF = 0x2104;  // 消灯ブロック（ごく暗い灰色）

static Arduino_DataBus* bus = nullptr;
static Arduino_RM67162* panel = nullptr;
static Arduino_Canvas* canvas = nullptr;  // 全画面分をメモリに描いてから転送する（ちらつき防止）

static int shiftX = 0, shiftY = 0;

// 中央寄せで文字を描く（内蔵フォントは 1文字が 6x8 ドット × size）
static void drawCentered(const char* text, int centerX, int y, int size, uint16_t color) {
  canvas->setTextSize(size);
  canvas->setTextColor(color);
  canvas->setCursor(centerX - (int)strlen(text) * 6 * size / 2, y);
  canvas->print(text);
}

static uint16_t rssiColor(int rssi) {
  if (rssi >= RSSI_GOOD) return RGB565_GREEN;
  if (rssi >= RSSI_FAIR) return RGB565_YELLOW;
  return RGB565_RED;
}

// 点灯するブロック数
static int litBlocks(float rssi) {
  const float ratio = (rssi - RSSI_MIN) / (float)(RSSI_MAX - RSSI_MIN);
  return (int)(constrain(ratio, 0.0f, 1.0f) * BLOCK_COUNT + 0.5f);
}

static void draw() {
  const int x = shiftX, y = shiftY;
  canvas->fillScreen(RGB565_BLACK);

  char text[8];
  for (int i = 0; i < CHANNEL_COUNT; i++) {
    const int left = COLUMN_LEFT + (BAR_WIDTH + BAR_SPACING) * i + x;
    const int centerX = left + BAR_WIDTH / 2;

    // ブロックを下から積む。点灯分はそのチャンネルの最大 RSSI で色分け、消灯分は暗い灰色（枠の代わり）
    const int lit = litBlocks(shownRssi[i]);
    const uint16_t litColor = rssiColor(maxRssi[i]);
    for (int k = 0; k < BLOCK_COUNT; k++) {
      const int blockBottom = BAR_BOTTOM - k * (BLOCK_HEIGHT + BLOCK_GAP) + y;
      canvas->fillRect(left, blockBottom - BLOCK_HEIGHT, BAR_WIDTH, BLOCK_HEIGHT, k < lit ? litColor : COLOR_BLOCK_OFF);
    }

    // バーの上に最大 RSSI（AP が無ければ "--"）。幅に収まらない4文字のときだけ小さくする
    if (apCount[i] > 0) {
      snprintf(text, sizeof(text), "%d", maxRssi[i]);
      if ((int)strlen(text) * 12 <= BAR_WIDTH) {
        drawCentered(text, centerX, DBM_LABEL_Y + y, 2, RGB565_WHITE);
      } else {
        drawCentered(text, centerX, DBM_LABEL_Y + 4 + y, 1, RGB565_WHITE);
      }
    } else {
      drawCentered("--", centerX, DBM_LABEL_Y + y, 2, RGB565_DARKGREY);
    }

    // バーの下にチャンネル番号
    snprintf(text, sizeof(text), "%d", i + 1);
    drawCentered(text, centerX, CH_LABEL_Y + y, 2, i == CHANNEL_COUNT - 1 ? RGB565_DARKGREY : RGB565_WHITE);
  }
  canvas->flush();
}

static bool displayInit() {
  bus = new Arduino_ESP32QSPI(TFT_CS_PIN, TFT_SCK_PIN, TFT_D0_PIN, TFT_D1_PIN, TFT_D2_PIN, TFT_D3_PIN);
  panel = new Arduino_RM67162(bus, TFT_RST_PIN, DISPLAY_ROTATION);
  canvas = new Arduino_Canvas(SCREEN_WIDTH, SCREEN_HEIGHT, panel);
  if (!canvas->begin()) return false;
  panel->setBrightness(BRIGHTNESS_NORMAL);
  return true;
}

// ---------- スリープ ----------
// ディープスリープに入る。電源ボタンを押すと復帰する（復帰は再起動と同じで setup() から始まる）
static void enterSleep() {
  Serial.println("Entering sleep");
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
static unsigned long activityMs = 0;  // 最後に操作した時刻
static bool dimmed = false;

static void wakeScreen() {
  activityMs = millis();
  if (dimmed) {
    dimmed = false;
    panel->setBrightness(BRIGHTNESS_NORMAL);
  }
}

void setup() {
  Serial.begin(SERIAL_BAUDRATE);
  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, LOW);

  // スリープで RTC 側に切り替えたピンを、通常の GPIO に戻す
  for (uint8_t pin : POWER_PINS) rtc_gpio_deinit((gpio_num_t)pin);
  buttonInit(wakeButton);
  buttonInit(powerButton);

  if (!displayInit()) {
    Serial.println("Display init failed");
    while (true) delay(1000);
  }
  clearResults();
  draw();

  // 接続はせず、スキャンだけに使う
  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  const esp_err_t err = esp_wifi_set_country_code(WIFI_COUNTRY, false);
  if (err != ESP_OK) Serial.printf("Country code failed: %d\n", (int)err);
  startScan();
  activityMs = millis();
}

void loop() {
  static bool powerHandled = true;  // 起動時から押されている電源ボタンは無視する
  static unsigned long scanMs = 0, shiftMs = 0, frameMs = 0;
  static int shiftStep = 0;
  static bool animating = false;
  bool redraw = false;

  if (buttonChanged(wakeButton)) wakeScreen();

  if (buttonChanged(powerButton)) {
    powerHandled = false;
    wakeScreen();
  }
  if (powerButton.pressed && !powerHandled && millis() - powerButton.changedMs >= LONG_PRESS_MS) {
    enterSleep();
  }

  // 非同期スキャン：終わったら集計し、前回の開始から SCAN_INTERVAL_MS 経ったら次を始める
  const int16_t result = WiFi.scanComplete();
  if (result >= 0) {
    collectResults(result);
    animating = true;
  }
  if (result != WIFI_SCAN_RUNNING && millis() - scanMs >= SCAN_INTERVAL_MS) {
    if (result == WIFI_SCAN_FAILED) WiFi.scanDelete();
    scanMs = millis();
    startScan();
  }

  if (animating && millis() - frameMs >= FRAME_MS) {
    frameMs = millis();
    animating = stepBars();
    redraw = true;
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

  if (!dimmed && millis() - activityMs >= DIM_MS) {
    dimmed = true;
    panel->setBrightness(BRIGHTNESS_DIM);
  }
  if (AUTO_SLEEP_MS > 0 && millis() - activityMs >= AUTO_SLEEP_MS) enterSleep();

  if (redraw) draw();
  delay(5);
}
