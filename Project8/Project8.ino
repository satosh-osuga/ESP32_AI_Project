// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
//
// Project8 : iPhone 用カメラシャッターリモコン（LILYGO T-Display-S3 AMOLED V1.0）
//
// Bluetooth LE の HID 機器（キーボード＋コンシューマーコントロール）として iPhone に接続し、
// ボタンを押すと「音量を上げる」を送る。iPhone のカメラアプリは音量ボタンでシャッターが切れる。
// 押している間はキーを押したままにするので、長押しの動作は iPhone 本体の音量ボタンと同じになる。

#include <Arduino_GFX_Library.h>
#include <BLE.h>
#include <hid/HIDTypes.h>
#include <driver/rtc_io.h>
#include <esp_sleep.h>
#include "Settings.h"
#include "Button.h"

// ---------- HID ----------
static const uint8_t REPORT_ID_KEYBOARD = 1;
static const uint8_t REPORT_ID_CONSUMER = 2;
static const uint8_t KEY_VOLUME_UP = 0x01;  // レポートのビット0

// 市販のシャッターリモコンに合わせて、キーボードと、音量上げの1ビットを持つコンシューマーコントロールで構成する。
// キーボードのキーは送らない。接続中は iPhone の画面キーボードが表示されないことがある
static const uint8_t REPORT_MAP[] = {
  USAGE_PAGE(1), 0x01,                  // Generic Desktop
  USAGE(1), 0x06,                       // Keyboard
  COLLECTION(1), 0x01,                  // Application
  REPORT_ID(1), REPORT_ID_KEYBOARD,
  USAGE_PAGE(1), 0x07,                  // Keyboard/Keypad
  USAGE_MINIMUM(1), 0xE0,               // 修飾キー
  USAGE_MAXIMUM(1), 0xE7,
  LOGICAL_MINIMUM(1), 0x00,
  LOGICAL_MAXIMUM(1), 0x01,
  REPORT_SIZE(1), 0x01,
  REPORT_COUNT(1), 0x08,
  HIDINPUT(1), 0x02,
  REPORT_SIZE(1), 0x08,
  REPORT_COUNT(1), 0x01,
  HIDINPUT(1), 0x01,                    // 予約
  LOGICAL_MINIMUM(1), 0x00,
  LOGICAL_MAXIMUM(1), 0x65,
  USAGE_MINIMUM(1), 0x00,
  USAGE_MAXIMUM(1), 0x65,
  REPORT_SIZE(1), 0x08,
  REPORT_COUNT(1), 0x06,
  HIDINPUT(1), 0x00,                    // 同時押し6キー
  END_COLLECTION(0),
  USAGE_PAGE(1), 0x0C,                  // Consumer
  USAGE(1), 0x01,                       // Consumer Control
  COLLECTION(1), 0x01,                  // Application
  REPORT_ID(1), REPORT_ID_CONSUMER,
  LOGICAL_MINIMUM(1), 0x00,
  LOGICAL_MAXIMUM(1), 0x01,
  REPORT_SIZE(1), 0x01,
  REPORT_COUNT(1), 0x01,
  USAGE(1), 0xE9,                       // Volume Up
  HIDINPUT(1), 0x02,                    // Data, Variable, Absolute
  REPORT_SIZE(1), 0x07,
  REPORT_COUNT(1), 0x01,
  HIDINPUT(1), 0x01,                    // 残り7ビットは詰め物
  END_COLLECTION(0)
};

static BLEHIDDevice* hid = nullptr;
static BLECharacteristic inputReport;
static volatile bool connected = false;

// iPhone がキー入力の通知を受け取る状態（ペアリングが終わり、通知を有効にした状態）
static bool hostReady() {
  return connected && inputReport.getSubscribedCount() > 0;
}

static void sendKey(uint8_t bits) {
  if (!hostReady()) {
    Serial.println("Key not sent: iPhone is not ready");
    return;
  }
  inputReport.setValue(&bits, 1);
  Serial.printf("Key 0x%02X\n", bits);
  inputReport.notify();  // 送信の結果は onStatus で出す（notify() の戻り値は失敗でも OK になる）
}

