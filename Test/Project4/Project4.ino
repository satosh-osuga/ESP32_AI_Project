// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#include <WiFi.h>
#include <WebServer.h>
#include <FFat.h>
#include <esp_arduino_version.h>
#include <esp_sntp.h>
#include <esp_task_wdt.h>
#include <time.h>
#include "config.h"
#include "SshServer.h"
#include "Sftp.h"
#include "Player.h"
#include "Buttons.h"
#include "Oled.h"
#include "Sleep.h"
#include "BootLog.h"
#include "DiskTool.h"
#include "IndexHtml.h"
#include "DiagHtml.h"
#include <esp_timer.h>
#include <esp_heap_caps.h>

// ========== 監視 ==========
const uint32_t TASK_WDT_TIMEOUT_MS = 20000;  // CPU0 のアイドルタスクがこの時間動けなければ、再起動する（コアの初期値は 5秒）

// タスクウォッチドッグの監視時間を延ばす。監視するのは、コアの初期設定と同じ CPU0 のアイドルタスクで、時間切れなら再起動する
static void extendTaskWatchdog() {
  esp_task_wdt_config_t config = {};
  config.timeout_ms = TASK_WDT_TIMEOUT_MS;
  config.idle_core_mask = 1 << 0;
  config.trigger_panic = true;
  const esp_err_t err = esp_task_wdt_reconfigure(&config);
  if (err != ESP_OK) Serial.printf("Task watchdog reconfigure failed (%d)\n", (int)err);
}

// ========== 状態 ==========
enum WifiPhase { WIFI_PHASE_CONNECTING, WIFI_PHASE_CONNECTED, WIFI_PHASE_FAILED };
WifiPhase wifiPhase = WIFI_PHASE_CONNECTING;
unsigned long wifiPhaseStartMs = 0;
bool fatalError = false;
bool serverStarted = false;

WebServer server(HTTP_PORT);

bool sftpStarted = false;
String hostKeyFingerprint;
WiFiServer sftpServer(SFTP_PORT);
SshSession sessions[SFTP_MAX_SESSIONS];
bool wasActive[SFTP_MAX_SESSIONS] = {};

// ========== IP・認証情報の設定ファイル ==========
IPAddress localIp = LOCAL_IP;  // 実行時のIP（既定はconfig.h）

// 現在の設定値を ipconfig.txt に書き出す
bool writeIpConfig() {
  File f = FFat.open(IPCONFIG_FILE, "w");
  if (!f) return false;
  f.print("# SFTP server settings (edit and reboot to apply)\r\n");
  f.print("IP=" + localIp.toString() + "\r\n");
  f.print("USER=" + sftpUser + "\r\n");
  f.print("PASSWORD=" + sftpPassword + "\r\n");
  f.close();
  return true;
}

// ipconfig.txt があれば読み込んで設定に反映し、無ければ初期値で作成する
void loadIpConfig() {
  if (!FFat.exists(IPCONFIG_FILE)) {
    Serial.printf("%s not found. Creating with default values\n", IPCONFIG_FILE);
    if (!writeIpConfig()) Serial.println("Failed to write ipconfig.txt");
    return;
  }
  File f = FFat.open(IPCONFIG_FILE, "r");
  if (!f) {
    Serial.println("Failed to open ipconfig.txt. Using default values");
    return;
  }
  while (f.available()) {
    String line = f.readStringUntil('\n');
    line.trim();
    int eq = line.indexOf('=');
    if (line.length() == 0 || line[0] == '#' || eq < 1) continue;  // 空行・コメント・不正行は無視
    String key = line.substring(0, eq);
    String val = line.substring(eq + 1);
    key.trim();
    key.toUpperCase();
    val.trim();
    if (key == "IP") {
      IPAddress ip;
      if (ip.fromString(val)) localIp = ip;
      else Serial.println("ipconfig.txt: invalid IP. Using default");
    } else if (key == "USER" && val.length() > 0) {
      sftpUser = val;
    } else if (key == "PASSWORD" && val.length() > 0) {
      sftpPassword = val;
    }
  }
  f.close();
  Serial.printf("Loaded %s (IP=%s, USER=%s)\n", IPCONFIG_FILE, localIp.toString().c_str(), sftpUser.c_str());
}

// ========== LED ==========
// WS2812：再生中の音声のスペクトラム（低域→赤、中域→緑、高域→青）に合わせて、ゆっくり色が変わる。再生中でなければ消灯
static uint32_t lastLedColor = 0xFFFFFFFF;
static void writeLed(uint8_t r, uint8_t g, uint8_t b) {
  const uint32_t color = ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
  if (color == lastLedColor) return;  // 同色なら何もしない
  lastLedColor = color;
#if ESP_ARDUINO_VERSION_MAJOR >= 3
  rgbLedWrite(LED_PIN, r, g, b);
#else
  neopixelWrite(LED_PIN, r, g, b);
#endif
}

// HSV（h:0〜1, s:0〜1, v:0〜1）→ RGB（0〜1）
static void hsvToRgb(float h, float s, float v, float* rgb) {
  const float x = h * 6.0f;
  const int sector = (int)x;
  const float f = x - sector;
  const float p = v * (1.0f - s), q = v * (1.0f - s * f), t = v * (1.0f - s * (1.0f - f));
  switch (sector % 6) {
    case 0: rgb[0] = v; rgb[1] = t; rgb[2] = p; break;
    case 1: rgb[0] = q; rgb[1] = v; rgb[2] = p; break;
    case 2: rgb[0] = p; rgb[1] = v; rgb[2] = t; break;
    case 3: rgb[0] = p; rgb[1] = q; rgb[2] = v; break;
    case 4: rgb[0] = t; rgb[1] = p; rgb[2] = v; break;
    default: rgb[0] = v; rgb[1] = p; rgb[2] = q; break;
  }
}

