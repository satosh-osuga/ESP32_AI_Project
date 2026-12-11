# Project10：Bluetooth 受信係

初代 ESP32（ESP32-WROOM-32）でスマートフォンの音声を Bluetooth（A2DP）で受信し、I2S で本体（Project9、LilyGo T-Display-S3 AMOLED）へ送るプログラムです。本体は受信した音声を PCM5102A から出力します。

ESP32-S3 は A2DP に対応していないため、受信を別のマイコンで行います。

<img src="../_Doc/ESP32_WROOM32/sampleImage/esp32_board.jpg" alt="受信係の ESP32 開発ボード" width="300">

## 配線

| 受信係（ESP32） | 本体（ESP32-S3） | 信号 |
|---|---|---|
| GPIO26 | GPIO15 | BCLK |
| GPIO25 | GPIO16 | LRCK |
| GPIO22 | GPIO44 | DATA |
| GND | GND | 共通グラウンド |
| GPIO17 | GPIO3（直列 1kΩ） | UART（受信係 → 本体） |
| GPIO16 | GPIO43（直列 1kΩ） | UART（本体 → 受信係） |

UART は、音量の連動、曲送り、待機の制御に使います。配線図と通信コマンドは [接続仕様](../Project9/bluetooth.md) を参照してください。

電源は、それぞれ別の USB から供給します。電源線どうしは接続しません。

I2S は受信係がマスター、本体がスレーブで、形式は 16bit・ステレオ（Philips 形式）です。

## 書き込み方法

ライブラリは、リポジトリの `libraries/ESP32-A2DP` を使います。追加のインストールは不要です。

```
arduino-cli compile --fqbn esp32:esp32:esp32:PartitionScheme=huge_app --libraries <リポジトリ>/libraries Project10
arduino-cli upload --fqbn esp32:esp32:esp32:PartitionScheme=huge_app -p <ポート> Project10
```

Arduino IDE を使う場合は、ボードに「ESP32 Dev Module」、Partition Scheme に「Huge APP」を選びます。

### 書き込みの自動化

ボードによっては自動で書き込みモードに入れず、`Wrong boot mode detected` で失敗します。その場合は、書き込みが始まるまで BOOT ボタンを押し続けます。

EN と GND の間に 1µF の電解コンデンサ（＋を EN、−を GND）を付けると、BOOT ボタンの操作が不要になります。

USB シリアルが CP2102 のボードは、Windows にドライバー（Silicon Labs CP210x）のインストールが必要な場合があります。

## 使い方

1. 受信係と本体の電源を入れます。
2. 本体の再生/一時停止スイッチを長押しして、Bluetooth 入力モードにします。
3. スマートフォンの Bluetooth 設定で「StellaOne-Player」に接続し、音楽を再生します。
4. もう一度長押しすると、通常の再生に戻ります。

接続状態とサンプリング周波数は、受信係のシリアル出力（115200 bps）で確認できます。

本体の次/前フォルダースイッチで、曲送り・曲戻しができます。スマートフォンで再生中の曲名とアーティスト名は、本体の画面と Web 画面に表示されます。動作の詳細は [Project9 の README](../Project9/README.md) を参照してください。

## 使用ライブラリ

[ESP32-A2DP](https://github.com/pschatzmann/ESP32-A2DP) v1.8.12（Phil Schatzmann、Apache License 2.0）
