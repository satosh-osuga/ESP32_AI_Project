# ESP32_AI_Project

ESP32-S3 の Arduino IDE スケッチ集。

**[資料一覧（画面の表示サンプル、仕様、配線図）](https://satosh-osuga.github.io/ESP32_AI_Project/)**

| フォルダ | 内容 |
|---|---|
| [`Project7/`](Project7/README.md) | ネットワーク音楽プレーヤー（T-Display-S3 AMOLED版） |
| [`Project8/`](Project8/README.md) | iPhone 用カメラシャッターリモコン（T-Display-S3 AMOLED版） |
| [`Project9/`](Project9/README.md) | ネットワーク音楽プレーヤー（Project7 に Bluetooth 入力などを追加した版） |
| [`Project10/`](Project10/README.md) | Project9 の Bluetooth 受信係（ESP32-WROOM-32 用） |
| [`Project11/`](Project11/README.md) | 時計・天気・地震情報と Wi-Fi 電波強度測定器（T-Display-S3 AMOLED版） |
| [`Project12/`](Project12/README.md) | LM92 温度測定（ESP32-WROOM-32 用） |
| [`Project13/`](Project13/README.md) | マンデルブロ集合の分散計算（T-Display-S3 AMOLED と ESP32-WROOM-32 1〜3枚用） |
| [`Project14/`](Project14/README.md) | 迷路の自動対戦（T-Display-S3 AMOLED と ESP32-WROOM-32 の2枚用） |
| [`Project15/`](Project15/README.md) | 簡易デジタルオシロスコープ（T-Display-S3 AMOLED と ESP32-WROOM-32 の2枚用） |
| [`Project16/`](Project16/README.md) | Web 画面の将棋（ESP32-S3 DevKit 用。ESP32-WROOM-32 を追加すると2枚で対戦） |
| [`Project17/`](Project17/README.md) | 内蔵温度センサーの温度計（ESP32-S3 DevKit 用。Project4 の回路を使用） |
| [`Test/`](Test/README.md) | Project1～Project6（ESP32-S3 DevKit 用） |
| `libraries/` | 同梱ライブラリ（`esp_audio_codec`: Project7 と Project9、`ESP32-A2DP`: Project10、`usb_host_msc`: UsbMemoryTest） |
| `tools/` | 補助ツール（[再生テスト用の音声ファイル変換](tools/convert_audio/README.md)、[将棋の評価の点を求める道具](tools/shogi_eval/README.md)） |
| `_Doc/` | ボードの仕様まとめ、画像などの資料 |

## Project7 - ネットワーク音楽プレーヤー

<img src="_Doc/T-DisplayS3-AMOLED/sampleImage/2026-12-08%2019.40.34.jpg" alt="VUメーター表示" width="400"> <img src="_Doc/T-DisplayS3-AMOLED/sampleImage/2026-12-08%2021.09.55.jpg" alt="スクリーンセーバー表示" width="400">

LILYGO T-Display-S3 AMOLED V1.0（1.91インチ、タッチなし）と PCM5102A を使う。

- NAS（SMB）または DLNA サーバーの音楽を再生（MP3 / FLAC / AAC / M4A、最大 24 bit / 96 kHz）
- 画面表示は4種類（スペクトラム、VUメーター、時刻、スクリーンセーバー）
- ブラウザーから操作（曲とフォルダーの選択、シーク、音量、再生モード）
- スイッチ操作、バッテリー駆動、ディープスリープ

詳しい説明: [目次](Project7/README.md) ／ [画面](Project7/screens.md) ／ [Web画面と API](Project7/web.md) ／ [設定ファイル](Project7/settings.md)

### 再生できる形式

| 形式 | 量子化ビット数 | サンプリング周波数 |
|---|---|---|
| MP3 | 16 bit | 48 kHz まで |
| FLAC | 16 / 24 bit | 96 kHz まで |
| FLAC | 32 bit | 48 kHz まで |
| AAC（ADTS 形式の `.aac`。AAC-LC / HE-AAC） | 16 bit | 96 kHz まで |
| M4A（中身が AAC） | 16 bit | 96 kHz まで |
| M4A（中身が ALAC） | 16 / 24 bit（32 bit は 48 kHz まで） | 96 kHz まで |

### 配線

[配線図（ピン番号つき）](https://satosh-osuga.github.io/ESP32_AI_Project/_Doc/Project7_Wiring.html)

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
| 画面輝度切替 | GPIO14 | 6段階で切り替え |
| 画面モード切替 | GPIO13 を短く押す | スペクトラム → VUメーター → 時刻 → スクリーンセーバー の順に切り替え（離したときに切り替わる） |
| スリープ / 復帰 | GPIO13 | 約0.7秒の長押しでスリープ、押すと復帰 |
| 前フォルダー / 次フォルダー | GPIO39 / GPIO1 | 前後のフォルダーの先頭曲へ |

バッテリー診断画面で VSYS の電圧を表示する場合は、VSYS → 100kΩ → GPIO2 → 100kΩ → GND と接続して 1/2 に分圧する（GPIO2 と GND の間に 0.1μF を追加すると値が安定する）。VSYS を GPIO2 に直接つないではいけない。

スイッチの配線は GPIO → スイッチ → GND（内蔵プルアップを使用）。

### セットアップ

1. `Project7/config.example.h` を `Project7/config.h` としてコピーし、WiFiのSSID・パスワードとSFTPのパスワードを書き換える（IP初期値は 192.168.1.229）
2. Arduino IDE のライブラリマネージャで「GFX Library for Arduino」と「TFT_eSPI」をインストールする。さらに、`libraries/esp_audio_codec` フォルダを、スケッチブックの `libraries` フォルダ（通常は `ドキュメント/Arduino/libraries`）へコピーする（`arduino-cli` では `--libraries libraries` を指定すればコピー不要）
3. [Project6](Test/README.md) と同じ設定（ESP32S3 Dev Module / USB CDC On Boot: Enabled / Flash 16MB / PSRAM OPI / Partition Scheme「16M Flash (3MB APP/9.9MB FATFS)」）で書き込む。自動で書き込みモードに入らないときは、BOOT を押したまま RST を押して離し、その後 BOOT を離す

## Project9 / Project10 - Bluetooth 入力に対応したプレーヤー

<img src="_Doc/T-DisplayS3-AMOLED/sampleImage/2026-12-26%2020.48.59.jpg" alt="Project9 と Project10 の基板" width="400"> <img src="_Doc/T-DisplayS3-AMOLED/sampleImage/2026-12-26%2020.51.51.jpg" alt="Bluetooth 入力中の本体画面（VUメーター）" width="400">

Project9 は、Project7 の機能に次を追加したプレーヤーです。再生できる形式、PCM5102A とスイッチの配線は Project7 と同じです。

- スマートフォンの音を Bluetooth で受けて再生（Project10 を書き込んだ ESP32-WROOM-32 を追加）
- 漢字とカタカナの曲名表示（日本語フォントを本体にコピーした場合）
- 星空のスクリーンセーバー、無音が3分続いたときの自動スリープ

### システム構成

![Project9 システム構成図](_Doc/Project9_System.svg)

赤の実線は音声（WiFi、I2S、アナログ）、赤の破線は Bluetooth の音声、灰色は操作・設定・通信を表す。[HTML 版](https://satosh-osuga.github.io/ESP32_AI_Project/_Doc/Project9_System.html)

| 機器 | 役割 |
|---|---|
| 本体（LilyGo T-Display-S3 AMOLED、ESP32-S3） | 曲の受信とデコード、画面表示、Web 画面、SFTP、スリープ。Bluetooth 入力モードでは、受信係の音声を再生する |
| 受信係（ESP32-WROOM-32） | スマートフォンの音声を Bluetooth（A2DP）で受け、I2S で本体へ送る。ESP32-S3 は A2DP に対応していないため、別のマイコンで受ける |
| PCM5102A | I2S のデジタル音声をアナログに変換する（DAC） |
| ヘッドホンアンプ（LME49721 + BUF602） | ヘッドホンを鳴らす（[回路図](https://satosh-osuga.github.io/ESP32_AI_Project/_Doc/HeadphoneAmp_LME49721_BUF602.html)。実機で動作を確認済み）。スピーカー系につなぐ場合は使わない |
| スイッチ（7個）と本体のボタン | 音量、再生/一時停止、フォルダー移動、表示モード、明るさ。長押しで Bluetooth 入力とスリープ |
| LiPo 電池 | 本体の電源（任意）。USB 接続中は充電する。電圧は画面に表示し、下がるとスリープする |

| 経路 | 方式 | 内容 |
|---|---|---|
| 取得元 → 本体 | WiFi（SMB2/3、DLNA、HTTP / HTTPS） | MP3、FLAC、AAC、M4A を受信してデコードする |
| パソコン・スマートフォン ⇔ 本体 | WiFi（HTTP、SFTP） | Web 画面での操作と状態の表示。SFTP で設定ファイル、日本語フォント、受信係のファームを転送する |
| NTP サーバー → 本体 | WiFi（NTP） | 時刻を合わせる（画面の時計、ログの時刻） |
| スマートフォン → 受信係 | Bluetooth（A2DP、AVRCP） | SBC 形式、44.1 / 48 kHz の音声。曲名、音量、曲送りもやり取りする |
| 受信係 → 本体 | I2S（受信係がマスター） | 16 bit、ステレオの音声 |
| 本体 ⇔ 受信係 | UART（115200 bps） | 音量の連動、曲名、曲送り、待機の指示、ファーム更新 |
| 本体 → PCM5102A | I2S（本体がマスター） | 32 bit、ステレオ。音量は本体でかける |
| PCM5102A → ヘッドホンアンプ | アナログ（L、R、AGND） | 最大 2.1 Vrms |

電源は、本体と受信係でそれぞれ別の USB から取る（電源線どうしは接続せず、GND だけを共通にする）。本体は LiPo 電池でも動作する。PCM5102A は本体の VSYS から、ヘッドホンアンプは 3.3V の電源から供給する。

### 資料

| 資料 | 内容 |
|---|---|
| [Project9 の目次](Project9/README.md) | 機能の説明、画面、Web 画面、設定ファイル、タスク構成 |
| [Project10 の README](Project10/README.md) | 受信係の配線、書き込み、ファームウェアの更新、LED の表示 |
| [接続仕様](Project9/bluetooth.md) | 本体と受信係の通信 |
| [システム構成図（HTML 版）](https://satosh-osuga.github.io/ESP32_AI_Project/_Doc/Project9_System.html) | 上の図と表 |
| [配線図（ピン番号つき）](https://satosh-osuga.github.io/ESP32_AI_Project/_Doc/Project9_Wiring.html) | スイッチ、PCM5102A、Bluetooth 受信係の接続 |

### セットアップ

1. 本体: 「Project7」のセットアップと同じ手順で、`Project7` を `Project9` に読み替えて設定し、書き込む（`Project9/config.example.h` を `Project9/config.h` としてコピーする）
2. 受信係（Bluetooth 入力を使う場合）: [Project10 の書き込み方法](Project10/README.md#書き込み方法)に従って書き込み、配線する

## ライセンス

このリポジトリのソースコードは [MIT License](LICENSE) で公開します。同梱している第三者のコードとフォントは、それぞれのライセンスに従います（[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) を参照）。

- 曲データ（`_music/`）はリポジトリに含みません。
