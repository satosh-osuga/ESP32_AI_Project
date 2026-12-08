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
.eq{display:flex;justify-content:center;align-items:flex-end;gap:4px;height:56px}
.eq b{width:5px;height:5px;border-radius:2px;background:linear-gradient(var(--b),var(--a))}
.playing .eq b{animation:eq .9s ease-in-out infinite alternate}
.eq b:nth-child(2n){animation-duration:.6s}.eq b:nth-child(3n){animation-duration:1.1s}
.eq b:nth-child(2){animation-delay:-.3s}.eq b:nth-child(5){animation-delay:-.7s}.eq b:nth-child(7){animation-delay:-.5s}
@keyframes eq{to{height:56px}}
.info{text-align:center}
#title{font-size:20px;font-weight:700;line-height:1.35;overflow-wrap:anywhere;min-height:27px}
#sub{margin-top:6px;font-size:13px;color:var(--dim);overflow-wrap:anywhere}
.meta{display:flex;justify-content:center;flex-wrap:wrap;gap:8px;margin-top:12px;font-size:11px;color:var(--dim)}
.meta span{border:1px solid var(--line);border-radius:99px;padding:3px 10px}
#err{display:none;margin-top:14px;padding:10px 12px;border-radius:12px;font-size:12px;line-height:1.5;overflow-wrap:anywhere;background:rgba(251,113,133,.12);border:1px solid rgba(251,113,133,.35);color:#fecdd3}
.ctrl{display:flex;justify-content:center;align-items:center;gap:22px;margin:22px 0}
button{border:0;cursor:pointer;color:var(--text);background:var(--card);border-radius:50%;display:grid;place-items:center;transition:transform .12s,filter .12s}
button:hover{filter:brightness(1.35)}
button:active{transform:scale(.92)}
button:focus-visible,input:focus-visible{outline:2px solid var(--b);outline-offset:3px}
button svg{width:24px;height:24px;fill:currentColor}
.side{width:54px;height:54px;border:1px solid var(--line)}
.mset{display:flex;flex-direction:column;gap:8px}
.mini{width:40px;height:40px;border:1px solid var(--line);border-radius:10px}
.mini svg{width:20px;height:20px}
#play{width:74px;height:74px;background:linear-gradient(135deg,var(--a),var(--b));box-shadow:0 10px 30px rgba(124,92,255,.5)}
#play svg{width:32px;height:32px}
.vol{display:flex;align-items:center;gap:12px;font-size:12px;color:var(--dim)}
.vol svg{width:20px;height:20px;fill:currentColor;flex:none}
#volv{width:28px;text-align:right;font-variant-numeric:tabular-nums}
input[type=range]{flex:1;-webkit-appearance:none;appearance:none;height:6px;border-radius:99px;background:linear-gradient(90deg,var(--a),var(--b)) 0/var(--p,60%) 100% no-repeat,rgba(255,255,255,.12)}
input[type=range]::-webkit-slider-thumb{-webkit-appearance:none;width:18px;height:18px;border-radius:50%;background:#fff;cursor:pointer}
input[type=range]::-moz-range-thumb{width:18px;height:18px;border:0;border-radius:50%;background:#fff;cursor:pointer}
.folders{margin-top:20px;border:1px solid var(--line);border-radius:16px;overflow:hidden}
.fhead{display:flex;align-items:center;justify-content:space-between;gap:8px;padding:8px;border-bottom:1px solid var(--line)}
.fhead span{font-size:12px;color:var(--dim);text-align:center}
.fhead button{border-radius:99px;border:1px solid var(--line);padding:7px 12px;font:inherit;font-size:12px}
.fsel{padding:8px;border-bottom:1px solid var(--line)}
#fsel{width:100%;padding:10px 12px;border-radius:12px;border:1px solid var(--line);background:#171a2b;color:var(--text);font:inherit;font-size:13px;cursor:pointer}
#fsel option{background:#171a2b;color:var(--text)}
#tlist{list-style:none;max-height:152px;overflow-y:auto;position:relative}
#tlist button{display:flex;align-items:center;gap:10px;width:100%;height:38px;padding:0 14px;border-radius:0;background:none;font:inherit;font-size:13px;text-align:left}
#tlist button:hover{background:var(--card)}
#tlist button span{flex:1;min-width:0;overflow:hidden;white-space:nowrap;text-overflow:ellipsis}
#tlist small{color:var(--dim);flex:none;min-width:2ch;font-variant-numeric:tabular-nums}
#tlist [aria-current=true]{background:linear-gradient(90deg,rgba(124,92,255,.35),rgba(34,211,238,.12));box-shadow:inset 3px 0 var(--b);font-weight:700}
.rescan{display:block;width:100%;margin-top:18px;padding:11px;border-radius:12px;border:1px solid var(--line);font:inherit;font-size:13px}
footer{display:grid;grid-template-columns:repeat(3,1fr);gap:10px;margin-top:18px;padding-top:16px;border-top:1px solid var(--line);font-size:10px;color:var(--dim);text-align:center}
footer b{display:block;margin-top:2px;font-size:12px;font-weight:600;color:var(--text);font-variant-numeric:tabular-nums}
@media (prefers-reduced-motion:reduce){.spk .wf,.spk .tw,.eq b{animation:none!important}}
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
    <div class="eq"><b></b><b></b><b></b><b></b><b></b><b></b><b></b><b></b><b></b><b></b><b></b></div>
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
    <div class="meta"><span id="state">-</span><span id="track">- / -</span><span id="fmt">-</span><span id="modeTxt">-</span><span id="dispTxt">-</span></div>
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

  <div class="vol">
    <svg viewBox="0 0 24 24" aria-hidden="true"><path d="M3 9v6h4l5 5V4L7 9H3zm13.5 3a4.5 4.5 0 0 0-2.5-4v8a4.5 4.5 0 0 0 2.5-4z"/></svg>
    <input id="vol" type="range" min="0" max="100" aria-label="音量">
    <span id="volv">-</span>
  </div>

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

// パスやURLから曲名とフォルダ名を取り出す
function splitTrack(url) {
  const decode = s => { try { return decodeURIComponent(s); } catch (e) { return s; } };
  const isUrl = /^https?:/i.test(url);
  const parts = (isUrl ? url.split(/[?#]/)[0] : url).split('/').filter(x => x);
  const part = s => isUrl ? decode(s) : s;
  const name = part(parts.pop() || '').replace(/\.(mp3|flac|aac|m4a)$/i, '');
  if (isUrl) return [name, parts[1] || ''];
  return [name, parts.map(part).join(' / ')];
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

function showBattery(d) {
  if (!(d.battery_mv > 0)) { $('batv').textContent = ''; $('bat').textContent = '-'; return; }
  const n = d.battery_blocks;
  $('batv').textContent = ' (' + (d.battery_mv / 1000).toFixed(2) + 'V)';
  $('bat').textContent = d.battery_pct + '% ' + '□'.repeat(4 - n) + '■'.repeat(n);
  $('bat').style.color = d.battery_pct <= d.battery_low ? 'var(--ng)' : d.battery_pct <= d.battery_warn ? '#fb923c' : '';
}

function show(d) {
  const p = d.player;
  if (p.list_ver !== listVer) { curFolder = p.folder; loadFolders(p.list_ver); }
  else markFolder(p.folder);
  const tkey = p.list_ver + ':' + p.folder;
  if (p.folder < 0) { $('tlist').replaceChildren(); tracksKey = null; }
  else if (tkey !== tracksKey) { curTrack = p.index - 1; loadTracks(p.folder, p.list_ver); }
  else markTrack(p.index - 1);
  const playing = p.state == 'playing';
  $('app').classList.toggle('playing', playing);
  $('icon').setAttribute('d', p.state == 'paused' || p.state == 'idle' ? 'M8 5v14l11-7z' : 'M7 5h4v14H7zM13 5h4v14h-4z');

  const [name, folder] = p.url ? splitTrack(p.url) : ['曲がありません', 'nas.txt か playlist.txt を設定してください'];
  $('title').textContent = name;
  $('sub').textContent = folder;
  document.title = p.url ? name + ' - Music Player' : 'Music Player T-Display S3 AMOLED (NAS)';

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
  if (p.nas == 'ok') badge('ok', nasName);
  else if (p.nas == 'error') badge('ng', nasName + '再試行 ' + p.nas_failures + '回');
  else if (p.nas == 'fallback') badge('warn', 'playlist.txt（代替）');
  else badge('ok', 'playlist.txt');
  showError(p.error);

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
</script>
</body>
</html>
)HTML";

#endif  // INDEX_HTML_H
