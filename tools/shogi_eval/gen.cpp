// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
// 自己対局で学習用の局面を作る： gen <局面数の上限> <局数> <seed> <出力>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <vector>
struct Reg{const char*n;int*v;Reg*next;};
static Reg*regs=nullptr;struct AddReg{Reg r;AddReg(const char*n,int*v){r={n,v,regs};regs=&r;}};
#define PARAM(name,def) static int name=def;static AddReg reg_##name(#name,&name)
#ifndef DIR
#define DIR ../../Project16
#endif
#define S2(x) #x
#define S(x) S2(x)
#include S(DIR/Ai.h)
static uint32_t limitN;static bool go(){return nodes<limitN;}
struct Rec{uint8_t sq[81],hand[2][7],side;int8_t result;int16_t score;uint8_t ply,pad;};
int main(int c,char**v){
 tablesInit();table=(TableEntry*)calloc(1,96<<10);limitN=atoi(v[1]);randomState=atoi(v[3])*7919u+13;srand(atoi(v[3]));
 FILE*f=fopen(v[4],"wb");static Game g;static Job j;std::vector<Rec> rs;long total=0;int res3[3]={0,0,0};
 auto R=[]{return (rand()<<15^rand())&0x3fffffff;};
 for(int n=0;n<atoi(v[2]);n++){gameInit(g);rs.clear();int result=0;const int rnd=2+R()%10;
  while(true){static Move l[600];int k=0;forEachMove(g.pos,GEN_SEARCH,[&](Move m){Undo u;if(tryMove(g,m,u)){takeBack(g,u);l[k++]=m;}return false;});
   if(!k){result=g.pos.side==0?-1:1;break;}Repetition q=repetition(g,3);if(q!=REP_NONE){result=q==REP_DRAW?0:(q==REP_WIN)==(g.pos.side==0)?1:-1;break;}
   if(g.count>=300)break;
   j.count=g.count;memcpy(j.moves,g.moves,g.count*2);Reply r=think(j,go);Move m=r.move;
   if(abs(r.score)>3000){result=(r.score>0)==(g.pos.side==0)?1:-1;break;}
   // 静かな局面だけを使う
   MoveItem*lst=moveStack;stopped=false;nodes=0;const int st=evaluate(g.pos);const int qs=g.check[g.count]?99999:quiet(g,-SCORE_LIMIT,SCORE_LIMIT,1,0,lst);
   if(g.count>=6&&!stopped&&qs==st){Rec x={};for(int a=0;a<81;a++)x.sq[a]=g.pos.sq[squareOf(a/9,a%9)];for(int h=0;h<2;h++)for(int t=0;t<7;t++)x.hand[h][t]=g.pos.hand[h][t+1];x.side=g.pos.side;x.score=g.pos.side?-r.score:r.score;x.ply=g.count>255?255:g.count;rs.push_back(x);}
   if(g.count<rnd&&R()%2)m=l[R()%k];
   playMove(g,m);}
  for(Rec&x:rs)x.result=result;fwrite(rs.data(),sizeof(Rec),rs.size(),f);total+=rs.size();res3[result+1]++;}
 printf("positions %ld  gote %d draw %d sente %d\n",total,res3[0],res3[1],res3[2]);}
