# Project10：Bluetooth 受信係

初代 ESP32（ESP32-WROOM-32）でスマートフォンの音声を Bluetooth（A2DP）で受信し、I2S で本体（Project9、LilyGo T-Display-S3 AMOLED）へ送るプログラムです。本体は受信した音声を PCM5102A から出力します。

ESP32-S3 は A2DP に対応していないため、受信を別のマイコンで行います。

<img src="../_Doc/ESP32_WROOM32/sampleImage/esp32_board.jpg" alt="受信係の ESP32 開発ボード" width="300">

## 使い方

1. 受信係と本体の電源を入れます。
2. 本体の再生/一時停止スイッチを長押しして、Bluetooth 入力モードにします。
3. スマートフォンの Bluetooth 設定で「StellaOne-Player」に接続し、音楽を再生します。
4. もう一度長押しすると、通常の再生に戻ります。

### 本体との通信が無い場合

本体からのコマンドが3分間届かないと、受信係は待機（スリープ）に入り、スマートフォンを切断します（本体の電源が急に切れた場合など）。本体が起動して Bluetooth 入力モードになると、受信係は起きて再接続します。本体とつながずに受信係だけを起動した場合も、3分で待機します。

### LED の表示

受信係の GPIO32 と GPIO33 に LED を接続すると、状態を確認できます（GPIO → 抵抗 1〜2kΩ → LED のアノード、カソードは GND）。LED が無くても動作します。点灯の明るさは PWM で 25% にしています。変える場合は、`Project10.ino` の `LED_BRIGHTNESS_PERCENT` を修正します。

GPIO32 の LED（起動状態）:

| LED | 状態 |
|---|---|
| 消灯 | 待機（スリープ）中 |
| 点灯 | 起動中（Bluetooth 入力モード、ファームウェアの更新中） |

GPIO33 の LED（接続状態）:

| LED | 状態 |
|---|---|
| 消灯 | Bluetooth オフ（待機中）、またはスマートフォンの接続待ち |
| ゆっくり点灯して消える（約3秒周期） | スマートフォンと接続中 |
| 点滅 | ファームウェアの更新中 |

接続状態とサンプリング周波数は、受信係のシリアル出力（115200 bps）で確認できます。

