// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#include <WiFi.h>
#include <WebServer.h>
#include <FFat.h>
#include <esp_arduino_version.h>
#include <esp_sntp.h>
#include <esp_task_wdt.h>
#include <time.h>
#include "config.h"
#include "SshServer.h"
#include "Sftp.h"
#include "Player.h"
#include "Display.h"
#include "BtVolume.h"
#include "Buttons.h"
#include "Sleep.h"
#include "BootLog.h"
#include "DiskTool.h"
#include "IndexHtml.h"

// ========== 監視 ==========
const uint32_t TASK_WDT_TIMEOUT_MS = 20000;  // CPU0 のアイドルタスクがこの時間動けなければ、再起動する（コアの初期値は 5秒）

// タスクウォッチドッグの監視時間を延ばす。監視するのは、コアの初期設定と同じ CPU0 のアイドルタスクで、時間切れなら再起動する
static void extendTaskWatchdog() {
  esp_task_wdt_config_t config = {};
  config.timeout_ms = TASK_WDT_TIMEOUT_MS;
  config.idle_core_mask = 1 << 0;
  config.trigger_panic = true;
  const esp_err_t err = esp_task_wdt_reconfigure(&config);
  if (err != ESP_OK) Serial.printf("Task watchdog reconfigure failed (%d)\n", (int)err);
}

// ========== 状態 ==========
enum WifiPhase { WIFI_PHASE_CONNECTING, WIFI_PHASE_CONNECTED, WIFI_PHASE_FAILED };
WifiPhase wifiPhase = WIFI_PHASE_CONNECTING;
unsigned long wifiPhaseStartMs = 0;
bool fatalError = false;
bool serverStarted = false;

WebServer server(HTTP_PORT);

bool sftpStarted = false;
String hostKeyFingerprint;
WiFiServer sftpServer(SFTP_PORT);
SshSession sessions[SFTP_MAX_SESSIONS];
bool wasActive[SFTP_MAX_SESSIONS] = {};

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

// ========== 状態表示 ==========
// 画面に通信状態を渡し、本体の緑色LEDをWiFi未接続の間だけ点灯する
void updateStatus() {
  NetState net = fatalError ? NET_FATAL
                 : wifiPhase == WIFI_PHASE_CONNECTED ? NET_CONNECTED
                 : wifiPhase == WIFI_PHASE_FAILED ? NET_FAILED
                 : NET_CONNECTING;
  displaySetStatus(net);
  digitalWrite(WIFI_LED_PIN, WiFi.status() == WL_CONNECTED ? LOW : HIGH);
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
  json += ",\"time\":\"" + currentTimeString() + "\"";
  int mv = batteryCachedMv();  // 0 は未測定
  json += ",\"battery_mv\":" + String(mv);
  json += ",\"battery_pct\":" + String(mv > 0 ? batteryPercent(mv) : -1);
  json += ",\"battery_blocks\":" + String(mv > 0 ? batteryBlocks(mv) : 0);
  json += ",\"battery_low\":" + String(BATTERY_LOW_PERCENT);
  json += ",\"battery_warn\":" + String(BATTERY_WARN_PERCENT);
  json += ",\"display_mode\":" + String((int)displayMode) + ",";
  json += playerStatusJson() + "}";
  server.send(200, "application/json", json);
}

// "/api/status" : JSONで状態を返す
void handleStatus() {
  sendStatus();
}

