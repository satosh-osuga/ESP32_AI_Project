// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef SETTINGS_H
#define SETTINGS_H

#include <Arduino.h>

// ========== WiFi 接続（SSID・パスワード・IP アドレスは config.h） ==========
const unsigned long WIFI_RETRY_INTERVAL_MS = 20000; // 接続できないときに、接続をやり直す間隔
const unsigned long WIFI_RECONNECT_DELAY_MS = 1000; // 接続が切れてから、再接続を始めるまでの時間

// ========== SFTP（ポートなどは config.h） ==========
const uint32_t SFTP_BUSY_MS = 3000;                 // 最後の操作・転送からこの時間は、電波強度のスキャンと、天気・地震情報の取得を始めない
const size_t SFTP_WRITE_CHUNK = 8192;               // ファイルに続けて書く大きさ（バイト）。これごとに、次の時間だけ待つ
const uint32_t SFTP_WRITE_REST_MS = 10;             // 書き込みの後に、CPU0 を休ませる時間（無いと、大きなファイルの転送中に監視で再起動する）
const uint32_t TRANSFER_SHOW_OVER = 32768;          // この大きさ（バイト）を超えるファイルの転送中に、進捗のバーを出す
const unsigned long TRANSFER_DRAW_MS = 500;         // 進捗のバーを描き直す間隔の下限
const unsigned long TRANSFER_DONE_MS = 2000;        // 転送が終わった後に、100% を見せる時間（描き直しの間隔の分、短くなることがある）
const unsigned long TRANSFER_STALL_MS = 5000;       // 転送が止まったまま、この時間がたったら、バーを消す（動き出せば、また出す）
const uint16_t COLOR_TRANSFER_BAR = 0x2E8B;         // 進捗のバー（緑）
const uint16_t COLOR_TRANSFER_FRAME = 0x8C71;       // バーの枠（灰色）
const uint16_t COLOR_TRANSFER_TEXT = 0xDEFB;        // 「受信」「送信」と数字
const unsigned long SFTP_FETCH_HOLD_MS = 300000;    // SFTP の操作・転送が続くときに、天気・地震情報の取得を待たせる時間の上限（5分）

// ========== 時刻同期（NTP） ==========
const char* NTP_SERVER1 = "ntp.nict.jp";
const char* NTP_SERVER2 = "ntp.jst.mfeed.ad.jp";
const char* NTP_TIMEZONE = "JST-9";                 // 日本標準時（UTC+9）
const uint32_t NTP_SYNC_INTERVAL_MS = 3600000;      // 再同期の間隔（1時間）
const uint32_t CLOCK_KEEP_S = 86400;                // スリープから復帰した直後は、最後の同期からこの秒数以内なら、同期を待たずに時刻を表示する（24時間。内蔵の発振で動くので、長いほどずれる）

