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
const IPAddress LOCAL_IP(192, 168, 1, 228);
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
const int I2S_BCLK_PIN = 4;                        // PCM5102A BCK
const int I2S_LRCK_PIN = 5;                        // PCM5102A LRCK(LCK)
const int I2S_DOUT_PIN = 6;                        // PCM5102A DIN
const char* PLAYLIST_FILE = "/playlist.txt";       // プレイリスト（1行1URL、#はコメント。無ければ雛形を自動作成）
const uint8_t DEFAULT_VOLUME = 60;                 // 初期音量 0-100
const size_t STREAM_BUFFER_SIZE = 128 * 1024;      // 受信バッファ（PSRAMがあればPSRAMに確保）
const unsigned long STREAM_STALL_TIMEOUT_MS = 10000;   // 無受信がこの間続いたら次の曲へ
const unsigned long TRACK_RETRY_DELAY_MS = 5000;       // 再生失敗後、次の曲へ進むまでの待ち時間
const unsigned long PLAYLIST_CHECK_INTERVAL_MS = 2000; // プレイリスト更新の確認間隔

// ========== LED設定（WS2812） ==========
const int LED_PIN = 48;                           // DevKitC-1 v1.0=48 / v1.1=38
const uint8_t LED_BRIGHTNESS = 32;                // 0-255（255は非常に眩しい）
const unsigned long LED_BLINK_INTERVAL_MS = 500;  // 点滅間隔

// ========== 状態表示LED（白色、LOWで点灯） ==========
// 配線: 3.3V → 抵抗 → LED → GPIO
const int PLAY_LED_PIN = 1;                       // 音楽再生中に点滅（間隔はLED_BLINK_INTERVAL_MS）
const int WIFI_LED_PIN = 2;                       // WiFi接続中は点灯
const uint8_t STATUS_LED_ON = LOW;                // 点灯するときの出力レベル
const uint8_t STATUS_LED_OFF = HIGH;              // 消灯するときの出力レベル

// ========== 操作スイッチ（内蔵プルアップ、押下でLOW。配線: GPIO → SW → GND） ==========
// GPIO35〜37はOPI PSRAMが使用するため使えない
const uint8_t SW_VOL_DOWN_PIN = 17;               // 音量下げ
const uint8_t SW_VOL_UP_PIN = 15;                 // 音量上げ
const uint8_t SW_PLAY_PIN = 16;                   // 再生/一時停止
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

// ========== その他の設定 ==========
const int SERIAL_BAUDRATE = 115200;

#endif // CONFIG_H
