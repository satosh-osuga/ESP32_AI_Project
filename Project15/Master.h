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
  bool kilo;               // 周波数を kHz で表示する
  float high, low;         // 入力の電圧（V）
};

static Frame frame;        // 直近の1画面。channels が 0 なら、まだ無い
static Measure measures[CHANNELS];
static int timebase = TIMEBASE_DEFAULT;
static uint8_t channels = CHANNELS_BOTH;  // 測るチャンネル
static int voltRange = 0;                 // VOLT_RANGES の番号
static bool hold = false;
static bool screenOff = false;
static bool dirty = true;             // 画面を描き直す
static unsigned long activityMs = 0;  // 最後に操作した時刻

static uint32_t seq = 0;
static bool waiting = false;          // seq の返事を待っている
static unsigned long requestMs = 0;
static uint32_t drawnFrames = 0, resends = 0;

static float inputVolts(int ch, float mv) {
  return (mv - INPUT_OFFSET_MV[ch]) / INPUT_GAIN[ch] / 1000;
}

// ---------- 画面 ----------
static const int SCREEN_WIDTH = 536;
static const int SCREEN_HEIGHT = 240;
static const int LINE_HEIGHT = 18;
static const int PLOT_X = 28;          // 左の余白には、電圧の目盛りを書く
static const int PLOT_Y = LINE_HEIGHT; // 上の1行分は空ける
static const int PLOT_RIGHT = PLOT_X + POINTS;
static const int DIV_HEIGHT = 40;
static const int ZERO_Y = PLOT_Y + 5 * DIV_HEIGHT;     // 0V の位置。波形の領域の下端
static const int CENTER_Y = (PLOT_Y + ZERO_Y) / 2;     // 拡大したときに、波形の中間を置く位置
static const int INFO_X = PLOT_RIGHT + 4;

struct VoltRange {
  const char* name;
  float volts;    // 1マスの電圧
  int labelDivs;  // 電圧の文字を書く線（0V から何マス目か）。余白に収まるように、2文字になる線を選ぶ
  bool centered;  // 0V を下端に置くと波形が画面から出るので、波形の中間を画面の中央に置く
};

static const VoltRange VOLT_RANGES[] = { { "1V", 1, 5, false }, { "0.5V", 0.5, 4, false }, { "0.2V", 0.2, 0, true }, { "0.1V", 0.1, 0, true } };
static const int VOLT_RANGE_COUNT = sizeof(VOLT_RANGES) / sizeof(VOLT_RANGES[0]);
static float centers[CHANNELS];        // 画面の中央の電圧
static const uint16_t CHANNEL_COLORS[CHANNELS] = { RGB565(0x30, 0xFF, 0x60), RGB565(0xFF, 0xE0, 0x20) };
static const uint16_t GRID_COLOR = RGB565(0x30, 0x38, 0x48);
static const uint16_t ZERO_COLOR = RGB565(0x90, 0x98, 0xA8);
static const uint16_t STATUS_BACK_COLOR = RGB565(0x40, 0x40, 0x40);
static const uint16_t NO_LINK_COLOR = RGB565(0xFF, 0x70, 0x70);  // 灰色の上で読めるように、明るい赤にする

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
  const VoltRange& range = VOLT_RANGES[voltRange];
  const int baseY = range.centered ? CENTER_Y : ZERO_Y;
  for (int x = PLOT_X; x <= PLOT_RIGHT; x += POINTS_PER_DIV) canvas->drawFastVLine(x, PLOT_Y, ZERO_Y - PLOT_Y + 1, GRID_COLOR);
  for (int y = PLOT_Y + (baseY - PLOT_Y) % DIV_HEIGHT; y <= ZERO_Y; y += DIV_HEIGHT) {
    canvas->drawFastHLine(PLOT_X, y, POINTS + 1, y == baseY ? ZERO_COLOR : GRID_COLOR);
  }
}

// 半マス単位に丸める。境目の電圧でふらつかないように、中間が大きくずれたときだけ変える
static void updateCenter(int ch) {
  const float middle = (measures[ch].high + measures[ch].low) / 2;
  const float half = VOLT_RANGES[voltRange].volts / 2;
  if (fabsf(middle - centers[ch]) > half * 0.8f) centers[ch] = roundf(middle / half) * half;
}

