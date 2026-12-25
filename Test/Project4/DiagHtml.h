// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef DIAG_HTML_H
#define DIAG_HTML_H

// /diag.html の初期内容（縦長の診断画面）。/api/diag を1秒ごとに取得して、CPU負荷・メモリ・WiFi・FATFSを表示する。
// FATFSに /diag.html が無いときだけ書き出すので、内容を変えたら /diag.html を削除して再起動する。

#include <Arduino.h>

const char DEFAULT_DIAG_HTML[] PROGMEM = R"HTML(<!DOCTYPE html>
<html lang="ja">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<meta name="theme-color" content="#0F0F23">
<title>診断 ESP32-S3</title>
<style>
:root{--bg:#0F0F23;--card:#1B1B30;--line:#312E81;--text:#E8E8FF;--dim:#A5A8D6;--sky:#7DD3FC;--ok:#22C55E;--warn:#FBBF24;--ng:#FB7185}
*{box-sizing:border-box;margin:0;padding:0}
body{font-family:system-ui,'Hiragino Sans','Yu Gothic UI',Meiryo,sans-serif;color:var(--text);background:var(--bg);min-height:100vh;padding:16px}
main{max-width:420px;margin:0 auto;display:flex;flex-direction:column;gap:14px}
a{display:inline-flex;align-items:center;min-height:44px;color:var(--sky);text-decoration:none;font-size:14px}
h1{font-size:18px}
section{background:var(--card);border:1px solid var(--line);border-radius:20px;padding:16px 18px}
h2{font-size:12px;font-weight:600;letter-spacing:.04em;color:var(--dim);margin-bottom:10px}
.v{font-size:22px;font-weight:700;font-variant-numeric:tabular-nums}
.s{margin-top:6px;font-size:12px;color:var(--dim);font-variant-numeric:tabular-nums;overflow-wrap:anywhere}
.bar{height:10px;margin-top:8px;background:var(--bg);border-radius:99px;overflow:hidden}
.bar i{display:block;height:100%;width:0;background:var(--sky);border-radius:99px;transition:width .3s}
canvas{display:block;width:100%;height:120px;margin-top:8px}
.lg{display:flex;gap:14px;font-size:12px;color:var(--dim)}
.lg b{font-weight:600}
.lv{display:flex;gap:4px;align-items:flex-end;height:28px;margin-top:8px}
.lv i{width:10px;background:var(--bg);border-radius:2px}
.lv i.on{background:var(--sky)}
</style>
</head>
<body>
<main>
  <a href="/">&larr; プレイヤー</a>
  <h1>診断</h1>
  <section>
    <h2>CPU負荷</h2>
    <div class="lg"><span style="color:#7DD3FC">&#9632; コア0 <b id="c0">-</b></span><span style="color:#FBBF24">&#9632; コア1 <b id="c1">-</b></span></div>
    <canvas id="cv" width="360" height="120"></canvas>
  </section>
  <section>
    <h2>メモリ</h2>
    <div class="v" id="hv">-</div>
    <div class="bar"><i id="hb"></i></div>
    <div class="s" id="hs"></div>
    <div class="v" id="pv" style="margin-top:12px">-</div>
    <div class="bar"><i id="pb"></i></div>
  </section>
  <section>
    <h2>WiFi電波強度</h2>
    <div class="v" id="rv">-</div>
    <div class="lv" id="lv"><i style="height:20%"></i><i style="height:40%"></i><i style="height:60%"></i><i style="height:80%"></i><i style="height:100%"></i></div>
    <div class="s" id="rs"></div>
  </section>
  <section>
    <h2>FATFS（空き容量）</h2>
    <div class="v" id="fv">-</div>
    <div class="bar"><i id="fb"></i></div>
    <div class="s" id="fs"></div>
  </section>
  <div class="s" id="up" style="text-align:center"></div>
</main>
<script>
var H0=[],H1=[],N=60,busy=false;
function $(i){return document.getElementById(i)}
function mb(b){return (b/1048576).toFixed(2)+' MB'}
function kb(b){return (b/1024).toFixed(0)+' KB'}
function pct(a,b){return b?Math.max(0,Math.min(100,a*100/b)):0}
function draw(){
  var c=$('cv'),x=c.getContext('2d'),w=c.width,h=c.height;
  x.clearRect(0,0,w,h);
  x.strokeStyle='#312E81';x.lineWidth=1;
  for(var g=0;g<=4;g++){x.beginPath();x.moveTo(0,g*(h-1)/4+.5);x.lineTo(w,g*(h-1)/4+.5);x.stroke()}
  [[H0,'#7DD3FC'],[H1,'#FBBF24']].forEach(function(s){
    x.strokeStyle=s[1];x.lineWidth=2;x.beginPath();
    s[0].forEach(function(v,i){var px=(N-s[0].length+i)*w/(N-1),py=h-1-v*(h-2)/100;i?x.lineTo(px,py):x.moveTo(px,py)});
    x.stroke();
  });
}
function show(d){
  H0.push(d.cpu0);H1.push(d.cpu1);if(H0.length>N){H0.shift();H1.shift()}
  $('c0').textContent=d.cpu0+'%';$('c1').textContent=d.cpu1+'%';draw();
  var hu=d.heapTotal-d.heapFree;
  $('hv').textContent='内部 '+kb(d.heapFree)+' 空き / '+kb(d.heapTotal);
  $('hb').style.width=pct(hu,d.heapTotal)+'%';
  $('hs').textContent='最小空き '+kb(d.heapMin)+' / 最大連続 '+kb(d.heapLargest);
  $('pv').textContent='PSRAM '+mb(d.psramFree)+' 空き / '+mb(d.psramTotal);
  $('pb').style.width=pct(d.psramTotal-d.psramFree,d.psramTotal)+'%';
  var r=d.rssi,l=r>=-55?5:r>=-65?4:r>=-72?3:r>=-80?2:1;
  $('rv').textContent=r+' dBm';
  Array.prototype.forEach.call($('lv').children,function(e,i){e.className=i<l?'on':''});
  $('rs').textContent=d.ssid+' / '+d.ip;
  var fu=d.fsUsed;
  $('fv').textContent=mb(d.fsTotal-fu)+' 空き';
  $('fb').style.width=pct(fu,d.fsTotal)+'%';
  $('fs').textContent='使用 '+mb(fu)+' / 全体 '+mb(d.fsTotal);
  var u=d.uptime;
  $('up').textContent='稼働時間 '+Math.floor(u/3600)+'時間'+Math.floor(u%3600/60)+'分'+u%60+'秒';
}
function poll(){
  if(busy||document.hidden)return;
  busy=true;
  fetch('/api/diag',{cache:'no-store'}).then(function(r){return r.json()}).then(show).catch(function(){}).then(function(){busy=false});
}
setInterval(poll,1000);poll();
</script>
</body>
</html>
)HTML";

#endif  // DIAG_HTML_H
