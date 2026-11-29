#include <WiFi.h>
#include <WebServer.h>
#include <FFat.h>
#include <esp_arduino_version.h>
#include <esp_sntp.h>
#include <time.h>
#include "config.h"
#include "SshServer.h"
#include "Sftp.h"
#include "Player.h"
#include "Buttons.h"

// ========== 状態 ==========
enum WifiPhase { WIFI_PHASE_CONNECTING, WIFI_PHASE_CONNECTED, WIFI_PHASE_FAILED };
WifiPhase wifiPhase = WIFI_PHASE_CONNECTING;
unsigned long wifiPhaseStartMs = 0;
bool fatalError = false;
bool serverStarted = false;
uint32_t lastLedColor = 0xFFFFFFFF;
unsigned long lastRequestMs = 0;                  // 最後にHTTPリクエストを処理した時刻
const unsigned long CLIENT_ACTIVE_MS = 3000;      // この間リクエストが無ければ「未接続」とみなす

WebServer server(HTTP_PORT);

bool sftpStarted = false;
String hostKeyFingerprint;
WiFiServer sftpServer(SFTP_PORT);
SshSession session;
bool wasActive = false;

// ========== IP・認証情報の設定ファイル ==========
IPAddress localIp = LOCAL_IP;  // 実行時のIP（既定はconfig.h）

// 現在の設定値を ipconfig.txt に書き出す
bool writeIpConfig() {
  File f = FFat.open(IPCONFIG_FILE, "w");
  if (!f) return false;
  f.print("# SFTP server settings (edit and reboot to apply)\r\n");
  f.print("IP=" + localIp.toString() + "\r\n");
  f.print("USER=" + sftpUser + "\r\n");
  f.print("PASSWORD=" + sftpPassword + "\r\n");
  f.close();
  return true;
}

// ipconfig.txt があれば読み込んで設定に反映し、無ければ初期値で作成する
void loadIpConfig() {
  if (!FFat.exists(IPCONFIG_FILE)) {
    Serial.printf("%s not found. Creating with default values\n", IPCONFIG_FILE);
    if (!writeIpConfig()) Serial.println("Failed to write ipconfig.txt");
    return;
  }
  File f = FFat.open(IPCONFIG_FILE, "r");
  if (!f) {
    Serial.println("Failed to open ipconfig.txt. Using default values");
    return;
  }
  while (f.available()) {
    String line = f.readStringUntil('\n');
    line.trim();
    int eq = line.indexOf('=');
    if (line.length() == 0 || line[0] == '#' || eq < 1) continue;  // 空行・コメント・不正行は無視
    String key = line.substring(0, eq);
    String val = line.substring(eq + 1);
    key.trim();
    key.toUpperCase();
    val.trim();
    if (key == "IP") {
      IPAddress ip;
      if (ip.fromString(val)) localIp = ip;
      else Serial.println("ipconfig.txt: invalid IP. Using default");
    } else if (key == "USER" && val.length() > 0) {
      sftpUser = val;
    } else if (key == "PASSWORD" && val.length() > 0) {
      sftpPassword = val;
    }
  }
  f.close();
  Serial.printf("Loaded %s (IP=%s, USER=%s)\n", IPCONFIG_FILE, localIp.toString().c_str(), sftpUser.c_str());
}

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

// 白色LED：再生中は点滅、WiFi接続中は点灯
void updateStatusLeds() {
  bool blinkOn = (millis() / LED_BLINK_INTERVAL_MS) % 2 == 0;
  digitalWrite(PLAY_LED_PIN, playerState == PLAYER_PLAYING && blinkOn ? STATUS_LED_ON : STATUS_LED_OFF);
  digitalWrite(WIFI_LED_PIN, WiFi.status() == WL_CONNECTED ? STATUS_LED_ON : STATUS_LED_OFF);
}

// 現在の状態に応じたLED表示を更新
void updateLed() {
  updateStatusLeds();
  if (fatalError || wifiPhase == WIFI_PHASE_FAILED) {
    blinkLed(255, 80, 0);  // オレンジ点滅：エラー
  } else if (wifiPhase == WIFI_PHASE_CONNECTING) {
    blinkLed(255, 0, 0);   // 赤点滅：WiFi接続中
  } else if (playerNasError()) {
    blinkLed(255, 0, 255);  // 紫点滅：NASに接続できず再試行中
  } else if (playerNasFallback()) {
    writeLed(255, 0, 255);  // 紫点灯：NASに接続できず playlist.txt で再生中
  } else if (session.active() || (lastRequestMs != 0 && millis() - lastRequestMs < CLIENT_ACTIVE_MS)) {
    blinkLed(0, 255, 0);   // 緑点滅：SFTPクライアント接続中、またはWebアクセス中
  } else {
    blinkLed(0, 0, 255);   // 青点滅：WiFi接続済み・クライアント未接続（SFTP/Web）
  }
}

