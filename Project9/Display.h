// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef DISPLAY_H
#define DISPLAY_H

// T-Display-S3 AMOLED（RM67162、QSPI）に表示する。ライブラリは GFX Library for Arduino。
// 画面は上から、曲名・スペクトラム・状態（再生状態、取得元、IPアドレス）。
// スクリーンセーバーは、全画面の星空で、星の輝きが周波数帯ごとの音の大きさで変わる（一時停止・停止中は中央に PAUSED）。
// 描画は低優先度の専用タスク（core 0）で行い、再生タスク（core 1）を妨げない。
// 文字はVLWフォントで描く。曲名は、FATFS に日本語フォントがあれば漢字・カタカナも表示できる（TitleFont.h）。
// 無ければ英数字とひらがなだけ。フォントに無い文字を含む名前は「---」にする（Web画面にはそのまま表示される）。
// Player.h の後に include する。

#include <WiFi.h>
#include <Arduino_GFX_Library.h>
#include <TFT_eSPI.h>
#include <time.h>
#include "config.h"
#include "Activity.h"
#include "Player.h"
#include "Battery.h"
#include "Spectrum.h"
#include "Diag.h"
#include "BootLog.h"
#include "SplashLogo.h"
#include "VlwFont.h"
#include "TitleFont.h"
#include "TransferState.h"
#include "NotoSansBold15.h"
#include "NotoSansBold36.h"
#include "NotoSansMonoSCB20.h"
#include "NotoSansMonoSCB27.h"

// 操作が無い時間がこれを超えたら、スクリーンセーバーを表示する（ミリ秒。0 なら自動では表示しない）。
// config.h に定義が無いときの値
#ifndef DISPLAY_SAVER_MS
#define DISPLAY_SAVER_MS 60000UL
#endif

enum NetState { NET_CONNECTING, NET_CONNECTED, NET_FAILED, NET_FATAL };

static volatile NetState displayNet = NET_CONNECTING;
static volatile unsigned long displayWakeMs = 0;
static volatile unsigned long displaySaverMs = DISPLAY_SAVER_MS;  // スクリーンセーバーを自動表示するまでの時間（ミリ秒。0 なら自動表示なし）。DisplayConfig.txt の SaverSec で変える

const int DISPLAY_LEVEL_COUNT = sizeof(DISPLAY_BRIGHTNESS_LEVELS) / sizeof(DISPLAY_BRIGHTNESS_LEVELS[0]);
static volatile int displayLevel = DISPLAY_BRIGHTNESS_DEFAULT_LEVEL;  // 明るさの段階（1-6）

// 表示モード
enum DisplayMode { MODE_SPECTRUM = 1, MODE_VU = 2, MODE_CLOCK = 3, MODE_SAVER = 4 };
const int DISPLAY_MODE_COUNT = 4;
static volatile int displayMode = MODE_SPECTRUM;
const int MODE_DIAG = 100;                // 診断画面（表示モードの順番には入れず、設定にも保存しない）
const int MODE_BATTERY = 101;             // バッテリー診断画面（同上）
static volatile int displayDiag = 0;      // 0:通常の表示、1:診断画面、2:バッテリー診断画面

// VUメーターの文字盤の面の色。{ 上下の端の色, 中央（上寄り）の明るい色 }
struct MeterFaceStyle {
  const char* name;
  uint8_t edge[3], light[3];
};
static const MeterFaceStyle METER_FACE_STYLES[] = {
  { "Yellow", { 233, 178, 84 }, { 255, 236, 176 } },  // 既定
  { "Blue", { 110, 160, 225 }, { 200, 225, 255 } },
  { "Orange", { 235, 130, 50 }, { 255, 200, 140 } },
  { "White", { 215, 215, 210 }, { 255, 255, 250 } },
  { "Green", { 130, 190, 100 }, { 215, 245, 185 } },
  { "Red", { 190, 40, 32 }, { 245, 105, 90 } },  // 針と、0 VU より右の目盛りは白
};
const int METER_FACE_STYLE_COUNT = sizeof(METER_FACE_STYLES) / sizeof(METER_FACE_STYLES[0]);
static volatile int meterFaceStyle = 0;  // METER_FACE_STYLES の番号

// スペクトラムのブロックの色（24bit の 0xRRGGBB）。DisplayConfig.txt の SpecLow / SpecMid / SpecHigh / SpecTop で変える。
// 初期値は RGB565_SKYBLUE（RGB565(136, 208, 232)）と RGB565_WHITE に相当する色
const uint32_t SPEC_COLOR_DEFAULT = 0x88D0E8;
const uint32_t SPEC_TOP_COLOR_DEFAULT = 0xFFFFFF;
const int SPEC_TOP_ROWS = 1;   // TOP の段数（最上段から）
const int SPEC_HIGH_ROWS = 3;  // 上部の段数（TOP の下）
const int SPEC_MID_ROWS = 3;   // 中部の段数（上部の下）。残りの段が下部
static uint32_t specColorLow = SPEC_COLOR_DEFAULT;   // 下部（中部より下の残りの段）
static uint32_t specColorMid = SPEC_COLOR_DEFAULT;   // 中部
static uint32_t specColorHigh = SPEC_COLOR_DEFAULT;  // 上部
static uint32_t specColorTop = SPEC_TOP_COLOR_DEFAULT;  // 最上段のブロックと、最高点のブロック

// 24bit の色を RGB565 にする
static uint16_t rgb24To565(uint32_t c) { return RGB565((c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF); }

// 「#RRGGBB」（# は省略可、大文字小文字どちらでも可）を読む。読めなければ false
static bool parseColor24(String val, uint32_t& out) {
  if (val.startsWith("#")) val = val.substring(1);
  if (val.length() != 6) return false;
  uint32_t c = 0;
  for (unsigned int i = 0; i < 6; i++) {
    char ch = val[i];
    int v;
    if (ch >= '0' && ch <= '9') v = ch - '0';
    else if (ch >= 'a' && ch <= 'f') v = ch - 'a' + 10;
    else if (ch >= 'A' && ch <= 'F') v = ch - 'A' + 10;
    else return false;
    c = (c << 4) | v;
  }
  out = c;
  return true;
}

// 色を「#RRGGBB」（大文字の16進）にする
static String color24ToString(uint32_t c) {
  char buf[8];
  snprintf(buf, sizeof(buf), "#%06lX", (unsigned long)(c & 0xFFFFFF));
  return String(buf);
}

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
  f.print("# DisplayMode: 1 = spectrum, 2 = VU meter, 3 = clock, 4 = screen saver\r\n");
  f.print("# Bright: 1-" + String(DISPLAY_LEVEL_COUNT) + " (brightness level)\r\n");
  f.print("# VuFace: color of the VU meter face (Yellow, Blue, Orange, White, Green, Red)\r\n");
  f.print("# SaverSec: seconds of no operation before the screen saver starts (0 = never)\r\n");
  f.print("# SpecTop: spectrum color of the top row and the peak block (#RRGGBB)\r\n");
  f.print("# SpecHigh / SpecMid: spectrum block colors of the next " + String(SPEC_HIGH_ROWS) + " rows / the " + String(SPEC_MID_ROWS) + " rows below them (#RRGGBB)\r\n");
  f.print("# SpecLow: spectrum block color of the remaining lower rows (#RRGGBB)\r\n");
  f.print("# Color samples: Red=#FF0000, Orange=#FF8000, SkyBlue=#88D0E8, LightGreen=#A0FF40, White=#FFFFFF\r\n");
  f.print("DisplayMode=" + String((int)displayMode) + "\r\n");
  f.print("Bright=" + String((int)displayLevel) + "\r\n");
  f.print("VuFace=" + String(METER_FACE_STYLES[meterFaceStyle].name) + "\r\n");
  f.print("SaverSec=" + String(displaySaverMs / 1000UL) + "\r\n");
  f.print("SpecLow=" + color24ToString(specColorLow) + "\r\n");
  f.print("SpecMid=" + color24ToString(specColorMid) + "\r\n");
  f.print("SpecHigh=" + color24ToString(specColorHigh) + "\r\n");
  f.print("SpecTop=" + color24ToString(specColorTop) + "\r\n");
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
    else if (key == "SAVERSEC") {
      bool digits = val.length() > 0;
      for (unsigned int i = 0; i < val.length(); i++) {
        if (val[i] < '0' || val[i] > '9') digits = false;
      }
      if (digits) {
        if (val.length() > 6 || n > 86400) n = 86400;  // 上限は 86400 秒
        if (n >= 0) displaySaverMs = (unsigned long)n * 1000UL;
      }
    } else if (key == "VUFACE") {
      for (int i = 0; i < METER_FACE_STYLE_COUNT; i++) {
        if (val.equalsIgnoreCase(METER_FACE_STYLES[i].name)) meterFaceStyle = i;
      }
    } else if (key == "SPECLOW") parseColor24(val, specColorLow);
    else if (key == "SPECMID") parseColor24(val, specColorMid);
    else if (key == "SPECHIGH") parseColor24(val, specColorHigh);
    else if (key == "SPECTOP") parseColor24(val, specColorTop);
  }
  f.close();
  Serial.printf("Loaded %s (DisplayMode=%d, Bright=%d, VuFace=%s, SaverSec=%lu, SpecLow=%s, SpecMid=%s, SpecHigh=%s, SpecTop=%s)\n", DISPLAY_CONFIG_FILE,
                (int)displayMode, (int)displayLevel, METER_FACE_STYLES[meterFaceStyle].name, displaySaverMs / 1000UL,
                color24ToString(specColorLow).c_str(), color24ToString(specColorMid).c_str(), color24ToString(specColorHigh).c_str(),
                color24ToString(specColorTop).c_str());
}

// 減光を解除する
void displayWake() { displayWakeMs = millis(); }

// 自動表示のスクリーンセーバー（表示モードは変えない）
static volatile unsigned long displayOperationMs = 0;  // 最後にボタンかWebで操作した時刻
static volatile bool displayAutoSaver = false;         // 自動表示中

// ボタンやWebの操作があったときに呼ぶ：自動表示のスクリーンセーバーと、減光を解除する
void displayUserActivity() {
  activityNote();  // 自動スリープの時間も数え直す
  displayOperationMs = millis();
  displayAutoSaver = false;
  displayWake();
}

bool displaySaverShowing() { return displayAutoSaver; }

// 音量と明るさの操作で呼ぶ：自動表示中はスクリーンセーバーを閉じず、減光だけを解除する
void displayAdjustActivity() {
  activityNote();
  if (displayAutoSaver) displayWake();
  else displayUserActivity();
}

// 明るさの段階を1つ上げる（最大の次は最小に戻る）
void displayCycleBrightness() {
  displayLevel = displayLevel % DISPLAY_LEVEL_COUNT + 1;
  displayConfigChanged();
}

// 診断画面の表示を切り替える
void displayToggleDiag() { displayDiag = (displayDiag + 1) % 3; }  // 通常 → 診断 → バッテリー診断 → 通常

// 表示モードを次へ（スペクトラム → VUメーター → 時刻 → スクリーンセーバー → スペクトラム）。診断画面の表示中は、閉じるだけ
void displayCycleMode() {
  if (displayDiag) {
    displayDiag = 0;
    return;
  }
  displayMode = displayMode % DISPLAY_MODE_COUNT + 1;
  displayConfigChanged();
}

// 表示モードを指定する（1:スペクトラム、2:VUメーター、3:時刻、4:スクリーンセーバー）。範囲外なら次のモードへ
void displaySetMode(int mode) {
  if (mode >= 1 && mode <= DISPLAY_MODE_COUNT) {
    displayDiag = 0;
    displayMode = mode;
    displayConfigChanged();
  } else {
    displayCycleMode();
  }
}

// メインループから呼ぶ：画面に出す通信状態を更新する
void displaySetStatus(NetState net) {
  if (net != displayNet) displayWake();
  displayNet = net;
}

// Bluetooth の受信機の確認などの表示（最終行に重ねる）。メインループから呼ぶ
const unsigned long DISPLAY_BT_MISSING_MS = 3000;          // 「No BT receiver」「No phone connected」を表示する時間
static volatile bool displayBtChecking = false;            // 確認中
static volatile bool displayBtMissing = false;             // 見つからなかった（受信機、またはスマートフォン）
static volatile bool displayBtNoPhone = false;             // 見つからなかったのはスマートフォン
static volatile unsigned long displayBtMissingMs = 0;

void displaySetBtChecking(bool checking) {
  if (checking && !displayBtChecking) displayBtMissing = false;
  displayBtChecking = checking;
}

static void displayShowBtResult(bool noPhone) {
  displayBtNoPhone = noPhone;
  displayBtMissingMs = millis();
  displayBtMissing = true;
  displayUserActivity();
}

void displayShowBtMissing() { displayShowBtResult(false); }
void displayShowBtNoPhone() { displayShowBtResult(true); }

void displayClearBtNotice() {
  displayBtChecking = false;
  displayBtMissing = false;
}

// 受信係のファーム更新の表示（最終行に重ねる）。メインループから呼ぶ
const unsigned long DISPLAY_FW_RESULT_MS = 10000;  // 結果を表示する時間
static volatile int displayFwState = 0;            // 0:なし、1:更新中、2:成功、3:失敗
static volatile int displayFwPercent = 0;
static volatile unsigned long displayFwResultMs = 0;

