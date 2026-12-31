// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
// 新旧の対局。A と B は別の名前空間に読み込む。 duel <mode> <limit> <pairs> <seed> [A:name=v] [B:name=v] ...   mode n=局面数 t=ミリ秒
#include "ab.inc"
static bool goA(){return byTime?el()<limitMs:A::nodes<limitN;}
static bool goB(){return byTime?el()<limitMs:B::nodes<limitN;}
static A::Game g;static A::Job ja;static B::Job jb;
struct St{double n=0,d=0,ms=0,mx=0;int c=0;}sa,sb;
static void usi(int m,char*o){auto s=[&](int q){*o++='1'+(8-A::colOf(q));*o++='a'+A::rowOf(q);};if(m&A::MOVE_DROP){*o++=" PLNSGBR"[A::moveFrom(m)];*o++='*';}else s(A::moveFrom(m));s(A::moveTo(m));if(m&A::MOVE_PROMOTE)*o++='+';*o=0;}
static bool canMove(){return A::forEachMove(g.pos,A::GEN_ALL,[&](A::Move m){A::Undo u;if(!A::tryMove(g,m,u))return false;A::takeBack(g,u);return true;});}
static bool show=false;
static bool cont=false; // 続きの局面では、相手の思考の後でも表を残す（実機と同じ）
// 戻り値：先手の勝ち 1、後手の勝ち -1、引き分け 0
static int play(bool aIsSente,int pre){
 while(true){
  if(!canMove())return g.pos.side==0?-1:1;
  auto r=A::repetition(g,3);if(r==A::REP_DRAW)return 0;if(r!=A::REP_NONE)return (r==A::REP_WIN)==(g.pos.side==0)?1:-1;
  if(g.count>=A::MAX_MOVES)return 0;
  bool a=(g.pos.side==0)==aIsSente;t0=Clock::now();int mv;double n,d;int sc;
  if(a){ja.count=g.count;memcpy(ja.moves,g.moves,g.count*2);auto r=A::think(ja,goA);mv=r.move;n=r.nodes;d=r.depth;sc=r.score;}
  else{jb.count=g.count;memcpy(jb.moves,g.moves,g.count*2);auto r=B::think(jb,goB);mv=r.move;n=r.nodes;d=r.depth;sc=r.score;}
  double e=el();St&s=a?sa:sb;s.n+=n;s.d+=d;s.ms+=e;s.c++;if(e>s.mx)s.mx=e;
  if(!A::playMove(g,mv)){printf("ILLEGAL %s %d at %d\n",a?"A":"B",mv,g.count);exit(1);}
  if(show){char b[8];usi(mv,b);printf("%s(%s%d/%d) ",b,a?"A":"B",(int)d,sc);}
 }}
int main(int c,char**v){
A::table=(A::TableEntry*)calloc(1,96<<10);B::table=(B::TableEntry*)calloc(1,96<<10);
 byTime=v[1][0]=='t';show=v[1][1]=='s';limitMs=atof(v[2]);limitN=atoi(v[2]);int pairs=atoi(v[3]),seed=atoi(v[4]);
 for(int i=5;i<c;i++){char*q=strchr(v[i],'=');*q=0;bool ok=false;for(Reg*r=v[i][0]=='A'?A::regs:B::regs;r;r=r->next)if(!strcmp(r->n,v[i]+2)){*r->v=atoi(q+1);ok=true;}if(!ok){printf("no param %s\n",v[i]);return 1;}}
 A::tablesInit();B::tablesInit();
 int w=0,l=0,dr=0;double plies=0;
 A::randomState=seed*7919u+13;B::randomState=seed*104729u+17;
 for(int n=0;n<pairs;n++){
  // 序盤：初めの 6 手は、旧の浅い思考の評価に大きな乱数を足して選ぶ。先後を入れ替えて2局
  static B::Job jo;bool ot=byTime;uint32_t oN=limitN;byTime=false;limitN=1500;A::gameInit(g);
  for(int k=0;k<6;k++){jo.count=g.count;memcpy(jo.moves,g.moves,g.count*2);int mv;
   if(B::random32()%2){static A::Move li[700];int cnt=0;A::forEachMove(g.pos,A::GEN_SEARCH,[&](A::Move m){int f=A::moveFrom(m);int t=g.pos.sq[f]&15;if(m&A::MOVE_DROP||g.pos.sq[A::moveTo(m)])return false;if(t==A::FU||t==A::KI||t==A::GI||t==A::OU){A::Undo u;if(A::tryMove(g,m,u)){A::takeBack(g,u);li[cnt++]=m;}}return false;});mv=li[B::random32()%cnt];}
   else mv=B::think(jo,goB).move;
   A::playMove(g,mv);}
  byTime=ot;limitN=oN;static A::Move op[16];int oc=g.count;memcpy(op,g.moves,oc*2);
  for(int s=0;s<2;s++){A::gameLoad(g,op,oc);int r=play(s==0,oc);if(s)r=-r;if(r>0)w++;else if(r<0)l++;else dr++;plies+=g.count;if(show)printf("\n== %s %s %d\n",s?"B-A":"A-B",r>0?"Awin":r<0?"Bwin":"draw",g.count);}
  if(n==pairs-1||n%10==9){int N=w+l+dr;double p=(w+dr*.5)/N,se=sqrt((w+dr*.25)/N-p*p)/sqrt(N);
   printf("%d-%d-%d  %.1f%% +-%.1f | A n%.0f d%.2f %.0fkn/s max%.1f | B n%.0f d%.2f %.0fkn/s | ply %.0f\n",w,l,dr,p*100,se*196,sa.n/sa.c,sa.d/sa.c,sa.n/sa.ms,sa.mx,sb.n/sb.c,sb.d/sb.c,sb.n/sb.ms,plies/N);fflush(stdout);}
 }}
