#include <WiFi.h>
#include <LittleFS.h>
#include <esp_arduino_version.h>
#include <esp_sntp.h>
#include <time.h>
#include <utime.h>
#include <map>
#include "config.h"

#define LITTLEFS_MOUNT_POINT "/littlefs"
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

// ========== 日時変換 ==========
const char* MONTH_NAMES[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};

// UTCの年月日時分秒からエポック秒へ変換（暦アルゴリズム）
time_t utcToEpoch(int y, int mo, int d, int h, int mi, int s) {
  y -= mo <= 2;
  long era = (y >= 0 ? y : y - 399) / 400;
  long yoe = y - era * 400;
  long doy = (153 * (mo + (mo > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  long days = era * 146097 + doe - 719468;
  return (time_t)(days * 86400L + h * 3600L + mi * 60L + s);
}

String formatUtc14(time_t t) {
  struct tm tmv;
  gmtime_r(&t, &tmv);
  char buf[16];
  strftime(buf, sizeof(buf), "%Y%m%d%H%M%S", &tmv);
  return String(buf);
}

// LIST用の日時（ls -l形式）。半年以内は「Mon dd HH:MM」、それ以外は「Mon dd  YYYY」
String formatListDate(time_t t) {
  struct tm tmv;
  localtime_r(&t, &tmv);
  time_t now = time(nullptr);
  char buf[24];
  bool recent = now > 1000000000L && t <= now + 86400L && (now - t) < 15552000L;
  if (recent) snprintf(buf, sizeof(buf), "%s %2d %02d:%02d", MONTH_NAMES[tmv.tm_mon], tmv.tm_mday, tmv.tm_hour, tmv.tm_min);
  else snprintf(buf, sizeof(buf), "%s %2d  %04d", MONTH_NAMES[tmv.tm_mon], tmv.tm_mday, tmv.tm_year + 1900);
  return String(buf);
}

// ========== パーミッション ==========
// LittleFSにはパーミッションが無いため、既定値と異なるモードだけを /.perms に保存する。
// 判定は所有者ビット（r=0400 / w=0200 / x=0100）のみ。
const char* PERM_FILE = "/.perms";
const uint16_t DEFAULT_FILE_MODE = 0644;
const uint16_t DEFAULT_DIR_MODE = 0755;
std::map<String, uint16_t> permMap;

String parentOf(const String& path) {
  int k = path.lastIndexOf('/');
  return (k <= 0) ? String("/") : path.substring(0, k);
}

String childPath(const String& dir, const String& name) {
  return (dir == "/") ? "/" + name : dir + "/" + name;
}

uint16_t getMode(const String& path, bool isDir) {
  auto it = permMap.find(path);
  if (it != permMap.end()) return it->second;
  return isDir ? DEFAULT_DIR_MODE : DEFAULT_FILE_MODE;
}

String modeString(uint16_t m, bool isDir) {
  String s = isDir ? "d" : "-";
  const char* rwx = "rwxrwxrwx";
  for (int i = 0; i < 9; i++) s += (m & (0400 >> i)) ? rwx[i] : '-';
  return s;
}

void savePerms() {
  File f = LittleFS.open(PERM_FILE, FILE_WRITE);
  if (!f) return;
  for (auto& kv : permMap) f.print(String(kv.second, OCT) + " " + kv.first + "\n");
  f.close();
}

void loadPerms() {
  permMap.clear();
  if (!LittleFS.exists(PERM_FILE)) return;
  File f = LittleFS.open(PERM_FILE, FILE_READ);
  if (!f) return;
  while (f.available()) {
    String line = f.readStringUntil('\n');
    line.trim();
    int sp = line.indexOf(' ');
    if (sp < 1) continue;
    permMap[line.substring(sp + 1)] = (uint16_t)strtol(line.substring(0, sp).c_str(), nullptr, 8);
  }
  f.close();
}

void setMode(const String& path, uint16_t mode, bool isDir) {
  mode &= 0777;
  if (mode == (isDir ? DEFAULT_DIR_MODE : DEFAULT_FILE_MODE)) permMap.erase(path);
  else permMap[path] = mode;
  savePerms();
}

void forgetPerms(const String& path) {
  bool changed = permMap.erase(path) > 0;
  String prefix = path + "/";
  for (auto it = permMap.begin(); it != permMap.end();) {
    if (it->first.startsWith(prefix)) {
      it = permMap.erase(it);
      changed = true;
    } else {
      ++it;
    }
  }
  if (changed) savePerms();
}

void movePerms(const String& from, const String& to) {
  std::map<String, uint16_t> moved;
  String prefix = from + "/";
  for (auto it = permMap.begin(); it != permMap.end();) {
    if (it->first == from) {
      moved[to] = it->second;
      it = permMap.erase(it);
    } else if (it->first.startsWith(prefix)) {
      moved[to + "/" + it->first.substring(prefix.length())] = it->second;
      it = permMap.erase(it);
    } else {
      ++it;
    }
  }
  if (moved.empty()) return;
  for (auto& kv : moved) permMap[kv.first] = kv.second;
  savePerms();
}

// ========== 更新日時の設定 ==========
void setMtime(const String& path, time_t t) {
  struct utimbuf times = {t, t};
  utime((String(LITTLEFS_MOUNT_POINT) + path).c_str(), &times);
}

// フォルダ内の増減があったとき、通常のファイルシステムと同様にフォルダの更新日時を現在時刻にする
void touchDir(const String& dir) {
  setMtime(dir, time(nullptr));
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
    if (!(getMode(path, true) & 0100)) {
      reply(550, "Permission denied");
      return;
    }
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
  if (!(getMode(path, true) & 0400)) {
    reply(550, "Permission denied");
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
    bool isDir = f.isDirectory();
    if (childPath(path, name) == PERM_FILE) {
      // 内部管理ファイルは見せない
    } else if (namesOnly) {
      data.print(name + "\r\n");
    } else {
      String entry = modeString(getMode(childPath(path, name), isDir), isDir);
      entry += " 1 " + String(FTP_USER) + " " + String(FTP_USER) + " " + String((unsigned long)f.size()) + " " +
               formatListDate(f.getLastWrite()) + " " + name + "\r\n";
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
  if (!(getMode(path, false) & 0400)) {
    reply(550, "Permission denied");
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
  bool existed = LittleFS.exists(path);
  bool allowed = existed ? (getMode(path, false) & 0200) : (getMode(parentOf(path), true) & 0200);
  if (!allowed) {
    reply(550, "Permission denied");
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
    if (!existed) touchDir(parentOf(path));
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
    ctrl.print("211-Features:\r\n SIZE\r\n MDTM\r\n MFMT\r\n UTF8\r\n PASV\r\n EPSV\r\n PBSZ\r\n PROT\r\n211 End\r\n");
    return;
  }

  if (!loggedIn) {
    reply(530, "Please login with USER and PASS");
    return;
  }

  // 内部管理ファイル(/.perms)への操作は拒否する
  String pathArg = arg;
  if (cmd == "MFMT") {
    int k = arg.indexOf(' ');
    pathArg = (k < 0) ? "" : arg.substring(k + 1);
  } else if (cmd == "SITE") {
    int k1 = arg.indexOf(' ');
    int k2 = (k1 < 0) ? -1 : arg.indexOf(' ', k1 + 1);
    pathArg = (k2 < 0) ? "" : arg.substring(k2 + 1);
  }
  if (pathArg.length() > 0 && resolvePath(pathArg) == PERM_FILE) {
    reply(550, "Permission denied");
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
    if (!(getMode(parentOf(path), true) & 0200)) {
      reply(550, "Permission denied");
    } else if (!isDirectory(path) && LittleFS.remove(path)) {
      forgetPerms(path);
      touchDir(parentOf(path));
      reply(250, "File deleted");
    } else {
      reply(550, "Delete failed");
    }
  } else if (cmd == "MKD" || cmd == "XMKD") {
    String path = resolvePath(arg);
    if (!(getMode(parentOf(path), true) & 0200)) {
      reply(550, "Permission denied");
    } else if (LittleFS.mkdir(path)) {
      forgetPerms(path);
      setMtime(path, time(nullptr));
      touchDir(parentOf(path));
      reply(257, "\"" + path + "\" created");
    } else {
      reply(550, "Create directory failed");
    }
  } else if (cmd == "RMD" || cmd == "XRMD") {
    String path = resolvePath(arg);
    if (!(getMode(parentOf(path), true) & 0200)) {
      reply(550, "Permission denied");
    } else if (path != "/" && LittleFS.rmdir(path)) {
      forgetPerms(path);
      touchDir(parentOf(path));
      reply(250, "Directory removed");
    } else {
      reply(550, "Remove directory failed (not empty?)");
    }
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
      String to = resolvePath(arg);
      if (to == PERM_FILE || !(getMode(parentOf(renameFrom), true) & 0200) || !(getMode(parentOf(to), true) & 0200)) {
        reply(550, "Permission denied");
      } else if (LittleFS.rename(renameFrom, to)) {
        movePerms(renameFrom, to);
        touchDir(parentOf(renameFrom));
        touchDir(parentOf(to));
        reply(250, "Rename successful");
      } else {
        reply(550, "Rename failed");
      }
      renameFrom = "";
    }
  } else if (cmd == "SITE") {
    // SITE CHMOD <8進数モード> <path>
    String sub = arg;
    int s1 = sub.indexOf(' ');
    String subCmd = (s1 < 0) ? sub : sub.substring(0, s1);
    subCmd.toUpperCase();
    String rest = (s1 < 0) ? "" : sub.substring(s1 + 1);
    rest.trim();
    int s2 = rest.indexOf(' ');
    String modeStr = (s2 < 0) ? "" : rest.substring(0, s2);
    String target = (s2 < 0) ? "" : rest.substring(s2 + 1);
    bool octal = modeStr.length() >= 3 && modeStr.length() <= 4;
    for (unsigned i = 0; i < modeStr.length(); i++) {
      if (modeStr[i] < '0' || modeStr[i] > '7') octal = false;
    }
    if (subCmd != "CHMOD") {
      reply(502, "SITE command not implemented");
    } else if (!octal || target.length() == 0) {
      reply(501, "Usage: SITE CHMOD <octal mode> <path>");
    } else {
      String path = resolvePath(target);
      if (!LittleFS.exists(path)) {
        reply(550, "File not found");
      } else {
        setMode(path, (uint16_t)strtol(modeStr.c_str(), nullptr, 8), isDirectory(path));
        reply(200, "CHMOD successful");
      }
    }
  } else if (cmd == "MDTM") {
    String path = resolvePath(arg);
    if (LittleFS.exists(path) && !isDirectory(path)) {
      File f = LittleFS.open(path, FILE_READ);
      time_t t = f.getLastWrite();
      f.close();
      reply(213, formatUtc14(t));
    } else {
      reply(550, "File not found");
    }
  } else if (cmd == "MFMT") {
    // MFMT YYYYMMDDHHMMSS path（時刻はUTC）。クライアント側の元ファイルの更新日時を保存する
    int sp2 = arg.indexOf(' ');
    String stamp = (sp2 < 0) ? "" : arg.substring(0, sp2);
    String path = (sp2 < 0) ? "" : resolvePath(arg.substring(sp2 + 1));
    if (stamp.length() < 14 || path.length() == 0 || !LittleFS.exists(path)) {
      reply(550, "MFMT failed");
    } else {
      time_t t = utcToEpoch(stamp.substring(0, 4).toInt(), stamp.substring(4, 6).toInt(), stamp.substring(6, 8).toInt(),
                            stamp.substring(8, 10).toInt(), stamp.substring(10, 12).toInt(), stamp.substring(12, 14).toInt());
      setMtime(path, t);
      reply(213, "Modify=" + stamp.substring(0, 14) + "; " + path);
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
  loadPerms();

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
  reportTimeSync();
  if (wifiPhase == WIFI_PHASE_CONNECTED) handleFtp();
  delay(1);
}
