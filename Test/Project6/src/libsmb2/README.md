# libsmb2（取り込み）

- 取得元: https://github.com/sahlberg/libsmb2 タグ `libsmb2-7.0.0`（commit 62a861a043fadb69ee375464efb17e94099f8f76）
- ライセンス: LGPL-2.1-or-later（`COPYING`、`LICENCE-LGPL-2.1.txt`）

## 取り込み時の変更

Arduino IDE でそのままビルドできるようにするための変更。

- `lib/`（`CMakeLists.txt` の `SMB2_CORE_SOURCES`。`krb5-wrapper.c` は除く）、`include/`、`include/smb2/`、`include/esp/config.h` を1つのフォルダにまとめた
- `<smb2/...>` などライブラリ内のヘッダの `#include` を `"..."` に書き換えた
- `smb2_arduino.h`（ビルド定義）を追加し、各 `.c` の先頭で読み込むようにした
- `libsmb2.c`: ESP向けの `DEFAULT_OUTPUT_BUFFER_LENGTH` を 512 から 4096 に変更した（フォルダ一覧の往復回数を減らす）
