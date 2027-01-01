# Third-Party Notices

このリポジトリには、以下の第三者のコードとフォントを同梱しています。それぞれの著作権表示とライセンスは、元の配布物に従います。このリポジトリ全体の MIT License（[LICENSE](LICENSE)）は、これらには適用されません。

## libsmb2（SMB2/3 クライアント）

- 場所: `Project7/src/libsmb2/`（`Test/Project6/src/libsmb2/` にも同じものがあります）
- ライセンス: GNU Lesser General Public License v2.1
- 著作権: Ronnie Sahlberg ほか（各ファイルのヘッダーを参照）
- 全文: `Project7/src/libsmb2/LICENCE-LGPL-2.1.txt`、`Project7/src/libsmb2/COPYING`
- 注記: `aes_reference.h` など一部のファイルは Public Domain と明記されています。

## minimp3（MP3 デコーダ）

- 場所: `Project7/minimp3.h`（`Test/Project4/minimp3.h`、`Test/Project6/minimp3.h` も同じものです）
- ライセンス: CC0 1.0 Universal（パブリックドメインに準ずる）
- 著作権: minimp3 の作者（ファイル先頭の表記を参照）

## usb_host_msc（USBメモリの読み取り）

- 場所: `libraries/usb_host_msc/`（バージョン 1.3.1。ソースの内容は変更なし。配置を Arduino 用に変更し、`library.properties` と `usb_host_msc.h` を追加）
- 出典: https://github.com/espressif/esp-usb
- 著作権: Espressif Systems (Shanghai) CO LTD
- ライセンス: Apache License 2.0
- 全文: `libraries/usb_host_msc/LICENSE`

## esp_audio_codec（FLAC・AAC・ALAC・M4A デコーダ）

- 場所: `libraries/esp_audio_codec/`（バージョン 2.6.2。ESP32-S3 用のコンパイル済みライブラリとヘッダー。`library.properties` と配置は Arduino 用に追加・変更）
- 出典: https://components.espressif.com/components/espressif/esp_audio_codec
- ライセンス: Espressif Modified MIT License（Espressif 製品での利用に限る。Espressif 製品以外で使う目的の再配布は禁止）
- 著作権: Espressif Systems (Shanghai) CO., LTD
- 全文: `libraries/esp_audio_codec/LICENSE`

## ESP32-A2DP（Bluetooth A2DP ライブラリ）

- 場所: `libraries/ESP32-A2DP/`（バージョン 1.8.12。`src`、`library.properties`、`LICENSE` を無改変で同梱）
- 出典: https://github.com/pschatzmann/ESP32-A2DP
- ライセンス: Apache License 2.0
- 著作権: Phil Schatzmann ほか
- 全文: `libraries/ESP32-A2DP/LICENSE`

## Noto フォント（ビットマップ変換したフォント配列）

