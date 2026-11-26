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
const IPAddress LOCAL_IP(192, 168, 1, 227);
const IPAddress GATEWAY(192, 168, 1, 1);
const IPAddress SUBNET(255, 255, 255, 0);
const IPAddress PRIMARY_DNS(192, 168, 1, 1);
const IPAddress SECONDARY_DNS(8, 8, 8, 8);

// ========== サーバー設定 ==========
const uint16_t HTTP_PORT = 80;     // 状態表示・音量操作
const uint16_t AUDIO_PORT = 5000;  // 音声受信（TCP、16bit LE ステレオの生PCM）

// ========== 音声出力（PCM5102A / I2S） ==========
// PCM5102Aモジュール側: SCK=GND, FLT=GND, DEMP=GND, FMT=GND, XSMT=3.3V
const int I2S_BCLK_PIN = 5;                         // PCM5102A BCK
const int I2S_LRCK_PIN = 6;                         // PCM5102A LRCK(LCK)
const int I2S_DOUT_PIN = 7;                         // PCM5102A DIN
const uint32_t AUDIO_SAMPLE_RATE = 48000;           // 送信側と合わせること
const uint8_t DEFAULT_VOLUME = 60;                  // 初期音量 0-100
const size_t AUDIO_BUFFER_SIZE = 64 * 1024;         // 受信バッファ（4の倍数、約340ms）
const size_t AUDIO_PREBUFFER_SIZE = 19200;          // この量が溜まってから再生（4の倍数、100ms）
const unsigned long AUDIO_PREBUFFER_MAX_WAIT_MS = 300;  // 短い音はこの時間で再生を始める

// ========== LED設定（WS2812） ==========
const int LED_PIN = 48;                           // DevKitC-1 v1.0=48 / v1.1=38
const uint8_t LED_BRIGHTNESS = 32;                // 0-255（255は非常に眩しい）
const unsigned long LED_BLINK_INTERVAL_MS = 500;  // 点滅間隔

// ========== その他の設定 ==========
const int SERIAL_BAUDRATE = 115200;

#endif // CONFIG_H
