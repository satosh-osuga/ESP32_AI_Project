# 設定ファイル

[Project9 の目次へ](README.md)

## NAS（SMB）と URL のプレイリスト

`nas.txt`（SMB の接続先）と `playlist.txt` の書き方は、[Project6](../Test/README.md)（「NASの設定」「URLのプレイリスト」）と同じ。再生できる形式は [Project9 の形式](../README.md#再生できる形式)による。

## DLNA（MiniDLNA）で再生する

`nas.txt` の `TYPE` で、NAS の共有フォルダ（SMB）と DLNA サーバーを切り替える。`TYPE` を書かない、または `SMB` のときは従来どおり SMB で再生する。

```
TYPE=DLNA
DLNA_URL=http://192.168.1.10:8200/rootDesc.xml
DLNA_NAME=
DLNA_FOLDER=Folders/MusicServer/1.JPOP
DLNA_MAX_FOLDERS=5
```

| 項目 | 内容 |
|---|---|
| `TYPE` | `SMB`（既定）または `DLNA` |
| `DLNA_URL` | サーバーの記述ファイルの URL。MiniDLNA の標準は `http://（IPアドレス）:8200/rootDesc.xml` |
| `DLNA_NAME` | `DLNA_URL` が空のとき、サーバー名の一部で探す（SSDP）。`DLNA_URL` と `DLNA_NAME` の両方が空で `SERVER` があれば `http://（SERVER）:8200/rootDesc.xml` を使い、`SERVER` も空なら最初に見つかったサーバーを使う |
| `DLNA_FOLDER` | 再生するコンテナー（フォルダー）を、ルートからの名前を `/` でつないで指定する。`id:64` の形でコンテナーの ID を直接指定することもできる。例: `Folders/MusicServer/1.JPOP`。空なら `Folders`、`Music/Folders`、`Browse Folders`、`All Music`、`Music/All Music`、`Music` の順に探す |
| `DLNA_MAX_FOLDERS` | 曲があるフォルダーの数の上限。サーバーの並び順で、この数のフォルダーまでを一覧にする。0 または未指定なら制限なし。フォルダーごとに Browse の通信をするので、数を減らすと一覧づくりが速くなり、内部RAMの消費も減る |

- `SERVER`、`SHARE`、`USER`、`PASSWORD` は SMB のときだけ使う。
- サーバーの並び順で、MP3、FLAC、AAC、M4A だけを一覧にする（最大 `NAS_MAX_TRACKS` 曲。既定は1000。フォルダーの深さは6まで）。一覧の作り直し、保存、接続に失敗したときの `playlist.txt` での代替再生は SMB と同じ。
- 画面の取得元の表示と、Web 画面右上のバッジは `DLNA` になる（Web 画面は、本体の `index.html` を消して再起動すると新しい内容で作り直す）。
- 曲の一覧は、`DLNA_FOLDER`、`DLNA_MAX_FOLDERS` などの設定を変えると作り直す。
- 曲名とフォルダー名は、サーバーが返すタイトル（MiniDLNA ではタグの情報）を使う。
- MiniDLNA で動作を確認した（ルート直下に `Folders` があり、その下に音楽のフォルダーがある構成）。MiniDLNA 以外のサーバーは、`DLNA_FOLDER` の指定が必要な場合がある。
- フォルダーごとに Browse の通信をするので、曲があるフォルダーが多いと一覧づくりに時間がかかり、内部RAMも消費する（確認した構成では、526曲で約5秒、5フォルダーに制限すると約0.3秒）。
- `nas.txt` が無いときは、`config.h` の初期値で作る（起動時と、動作中に消されたとき）。

## DisplayConfig.txt

表示モードと明るさは、FATFS の `/DisplayConfig.txt` に記憶する。無ければ初期値で自動作成し、スイッチで変更すると、最後の操作の3秒後に書き込む（書き込み中は音が途切れるため、再生中は次の曲に移るつなぎ目で書き、一時停止・停止中は3秒後に書く）。起動時に読み込む。

```
DisplayMode=1
Bright=4
```

| 項目 | 値 |
|---|---|
| `DisplayMode` | 1 = スペクトラム、2 = VUメーター、3 = 時刻、4 = スクリーンセーバー |
| `Bright` | 1〜6（明るさの段階） |
| `VuFace` | VUメーターの文字盤の面の色。`Yellow`（既定）、`Blue`、`Orange`、`White`、`Green`、`Red`（針と 0 VU より右の目盛りは白） |
| `SaverSec` | スクリーンセーバーを自動表示するまでの、操作が無い時間（秒。0〜86400）。0 なら自動表示しない。項目が無いときは `config.h` の `DISPLAY_SAVER_MS`（初期値 60 秒）。スイッチでは変えられず、SFTP で書き換えて再起動すると反映される |
| `SpecLow` | スペクトラムの下部（下から13段）のブロックの色。`#RRGGBB` で指定（既定 `#88D0E8` スカイブルー） |
| `SpecMid` | スペクトラムの中部（上部の下の3段）のブロックの色（既定 `#88D0E8`） |
| `SpecHigh` | スペクトラムの上部（TOP の下の3段）のブロックの色（既定 `#88D0E8`） |
| `SpecTop` | スペクトラムの最上段（1段）と、最高点のブロックの色（既定 `#FFFFFF` 白） |

SFTPで直接書き換えたときは、再起動すると反映される（範囲外の値や読めない行は無視して初期値を使う）。

スペクトラムのバーは20段のブロックでできていて、上から TOP 1段、上部 3段、中部 3段、下部 13段に分けて色を付ける。色の項目もスイッチでは変えられない。項目が無い `DisplayConfig.txt` は、次に設定を書き込むときに既定の色の行が追加される。

色の例（ファイルのコメントにも書いてある）：赤 `#FF0000`、オレンジ `#FF8000`、スカイブルー `#88D0E8`、明るい黄緑 `#A0FF40`、白 `#FFFFFF`

## SFTP接続（WinSCP）

設定ファイル（`nas.txt`、`playlist.txt`、`ipconfig.txt`、`DisplayConfig.txt`、`index.html`）は、SFTP で読み書きする。WinSCP の場合は次のように設定する。

ファイルの転送中は、再生している音が途切れることがある。日本語フォントや受信係のファームなど、大きいファイルを転送するときは、再生を一時停止しておくとよい。

32KB を超えるファイルの転送中は、本体の画面に[進捗のバー](screens.md#sftp-の転送の進捗表示)を表示する。受信したデータは 8KB ずつ書き込み、そのたびに 10ms 待つ（書き込みが続くと CPU0 が止まったと判定されて、再起動するため）。監視の時間（タスクウォッチドッグ）は 20 秒。

同時に接続できるのは2つまで（WinSCP は、内蔵エディターで編集したファイルの保存に2つ目の接続を使うことがある）。片方の接続が開いているファイルは、もう片方からは書き換え、削除、名前の変更ができない。

<img src="../_Doc/WebImage/WinSCP_Image1.jpg" alt="WinSCP のログイン画面" width="480">

| 項目 | 値 |
|---|---|
| 転送プロトコル | SFTP |
| ホスト名 | ボードのIP（初期値は 192.168.1.229） |
| ポート番号 | 22 |
| ユーザー名 / パスワード | `config.h` の `SFTP_USER` / `SFTP_PASSWORD`（`/ipconfig.txt` があればその内容） |

接続すると、ボード内蔵の FATFS のルート（`/`）が右側に表示される。左側がパソコン側のフォルダーで、ファイルをドラッグして転送する。

<img src="../_Doc/WebImage/WinSCP_Image2.jpg" alt="WinSCP のファイル一覧" width="720">

- `nas.txt` は、アップロードすると自動で読み直す。`playlist.txt` は、再生元として使っている間（NASを使えないとき）に更新すると自動で読み直す。NASで再生中のときは、NASに接続できず切り替わるときに読む
- `DisplayConfig.txt`、`ipconfig.txt` は、アップロード後に再起動すると反映される
- `nasPlayList.txt`（Project9 が作る曲一覧）は編集しない。削除すると次の起動で作り直す
- `index.html` を変えたいときは、削除して再起動すると初期内容で作り直す

## 曲一覧の保存（/nasPlayList.txt）

NASを列挙した結果を FATFS の `/nasPlayList.txt` に保存する。

- 起動時（スリープからの復帰を含む）は、画面の1行目と最終行を表示し、中央にスプラッシュ画面（青い枠の中はアルミのヘアライン仕上げ風の背景で、黒の `TRIO` と `Stereo Integrated Amplifier` のロゴ、`Connecting WiFi...` / `Making track list...`）を出す。その間にNASを列挙して一覧を作り、終わるとスプラッシュ画面を消して再生を始める。その後は約10分ごとに曲の切れ目で列挙し直す
- Bluetooth 入力モードで起動した場合もスプラッシュ画面を表示する（文字は `Connecting WiFi...`、接続後は `Starting Bluetooth...`）。曲の一覧は作らないため、WiFi 接続済みなら約3秒、未接続でも最長8秒で消える。起動後にモードを切り替えたときは表示しない。
- 一覧は外部RAM（PSRAM）に置く。一覧を作るたびに、内部RAMの残りをシリアルに `Internal RAM: free ...` と出す
- 曲ごとに「共有内のパスと更新日時」のハッシュ値を内部RAMの表に持ち、列挙し直した結果と比べる。追加・更新・削除があったときだけファイルを書き換える（書き換えるのは曲の切れ目）。件数はシリアルに `NAS list saved: ... (added, updated, removed)` と出る
- 列挙の途中で通信が切れた場合は、一覧を変えずに、今の一覧を使い続ける（後で列挙し直す）。アクセス権が無いなどの理由で読めないフォルダーは、飛ばして続ける
- NASの変更は、列挙し直すまで反映されない。削除された曲は再生に失敗して次の曲に進む。すぐに反映するときは Web画面の「再読み込み」を押す
- ファイルが無い・壊れている・`nas.txt` の `SERVER` / `SHARE` / `FOLDER` が変わった場合は、新しく作る。SFTPで削除すると、次の起動で作り直す

1行が1曲で、項目はタブ区切り（先頭に `Source=`（設定）と `Count=`（曲数）の行がある）。

| 項目 | 内容 |
|---|---|
| ハッシュ値 | パスと更新日時から計算した値（FNV-1a、16進8桁） |
| 更新日時 | UNIX時間（秒） |
| サイズ | バイト |
| パス | 共有内のパス（UTF-8） |

## 起動ログ

起動とスリープのたびに、FATFS の `/Log/boot.log` に1行を追記する（フォルダとファイルは無ければ作る）。SFTP で取り出して確認する。

```
2026-12-05 13:10:22  boot  DeepSleep     BAT 3.52V
2026-12-05 14:02:41  sleep LowBattery    BAT 3.35V
```

- `sleep` の行はスリープする直前の時刻と電圧。理由は `Manual`（スイッチの長押し）、`LowBattery`（電圧低下）、`Silence`（無音が続いた自動スリープ）
- `boot` の行の時刻は起動した時刻。NTP で時刻が合うまで最長60秒待ち、合わなければ `----/--/-- --:--:--` と記録する
- 起動の理由は `PowerOn`（電源投入または RST ボタン。区別できない）、`DeepSleep`（スリープからの復帰）、`Software`、`Panic`、`IntWDT`、`TaskWDT`、`Watchdog`、`Brownout`、`USB`、`JTAG`、`Other`
- ファイルは自動では削除しない
