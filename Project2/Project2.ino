#include <WiFi.h>
#include <FFat.h>
#include <esp_arduino_version.h>
#include <esp_sntp.h>
#include <time.h>
#include "config.h"
#include "SshServer.h"
#include "Sftp.h"

// ========== 状態 ==========
enum WifiPhase { WIFI_PHASE_CONNECTING, WIFI_PHASE_CONNECTED, WIFI_PHASE_FAILED };
WifiPhase wifiPhase = WIFI_PHASE_CONNECTING;
unsigned long wifiPhaseStartMs = 0;
bool fatalError = false;
bool serverStarted = false;
uint32_t lastLedColor = 0xFFFFFFFF;
String hostKeyFingerprint;

WiFiServer sftpServer(SFTP_PORT);
SshSession session;
bool wasActive = false;

// ========== LED ==========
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

void blinkLed(uint8_t r, uint8_t g, uint8_t b) {
  bool on = (millis() / LED_BLINK_INTERVAL_MS) % 2 == 0;
  if (on) writeLed(r, g, b);
  else writeLed(0, 0, 0);
}

void updateLed() {
  if (fatalError || wifiPhase == WIFI_PHASE_FAILED) {
    blinkLed(255, 80, 0);  // オレンジ点滅：エラー
  } else if (wifiPhase == WIFI_PHASE_CONNECTING) {
    blinkLed(255, 0, 0);   // 赤点滅：WiFi接続中
  } else if (session.active()) {
    blinkLed(0, 255, 0);   // 緑点滅：SFTPクライアント接続中
  } else {
    blinkLed(0, 0, 255);   // 青点滅：WiFi接続済み・SFTP未接続
  }
}

// ========== 時刻同期（NTP） ==========
volatile bool timeSyncEvent = false;
bool ntpStarted = false;

void onTimeSync(struct timeval* tv) {
  timeSyncEvent = true;
}

void startNtp() {
  if (ntpStarted) return;
  ntpStarted = true;
  sntp_set_time_sync_notification_cb(onTimeSync);
  sntp_set_sync_interval(NTP_SYNC_INTERVAL_MS);
  configTzTime(NTP_TIMEZONE, NTP_SERVER1, NTP_SERVER2);
  Serial.printf("NTP started: %s, %s (sync every %lu min)\n", NTP_SERVER1, NTP_SERVER2,
                (unsigned long)(NTP_SYNC_INTERVAL_MS / 60000));
}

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

// ========== WiFi ==========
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

void handleWiFi() {
  switch (wifiPhase) {
    case WIFI_PHASE_CONNECTING:
      if (WiFi.status() == WL_CONNECTED) {
        wifiPhase = WIFI_PHASE_CONNECTED;
        Serial.println("WiFi Connected!");
        Serial.print("IP Address: ");
        Serial.println(WiFi.localIP());
        Serial.print("Signal Strength: ");
        Serial.print(WiFi.RSSI());
        Serial.println(" dBm");
        startNtp();
        if (!serverStarted) {
          sftpServer.begin();
          serverStarted = true;
          Serial.printf("SFTP server started on port %u (user: %s)\n", SFTP_PORT, SFTP_USER);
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
        session.end();
        sftpReset();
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
void handleSftp() {
  if (sftpServer.hasClient()) {
    WiFiClient incoming = sftpServer.accept();
    if (session.active()) {
      incoming.stop();  // 同時接続は1クライアントまで
    } else {
      sftpReset();
      Serial.print("SSH client connected: ");
      Serial.println(incoming.remoteIP());
      session.begin(incoming);
    }
  }

  if (!session.active()) {
    if (wasActive) {
      wasActive = false;
      sftpReset();
      Serial.println("SSH client disconnected");
    }
    return;
  }
  wasActive = true;

  session.poll();
  if (session.active()) sftpPump(session);
}

// ========== メイン ==========
void setup() {
  Serial.begin(SERIAL_BAUDRATE);
  writeLed(0, 0, 0);  // 初期状態：黒
  delay(500);

  Serial.println();
  Serial.println("=== ESP32-S3 SFTP Server Start ===");
  Serial.printf("Flash: %u MB, PSRAM: %u MB\n",
                (unsigned)(ESP.getFlashChipSize() / (1024 * 1024)),
                (unsigned)(ESP.getPsramSize() / (1024 * 1024)));

  if (!FFat.begin(true)) {
    Serial.println("FATFS mount failed");
    fatalError = true;
    return;
  }
  Serial.printf("FATFS: %u KB used / %u KB total\n",
                (unsigned)((FFat.totalBytes() - FFat.freeBytes()) / 1024),
                (unsigned)(FFat.totalBytes() / 1024));

  if (!sshInit(hostKeyFingerprint) || !session.allocBuffers() || !sftpInit()) {
    Serial.println("SSH initialization failed");
    fatalError = true;
    return;
  }

  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(false);
  startWiFi();
}

void loop() {
  updateLed();
  if (fatalError) {
    delay(10);
    return;
  }
  handleWiFi();
  reportTimeSync();
  if (wifiPhase == WIFI_PHASE_CONNECTED) handleSftp();
  delay(1);
}