void displayShowFwProgress(int percent) {
  displayFwPercent = percent;
  if (displayFwState != 1) {
    displayFwState = 1;
    displayUserActivity();
  }
}

void displayShowFwResult(bool ok) {
  displayFwResultMs = millis();
  displayFwState = ok ? 2 : 3;
  displayUserActivity();
}

static volatile bool displaySleepRequested = false;
static volatile bool displayAsleep = false;

const unsigned long DISPLAY_SLEEP_POPUP_MS = 2000;        // スリープ前に「Sleep」を表示する時間
const unsigned long DISPLAY_LOW_BATTERY_POPUP_MS = 10000;  // 電圧低下で「Low Battery」を表示する時間

// 「Sleep」または「Low Battery」を表示してから、画面を消してパネルをスリープさせる。
// パネルを操作するのは描画タスクなので、依頼して完了を待つ
static volatile bool displayLowBattery = false;  // スリープ前のポップアップに「Low Battery」を出す

static unsigned long displayPopupMs() { return displayLowBattery ? DISPLAY_LOW_BATTERY_POPUP_MS : DISPLAY_SLEEP_POPUP_MS; }

void displaySleep() {
  displaySleepRequested = true;
  const unsigned long startMs = millis();
  while (!displayAsleep && millis() - startMs < displayPopupMs() + 1000) delay(10);
}

static Arduino_DataBus* displayBus = nullptr;
static Arduino_RM67162* displayPanel = nullptr;
const int DISPLAY_WIDTH = 536;
const int DISPLAY_HEIGHT = 240;

// 描画は TFT_eSPI のスプライト（全画面分をPSRAMに描いてから転送する。ちらつき防止）。
// TFT_eSPI 自体は画面を直接制御せず、パネルへの転送は GFX Library for Arduino が行う。
// スプライトの画素はバイト順が入れ替わっているので、ビッグエンディアン用の転送関数を使う
static TFT_eSPI displayTft;
static TFT_eSprite displaySprite(&displayTft);
static TFT_eSprite* canvas = &displaySprite;
static uint16_t* canvasPixels() { return (uint16_t*)displaySprite.getPointer(); }

// 画面の一部の範囲（x1 と y1 は含まない）
struct ScreenRect {
  int x0, y0, x1, y1;
  int area() const { return (x1 - x0) * (y1 - y0); }
};
const int FLUSH_MERGE_PIXELS = 400;  // 転送を1回増やす手間を、画素数に換算した目安（これより無駄が少なければ、まとめて送る）

// 画面の一部（x1 と y1 は含まない）だけを転送する。RM67162 に合わせて、範囲は偶数に広げる。
// PSRAM の画素をそのまま渡すと、SPI ドライバが 2KB ごとに内部RAMを確保して写すので、ここの内部RAMのバッファに詰めて渡す
static void flushRect(int x0, int y0, int x1, int y1) {
  DMA_ATTR static uint16_t chunk[1024];
  x0 = max(x0, 0) & ~1;
  y0 = max(y0, 0) & ~1;
  x1 = min((x1 + 1) & ~1, DISPLAY_WIDTH);
  y1 = min((y1 + 1) & ~1, DISPLAY_HEIGHT);
  const int w = x1 - x0;
  if (w <= 0 || y1 <= y0) return;
  const int chunkRows = (int)(sizeof(chunk) / sizeof(chunk[0])) / w;
  displayPanel->startWrite();
  displayPanel->writeAddrWindow(x0, y0, w, y1 - y0);
  for (int y = y0; y < y1; y += chunkRows) {
    const int rows = min(chunkRows, y1 - y);
    for (int i = 0; i < rows; i++) memcpy(chunk + i * w, canvasPixels() + (y + i) * DISPLAY_WIDTH + x0, w * sizeof(uint16_t));
    displayBus->writeBytes((uint8_t*)chunk, rows * w * sizeof(uint16_t));
  }
  displayPanel->endWrite();
}

const unsigned long DISPLAY_FRAME_MS = 40;  // スペクトラムの更新間隔
const bool DISPLAY_DEBUG_LOG = false;       // 全画面の描き直しや、描画の遅れをシリアルに出す（ちらつきの調査用）

// 縦の配置（表示位置の基準 top からの距離）
const int SPECTRUM_Y = 40;
const int SPECTRUM_HEIGHT = 162;
const int STATUS_Y = 210;
// スペクトラムだけを書き換えるときに転送する行（表示位置をずらす範囲を含む。偶数にする）
const int SPECTRUM_ROW_FIRST = 42;
const int SPECTRUM_ROWS = 172;

static const VlwFont statusFont(NotoSansBold15);    // 最下段の状態
static const VlwFont popupFont(NotoSansBold36);     // スリープ前のポップアップ
static const VlwFont diagFont(NotoSansMonoSCB27, 15);  // 診断画面（等幅。1文字の幅は15px）
static const VlwFont diagSmallFont(NotoSansMonoSCB20, 11);  // 診断画面の小さい行（等幅。1文字の幅は11px）

// 文字で表示する内容。前回と違うときだけ全画面を描き直す
struct ScreenData {
  String title, source, ip, clock;
  uint16_t sourceColor = 0, ipColor = 0;
  PlayerState state = PLAYER_IDLE;
  int overlay = 0;  // 最終行に重ねて表示するもの（0:なし、1:音量、2:明るさ、3:BT受信機の確認中、4:BT受信機なし、5:スマートフォン未接続、
                    // 6:受信機の更新中、7:受信機の更新成功、8:受信機の更新失敗、9:SFTP の受信中、10:SFTP の送信中）
  int value = 0;    // その値（音量は0-100、明るさは段階1-6、更新中と SFTP の転送中は進み具合の%。-1 なら転送の総量が分からない）
  uint32_t transferDone = 0;  // 総量が分からない転送の、転送した量（バイト）
  int transferStep = 0;       // 総量が分からない転送の、動くバーの位置
  int mode = MODE_SPECTRUM;
  int shiftX = 0, shiftY = 0;
  int batteryCv = 0;  // バッテリー電圧（0.01V単位。4.30V なら 430）
  int splash = 0;     // 起動中のスプラッシュ画面（0:なし、1:WiFi接続中、2:曲の一覧を作成中、3:Bluetooth の開始中）
  uint32_t rate = 0, kbps = 0;  // サンプリングレート（Hz）と平均ビットレート（kbps）。VUメーターの台座に出す
  DiagData diag;                // 診断画面の値（診断画面の表示中だけ集める）
  int vsysCv = 0;               // バッテリー診断画面の VSYS 電圧（0.01V単位）
  int batteryNowCv = 0;         // バッテリー診断画面の電池の電圧（0.01V単位。平滑化なし）
  uint32_t historySerial = 0;   // バッテリー診断画面のグラフの更新回数
  uint32_t trackSerial = 0;     // 曲が変わった回数
  bool saverPaused = false;     // スクリーンセーバーに「PAUSED」を出す

