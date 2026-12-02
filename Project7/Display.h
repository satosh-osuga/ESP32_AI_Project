#ifndef DISPLAY_H
#define DISPLAY_H

// T-Display-S3 AMOLED（RM67162、QSPI）に表示する。ライブラリは GFX Library for Arduino。
// 画面は上から、曲名・スペクトラム・状態（再生状態、取得元、IPアドレス）。
// 描画は低優先度の専用タスク（core 0）で行い、再生タスク（core 1）を妨げない。
// 文字はVLWフォントで描く。曲名は英数字とひらがなを表示でき、それ以外の文字
// （カタカナ・漢字など）を含む名前は「---」にする（Web画面にはそのまま表示される）。
// Player.h の後に include する。

#include <WiFi.h>
#include <Arduino_GFX_Library.h>
#include <time.h>
#include "config.h"
#include "Player.h"
#include "Spectrum.h"
#include "VlwFont.h"
#include "Latin_Hiragana_24.h"
#include "NotoSansBold15.h"

enum NetState { NET_CONNECTING, NET_CONNECTED, NET_FAILED, NET_FATAL };

static volatile NetState displayNet = NET_CONNECTING;
static volatile unsigned long displayWakeMs = 0;

const int DISPLAY_LEVEL_COUNT = sizeof(DISPLAY_BRIGHTNESS_LEVELS) / sizeof(DISPLAY_BRIGHTNESS_LEVELS[0]);
static volatile int displayLevel = DISPLAY_BRIGHTNESS_DEFAULT_LEVEL;  // 明るさの段階（1-6）

// 操作があったときに呼ぶ：減光を解除する
void displayWake() { displayWakeMs = millis(); }

// 明るさの段階を1つ上げる（最大の次は最小に戻る）
void displayCycleBrightness() { displayLevel = displayLevel % DISPLAY_LEVEL_COUNT + 1; }

// メインループから呼ぶ：画面に出す通信状態を更新する
void displaySetStatus(NetState net) {
  if (net != displayNet) displayWake();
  displayNet = net;
}

static Arduino_DataBus* displayBus = nullptr;
static Arduino_RM67162* displayPanel = nullptr;
static Arduino_Canvas* canvas = nullptr;  // 全画面分をPSRAMに描いてから転送する（ちらつき防止）

const int DISPLAY_WIDTH = 536;
const int DISPLAY_HEIGHT = 240;
const unsigned long DISPLAY_FRAME_MS = 40;  // スペクトラムの更新間隔

// 縦の配置（表示位置の基準 top からの距離）
const int SPECTRUM_Y = 40;
const int SPECTRUM_HEIGHT = 162;
const int STATUS_Y = 210;
// スペクトラムだけを書き換えるときに転送する行（表示位置をずらす範囲を含む。偶数にする）
const int SPECTRUM_ROW_FIRST = 42;
const int SPECTRUM_ROWS = 172;

static const VlwFont titleFont(Latin_Hiragana_24);  // 曲名
static const VlwFont statusFont(NotoSansBold15);    // 最下段の状態

// 文字で表示する内容。前回と違うときだけ全画面を描き直す
struct ScreenData {
  String title, source, ip, clock;
  uint16_t sourceColor = 0, ipColor = 0;
  PlayerState state = PLAYER_IDLE;
  int overlay = 0;  // 最終行に重ねて表示するもの（0:なし、1:音量、2:明るさ）
  int value = 0;    // その値（音量は0-100、明るさは段階1-6）
  int shiftX = 0, shiftY = 0;

  bool operator==(const ScreenData& o) const {
    return title == o.title && source == o.source && ip == o.ip && clock == o.clock && sourceColor == o.sourceColor &&
           ipColor == o.ipColor && state == o.state && overlay == o.overlay && value == o.value && shiftX == o.shiftX &&
           shiftY == o.shiftY;
  }
};

// URLの %XX を元の文字に戻す
static String urlDecode(const String& s) {
  String o;
  for (size_t i = 0; i < s.length(); i++) {
    if (s[i] == '%' && i + 2 < s.length() && isxdigit((uint8_t)s[i + 1]) && isxdigit((uint8_t)s[i + 2])) {
      char hex[3] = { s[i + 1], s[i + 2], 0 };
      o += (char)strtol(hex, nullptr, 16);
      i += 2;
    } else {
      o += s[i];
    }
  }
  return o;
}

static bool isUrl(const String& s) { return s.startsWith("http://") || s.startsWith("https://"); }