本体の次/前フォルダースイッチで、曲送り・曲戻しができます。スマートフォンで再生中の曲名とアーティスト名は、本体の画面と Web 画面に表示されます。動作の詳細は [Project9 の README](../Project9/README.md) を参照してください。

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
arduino-cli compile --fqbn esp32:esp32:esp32:PartitionScheme=min_spiffs --libraries <リポジトリ>/libraries Project10
arduino-cli upload --fqbn esp32:esp32:esp32:PartitionScheme=min_spiffs -p <ポート> Project10
```

Arduino IDE を使う場合は、ボードに「ESP32 Dev Module」、Partition Scheme に「Minimal SPIFFS (1.9MB APP with OTA/128KB SPIFFS)」を選びます。

### 書き込みの自動化

ボードによっては自動で書き込みモードに入れず、`Wrong boot mode detected` で失敗します。その場合は、書き込みが始まるまで BOOT ボタンを押し続けます。

EN と GND の間に 1µF の電解コンデンサ（＋を EN、−を GND）を付けると、BOOT ボタンの操作が不要になります。

USB シリアルが CP2102 のボードは、Windows にドライバー（Silicon Labs CP210x）のインストールが必要な場合があります。

## 本体からのファーム更新

一度 USB で書き込めば、以後は本体（Project9）から UART 経由で更新できます。配線の追加は不要です。

### 更新の手順

1. `Project10.ino` の `FW_VERSION` を新しい番号にします（3桁の数字。`100` が 1.00、`101` が 1.01）。
2. コンパイルします。`--build-path <出力先>` を付けると、出力先に `Project10.ino.bin` ができます。
3. `Project10.ino.bin` を `esp32fw_101.bin`（番号は手順1と同じ）という名前にします。`merged.bin` や `bootloader.bin` は使えません。
4. SFTP（WinSCP）で、本体の `/BACKUP/esp32fw/` にコピーします（[ファイルの格納場所](#本体のファイル構成)）。
5. 本体を再起動します。Bluetooth 入力モードで起動した場合は、更新を終えてから Bluetooth 入力が使えるようになります。

### 更新の流れ

本体は、起動（スリープからの復帰を含む）のたびに1回確認します。更新ファイルが無ければ、左側の赤い線のとおり、そのまま通常の動作に進みます。

![本体からのファーム更新のフローチャート](fw_update.svg)

- 更新が無い場合も、失敗した場合も、最後は通常の動作に進みます。
- 受信係の応答が無い場合と、確認の途中で Bluetooth 入力に切り替えた場合は、更新せずに通常の動作を続けます（図では省略）。
- 更新中に本体がスリープした場合は、更新を中止して、次の起動でやり直します。失敗の回数には数えません。

### 受信係のプログラムの切り替え

受信係の ROM（フラッシュメモリー）には、プログラムを置く領域が2つあります。動作中のプログラムは残したまま、もう片方の領域に新しいプログラムを書き込みます。

![受信係のプログラム領域と更新のブロック図](fw_rom.svg)

| 記号 | 内容 |
|---|---|
| ① 元 | 更新前のプログラム。通常はこちらで動作する |
| ② 新 | 本体から UART で受け取った、更新後のプログラム |
| 起動先 | 次の起動で使う領域の記録。②の書き込みと検証に成功したときだけ、②に切り替える |

- 赤い枠は、動作中のプログラムを表します。
- 書き込みに失敗した場合は、起動先を変えないため、①のまま動作します。
- ②で起動できなかった場合は、自動で①に戻ります（②がバージョン 1.08 以降の場合）。
- 次の更新では役割が入れ替わり、②で動作しながら①の領域に書き込みます。

### 本体のファイル構成

受信係の bin ファイルは、本体の **`/BACKUP/esp32fw/`** に置きます。フォルダーは、本体の起動時に自動で作られます。

```
/
├─ BACKUP/
│   └─ esp32fw/              ★ bin ファイルの格納場所
│       ├─ esp32fw_108.bin   ★ 受信係のプログラム（108 = バージョン 1.08）
│       ├─ update.log
│       ├─ update.log.old
│       └─ update.state
├─ Log/
│   └─ boot.log
├─ DisplayConfig.txt
├─ index.html
├─ ipconfig.txt
├─ nas.txt
├─ nasPlayList.txt
├─ playlist.txt
└─ NotoSansJP24.vlw
```

| ファイル | 内容 | 用意する方法 |
|---|---|---|
| **`/BACKUP/esp32fw/esp32fw_xxx.bin`** | 受信係のプログラム（xxx は3桁のバージョン番号） | **SFTP でコピーする** |
| `/BACKUP/esp32fw/update.log` | ファーム更新の結果と、失敗の理由 | 自動で作成 |
| `/BACKUP/esp32fw/update.log.old` | 古いログ（`update.log` が 8KB を超えると移す） | 自動で作成 |
| `/BACKUP/esp32fw/update.state` | ファーム更新に失敗した回数（更新に成功すると消える） | 自動で作成 |
| `/Log/boot.log` | 起動とスリープの記録 | 自動で作成 |
| `/DisplayConfig.txt` | 表示モード、明るさ | 自動で作成 |
| `/index.html` | Web 画面 | 自動で作成 |
| `/ipconfig.txt` | IP アドレス、SFTP のユーザー名とパスワード | 自動で作成 |
| `/nas.txt` | NAS と DLNA の接続先 | 自動で作成 |
| `/nasPlayList.txt` | NAS の曲の一覧 | 自動で作成 |
| `/playlist.txt` | URL のプレイリスト | 自動で作成 |
| `/NotoSansJP24.vlw` | 曲名の日本語フォント | SFTP でコピーする（任意） |

設定ファイルの書き方と SFTP の接続方法は、[Project9 の設定ファイル](../Project9/settings.md)を参照してください。

### 更新の条件と動作

| 項目 | 内容 |
|---|---|
| 更新する条件 | ファイル名の番号が、受信係の番号より大きいときだけ。同じか小さい場合は更新しない（古い版に戻すときは USB で書き込む） |
| 複数のファイル | 一番大きい番号を使う |
| 所要時間 | 約1分（再挑戦は約2分） |
| 本体の画面 | 更新中は `Updating BT receiver... N%`、終わると `BT receiver updated` または `BT receiver update failed` |
| 更新中の操作 | 通常の再生では音楽の再生を続けられる。Bluetooth 入力には切り替えられない |
| 失敗したとき | 受信係は前のプログラムで起動する。本体の `/BACKUP/esp32fw/update.log` に理由を記録する |
| くり返しの防止 | 同じファイルで3回失敗すると、以後は試さない。不正なファイルの場合と、書き込めたのに新しいバージョンで起動しなかった場合は、1回で試すのをやめる。ファイルを差し替えるか、`update.state` を削除すると再び試す |

バージョン 1.08 以降は、更新した直後の起動で Bluetooth を起動できることを確認してから、新しいプログラムを確定します。起動できない場合や、途中で止まった場合は、前のプログラムに自動で戻ります。

更新機能が無い版（バージョン 1.00 より前）のプログラムには、戻せません。

## 使用ライブラリ

[ESP32-A2DP](https://github.com/pschatzmann/ESP32-A2DP) v1.8.12（Phil Schatzmann、Apache License 2.0）