// WS2812の調整値（実行時に使う値）。config.h の LED_* が初期値で、/LedConfig.txt があれば起動時に上書きする
static uint8_t ledBrightnessPercent = LED_BRIGHTNESS_PERCENT;
static unsigned long ledRiseMs = LED_FX_RISE_MS;
static unsigned long ledFallMs = LED_FX_FALL_MS;
static unsigned long ledHueMs = LED_FX_HUE_MS;
static unsigned long ledAvgMs = LED_FX_AVG_MS;
static float ledGain = LED_FX_GAIN;
static uint8_t ledBaseVPercent = LED_FX_BASE_PERCENT;
static float specFloorDb = SPECTRUM_WEB_FLOOR_DB;  // Web画面のバー用（Spectrum.h へは setup() で渡す）
static float specTopDb = SPECTRUM_WEB_TOP_DB;
static float specTiltDb = SPECTRUM_WEB_TILT_DB;

// 新しい項目（AvgMs・Gain・BaseV）の説明と初期値の行
static const char* LED_CFG_NEW_COMMENTS =
  "# AvgMs: 直近の平均の強さを取る時定数（ms）。100〜10000。明るさは「いまの強さ - 平均」で決まる。大きいほど、長い目で見た平均になり、盛り上がりが続いても光りやすい\r\n"
  "# Gain: 感度。0.1〜20（小数可）。大きいほど、平均との差が小さくても強く光る（明るさが飽和しやすい）。小さいほど、大きなビートだけ光る\r\n"
  "# BaseV: 下駄（%）。0〜50。平均並みのときの最低の明るさ。大きいほど、静かな部分も暗くならず点いたままになる。0で、平均以下は消える\r\n";

// Web画面のバー（SpecFloorDb・SpecTopDb・SpecTiltDb）の説明
static const char* LED_CFG_SPEC_COMMENTS =
  "# SpecFloorDb: Web画面のバーの下限（dB）。-120〜-20（小数可）。この大きさ以下は高さ0。下げると小さい音も見える。TopDb より小さくすること\r\n"
  "# SpecTopDb: Web画面のバーの上限（dB）。-60〜0（小数可）。この大きさ以上は最大の高さ。上げると、バーが低くなる（張り付きにくい）\r\n"
  "# SpecTiltDb: Web画面の高音の持ち上げ（dB/oct）。0〜6（小数可）。100Hz から高くなるほど足す。大きくすると高音が伸びる\r\n";

// OLED（OledBrightness）の説明
static const char* LED_CFG_OLED_COMMENTS =
  "# OledBrightness: OLED（スペクトラム表示）の明るさ（%）。0〜100。大きいほど明るい。0で表示しない\r\n";

// OLED（OledGamma）の説明
static const char* LED_CFG_OLED_GAMMA_COMMENTS =
  "# OledGamma: OLED の色の濃さ（ガンマ補正）。1.0〜4.0（小数可）。大きいほど色が濃く（暗い色がより暗く）なる\r\n";

// OLED の時刻の画面のレベルバー（LevelFloorDb・LevelTopDb）の説明
static const char* LED_CFG_LEVEL_COMMENTS =
  "# LevelFloorDb: OLED の時刻の画面の、左右のレベルバーの下限（dB）。-120〜-20（小数可）。この大きさ以下は0。下げると小さい音でも点く。LevelTopDb より小さくすること\r\n"
  "# LevelTopDb: 同じバーの上限（dB）。-60〜0（小数可）。この大きさ以上は全点灯。上げると、バーが短くなる（張り付きにくい）\r\n";

// 現在の値を LedConfig.txt に書く（コメント付き）
static void ledSaveConfig() {
  File f = FFat.open(LED_CONFIG_FILE, "w");
  if (!f) {
    Serial.printf("Failed to write %s\n", LED_CONFIG_FILE);
    return;
  }
  f.print("# WS2812（基板のLED）の調整値。編集して再起動すると反映される\r\n");
  f.print("# 書式: 項目=値（1行1項目）。# から後ろはコメント。項目名の大文字小文字は区別しない\r\n");
  f.print("# 範囲外の値や読めない行は無視して、初期値を使う\r\n");
  f.print("#\r\n");
  f.print("# Brightness: 最大輝度（%）。0〜100。大きいほど明るい。0で消灯\r\n");
  f.print("# RiseMs: 音が大きくなったとき、明るさが追従する時定数（ms）。20〜5000。大きいほど、ゆっくり点灯する（遅くなる）\r\n");
  f.print("# FallMs: 音が小さくなったとき、明るさが落ちる（減衰する）時定数（ms）。20〜10000。大きいほど、ゆっくり消える（遅くなる）\r\n");
  f.print("# HueMs: 色が追従する時定数（ms）。20〜10000。大きいほど、ゆっくり色が変わる（遅くなる）\r\n");
  f.print(LED_CFG_NEW_COMMENTS);
  f.print("Brightness=" + String((int)LED_BRIGHTNESS_PERCENT) + "\r\n");
  f.print("RiseMs=" + String(LED_FX_RISE_MS) + "\r\n");
  f.print("FallMs=" + String(LED_FX_FALL_MS) + "\r\n");
  f.print("HueMs=" + String(LED_FX_HUE_MS) + "\r\n");
  f.print("AvgMs=" + String(LED_FX_AVG_MS) + "\r\n");
  f.print("Gain=" + String(LED_FX_GAIN, 1) + "\r\n");
  f.print("BaseV=" + String((int)LED_FX_BASE_PERCENT) + "\r\n");
  f.print(LED_CFG_SPEC_COMMENTS);
  f.print("SpecFloorDb=" + String(SPECTRUM_WEB_FLOOR_DB, 1) + "\r\n");
  f.print("SpecTopDb=" + String(SPECTRUM_WEB_TOP_DB, 1) + "\r\n");
  f.print("SpecTiltDb=" + String(SPECTRUM_WEB_TILT_DB, 1) + "\r\n");
  f.print(LED_CFG_OLED_COMMENTS);
  f.print("OledBrightness=" + String((int)OLED_BRIGHTNESS_PERCENT) + "\r\n");
  f.print(LED_CFG_OLED_GAMMA_COMMENTS);
  f.print("OledGamma=" + String(OLED_GAMMA, 1) + "\r\n");
  f.print(LED_CFG_LEVEL_COMMENTS);
  f.print("LevelFloorDb=" + String(LEVEL_FLOOR_DB, 1) + "\r\n");
  f.print("LevelTopDb=" + String(LEVEL_TOP_DB, 1) + "\r\n");
  f.close();
}

