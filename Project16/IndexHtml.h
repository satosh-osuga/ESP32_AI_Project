// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#ifndef INDEX_HTML_H
#define INDEX_HTML_H

// Web 画面。/api/state を1秒ごとに読み、盤と棋譜は、指し手の列を画面側で並べ直して作る。
// 指し手とマスの番号の形は Shogi.h と同じ。LAN内だけで表示できるよう、外部のフォントや画像は読み込まない。

#include <Arduino.h>

const char INDEX_HTML[] PROGMEM = R"HTML(<!DOCTYPE html>
<html lang="ja">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<meta name="theme-color" content="#20262b">
<title>将棋 ESP32-S3</title>
<style>
:root{--bg:#20262b;--card:#2b3339;--line:#49545c;--text:#f1efe9;--dim:#b4bdc3;--go:#2f7d5b;--wood:#cf9f4c;--koma:#f8e3b4;--edge:#5f3d10;--ink:#2a1c08;--mark:#f7e08a;--red:#b3131b}
*{box-sizing:border-box;margin:0;padding:0}
body{font-family:system-ui,'Hiragino Sans','Yu Gothic UI',Meiryo,sans-serif;color:var(--text);background:var(--bg);padding:12px;line-height:1.5}
main{max-width:980px;margin:0 auto;display:grid;gap:14px}
h1{font-size:18px}
h2{font-size:14px;color:var(--dim);font-weight:600;margin-bottom:6px}
header{display:flex;justify-content:space-between;align-items:center;gap:8px 16px;flex-wrap:wrap;max-width:980px;margin:0 auto 10px}
#child{font-size:13px;color:var(--dim)}
section{min-width:0}
.card{background:var(--card);border-radius:10px;padding:12px}
.side{display:grid;gap:14px;align-content:start}
button,select{font:inherit;color:var(--text);background:#3a444b;border:1px solid var(--line);border-radius:8px;min-height:44px;padding:6px 12px}
button{cursor:pointer}
button:disabled,select:disabled{opacity:.45;cursor:default}
button:focus-visible,select:focus-visible,#kifu:focus-visible,summary:focus-visible,#saved a:focus-visible{outline:3px solid #6cc4ff;outline-offset:1px}
#start{background:var(--go);font-weight:700}
#turn{font-size:17px;font-weight:700}
#note{min-height:24px;font-size:14px;color:var(--mark)}
#err{font-size:14px;background:#5a2024;border-radius:8px;padding:8px 10px;margin-top:6px}
#err:empty,#saveErr:empty,#savedErr:empty{display:none}
#saveErr,#savedErr{font-size:14px;color:#ffb4a8}
/* 盤：左上から右下へ、段の数字の列を右に付けた10列 */
.table{container-type:inline-size;width:100%;max-width:min(560px,calc(100vh - 210px));min-width:min(100%,300px);margin:8px auto 0}
#files,#board{display:grid;grid-template-columns:repeat(9,1fr) 18px}
#files span,.rank{font-size:12px;color:var(--dim);display:grid;place-items:center}
#board button{min-height:0;min-width:0;aspect-ratio:10/11;padding:0;border-radius:0;border:1px solid #6b4715;margin:0 -1px -1px 0;background:var(--wood);color:var(--ink);position:relative}
#board button:focus-visible{z-index:2}
/* 駒：clip-path は縁取りも切るので、濃い5角形の上に、少し小さい明るい5角形を重ねる */
.koma{font-family:'Hiragino Mincho ProN','Yu Mincho','Noto Serif JP',serif;font-weight:700;font-size:6.1cqw;line-height:1;position:absolute;inset:5% 6%;padding-top:12%;display:grid;place-items:center;z-index:1;color:var(--ink)}
.koma:empty{display:none}
.koma::before,.koma::after{content:"";position:absolute;inset:0;z-index:-1;clip-path:polygon(50% 0,85% 15%,100% 100%,0 100%,15% 15%);background:var(--edge)}
.koma::after{inset:2px;background:var(--koma)}
.away{transform:rotate(180deg)}
.nari{color:var(--red)}
#board .last{background:#ffec5c}
#board .sel,.hand .sel{background:#45b87f;color:var(--ink)}
#board .to::after{content:"";position:absolute;inset:0;margin:auto;width:34%;aspect-ratio:1;border-radius:50%;background:rgba(20,110,70,.6)}
/* 取れる駒は、文字が読めるように、丸を文字の下に描く */
#board .to .koma::after{background:radial-gradient(circle at 50% 56%,#5cc48a 46%,var(--koma) 48%)}
.hand{display:flex;align-items:center;flex-wrap:wrap;gap:4px;min-height:48px;max-width:560px;margin:6px auto 0}
.hand b{font-size:14px;margin-right:6px}
.hand button{min-width:44px;padding:2px 4px;background:none;border-color:transparent;font-weight:700}
.hand button:not([hidden]){display:flex;align-items:center;justify-content:center}
.hand .koma{position:relative;inset:0;width:34px;height:38px;padding-top:4px;font-size:21px}
.hand button:disabled{opacity:1}
.hand small{font-size:14px;margin-left:2px}
.row{display:flex;gap:8px;flex-wrap:wrap}
.row button{flex:1 1 100px}
.form{display:grid;grid-template-columns:auto 1fr;gap:8px 10px;align-items:center;margin-bottom:10px}
table{width:100%;border-collapse:collapse;font-size:14px;font-variant-numeric:tabular-nums}
th,td{padding:4px 6px;text-align:right;border-top:1px solid var(--line)}
thead th{border:0;color:var(--dim);font-weight:600}
tbody th{text-align:left}
#kifu{list-style:none;height:260px;overflow:auto;font-size:14px;font-variant-numeric:tabular-nums}
#kifu li{padding:1px 4px}
#kifu li:last-child{background:#3d484f}
summary{cursor:pointer;font-size:14px;font-weight:600;color:var(--dim);line-height:44px;margin:-10px 0}
#free{font-size:13px;color:var(--dim);margin-top:12px}
#savedList{list-style:none;max-height:300px;overflow:auto}
#savedList li{display:flex;justify-content:space-between;align-items:center;gap:8px;padding:6px 4px;border-top:1px solid var(--line);font-size:14px}
#savedList a{color:#9fd4ff;overflow-wrap:anywhere;min-height:44px;display:grid;align-content:center;flex:1}
#savedList small{color:var(--dim);font-size:13px}
dialog{margin:auto;border:0;border-radius:12px;padding:18px;background:var(--card);color:var(--text)}
dialog::backdrop{background:rgba(0,0,0,.5)}
dialog p{margin-bottom:12px}
@media (min-width:760px){main{grid-template-columns:minmax(0,1fr) 320px}}
</style>
</head>
<body>
<header><h1>将棋 ESP32-S3</h1><span id="child">接続中…</span></header>
<main>
<section aria-label="対局">
<div role="status"><p id="turn">読み込み中…</p><p id="note"></p><p id="saveErr"></p></div>
<p id="err" role="alert"></p>
<div class="hand" id="handTop"></div>
<div class="table"><div id="files" aria-hidden="true"></div><div id="board" role="group" aria-label="将棋盤"></div></div>
<div class="hand" id="handBottom"></div>
</section>
<div class="side">
<section class="card" aria-label="操作">
<div class="form">
<label for="sente">先手</label><select id="sente"><option value="0">人</option><option value="1">ESP32-S3</option><option value="2">ESP32</option></select>
<label for="gote">後手</label><select id="gote"><option value="0">人</option><option value="1">ESP32-S3</option><option value="2">ESP32</option></select>
<label for="think">考慮時間</label><select id="think"><option value="1">1秒</option><option value="3">3秒</option><option value="5">5秒</option><option value="10">10秒</option></select>
</div>
<div class="row"><button id="start">対局開始</button><button id="pause">一時停止</button><button id="undo">待った</button><button id="resign">投了</button></div>
</section>
<section class="card">
<h2>直近の思考</h2>
<table><thead><tr><th></th><th scope="col">深さ</th><th scope="col">局面数</th><th scope="col">評価値</th></tr></thead>
<tbody><tr><th scope="row" id="name0"></th><td id="d0"></td><td id="n0"></td><td id="s0"></td></tr><tr><th scope="row" id="name1"></th><td id="d1"></td><td id="n1"></td><td id="s1"></td></tr></tbody></table>
</section>
<section class="card"><h2>棋譜</h2><ol id="kifu" tabindex="0" aria-label="棋譜"></ol></section>
<details class="card" id="saved"><summary>保存した棋譜</summary><p id="free" role="status"></p><p id="savedErr" role="alert"></p><ul id="savedList" aria-label="保存した棋譜"></ul></details>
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
const canMove=()=>S&&S.legal.length>0;
const flipped=()=>S&&S.kinds[1]===0&&S.kinds[0]!==0;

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
  const flip=flipped(),last=S.moves.length?S.moves[S.moves.length-1]:0;
  const targets=new Set(S.legal.filter(m=>source(m)===sel).map(moveTo));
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
    const side=(i===1)===flip?1:0,mine=canMove()&&S.side===side;
    $(id).firstChild.textContent=(side?'△後手 ':'▲先手 ')+KINDS[S.kinds[side]];
    for(const e of $(id).querySelectorAll('button')){
      const t=+e.dataset.type,n=G.hands[side][t];
      e.hidden=!n;e.disabled=!mine;
      e.className=mine&&sel===256+t?'sel':'';
      e.lastChild.textContent=n>1?n:'';
      e.setAttribute('aria-label',SIDES[side]+'の持ち駒 '+NAMES[t]+' '+n+'枚'+(e.className?' 選択中':''));
    }
  });
}

