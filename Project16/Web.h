// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef WEB_H
#define WEB_H

// WiFi の接続と Web サーバー（親だけ）。接続、再接続、アクセスの確認は Project4 と同じ方式

#include <WiFi.h>
#include <WebServer.h>
#include "config.h"
#include "Match.h"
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

// 操作。handler は、できないときに理由を返す
static void onControl(const char* path, const char* (*handler)()) {
  server.on(path, HTTP_GET, [handler]() {
    if (!checkHost()) return;
    if (server.header(CONTROL_HEADER) != "1") {
      sendText(403, "403 Forbidden: X-Shogi header is required");
      return;
    }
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
  uint32_t sente, gote, seconds;
  if (!numberArg("sente", KIND_COUNT - 1, sente) || !numberArg("gote", KIND_COUNT - 1, gote) || !numberArg("think", 10, seconds)) return BAD_ARGUMENT;
  for (const uint32_t allowed : THINK_SECONDS) {
    if (seconds == allowed) return matchStart((Kind)sente, (Kind)gote, seconds);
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