// 数字だけの文字列なら true（符号・空文字は不可）
static bool ledIsDigits(const String& s) {
  if (s.length() == 0 || s.length() > 6) return false;
  for (unsigned int i = 0; i < s.length(); i++) {
    if (s[i] < '0' || s[i] > '9') return false;
  }
  return true;
}

// 数字と小数点1個だけ（例 4 / 4.5 / .5）の文字列なら true。先頭の - は可（dB の項目用）
static bool ledIsDecimal(const String& s) {
  if (s.length() == 0 || s.length() > 8) return false;
  int dots = 0, digits = 0;
  for (unsigned int i = 0; i < s.length(); i++) {
    if (i == 0 && s[i] == '-') continue;
    if (s[i] == '.') dots++;
    else if (s[i] >= '0' && s[i] <= '9') digits++;
    else return false;
  }
  return dots <= 1 && digits > 0;
}

// LedConfig.txt を読む（無ければ初期値で作る）。FATFSをマウントした後、WS2812のタスクを作る前に呼ぶ
static void ledLoadConfig() {
  if (!FFat.exists(LED_CONFIG_FILE)) {
    Serial.printf("%s not found. Creating with default values\n", LED_CONFIG_FILE);
    ledSaveConfig();
    return;
  }
  File f = FFat.open(LED_CONFIG_FILE, "r");
  if (!f) return;
  bool hasAvg = false, hasGain = false, hasBase = false, hasFloor = false, hasTop = false, hasTilt = false, hasOled = false, hasOledGamma = false, hasLevelFloor = false, hasLevelTop = false;  // 新しい項目の行があるか（古いファイルに追記するため）
  while (f.available()) {
    String line = f.readStringUntil('\n');
    int hash = line.indexOf('#');
    if (hash >= 0) line.remove(hash);  // 行の途中からのコメントも無視する
    line.trim();
    line.replace("＝", "=");  // 全角の「＝」も受け付ける
    const int eq = line.indexOf('=');
    if (line.length() == 0 || eq < 1) continue;
    String key = line.substring(0, eq);
    String val = line.substring(eq + 1);
    key.trim();
    key.toUpperCase();
    val.trim();
    if (key == "AVGMS") hasAvg = true;
    else if (key == "GAIN") hasGain = true;
    else if (key == "BASEV") hasBase = true;
    else if (key == "SPECFLOORDB") hasFloor = true;
    else if (key == "SPECTOPDB") hasTop = true;
    else if (key == "SPECTILTDB") hasTilt = true;
    else if (key == "OLEDBRIGHTNESS") hasOled = true;
    else if (key == "OLEDGAMMA") hasOledGamma = true;
    else if (key == "LEVELFLOORDB") hasLevelFloor = true;
    else if (key == "LEVELTOPDB") hasLevelTop = true;
    if (key == "SPECFLOORDB" || key == "SPECTOPDB" || key == "SPECTILTDB") {
      if (ledIsDecimal(val)) {
        const float v = val.toFloat();
        if (key == "SPECFLOORDB" && v >= -120.0f && v <= -20.0f) specFloorDb = v;
        else if (key == "SPECTOPDB" && v >= -60.0f && v <= 0.0f) specTopDb = v;
        else if (key == "SPECTILTDB" && v >= 0.0f && v <= 6.0f) specTiltDb = v;
      }
      continue;
    }
    if (key == "LEVELFLOORDB" || key == "LEVELTOPDB") {
      if (ledIsDecimal(val)) {
        const float v = val.toFloat();
        if (key == "LEVELFLOORDB" && v >= -120.0f && v <= -20.0f) oledLevelFloorDb = v;
        else if (key == "LEVELTOPDB" && v >= -60.0f && v <= 0.0f) oledLevelTopDb = v;
      }
      continue;
    }
    if (key == "GAIN") {
      if (ledIsDecimal(val)) {
        const float g = val.toFloat();
        if (g >= 0.1f && g <= 20.0f) ledGain = g;
      }
      continue;
    }
    if (key == "OLEDGAMMA") {
      if (ledIsDecimal(val)) {
        const float g = val.toFloat();
        if (g >= 1.0f && g <= 4.0f) oledGamma = g;
      }
      continue;
    }
    if (!ledIsDigits(val)) continue;
    const long n = val.toInt();
    if (key == "AVGMS" && n >= 100 && n <= 10000) ledAvgMs = (unsigned long)n;
    else if (key == "BASEV" && n <= 50) ledBaseVPercent = (uint8_t)n;
    else if (key == "BRIGHTNESS" && n <= 100) ledBrightnessPercent = (uint8_t)n;
    else if (key == "OLEDBRIGHTNESS" && n <= 100) oledBrightnessPercent = (uint8_t)n;
    else if (key == "RISEMS" && n >= 20 && n <= 5000) ledRiseMs = (unsigned long)n;
    else if (key == "FALLMS" && n >= 20 && n <= 10000) ledFallMs = (unsigned long)n;
    else if (key == "HUEMS" && n >= 20 && n <= 10000) ledHueMs = (unsigned long)n;
  }
  f.close();
  if (specFloorDb >= specTopDb) {  // 矛盾したら両方とも初期値
    specFloorDb = SPECTRUM_WEB_FLOOR_DB;
    specTopDb = SPECTRUM_WEB_TOP_DB;
  }
  if (oledLevelFloorDb >= oledLevelTopDb) {  // 同上
    oledLevelFloorDb = LEVEL_FLOOR_DB;
    oledLevelTopDb = LEVEL_TOP_DB;
  }
  Serial.printf("Loaded %s (Brightness=%u, RiseMs=%lu, FallMs=%lu, HueMs=%lu, AvgMs=%lu, Gain=%.1f, BaseV=%u, SpecFloorDb=%.1f, SpecTopDb=%.1f, SpecTiltDb=%.1f, OledBrightness=%u, OledGamma=%.1f, LevelFloorDb=%.1f, LevelTopDb=%.1f)\n",
                LED_CONFIG_FILE, (unsigned)ledBrightnessPercent, ledRiseMs, ledFallMs, ledHueMs, ledAvgMs,
                (double)ledGain, (unsigned)ledBaseVPercent, (double)specFloorDb, (double)specTopDb, (double)specTiltDb,
                (unsigned)oledBrightnessPercent, (double)oledGamma, (double)oledLevelFloorDb, (double)oledLevelTopDb);
  if (!hasAvg || !hasGain || !hasBase) {
    // 古いファイル：既存の行は触らず、足りない項目だけ末尾に追記する
    File a = FFat.open(LED_CONFIG_FILE, "a");
    if (a) {
      a.print("\r\n");
      a.print(LED_CFG_NEW_COMMENTS);
      if (!hasAvg) a.print("AvgMs=" + String(LED_FX_AVG_MS) + "\r\n");
      if (!hasGain) a.print("Gain=" + String(LED_FX_GAIN, 1) + "\r\n");
      if (!hasBase) a.print("BaseV=" + String((int)LED_FX_BASE_PERCENT) + "\r\n");
      a.close();
      Serial.println("Appended new items to LedConfig.txt");
    }
  }
  if (!hasFloor || !hasTop || !hasTilt) {
    File a = FFat.open(LED_CONFIG_FILE, "a");
    if (a) {
      a.print("\r\n");
      a.print(LED_CFG_SPEC_COMMENTS);
      if (!hasFloor) a.print("SpecFloorDb=" + String(SPECTRUM_WEB_FLOOR_DB, 1) + "\r\n");
      if (!hasTop) a.print("SpecTopDb=" + String(SPECTRUM_WEB_TOP_DB, 1) + "\r\n");
      if (!hasTilt) a.print("SpecTiltDb=" + String(SPECTRUM_WEB_TILT_DB, 1) + "\r\n");
      a.close();
      Serial.println("Appended Spec items to LedConfig.txt");
    }
  }
  if (!hasOled) {
    File a = FFat.open(LED_CONFIG_FILE, "a");
    if (a) {
      a.print("\r\n");
      a.print(LED_CFG_OLED_COMMENTS);
      a.print("OledBrightness=" + String((int)OLED_BRIGHTNESS_PERCENT) + "\r\n");
      a.close();
      Serial.println("Appended OledBrightness to LedConfig.txt");
    }
  }
  if (!hasOledGamma) {
    File a = FFat.open(LED_CONFIG_FILE, "a");
    if (a) {
      a.print("\r\n");
      a.print(LED_CFG_OLED_GAMMA_COMMENTS);
      a.print("OledGamma=" + String(OLED_GAMMA, 1) + "\r\n");
      a.close();
      Serial.println("Appended OledGamma to LedConfig.txt");
    }
  }
  if (!hasLevelFloor || !hasLevelTop) {
    File a = FFat.open(LED_CONFIG_FILE, "a");
    if (a) {
      a.print("\r\n");
      a.print(LED_CFG_LEVEL_COMMENTS);
      if (!hasLevelFloor) a.print("LevelFloorDb=" + String(LEVEL_FLOOR_DB, 1) + "\r\n");
      if (!hasLevelTop) a.print("LevelTopDb=" + String(LEVEL_TOP_DB, 1) + "\r\n");
      a.close();
      Serial.println("Appended Level items to LedConfig.txt");
    }
  }
}

