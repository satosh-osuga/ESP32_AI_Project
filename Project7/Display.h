#ifndef DISPLAY_H
#define DISPLAY_H

// T-Display-S3 AMOLED（RM67162、QSPI）に再生状態を表示する。ライブラリは GFX Library for Arduino。
// 描画は低優先度の専用タスク（core 0）で行い、再生タスク（core 1）を妨げない。
// 画面の文字は内蔵の英数字フォントで、日本語などASCII以外を含む曲名・フォルダー名は「---」にする
// （Web画面にはそのまま表示される）。Player.h の後に include する。

#include <WiFi.h>
#include <Arduino_GFX_Library.h>
#include <time.h>
#include "config.h"
#include "Player.h"

enum NetState { NET_CONNECTING, NET_CONNECTED, NET_FAILED, NET_FATAL };

static volatile NetState displayNet = NET_CONNECTING;
static volatile bool displayClientActive = false;
static volatile unsigned long displayWakeMs = 0;

// 操作があったときに呼ぶ：減光を解除する
void displayWake() { displayWakeMs = millis(); }

// メインループから呼ぶ：画面に出す通信状態を更新する
void displaySetStatus(NetState net, bool clientActive) {
  if (net != displayNet) displayWake();
  displayNet = net;
  displayClientActive = clientActive;
}

static Arduino_DataBus* displayBus = nullptr;
static Arduino_RM67162* displayPanel = nullptr;
static Arduino_Canvas* canvas = nullptr;  // 全画面分をPSRAMに描いてから転送する（ちらつき防止）

const int DISPLAY_WIDTH = 536;
const int DISPLAY_HEIGHT = 240;

// 画面に表示する内容。前回と違うときだけ描き直す
struct ScreenData {
  String title, folder, source, net, ip, clock;
  uint16_t sourceColor = 0, netColor = 0;
  PlayerState state = PLAYER_IDLE;
  int index = 0, count = 0, volume = 0, shiftX = 0, shiftY = 0;

  bool operator==(const ScreenData& o) const {
    return title == o.title && folder == o.folder && source == o.source && net == o.net && ip == o.ip &&
           clock == o.clock && sourceColor == o.sourceColor && netColor == o.netColor && state == o.state &&
           index == o.index && count == o.count && volume == o.volume && shiftX == o.shiftX && shiftY == o.shiftY;
  }
};

// ASCII以外を含む名前は「---」にする
static String screenText(const String& s) {
  for (size_t i = 0; i < s.length(); i++) {
    uint8_t c = (uint8_t)s[i];
    if (c < 0x20 || c >= 0x7F) return "---";
  }
  return s;
}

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

// パスまたはURLから曲名（拡張子なしのファイル名）を取り出す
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
  return screenText(s);
}

static String folderTitle(const String& name) {
  if (name == "(ルート)") return "(root)";
  if (!isUrl(name)) return screenText(name);
  return screenText(urlDecode(name.substring(name.indexOf("//") + 2)));
}

static void collectScreenData(ScreenData& d) {
  NetState net = displayNet;
  if (playerMutex) {
    String url, folder;
    xSemaphoreTake(playerMutex, portMAX_DELAY);
    url = currentUrl;
    d.index = currentIndex + 1;
    d.count = (int)playlist.size();
    int f = folderOf(currentIndex);
    if (f >= 0) folder = folders[f].name;
    xSemaphoreGive(playerMutex);
    if (url.length()) d.title = trackTitle(url);
    else d.title = "No track";
    if (folder.length()) d.folder = folderTitle(folder);
  }
  d.state = playerState;
  d.volume = playerVolume;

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

  if (net == NET_CONNECTED) {
    d.net = displayClientActive ? "CLIENT" : "WiFi OK";
    d.netColor = displayClientActive ? RGB565_GREEN : RGB565_DODGERBLUE;
    d.ip = WiFi.localIP().toString();
  } else if (net == NET_CONNECTING) {
    d.net = "WiFi connecting...";
    d.netColor = RGB565_RED;
  } else if (net == NET_FAILED) {
    d.net = "WiFi failed";
    d.netColor = RGB565_ORANGE;
  } else {
    d.net = "ERROR (see serial log)";
    d.netColor = RGB565_ORANGE;
  }

  struct tm t;
  if (getLocalTime(&t, 0)) {
    char buf[8];
    strftime(buf, sizeof(buf), "%H:%M", &t);
    d.clock = buf;
  }
}

// 指定の文字数で折り返して描く。入りきらなければ末尾を「...」にする
static void drawWrapped(const String& s, int x, int y, int size, int cols, int lines) {
  canvas->setTextSize(size);
  for (int i = 0; i < lines && i * cols < (int)s.length(); i++) {
    String line = s.substring(i * cols, min((int)s.length(), (i + 1) * cols));
    if (i == lines - 1 && (int)s.length() > lines * cols) line = line.substring(0, cols - 3) + "...";
    canvas->setCursor(x, y + i * (8 * size + 4));
    canvas->print(line);
  }
}

