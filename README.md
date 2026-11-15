# ESP32_AI_Project

ESP32-S3 DevKit（Flash 16MB / PSRAM 8MB）用の Arduino IDE スケッチ集。

## Project1 - WiFi + FTPサーバー

固定IPでWiFiに接続し、内蔵Flash（LittleFS）上のファイルをFTPで読み書きできるようにする。

### セットアップ

1. `Project1/config.example.h` を `Project1/config.h` としてコピーし、WiFiのSSID・パスワードとFTPのパスワードを書き換える
2. Arduino IDE で以下を設定して書き込む
   - Board: ESP32S3 Dev Module
   - Flash Size: 16MB
   - PSRAM: OPI PSRAM

`partitions.csv` により、アプリ領域 3MB×2、ファイル領域 約9.9MB を確保する。

### FTP接続

- ホスト: config.h の `LOCAL_IP`（初期値 192.168.1.223）、ポート21
- 平文FTP、パッシブモードのみ対応（データポート 50009）
- 同時接続は1クライアントまで

### LED（WS2812 / GPIO48）

| 状態 | 表示 |
|---|---|
| 起動直後 / WiFi接続済み・FTP未接続 | 消灯 |
| WiFi接続中 | 赤点滅 |
| FTPクライアント接続中 | 青 |
| エラー | オレンジ |
