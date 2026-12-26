// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef INDEX_HTML_H
#define INDEX_HTML_H

// /index.html の初期内容。ページ内のJavaScriptが /api/status から状態を取得して表示する。
// FATFSに /index.html が無いときだけ書き出すので、内容を変えたら /index.html を削除して再起動する。
// LAN内だけで表示できるよう、外部のフォントや画像は読み込まない。

#include <Arduino.h>

const char DEFAULT_INDEX_HTML[] PROGMEM = R"HTML(<!DOCTYPE html>
<html lang="ja">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<meta name="theme-color" content="#0d0f1a">
<title>Music Player T-Display S3 AMOLED (NAS)</title>
<style>
:root{--bg:#0d0f1a;--card:rgba(255,255,255,.055);--line:rgba(255,255,255,.09);--text:#eef0ff;--dim:#8d93b3;--a:#7c5cff;--b:#22d3ee;--ok:#34d399;--warn:#fbbf24;--ng:#fb7185}
*{box-sizing:border-box;margin:0;padding:0}
body{font-family:system-ui,-apple-system,"Segoe UI","Hiragino Kaku Gothic ProN",Meiryo,sans-serif;color:var(--text);min-height:100vh;display:flex;align-items:center;justify-content:center;padding:16px;
  background:radial-gradient(900px 600px at 10% 0%,rgba(124,92,255,.28),transparent 60%),radial-gradient(800px 600px at 100% 100%,rgba(34,211,238,.18),transparent 60%),var(--bg)}
main{width:100%;max-width:420px;background:var(--card);border:1px solid var(--line);border-radius:28px;padding:22px 24px;box-shadow:0 30px 80px rgba(0,0,0,.5);backdrop-filter:blur(18px)}
header{display:flex;justify-content:space-between;align-items:center;gap:10px;font-size:11px;letter-spacing:.03em;color:var(--dim)}
header>span:first-child{min-width:0;overflow-wrap:anywhere}
.badge{flex:none;display:flex;align-items:center;gap:6px;letter-spacing:.04em;border:1px solid var(--line);border-radius:99px;padding:4px 10px;color:var(--text)}
.badge i{width:8px;height:8px;border-radius:50%;background:var(--dim);box-shadow:0 0 8px currentColor}
.badge.ok i{background:var(--ok);color:var(--ok)}
.badge.warn i{background:var(--warn);color:var(--warn)}
.badge.ng i{background:var(--ng);color:var(--ng)}
.stage{display:flex;justify-content:center;align-items:flex-end;gap:14px;margin:20px 0 16px}
.spk{flex:none;display:block;width:72px;height:94px;filter:drop-shadow(0 8px 14px rgba(0,0,0,.55))}
.spk .wf,.spk .tw{transform-box:fill-box;transform-origin:center}
.playing .spk .wf{animation:pump .5s ease-in-out infinite alternate}
.playing .spk .tw{animation:pump .25s ease-in-out infinite alternate}
@keyframes pump{to{transform:scale(1.06)}}
.spacer{width:95px}
.info{text-align:center}
#title{font-size:20px;font-weight:700;line-height:1.35;overflow-wrap:anywhere;min-height:27px}
#sub{margin-top:6px;font-size:13px;color:var(--dim);overflow-wrap:anywhere}
#sub:empty{display:none}
.meta{margin-top:12px;font-size:11px;color:var(--dim)}
.meta div{display:flex;justify-content:center;flex-wrap:wrap;gap:8px}
.meta div+div{margin-top:8px}
.meta span{border:1px solid var(--line);border-radius:99px;padding:3px 10px}
/* 狭い幅でも、2行目の長い名前どうしが横に並ぶように詰める */
@media (max-width:379px){.meta div{gap:6px}.meta span{padding:3px 7px}}
#err{display:none;margin-top:14px;padding:10px 12px;border-radius:12px;font-size:12px;line-height:1.5;overflow-wrap:anywhere;background:rgba(251,113,133,.12);border:1px solid rgba(251,113,133,.35);color:#fecdd3}
.ctrl{display:flex;justify-content:center;align-items:center;gap:22px;margin:22px 0 18px}
button{border:0;cursor:pointer;color:var(--text);background:var(--card);border-radius:50%;display:grid;place-items:center;transition:transform .12s,filter .12s}
button:hover{filter:brightness(1.35)}
button:active{transform:scale(.92)}
button:focus-visible,input:focus-visible,summary:focus-visible{outline:2px solid var(--b);outline-offset:3px}
button svg{width:24px;height:24px;fill:currentColor}
.side{width:54px;height:54px;border:1px solid var(--line)}
.mset{display:flex;flex-direction:column;gap:8px}
.mini{width:40px;height:40px;border:1px solid var(--line);border-radius:10px}
.mini svg{width:20px;height:20px}
#play{width:74px;height:74px;background:linear-gradient(135deg,var(--a),var(--b));box-shadow:0 10px 30px rgba(124,92,255,.5)}
#play svg{width:32px;height:32px}
.seek{display:flex;align-items:center;gap:12px;padding-top:18px;border-top:1px solid var(--line);font-size:12px;color:var(--dim);font-variant-numeric:tabular-nums}
.seek span{flex:none;min-width:34px;text-align:center}
.seek input{min-width:0}
/* シークできない曲は、位置の表示だけにする（つまみを隠す） */
input#seek:disabled{opacity:.55}
input#seek:disabled::-webkit-slider-thumb{visibility:hidden}
input#seek:disabled::-moz-range-thumb{visibility:hidden}
.vol{display:flex;align-items:center;gap:12px;margin-top:16px;font-size:12px;color:var(--dim)}
.vol svg{width:20px;height:20px;fill:currentColor;flex:none}
#volv{width:28px;text-align:right;font-variant-numeric:tabular-nums}
input[type=range]{flex:1;-webkit-appearance:none;appearance:none;height:6px;border-radius:99px;background:linear-gradient(90deg,var(--a),var(--b)) 0/var(--p,60%) 100% no-repeat,rgba(255,255,255,.12)}
input[type=range]::-webkit-slider-thumb{-webkit-appearance:none;width:18px;height:18px;border-radius:50%;background:#fff;cursor:pointer}
input[type=range]::-moz-range-thumb{width:18px;height:18px;border:0;border-radius:50%;background:#fff;cursor:pointer}
.folders{margin-top:20px;border:1px solid var(--line);border-radius:16px;overflow:hidden}
.fhead{display:flex;align-items:center;justify-content:space-between;gap:6px;padding:8px;border-bottom:1px solid var(--line)}
.fhead span{font-size:12px;color:var(--dim);text-align:center;white-space:nowrap}
.fhead button{border-radius:99px;border:1px solid var(--line);padding:7px 9px;font:inherit;font-size:12px;white-space:nowrap}
/* 横1列に入らない幅では、フォルダー番号を上の段にする */
@media (max-width:449px){.fhead{flex-wrap:wrap}.fhead span{order:-1;width:100%}}
.fsel{padding:8px;border-bottom:1px solid var(--line)}
#fsel{width:100%;padding:10px 12px;border-radius:12px;border:1px solid var(--line);background:#171a2b;color:var(--text);font:inherit;font-size:13px;cursor:pointer}
#fsel option{background:#171a2b;color:var(--text)}
#tlist{list-style:none;margin-top:10px;max-height:152px;overflow-y:auto;position:relative}
#tlist button{display:flex;align-items:center;gap:10px;width:100%;height:38px;padding:0 14px;border-radius:0;background:none;font:inherit;font-size:13px;text-align:left}
#tlist button:hover{background:var(--card)}
#tlist button span{flex:1;min-width:0;overflow:hidden;white-space:nowrap;text-overflow:ellipsis}
#tlist small{color:var(--dim);flex:none;min-width:2ch;font-variant-numeric:tabular-nums}
#tlist [aria-current=true]{background:linear-gradient(90deg,rgba(124,92,255,.35),rgba(34,211,238,.12));box-shadow:inset 3px 0 var(--b);font-weight:700}
.rescan{display:block;width:100%;margin-top:18px;padding:11px;border-radius:12px;border:1px solid var(--line);font:inherit;font-size:13px}
footer,.dgrid{display:grid;grid-template-columns:repeat(3,1fr);gap:10px;margin-top:18px;padding-top:16px;border-top:1px solid var(--line);font-size:10px;color:var(--dim);text-align:center}
.dgrid{margin-top:12px;padding-top:0;border-top:0}
.dgrid.cpu{grid-template-columns:repeat(2,1fr)}
#diag{margin-top:16px;padding-top:14px;border-top:1px solid var(--line)}
#diag summary{font-size:12px;color:var(--dim);cursor:pointer}
.bar{height:6px;margin-top:5px;border-radius:99px;overflow:hidden;background:rgba(255,255,255,.12)}
.bar i{display:block;height:100%;width:0;background:var(--ok)}
.bar i.high{background:#fb923c}
footer b,.dgrid b{display:block;margin-top:2px;font-size:12px;font-weight:600;color:var(--text);font-variant-numeric:tabular-nums}
/* Bluetooth 入力中は、使えない表示と操作を隠して、案内を出す */
#btnote{display:none;margin-top:20px;padding:14px 12px;border:1px solid var(--line);border-radius:16px;font-size:12px;line-height:1.6;color:var(--dim);text-align:center}
.bt #btnote{display:block}
.bt .seek,.bt .folders,.bt .rescan,.bt #mode,.bt #modeTxt,.bt #track{display:none}
.bt .vol{margin-top:0;padding-top:18px;border-top:1px solid var(--line)}
@media (prefers-reduced-motion:reduce){.spk .wf,.spk .tw{animation:none!important}}
</style>
</head>
<body>
<main id="app">
  <header>
    <span>Music Player T-Display S3 AMOLED&nbsp; (NAS)</span>
    <span id="badge" class="badge"><i></i><span id="src">接続中</span></span>
  </header>

  <svg width="0" height="0" style="position:absolute" aria-hidden="true"><defs>
    <linearGradient id="wood" x1="0" y1="0" x2="1" y2="0"><stop offset="0" stop-color="#b87a3e"/><stop offset=".5" stop-color="#9a6330"/><stop offset="1" stop-color="#a96d36"/></linearGradient>
    <radialGradient id="cone" cx=".4" cy=".35" r=".8"><stop offset="0" stop-color="#5a4c40"/><stop offset="1" stop-color="#1f1913"/></radialGradient>
  </defs></svg>
  <div class="stage" aria-hidden="true">
    <svg class="spk" viewBox="0 0 76 99">
      <rect x="1" y="1" width="74" height="97" rx="7" fill="url(#wood)" stroke="#3b2210" stroke-width="1.6"/>
      <g fill="none" stroke="#4a2a12" stroke-opacity=".35" stroke-width=".8">
        <path d="M4 14C20 18 30 10 46 14S66 12 72 16"/><path d="M4 34C18 30 34 38 50 33S68 36 72 32"/>
        <path d="M4 52C22 56 32 48 48 52S66 50 72 54"/><path d="M4 76C18 72 34 80 50 75S68 78 72 74"/><path d="M4 90C20 94 34 86 50 90S66 88 72 92"/>
      </g>
      <rect x="4.5" y="4.5" width="67" height="90" rx="5" fill="none" stroke="#ffe1b4" stroke-opacity=".2"/>
      <g fill="#2a1a0c"><circle cx="9" cy="9" r="1.6"/><circle cx="67" cy="9" r="1.6"/><circle cx="9" cy="90" r="1.6"/><circle cx="67" cy="90" r="1.6"/></g>
      <g class="tw"><circle cx="38" cy="24" r="10" fill="#1b1511" stroke="#c8ad7a" stroke-width="1.6"/><circle cx="38" cy="24" r="4.5" fill="#3a2f26"/><circle cx="36.5" cy="22.5" r="1.4" fill="#fff" fill-opacity=".3"/></g>
      <circle cx="38" cy="65" r="25" fill="#1b1511" stroke="#3b2210" stroke-width="1.5"/>
      <g class="wf"><circle cx="38" cy="65" r="21" fill="url(#cone)" stroke="#c8ad7a" stroke-width="1.6"/><circle cx="38" cy="65" r="12" fill="none" stroke="#000" stroke-opacity=".35"/><circle cx="38" cy="65" r="6" fill="#5a4c40"/><circle cx="36" cy="63" r="1.8" fill="#fff" fill-opacity=".25"/></g>
    </svg>
    <div class="spacer"></div>
    <svg class="spk" viewBox="0 0 76 99">
      <rect x="1" y="1" width="74" height="97" rx="7" fill="url(#wood)" stroke="#3b2210" stroke-width="1.6"/>
      <g fill="none" stroke="#4a2a12" stroke-opacity=".35" stroke-width=".8">
        <path d="M4 18C20 14 30 22 46 17S66 20 72 14"/><path d="M4 38C18 42 34 34 50 39S68 36 72 40"/>
        <path d="M4 58C22 54 32 62 48 57S66 60 72 56"/><path d="M4 72C18 76 34 68 50 73S68 70 72 74"/><path d="M4 88C20 84 34 92 50 87S66 90 72 86"/>
      </g>
      <rect x="4.5" y="4.5" width="67" height="90" rx="5" fill="none" stroke="#ffe1b4" stroke-opacity=".2"/>
      <g fill="#2a1a0c"><circle cx="9" cy="9" r="1.6"/><circle cx="67" cy="9" r="1.6"/><circle cx="9" cy="90" r="1.6"/><circle cx="67" cy="90" r="1.6"/></g>
      <g class="tw"><circle cx="38" cy="24" r="10" fill="#1b1511" stroke="#c8ad7a" stroke-width="1.6"/><circle cx="38" cy="24" r="4.5" fill="#3a2f26"/><circle cx="36.5" cy="22.5" r="1.4" fill="#fff" fill-opacity=".3"/></g>
      <circle cx="38" cy="65" r="25" fill="#1b1511" stroke="#3b2210" stroke-width="1.5"/>
      <g class="wf"><circle cx="38" cy="65" r="21" fill="url(#cone)" stroke="#c8ad7a" stroke-width="1.6"/><circle cx="38" cy="65" r="12" fill="none" stroke="#000" stroke-opacity=".35"/><circle cx="38" cy="65" r="6" fill="#5a4c40"/><circle cx="36" cy="63" r="1.8" fill="#fff" fill-opacity=".25"/></g>
    </svg>
  </div>

  <div class="info">
    <div id="title">-</div>
    <div id="sub"></div>
    <div class="meta">
      <div><span id="state">-</span><span id="track">- / -</span><span id="fmt">-</span></div>
      <div><span id="modeTxt">-</span><span id="dispTxt">-</span></div>
    </div>
  </div>
  <div id="err" role="alert"></div>

  <div class="ctrl">
    <button class="side" onclick="api('/api/prev')" aria-label="前の曲"><svg viewBox="0 0 24 24"><path d="M6 5h2v14H6zM20 5v14L9 12z"/></svg></button>
    <button id="play" onclick="api('/api/pause')" aria-label="再生/一時停止"><svg viewBox="0 0 24 24"><path id="icon" d="M8 5v14l11-7z"/></svg></button>
    <button class="side" onclick="api('/api/next')" aria-label="次の曲"><svg viewBox="0 0 24 24"><path d="M16 5h2v14h-2zM4 5v14l11-7z"/></svg></button>
    <div class="mset">
      <button class="mini" id="mode" onclick="api('/api/mode')" aria-label="再生モード"><svg id="modeIcon" viewBox="0 0 24 24"></svg></button>
      <button class="mini" id="disp" onclick="api('/api/display')" aria-label="ディスプレイモード"><svg id="dispIcon" viewBox="0 0 24 24"></svg></button>
    </div>
  </div>

  <div class="seek">
    <span id="pos">0:00</span>
    <input id="seek" type="range" min="0" max="0" value="0" disabled aria-label="再生位置">
    <span id="dur">-:--</span>
  </div>

  <div class="vol">
    <svg viewBox="0 0 24 24" aria-hidden="true"><path d="M3 9v6h4l5 5V4L7 9H3zm13.5 3a4.5 4.5 0 0 0-2.5-4v8a4.5 4.5 0 0 0 2.5-4z"/></svg>
    <input id="vol" type="range" min="0" max="100" aria-label="音量">
    <span id="volv">-</span>
  </div>

  <div id="btnote">Bluetooth 入力中です。曲の一覧は表示できません。</div>

  <section class="folders" aria-label="フォルダー">
    <div class="fhead">
      <button onclick="api('/api/prevfolder')">&#9664; 前フォルダー</button>
      <span id="fpos">フォルダー -</span>
      <button onclick="api('/api/nextfolder')">次フォルダー &#9654;</button>
    </div>
    <div class="fsel"><select id="fsel" aria-label="フォルダーを選ぶ"></select></div>
    <ul id="tlist" aria-label="曲名"></ul>
  </section>

  <button class="rescan"onclick="api('/api/rescan')">&#8635; プレイリストを再読み込み</button>

  <footer>
    <div>時刻<b id="time">-</b></div>
    <div>IPアドレス<b id="ip">-</b></div>
    <div>電波強度<b id="rssi">-</b></div>
    <div>稼働時間<b id="up">-</b></div>
    <div>空きヒープ<b id="heap">-</b></div>
    <div>バッテリ<span id="batv"></span><b id="bat">-</b></div>
  </footer>

  <details id="diag">
    <summary>診断</summary>
    <div class="dgrid cpu">
      <div>本体 CPU0<b id="dcpu0">-</b><div class="bar" aria-hidden="true"><i id="dbar0"></i></div></div>
      <div>本体 CPU1<b id="dcpu1">-</b><div class="bar" aria-hidden="true"><i id="dbar1"></i></div></div>
      <div>子機 CPU0<b id="dcpu2">-</b><div class="bar" aria-hidden="true"><i id="dbar2"></i></div></div>
      <div>子機 CPU1<b id="dcpu3">-</b><div class="bar" aria-hidden="true"><i id="dbar3"></i></div></div>
    </div>
    <div class="dgrid">
      <div>バッテリ<b id="dbat">-</b></div>
      <div>起動の理由<b id="dboot">-</b></div>
      <div>電波強度<b id="drssi">-</b></div>
      <div>平均ビットレート<b id="dkbps">-</b></div>
      <div>サンプリング<b id="drate">-</b></div>
      <div>FATFS<b id="dfat">-</b></div>
      <div>日付と時刻<b id="dtime">-</b></div>
      <div>内部RAMの空き<b id="dheap">-</b></div>
      <div>波形の計算<b id="dspec">-</b></div>
    </div>
  </details>
</main>
<script>
const $ = id => document.getElementById(id);
// ディスプレイモード（AMOLED画面の表示。ボタンを押すたびに切り替わる）。番号は DisplayMode と同じ（1〜4）
const DMODES = [null,
  {name: 'スペクトラム', icon: '<path d="M3 14h3v6H3zM8 8h3v12H8zM13 11h3v9h-3zM18 4h3v16h-3z"/>'},
  {name: 'VUメーター', icon: '<path d="M12 5C6.9 5 2.7 8.6 2 13.4h2.1C4.8 9.8 8 7.2 12 7.2s7.2 2.6 7.9 6.2H22C21.3 8.6 17.1 5 12 5z"/><path d="M11.2 16.2L16.4 8.6l1.3.9-5.2 7.6z"/><circle cx="12" cy="17.5" r="2.2"/>'},
  {name: '時刻', icon: '<path d="M12 2a10 10 0 1 0 .01 0zm0 18a8 8 0 1 1 0-16 8 8 0 0 1 0 16zm.5-13H11v6l5.2 3.2.8-1.3-4.5-2.7z"/>'},
  {name: 'スクリーンセーバー', icon: '<path d="M3 4h18a1 1 0 0 1 1 1v14a1 1 0 0 1-1 1H3a1 1 0 0 1-1-1V5a1 1 0 0 1 1-1zm1 2v12h16V6z"/><path d="M6 12h2v5H6zM9 9h2v8H9zM12 11h2v6h-2zM15 8h2v9h-2z"/>'}
];

// 再生モード（ボタンを押すたびに切り替わる）：名前とアイコン
const MODES = [
  {name: '通常', icon: '<path d="M4 11h12.17l-3.58-3.59L14 6l6 6-6 6-1.41-1.41L16.17 13H4z"/>'},
  {name: 'フォルダーリピート', icon: '<path d="M7 7h10v3l4-4-4-4v3H5v6h2V7zm10 10H7v-3l-4 4 4 4v-3h12v-6h-2v4z"/><path d="M9 9.5h2.3l.9 1H15v3.8H9z"/>'},
  {name: 'フォルダーランダム', icon: '<g transform="translate(-1 -1) scale(.86)"><path d="M10.59 9.17L5.41 4 4 5.41l5.17 5.17 1.42-1.41zM14.5 4l2.04 2.04L4 18.59 5.41 20 17.96 7.46 20 9.5V4h-5.5zm.33 9.41l-1.41 1.41 3.13 3.13L14.5 20H20v-5.5l-2.04 2.04-3.13-3.13z"/></g><path d="M13 16.2h3l1 1.1h4.6V22H13z"/>'},
  {name: '1曲リピート', icon: '<path d="M7 7h10v3l4-4-4-4v3H5v6h2V7zm10 10H7v-3l-4 4 4 4v-3h12v-6h-2v4zm-4-2V9h-1l-2 1v1h1.5v4H13z"/>'}
];
const STATES ={idle:'停止中', connecting:'接続中', buffering:'読み込み中', playing:'再生中', paused:'一時停止', error:'エラー'};
let dragging = false;

function setVolume(v) {
  $('vol').value = v;
  $('vol').style.setProperty('--p', v + '%');
  $('volv').textContent = v;
}
$('vol').addEventListener('pointerdown', () => dragging = true);
addEventListener('pointerup', () => dragging = false);
addEventListener('pointercancel', () => dragging = false);
$('vol').addEventListener('input', e => { setVolume(e.target.value); api('/api/volume?v=' + e.target.value); });

// 再生位置：ドラッグ中は状態の更新でつまみを動かさず、指を離したとき（change）に1回だけ移動する
let seekDrag = false, seekId = 0, seekDragId = null;
const clock = ms => { const s = Math.floor(ms / 1000); return Math.floor(s / 60) + ':' + String(s % 60).padStart(2, '0'); };
function fillSeek() {
  const e = $('seek');
  e.style.setProperty('--p', (+e.max ? e.value / e.max * 100 : 0) + '%');
}
function showPosition(p) {
  seekId = p.track_id;
  const e = $('seek');
  e.disabled = !p.seekable;
  $('dur').textContent = p.dur_ms ? clock(p.dur_ms) : '-:--';
  if (seekDrag && p.seekable && p.track_id === seekDragId) return;
  seekDrag = false;
  e.max = p.dur_ms;
  e.value = p.dur_ms ? p.pos_ms : 0;
  $('pos').textContent = clock(p.pos_ms);
  fillSeek();
}
$('seek').addEventListener('input', e => {
  if (!seekDrag) { seekDrag = true; seekDragId = seekId; }
  $('pos').textContent = clock(+e.target.value);
  fillSeek();
});
$('seek').addEventListener('change', e => {
  const id = seekDrag ? seekDragId : seekId;
  seekDrag = false;
  api('/api/seek?ms=' + e.target.value + '&t=' + id);
});
// 指を離しても値が変わらず change が来ない場合に備えて、ドラッグ中の扱いを解く
addEventListener('pointerup', () => setTimeout(() => seekDrag = false, 0));
addEventListener('pointercancel', () => seekDrag = false);

// パスやURLから曲名を取り出す
function trackName(url) {
  const decode = s => { try { return decodeURIComponent(s); } catch (e) { return s; } };
  const isUrl = /^https?:/i.test(url);
  const last = (isUrl ? url.split(/[?#]/)[0] : url).split('/').filter(x => x).pop() || '';
  return (isUrl ? decode(last) : last).replace(/\.(mp3|flac|aac|m4a)$/i, '');
}

function uptime(s) {
  const d = Math.floor(s / 86400), h = Math.floor(s % 86400 / 3600), m = Math.floor(s % 3600 / 60);
  return d ? d + '日 ' + h + '時間' : h ? h + '時間 ' + m + '分' : m + '分 ' + s % 60 + '秒';
}

function badge(kind, text) {
  $('badge').className = 'badge ' + kind;
  $('src').textContent = text;
}

function showError(text) {
  $('err').textContent = text;
  $('err').style.display = text ? 'block' : 'none';
}

// フォルダー一覧：list_ver が変わったときだけ取得し直す
let listVer = null, loadingVer = null, curFolder = -1, folderCount = 0;

// ドロップダウンのフォルダー名は、長いときに FOLDER_NAME_MAX 文字で省略して「...」を付ける
const FOLDER_NAME_MAX = 26;
const shorten = (s, n) => { const a = Array.from(s); return a.length > n ? a.slice(0, n).join('') + '...' : s; };

function folderLabel(name) {
  if (!/^https?:/i.test(name)) return name;
  const s = name.replace(/^https?:\/\//i, '');
  try { return decodeURIComponent(s); } catch (e) { return s; }
}

function markFolder(index) {
  curFolder = index;
  $('fpos').textContent = 'フォルダー ' + (index < 0 ? '-' : index + 1) + ' / ' + folderCount;
  // ドロップダウンは、値が違うときだけ更新する（開いている間に閉じてしまわないように）
  const sel = $('fsel');
  if (index >= 0 && sel.value != index) sel.value = index;
}
$('fsel').addEventListener('change', e => api('/api/folder?i=' + e.target.value));

async function loadFolders(ver) {
  if (loadingVer === ver) return;
  loadingVer = ver;
  try {
    const d = await (await fetch('/api/folders')).json();
    folderCount = d.folders.length;
    $('fsel').replaceChildren(...d.folders.map((f, i) => {
      const o = document.createElement('option');
      o.value = i;
      o.textContent = (i + 1) + '. ' + shorten(folderLabel(f.name), FOLDER_NAME_MAX) + '（' + f.tracks + '曲）';
      o.title = folderLabel(f.name);  // 省略していない名前（マウスを乗せると表示）
      return o;
    }));
    listVer = d.ver;
    const index = curFolder;
    curFolder = -1;
    markFolder(index);
  } catch (e) {
  } finally {
    loadingVer = null;
  }
}

const decode = s => { try { return decodeURIComponent(s); } catch (e) { return s; } };

// 曲名の一覧：いま再生中のフォルダーの曲を、4曲分の高さで表示する（スクロールで残りを見る）
let tracksKey = null, loadingTracks = null, trackStart = 0, curTrack = -1;

function markTrack(index) {
  const changed = index != curTrack;
  curTrack = index;
  const list = $('tlist');
  [...list.children].forEach((li, i) => li.firstChild.setAttribute('aria-current', trackStart + i == index));
  // 曲が変わったら、一覧の中だけをスクロールして、再生中の曲を見える位置にする
  const li = list.children[index - trackStart];
  if (changed && li) list.scrollTop = li.offsetTop - (list.clientHeight - li.offsetHeight) / 2;
}

async function loadTracks(folder, ver) {
  const key = ver + ':' + folder;
  if (loadingTracks === key) return;
  loadingTracks = key;
  try {
    const d = await (await fetch('/api/tracks?f=' + folder)).json();
    trackStart = d.start;
    $('tlist').replaceChildren(...d.tracks.map((t, i) => {
      const li = document.createElement('li'), b = document.createElement('button');
      const no = document.createElement('small'), name = document.createElement('span');
      no.textContent = i + 1;
      name.textContent = t.u ? decode(t.n) : t.n;
      b.append(no, name);
      b.onclick = () => api('/api/track?i=' + (d.start + i));
      li.append(b);
      return li;
    }));
    tracksKey = key;
    const index = curTrack;
    curTrack = -1;
    markTrack(index);
  } catch (e) {
  } finally {
    loadingTracks = null;
  }
}

const batteryColor = d => d.battery_pct <= d.battery_low ? 'var(--ng)' : d.battery_pct <= d.battery_warn ? '#fb923c' : '';

function showBattery(d) {
  if (!(d.battery_mv > 0)) { $('batv').textContent = ''; $('bat').textContent = '-'; return; }
  const n = d.battery_blocks;
  $('batv').textContent = ' (' + (d.battery_mv / 1000).toFixed(2) + 'V)';
  $('bat').textContent = d.battery_pct + '% ' + '□'.repeat(4 - n) + '■'.repeat(n);
  $('bat').style.color = batteryColor(d);
}

// フォルダー一覧と曲名の一覧を、状態に合わせる
function showLists(p) {
  // Bluetooth 入力中は一覧を隠しているので、曲名の一覧を捨てる（戻ったときに取得し直して、再生中の曲の位置を表示する）
  if (p.bt) { $('tlist').replaceChildren(); tracksKey = null; curTrack = -1; return; }
  if (p.list_ver !== listVer) { curFolder = p.folder; loadFolders(p.list_ver); }
  else markFolder(p.folder);
  const tkey = p.list_ver + ':' + p.folder;
  if (p.folder < 0) { $('tlist').replaceChildren(); tracksKey = null; }
  else if (tkey !== tracksKey) { curTrack = p.index - 1; loadTracks(p.folder, p.list_ver); }
  else markTrack(p.index - 1);
}

function show(d) {
  const p = d.player;
  // 一覧の位置を合わせる前に、表示/非表示を切り替える（隠れたままではスクロールできない）
  $('app').classList.toggle('bt', !!p.bt);
  showLists(p);
  const playing = p.state == 'playing';
  $('app').classList.toggle('playing', playing);
  $('icon').setAttribute('d', p.state == 'paused' || p.state == 'idle' ? 'M8 5v14l11-7z' : 'M7 5h4v14H7zM13 5h4v14h-4z');

  // Bluetooth 入力中の曲名とアーティスト名は、スマートフォンから届いた文字列なので、textContent で表示する
  const name = p.bt ? p.bt_title || 'Bluetooth 入力' : p.url ? trackName(p.url) : '曲がありません';
  $('title').textContent = name;
  $('sub').textContent = p.bt ? (p.bt_title && p.bt_artist) || '' : p.url ? '' : 'nas.txt か playlist.txt を設定してください';
  document.title = p.url || p.bt ? name + ' - Music Player' : 'Music Player T-Display S3 AMOLED (NAS)';

  $('state').textContent = STATES[p.state] || p.state;
  $('track').textContent = p.index + ' / ' + p.count;
  const mode = MODES[p.mode] || MODES[0];
  $('modeIcon').innerHTML = mode.icon;
  $('mode').title = '再生モード：' + mode.name + '（押すと切り替え）';
  $('modeTxt').textContent = mode.name;
  const dm = DMODES[d.display_mode] || DMODES[1];
  $('dispIcon').innerHTML = dm.icon;
  $('disp').title = 'ディスプレイモード：' + dm.name + '（押すとAMOLED画面を切り替え）';
  $('dispTxt').textContent = '画面：' + dm.name;
  $('fmt').textContent = p.rate ?p.rate / 1000 + ' kHz ' + (p.channels == 1 ? 'MONO' : 'STEREO') : '-';

  const nasName = p.type == 'dlna' ? 'DLNA' : 'NAS';
  if (p.bt) badge('ok', 'Bluetooth');
  else if (p.nas == 'ok') badge('ok', nasName);
  else if (p.nas == 'error') badge('ng', nasName + '再試行 ' + p.nas_failures + '回');
  else if (p.nas == 'fallback') badge('warn', 'playlist.txt（代替）');
  else badge('ok', 'playlist.txt');
  showError(p.error);

  showPosition(p);
  if (!dragging) setVolume(p.volume);
  $('time').textContent = d.time ? d.time.slice(11) : '未同期';
  $('ip').textContent = d.ip;
  $('rssi').textContent = d.rssi + ' dBm';
  $('up').textContent = uptime(d.uptime_s);
  $('heap').textContent = Math.round(d.free_heap / 1024) + ' KB';
  showBattery(d);
}

async function api(path) {
  try {
    show(await (await fetch(path, {headers: {'X-Player': '1'}, signal: AbortSignal.timeout ? AbortSignal.timeout(5000) : undefined})).json());
  } catch (e) {
    badge('ng', '未接続');
    $('app').classList.remove('playing');
    showError('プレーヤーに接続できません。電源とWiFiを確認してください。');
  }
}

// 前の応答を待ってから次を要求する（要求が溜まらないようにする）
async function poll() {
  await api('/api/status');
  setTimeout(poll, 1000);
}
poll();

// 診断：開いている間だけ、前の応答を待ってから2秒ごとに取得する。d が null（取得に失敗）なら全部「-」にする
function showDiag(d) {
  const mb = kb => (Math.floor(kb * 10 / 1024) / 10).toFixed(1);
  const cpu = d ? [...d.cpu, ...(d.bt_cpu || [-1, -1])] : [];  // 本体の CPU0、CPU1、子機の CPU0、CPU1（子機の不明は -1）
  const v = !d ? {} : {
    dcpu0: cpu[0] + '%',
    dcpu1: cpu[1] + '%',
    dcpu2: cpu[2] >= 0 && cpu[2] + '%',
    dcpu3: cpu[3] >= 0 && cpu[3] + '%',
    dbat: d.battery_mv > 0 && (d.battery_mv / 1000).toFixed(2) + 'V ' + d.battery_pct + '%',
    dboot: d.boot,
    drssi: d.rssi + ' dBm',
    dkbps: d.kbps && d.kbps + ' kbps',
    drate: d.rate && d.rate / 1000 + ' kHz',
    dfat: mb(d.fatfs_used_kb) + ' / ' + mb(d.fatfs_total_kb) + ' MB',
    dtime: d.datetime,
    dheap: Math.round(d.free_heap / 1024) + ' KB',
    dspec: d.spectrum_us + ' µs (' + d.spectrum_load.toFixed(1) + '%)'
  };
  for (const b of $('diag').querySelectorAll('b')) b.textContent = v[b.id] || '-';
  $('dbat').style.color = v.dbat ? batteryColor(d) : '';
  for (const core of [0, 1, 2, 3]) {
    const load = cpu[core] > 0 ? cpu[core] : 0;
    $('dbar' + core).style.width = load + '%';
    $('dbar' + core).className = load >= 80 ? 'high' : '';
  }
}

let diagTimer, diagBusy = false;
async function pollDiag() {
  clearTimeout(diagTimer);
  if (diagBusy || !$('diag').open) return;
  diagBusy = true;
  let d = null;
  try {
    d = await (await fetch('/api/diag', {signal: AbortSignal.timeout ? AbortSignal.timeout(5000) : undefined})).json();
  } catch (e) {}
  diagBusy = false;
  showDiag(d);
  diagTimer = setTimeout(pollDiag, 2000);
}
$('diag').addEventListener('toggle', pollDiag);
</script>
</body>
</html>
)HTML";

#endif  // INDEX_HTML_H