// ========== 天気（Open-Meteo。APIキー不要） ==========
// 内蔵の地点の表。FATFS に地点ファイルが無いときに、この内容でファイルを作る。
// 以前の版が保存した地点は、この表の番号として読むので、並びを変えないこと
struct Location {
  const char* name;
  float latitude;   // 緯度
  float longitude;  // 経度
};
const Location LOCATIONS[] = {
  { "札幌", 43.0621f, 141.3544f },
  { "仙台", 38.2682f, 140.8694f },
  { "東京", 35.6895f, 139.6917f },
  { "横浜", 35.4437f, 139.6380f },
  { "新潟", 37.9161f, 139.0364f },
  { "名古屋", 35.1815f, 136.9066f },
  { "大阪", 34.6937f, 135.5023f },
  { "広島", 34.3853f, 132.4553f },
  { "福岡", 33.5904f, 130.4017f },
  { "那覇", 26.2124f, 127.6809f },
};
const int LOCATION_COUNT = sizeof(LOCATIONS) / sizeof(LOCATIONS[0]);
const int DEFAULT_LOCATION = 3;                     // 地点の初期値（内蔵の表の番号、0 から）：横浜。選んだ地点が保存されていないか、表に無いときに使う
const char* const LOCATIONS_FILE = "/locations.txt";      // 地点ファイル（FATFS）
const int PLACE_MAX = 10;                                 // 地点の数の上限
const char* const FONT_FILE = "/NotoSansJP24.vlw";        // 画面のすべての文字に使う日本語フォント（FATFS）。Project9/data にある
const unsigned long FONT_RETRY_MS = 5000;                 // 日本語フォントが無いときに、置かれていないかを調べる間隔
const uint16_t COLOR_FONT_MESSAGE = 0xFFE0;               // 日本語フォントが無いときの案内（黄）
const unsigned long WEATHER_INTERVAL_MS = 1800000;  // 天気を取得する間隔（30分）
const unsigned long WEATHER_RETRY_MS = 60000;       // 取得に失敗したときの再試行までの時間
const unsigned long WEATHER_EXPIRE_MS = 7200000;    // この時間更新できなかった天気は表示しない（2時間）
const unsigned long WEATHER_DAY_SWITCH_MS = 30000;  // 「今日」と「明日」を切り替える間隔（30秒）
const unsigned long WEATHER_TEST_MS = 10000;        // 天気アイコンのテスト（シリアルの weather test）で、種類を切り替える間隔（10秒）
const int WEATHER_TIMEOUT_MS = 10000;               // 接続と応答待ちのタイムアウト
const uint32_t FETCH_TASK_STACK = 12288;            // 天気と地震情報の取得タスクのスタック（TLS で多く使う）
const unsigned long LIST_TIMEOUT_MS = 15000;        // 地点リストを、操作が無いときに閉じるまでの時間

// ========== 地震情報（P2P地震情報 JSON API v2。APIキー不要、60回/分まで） ==========
const int QUAKE_MIN_SCALE = 40;                     // 最大震度がこれ以上なら表示する（40: 震度4、45: 5弱、50: 5強、55: 6弱、60: 6強、70: 7）
const float QUAKE_MIN_MAGNITUDE = 5.8f;             // または、マグニチュードがこれ以上なら表示する
const int QUAKE_MAX_AGE_S = 1800;                   // 発生からこの時間（秒）以内の地震だけを、自動で表示する（30分）
const unsigned long QUAKE_SHOW_MS = 300000;         // 表示する時間（5分）
const unsigned long QUAKE_KEY_GUARD_MS = 1000;      // 表示した直後の、ボタンを無視する時間（別の操作で閉じてしまうのを防ぐ）
const unsigned long QUAKE_FONT_RETRY_MS = 30000;    // 震源地の文字を読み込めなかったときに、読み込み直すまでの時間
const int QUAKE_FETCH_LIMIT = 20;                   // 1回の取得で頼む報の数（大きな地震では、1つの地震に 8 報ほど出る）
const unsigned long QUAKE_INTERVAL_MS = 60000;      // 取得する間隔（1分）
const unsigned long QUAKE_RETRY_MS = 120000;        // 取得に失敗したときの間隔（2分）
const unsigned long QUAKE_RETRY_LONG_MS = 300000;   // 続けて失敗したときと、回数の制限で断られたときの間隔（5分）
const int QUAKE_TIMEOUT_MS = 8000;                  // 接続と応答待ちのタイムアウト
const unsigned long QUAKE_FETCH_MAX_MS = 30000;     // 1回の取得で、応答を読むのを打ち切る時間（取得の開始から）
const unsigned long QUAKE_WEATHER_MARGIN_MS = 40000;  // 次の地震情報の取得までこの時間が無ければ、天気の定期の取得を始めない

