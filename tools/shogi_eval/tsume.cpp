// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
// tsume make <seed> <各手数の問題数> > file   /  tsume solve <file> <局面数の上限>
#include "ab.inc"
#include <string>
#include <vector>
static bool goA(){return A::nodes<limitN;}static bool goB(){return B::nodes<limitN;}
static A::Game g;static A::Job ja;static B::Job jb;
using namespace A;
static bool mateIn(Game&g,int n){ // 手番の側が王手の連続で n 手以内に詰ませるか
 return forEachMove(g.pos,GEN_ALL,[&](Move m){if(!mayCheck(g.pos,m))return false;Undo u;if(!tryMove(g,m,u))return false;bool ok=false;
  if(g.check[g.count]){ok=true;if(n==1)ok=!hasLegalMove(g.pos);else forEachMove(g.pos,GEN_ALL,[&](Move r){Undo w;if(!tryMove(g,r,w))return false;ok=mateIn(g,n-2);takeBack(g,w);return !ok;});}
  takeBack(g,u);return ok;});}
int main(int c,char**v){A::tablesInit();B::tablesInit();A::table=(A::TableEntry*)calloc(1,96<<10);B::table=(B::TableEntry*)calloc(1,96<<10);
 if(!strcmp(v[1],"make")){int want=atoi(v[3]),got[3]={0,0,0};B::randomState=atoi(v[2])*7919+1;limitN=1500;
  while(got[0]<want||got[1]<want||got[2]<want){gameInit(g);bool used=false;while(g.count<200&&!used){if(g.count>30)for(int k=0;k<3;k++)if(mateIn(g,1+2*k)){if(got[k]<want){got[k]++;used=true;printf("%d %d",1+2*k,g.count);for(int i=0;i<g.count;i++)printf(" %d",g.moves[i]);printf("\n");fflush(stdout);}break;}
    jb.count=g.count;memcpy(jb.moves,g.moves,g.count*2);auto r=B::think(jb,goB);if(abs(r.score)>=B::MATE-100&&g.count<30)break;if(!r.move||!playMove(g,r.move))break;}}
  return 0;}
 FILE*f=fopen(v[2],"r");limitN=atoi(v[3]);int n,k;int sol[2][6]={},tot[6]={};double nd[2][6]={};
 while(fscanf(f,"%d %d",&n,&k)==2){for(int i=0;i<k;i++){int m;fscanf(f,"%d",&m);ja.moves[i]=jb.moves[i]=m;}ja.count=jb.count=k;A::table[0].lock=0;
  memset(A::table,0,96<<10);auto a=A::think(ja,goA);auto b=B::think(jb,goB);tot[n]++;bool sa=a.score>MATE-100,sb=b.score>MATE-100;sol[0][n]+=sa;sol[1][n]+=sb;nd[0][n]+=a.nodes;nd[1][n]+=b.nodes;
  printf("%d手 A %s %u (%d) | B %s %u (%d)\n",n,sa?"ok":"--",a.nodes,a.score,sb?"ok":"--",b.nodes,b.score);}
 for(int n=1;n<6;n+=2)printf("%d手詰め %d問: A %d (平均 %.0f局面)  B %d (平均 %.0f局面)\n",n,tot[n],sol[0][n],nd[0][n]/tot[n],sol[1][n],nd[1][n]/tot[n]);}
