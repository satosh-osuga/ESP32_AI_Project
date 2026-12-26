// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef MASTER_H
#define MASTER_H

// 親（T-Display-S3 AMOLED）：画面、ボタン、周波数と電圧の計算

#include <Arduino_GFX_Library.h>
#include "Settings.h"
#include "Button.h"
#include "Link.h"

static HardwareSerial& childUart = Serial1;
static LinkParser childParser;
static bool connected = false;
static unsigned long pongMs = 0;

// ---------- 状態 ----------
struct Measure {
  float hz;                // 0 なら求められない
  float high, low;         // 入力の電圧（V）
};

static Frame frame;        // 直近の1画面。channels が 0 なら、まだ無い
static Measure measures[CHANNELS];
static int timebase = TIMEBASE_DEFAULT;
static bool hold = false;
static bool screenOff = false;
static bool dirty = true;             // 画面を描き直す
static unsigned long activityMs = 0;  // 最後に操作した時刻

static uint32_t seq = 0;
static bool waiting = false;          // seq の返事を待っている
static unsigned long requestMs = 0;
static uint32_t drawnFrames = 0, resends = 0;

static Button playButton = { PLAY_PINS, sizeof(PLAY_PINS), false, false, 0 };

static float inputVolts(int ch, float mv) {
  return (mv - INPUT_OFFSET_MV[ch]) / INPUT_GAIN[ch] / 1000;
}

// ---------- 画面 ----------
static const int SCREEN_WIDTH = 536;
static const int SCREEN_HEIGHT = 240;
static const int PLOT_X = 32;
static const int PLOT_Y = 20;
static const int PLOT_WIDTH = POINTS;
static const int PLOT_HEIGHT = 181;
static const int VOLT_HEIGHT = 33;                             // 1V の高さ
static const int VOLT_MAX = 5;
static const int ZERO_Y = PLOT_Y + 8 + VOLT_MAX * VOLT_HEIGHT; // 0V の位置。上下に少し余白を付ける
static const uint16_t CHANNEL_COLORS[CHANNELS] = { RGB565(0x30, 0xFF, 0x60), RGB565(0xFF, 0xE0, 0x20) };
static const uint16_t GRID_COLOR = RGB565(0x30, 0x38, 0x48);
static const uint16_t ZERO_COLOR = RGB565(0x90, 0x98, 0xA8);

static Arduino_DataBus* bus = nullptr;
static Arduino_RM67162* panel = nullptr;
static Arduino_Canvas* canvas = nullptr;

static bool displayInit() {
  bus = new Arduino_ESP32QSPI(TFT_CS_PIN, TFT_SCK_PIN, TFT_D0_PIN, TFT_D1_PIN, TFT_D2_PIN, TFT_D3_PIN);
  panel = new Arduino_RM67162(bus, TFT_RST_PIN, DISPLAY_ROTATION);
  canvas = new Arduino_Canvas(SCREEN_WIDTH, SCREEN_HEIGHT, panel);
  if (!canvas->begin()) return false;
  canvas->setTextWrap(false);
  panel->setBrightness(BRIGHTNESS_NORMAL);
  return true;
}

static void drawText(int x, int y, uint16_t color, const char* text) {
  canvas->setTextSize(2);
  canvas->setTextColor(color);
  canvas->setCursor(x, y);
  canvas->print(text);
}

static void drawGrid() {
  for (int x = 0; x <= PLOT_WIDTH; x += POINTS_PER_DIV) canvas->drawFastVLine(PLOT_X + x, PLOT_Y, PLOT_HEIGHT, GRID_COLOR);
  for (int v = 1; v <= VOLT_MAX; v++) canvas->drawFastHLine(PLOT_X, ZERO_Y - v * VOLT_HEIGHT, PLOT_WIDTH, GRID_COLOR);
  canvas->drawFastHLine(PLOT_X, ZERO_Y, PLOT_WIDTH, ZERO_COLOR);
  drawText(4, ZERO_Y - 7, ZERO_COLOR, "0V");
  drawText(4, ZERO_Y - VOLT_MAX * VOLT_HEIGHT - 7, ZERO_COLOR, "5V");
}

