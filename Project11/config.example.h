// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
// このファイルを config.h という名前でコピーし、WiFi・IP アドレス・SFTP の設定を書き換える。
#ifndef CONFIG_H
#define CONFIG_H

#include <WiFi.h>

// ========== WiFi設定 ==========
const char* WIFI_SSID = "your_ssid";
const char* WIFI_PASSWORD = "your_password";

// ========== 固定IP設定 ==========
const IPAddress LOCAL_IP(192, 168, 1, 229);
const IPAddress GATEWAY(192, 168, 1, 1);
const IPAddress SUBNET(255, 255, 255, 0);
const IPAddress PRIMARY_DNS(192, 168, 1, 1);
const IPAddress SECONDARY_DNS(8, 8, 8, 8);

// ========== SFTPサーバー設定 ==========
// IP・ユーザー名・パスワードは、FATFSに ipconfig.txt が無いときの初期値（作成時に書き込まれる）
const char* IPCONFIG_FILE = "/ipconfig.txt";           // IP・ユーザー名・パスワードの保存ファイル
const char* SFTP_USER = "admin";
const char* SFTP_PASSWORD = "change_me";
const uint16_t SFTP_PORT = 22;
const unsigned long SSH_AUTH_TIMEOUT_MS = 30000;      // 接続からログイン完了までの猶予
const unsigned long SSH_IO_TIMEOUT_MS = 10000;        // 送信・ウィンドウ待ちの無通信タイムアウト

#endif  // CONFIG_H
