# Copyright (c) 2026 Satoshi.Osuga
# SPDX-License-Identifier: MIT
# train の出力から EvalTable.h を作る： make_table.py <train の出力> <EvalTable.h>
import re
import sys

t = open(sys.argv[1], encoding='utf8').read()


def arr(name, count):
    v = [int(x) for x in re.findall(r'-?\d+', re.search(name + r'\[[^=]*= \{(.*?)\n\};', t, re.S).group(1))]
    assert len(v) == count, (name, len(v))
    return v


P, H, S = arr('PIECE_VALUE', 16), arr('HAND_VALUE', 8), arr('SQUARE_VALUE', 891)
G, A, K = arr('GUARD_VALUE', 319), arr('ATTACK_VALUE', 319), arr('KING_VALUE', 81)
scale = re.search(r'NEAR_SCALE = (\d+)', t).group(1)
N = ['歩', '香', '桂', '銀', '金', '角', '飛', 'と、成香、成桂、成銀', '馬', '龍', '玉']


def rows(v, indent):
    return ''.join(indent + ', '.join('%4d' % x for x in v[r:r + 9]) + ',\n' for r in range(0, 81, 9))


o = '''// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef EVALTABLE_H
#define EVALTABLE_H

// 評価の点（歩が 100 前後）。このプログラムどうしの約2万局の局面から、勝敗と読みの結果に合うように計算で求めた。
// 1つずつ手で直すものではない。盤の表は、先手から見て左上（９一）から右下（１九）の順

#include <stdint.h>

const int16_t PIECE_VALUE[16] = { ''' + ', '.join(map(str, P)) + ''' };
const int16_t HAND_VALUE[8] = { ''' + ', '.join(map(str, H)) + ''' };

const uint8_t VALUE_ROW[16] = { 0, 0, 1, 2, 3, 4, 5, 6, 10, 7, 7, 7, 7, 0, 8, 9 };  // 駒の種類から、下の表の行
const uint8_t HAND_WEIGHT[8] = { 0, 1, 2, 2, 4, 5, 6, 8 };                          // 持ち駒の、攻めの強さ
const int SAFETY_SCALE = ''' + scale + ''';                                                      // 相手の持ち駒の強さ1につき、玉の安全を何/1024 重く見るか

// 駒のある場所の点
const int8_t SQUARE_VALUE[11][81] = {
'''
for i in range(11):
    o += '  {  // ' + N[i] + '\n' + rows(S[i * 81:], '    ') + '  },\n'
o += '};\n\n// 玉のまわりの駒の点。列は 0 が遠い駒、1 からは玉の3段前〜3段後ろの順に、左右に 0〜3 マス離れた駒\n'
for name, v, who in (('GUARD_VALUE', G, '味方の駒'), ('ATTACK_VALUE', A, '相手の駒')):
    o += 'const int8_t %s[11][29] = {  // %s\n' % (name, who)
    for i in range(11):
        w = v[i * 29:i * 29 + 29]
        o += '  { %d,  // %s\n' % (w[0], N[i])
        for r in range(7):
            o += '    ' + ', '.join('%4d' % x for x in w[1 + r * 4:5 + r * 4]) + ',' + ('\n' if r in (2, 6) else ' ')
        o += '  },\n'
    o += '};\n\n'
o += '// 玉のいる場所の点（玉の安全の一部）\nconst int8_t KING_VALUE[81] = {\n' + rows(K, '  ') + '};\n\n#endif  // EVALTABLE_H\n'
open(sys.argv[2], 'w', encoding='utf8', newline='').write(o)
