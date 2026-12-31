# Copyright (c) 2026 Satoshi.Osuga
# SPDX-License-Identifier: MIT
# python-shogi で、王手の連続だけの詰みを独立に確かめる。最短の手数も
import shogi,sys
def usi(m):
    s=lambda q:'%d%s'%(9-(q%10-1),'abcdefghi'[q//10-2]); f=m>>7&127
    return ' PLNSGBR'[f]+'*'+s(m&127) if m&0x8000 else s(f)+s(m&127)+('+' if m&0x4000 else '')
def mate(b,n):
    for m in list(b.legal_moves):
        b.push(m); ok=False
        if b.is_check():
            ev=list(b.legal_moves)
            ok=not ev
            if ev and n>1:
                ok=True
                for e in ev:
                    b.push(e); r=mate(b,n-2); b.pop()
                    if not r: ok=False;break
        b.pop()
        if ok: return True
    return False
seen=set()
for l in open(sys.argv[1]):
    a=list(map(int,l.split()));b=shogi.Board()
    for m in a[2:]: b.push_usi(usi(m))
    n=next((k for k in (1,3,5) if k<=a[0] and mate(b,k)),0)
    print(a[0],n,'OK' if n==a[0] else 'NG',b.sfen());seen.add(b.sfen())
print(len(seen),'distinct')