// パスまたはURLから曲名（拡張子なしのファイル名）を取り出す。フォントに無い文字があれば「---」
static String trackTitle(const String& track) {
  String s = track;
  if (isUrl(s)) {
    int q = s.indexOf('?');
    if (q >= 0) s = s.substring(0, q);
  }
  s = s.substring(s.lastIndexOf('/') + 1);
  if (isUrl(track)) s = urlDecode(s);
  String lower = s;
  lower.toLowerCase();
  if (lower.endsWith(".mp3")) s = s.substring(0, s.length() - 4);
  return titleFont.covers(s) ? s : String("---");
}

static void collectScreenData(ScreenData& d) {
  NetState net = displayNet;
  if (playerMutex) {
    String url;
    xSemaphoreTake(playerMutex, portMAX_DELAY);
    url = currentUrl;
    xSemaphoreGive(playerMutex);
    if (url.length()) d.title = trackTitle(url);
    else d.title = "No track";
  }
  d.state = playerState;

  if (playerNasNoSource()) {
    d.source = "NAS: NO SOURCE";
    d.sourceColor = RGB565_RED;
  } else if (playerNasError()) {
    d.source = "NAS: RETRY " + String(nasFailCount);
    d.sourceColor = RGB565_MAGENTA;
  } else if (playerNasFallback()) {
    d.source = "playlist.txt (NAS down)";
    d.sourceColor = RGB565_MAGENTA;
  } else {
    d.source = nasMode ? "NAS" : "playlist.txt";
    d.sourceColor = RGB565_GREEN;
  }

  // 接続できていないときは、IPアドレスの位置に通信状態を出す
  if (net == NET_CONNECTED) {
    d.ip = WiFi.localIP().toString();
    d.ipColor = RGB565_LIGHTGREY;
  } else if (net == NET_CONNECTING) {
    d.ip = "WiFi connecting...";
    d.ipColor = RGB565_RED;
  } else if (net == NET_FAILED) {
    d.ip = "WiFi failed";
    d.ipColor = RGB565_ORANGE;
  } else {
    d.ip = "ERROR (see serial log)";
    d.ipColor = RGB565_ORANGE;
  }

  // 時刻（NTPで同期するまでは空）
  struct tm t;
  if (getLocalTime(&t, 0)) {
    char buf[8];
    strftime(buf, sizeof(buf), "%H:%M", &t);
    d.clock = buf;
  } else {
    d.clock = "";
  }
}

const unsigned long PEAK_HOLD_MS = 200;     // 最高点（白）を残す時間
const unsigned long VOLUME_SHOW_MS = 3000;   // 音量表示を続ける時間
const int BLOCK_HEIGHT = 5;                // バーを構成するブロックの高さ
const int BLOCK_GAP = 3;                    // ブロックの間隔
const int BLOCK_PITCH = BLOCK_HEIGHT + BLOCK_GAP;

static uint8_t barHeights[SPECTRUM_BARS];   // 表示中のバーの高さ（画素）。左のバー、右のバーの順
static uint8_t peakHeights[SPECTRUM_BARS];  // 最高点の高さ（画素）
static unsigned long peakMs[SPECTRUM_BARS];

// 新しい波形に合わせてバーと最高点を更新する。変化があれば true
static bool updateBars() {
  static float levels[SPECTRUM_BARS];
  static unsigned long lastFreshMs = 0;
  if (spectrumCompute(levels)) lastFreshMs = millis();
  else if (millis() - lastFreshMs > 150) memset(levels, 0, sizeof(levels));  // 停止・一時停止

  bool changed = false;
  unsigned long now = millis();
  for (int i = 0; i < SPECTRUM_BARS; i++) {
    int target = (int)(levels[i] * SPECTRUM_HEIGHT);
    int next = max(target, barHeights[i] - 8);  // 上がるときはすぐ、下がるときは少しずつ
    if (next != barHeights[i]) {
      barHeights[i] = next;
      changed = true;
    }
    int peak = peakHeights[i];
    if (next >= peak) {
      peak = next;
      peakMs[i] = now;
    } else if (now - peakMs[i] > PEAK_HOLD_MS) {
      peak = max(next, peak - 12);  // 残した後は素早く落とす
    }
    if (peak != peakHeights[i]) {
      peakHeights[i] = peak;
      changed = true;
    }
  }
  return changed;
}