// 実測のサンプル間隔が設定値と違っても、目盛りの時間と合うように、トリガー点を基準に横の位置を決める
static void drawWave(int ch) {
  const float step = (float)frame.intervalNs / TIMEBASES[frame.timebase].pointNs;
  int lastX = 0, lastY = 0;
  for (int i = 0; i < POINTS; i++) {
    const int x = PLOT_X + lroundf(TRIGGER_POINT + (i - TRIGGER_POINT) * step);
    const int volts = ZERO_Y - lroundf(inputVolts(ch, frame.mv[ch][i]) * VOLT_HEIGHT);
    const int y = constrain(volts, PLOT_Y, PLOT_Y + PLOT_HEIGHT - 2);
    if (i > 0 && lastX >= PLOT_X && x < PLOT_X + PLOT_WIDTH) {
      canvas->drawLine(lastX, lastY, x, y, CHANNEL_COLORS[ch]);
      canvas->drawLine(lastX, lastY + 1, x, y + 1, CHANNEL_COLORS[ch]);  // 見やすいように太くする
    }
    lastX = x;
    lastY = y;
  }
}

static void formatFrequency(char* text, size_t size, float hz) {
  if (hz <= 0) {
    snprintf(text, size, "---");
  } else if (hz < 1000) {
    snprintf(text, size, "%.1fHz", hz);
  } else {
    snprintf(text, size, hz < 100000 ? "%.2fkHz" : "%.1fkHz", hz / 1000);
  }
}

static const char* triggerName() {
  return !connected ? "NO LINK" : frame.channels > 0 && frame.triggered ? "TRIG" : "AUTO";
}

static void drawScreen() {
  char text[SCREEN_WIDTH / 12 + 1];  // 大きさ2で画面に入る文字数まで。長すぎる分は切る
  canvas->fillScreen(RGB565_BLACK);
  drawGrid();
  for (int ch = frame.channels - 1; ch >= 0; ch--) drawWave(ch);
  if (frame.channels > 0 && frame.triggered) {
    const int x = PLOT_X + TRIGGER_POINT;
    canvas->fillTriangle(x - 6, PLOT_Y, x + 6, PLOT_Y, x, PLOT_Y + 9, RGB565_WHITE);
  }

  snprintf(text, sizeof(text), "%s/div", TIMEBASES[timebase].name);
  drawText(PLOT_X, 1, RGB565_WHITE, text);
  drawText(176, 1, hold ? RGB565_ORANGE : RGB565_WHITE, hold ? "HOLD" : "RUN");
  drawText(248, 1, connected ? RGB565_WHITE : RGB565_RED, triggerName());
  if (channelsOf(TIMEBASES[timebase]) == 1) drawText(356, 1, RGB565_WHITE, "CH1 ONLY");

  for (int ch = 0; ch < frame.channels; ch++) {
    const Measure& m = measures[ch];
    char hz[12];
    formatFrequency(hz, sizeof(hz), m.hz);
    snprintf(text, sizeof(text), "CH%d %-9s MAX%5.2f MIN%5.2f P-P%5.2fV", ch + 1, hz, m.high, m.low, m.high - m.low);
    drawText(4, 205 + ch * 18, CHANNEL_COLORS[ch], text);
  }
  canvas->flush();
}

// ---------- 測定の要求と返事 ----------
static void sendRequest() {
  const Request request = { seq, (uint32_t)timebase };
  linkSend(childUart, LINK_REQUEST, &request);
  waiting = true;
  requestMs = millis();
}

// 測定に掛かる時間の2倍（実際のサンプル周波数が低い場合の分）に、余裕を足す
static unsigned long requestTimeout() {
  return 2 * (uint64_t)TIMEBASES[timebase].pointNs * CAPTURE_POINTS / 1000000 + REQUEST_MARGIN_MS;
}

// 待っている返事を捨てて、次に新しく要求する
static void restartRequest() {
  seq++;
  waiting = false;
}

static void onFrame(const uint8_t* body) {
  uint32_t replySeq;
  memcpy(&replySeq, body, sizeof(replySeq));
  if (!waiting || replySeq != seq) return;
  restartRequest();
  memcpy(&frame, body, sizeof(frame));
  if (frame.timebase >= TIMEBASE_COUNT || frame.channels > CHANNELS || frame.intervalNs == 0) {
    frame.channels = 0;
    return;
  }
  for (int ch = 0; ch < frame.channels; ch++) {
    const Range r = waveRange(frame.mv[ch], POINTS);
    measures[ch].hz = waveFrequency(frame.mv[ch], POINTS, frame.intervalNs, MIN_SWING_MV * INPUT_GAIN[ch]);
    measures[ch].high = inputVolts(ch, r.high);
    measures[ch].low = inputVolts(ch, r.low);
  }
  drawnFrames++;
  dirty = true;
}

