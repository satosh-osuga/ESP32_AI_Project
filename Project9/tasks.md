# タスク構成（FreeRTOS）

[Project9 の目次へ](README.md)

## ブロック図

音声の処理を Core 1、画面の描画を Core 0 に分けている。赤の太い線は音声の流れ（破線は Bluetooth 入力モードのとき）、灰色の線は操作、画面表示、受信係との通信の情報。

![Project9 のタスク構成のブロック図](tasks.svg)

## タスクの一覧

優先度は、数字が大きいほど高い。

| タスク | コア | 優先度 | スタック | 役割 | 実装 |
|---|---|---|---|---|---|
| `buttons` | 1 | 6 | 4 KB | スイッチの操作を受け付ける | `Buttons.h` |
| `audio` | 1 | 6 | 4 KB | 音を出す | `AudioOut.h` |
| `player` | 1 | 5 | 32 KB | 曲の受信とデコード、曲の一覧の作成。Bluetooth 入力モードでは、曲の代わりに受信係の音声を I2S で受ける | `Player.h`、`BtInput.h` |
| `loopTask` | 1 | 1 | 8 KB | Web 画面、SFTP、時刻合わせ、スリープ、受信係との UART 通信とファーム更新 | `Project9.ino`、`BtVolume.h`、`BtFirmware.h`、`Sleep.h` |
| `display` | 0 | 1 | 8 KB | 画面を描く | `Display.h` |
| `font` | 0 | 1 | 6 KB | 起動時に日本語フォントを PSRAM へ読み込む（終わると消える） | `TitleFont.h` |

### 動くきっかけ

| タスク | 動く間隔・きっかけ |
|---|---|
| `buttons` | 割り込みの通知があるとき。チャタリング除去、長押し、連続入力の時刻にも起床する |
| `audio` | 常時。I2S の出力待ちの間と、出力する音声が無い間は他のタスクに譲る |
| `player` | 常時。PCM バッファの空き待ちや受信待ちの間は他のタスクに譲る |
| `loopTask` | `loop()` を約 1 ms の待ちを挟んで繰り返す |
| `display` | 40 ms ごと。表示内容の確認は 100 ms ごと |

### 優先度とコアの理由

- **buttons を高くする:** 再生中や、`loop()` が Web / SFTP の処理で止まっていても、操作にすぐ反応するため。処理は短く、通常は停止している。
- **audio と player を loopTask より高くする:** 音切れを防ぐため。出力を audio に分けているので、player は出力を待たずに受信を続けられる。
- **display を Core 0 に置く:** FFT と画面転送の負荷を、再生と別のコアに分けるため。

## データの流れ

| 流れ | 内容 |
|---|---|
| player → audio | デコードした音声を、PSRAM のリングバッファで渡す |
| audio → I2S → DAC | 音量を適用して出力する |
| 受信係 → I2S → player | Bluetooth 入力モードのとき、届いた音声を同じリングバッファに入れる。音量、フェード、画面表示は通常の再生と同じ処理になる |
| 受信係 ⇔ loopTask | UART で、接続状態、音量、曲名、曲送り、待機の指示、受信係の CPU 負荷、ファームウェアをやり取りする（[接続仕様](bluetooth.md)） |
| audio / buttons / loopTask → loopTask | 音が出た時刻と操作した時刻を記録し（`activityNote()`）、3分間更新が無ければ `loop()` がスリープを実行する |
| audio → display | 音量を適用する前の波形をコピーする（`spectrumFeed()`）。FFT と実効値の計算は display が行う |
| buttons / loopTask → player | 次の曲、フォルダー移動、一時停止、音量、シークなどの要求を変数に書き、player が反映する |
| buttons / loopTask → display | 表示モードと明るさを変更し、display が次の確認で反映する |
| buttons → loopTask | 長押しでスリープの指示を立て、`loop()` が実行する |

## 排他と通知

| 仕組み | 名前 | 守るもの・用途 |
|---|---|---|
| ミューテックス | `playerMutex` | 曲の一覧、フォルダーの一覧、再生中の曲、エラー文 |
| クリティカルセクション | `folderMux` | フォルダー移動と曲指定の要求 |
| クリティカルセクション | `pauseMux` | 一時停止の切り替え（buttons と loopTask の両方から呼ぶ） |
| クリティカルセクション | `posMux` | 再生位置、曲の長さ、シークの要求 |
| クリティカルセクション | `spectrumMux` | 波形のコピー（コア間で受け渡す） |
| クリティカルセクション | `btTrackMux` | Bluetooth 入力の曲名とアーティスト名 |
| タスク通知 | `buttonIsr()` | 割り込みから buttons を起こす。割り込み内では通知だけを行う |
| アトミック操作 | `pcmHead` / `pcmTail` | PCM バッファの書き込み位置（player）と読み出し位置（audio） |
| アトミック操作 | `displayConfigDirty` | 表示設定の保存を、player と display のどちらか1回だけにする |
| アトミック操作 | `btSkipRequest` / `btEnterRequest` | スイッチで受けた曲送りと Bluetooth 入力への切り替えの依頼（UART への送信は loopTask だけが行う） |
| `volatile` 変数 | 音量、再生状態、各種の要求 | 単純な値の受け渡し |

## 起動とスリープ

- **起動:** `setup()` が display と buttons を先に起動し、WiFi の接続を開始してから player を起動する。player が最初の曲一覧を作り終えるまで、display はスプラッシュ画面を表示する。Bluetooth 入力モードで起動した場合は、曲の一覧を作らずに音声の受信を始める。
- **スリープ:** スイッチの長押し、電圧低下、無音の継続のいずれかで、`loop()` が順に実行する。受信係には待機を指示する。最初に audio が音をフェードアウトして無音にする。次に player に停止を依頼して通信を閉じ、display に `Sleep` の表示と消灯を依頼する。player の停止を確認してから WiFi を切り、I2S を停止してディープスリープに入る。player と display は、依頼を処理した後に自分で停止する（`vTaskSuspend`）。

## 変更時の注意

- NAS（libsmb2）はスレッドセーフではないため、接続・列挙・読み出しはすべて player から呼ぶ。
- 画面（QSPI）を操作するのは、起動後は display だけにする。
- スペクトラム、VU メーター、スクリーンセーバーは、変わった部分だけを描いて転送する（Core 0 の負荷を下げるため）。VU メーターは、針以外の部分を描いた絵を PSRAM（約 184 KB）に取っておき、針が動いた範囲だけを戻して描き直す。
- フラッシュ（FATFS）への書き込み中は処理が一時的に止まり、音が途切れる。表示設定は、再生中は曲の切れ目で保存する。
- 曲の一覧は外部RAM（PSRAM）に置く。内部RAMが不足すると、画面転送用のバッファが確保できなくなる。
- 通信を閉じている途中で WiFi を切ると異常終了するため、player の停止を確認してから切る。

値は `Project9` のソースと `config.example.h`、Arduino-ESP32 コア 4.0.0 の設定に基づく。
