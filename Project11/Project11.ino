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

// ---------- バッテリー ----------
static int batteryPercent() {
  uint32_t sum = 0;
  for (int i = 0; i < BATTERY_SAMPLES; i++) sum += analogReadMilliVolts(BATTERY_ADC_PIN);
  const long mv = (long)(sum / BATTERY_SAMPLES) * 2;
  const long percent = (mv - BATTERY_EMPTY_MV) * 100 / (BATTERY_FULL_MV - BATTERY_EMPTY_MV);
  return (int)constrain(percent, 0L, 100L);
}

// ---------- スキャン結果 ----------
static const int CHANNEL_COUNT = 14;
static int maxRssi[CHANNEL_COUNT];       // チャンネルごとの最大 RSSI（AP が無ければ RSSI_MIN）
static int apCount[CHANNEL_COUNT];       // チャンネルごとの AP 数
static float shownRssi[CHANNEL_COUNT];   // 表示中のバーの値（目標値に少しずつ近づける）
static int totalAps = 0;
static bool scanned = false;             // 1回目のスキャンが終わったか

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
  scanned = true;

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
static const int COLUMN_WIDTH = 37;      // 1チャンネルの幅
static const int COLUMN_LEFT = 6;        // 1ch の左端
static const int BAR_WIDTH = 25;
static const int BAR_TOP = 40;           // バーが最大のときの上端
static const int BAR_BOTTOM = 186;       // バーの下端
static const int CH_LABEL_Y = 192;       // チャンネル番号
static const int AP_LABEL_Y = 214;       // AP 数

static const uint16_t COLOR_FRAME = 0x2104;  // バーの枠（暗い灰色）

static Arduino_DataBus* bus = nullptr;
static Arduino_RM67162* panel = nullptr;
static Arduino_Canvas* canvas = nullptr;  // 全画面分をメモリに描いてから転送する（ちらつき防止）

static int battery = 0;
static int shiftX = 0, shiftY = 0;

// 中央寄せで文字を描く（内蔵フォントは 1文字が 6x8 ドット × size）
static void drawCentered(const char* text, int centerX, int y, int size, uint16_t color) {
  canvas->setTextSize(size);
  canvas->setTextColor(color);
  canvas->setCursor(centerX - (int)strlen(text) * 6 * size / 2, y);
  canvas->print(text);
}

static void drawRight(const char* text, int rightX, int y, int size, uint16_t color) {
  canvas->setTextSize(size);
  canvas->setTextColor(color);
  canvas->setCursor(rightX - (int)strlen(text) * 6 * size, y);
  canvas->print(text);
}

static uint16_t rssiColor(int rssi) {
  if (rssi >= RSSI_GOOD) return RGB565_GREEN;
  if (rssi >= RSSI_FAIR) return RGB565_YELLOW;
  return RGB565_RED;
}

static int barHeight(float rssi) {
  const float ratio = (rssi - RSSI_MIN) / (float)(RSSI_MAX - RSSI_MIN);
  return (int)(constrain(ratio, 0.0f, 1.0f) * (BAR_BOTTOM - BAR_TOP) + 0.5f);
}

static void draw() {
  const int x = shiftX, y = shiftY;
  canvas->fillScreen(RGB565_BLACK);

  // 上部の1行：タイトル、合計 AP 数、電池残量
  char text[24];
  canvas->setTextSize(2);
  canvas->setTextColor(RGB565_CYAN);
  canvas->setCursor(COLUMN_LEFT + x, 6 + y);
  canvas->print("WiFi Ch");
  if (scanned) {
    snprintf(text, sizeof(text), "APs %d", totalAps);
  } else {
    snprintf(text, sizeof(text), "SCANNING...");
  }
  drawCentered(text, SCREEN_WIDTH / 2 + x, 6 + y, 2, RGB565_WHITE);
  snprintf(text, sizeof(text), "BAT %d%%", battery);
  drawRight(text, SCREEN_WIDTH - 12 + x, 6 + y, 2, battery <= BATTERY_LOW_PERCENT ? RGB565_RED : RGB565_LIGHTGREY);

  // チャンネルごとのバー
  for (int i = 0; i < CHANNEL_COUNT; i++) {
    const int centerX = COLUMN_LEFT + COLUMN_WIDTH * i + COLUMN_WIDTH / 2 + x;
    const int left = centerX - BAR_WIDTH / 2;
    canvas->drawRect(left - 1, BAR_TOP - 1 + y, BAR_WIDTH + 2, BAR_BOTTOM - BAR_TOP + 2, COLOR_FRAME);

    const int h = barHeight(shownRssi[i]);
    const int top = BAR_BOTTOM - h + y;
    if (h > 0) canvas->fillRect(left, top, BAR_WIDTH, h, rssiColor(maxRssi[i]));

    // バーの上に最大 RSSI（AP が無ければ "--"）
    if (apCount[i] > 0) {
      snprintf(text, sizeof(text), "%d", maxRssi[i]);
      drawCentered(text, centerX, top - 10, 1, RGB565_WHITE);
    } else {
      drawCentered("--", centerX, BAR_BOTTOM - 10 + y, 1, RGB565_DARKGREY);
    }

    // 下にチャンネル番号と AP 数
    snprintf(text, sizeof(text), "%d", i + 1);
    drawCentered(text, centerX, CH_LABEL_Y + y, 2, i == CHANNEL_COUNT - 1 ? RGB565_DARKGREY : RGB565_WHITE);
    snprintf(text, sizeof(text), "%d", apCount[i]);
    drawCentered(text, centerX, AP_LABEL_Y + y, 2, apCount[i] > 0 ? RGB565_LIGHTGREY : RGB565_DARKGREY);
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
  battery = batteryPercent();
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
  static unsigned long scanMs = 0, batteryMs = 0, shiftMs = 0, frameMs = 0;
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

  if (millis() - batteryMs >= BATTERY_INTERVAL_MS) {
    batteryMs = millis();
    const int now = batteryPercent();
    if (now != battery) {
      battery = now;
      redraw = true;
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

  if (!dimmed && millis() - activityMs >= DIM_MS) {
    dimmed = true;
    panel->setBrightness(BRIGHTNESS_DIM);
  }
  if (AUTO_SLEEP_MS > 0 && millis() - activityMs >= AUTO_SLEEP_MS) enterSleep();

  if (redraw) draw();
  delay(5);
}
