// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef TRANSFER_BAR_H
#define TRANSFER_BAR_H

// SFTP でファイルを転送している間、画面の一番下の欄に出す進捗のバー。
// SFTP の処理（Sftp.h）は、どこまで転送したかを記録するだけで、描くのは loop()（どちらも同じタスクで動く）。
// 受信の総量は、ファイルを開く要求に大きさが付いているときだけ分かる。分からなければ、割合の代わりに、受け取った量と動くバーを出す。

#include "Display.h"
#include "Settings.h"
#include "UiFonts.h"

// ---------- 記録（Sftp.h から呼ぶ） ----------
// 開いているファイル1つ分の進み具合
struct TransferFile {
  bool receiving = false;  // 本体が受け取る（false なら、本体から送る）
  bool sized = false;      // total が分かっている
  bool failed = false;     // 途中で失敗した
  uint32_t total = 0;      // ファイル全体の大きさ
  uint32_t done = 0;       // 転送が済んだ、ファイルの先頭からの位置の最大値（途中から再開しても、正しい割合になる）
};

static const TransferFile* transferOwner = nullptr;  // 最後に動いた、転送中のファイル。無ければ nullptr
static TransferFile transferLast;                    // その進み具合の写し（閉じた後も使う）
static bool transferFinished = false;                // 最後まで転送して閉じた（少しの間、100% を見せる）
static unsigned long transferMs = 0;                 // 最後に動いたか、閉じた時刻

// ファイルを開いた。総量が分からないときは、sized を false にする
static TransferFile transferOpened(bool receiving, bool sized, uint64_t total) {
  TransferFile f;
  f.receiving = receiving;
  f.sized = sized && total <= UINT32_MAX;
  f.total = f.sized ? (uint32_t)total : 0;
  return f;
}

// ファイルの end（先頭からの位置）まで転送した
static void transferMoved(TransferFile& f, uint64_t end) {
  if (end > f.done) f.done = (uint32_t)min(end, (uint64_t)UINT32_MAX);
  if (f.done > f.total) f.sized = false;  // 知らされた大きさを超えたら、割合は正しくない
  if (f.failed || (f.sized ? f.total : f.done) <= TRANSFER_SHOW_OVER) return;
  transferOwner = &f;
  transferLast = f;
  transferFinished = false;
  transferMs = millis();
}

// 転送に失敗したか、途中で切断された
static void transferFailed(TransferFile& f) {
  f.failed = true;
  if (transferOwner == &f) transferOwner = nullptr;
}

// ファイルを閉じた。最後まで転送していなければ（中断したときなど）、100% は見せない
static void transferClosed(const TransferFile& f) {
  if (transferOwner != &f) return;
  transferOwner = nullptr;
  transferFinished = f.sized && f.done >= f.total;
  transferMs = millis();
}

// ---------- 表示する内容 ----------
struct TransferView {
  bool visible = false;
  bool receiving = false;
  int percent = -1;   // -1 なら、総量が分からない
  uint32_t done = 0;  // 総量が分からないときの、受け取った量
  int step = 0;       // 総量が分からないときの、動くバーの位置
};
static TransferView transferShown;  // 画面に出している内容

enum TransferChange {
  TRANSFER_SAME,    // 変化なし
  TRANSFER_BAR,     // バーの中だけが変わった
  TRANSFER_SCREEN,  // バーが出たか、消えた（画面全体を描き直す）
};

// 表示する内容を新しくする。loop() から呼ぶ。描くのが転送の邪魔にならないように、変えるのは TRANSFER_DRAW_MS に1回までにする
static TransferChange transferBarUpdate() {
  static unsigned long changeMs = 0;
  if (millis() - changeMs < TRANSFER_DRAW_MS) return TRANSFER_SAME;
  const unsigned long elapsed = millis() - transferMs;
  if (transferFinished && elapsed >= TRANSFER_DONE_MS) transferFinished = false;

  TransferView v;
  v.visible = transferFinished || (transferOwner != nullptr && elapsed < TRANSFER_STALL_MS);
  if (v.visible) {
    v.receiving = transferLast.receiving;
    if (transferLast.sized) v.percent = (int)((uint64_t)transferLast.done * 100 / transferLast.total);
    else v.done = transferLast.done;
    v.step = transferShown.step + (v.done != transferShown.done ? 1 : 0);
  }
  if (v.visible == transferShown.visible && v.receiving == transferShown.receiving && v.percent == transferShown.percent &&
      v.done == transferShown.done) return TRANSFER_SAME;
  const bool screen = v.visible != transferShown.visible;
  transferShown = v;
  changeMs = millis();
  return screen ? TRANSFER_SCREEN : TRANSFER_BAR;
}