// 左半分に左チャンネル、右半分に右チャンネルを描く。
// バーは下から積んだブロック（高さ5px、間隔3px）で描き、最高点だけ白いブロックで描く
static void drawSpectrum(const ScreenData& d) {
  const int pitch = 21, width = 17, centerGap = 12;
  const int total = SPECTRUM_BARS * pitch - (pitch - width) + centerGap;
  const int left = (DISPLAY_WIDTH - total) / 2 + d.shiftX;
  const int bottom = 6 + d.shiftY + SPECTRUM_Y + SPECTRUM_HEIGHT;
  const int maxBlock = SPECTRUM_HEIGHT / BLOCK_PITCH - 1;  // 最上段のブロックの位置（領域からはみ出さない）

  canvas->fillRect(0, SPECTRUM_ROW_FIRST, DISPLAY_WIDTH, SPECTRUM_ROWS, RGB565_BLACK);
  for (int i = 0; i < SPECTRUM_BARS; i++) {
    int x = left + i * pitch + (i >= SPECTRUM_BANDS ? centerGap : 0);
    int blocks = min(barHeights[i] / BLOCK_PITCH, maxBlock + 1);
    for (int k = 0; k < blocks; k++) canvas->fillRect(x, bottom - k * BLOCK_PITCH - BLOCK_HEIGHT, width, BLOCK_HEIGHT, RGB565_SKYBLUE);
    if (peakHeights[i] > 0) {
      int k = min(peakHeights[i] / BLOCK_PITCH, maxBlock);
      canvas->fillRect(x, bottom - k * BLOCK_PITCH - BLOCK_HEIGHT, width, BLOCK_HEIGHT, RGB565_WHITE);
    }
  }
}
static void drawScreen(const ScreenData& d) {
  const int left = 8 + d.shiftX;
  const int right = DISPLAY_WIDTH - 12 + d.shiftX;
  const int top = 6 + d.shiftY;

  canvas->fillScreen(RGB565_BLACK);
  drawSpectrum(d);

  // 1行目：曲名（右端は時刻）
  int clockWidth = d.clock.length() ? titleFont.width(d.clock) + 16 : 0;
  titleFont.drawWrapped(canvas, d.title, left, top, right - left - clockWidth, 1, 0, RGB565_WHITE);
  if (clockWidth) titleFont.draw(canvas, d.clock, right - titleFont.width(d.clock), top, RGB565_LIGHTGREY);
  canvas->drawFastHLine(left, top + 30, right - left, RGB565_DARKGREY);

  // 最終行：音量の調整直後は音量バー、それ以外は再生状態・取得元・IPアドレス
  if (d.overlay) {
    const int barX = left + 100;
    const int barW = right - barX;
    if (d.overlay == 1) {
      statusFont.draw(canvas, "VOL " + String(d.value), left, top + STATUS_Y, RGB565_WHITE);
      canvas->drawRect(barX, top + STATUS_Y + 1, barW, 12, RGB565_DARKGREY);
      canvas->fillRect(barX + 2, top + STATUS_Y + 3, (barW - 4) * d.value / 100, 8, RGB565_CYAN);
    } else {
      // 明るさ：段階の数だけ枠を並べ、現在の段階まで塗る
      statusFont.draw(canvas, "LIGHT " + String(d.value) + "/" + String(DISPLAY_LEVEL_COUNT), left, top + STATUS_Y,
                      RGB565_WHITE);
      const int gap = 6;
      const int segW = (barW - gap * (DISPLAY_LEVEL_COUNT - 1)) / DISPLAY_LEVEL_COUNT;
      for (int i = 0; i < DISPLAY_LEVEL_COUNT; i++) {
        int x = barX + i * (segW + gap);
        if (i < d.value) canvas->fillRect(x, top + STATUS_Y + 1, segW, 12, RGB565_CYAN);
        else canvas->drawRect(x, top + STATUS_Y + 1, segW, 12, RGB565_DARKGREY);
      }
    }
    return;
  }
  const char* state = "STOPPED";
  uint16_t color = RGB565_LIGHTGREY;
  switch (d.state) {
    case PLAYER_CONNECTING: state = "CONNECTING"; color = RGB565_YELLOW; break;
    case PLAYER_BUFFERING: state = "BUFFERING"; color = RGB565_YELLOW; break;
    case PLAYER_PLAYING: state = "PLAYING"; color = RGB565_GREEN; break;
    case PLAYER_PAUSED: state = "PAUSED"; color = RGB565_ORANGE; break;
    case PLAYER_ERROR: state = "ERROR"; color = RGB565_RED; break;
    default: break;
  }
  statusFont.draw(canvas, state, left, top + STATUS_Y, color);
  statusFont.draw(canvas, d.source, left + (right - left - statusFont.width(d.source)) / 2, top + STATUS_Y,
                  d.sourceColor);
  statusFont.draw(canvas, d.ip, right - statusFont.width(d.ip), top + STATUS_Y, d.ipColor);
}

// スペクトラムの行だけを転送する（全画面より短い時間で済む）
static void flushSpectrum() {
  displayPanel->draw16bitRGBBitmap(0, SPECTRUM_ROW_FIRST,
                                   canvas->getFramebuffer() + SPECTRUM_ROW_FIRST * DISPLAY_WIDTH, DISPLAY_WIDTH,
                                   SPECTRUM_ROWS);
}

