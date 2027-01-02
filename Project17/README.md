# Project17：内蔵温度センサーの温度計

[トップへ](../README.md)

ESP32-S3 の内蔵温度センサーの値を、小型カラー OLED（96×64）に、スカイブルーの7セグメント風の数字で表示するプログラムです。

表示するのはチップ内部の温度です。室温より高い値になります。

<img src="../_Doc/ESP32S3-DevKitC/sampleImage/OLED_Project17.jpg" alt="OLED の表示（25.7℃）" width="400">

## 配線

Project4 の回路をそのまま使用します。使用するのは OLED だけです。接続は [Project4 の OLED の説明](../Test/README.md) を参照してください。

| OLED | ESP32-S3 |
|---|---|
| RES | GPIO8 |
| DC | GPIO9 |
| CS | GPIO10 |
| MOSI | GPIO11 |
| CLK | GPIO12 |
| VDD / GND | 3V3 / GND |

Project4 の LED（GPIO1、GPIO2）と基板の WS2812（GPIO48）は使用しないため、起動時に消します。

## 動作

- 0.1秒ごとに測定し、直近約20秒の平均を約1秒ごとに表示します。起動から20秒までは、それまでの平均です。温度が急に変わった場合は、表示が追いつくまで約20秒かかります。
- 表示範囲は -9.9〜99.9℃ です。起動直後と、測定に失敗した場合は「--.-」を表示します。
- 同じ値をシリアル（115200 bps）に `Temp: 45.3 C` の形で出力します。
- Arduino の `temperatureRead()` は、センサーの測定範囲を 10〜50℃ に設定しています。この範囲の外では、誤差が大きくなる可能性があります。

## コンパイルと書き込み

WiFi などの設定は不要です。

| ボード | FQBN |
|---|---|
| ESP32-S3 DevKit（N16R8） | `esp32:esp32:esp32s3:CDCOnBoot=default,FlashMode=qio,FlashSize=16M,PartitionScheme=app3M_fat9M_16MB,PSRAM=opi` |