static void drawText(const String& s, int x, int y, int size, uint16_t color) {
  canvas->setTextSize(size);
  canvas->setTextColor(color);
  canvas->setCursor(x, y);
  canvas->print(s);
}

// 右端を right に揃えて描く（内蔵フォントの1文字の幅は 6×size）
static void drawTextRight(const String& s, int right, int y, int size, uint16_t color) {
  drawText(s, right - (int)s.length() * 6 * size, y, size, color);
}

static void drawScreen(const ScreenData& d) {
  const int left = 8 + d.shiftX;
  const int right = DISPLAY_WIDTH - 12 + d.shiftX;
  const int top = 6 + d.shiftY;

  canvas->fillScreen(RGB565_BLACK);

  // 上段：曲の取得元と時刻
  drawText(d.source, left, top, 2, d.sourceColor);
  drawTextRight(d.clock, right, top, 2, RGB565_WHITE);
  canvas->drawFastHLine(left, top + 22, right - left, RGB565_DARKGREY);

  // 中段：フォルダー名と曲名
  canvas->setTextColor(RGB565_CYAN);
  drawWrapped(d.folder, left, top + 34, 2, 43, 1);
  canvas->setTextColor(RGB565_WHITE);
  drawWrapped(d.title, left, top + 60, 4, 21, 2);

  // 再生状態と曲番号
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
  drawText(state, left, top + 136, 3, color);
  drawTextRight(String(d.index) + " / " + String(d.count), right, top + 136, 3, RGB565_WHITE);

  // 音量
  const int barX = left + 100;
  const int barW = right - barX;
  drawText("VOL " + String(d.volume), left, top + 174, 2, RGB565_WHITE);
  canvas->drawRect(barX, top + 175, barW, 12, RGB565_DARKGREY);
  canvas->fillRect(barX + 2, top + 177, (barW - 4) * d.volume / 100, 8, RGB565_CYAN);

  // 下段：通信状態とIPアドレス
  drawText(d.net, left, top + 206, 2, d.netColor);
  drawTextRight(d.ip, right, top + 206, 2, RGB565_LIGHTGREY);

  canvas->flush();
}

static void displayTask(void*) {
  static ScreenData shown;
  bool first = true;
  uint8_t brightness = DISPLAY_BRIGHTNESS;
  int lastVolume = -1;
  bool lastPaused = false;
  String lastSource;
  for (;;) {
    // 音量・一時停止・取得元の状態が変わったら減光を解除する
    ScreenData d;
    collectScreenData(d);
    bool paused = playerPaused;
    if (d.volume != lastVolume || paused != lastPaused || d.source != lastSource) {
      lastVolume = d.volume;
      lastPaused = paused;
      lastSource = d.source;
      displayWake();
    }

    // 焼き付き対策：表示位置を少しずつ動かす
    static const int8_t shifts[][2] = { { 0, 0 }, { 4, 2 }, { 0, 4 }, { -4, 2 }, { -2, -2 }, { 2, -2 } };
    const int8_t* shift = shifts[(millis() / DISPLAY_SHIFT_INTERVAL_MS) % 6];
    d.shiftX = shift[0];
    d.shiftY = shift[1];

    uint8_t wanted = millis() - displayWakeMs < DISPLAY_DIM_MS ? DISPLAY_BRIGHTNESS : DISPLAY_DIM_BRIGHTNESS;
    if (wanted != brightness) {
      brightness = wanted;
      displayPanel->setBrightness(brightness);
    }

    if (first || !(d == shown)) {
      first = false;
      drawScreen(d);
      shown = d;
    }
    vTaskDelay(pdMS_TO_TICKS(DISPLAY_POLL_MS));
  }
}

// 画面を初期化して描画タスクを起動する
bool displayInit() {
  displayBus = new Arduino_ESP32QSPI(TFT_CS_PIN, TFT_SCK_PIN, TFT_D0_PIN, TFT_D1_PIN, TFT_D2_PIN, TFT_D3_PIN);
  displayPanel = new Arduino_RM67162(displayBus, TFT_RST_PIN, DISPLAY_ROTATION);
  canvas = new Arduino_Canvas(DISPLAY_WIDTH, DISPLAY_HEIGHT, displayPanel);
  if (!canvas->begin()) return false;
  displayPanel->setBrightness(DISPLAY_BRIGHTNESS);
  canvas->setTextWrap(false);
  displayWake();
  return xTaskCreatePinnedToCore(displayTask, "display", DISPLAY_TASK_STACK, nullptr, DISPLAY_TASK_PRIORITY,
                                 nullptr, 0) == pdPASS;
}

#endif  // DISPLAY_H