static bool bleInit() {
  if (!BLE.begin(BLE_DEVICE_NAME)) return false;

  // HID は暗号化した接続が必要。PIN なしのペアリングで、鍵は保存して次回から自動で接続する
  BLESecurity security = BLE.getSecurity();
  security.setIOCapability(BLEIOCapability::NoInputNoOutput);
  security.setAuthenticationMode(true, false, true);
  security.onAuthenticationComplete([](const BLEConnInfo& conn, bool success) {
    Serial.printf("Pairing %s (encrypted=%d bonded=%d)\n", success ? "OK" : "failed", conn.isEncrypted(), conn.isBonded());
  });

  BLEServer server = BLE.createServer();
  server.onConnect([](BLEServer, const BLEConnInfo& conn) {
    connected = true;
    Serial.println("BLE connected");
    // 機器の側から暗号化を要求する。要求しないと iPhone はペアリングせず、キー入力も自動接続も働かない
    const BTStatus status = BLE.getSecurity().startSecurity(conn);
    if (!status) Serial.printf("Security request failed: %s\n", status.toString());
  });
  server.onDisconnect([](BLEServer, const BLEConnInfo&, uint8_t reason) {
    connected = false;
    Serial.printf("BLE disconnected (reason 0x%02X)\n", reason);
    BLE.startAdvertising();
  });

  hid = new BLEHIDDevice(server);
  hid->manufacturer("LILYGO");
  hid->pnp(0x02, 0x303A, 0x8001, 0x0100);  // 0x303A は Espressif の USB ベンダーID
  hid->hidInfo(0x00, 0x01);
  hid->reportMap(REPORT_MAP, sizeof(REPORT_MAP));
  hid->inputReport(REPORT_ID_KEYBOARD);  // 宣言だけで、送信はしない
  inputReport = hid->inputReport(REPORT_ID_CONSUMER);
  inputReport.onSubscribe([](BLECharacteristic&, const BLEConnInfo&, uint16_t value) {
    Serial.printf("Subscribe 0x%04X\n", value);
  });
  inputReport.onStatus([](BLECharacteristic&, BLECharacteristic::NotifyStatus status, uint32_t code) {
    if (status == BLECharacteristic::SUCCESS_NOTIFY) {
      Serial.println("Notify OK");
    } else {
      Serial.printf("Notify failed (status=%d code=%u)\n", (int)status, (unsigned)code);
    }
  });
  server.start();

  BLEAdvertising advertising = BLE.getAdvertising();
  advertising.setAppearance(BLE_APPEARANCE_HID_KEYBOARD);
  advertising.setScanResponse(true);
  advertising.start();
  return true;
}

// ---------- ボタン ----------
static Button shutterButton = { SHUTTER_PINS, sizeof(SHUTTER_PINS), false, false, 0 };
static Button powerButton = { POWER_PINS, sizeof(POWER_PINS), false, false, 0 };

// ---------- バッテリー ----------
static int batteryPercent() {
  uint32_t sum = 0;
  for (int i = 0; i < BATTERY_SAMPLES; i++) sum += analogReadMilliVolts(BATTERY_ADC_PIN);
  const long mv = (long)(sum / BATTERY_SAMPLES) * 2;
  const long percent = (mv - BATTERY_EMPTY_MV) * 100 / (BATTERY_FULL_MV - BATTERY_EMPTY_MV);
  return (int)constrain(percent, 0L, 100L);
}

// ---------- 画面 ----------
static const int SCREEN_WIDTH = 536;
static const int SCREEN_HEIGHT = 240;

static Arduino_DataBus* bus = nullptr;
static Arduino_RM67162* panel = nullptr;
static Arduino_Canvas* canvas = nullptr;  // 全画面分をメモリに描いてから転送する（ちらつき防止）

static int battery = 0;
static int shotCount = 0;
static int shiftX = 0, shiftY = 0;

