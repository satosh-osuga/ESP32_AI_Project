// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
// このファイルを config.h という名前でコピーし、WiFiの設定を書き換えてください。
#ifndef CONFIG_H
#define CONFIG_H

#include <WiFi.h>

// ========== WiFi設定 ==========
const char* WIFI_SSID = "your_ssid";
const char* WIFI_PASSWORD = "your_password";
const unsigned long WIFI_CONNECT_TIMEOUT_MS = 15000;  // 接続タイムアウト
const unsigned long WIFI_RETRY_INTERVAL_MS = 10000;   // 失敗後の再接続待ち時間

// ========== 固定IP設定 ==========
const IPAddress LOCAL_IP(192, 168, 1, 229);
const IPAddress GATEWAY(192, 168, 1, 1);
const IPAddress SUBNET(255, 255, 255, 0);
const IPAddress PRIMARY_DNS(192, 168, 1, 1);
const IPAddress SECONDARY_DNS(8, 8, 8, 8);

// ========== Webサーバー設定 ==========
const uint16_t HTTP_PORT = 80;

// ========== SFTPサーバー設定 ==========
// IP・ユーザー名・パスワードは、FATFSに ipconfig.txt が無いときの初期値（作成時に書き込まれる）
const char* IPCONFIG_FILE = "/ipconfig.txt";           // IP・ユーザー名・パスワードの保存ファイル
const char* SFTP_USER = "admin";
const char* SFTP_PASSWORD = "change_me";
const uint16_t SFTP_PORT = 22;
const unsigned long SSH_AUTH_TIMEOUT_MS = 30000;      // 接続からログイン完了までの猶予
const unsigned long SSH_IO_TIMEOUT_MS = 10000;        // 送信・ウィンドウ待ちの無通信タイムアウト

// ========== ファイル設定（FATFS） ==========
const char* INDEX_FILE = "/index.html";  // 無ければ初期内容で自動作成する

// ========== 音楽再生（PCM5102A / I2S） ==========
// PCM5102Aモジュール側: SCK=GND, FLT=GND, DEMP=GND, FMT=GND, XSMT=3.3V
const int I2S_BCLK_PIN = 10;                       // PCM5102A BCK
const int I2S_LRCK_PIN = 11;                       // PCM5102A LRCK(LCK)
const int I2S_DOUT_PIN = 12;                       // PCM5102A DIN
const char* PLAYLIST_FILE = "/playlist.txt";       // プレイリスト（1行1URL、#はコメント。無ければ雛形を自動作成）
const uint8_t DEFAULT_VOLUME = 60;                 // 初期音量 0-100
const size_t STREAM_BUFFER_SIZE = 256 * 1024;      // 受信バッファ（PSRAMがあればPSRAMに確保）
const unsigned long STREAM_STALL_TIMEOUT_MS = 10000;   // 無受信がこの間続いたら次の曲へ
const unsigned long TRACK_RETRY_DELAY_MS = 5000;       // 再生失敗後、次の曲へ進むまでの待ち時間
const unsigned long PLAYLIST_CHECK_INTERVAL_MS = 2000; // プレイリスト更新の確認間隔

// ========== NAS（SMB2/3の共有フォルダ） ==========
// SERVER〜PASSWORDは、FATFSに nas.txt が無いときの初期値（作成時に書き込まれる）。通常は nas.txt を編集する
const char* NAS_CONFIG_FILE = "/nas.txt";
const char* NAS_SERVER = "";                          // NASのIPアドレス（空ならNASを使わず playlist.txt を再生）
const char* NAS_SHARE = "";                           // 共有名
const char* NAS_FOLDER = "";                          // 共有内のフォルダ（空なら共有全体）
const char* NAS_USER = "";                            // 空ならゲスト
const char* NAS_PASSWORD = "";
const int NAS_TIMEOUT_S = 10;                         // SMBの応答待ちタイムアウト（秒）
const int NAS_MAX_TRACKS = 1000;                      // プレイリストの最大曲数
const int NAS_MAX_DEPTH = 4;                          // サブフォルダをたどる深さ
const unsigned long NAS_RESCAN_INTERVAL_MS = 600000;  // フォルダを列挙し直す間隔（曲の切れ目で実行）
const unsigned long NAS_RETRY_INTERVAL_MS = 10000;    // 列挙に失敗したときの再試行間隔
const int NAS_MAX_FAILURES = 3;                       // 連続失敗がこの回数に達したら playlist.txt を再生

