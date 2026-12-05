# ESP32_AI_Project

ESP32-S3 DevKit（Flash 16MB / PSRAM 8MB）用の Arduino IDE スケッチ集。Project7 は LILYGO T-Display-S3 AMOLED 用。

## フォルダ構成

| フォルダ | 内容 |
|---|---|
| `Test/` | Project1～Project6 のスケッチ |
| `Project7/` | ネットワーク音楽プレーヤー（T-Display-S3 AMOLED版） |
| `_Doc/` | ボードの仕様まとめ、画像などの資料 |

## Project1 - WiFi + FTPサーバー

固定IPでWiFiに接続し、内蔵Flash（LittleFS）上のファイルをFTPS（暗黙的TLS）で読み書きできるようにする。

### セットアップ

1. `Test/Project1/config.example.h` を `Test/Project1/config.h` としてコピーし、WiFiのSSID・パスワードとFTPのパスワードを書き換える
2. Arduino IDE で以下を設定して書き込む
   - Board: ESP32S3 Dev Module
   - Flash Size: 16MB
   - PSRAM: OPI PSRAM

`partitions.csv` により、アプリ領域 3MB×2、ファイル領域 約9.9MB を確保する。

TLSの処理は esp32コア4.x（mbedTLS 4）向けで、鍵生成・乱数・ハッシュにPSA Crypto APIを使う。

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

## Project2 - WiFi + SFTPサーバー（FATFS）

固定IP（192.168.1.224）でWiFiに接続し、内蔵Flash上のFATFSをSFTPで読み書きできるようにする。時刻はNTP（JST）で取得する。

### セットアップ

1. `Test/Project2/config.example.h` を `Test/Project2/config.h` としてコピーし、WiFiのSSIDとパスワード、SFTPのパスワードを書き換える
2. Arduino IDE で以下を設定して書き込む（`partitions.csv` がスケッチ内にあるため自動で使われる）
   - Board: ESP32S3 Dev Module
   - Flash Size: 16MB
   - PSRAM: OPI PSRAM

`partitions.csv` により、アプリ領域 3MB×2、FATFS領域（ラベル `ffat`）約9.9MB を確保する。

### 設定ファイル（ipconfig.txt）

- FATFS直下の `ipconfig.txt` に IP・ユーザー名・パスワードを保存する（`IP=` / `USER=` / `PASSWORD=` の行形式、`#` はコメント）
- ファイルが無いときは config.h の初期値（`LOCAL_IP` / `SFTP_USER` / `SFTP_PASSWORD`）で自動作成する
- ファイルがあれば起動時に読み込んで設定する。SFTPで編集して再起動すれば反映される（パスワードは平文で保存される）

### SFTP接続

- ホスト: `192.168.1.224`、ポート22、ユーザー/パスワードは config.h の `SFTP_USER` / `SFTP_PASSWORD`
- 例: `sftp admin@192.168.1.224`、WinSCP はプロトコル「SFTP」
- SSHは自前実装で、暗号処理はPSA Crypto API（esp32コア4.xのmbedTLS 4でコンパイルできる）を使う（鍵交換 ecdh-sha2-nistp256 / ホスト鍵 ecdsa-sha2-nistp256 / aes128-ctr / hmac-sha2-256 / パスワード認証）。同時接続は1クライアントまで
- ホスト鍵は初回起動時に生成してNVSに保存し、シリアルモニタに `SHA256:...` のフィンガープリントを出力する。初回接続時の警告はこれと照合して承認する
- 対応操作: 一覧・読み書き・削除・名前変更・フォルダ作成/削除・更新日時の設定。FATにはパーミッションや所有者が無いため固定値を返す。名前変更は変更先が既に存在すると失敗する

### LED（WS2812 / GPIO48）

| 状態 | 表示 |
|---|---|
| 起動直後 | 消灯 |
| WiFi接続中（再接続中を含む） | 赤点滅 |
| WiFi接続済み・SFTP未接続 | 青点滅 |
| SFTPクライアント接続中 | 緑点滅 |
| エラー（FATFSマウント失敗、SSH初期化失敗、IP設定失敗、WiFi接続タイムアウト） | オレンジ点滅 |

## Project3 - WiFi + 簡易Webサーバー（FATFS）

固定IPでWiFiに接続し、`WebServer` ライブラリで簡易Webサーバー（ポート80）とSFTPサーバー（ポート22、Project2と同じ実装）を動かす。`/index.html` はFATFSに格納し、NTPで時刻を取得してWS2812で状態を表示する。

### セットアップ

1. `Test/Project3/config.example.h` を `Test/Project3/config.h` としてコピーし、WiFiのSSID・パスワードを書き換える（IP初期値は 192.168.1.225）
2. Arduino IDE で Project2 と同じ設定（ESP32S3 Dev Module / Flash 16MB / PSRAM OPI）にし、Partition Scheme は `Test/Project3/partitions.csv`（FATFS領域 約9.9MB）を使って書き込む
3. ブラウザで `http://192.168.1.225/` を開く

### 動作

