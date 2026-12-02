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

// 表示モード
enum DisplayMode { MODE_SPECTRUM = 1, MODE_VU = 2, MODE_CLOCK = 3 };
const int DISPLAY_MODE_COUNT = 3;
static volatile int displayMode = MODE_SPECTRUM;

// 設定ファイル（FATFS）。変更から DISPLAY_CONFIG_SAVE_DELAY_MS 後に書き込む（連続操作での書き込みを避ける）
const char* DISPLAY_CONFIG_FILE = "/DisplayConfig.txt";
const unsigned long DISPLAY_CONFIG_SAVE_DELAY_MS = 3000;
static volatile bool displayConfigDirty = false;
static volatile unsigned long displayConfigChangedMs = 0;

static void displayConfigChanged() {
  displayConfigChangedMs = millis();
  displayConfigDirty = true;
}

// 現在の表示モードと明るさを DisplayConfig.txt に書き出す
static void displaySaveConfig() {
  File f = FFat.open(DISPLAY_CONFIG_FILE, "w");
  if (!f) {
    Serial.printf("Failed to write %s\n", DISPLAY_CONFIG_FILE);
    return;
  }
  f.print("# Display settings (edit and reboot to apply; the player rewrites this file when you change them with the buttons)\r\n");
  f.print("# DisplayMode: 1 = spectrum, 2 = VU meter, 3 = clock\r\n");
  f.print("# Bright: 1-" + String(DISPLAY_LEVEL_COUNT) + " (brightness level)\r\n");
  f.print("DisplayMode=" + String((int)displayMode) + "\r\n");
  f.print("Bright=" + String((int)displayLevel) + "\r\n");
  f.close();
}

// 変更があれば保存する（再生タスクと描画タスクのどちらから呼んでも、保存は1回だけ）
static void displaySaveIfDirty() {
  if (__atomic_exchange_n(&displayConfigDirty, false, __ATOMIC_SEQ_CST)) displaySaveConfig();
}

// 曲のつなぎ目（再生タスクから呼ばれる）
void displayTrackGap() { displaySaveIfDirty(); }

// DisplayConfig.txt を読む（無ければ初期値で作る）。FATFSをマウントした後、画面の起動前に呼ぶ
void displayLoadConfig() {
  if (!FFat.exists(DISPLAY_CONFIG_FILE)) {
    Serial.printf("%s not found. Creating with default values\n", DISPLAY_CONFIG_FILE);
    displaySaveConfig();
    return;
  }
  File f = FFat.open(DISPLAY_CONFIG_FILE, "r");
  if (!f) return;
  while (f.available()) {
    String line = f.readStringUntil('\n');
    line.trim();
    line.replace("＝", "=");  // 全角の「＝」も受け付ける
    int eq = line.indexOf('=');
    if (line.length() == 0 || line[0] == '#' || eq < 1) continue;  // 空行・コメント・不正行は無視
    String key = line.substring(0, eq);
    String val = line.substring(eq + 1);
    key.trim();
    key.toUpperCase();
    val.trim();
    int n = val.toInt();
    if (key == "DISPLAYMODE" && n >= 1 && n <= DISPLAY_MODE_COUNT) displayMode = n;
    else if (key == "BRIGHT" && n >= 1 && n <= DISPLAY_LEVEL_COUNT) displayLevel = n;
  }
  f.close();
  Serial.printf("Loaded %s (DisplayMode=%d, Bright=%d)\n", DISPLAY_CONFIG_FILE, (int)displayMode, (int)displayLevel);
}

// 操作があったときに呼ぶ：減光を解除する
void displayWake() { displayWakeMs = millis(); }

// 明るさの段階を1つ上げる（最大の次は最小に戻る）
void displayCycleBrightness() {
  displayLevel = displayLevel % DISPLAY_LEVEL_COUNT + 1;
  displayConfigChanged();
}