- 場所: `Project7/NotoSansBold15.h`、`Project7/NotoSansBold36.h`、`Project7/NotoSansMonoSCB20.h`、`Project7/NotoSansMonoSCB27.h`（Noto Sans Mono SemiCondensed Bold から ASCII 文字を変換）
- 起動画面のロゴ: `Project7/SplashLogo.h` の`TRIO` は BioRhyme Expanded ExtraBold（Copyright The BioRhyme Project Authors）、下の行は Noto Sans SemiBold（どちらも SIL Open Font License 1.1）で描いて画像にしたもの
- 日本語フォント（Project9 の曲名、Project11 の画面の文字）: `Project9/data/NotoSansJP24.vlw`（Noto Sans JP Medium をビットマップに変換。SIL Open Font License 1.1、全文は `Project9/data/OFL.txt`。Copyright 2014-2021 Adobe (http://www.adobe.com/), with Reserved Font Name 'Source'）
- ライセンス: SIL Open Font License 1.1（https://openfontlicense.org/）
- 著作権: Noto フォントの各著作権者（Google ほか）。正確な表示は元のフォントファイルに従います。

## Yuji Syuku（将棋の駒の文字）

- 場所: `Project16/IndexHtml.h`（駒に使う14文字だけを取り出し、WOFF2 にして埋め込み）
- 出典: https://github.com/Kinutafontfactory/Yuji
- ライセンス: SIL Open Font License 1.1
- 著作権: Copyright 2021 The Yuji Project Authors
- 全文: `Project16/KomaFont-OFL.txt`

## Adafruit GFX の5×7フォント（Project4 の OLED の文字）

- 場所: `Test/Project4/Font5x7.h`（`glcdfont.h` から ASCII の文字だけを取り出したもの）
- 出典: https://github.com/adafruit/Adafruit-GFX-Library
- ライセンス: BSD License（全文は `Test/Project4/Font5x7.h` の先頭）
- 著作権: Copyright (c) 2012 Adafruit Industries

## Cubic 11（Project4 の OLED の曲名）

- 場所: `Test/Project4/TitleFont12.h`（必要な文字だけを取り出し、余白を詰めて、配列に変換したもの）
- 出典: https://github.com/ACh-K/Cubic-11 （GFX_Library_for_Arduino 収録の u8g2 形式の配列から変換）
- ライセンス: SIL Open Font License 1.1
- 著作権: もとになった M+ フォントの表示は Copyright(c) 2005 M+ FONTS PROJECT、Copyright (C) 2002-2004 COZ
- 全文: `Test/Project4/TitleFont12-OFL.txt`

## その他のフォント配列

- 場所: `Project7/Final_Frontier_28.h`、`Project7/Latin_Hiragana_24.h`
- 出典とライセンス: 未記載です。出典が分かり次第、ここに追記します。

---

## SIL Open Font License 1.1 全文

上記の Noto フォントに適用されるライセンスの全文です（出典: https://openfontlicense.org/ ）。各フォントの著作権表示（Copyright）は、元のフォント配布物に従います。

```
SIL OPEN FONT LICENSE Version 1.1 - 26 February 2007

PREAMBLE
The goals of the Open Font License (OFL) are to stimulate worldwide
development of collaborative font projects, to support the font creation
efforts of academic and linguistic communities, and to provide a free and
open framework in which fonts may be shared and improved in partnership
with others.

The OFL allows the licensed fonts to be used, studied, modified and
redistributed freely as long as they are not sold by themselves. The
fonts, including any derivative works, can be bundled, embedded,
redistributed and/or sold with any software provided that any reserved
names are not used by derivative works. The fonts and derivatives,
however, cannot be released under any other type of license. The
requirement for fonts to remain under this license does not apply
to any document created using the fonts or their derivatives.

DEFINITIONS
"Font Software" refers to the set of files released by the Copyright
Holder(s) under this license and clearly marked as such. This may
include source files, build scripts and documentation.

"Reserved Font Name" refers to any names specified as such after the
copyright statement(s).

"Original Version" refers to the collection of Font Software components as
distributed by the Copyright Holder(s).

"Modified Version" refers to any derivative made by adding to, deleting,
or substituting -- in part or in whole -- any of the components of the
Original Version, by changing formats or by porting the Font Software to a
new environment.

"Author" refers to any designer, engineer, programmer, technical
writer or other person who contributed to the Font Software.

PERMISSION & CONDITIONS
Permission is hereby granted, free of charge, to any person obtaining
a copy of the Font Software, to use, study, copy, merge, embed, modify,
redistribute, and sell modified and unmodified copies of the Font
Software, subject to the following conditions:

1) Neither the Font Software nor any of its individual components,
in Original or Modified Versions, may be sold by itself.

2) Original or Modified Versions of the Font Software may be bundled,
redistributed and/or sold with any software, provided that each copy
contains the above copyright notice and this license. These can be
included either as stand-alone text files, human-readable headers or
in the appropriate machine-readable metadata fields within text or
binary files as long as those fields can be easily viewed by the user.

3) No Modified Version of the Font Software may use the Reserved Font
Name(s) unless explicit written permission is granted by the corresponding
Copyright Holder. This restriction only applies to the primary font name as
presented to the users.

4) The name(s) of the Copyright Holder(s) or the Author(s) of the Font
Software shall not be used to promote, endorse or advertise any
Modified Version, except to acknowledge the contribution(s) of the
Copyright Holder(s) and the Author(s) or with their explicit written
permission.

5) The Font Software, modified or unmodified, in part or in whole,
must be distributed entirely under this license, and must not be
distributed under any other license. The requirement for fonts to
remain under this license does not apply to any document created
using the Font Software.

TERMINATION
This license becomes null and void if any of the above conditions are
not met.

DISCLAIMER
THE FONT SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO ANY WARRANTIES OF
MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT
OF COPYRIGHT, PATENT, TRADEMARK, OR OTHER RIGHT. IN NO EVENT SHALL THE
COPYRIGHT HOLDER BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY,
INCLUDING ANY GENERAL, SPECIAL, INDIRECT, INCIDENTAL, OR CONSEQUENTIAL
DAMAGES, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
FROM, OUT OF THE USE OR INABILITY TO USE THE FONT SOFTWARE OR FROM
OTHER DEALINGS IN THE FONT SOFTWARE.
```
