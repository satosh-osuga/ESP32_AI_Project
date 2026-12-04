// このファイルを config.h という名前でコピーし、WiFi・FTPの設定を書き換えてください。
#ifndef CONFIG_H
#define CONFIG_H

#include <WiFi.h>

// ========== WiFi設定 ==========
const char* WIFI_SSID = "your_ssid";
const char* WIFI_PASSWORD = "your_password";
const unsigned long WIFI_CONNECT_TIMEOUT_MS = 15000;  // 接続タイムアウト
const unsigned long WIFI_RETRY_INTERVAL_MS = 10000;   // 失敗後の再接続待ち時間

// ========== 固定IP設定 ==========
const IPAddress LOCAL_IP(192, 168, 1, 223);
const IPAddress GATEWAY(192, 168, 1, 1);
const IPAddress SUBNET(255, 255, 255, 0);
const IPAddress PRIMARY_DNS(192, 168, 1, 1);
const IPAddress SECONDARY_DNS(8, 8, 8, 8);

// ========== FTPサーバー設定 ==========
const char* FTP_USER = "admin";
const char* FTP_PASSWORD = "change_me";
const uint16_t FTP_PORT = 990;                            // 暗黙的TLS（FTPS）の標準ポート
const unsigned long TLS_HANDSHAKE_TIMEOUT_MS = 10000;     // TLSハンドシェイクのタイムアウト
const uint16_t FTP_PASV_PORT = 50009;                     // パッシブモードのデータ転送ポート
const unsigned long FTP_DATA_CONNECT_TIMEOUT_MS = 5000;   // データ接続待ちタイムアウト
const unsigned long FTP_DATA_IDLE_TIMEOUT_MS = 10000;     // 転送中の無通信タイムアウト

// ========== LED設定（WS2812） ==========
const int LED_PIN = 48;
const uint8_t LED_BRIGHTNESS = 32;                // 0-255（255は非常に眩しい）
const unsigned long LED_BLINK_INTERVAL_MS = 500;  // WiFi接続中の点滅間隔

// ========== 時刻同期（NTP） ==========
const char* NTP_SERVER1 = "ntp.nict.jp";              // 情報通信研究機構（NICT）の標準時サーバー
const char* NTP_SERVER2 = "ntp.jst.mfeed.ad.jp";
const char* NTP_TIMEZONE = "JST-9";                   // 日本標準時（UTC+9）
const uint32_t NTP_SYNC_INTERVAL_MS = 3600000;        // 再同期の間隔（1時間）

// ========== その他の設定 ==========
const int SERIAL_BAUDRATE = 115200;

#endif // CONFIG_H
