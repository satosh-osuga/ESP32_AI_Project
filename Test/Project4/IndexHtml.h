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
<meta name="theme-color" content="#0F0F23">
<title>Music Player ESP32-S3 (NAS)</title>
<style>
:root{--bg:#0F0F23;--card:#1B1B30;--line:#312E81;--text:#E8E8FF;--dim:#A5A8D6;--a:#4338CA;--b:#6366F1;--ok:#22C55E;--warn:#FBBF24;--ng:#FB7185}
*{box-sizing:border-box;margin:0;padding:0}
body{font-family:system-ui,'Hiragino Sans','Yu Gothic UI',Meiryo,sans-serif;color:var(--text);min-height:100vh;display:flex;align-items:center;justify-content:center;padding:16px;
  background:radial-gradient(900px 600px at 10% 0%,rgba(124,92,255,.28),transparent 60%),radial-gradient(800px 600px at 100% 100%,rgba(34,211,238,.18),transparent 60%),var(--bg)}
main{width:100%;max-width:420px;background:var(--card);border:1px solid var(--line);border-radius:28px;padding:22px 24px;box-shadow:0 30px 80px rgba(0,0,0,.5);backdrop-filter:blur(18px)}
header{display:flex;justify-content:space-between;align-items:center;gap:10px;font-size:11px;letter-spacing:.03em;color:var(--dim)}
header>span:first-child{min-width:0;overflow-wrap:anywhere}
.badge{flex:none;display:flex;align-items:center;gap:6px;letter-spacing:.04em;border:1px solid var(--line);border-radius:99px;padding:4px 10px;color:var(--text)}
.badge i{width:8px;height:8px;border-radius:50%;background:var(--dim);box-shadow:0 0 8px currentColor}
.badge.ok i{background:var(--ok);color:var(--ok)}
.badge.warn i{background:var(--warn);color:var(--warn)}
.badge.ng i{background:var(--ng);color:var(--ng)}
.info{text-align:center;margin-top:18px}
#title{font-size:20px;font-weight:700;line-height:1.35;min-height:27px;overflow:hidden;white-space:nowrap;text-overflow:ellipsis}
/* 枠より長い曲名は、同じ文字を2つ並べて1つ分だけ左へ流す（動きを減らす設定では、流さずに … で切る） */
@media (prefers-reduced-motion:reduce){#title [aria-hidden]{display:none}}
@media (prefers-reduced-motion:no-preference){
  #title div{display:flex;width:max-content;animation:flow 1s linear 2s infinite}
  #title div span{display:block;flex:none;padding-right:40px}
}
@keyframes flow{to{transform:translateX(-50%)}}
#sub{margin-top:6px;font-size:13px;color:var(--dim);overflow-wrap:anywhere}
#sub:empty{display:none}
.meta{display:flex;justify-content:center;gap:8px;margin-top:12px;font-size:11px;color:var(--dim)}
.meta span{flex:none;white-space:nowrap;border:1px solid var(--line);border-radius:99px;padding:3px 10px}
/* 入らない幅では、再生モードだけを縮める */
.meta #modeTxt{flex:0 1 auto;min-width:0;overflow:hidden;text-overflow:ellipsis}
@media (max-width:379px){.meta{gap:4px}.meta span{padding:3px 6px}}
#spec{display:block;width:100%;height:78px;margin-top:14px}
#err{display:none;margin-top:14px;padding:10px 12px;border-radius:12px;font-size:12px;line-height:1.5;overflow-wrap:anywhere;background:rgba(251,113,133,.12);border:1px solid rgba(251,113,133,.35);color:#fecdd3}
.ctrl{display:flex;justify-content:center;align-items:center;gap:14px;margin:22px 0 18px}
.ctrl button{flex:none;width:56px;height:56px}
@media (max-width:420px){.ctrl{gap:8px}.ctrl button{width:50px;height:50px}}
@media (max-width:363px){.ctrl{gap:4px}.ctrl button{width:44px;height:44px}}
button{border:0;cursor:pointer;color:var(--text);background:var(--card);border-radius:50%;display:grid;place-items:center;transition:transform .12s,filter .12s}
button:hover{filter:brightness(1.35)}
button:active{transform:scale(.92)}
button:focus-visible,input:focus-visible{outline:2px solid var(--b);outline-offset:3px}
button svg{width:24px;height:24px;fill:currentColor}
.side{border:1px solid var(--line)}
.mini{border:1px solid var(--line);border-radius:10px}
.mini svg{width:20px;height:20px}
#play{background:linear-gradient(135deg,var(--a),var(--b));box-shadow:0 10px 30px rgba(124,92,255,.5)}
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
/* フォルダー一覧：シークバーから下の場所（.stack）に重ねて表示 */
.stack{position:relative}
.dopen .stack{min-height:360px}
#dbk{position:fixed;inset:0;background:rgba(0,0,0,.55);opacity:0;pointer-events:none;transition:opacity .22s;z-index:10}
#drw{position:absolute;inset:0;background:#1B1B30;border:1px solid var(--line);border-radius:16px;overflow-y:auto;z-index:11;opacity:0;visibility:hidden;transition:opacity .22s,visibility .22s;padding:8px 0}
.dopen #dbk{opacity:1;pointer-events:auto}
.dopen #drw{opacity:1;visibility:visible}
#drw button{display:block;width:100%;height:auto;border-radius:0;background:none;padding:12px 16px;font:inherit;font-size:13px;text-align:left;overflow:hidden;white-space:nowrap;text-overflow:ellipsis}
#drw button:hover{background:var(--card)}
#drw [aria-current=true]{background:linear-gradient(90deg,rgba(124,92,255,.35),rgba(34,211,238,.12));box-shadow:inset 3px 0 var(--b);font-weight:700}
#tlist{list-style:none;margin-top:10px;height:190px;overflow-y:auto;position:relative}
#tlist button{display:flex;align-items:center;gap:10px;width:100%;height:38px;padding:0 14px;border-radius:0;background:none;font:inherit;font-size:13px;text-align:left}
#tlist button:hover{background:var(--card)}
#tlist button span{flex:1;min-width:0;overflow:hidden;white-space:nowrap;text-overflow:ellipsis}
#tlist small{color:var(--dim);flex:none;min-width:2ch;font-variant-numeric:tabular-nums}
#tlist [aria-current=true]{background:linear-gradient(90deg,rgba(124,92,255,.35),rgba(34,211,238,.12));box-shadow:inset 3px 0 var(--b);font-weight:700}
.wide{display:block;width:100%;margin-top:18px;padding:11px;border-radius:12px;border:1px solid var(--line);font:inherit;font-size:13px}
footer{display:grid;grid-template-columns:repeat(3,1fr);gap:10px;margin-top:18px;padding-top:16px;border-top:1px solid var(--line);font-size:10px;color:var(--dim);text-align:center}
footer b{display:block;margin-top:2px;font-size:12px;font-weight:600;color:var(--text);font-variant-numeric:tabular-nums}
body{font-family:system-ui,'Hiragino Sans','Yu Gothic UI',Meiryo,sans-serif}
.fhead button{min-height:44px;padding:7px 10px}
#tlist{height:220px}
#tlist button{height:44px}
#drw button{min-height:44px}
.wide{min-height:44px}
input[type=range]{height:44px;padding:19px 0;background-clip:content-box;background-origin:content-box;background-image:linear-gradient(90deg,#7DD3FC,#38BDF8),linear-gradient(#2a2a4a,#2a2a4a);background-size:var(--p,60%) 100%,100% 100%;background-repeat:no-repeat;background-color:transparent;position:relative}
input[type=range]::-webkit-slider-runnable-track{height:6px;border-radius:99px;background:transparent}
input[type=range]::-moz-range-track{height:6px;border-radius:99px;background:transparent}
input[type=range]::-webkit-slider-thumb{margin-top:-6px;width:18px;height:18px}

body{background:radial-gradient(800px 500px at 10% 0%,rgba(67,56,202,.25),transparent 60%),radial-gradient(700px 500px at 100% 100%,rgba(99,102,241,.12),transparent 60%),#0F0F23}
main{background:#1B1B30;border-color:#312E81;box-shadow:0 20px 60px rgba(0,0,0,.45);backdrop-filter:none}
button{background:#25254a}
#play{background:#22C55E;color:#052e16;box-shadow:0 8px 24px rgba(34,197,94,.3)}
#drw button:hover,#tlist button:hover{background:#25254a}
#drw [aria-current=true],#tlist [aria-current=true]{background:linear-gradient(90deg,rgba(99,102,241,.4),rgba(99,102,241,.08));box-shadow:inset 3px 0 #818CF8}
#err{background:rgba(251,113,133,.12)}
</style>
</head>
<body>
<main id="app">
  <header>
    <span>Music Player ESP32-S3&nbsp; (NAS)</span>
    <span id="badge" class="badge"><i></i><span id="src">接続中</span></span>
  </header>

  <div class="info">
    <div id="title">-</div>
    <div id="sub"></div>
    <div class="meta">
      <span id="state">-</span><span id="track">- / -</span><span id="fmt">-</span><span id="modeTxt">-</span>
    </div>
  </div>
  <canvas id="spec" aria-hidden="true"></canvas>
  <div id="err" role="alert"></div>

  <div class="ctrl">
    <button class="mini" id="fopen" aria-label="フォルダー一覧" aria-expanded="false" title="フォルダー一覧"><svg viewBox="0 0 24 24"><path d="M3 6h18v2H3zM3 11h18v2H3zM3 16h18v2H3z"/></svg></button>
    <button class="side" onclick="api('/api/prev')" aria-label="前の曲"><svg viewBox="0 0 24 24"><path d="M6 5h2v14H6zM20 5v14L9 12z"/></svg></button>
    <button id="play" onclick="api('/api/pause')" aria-label="再生/一時停止"><svg viewBox="0 0 24 24"><path id="icon" d="M8 5v14l11-7z"/></svg></button>
    <button class="side" onclick="api('/api/next')" aria-label="次の曲"><svg viewBox="0 0 24 24"><path d="M16 5h2v14h-2zM4 5v14l11-7z"/></svg></button>
    <button class="mini" id="mode" onclick="api('/api/mode')" aria-label="再生モード"><svg id="modeIcon" viewBox="0 0 24 24"></svg></button>
  </div>

  <div class="stack">
  <nav id="drw" aria-label="フォルダー一覧"></nav>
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

  <button class="wide" id="ltoggle" aria-expanded="true" aria-controls="lists">フォルダー・曲一覧 <span id="larrow" aria-hidden="true">&#9650;</span></button>
  <div id="lists">
  <section class="folders" aria-label="フォルダー">
    <div class="fhead">
      <button onclick="api('/api/prevfolder')">&#9664; 前フォルダー</button>
      <span id="fpos">フォルダー -</span>
      <button onclick="api('/api/nextfolder')">次フォルダー &#9654;</button>
    </div>
    <ul id="tlist" aria-label="曲名"></ul>
  </section>

  <button class="wide" onclick="api('/api/rescan')">&#8635; プレイリストを再読み込み</button>
  </div>
  </div>

  <footer>
    <div>時刻<b id="time">-</b></div>
    <div>IPアドレス<b id="ip">-</b></div>
    <div>電波強度<b id="rssi">-</b></div>
    <div>稼働時間<b id="up">-</b></div>
    <div>空きヒープ<b id="heap">-</b></div>
    <div>診断<b><a href="/diag.html" style="color:inherit;display:inline-block;min-width:44px;min-height:24px">開く</a></b></div>
  </footer>
</main>
<div id="dbk"></div>
<script>
const $ = id => document.getElementById(id);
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

function folderLabel(name) {
  if (!/^https?:/i.test(name)) return name;
  const s = name.replace(/^https?:\/\//i, '');
  try { return decodeURIComponent(s); } catch (e) { return s; }
}

function markFolder(index) {
  curFolder = index;
  $('fpos').textContent = 'フォルダー ' + (index < 0 ? '-' : index + 1) + ' / ' + folderCount;
  [...$('drw').querySelectorAll('button')].forEach((b, i) => b.setAttribute('aria-current', i == index));
}

// フォルダー一覧：ボタンで開く。背景のタップ、フォルダーの選択、Esc キーで閉じる
function drawer(open) {
  const d = $('drw');
  if (!open && d.contains(document.activeElement)) $('fopen').focus();
  document.body.classList.toggle('dopen', open);
  $('fopen').setAttribute('aria-expanded', open);
  const b = d.querySelector('[aria-current=true]');
  if (open && b) d.scrollTop = b.offsetTop - (d.clientHeight - b.offsetHeight) / 2;
}
$('fopen').onclick = () => drawer(!document.body.classList.contains('dopen'));
$('dbk').onclick = () => drawer(false);
addEventListener('keydown', e => { if (e.key == 'Escape') drawer(false); });

async function loadFolders(ver) {
  if (loadingVer === ver) return;
  loadingVer = ver;
  try {
    const d = await (await fetch('/api/folders')).json();
    folderCount = d.folders.length;
    $('drw').replaceChildren(...d.folders.map((f, i) => {
      const o = document.createElement('button');
      o.textContent = (i + 1) + '. ' + folderLabel(f.name) + '（' + f.tracks + '曲）';
      o.title = folderLabel(f.name);
      o.onclick = () => { drawer(false); api('/api/folder?i=' + i); };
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

// 曲名の一覧：いま再生中のフォルダーの曲を、5曲分の高さで表示する（スクロールで残りを見る）
let tracksKey = null, loadingTracks = null, trackStart = 0, curTrack = -1;

// 一覧の中だけをスクロールして、再生中の曲を中央にする
function centerTrack() {
  const list = $('tlist'), li = list.children[curTrack - trackStart];
  if (li) list.scrollTop = li.offsetTop - (list.clientHeight - li.offsetHeight) / 2;
}

function markTrack(index) {
  const changed = index != curTrack;
  curTrack = index;
  [...$('tlist').children].forEach((li, i) => li.firstChild.setAttribute('aria-current', trackStart + i == index));
  if (changed) centerTrack();
}

// フォルダー・曲一覧の表示／非表示（状態はブラウザに覚える）。非表示中は高さが0なので、表示したときに中央へ合わせ直す
function showListArea(open) {
  $('lists').hidden = !open;
  $('ltoggle').setAttribute('aria-expanded', open);
  $('larrow').textContent = open ? '▲' : '▼';
  if (open) centerTrack();
}
$('ltoggle').onclick = () => {
  const open = $('lists').hidden;
  showListArea(open);
  try { localStorage.setItem('lists', open ? '1' : '0'); } catch (e) {}
};
try { showListArea(localStorage.getItem('lists') !== '0'); } catch (e) {}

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

// フォルダー一覧と曲名の一覧を、状態に合わせる
function showLists(p) {
  if (p.list_ver !== listVer) { curFolder = p.folder; loadFolders(p.list_ver); }
  else markFolder(p.folder);
  const tkey = p.list_ver + ':' + p.folder;
  if (p.folder < 0) { $('tlist').replaceChildren(); tracksKey = null; }
  else if (tkey !== tracksKey) { curTrack = p.index - 1; loadTracks(p.folder, p.list_ver); }
  else markTrack(p.index - 1);
}

// 曲名：枠より長いときだけ流す。曲名か枠の幅が変わったときだけ作り直す（毎秒の更新で頭に戻さない）
let titleText = '-', titleWidth = 0;
function showTitle(name) {
  const box = $('title'), width = box.getBoundingClientRect().width;
  if (name === titleText && width === titleWidth) return;
  titleText = name;
  titleWidth = width;
  const text = document.createElement('span');
  text.textContent = box.title = name;
  box.replaceChildren(text);
  const len = text.getBoundingClientRect().width;
  if (len <= width) return;
  const run = document.createElement('div'), copy = text.cloneNode(true);
  copy.setAttribute('aria-hidden', 'true');
  run.append(text, copy);
  run.style.animationDuration = (len + 40) / 40 + 's';  // 文字の間隔 40px、速さ 40px/秒
  box.replaceChildren(run);
}
new ResizeObserver(() => showTitle(titleText)).observe($('title'));

function show(d) {
  const p = d.player;
  showLists(p);
  const playing = p.state == 'playing';
  specPlaying = playing;
  $('app').classList.toggle('playing', playing);
  $('icon').setAttribute('d', p.state == 'paused' || p.state == 'idle' ? 'M8 5v14l11-7z' : 'M7 5h4v14H7zM13 5h4v14h-4z');

  const name = p.url ? trackName(p.url) : '曲がありません';
  showTitle(name);
  $('sub').textContent = p.url ? '' : 'nas.txt か playlist.txt を設定してください';
  document.title = p.url ? name + ' - Music Player' : 'Music Player ESP32-S3 (NAS)';

  $('state').textContent = STATES[p.state] || p.state;
  $('track').textContent = p.index + ' / ' + p.count;
  const mode = MODES[p.mode] || MODES[0];
  $('modeIcon').innerHTML = mode.icon;
  $('mode').title = '再生モード：' + mode.name + '（押すと切り替え）';
  $('modeTxt').textContent = mode.name;
  $('fmt').textContent = p.rate ?p.rate / 1000 + ' kHz' + (p.channels == 1 ? ' MONO' : '') : '-';

  const nasName = p.type == 'dlna' ? 'DLNA' : 'NAS';
  if (p.nas == 'ok') badge('ok', nasName);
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
}

async function api(path) {
  try {
    show(await (await fetch(path, {headers: {'X-Player': '1'}, signal: AbortSignal.timeout ? AbortSignal.timeout(5000) : undefined})).json());
  } catch (e) {
    badge('ng', '未接続');
    specPlaying = false;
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

// スペクトラム：再生中だけ 100ms ごとに /api/spectrum を取得する（直列。非表示のタブでは止める）。
// 上昇は即時、下降は描画側で少しずつ。ピークは少し保持してから落とす
const BARS = 20, ROWS = 20;
let specPlaying = false, specBusy = false, specFail = false;
const specTarget = new Array(BARS).fill(0), specShown = new Array(BARS).fill(0);
const specPeak = new Array(BARS).fill(0), specHold = new Array(BARS).fill(0);

async function specFetch() {
  if (specBusy || document.hidden) return;
  if (!specPlaying) { specTarget.fill(0); return; }
  specBusy = true;
  try {
    const d = await (await fetch('/api/spectrum', {signal: AbortSignal.timeout ? AbortSignal.timeout(2000) : undefined})).json();
    d.bars.forEach((v, i) => { if (i < BARS) specTarget[i] = v / 255; });
    if (!d.playing) specTarget.fill(0);
    specFail = false;
  } catch (e) {
    specTarget.fill(0);
    specFail = true;
  } finally {
    specBusy = false;
  }
}
// 取得に失敗している間は、1秒おきに再試行する
(function specLoop() { specFetch(); setTimeout(specLoop, specFail ? 1000 : 100); })();

// 段ごとの色：0=濃い青、.4=スカイブルー、.7=黄、1=赤
const SPEC_COL = Array.from({length: ROWS}, (_, j) => {
  const t = j / (ROWS - 1), S = [[0, [20, 50, 160]], [.4, [136, 208, 232]], [.7, [255, 225, 77]], [1, [255, 59, 48]]];
  let k = 1; while (t > S[k][0]) k++;
  const [t0, a] = S[k - 1], [t1, b] = S[k], f = (t - t0) / (t1 - t0);
  return 'rgb(' + a.map((v, n) => Math.round(v + (b[n] - v) * f)).join() + ')';
});
const specCv = $('spec'), specCtx = specCv.getContext('2d');
let specLast = 0;
function specDraw(now) {
  requestAnimationFrame(specDraw);
  const dt = Math.min(now - specLast, 100);
  specLast = now;
  const w = specCv.clientWidth, h = specCv.clientHeight, r = devicePixelRatio || 1;
  if (specCv.width != Math.round(w * r) || specCv.height != Math.round(h * r)) { specCv.width = Math.round(w * r); specCv.height = Math.round(h * r); }
  let active = false;
  for (let i = 0; i < BARS; i++) {
    specShown[i] = Math.max(specTarget[i], specShown[i] - dt * 0.002);
    if (specShown[i] >= specPeak[i]) { specPeak[i] = specShown[i]; specHold[i] = 600; }
    else if (specHold[i] > 0) specHold[i] -= dt;
    else specPeak[i] = Math.max(specShown[i], specPeak[i] - dt * 0.0008);
    if (specPeak[i] > 0.001) active = true;
  }
  if (!active && !specDraw.dirty) return;  // 全部 0 になったら、描き直さない
  specDraw.dirty = active;
  specCtx.setTransform(1, 0, 0, 1, 0, 0);
  specCtx.clearRect(0, 0, specCv.width, specCv.height);
  // ブロック描画：20段。座標は実ピクセル（整数）で計算してにじみを防ぐ
  specCtx.setTransform(1, 0, 0, 1, 0, 0);
  const W = specCv.width, H = specCv.height;
  const gap = Math.max(1, Math.round(r * 2)), gx = Math.max(2, Math.round(r * 3));  // 段の隙間は2CSS px
  const slot = W / BARS, bh = Math.round(r * 2);  // ブロック高さは2CSS px（20*2+19*2=78px）
  for (let i = 0; i < BARS; i++) {
    const x0 = Math.round(i * slot + gx / 2), bw = Math.round((i + 1) * slot - gx / 2) - x0;
    const lit = Math.ceil(specShown[i] * ROWS - 0.001), pk = Math.ceil(specPeak[i] * ROWS - 0.001);
    for (let j = 0; j < ROWS; j++) {
      const y = H - (j + 1) * bh - j * gap, hh = bh;
      const col = SPEC_COL[j];  // 下から 濃い青 → スカイブルー → 黄 → 赤。最上段とピークは白
      if (j < lit) { specCtx.fillStyle = j === ROWS - 1 ? '#FFFFFF' : col; specCtx.globalAlpha = .85; }
      else if (j === pk - 1) { specCtx.fillStyle = '#FFFFFF'; specCtx.globalAlpha = .9; }
      else { specCtx.fillStyle = col; specCtx.globalAlpha = .08; }
      specCtx.fillRect(x0, y, bw, hh);
    }
  }
  specCtx.globalAlpha = 1;
}
requestAnimationFrame(specDraw);
</script>
</body>
</html>
)HTML";

#endif  // INDEX_HTML_H
