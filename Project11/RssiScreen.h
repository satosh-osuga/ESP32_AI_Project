// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef RSSI_SCREEN_H
#define RSSI_SCREEN_H

// WiFi 電波強度の画面。2.4GHz を繰り返しスキャンし、AP ごとの台形の線を描く

#include <WiFi.h>
#include <esp_wifi.h>
#include "Display.h"
#include "Settings.h"
#include "TransferBar.h"
#include "UiFonts.h"

// ---------- スキャン結果 ----------
static const int CHANNEL_COUNT = 14;
static int maxRssi[CHANNEL_COUNT];       // チャンネルごとの最大 RSSI（シリアル出力用。AP が無ければ RSSI_BOTTOM）
static int apCount[CHANNEL_COUNT];       // チャンネルごとの AP 数
static int totalAps = 0;

// 画面に描く AP（弱い順に並べる）
struct ApTrace {
  int rssi;          // RSSI_BOTTOM 〜 RSSI_TOP に丸めた値
  float topLeft;     // 上辺の左端（チャンネル単位）
  float topRight;    // 上辺の右端
  uint8_t color;     // AP_COLORS の番号
};
static const int MAX_TRACES = 64;
static ApTrace traces[MAX_TRACES];
static int traceCount = 0;

// BSSID ごとの色の割り当て（スキャンをまたいで同じ AP を同じ色にする）
struct ColorSlot {
  bool used;
  uint8_t bssid[6];
  uint8_t color;
  uint16_t unseenScans;  // 続けて見えなかったスキャンの回数
};
static const int MAX_COLOR_SLOTS = 48;
static const int AP_COLOR_COUNT = sizeof(AP_COLORS) / sizeof(AP_COLORS[0]);
static ColorSlot colorSlots[MAX_COLOR_SLOTS];

static void clearResults() {
  for (int i = 0; i < CHANNEL_COUNT; i++) {
    maxRssi[i] = RSSI_BOTTOM;
    apCount[i] = 0;
  }
  traceCount = 0;
}

static void startScan() {
  WiFi.scanNetworks(true, SCAN_SHOW_HIDDEN, false, SCAN_MS_PER_CHANNEL);
}

// BSSID の色番号を返す。初めての BSSID には、使っている AP が一番少ない色を割り当てる
static uint8_t colorForBssid(const uint8_t* bssid) {
  int freeSlot = -1, oldestSlot = 0;
  for (int i = 0; i < MAX_COLOR_SLOTS; i++) {
    ColorSlot& s = colorSlots[i];
    if (!s.used) {
      if (freeSlot < 0) freeSlot = i;
      continue;
    }
    if (memcmp(s.bssid, bssid, 6) == 0) {
      s.unseenScans = 0;
      return s.color;
    }
    if (s.unseenScans > colorSlots[oldestSlot].unseenScans || !colorSlots[oldestSlot].used) oldestSlot = i;
  }

  // 色ごとの使用数を数え、一番少ない色を選ぶ（色が足りなければ重複する）
  int usage[AP_COLOR_COUNT] = {};
  for (int i = 0; i < MAX_COLOR_SLOTS; i++) {
    if (colorSlots[i].used) usage[colorSlots[i].color]++;
  }
  uint8_t best = 0;
  for (int c = 1; c < AP_COLOR_COUNT; c++) {
    if (usage[c] < usage[best]) best = c;
  }

  // 表が一杯なら、一番長く見えていない BSSID の場所を使う
  ColorSlot& s = colorSlots[freeSlot >= 0 ? freeSlot : oldestSlot];
  s.used = true;
  memcpy(s.bssid, bssid, 6);
  s.color = best;
  s.unseenScans = 0;
  return best;
}