// "/api/diag" : 診断画面と同じ内容をJSONで返す（CPUの負荷と計算時間は、画面のタスクが測った値を読むだけ）
void handleDiag() {
  char datetime[24];
  diagDatetime(datetime, sizeof(datetime));
  const int mv = batteryCachedMv();  // 0 は未測定
  const uint32_t totalKb = FFat.totalBytes() / 1024;
  String json = "{\"cpu\":[" + String((int)diagCpu[0]) + "," + String((int)diagCpu[1]) + "]";
  json += ",\"bt_cpu\":[" + String(diagBtCpuLoad(0)) + "," + String(diagBtCpuLoad(1)) + "]";  // 子機。不明は -1
  json += ",\"battery_mv\":" + String(mv);
  json += ",\"battery_pct\":" + String(mv > 0 ? batteryPercent(mv) : -1);
  json += ",\"battery_low\":" + String(BATTERY_LOW_PERCENT);
  json += ",\"battery_warn\":" + String(BATTERY_WARN_PERCENT);
  json += ",\"boot\":\"" + String(bootReasonName()) + "\"";
  json += ",\"rssi\":" + String(WiFi.RSSI());
  json += ",\"kbps\":" + String((unsigned long)playerBitrate);
  json += ",\"rate\":" + String((unsigned long)playerRate);
  json += ",\"fatfs_used_kb\":" + String((unsigned long)(totalKb - FFat.freeBytes() / 1024));
  json += ",\"fatfs_total_kb\":" + String((unsigned long)totalKb);
  json += ",\"datetime\":\"" + String(datetime) + "\"";
  json += ",\"free_heap\":" + String(ESP.getFreeHeap());  // 内部RAMの空き
  json += ",\"spectrum_us\":" + String((unsigned long)diagSpectrumUs);
  json += ",\"spectrum_load\":" + String(diagSpectrumLoad / 10.0f, 1) + "}";
  server.send(200, "application/json", json);
}

// "/api/next" "/api/prev" "/api/pause" "/api/rescan" "/api/volume?v=0-100" : 操作して状態を返す
void handleRescan() { displayUserActivity(); playerRescan(); sendStatus(); }
// Bluetooth 入力モード中の次の曲/前の曲は、スマートフォンの曲送り（未接続なら何もしない）
void handleNext() { displayUserActivity(); if (playerBtMode()) btRequestSkip(1); else playerNext(); sendStatus(); }
void handlePrev() { displayUserActivity(); if (playerBtMode()) btRequestSkip(-1); else playerPrev(); sendStatus(); }
void handlePause() { displayUserActivity(); playerTogglePause(); sendStatus(); }
// "/api/folders" : フォルダー一覧、"/api/folder?i=N" "/api/prevfolder" "/api/nextfolder" : フォルダー移動
void handleFolders() { server.send(200, "application/json", playerFoldersJson()); }
void handlePrevFolder() { displayUserActivity(); playerStepFolder(-1); sendStatus(); }
void handleNextFolder() { displayUserActivity(); playerStepFolder(1); sendStatus(); }
void handleFolder() {
  displayUserActivity();
  if (server.hasArg("i")) playerSelectFolder(server.arg("i").toInt());
  sendStatus();
}
// "/api/tracks?f=N" : フォルダー N の曲名の一覧、"/api/track?i=N" : プレイリスト内の位置 N の曲を再生
void handleTracks() {
  int folder = server.hasArg("f") ? server.arg("f").toInt() : -1;
  server.send(200, "application/json", playerTracksJson(folder));
}
void handleTrack() {
  displayUserActivity();
  if (server.hasArg("i")) playerSelectTrack(server.arg("i").toInt());
  sendStatus();
}
// "/api/seek?ms=N&t=ID" : 再生中の曲（状態の track_id が ID）の N ミリ秒の位置へ移る
void handleSeek() {
  displayUserActivity();
  if (server.hasArg("ms") && server.hasArg("t")) playerSeek(server.arg("ms").toInt(), strtoul(server.arg("t").c_str(), nullptr, 10));
  sendStatus();
}
// "/api/mode" : 再生モードを次へ、"/api/mode?v=0-3" : 指定（0:通常 1:フォルダーリピート 2:フォルダーランダム 3:1曲リピート）
void handleMode() {
  displayUserActivity();
  playerSetMode(server.hasArg("v") ? server.arg("v").toInt() : -1);
  sendStatus();
}
// "/api/display" : AMOLED画面の表示モードを次へ、"/api/display?v=1-4" : 指定（1:スペクトラム 2:VUメーター 3:時刻 4:スクリーンセーバー）
void handleDisplayMode() {
  displayUserActivity();
  displaySetMode(server.hasArg("v") ? server.arg("v").toInt() : -1);
  sendStatus();
}
void handleVolume() {
  displayAdjustActivity();  // 自動表示のスクリーンセーバーは閉じない
  if (server.hasArg("v")) playerSetVolume(server.arg("v").toInt());
  sendStatus();
}