static void displayTask(void*) {
  static ScreenData shown;
  bool first = true;
  uint8_t brightness = DISPLAY_BRIGHTNESS_LEVELS[displayLevel - 1];
  int lastVolume = playerVolume;
  int lastLevel = displayLevel;
  int overlay = 0;                 // 最後に変更されたもの（1:音量、2:明るさ）
  unsigned long overlayStartMs = 0;
  bool lastPaused = false;
  String lastSource;
  unsigned long lastPollMs = 0;
  TickType_t frameStart = xTaskGetTickCount();
  for (;;) {
    bool redraw = false;
    ScreenData d = shown;
    if (first || millis() - lastPollMs >= DISPLAY_POLL_MS) {
      lastPollMs = millis();
      collectScreenData(d);

      // 音量・一時停止・取得元の状態が変わったら減光を解除する
      int volume = playerVolume;
      int level = displayLevel;
      bool paused = playerPaused;
      if (volume != lastVolume) {
        lastVolume = volume;
        overlay = 1;
        overlayStartMs = millis();
      }
      if (level != lastLevel) {
        lastLevel = level;
        overlay = 2;
        overlayStartMs = millis();
      }
      if (overlay && millis() - overlayStartMs >= VOLUME_SHOW_MS) overlay = 0;
      d.overlay = overlay;
      d.value = overlay == 1 ? volume : overlay == 2 ? level : 0;
      if (overlay || paused != lastPaused || d.source != lastSource) {
        lastPaused = paused;
        lastSource = d.source;
        displayWake();
      }

      // 焼き付き対策：表示位置を少しずつ動かす
      static const int8_t shifts[][2] = { { 0, 0 }, { 4, 2 }, { 0, 4 }, { -4, 2 }, { -2, -2 }, { 2, -2 } };
      const int8_t* shift = shifts[(millis() / DISPLAY_SHIFT_INTERVAL_MS) % 6];
      d.shiftX = shift[0];
      d.shiftY = shift[1];

      // 選んだ段階の明るさ。操作が無いまま DISPLAY_DIM_MS たつと、DISPLAY_DIM_LEVEL 段階の明るさまで下げる
      // （選んだ段階が DISPLAY_DIM_LEVEL 以下なら減光しない）
      uint8_t chosen = DISPLAY_BRIGHTNESS_LEVELS[level - 1];
      bool dimmed = millis() - displayWakeMs >= DISPLAY_DIM_MS && level > DISPLAY_DIM_LEVEL;
      uint8_t wanted = dimmed ? DISPLAY_BRIGHTNESS_LEVELS[DISPLAY_DIM_LEVEL - 1] : chosen;
      if (wanted != brightness) {
        brightness = wanted;
        displayPanel->setBrightness(brightness);
      }
      redraw = first || !(d == shown);
    }

    bool moved = updateBars();
    if (redraw) {
      first = false;
      shown = d;
      drawScreen(shown);
      canvas->flush();
    } else if (moved) {
      drawSpectrum(shown);
      flushSpectrum();
    }

    // 描画が長引いても、core 0 の他の処理に時間を残す
    if (xTaskGetTickCount() - frameStart >= pdMS_TO_TICKS(DISPLAY_FRAME_MS)) {
      vTaskDelay(pdMS_TO_TICKS(5));
      frameStart = xTaskGetTickCount();
    } else {
      vTaskDelayUntil(&frameStart, pdMS_TO_TICKS(DISPLAY_FRAME_MS));
    }
  }
}

// 画面を初期化して描画タスクを起動する
bool displayInit() {
  displayBus = new Arduino_ESP32QSPI(TFT_CS_PIN, TFT_SCK_PIN, TFT_D0_PIN, TFT_D1_PIN, TFT_D2_PIN, TFT_D3_PIN);
  displayPanel = new Arduino_RM67162(displayBus, TFT_RST_PIN, DISPLAY_ROTATION);
  canvas = new Arduino_Canvas(DISPLAY_WIDTH, DISPLAY_HEIGHT, displayPanel);
  if (!canvas->begin()) return false;
  if (!spectrumInit()) return false;
  displayPanel->setBrightness(DISPLAY_BRIGHTNESS_LEVELS[displayLevel - 1]);
  displayWake();
  return xTaskCreatePinnedToCore(displayTask, "display", DISPLAY_TASK_STACK, nullptr, DISPLAY_TASK_PRIORITY,
                                 nullptr, 0) == pdPASS;
}

#endif  // DISPLAY_H