// 実測のサンプル間隔が設定値と違っても、目盛りの時間と合うように、トリガーのレベルを横切った位置を基準に横の位置を決める
static void drawWave(int ch) {
  const VoltRange& range = VOLT_RANGES[voltRange];
  const int baseY = range.centered ? CENTER_Y : ZERO_Y;
  const float baseVolts = range.centered ? centers[ch] : 0;
  const Timebase& t = TIMEBASES[frame.timebase];
  const float step = (float)frame.intervalNs / t.pointNs;
  float shift = frame.triggerFraction / 256.0f - TRIGGER_POINT;
  if (ch != firstChannel(frame.channels)) shift += 1.0f / (CHANNELS * decimationOf(t, frame.channels));  // ADC の1変換分の遅れ
  int lastX = 0, lastY = 0;
  for (int i = 0; i < POINTS; i++) {
    const int x = PLOT_X + lroundf(TRIGGER_POINT + (i + shift) * step);
    const int y = baseY - lroundf((inputVolts(ch, frame.mv[ch][i]) - baseVolts) / range.volts * DIV_HEIGHT);
    // 端をまたぐ線は、はみ出した分を drawScreen で塗りつぶす
    if (i > 0 && x >= PLOT_X && lastX <= PLOT_RIGHT && max(y, lastY) >= PLOT_Y - 1 && min(y, lastY) <= ZERO_Y) {
      canvas->drawLine(lastX, lastY, x, y, CHANNEL_COLORS[ch]);
      canvas->drawLine(lastX, lastY + 1, x, y + 1, CHANNEL_COLORS[ch]);  // 見やすいように太くする
    }
    lastX = x;
    lastY = y;
  }
}

// 8文字以内。丸めて桁が増える手前で、書き方を変える
static void formatFrequency(char* text, size_t size, const Measure& m) {
  if (m.hz <= 0) {
    snprintf(text, size, "---");
  } else if (!m.kilo) {
    snprintf(text, size, "%.1fHz", m.hz);
  } else {
    snprintf(text, size, m.hz < 99995 ? "%.2fkHz" : "%.1fkHz", m.hz / 1000);
  }
}

static const char* triggerName() {
  return !connected ? "NO LINK" : frame.channels > 0 && frame.triggered ? "TRIG" : "AUTO";
}

// 波形の右上に、灰色の帯で書く
static void drawStatus() {
  const char* run = hold ? "HOLD " : "RUN ";
  const char* trigger = triggerName();
  const int runWidth = strlen(run) * 12;
  const int x = PLOT_RIGHT - runWidth - strlen(trigger) * 12 - 2;
  canvas->fillRect(x - 4, PLOT_Y, PLOT_RIGHT - x + 5, LINE_HEIGHT + 2, STATUS_BACK_COLOR);
  drawText(x, PLOT_Y + 3, hold ? RGB565_ORANGE : RGB565_WHITE, run);
  drawText(x + runWidth, PLOT_Y + 3, connected ? RGB565_WHITE : NO_LINK_COLOR, trigger);
}

// 情報欄の1行。横は8文字まで
static void drawInfo(int& y, uint16_t color, const char* text) {
  drawText(INFO_X, y, color, text);
  y += LINE_HEIGHT;
}

