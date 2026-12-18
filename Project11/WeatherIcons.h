// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef WEATHER_ICONS_H
#define WEATHER_ICONS_H

// 天気アイコン。画像を使わず、円・三角・四角で描く（オリジナル）。大きさは 110x110 ドットに収まる

#include "Display.h"

static const uint16_t ICON_SUN = 0xFDA0;         // 太陽（橙）
static const uint16_t ICON_CLOUD = 0xD6BA;       // 雲（明るい灰色）
static const uint16_t ICON_CLOUD_DARK = 0x8C71;  // 奥の雲、雨雲（暗い灰色）
static const uint16_t ICON_RAIN = 0x4D7F;        // 雨（青）
static const uint16_t ICON_SNOW = 0xDFFF;        // 雪（白に近い水色）
static const uint16_t ICON_BOLT = 0xFFE0;        // 稲妻（黄）
static const uint16_t ICON_FOG = 0xAD75;         // 霧（灰色）

static int iconRound(float v) { return (int)lroundf(v); }

// 太さ width の線（両端は丸い）
static void iconLine(float x0, float y0, float x1, float y1, float width, uint16_t color) {
  const float dx = x1 - x0, dy = y1 - y0;
  const float length = sqrtf(dx * dx + dy * dy);
  if (length <= 0) return;
  const float nx = -dy / length * width / 2, ny = dx / length * width / 2;
  const int ax = iconRound(x0 + nx), ay = iconRound(y0 + ny), bx = iconRound(x0 - nx), by = iconRound(y0 - ny);
  const int cx = iconRound(x1 + nx), cy = iconRound(y1 + ny), ex = iconRound(x1 - nx), ey = iconRound(y1 - ny);
  canvas->fillTriangle(ax, ay, bx, by, cx, cy, color);
  canvas->fillTriangle(bx, by, cx, cy, ex, ey, color);
  const int r = iconRound(width / 2 - 0.5f);
  canvas->fillCircle(iconRound(x0), iconRound(y0), r, color);
  canvas->fillCircle(iconRound(x1), iconRound(y1), r, color);
}

// 太陽。中心 (cx, cy)、半径 r の円と、rayIn から rayOut までの 8 本の光
static void iconSun(int cx, int cy, int r, float rayIn, float rayOut, float width) {
  canvas->fillCircle(cx, cy, r, ICON_SUN);
  for (int i = 0; i < 8; i++) {
    const float a = i * 0.785398f;
    iconLine(cx + cosf(a) * rayIn, cy + sinf(a) * rayIn, cx + cosf(a) * rayOut, cy + sinf(a) * rayOut, width, ICON_SUN);
  }
}

// 雲。scale 1 で横 ±44、縦 -30〜+28。grow は外側に太らせる量（黒で描いて後ろの絵との境目を作る）
static void iconCloud(int cx, int cy, float scale, int grow, uint16_t color) {
  canvas->fillCircle(cx - iconRound(26 * scale), cy + iconRound(10 * scale), iconRound(18 * scale) + grow, color);
  canvas->fillCircle(cx - iconRound(4 * scale), cy - iconRound(4 * scale), iconRound(26 * scale) + grow, color);
  canvas->fillCircle(cx + iconRound(24 * scale), cy + iconRound(8 * scale), iconRound(20 * scale) + grow, color);
  const int left = cx - iconRound(26 * scale), right = cx + iconRound(24 * scale);
  const int top = cy + iconRound(8 * scale), bottom = cy + iconRound(28 * scale) + grow;
  canvas->fillRect(left, top, right - left + 1, bottom - top + 1, color);
}

// 雪の結晶（3本の線を重ねた六角形）
static void iconFlake(int cx, int cy, float r) {
  for (int i = 0; i < 3; i++) {
    const float a = 1.570796f + i * 1.047198f;
    iconLine(cx - cosf(a) * r, cy - sinf(a) * r, cx + cosf(a) * r, cy + sinf(a) * r, 4, ICON_SNOW);
  }
}

// 雨粒（斜めの線）
static void iconDrop(int x, int y) { iconLine(x + 4, y, x - 4, y + 18, 6, ICON_RAIN); }

// WMO の天気コードに合うアイコンを、中心 (cx, cy) に描く。知らないコードなら何も描かない
static void drawWeatherIcon(int code, int cx, int cy) {
  if (code == 0) {  // 晴れ
    iconSun(cx, cy, 27, 37, 50, 8);
  } else if (code == 1 || code == 2) {  // 晴れ時々くもり
    iconSun(cx + 14, cy - 16, 21, 28, 36, 6);
    iconCloud(cx - 6, cy + 22, 1.0f, 5, RGB565_BLACK);
    iconCloud(cx - 6, cy + 22, 1.0f, 0, ICON_CLOUD);
  } else if (code == 3) {  // くもり
    iconCloud(cx + 14, cy - 14, 0.85f, 0, ICON_CLOUD_DARK);
    iconCloud(cx - 6, cy + 12, 1.05f, 5, RGB565_BLACK);
    iconCloud(cx - 6, cy + 12, 1.05f, 0, ICON_CLOUD);
  } else if (code == 45 || code == 48) {  // 霧
    iconCloud(cx, cy - 22, 1.0f, 0, ICON_CLOUD);
    iconLine(cx - 46, cy + 18, cx + 34, cy + 18, 7, ICON_FOG);
    iconLine(cx - 34, cy + 32, cx + 46, cy + 32, 7, ICON_FOG);
    iconLine(cx - 46, cy + 46, cx + 34, cy + 46, 7, ICON_FOG);
  } else if ((code >= 51 && code <= 67) || (code >= 80 && code <= 82)) {  // 霧雨・雨
    iconCloud(cx, cy - 22, 1.0f, 0, ICON_CLOUD);
    iconDrop(cx - 28, cy + 16);
    iconDrop(cx, cy + 16);
    iconDrop(cx + 28, cy + 16);
    iconDrop(cx - 15, cy + 32);
    iconDrop(cx + 13, cy + 32);
  } else if ((code >= 71 && code <= 77) || code == 85 || code == 86) {  // 雪
    iconCloud(cx, cy - 22, 1.0f, 0, ICON_CLOUD);
    iconFlake(cx - 28, cy + 24, 10);
    iconFlake(cx, cy + 40, 10);
    iconFlake(cx + 28, cy + 24, 10);
  } else if (code >= 95 && code <= 99) {  // 雷雨
    iconCloud(cx, cy - 22, 1.0f, 0, ICON_CLOUD_DARK);
    canvas->fillTriangle(cx + 12, cy - 8, cx - 16, cy + 26, cx + 5, cy + 26, ICON_BOLT);
    canvas->fillTriangle(cx - 10, cy + 53, cx + 18, cy + 17, cx - 4, cy + 17, ICON_BOLT);
    iconDrop(cx - 30, cy + 18);
    iconDrop(cx + 32, cy + 18);
  }
}

#endif  // WEATHER_ICONS_H
