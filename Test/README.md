# Project1～Project6、UsbMemoryTest

ESP32-S3 DevKit（Flash 16MB / PSRAM 8MB）用の Arduino IDE スケッチ。Project7（T-Display-S3 AMOLED版）の説明と、ライセンスは [リポジトリの README](../README.md) を参照。

記載しているファイルのパスは、リポジトリの最上位フォルダからの位置。

## 共通の Arduino IDE 設定

全プロジェクトで次を設定して書き込む。プロジェクトごとの追加の設定は、各セットアップに記載する。

- Board: ESP32S3 Dev Module
- Flash Size: 16MB
- PSRAM: OPI PSRAM

見出しを押すと、各プロジェクトの説明が開く。

<details>
<summary><h2>Project1 - WiFi + FTPサーバー</h2></summary>

固定IPでWiFiに接続し、内蔵Flash（LittleFS）上のファイルをFTPS（暗黙的TLS）で読み書きできるようにする。

### セットアップ

1. `Test/Project1/config.example.h` を `Test/Project1/config.h` としてコピーし、WiFiのSSID・パスワードとFTPのパスワードを書き換える
2. Arduino IDE を[共通の設定](#共通の-arduino-ide-設定)にして書き込む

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

</details>

<details>
<summary><h2>Project2 - WiFi + SFTPサーバー（FATFS）</h2></summary>

固定IP（192.168.1.224）でWiFiに接続し、内蔵Flash上のFATFSをSFTPで読み書きできるようにする。時刻はNTP（JST）で取得する。

### セットアップ

1. `Test/Project2/config.example.h` を `Test/Project2/config.h` としてコピーし、WiFiのSSIDとパスワード、SFTPのパスワードを書き換える
2. Arduino IDE を[共通の設定](#共通の-arduino-ide-設定)にして書き込む（`partitions.csv` がスケッチ内にあるため自動で使われる）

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

</details>

<details>
<summary><h2>Project3 - WiFi + 簡易Webサーバー（FATFS）</h2></summary>

固定IPでWiFiに接続し、`WebServer` ライブラリで簡易Webサーバー（ポート80）とSFTPサーバー（ポート22、Project2と同じ実装）を動かす。`/index.html` はFATFSに格納し、NTPで時刻を取得してWS2812で状態を表示する。

### セットアップ

1. `Test/Project3/config.example.h` を `Test/Project3/config.h` としてコピーし、WiFiのSSID・パスワードを書き換える（IP初期値は 192.168.1.225）
2. Arduino IDE を[共通の設定](#共通の-arduino-ide-設定)にし、Partition Scheme は `Test/Project3/partitions.csv`（FATFS領域 約9.9MB）を使って書き込む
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

</details>

<details>
<summary><h2>Project4 - ネットワーク音楽プレーヤー（PCM5102A / I2S）</h2></summary>

Project3（WiFi・Webサーバー・SFTP・NTP・LED）から派生。再生の処理は Project9 に合わせてある（画面、Bluetooth、電池は除く）。NAS（SMB、DLNA）の曲、またはHTTP/HTTPSのURLを、PCM5102A DACでステレオ再生する。

### システム構成図

![Project4 システム構成図](../_Doc/Project4_System.svg)

赤の線は音声（WiFi、I2S）、灰色の線は操作・設定・通信・表示・電源を表す。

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
2. `partitions.csv` を使い、外部ライブラリは `libraries/`（`esp_audio_codec`）を指定してコンパイルする（`--libraries d:/ESP32_AI_Project/libraries`）。MP3デコーダ minimp3（CC0）と libsmb2（LGPL-2.1、`src/libsmb2/`）は同梱
3. SFTPで `/nas.txt`（NAS・DLNAの接続先）または `/playlist.txt`（URL一覧）を編集してアップロードする（初回起動時に雛形を自動作成）
4. `http://192.168.1.226/` で再生状態の確認・操作ができる

### 白色LED

| LED | ピン | 表示 |
|---|---|---|
| 再生中 | GPIO1 | 再生中はPWMでなめらかに明暗を繰り返す（暗→明500ms、明→暗500ms）。停止・一時停止・読み込み中は消灯 |
| WiFi | GPIO2 | WiFi接続中は点灯（PWM。明るさは `LED_MAX_DUTY`）、それ以外は消灯 |

配線: 3.3V → 抵抗（330Ω〜1kΩ） → LEDアノード、カソード → GPIO。GPIOがLOWで点灯する。
PWM（5kHz、8bit）で駆動し、LOW点灯なのでデューティを反転して出力する。明暗の更新は専用タスクが15msごとに行う。

### 基板のLED（WS2812 / GPIO48）

再生中だけ点灯し、再生中でないとき（停止、一時停止、スリープ前）は消灯する。再生中の音声を1024点のFFTで解析し、音の重心（低域20〜250Hz、中域250Hz〜2.5kHz、高域2.5kHz〜16kHz の強さの重み）から色相を決める。低域寄りは赤、中域寄りは緑、高域寄りは青で、彩度は最大にするため白にはならない。明るさは「いまの強さ − 直近の平均の強さ」で決め、平均より強い分だけ光る（ビートで光り、平均に戻ると減衰する）。明るさと色相は一次遅れで変えるので、ゆっくり滑らかに変化する。

- 調整値は、FATFS の `/LedConfig.txt` に書く（無ければ初期値で自動作成する。SFTP で編集して再起動すると反映される。古いファイルに新しい項目が無いときは、末尾に追記する）。`Brightness`（最大輝度 0〜100、初期値20）、`RiseMs`（明るくなる時定数、初期値200）、`FallMs`（消える時定数、初期値800）、`HueMs`（色相の追従、初期値600）、`AvgMs`（平均を取る時定数 100〜10000、初期値1500）、`Gain`（感度 0.1〜20、初期値4.0）、`BaseV`（最低の明るさ 0〜50 %、初期値0）。`SpecFloorDb`（Web のスペクトラムで0にする大きさ -120〜-20 dB、初期値-70）、`SpecTopDb`（255にする大きさ -60〜0 dB、初期値-15）、`SpecTiltDb`（高音の持ち上げ 0〜6 dB/oct、初期値3）。範囲外の値や読めない行は無視して初期値を使う
- ファイルが無いときの初期値と更新間隔は `config.h` の `LED_BRIGHTNESS_PERCENT`、`LED_FX_RISE_MS`、`LED_FX_FALL_MS`、`LED_FX_HUE_MS`、`LED_FX_AVG_MS`、`LED_FX_GAIN`、`LED_FX_BASE_PERCENT`、`LED_FX_UPDATE_MS`
- 帯域の補正値と dB の範囲は `Spectrum.h` の `SPECTRUM_BAND_GAIN_DB`、`SPECTRUM_FLOOR_DB`、`SPECTRUM_TOP_DB`
- FFTは、出力タスクとは別の低優先度タスク（core 0）で行う

### OLED（曲名・スペクトラム）

aitendo の IFB-095BWNNJ9-SPI（0.95インチ、96×64ドット、カラー、SSD1332、SPI）に、曲名とスペクトラムを表示する。つながなくても、ほかの動作は変わらない。

| OLED | ESP32-S3 |
|---|---|
| 1 VDD | 3V3（5Vは不可。最大定格3.5V） |
| 3 RES | GPIO8 |
| 4 CS | GPIO10 |
| 5 DC | GPIO9 |
| 6 CLK | GPIO12 |
| 8 MOSI | GPIO11 |
| 10 GND | GND |
| 2, 9 NC / 7 MISO | つながない |

VDD と GND の間に、0.1µF と 10µF のコンデンサを OLED の近くで入れる。ピンは `config.h` の `OLED_*_PIN` で変更できる。

<img src="../_Doc/ESP32S3-DevKitC/sampleImage/OLED_Project4.jpg" alt="OLED の表示（再生中。曲名とスペクトラム）" width="330"> <img src="../_Doc/ESP32S3-DevKitC/sampleImage/OLED_Project4_Pause.jpg" alt="OLED の表示（一時停止中。PAUSE の枠）" width="330">

左は再生中、右は一時停止中の画面。

| 場所 | 表示 |
|---|---|
| 上 | 曲名（日本語可。全角で8文字まで。長いときは2秒止まってから左へ流れる） |
| 下 | スペクトラム（10本×10段） |
| スペクトラムに重ねる枠（角丸、背景は黒） | 音量を変えた直後の3秒は音量のグラフ（20ブロック、1ブロックが5）。一時停止中は `PAUSE`。スリープの前の2秒は `SLEEP`（音量と `PAUSE` より優先）。それ以外のときは枠を出さない |

「次の曲」スイッチの長押しで、時刻の画面に切り替わる。もう一度長押しすると戻る。上段は時刻（`HH:MM`、7セグメント風、スカイブルー）、下段は左右（L・R）の音の大きさを示す横のレベルバー（各20ブロック）。

<img src="../_Doc/ESP32S3-DevKitC/sampleImage/OLED_Project4_Clock.jpg" alt="OLED の時刻の画面（上段に時刻、下段に左右のレベルバー）" width="330">

- 時刻の画面では、曲名、スペクトラム、`PAUSE` は出さない。音量を変えた直後の3秒は、下段をレベルバーの代わりに音量の枠にする。スリープの前の `SLEEP` も同じ場所に出す
- レベルバーは、音量を適用する前の音の実効値（dBFS）。色の並びと動きはスペクトラムと同じ。範囲は `/LedConfig.txt` の `LevelFloorDb`（-120〜-20、初期値-40。この大きさ以下は0）と `LevelTopDb`（-60〜0、初期値-5。この大きさ以上は全点灯。上げるとバーが短くなる）で調整し、再起動で反映する
- NTP で時刻が合うまでは `--:--`。起動時とスリープからの復帰時は、通常の画面から始まる
- 焼き付きを減らすため、時刻の位置は1時間ごとに横へ0〜4ドットずらす
- 曲名のフォントは `TitleFont12.h`（Cubic 11 を変換したもの。JIS 第1・第2水準の漢字、かな、英数字など 7,298文字）。プログラムに内蔵しているので、フォントファイルの転送は不要。作り直すときは `py Test/Project4/tools/make_title_font.py`。フォントに無い文字は省く
- スペクトラムは、Web画面用の20本（200Hz〜16kHz、左右の平均）を2本ずつまとめて、大きいほうを出す。本数・色・動きはWeb画面と同じ。上昇は即時、下降は少しずつ。最高点は白で約200ms残る
- 停止と一時停止中は、バーが下がって消える。曲名は残る。スリープに入るときは表示を消す
- 明るさは `/LedConfig.txt` の `OledBrightness`（0〜100 %、初期値50、0で表示しない）、色の濃さは `OledGamma`（1.0〜4.0、初期値2.2、大きいほど濃い）。編集して再起動すると反映される
- 使っているパネルは、上から34本目の行が光らない（パネル側の不良）。その行がブロックのすき間に入るように、スペクトラムを配置している
- 描画は専用タスク（core 0、低優先度）が約30回/秒で行い、変わったブロックだけを送る。FFTは「基板のLED」の計算結果を使う

### 操作スイッチ

| SW | ピン | 機能 |
|---|---|---|
| 音量下げ | GPIO17 | 1回で5下げる（長押しで連続） |
| 音量上げ | GPIO15 | 1回で5上げる（長押しで連続） |
| 再生/停止 | GPIO16 | 短押し（離したとき）で一時停止と再開の切り替え。長押し（700ms）でスリープ。スリープからの復帰にも使う |
| 前の曲 | GPIO18 | 前の曲へ移る |
| 次の曲 | GPIO7 | 短押し（離したとき）で次の曲へ移る。長押し（700ms）で OLED の表示（通常の画面と時刻）を切り替える |

配線: GPIO → スイッチ → GND（内蔵プルアップを使用、押下でLOW）。GPIO35〜37はOPI PSRAMが使用するため使えない。スイッチは割り込みで専用タスクが処理する。起動時に押されているスイッチは、離すまで反応しない。

### スリープ

- 入り方: 再生/停止スイッチ（GPIO16）の長押し、または音も操作も無い状態が `AUTO_SLEEP_MS`（初期値3分、0で自動では寝ない）続いたとき。一時停止中と停止中は無音として数える。スイッチ、Webの操作API、SFTPの要求は操作として数える。診断画面（`/diag.html`）を表示している間も、自動では寝ない（タブが隠れているときは数えない）
- 手順: OLEDに `SLEEP` を2秒表示（音は鳴ったまま。OLEDを使っていなければ省く）→ 音をフェードアウト → LEDを消灯 → OLEDをOFF → 約1秒の間にSFTPを閉じる → `/Log/boot.log` に記録 → 再生を止めて音量を保存 → WiFiを切る → I2Sを止めて信号線をLowに固定 → ディープスリープ。手順に入ってからスリープするまでは、スイッチの操作をすべて無視する
- 復帰: 再生/停止スイッチ（GPIO16）を押す。再起動と同じ動作で、寝る前に再生していた曲の頭から始まり、再生モードも引き継ぐ（電源の入れ直しやリセットでも同じ）。復帰に使った押下を離すまで、スイッチは反応しない
- スリープ中はWiFiが切れるので、Web画面とSFTPは使えない

### 再生元

- NAS（SMB）、DLNA（MiniDLNA）、URLの `/playlist.txt` に対応する。`/nas.txt` の書き方は Project6 の「NASの設定」と同じ
- `/nas.txt` の `TYPE` は `SMB`（既定）、`DLNA`、`PLAYLIST` のいずれか。`TYPE=PLAYLIST`（大文字小文字は区別しない）にすると、`SERVER` と `SHARE` が設定されていても無視して `/playlist.txt` を再生する。NAS障害時の代替表示にはならず、通常の `playlist.txt` 再生になる。`nas.txt` を更新すると自動で切り替わる
- 曲一覧は `/nasPlayList.txt` に保存する。フォルダー、再生モード（通常、フォルダーリピート、フォルダーランダム、1曲リピート）、曲の選択、シークをWeb画面とAPIで操作できる
- URLのプレイリストは、1行1URL（`#` はコメント）。HTTPSは証明書を検証しない。`http://` から `https://` への転送は不可
- 再生できる形式: MP3、FLAC、AAC、M4A（ALAC含む）。詳細は [Project9 の README](../Project9/README.md#再生できる形式の補足)
- 音声はPSRAMのリングバッファを介して専用タスクが出力する。一時停止と再開は0.5秒のフェードを付ける。ポップ音を防ぐため、再生中の曲の切り替えとシークは短く（最長60ms）音量を下げてから行い、音の出し始めは20msで上げる。I2Sのクロックは起動直後から出し、サンプリング周波数が変わるときは無音を約100ms送ってから音を出す
- 音量は0〜100（2乗カーブ、初期値60）。NVSに保存し、再起動後も引き継ぐ
- 再生中の曲と再生モードもNVSに保存し、スリープ、リセット、電源の入れ直しの後は、その曲の頭から再生する（一時停止中だった場合も、再生が始まる）。曲は再生を始めるときに、再生モードは曲のつなぎ目か停止・一時停止中に保存する。次の場合は先頭の曲から始まる: 曲が一覧に無い、曲のパスやURLが512バイト以上、プログラムの異常終了による再起動。NASにつながらず `playlist.txt` で代替している間の曲は保存しない

### SFTP

- 同時に2接続まで。32KBを超えるファイルの転送中は再生を自動で一時停止し、転送が終わって約3秒後に再開する
- 受信データは8KBずつ書き込み、そのたびに10ms待つ。タスクウォッチドッグは20秒
- シリアル（115200 bps）で、次のコマンドを送れる（1行ずつ、改行で実行）

  | コマンド | 内容 |
  |---|---|
  | `df` | FATFSの空き容量とファイル一覧を出力する |
  | `rm <ファイル>` | ファイルを1つ、確認なしで削除する（例 `rm /index.html`）。フォルダーと、SFTPで開いているファイルは消さない。`/index.html`、`/diag.html`、設定ファイルは、次の起動時に初期内容で作り直される |
  | `reset` | 音を止め、音量と再生モードを保存して再起動する |

- 起動のたびに `/Log/boot.log` へ時刻と起動理由を追記する

### Web画面

<img src="../_Doc/ESP32S3-DevKitC/sampleImage/WebImage1.jpg" alt="プレーヤー画面" width="230"> <img src="../_Doc/ESP32S3-DevKitC/sampleImage/WebImage2.jpg" alt="フォルダーの一覧を開いたところ" width="230"> <img src="../_Doc/ESP32S3-DevKitC/sampleImage/WebImage3.jpg" alt="診断画面" width="230">

左から、プレーヤー画面、フォルダーの一覧（一覧ボタンで開く。シークバーから下の場所に重ねて出る）、診断画面（プレーヤー画面の下の「診断 開く」から移る）。

長い曲名は1行で左へ流れる。音量の下の「フォルダー・曲一覧 ▲/▼」で、曲の一覧を表示／非表示にできる（ブラウザごとに覚える）。

### Web API

`/api/status`、`/api/spectrum`、`/api/next`、`/api/prev`、`/api/pause`、`/api/rescan`、`/api/folders`、`/api/folder?i=N`、`/api/prevfolder`、`/api/nextfolder`、`/api/tracks?f=N`、`/api/track?i=N`、`/api/seek?ms=N&t=ID`、`/api/mode?v=0-3`、`/api/volume?v=0-100`、`/api/diag`、`/api/diag?cpu=1`

`/api/spectrum` は、再生中の音声の FFT 結果を、20本のバーの値（0〜255）で返す（例 `{"bars":[12,40,...],"playing":true}`）。バーは、約200Hz〜16kHz を対数に20等分する（200Hz 未満は表示しない）。Web画面は、再生中だけ約100msごとに取得して、隣り合う2本を1本にまとめて、canvas に10本×10段のブロックで描く（OLEDのスペクトラムと同じ本数・色・動き）。再生中でないときは、すべて0で `playing:false`。

診断画面（縦長）は `/diag.html`（`/diag` でも可）で、`/index.html` とは別のページ。表示中だけ取得する。CPU負荷（コア0・コア1、直近60秒のグラフ）は `/api/diag?cpu=1`（CPU負荷のみ返す軽量版）を1秒ごとに取得する。メモリ（内部ヒープの空き・最小空き・最大連続、PSRAMの空き）、WiFi電波強度（RSSIと5段階）、FATFSの空き容量は `/api/diag`（全項目）を5秒ごとに取得し、直近60秒（最大12回分）の平均を表示する（最小空きは60秒内の最小値）。プレイヤー画面の下部に「診断」リンク、診断画面に「プレイヤー」リンクがある。CPU負荷は、各コアのアイドルタスクの実行時間（FreeRTOSの実行時間統計）を経過時間と比べて求める。表示した直後の1回は、前回の測定（初回は起動）からの平均になる。

`/diag.html` もFATFSに格納し、無いときだけ初期内容（`DiagHtml.h`）で作成する。SFTPで編集でき、初期内容に戻すときは削除して再起動する。

操作のAPIは、Web画面が付ける `X-Player: 1` ヘッダーが必要。Host は本体のIPアドレスのときだけ受け付ける。

### CPUコアの分担

通信と表示はコア0、音と操作はコア1で動かす。再生の処理は優先度を高くして、Web画面やSFTPの処理が重くなっても音が途切れにくいようにしている。

| コア | 処理 | 優先度 |
|---|---|---|
| 0 | WiFi と TCP/IP の通信（ESP32 の標準機能） | 高（TCP/IP は 18） |
| 0 | LED（白色LED、WS2812）の更新と、スペクトラムの FFT | 1 |
| 0 | OLED の描画 | 1 |
| 1 | 音声の出力（I2S） | 6 |
| 1 | 操作スイッチ | 6 |
| 1 | 再生（NASなどからの読み込みとデコード） | 5 |
| 1 | メインループ（Web画面、SFTP、WiFi の接続管理） | 1 |

- 優先度は、数字が大きいほど先に動く
- FFT の計算は1か所だけで行い、結果を WS2812、OLED、Web画面で共用する
- CPU負荷の実測値（2027-01-01、48kHz の曲を再生中、約10秒間に5回測定）: コア0 が 10〜17%、コア1 が 28〜30%。96kHz の再生中と SFTP の転送中は未測定

### プログラム領域のサイズ

フラッシュ16MBを `partitions.csv` で分けて使う。2027-01-01 のプログラム（コミット e21a8c6）での使用量は次のとおり。

| 領域 | 全体 | 使用 | 空き |
|---|---|---|---|
| プログラム（app0） | 3.00MB | 1.81MB（約60%） | 1.19MB |
| 予備のプログラム領域（app1） | 3.00MB | 未使用 | 3.00MB |
| ファイル（FATFS） | 9.76MB | 0.15MB | 9.61MB |

- コンパイル時に表示される使用率（11%）は、フラッシュ全体の16MBに対する割合。プログラムの上限は app0 の3MBなので、使用量はコンパイル結果のバイト数を 3,145,728 と比べて確認する
- app1 は、無線でのプログラム更新（OTA）などに使う領域。Project4 では使っていない
- 再生中のメモリの空きは、内蔵RAMが約115KB、PSRAMが約6.6MB（全体8MB）

### 注意

- FATFSに古い `/index.html` が残っていると、旧画面が表示される。SFTPで削除して再起動すれば、新しい画面が作成される
- LED・SFTPの使い方・`/ipconfig.txt` は Project3 と同じ

</details>

<details>
<summary><h2>Project5 - Wi-Fiスピーカー（PCM5102A / I2S）</h2></summary>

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
2. Arduino IDE を[共通の設定](#共通の-arduino-ide-設定)にして書き込む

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

</details>

<details>
<summary><h2>Project6 - ネットワーク音楽プレーヤー（NAS対応・スイッチ割り込み版）</h2></summary>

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
| 再生中 | GPIO1 | 再生中はPWMでなめらかに明暗を繰り返す（暗→明500ms、明→暗500ms）。停止・一時停止・読み込み中は消灯 |
| WiFi | GPIO2 | WiFi接続中は点灯（PWM。明るさは `LED_MAX_DUTY`）、それ以外は消灯 |

配線: 3.3V → 抵抗（330Ω〜1kΩ） → LEDアノード、カソード → GPIO（LOWで点灯）。ピン番号は `config.h` で変更できる。

### セットアップ

1. `Test/Project6/config.example.h` を `Test/Project6/config.h` としてコピーし、WiFiのSSID・パスワードとSFTPのパスワードを書き換える（IP初期値は 192.168.1.228）
2. Arduino IDE を[共通の設定](#共通の-arduino-ide-設定)にし、Partition Scheme「16M Flash (3MB APP/9.9MB FATFS)」を選んで書き込む（既定の1.2MBでは入らない。領域の割り当ては `partitions.csv` が使われる）。外部ライブラリのインストールは不要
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

</details>

<details>
<summary><h2>UsbMemoryTest - USBメモリの読み込みテスト</h2></summary>

ESP32-S3 の USB 端子（GPIO19 = D-、GPIO20 = D+）を USB ホストにして、USBメモリを読めるかを確認する。USBメモリを挿すと、メーカー名、容量、音楽ファイル（MP3、FLAC、AAC、M4A）の一覧、読み込みの速さを、シリアル（UART 側、115200）に出力する。

- 対応する形式は FAT32 と FAT16。exFAT と NTFS は読めない
- USBメモリへの書き込みとフォーマットは行わない
- USBメモリには 5V が必要。DevKitC-1 の USB コネクターからは出力されないので、別に供給する
- 書き込みとログには、基板の UART 側のコネクターを使う
- WiFi と `config.h` は使わない。[共通の設定](#共通の-arduino-ide-設定)に加えて、Partition Scheme を Custom にする
- ライブラリ `libraries/usb_host_msc` が必要（`arduino-cli` では `--libraries libraries` を指定する）

</details>