static void drawScreen() {
  const VoltRange& range = VOLT_RANGES[voltRange];
  char text[24];
  canvas->fillScreen(RGB565_BLACK);
  drawGrid();
  for (int ch = CHANNELS - 1; ch >= 0; ch--) {
    if (!hasChannel(frame.channels, ch)) continue;
    updateCenter(ch);
    drawWave(ch);
    if (!range.centered) continue;
    snprintf(text, sizeof(text), "CENTER%6.2fV", centers[ch]);
    drawText(PLOT_X + 4 + ch * POINTS / 2, ZERO_Y - LINE_HEIGHT, CHANNEL_COLORS[ch], text);
  }
  if (frame.channels > 0 && frame.triggered) {
    const int x = PLOT_X + TRIGGER_POINT;
    canvas->fillTriangle(x - 6, PLOT_Y, x + 6, PLOT_Y, x, PLOT_Y + 9, RGB565_WHITE);
  }
  drawStatus();

  // 波形の領域の外へはみ出した線を消す
  canvas->fillRect(0, 0, SCREEN_WIDTH, PLOT_Y, RGB565_BLACK);
  canvas->fillRect(0, ZERO_Y + 1, SCREEN_WIDTH, SCREEN_HEIGHT - ZERO_Y - 1, RGB565_BLACK);
  canvas->fillRect(0, 0, PLOT_X, SCREEN_HEIGHT, RGB565_BLACK);
  canvas->fillRect(PLOT_RIGHT + 1, 0, SCREEN_WIDTH - PLOT_RIGHT - 1, SCREEN_HEIGHT, RGB565_BLACK);

  if (!range.centered) {
    snprintf(text, sizeof(text), "%dV", (int)lroundf(range.labelDivs * range.volts));
    drawText(2, ZERO_Y - range.labelDivs * DIV_HEIGHT - 7, ZERO_COLOR, text);
    drawText(2, ZERO_Y - 7, ZERO_COLOR, "0V");
  }
  snprintf(text, sizeof(text), "%s/div  %s/div", TIMEBASES[timebase].name, range.name);
  drawText(PLOT_X, ZERO_Y + 5, RGB565_WHITE, text);

  int y = PLOT_Y;
  for (int ch = 0; ch < CHANNELS; ch++) {
    if (!hasChannel(channels, ch)) continue;
    if (!hasChannel(frame.channels, ch)) {
      drawInfo(y, CHANNEL_COLORS[ch], "---");  // まだ測っていない
    } else {
      const Measure& m = measures[ch];
      formatFrequency(text, sizeof(text), m);
      drawInfo(y, CHANNEL_COLORS[ch], text);
      snprintf(text, sizeof(text), "MAX%5.2f", m.high);
      drawInfo(y, CHANNEL_COLORS[ch], text);
      snprintf(text, sizeof(text), "MIN%5.2f", m.low);
      drawInfo(y, CHANNEL_COLORS[ch], text);
      snprintf(text, sizeof(text), "P-P%5.2f", m.high - m.low);
      drawInfo(y, CHANNEL_COLORS[ch], text);
    }
    y += 12;
  }
  canvas->flush();
}

// ---------- 測定の要求と返事 ----------
static void sendRequest() {
  const Request request = { seq, (uint32_t)timebase, channels };
  linkSend(childUart, LINK_REQUEST, &request);
  waiting = true;
  requestMs = millis();
}