// 中央寄せで文字を描く（内蔵フォントは 1文字が 6x8 ドット × size）
static void drawCentered(const char* text, int centerX, int y, int size, uint16_t color) {
  canvas->setTextSize(size);
  canvas->setTextColor(color);
  canvas->setCursor(centerX - (int)strlen(text) * 6 * size / 2, y);
  canvas->print(text);
}

static void draw() {
  const bool link = hostReady();
  const bool pressed = link && shutterButton.pressed;
  const int x = shiftX, y = shiftY;
  canvas->fillScreen(RGB565_BLACK);

  // 左側：シャッターの丸
  const uint16_t ring = link ? RGB565_WHITE : RGB565_DARKGREY;
  canvas->fillCircle(120 + x, 120 + y, 86, ring);
  canvas->fillCircle(120 + x, 120 + y, 76, RGB565_BLACK);
  canvas->fillCircle(120 + x, 120 + y, pressed ? 60 : 68, pressed ? RGB565_RED : ring);

  // 右側：状態
  const int cx = 370 + x;
  if (link) {
    drawCentered("CONNECTED", cx, 40 + y, 4, RGB565_GREEN);
    char text[24];
    snprintf(text, sizeof(text), "SHOTS %d", shotCount);
    drawCentered(text, cx, 110 + y, 4, RGB565_WHITE);
  } else {
    drawCentered(connected ? "PAIRING..." : "WAITING...", cx, 40 + y, 4, RGB565_ORANGE);
    drawCentered("iPhone: Settings > Bluetooth", cx, 100 + y, 2, RGB565_LIGHTGREY);
    drawCentered(BLE_DEVICE_NAME, cx, 130 + y, 2, RGB565_WHITE);
  }

  char text[24];
  snprintf(text, sizeof(text), "BATTERY %d%%", battery);
  drawCentered(text, cx, 190 + y, 2, battery <= BATTERY_LOW_PERCENT ? RGB565_RED : RGB565_LIGHTGREY);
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
  sendKey(0);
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
  buttonInit(shutterButton);
  buttonInit(powerButton);

  if (!displayInit()) {
    Serial.println("Display init failed");
    while (true) delay(1000);
  }
  battery = batteryPercent();

  if (!bleInit()) {
    Serial.println("BLE init failed");
    canvas->fillScreen(RGB565_BLACK);
    drawCentered("BLE ERROR", SCREEN_WIDTH / 2, 104, 4, RGB565_RED);
    canvas->flush();
    while (true) delay(1000);
  }
  hid->setBatteryLevel(battery);
  draw();
  activityMs = millis();
}

void loop() {
  static bool shownConnected = false;
  static bool shownReady = false;
  static bool powerHandled = true;  // 起動時から押されている電源ボタンは無視する
  static unsigned long batteryMs = 0, shiftMs = 0;
  static int shiftStep = 0;
  bool redraw = false;

  if (buttonChanged(shutterButton)) {
    sendKey(shutterButton.pressed ? KEY_VOLUME_UP : 0);  // 描画より先に送る
    if (shutterButton.pressed && hostReady()) shotCount++;
    wakeScreen();
    redraw = true;
  }

  if (buttonChanged(powerButton)) {
    powerHandled = false;
    wakeScreen();
  }
  if (powerButton.pressed && !powerHandled && millis() - powerButton.changedMs >= LONG_PRESS_MS) {
    enterSleep();
  }

  const bool ready = hostReady();
  if (connected != shownConnected || ready != shownReady) {
    shownConnected = connected;
    shownReady = ready;
    Serial.printf("State: connected=%d ready=%d\n", shownConnected, shownReady);
    if (shownReady) hid->setBatteryLevel(battery);
    wakeScreen();
    redraw = true;
  }

  if (millis() - batteryMs >= BATTERY_INTERVAL_MS) {
    batteryMs = millis();
    const int now = batteryPercent();
    if (now != battery) {
      battery = now;
      hid->setBatteryLevel(battery);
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
