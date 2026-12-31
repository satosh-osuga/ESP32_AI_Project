// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef INDEX_HTML_H
#define INDEX_HTML_H

// Web 画面。/api/state を1秒ごとに読み、盤と棋譜は、指し手の列を画面側で並べ直して作る。
// 指し手とマスの番号の形は Shogi.h と同じ。LAN内だけで表示できるよう、外部のフォントや画像は読み込まない。
//
// 駒の書体（CSS の Koma）：Yuji Syuku Version 3.002
//   Copyright 2021 The Yuji Project Authors (https://github.com/Kinutafontfactory/Yuji)
//   SIL Open Font License 1.1（全文は KomaFont-OFL.txt）。このファイルの MIT ライセンスは、書体のデータには及ばない
//   変更点：駒に使う14文字（歩香桂銀金角飛玉と杏圭全馬竜）だけを取り出し、ヒントと字形の置き換えの表を除いて、WOFF2 にした

#include <Arduino.h>

const char INDEX_HTML[] PROGMEM = R"HTML(<!DOCTYPE html>
<html lang="ja">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<meta name="theme-color" content="#11100e">
<title>将棋 ESP32-S3</title>
<style>
@font-face{font-family:Koma;font-weight:400 700;src:url(data:font/woff2;base64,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) format('woff2')}
:root{color-scheme:dark;--bg:#11100e;--card:#1b1916;--line:#3e3727;--gold:#c9a45c;--text:#f1eadc;--dim:#bcb09a;--wood:#cf9f4c;--ink:#21150a;--mark:#ecd08c;--red:#a3131a;--go:#1f6b48;--mincho:'Hiragino Mincho ProN','Yu Mincho','Noto Serif JP',serif;
  --grain:url("data:image/svg+xml,%3Csvg xmlns='http://www.w3.org/2000/svg' width='600' height='660'%3E%3Cfilter id='g' x='0' y='0' width='1' height='1'%3E%3CfeTurbulence type='fractalNoise' baseFrequency='.17 .0014' numOctaves='3' seed='8'/%3E%3CfeColorMatrix values='0 0 0 0 .36 0 0 0 0 .2 0 0 0 0 .04 1.35 0 0 0 -.5'/%3E%3C/filter%3E%3Crect width='600' height='660' filter='url(%23g)'/%3E%3C/svg%3E")}