  bool operator==(const ScreenData& o) const {
    return title == o.title && source == o.source && ip == o.ip && clock == o.clock && sourceColor == o.sourceColor &&
           ipColor == o.ipColor && state == o.state && overlay == o.overlay && value == o.value &&
           transferDone == o.transferDone && transferStep == o.transferStep && mode == o.mode && shiftX == o.shiftX &&
           shiftY == o.shiftY && batteryCv == o.batteryCv && splash == o.splash && rate == o.rate && kbps == o.kbps &&
           diag == o.diag && vsysCv == o.vsysCv && batteryNowCv == o.batteryNowCv && historySerial == o.historySerial &&
           trackSerial == o.trackSerial && saverPaused == o.saverPaused;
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
  String s = entryLabel(track);
  if (isUrl(s)) {
    int q = s.indexOf('?');
    if (q >= 0) s = s.substring(0, q);
  }
  s = s.substring(s.lastIndexOf('/') + 1);
  if (isUrl(track)) s = urlDecode(s);
  stripAudioExtension(s);
  s = composeVoicedKana(s);
  return titleFont().covers(s) ? s : String("---");
}

// Bluetooth 入力の1行目：「曲名 - アーティスト名」。曲名が分からなければモード名。
// フォントに無い文字を含む場合、曲名は「---」にし、アーティスト名は省く
static String btScreenTitle() {
  String title, artist;
  playerGetBtTrack(title, artist);
  if (!title.length()) return "Bluetooth input";
  title = composeVoicedKana(title);
  artist = composeVoicedKana(artist);
  const VlwFont& font = titleFont();
  String s = font.covers(title) ? title : String("---");
  if (artist.length() && font.covers(artist)) s += " - " + artist;
  return s;
}

// 自動表示にするかを決める。操作が無いまま displaySaverMs たったら、再生中・一時停止中・停止中（音が来ていない）の
// どれでも表示する。曲のつなぎ目（接続中・読み込み中）は、表示中ならそのまま続ける。エラーのときは表示しない
static bool updateAutoSaver(bool blocked) {
  const unsigned long operationMs = displayOperationMs;  // millis() より先に読む（別のコアで更新されるため）
  const PlayerState state = playerState;
  const bool between = state == PLAYER_CONNECTING || state == PLAYER_BUFFERING;
  const bool ready = state != PLAYER_ERROR && (!between || playerPaused || displayAutoSaver);
  displayAutoSaver = displaySaverMs > 0 && !blocked && ready && displayMode != MODE_SAVER &&
                     millis() - operationMs >= displaySaverMs;
  return displayAutoSaver;
}

// Bluetooth 入力モードで起動（スリープからの復帰を含む）したときのスプラッシュ画面。曲の一覧は作らないので、
// WiFi につながるまで表示し、時間は下の範囲にする（通常の起動の見え方にそろえる。WiFi が無くても終わる）。
// 表示だけで、音や受信係との接続は待たせない。起動後にモードを切り替えたときは出さない
const unsigned long DISPLAY_BT_SPLASH_MIN_MS = 3000;
const unsigned long DISPLAY_BT_SPLASH_MAX_MS = 8000;
static bool displayBtSplash = false;  // 表示中（一度終えたら、次の起動まで出さない）
static unsigned long displayBtSplashMs = 0;

static void collectScreenData(ScreenData& d) {
  NetState net = displayNet;
  if (playerMutex) {
    String url;
    xSemaphoreTake(playerMutex, portMAX_DELAY);
    url = currentUrl;
    xSemaphoreGive(playerMutex);
    static String lastUrl;
    static uint32_t trackSerial = 0;
    if (url != lastUrl) {
      lastUrl = url;
      trackSerial++;
    }
    d.trackSerial = trackSerial;
    if (url.length()) d.title = trackTitle(url);
    else d.title = "No track";
  }
  d.state = playerState;
  d.rate = playerRate;
  d.kbps = playerBitrate;

  if (playerNasNoSource()) {
    d.source = "NAS: NO SOURCE";
    d.sourceColor = RGB565_RED;
  } else if (playerNasError()) {
    d.source = "NAS: RETRY " + String(nasFailCount);
    d.sourceColor = RGB565_MAGENTA;
  } else if (playerNasFallback()) {
    d.source = "NAS down";                 // 代替の playlist.txt で再生中（長い文字を避けて短く表示する）
    d.sourceColor = RGB565(170, 0, 0);     // 濃い赤（エラーの赤 RGB565_RED より暗い）
  } else {
    d.source = nasMode ? (nasConfig.dlna ? "DLNA" : "NAS") : "playlist.txt";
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
  const int diagPage = displayDiag;
  // バッテリー診断画面を開いたとき再生中なら一時停止し、閉じたら再開する
  // （表示中に手動で再開した場合は、何もしない）
  static bool batteryPage = false, autoPaused = false;
  if ((diagPage == 2) != batteryPage) {
    batteryPage = diagPage == 2;
    if (batteryPage) {
      autoPaused = (playerState == PLAYER_PLAYING || playerState == PLAYER_BUFFERING || playerState == PLAYER_CONNECTING) &&
                   playerSetPaused(true);
    } else {
      if (autoPaused && !playerAutoPaused()) playerSetPaused(false);  // SFTP の転送のために止めたものは、転送の後で再開する
      autoPaused = false;
    }
  }
  d.mode = diagPage == 1 ? MODE_DIAG : diagPage == 2 ? MODE_BATTERY : (int)displayMode;
  diagSample();  // Web の診断でも使うので、どの表示モードでも測る
  d.diag = DiagData();
  if (d.mode == MODE_DIAG) diagCollect(d.diag);
  d.batteryCv = (batteryMilliVolts() + 5) / 10;
  batterySampleGraph();
  d.vsysCv = d.mode == MODE_BATTERY ? (vsysMv + 5) / 10 : 0;
  d.batteryNowCv = d.mode == MODE_BATTERY ? (batteryNowMv + 5) / 10 : 0;
  if (d.mode == MODE_BATTERY) {
    d.title = "DIAG BAT";  // 1行目の左上は、曲名の代わりに画面の名前
    // 右上は、時刻の代わりに起動してからの経過時間（hh:mm:ss）
    const unsigned long sec = millis() / 1000;
    char elapsed[12];
    snprintf(elapsed, sizeof(elapsed), "%02lu:%02lu:%02lu", sec / 3600 % 100, sec / 60 % 60, sec % 60);
    d.clock = elapsed;
  }
  d.historySerial = d.mode == MODE_BATTERY ? batteryHistorySerial : 0;
  const bool bt = playerBtMode();
  if (displayBtSplash) {
    const unsigned long shownMs = millis() - displayBtSplashMs;
    if (!bt || net == NET_FATAL || shownMs >= DISPLAY_BT_SPLASH_MAX_MS ||
        (net == NET_CONNECTED && shownMs >= DISPLAY_BT_SPLASH_MIN_MS)) {
      displayBtSplash = false;  // モードを抜けた場合は、下の通常の起動の表示になる
    }
  }
  if (bt) d.splash = !displayBtSplash ? 0 : net == NET_CONNECTED ? 3 : 1;
  else d.splash = !playerIsStarting() || net == NET_FATAL ? 0 : net == NET_CONNECTED ? 2 : 1;
  if (d.splash) d.title = "Music Player";
  if (bt) {  // Bluetooth 入力：曲名の位置にスマートフォンの曲名（またはモード名）、取得元の位置に「Bluetooth」
    if (d.mode != MODE_BATTERY && !d.splash) d.title = playerBtReceiving() ? btScreenTitle() : String("Bluetooth input - no signal");
    d.source = "Bluetooth";
    d.sourceColor = RGB565_SKYBLUE;
  }
  // 通常の再生で、WiFi につながらない・再生できる曲が無いときは、その表示を隠さない
  const bool sourceError = !playerBtMode() && (net != NET_CONNECTED || playerNasNoSource());
  if (updateAutoSaver(diagPage != 0 || d.splash || net == NET_FATAL || sourceError)) d.mode = MODE_SAVER;
  d.saverPaused = d.mode == MODE_SAVER && (playerPaused || d.state == PLAYER_IDLE);  // 曲のつなぎ目では出さない
}

const unsigned long PEAK_HOLD_MS = 200;     // 最高点（白）を残す時間
const unsigned long VOLUME_SHOW_MS = 3000;   // 音量表示を続ける時間
const int BLOCK_HEIGHT = 5;                // バーを構成するブロックの高さ
const int BLOCK_GAP = 3;                    // ブロックの間隔
const int BLOCK_PITCH = BLOCK_HEIGHT + BLOCK_GAP;

static uint8_t barHeights[SPECTRUM_BARS];   // 表示中のバーの高さ（画素）。左のバー、右のバーの順
static uint8_t peakHeights[SPECTRUM_BARS];  // 最高点の高さ（画素）
static unsigned long peakMs[SPECTRUM_BARS];

const int SPECTRUM_BLOCKS = SPECTRUM_HEIGHT / BLOCK_PITCH;          // バー1本の段数（領域からはみ出さない）
static uint16_t spectrumDrawn[SPECTRUM_BARS][SPECTRUM_BLOCKS];      // 画面に描いてある各ブロックの色（下から順。消灯は黒）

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
// バーは下から積んだブロック（高さ5px、間隔3px）で描き、最高点は SpecTop の色（初期値は白）のブロックで描く。
// ブロックの色は段の位置で決める：上から SPEC_TOP_ROWS 段が SpecTop、次の SPEC_HIGH_ROWS 段が SpecHigh、
// 次の SPEC_MID_ROWS 段が SpecMid、残りが SpecLow の色
// 描いてある色（spectrumDrawn）と違うブロックだけを描く。flush なら、描いた範囲を転送する
static void drawSpectrumBlocks(const ScreenData& d, bool flush) {
  const int pitch = 21, width = 17, centerGap = 12;
  const int total = SPECTRUM_BARS * pitch - (pitch - width) + centerGap;
  const int left = (DISPLAY_WIDTH - total) / 2 + d.shiftX;
  const int bottom = 6 + d.shiftY + SPECTRUM_Y + SPECTRUM_HEIGHT;
  const int topStart = SPECTRUM_BLOCKS - SPEC_TOP_ROWS;  // ここから上が TOP
  const int highStart = topStart - SPEC_HIGH_ROWS;       // ここから上が上部
  const int midStart = highStart - SPEC_MID_ROWS;        // ここから上が中部、これより下が下部
  const uint16_t colorLow = rgb24To565(specColorLow);
  const uint16_t colorMid = rgb24To565(specColorMid);
  const uint16_t colorHigh = rgb24To565(specColorHigh);
  const uint16_t colorTop = rgb24To565(specColorTop);

  ScreenRect pending = { 0, 0, 0, 0 };  // まだ転送していない範囲
  for (int i = 0; i < SPECTRUM_BARS; i++) {
    const int x = left + i * pitch + (i >= SPECTRUM_BANDS ? centerGap : 0);
    const int blocks = barHeights[i] / BLOCK_PITCH;
    const int peak = peakHeights[i] > 0 ? min(peakHeights[i] / BLOCK_PITCH, SPECTRUM_BLOCKS - 1) : -1;
    int first = -1, last = -1;  // 描いたブロックの範囲
    for (int k = 0; k < SPECTRUM_BLOCKS; k++) {
      const uint16_t lit = k >= topStart ? colorTop : k >= highStart ? colorHigh : k >= midStart ? colorMid : colorLow;
      const uint16_t color = k == peak ? colorTop : k < blocks ? lit : RGB565_BLACK;
      if (color == spectrumDrawn[i][k]) continue;
      spectrumDrawn[i][k] = color;
      canvas->fillRect(x, bottom - k * BLOCK_PITCH - BLOCK_HEIGHT, width, BLOCK_HEIGHT, color);
      if (first < 0) first = k;
      last = k;
    }
    if (!flush || first < 0) continue;

    // 隣のバーとまとめて送っても画素があまり増えなければ、まとめる
    const ScreenRect r = { x, bottom - last * BLOCK_PITCH - BLOCK_HEIGHT, x + width, bottom - first * BLOCK_PITCH };
    const ScreenRect both = { pending.x0, min(pending.y0, r.y0), r.x1, max(pending.y1, r.y1) };
    if (!pending.area()) {
      pending = r;
    } else if (both.area() <= pending.area() + r.area() + FLUSH_MERGE_PIXELS) {
      pending = both;
    } else {
      flushRect(pending.x0, pending.y0, pending.x1, pending.y1);
      pending = r;
    }
  }
  flushRect(pending.x0, pending.y0, pending.x1, pending.y1);  // 空なら何もしない
}

// スペクトラムを全部描く
static void drawSpectrum(const ScreenData& d) {
  canvas->fillRect(0, SPECTRUM_ROW_FIRST, DISPLAY_WIDTH, SPECTRUM_ROWS, RGB565_BLACK);
  memset(spectrumDrawn, 0, sizeof(spectrumDrawn));
  drawSpectrumBlocks(d, false);
}

// ---------- 最終行の音量・明るさ・BT受信機の確認と更新・SFTP の転送の表示 ----------
// 最終行に出す転送の進み具合を d に入れる。画面のタスクから呼ぶ。show が false なら、出さない。
// 内容を変えるのは TRANSFER_DRAW_MS に1回までにする
static void collectTransfer(ScreenData& d, bool show) {
  static int overlay = 0, percent = 0, step = 0;  // 出している内容
  static uint32_t done = 0;
  static unsigned long changeMs = 0;
  if (millis() - changeMs >= TRANSFER_DRAW_MS) {
    const TransferStatus t = transferRead();
    const int newOverlay = !t.visible ? 0 : t.receiving ? 9 : 10;
    const bool sized = t.sized && t.total > 0;
    const int newPercent = !t.visible ? 0 : sized ? (int)((uint64_t)t.done * 100 / t.total) : -1;
    const uint32_t newDone = t.visible && !sized ? t.done : 0;
    if (newOverlay != overlay || newPercent != percent || newDone != done) {
      step = newPercent < 0 ? (step + 1) % 8 : 0;
      overlay = newOverlay;
      percent = newPercent;
      done = newDone;
      changeMs = millis();
    }
  }
  if (!show || !overlay) return;
  d.overlay = overlay;
  d.value = percent;
  d.transferDone = done;
  d.transferStep = step;
}

// SFTP の転送。作りは音量のバーと同じ。総量が分からないときは、% の代わりに転送した量を出し、短い棒を左右に動かす
static void drawTransfer(const ScreenData& d, int left, int right, int y) {
  char amount[16];
  if (d.value >= 0) snprintf(amount, sizeof(amount), "%d%%", d.value);
  else if (d.transferDone < 1024 * 1024) snprintf(amount, sizeof(amount), "%luKB", (unsigned long)(d.transferDone / 1024));
  else snprintf(amount, sizeof(amount), "%.1fMB", d.transferDone / 1048576.0);
  statusFont.draw(canvas, String(d.overlay == 9 ? "SFTP receiving " : "SFTP sending ") + amount, left, y, RGB565_WHITE);

  const int barX = left + 190;  // 一番長い「SFTP receiving 1023KB」と重ならない位置
  const int innerW = right - barX - 4;
  canvas->drawRect(barX, y + 1, right - barX, 12, RGB565_DARKGREY);
  int from = 0, width = innerW * d.value / 100;
  if (d.value < 0) {
    width = innerW / 5;
    from = (innerW - width) * (d.transferStep <= 4 ? d.transferStep : 8 - d.transferStep) / 4;
  }
  canvas->fillRect(barX + 2 + from, y + 3, width, 8, RGB565_CYAN);
}

static void drawOverlay(const ScreenData& d) {
  const int left = 8 + d.shiftX;
  const int right = DISPLAY_WIDTH - 12 + d.shiftX;
  const int top = 6 + d.shiftY;
  const int barX = left + 100;
  const int barW = right - barX;
  if (d.overlay >= 9) {
    drawTransfer(d, left, right, top + STATUS_Y);
  } else if (d.overlay == 6) {
    statusFont.draw(canvas, "Updating BT receiver... " + String(d.value) + "%", left, top + STATUS_Y, RGB565_YELLOW);
    const int fwBarX = left + 260;
    canvas->drawRect(fwBarX, top + STATUS_Y + 1, right - fwBarX, 12, RGB565_DARKGREY);
    canvas->fillRect(fwBarX + 2, top + STATUS_Y + 3, (right - fwBarX - 4) * d.value / 100, 8, RGB565_CYAN);
  } else if (d.overlay >= 7) {
    const bool ok = d.overlay == 7;
    statusFont.draw(canvas, ok ? "BT receiver updated" : "BT receiver update failed", left, top + STATUS_Y,
                    ok ? RGB565_GREEN : RGB565_ORANGE);
  } else if (d.overlay >= 3) {
    const bool checking = d.overlay == 3;
    const char* text = checking ? "Checking BT receiver..." : d.overlay == 5 ? "No phone connected" : "No BT receiver";
    statusFont.draw(canvas, text, left, top + STATUS_Y, checking ? RGB565_YELLOW : RGB565_ORANGE);
  } else if (d.overlay == 1) {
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
}

// ---------- スクリーンセーバー ----------
// 星空。黒い背景の全画面に星を散らし、星ごとに割り当てた周波数帯のピーク値で輝きの強さを変える。
// 低音の星は大きくて少なく、高音の星は小さくて多い。大きい星は、強く輝くときに周りのにじみと十字の光芒を出す。
// 無音・停止中も、星ごとに位相をずらしてほんのり瞬く。ときどき流れ星が斜め下へ流れる。
// 星の形は大きさごとに起動時に表（PSRAM）にしておく。描くときは、明るさが変わった星と流れ星の範囲だけを消し、
// そこに重なる星を描く（重なりは明るいほうを残すので、範囲の外にはみ出して描き直しても変わらない）

// 星の数と大きさ（帯域ごと。低音から順）
static const int SAVER_BAND_STARS[SPECTRUM_ARC_BANDS] = { 3, 3, 5, 7, 8, 10, 12, 12 };    // 星の数（合計60）
static const uint8_t SAVER_BAND_SIZE[SPECTRUM_ARC_BANDS] = { 0, 1, 2, 2, 3, 3, 4, 4 };    // SAVER_SIZES の番号
const int SAVER_MAX_STARS = 200;                                                         // 星の数の合計の上限
const int SAVER_MAX_RECTS = 32;  // 1フレームで転送する範囲の数の上限（超える分は、近い範囲とまとめる）
struct SaverStarSize {
  float core;  // 星の本体の半径
  float halo;  // にじみの半径
  int spike;   // 十字の光芒の長さ（0 なら出さない）
  int space;   // 配置するときに、周りに空ける目安の半径
};
static const SaverStarSize SAVER_SIZES[] = {
  { 2.8f, 12.0f, 22, 18 },
  { 2.2f, 9.0f, 16, 14 },
  { 1.6f, 6.0f, 8, 9 },
  { 1.1f, 3.5f, 0, 5 },
  { 0.7f, 2.0f, 0, 3 },
};
const int SAVER_SIZE_COUNT = sizeof(SAVER_SIZES) / sizeof(SAVER_SIZES[0]);

// 輝きの強さ
const unsigned long SAVER_PEAK_HOLD_MS = 150;  // 帯域のピーク値を保持する時間
const float SAVER_DECAY_MS = 350.0f;           // 保持した後の減衰の速さ（約37%になるまでの時間）
const float SAVER_INPUT_LOW = 0.30f;           // ピーク値（0〜1）がこれ以下なら輝かない
const float SAVER_INPUT_HIGH = 0.85f;          // ピーク値がこれ以上なら最大の輝き
const float SAVER_GAMMA = 2.0f;                // 大きいほど、強い音と弱い音の差がはっきりする
const float SAVER_GAIN_MIN = 0.7f;             // 星ごとの輝きやすさのばらつき（この値〜1.0倍）
const float SAVER_IDLE_MIN = 0.12f;            // 無音のときの瞬きの暗いほうの明るさ（0〜1）
const float SAVER_IDLE_MAX = 0.38f;            // 同、明るいほう
const int SAVER_TWINKLE_MIN_MS = 2000;         // 瞬きの周期（星ごとに、この範囲で決める）
const int SAVER_TWINKLE_MAX_MS = 6000;
const float SAVER_HALO_FROM = 0.40f;           // 明るさがこれを超えると、にじみが出る
const float SAVER_SPIKE_FROM = 0.55f;          // 同、光芒
const int SAVER_HALO_STRENGTH = 150;           // にじみの濃さ（0〜255）
const int SAVER_SPIKE_STRENGTH = 230;          // 光芒の濃さ（0〜255）

// 流れ星
const int SAVER_METEOR_WAIT_MIN_MS = 30000;    // 消えてから次が流れるまでの時間（この範囲で毎回決める）
const int SAVER_METEOR_WAIT_MAX_MS = 180000;
const unsigned long SAVER_METEOR_MS = 800;     // 流れている時間
const float SAVER_METEOR_SPEED = 450.0f;       // 速さ（1秒あたりの画素数）
const float SAVER_METEOR_TAIL = 100.0f;        // 尾の長さ（画素）
const int SAVER_METEOR_ANGLE_MIN = 20;         // 向き（水平から下向きの角度。左右はどちらか）
const int SAVER_METEOR_ANGLE_MAX = 45;
const float SAVER_METEOR_HEAD_RADIUS = 1.6f;   // 先頭の丸の半径

// 星の色（白、青み、黄み）と、選ばれる割合（%）
static const uint8_t SAVER_TINTS[][3] = { { 255, 255, 255 }, { 165, 198, 255 }, { 255, 222, 155 } };
static const uint8_t SAVER_TINT_PERCENT[] = { 60, 22, 18 };
const int SAVER_TINT_COUNT = sizeof(SAVER_TINTS) / sizeof(SAVER_TINTS[0]);
const int SAVER_LEVELS = 64;  // 明るさの段階
static const uint16_t SAVER_PAUSED_COLOR = RGB565(112, 112, 112);  // 「PAUSED」の色（濃いめのグレー）

// 星の形の1画素：中心からの位置と、本体・にじみ・光芒の濃さ
struct SaverPixel {
  int8_t dx, dy;
  uint8_t core, halo, spike;
};
static SaverPixel* saverStamps = nullptr;
static int saverStampStart[SAVER_SIZE_COUNT + 1];  // 大きさごとの表の開始位置

struct SaverStar {
  int16_t x, y;
  uint8_t band, size, tint;
  uint8_t level;                // 今の明るさ（0〜SAVER_LEVELS-1）
  uint8_t drawn;                // 描いてある明るさ
  float gain;                   // 輝きやすさ
  uint16_t period, offset;      // 瞬きの周期と、ずれ（ミリ秒）
};
static SaverStar saverStars[SAVER_MAX_STARS];
static int saverStarCount = 0;

static float saverPeak[SPECTRUM_ARC_BANDS];  // 帯域ごとのピーク値（0〜1）
static unsigned long saverPeakMs[SPECTRUM_ARC_BANDS];
static uint16_t saverColors[SAVER_TINT_COUNT][SAVER_LEVELS];  // 色と明るさごとの画素値（RGB565）

// 流れ星の動き
struct SaverMeteor {
  bool active;
  unsigned long startMs, nextMs;  // 流れ始めた時刻と、次に流す時刻
  float x, y;                     // 始まりの位置
  float ux, uy;                   // 向き（長さ1）
};
static SaverMeteor saverMeteor;
// 画面に描いてある流れ星の形（同じ形をなぞって消す）
struct SaverMeteorShape {
  float x, y;      // 先頭の位置
  float ux, uy;    // 向き
  float length;    // 尾の長さ
  float strength;  // 明るさ（0〜1）
};
static SaverMeteorShape saverMeteorShape;
static bool saverMeteorDrawn = false;

// 次の流れ星を流す時刻を決める
static void saverScheduleMeteor() {
  saverMeteor.active = false;
  saverMeteor.nextMs = millis() + SAVER_METEOR_WAIT_MIN_MS +
                       esp_random() % (SAVER_METEOR_WAIT_MAX_MS - SAVER_METEOR_WAIT_MIN_MS + 1);
}

// 時刻に合わせて、流れ星を始めるか終える。始まりは画面の上のほうで、進む向きの側に余裕がある位置にする
static void saverUpdateMeteor() {
  const unsigned long now = millis();
  if (saverMeteor.active) {
    if (now - saverMeteor.startMs >= SAVER_METEOR_MS) saverScheduleMeteor();
    return;
  }
  if ((long)(now - saverMeteor.nextMs) < 0) return;
  const bool leftward = esp_random() & 1;
  const float angle = (SAVER_METEOR_ANGLE_MIN + (int)(esp_random() % (SAVER_METEOR_ANGLE_MAX - SAVER_METEOR_ANGLE_MIN + 1))) *
                      (float)M_PI / 180.0f;
  const int x = esp_random() % (DISPLAY_WIDTH * 6 / 10);
  saverMeteor.x = leftward ? DISPLAY_WIDTH - 1 - x : x;
  saverMeteor.y = esp_random() % (DISPLAY_HEIGHT * 4 / 10);
  saverMeteor.ux = leftward ? -cosf(angle) : cosf(angle);
  saverMeteor.uy = sinf(angle);
  saverMeteor.startMs = now;
  saverMeteor.active = true;
}

// 大きさ size の星の画素を table に入れて（nullptr なら数えるだけ）、画素数を返す
static int saverStampPixels(const SaverStarSize& size, SaverPixel* table) {
  const int reach = max((int)ceilf(size.halo), size.spike);
  int count = 0;
  for (int dy = -reach; dy <= reach; dy++) {
    for (int dx = -reach; dx <= reach; dx++) {
      const float distance = sqrtf((float)(dx * dx + dy * dy));
      const float core = constrain(size.core + 0.5f - distance, 0.0f, 1.0f);
      float halo = max(0.0f, 1.0f - distance / size.halo);
      halo *= halo;
      float spike = 0.0f;
      const int along = max(abs(dx), abs(dy)), across = min(abs(dx), abs(dy));
      // 光芒は縦横の線で、先へ行くほど薄くする。長いものは両脇にも薄い線を付けて太くする
      if (along <= size.spike && (across == 0 || (across == 1 && size.spike >= 16))) {
        const float t = 1.0f - (float)along / (size.spike + 1);
        spike = t * sqrtf(t) * (across ? 0.3f : 1.0f);
      }
      const SaverPixel p = { (int8_t)dx, (int8_t)dy, (uint8_t)(core * 255), (uint8_t)(halo * SAVER_HALO_STRENGTH),
                             (uint8_t)(spike * SAVER_SPIKE_STRENGTH) };
      if (!p.core && !p.halo && !p.spike) continue;
      if (table) table[count] = p;
      count++;
    }
  }
  return count;
}

// 帯域のピーク値と時刻から、各星の明るさを決める
static void saverUpdateStars() {
  float glow[SPECTRUM_ARC_BANDS];
  for (int i = 0; i < SPECTRUM_ARC_BANDS; i++) {
    const float x = constrain((saverPeak[i] - SAVER_INPUT_LOW) / (SAVER_INPUT_HIGH - SAVER_INPUT_LOW), 0.0f, 1.0f);
    glow[i] = powf(x, SAVER_GAMMA);
  }
  const unsigned long now = millis();
  for (int i = 0; i < saverStarCount; i++) {
    SaverStar& s = saverStars[i];
    const float wave = 0.5f + 0.5f * sinf((float)((now + s.offset) % s.period) / s.period * 2.0f * (float)M_PI);
    const float idle = SAVER_IDLE_MIN + (SAVER_IDLE_MAX - SAVER_IDLE_MIN) * wave;
    const float light = idle + (1.0f - idle) * glow[s.band] * s.gain;
    s.level = (uint8_t)(constrain(light, 0.0f, 1.0f) * (SAVER_LEVELS - 1) + 0.5f);
  }
}

// 星の配置・色・瞬き方を選び直す（セーバーの表示を始めるときと、曲が変わったときに呼ぶ。呼んだ後は全画面を描き直すこと）。
// 偏りや重なりが目立たないように、大きい星から順に、いくつかの候補のうち周りから一番離れた位置に置く
static void saverPickStars() {
  const int margin = 6, tries = 12;
  saverStarCount = 0;
  for (int band = 0; band < SPECTRUM_ARC_BANDS; band++) {
    const int size = SAVER_BAND_SIZE[band];
    const int space = SAVER_SIZES[size].space;
    for (int n = 0; n < SAVER_BAND_STARS[band] && saverStarCount < SAVER_MAX_STARS; n++) {
      int bestX = margin, bestY = margin;
      float bestGap = -1e9f;
      for (int t = 0; t < tries; t++) {
        const int x = margin + esp_random() % (DISPLAY_WIDTH - margin * 2);
        const int y = margin + esp_random() % (DISPLAY_HEIGHT - margin * 2);
        // 画面の端は、向こう側にも星があるものとして扱う（端に集まらないように）
        float gap = 2.0f * min(min(x, DISPLAY_WIDTH - 1 - x), min(y, DISPLAY_HEIGHT - 1 - y)) - space;
        for (int i = 0; i < saverStarCount && gap > bestGap; i++) {
          const float dx = x - saverStars[i].x, dy = y - saverStars[i].y;
          gap = min(gap, sqrtf(dx * dx + dy * dy) - space - SAVER_SIZES[saverStars[i].size].space);
        }
        if (gap > bestGap) {
          bestGap = gap;
          bestX = x;
          bestY = y;
        }
      }
      SaverStar& s = saverStars[saverStarCount++];
      s.x = bestX;
      s.y = bestY;
      s.band = band;
      s.size = size;
      int pick = esp_random() % 100, tint = 0;
      while (tint < SAVER_TINT_COUNT - 1 && pick >= SAVER_TINT_PERCENT[tint]) pick -= SAVER_TINT_PERCENT[tint++];
      s.tint = tint;
      s.gain = SAVER_GAIN_MIN + (1.0f - SAVER_GAIN_MIN) * (esp_random() % 1001) / 1000.0f;
      s.period = SAVER_TWINKLE_MIN_MS + esp_random() % (SAVER_TWINKLE_MAX_MS - SAVER_TWINKLE_MIN_MS + 1);
      s.offset = esp_random() % s.period;
      s.drawn = 0;
    }
  }
  saverUpdateStars();
}

// 色の表と、星の形の表を作って、星を配置する
static bool saverInit() {
  for (int t = 0; t < SAVER_TINT_COUNT; t++) {
    for (int i = 0; i < SAVER_LEVELS; i++) {
      // 緑も5ビットの精度にそろえる（暗い星が緑がからないように）
      int c[3];
      for (int k = 0; k < 3; k++) c[k] = (SAVER_TINTS[t][k] * i * 31 / (SAVER_LEVELS - 1) + 127) / 255;
      saverColors[t][i] = (uint16_t)((c[0] << 11) | (((c[1] << 1) | (c[1] >> 4)) << 5) | c[2]);
    }
  }
  saverPickStars();
  saverStampStart[0] = 0;
  for (int i = 0; i < SAVER_SIZE_COUNT; i++) saverStampStart[i + 1] = saverStampStart[i] + saverStampPixels(SAVER_SIZES[i], nullptr);
  saverStamps = (SaverPixel*)heap_caps_malloc(saverStampStart[SAVER_SIZE_COUNT] * sizeof(SaverPixel), MALLOC_CAP_SPIRAM);
  if (!saverStamps) return false;
  for (int i = 0; i < SAVER_SIZE_COUNT; i++) saverStampPixels(SAVER_SIZES[i], saverStamps + saverStampStart[i]);
  return true;
}

// 新しい波形に合わせて帯域のピーク値と星の明るさを更新し、流れ星を進める。描き直しが必要なら true
static bool updateSaver() {
  static float levels[SPECTRUM_ARC_BANDS];
  static unsigned long lastFreshMs = 0, lastMs = 0;
  if (spectrumComputeArcs(levels)) lastFreshMs = millis();
  else if (millis() - lastFreshMs > 150) memset(levels, 0, sizeof(levels));  // 停止・一時停止

  const unsigned long now = millis();
  const float decay = expf(-(float)min(now - lastMs, 200UL) / SAVER_DECAY_MS);
  lastMs = now;
  for (int i = 0; i < SPECTRUM_ARC_BANDS; i++) {
    // 上がるときはすぐに追従し、少し保持してから、なめらかに下げる
    if (levels[i] >= saverPeak[i]) {
      saverPeak[i] = levels[i];
      saverPeakMs[i] = now;
    } else if (now - saverPeakMs[i] > SAVER_PEAK_HOLD_MS) {
      saverPeak[i] = max(levels[i], saverPeak[i] * decay);
    }
  }
  saverUpdateStars();
  saverUpdateMeteor();
  if (saverMeteor.active || saverMeteorDrawn) return true;  // 流れている間と、消すときは毎回描く
  for (int i = 0; i < saverStarCount; i++) {
    if (saverStars[i].level != saverStars[i].drawn) return true;
  }
  return false;
}

// 明るさ level の星が届く範囲（中心からの画素数）。暗い星は、にじみと光芒が無いので狭い
static int saverReach(const SaverStarSize& size, int level) {
  const float light = (float)level / (SAVER_LEVELS - 1);
  int reach = (int)ceilf(size.core);
  if (light > SAVER_HALO_FROM) reach = max(reach, (int)ceilf(size.halo));
  if (light > SAVER_SPIKE_FROM) reach = max(reach, size.spike);
  return reach;
}

// 画面の (x, y) に color を重ねる。下の画素とは、色ごとに明るいほうを残す。画面の外は書かない
static void saverBlendPixel(int x, int y, uint16_t color) {
  if ((unsigned)x >= (unsigned)DISPLAY_WIDTH || (unsigned)y >= (unsigned)DISPLAY_HEIGHT) return;
  uint16_t& pixel = canvasPixels()[y * DISPLAY_WIDTH + x];
  const uint16_t under = __builtin_bswap16(pixel);  // スプライトの画素はバイト順が逆
  const uint16_t merged = max(under & 0xF800, color & 0xF800) | max(under & 0x07E0, color & 0x07E0) |
                          max(under & 0x001F, color & 0x001F);
  pixel = __builtin_bswap16(merged);
}

// 星を描く
static void saverDrawStar(const SaverStar& s, int cx, int cy) {
  const float light = (float)s.level / (SAVER_LEVELS - 1);
  // 本体・にじみ・光芒の強さ（0〜256）
  const int core = (int)(light * 256);
  const int halo = (int)(constrain((light - SAVER_HALO_FROM) / (1.0f - SAVER_HALO_FROM), 0.0f, 1.0f) * 256);
  const int spike = (int)(constrain((light - SAVER_SPIKE_FROM) / (1.0f - SAVER_SPIKE_FROM), 0.0f, 1.0f) * 256);
  const SaverPixel* end = saverStamps + saverStampStart[s.size + 1];
  for (const SaverPixel* p = saverStamps + saverStampStart[s.size]; p < end; p++) {
    const int value = min((p->core * core + p->halo * halo + p->spike * spike) >> 8, 255);
    const uint16_t color = saverColors[s.tint][value >> 2];
    if (color) saverBlendPixel(cx + p->dx, cy + p->dy, color);
  }
}

// 流れ星の1画素を描く
static void saverMeteorPixel(int x, int y, float value, int tint) {
  saverBlendPixel(x, y, saverColors[tint][(int)(constrain(value, 0.0f, 1.0f) * (SAVER_LEVELS - 1))]);
}

// 流れ星を描く。先頭は白い丸で、後ろへ青みのある尾が薄れていく
static void saverDrawMeteor(const SaverMeteorShape& m) {
  const int steps = (int)m.length;
  for (int i = 0; i <= steps; i++) {  // 尾は1画素ずつたどり、周りの4画素に位置に応じて配分する（縁をなめらかにする）
    const float fade = 1.0f - i / (m.length + 1.0f);
    const float px = m.x - m.ux * i, py = m.y - m.uy * i;
    const int x = (int)floorf(px), y = (int)floorf(py);
    const float fx = px - x, fy = py - y;
    const float value = m.strength * fade * sqrtf(fade) * 1.5f;
    saverMeteorPixel(x, y, value * (1 - fx) * (1 - fy), 1);
    saverMeteorPixel(x + 1, y, value * fx * (1 - fy), 1);
    saverMeteorPixel(x, y + 1, value * (1 - fx) * fy, 1);
    saverMeteorPixel(x + 1, y + 1, value * fx * fy, 1);
  }
  const int hx = (int)floorf(m.x), hy = (int)floorf(m.y);
  for (int y = hy - 2; y <= hy + 3; y++) {
    for (int x = hx - 2; x <= hx + 3; x++) {
      const float distance = sqrtf((x - m.x) * (x - m.x) + (y - m.y) * (y - m.y));
      const float cover = SAVER_METEOR_HEAD_RADIUS + 0.5f - distance;
      if (cover > 0.0f) saverMeteorPixel(x, y, m.strength * cover, 0);
    }
  }
}

// 流れ星を囲む範囲。斜めの線でも全画面の数%に収まるので、分けない
static ScreenRect saverMeteorRect(const SaverMeteorShape& m) {
  const float tailX = m.x - m.ux * m.length, tailY = m.y - m.uy * m.length;
  const int margin = 3;  // 先頭の丸の分
  return { (int)floorf(min(m.x, tailX)) - margin, (int)floorf(min(m.y, tailY)) - margin,
           (int)floorf(max(m.x, tailX)) + margin + 1, (int)floorf(max(m.y, tailY)) + margin + 1 };
}

// 今の時刻の流れ星の形。出始めはすぐに明るくなり、終わりに向けて消えていく
static SaverMeteorShape saverMeteorNow(int shiftX, int shiftY) {
  const unsigned long elapsed = min(millis() - saverMeteor.startMs, SAVER_METEOR_MS);
  const float progress = (float)elapsed / SAVER_METEOR_MS;
  const float travel = SAVER_METEOR_SPEED * elapsed / 1000.0f;
  SaverMeteorShape m;
  m.x = saverMeteor.x + saverMeteor.ux * travel + shiftX;
  m.y = saverMeteor.y + saverMeteor.uy * travel + shiftY;
  m.ux = saverMeteor.ux;
  m.uy = saverMeteor.uy;
  m.length = min(travel, SAVER_METEOR_TAIL);
  m.strength = constrain(min(progress / 0.1f, (1.0f - progress) / 0.35f), 0.0f, 1.0f);
  return m;
}

// 文字の表示：中央の「PAUSED」と、下端に重ねる音量・明るさ・SFTP の転送など。どちらも星の上に黒い帯を塗ってから描く。
// 表示するかどうかが変わると全画面を描き直すので、消すための処理は要らない
static void drawSaverText(const ScreenData& d) {
  if (d.saverPaused) {  // このフォントの大文字は、中心が上端から15px
    const String text = "PAUSED";
    const int w = popupFont.width(text);
    const int x = (DISPLAY_WIDTH - w) / 2 + d.shiftX, y = DISPLAY_HEIGHT / 2 - 15 + d.shiftY;
    canvas->fillRect(x - 12, y - 6, w + 24, 42, RGB565_BLACK);
    popupFont.draw(canvas, text, x, y, SAVER_PAUSED_COLOR);
  }
  if (d.overlay) {
    const int stripTop = 6 + d.shiftY + STATUS_Y - 4;
    canvas->fillRect(0, stripTop, DISPLAY_WIDTH, DISPLAY_HEIGHT - stripTop, RGB565_BLACK);
    drawOverlay(d);
  }
}

// 変わる範囲 r を、一番無駄の少ない範囲とまとめるか、別の範囲として rects に加える
static void saverAddRect(ScreenRect* rects, int& count, ScreenRect r) {
  r = { max(r.x0, 0), max(r.y0, 0), min(r.x1, DISPLAY_WIDTH), min(r.y1, DISPLAY_HEIGHT) };
  if (r.x0 >= r.x1 || r.y0 >= r.y1) return;  // 画面の外
  int best = -1, bestWaste = 0;
  ScreenRect merged = r;
  for (int i = 0; i < count; i++) {
    const ScreenRect& o = rects[i];
    const ScreenRect both = { min(o.x0, r.x0), min(o.y0, r.y0), max(o.x1, r.x1), max(o.y1, r.y1) };
    const int waste = both.area() - o.area() - r.area();
    if (best >= 0 && waste >= bestWaste) continue;
    best = i;
    bestWaste = waste;
    merged = both;
  }
  if (best >= 0 && (bestWaste <= FLUSH_MERGE_PIXELS || count == SAVER_MAX_RECTS)) rects[best] = merged;
  else rects[count++] = r;
}

// flush なら、変わった範囲（明るさが変わった星と、流れ星の前回と今回）だけを描き直して転送する。
// flush でなければ、全部を描く（canvas を黒で塗りつぶした後に呼ぶこと）
static void drawSaver(const ScreenData& d, bool flush) {
  if (!saverStamps) {
    drawSaverText(d);
    return;
  }
  ScreenRect rects[SAVER_MAX_RECTS];
  int count = 0;
  if (saverMeteorDrawn) saverAddRect(rects, count, saverMeteorRect(saverMeteorShape));
  saverMeteorDrawn = saverMeteor.active;
  if (saverMeteor.active) {
    saverMeteorShape = saverMeteorNow(d.shiftX, d.shiftY);
    saverAddRect(rects, count, saverMeteorRect(saverMeteorShape));
  }
  for (int i = 0; i < saverStarCount; i++) {
    SaverStar& s = saverStars[i];
    if (s.level == s.drawn) continue;
    const int x = s.x + d.shiftX, y = s.y + d.shiftY, reach = saverReach(SAVER_SIZES[s.size], max(s.level, s.drawn));
    saverAddRect(rects, count, { x - reach, y - reach, x + reach + 1, y + reach + 1 });
    s.drawn = s.level;
  }
  for (int i = 0; i < count; i++) {
    const ScreenRect& r = rects[i];
    canvas->fillRect(r.x0, r.y0, r.x1 - r.x0, r.y1 - r.y0, RGB565_BLACK);
  }
  for (int i = 0; i < saverStarCount; i++) {
    const SaverStar& s = saverStars[i];
    const int x = s.x + d.shiftX, y = s.y + d.shiftY, reach = saverReach(SAVER_SIZES[s.size], s.level);
    bool hit = !flush;
    for (int k = 0; k < count && !hit; k++) {
      const ScreenRect& r = rects[k];
      hit = x + reach >= r.x0 && x - reach < r.x1 && y + reach >= r.y0 && y - reach < r.y1;
    }
    if (hit) saverDrawStar(s, x, y);
  }
  if (saverMeteor.active) saverDrawMeteor(saverMeteorShape);
  drawSaverText(d);  // 星と流れ星が文字の範囲に描かれていても、ここで元に戻る
  if (!flush) return;
  for (int i = 0; i < count; i++) flushRect(rects[i].x0, rects[i].y0, rects[i].x1, rects[i].y1);
}

// ---------- VUメーター ----------
// 古いVUメーター風の文字盤。クリーム色の面に浅い円弧の目盛り（二重線。右端の範囲は赤い帯）、黒い針、下に台形の台座。
// 針の支点は画面の外の下にあり、針は台座から出ているように見せる。
const float METER_SWEEP_DEG = 37.4f;   // 針が振れる角度（中央から左右に半分ずつ）
const int METER_PANEL_W = 260;         // 文字盤1枚の大きさ
const int METER_PANEL_H = 158;
const float METER_R = 325.0f;          // 目盛りの円弧の半径
const float METER_ZERO_DBFS = -14.0f;  // 0 VU に当てるデジタル信号の大きさ（dBFS）
const float METER_RED_POS = 0.591f;    // 0 VU の位置（これより右は赤）
const int METER_ARC_GAP = 8;           // 目盛りの二重線の間隔（px）
const int METER_TICK_COUNT = 9;
static const float METER_TICK_DB[METER_TICK_COUNT] = { -20, -10, -7, -5, -3, 0, 3, 5, 8 };
static const float METER_TICK_POS[METER_TICK_COUNT] = { 0.0f, 0.1375f, 0.225f, 0.3125f, 0.454f, 0.591f, 0.725f, 0.844f, 1.0f };
static const char* const METER_TICK_LABEL[METER_TICK_COUNT] = { "-20", "-10", nullptr, "-5", "-3", "0", "+3", "+5", "+8" };
static const float METER_MINOR_POS[] = { 0.079f, 0.1875f, 0.384f, 0.52f, 0.656f, 0.775f, 0.9025f };
static const uint16_t METER_INK = RGB565(24, 20, 16);          // 目盛り・文字・針
static const uint16_t METER_RED = RGB565(200, 40, 24);         // 赤い範囲
static const uint16_t METER_FRAME = RGB565(96, 70, 28);        // 文字盤の枠
static const uint16_t METER_DOME_RING = RGB565(150, 120, 60);  // 台座の縁
static const uint16_t METER_DOME = RGB565(36, 34, 32);         // 台座
static const uint16_t METER_LOGO_COLOR = RGB565_WHITE;           // 文字色は白
static const uint16_t METER_LOGO_EDGE = RGB565(139, 0, 0);       // 文字のフチ（濃い赤）
const int METER_BASE_H = 26;           // 台座（台形）の高さ
const int METER_BASE_BOTTOM_W = 224;   // 台座の下辺の幅
const int METER_BASE_TOP_W = 184;      // 台座の上辺の幅（針の振れの両端が出てくる位置より広くする）

static float needlePos[SPECTRUM_CHANNELS];     // 針の位置（音量、0〜1）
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

// 音量 level（0〜1、-40〜0 dBFS）に対応する針の位置（0〜1）。目盛りの間隔に合わせて補間する
static float meterPosFromLevel(float level) {
  float vu = level * 40.0f - 40.0f - METER_ZERO_DBFS;
  if (vu <= METER_TICK_DB[0]) return 0.0f;
  for (int i = 1; i < METER_TICK_COUNT; i++) {
    if (vu <= METER_TICK_DB[i]) {
      float t = (vu - METER_TICK_DB[i - 1]) / (METER_TICK_DB[i] - METER_TICK_DB[i - 1]);
      return METER_TICK_POS[i - 1] + t * (METER_TICK_POS[i] - METER_TICK_POS[i - 1]);
    }
  }
  return 1.0f;
}

// 針の角度 pos（0〜1）の、支点 (cx, py) から距離 r の点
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

// 文字盤の面の色（上下で少し暗く、上寄りの中央が明るい）
static uint16_t meterFaceColor(int row) {
  const float t = (float)row / (METER_PANEL_H - 1);
  float f = 1.0f - fabsf(t - 0.42f) / 0.6f;
  if (f < 0) f = 0;
  const MeterFaceStyle& st = METER_FACE_STYLES[meterFaceStyle];
  const int r = st.edge[0] + (int)((st.light[0] - st.edge[0]) * f);
  const int g = st.edge[1] + (int)((st.light[1] - st.edge[1]) * f);
  const int b = st.edge[2] + (int)((st.light[2] - st.edge[2]) * f);
  return RGB565(r, g, b);
}

// メーターの配置
static int meterCenterX(const ScreenData& d, int ch) { return DISPLAY_WIDTH / 4 + ch * DISPLAY_WIDTH / 2 + d.shiftX; }
static int meterPanelTop(const ScreenData& d) { return 6 + d.shiftY + SPECTRUM_Y + 2; }
static int meterPivotY(const ScreenData& d) { return meterPanelTop(d) + METER_PANEL_H * 33 / 100 + (int)METER_R; }  // 針の支点（画面の外）
static int meterBaseTop(const ScreenData& d) { return meterPanelTop(d) + METER_PANEL_H - 2 - METER_BASE_H; }        // 台座の上端

// 赤い面では、赤い目盛りが埋もれないように白を使い、針も白にする
static bool meterRedFace() { return strcmp(METER_FACE_STYLES[meterFaceStyle].name, "Red") == 0; }

// 左右2つのメーターの、針以外の部分。左半分が左チャンネル、右半分が右チャンネル
static void drawMeterFaces(const ScreenData& d) {
  const char* names[SPECTRUM_CHANNELS] = { "L", "R" };
  const int panelTop = meterPanelTop(d);
  const int panelBottom = panelTop + METER_PANEL_H;
  const int pivotY = meterPivotY(d);
  const float R = METER_R;
  const uint16_t zoneColor = meterRedFace() ? RGB565_WHITE : METER_RED;

  canvas->fillRect(0, SPECTRUM_ROW_FIRST, DISPLAY_WIDTH, SPECTRUM_ROWS, RGB565_BLACK);
  for (int ch = 0; ch < SPECTRUM_CHANNELS; ch++) {
    const int cx = meterCenterX(d, ch);
    const int left = cx - METER_PANEL_W / 2;

    // 枠と面
    canvas->fillRect(left, panelTop, METER_PANEL_W, METER_PANEL_H, METER_FRAME);
    for (int row = 2; row < METER_PANEL_H - 2; row++) {
      canvas->drawFastHLine(left + 2, panelTop + row, METER_PANEL_W - 4, meterFaceColor(row));
    }

    // 目盛りの円弧は二重線。0 VU から右は、2本の間を塗りつぶした帯にする
    int px = 0, py0 = 0, qx = 0, qy = 0;
    const int arcSteps = 60;
    for (int i = 0; i <= arcSteps; i++) {
      // 0 VU の位置で、線から帯へきれいに切り替わるように分割する
      const int redStart = (int)(METER_RED_POS * arcSteps);
      const float pos = i == redStart ? METER_RED_POS : (float)i / arcSteps;
      int x, y, ix, iy;
      meterPoint(cx, pivotY, pos, R, x, y);
      meterPoint(cx, pivotY, pos, R - METER_ARC_GAP, ix, iy);
      if (i) {
        if (i <= redStart) {
          drawThickLine(px, py0, x, y, 2.0f, METER_INK);
          canvas->drawLine(qx, qy, ix, iy, METER_INK);
        } else {
          int mx0, my0, mx1, my1;
          const float prev = i - 1 == redStart ? METER_RED_POS : (float)(i - 1) / arcSteps;
          meterPoint(cx, pivotY, prev, R - METER_ARC_GAP / 2.0f, mx0, my0);
          meterPoint(cx, pivotY, pos, R - METER_ARC_GAP / 2.0f, mx1, my1);
          drawThickLine(mx0, my0, mx1, my1, METER_ARC_GAP + 2.0f, zoneColor);
        }
      }
      px = x;
      py0 = y;
      qx = ix;
      qy = iy;
    }

    // 補助目盛り（短い）
    for (float pos : METER_MINOR_POS) {
      int x1, y1, x2, y2;
      meterPoint(cx, pivotY, pos, R, x1, y1);
      meterPoint(cx, pivotY, pos, R + 6, x2, y2);
      drawThickLine(x1, y1, x2, y2, 1.5f, pos > METER_RED_POS ? zoneColor : METER_INK);
    }

    // 主な目盛りと数字（外側へ伸ばす。両端の目盛りは、二重線の端を閉じる位置から伸ばす）
    for (int i = 0; i < METER_TICK_COUNT; i++) {
      const float pos = METER_TICK_POS[i];
      const bool red = pos > METER_RED_POS + 0.01f;
      const uint16_t color = red ? zoneColor : METER_INK;
      const bool end = i == 0 || i == METER_TICK_COUNT - 1;
      int x1, y1, x2, y2;
      meterPoint(cx, pivotY, pos, end ? R - METER_ARC_GAP : R, x1, y1);
      meterPoint(cx, pivotY, pos, R + 11, x2, y2);
      drawThickLine(x1, y1, x2, y2, 2.5f, color);
      if (METER_TICK_LABEL[i]) {
        int x, y;
        meterPoint(cx, pivotY, pos, R + 13, x, y);
        statusFont.draw(canvas, METER_TICK_LABEL[i], x - statusFont.width(METER_TICK_LABEL[i]) / 2,
                        y - statusFont.height() + 1, color);
      }
    }

    // 「VU」とチャンネル名
    titleFontBuiltin.draw(canvas, "VU", cx - titleFontBuiltin.width("VU") / 2, panelTop + 78, METER_INK);
    statusFont.draw(canvas, names[ch], left + 10, panelBottom - 24, METER_FRAME);

    // 台座（台形。針の根元を隠す。下辺が広く、上辺が狭い）。上の縁に細い線を引く
    const int baseBottom = panelBottom - 2, baseTop = meterBaseTop(d);
    const int bottomHalf = METER_BASE_BOTTOM_W / 2, topHalf = METER_BASE_TOP_W / 2;
    canvas->fillTriangle(cx - bottomHalf, baseBottom, cx + bottomHalf, baseBottom, cx - topHalf, baseTop, METER_DOME);
    canvas->fillTriangle(cx + bottomHalf, baseBottom, cx + topHalf, baseTop, cx - topHalf, baseTop, METER_DOME);
    canvas->drawLine(cx - topHalf, baseTop, cx + topHalf, baseTop, METER_DOME_RING);
    // 台座の中央に、左はサンプリングレート、右はビットレート（白い文字にフチを付ける。再生前は --）
    String info;
    if (ch == 0) info = (d.rate ? String(d.rate / 1000.0f, d.rate % 100 ? 2 : 1) : String("--")) + "kHz";
    else info = (d.kbps ? String(d.kbps) : String("--")) + "kbps";
    statusFont.drawOutlined(canvas, info, cx - statusFont.width(info) / 2,
                            baseTop + (METER_BASE_H - statusFont.height()) / 2 + 1, METER_LOGO_COLOR, METER_LOGO_EDGE);
  }
}

// 針の両端の位置（根元、先端）
struct MeterNeedle {
  int x1, y1, x2, y2;
  bool operator==(const MeterNeedle& o) const { return x1 == o.x1 && y1 == o.y1 && x2 == o.x2 && y2 == o.y2; }
};
static MeterNeedle meterNeedleDrawn[SPECTRUM_CHANNELS];  // 画面に描いてある針

static MeterNeedle meterNeedleNow(const ScreenData& d, int ch) {
  const int cx = meterCenterX(d, ch), pivotY = meterPivotY(d);
  const float pos = meterPosFromLevel(needleShown[ch] / 250.0f);
  MeterNeedle n;
  meterPoint(cx, pivotY, pos, (float)(pivotY - (meterPanelTop(d) + METER_PANEL_H - 14)), n.x1, n.y1);
  meterPoint(cx, pivotY, pos, METER_R + 14, n.x2, n.y2);
  return n;
}

// 針を描く（細く長く）。根元は台座に隠れるので、台座の行には描かない。
// 太い針（赤い面）を大きく振ると、根元の角が台座の下に1画素だけ出るので、台座より下の行にも描く
static void drawMeterNeedle(const ScreenData& d, int ch, const MeterNeedle& n) {
  const bool redFace = meterRedFace();
  const int baseTop = meterBaseTop(d), below = baseTop + METER_BASE_H + 1;
  for (int part = 0; part < 2; part++) {
    if (part == 0) canvas->setViewport(0, 0, DISPLAY_WIDTH, baseTop, false);
    else canvas->setViewport(0, below, DISPLAY_WIDTH, DISPLAY_HEIGHT - below, false);
    drawThickLine(n.x1, n.y1, n.x2, n.y2, redFace ? 4.0f : 2.0f, redFace ? RGB565_WHITE : METER_INK);
  }
  canvas->resetViewport();
  meterNeedleDrawn[ch] = n;
}

// 針以外の部分を描いた絵（SPECTRUM_ROW_FIRST から SPECTRUM_ROWS 行。PSRAM）。確保できなければ nullptr のまま、毎回全部を描く
static uint16_t* meterCache = nullptr;

// 左右2つのメーターを全部描く。針以外の部分は、絵に影響する値が同じなら、取っておいた絵を写す
static void drawMeters(const ScreenData& d) {
  const size_t bytes = DISPLAY_WIDTH * SPECTRUM_ROWS * sizeof(uint16_t);
  uint16_t* const area = canvasPixels() + SPECTRUM_ROW_FIRST * DISPLAY_WIDTH;
  static bool allocated = false, ready = false;
  static int shiftX, shiftY, style;
  static uint32_t rate, kbps;
  if (!allocated) {
    allocated = true;
    meterCache = (uint16_t*)heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM);
    if (!meterCache) Serial.println("VU meter cache allocation failed");
  }
  if (ready && shiftX == d.shiftX && shiftY == d.shiftY && style == meterFaceStyle && rate == d.rate && kbps == d.kbps) {
    memcpy(area, meterCache, bytes);
  } else {
    drawMeterFaces(d);
    if (meterCache) {
      memcpy(meterCache, area, bytes);
      shiftX = d.shiftX;
      shiftY = d.shiftY;
      style = meterFaceStyle;
      rate = d.rate;
      kbps = d.kbps;
      ready = true;
    }
  }
  for (int ch = 0; ch < SPECTRUM_CHANNELS; ch++) drawMeterNeedle(d, ch, meterNeedleNow(d, ch));
}

// スペクトラムとメーターの行を全部転送する（全画面より短い時間で済む）
static void flushSpectrum() {
  displayPanel->draw16bitBeRGBBitmap(0, SPECTRUM_ROW_FIRST, canvasPixels() + SPECTRUM_ROW_FIRST * DISPLAY_WIDTH,
                                     DISPLAY_WIDTH, SPECTRUM_ROWS);
}

// 動いた針だけを描き直して転送する。d は、最後に drawMeters() で描いたときと同じ内容であること
static void moveMeterNeedles(const ScreenData& d) {
  if (!meterCache) {
    drawMeters(d);
    flushSpectrum();
    return;
  }
  const int margin = 4;  // 針の太さの分
  for (int ch = 0; ch < SPECTRUM_CHANNELS; ch++) {
    const MeterNeedle now = meterNeedleNow(d, ch), before = meterNeedleDrawn[ch];
    if (now == before) continue;
    const int x0 = min(min(now.x1, now.x2), min(before.x1, before.x2)) - margin;
    const int x1 = max(max(now.x1, now.x2), max(before.x1, before.x2)) + margin;
    const int top = min(now.y2, before.y2) - margin, bottom = max(now.y1, before.y1) + margin;
    for (int y = top; y < bottom; y++) {
      memcpy(canvasPixels() + y * DISPLAY_WIDTH + x0, meterCache + (y - SPECTRUM_ROW_FIRST) * DISPLAY_WIDTH + x0,
             (x1 - x0) * sizeof(uint16_t));
    }
    drawMeterNeedle(d, ch, now);
    flushRect(x0, top, x1, bottom);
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

// 1桁（左上 x, y、幅 w、高さ h、太さ t、セグメント間の隙間 g）。digit が負なら横棒（-）
static void drawSegmentDigit(int x, int y, int w, int h, int t, int digit, int g = 2) {
  // ビット0〜6 = a(上) b(右上) c(右下) d(下) e(左下) f(左上) g(中)
  static const uint8_t patterns[10] = { 63, 6, 91, 79, 102, 109, 125, 7, 127, 111 };
  const uint8_t bits = digit >= 0 && digit <= 9 ? patterns[digit] : 64;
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

// 1行目の右端に置く小さい HH:MM（診断画面と同じ等幅フォント。時刻が合うまでは --:--）。
// バッテリー診断画面では、経過時間の hh:mm:ss を同じ場所に置く
static const int SMALL_CLOCK_CHAR_WIDTH = 15;
static int smallClockWidth(const String& clock) { return (clock.length() == 8 ? 8 : 5) * SMALL_CLOCK_CHAR_WIDTH; }

static void drawSmallClock(const String& clock, int x, int y) {
  diagFont.draw(canvas, clock.length() == 5 || clock.length() == 8 ? clock : String("--:--"), x, y, SEGMENT_ON);
}

// ---------- バッテリー診断画面（1行目と最終行は通常の表示と同じ） ----------
static void drawBatteryDiag(const ScreenData& d) {
  const int left = 8 + d.shiftX, right = DISPLAY_WIDTH - 12 + d.shiftX, top = 6 + d.shiftY;
  const uint16_t batColor = RGB565_GREEN, vsysColor = RGB565_ORANGE;
  diagFont.draw(canvas, "BAT " + String(d.batteryNowCv / 100.0f, 2) + "V", left, top + 36, batColor);
  diagFont.draw(canvas, "VSYS " + String(d.vsysCv / 100.0f, 2) + "V", left + 190, top + 36, vsysColor);
  diagFont.draw(canvas, "18min", right - diagFont.width("18min"), top + 36, RGB565_DARKGREY);

  // グラフ：縦は 2.80〜5.20V（範囲外は端に寄せる）、横は直近18分間で右端が現在。4.20V（100%）と 3.30V（0%）に横線を引く
  const int graphX = left + 90, graphW = right - graphX;
  const int graphY = top + 74, graphH = top + STATUS_Y - 10 - graphY;
  const int lowMv = 2800, highMv = 5200;
  auto yOf = [&](int mv) { return graphY + graphH - (constrain(mv, lowMv, highMv) - lowMv) * graphH / (highMv - lowMv); };
  const int marks[] = { lowMv, BATTERY_EMPTY_MV, BATTERY_FULL_MV, highMv };
  for (int mv : marks) {
    const uint16_t color = mv == BATTERY_FULL_MV    ? RGB565_SKYBLUE
                           : mv == BATTERY_EMPTY_MV ? RGB565_RED
                                                    : RGB565_DARKGREY;
    canvas->drawFastHLine(graphX, yOf(mv), graphW, color);
    if (mv == lowMv) continue;  // 下端は線だけ（数値は出さない）
    statusFont.draw(canvas, String(mv / 1000.0f, 2), left + 36, yOf(mv) - statusFont.height() / 2,
                    color == RGB565_DARKGREY ? RGB565_LIGHTGREY : color);
  }

  // 電池マーク：胴の高さを 0%〜100% の線に合わせ、残量を下から4段階で塗る（色と段数は最終行と同じ）
  {
    const int mv = d.batteryCv * 10;
    const int percent = batteryPercent(mv), lit = batteryBlocks(mv);
    const uint16_t color = percent <= BATTERY_LOW_PERCENT    ? RGB565_RED
                           : percent <= BATTERY_WARN_PERCENT ? RGB565_ORANGE
                                                             : RGB565_LIGHTGREY;
    const int x = left, w = 24, y = yOf(BATTERY_FULL_MV), h = yOf(BATTERY_EMPTY_MV) - y + 1;
    canvas->fillRect(x + 7, y - 5, w - 14, 5, color);  // 上の端子
    canvas->drawRect(x, y, w, h, color);
    const int cellH = (h - 4) / 4;
    for (int i = 0; i < lit; i++) canvas->fillRect(x + 3, y + h - 2 - (i + 1) * cellH, w - 6, cellH - 2, color);
  }
  const int count = batteryHistoryCount;
  const int first = (batteryHistoryNext - count + BATTERY_HISTORY) % BATTERY_HISTORY;
  auto plot = [&](const uint16_t* data, uint16_t color) {
    int px = 0, py = 0;
    for (int i = 0; i < count; i++) {
      const int x = graphX + (graphW - 1) * (BATTERY_HISTORY - count + i) / (BATTERY_HISTORY - 1);
      const int y = yOf(data[(first + i) % BATTERY_HISTORY]);
      if (i == 0) canvas->fillRect(x - 1, y - 1, 3, 3, color);  // 記録が1つだけでも見えるように
      else {
        canvas->drawLine(px, py, x, y, color);
        canvas->drawLine(px, py + 1, x, y + 1, color);
      }
      px = x;
      py = y;
    }
  };
  plot(vsysHistory, vsysColor);
  plot(batteryHistory, batColor);
}

// ---------- 診断画面 ----------
// 左右の音量の横メーターを書き換えるときに転送する行（表示位置をずらす範囲を含む。偶数にする）
const int DIAG_METER_ROW_FIRST = 166;
const int DIAG_METER_ROWS = 72;

static float diagLevel[SPECTRUM_CHANNELS];  // 横メーターの値（0〜1）
static float diagPeak[SPECTRUM_CHANNELS];   // 最高点の値（0〜1）
static unsigned long diagPeakMs[SPECTRUM_CHANNELS];
static int diagShownBlocks[SPECTRUM_CHANNELS];
static int diagShownPeak[SPECTRUM_CHANNELS];  // 最高点（白）のブロック数
const int DIAG_BLOCKS = 40;

// 新しい音量に合わせて横メーターを動かす。変化があれば true
static bool updateDiagMeters() {
  static float levels[SPECTRUM_CHANNELS];
  static unsigned long lastFreshMs = 0;
  if (spectrumLevels(levels)) lastFreshMs = millis();
  else if (millis() - lastFreshMs > 150) memset(levels, 0, sizeof(levels));  // 停止・一時停止

  bool changed = false;
  const unsigned long now = millis();
  for (int ch = 0; ch < SPECTRUM_CHANNELS; ch++) {
    diagLevel[ch] = max(levels[ch], diagLevel[ch] - 0.04f);  // 上がるときはすぐ、下がるときは少しずつ
    // 最高点：スペクトラム画面と同じく PEAK_HOLD_MS の間残し、その後は素早く落とす
    if (diagLevel[ch] >= diagPeak[ch]) {
      diagPeak[ch] = diagLevel[ch];
      diagPeakMs[ch] = now;
    } else if (now - diagPeakMs[ch] > PEAK_HOLD_MS) {
      diagPeak[ch] = max(diagLevel[ch], diagPeak[ch] - 0.075f);
    }
    const int blocks = (int)(diagLevel[ch] * DIAG_BLOCKS + 0.5f);
    const int peak = (int)(diagPeak[ch] * DIAG_BLOCKS + 0.5f);
    if (blocks != diagShownBlocks[ch] || peak != diagShownPeak[ch]) {
      diagShownBlocks[ch] = blocks;
      diagShownPeak[ch] = peak;
      changed = true;
    }
  }
  return changed;
}

// L と R の2段の横メーター。右端の2割は赤。最高点は白いブロックで描く
static void drawDiagMeters(const ScreenData& d) {
  const int left = 8 + d.shiftX, top = 6 + d.shiftY;
  const int barX = left + 28, pitch = 12, width = 9, height = 22;
  // 上の行の文字を消さないよう、メーターの行だけを塗りつぶす
  canvas->fillRect(0, top + 164, DISPLAY_WIDTH, DIAG_METER_ROW_FIRST + DIAG_METER_ROWS - (top + 164), RGB565_BLACK);
  for (int ch = 0; ch < SPECTRUM_CHANNELS; ch++) {
    const int y = top + 168 + ch * 30;
    diagFont.draw(canvas, ch == 0 ? "L" : "R", left, y, RGB565_WHITE);
    for (int i = 0; i < DIAG_BLOCKS; i++) {
      const uint16_t on = i >= DIAG_BLOCKS * 4 / 5 ? RGB565_RED : RGB565_SKYBLUE;
      const uint16_t color = i == diagShownPeak[ch] - 1 ? RGB565_WHITE : i < diagShownBlocks[ch] ? on : SEGMENT_OFF;
      canvas->fillRect(barX + i * pitch, y, width, height, color);
    }
  }
}

static void drawDiag(const ScreenData& d) {
  const DiagData& v = d.diag;
  const int left = 8 + d.shiftX, right = DISPLAY_WIDTH - 12 + d.shiftX, top = 6 + d.shiftY;
  const int half = left + 272;
  const uint16_t label = RGB565_SKYBLUE;
  // 見出しと値を1組描く（小さい文字）
  auto item = [&](int x, int y, const char* name, const String& value, uint16_t color) {
    diagSmallFont.draw(canvas, name, x, y, label);
    diagSmallFont.draw(canvas, value, x + 62, y, color);
  };

  diagFont.draw(canvas, "DIAG", left, top, RGB565_WHITE);
  diagFont.draw(canvas, v.datetime, right - diagFont.width(v.datetime), top, RGB565_WHITE);
  canvas->drawFastHLine(left, top + 30, right - left, RGB565_DARKGREY);

  // CPUの負荷（数値と棒）。不明（-1）なら「--%」と枠だけ
  auto loadItem = [&](int x, int y, const char* name, int load) {
    diagFont.draw(canvas, name, x, y, label);
    diagFont.draw(canvas, (load < 0 ? String("--") : String(load)) + "%", x + 84, y, RGB565_WHITE);
    const int barX = x + 154, barW = 90;
    canvas->drawRect(barX, y + 5, barW, 16, RGB565_DARKGREY);
    canvas->fillRect(barX + 2, y + 7, (barW - 4) * max(load, 0) / 100, 12, load >= 80 ? RGB565_ORANGE : RGB565_GREEN);
  };
  loadItem(left, top + 38, "CPU0", v.cpu[0]);
  loadItem(half, top + 38, "CPU1", v.cpu[1]);
  loadItem(left, top + 68, "BT0", v.btCpu[0]);  // 子機（Bluetooth 受信係）
  loadItem(half, top + 68, "BT1", v.btCpu[1]);

  const int percent = batteryPercent(v.batteryMv);
  const uint16_t batColor = percent <= BATTERY_LOW_PERCENT    ? RGB565_RED
                            : percent <= BATTERY_WARN_PERCENT ? RGB565_ORANGE
                                                              : RGB565_WHITE;
  item(left, top + 97, "BAT", String(v.batteryMv / 1000.0f, 2) + "V " + String(percent) + "%", batColor);
  item(half, top + 97, "BOOT", bootReasonName(), RGB565_WHITE);  // 起動の理由

  item(left, top + 120, "WiFi", v.rssi ? String(v.rssi) + "dBm" : String("--"), RGB565_WHITE);
  item(half, top + 120, "Bit", (d.kbps ? String(d.kbps) : String("--")) + "kbps", RGB565_WHITE);

  // FATFS の使用量 / 全容量（MB。小数第2位以下は切り捨て）
  auto mb = [](uint32_t kb) {
    const uint32_t tenths = kb * 10 / 1024;
    return String(tenths / 10) + "." + String(tenths % 10);
  };
  item(left, top + 143, "FATFS", mb(v.totalKb - v.freeKb) + "/" + mb(v.totalKb) + "MB", RGB565_WHITE);
  item(half, top + 143, "Freq", (d.rate ? String(d.rate / 1000.0f, d.rate % 100 ? 2 : 1) : String("--")) + "kHz",
       RGB565_WHITE);

  drawDiagMeters(d);
}

// 乱数の代わりに、位置から決まる値（-range〜range）を返す。描き直しても模様が変わらないようにする
static int splashNoise(uint32_t a, uint32_t b, int range) {
  uint32_t h = a * 374761393u + b * 668265263u;
  h = (h ^ (h >> 13)) * 1274126177u;
  return (int)((h ^ (h >> 16)) % (range * 2 + 1)) - range;
}

// アルミのヘアライン仕上げ風の色。上から3分の1あたりを明るくし、行ごとの濃淡と、横に流れる細かいむらを重ねる
static uint16_t aluminumColor(int col, int row, int h) {
  const float t = (float)row / (h - 1);
  float shine = 1.0f - fabsf(t - 0.35f) / 0.55f;
  if (shine < 0) shine = 0;
  const int length = 28;  // むら1つの長さ（px）。隣の値との間はなめらかにつなぐ
  const int pos = col + 100 + splashNoise(row, 1, length);  // 行ごとに区切りの位置をずらす
  const int seg = pos / length, frac = pos % length;
  const int streak = (splashNoise(row, seg + 2, 10) * (length - frac) + splashNoise(row, seg + 3, 10) * frac) / length;
  const int v = constrain(168 + (int)(52 * shine) + splashNoise(row, 0, 11) + streak + splashNoise(col, row + 500, 3), 0, 252);
  return RGB565(v, v, v + 3);  // わずかに青みを付ける
}

// 起動中のスプラッシュ画面：1行目と最終行の間の中央に、青い枠、ロゴ、表示中の処理を描く
static void drawSplash(const ScreenData& d) {
  const int w = 400, h = 80, border = 2;
  const int x = (DISPLAY_WIDTH - w) / 2 + d.shiftX;
  const int y = 6 + d.shiftY + SPECTRUM_Y + (SPECTRUM_HEIGHT - h) / 2;
  const int logoX = (w - SPLASH_LOGO_W) / 2, logoY = 4;
  const String message = d.splash == 1   ? "Connecting WiFi..."
                         : d.splash == 2 ? "Making track list..."
                                         : "Starting Bluetooth...";
  canvas->fillRect(x, y, w, h, RGB565_BLUE);
  for (int row = border; row < h - border; row++) {
    for (int col = border; col < w - border; col++) {
      uint16_t color = aluminumColor(col, row, h);
      const int lx = col - logoX, ly = row - logoY;
      if (lx >= 0 && lx < SPLASH_LOGO_W && ly >= 0 && ly < SPLASH_LOGO_H) {
        const uint8_t alpha = pgm_read_byte(&SPLASH_LOGO[ly * SPLASH_LOGO_W + lx]);
        if (alpha) color = canvas->alphaBlend(alpha, METER_INK, color);
      }
      canvas->drawPixel(x + col, y + row, color);
    }
  }
  statusFont.drawOutlined(canvas, message, x + (w - statusFont.width(message)) / 2, y + 60, METER_INK, RGB565(205, 205, 208));
}

static void drawScreen(const ScreenData& d) {
  const int left = 8 + d.shiftX;
  const int right = DISPLAY_WIDTH - 12 + d.shiftX;
  const int top = 6 + d.shiftY;

  canvas->fillSprite(RGB565_BLACK);
  if (!d.splash && d.mode == MODE_DIAG) {  // 診断画面は、1行目と最終行も専用の内容にする
    drawDiag(d);
    return;
  }
  if (!d.splash && d.mode == MODE_SAVER) {  // 1行目と最終行は出さない（音量・明るさの調整中や、SFTP の転送中は重ねる）
    drawSaver(d, false);
    return;
  }
  if (d.splash) drawSplash(d);
  else if (d.mode == MODE_CLOCK) drawClockFace(d);
  else if (d.mode == MODE_VU) drawMeters(d);
  else if (d.mode == MODE_BATTERY) drawBatteryDiag(d);
  else drawSpectrum(d);

  // 1行目：曲名（右端は時刻。時刻モードでは大きな時刻があるので出さない）
  int clockWidth = (d.mode != MODE_CLOCK || d.splash) && d.clock.length() ? smallClockWidth(d.clock) + 16 : 0;
  titleFont().drawWrapped(canvas, d.title, left, top, right - left - clockWidth, 1, 0, RGB565_WHITE);
  if (clockWidth) drawSmallClock(d.clock, right - smallClockWidth(d.clock), top + 1);
  canvas->drawFastHLine(left, top + 30, right - left, RGB565_DARKGREY);

  // 最終行：音量の調整直後は音量バー、SFTP の転送中は進捗バー、それ以外は再生状態・取得元・IPアドレス
  if (d.overlay) {
    drawOverlay(d);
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
  const int center = (left + right) / 2;
  statusFont.draw(canvas, state, left, top + STATUS_Y, color);
  statusFont.draw(canvas, d.ip, right - statusFont.width(d.ip), top + STATUS_Y, d.ipColor);

  // バッテリー：「BAT:100% ■■■■」（□は消えているブロック）。画面中央付近から並べる。
  // IPアドレスと重なるときは、その分だけ左へ寄せる
  {
    const int mv = d.batteryCv * 10;
    const int percent = batteryPercent(mv);
    const int lit = batteryBlocks(mv);
    const uint16_t batColor = percent <= BATTERY_LOW_PERCENT    ? RGB565_RED
                              : percent <= BATTERY_WARN_PERCENT ? RGB565_ORANGE
                                                                : RGB565_LIGHTGREY;
    const String percentText = String(percent) + "%";
    const int blockW = 6, blockH = 12, blockGap = 2, blockCount = 4, gap = 10;
    const int labelW = statusFont.width("BAT:");
    const int percentSlot = statusFont.width("100%");  // 桁が変わっても位置を動かさない
    const int groupW = labelW + percentSlot + gap + blockCount * blockW + (blockCount - 1) * blockGap;
    int x = center + 4;  // 画面中央のすぐ右から。IPアドレスが長くて入らないときは、IPアドレスの左に寄せる
    const int limit = right - statusFont.width(d.ip) - 10;
    if (x + groupW > limit) x = limit - groupW;
    // 取得元は、画面中央より左側に間隔をあけて右寄せにする（バッテリーが左へ寄ったときは、その左）
    const int sourceRight = min(center - 12, x - 14);
    statusFont.draw(canvas, d.source, sourceRight - statusFont.width(d.source), top + STATUS_Y, d.sourceColor);
    statusFont.draw(canvas, "BAT:", x, top + STATUS_Y, batColor);
    x += labelW;
    statusFont.draw(canvas, percentText, x + percentSlot - statusFont.width(percentText), top + STATUS_Y, batColor);
    x += percentSlot + gap;
    for (int i = 0; i < blockCount; i++) {
      const int bx = x + i * (blockW + blockGap);
      if (i >= blockCount - lit) canvas->fillRect(bx, top + STATUS_Y + 1, blockW, blockH, batColor);  // 右側から点灯
      else canvas->drawRect(bx, top + STATUS_Y + 1, blockW, blockH, batColor);
    }
  }
}

// 表示中の画面の中央に、「Sleep」のポップアップを重ねて描く
static void drawSleepPopup() {
  const String text = displayLowBattery ? "Low Battery" : "Sleep";
  const int w = max(200, popupFont.width(text) + 48), h = 80, border = 2;  // 長い文字は枠を広げる
  const int x = (DISPLAY_WIDTH - w) / 2, y = (DISPLAY_HEIGHT - h) / 2;
  canvas->fillRect(x, y, w, h, RGB565_BLUE);  // 青い枠線
  canvas->fillRect(x + border, y + border, w - border * 2, h - border * 2, RGB565_BLACK);
  popupFont.draw(canvas, text, x + (w - popupFont.width(text)) / 2, y + (h - popupFont.height()) / 2 + 4, RGB565_WHITE);
}

static void displayTask(void*) {
  static ScreenData shown;
  bool first = true;
  uint8_t brightness = DISPLAY_BRIGHTNESS_LEVELS[displayLevel - 1];
  int lastVolume = playerVolume;
  int lastLevel = displayLevel;
  int overlay = 0;                 // 最後に変更されたもの（1:音量、2:明るさ）
  unsigned long overlayStartMs = 0;
  int lastBtNotice = 0;
  bool lastPaused = false;
  String lastSource;
  unsigned long lastPollMs = 0;
  TickType_t frameStart = xTaskGetTickCount();
  for (;;) {
    if (displaySleepRequested) {  // ポップアップを表示した後、画面を消して、このタスクはここで止まる
      if (shown.mode == MODE_SAVER && displayMode != MODE_SAVER) {  // 自動表示中なら、元の画面に重ねる
        shown.mode = displayMode;
        drawScreen(shown);
      }
      drawSleepPopup();
      displayPanel->draw16bitBeRGBBitmap(0, 0, canvasPixels(), DISPLAY_WIDTH, DISPLAY_HEIGHT);
      displayPanel->setBrightness(DISPLAY_BRIGHTNESS_LEVELS[displayLevel - 1]);  // 減光していても読めるようにする
      vTaskDelay(pdMS_TO_TICKS(displayPopupMs()));
      displayPanel->setBrightness(0);
      displayPanel->displayOff();
      displayAsleep = true;
      vTaskSuspend(nullptr);
    }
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
      // BT受信機の確認などの表示。出し始めは音量などの表示より優先し、表示中に音量などを変えたら、そちらを出す
      if (displayBtMissing && millis() - displayBtMissingMs >= DISPLAY_BT_MISSING_MS) displayBtMissing = false;
      if (displayFwState >= 2 && millis() - displayFwResultMs >= DISPLAY_FW_RESULT_MS) displayFwState = 0;
      const int fwState = displayFwState;
      const int btNotice = fwState ? 5 + fwState : displayBtChecking ? 3 : !displayBtMissing ? 0 : displayBtNoPhone ? 5 : 4;
      if (btNotice != lastBtNotice) {
        lastBtNotice = btNotice;
        if (btNotice) overlay = 0;
      }
      d.overlay = overlay ? overlay : btNotice;
      d.value = overlay == 1 ? volume : overlay == 2 ? level : d.overlay == 6 ? (int)displayFwPercent : 0;
      const bool notice = d.overlay != 0;  // 転送の表示では、減光を解除しない
      d.transferDone = 0;
      d.transferStep = 0;
      collectTransfer(d, !notice && (d.splash || d.mode != MODE_DIAG));  // 診断画面は最終行も使うので、出さない
      const bool pauseChanged = paused != lastPaused && !playerPauseAuto;  // 転送のための自動の一時停止と再開でも、解除しない
      if (notice || pauseChanged || d.source != lastSource) displayWake();
      lastPaused = paused;
      lastSource = d.source;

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

      // 設定ファイルが消されていたら、保存が必要な状態にする（作り直しは下の保存処理が行う）。10秒に1回確認する
      static unsigned long lastConfigCheckMs = 0;
      if (millis() - lastConfigCheckMs >= 10000) {
        lastConfigCheckMs = millis();
        if (!displayConfigDirty && !FFat.exists(DISPLAY_CONFIG_FILE)) {
          Serial.printf("%s not found. Creating with current values\n", DISPLAY_CONFIG_FILE);
          displayConfigChanged();
        }
      }

      // 変更した設定（表示モード・明るさ）の保存。フラッシュ書き込み中は描画と音声がとぎれるので、
      // 再生中は曲のつなぎ目（displayTrackGap）まで待つ。停止・一時停止中は、操作が落ち着いてから保存する
      if (displayConfigDirty && millis() - displayConfigChangedMs >= DISPLAY_CONFIG_SAVE_DELAY_MS &&
          (!playerPaused || audioOutPauseDone()) &&  // 一時停止のフェードアウト中は、音がとぎれないように待つ
          (playerState == PLAYER_PAUSED || playerState == PLAYER_IDLE || playerState == PLAYER_ERROR)) {
        displaySaveIfDirty();
      }
      playerSaveVolumeWhenSettled();  // 音量の保存も、同じ考え方（停止・一時停止中に、操作が落ち着いてから）
    }

    // 表示モードに応じて、スペクトラムまたはメーターを動かす（時刻モードは動く部分なし）
    bool moved = d.splash ? false : d.mode == MODE_SPECTRUM ? updateBars() : d.mode == MODE_VU     ? updateMeters()
                 : d.mode == MODE_DIAG ? updateDiagMeters()
                 : d.mode == MODE_SAVER ? updateSaver()
                                       : false;
    if (redraw) {
      if (!first && DISPLAY_DEBUG_LOG) {  // 全画面の描き直しの原因（ちらつきの調査用）
        Serial.printf("DISPLAY redraw: title=%d source=%d ip=%d clock=%d state=%d->%d overlay=%d mode=%d shift=%d\n",
                      d.title != shown.title, d.source != shown.source, d.ip != shown.ip, d.clock != shown.clock,
                      (int)shown.state, (int)d.state, d.overlay != shown.overlay || d.value != shown.value,
                      d.mode != shown.mode, d.shiftX != shown.shiftX || d.shiftY != shown.shiftY);
      }
      first = false;
      const bool saverStarts = d.mode == MODE_SAVER && !d.splash && (shown.mode != MODE_SAVER || shown.splash);
      if (saverStarts || d.trackSerial != shown.trackSerial) saverPickStars();
      if (saverStarts) saverScheduleMeteor();  // 曲が変わっただけなら、流れ星の待ち時間は続ける
      shown = d;
      drawScreen(shown);
      displayPanel->draw16bitBeRGBBitmap(0, 0, canvasPixels(), DISPLAY_WIDTH, DISPLAY_HEIGHT);
    } else if (moved && shown.mode == MODE_DIAG) {
      drawDiagMeters(shown);
      displayPanel->draw16bitBeRGBBitmap(0, DIAG_METER_ROW_FIRST, canvasPixels() + DIAG_METER_ROW_FIRST * DISPLAY_WIDTH,
                                         DISPLAY_WIDTH, DIAG_METER_ROWS);
    } else if (moved && shown.mode == MODE_SAVER) {
      drawSaver(shown, true);
    } else if (moved) {
      if (shown.mode == MODE_VU) moveMeterNeedles(shown);
      else drawSpectrumBlocks(shown, true);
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
  if (!displayPanel->begin()) return false;
  displaySprite.setColorDepth(16);
  if (!displaySprite.createSprite(DISPLAY_WIDTH, DISPLAY_HEIGHT)) return false;
  displaySprite.fillSprite(RGB565_BLACK);
  if (!spectrumInit()) return false;
  if (!saverInit()) Serial.println("Screen saver initialization failed");  // セーバーが黒いままになるだけで、続行する
  displayBtSplash = playerBtMode();  // Bluetooth 入力モードは、ここより前に復元してある
  displayBtSplashMs = millis();
  displayPanel->setBrightness(DISPLAY_BRIGHTNESS_LEVELS[displayLevel - 1]);
  displayUserActivity();
  return xTaskCreatePinnedToCore(displayTask, "display", DISPLAY_TASK_STACK, nullptr, DISPLAY_TASK_PRIORITY,
                                 nullptr, 0) == pdPASS;
}

#endif  // DISPLAY_H