// ========== 時刻同期（NTP） ==========
volatile bool timeSyncEvent = false;
bool ntpStarted = false;

// NTP同期完了時のコールバック（フラグのみ立てる）
void onTimeSync(struct timeval* tv) {
  timeSyncEvent = true;
}

// NTPを開始（タイムゾーンはJST）
void startNtp() {
  if (ntpStarted) return;
  ntpStarted = true;
  sntp_set_time_sync_notification_cb(onTimeSync);
  sntp_set_sync_interval(NTP_SYNC_INTERVAL_MS);
  configTzTime(NTP_TIMEZONE, NTP_SERVER1, NTP_SERVER2);
  Serial.printf("NTP started: %s, %s (sync every %lu min)\n", NTP_SERVER1, NTP_SERVER2,
                (unsigned long)(NTP_SYNC_INTERVAL_MS / 60000));
}

// 時刻同期されたらシリアルに現在時刻を出力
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

// 現在時刻を文字列にする（未同期なら空文字）
String currentTimeString() {
  struct tm t;
  if (!getLocalTime(&t, 0)) return "";
  char buf[24];
  strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &t);
  return String(buf);
}

// ========== FATFS（index.html） ==========
// /index.html の初期内容。ページ内のJavaScriptが /api/status から状態を取得して表示する
const char DEFAULT_INDEX_HTML[] PROGMEM = R"HTML(<!DOCTYPE html>
<html lang="ja">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>ESP32-S3 Player</title>
</head>
<body>
<h1>ESP32-S3 Music Player</h1>
<p>状態: <span id="state">-</span> (<span id="idx">-</span>/<span id="count">-</span>)</p>
<p>曲: <span id="url">-</span></p>
<p>形式: <span id="fmt">-</span></p>
<p>取得元: <span id="src">-</span> <span id="err"></span></p>
<p>
  <button onclick="api('/api/prev')">&#9198; 前</button>
  <button onclick="api('/api/pause')">&#9199; 再生/一時停止</button>
  <button onclick="api('/api/next')">&#9197; 次</button>
  <button onclick="api('/api/rescan')">&#128260; 再読み込み</button>
