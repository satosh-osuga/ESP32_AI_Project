# Copyright (c) 2026 Satoshi.Osuga
# SPDX-License-Identifier: MIT
# run.py 試験の一覧を4つずつ並行して動かし、4本の合計を出す。 引数: exe mode limit pairs(1本あたり) seed0 -- "params" "params" ...
import os,sys,subprocess,re,math
from concurrent.futures import ThreadPoolExecutor
i=sys.argv.index('--');exe,mode,limit,pairs,seed=sys.argv[1:i];sets=sys.argv[i+1:]
def one(a):
    p,s=a
    o=subprocess.run([os.path.abspath(exe+'.exe'),mode,limit,pairs,str(int(seed)+s)]+p.split(),capture_output=True,text=True).stdout.strip().splitlines()
    return o[-1] if o else 'none'
with ThreadPoolExecutor(4) as ex:
    fs=[(p,[ex.submit(one,(p,s)) for s in range(4)]) for p in sets]
    for p,f in fs:
        ls=[x.result() for x in f];w=l=d=0
        try:
            for x in ls:
                a,b,c=map(int,x.split()[0].split('-'));w+=a;l+=b;d+=c
            n=w+l+d;q=(w+d/2)/n;se=math.sqrt(max(0,(w+d/4)/n-q*q)/n)
            print(f'{p or "-":40s} {w}-{l}-{d} {q*100:.1f}% +-{196*se:.1f} | {ls[0].split("|",1)[1]}',flush=True)
        except Exception as e: print(p,'ERR',ls,flush=True)