function text(id,t){if($(id).textContent!==t)$(id).textContent=t}

function show(state,raw){
  if(raw===shown)return;
  shown=raw;
  const first=!S,moved=first||S.rev!==state.rev,saved=!first&&S.saves!==state.saves;
  S=state;
  if(moved){
    G=replay(S.moves);sel=0;
    if($('promote').open)$('promote').close();
    $('kifu').replaceChildren(...G.kifu.map((k,i)=>{const e=document.createElement('li');e.textContent=(i+1)+'　'+k;return e}));
    $('kifu').scrollTop=$('kifu').scrollHeight;
  }
  if(!canMove())sel=0;
  draw();
  const playing=S.phase==='play',active=playing||S.phase==='paused',human=S.kinds.includes(0);
  text('turn',S.phase==='ready'?'対局者を選んで「対局開始」を押してください':S.phase==='over'?'終局':S.moves.length+1+'手目　'+SIDES[S.side]+'（'+KINDS[S.kinds[S.side]]+'）の番'+(S.check?'　王手':''));
  text('note',S.message||(playing&&!canMove()?'考えています…':''));
  text('saveErr',S.saveError&&'棋譜を保存できません（'+S.saveError+'）');
  if(saved)loadSaved();
  text('child','ESP32（子）：'+(S.child?'接続中':'未接続'));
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
  if(first&&!formTouched){$('sente').value=S.kinds[0];$('gote').value=S.kinds[1];$('think').value=S.think}
  for(const id of ['sente','gote']){
    $(id).options[2].disabled=!S.child;
    $(id).options[2].textContent=S.child?'ESP32':'ESP32（未接続）';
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
  const li=document.createElement('li'),a=document.createElement('a'),s=document.createElement('small'),b=document.createElement('button');
  a.href='/api/kifu/file?name='+name;a.download=name;a.textContent=name;
  s.textContent=size(bytes);a.append(s);
  b.textContent='削除';b.setAttribute('aria-label',name+' を削除');
  let timer=0;
  const reset=()=>{clearTimeout(timer);timer=0;b.textContent='削除';b.setAttribute('aria-label',name+' を削除')};
  b.onclick=async()=>{
    if(!timer){
      b.textContent='もう一度押すと削除';b.setAttribute('aria-label','もう一度押すと '+name+' を削除');
      timer=setTimeout(reset,3000);
      return;
    }
    reset();b.disabled=true;
    const e=await call('/api/kifu/delete?name='+name);
    await loadSaved();
    if(e){text('savedErr',e);b.disabled=false}
    else $('saved').firstElementChild.focus();
  };
  li.append(a,b);
  return li;
}
$('saved').ontoggle=loadSaved;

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
build();
poll();
</script>
</body>
</html>
)HTML";

#endif  // INDEX_HTML_H
