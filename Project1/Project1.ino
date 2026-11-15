#include <WiFi.h>
#include <LittleFS.h>
#include <esp_arduino_version.h>
#include "config.h"
#include "TlsServer.h"

// ========== 状態 ==========
enum WifiPhase { WIFI_PHASE_CONNECTING, WIFI_PHASE_CONNECTED, WIFI_PHASE_FAILED };
WifiPhase wifiPhase = WIFI_PHASE_CONNECTING;
unsigned long wifiPhaseStartMs = 0;
bool fatalError = false;
bool serversStarted = false;
uint32_t lastLedColor = 0xFFFFFFFF;
String certFingerprint;

// ========== FTPS（暗黙的TLS） ==========
WiFiServer ftpServer(FTP_PORT);
WiFiServer dataServer(FTP_PASV_PORT);
TlsStream ctrl;
TlsStream data;
bool userAccepted = false;
bool loggedIn = false;
bool passiveRequested = false;
String cwd = "/";
String renameFrom = "";
String rxLine = "";
uint8_t transferBuffer[4096];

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
    blinkLed(255, 0, 0);  // 赤点滅：WiFi接続中
  } else if (ctrl.connected()) {
    blinkLed(0, 255, 0);  // 緑点滅：FTPクライアント接続中
  } else {
    blinkLed(0, 0, 255);  // 青点滅：WiFi接続済み・FTP未接続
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
        if (!serversStarted) {
          ftpServer.begin();
          dataServer.begin();
          serversStarted = true;
          Serial.printf("FTPS (implicit TLS) server started on port %u (passive data port %u)\n", FTP_PORT, FTP_PASV_PORT);
          Serial.print("Certificate SHA-256: ");
          Serial.println(certFingerprint);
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
        closeSession();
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

// ========== パス操作 ==========
String normalizePath(const String& path) {
  String out = "";
  int i = 0;
  int n = path.length();
  while (i <= n) {
    int j = path.indexOf('/', i);
    if (j < 0) j = n;
    String seg = path.substring(i, j);
    if (seg == "..") {
      int k = out.lastIndexOf('/');
      out = (k > 0) ? out.substring(0, k) : "";
    } else if (seg.length() > 0 && seg != ".") {
      out += "/" + seg;
    }
    i = j + 1;
  }
  return out.length() > 0 ? out : "/";
}

String resolvePath(const String& arg) {
  if (arg.length() == 0) return cwd;
  if (arg.startsWith("/")) return normalizePath(arg);
  return normalizePath(cwd + "/" + arg);
}

String baseName(const char* name) {
  String s(name);
  int k = s.lastIndexOf('/');
  return (k < 0) ? s : s.substring(k + 1);
}

bool isDirectory(const String& path) {
  if (path == "/") return true;
  if (!LittleFS.exists(path)) return false;
  File f = LittleFS.open(path);
  bool dir = f && f.isDirectory();
  if (f) f.close();
  return dir;
}

// ========== FTPセッション ==========
void reply(int code, const String& message) {
  ctrl.print(String(code) + " " + message + "\r\n");
}

void resetSession() {
  userAccepted = false;
  loggedIn = false;
  passiveRequested = false;
  cwd = "/";
  renameFrom = "";
  rxLine = "";
}

void closeSession() {
  data.stop();
  if (ctrl.connected()) Serial.println("FTP client disconnected");
  ctrl.stop();
  resetSession();
}

bool openDataConnection() {
  if (!passiveRequested) return false;
  passiveRequested = false;

  unsigned long start = millis();
  while (millis() - start < FTP_DATA_CONNECT_TIMEOUT_MS) {
    if (dataServer.hasClient()) {
      return data.accept(dataServer.accept(), TLS_HANDSHAKE_TIMEOUT_MS);
    }
    delay(5);
  }
  return false;
}

void handleFtp() {
  if (ftpServer.hasClient()) {
    WiFiClient incoming = ftpServer.accept();
    if (ctrl.connected()) {
      incoming.stop();  // TLS確立前は平文の拒否応答を送れないため、そのまま切断する
    } else if (ctrl.accept(incoming, TLS_HANDSHAKE_TIMEOUT_MS)) {
      resetSession();
      Serial.print("FTP client connected: ");
      Serial.println(incoming.remoteIP());
      reply(220, "Welcome to ESP32-S3 FTPS Server");
    }
  }

  if (!ctrl.connected()) return;

  uint8_t buf[128];
  while (ctrl.connected()) {
    int n = ctrl.read(buf, sizeof(buf));
    if (n < 0) {
      closeSession();
      return;
    }
    if (n == 0) break;
    for (int i = 0; i < n && ctrl.connected(); i++) {
      char c = (char)buf[i];
      if (c == '\n') {
        rxLine.trim();
        String line = rxLine;
        rxLine = "";
        if (line.length() > 0) processCommand(line);
      } else if (c != '\r' && rxLine.length() < 512) {
        rxLine += c;
      }
    }
  }
}

// ========== FTPコマンド ==========
void cmdCwd(const String& arg) {
  String path = resolvePath(arg);
  if (isDirectory(path)) {
    cwd = path;
    reply(250, "Directory changed to " + path);
  } else {
    reply(550, "Directory not found");
  }
}

void cmdPasv(bool extended) {
  data.stop();
  while (dataServer.hasClient()) dataServer.accept().stop();
  passiveRequested = true;

  if (extended) {
    reply(229, "Entering Extended Passive Mode (|||" + String(FTP_PASV_PORT) + "|)");
  } else {
    IPAddress ip = WiFi.localIP();
    reply(227, "Entering Passive Mode (" +
                   String(ip[0]) + "," + String(ip[1]) + "," + String(ip[2]) + "," + String(ip[3]) + "," +
                   String(FTP_PASV_PORT >> 8) + "," + String(FTP_PASV_PORT & 0xFF) + ")");
  }
}

void cmdList(const String& arg, bool namesOnly) {
  String target = arg;
  if (target.startsWith("-")) {
    int sp = target.indexOf(' ');
    target = (sp < 0) ? "" : target.substring(sp + 1);
    target.trim();
  }
  String path = resolvePath(target);
  if (!isDirectory(path)) {
    reply(550, "Directory not found");
    return;
  }
  reply(150, "Opening data connection for directory listing");
  if (!openDataConnection()) {
    reply(425, "Can't open data connection (use PASV)");
    return;
  }

  File dir = LittleFS.open(path);
  File f = dir.openNextFile();
  while (f) {
    String name = baseName(f.name());
    if (namesOnly) {
      data.print(name + "\r\n");
    } else {
      String entry = f.isDirectory() ? "drwxr-xr-x" : "-rw-r--r--";
      entry += " 1 owner group " + String((unsigned long)f.size()) + " Jan  1 00:00 " + name + "\r\n";
      data.print(entry);
    }
    f.close();
    f = dir.openNextFile();
  }
  dir.close();
  data.stop();
  reply(226, "Transfer complete");
}

void cmdRetr(const String& arg) {
  String path = resolvePath(arg);
  if (arg.length() == 0 || !LittleFS.exists(path) || isDirectory(path)) {
    reply(550, "File not found");
    return;
  }
  File f = LittleFS.open(path, FILE_READ);
  if (!f) {
    reply(550, "Cannot open file");
    return;
  }
  reply(150, "Opening data connection for " + arg + " (" + String((unsigned long)f.size()) + " bytes)");
  if (!openDataConnection()) {
    f.close();
    reply(425, "Can't open data connection (use PASV)");
    return;
  }

  bool ok = true;
  size_t total = 0;
  while (f.available()) {
    size_t n = f.read(transferBuffer, sizeof(transferBuffer));
    if (n == 0) break;
    if (data.write(transferBuffer, n, FTP_DATA_IDLE_TIMEOUT_MS) != n) {
      ok = false;
      break;
    }
    total += n;
  }
  f.close();
  data.stop();

  if (ok) {
    Serial.printf("Sent %s (%u bytes)\n", path.c_str(), (unsigned)total);
    reply(226, "Transfer complete");
  } else {
    reply(426, "Transfer aborted");
  }
}

void cmdStor(const String& arg) {
  if (arg.length() == 0) {
    reply(501, "Filename required");
    return;
  }
  String path = resolvePath(arg);
  if (isDirectory(path)) {
    reply(550, "Is a directory");
    return;
  }
  File f = LittleFS.open(path, FILE_WRITE);
  if (!f) {
    reply(550, "Cannot create file");
    return;
  }
  reply(150, "Ready to receive " + arg);
  if (!openDataConnection()) {
    f.close();
    LittleFS.remove(path);
    reply(425, "Can't open data connection (use PASV)");
    return;
  }

  bool ok = true;
  size_t total = 0;
  unsigned long lastRecvMs = millis();
  while (true) {
    int n = data.read(transferBuffer, sizeof(transferBuffer));
    if (n > 0) {
      if (f.write(transferBuffer, n) != (size_t)n) {
        ok = false;  // 容量不足など
        break;
      }
      total += n;
      lastRecvMs = millis();
    } else if (n < 0) {
      break;  // クライアントが切断＝転送終了
    } else if (millis() - lastRecvMs > FTP_DATA_IDLE_TIMEOUT_MS) {
      ok = false;
      break;
    } else {
      delay(1);
    }
  }
  f.close();
  data.stop();

  if (ok) {
    Serial.printf("Received %s (%u bytes)\n", path.c_str(), (unsigned)total);
    reply(226, "Transfer complete");
  } else {
    LittleFS.remove(path);
    reply(451, "Transfer failed (storage full or timeout)");
  }
}

void processCommand(const String& line) {
  int sp = line.indexOf(' ');
  String cmd = (sp < 0) ? line : line.substring(0, sp);
  String arg = (sp < 0) ? "" : line.substring(sp + 1);
  cmd.toUpperCase();
  arg.trim();

  Serial.print("> ");
  Serial.println(cmd == "PASS" ? "PASS ****" : line);

  // ログイン不要なコマンド
  if (cmd == "USER") {
    userAccepted = (arg == FTP_USER);
    loggedIn = false;
    reply(331, "Password required");
    return;
  }
  if (cmd == "PASS") {
    if (userAccepted && arg == FTP_PASSWORD) {
      loggedIn = true;
      reply(230, "Login successful");
    } else {
      reply(530, "Login incorrect");
    }
    return;
  }
  if (cmd == "QUIT") {
    reply(221, "Goodbye");
    closeSession();
    return;
  }
  if (cmd == "SYST") { reply(215, "UNIX Type: L8"); return; }
  if (cmd == "NOOP") { reply(200, "OK"); return; }
  if (cmd == "OPTS") { reply(200, "OK"); return; }
  if (cmd == "AUTH") { reply(534, "Already using TLS (implicit FTPS)"); return; }
  if (cmd == "PBSZ") { reply(200, "PBSZ=0"); return; }
  if (cmd == "PROT") {
    if (arg.equalsIgnoreCase("P")) reply(200, "Data channel protection level set to Private");
    else reply(534, "Only protection level P is supported");
    return;
  }
  if (cmd == "FEAT") {
    ctrl.print("211-Features:\r\n SIZE\r\n UTF8\r\n PASV\r\n EPSV\r\n PBSZ\r\n PROT\r\n211 End\r\n");
    return;
  }

  if (!loggedIn) {
    reply(530, "Please login with USER and PASS");
    return;
  }

  // ログイン後のコマンド
  if (cmd == "PWD" || cmd == "XPWD") {
    reply(257, "\"" + cwd + "\" is the current directory");
  } else if (cmd == "CWD" || cmd == "XCWD") {
    cmdCwd(arg);
  } else if (cmd == "CDUP" || cmd == "XCUP") {
    cmdCwd("..");
  } else if (cmd == "TYPE") {
    if (arg.startsWith("A") || arg.startsWith("I")) reply(200, "Type set to " + arg);
    else reply(504, "Unsupported type");
  } else if (cmd == "PASV") {
    cmdPasv(false);
  } else if (cmd == "EPSV") {
    cmdPasv(true);
  } else if (cmd == "PORT" || cmd == "EPRT") {
    reply(502, "Active mode not supported, use passive mode");
  } else if (cmd == "LIST") {
    cmdList(arg, false);
  } else if (cmd == "NLST") {
    cmdList(arg, true);
  } else if (cmd == "RETR") {
    cmdRetr(arg);
  } else if (cmd == "STOR") {
    cmdStor(arg);
  } else if (cmd == "DELE") {
    String path = resolvePath(arg);
    if (!isDirectory(path) && LittleFS.remove(path)) reply(250, "File deleted");
    else reply(550, "Delete failed");
  } else if (cmd == "MKD" || cmd == "XMKD") {
    String path = resolvePath(arg);
    if (LittleFS.mkdir(path)) reply(257, "\"" + path + "\" created");
    else reply(550, "Create directory failed");
  } else if (cmd == "RMD" || cmd == "XRMD") {
    String path = resolvePath(arg);
    if (path != "/" && LittleFS.rmdir(path)) reply(250, "Directory removed");
    else reply(550, "Remove directory failed (not empty?)");
  } else if (cmd == "RNFR") {
    String path = resolvePath(arg);
    if (LittleFS.exists(path)) {
      renameFrom = path;
      reply(350, "Ready for RNTO");
    } else {
      reply(550, "File not found");
    }
  } else if (cmd == "RNTO") {
    if (renameFrom.length() == 0) {
      reply(503, "RNFR required first");
    } else {
      if (LittleFS.rename(renameFrom, resolvePath(arg))) reply(250, "Rename successful");
      else reply(550, "Rename failed");
      renameFrom = "";
    }
  } else if (cmd == "SIZE") {
    String path = resolvePath(arg);
    if (LittleFS.exists(path) && !isDirectory(path)) {
      File f = LittleFS.open(path, FILE_READ);
      reply(213, String((unsigned long)f.size()));
      f.close();
    } else {
      reply(550, "File not found");
    }
  } else {
    reply(502, "Command not implemented");
  }
}

// ========== メイン ==========
void setup() {
  Serial.begin(SERIAL_BAUDRATE);
  writeLed(0, 0, 0);
  delay(500);

  Serial.println();
  Serial.println("=== ESP32-S3 FTPS Server Start ===");
  Serial.printf("Flash: %u MB, PSRAM: %u MB\n",
                (unsigned)(ESP.getFlashChipSize() / (1024 * 1024)),
                (unsigned)(ESP.getPsramSize() / (1024 * 1024)));

  if (!LittleFS.begin(true)) {
    Serial.println("LittleFS mount failed");
    fatalError = true;
    return;
  }
  Serial.printf("LittleFS: %u KB used / %u KB total\n",
                (unsigned)(LittleFS.usedBytes() / 1024),
                (unsigned)(LittleFS.totalBytes() / 1024));

  if (!tlsInit(certFingerprint)) {
    Serial.println("TLS initialization failed");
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
  if (wifiPhase == WIFI_PHASE_CONNECTED) handleFtp();
  delay(1);
}
