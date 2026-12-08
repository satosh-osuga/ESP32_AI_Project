# タスク構成（FreeRTOS）

[Project7 の目次へ](README.md)

## ブロック図

音声の処理を Core 1、画面の描画を Core 0 に分けている。太い線は音声の流れ、点線は操作と画面表示の情報。

```mermaid
flowchart TB
    NAS["NAS / DLNA"]
    subgraph C1["Core 1：再生と操作"]
        buttons["buttons（優先度 6）<br>スイッチ"]
        loopTask["loopTask（優先度 1）<br>Web 画面、SFTP など"]
        player["player（優先度 5）<br>曲の受信、デコード"]
        ring[("PCM バッファ")]
        audio["audio（優先度 6）<br>音量の適用、出力"]
    end
    subgraph C0["Core 0：画面と無線"]
        wifi["WiFi / TCP/IP"]
        display["display（優先度 1）<br>画面の描画、VU・FFT"]
    end
    DAC["PCM5102A"]
    LCD["AMOLED"]

    NAS ==> player
    player ==> ring
    ring ==> audio
    audio == I2S ==> DAC
    buttons -. 操作 .-> player
    loopTask -. 操作 .-> player
    audio -. 波形 .-> display
    display -.-> LCD
```

## タスクの一覧

優先度は、数字が大きいほど高い。

| タスク | コア | 優先度 | スタック | 役割 | 実装 |
|---|---|---|---|---|---|
| `buttons` | 1 | 6 | 4 KB | スイッチの操作を受け付ける | `Buttons.h` |
| `audio` | 1 | 6 | 4 KB | 音を出す | `AudioOut.h` |
| `player` | 1 | 5 | 32 KB | 曲の受信とデコード、曲の一覧の作成 | `Player.h` |
| `loopTask` | 1 | 1 | 8 KB | Web 画面、SFTP、時刻合わせ、スリープ | `Project7.ino` |
| `display` | 0 | 1 | 8 KB | 画面を描く | `Display.h` |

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
| タスク通知 | `buttonIsr()` | 割り込みから buttons を起こす。割り込み内では通知だけを行う |
| アトミック操作 | `pcmHead` / `pcmTail` | PCM バッファの書き込み位置（player）と読み出し位置（audio） |
| アトミック操作 | `displayConfigDirty` | 表示設定の保存を、player と display のどちらか1回だけにする |
| `volatile` 変数 | 音量、再生状態、各種の要求 | 単純な値の受け渡し |

## 起動とスリープ

- **起動:** `setup()` が display と buttons を先に起動し、WiFi の接続を開始してから player を起動する。player が最初の曲一覧を作り終えるまで、display はスプラッシュ画面を表示する。
- **スリープ:** `loop()` が順に実行する。player に停止を依頼して通信を閉じ、display に `Sleep` の表示と消灯を依頼する。player の停止を確認してから WiFi を切り、ディープスリープに入る。player と display は、依頼を処理した後に自分で停止する（`vTaskSuspend`）。

## 変更時の注意

- NAS（libsmb2）はスレッドセーフではないため、接続・列挙・読み出しはすべて player から呼ぶ。
- 画面（QSPI）を操作するのは、起動後は display だけにする。
- フラッシュ（FATFS）への書き込み中は処理が一時的に止まり、音が途切れる。表示設定は、再生中は曲の切れ目で保存する。
- 曲の一覧は外部RAM（PSRAM）に置く。内部RAMが不足すると、画面転送用のバッファが確保できなくなる。
- 通信を閉じている途中で WiFi を切ると異常終了するため、player の停止を確認してから切る。

値は `Project7` のソースと `config.example.h`、Arduino-ESP32 コア 4.0.0 の設定に基づく。
