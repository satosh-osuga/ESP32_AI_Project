// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef WEB_H
#define WEB_H

// WiFi の接続と Web サーバー（親だけ）。接続、再接続、アクセスの確認は Project4 と同じ方式

#include <WiFi.h>
#include <WebServer.h>
#include "config.h"
#include "Match.h"
#include "Kifu.h"
#include "KomaSound.h"
#include "IndexHtml.h"

enum WifiPhase { WIFI_PHASE_CONNECTING, WIFI_PHASE_CONNECTED, WIFI_PHASE_FAILED };
static WifiPhase wifiPhase = WIFI_PHASE_CONNECTING;
static unsigned long wifiPhaseStartMs = 0;
static bool serverStarted = false;
static WebServer server(HTTP_PORT);

// ---------- アクセスの確認 ----------
// 操作の API は、Web画面が付けるヘッダーがあるときだけ受け付ける。他のサイトのページは、確認なしにこのヘッダーを
// 付けて送れない（ブラウザが事前の確認を行い、このサーバーは許可を返さないため）ので、勝手な操作を防げる
static const char* const CONTROL_HEADER = "X-Shogi";

static void sendText(int code, const char* text) {
  server.send(code, "text/plain; charset=utf-8", text);
}

// Host が本体のIPアドレスでなければ断る（別の名前で本体にアクセスさせる手口の対策）
static bool checkHost() {
  const String host = server.hostHeader();
  const String ip = WiFi.localIP().toString();
  if (host == ip || host == ip + ":" + String(HTTP_PORT)) return true;
  sendText(403, "403 Forbidden: open this page with the IP address");
  return false;
}

static void onRead(const char* path, void (*handler)()) {
  server.on(path, HTTP_GET, [handler]() {
    if (checkHost()) handler();
  });
}

static void sendState() {
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "application/json", matchState());
}

// 操作の API の確認。通らなければ、断る返事を送る
static bool checkControl() {
  if (!checkHost()) return false;
  if (server.header(CONTROL_HEADER) == "1") return true;
  sendText(403, "403 Forbidden: X-Shogi header is required");
  return false;
}

// 操作。handler は、できないときに理由を返す
static void onControl(const char* path, const char* (*handler)()) {
  server.on(path, HTTP_GET, [handler]() {
    if (!checkControl()) return;
    const char* error = handler();
    if (error) {
      sendText(409, error);
    } else {
      sendState();
    }
  });
}

// ---------- 操作 ----------
static const char* const BAD_ARGUMENT = "引数が正しくありません";
static const char* const OLD_SCREEN = "局面が変わっています。画面を確かめて、もう一度操作してください";

// 0〜max の10進数だけを受け付ける
static bool numberArg(const char* name, uint32_t max, uint32_t& value) {
  const String text = server.arg(name);
  if (text.length() == 0 || text.length() > 10) return false;
  uint64_t number = 0;
  for (const char c : text) {
    if (c < '0' || c > '9') return false;
    number = number * 10 + (c - '0');
  }
  value = number;
  return number <= max;
}

// 画面に出ていた局面が、今の局面と同じか
static const char* checkRevision() {
  uint32_t rev;
  if (!numberArg("rev", UINT32_MAX, rev)) return BAD_ARGUMENT;
  return rev == revision ? nullptr : OLD_SCREEN;
}

static const char* handleStart() {
  uint32_t sente, gote, thinkTime;
  if (!numberArg("sente", KIND_COUNT - 1, sente) || !numberArg("gote", KIND_COUNT - 1, gote) || !numberArg("think", UINT32_MAX, thinkTime)) return BAD_ARGUMENT;
  for (const uint32_t allowed : THINK_TIMES_MS) {
    if (thinkTime == allowed) return matchStart((Kind)sente, (Kind)gote, thinkTime, millis());
  }
  return BAD_ARGUMENT;
}

static const char* handlePause() {
  uint32_t on;
  return numberArg("on", 1, on) ? matchPause(on) : BAD_ARGUMENT;
}

static const char* handleResign() {
  const char* error = checkRevision();
  return error ? error : matchResign();
}

static const char* handleUndo() {
  const char* error = checkRevision();
  return error ? error : matchUndo();
}