// 色相は帯域の重心（低域=赤 0、中域=緑 1/3、高域=青 2/3）、明るさは全体の音の大きさ、彩度は1。
// 値は静的なので、LEDのタスクだけが呼ぶこと
static void updateSpectrumLed(unsigned long now) {
  // 帯域の中心周波数（対数軸）を 0〜1 にした位置：log(70Hz, 790Hz, 6300Hz)
  static const float BAND_POS[3] = { 0.0f, 0.54f, 1.0f };
  static float level[3] = {};   // 帯域の強さ（0〜1）。新しい波形が来るまで保持
  static float weight[3] = {};  // 色相用の強さ（0〜2）
  static float shownV = 0.0f;   // 表示している明るさ
  static float avg = 0.0f;      // 直近の平均の強さ（一次遅れ）
  static bool avgValid = false; // avg を初期化済みか（再生開始・一時停止明けで false に戻す）
  static float shownHue = 0.0f; // 表示している色相（0〜2/3）
  static unsigned long lastFx = 0;
  if (lastFx && now - lastFx < LED_FX_UPDATE_MS) return;
  const float dt = lastFx ? (float)(now - lastFx) : (float)LED_FX_UPDATE_MS;
  lastFx = now;

  const bool playing = playerState == PLAYER_PLAYING && !playerPaused;
  bool fresh = false;
  if (playing) fresh = spectrumBands(level, weight);
  else avgValid = false;

  // 明るさ：いまの強さ cur（頭打ちにしない帯域の強さの最大。0〜2）が、直近の平均 avg より強い分だけ光る。
  // goalV = clamp((cur - avg) * Gain + BaseV, 0, 1)。ビートで光り、平均に戻ると減衰する
  const float cur = max(weight[0], max(weight[1], weight[2]));
  float goalV = 0.0f;
  if (playing) {
    if (!avgValid) {
      if (fresh) {  // 開始直後の最初の波形で avg を cur に合わせる（いきなり最大に光らせない）
        avg = cur;
        avgValid = true;
      }
    } else {
      avg += (cur - avg) * (1.0f - expf(-dt / (float)ledAvgMs));
    }
    if (avgValid) goalV = constrain((cur - avg) * ledGain + ledBaseVPercent / 100.0f, 0.0f, 1.0f);
  }
  shownV += (goalV - shownV) * (1.0f - expf(-dt / (goalV > shownV ? (float)ledRiseMs : (float)ledFallMs)));

  // 色相：強さの4乗を重みにした帯域位置の重心（強い帯域に寄り、飽和しても差が残る）
  if (playing) {
    float sum = 0.0f, pos = 0.0f;
    for (int i = 0; i < 3; i++) {
      const float w = weight[i] * weight[i] * weight[i] * weight[i];
      sum += w;
      pos += w * BAND_POS[i];
    }
    if (sum > 1e-6f) {
      const float goalHue = pos / sum * (2.0f / 3.0f);
      shownHue += (goalHue - shownHue) * (1.0f - expf(-dt / (float)ledHueMs));
    }
  }

  float rgb[3];
  hsvToRgb(shownHue, 1.0f, shownV, rgb);
  const float maxCh = 255.0f * ledBrightnessPercent / 100.0f;  // 最大チャンネル値
  writeLed((uint8_t)(rgb[0] * maxCh + 0.5f), (uint8_t)(rgb[1] * maxCh + 0.5f), (uint8_t)(rgb[2] * maxCh + 0.5f));
}

