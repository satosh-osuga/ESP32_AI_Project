// Project5: Wi-Fiスピーカー（ESP32-S3 + PCM5102A + WS2812）
#include <WiFi.h>
#include <WebServer.h>
#include <esp_arduino_version.h>
#include "config.h"
#include "Speaker.h"

// ========== 状態 ==========
enum WifiPhase { WIFI_PHASE_CONNECTING, WIFI_PHASE_CONNECTED, WIFI_PHASE_FAILED };
WifiPhase wifiPhase = WIFI_PHASE_CONNECTING;
unsigned long wifiPhaseStartMs = 0;
bool fatalError = false;
bool serverStarted = false;
uint32_t lastLedColor = 0xFFFFFFFF;

WebServer server(HTTP_PORT);

// ========== LED ==========
// LED色を設定（同色なら何もしない）
void writeLed(uint8_t r, uint8_t g, uint8_t b) {
  uint32_t color = ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
  if (color == lastLedColor) return;
  lastLedColor = color;

  r = (uint16_t)r * LED_BRIGHTNESS / 255;
  g = (uint16_t)g * LED_BRIGHTNESS / 255;
  b = (uint16_t)b * LED_BRIGHTNESS / 255;
#if ESP_ARDUINO_VERSION_MAJOR >= 3
  rgbLedWrite(LED_PIN, r, g, b);
#else
  neopixelWrite(LED_PIN, r, g, b);
#endif
}

// 指定色で点滅（500ms周期）
void blinkLed(uint8_t r, uint8_t g, uint8_t b) {
  bool on = (millis() / LED_BLINK_INTERVAL_MS) % 2 == 0;
  if (on) writeLed(r, g, b);
  else writeLed(0, 0, 0);
}

// 現在の状態に応じたLED表示を更新
void updateLed() {
  if (fatalError || wifiPhase == WIFI_PHASE_FAILED) {
    blinkLed(255, 80, 0);  // オレンジ点滅：エラー
  } else if (wifiPhase == WIFI_PHASE_CONNECTING) {
    blinkLed(255, 0, 0);   // 赤点滅：WiFi接続中
  } else if (speakerIsConnected()) {
    blinkLed(0, 255, 0);   // 緑点滅：音声送信元が接続中
  } else {
    blinkLed(0, 0, 255);   // 青点滅：WiFi接続済み・接続待ち
  }
}

// ========== Webサーバー ==========
const char INDEX_HTML[] PROGMEM = R"HTML(<!DOCTYPE html>
<html lang="ja">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>ESP32-S3 Wi-Fi Speaker</title>
</head>
<body>
<h1>ESP32-S3 Wi-Fi Speaker</h1>
<p>状態: <span id="state">-</span> <span id="source"></span></p>
<p>音量: <input id="vol" type="range" min="0" max="100" oninput="api('/api/volume?v=' + this.value)"> <span id="volv">-</span></p>
<hr>
<p>IP: <span id="ip">-</span> / RSSI: <span id="rssi">-</span> dBm / 稼働: <span id="up">-</span> s</p>
<script>
const $ = id => document.getElementById(id);
let dragging = false;
$('vol').addEventListener('pointerdown', () => dragging = true);
$('vol').addEventListener('pointerup', () => dragging = false);
function show(d) {
  $('state').textContent = d.state;
  $('source').textContent = d.source ? '(' + d.source + ')' : '';
  if (!dragging) $('vol').value = d.volume;
  $('volv').textContent = d.volume;
  $('ip').textContent = d.ip;
  $('rssi').textContent = d.rssi;
  $('up').textContent = d.uptime_s;
}
async function api(path) {
  try { show(await (await fetch(path)).json()); } catch (e) {}
}
setInterval(() => api('/api/status'), 1000);
api('/api/status');
</script>
</body>
</html>
)HTML";

void handleRoot() {
  server.send_P(200, "text/html; charset=utf-8", INDEX_HTML);
}

// 状態をJSONで返す
void sendStatus() {
  String json = "{\"ip\":\"" + WiFi.localIP().toString() + "\"";
  json += ",\"rssi\":" + String(WiFi.RSSI());
  json += ",\"uptime_s\":" + String(millis() / 1000);
  json += "," + speakerStatusJson() + "}";
  server.send(200, "application/json", json);
}

// "/api/volume?v=0-100" : 音量を設定して状態を返す
void handleVolume() {
  if (server.hasArg("v")) speakerSetVolume(server.arg("v").toInt());
  sendStatus();
}

void handleNotFound() {
  server.send(404, "text/plain; charset=utf-8", "404 Not Found");
}

// Webサーバーを起動する
void startWebServer() {
  server.on("/", HTTP_GET, handleRoot);
  server.on("/api/status", HTTP_GET, sendStatus);
  server.on("/api/volume", HTTP_GET, handleVolume);
  server.onNotFound(handleNotFound);
  server.begin();
  serverStarted = true;
  Serial.print("Web server started: http://");
  Serial.println(WiFi.localIP());
  Serial.printf("Audio input: tcp port %u (%lu Hz, 16bit, stereo)\n", AUDIO_PORT, (unsigned long)AUDIO_SAMPLE_RATE);
}

// ========== WiFi ==========
// 固定IPでWiFi接続を開始
void startWiFi() {
  Serial.print("Connecting to WiFi: ");
  Serial.println(WIFI_SSID);
  WiFi.disconnect();
  if (!WiFi.config(LOCAL_IP, GATEWAY, SUBNET, PRIMARY_DNS, SECONDARY_DNS)) {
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
        if (!serverStarted) startWebServer();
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

// ========== メイン ==========
void setup() {
  Serial.begin(SERIAL_BAUDRATE);
  writeLed(0, 0, 0);  // 初期状態：黒
  delay(500);

  Serial.println();
  Serial.println("=== ESP32-S3 Wi-Fi Speaker Start ===");

  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(false);
  WiFi.setSleep(false);  // 省電力を切り、受信の遅延・途切れを防ぐ
  startWiFi();

  if (!speakerInit()) {
    Serial.println("Speaker initialization failed");
    fatalError = true;
  }
}

void loop() {
  updateLed();
  if (fatalError) {
    delay(10);
    return;
  }
  handleWiFi();
  if (serverStarted) server.handleClient();
  delay(1);
}
