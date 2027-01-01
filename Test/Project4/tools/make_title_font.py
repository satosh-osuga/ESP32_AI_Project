# Copyright (c) 2026 Satoshi.Osuga
# SPDX-License-Identifier: MIT
#
# OLED の曲名用の日本語フォント（TitleFont12.h）を作る。
#   py Test/Project4/tools/make_title_font.py
# 元のフォントは Cubic 11（SIL Open Font License 1.1）。Arduino の GFX_Library_for_Arduino に入っている u8g2 形式の配列を読む。
# 収録する文字: CP932 の文字（JIS 第1・第2水準漢字、かな、全角英数字、記号、半角カナ）、ASCII、欧文のアクセント付き文字。
# 元のフォントに無い文字は入らない。
import re
from pathlib import Path

SRC = Path.home() / 'Documents/Arduino/libraries/GFX_Library_for_Arduino/src/font/u8g2_font_cubic11_h_cjk.h'
OUT = Path(__file__).resolve().parent.parent / 'TitleFont12.h'
TOP = 9       # 一番上の行（ベースラインの1つ上が 0）
ROWS = 14     # 9 から -4 まで
CELL = 12     # 1文字の列数。全角の送り幅


def read_array(path):
    text = path.read_text(encoding='latin-1')
    text = text[text.index('U8G2_FONT_SECTION('):]
    text = text[text.index(') =') + 3:]
    data = bytearray()
    for s in re.findall(r'"((?:[^"\\]|\\.)*)"', text, re.S):
        for m in re.finditer(r'\\([0-7]{1,3})|\\(.)|([^\\])', s, re.S):
            if m[1]: data.append(int(m[1], 8) & 255)
            elif m[2]: data.append({'n': 10, 't': 9, 'r': 13}.get(m[2], ord(m[2])))
            else: data.append(ord(m[3]))
    return data + b'\0\0'


def decode(data):
    """文字コード -> (送り幅, 点の集合{(x, y)})。y はベースラインより上が正"""
    zero_bits, one_bits, *size_bits = data[2:9]
    glyphs = {}

    def glyph(code, start):
        pos = start * 8

        def bits(n):
            nonlocal pos
            v = 0
            for k in range(n):
                v |= (data[pos >> 3] >> (pos & 7) & 1) << k
                pos += 1
            return v

        w, h = bits(size_bits[0]), bits(size_bits[1])
        x, y, advance = (bits(n) - (1 << (n - 1)) for n in size_bits[2:5])
        pixels = []
        while len(pixels) < w * h:
            zeros, ones = bits(zero_bits), bits(one_bits)
            while True:
                pixels += [0] * zeros + [1] * ones
                if not bits(1): break
        glyphs[code] = (advance, {(x + i % w, y + h - 1 - i // w) for i, v in enumerate(pixels) if v})

    p = 23
    while data[p + 1]:
        glyph(data[p], p + 2)
        p += data[p + 1]
    p = 23 + (data[21] << 8 | data[22])
    while (data[p + 2], data[p + 3]) != (255, 255): p += 4  # 索引の表を飛ばす
    p += 4
    while data[p] or data[p + 1]:
        glyph(data[p] << 8 | data[p + 1], p + 3)
        p += data[p + 2]
    return glyphs


def wanted():
    codes = {*range(0x20, 0x7F), *range(0xA0, 0x180), *range(0x2010, 0x2040), *range(0xFF61, 0xFFA0)}
    for hi in range(0x81, 0xFD):
        for lo in range(0x40, 0xFD):
            try: ch = bytes([hi, lo]).decode('cp932')
            except UnicodeDecodeError: continue
            if len(ch) == 1 and ord(ch) < 0x10000: codes.add(ord(ch))
    return codes - set(range(0xE000, 0xF900))  # 外字の領域は除く


def main():
    glyphs = decode(read_array(SRC))
    codes = sorted(wanted() & glyphs.keys())
    jis = {bytes([a, b]).decode('euc_jp', 'ignore') for a in range(0xB0, 0xF5) for b in range(0xA1, 0xFF)}
    assert all(ord(c) in glyphs for c in jis if len(c) == 1), 'JIS 第1・第2水準の漢字が足りない'
    clipped, widths, columns = [], [], []
    for code in codes:
        advance, points = glyphs[code]
        if advance > CELL:  # 全角：左右の余白を詰めて、送り幅を 12 にする
            left, right = (min(x for x, _ in points), max(x for x, _ in points)) if points else (0, 0)
            shift = max(0, min(left, max(1, right - CELL + 1)))
            points = {(x - shift, y) for x, y in points}
            advance = CELL
        cols = [0] * CELL
        for x, y in points:
            row = TOP - y
            if 0 <= x < CELL and 0 <= row < ROWS: cols[x] |= 1 << row
            elif chr(code) not in clipped: clipped.append(chr(code))
        widths.append(advance)
        columns.append(cols)
    lines = ['// SPDX-License-Identifier: OFL-1.1',
             '// OLED の曲名用の日本語フォント（全角 12ドット）。tools/make_title_font.py で作ったもの。手で直さない。',
             '// 元のフォント: Cubic 11（https://github.com/ACh-K/Cubic-11）。M+ BITMAP FONTS をもとにしたフォント。',
             '// 必要な文字だけを取り出し、余白を詰めて、列ごとの並びに変換した。著作権表示とライセンスの全文は TitleFont12-OFL.txt']
    lines += ['#ifndef TITLE_FONT12_H', '#define TITLE_FONT12_H', '', '#include <stdint.h>', '',
              f'const int TITLE_FONT_COUNT = {len(codes)};', f'const int TITLE_FONT_ROWS = {ROWS};', f'const int TITLE_FONT_COLS = {CELL};', '',
              '// 文字コード（UTF-16 の範囲。昇順。二分探索で探す）', 'static const uint16_t TITLE_FONT_CODES[TITLE_FONT_COUNT] = {']
    lines += [','.join(f'0x{c:04X}' for c in codes[i:i + 24]) + ',' for i in range(0, len(codes), 24)]
    lines += ['};', '// 送り幅（ドット）', 'static const uint8_t TITLE_FONT_WIDTHS[TITLE_FONT_COUNT] = {']
    lines += [','.join(map(str, widths[i:i + 48])) + ',' for i in range(0, len(codes), 48)]
    lines += ['};', '// 1文字12列。ビット0が一番上の行', 'static const uint16_t TITLE_FONT_COLUMNS[TITLE_FONT_COUNT][TITLE_FONT_COLS] = {']
    lines += ['{' + ','.join(f'0x{v:X}' if v else '0' for v in c) + '},' for c in columns]
    lines += ['};', '', '#endif  // TITLE_FONT12_H', '']
    OUT.write_text('\n'.join(lines), encoding='utf-8', newline='\n')
    print(f'{OUT.name}: {len(codes)} 文字、端を切った文字 {len(clipped)}: {"".join(clipped)}')


main()
