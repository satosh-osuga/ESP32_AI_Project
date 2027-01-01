// このファイルを config.h という名前でコピーし、WiFiの設定を書き換えてください。
#ifndef CONFIG_H
#define CONFIG_H

#include <WiFi.h>

// ========== WiFi設定 ==========
const char* WIFI_SSID = "your_ssid";
const char* WIFI_PASSWORD = "your_password";
const unsigned long WIFI_CONNECT_TIMEOUT_MS = 15000;  // 接続タイムアウト
const unsigned long WIFI_RETRY_INTERVAL_MS = 10000;   // 失敗後の再接続待ち時間

// ========== 固定IP設定 ==========
const IPAddress LOCAL_IP(192, 168, 1, 226);
const IPAddress GATEWAY(192, 168, 1, 1);
const IPAddress SUBNET(255, 255, 255, 0);
const IPAddress PRIMARY_DNS(192, 168, 1, 1);
const IPAddress SECONDARY_DNS(8, 8, 8, 8);

// ========== Webサーバー設定 ==========
const uint16_t HTTP_PORT = 80;

// ========== SFTPサーバー設定 ==========
// IP・ユーザー名・パスワードは、FATFSに ipconfig.txt が無いときの初期値（作成時に書き込まれる）
const char* IPCONFIG_FILE = "/ipconfig.txt";           // IP・ユーザー名・パスワードの保存ファイル
const char* SFTP_USER = "admin";
const char* SFTP_PASSWORD = "change_me";
const uint16_t SFTP_PORT = 22;
const unsigned long SSH_AUTH_TIMEOUT_MS = 30000;      // 接続からログイン完了までの猶予
const unsigned long SSH_IO_TIMEOUT_MS = 10000;        // 送信・ウィンドウ待ちの無通信タイムアウト

// ========== ファイル設定（FATFS） ==========
const char* INDEX_FILE = "/index.html";  // 無ければ初期内容で自動作成する
const char* LED_CONFIG_FILE = "/LedConfig.txt";  // WS2812の調整値（無ければ下の LED_* を初期値として自動作成。再起動で反映）

// ========== 音楽再生（PCM5102A / I2S） ==========
// PCM5102Aモジュール側: SCK=GND, FLT=GND, DEMP=GND, FMT=GND, XSMT=3.3V
const int I2S_BCLK_PIN = 4;                        // PCM5102A BCK
const int I2S_LRCK_PIN = 5;                        // PCM5102A LRCK(LCK)
const int I2S_DOUT_PIN = 6;                        // PCM5102A DIN
const char* PLAYLIST_FILE = "/playlist.txt";       // プレイリスト（1行1URL、#はコメント。無ければ雛形を自動作成）
const uint8_t DEFAULT_VOLUME = 60;                 // 初期音量 0-100
const size_t STREAM_BUFFER_SIZE = 256 * 1024;      // 受信バッファ（PSRAMがあればPSRAMに確保）
const unsigned long STREAM_STALL_TIMEOUT_MS = 10000;   // 無受信がこの間続いたら次の曲へ
const unsigned long TRACK_RETRY_DELAY_MS = 5000;       // 再生失敗後、次の曲へ進むまでの待ち時間
const unsigned long PLAYLIST_CHECK_INTERVAL_MS = 2000; // プレイリスト更新の確認間隔

// ========== NAS（SMB2/3の共有フォルダ） ==========
// SERVER〜PASSWORDは、FATFSに nas.txt が無いときの初期値（作成時に書き込まれる）。通常は nas.txt を編集する
const char* NAS_CONFIG_FILE = "/nas.txt";
const char* NAS_SERVER = "";                          // NASのIPアドレス（空ならNASを使わず playlist.txt を再生）
const char* NAS_SHARE = "";                           // 共有名
const char* NAS_FOLDER = "";                          // 共有内のフォルダ（空なら共有全体）
const char* NAS_USER = "";                            // 空ならゲスト
const char* NAS_PASSWORD = "";
const int NAS_TIMEOUT_S = 10;                         // SMBの応答待ちタイムアウト（秒）
const int NAS_MAX_TRACKS = 1000;                      // プレイリストの最大曲数
const int NAS_MAX_DEPTH = 4;                          // サブフォルダをたどる深さ
const unsigned long NAS_RESCAN_INTERVAL_MS = 600000;  // フォルダを列挙し直す間隔（曲の切れ目で実行）
const unsigned long NAS_RETRY_INTERVAL_MS = 10000;    // 列挙に失敗したときの再試行間隔
const int NAS_MAX_FAILURES = 3;                       // 連続失敗がこの回数に達したら playlist.txt を再生