// 白色LED（PWM）：再生中はゆっくり明暗、WiFi接続中は一定の明るさで点灯
// デューティ duty(0-255) を出力値に変換して書く（LOW点灯なら反転）
static void statusLedWrite(int pin, uint32_t duty) {
  const uint32_t full = (1u << LED_PWM_BITS) - 1;
  duty = duty * full / 255;
  ledcWrite(pin, STATUS_LED_ON == LOW ? full - duty : duty);
}

// 再生LEDの明るさ：三角波にガンマ補正（2乗）をかける
static uint32_t playLedDuty(unsigned long now) {
  uint32_t phase = now % LED_FADE_PERIOD_MS;
  uint32_t half = LED_FADE_PERIOD_MS / 2;
  uint32_t tri = phase < half ? phase : LED_FADE_PERIOD_MS - phase;  // 0..half
  uint32_t lin = tri * 1000 / half;                                  // 0..1000
  return (uint32_t)LED_MAX_DUTY * (lin * lin) / 1000000;
}

void updateStatusLeds() {
  statusLedWrite(PLAY_LED_PIN, playerState == PLAYER_PLAYING ? playLedDuty(millis()) : 0);
  statusLedWrite(WIFI_LED_PIN, WiFi.status() == WL_CONNECTED ? LED_MAX_DUTY : 0);
}

static TaskHandle_t statusLedTaskHandle = nullptr;

// スリープの前：状態LED（白色2個）とWS2812を消灯する。LOW点灯なので HIGH にして、スリープ中も固定する
static void ledsShutdown() {
  if (statusLedTaskHandle) {
    vTaskDelete(statusLedTaskHandle);  // PWM を書き換えるタスクを止める
    statusLedTaskHandle = nullptr;
  }
  for (int pin : { PLAY_LED_PIN, WIFI_LED_PIN }) {
    ledcDetach(pin);  // PWM を外す（デューティ最大でも、細いパルスが残るため）
    pinMode(pin, OUTPUT);
    digitalWrite(pin, STATUS_LED_OFF);
    gpio_hold_en((gpio_num_t)pin);
  }
  lastLedColor = 0xFFFFFFFF;
  writeLed(0, 0, 0);
}

// 専用の軽量タスク：loop() がWeb/SFTPで詰まっても明暗を止めない
static void statusLedTask(void*) {
  for (;;) {
    updateStatusLeds();
    updateSpectrumLed(millis());
    vTaskDelay(pdMS_TO_TICKS(LED_UPDATE_MS));
  }
}

// ========== 時刻同期（NTP） ==========
volatile bool timeSyncEvent = false;
bool ntpStarted = false;

// NTP同期完了時のコールバック（フラグのみ立てる）
void onTimeSync(struct timeval* tv) {
  oledTimeSynced = true;
  timeSyncEvent = true;
}

// NTPを開始（タイムゾーンはJST）
void startNtp() {
  if (ntpStarted) return;
  ntpStarted = true;
  sntp_set_time_sync_notification_cb(onTimeSync);
  sntp_set_sync_interval(NTP_SYNC_INTERVAL_MS);
  configTzTime(NTP_TIMEZONE, NTP_SERVER1, NTP_SERVER2);
  Serial.printf("NTP started: %s, %s (sync every %lu min)\n", NTP_SERVER1, NTP_SERVER2,
                (unsigned long)(NTP_SYNC_INTERVAL_MS / 60000));
}

// 時刻同期されたらシリアルに現在時刻を出力
void reportTimeSync() {
  if (!timeSyncEvent) return;
  timeSyncEvent = false;
  struct tm t;
  if (getLocalTime(&t, 0)) {
    char buf[40];
    strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S JST", &t);
    Serial.printf("Time synchronized: %s\n", buf);
  }
}

// 現在時刻を文字列にする（未同期なら空文字）
String currentTimeString() {
  struct tm t;
  if (!getLocalTime(&t, 0)) return "";
  char buf[24];
  strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &t);
  return String(buf);
}

// ========== FATFS（index.html） ==========

// /index.html が無ければ初期内容で作成する
bool ensureIndexFile() {
  if (FFat.exists(INDEX_FILE)) return true;
  Serial.printf("%s not found. Creating with default content\n", INDEX_FILE);
  File f = FFat.open(INDEX_FILE, "w");
  if (!f) return false;
  size_t len = strlen_P(DEFAULT_INDEX_HTML);
  size_t written = f.write((const uint8_t*)DEFAULT_INDEX_HTML, len);
  f.close();
  return written == len;
}

// /diag.html が無ければ初期内容で作成する（SFTPで編集できる）
static const char* const DIAG_FILE = "/diag.html";
bool ensureDiagFile() {
  if (FFat.exists(DIAG_FILE)) return true;
  File f = FFat.open(DIAG_FILE, "w");
  if (!f) return false;
  size_t len = strlen_P(DEFAULT_DIAG_HTML);
  size_t written = f.write((const uint8_t*)DEFAULT_DIAG_HTML, len);
  f.close();
  return written == len;
}

// ========== Webサーバー ==========
// "/" と "/index.html" : FATFS上の index.html を返す
void handleRoot() {
  File f = FFat.open(INDEX_FILE, "r");
  if (!f) {
    server.send(500, "text/plain; charset=utf-8", "index.html not found");
    return;
  }
  server.streamFile(f, "text/html; charset=utf-8");
  f.close();
}

// "/diag.html" "/diag" : FATFS上の diag.html を返す
void handleDiag() {
  File f = FFat.open(DIAG_FILE, "r");
  if (!f) {
    server.send(500, "text/plain; charset=utf-8", "diag.html not found");
    return;
  }
  server.streamFile(f, "text/html; charset=utf-8");
  f.close();
}