// 表示モードを次へ（スペクトラム → VUメーター → 時刻 → スペクトラム）
void displayCycleMode() {
  displayMode = displayMode % DISPLAY_MODE_COUNT + 1;
  displayConfigChanged();
}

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
const bool DISPLAY_DEBUG_LOG = false;       // 全画面の描き直しや、描画の遅れをシリアルに出す（ちらつきの調査用）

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
  int mode = MODE_SPECTRUM;
  int shiftX = 0, shiftY = 0;

  bool operator==(const ScreenData& o) const {
    return title == o.title && source == o.source && ip == o.ip && clock == o.clock && sourceColor == o.sourceColor &&
           ipColor == o.ipColor && state == o.state && overlay == o.overlay && value == o.value && mode == o.mode && shiftX == o.shiftX &&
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
  // （getLocalTime は時々失敗して時刻が消え、全画面の描き直しが起きるので、time() から直接求める）
  struct tm t;
  time_t now = time(nullptr);
  localtime_r(&now, &t);
  if (t.tm_year >= 120) {  // 2020年以降なら、NTPで合っている
    char buf[8];
    strftime(buf, sizeof(buf), "%H:%M", &t);
    d.clock = buf;
  } else {
    d.clock = "";
  }
  d.mode = displayMode;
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

// ---------- VUメーター ----------
const float METER_SWEEP_DEG = 100.0f;  // 針が振れる角度（中央から左右に半分ずつ）
const float METER_RED_FROM = 0.8f;     // ここから先は赤
const float METER_BG_INNER = 0.4f;     // 背景を塗る内側の半径（外側に対する割合）
const int METER_BG_STEPS = 40;         // 背景の扇を分割する数
static const uint16_t METER_BG_COLOR = RGB565(255, 176, 0);  // アンバー
static const uint16_t METER_LABEL_COLOR = RGB565(255, 215, 0);  // 金色
static float needlePos[SPECTRUM_CHANNELS];     // 針の位置（0〜1）
static int needleShown[SPECTRUM_CHANNELS];     // 表示中の針の位置（1/250単位）

// 新しい音量に合わせて針を動かす（VUメーターのように、ゆっくり追従する）。変化があれば true
static bool updateMeters() {
  static float levels[SPECTRUM_CHANNELS];
  static unsigned long lastFreshMs = 0;
  if (spectrumLevels(levels)) lastFreshMs = millis();
  else if (millis() - lastFreshMs > 150) memset(levels, 0, sizeof(levels));  // 停止・一時停止

  bool changed = false;
  for (int ch = 0; ch < SPECTRUM_CHANNELS; ch++) {
    needlePos[ch] += (levels[ch] - needlePos[ch]) * 0.3f;
    int q = (int)(needlePos[ch] * 250.0f + 0.5f);
    if (q != needleShown[ch]) {
      needleShown[ch] = q;
      changed = true;
    }
  }
  return changed;
}

// 針の角度 pos（0〜1）の、中心から距離 r の点
static void meterPoint(int cx, int py, float pos, float r, int& x, int& y) {
  float a = (-METER_SWEEP_DEG / 2 + METER_SWEEP_DEG * pos) * (float)M_PI / 180.0f;
  x = cx + (int)lroundf(r * sinf(a));
  y = py - (int)lroundf(r * cosf(a));
}

// 太さ width px の線（線に直角な方向に広げた四角形を塗る）
static void drawThickLine(int x1, int y1, int x2, int y2, float width, uint16_t color) {
  float dx = x2 - x1, dy = y2 - y1;
  float len = sqrtf(dx * dx + dy * dy);
  if (len < 0.5f) {
    canvas->fillCircle(x1, y1, (int)(width / 2 + 0.5f), color);
    return;
  }
  float ox = -dy / len * width / 2, oy = dx / len * width / 2;
  int ax = lroundf(x1 + ox), ay = lroundf(y1 + oy), bx = lroundf(x1 - ox), by = lroundf(y1 - oy);
  int cx2 = lroundf(x2 - ox), cy2 = lroundf(y2 - oy), dx2 = lroundf(x2 + ox), dy2 = lroundf(y2 + oy);
  canvas->fillTriangle(ax, ay, bx, by, cx2, cy2, color);
  canvas->fillTriangle(ax, ay, cx2, cy2, dx2, dy2, color);
}

// 左右2つのメーター。左半分が左チャンネル、右半分が右チャンネル
static void drawMeters(const ScreenData& d) {
  const int R = 150, needleLength = 140;
  const int py = 6 + d.shiftY + SPECTRUM_Y + SPECTRUM_HEIGHT - 8;  // 針の根元
  const char* names[SPECTRUM_CHANNELS] = { "L", "R" };

  canvas->fillRect(0, SPECTRUM_ROW_FIRST, DISPLAY_WIDTH, SPECTRUM_ROWS, RGB565_BLACK);
  for (int ch = 0; ch < SPECTRUM_CHANNELS; ch++) {
    const int cx = DISPLAY_WIDTH / 4 + ch * DISPLAY_WIDTH / 2 + d.shiftX;
    // 背景：内側（半径の40%）から外側までをアンバー色で塗る
    for (int i = 0; i < METER_BG_STEPS; i++) {
      int xi1, yi1, xo1, yo1, xi2, yi2, xo2, yo2;
      meterPoint(cx, py, (float)i / METER_BG_STEPS, R * METER_BG_INNER, xi1, yi1);
      meterPoint(cx, py, (float)i / METER_BG_STEPS, R, xo1, yo1);
      meterPoint(cx, py, (float)(i + 1) / METER_BG_STEPS, R * METER_BG_INNER, xi2, yi2);
      meterPoint(cx, py, (float)(i + 1) / METER_BG_STEPS, R, xo2, yo2);
      canvas->fillTriangle(xi1, yi1, xo1, yo1, xo2, yo2, METER_BG_COLOR);
      canvas->fillTriangle(xi1, yi1, xo2, yo2, xi2, yi2, METER_BG_COLOR);
    }
    // 目盛りの円弧（赤い範囲つき）
    int px = 0, py0 = 0;
    for (int i = 0; i <= 50; i++) {
      float pos = i / 50.0f;
      int x, y;
      meterPoint(cx, py, pos, R, x, y);
      if (i) drawThickLine(px, py0, x, y, 4.0f, pos > METER_RED_FROM ? RGB565_RED : RGB565_WHITE);
      px = x;
      py0 = y;
    }
    // 目盛り線（10分割。偶数番目は長い）
    for (int i = 0; i <= 10; i++) {
      float pos = i / 10.0f;
      int x1, y1, x2, y2;
      meterPoint(cx, py, pos, R, x1, y1);
      meterPoint(cx, py, pos, R - (i % 2 == 0 ? 16 : 9), x2, y2);
      drawThickLine(x1, y1, x2, y2, 3.0f, pos > METER_RED_FROM ? RGB565_RED : RGB565_BLACK);  // アンバーの上で見えるよう黒
    }
    // 内側の黒い部分に「VU」（金色）
    titleFont.draw(canvas, "VU", cx - titleFont.width("VU") / 2, py - 54, METER_LABEL_COLOR);
    // チャンネル名
    statusFont.draw(canvas, names[ch], cx - 118, py - 16, RGB565_SKYBLUE);
    // 針（太さ3px）と根元
    int x, y;
    meterPoint(cx, py, needleShown[ch] / 250.0f, needleLength, x, y);
    drawThickLine(cx, py, x, y, 3.0f, RGB565_BLACK);  // アンバーの上で見えるよう黒
    canvas->fillCircle(cx, py, 5, RGB565_WHITE);
  }
}

// ---------- 7セグメント風の時刻 ----------
static const uint16_t SEGMENT_ON = RGB565_SKYBLUE;
static const uint16_t SEGMENT_OFF = RGB565(48, 48, 48);  // 消灯したセグメントは濃いグレー

// 横のセグメント（両端が尖った六角形）。xa〜xb、中心の高さ yc、太さ t
static void drawHorizontalSegment(int xa, int xb, int yc, int t, uint16_t color) {
  int h = t / 2;
  canvas->fillRect(xa + h, yc - h, xb - xa - t, t, color);
  canvas->fillTriangle(xa, yc, xa + h, yc - h, xa + h, yc + h, color);
  canvas->fillTriangle(xb, yc, xb - h, yc - h, xb - h, yc + h, color);
}

// 縦のセグメント。ya〜yb、中心の横位置 xc、太さ t
static void drawVerticalSegment(int xc, int ya, int yb, int t, uint16_t color) {
  int h = t / 2;
  canvas->fillRect(xc - h, ya + h, t, yb - ya - t, color);
  canvas->fillTriangle(xc, ya, xc - h, ya + h, xc + h, ya + h, color);
  canvas->fillTriangle(xc, yb, xc - h, yb - h, xc + h, yb - h, color);
}

// 1桁（左上 x, y、幅 w、高さ h、太さ t）。digit が負なら横棒（-）
static void drawSegmentDigit(int x, int y, int w, int h, int t, int digit) {
  // ビット0〜6 = a(上) b(右上) c(右下) d(下) e(左下) f(左上) g(中)
  static const uint8_t patterns[10] = { 63, 6, 91, 79, 102, 109, 125, 7, 127, 111 };
  const uint8_t bits = digit >= 0 && digit <= 9 ? patterns[digit] : 64;
  const int g = 2;  // セグメント間の隙間
  const int xl = x + t / 2, xr = x + w - t / 2;
  const int yt = y + t / 2, ym = y + h / 2, yb = y + h - t / 2;
  auto color = [&](int bit) { return (bits >> bit) & 1 ? SEGMENT_ON : SEGMENT_OFF; };
  drawHorizontalSegment(xl + g, xr - g, yt, t, color(0));
  drawVerticalSegment(xr, yt + g, ym - g, t, color(1));
  drawVerticalSegment(xr, ym + g, yb - g, t, color(2));
  drawHorizontalSegment(xl + g, xr - g, yb, t, color(3));
  drawVerticalSegment(xl, ym + g, yb - g, t, color(4));
  drawVerticalSegment(xl, yt + g, ym - g, t, color(5));
  drawHorizontalSegment(xl + g, xr - g, ym, t, color(6));
}

// 画面いっぱいに HH:MM（時刻が合うまでは --:--）
static void drawClockFace(const ScreenData& d) {
  const int w = 88, h = 158, t = 18, gap = 14, colonWidth = 24;
  const int total = 4 * w + 4 * gap + colonWidth;
  const int x0 = (DISPLAY_WIDTH - total) / 2 + d.shiftX;
  const int y0 = 6 + SPECTRUM_Y + 2 + d.shiftY;  // 1行目の線の下から、最終行の手前まで
  const bool valid = d.clock.length() == 5;
  auto digitAt = [&](int i) { return valid ? d.clock[i] - '0' : -1; };

  const int colonX = x0 + 2 * (w + gap);
  drawSegmentDigit(x0, y0, w, h, t, digitAt(0));
  drawSegmentDigit(x0 + w + gap, y0, w, h, t, digitAt(1));
  drawSegmentDigit(colonX + colonWidth + gap, y0, w, h, t, digitAt(3));
  drawSegmentDigit(colonX + colonWidth + gap + w + gap, y0, w, h, t, digitAt(4));
  const uint16_t colon = SEGMENT_ON;  // コロンは点滅させず常に点灯
  const int dot = t, dotX = colonX + (colonWidth - dot) / 2;
  canvas->fillRect(dotX, y0 + h / 3 - dot / 2, dot, dot, colon);
  canvas->fillRect(dotX, y0 + h * 2 / 3 - dot / 2, dot, dot, colon);
}

static void drawScreen(const ScreenData& d) {
  const int left = 8 + d.shiftX;
  const int right = DISPLAY_WIDTH - 12 + d.shiftX;
  const int top = 6 + d.shiftY;

  canvas->fillScreen(RGB565_BLACK);
  if (d.mode == MODE_CLOCK) drawClockFace(d);
  else if (d.mode == MODE_VU) drawMeters(d);
  else drawSpectrum(d);

  // 1行目：曲名（右端は時刻。時刻モードでは大きな時刻があるので出さない）
  int clockWidth = d.mode != MODE_CLOCK && d.clock.length() ? titleFont.width(d.clock) + 16 : 0;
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

      // 変更した設定（表示モード・明るさ）の保存。フラッシュ書き込み中は描画と音声がとぎれるので、
      // 再生中は曲のつなぎ目（displayTrackGap）まで待つ。停止・一時停止中は、操作が落ち着いてから保存する
      if (displayConfigDirty && millis() - displayConfigChangedMs >= DISPLAY_CONFIG_SAVE_DELAY_MS &&
          (playerState == PLAYER_PAUSED || playerState == PLAYER_IDLE || playerState == PLAYER_ERROR)) {
        displaySaveIfDirty();
      }
    }

    // 表示モードに応じて、スペクトラムまたはメーターを動かす（時刻モードは動く部分なし）
    bool moved = d.mode == MODE_SPECTRUM ? updateBars() : d.mode == MODE_VU ? updateMeters() : false;
    if (redraw) {
      if (!first && DISPLAY_DEBUG_LOG) {  // 全画面の描き直しの原因（ちらつきの調査用）
        Serial.printf("DISPLAY redraw: title=%d source=%d ip=%d clock=%d state=%d->%d overlay=%d mode=%d shift=%d\n",
                      d.title != shown.title, d.source != shown.source, d.ip != shown.ip, d.clock != shown.clock,
                      (int)shown.state, (int)d.state, d.overlay != shown.overlay || d.value != shown.value,
                      d.mode != shown.mode, d.shiftX != shown.shiftX || d.shiftY != shown.shiftY);
      }
      first = false;
      shown = d;
      drawScreen(shown);
      canvas->flush();
    } else if (moved) {
      if (shown.mode == MODE_VU) drawMeters(shown);
      else drawSpectrum(shown);
      flushSpectrum();
    }

    if (DISPLAY_DEBUG_LOG) {  // 1フレームが極端に長いとき（他の処理に止められたとき）を記録する
      unsigned long busy = (xTaskGetTickCount() - frameStart) * portTICK_PERIOD_MS;
      if (busy > 120) Serial.printf("DISPLAY slow frame: %lu ms (mode %d)\n", busy, (int)shown.mode);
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