static void linkUpdate() {
  static unsigned long pingMs = 0;
  while (linkPoll(childUart, childParser)) {
    if (childParser.buf[2] == LINK_FRAME) {
      pongMs = millis();  // 遅い時間軸では、測定中の PONG が遅れる
      onFrame(childParser.buf + LINK_HEADER);
    } else if (childParser.buf[2] == LINK_PONG) {
      pongMs = millis();
      if (!connected) {
        connected = dirty = true;
        Serial.println("ESP32 connected");
      }
    }
  }
  if (millis() - pingMs >= PING_INTERVAL_MS) {
    pingMs = millis();
    linkSend(childUart, LINK_PING);
  }
  if (connected && millis() - pongMs >= PONG_TIMEOUT_MS) {
    connected = false;
    dirty = true;
    restartRequest();
    Serial.println("ESP32 disconnected (no reply)");
  }

  if (!connected || hold || screenOff) return;
  if (!waiting) {
    sendRequest();
  } else if (millis() - requestMs >= requestTimeout()) {
    resends++;
    sendRequest();  // 番号は変えない。遅れて届いた返事も使える
  }
}

// 短押し（離したとき）は次の時間軸、長押しは HOLD と RUN。消灯中は、点灯するだけ
static void buttonPoll() {
  static unsigned long pressMs = 0;
  static bool handled = true;  // 今の押下は処理済み（起動時に押されていた分を含む）
  if (buttonChanged(playButton)) {
    activityMs = millis();
    if (playButton.pressed) {
      pressMs = millis();
      handled = screenOff;
      if (screenOff) {
        screenOff = false;
        dirty = true;
        panel->displayOn();
        panel->setBrightness(BRIGHTNESS_NORMAL);
      }
    } else if (!handled) {
      timebase = (timebase + 1) % TIMEBASE_COUNT;
      hold = false;
      frame.channels = 0;  // 前の時間軸の波形は消す
      restartRequest();
      dirty = true;
    }
  }
  if (playButton.pressed && !handled && millis() - pressMs >= LONG_PRESS_MS) {
    handled = true;
    hold = !hold;
    restartRequest();
    dirty = true;
  }
}

// ---------- シリアル ----------
static void report() {
  static unsigned long reportMs = 0;
  const unsigned long elapsed = millis() - reportMs;
  if (elapsed < REPORT_INTERVAL_MS) return;
  reportMs = millis();
  Serial.printf("%s/div %s %s", TIMEBASES[timebase].name, hold ? "HOLD" : "RUN", triggerName());
  for (int ch = 0; ch < frame.channels; ch++) {
    char hz[12];
    formatFrequency(hz, sizeof(hz), measures[ch].hz);
    Serial.printf(" | CH%d f=%s max=%.2fV min=%.2fV", ch + 1, hz, measures[ch].high, measures[ch].low);
  }
  Serial.printf(" | interval=%uns fps=%.1f crcErr=%u resend=%u%s\n", (unsigned)(frame.channels > 0 ? frame.intervalNs : 0),
                drawnFrames * 1000.0f / elapsed, (unsigned)childParser.crcErrors, (unsigned)resends,
                selfTestOk ? "" : " SELF TEST FAILED");
  drawnFrames = 0;
}

// w で、直近の1画面を出す（ADC の入力の mV）
static void dumpWave() {
  if (Serial.read() != 'w') return;
  if (frame.channels == 0) Serial.println("no data");
  for (int ch = 0; ch < frame.channels; ch++) {
    Serial.printf("CH%d", ch + 1);
    for (int i = 0; i < POINTS; i++) Serial.printf(",%u", frame.mv[ch][i]);
    Serial.println();
  }
}

static void roleSetup() {
  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, LOW);
  buttonInit(playButton);
  if (!displayInit()) {
    Serial.println("Display or memory init failed");
    while (true) delay(1000);
  }
  linkBegin(childUart, CHILD_RX_PIN, CHILD_TX_PIN);
  seq = esp_random();  // 親だけが再起動したとき、子に残っている前回の返事と番号が重ならないようにする
  activityMs = millis();
}

static void roleLoop() {
  buttonPoll();
  linkUpdate();
  report();
  dumpWave();

  if (!screenOff && millis() - activityMs >= OFF_MS) {
    screenOff = true;
    restartRequest();
    panel->setBrightness(0);
    panel->displayOff();
    Serial.println("Screen off");
  }
  if (dirty && !screenOff) {
    dirty = false;
    drawScreen();
  }
  delay(1);
}

#endif  // MASTER_H
