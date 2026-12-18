# Copyright (c) 2026 Satoshi.Osuga
# SPDX-License-Identifier: MIT
#
# 時計・天気と地震の画面用のフォント（VLW 形式の C 配列）を作る。Windows PowerShell 5.1 で動く（追加の道具は不要）。
#
#   powershell -ExecutionPolicy Bypass -File Project11\tools\make_fonts.ps1
#
# 引数なしで、下の「収録するフォント」の表にあるヘッダーをすべて Project11 に作り直す。
# 1つだけ作るときは、名前・文字・大きさを指定する。
#
#   powershell -ExecutionPolicy Bypass -File Project11\tools\make_fonts.ps1 -Name FontTest30 -Chars '0123' -EmSize 30
#
# 元のフォントは Noto Sans JP（SIL Open Font License 1.1。Windows 11 に入っている可変フォント）。
# 引数なしのときは、本体の FATFS に置く日本語フォント Project11/data/NotoSansJP42.vlw も作る（-DataOnly なら、それだけを作る）。
# こちらは JIS 第1水準漢字・かな・英数字・記号と、地名で使う第2水準漢字（$extraKanji）を収録する。文字コードの順に並べる（本体が確認するので、順番を変えないこと）。
#
# ヘッダーのフォントは、使う文字だけを収録する。地点名などの文字を変えたら、表の文字を直して作り直すこと。
# 元のフォントに無い文字があればエラーにする。
param(
  [string]$Name = '',        # 配列名。ファイル名は <配列名>.h
  [string]$Chars = '',       # 収録する文字（重複してもよい）
  [int]$EmSize = 0,          # 文字の大きさ（画素）。漢字の幅になる
  [string]$Weight = 'Bold',
  [string]$FontFile = "$env:WINDIR\Fonts\NotoSansJP-VF.ttf",
  [string]$OutputFolder = (Join-Path $PSScriptRoot '..'),
  [switch]$DataOnly          # 日本語フォントのファイルだけを作る
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName PresentationCore, WindowsBase, System.Xaml

Add-Type -ReferencedAssemblies PresentationCore, WindowsBase, System.Xaml -TypeDefinition @'
using System;
using System.Collections.Generic;
using System.IO;
using System.Windows;
using System.Windows.Media;
using System.Windows.Media.Imaging;

public static class VlwFontBuilder {
  class Glyph {
    public int Code, Height, Width, Advance, Top, Left;
    public byte[] Bitmap;
  }

  static void Write32(Stream s, int v) {
    s.WriteByte((byte)(v >> 24));
    s.WriteByte((byte)(v >> 16));
    s.WriteByte((byte)(v >> 8));
    s.WriteByte((byte)v);
  }

  // codes は昇順。戻り値は VLW 形式のデータ。元のフォントに無い文字があれば例外にする。
  // allowEmpty なら、画素の無い文字（全角の空白）を、幅と高さが 0 の文字として収録する
  public static byte[] Build(GlyphTypeface face, int[] codes, int em, bool allowEmpty) {
    // 1文字を描くマス目の大きさは、文字の大きさに合わせる（上下左右に余裕をとる）
    int cell = em * 2, originX = em / 2, baseline = em * 5 / 4;
    int maxAscent = 0, maxDescent = 0;
    var glyphs = new List<Glyph>();
    foreach (int code in codes) {
      ushort index;
      if (!face.CharacterToGlyphMap.TryGetValue(code, out index)) {
        throw new Exception("Glyph not found: U+" + code.ToString("X4"));
      }
      var visual = new DrawingVisual();
      using (DrawingContext dc = visual.RenderOpen()) {
        var group = new GeometryGroup();
        group.FillRule = FillRule.Nonzero;
        group.Children.Add(face.GetGlyphOutline(index, em, em));
        group.Transform = new TranslateTransform(originX, baseline);
        dc.DrawGeometry(Brushes.White, null, group);
      }
      var bitmap = new RenderTargetBitmap(cell, cell, 96, 96, PixelFormats.Pbgra32);
      bitmap.Render(visual);
      int stride = cell * 4;
      var pixels = new byte[stride * cell];
      bitmap.CopyPixels(pixels, stride, 0);

      int x0 = cell, y0 = cell, x1 = -1, y1 = -1;
      for (int y = 0; y < cell; y++) {
        for (int x = 0; x < cell; x++) {
          if (pixels[y * stride + x * 4 + 3] < 8) continue;
          x0 = Math.Min(x0, x);
          x1 = Math.Max(x1, x);
          y0 = Math.Min(y0, y);
          y1 = Math.Max(y1, y);
        }
      }
      if (x1 < 0) {
        if (!allowEmpty) throw new Exception("Empty glyph: U+" + code.ToString("X4"));
        x0 = originX;
        x1 = originX - 1;
        y0 = baseline;
        y1 = baseline - 1;
      }
      if (x0 <= 0 || y0 == 0 || x1 == cell - 1 || y1 == cell - 1) {
        throw new Exception("Glyph does not fit: U+" + code.ToString("X4"));
      }

      var g = new Glyph();
      g.Code = code;
      g.Advance = (int)Math.Round(face.AdvanceWidths[index] * em);
      g.Width = x1 - x0 + 1;
      g.Height = y1 - y0 + 1;
      g.Top = baseline - y0;  // ベースラインより上の画素数
      g.Left = x0 - originX;
      g.Bitmap = new byte[g.Width * g.Height];
      for (int y = 0; y < g.Height; y++) {
        for (int x = 0; x < g.Width; x++) g.Bitmap[y * g.Width + x] = pixels[(y0 + y) * stride + (x0 + x) * 4 + 3];
      }
      maxAscent = Math.Max(maxAscent, g.Top);
      maxDescent = Math.Max(maxDescent, g.Height - g.Top);
      glyphs.Add(g);
    }

    using (var s = new MemoryStream()) {
      Write32(s, glyphs.Count);
      Write32(s, 11);
      Write32(s, em);
      Write32(s, 0);
      Write32(s, maxAscent);
      Write32(s, maxDescent);
      foreach (Glyph g in glyphs) {
        Write32(s, g.Code);
        Write32(s, g.Height);
        Write32(s, g.Width);
        Write32(s, g.Advance);
        Write32(s, g.Top);
        Write32(s, g.Left);
        Write32(s, 0);
      }
      foreach (Glyph g in glyphs) s.Write(g.Bitmap, 0, g.Bitmap.Length);
      return s.ToArray();
    }
  }

  // C の配列の中身（10進数、1行 40 個）
  public static string ToC(byte[] data) {
    var sb = new System.Text.StringBuilder();
    for (int i = 0; i < data.Length; i++) {
      sb.Append(data[i]).Append(',');
      if (i % 40 == 39 || i == data.Length - 1) sb.Append('\n');
    }
    return sb.ToString();
  }
}
'@

# ---------- 収録するフォント ----------
$places = '札幌仙台東京横浜新潟名古屋大阪広島福岡那覇-'   # Settings.h の LOCATIONS の漢字と、表示できない地点名の代わりの「---」
$quakeText = '最大震度地震情報震源地-深さごく浅い0123456789km月日:' +   # 地震の画面の見出しと文（QuakeScreen.h）
  '津波の心配なし不明調査中若干の海面変動（被害）津波注意報津波予報（種類不明）'
# 日本語フォントのファイルに足す、地名（震央地名、市区町村名など）で使う漢字。第1水準と重複してもよい
$extraKanji = '檜渤嬬條檮竈籠耆諫鰺旛頸蘂'
$fonts = @(
  @{ Name = 'FontPlace44';   EmSize = 44;  Weight = 'Bold';   Chars = $places }
  @{ Name = 'FontList30';    EmSize = 30;  Weight = 'Bold';   Chars = $places }
  @{ Name = 'FontDate32';    EmSize = 32;  Weight = 'Medium'; Chars = '0123456789月日火水木金土()' }
  @{ Name = 'FontText26';    EmSize = 26;  Weight = 'Medium'; Chars = '今明日降水確率WiFi未接続気象庁発表' }
  @{ Name = 'FontPercent52'; EmSize = 52;  Weight = 'Bold';   Chars = '0123456789%-' }
  # 地震の画面：震度の数字、弱・強、マグニチュード、見出しと文
  @{ Name = 'FontQuake128';  EmSize = 128; Weight = 'Bold';   Chars = '1234567-' }
  @{ Name = 'FontQuake72';   EmSize = 72;  Weight = 'Bold';   Chars = '弱強' }
  @{ Name = 'FontQuake60';   EmSize = 60;  Weight = 'Bold';   Chars = 'M0123456789.-' }
  @{ Name = 'FontQuake32';   EmSize = 32;  Weight = 'Bold';   Chars = $quakeText }
)
if ($Name) {
  if (-not $Chars -or $EmSize -le 0) { throw '-Name needs -Chars and -EmSize' }
  $fonts = @(@{ Name = $Name; EmSize = $EmSize; Weight = $Weight; Chars = $Chars })
}

# ---------- 生成 ----------
$uri = (New-Object System.Uri((Resolve-Path $FontFile).Path)).AbsoluteUri
$family = @([System.Windows.Media.Fonts]::GetFontFamilies($uri))[0]
if (-not $family) { throw "Font not found: $FontFile" }
$folder = (Resolve-Path $OutputFolder).Path

# 太さを選んで、字形を取り出す
function Get-Face([string]$weight) {
  $typeface = New-Object System.Windows.Media.Typeface($family, [System.Windows.FontStyles]::Normal,
    [System.Windows.FontWeights]::$weight, [System.Windows.FontStretches]::Normal)
  $face = $null
  if (-not $typeface.TryGetGlyphTypeface([ref]$face)) { throw "Cannot load glyphs: $FontFile" }
  return $face
}

if ($DataOnly) { $fonts = @() }
foreach ($f in $fonts) {
  $face = Get-Face $f.Weight

  # 文字コードの順に並べ、重複を除く
  $codes = New-Object 'System.Collections.Generic.SortedSet[int]'
  foreach ($c in $f.Chars.ToCharArray()) { [void]$codes.Add([int]$c) }
  $array = New-Object 'int[]' $codes.Count
  $codes.CopyTo($array)
  $data = [VlwFontBuilder]::Build($face, $array, $f.EmSize, $false)

  $list = -join ($array | ForEach-Object { [char]$_ })
  $guard = $f.Name.ToUpper() + '_H'
  $text = @"
// Noto Sans JP $($f.Weight) $($f.EmSize)px（VLW 形式、$($array.Count) 文字）
// 元のフォント: Noto Sans JP (NotoSansJP-VF.ttf)
// Copyright 2014-2021 Adobe (http://www.adobe.com/), with Reserved Font Name 'Source'
// ライセンス: SIL Open Font License 1.1 (https://openfontlicense.org)
// SPDX-License-Identifier: OFL-1.1
// 生成方法: Project11/tools/make_fonts.ps1 で自動生成（直接編集しない）
// 収録文字: $list
#ifndef $guard
#define $guard

#include <Arduino.h>

const uint8_t $($f.Name)[] PROGMEM = {
$([VlwFontBuilder]::ToC($data))};

#endif  // $guard

"@
  $path = Join-Path $folder ($f.Name + '.h')
  [System.IO.File]::WriteAllText($path, $text.Replace("`r`n", "`n"), (New-Object System.Text.UTF8Encoding $false))
  '{0}: {1} glyphs, {2:N0} bytes' -f $path, $array.Count, $data.Length
}

# ---------- 本体の FATFS に置く日本語フォント ----------
if (-not $Name) {
  $codes = New-Object 'System.Collections.Generic.SortedSet[int]'
  function Add-Range([int]$from, [int]$to) { for ($c = $from; $c -le $to; $c++) { [void]$codes.Add($c) } }
  Add-Range 0x0021 0x007E   # 英数字・記号（半角の空白は、本体が幅を決める）
  Add-Range 0x2212 0x2212   # マイナス
  Add-Range 0x301C 0x301C   # 波ダッシュ
  Add-Range 0x3041 0x3096   # ひらがな
  Add-Range 0x30A1 0x30FA   # カタカナ
  Add-Range 0xFF01 0xFF5E   # 全角英数・記号

  # JIS X 0208 の 1・2 区の先頭（基本の記号）と 16〜47 区（第1水準漢字）を、Shift_JIS の番号から求める
  $sjis = [System.Text.Encoding]::GetEncoding(932)
  foreach ($range in @(@(0x8140, 0x81AC), @(0x889F, 0x9872))) {
    for ($n = $range[0]; $n -le $range[1]; $n++) {
      $trail = $n -band 0xFF
      if ($trail -lt 0x40 -or $trail -eq 0x7F -or $trail -gt 0xFC) { continue }
      $text = $sjis.GetString([byte[]]@(($n -shr 8), $trail))
      if ($text.Length -eq 1) { [void]$codes.Add([int][char]$text) }
    }
  }
  foreach ($c in $extraKanji.ToCharArray()) { [void]$codes.Add([int]$c) }
  $array = New-Object 'int[]' $codes.Count
  $codes.CopyTo($array)
  $data = [VlwFontBuilder]::Build((Get-Face 'Bold'), $array, 42, $true)
  $dataFolder = Join-Path $folder 'data'
  [void](New-Item -ItemType Directory -Force $dataFolder)
  $path = Join-Path $dataFolder 'NotoSansJP42.vlw'
  [System.IO.File]::WriteAllBytes($path, $data)
  '{0}: {1} glyphs, {2:N0} bytes' -f $path, $array.Count, $data.Length
}
