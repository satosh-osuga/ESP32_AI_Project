# usb_host_msc

Espressif の USB Host MSC ドライバを、Arduino のライブラリの形に並べ直したもの。

- 入手元: <https://github.com/espressif/esp-usb>（`host/class/msc/usb_host_msc`、コミット `c9789fb856b1ffd43af0f27b0895f4cbd483a8c0`）
- バージョン: 1.3.1
- ライセンス: Apache License 2.0（`LICENSE`。元のファイル名は `LICENCE`）
- 必要な環境: ESP-IDF 6.0.4 以降を使う esp32 コア（4.0.0 で確認）。USB ホスト本体（`usb` 1.6.1）はコアに含まれるものを使う

## 元のコンポーネントからの変更

ソースとヘッダーの内容は変更していない。変更したのは、次の配置だけ。

- `private_include/msc_common.h` と `include/esp_private/msc_scsi_bot.h` を `src/` の直下に、`include/usb/` のヘッダーを `src/usb/` に置いた
- `src/usb_host_msc.h` を追加した（スケッチから、このヘッダーを読み込む）
- `library.properties` とこの `README.md` を追加した
- ESP-IDF 6.0.4 より前でだけ使う `diskio_usb.c` / `diskio_usb.h` と、テスト（`test_app`、`host_test`）、ESP-IDF 用のビルド定義、元の `README.md` と `CHANGELOG.md` は含めていない
