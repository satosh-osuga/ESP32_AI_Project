# ESP32_AI_Project

ESP32-S3 DevKit（Flash 16MB / PSRAM 8MB）用の Arduino IDE スケッチ集。

## Project1 - WiFi + FTPサーバー

固定IPでWiFiに接続し、内蔵Flash（LittleFS）上のファイルをFTPS（暗黙的TLS）で読み書きできるようにする。

### セットアップ

1. `Project1/config.example.h` を `Project1/config.h` としてコピーし、WiFiのSSID・パスワードとFTPのパスワードを書き換える
2. Arduino IDE で以下を設定して書き込む
   - Board: ESP32S3 Dev Module
   - Flash Size: 16MB
   - PSRAM: OPI PSRAM

`partitions.csv` により、アプリ領域 3MB×2、ファイル領域 約9.9MB を確保する。

### FTPS接続（暗黙的TLS）

- ホスト: config.h の `LOCAL_IP`（初期値 192.168.1.223）、ポート990
- WinSCP: プロトコル「FTP」、暗号化「TLS/SSL 暗黙的な暗号化」、ポート990
- パッシブモードのみ対応（データポート 50009）。同時接続は1クライアントまで
- 自己署名証明書（ECDSA P-256）を初回起動時に自動生成してNVSに保存する。初回接続時に表示される証明書の警告は、シリアルモニタに出力される SHA-256 フィンガープリントと一致することを確認して承認する
- 更新日時: 一覧に各ファイル・フォルダの更新日時（日本時間）を表示する。アップロード時はクライアントが送る元ファイルの日時（MFMT）を保存し、フォルダは作成時と、中身を増減させたときに現在時刻へ更新する
- パーミッション: LittleFSには無いため、既定値（ファイル644、フォルダ755）と異なるモードだけを `/.perms` に保存する（一覧には表示されない）。`SITE CHMOD` で変更でき、所有者ビットのみ判定する（r: 読み出し・一覧、w: 上書き・フォルダ内の作成/削除/名前変更、x: フォルダへの移動）
- 証明書を作り直したいときは、Arduino IDEの「Erase All Flash Before Sketch Upload」を有効にして書き込む

### LED（WS2812 / GPIO48）

| 状態 | 表示 |
|---|---|
| 起動直後 | 消灯 |
| WiFi接続中（再接続中を含む） | 赤点滅 |
| WiFi接続済み・FTP未接続 | 青点滅 |
| FTPクライアント接続中 | 緑点滅 |
| エラー（ファイルシステム初期化失敗、IP設定失敗、TLS初期化失敗、WiFi接続タイムアウト） | オレンジ点滅 |