// 未定義のURL
void handleNotFound() {
  server.send(404, "text/plain; charset=utf-8", "404 Not Found");
}

// ---------- アクセスの確認 ----------
// 操作の API は、Web画面が付けるヘッダーがあるときだけ受け付ける。他のサイトのページは、確認なしにこのヘッダーを
// 付けて送れない（ブラウザが事前の確認を行い、このサーバーは許可を返さないため）ので、勝手な操作を防げる
static const char* const CONTROL_HEADER = "X-Player";

// Host が本体のIPアドレスでなければ断る（別の名前で本体にアクセスさせる手口の対策）
static bool checkHost() {
  const String host = server.hostHeader();
  const String ip = WiFi.localIP().toString();
  if (host == ip || host == ip + ":" + String(HTTP_PORT)) return true;
  server.send(403, "text/plain; charset=utf-8", "403 Forbidden: open this page with the IP address");
  return false;
}

// 画面と状態の取得
static void onRead(const char* path, void (*handler)()) {
  server.on(path, HTTP_GET, [handler]() {
    if (checkHost()) handler();
  });
}

// 再生などの操作
static void onControl(const char* path, void (*handler)()) {
  server.on(path, HTTP_GET, [handler]() {
    if (!checkHost()) return;
    if (server.header(CONTROL_HEADER) != "1") {
      server.send(403, "text/plain; charset=utf-8", "403 Forbidden: X-Player header is required");
      return;
    }
    handler();
  });
}