// CPU負荷：各コアのアイドルタスクの実行時間（FreeRTOS の実行時間統計。esp_timer と同じ時計で、32ビットのマイクロ秒）から求める。
// 500ms 以上たっていれば測り直す（複数の画面から呼ばれても、測定間隔が短くなりすぎないように）。最初の1回は、起動からの平均になる（起動から約71分を過ぎていれば 0）
static void cpuLoadSample(int load[2]) {
  static uint32_t lastIdle[2];
  static int64_t lastUs;
  static int lastLoad[2];
  const int64_t now = esp_timer_get_time();
  const int64_t dt = now - lastUs;
  if (dt >= 500000) {
    for (int c = 0; c < 2; c++) {
      const uint32_t idle = ulTaskGetIdleRunTimeCounterForCore(c);
      // カウンターは約71分で一周する。前回がそれより古ければ差は使えないので、基準だけ取り直す
      if (dt <= UINT32_MAX) lastLoad[c] = constrain((int)(100.5f - 100.0f * (uint32_t)(idle - lastIdle[c]) / dt), 0, 100);
      lastIdle[c] = idle;
    }
    lastUs = now;
  }
  for (int c = 0; c < 2; c++) load[c] = lastLoad[c];
}

// "/api/diag" : CPU負荷・メモリ・WiFi・FATFSの状態。"/api/diag?cpu=1" はCPU負荷だけ
void handleDiagApi() {
  activityNote();  // 診断画面を表示している間は、自動スリープしない（画面が隠れると取得が止まるので、寝る）
  int cpu[2];
  cpuLoadSample(cpu);
  if (server.hasArg("cpu")) {  // 軽量モード：CPU負荷だけ（FATFS等を読まない）
    char small[40];
    snprintf(small, sizeof(small), "{\"cpu0\":%d,\"cpu1\":%d}", cpu[0], cpu[1]);
    server.sendHeader("Cache-Control", "no-store");
    server.send(200, "application/json", small);
    return;
  }
  char json[400];
  snprintf(json, sizeof(json),
           "{\"cpu0\":%d,\"cpu1\":%d,\"heapFree\":%u,\"heapTotal\":%u,\"heapMin\":%u,\"heapLargest\":%u,"
           "\"psramFree\":%u,\"psramTotal\":%u,\"rssi\":%d,\"ip\":\"%s\","
           "\"fsTotal\":%u,\"fsUsed\":%u,\"uptime\":%lu}",
           cpu[0], cpu[1],
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_total_size(MALLOC_CAP_INTERNAL),
           (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM), (unsigned)heap_caps_get_total_size(MALLOC_CAP_SPIRAM),
           WiFi.RSSI(),WiFi.localIP().toString().c_str(),
           (unsigned)FFat.totalBytes(), (unsigned)(FFat.totalBytes() - FFat.freeBytes()), millis() / 1000);
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "application/json", json);
}

// 状態をJSONで返す（プレイヤー情報を含む）
void sendStatus() {
  String json = "{\"ip\":\"" + WiFi.localIP().toString() + "\"";
  json += ",\"rssi\":" + String(WiFi.RSSI());
  json += ",\"uptime_s\":" + String(millis() / 1000);
  json += ",\"free_heap\":" + String(ESP.getFreeHeap());
  json += ",\"time\":\"" + currentTimeString() + "\"";
  json += ",";
  json += playerStatusJson() + "}";
  server.send(200, "application/json", json);
}

// "/api/status" : JSONで状態を返す
void handleStatus() {
  sendStatus();
}

// "/api/spectrum" : {"bars":[0〜255 x 20],"playing":true/false}（再生中でなければ全部 0）
void handleSpectrum() {
  const bool playing = playerState == PLAYER_PLAYING && !playerPaused;
  uint8_t bars[SPECTRUM_WEB_BARS] = {};
  if (playing) spectrumWebRead(bars);
  char json[16 + SPECTRUM_WEB_BARS * 4 + 24];
  int n = snprintf(json, sizeof(json), "{\"bars\":[");
  for (int i = 0; i < SPECTRUM_WEB_BARS; i++) n += snprintf(json + n, sizeof(json) - n, i ? ",%u" : "%u", bars[i]);
  snprintf(json + n, sizeof(json) - n, "],\"playing\":%s}", playing ? "true" : "false");
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "application/json", json);
}

// "/api/next" "/api/prev" "/api/pause" "/api/rescan" "/api/volume?v=0-100" : 操作して状態を返す
void handleRescan() { playerRescan(); sendStatus(); }
void handleNext() { playerNext(); sendStatus(); }
void handlePrev() { playerPrev(); sendStatus(); }
void handlePause() { playerTogglePause(); sendStatus(); }
// "/api/folders" : フォルダー一覧、"/api/folder?i=N" "/api/prevfolder" "/api/nextfolder" : フォルダー移動
void handleFolders() { server.send(200, "application/json", playerFoldersJson()); }
void handlePrevFolder() { playerStepFolder(-1); sendStatus(); }
void handleNextFolder() { playerStepFolder(1); sendStatus(); }
void handleFolder() {
  if (server.hasArg("i")) playerSelectFolder(server.arg("i").toInt());
  sendStatus();
}
// "/api/tracks?f=N" : フォルダー N の曲名の一覧、"/api/track?i=N" : プレイリスト内の位置 N の曲を再生
void handleTracks() {
  int folder = server.hasArg("f") ? server.arg("f").toInt() : -1;
  server.send(200, "application/json", playerTracksJson(folder));
}
void handleTrack() {
  if (server.hasArg("i")) playerSelectTrack(server.arg("i").toInt());
  sendStatus();
}
// "/api/seek?ms=N&t=ID" : 再生中の曲（状態の track_id が ID）の N ミリ秒の位置へ移る
void handleSeek() {
  if (server.hasArg("ms") && server.hasArg("t")) playerSeek(server.arg("ms").toInt(), strtoul(server.arg("t").c_str(), nullptr, 10));
  sendStatus();
}
// "/api/mode" : 再生モードを次へ、"/api/mode?v=0-3" : 指定（0:通常 1:フォルダーリピート 2:フォルダーランダム 3:1曲リピート）
void handleMode() {
  playerSetMode(server.hasArg("v") ? server.arg("v").toInt() : -1);
  sendStatus();
}
void handleVolume() {
  if (server.hasArg("v")) playerSetVolume(server.arg("v").toInt());
  sendStatus();
}

// 未定義のURL
void handleNotFound() {
  server.send(404, "text/plain; charset=utf-8", "404 Not Found");
}