- FATFS: 起動時にマウントし、`/index.html` が無ければ初期内容で自動作成する。`/` と `/index.html` でこのファイルを返す（中身を差し替えれば表示が変わる）
- 時刻: WiFi接続後にNTP（ntp.nict.jp 等、JST）で同期し、1時間ごとに再同期する。同期時にシリアルへ出力する
- `/api/status` : IP・RSSI・稼働時間・空きヒープ・現在時刻のJSON（初期の index.html が1秒ごとに取得して表示）

### LED（WS2812 / GPIO48、Project2と同じ定義）

| 状態 | 表示 |
|---|---|
| 起動直後 | 消灯 |
| WiFi接続中（再接続中を含む） | 赤点滅 |
| WiFi接続済み・Webアクセス無し | 青点滅 |
| Webクライアントがアクセス中（直近3秒以内にリクエスト） | 緑点滅 |
| エラー（FATFS初期化失敗、IP設定失敗、WiFi接続タイムアウト） | オレンジ点滅 |

### SFTP

- Project2 の `SshServer.h` / `Sftp.h` をそのまま流用。ホスト: IP（初期 192.168.1.225）、ポート22、初期ユーザー `admin` / `change_me`
- IP・ユーザー名・パスワードは FATFS の `/ipconfig.txt` で変更できる（無ければ初期値で自動作成、編集後に再起動で反映）
- SFTPで `/index.html` を上書きアップロードすれば、Webの表示内容を差し替えられる
- LED: SFTPクライアント接続中も緑点滅

## Project4 - ネットワーク音楽プレーヤー（PCM5102A / I2S）

Project3（WiFi・Webサーバー・SFTP・NTP・LED）から派生。インターネット上のMP3をHTTP/HTTPSで取得し、PCM5102A DACでステレオ再生する。再生リスト（URL一覧）はFATFSの `/playlist.txt` で、SFTPで差し替えられる。

### 配線（PCM5102Aモジュール）

| PCM5102A | ESP32-S3 |
|---|---|
| BCK | GPIO4 |
| LCK (LRCK) | GPIO5 |
| DIN | GPIO6 |
| VIN / GND | 3V3 / GND |
| SCK, FLT, DEMP, FMT | GND（SCKをGNDに落とすと内蔵PLLでクロック生成） |
| XSMT | 3.3V（ミュート解除） |

ピンは `config.h` の `I2S_*_PIN` で変更できる（GPIO26〜37はPSRAM/Flashで使用、48はLED）。

### セットアップ

1. `Test/Project4/config.example.h` を `Test/Project4/config.h` としてコピーし、WiFiのSSID・パスワードを書き換える（IP初期値は 192.168.1.226）
2. Arduino IDE は Project3 と同じ設定（ESP32S3 Dev Module / Flash 16MB / PSRAM OPI / `partitions.csv`）で書き込む。外部ライブラリは不要（MP3デコーダ minimp3 を `minimp3.h` として同梱、CC0）
3. SFTPで `/playlist.txt` を編集してアップロードする（初回起動時に雛形を自動作成）
4. `http://192.168.1.226/` で再生状態の確認・操作ができる

### 白色LED

| LED | ピン | 表示 |
|---|---|---|
| 再生中 | GPIO1 | 再生中は点滅（500ms点灯・500ms消灯）。停止・一時停止・読み込み中は消灯 |
| WiFi | GPIO2 | WiFi接続中は点灯、それ以外は消灯 |

配線: 3.3V → 抵抗（330Ω〜1kΩ） → LEDアノード、カソード → GPIO。GPIOがLOWで点灯する。

### 操作スイッチ

| SW | ピン | 機能 |
|---|---|---|
| 音量下げ | GPIO17 | 1回で5下げる（長押しで連続） |
| 音量上げ | GPIO15 | 1回で5上げる（長押しで連続） |
| 再生/停止 | GPIO16 | 一時停止と再開の切り替え（長く止めると接続が切れ、次の曲に進むことがある） |

配線: GPIO → スイッチ → GND（内蔵プルアップを使用、押下でLOW）。GPIO35〜37はOPI PSRAMが使用するため使えない。

### プレイリスト（/playlist.txt）

- 1行1URL（`http://` または `https://`）。`#` で始まる行と空行は無視。最大100曲、末尾まで再生したら先頭に戻る
- SFTPで内容を変えてアップロードすると約2〜4秒後に自動で読み直し、先頭の曲から再生し直す（再起動不要）
- HTTPSは証明書を検証しない（自己署名・期限切れでも接続する）。リダイレクトは追従する（ただし `http://` から `https://` への転送は不可。その場合は `https://` のURLを書く）

### 再生仕様

- 対応形式: MP3（MPEG-1/2/2.5 Layer III、CBR/VBR、モノラルは両チャンネルに複製）。ID3v2タグは読み飛ばす
- 受信バッファ128KB（PSRAM）。1/4溜まってから再生を開始し、10秒無受信・HTTPエラー・接続失敗の曲は5秒後に次へ進む
- 再生は専用タスク（core 1）で動くため、Web/SFTP操作中も途切れにくい
- 音量は0〜100（2乗カーブ、初期値60）

### Web API

`/api/status`（状態＋プレイヤー情報のJSON）、`/api/next`、`/api/prev`、`/api/pause`（再生/一時停止の切替）、`/api/volume?v=0-100`