// スキャン結果を集計する。結果はここで捨てる
static void collectResults(int count) {
  for (int i = 0; i < CHANNEL_COUNT; i++) {
    maxRssi[i] = RSSI_BOTTOM;
    apCount[i] = 0;
  }
  totalAps = 0;
  traceCount = 0;
  for (int i = 0; i < MAX_COLOR_SLOTS; i++) {
    if (colorSlots[i].used) colorSlots[i].unseenScans++;
  }

  for (int n = 0; n < count; n++) {
    const wifi_ap_record_t* ap = (const wifi_ap_record_t*)WiFi.getScanInfoByIndex(n);
    if (ap == nullptr) continue;
    const int ch = ap->primary;
    if (ch < 1 || ch > CHANNEL_COUNT) continue;
    const int rssi = ap->rssi;
    apCount[ch - 1]++;
    if (rssi > maxRssi[ch - 1]) maxRssi[ch - 1] = rssi;
    totalAps++;

    // 弱すぎる AP はグラフに描かない（色も割り当てない）
    if (rssi <= RSSI_HIDE_AT_OR_BELOW) continue;
    const uint8_t color = colorForBssid(ap->bssid);
    if (traceCount >= MAX_TRACES) continue;

    // 20MHz は中心 ±2ch、40MHz は副チャンネル側に 4ch 広げる
    ApTrace t;
    t.rssi = constrain(rssi, RSSI_BOTTOM, RSSI_TOP);
    t.topLeft = ch - 2;
    t.topRight = ch + 2;
    if (ap->second == WIFI_SECOND_CHAN_ABOVE) t.topRight = ch + 6;
    if (ap->second == WIFI_SECOND_CHAN_BELOW) t.topLeft = ch - 6;
    t.color = color;

    // 弱い順に並ぶよう挿入する（強い AP を後から描いて上に重ねる）
    int k = traceCount++;
    while (k > 0 && traces[k - 1].rssi > t.rssi) {
      traces[k] = traces[k - 1];
      k--;
    }
    traces[k] = t;
  }
  WiFi.scanDelete();

  // しばらく見えなかった BSSID の色を解放する
  for (int i = 0; i < MAX_COLOR_SLOTS; i++) {
    if (colorSlots[i].used && colorSlots[i].unseenScans >= AP_COLOR_RELEASE_SCANS) colorSlots[i].used = false;
  }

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

// ---------- 画面 ----------
// グラフの配置（焼き付き対策のずらし分 6 ドットを右と下に残す）
static const int LABEL_RIGHT = 39;       // 目盛りの数字の右端（"100" の幅は 39）
static const int GRAPH_LEFT = 42;        // グラフ領域の左端
static const int GRAPH_RIGHT = 530;      // グラフ領域の右端（この1つ左まで描く）
static const int GRAPH_TOP = 8;          // RSSI_TOP の線
static const int GRAPH_BOTTOM = 208;     // RSSI_BOTTOM の線
static const int CH_LABEL_BOTTOM = 232;  // チャンネル番号と単位 "dBm" の下端（この行まで描く）
static const int DBM_LABEL_X = 42;       // 単位 "dBm" の左端（"100" の右下）
static const int RSSI_LABEL_PAD_X = 4;   // 右上の "RSSI" ラベルの、文字の左右の余白
static const int RSSI_LABEL_PAD_Y = 2;   // 同じく上下の余白
static const char RSSI_LABEL_TEXT[] = "RSSI";

// "RSSI" ラベルの位置と大きさ（文字の実際の範囲から labelLayout() で求める）
static int rssiLabelX, rssiLabelY, rssiLabelW, rssiLabelH;  // 背景の矩形（ずらし前）
static int rssiTextX, rssiTextY;                            // 文字を描く位置（ずらし前）

// "RSSI" ラベルの背景の大きさを文字に合わせて決め、画面右上（ずらし分 6 ドットを右に残す）に置く。フォントを読み込んだ後に呼ぶ
static void labelLayout() {
  if (!fontReady()) return;
  int left = 0, top = 0, right = 0, bottom = 0;
  rssiFont.inkBounds(RSSI_LABEL_TEXT, RSSI_LABEL_SPACING, left, top, right, bottom);
  rssiLabelW = right - left + RSSI_LABEL_PAD_X * 2;
  rssiLabelH = bottom - top + RSSI_LABEL_PAD_Y * 2;
  rssiLabelX = SCREEN_WIDTH - 6 - rssiLabelW;
  rssiLabelY = 0;
  rssiTextX = rssiLabelX + RSSI_LABEL_PAD_X - left;
  rssiTextY = rssiLabelY + RSSI_LABEL_PAD_Y - top;
  Serial.printf("RSSI label: x=%d y=%d w=%d h=%d\n", rssiLabelX, rssiLabelY, rssiLabelW, rssiLabelH);
}

// チャンネル → X 座標（ずらし前）
static float channelToX(float ch) {
  return GRAPH_LEFT + (ch - CH_AXIS_MIN) * (GRAPH_RIGHT - GRAPH_LEFT) / (CH_AXIS_MAX - CH_AXIS_MIN);
}

// RSSI → Y 座標（ずらし前）
static int rssiToY(int rssi) {
  return GRAPH_BOTTOM - (rssi - RSSI_BOTTOM) * (GRAPH_BOTTOM - GRAPH_TOP) / (RSSI_TOP - RSSI_BOTTOM);
}

// 太さ 2 ドットの線を、グラフ領域の左右で切って描く（Y は領域内に収まっている前提）
static void drawClippedLine(float x0, float y0, float x1, float y1, uint16_t color) {
  const float left = GRAPH_LEFT, right = GRAPH_RIGHT - 2;  // 太くする分 1 ドット余分に残す
  if (x0 > x1) {
    float t = x0; x0 = x1; x1 = t;
    t = y0; y0 = y1; y1 = t;
  }
  if (x1 < left || x0 > right) return;
  if (x0 < left) {
    y0 += (y1 - y0) * (left - x0) / (x1 - x0);
    x0 = left;
  }
  if (x1 > right) {
    y1 -= (y1 - y0) * (x1 - right) / (x1 - x0);
    x1 = right;
  }
  const int ix0 = (int)lroundf(x0) + shiftX, iy0 = (int)lroundf(y0) + shiftY;
  const int ix1 = (int)lroundf(x1) + shiftX, iy1 = (int)lroundf(y1) + shiftY;
  canvas->drawLine(ix0, iy0, ix1, iy1, color);
  // 横に近い線は下に、縦に近い線は右に 1 ドットずらして重ねる
  if (abs(ix1 - ix0) >= abs(iy1 - iy0)) {
    canvas->drawLine(ix0, iy0 + 1, ix1, iy1 + 1, color);
  } else {
    canvas->drawLine(ix0 + 1, iy0, ix1 + 1, iy1, color);
  }
}

// AP 1つ分の台形（上辺と左右の斜辺。底辺は RSSI_BOTTOM の線上、上辺より 0.5ch ずつ外側）
static void drawTrace(const ApTrace& t) {
  const float yTop = rssiToY(t.rssi);
  const float yBottom = GRAPH_BOTTOM;
  const float xTopL = channelToX(t.topLeft), xTopR = channelToX(t.topRight);
  const float xBotL = channelToX(t.topLeft - 0.5f), xBotR = channelToX(t.topRight + 0.5f);
  const uint16_t color = AP_COLORS[t.color];
  drawClippedLine(xBotL, yBottom, xTopL, yTop, color);
  drawClippedLine(xTopL, yTop, xTopR, yTop, color);
  drawClippedLine(xTopR, yTop, xBotR, yBottom, color);
}

// 一番下の欄の、単位とチャンネル番号
static void drawChannelLabels() {
  const int x = shiftX;
  const int labelY = topForBottom(channelFont, "0", CH_LABEL_BOTTOM) + shiftY;
  channelFont.draw(canvas, "dBm", DBM_LABEL_X + x, labelY, COLOR_AXIS_LABEL);  // 1ch の番号とは重ならない
  char text[8];
  for (int ch = 1; ch <= CHANNEL_COUNT; ch++) {
    snprintf(text, sizeof(text), "%d", ch);
    channelFont.draw(canvas, text, (int)lroundf(channelToX(ch)) - channelFont.width(text) / 2 + x, labelY,
                     ch == CHANNEL_COUNT ? COLOR_CH14_LABEL : COLOR_AXIS_LABEL);
  }
}

static void drawRssiScreen() {
  const int x = shiftX, y = shiftY;
  canvas->fillScreen(RGB565_BLACK);

  // 横グリッド線と目盛り（マイナスを取って表示。-40 → "40"）
  char text[8];
  for (int rssi = RSSI_TOP; rssi >= RSSI_BOTTOM; rssi -= RSSI_GRID_STEP) {
    const int lineY = rssiToY(rssi) + y;
    for (int dx = GRAPH_LEFT; dx < GRAPH_RIGHT; dx += GRID_DASH_ON + GRID_DASH_OFF) {
      canvas->drawFastHLine(dx + x, lineY, min(GRID_DASH_ON, GRAPH_RIGHT - dx), COLOR_GRID);
    }
    snprintf(text, sizeof(text), "%d", -rssi);
    rssiFont.draw(canvas, text, LABEL_RIGHT - rssiFont.width(text) + x, topForBottom(rssiFont, "0", lineY + 9), COLOR_AXIS_LABEL);
  }

  if (transferShown.visible) drawTransferBar(TRANSFER_RSSI);  // 一番下の欄は、単位とチャンネル番号の代わりに出す
  else drawChannelLabels();

  // AP ごとの台形（弱い順に描き、強い AP を上に重ねる）
  for (int i = 0; i < traceCount; i++) drawTrace(traces[i]);

  // 右上の "RSSI" ラベル（グリッド線や台形の上に出すため最後に描く）
  if (fontReady()) {
    canvas->fillRect(rssiLabelX + x, rssiLabelY + y, rssiLabelW, rssiLabelH, COLOR_RSSI_LABEL_BG);
    rssiFont.drawOn(canvas, RSSI_LABEL_TEXT, rssiTextX + x, rssiTextY + y, COLOR_RSSI_LABEL_TEXT, COLOR_RSSI_LABEL_BG,
                    RSSI_LABEL_SPACING);
  } else {
    drawFontMessage(GRAPH_LEFT, GRAPH_TOP + 6);
  }

  canvas->flush();
}

// ---------- 画面の出入り ----------
static unsigned long scanMs = 0;  // 最後にスキャンを始めた時刻

// 電波強度画面に入るとき。前回の結果は古いので消し、少し待ってからスキャンを始める
// （接続の試行を取り消した直後は、スキャンを始められないことがあるため）
static void rssiEnter() {
  clearResults();
  scanMs = millis() - SCAN_INTERVAL_MS + SCAN_START_DELAY_MS;
}

// 電波強度画面から出るとき。スキャンを止め、結果を捨てる
static void rssiLeave() {
  if (WiFi.scanComplete() == WIFI_SCAN_RUNNING) {
    esp_wifi_scan_stop();
    esp_wifi_clear_ap_list();
  }
  WiFi.scanDelete();
}

// 電波強度画面の間、loop() から呼ぶ。描き直しが必要なら true
// 非同期スキャン：終わったら集計し、前回の開始から SCAN_INTERVAL_MS 経ったら次を始める。
// hold が true の間は、次を始めない（スキャン中は接続先のチャンネルを離れ、SFTP の転送や地震情報の取得を妨げるため）
static bool rssiUpdate(bool hold) {
  bool redraw = false;
  const int16_t result = WiFi.scanComplete();
  if (result >= 0) {
    collectResults(result);
    redraw = true;
  }
  if (!hold && result != WIFI_SCAN_RUNNING && millis() - scanMs >= SCAN_INTERVAL_MS) {
    if (result == WIFI_SCAN_FAILED) WiFi.scanDelete();
    scanMs = millis();
    startScan();
  }
  return redraw;
}

#endif  // RSSI_SCREEN_H