// ========== 画面（T-Display-S3 AMOLED V1.0 / 1.91インチ / RM67162 QSPI） ==========
const int TFT_CS_PIN = 6;
const int TFT_SCK_PIN = 47;
const int TFT_D0_PIN = 18;
const int TFT_D1_PIN = 7;
const int TFT_D2_PIN = 48;
const int TFT_D3_PIN = 5;
const int TFT_RST_PIN = 17;
const uint8_t DISPLAY_ROTATION = 3;                    // 横向き。上下が逆なら 1
const uint8_t DISPLAY_BRIGHTNESS_LEVELS[6] = { 40, 80, 120, 160, 208, 255 };  // 明るさの6段階（0-255）。画面輝度切替スイッチで切り替え
const int DISPLAY_BRIGHTNESS_DEFAULT_LEVEL = 4;        // 起動時の段階（1-6）
const int DISPLAY_DIM_LEVEL = 4;                      // 減光時の明るさの段階（1-6）。選んだ段階がこれ以下なら減光しない
const unsigned long DISPLAY_DIM_MS = 30000;           // 操作が無い時間がこれを超えたら減光
#define DISPLAY_SAVER_MS 60000UL                       // DisplayConfig.txt の SaverSec の初期値（ミリ秒）。操作が無い時間がこれを超えたらスクリーンセーバー（0 なら自動では表示しない）
const unsigned long DISPLAY_SHIFT_INTERVAL_MS = 60000; // 焼き付き対策で表示位置をずらす間隔
const unsigned long DISPLAY_POLL_MS = 100;             // 表示内容の変化を確認する間隔
const uint32_t DISPLAY_TASK_STACK = 8192;
const UBaseType_t DISPLAY_TASK_PRIORITY = 1;           // 再生より低くする

// ========== バッテリー電圧（GPIO4 のADCに1/2に分圧されて入る） ==========
const int BATTERY_ADC_PIN = 4;
const int VSYS_ADC_PIN = 2;                            // VSYS を 100kΩ+100kΩ で 1/2 に分圧して入れる（バッテリー診断画面）
const int VSYS_ADC_SCALE_PERMILLE = 1000;              // VSYS の測定値の補正（1/1000単位）
const int BATTERY_ADC_SCALE_PERMILLE = 1000;           // 測定値の補正（1/1000単位）。テスターの電圧 ÷ 表示の電圧 × 1000
const int BATTERY_EMPTY_MV = 3300;                     // この電圧を 0% とする
const int BATTERY_FULL_MV = 4200;                      // この電圧を 100% とする
const int BATTERY_BLOCKS_OFF_MV = 2800;                // この電圧以下は、ブロックを全部消す（□□□□）
const int BATTERY_SAMPLES = 16;                        // 1回の測定で平均する回数
const unsigned long BATTERY_INTERVAL_MS = 10000;       // 測り直す間隔
const int BATTERY_LOW_PERCENT = 20;                    // これ以下は赤で表示
const int BATTERY_WARN_PERCENT = 50;                   // これ以下（赤より上）はオレンジで表示
const int BATTERY_SLEEP_MV = 3350;                     // この電圧以下が続いたらスリープする（0 で無効）
const unsigned long BATTERY_SLEEP_HOLD_MS = 60000;     // スリープするまで、低い電圧が続く時間

// ========== 本体の緑色LED（HIGHで点灯） ==========
const int WIFI_LED_PIN = 38;                           // WiFi未接続の間は点灯、接続できたら消灯

// ========== 操作スイッチ（内蔵プルアップ、押下でLOW。配線: GPIO → SW → GND） ==========
const uint8_t SW_VOL_DOWN_PIN = 40;               // 音量下げ
const uint8_t SW_VOL_UP_PIN = 41;                 // 音量上げ
const uint8_t SW_PLAY_PIN = 42;                   // 再生/一時停止
const uint8_t SW_PREV_FOLDER_PIN = 39;            // 前のフォルダー
const uint8_t SW_NEXT_FOLDER_PIN = 1;             // 次のフォルダー
const uint8_t SW_ONBOARD_PLAY_PIN = 21;           // 本体のボタン（再生/一時停止）
const uint8_t SW_MODE_PIN = 13;                   // 画面モード切替（長押しでスリープ、押すと復帰）。RTC対応のGPIO（0-21）にする
const uint8_t SW_BRIGHTNESS_PIN = 14;             // 画面輝度切替
const int SW_VOLUME_STEP = 5;                     // 1回の音量変化
const unsigned long SW_DEBOUNCE_MS = 30;          // チャタリング除去時間
const unsigned long SW_REPEAT_DELAY_MS = 500;     // 長押しで連続入力が始まるまで
const unsigned long SW_REPEAT_INTERVAL_MS = 200;  // 連続入力の間隔
const uint32_t SW_TASK_STACK = 4096;                // スイッチ処理タスクのスタック
const UBaseType_t SW_TASK_PRIORITY = 6;            // 再生タスク(5)より高くして即応させる

// ========== 時刻同期（NTP） ==========
const char* NTP_SERVER1 = "ntp.nict.jp";
const char* NTP_SERVER2 = "ntp.jst.mfeed.ad.jp";
const char* NTP_TIMEZONE = "JST-9";                   // 日本標準時（UTC+9）
const uint32_t NTP_SYNC_INTERVAL_MS = 3600000;        // 再同期の間隔（1時間）

// ========== 自動スリープ ==========
#define AUTO_SLEEP_MS (3 * 60 * 1000UL)               // 音も操作も無い状態がこれを超えたらスリープする（ミリ秒。0 なら自動ではスリープしない）

// ========== その他の設定 ==========
const int SERIAL_BAUDRATE = 115200;

#endif // CONFIG_H