### 注意

- FATFSに Project3 の `/index.html` が残っていると、旧画面が表示される。SFTPで削除して再起動すれば、プレイヤー用の画面が作成される
- LED・SFTPの使い方・`/ipconfig.txt` は Project3 と同じ

## Project5 - Wi-Fiスピーカー（PCM5102A / I2S）

PCの再生音をWi-Fi（TCP）で受け取り、PCM5102A DACで鳴らす。ESP32-S3はBluetooth Classic（A2DP）に対応していないため、BluetoothではなくWi-Fiを使う。

### 配線（PCM5102Aモジュール）

| PCM5102A | ESP32-S3 |
|---|---|
| BCK | GPIO5 |
| LCK (LRCK) | GPIO6 |
| DIN | GPIO7 |
| VIN / GND | 3V3 / GND |
| SCK, FLT, DEMP, FMT | GND |
| XSMT | 3.3V（ミュート解除） |

### セットアップ

1. `Test/Project5/config.example.h` を `Test/Project5/config.h` としてコピーし、WiFiのSSID・パスワードを書き換える（IP初期値は 192.168.1.227）
2. Arduino IDE で ESP32S3 Dev Module / Flash 16MB / PSRAM OPI にして書き込む

### PCの音を鳴らす（Windows）

```
powershell -ExecutionPolicy Bypass -File Test\Project5\send-audio.ps1 -HostName 192.168.1.227
```

- 既定の再生デバイスの音を取り込んで送る（追加インストール不要）。停止は Ctrl+C。既定の再生デバイスを変えたときは起動し直す
- PC側のスピーカーからも同じ音が出る
- 切断されたときは3秒後に自動で再接続する

### 受信仕様

- TCPポート5000に、ヘッダなしの生PCM（48000Hz / 16bit LE / ステレオ）を送る
- 接続は1つだけで、新しい接続が来たら切り替える。認証・暗号化はないので、信頼できるLAN内で使う
- 約100ms溜まってから再生する

### 音量・状態

`http://192.168.1.227/` で状態表示と音量（0〜100、初期値60）の操作ができる。APIは `/api/status`、`/api/volume?v=0-100`

### LED（WS2812 / GPIO48）

| 状態 | 表示 |
|---|---|
| 起動直後 | 消灯 |
| WiFi接続中（再接続中を含む） | 赤点滅 |
| WiFi接続済み・接続待ち | 青点滅 |
| 音声の送信元が接続中 | 緑点滅 |
| エラー（初期化失敗、IP設定失敗、WiFi接続タイムアウト） | オレンジ点滅 |

## Project6 - ネットワーク音楽プレーヤー（NAS対応・スイッチ割り込み版）

Project4 から派生。NASの共有フォルダ（SMB2/3）またはHTTP/HTTPSのMP3を、PCM5102A DACでステレオ再生する。フォルダー単位の操作ができ、操作スイッチは割り込みで処理する。

### 配線

| PCM5102A | ESP32-S3 |
|---|---|
| BCK | GPIO4 |
| LCK (LRCK) | GPIO5 |
| DIN | GPIO6 |
| VIN / GND | 3V3 / GND |
| SCK, FLT, DEMP, FMT | GND |
| XSMT | 3.3V（ミュート解除） |

| スイッチ | ピン | 機能 |
|---|---|---|
| 音量下げ | GPIO17 | 1回で5下げる（長押しで連続） |
| 音量上げ | GPIO15 | 1回で5上げる（長押しで連続） |
| 再生/一時停止 | GPIO16 | 一時停止と再開の切り替え |
| 前フォルダー | GPIO7 | 前のフォルダーの先頭曲へ |
| 次フォルダー | GPIO18 | 次のフォルダーの先頭曲へ |

配線: GPIO → スイッチ → GND（内蔵プルアップを使用、押下でLOW）。

| 白色LED | ピン | 表示 |
|---|---|---|
| 再生中 | GPIO1 | 再生中は点滅 |
| WiFi | GPIO2 | WiFi接続中は点灯 |

配線: 3.3V → 抵抗（330Ω〜1kΩ） → LEDアノード、カソード → GPIO（LOWで点灯）。ピン番号は `config.h` で変更できる。

### セットアップ

1. `Test/Project6/config.example.h` を `Test/Project6/config.h` としてコピーし、WiFiのSSID・パスワードとSFTPのパスワードを書き換える（IP初期値は 192.168.1.228）
2. Arduino IDE で ESP32S3 Dev Module / Flash 16MB / PSRAM OPI / Partition Scheme「16M Flash (3MB APP/9.9MB FATFS)」にして書き込む（既定の1.2MBでは入らない。領域の割り当ては `partitions.csv` が使われる）。外部ライブラリのインストールは不要
3. SFTP（ポート22）で `/nas.txt`（NASを使う場合）または `/playlist.txt` を編集してアップロードする
4. `http://<プレーヤーのIP>/` で操作する

FATFSに以前の `/ipconfig.txt` が残っている場合は、そちらのIP・ユーザー名・パスワードが使われる（SFTPの使い方は Project3 と同じ）。以前の `/index.html` が残っている場合は、SFTPで削除して再起動すると新しい画面が作られる。