*{box-sizing:border-box;margin:0;padding:0}
[hidden]{display:none!important}
body{font-family:system-ui,'Hiragino Sans','Yu Gothic UI',Meiryo,sans-serif;font-size:16px;color:var(--text);background:var(--bg);padding:14px 12px 28px;line-height:1.55}
main{max-width:980px;margin:0 auto;display:grid;gap:22px}
h1,h2,summary,#turn,#ask{font-family:var(--mincho);font-weight:600}
h1{font-size:24px;letter-spacing:.08em}
h2,summary{font-size:18px;letter-spacing:.12em;color:var(--gold)}
h2{margin-bottom:8px}
header{display:flex;justify-content:space-between;align-items:center;gap:6px 16px;flex-wrap:wrap;max-width:980px;margin:0 auto 14px;padding-bottom:10px;border-bottom:1px solid var(--gold)}
.status{display:flex;align-items:center;gap:14px}
#child{font-size:15px;color:var(--dim)}
section{min-width:0}
.card{background:var(--card);border:1px solid var(--line);border-radius:4px;padding:16px}
.side{display:grid;gap:14px;align-content:start}
button,select{font:inherit;color:var(--text);background:#26231d;border:1px solid #6d5c3a;border-radius:4px;min-height:44px;padding:6px 12px}
button{cursor:pointer}
button:disabled,select:disabled{opacity:.45;cursor:default}
button:focus-visible,select:focus-visible,#kifu:focus-visible,summary:focus-visible,#saved a:focus-visible{outline:3px solid #8fd0ff;outline-offset:1px}
#start{background:var(--gold);border-color:var(--gold);color:#1a1308;font-weight:700}
#turn{font-size:20px;letter-spacing:.04em}
#note{min-height:25px;color:var(--mark)}
#err{background:#5a1f1c;border-radius:4px;padding:8px 10px;margin-top:6px}
#err:empty,#saveErr:empty,#savedErr:empty{display:none}
#saveErr,#savedErr{color:#ffb4a8}
#note,#savedErr{overflow-wrap:anywhere}
/* 棋譜の再生：操作は盤の上に置き、持ち駒の段が増えても、ボタンが動かないようにする */
.replaying #turn{width:fit-content;padding:2px 14px;border-radius:2px;background:var(--gold);color:#1a1308}
#player{display:grid;grid-template-columns:repeat(4,1fr);gap:8px;margin:10px auto 0;max-width:560px}
#player button{padding:6px 2px}
#player button[aria-disabled=true]{opacity:.45;cursor:default}
#auto,#quit{grid-column:span 2}
#step{grid-column:1/-1;font-variant-numeric:tabular-nums;white-space:nowrap}
#locked{margin-top:10px;font-size:15px;color:var(--dim)}
/* 盤：1枚の板（.table）の上に、線だけのマスを置くので、木目がマスで切れない。右の列は段の数字 */
.table{container-type:inline-size;width:100%;max-width:min(560px,calc(100vh - 210px));min-width:min(100%,300px);margin:12px auto 20px;padding:2px 0 14px 14px;border-radius:2px;background:var(--grain) 0 0/100% 100%,var(--wood);box-shadow:inset 0 1px #e8c481,0 7px #94672a,0 8px #5b3c14,0 16px 26px rgba(0,0,0,.6)}
#files,#board{display:grid;grid-template-columns:repeat(9,1fr) 22px}
#files span,.rank{font-family:var(--mincho);font-size:15px;font-weight:600;line-height:24px;color:#2e1c06;display:grid;place-items:center}
#board{position:relative;isolation:isolate}
/* 外枠の線と、4つの星 */
#board::before{content:"";position:absolute;inset:0 22px 0 0;box-shadow:0 0 0 1px #3d2608;pointer-events:none;--star:#2e1c06 0 .55cqw,transparent calc(.55cqw + .5px);background:radial-gradient(circle at 33.33% 33.33%,var(--star)),radial-gradient(circle at 66.67% 33.33%,var(--star)),radial-gradient(circle at 33.33% 66.67%,var(--star)),radial-gradient(circle at 66.67% 66.67%,var(--star))}
#board button{min-height:0;min-width:0;aspect-ratio:10/11;padding:0;border-radius:0;border:1px solid #573a10;margin:0 -1px -1px 0;background:none;color:var(--ink);position:relative}
#board button:focus-visible{z-index:2;outline-color:#0b3f7c}
/* 駒：clip-path は縁取りと影も切るので、縁の色の5角形に、少し小さい明るい5角形を重ね、影は外側の .koma に付ける */
.koma{--down:1;font-family:Koma,var(--mincho);font-weight:700;font-size:5.5cqw;line-height:1;-webkit-text-stroke:.022em;position:absolute;inset:5% 6%;padding-top:7%;display:grid;place-items:center;z-index:1;color:var(--ink);filter:drop-shadow(0 calc(var(--down)*1px) 0 #8d6429) drop-shadow(0 calc(var(--down)*2px) 1.5px rgba(40,22,0,.5))}
.koma:empty{display:none}
.koma::before,.koma::after{content:"";position:absolute;inset:0;z-index:-1;clip-path:polygon(50% 0,85% 15%,100% 100%,0 100%,15% 15%);background:#a87b3a}
.koma::after{inset:1px;background:linear-gradient(calc(90deg + var(--down)*90deg),#fbeac2,#eecf93)}
.away{transform:rotate(180deg);--down:-1}
.nari{color:var(--red)}
#board .last{background:rgba(255,238,160,.72);box-shadow:inset 0 0 0 2px #a3271b}
#board .sel,.hand .sel{background:var(--go);box-shadow:none}
#board .to::after{content:"";position:absolute;inset:0;margin:auto;width:32%;aspect-ratio:1;border-radius:50%;background:var(--go);opacity:.85}
/* 取れる駒は、文字が読めるように、丸を文字の下に描く */
#board .to .koma::after{background:radial-gradient(circle at 50% 56%,#a9dcb6 45%,var(--go) 46% 50%,#f4dba6 51%)}
/* 持ち駒の駒台。手番の側は、名札に金の線と丸を付ける */
.hand{display:flex;align-items:center;flex-wrap:wrap;gap:4px;min-height:60px;max-width:560px;margin:10px auto 0;padding:6px 8px;border-radius:2px;background:var(--grain) 0 0/100% 260px,#825a2b;box-shadow:inset 0 1px #a97a42,0 4px #4d3212,0 8px 14px rgba(0,0,0,.5)}
.hand b{font-family:var(--mincho);font-size:16px;font-weight:600;line-height:1.4;margin-right:6px;padding:4px 10px;border:1px solid transparent;border-radius:2px;background:#17130e;color:var(--text)}
.hand.turn b{border-color:var(--gold);box-shadow:0 0 0 1px var(--gold);color:var(--mark)}
.hand.turn b::before{content:"";display:inline-block;width:9px;height:9px;margin-right:7px;border-radius:50%;background:var(--gold)}
.hand button{min-width:44px;padding:2px 4px;background:none;border-color:transparent;font-weight:700}
.hand button:not([hidden]){display:flex;align-items:center;justify-content:center}
.hand .koma{position:relative;inset:0;width:34px;height:38px;padding-top:3px;font-size:19px}
.hand button:disabled{opacity:1}
.hand small{font-size:16px;margin-left:3px;color:#fff}
.row{display:flex;gap:8px;flex-wrap:wrap}
.row button{flex:1 1 100px}
.form{display:grid;grid-template-columns:auto 1fr;gap:8px 14px;align-items:center;margin-bottom:14px}
table{width:100%;border-collapse:collapse;font-size:15px;font-variant-numeric:tabular-nums}
th,td{padding:6px 4px;text-align:right;border-top:1px solid var(--line)}
thead th{border:0;color:var(--dim);font-weight:600}
tbody th{text-align:left;font-weight:600}
#kifu{position:relative;list-style:none;height:260px;overflow:auto;font-variant-numeric:tabular-nums}
#kifu li{padding:2px 8px;border-left:2px solid transparent}
#kifu .now{background:#2c261a;border-color:var(--gold)}
#kifu button{display:block;width:100%;text-align:left;background:none;border:0;padding:0}
#kifu button:focus-visible{outline-offset:-3px}
summary{cursor:pointer;line-height:44px;margin:-10px 0}
#free{font-size:15px;color:var(--dim);margin-top:12px}
#savedList{list-style:none;max-height:300px;overflow:auto}
#savedList li{display:flex;justify-content:space-between;align-items:center;gap:8px;padding:6px 4px;border-top:1px solid var(--line);font-size:15px}
#savedList a{color:var(--mark);overflow-wrap:anywhere;min-height:44px;display:grid;align-content:center;flex:1}
#savedList small{color:var(--dim);font-size:15px}
dialog{margin:auto;border:1px solid var(--gold);border-radius:4px;padding:22px;background:var(--card);color:var(--text);min-width:260px}
dialog::backdrop{background:rgba(0,0,0,.6)}
dialog p{font-size:20px;letter-spacing:.08em;text-align:center;margin-bottom:16px}
@media (min-width:760px){main{grid-template-columns:minmax(0,1fr) 320px;gap:28px}}
</style>
</head>
<body>
<header><h1>将棋 ESP32-S3</h1><div class="status"><span id="child">接続中…</span><button id="sound">音 <span aria-hidden="true"></span></button></div></header>
<main>
<section aria-label="対局">
<div role="status"><p id="turn" tabindex="-1">読み込み中…</p><p id="note"></p><p id="saveErr"></p></div>
<p id="err" role="alert"></p>
<div id="player" role="group" aria-label="再生の操作" hidden><p id="step" role="status"></p><button id="top">最初</button><button id="prev">1手戻る</button><button id="next">1手進む</button><button id="end">最後</button><button id="auto">自動再生</button><button id="quit">再生を終わる</button></div>
<div class="hand" id="handTop"></div>
<div class="table"><div id="files" aria-hidden="true"></div><div id="board" role="group" aria-label="将棋盤"></div></div>
<div class="hand" id="handBottom"></div>
</section>
<div class="side">
<section class="card" aria-label="操作">
<div class="form">
<label for="sente">先手</label><select id="sente"><option value="0">人</option><option value="1">ESP32-S3</option><option value="2">ESP32</option></select>
<label for="gote">後手</label><select id="gote"><option value="0">人</option><option value="1">ESP32-S3</option><option value="2">ESP32</option></select>
<label for="think">思考時間</label><select id="think"><option value="300">0.3秒</option><option value="1000">1秒</option><option value="3000">3秒</option><option value="5000">5秒</option><option value="10000">10秒</option><option value="30000">30秒</option></select>
</div>
<div class="row"><button id="start">対局開始</button><button id="pause">一時停止</button><button id="undo">待った</button><button id="resign">投了</button></div>
<p id="locked" hidden>再生を終わると、対局の操作ができます</p>
</section>
<section class="card" id="info">
<h2>直近の思考</h2>
<table><thead><tr><th></th><th scope="col">深さ</th><th scope="col">局面数</th><th scope="col">評価値</th></tr></thead>
<tbody><tr><th scope="row" id="name0"></th><td id="d0"></td><td id="n0"></td><td id="s0"></td></tr><tr><th scope="row" id="name1"></th><td id="d1"></td><td id="n1"></td><td id="s1"></td></tr></tbody></table>
</section>
<section class="card"><h2>棋譜</h2><ol id="kifu" tabindex="0" aria-label="棋譜"></ol></section>
<details class="card" id="saved"><summary>保存した棋譜</summary><button id="openFile">PCの棋譜を開く</button><input type="file" id="file" accept=".txt" hidden><p id="free" role="status"></p><p id="savedErr" role="alert"></p><ul id="savedList" aria-label="保存した棋譜"></ul></details>
</div>
</main>
<dialog id="promote" aria-labelledby="ask"><p id="ask">成りますか？</p><div class="row"><button id="yes">成る</button><button id="no">成らない</button></div></dialog>
<script>
const $=id=>document.getElementById(id);
const NAMES=['','歩','香','桂','銀','金','角','飛','玉','と','杏','圭','全','','馬','竜'];
const LONG={10:'成香',11:'成桂',12:'成銀'};
const FILES='９８７６５４３２１',RANKS='一二三四五六七八九',KINDS=['人','ESP32-S3','ESP32'],SIDES=['先手','後手'];
const longName=t=>LONG[t]||NAMES[t];
const sq=(row,col)=>(row+2)*10+col+1;
const place=s=>FILES[s%10-1]+RANKS[Math.floor(s/10)-2];
const digits=s=>(10-s%10)+''+(Math.floor(s/10)-1);
const moveTo=m=>m&127,isDrop=m=>m>>15&1,isPromote=m=>m>>14&1;
const source=m=>m>>7&0x17f;  // 移動元のマス。打つ手は 256 + 駒の種類

// 指し手の列から、盤（種類 + 後手なら 16）、持ち駒、棋譜を作る
function replay(moves){
  const board=Array(131).fill(0),hands=[Array(8).fill(0),Array(8).fill(0)],kifu=[];
  [2,3,4,5,8,5,4,3,2].forEach((t,c)=>{board[sq(0,c)]=t+16;board[sq(8,c)]=t;board[sq(2,c)]=17;board[sq(6,c)]=1});
  board[sq(1,1)]=23;board[sq(1,7)]=22;board[sq(7,1)]=6;board[sq(7,7)]=7;
  let last=0;
  moves.forEach((m,i)=>{
    const side=i&1,to=moveTo(m),from=source(m);
    let piece=from-256+side*16,tail='打';
    if(isDrop(m))hands[side][from-256]--;
    else{
      piece=board[from];board[from]=0;
      if(board[to])hands[side][board[to]&7]++;
      tail=(isPromote(m)?'成':'')+'('+digits(from)+')';
    }
    kifu.push((side?'△':'▲')+(to===last?'同　':place(to))+longName(piece&15)+tail);
    board[to]=isPromote(m)?piece|8:piece;
    last=to;
  });
  return {board,hands,kifu};
}

let S=null,G=null,shown='',sel=0,sent=0,applied=0,armed=0,formTouched=false;
const squares={};
let R=null;  // 再生中の棋譜。この画面の中だけで進め、対局の状態（S）は読み続ける。G は、盤に出ている方の局面
const canMove=()=>!R&&S&&S.legal.length>0;
const flipped=()=>!R&&S&&S.kinds[1]===0&&S.kinds[0]!==0;

function build(){
  for(let i=0;i<90;i++){
    const e=document.createElement(i%10===9?'span':'button');
    if(i%10===9){e.className='rank';e.setAttribute('aria-hidden','true')}
    else{e.append(document.createElement('span'));e.onclick=()=>tapSquare(+e.dataset.sq)}
    $('board').append(e);
  }
  for(let i=0;i<9;i++)$('files').append(document.createElement('span'));
  for(const id of ['handTop','handBottom']){
    $(id).append(document.createElement('b'));
    for(let t=7;t>0;t--){
      const e=document.createElement('button');
      const k=document.createElement('span');
      k.className='koma';k.textContent=NAMES[t];
      e.append(k,document.createElement('small'));
      e.dataset.type=t;
      e.onclick=()=>{sel=sel===256+t?0:256+t;draw()};
      $(id).append(e);
    }
  }
}

function draw(){
  const v=R?{moves:R.moves.slice(0,R.at),legal:[],kinds:R.kinds,side:R.at&1,phase:R.at<R.moves.length?'play':'over'}:S;
  const flip=flipped(),last=v.moves.length?v.moves[v.moves.length-1]:0;
  const targets=new Set(v.legal.filter(m=>source(m)===sel).map(moveTo));
  [...$('files').children].forEach((e,i)=>e.textContent=flip?i+1:9-i);
  [...$('board').children].forEach((e,i)=>{
    const row=flip?8-Math.floor(i/10):Math.floor(i/10);
    if(i%10===9){e.textContent=RANKS[row];return}
    const s=sq(row,flip?8-i%10:i%10),p=G.board[s],side=p>>4,t=p&15;
    e.dataset.sq=s;
    e.className=(s===sel?'sel ':'')+(targets.has(s)?'to ':'')+(last&&s===moveTo(last)?'last':'');
    const k=e.firstChild;
    k.textContent=NAMES[t];
    k.className='koma'+(t>8?' nari':'')+(p&&side!==(flip?1:0)?' away':'');
    e.setAttribute('aria-label',place(s)+' '+(p?SIDES[side]+' '+longName(t):'空き')+(s===sel?' 選択中':'')+(targets.has(s)?' ここに指せます':'')+(last&&s===moveTo(last)?' 最後の手':''));
  });
  ['handTop','handBottom'].forEach((id,i)=>{
    const side=(i===1)===flip?1:0,mine=canMove()&&v.side===side;
    $(id).classList.toggle('turn',v.side===side&&(v.phase==='play'||v.phase==='paused'));
    $(id).firstChild.textContent=(side?'△後手 ':'▲先手 ')+KINDS[v.kinds[side]];
    for(const e of $(id).querySelectorAll('button')){
      const t=+e.dataset.type,n=G.hands[side][t];
      e.hidden=!n;e.disabled=!mine;
      e.className=mine&&sel===256+t?'sel':'';
      e.lastChild.textContent=n>1?n:'';
      e.setAttribute('aria-label',SIDES[side]+'の持ち駒 '+NAMES[t]+' '+n+'枚'+(e.className?' 選択中':''));
    }
  });
}

// 駒音：本体の /sound/koma.mp3 を使う。読み込むまでと、読み込めないときは、下で作る音を鳴らす
// 作る音：短い雑音（打つ瞬間）に、減衰する木の響きを重ねる。最大を 0.8 にそろえて、音割れを防ぐ
function komaSound(rate){
  const length=.16,wave=new Float32Array(Math.round(rate*length));
  let noise=0,peak=0;
  for(let i=0;i<wave.length;i++){
    const t=i/rate;
    noise+=.55*(Math.random()*2-1-noise);
    let v=noise*Math.exp(-t/.0035);
    for(const [hz,level,decay] of [[310,.5,.036],[735,.42,.02],[1480,.38,.009],[2650,.25,.005]])v+=level*Math.sin(2*Math.PI*hz*t)*Math.exp(-t/decay);
    wave[i]=v*(1-t/length);
    peak=Math.max(peak,Math.abs(wave[i]));
  }
  return wave.map(v=>v/peak*.8);
}
let audio=null,clackBuffer=null,clackOffset=0,soundOn=true;
async function loadClack(){
  try{
    const r=await fetch('/sound/koma.mp3',{cache:'no-cache',signal:AbortSignal.timeout(15000)});
    if(!r.ok)return;
    const b=await audio.decodeAudioData(await r.arrayBuffer()),wave=b.getChannelData(0);
    // MP3 は先頭に無音が付くので、音の立ち上がりの 2ms 前から鳴らす
    const peak=wave.reduce((m,v)=>Math.max(m,Math.abs(v)),0);
    clackOffset=Math.max(0,wave.findIndex(v=>Math.abs(v)>peak*.05)/b.sampleRate-.002);
    clackBuffer=b;
  }catch(e){}
}
try{soundOn=localStorage.getItem('shogi-sound')!=='off'}catch(e){}
// ブラウザは操作の中でしか音を許可しないので、操作のたびに、止まっていれば動かす
function wakeAudio(){
  if(!soundOn)return;
  try{
    if(!audio){
      const a=new AudioContext(),wave=komaSound(a.sampleRate);
      clackBuffer=a.createBuffer(1,wave.length,a.sampleRate);
      clackBuffer.copyToChannel(wave,0);
      audio=a;
      loadClack();
    }
    if(audio.state!=='running')audio.resume().catch(()=>{});
  }catch(e){}
}
function clack(){
  if(!soundOn||!audio||audio.state!=='running')return;
  const s=audio.createBufferSource();
  s.buffer=clackBuffer;s.connect(audio.destination);s.start(0,clackOffset);
}
function showSound(){$('sound').setAttribute('aria-pressed',soundOn);$('sound').lastChild.textContent=soundOn?'入':'切'}

function text(id,t){if($(id).textContent!==t)$(id).textContent=t}

function show(state,raw){
  if(raw===shown)return;
  shown=raw;
  const old=S,moved=!old||old.rev!==state.rev;
  // 前の手の並びに続きがあるときだけ鳴らす。待った、新規対局、最初の表示では鳴らない
  const played=old&&state.moves.length>old.moves.length&&old.moves.every((m,i)=>m===state.moves[i]);
  S=state;
  text('saveErr',S.saveError&&'棋譜を保存できません（'+S.saveError+'）');
  if(old&&old.saves!==S.saves)loadSaved();
  text('child','ESP32（子）：'+(S.child?'接続中':'未接続'));
  if(!old&&!formTouched){$('sente').value=S.kinds[0];$('gote').value=S.kinds[1];$('think').value=S.think}
  for(const id of ['sente','gote']){
    $(id).options[2].disabled=!S.child;
    $(id).options[2].textContent=S.child?'ESP32':'ESP32（未接続）';
  }
  if(R)return;
  render(moved);
  if(played)clack();
}

// 対局の画面。moved は、局面が変わったとき
function render(moved){
  if(moved){
    G=replay(S.moves);sel=0;
    if($('promote').open)$('promote').close();
    $('kifu').replaceChildren(...G.kifu.map((k,i)=>{const e=document.createElement('li');e.textContent=(i+1)+'　'+k;return e}));
    if(S.moves.length)$('kifu').lastChild.className='now';
    $('kifu').scrollTop=$('kifu').scrollHeight;
  }
  if(!canMove())sel=0;
  draw();
  const playing=S.phase==='play',active=playing||S.phase==='paused',human=S.kinds.includes(0);
  text('turn',S.phase==='ready'?'対局者を選んで「対局開始」を押してください':S.phase==='over'?'終局':S.moves.length+1+'手目　'+SIDES[S.side]+'（'+KINDS[S.kinds[S.side]]+'）の番'+(S.check?'　王手':''));
  text('note',S.message||(playing&&!canMove()?'考えています…':''));
  $('pause').textContent=S.phase==='paused'?'再開':'一時停止';
  $('pause').disabled=!active;
  $('undo').disabled=!active||!human;
  $('resign').disabled=!canMove();
  for(const i of [0,1]){
    const f=S.info[i];
    text('name'+i,SIDES[i]+' '+KINDS[S.kinds[i]]);
    text('d'+i,f.depth?''+f.depth:'－');
    text('n'+i,f.depth?f.nodes.toLocaleString():'－');
    text('s'+i,!f.depth?'－':f.score>29900?'勝ち':f.score<-29900?'負け':(f.score>0?'+':'')+f.score);
  }
}

// 後から送った要求の返事を表示した後は、前の要求の返事を捨てる
async function call(path){
  const my=++sent;
  try{
    const r=await fetch(path,{headers:{'X-Shogi':'1'},cache:'no-store',signal:AbortSignal.timeout(6000)});
    const body=await r.text();
    if(!r.ok)return body||'エラー '+r.status;
    if(my>applied){applied=my;show(JSON.parse(body),body)}
    return '';
  }catch(e){return 'ESP32-S3 と通信できません'}
}

let actionError=false;
async function act(path){
  const e=await call(path);
  actionError=!!e;text('err',e);
}
async function poll(){
  const e=await call('/api/state');
  if(e||!actionError)text('err',e);
  setTimeout(poll,1000);
}

function send(m){sel=0;draw();act('/api/move?rev='+S.rev+'&move='+m)}

function tapSquare(s){
  if(!canMove())return;
  const moves=S.legal.filter(m=>source(m)===sel&&moveTo(m)===s);
  if(moves.length===2){
    $('yes').onclick=()=>{$('promote').close();send(moves.find(isPromote))};
    $('no').onclick=()=>{$('promote').close();send(moves.find(m=>!isPromote(m)))};
    $('promote').showModal();
  }else if(moves.length)send(moves[0]);
  else{sel=s!==sel&&G.board[s]&&G.board[s]>>4===S.side?s:0;draw()}
}

// 保存した棋譜。開いたとき、保存、削除のときだけ読む。時刻の無い名前（notime_）は最後に並べる
let listing=0;
const size=n=>n<1024*1024?(n/1024).toFixed(1)+' KB':(n/1024/1024).toFixed(1)+' MB';
const isTimed=name=>!name.startsWith('notime_');
const newer=([a],[b])=>isTimed(b)-isTimed(a)||b.slice(0,-4).localeCompare(a.slice(0,-4),'en',{numeric:true});
async function loadSaved(){
  if(!$('saved').open)return;
  const my=++listing;
  let list;
  try{
    const r=await fetch('/api/kifu',{cache:'no-store',signal:AbortSignal.timeout(15000)});
    if(!r.ok)throw 0;
    list=await r.json();
  }catch(e){list={error:'一覧を読めません'}}
  if(my!==listing)return;
  text('savedErr',list.error);
  if(!list.files)return;
  text('free',list.error?'':list.files.length+'局　空き '+size(list.free));
  $('savedList').replaceChildren(...list.files.sort(newer).map(savedRow));
}
function savedRow([name,bytes]){
  const li=document.createElement('li'),a=document.createElement('a'),s=document.createElement('small'),p=document.createElement('button'),b=document.createElement('button');
  p.textContent='再生';p.setAttribute('aria-label',name+' を再生');p.onclick=()=>openReplay(name);
  a.href='/api/kifu/file?name='+name;a.download=name;a.textContent=name;
  s.textContent=size(bytes);a.append(s);
  b.textContent='削除';b.setAttribute('aria-label',name+' を削除');
  let timer=0;
  const reset=()=>{clearTimeout(timer);timer=0;p.hidden=false;b.textContent='削除';b.setAttribute('aria-label',name+' を削除')};
  b.onclick=async()=>{
    if(!timer){
      p.hidden=true;b.textContent='もう一度押すと削除';b.setAttribute('aria-label','もう一度押すと '+name+' を削除');
      timer=setTimeout(reset,3000);
      return;
    }
    reset();b.disabled=true;
    const e=await call('/api/kifu/delete?name='+name);
    await loadSaved();
    if(e){text('savedErr',e);b.disabled=false}
    else $('saved').firstElementChild.focus();
  };
  li.append(a,p,b);
  return li;
}
$('saved').ontoggle=loadSaved;

// ---- 棋譜の再生 ----
const MATCH_CONTROLS=['sente','gote','think','start','pause','undo','resign'];
let opening=0;
const KIFU_SIZE_MAX=16*1024;  // Kifu.h と同じ
// 本体が最後まで調べて、正しいときだけ指し手が届く。エラーのときは、今の画面を変えない
// file は PC の棋譜。中身だけを送り、本体には保存しない。無ければ、本体に保存した name を再生する
async function openReplay(name,file){
  const my=++opening;
  let k,e;
  text('savedErr','');
  if(file&&file.size>KIFU_SIZE_MAX)e='再生できません（ファイルが大きすぎます）';
  else try{
    const r=await fetch(file?'/api/kifu/check':'/api/kifu/moves?name='+name,{...(file&&{method:'POST',headers:{'X-Shogi':'1'},body:file}),cache:'no-store',signal:AbortSignal.timeout(15000)});
    const body=await r.text();
    if(r.ok){k=JSON.parse(body);if(k.error)e='棋譜データにエラーがあるため再生できません（'+(k.line?k.line+'行目：':'')+k.error+'）'}
    else e='再生できません（'+(body||'エラー '+r.status)+'）';
  }catch(x){e=file?'再生できません（ファイルを読めないか、ESP32-S3 と通信できません）':'再生できません（ESP32-S3 から棋譜を読めません）'}
  if(my!==opening)return;
  text('savedErr',e?name+'：'+e:'');
  if(e){$('savedErr').scrollIntoView({block:'nearest'});return}
  stopAuto();disarm();
  if($('promote').open)$('promote').close();
  sel=0;
  R={...k,at:0,kifu:replay(k.moves).kifu};
  document.body.classList.add('replaying');
  $('player').hidden=$('locked').hidden=false;
  $('info').hidden=true;
  for(const id of MATCH_CONTROLS)$(id).disabled=true;
  text('turn','棋譜の再生中');
  text('note',name+'　'+(k.start?k.start+' ～ '+k.end:'日時の記録なし')+'　'+(k.winner>=0?SIDES[k.winner]+'の勝ち（'+k.reason+'）':k.reason==='中断'?'中断':'引き分け（'+k.reason+'）'));
  $('kifu').replaceChildren(...R.kifu.map((t,i)=>{
    const li=document.createElement('li'),b=document.createElement('button');
    b.textContent=(i+1)+'　'+t;b.onclick=()=>go(i+1);li.append(b);
    return li;
  }));
  go(0);
  $('next').focus({preventScroll:true});
  $('turn').scrollIntoView();
}
$('openFile').onclick=()=>$('file').click();
$('file').onchange=()=>{
  const f=$('file').files[0];
  $('file').value='';  // 同じファイルを選び直しても、onchange が起きるようにする
  if(f)openReplay(f.name,f);
};
function stopAuto(){
  if(R){clearInterval(R.timer);R.timer=0}
  $('auto').textContent='自動再生';
}
// n 手目の後の局面を出す
function go(n){
  n=Math.max(0,Math.min(n,R.moves.length));
  if(n>R.at)clack();
  R.at=n;
  G=replay(R.moves.slice(0,n));
  draw();
  text('step',n+'／'+R.moves.length+'手目　'+(n?R.kifu[n-1]:'開始局面'));
  for(const [id,edge] of [['top',0],['prev',0],['next',R.moves.length],['end',R.moves.length]])$(id).setAttribute('aria-disabled',n===edge);
  const list=$('kifu'),old=list.querySelector('.now'),now=list.children[n-1];
  if(old){old.className='';old.firstChild.removeAttribute('aria-current')}
  if(!now){list.scrollTop=0;return}
  now.className='now';now.firstChild.setAttribute('aria-current','step');
  if(now.offsetTop<list.scrollTop||now.offsetTop+now.offsetHeight>list.scrollTop+list.clientHeight)list.scrollTop=now.offsetTop-list.clientHeight/2;
}
// 自動再生は、ほかの操作をすると止まる
$('player').addEventListener('click',e=>{if(e.target!==$('auto'))stopAuto()});
$('kifu').addEventListener('click',stopAuto);
$('top').onclick=()=>go(0);
$('prev').onclick=()=>go(R.at-1);
$('next').onclick=()=>go(R.at+1);
$('end').onclick=()=>go(R.moves.length);
$('auto').onclick=()=>{
  if(R.timer){stopAuto();return}
  if(R.at===R.moves.length)go(0);
  $('auto').textContent='停止';
  R.timer=setInterval(()=>{go(R.at+1);if(R.at===R.moves.length)stopAuto()},1000);
};
$('quit').onclick=()=>{
  opening++;stopAuto();R=null;
  document.body.classList.remove('replaying');
  $('player').hidden=$('locked').hidden=true;
  $('info').hidden=false;
  for(const id of MATCH_CONTROLS)$(id).disabled=false;
  if(S)render(true);
  $('turn').focus();
};

function disarm(){clearTimeout(armed);armed=0;$('start').textContent='対局開始'}
$('start').onclick=()=>{
  // 対局中は、押し間違いで消えないように、2回押したときだけ始める
  if(S&&(S.phase==='play'||S.phase==='paused')&&!armed){
    $('start').textContent='もう一度押すと最初から';
    armed=setTimeout(disarm,3000);
    return;
  }
  disarm();
  act('/api/start?sente='+$('sente').value+'&gote='+$('gote').value+'&think='+$('think').value);
};
for(const id of ['sente','gote','think'])$(id).onchange=()=>{formTouched=true};
$('pause').onclick=()=>act('/api/pause?on='+(S.phase==='paused'?0:1));
$('undo').onclick=()=>act('/api/undo?rev='+S.rev);
$('resign').onclick=()=>act('/api/resign?rev='+S.rev);
$('sound').onclick=()=>{
  soundOn=!soundOn;showSound();
  try{localStorage.setItem('shogi-sound',soundOn?'on':'off')}catch(e){}
};
for(const type of ['click','touchend','keydown'])addEventListener(type,wakeAudio);
showSound();
build();
poll();
</script>
</body>
</html>
)HTML";

#endif  // INDEX_HTML_H