static const char* handleMove() {
  uint32_t move;
  const char* error = checkRevision();
  if (error) return error;
  return numberArg("move", UINT16_MAX, move) ? matchHumanMove(move) : BAD_ARGUMENT;
}

// ---------- 保存した棋譜 ----------
const unsigned long LIST_LIMIT_MS = 10000;  // 受け取りの遅い相手に、一覧を送り続ける時間の上限

// 件数が多くても RAM を使わないように、分けて送る。並べ替えは画面で行う
static void sendKifuList() {
  const unsigned long beginMs = millis();
  NetworkClient& client = server.client();
  client.setNoDelay(true);
  server.sendHeader("Cache-Control", "no-store");
  server.setContentLength(CONTENT_LENGTH_UNKNOWN);
  server.send(200, "application/json", "");

  char text[1024];
  size_t length = snprintf(text, sizeof(text), "{\"error\":\"%s\",\"free\":%u,\"files\":[", kifuMounted ? "" : KIFU_NOT_MOUNTED,
                           kifuMounted ? (unsigned)FFat.freeBytes() : 0);
  const char* comma = "";
  File dir = kifuMounted ? FFat.open(KIFU_DIR) : File();
  while (File file = dir.openNextFile()) {
    const char* name = file.name();
    if (file.isDirectory() || !kifuNameOk(name, strlen(name))) continue;
    length += snprintf(text + length, sizeof(text) - length, "%s[\"%s\",%u]", comma, name, (unsigned)file.size());
    comma = ",";
    if (length < sizeof(text) - 64) continue;
    server.sendContent(text, length);
    length = 0;
    if (!client.connected() || millis() - beginMs > LIST_LIMIT_MS) {
      client.stop();  // 途中までの一覧を、全部だと思わせない
      return;
    }
  }
  length += snprintf(text + length, sizeof(text) - length, "]}");
  server.sendContent(text, length);
  server.sendContent("");
}

static void sendKifuFile() {
  const String name = server.arg("name");
  File file = kifuOpen(name);
  if (!file) {
    sendText(404, "その棋譜はありません");
    return;
  }
  server.sendHeader("Cache-Control", "no-store");
  server.sendHeader("Content-Disposition", "attachment; filename=\"" + name + "\"");
  server.streamFile(file, "text/plain; charset=utf-8");
}

// 棋譜を調べた結果。正しければ、再生に使う指し手の列（kifuGame）を、エラーがあれば、指し手は返さずに行と理由を返す
static void sendKifuResult(const char* error, const KifuRecord& k, unsigned long beginMs) {
  Serial.printf("kifu: check %s (%lu ms)\n", error ? error : "OK", millis() - beginMs);
  // stateText は送るたびに作り直すので、ここでも使える。ファイルの中の文字列は、決まった形と分かったもの（日時）だけを入れる
  stateLength = 0;
  if (error) {
    stateAdd("{\"error\":\"%s\",\"line\":%d", error, k.line);
  } else {
    stateAdd("{\"error\":\"\",\"kinds\":[%d,%d],\"start\":\"%s\",\"end\":\"%s\",\"winner\":%d,\"reason\":\"%s\"", k.kinds[0], k.kinds[1], k.times[0], k.times[1],
             k.ending.winner, k.ending.reason);
    stateAddMoves("moves", kifuGame.moves, kifuGame.count);
  }
  stateAdd("}");
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "application/json", stateText);
}

static void sendKifuMoves() {
  const unsigned long beginMs = millis();
  File file = kifuOpen(server.arg("name"));
  if (!file) {
    sendText(404, "その棋譜はありません");
    return;
  }
  KifuRecord k = {};
  const char* error = kifuLoad(file, k);
  sendKifuResult(error, k, beginMs);
}

// ---------- PCの棋譜 ----------
// 調べるだけで、保存はしない。普通の POST は、本文を大きさに関係なく全部メモリに取るので、分けて受け取り、大きすぎれば始めに止める
static char* kifuBody = nullptr;  // 受け取った本文。全部届いたときだけ checkKifuBody に渡る