### NASの設定（/nas.txt）

初回起動時に雛形を作成する。SFTPで編集してアップロードすると自動で読み直す。

```
SERVER=192.168.1.10
SHARE=music
FOLDER=jazz
USER=player
PASSWORD=your_password
```

- `SERVER` はNASのIPアドレス、`SHARE` は共有名、`FOLDER` は共有内のフォルダ（空なら共有全体、区切りは `/`）。`USER` が空ならゲスト接続
- `SERVER` と `SHARE` を設定するとNASを再生し、`playlist.txt` はNASに接続できないときの代替になる
- NAS側でSMB2以上を有効にする（SMB1のみのNASには接続できない）
- パスワードはFATFSに平文で保存される。このプレーヤー用に、音楽の共有だけを読み取れるユーザーを作ることを推奨

### URLのプレイリスト（/playlist.txt）

1行1URL（`http://` または `https://`）、`#` で始まる行と空行は無視、最大100曲。`nas.txt` が未設定のときと、NASに接続できないときに再生する。LAN内のHTTPサーバーも指定できる（URL中の空白は `%20`、日本語などはUTF-8のパーセントエンコード）。HTTPSは証明書を検証しない。FTP・SFTP・DLNAでの取得には対応していない。

### 自動プレイリストと再生

- NASの `FOLDER` 以下のMP3（サブフォルダは4階層まで、最大500曲）をフォルダー、ファイル名の順（大文字小文字を区別しない）で再生し、末尾まで来たら先頭に戻る
- `.` `@` `#` `$` で始まる名前（隠しファイル、`@eaDir`、`#recycle` など）は除く
- 起動時、`nas.txt` の更新時、Webの「再読み込み」で列挙して先頭から再生する。ほかに約10分ごとに曲の切れ目で列挙し直し、続きから再生する
- 音量は0〜100（初期値60）

#### 曲一覧の保存（Project7、/nasPlayList.txt）

NASを列挙した結果を FATFS の `/nasPlayList.txt` に保存する。

- 起動時（スリープからの復帰を含む）は、画面の1行目と最終行を表示し、中央にスプラッシュ画面（青い枠の中はアルミのヘアライン仕上げ風の背景で、黒の `TRIO` と `Stereo Integrated Amplifier` のロゴ、`Connecting WiFi...` / `Making track list...`）を出す。その間にNASを列挙して一覧を作り、終わるとスプラッシュ画面を消して再生を始める。その後は約10分ごとに曲の切れ目で列挙し直す
- 一覧は外部RAM（PSRAM）に置く。一覧を作るたびに、内部RAMの残りをシリアルに `Internal RAM: free ...` と出す
- 曲ごとに「共有内のパスと更新日時」のハッシュ値を内部RAMの表に持ち、列挙し直した結果と比べる。追加・更新・削除があったときだけファイルを書き換える（書き換えるのは曲の切れ目）。件数はシリアルに `NAS list saved: ... (added, updated, removed)` と出る
- NASの変更は、列挙し直すまで反映されない。削除された曲は再生に失敗して次の曲に進む。すぐに反映するときは Web画面の「再読み込み」を押す
- ファイルが無い・壊れている・`nas.txt` の `SERVER` / `SHARE` / `FOLDER` が変わった場合は、新しく作る。SFTPで削除すると、次の起動で作り直す

1行が1曲で、項目はタブ区切り（先頭に `Source=`（設定）と `Count=`（曲数）の行がある）。

| 項目 | 内容 |
|---|---|
| ハッシュ値 | パスと更新日時から計算した値（FNV-1a、16進8桁） |
| 更新日時 | UNIX時間（秒） |
| サイズ | バイト |
| パス | 共有内のパス（UTF-8） |

### フォルダー操作

- 曲が入っているフォルダーを一覧にする（`playlist.txt` の場合は、URLのフォルダー部分が同じ連続した行を1フォルダーとする）
- Web画面の一覧でフォルダーを選ぶと、そのフォルダーの先頭の曲から再生する。「前フォルダー」「次フォルダー」ボタンとスイッチでも移動できる（端まで行くと反対側に戻る）
- フォルダー移動をすると、一時停止中でも再生を始める。再生は選んだフォルダーで止まらず、次のフォルダーへ続く

### NASに接続できないとき

- 10秒ごとに再試行し、Web画面にエラーと理由を表示する
- 失敗が連続3回（`NAS_MAX_FAILURES`）になると `playlist.txt` の再生に切り替える。接続タイムアウトの場合、切り替わるまで約50秒かかる。タイムアウト以外の失敗（認証エラー、共有名やフォルダの誤りなど）も数える
- 3回失敗した時点で `playlist.txt` に曲が無いときは、切り替えずにエラー表示（赤点滅）にして再試行を続ける。NASに接続できるか、`playlist.txt` にURLを書くと復帰する
- `playlist.txt` に切り替えた後は自動ではNASに戻らない。Webの「再読み込み」、`nas.txt` の更新、再起動のいずれかでNASに接続し直す
- `SMB connect failed: Timeout expired and no connection exists` は、NASのTCPポート445に10秒以内に接続できなかったことを示す。`SERVER` のIPアドレス、NASの電源とSMBサービス、同じLANにあるか、NASのファイアウォールを確認する

