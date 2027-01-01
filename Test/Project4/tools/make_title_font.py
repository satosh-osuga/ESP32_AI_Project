# Copyright (c) 2026 Satoshi.Osuga
# SPDX-License-Identifier: MIT
#
# OLED の曲名用の日本語フォント（TitleFont16.h）を作る。Pillow が必要。
#   py Test/Project4/tools/make_title_font.py
# 元のフォントは Windows に入っている Noto Sans JP（SIL Open Font License 1.1）。太さ 500、16ドット、濃さ16段階で描いたものを収録する。
# 収録する文字: CP932 の文字（JIS 第1・第2水準漢字、かな、全角英数字、記号、半角カナ）、ASCII、欧文のアクセント付き文字。
# 元のフォントに無い文字は入らない。
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

SRC = r'C:\Windows\Fonts\NotoSansJP-VF.ttf'
OUT = Path(__file__).resolve().parent.parent / 'TitleFont16.h'
SIZE = 16
WEIGHT = 500
ROWS = 20     # 曲名の高さ。ベースラインは上から16行目の下
PAD = 16      # 描くときの余白（原点より左や上にはみ出す文字のため）


def load_font():
    font = ImageFont.truetype(SRC, SIZE, layout_engine=ImageFont.Layout.BASIC)
    font.set_variation_by_axes([WEIGHT])
    return font


def render(font, text):
    """原点を (PAD, PAD) にして描いた濃さ（0〜255）の画像"""
    image = Image.new('L', (PAD * 2 + int(font.getlength(text)) + SIZE, PAD * 2 + ROWS))
    ImageDraw.Draw(image).text((PAD, PAD), text, fill=255, font=font)
    return image


def wanted():
    codes = {*range(0x20, 0x7F), *range(0xA0, 0x180), *range(0x2010, 0x2040), *range(0xFF61, 0xFFA0), 0x301C, 0x2212}
    for hi in range(0x81, 0xFD):
        for lo in range(0x40, 0xFD):
            try: ch = bytes([hi, lo]).decode('cp932')
            except UnicodeDecodeError: continue
            if len(ch) == 1 and ord(ch) < 0x10000: codes.add(ord(ch))
    return codes - set(range(0xE000, 0xF900))  # 外字の領域は除く


def main():
    font = load_font()
    missing = render(font, '\uFFFF').tobytes()  # フォントに無い文字の形
    jis = {bytes([a, b]).decode('euc_jp', 'ignore') for a in range(0xB0, 0xF5) for b in range(0xA1, 0xFF)}
    glyphs, nibbles, moved, clipped = [], [], [], []
    for code in sorted(wanted()):
        ch = chr(code)
        image = render(font, ch)
        if image.tobytes() == missing:
            assert ch not in jis, f'JIS 第1・第2水準の漢字が足りない: {ch}'
            continue
        image = image.point(lambda v: (v + 8) // 17)  # 0〜15
        x0, y0, x1, y1 = image.getbbox() or (PAD, PAD, PAD, PAD)
        top = max(0, min(y0 - PAD, ROWS - (y1 - y0)))  # はみ出す文字は上下に寄せる
        if top != y0 - PAD: moved.append(ch)
        if y1 - y0 > ROWS:
            clipped.append(ch)
            y1 = y0 + ROWS
        glyphs.append((len(nibbles), code, round(font.getlength(ch)), x0 - PAD, top, x1 - x0, y1 - y0))
        nibbles += image.crop((x0, y0, x1, y1)).tobytes()
    nibbles += [0] * (-len(nibbles) % 8)
    words = [sum(v << 4 * k for k, v in enumerate(nibbles[i:i + 8])) for i in range(0, len(nibbles), 8)]
    lines = ['// SPDX-License-Identifier: OFL-1.1',
             '// OLED の曲名用の日本語フォント（全角 16ドット、濃さ16段階）。tools/make_title_font.py で作ったもの。手で直さない。',
             '// 元のフォント: Noto Sans JP（https://fonts.google.com/noto/specimen/Noto+Sans+JP）。太さ 500。',
             '// 必要な文字だけを 16ドットで描き、配列に変換した。著作権表示とライセンスの全文は TitleFont16-OFL.txt',
             '#ifndef TITLE_FONT16_H', '#define TITLE_FONT16_H', '', '#include <stdint.h>', '',
             f'const int TITLE_FONT_COUNT = {len(glyphs)};', f'const int TITLE_FONT_ROWS = {ROWS};', '',
             'struct TitleGlyph {',
             '  uint32_t start;   // TITLE_FONT_PIXELS の何画素目からか',
             '  uint16_t code;    // 文字コード（UTF-16 の範囲）',
             '  uint8_t advance;  // 送り幅',
             '  int8_t left;      // 左のずれ',
             '  uint8_t top, width, height;  // 上端の行、画素のある範囲の大きさ',
             '};', '',
             '// 文字コードの昇順（二分探索で探す）', 'static const TitleGlyph TITLE_FONT_GLYPHS[TITLE_FONT_COUNT] = {']
    lines += [''.join('{' + ','.join(map(str, g)) + '},' for g in glyphs[i:i + 8]) for i in range(0, len(glyphs), 8)]
    lines += ['};', '// 1画素4ビットの濃さ。左上から右へ。1語に8画素で、下位のビットが先', 'static const uint32_t TITLE_FONT_PIXELS[] = {']
    lines += [','.join(f'0x{w:X}' if w > 9 else str(w) for w in words[i:i + 24]) + ',' for i in range(0, len(words), 24)]
    lines += ['};', '', '#endif  // TITLE_FONT16_H', '']
    OUT.write_text('\n'.join(lines), encoding='utf-8', newline='\n')
    print(f'{OUT.name}: {len(glyphs)} 文字、画素 {len(words) * 4} バイト、上下に寄せた文字 {len(moved)}: {"".join(moved)}、切った文字 {len(clipped)}: {"".join(clipped)}')


if __name__ == '__main__':
    main()