// ---------- アクセスの確認 ----------
// 操作の API は、Web画面が付けるヘッダーがあるときだけ受け付ける。他のサイトのページは、確認なしにこのヘッダーを
// 付けて送れない（ブラウザが事前の確認を行い、このサーバーは許可を返さないため）ので、勝手な操作を防げる
static const char* const CONTROL_HEADER = "X-Player";

// Host が本体のIPアドレスでなければ断る（別の名前で本体にアクセスさせる手口の対策）
static bool checkHost() {
  const String host = server.hostHeader();
  const String ip = WiFi.localIP().toString();
  if (host == ip || host == ip + ":" + String(HTTP_PORT)) return true;
  server.send(403, "text/plain; charset=utf-8", "403 Forbidden: open this page with the IP address");
  return false;
}

// ページと状態の取得
static void onRead(const char* path, void (*handler)()) {
  server.on(path, HTTP_GET, [handler]() {
    if (checkHost()) handler();
  });
}

// 再生などの操作
static void onControl(const char* path, void (*handler)()) {
  server.on(path, HTTP_GET, [handler]() {
    if (!checkHost()) return;
    activityNote();  // 操作は、自動スリープの時間を数え直す
    if (server.header(CONTROL_HEADER) != "1") {
      server.send(403, "text/plain; charset=utf-8", "403 Forbidden: X-Player header is required");
      return;
    }
    handler();
  });
}

// Webサーバーを起動する
void startWebServer() {
  static const char* headers[] = { CONTROL_HEADER };
  server.collectHeaders(headers, 1);
  onRead("/", handleRoot);
  onRead("/index.html", handleRoot);
  onRead("/diag.html", handleDiag);
  onRead("/diag", handleDiag);
  onRead("/api/diag", handleDiagApi);
  onRead("/api/status", handleStatus);
  onRead("/api/spectrum", handleSpectrum);
  onRead("/api/folders", handleFolders);
  onRead("/api/tracks", handleTracks);
  onControl("/api/next", handleNext);
  onControl("/api/prev", handlePrev);
  onControl("/api/pause", handlePause);
  onControl("/api/rescan", handleRescan);
  onControl("/api/folder", handleFolder);
  onControl("/api/mode", handleMode);
  onControl("/api/track", handleTrack);
  onControl("/api/prevfolder", handlePrevFolder);
  onControl("/api/nextfolder", handleNextFolder);
  onControl("/api/volume", handleVolume);
  onControl("/api/seek", handleSeek);
  server.onNotFound(handleNotFound);
  server.begin();
  serverStarted = true;
  Serial.print("Web server started: http://");
  Serial.println(WiFi.localIP());
}

// ========== WiFi ==========
// 固定IPでWiFi接続を開始
void startWiFi() {
  Serial.print("Connecting to WiFi: ");
  Serial.println(WIFI_SSID);
  WiFi.disconnect();
  if (!WiFi.config(localIp, GATEWAY, SUBNET, PRIMARY_DNS, SECONDARY_DNS)) {
    Serial.println("Static IP configuration failed");
    fatalError = true;
    return;
  }
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  wifiPhase = WIFI_PHASE_CONNECTING;
  wifiPhaseStartMs = millis();
}

// WiFiの接続状態を監視し、接続・再接続・サーバー起動を行う
void handleWiFi() {
  switch (wifiPhase) {
    case WIFI_PHASE_CONNECTING:
      if (WiFi.status() == WL_CONNECTED) {
        wifiPhase = WIFI_PHASE_CONNECTED;
        Serial.print("WiFi Connected! IP: ");
        Serial.println(WiFi.localIP());
        startNtp();
        if (!serverStarted) startWebServer();
        if (!sftpStarted) {
          sftpServer.begin();
          sftpStarted = true;
          Serial.printf("SFTP server started on port %u (user: %s)\n", SFTP_PORT, sftpUser.c_str());
          Serial.print("Host key: ");
          Serial.println(hostKeyFingerprint);
        }
      } else if (millis() - wifiPhaseStartMs > WIFI_CONNECT_TIMEOUT_MS) {
        Serial.println("WiFi connection timed out. Retrying later...");
        WiFi.disconnect();
        wifiPhase = WIFI_PHASE_FAILED;
        wifiPhaseStartMs = millis();
      }
      break;

    case WIFI_PHASE_CONNECTED:
      if (WiFi.status() != WL_CONNECTED) {
        Serial.println("WiFi connection lost. Reconnecting...");
        closeSftpSessions();
        startWiFi();
      }
      break;

    case WIFI_PHASE_FAILED:
      if (millis() - wifiPhaseStartMs > WIFI_RETRY_INTERVAL_MS) {
        startWiFi();
      }
      break;
  }
}

// ========== SFTPセッション ==========
// SFTPの接続をすべて閉じる（開いているファイルも閉じる）
void closeSftpSessions() {
  for (int i = 0; i < SFTP_MAX_SESSIONS; i++) {
    if (!wasActive[i] && !sessions[i].active()) continue;
    sessions[i].end();
    sftpReset(i);
    wasActive[i] = false;
  }
}

// SFTPクライアントの受付と受信データの処理
void handleSftp() {
  if (sftpServer.hasClient()) {
    WiFiClient incoming = sftpServer.accept();
    int slot = -1;
    for (int i = 0; i < SFTP_MAX_SESSIONS && slot < 0; i++) {
      if (!sessions[i].active()) slot = i;
    }
    if (slot < 0) {
      Serial.println("SSH client rejected: too many connections");
      incoming.stop();
    } else {
      sftpReset(slot);
      Serial.printf("SSH client connected (%d): ", slot + 1);
      Serial.println(incoming.remoteIP());
      sessions[slot].begin(incoming);
    }
  }

  for (int i = 0; i < SFTP_MAX_SESSIONS; i++) {
    if (sessions[i].active()) {
      wasActive[i] = true;
      sessions[i].poll();
      if (sessions[i].active()) sftpPump(sessions[i], i);
    }
    if (!sessions[i].active() && wasActive[i]) {
      wasActive[i] = false;
      sftpReset(i);
      Serial.printf("SSH client disconnected (%d)\n", i + 1);
    }
  }
}

