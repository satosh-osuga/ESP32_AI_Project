// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef SETTINGS_H
#define SETTINGS_H

#include <Arduino.h>

// ========== WiFi スキャン（接続はしない） ==========
const char* WIFI_COUNTRY = "JP";                    // 国コード。JP で 1-14ch をスキャンする
const unsigned long SCAN_INTERVAL_MS = 3000;        // スキャンを始める間隔（前回の開始から）
const uint32_t SCAN_MS_PER_CHANNEL = 120;           // 1チャンネルあたりのスキャン時間
const bool SCAN_SHOW_HIDDEN = true;                 // SSID を隠した AP も数える

// ========== グラフ（AP ごとの台形。縦軸 RSSI、横軸チャンネル） ==========
const int RSSI_TOP = -20;                           // グラフ上端の強さ（dBm）。これより強い AP は上端に揃える
const int RSSI_BOTTOM = -100;                       // グラフ下端の強さ（dBm）。これより弱い AP は下端に揃える
const int RSSI_GRID_STEP = 20;                      // 横グリッド線と目盛りの間隔（dB）
const float CH_AXIS_MIN = -1.5f;                    // 横軸の左端のチャンネル（1ch の台形が切れないように余白をとる）
const float CH_AXIS_MAX = 15.5f;                    // 横軸の右端のチャンネル
const int RSSI_HIDE_AT_OR_BELOW = -97;              // この強さ（dBm）以下の AP はグラフに描かない（シリアルの集計には含める）
const uint16_t COLOR_GRID = 0x6B4D;                 // 横グリッド線（灰色、破線）
const int GRID_DASH_ON = 5;                         // 横グリッド線の破線：線の長さ（ドット）
const int GRID_DASH_OFF = 3;                        // 横グリッド線の破線：すき間の長さ（ドット）
const uint16_t COLOR_AXIS_LABEL = 0xFFFF;           // 目盛り・単位・チャンネル番号（白）
const uint16_t COLOR_CH14_LABEL = 0x7BEF;           // 14ch の番号（灰色）
const uint16_t COLOR_RSSI_LABEL_BG = 0x632C;        // 右上の「RSSI」ラベルの背景（灰色。R/G/B を揃えた無彩色）
const uint16_t COLOR_RSSI_LABEL_TEXT = 0xFFFF;      // 右上の「RSSI」ラベルの文字（白）
const int RSSI_LABEL_SPACING = 3;                   // 右上の「RSSI」ラベルの字間（文字の送り幅に足すドット）
// AP の線の色（黒背景で見やすい色、RGB565）。AP の BSSID ごとに割り当てる
const uint16_t AP_COLORS[] = {
  0xF800,  // 赤
  0x07E0,  // 緑
  0x347F,  // 青（明るめ）
  0xFFE0,  // 黄
  0xF81F,  // マゼンタ
  0x07FF,  // シアン
  0xFD20,  // オレンジ
  0xA81F,  // 紫
  0x9FE0,  // 黄緑
  0xFB56,  // ピンク
  0x2F7F,  // 水色
  0xFEA0,  // 金
  0x07F3,  // 青緑
  0xC99F,  // 薄紫
  0xFBE0,  // 朱
  0xFFFF,  // 白
};
const int AP_COLOR_RELEASE_SCANS = 10;              // この回数のスキャンで見えなかった AP の色を解放する

// ========== 操作ボタン（内蔵プルアップ、押下でLOW。配線: GPIO → SW → GND） ==========
const uint8_t WAKE_PINS[] = { 21 };                 // 押すと減光を解除：本体のボタン
const uint8_t POWER_PINS[] = { 0 };                 // 長押しでスリープ、押すと復帰：本体の BOOT（RTC対応の 0-21）
const unsigned long DEBOUNCE_MS = 30;               // チャタリング除去時間
const unsigned long LONG_PRESS_MS = 700;            // 長押しとみなす時間

// ========== 画面（T-Display-S3 AMOLED V1.0 / 1.91インチ / RM67162 QSPI） ==========
const int TFT_CS_PIN = 6;
const int TFT_SCK_PIN = 47;
const int TFT_D0_PIN = 18;
const int TFT_D1_PIN = 7;
const int TFT_D2_PIN = 48;
const int TFT_D3_PIN = 5;
const int TFT_RST_PIN = 17;
const uint8_t DISPLAY_ROTATION = 3;                 // 横向き。上下が逆なら 1
const uint8_t BRIGHTNESS_NORMAL = 160;              // 通常の明るさ（0-255）
const uint8_t BRIGHTNESS_DIM = 40;                  // 減光時の明るさ
const unsigned long DIM_MS = 30000;                 // 操作が無い時間がこれを超えたら減光
const unsigned long SHIFT_INTERVAL_MS = 60000;      // 焼き付き対策で表示位置をずらす間隔
const unsigned long AUTO_SLEEP_MS = 600000;         // 操作が無い時間がこれを超えたらスリープ（0 で無効）

// ========== その他 ==========
const int LED_PIN = 38;                             // 本体の緑色LED（使わないので消灯する）
const int SERIAL_BAUDRATE = 115200;

#endif  // SETTINGS_H