</p>
<p>音量: <input id="vol" type="range" min="0" max="100" oninput="api('/api/volume?v=' + this.value)"> <span id="volv">-</span></p>
<hr>
<p>時刻: <span id="time">-</span> / IP: <span id="ip">-</span> / RSSI: <span id="rssi">-</span> dBm / 稼働: <span id="up">-</span> s / 空きヒープ: <span id="heap">-</span></p>
<script>
const $ = id => document.getElementById(id);
let dragging = false;
$('vol').addEventListener('pointerdown', () => dragging = true);
$('vol').addEventListener('pointerup', () => dragging = false);
function show(d) {
  $('time').textContent = d.time || '(時刻未同期)';
  $('ip').textContent = d.ip;
  $('rssi').textContent = d.rssi;
  $('up').textContent = d.uptime_s;
  $('heap').textContent = d.free_heap;
  const p = d.player;
  $('state').textContent = p.state;
  $('idx').textContent = p.index;
  $('count').textContent = p.count;
  $('url').textContent = p.url || '(プレイリストが空です。/nas.txt か /playlist.txt をSFTPで更新してください)';
  $('src').textContent = p.source == 'nas' ? 'NAS' : 'playlist.txt';
  $('err').textContent = p.error;
  $('fmt').textContent = p.rate ? p.rate + ' Hz / ' + (p.channels == 1 ? 'モノラル' : 'ステレオ') : '-';
  if (!dragging) $('vol').value = p.volume;
  $('volv').textContent = p.volume;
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

// /index.html が無ければ初期内容で作成する
bool ensureIndexFile() {
  if (FFat.exists(INDEX_FILE)) return true;
  Serial.printf("%s not found. Creating with default content\n", INDEX_FILE);
  File f = FFat.open(INDEX_FILE, "w");
  if (!f) return false;
  size_t len = strlen_P(DEFAULT_INDEX_HTML);
  size_t written = f.write((const uint8_t*)DEFAULT_INDEX_HTML, len);
  f.close();
  return written == len;
}

// ========== Webサーバー ==========
// "/" と "/index.html" : FATFS上の index.html を返す
void handleRoot() {
  lastRequestMs = millis();
  File f = FFat.open(INDEX_FILE, "r");
  if (!f) {
    server.send(500, "text/plain; charset=utf-8", "index.html not found");
    return;
  }
  server.streamFile(f, "text/html; charset=utf-8");
  f.close();
}

// 状態をJSONで返す（プレイヤー情報を含む）
void sendStatus() {
  String json = "{\"ip\":\"" + WiFi.localIP().toString() + "\"";
  json += ",\"rssi\":" + String(WiFi.RSSI());
  json += ",\"uptime_s\":" + String(millis() / 1000);
  json += ",\"free_heap\":" + String(ESP.getFreeHeap());
  json += ",\"time\":\"" + currentTimeString() + "\",";
  json += playerStatusJson() + "}";
  server.send(200, "application/json", json);
}

// "/api/status" : JSONで状態を返す
void handleStatus() {
  lastRequestMs = millis();
  sendStatus();
}

// "/api/next" "/api/prev" "/api/pause" "/api/rescan" "/api/volume?v=0-100" : 操作して状態を返す
void handleRescan() { lastRequestMs = millis(); playerRescan(); sendStatus(); }
void handleNext() { lastRequestMs = millis(); playerNext(); sendStatus(); }
void handlePrev() { lastRequestMs = millis(); playerPrev(); sendStatus(); }
void handlePause() { lastRequestMs = millis(); playerTogglePause(); sendStatus(); }
void handleVolume() {
  lastRequestMs = millis();
  if (server.hasArg("v")) playerSetVolume(server.arg("v").toInt());
  sendStatus();
}

// 未定義のURL
void handleNotFound() {
  lastRequestMs = millis();
  server.send(404, "text/plain; charset=utf-8", "404 Not Found");
}

// Webサーバーを起動する
void startWebServer() {
  server.on("/", HTTP_GET, handleRoot);
  server.on("/index.html", HTTP_GET, handleRoot);
  server.on("/api/status", HTTP_GET, handleStatus);
  server.on("/api/next", HTTP_GET, handleNext);
  server.on("/api/prev", HTTP_GET, handlePrev);
  server.on("/api/pause", HTTP_GET, handlePause);
  server.on("/api/rescan", HTTP_GET, handleRescan);
  server.on("/api/volume", HTTP_GET, handleVolume);
  server.onNotFound(handleNotFound);
  server.begin();
  serverStarted = true;
  Serial.print("Web server started: http://");
  Serial.println(WiFi.localIP());
}

// ========== WiFi ==========
// 固定IPでWiFi接続を開始
void startWiFi() {
  Serial.print("Connecting to WiFi: ");
  Serial.println(WIFI_SSID);
  WiFi.disconnect();
  if (!WiFi.config(localIp, GATEWAY, SUBNET, PRIMARY_DNS, SECONDARY_DNS)) {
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
        startNtp();
        if (!serverStarted) startWebServer();
        if (!sftpStarted) {
          sftpServer.begin();
          sftpStarted = true;
          Serial.printf("SFTP server started on port %u (user: %s)\n", SFTP_PORT, sftpUser.c_str());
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
// SFTPクライアントの受付と受信データの処理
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
// 初期化：FATFS・設定ファイル・index.html・SSH・WiFi
void setup() {
  Serial.begin(SERIAL_BAUDRATE);
  writeLed(0, 0, 0);  // 初期状態：黒
  pinMode(PLAY_LED_PIN, OUTPUT);
  pinMode(WIFI_LED_PIN, OUTPUT);
  digitalWrite(PLAY_LED_PIN, STATUS_LED_OFF);
  digitalWrite(WIFI_LED_PIN, STATUS_LED_OFF);
  if (!buttonsInit()) Serial.println("Button initialization failed");
  delay(500);

  Serial.println();
  Serial.println("=== ESP32-S3 Music Player Start ===");

  if (!FFat.begin(true)) {
    Serial.println("FATFS mount failed");
    fatalError = true;
    return;
  }
  Serial.printf("FATFS: %u KB used / %u KB total\n",
                (unsigned)((FFat.totalBytes() - FFat.freeBytes()) / 1024),
                (unsigned)(FFat.totalBytes() / 1024));
  loadIpConfig();  // ipconfig.txt からIP・認証情報を設定

  if (!sshInit(hostKeyFingerprint) || !session.allocBuffers() || !sftpInit()) {
    Serial.println("SSH initialization failed");
    fatalError = true;
    return;
  }

  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(false);
  startWiFi();

  if (!ensureIndexFile()) {
    Serial.println("Failed to create index.html");
    fatalError = true;
    return;
  }
  if (!playerInit()) {
    Serial.println("Player initialization failed");
    fatalError = true;
    return;
  }
}

// メインループ
void loop() {
  updateLed();
  if (fatalError) {
    delay(10);
    return;
  }
  handleWiFi();
  reportTimeSync();
  playerPoll();
  if (serverStarted) server.handleClient();
  if (wifiPhase == WIFI_PHASE_CONNECTED) handleSftp();
  delay(1);
}