// ---------- 描画 ----------
// 画面ごとの配置（ずらし前）
struct TransferLayout {
  const VlwFont& font;
  int left, top;          // バーの欄の左上。ここから右下を消して描く。top は偶数（画面へ送る範囲は、偶数の行から始める）
  int labelX;             // 「受信」「送信」の左端
  int barLeft, barRight;  // バーの左端と右端（右端も含む）
  int barTop, barBottom;
  int labelBottom;        // 「受信」「送信」の下端
  int valueBottom;        // 数字の下端
};
static const int TRANSFER_VALUE_RIGHT = 529;  // 数字の右端
static const TransferLayout TRANSFER_WEATHER = { textFont, 0, 184, 10, 76, 425, 200, 223, 224, 221 };   // 時計・天気の画面
static const TransferLayout TRANSFER_RSSI = { channelFont, 42, 212, 44, 100, 436, 218, 231, 233, 231 };  // 電波強度の画面

static String transferValueText(const TransferView& v) {
  char text[16];
  if (v.percent >= 0) snprintf(text, sizeof(text), "%d%%", v.percent);
  else if (v.done < 1024 * 1024) snprintf(text, sizeof(text), "%luKB", (unsigned long)(v.done / 1024));
  else snprintf(text, sizeof(text), "%.1fMB", v.done / 1048576.0);
  return text;
}

// 画面に出している内容（transferShown）を、キャンバスに描く
static void drawTransferBar(const TransferLayout& l) {
  const TransferView& v = transferShown;
  const int x = shiftX, y = shiftY;
  canvas->fillRect(l.left + x, l.top + y, SCREEN_WIDTH - l.left - x, SCREEN_HEIGHT - l.top - y, RGB565_BLACK);

  const String value = transferValueText(v);
  if (fontReady()) {
    const char* label = v.receiving ? "受信" : "送信";
    l.font.draw(canvas, label, l.labelX + x, topForBottom(l.font, "受信", l.labelBottom) + y, COLOR_TRANSFER_TEXT);
    l.font.draw(canvas, value, TRANSFER_VALUE_RIGHT + 1 - l.font.width(value) + x, topForBottom(l.font, "0", l.valueBottom) + y,
                COLOR_TRANSFER_TEXT);
  } else {
    const int textY = (l.barTop + l.barBottom) / 2 - 6;
    drawPlainText(v.receiving ? "RECV" : "SEND", l.labelX, textY, 2, COLOR_TRANSFER_TEXT);
    drawPlainText(value.c_str(), TRANSFER_VALUE_RIGHT + 1 - (int)value.length() * 12, textY, 2, COLOR_TRANSFER_TEXT);
  }

  // 枠と、その内側の棒。総量が分からないときは、短い棒を左から右へ動かす
  const int frameW = l.barRight - l.barLeft + 1, frameH = l.barBottom - l.barTop + 1;
  canvas->fillRect(l.barLeft + x, l.barTop + y, frameW, frameH, COLOR_TRANSFER_FRAME);
  canvas->fillRect(l.barLeft + 2 + x, l.barTop + 2 + y, frameW - 4, frameH - 4, RGB565_BLACK);
  const int innerLeft = l.barLeft + 3, innerW = frameW - 6;
  int from = 0, width = innerW * v.percent / 100;
  if (v.percent < 0) {
    width = innerW / 5;
    from = v.step % 9 * (innerW - width) / 8;
  }
  if (width > 0) canvas->fillRect(innerLeft + from + x, l.barTop + 3 + y, width, frameH - 6, COLOR_TRANSFER_BAR);
}

// バーの欄だけを描き直して、その行だけを画面へ送る（画面全体を送るより、ずっと短い時間で済む）
static void refreshTransferBar(const TransferLayout& l) {
  drawTransferBar(l);
  flushFrom(l.top + shiftY);
}

#endif  // TRANSFER_BAR_H
