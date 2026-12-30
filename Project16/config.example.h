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
const IPAddress LOCAL_IP(192, 168, 1, 226);
const IPAddress GATEWAY(192, 168, 1, 1);
const IPAddress SUBNET(255, 255, 255, 0);
const IPAddress PRIMARY_DNS(192, 168, 1, 1);
const IPAddress SECONDARY_DNS(8, 8, 8, 8);

// ========== Webサーバー設定 ==========
const uint16_t HTTP_PORT = 80;

// ========== 時刻同期（NTP） ==========
// 棋譜の日時とファイル名に使う
const char* NTP_SERVER1 = "ntp.nict.jp";
const char* NTP_SERVER2 = "ntp.jst.mfeed.ad.jp";
const char* NTP_TIMEZONE = "JST-9";                   // 日本標準時（UTC+9）
const uint32_t NTP_SYNC_INTERVAL_MS = 3600000;        // 再同期の間隔（1時間）

#endif // CONFIG_H