// ========== LED設定（WS2812） ==========
const int LED_PIN = 48;                           // DevKitC-1 v1.0=48 / v1.1=38
const uint8_t LED_BRIGHTNESS_PERCENT = 20;       // LED_BRIGHTNESS_PERCENT・LED_FX_HUE/RISE/FALL_MS は LedConfig.txt が無いときの初期値。WS2812の最大輝度（0-100。最大チャンネル値は255×この値/100）
const unsigned long LED_FX_HUE_MS = 600;       // 色相が追従する時定数（大きいほどゆっくり色が変わる）
const unsigned long LED_FX_RISE_MS = 200;       // 音声に合わせたWS2812の色・明るさの立ち上がり（一次遅れの時定数）
const unsigned long LED_FX_FALL_MS = 800;       // 立ち下がりの時定数（大きいほどゆっくり消える）
const unsigned long LED_FX_AVG_MS = 1500;       // 直近の平均の強さを取る時定数（ms。100-10000）。明るさ=「いまの強さ-平均」。LedConfig.txt が無いときの初期値
const float LED_FX_GAIN = 4.0f;                 // 感度（0.1-20）。大きいほど平均との差が小さくても強く光る
const uint8_t LED_FX_BASE_PERCENT = 0;          // 下駄（0-50 %）。大きいほど静かな部分も暗くならない
const float SPECTRUM_WEB_FLOOR_DB = -70.0f;     // Web画面のバー: この大きさ(dB)以下を 0 にする。LedConfig.txt が無いときの初期値
const float SPECTRUM_WEB_TOP_DB = -15.0f;       // Web画面のバー: この大きさ(dB)以上を 255 にする
const float SPECTRUM_WEB_TILT_DB = 3.0f;        // Web画面のバー: 高音の持ち上げ(dB/oct。100Hz起点)
const unsigned long LED_FX_UPDATE_MS = 25;     // WS2812とFFTの更新間隔

// ========== スペクトラム表示（小型カラーOLED 96x64、SSD1332、SPI） ==========
// 書き込み専用なので、MISO はつながない
const int OLED_RES_PIN = 8;
const int OLED_DC_PIN = 9;
const int OLED_CS_PIN = 10;
const int OLED_MOSI_PIN = 11;
const int OLED_CLK_PIN = 12;
const uint8_t OLED_BRIGHTNESS_PERCENT = 50;       // 明るさ（0-100。0 で表示OFF）。LedConfig.txt が無いときの初期値
const float OLED_GAMMA = 2.2f;                     // 色の濃さ（ガンマ補正。1.0-4.0）。LedConfig.txt が無いときの初期値
const float LEVEL_FLOOR_DB = -40.0f;               // 時刻の画面の左右のレベルバー: この大きさ(dBFS)以下を 0 にする。LedConfig.txt が無いときの初期値
const float LEVEL_TOP_DB = -5.0f;                  // 同上: この大きさ(dBFS)以上で全点灯

// ========== 状態表示LED（白色、LOWで点灯） ==========
// 配線: 3.3V → 抵抗 → LED → GPIO
const int PLAY_LED_PIN = 1;                       // 音楽再生中にゆっくり明暗（PWM）
const int WIFI_LED_PIN = 2;                       // WiFi接続中は点灯
const uint8_t STATUS_LED_ON = LOW;                // 点灯するときの出力レベル
const uint8_t STATUS_LED_OFF = HIGH;              // 消灯するときの出力レベル
const uint32_t LED_PWM_FREQ_HZ = 5000;           // 状態LEDのPWM周波数
const uint8_t LED_PWM_BITS = 8;                   // PWM分解能（ビット）
const uint8_t LED_MAX_DUTY = 255;                 // 最大の明るさ 0-255（WiFi LEDの点灯、再生LEDの明るい側）
const unsigned long LED_FADE_PERIOD_MS = 1000;    // 再生LEDの明暗の周期（暗→明→暗）
const unsigned long LED_UPDATE_MS = 15;           // 状態LEDの更新間隔
const UBaseType_t LED_TASK_PRIORITY = 1;          // 状態LEDタスクの優先度（低）

// ========== 操作スイッチ（内蔵プルアップ、押下でLOW。配線: GPIO → SW → GND） ==========
// GPIO35〜37はOPI PSRAMが使用するため使えない
const uint8_t SW_VOL_DOWN_PIN = 17;               // 音量下げ
const uint8_t SW_VOL_UP_PIN = 15;                 // 音量上げ
const uint8_t SW_PLAY_PIN = 16;                   // 再生/一時停止
const uint8_t SW_PREV_PIN = 18;                   // 前の曲
const uint8_t SW_NEXT_PIN = 7;                    // 次の曲（長押しで OLED の時刻の表示を切り替え）
const int SW_VOLUME_STEP = 5;                     // 1回の音量変化
const unsigned long SW_DEBOUNCE_MS = 30;          // チャタリング除去時間
const unsigned long SW_REPEAT_DELAY_MS = 500;     // 長押しで連続入力が始まるまで
const unsigned long SW_REPEAT_INTERVAL_MS = 200;  // 連続入力の間隔
const uint32_t SW_TASK_STACK = 4096;              // スイッチ処理タスクのスタック
const UBaseType_t SW_TASK_PRIORITY = 6;           // 再生タスク(5)より高くして即応させる
const unsigned long SW_LONG_PRESS_MS = 700;         // 再生/一時停止（スリープ）と次の曲（OLED の時刻の表示）の長押しとみなす時間

// ========== 自動スリープ ==========
#define AUTO_SLEEP_MS (3 * 60 * 1000UL)               // 音も操作も無い状態がこれを超えたらスリープする（ミリ秒。0 なら自動ではスリープしない）

// ========== 時刻同期（NTP） ==========
const char* NTP_SERVER1 = "ntp.nict.jp";
const char* NTP_SERVER2 = "ntp.jst.mfeed.ad.jp";
const char* NTP_TIMEZONE = "JST-9";                   // 日本標準時（UTC+9）
const uint32_t NTP_SYNC_INTERVAL_MS = 3600000;        // 再同期の間隔（1時間）

// ========== その他の設定 ==========
const int SERIAL_BAUDRATE = 115200;

#endif // CONFIG_H