static void receiveKifuBody() {
  const HTTPRaw& raw = server.raw();  // multipart のときは、いつも RAW_ABORTED
  const int length = server.clientContentLength();
  if (raw.status == RAW_START) {
    if (length >= 0 && length <= (int)KIFU_SIZE_MAX) {
      kifuBody = (char*)malloc(length + 1);
    } else {
      // 切ると、この後の本文の読み取りも、すぐに終わる（RAW_ABORTED）
      server.client().print("HTTP/1.1 413 Payload Too Large\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
      server.client().stop();
    }
  } else if (raw.status == RAW_WRITE && kifuBody) {
    memcpy(kifuBody + raw.totalSize - raw.currentSize, raw.buf, raw.currentSize);  // totalSize は、今回の分を含む
  } else if (raw.status == RAW_ABORTED) {
    free(kifuBody);
    kifuBody = nullptr;
  }
}

static void checkKifuBody() {
  const unsigned long beginMs = millis();
  char* text = kifuBody;
  kifuBody = nullptr;
  if (checkControl()) {
    if (text) {
      const size_t size = server.clientContentLength();
      text[size] = '\0';
      KifuRecord k = {};
      const char* error = kifuCheck(text, size, k);
      sendKifuResult(error, k, beginMs);
    } else {
      sendText(400, "棋譜を受け取れません");  // メモリが足りないか、multipart
    }
  }
  free(text);
}

static const char* handleKifuDelete() {
  const String name = server.arg("name");
  if (!kifuOpen(name)) return "その棋譜はありません";
  return FFat.remove(kifuPath(name)) ? nullptr : "棋譜を削除できません";
}

// ---------- 駒音 ----------
static void sendSound() {
  File file = kifuMounted ? FFat.open(SOUND_PATH) : File();
  if (!file || file.isDirectory() || file.size() > SOUND_SIZE_MAX) {
    sendText(404, "駒音のファイルがないか、大きすぎます");
    return;
  }
  server.sendHeader("Cache-Control", "no-cache");  // ファイルを差し替えたら、次の読み込みから新しい音になる
  server.streamFile(file, "audio/mpeg");
}

static void startWebServer() {
  static const char* headers[] = { CONTROL_HEADER };
  server.collectHeaders(headers, 1);
  onRead("/", []() { server.send_P(200, "text/html; charset=utf-8", INDEX_HTML); });
  onRead("/api/state", sendState);
  onControl("/api/start", handleStart);
  onControl("/api/pause", handlePause);
  onControl("/api/resign", handleResign);
  onControl("/api/undo", handleUndo);
  onControl("/api/move", handleMove);
  onRead("/api/kifu", sendKifuList);
  onRead("/api/kifu/file", sendKifuFile);
  onRead("/api/kifu/moves", sendKifuMoves);
  server.on("/api/kifu/check", HTTP_POST, checkKifuBody, receiveKifuBody);
  onRead(SOUND_PATH, sendSound);
  onControl("/api/kifu/delete", handleKifuDelete);
  server.onNotFound([]() { sendText(404, "404 Not Found"); });
  server.begin();
  serverStarted = true;
  Serial.print("Web server started: http://");
  Serial.println(WiFi.localIP());
}

// ---------- WiFi ----------
static void startWiFi() {
  Serial.println("Connecting to WiFi");
  WiFi.disconnect();
  wifiPhaseStartMs = millis();
  if (!WiFi.config(LOCAL_IP, GATEWAY, SUBNET, PRIMARY_DNS, SECONDARY_DNS)) {
    Serial.println("Static IP configuration failed");
    wifiPhase = WIFI_PHASE_FAILED;
    return;
  }
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  wifiPhase = WIFI_PHASE_CONNECTING;
}

// WiFiの接続状態を監視し、接続・再接続・サーバー起動を行う
static void handleWiFi() {
  switch (wifiPhase) {
    case WIFI_PHASE_CONNECTING:
      if (WiFi.status() == WL_CONNECTED) {
        wifiPhase = WIFI_PHASE_CONNECTED;
        Serial.println("WiFi connected");
        if (!serverStarted) {
          startNtp();
          startWebServer();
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
        startWiFi();
      }
      break;

    case WIFI_PHASE_FAILED:
      if (millis() - wifiPhaseStartMs > WIFI_RETRY_INTERVAL_MS) startWiFi();
      break;
  }
}

static void webBegin() {
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(false);
  startWiFi();
}

static void webPoll() {
  handleWiFi();
  if (serverStarted) server.handleClient();
}

#endif  // WEB_H
