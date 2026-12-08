# ESP32_AI_Project

ESP32-S3 の Arduino IDE スケッチ集。

**[資料一覧（画面の表示サンプル、仕様、配線図）](https://satosh-osuga.github.io/ESP32_AI_Project/)**

| フォルダ | 内容 |
|---|---|
| [`Project7/`](Project7/README.md) | ネットワーク音楽プレーヤー（T-Display-S3 AMOLED版） |
| [`Project8/`](Project8/README.md) | iPhone 用カメラシャッターリモコン（T-Display-S3 AMOLED版） |
| [`Test/`](Test/README.md) | Project1～Project6（ESP32-S3 DevKit 用） |
| `libraries/` | Project7 が使う同梱ライブラリ（`esp_audio_codec`） |
| `tools/` | 補助ツール（[再生テスト用の音声ファイル変換](tools/convert_audio/README.md)） |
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
2. Arduino IDE のライブラリマネージャで「GFX Library for Arduino」をインストールする。さらに、`libraries/esp_audio_codec` フォルダを、スケッチブックの `libraries` フォルダ（通常は `ドキュメント/Arduino/libraries`）へコピーする（`arduino-cli` では `--libraries libraries` を指定すればコピー不要）
3. [Project6](Test/README.md) と同じ設定（ESP32S3 Dev Module / USB CDC On Boot: Enabled / Flash 16MB / PSRAM OPI / Partition Scheme「16M Flash (3MB APP/9.9MB FATFS)」）で書き込む。自動で書き込みモードに入らないときは、BOOT を押したまま RST を押して離し、その後 BOOT を離す

## ライセンス

このリポジトリのソースコードは [MIT License](LICENSE) で公開します。同梱している第三者のコードとフォントは、それぞれのライセンスに従います（[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) を参照）。

- 曲データ（`_music/`）はリポジトリに含みません。