### LED（WS2812 / GPIO48）

上の行ほど優先して表示する。

| 状態 | 表示 |
|---|---|
| 起動直後 | 消灯 |
| エラー（初期化失敗、IP設定失敗、WiFi接続タイムアウト） | オレンジ点滅 |
| WiFi接続中（再接続中を含む） | 赤点滅（白色のWiFi LEDは消灯） |
| NASに接続できず、`playlist.txt` にも曲が無い | 赤点滅（白色のWiFi LEDは点灯） |
| NASに接続できず再試行中 | 紫点滅 |
| NASに接続できず `playlist.txt` で再生中 | 紫点灯 |
| SFTPクライアント接続中、またはWebアクセス中 | 緑点滅 |
| WiFi接続済み・クライアント未接続 | 青点滅 |

### Web画面

曲名・再生状態・NASの状態・フォルダー一覧を表示し、再生操作と音量調整ができる（ダークテーマ、スマートフォン対応、外部リソースは読み込まない）。初期内容は `Test/Project6/IndexHtml.h` に定義している。起動時に `/index.html` が無いときだけ書き出すので、`IndexHtml.h` を変更した場合も `/index.html` を削除して再起動する。

### Web API

| API | 内容 |
|---|---|
| `/api/status` | 状態（JSON） |
| `/api/next`、`/api/prev`、`/api/pause` | 次の曲、前の曲、再生/一時停止の切り替え |
| `/api/volume?v=0-100` | 音量 |
| `/api/rescan` | 読み直して先頭から再生 |
| `/api/folders` | フォルダー一覧（JSON） |
| `/api/folder?i=N` | 指定フォルダー（0始まり）の先頭から再生 |
| `/api/prevfolder`、`/api/nextfolder` | 前後のフォルダーへ移動 |

`/api/status` の `player` には、`source`（`nas` / `list`）、`error`、`nas`（`off` / `ok` / `error` / `fallback`）、`nas_failures`、`folder`（再生中のフォルダー番号）、`list_ver`（一覧が変わると変化する値）などが含まれる。

### スイッチ処理

- GPIO割り込み（両エッジ）で専用タスク（core 1、優先度6）を起こし、タスク側でチャタリング除去（30ms）と長押しの連続入力を処理する。割り込みハンドラは通知だけを行う
- メインループがWeb/SFTPの処理で止まっている間もスイッチが反応する

### ライブラリ

