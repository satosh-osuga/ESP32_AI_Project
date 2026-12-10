# Copyright (c) 2026 Satoshi.Osuga
# SPDX-License-Identifier: MIT
#
# 本体画面の曲名用の日本語フォント（VLW 形式）を作る。Windows PowerShell 5.1 で動く（追加の道具は不要）。
#
#   powershell -ExecutionPolicy Bypass -File Project9\tools\make_title_font.ps1
#
# 元のフォントは Noto Sans JP（SIL Open Font License 1.1。Windows 11 に入っている可変フォント）。
# 出力は Project9/data/NotoSansJP24.vlw。ライセンス文は同じフォルダーの OFL.txt。
# 収録する文字: CP932 の全角文字（JIS 第1・第2水準漢字、NEC・IBM の拡張文字を含む）と半角カナ、かな、英数字、
# 欧文のアクセント付き文字、記号。元のフォントに無い文字は入らない。
# 文字は文字コードの順に並べる（本体は二分探索で探すので、順番を変えないこと）。
param(
  [string]$FontFile = "$env:WINDIR\Fonts\NotoSansJP-VF.ttf",
  [string]$Weight = 'Medium',
  [int]$EmSize = 23,       # 文字の大きさ（画素）。漢字の幅になる
  [int]$MaxAscent = 21,    # ベースラインより上の画素数の上限
  [int]$MaxDescent = 6,    # ベースラインより下の画素数の上限
  [string]$Output = (Join-Path $PSScriptRoot '..\data\NotoSansJP24.vlw')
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

public static class TitleFontBuilder {
  class Glyph {
    public int Code, Height, Width, Advance, Top, Left;
    public byte[] Bitmap;
  }

  const int Cell = 64, OriginX = 20, Baseline = 42, Columns = 32, Rows = 16;

  static void Write32(Stream s, int v) {
    s.WriteByte((byte)(v >> 24));
    s.WriteByte((byte)(v >> 16));
    s.WriteByte((byte)(v >> 8));
    s.WriteByte((byte)v);
  }

  // codes は昇順。戻り値は { 収録した文字数, 上下を寄せた文字数, 端を切った文字数 }
  public static int[] Build(GlyphTypeface face, int[] codes, int em, int maxAscent, int maxDescent, string path) {
    var present = new List<int>();
    foreach (int c in codes) if (face.CharacterToGlyphMap.ContainsKey(c)) present.Add(c);

    var glyphs = new List<Glyph>();
    int shifted = 0, clipped = 0;
    for (int start = 0; start < present.Count; start += Columns * Rows) {
      int n = Math.Min(Columns * Rows, present.Count - start);
      var visual = new DrawingVisual();
      using (DrawingContext dc = visual.RenderOpen()) {
        for (int i = 0; i < n; i++) {
          Geometry outline = face.GetGlyphOutline(face.CharacterToGlyphMap[present[start + i]], em, em);
          var group = new GeometryGroup();
          group.FillRule = FillRule.Nonzero;
          group.Children.Add(outline);
          group.Transform = new TranslateTransform((i % Columns) * Cell + OriginX, (i / Columns) * Cell + Baseline);
          dc.DrawGeometry(Brushes.White, null, group);
        }
      }
      var bitmap = new RenderTargetBitmap(Columns * Cell, Rows * Cell, 96, 96, PixelFormats.Pbgra32);
      bitmap.Render(visual);
      int stride = Columns * Cell * 4;
      var pixels = new byte[stride * Rows * Cell];
      bitmap.CopyPixels(pixels, stride, 0);

      for (int i = 0; i < n; i++) {
        int code = present[start + i];
        int cx = (i % Columns) * Cell, cy = (i / Columns) * Cell;
        int x0 = Cell, y0 = Cell, x1 = -1, y1 = -1;
        for (int y = 0; y < Cell; y++) {
          for (int x = 0; x < Cell; x++) {
            if (pixels[(cy + y) * stride + (cx + x) * 4 + 3] < 8) continue;
            x0 = Math.Min(x0, x);
            x1 = Math.Max(x1, x);
            y0 = Math.Min(y0, y);
            y1 = Math.Max(y1, y);
          }
        }
        var g = new Glyph();
        g.Code = code;
        g.Advance = (int)Math.Round(face.AdvanceWidths[face.CharacterToGlyphMap[code]] * em);
        g.Bitmap = new byte[0];
        if (x1 >= 0) {
          int top = Baseline - y0;             // ベースラインより上の画素数
          int bottom = y1 + 1 - Baseline;      // ベースラインより下の画素数
          int move = 0;                        // 下へずらす画素数
          if (top > maxAscent) move = Math.Max(0, Math.Min(top - maxAscent, maxDescent - bottom));
          else if (bottom > maxDescent) move = -Math.Max(0, Math.Min(bottom - maxDescent, maxAscent - top));
          if (move != 0) shifted++;
          top -= move;
          bottom += move;
          int cutTop = Math.Max(0, top - maxAscent), cutBottom = Math.Max(0, bottom - maxDescent);
          if (cutTop > 0 || cutBottom > 0) clipped++;
          g.Width = x1 - x0 + 1;
          g.Height = y1 - y0 + 1 - cutTop - cutBottom;
          g.Top = top - cutTop;
          g.Left = x0 - OriginX;
          g.Bitmap = new byte[g.Width * g.Height];
          for (int y = 0; y < g.Height; y++) {
            for (int x = 0; x < g.Width; x++) {
              g.Bitmap[y * g.Width + x] = pixels[(cy + y0 + cutTop + y) * stride + (cx + x0 + x) * 4 + 3];
            }
          }
        }
        // 結合文字の濁点・半濁点は、本体では直前の文字の左端を基準に重ねる
        if (code == 0x3099 || code == 0x309A) {
          if (g.Left < 0) g.Left += em;
          g.Advance = 0;
        }
        glyphs.Add(g);
      }
    }

    Directory.CreateDirectory(Path.GetDirectoryName(path));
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
      File.WriteAllBytes(path, s.ToArray());
    }
    return new int[] { glyphs.Count, shifted, clipped };
  }
}
'@