// Webサーバーを起動する
void startWebServer() {
  static const char* headers[] = { CONTROL_HEADER };
  server.collectHeaders(headers, 1);
  onRead("/", handleRoot);
  onRead("/index.html", handleRoot);
  onRead("/api/status", handleStatus);
  onRead("/api/diag", handleDiag);
  onRead("/api/folders", handleFolders);
  onRead("/api/tracks", handleTracks);
  onControl("/api/next", handleNext);
  onControl("/api/prev", handlePrev);
  onControl("/api/pause", handlePause);
  onControl("/api/rescan", handleRescan);
  onControl("/api/folder", handleFolder);
  onControl("/api/mode", handleMode);
  onControl("/api/display", handleDisplayMode);
  onControl("/api/track", handleTrack);
  onControl("/api/prevfolder", handlePrevFolder);
  onControl("/api/nextfolder", handleNextFolder);
  onControl("/api/volume", handleVolume);
  onControl("/api/seek", handleSeek);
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
        closeSftpSessions();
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
// SFTPの接続をすべて閉じる（開いているファイルも閉じる）
void closeSftpSessions() {
  for (int i = 0; i < SFTP_MAX_SESSIONS; i++) {
    if (!wasActive[i] && !sessions[i].active()) continue;
    sessions[i].end();
    sftpReset(i);
    wasActive[i] = false;
  }
}

// SFTPクライアントの受付と受信データの処理
void handleSftp() {
  if (sftpServer.hasClient()) {
    WiFiClient incoming = sftpServer.accept();
    int slot = -1;
    for (int i = 0; i < SFTP_MAX_SESSIONS && slot < 0; i++) {
      if (!sessions[i].active()) slot = i;
    }
    if (slot < 0) {
      Serial.println("SSH client rejected: too many connections");
      incoming.stop();
    } else {
      sftpReset(slot);
      Serial.printf("SSH client connected (%d): ", slot + 1);
      Serial.println(incoming.remoteIP());
      sessions[slot].begin(incoming);
    }
  }

  for (int i = 0; i < SFTP_MAX_SESSIONS; i++) {
    if (sessions[i].active()) {
      wasActive[i] = true;
      sessions[i].poll();
      if (sessions[i].active()) sftpPump(sessions[i], i);
    }
    if (!sessions[i].active() && wasActive[i]) {
      wasActive[i] = false;
      sftpReset(i);
      Serial.printf("SSH client disconnected (%d)\n", i + 1);
    }
  }
}

// ========== シリアルのコマンド ==========
// 届いている文字だけを読み（待たない）、1行そろったら実行する。改行は CR、LF、CRLF のどれでもよい。
//   df    FATFS の容量とファイルの一覧を出す
void handleSerial() {
  static char line[16];
  static size_t length = 0;  // line より長い行は、改行まで読み捨てる
  while (Serial.available() > 0) {
    const char c = (char)Serial.read();
    if (c != '\n' && c != '\r') {
      if (length < sizeof(line)) line[length] = c;
      if (length <= sizeof(line)) length++;
      continue;
    }
    String command = length <= sizeof(line) ? String(line, length) : String();
    length = 0;
    command.trim();
    if (command == "df") printDiskUsage();
    else if (command.length() > 0) Serial.println("Unknown command. Available: df");
  }
}

// ========== メイン ==========
// 初期化：FATFS・設定ファイル・index.html・SSH・WiFi
void setup() {
  Serial.begin(SERIAL_BAUDRATE);
  extendTaskWatchdog();
  pinMode(WIFI_LED_PIN, OUTPUT);
  digitalWrite(WIFI_LED_PIN, HIGH);  // 起動時から点灯し、WiFiに接続できたら消す
  // スリープから復帰すると時刻は残っているがタイムゾーンは消えているので、NTPを始める前に設定する（無いとUTCで表示される）
  setenv("TZ", NTP_TIMEZONE, 1);
  tzset();
  playerRestoreAfterSleep();  // 画面の起動前に戻す（起動直後に音量バーが出ないように）。Bluetooth 入力モードは電源の入れ直しでも戻る
  btVolumeInit();  // 受信係のESP32との通信。Bluetooth 入力モードなら起こすので、初期化に失敗しても通るように最初に行う
  bool fsOk = FFat.begin(true);
  if (fsOk) displayLoadConfig();  // DisplayConfig.txt（表示モード・明るさ）は、画面を起動する前に読む
  if (fsOk) btFwInit();  // 受信係のファーム置き場（/BACKUP/esp32fw）を用意する。更新は、受信係を確認した後で行う
  if (!displayInit()) Serial.println("Display initialization failed");
  if (fsOk) titleFontInit();  // 曲名の日本語フォント（あれば）を、裏で PSRAM に読み込む
  if (!buttonsInit()) Serial.println("Button initialization failed");
  delay(500);

  Serial.println();
  Serial.println("=== T-Display-S3 AMOLED Music Player Start ===");

  if (!fsOk) {
    Serial.println("FATFS mount failed");
    fatalError = true;
    return;
  }
  Serial.printf("FATFS: %u KB used / %u KB total\n",
                (unsigned)((FFat.totalBytes() - FFat.freeBytes()) / 1024),
                (unsigned)(FFat.totalBytes() / 1024));
  loadIpConfig();  // ipconfig.txt からIP・認証情報を設定

  bool sshOk = sshInit(hostKeyFingerprint) && sftpInit();
  for (int i = 0; sshOk && i < SFTP_MAX_SESSIONS; i++) sshOk = sessions[i].allocBuffers();
  if (!sshOk) {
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
  const bool lowBattery = batteryNeedsSleep();
  const bool silent = !fatalError && silenceNeedsSleep();  // エラーの表示中は、自動では寝ない
  if (buttonSleepRequested || lowBattery || silent) {
    audioOutMute();  // 以降の処理で音が途切れないように、最初に音をフェードアウトする
    displayLowBattery = lowBattery;
    closeSftpSessions();  // SFTPの接続中なら、開いているファイルを閉じる
    bootLogSleep(lowBattery ? "LowBattery" : buttonSleepRequested ? "Manual" : "Silence");  // 寝た理由を記録する
    enterSleep();
  }
  updateStatus();
  btPowerPoll();  // 受信係のESP32に、Bluetooth 入力モードかどうかを知らせる（モードなら起こす）
  transferPausePoll(displayDiag == 2);  // 転送のために止めた再生を、転送の後で再開する（バッテリー診断画面は、閉じてから）
  handleSerial();
  if (fatalError) {
    delay(10);
    return;
  }
  handleWiFi();
  reportTimeSync();
  bootLogWrite();
  playerPoll();
  btVolumePoll();
  if (serverStarted) server.handleClient();
  if (wifiPhase == WIFI_PHASE_CONNECTED) handleSftp();
  delay(1);
}