// 測定に掛かる時間の2倍（実際のサンプル周波数が低い場合の分）に、余裕を足す
static unsigned long requestTimeout() {
  const Timebase& t = TIMEBASES[timebase];
  const uint32_t samples = CAPTURE_POINTS * channelCount(channels) * decimationOf(t, channels);
  return 2 * 1000 * samples / adcHz(t, channels) + REQUEST_MARGIN_MS;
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
  if (frame.timebase >= TIMEBASE_COUNT || frame.channels > CHANNELS_BOTH || frame.intervalNs == 0) {
    frame.channels = 0;
    return;
  }
  for (int ch = 0; ch < CHANNELS; ch++) {
    if (!hasChannel(frame.channels, ch)) continue;
    const Range r = waveRange(frame.mv[ch], POINTS);
    measures[ch].hz = waveFrequency(frame.mv[ch], POINTS, frame.intervalNs, MIN_SWING_MV * INPUT_GAIN[ch]);
    // 1kHz 付近で単位が交互に変わらないように、戻す境目を低くする。999.95 以上は、丸めると 1000.0Hz になる
    if (measures[ch].hz > 0) measures[ch].kilo = measures[ch].hz >= (measures[ch].kilo ? 950 : 999.95f);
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

// ---------- 操作 ----------
// 設定を変えたので、前の設定の波形を消して測り直す
static void remeasure() {
  hold = false;
  frame.channels = 0;
  restartRequest();
  dirty = true;
}

static void stepTimebase(int delta) {
  const int next = constrain(timebase + delta, 0, TIMEBASE_COUNT - 1);
  if (next == timebase) return;
  timebase = next;
  remeasure();
}

static void stepVoltRange(int delta) {
  voltRange = constrain(voltRange + delta, 0, VOLT_RANGE_COUNT - 1);
  dirty = true;
}

static void nextMode() {
  channels = channels % CHANNELS_BOTH + 1;  // 両方 → CH1 → CH2
  remeasure();
}

static void toggleHold() {
  hold = !hold;
  restartRequest();
  dirty = true;
}

struct Key {
  Button button;
  char command;  // 同じ操作をする、シリアルの文字
  void (*action)();
};

static Key keys[] = {
  { { LEFT_PINS, sizeof(LEFT_PINS), false, false, 0 }, 'l', [] { stepTimebase(-1); } },
  { { RIGHT_PINS, sizeof(RIGHT_PINS), false, false, 0 }, 'r', [] { stepTimebase(1); } },
  { { UP_PINS, sizeof(UP_PINS), false, false, 0 }, 'u', [] { stepVoltRange(1); } },
  { { DOWN_PINS, sizeof(DOWN_PINS), false, false, 0 }, 'd', [] { stepVoltRange(-1); } },
  { { MODE_PINS, sizeof(MODE_PINS), false, false, 0 }, 'm', nextMode },
  { { HOLD_PINS, sizeof(HOLD_PINS), false, false, 0 }, 'h', toggleHold },
};

// 消灯中は、点灯するだけ
static void press(const Key& key) {
  activityMs = millis();
  if (!screenOff) {
    key.action();
    return;
  }
  screenOff = false;
  dirty = true;
  panel->setBrightness(BRIGHTNESS_NORMAL);
}

static void buttonPoll() {
  for (Key& key : keys) {
    if (buttonChanged(key.button) && key.button.pressed) press(key);
  }
}

// ---------- シリアル ----------
static void report() {
  static unsigned long reportMs = 0;
  const unsigned long elapsed = millis() - reportMs;
  if (elapsed < REPORT_INTERVAL_MS) return;
  reportMs = millis();
  Serial.printf("%s/div %s/div %s %s %s", TIMEBASES[timebase].name, VOLT_RANGES[voltRange].name, CHANNEL_NAMES[channels],
                hold ? "HOLD" : "RUN", triggerName());
  for (int ch = 0; ch < CHANNELS; ch++) {
    if (!hasChannel(frame.channels, ch)) continue;
    char hz[12];
    formatFrequency(hz, sizeof(hz), measures[ch]);
    Serial.printf(" | CH%d f=%s max=%.2fV min=%.2fV", ch + 1, hz, measures[ch].high, measures[ch].low);
  }
  Serial.printf(" | interval=%uns fps=%.1f crcErr=%u resend=%u%s\n", (unsigned)(frame.channels > 0 ? frame.intervalNs : 0),
                drawnFrames * 1000.0f / elapsed, (unsigned)childParser.crcErrors, (unsigned)resends,
                selfTestOk ? "" : " SELF TEST FAILED");
  drawnFrames = 0;
}

// 直近の1画面を出す（ADC の入力の mV）
static void dumpWave() {
  if (frame.channels == 0) Serial.println("no data");
  for (int ch = 0; ch < CHANNELS; ch++) {
    if (!hasChannel(frame.channels, ch)) continue;
    Serial.printf("CH%d", ch + 1);
    for (int i = 0; i < POINTS; i++) Serial.printf(",%u", frame.mv[ch][i]);
    Serial.println();
  }
}

// w は波形の出力。ほかは、keys の文字でボタンと同じ操作をする
static void serialPoll() {
  const int c = Serial.read();
  if (c == 'w') dumpWave();
  for (const Key& key : keys) {
    if (c == key.command) press(key);
  }
}

static void roleSetup() {
  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, LOW);
  for (Key& key : keys) buttonInit(key.button);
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
  serialPoll();

  if (!screenOff && millis() - activityMs >= OFF_MS) {
    screenOff = true;
    restartRequest();
    // パネルのスリープ（displayOff）は、displayOn で戻しても画面がつかないことがあるので使わない
    canvas->fillScreen(RGB565_BLACK);
    canvas->flush();
    panel->setBrightness(0);
    Serial.println("Screen off");
  }
  if (dirty && !screenOff) {
    dirty = false;
    drawScreen();
  }
  delay(1);
}

#endif  // MASTER_H