// ========== シリアルのコマンド ==========
// rm：FATFS のファイルを1つ、確認なしで消す
static void removeFile(const String& name) {
  const String path = sftpNormalize(name);  // 先頭の / が無ければ補う
  SftpStat st;
  sftpHandles = nullptr;  // どの接続が開いているファイルも、消さない（次の SFTP の要求で設定し直される）
  if (!sftpStat(path, st)) Serial.printf("Not found: %s\n", path.c_str());
  else if (st.isDir) Serial.printf("Not a file: %s\n", path.c_str());
  else if (sftpUsedByOther(path)) Serial.printf("Delete failed: %s (in use by SFTP)\n", path.c_str());
  else Serial.printf("%s: %s\n", FFat.remove(path.c_str()) ? "Deleted" : "Delete failed", path.c_str());
}

// reset：音とファイルを閉じてから再起動する。戻らない。起動の途中で失敗していても使える（再生タスクが無ければ、3秒待つだけ）
static void resetDevice() {
  Serial.println("Resetting");
  audioOutMute();
  closeSftpSessions();
  playerRequestStop();
  playerWaitStopped(3000);
  playerSaveSettings();  // 曲は、再生を始めるときに保存してある
  Serial.flush();
  ESP.restart();
}

// 届いている文字だけを読み（待たない）、1行そろったら実行する。改行は CR、LF、CRLF のどれでもよい。
//   df         FATFS の容量とファイルの一覧を出す
//   rm <file>  ファイルを1つ消す（例：rm /index.html）。確認はしない。フォルダは消さない
//   reset      再起動する
void handleSerial() {
  static char line[256];
  static size_t length = 0;  // line より長い行は、改行まで読み捨てる
  while (Serial.available() > 0) {
    const char c = (char)Serial.read();
    if (c != '\n' && c != '\r') {
      if (length < sizeof(line)) line[length] = c;
      if (length <= sizeof(line)) length++;
      continue;
    }
    String command = length <= sizeof(line) ? String(line, length) : String();
    length = 0;
    command.trim();
    if (command == "df") printDiskUsage();
    else if (command == "rm") Serial.println("Usage: rm <file>");
    else if (command.startsWith("rm ")) {
      command.remove(0, 3);
      command.trim();
      removeFile(command);
    } else if (command == "reset") resetDevice();
    else if (command.length() > 0) Serial.println("Unknown command. Available: df, rm <file>, reset");
  }
}

// ========== メイン ==========
// 初期化：FATFS・設定ファイル・index.html・SSH・WiFi
void setup() {
  Serial.begin(SERIAL_BAUDRATE);
  extendTaskWatchdog();
  writeLed(0, 0, 0);  // 初期状態：黒
  for (int pin : { PLAY_LED_PIN, WIFI_LED_PIN }) gpio_hold_dis((gpio_num_t)pin);  // スリープ中の消灯の固定を解除する
  ledcAttach(PLAY_LED_PIN, LED_PWM_FREQ_HZ, LED_PWM_BITS);
  ledcAttach(WIFI_LED_PIN, LED_PWM_FREQ_HZ, LED_PWM_BITS);
  statusLedWrite(PLAY_LED_PIN, 0);
  statusLedWrite(WIFI_LED_PIN, 0);
  spectrumInit();
  // NTPを始める前にタイムゾーンを設定する（無いとUTCで表示される）
  setenv("TZ", NTP_TIMEZONE, 1);
  tzset();
  playerRestoreSettings();  // 覚えておいた音量・再生モード・曲に戻す
  const bool fsOk = FFat.begin(true);
  if (fsOk) ledLoadConfig();  // WS2812とOLEDの調整値。タスクを作る前に読む
  spectrumWebSetRange(specFloorDb, specTopDb, specTiltDb);
  xTaskCreatePinnedToCore(statusLedTask, "statusLed", 4096, nullptr, LED_TASK_PRIORITY, &statusLedTaskHandle, 0);
  oledBegin();
  if (!buttonsInit()) Serial.println("Button initialization failed");
  delay(500);

  Serial.println();
  Serial.println("=== ESP32-S3 Music Player Start ===");

  if (!fsOk) {
    Serial.println("FATFS mount failed");
    fatalError = true;
    return;
  }
  Serial.printf("FATFS: %u KB used / %u KB total\n",
                (unsigned)((FFat.totalBytes() - FFat.freeBytes()) / 1024),
                (unsigned)(FFat.totalBytes() / 1024));
  loadIpConfig();  // ipconfig.txt からIP・認証情報を設定

  bool sshOk = sshInit(hostKeyFingerprint) && sftpInit();
  for (int i = 0; sshOk && i < SFTP_MAX_SESSIONS; i++) sshOk = sessions[i].allocBuffers();
  if (!sshOk) {
    Serial.println("SSH initialization failed");
    fatalError = true;
    return;
  }

  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(false);
  startWiFi();

  if (!ensureIndexFile()) {
    Serial.println("Failed to create index.html");
    fatalError = true;
    return;
  }
  if (!ensureDiagFile()) Serial.println("Failed to create diag.html");
  if (!playerInit()) {
    Serial.println("Player initialization failed");
    fatalError = true;
    return;
  }
}

// メインループ
void loop() {
  const bool silent = !fatalError && silenceNeedsSleep();  // エラーの表示中は、自動では寝ない
  if (buttonSleepRequested || silent) {
    buttonSleepRequested = true;  // 自動のときも、ここからスイッチの操作を受け付けない
    oledShowSleep();  // SLEEP を2秒出す。音は鳴ったまま
    audioOutMute();  // 以降の処理で音が途切れないように、先に音をフェードアウトする
    ledsShutdown();
    oledShutdown();
    const unsigned long screenOffMs = millis();
    closeSftpSessions();  // SFTPの接続中なら、開いているファイルを閉じる
    bootLogSleep(silent ? "Silence" : "Manual");  // 寝た理由を記録する
    enterSleep(screenOffMs);
  }
  transferPausePoll();  // 転送のために止めた再生を、転送の後で再開する
  handleSerial();
  if (fatalError) {
    delay(10);
    return;
  }
  handleWiFi();
  reportTimeSync();
  bootLogWrite();
  playerPoll();
  if (serverStarted) server.handleClient();
  if (wifiPhase == WIFI_PHASE_CONNECTED) handleSftp();
  delay(1);
}
