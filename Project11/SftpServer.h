// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef SFTP_SERVER_H
#define SFTP_SERVER_H

// SFTP サーバーの設定の読み込みと、接続の受け付け。Project9.ino の同じ処理をもとにした。
// IP・ユーザー名・パスワードはシリアルに出さない。

#include <FFat.h>
#include <WiFi.h>
#include "Activity.h"
#include "Net.h"
#include "Settings.h"
#include "Sftp.h"
#include "SshServer.h"
#include "config.h"

static WiFiServer sftpServer(SFTP_PORT);
static SshSession sftpSessions[SFTP_MAX_SESSIONS];
static bool sftpWasActive[SFTP_MAX_SESSIONS] = {};
static bool sftpReady = false;    // 初期化に成功した
static bool sftpStarted = false;  // 受け付けを始めた

// ---------- IP・認証情報の設定ファイル ----------
// 現在の設定値を ipconfig.txt に書き出す
static bool writeIpConfig() {
  File f = FFat.open(IPCONFIG_FILE, "w");
  if (!f) return false;
  f.print("# SFTP server settings (edit and reboot to apply)\r\n");
  f.print("IP=" + localIp.toString() + "\r\n");
  f.print("USER=" + sftpUser + "\r\n");
  f.print("PASSWORD=" + sftpPassword + "\r\n");
  f.close();
  return true;
}

// ipconfig.txt があれば読み込んで設定に反映し、無ければ初期値で作成する（WiFi の接続を始める前に呼ぶ）
static void loadIpConfig() {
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
    const int eq = line.indexOf('=');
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
  Serial.printf("Loaded %s\n", IPCONFIG_FILE);
}

// ---------- 接続 ----------
// ホスト鍵とバッファを用意する（FATFS をマウントした後に呼ぶ）
static void sftpServerBegin() {
  String fingerprint;
  bool ok = sshInit(fingerprint) && sftpInit();
  for (int i = 0; ok && i < SFTP_MAX_SESSIONS; i++) ok = sftpSessions[i].allocBuffers();
  if (!ok) {
    Serial.println("SSH initialization failed");
    return;
  }
  sftpReady = true;
  Serial.println("SSH host key: " + fingerprint);
}

// 接続をすべて閉じる（開いているファイルも閉じる）
static void closeSftpSessions() {
  for (int i = 0; i < SFTP_MAX_SESSIONS; i++) {
    if (!sftpWasActive[i] && !sftpSessions[i].active()) continue;
    sftpSessions[i].end();
    sftpReset(i);
    sftpWasActive[i] = false;
  }
}

// 開いているファイルの、書き込んだ内容と大きさを確定する
static void sftpFlushFiles() {
  for (auto& set : sftpHandleSets) {
    for (SftpHandle& h : set) {
      if (h.used && !h.isDir) h.file.flush();
    }
  }
}

// 受け付けと、受信データの処理
static void handleSftp() {
  if (sftpServer.hasClient()) {
    WiFiClient incoming = sftpServer.accept();
    int slot = -1;
    for (int i = 0; i < SFTP_MAX_SESSIONS && slot < 0; i++) {
      if (!sftpSessions[i].active()) slot = i;
    }
    if (slot < 0) {
      Serial.println("SSH client rejected: too many connections");
      incoming.stop();
    } else {
      sftpReset(slot);
      Serial.printf("SSH client connected (%d)\n", slot + 1);
      sftpSessions[slot].begin(incoming);
    }
  }

  for (int i = 0; i < SFTP_MAX_SESSIONS; i++) {
    if (sftpSessions[i].active()) {
      sftpWasActive[i] = true;
      sftpSessions[i].poll();
      if (sftpSessions[i].active()) sftpPump(sftpSessions[i], i);
    }
    if (!sftpSessions[i].active() && sftpWasActive[i]) {
      sftpWasActive[i] = false;
      sftpReset(i);
      Serial.printf("SSH client disconnected (%d)\n", i + 1);
    }
  }
}

// どの画面でも、loop() から呼ぶ
static void sftpServerUpdate() {
  if (!sftpReady) return;
  if (!netConnected()) {
    closeSftpSessions();
    return;
  }
  if (!sftpStarted) {
    sftpServer.begin();
    sftpStarted = true;
    Serial.println("SFTP server started");
  }
  handleSftp();
}

// 操作・転送中か、ログインの途中か（この間は、電波強度のスキャンと、天気・地震情報の取得を始めない）
static bool sftpBusy() {
  for (const SshSession& s : sftpSessions) {
    if (s.active() && !s.authenticated()) return true;
  }
  return activityWithin(SFTP_BUSY_MS);
}

#endif  // SFTP_SERVER_H