# ---------- 収録する文字 ----------
$codes = New-Object 'System.Collections.Generic.SortedSet[int]'
function Add-Range([int]$from, [int]$to) { for ($c = $from; $c -le $to; $c++) { [void]$codes.Add($c) } }

Add-Range 0x0020 0x007E   # 英数字・記号
Add-Range 0x00A0 0x017F   # 欧文のアクセント付き文字
Add-Range 0x0391 0x03C9   # ギリシャ文字
Add-Range 0x0401 0x0451   # キリル文字
Add-Range 0x2010 0x205E   # ダッシュ、引用符、三点リーダーなど
Add-Range 0x20AC 0x20AC   # ユーロ
Add-Range 0x2100 0x218B   # ローマ数字、単位記号など
Add-Range 0x2190 0x21D4   # 矢印
Add-Range 0x2212 0x2212   # マイナス
Add-Range 0x2460 0x24FF   # 丸数字
Add-Range 0x25A0 0x25FF   # 図形
Add-Range 0x2600 0x266F   # 星、ハート、音符など
Add-Range 0x3000 0x303F   # 和文の記号
Add-Range 0x3041 0x30FF   # ひらがな・カタカナ（結合文字の濁点を含む）
Add-Range 0x31F0 0x31FF   # カタカナの小書き文字
Add-Range 0xFF01 0xFF9F   # 全角英数・半角カナ
Add-Range 0xFFE0 0xFFE6   # 全角の通貨記号など

# CP932 の2バイト文字（JIS 第1・第2水準漢字と記号、NEC・IBM の拡張文字）
$sjis = [System.Text.Encoding]::GetEncoding(932)
foreach ($lead in (@(0x81..0x9F) + @(0xE0..0xEF) + @(0xFA..0xFC))) {
  foreach ($trail in 0x40..0xFC) {
    if ($trail -eq 0x7F) { continue }
    $s = $sjis.GetString([byte[]]@($lead, $trail))
    if ($s.Length -ne 1) { continue }
    $c = [int][char]$s
    # 割り当ての無い番号は「・」や私用領域の文字になるので除く
    if (($c -eq 0x30FB -and -not ($lead -eq 0x81 -and $trail -eq 0x45)) -or ($c -ge 0xE000 -and $c -le 0xF8FF) -or $c -lt 0x80) { continue }
    [void]$codes.Add($c)
  }
}

# ---------- 生成 ----------
$uri = (New-Object System.Uri((Resolve-Path $FontFile).Path)).AbsoluteUri
$family = @([System.Windows.Media.Fonts]::GetFontFamilies($uri))[0]
if (-not $family) { throw "Font not found: $FontFile" }
$typeface = New-Object System.Windows.Media.Typeface($family, [System.Windows.FontStyles]::Normal,
  [System.Windows.FontWeights]::$Weight, [System.Windows.FontStretches]::Normal)
$face = $null
if (-not $typeface.TryGetGlyphTypeface([ref]$face)) { throw "Cannot load glyphs: $FontFile" }

$Output = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Output)
$array = New-Object 'int[]' $codes.Count
$codes.CopyTo($array)
$result = [TitleFontBuilder]::Build($face, $array, $EmSize, $MaxAscent, $MaxDescent, $Output)
"{0}: {1} glyphs, {2:N0} bytes (moved {3}, clipped {4})" -f $Output, $result[0], (Get-Item $Output).Length, $result[1], $result[2]
