// このファイルを config.h という名前でコピーし、WiFi・SFTPの設定を書き換えてください。
#ifndef CONFIG_H
#define CONFIG_H

#include <WiFi.h>

// ========== WiFi設定 ==========
const char* WIFI_SSID = "your_ssid";
const char* WIFI_PASSWORD = "your_password";
const unsigned long WIFI_CONNECT_TIMEOUT_MS = 15000;  // 接続タイムアウト
const unsigned long WIFI_RETRY_INTERVAL_MS = 10000;   // 失敗後の再接続待ち時間

// ========== 固定IP設定 ==========
// IP・ユーザー名・パスワードは、FATFSに ipconfig.txt が無いときの初期値（作成時に書き込まれる）
const IPAddress LOCAL_IP(192, 168, 1, 234);
const IPAddress GATEWAY(192, 168, 1, 1);
const IPAddress SUBNET(255, 255, 255, 0);
const IPAddress PRIMARY_DNS(192, 168, 1, 1);
const IPAddress SECONDARY_DNS(8, 8, 8, 8);

// ========== SFTPサーバー設定 ==========
const char* IPCONFIG_FILE = "/ipconfig.txt";           // IP・ユーザー名・パスワードの保存ファイル
const char* SFTP_USER = "admin";
const char* SFTP_PASSWORD = "change_me";
const uint16_t SFTP_PORT = 22;
const unsigned long SSH_AUTH_TIMEOUT_MS = 30000;      // 接続からログイン完了までの猶予
const unsigned long SSH_IO_TIMEOUT_MS = 10000;        // 送信・ウィンドウ待ちの無通信タイムアウト

// ========== LED設定（WS2812） ==========
const int LED_PIN = 48;                           // DevKitC-1 v1.0=48 / v1.1=38
const uint8_t LED_BRIGHTNESS = 32;                // 0-255（255は非常に眩しい）
const unsigned long LED_BLINK_INTERVAL_MS = 500;  // 点滅間隔

// ========== 時刻同期（NTP） ==========
const char* NTP_SERVER1 = "ntp.nict.jp";
const char* NTP_SERVER2 = "ntp.jst.mfeed.ad.jp";
const char* NTP_TIMEZONE = "JST-9";                   // 日本標準時（UTC+9）
const uint32_t NTP_SYNC_INTERVAL_MS = 3600000;        // 再同期の間隔（1時間）

// ========== その他の設定 ==========
const int SERIAL_BAUDRATE = 115200;

#endif // CONFIG_H