// ========== 地震の画面の色（RGB565） ==========
const uint16_t COLOR_SCALE_4 = 0xFEA0;              // 最大震度の枠：震度4（黄）
const uint16_t COLOR_SCALE_5 = 0xFC40;              // 5弱・5強（橙）
const uint16_t COLOR_SCALE_6 = 0xD000;              // 6弱・6強（赤）
const uint16_t COLOR_SCALE_7 = 0x9015;              // 7（紫）
const uint16_t COLOR_SCALE_LOW = 0x2B55;            // 3 以下（青。M の条件だけで表示するとき）
const uint16_t COLOR_SCALE_UNKNOWN = 0x632C;        // 不明（灰色）
const uint16_t COLOR_QUAKE_TEXT = 0xFFFF;           // 震源地、深さ、発生時刻、津波
const uint16_t COLOR_QUAKE_MAGNITUDE = 0xFFE0;      // マグニチュード（黄）
const uint16_t COLOR_QUAKE_HEADING = 0xDEFB;        // 「地震情報」
const uint16_t COLOR_QUAKE_SOURCE = 0x9CD3;         // 「気象庁発表」（灰色）
const uint16_t COLOR_TSUNAMI_ALERT_BG = 0xD000;     // 津波注意報などの帯（赤）

// ========== 時計・天気の画面の色（RGB565） ==========
const uint16_t COLOR_PLACE = 0xFFFF;                // 地点名
const uint16_t COLOR_TIME = 0x867D;                 // 時刻の、点灯しているセグメントとコロン（スカイブルー）
const uint16_t COLOR_TIME_OFF = 0x2945;             // 時刻の、消灯しているセグメント（濃い灰色）
const uint16_t COLOR_DATE = 0xDEFB;                 // 日付
const uint16_t COLOR_CAPTION = 0xDEFB;              // 「今日」「明日」「降水確率」
const uint16_t COLOR_PERCENT = 0x5E7F;              // 降水確率の数字（水色）
const uint16_t COLOR_TEMP_HIGH = 0xFCA8;            // 最高気温（橙）
const uint16_t COLOR_TEMP_LOW = 0x643F;             // 最低気温（青）
const uint16_t COLOR_WEATHER_TEST = 0xFA08;         // weather test の間の「TEST」（黒地で見やすい、明るい赤）
const uint16_t COLOR_OFFLINE = 0x9CD3;              // 「WiFi未接続」（灰色）
const uint16_t COLOR_LIST_TEXT = 0xFFFF;            // 地点リストの文字
const uint16_t COLOR_LIST_SELECTED_BG = 0xFFE0;     // 地点リストで選択中の背景（黄）
const uint16_t COLOR_LIST_SELECTED_TEXT = 0x0000;   // 地点リストで選択中の文字

// ========== WiFi スキャン（電波強度画面の間だけ行う） ==========
const char* WIFI_COUNTRY = "JP";                    // 国コード。JP で 1-14ch をスキャンする
const unsigned long SCAN_INTERVAL_MS = 3000;        // スキャンを始める間隔（前回の開始から）
const unsigned long SCAN_START_DELAY_MS = 300;      // 電波強度画面に切り替えてから、最初のスキャンを始めるまでの時間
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
const uint8_t UP_PINS[] = { 41 };                   // 上
const uint8_t DOWN_PINS[] = { 40 };                 // 下
const uint8_t OK_PINS[] = { 42, 21 };               // 決定（長押しで画面の切り替え）：外付けの SW と本体のボタン
const uint8_t POWER_PINS[] = { 0, 13 };             // 長押しでスリープ、押すと復帰：本体の BOOT と外付けの SW（RTC対応の 0-21）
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
const unsigned long DIM_MS = 60000;                 // 操作が無い時間がこれを超えたら減光（初期値。設定ファイルの DimSec で変えられる）
const char* const CLOCK_CONFIG_FILE = "/ClockConfig.txt";  // 画面の設定ファイル（FATFS）
const unsigned long SHIFT_INTERVAL_MS = 60000;      // 焼き付き対策で表示位置をずらす間隔
const unsigned long AUTO_SLEEP_MS = 600000;         // 電波強度画面で、操作も SFTP の転送も無い時間がこれを超えたらスリープ（0 で無効）

// ========== その他 ==========
const uint32_t TASK_WDT_TIMEOUT_MS = 20000;         // CPU0 のアイドルタスクがこの時間動けなければ、再起動する（コアの初期値は 5秒）
const int LED_PIN = 38;                             // 本体の緑色LED（使わないので消灯する）
const int SERIAL_BAUDRATE = 115200;

#endif  // SETTINGS_H