SMBクライアントは [libsmb2](https://github.com/sahlberg/libsmb2)（LGPL-2.1）を `Test/Project6/src/libsmb2/` に同梱している（変更点は同フォルダの README を参照）。MP3デコーダは minimp3（CC0）。

## Project7 - ネットワーク音楽プレーヤー（T-Display-S3 AMOLED版）

Project6 を LILYGO T-Display-S3 AMOLED V1.0（1.91インチ、タッチなし）へ移植したもの。RGB LED と白色LEDの代わりに、内蔵の画面に再生状態を表示する。NAS・プレイリスト・SFTP・Web画面・Web API の使い方は Project6 と同じ。

### 配線

| PCM5102A | ボードのピン |
|---|---|
| BCK | GPIO10 |
| LCK (LRCK) | GPIO11 |
| DIN | GPIO12 |
| VIN / GND | VSYS / GND |
| SCK, FLT, DEMP, FMT | GND |
| XSMT | 3.3V（ミュート解除） |

PCM5102Aモジュールの VIN は VSYS ピンに接続する（5V 入力に対応し、レギュレータを内蔵するモジュールの場合）。3.3V ピンに接続すると、電池駆動で電圧が下がったとき（3.75V 以下）に周期的なノイズが出た。

| スイッチ | ピン | 機能 |
|---|---|---|
| 音量下げ / 音量上げ | GPIO40 / GPIO41 | 1回で5変化（長押しで連続） |
| 再生/一時停止 | GPIO42、本体の GPIO21 ボタン | 一時停止と再開の切り替え |
| 画面輝度切替 | GPIO14 | 押すたびに6段階で切り替え（最大の次は最小に戻る）。最終行に3秒間 `LIGHT n/6` と段階のバーを表示 |
| 画面モード切替 | GPIO13 を短く押す | スペクトラム → VUメーター → 時刻 → スペクトラム の順に切り替え（離したときに切り替わる） |
| スリープ | GPIO13 を約0.7秒以上押し続ける | 再生を止め、画面中央に `Sleep` を2秒間表示してから、画面と WiFi を切ってディープスリープに入る。スリープ中に GPIO13 を押す（短くても長くてもよい）と復帰する |
| 前フォルダー / 次フォルダー | GPIO39 / GPIO1 | 前後のフォルダーの先頭曲へ |

配線: GPIO → スイッチ → GND（内蔵プルアップを使用、押下でLOW）。本体の緑色LED（GPIO38）は起動時から点灯し、WiFiに接続できると消える。接続が切れると、つながり直すまで再び点灯する。本体の BOOT ボタン（GPIO0）には機能を割り当てていない（書き込みモードに入るときだけ使う）。

スリープからの復帰は再起動と同じで、WiFiの接続からやり直す。表示モード、明るさ、音量、再生モード、再生中の曲は引き継ぎ、その曲を先頭から再生する（スリープ前に一時停止していても再生を始める。曲が一覧から無くなっていれば最初の曲から。NASにつながらず `playlist.txt` で代替している間は曲を覚えておき、NASにつながる前にもう一度スリープしても引き継ぐ）。音量、再生モード、曲は RTC メモリーに置くので、電源の入れ直しやリセットでは初期状態に戻る。スリープ中は USB のシリアルポートも見えなくなるので、書き込むときは先に復帰させる。

FreeRTOS のタスクと2つのコアの分担は、[Project7 のタスク構成](_Doc/Project7_RTOS.html)を参照。

### セットアップ

1. `Project7/config.example.h` を `Project7/config.h` としてコピーし、WiFiのSSID・パスワードとSFTPのパスワードを書き換える（IP初期値は 192.168.1.229）
2. Arduino IDE のライブラリマネージャで「GFX Library for Arduino」をインストールする
3. Project6 と同じ設定（ESP32S3 Dev Module / USB CDC On Boot: Enabled / Flash 16MB / PSRAM OPI / Partition Scheme「16M Flash (3MB APP/9.9MB FATFS)」）で書き込む。自動で書き込みモードに入らないときは、BOOT を押したまま RST を押して離し、その後 BOOT を離す

### 画面

表示モードは3つあり、画面モード切替スイッチ（GPIO13）の短押しで切り替える（下の「DisplayConfig.txt」参照）。

| モード | 内容 |
|---|---|
| 1: スペクトラム | 中央に、左半分は左チャンネル、右半分は右チャンネルのスペクトラム（各60Hz〜16kHz、12本ずつ。スカイブルーのブロック（高さ5px、間隔3px）を下から積み、各バーの最高点を白いブロックで0.2秒残す） |
| 2: VUメーター | 古いVUメーター風の文字盤（クリーム色の面、黒い針、`-20`〜`+8` の目盛り。0 VU より右は赤）を左右に2つ（左が L、右が R）。0 VU は -14dBFS に当て、針はVUメーターのようにゆっくり追従する。下部の台形の台座に、濃い赤のフチ（1px）を付けた白で、左はサンプリングレート（例: `44.1kHz`）、右はビットレート（例: `320kbps`。可変ビットレートの曲は再生中の平均）を表示（再生前は `--`） |
| 3: 時刻 | 画面いっぱいに大型の7セグメント風で `HH:MM`（スカイブルー。消灯したセグメントは濃いグレー。コロンは常に点灯。NTPで時刻が合うまでは `--:--`） |

モード1・2の共通部分:

| 位置 | 内容 |
|---|---|
| 1行目 | 曲名（1行。入りきらなければ末尾を「...」にする）、右端に時刻（時計モードと同じ7セグメント風の `HH:MM`。NTPで時刻が合うまでは表示しない） |
| 最終行 | 左: 再生状態（`PLAYING` / `PAUSED` など）、中央: 取得元と状態（`NAS` / `playlist.txt` は緑、`NAS: RETRY n` は紫、`NAS down`（NASに接続できず `playlist.txt` で再生中）は濃い赤、`NAS: NO SOURCE` は赤）、右: IPアドレス（WiFi未接続のときは通信状態） |

- 時刻モードでも、1行目（曲名。右上の時刻は出さない）と最終行は他のモードと同じ
- 音量を変えると、最終行が音量バー（`VOL n`）に切り替わり、最後の操作から3秒後に元の状態表示へ戻る（スイッチでもWeb画面でも同じ）
- スペクトラムは、デコードした音声を内部でFFT解析して表示する（追加の回路は不要）。VUメーターは波形の大きさ（実効値）から針を動かす。どちらも音量を変えても表示の大きさは変わらない。モノラルの曲は左右が同じ動きになる
- 曲名は英数字とひらがなを表示できる。カタカナ（長音「ー」を含む）、漢字、全角記号などを含む名前は「---」と表示する。Web画面にはそのまま表示される
- フォルダー名、曲番号は画面に表示しない（Web画面で確認する）
- 文字は `Project7` 内の VLW 形式のフォント（`Latin_Hiragana_24` / `NotoSansBold15`、スリープ前のポップアップは `NotoSansBold36`）を `VlwFont.h` で描画する
- エラーの詳しい内容は Web画面またはシリアルモニタで確認する
- バッテリーは最終行に「BAT:100% ■■■■」の形式で表示する（IPアドレスの左。取得元はその左、画面中央より左側に右寄せ）。電圧は GPIO4 の ADC で測り（分圧を戻し、`BATTERY_ADC_SCALE_PERMILLE` で個体差を補正した値。1000 で補正なし。テスターで測った電池端子の電圧 ÷ 表示の電圧 × 1000 を設定する。電圧は通常の画面には出さない）、残量は `BATTERY_EMPTY_MV`（3300mV）を 0%、`BATTERY_FULL_MV`（4200mV）を 100% とする直線換算で、20%（`BATTERY_LOW_PERCENT`）以下は赤、21〜50%（`BATTERY_WARN_PERCENT` 以下）はオレンジで表示する。電圧が 3.35V（`BATTERY_SLEEP_MV`。0 で無効）以下の状態が 60 秒（`BATTERY_SLEEP_HOLD_MS`）続くと、画面に `Low Battery` と10秒間表示してからスリープする（画面モード切替スイッチで復帰）。USB 接続中はスリープしない。ブロックは 4 段階で、残量 1〜25% が 1 個、76〜100% が 4 個（右側から ■ が点灯、□ が消灯。50% は □□■■）。`BATTERY_BLOCKS_OFF_MV`（2800mV）以下は □□□□。バッテリーが無くても充電ICから電圧が出るため、有無は判定せず常に表示する。USB 給電で充電中は、電圧が高めに出る
- 焼き付き対策として、操作（スイッチ、Web）や状態の変化が無いまま30秒（`DISPLAY_DIM_MS`）たつと、明るさを `DISPLAY_DIM_LEVEL`（初期値は4段階目）まで下げる。選んだ段階が4以下のときは減光しない（スペクトラム・メーターは動き続ける）。60秒ごとに表示位置を少し動かす
- 画面の上下が逆になる場合は、`config.h` の `DISPLAY_ROTATION` を 1 にする（初期値は 3）

#### DisplayConfig.txt

表示モードと明るさは、FATFS の `/DisplayConfig.txt` に記憶する。無ければ初期値で自動作成し、スイッチで変更すると、最後の操作の3秒後に書き込む（書き込み中は音が途切れるため、再生中は次の曲に移るつなぎ目で書き、一時停止・停止中は3秒後に書く）。起動時に読み込む。

```
DisplayMode=1
Bright=4
```

| 項目 | 値 |
|---|---|
| `DisplayMode` | 1 = スペクトラム、2 = VUメーター、3 = 時刻 |
| `Bright` | 1〜6（明るさの段階） |

SFTPで直接書き換えたときは、再起動すると反映される（範囲外の値や読めない行は無視して初期値を使う）。

### 診断画面

画面モード切替スイッチ（GPIO13）と画面輝度切替スイッチ（GPIO14）を同時に押すと、診断画面を表示する。もう一度同時に押すか、画面モード切替スイッチを短く押すと、元の表示に戻る。表示モードの順番には入らず、設定にも保存しない。この2つのスイッチは、同時押しと区別するため、離したときに動作する。文字は等幅フォント（Noto Sans Mono）で表示する。

| 表示 | 内容 |
|---|---|
| 1行目 | 日付と時刻（秒まで） |
| CPU0 / CPU1 | 各コアの負荷（1秒ごと。診断画面の描画も Core 0 の負荷に含まれる） |
| BAT / WiFi | バッテリー電圧と残量、その下に電波強度（dBm） |
| BOOT | 起動の理由（[起動ログ](#起動ログ)と同じ名前） |
| Bit / Freq | 平均ビットレートと、その下にサンプリング周波数 |
| FATFS | 使用量 / 全容量（MB） |
| L / R | 左右の音量の横メーター（右端の2割は赤。最高点は白いブロックで、約0.2秒残してから戻る） |

### 起動ログ

起動とスリープのたびに、FATFS の `/Log/boot.log` に1行を追記する（フォルダとファイルは無ければ作る）。SFTP で取り出して確認する。

```
2026-12-05 13:10:22  boot  DeepSleep     BAT 3.52V
2026-12-05 14:02:41  sleep LowBattery    BAT 3.35V
```

- `sleep` の行はスリープする直前の時刻と電圧。理由は `Manual`（スイッチの長押し）または `LowBattery`（電圧低下）
- `boot` の行の時刻は起動した時刻。NTP で時刻が合うまで最長60秒待ち、合わなければ `----/--/-- --:--:--` と記録する
- 起動の理由は `PowerOn`（電源投入または RST ボタン。区別できない）、`DeepSleep`（スリープからの復帰）、`Software`、`Panic`、`IntWDT`、`TaskWDT`、`Watchdog`、`Brownout`、`USB`、`JTAG`、`Other`
- ファイルは自動では削除しない

### Web画面

ブラウザーで `http://<ボードのIP>/`（初期値は `http://192.168.1.229/`）を開くと、再生状態の確認と操作ができる（ダークテーマ、スマートフォン対応）。

<img src="_Doc/WebImage/WebImage1.jpg" alt="Web画面（NASで再生中）" width="300"> <img src="_Doc/WebImage/WebImage2.jpg" alt="Web画面（NASに接続できず playlist.txt で代替再生中）" width="300">左: NASで再生中。右: NASに接続できず、`playlist.txt`（URLの一覧）で代替再生中（右上のバッジが黄色になり、理由が赤い枠に出る）。

左: NASで再生中。右: NASに接続できず、`playlist.txt`（URLの一覧）で代替再生中（右上のバッジが黄色になり、理由が赤い枠に出る）。

| 表示 | 内容 |
|---|---|
| 左上の表記 | `Music Player T-Display S3 AMOLED  (NAS)` |
| 右上のバッジ | 取得元と状態（`NAS` など） |
| 中央 | 木製風のスピーカー2個（再生中は振動する）と、その間のスペクトラム（再生中に動く）、曲名、フォルダー名、状態（再生中、曲番号 / 曲数、サンプリング周波数とチャンネル） |
| 操作 | 前の曲、再生 / 一時停止、次の曲、音量スライダー。次の曲ボタンの右に、角丸の小さいボタンを縦に2つ（上: 再生モード、下: ディスプレイモード） |
| 再生モード | 次の曲ボタンの右のボタンで切り替える（押すたびに順に変わる）。1: 通常（全曲を順番に）、2: フォルダーリピート（いまのフォルダー内で繰り返す）、3: フォルダーランダム（いまのフォルダー内でランダム。同じ曲は続けて選ばない）、4: 1曲リピート。モード名は曲名の下のチップにも出る。次へ/前へ は、フォルダー系のモードではフォルダー内で動く。1曲リピート中に次へ/前へ を押すと、その曲へ移って繰り返す。再起動すると通常に戻る（スリープからの復帰では引き継ぐ） |
| ディスプレイモード | 再生モードのボタンの下のボタンで、AMOLED 画面の表示を切り替える（押すたびに、1: スペクトラム → 2: VUメーター → 3: 時刻 → 1）。画面モード切替スイッチの短押しと同じ操作で、選んだモードは DisplayConfig.txt に保存される。現在のモードは、チップ（「画面：スペクトラム」など）とボタンのアイコンで分かる |
| フォルダー | 「前フォルダー」「次フォルダー」ボタンと、フォルダーを選ぶドロップダウン（フォルダー名と曲数。名前が長いときは26文字で省略して「...」を付ける。`IndexHtml.h` の `FOLDER_NAME_MAX`）。選ぶとそのフォルダーの先頭から再生する |
| 曲名の一覧 | 再生中のフォルダーの曲名を、4曲分の高さで表示する（スクロールで残りを見る）。再生中の曲は強調表示し、曲名を押すとその曲を再生する |
| 「プレイリストを再読み込み」 | NAS を列挙し直して先頭から再生する |
| 下段 | 時刻、IPアドレス、電波強度、稼働時間、空きヒープ、バッテリ（電圧、残量、4段階のブロック。20% 以下は赤、21〜50% はオレンジ） |

画面の内容は `Project7/IndexHtml.h` が初期内容で、FATFS の `/index.html` が無いときだけ書き出す。画面を更新したときは、SFTP で `/index.html` を削除して再起動する。

追加した Web API（`Project6` の API に加えて）:

| API | 内容 |
|---|---|
| `/api/tracks?f=N` | フォルダー N の曲名の一覧（先頭の曲の位置 `start` と、曲名 `n`） |
| `/api/track?i=N` | プレイリスト内の位置 N（0始まり）の曲を再生する |
| `/api/mode` | 再生モードを次へ切り替える。`/api/mode?v=0-3` で指定（0: 通常、1: フォルダーリピート、2: フォルダーランダム、3: 1曲リピート） |
| `/api/display` | AMOLED 画面の表示モードを次へ切り替える。`/api/display?v=1-3` で指定（1: スペクトラム、2: VUメーター、3: 時刻） |
| `/api/status` | `display_mode`（表示モード）、`mode`（再生モード）、`battery_mv`（電圧 mV）、`battery_pct`（残量 %）、`battery_blocks`（ブロック数 0〜4）を追加 |

### SFTP接続（WinSCP）

設定ファイル（`nas.txt`、`playlist.txt`、`ipconfig.txt`、`DisplayConfig.txt`、`index.html`）は、SFTP で読み書きする。WinSCP の場合は次のように設定する。

<img src="_Doc/WebImage/WinSCP_Image1.jpg" alt="WinSCP のログイン画面" width="480">

| 項目 | 値 |
|---|---|
| 転送プロトコル | SFTP |
| ホスト名 | ボードのIP（初期値は 192.168.1.229） |
| ポート番号 | 22 |
| ユーザー名 / パスワード | `config.h` の `SFTP_USER` / `SFTP_PASSWORD`（`/ipconfig.txt` があればその内容） |

接続すると、ボード内蔵の FATFS のルート（`/`）が右側に表示される。左側がパソコン側のフォルダーで、ファイルをドラッグして転送する。

<img src="_Doc/WebImage/WinSCP_Image2.jpg" alt="WinSCP のファイル一覧" width="720">

- `nas.txt` は、アップロードすると自動で読み直す。`playlist.txt` は、再生元として使っている間（NASを使えないとき）に更新すると自動で読み直す。NASで再生中のときは、NASに接続できず切り替わるときに読む
- `DisplayConfig.txt`、`ipconfig.txt` は、アップロード後に再起動すると反映される
- `nasPlayList.txt`（Project7 が作る曲一覧）は編集しない。削除すると次の起動で作り直す
- `index.html` を変えたいときは、削除して再起動すると初期内容で作り直す

## ライセンス

このリポジトリのソースコードは [MIT License](LICENSE) で公開します。同梱している第三者のコードとフォントは、それぞれのライセンスに従います（[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) を参照）。

- 曲データ（`_music/`）はリポジトリに含みません。
