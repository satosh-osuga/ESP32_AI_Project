// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
// 評価の値をロジスティック回帰で求める： train out.h l2 epochs file...
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>
#include <vector>
#include <algorithm>
struct Rec{uint8_t sq[81],hand[2][7],side;int8_t result;int16_t score;uint8_t ply,pad;};
const int CLS[16]={-1,0,1,2,3,4,5,6,10,7,7,7,7,-1,8,9};
const int NC=11;
const double IV[16]={0,100,300,350,500,550,800,1000,0,550,530,540,550,0,1150,1350},IH[8]={0,110,330,370,530,590,880,1100};
const int HW[8]={0,1,2,2,4,5,6,8};
// 並び：val16 hand8 pst11*81 own11*29 enemy11*29 king81(手駒で増える分) c1 c2 tempo
enum{V=0,H=16,P=24,O=P+NC*81,E=O+NC*29,K=E+NC*29,C1=K+81,C2,T,N};
static long st0=0;static double LAM=0.5;static double w[N],g[N],m1[N],m2[N];
static bool symPst=true;
struct F{int n;struct{int i;float x;}f[260];};
struct Ev{double y;};
static double KS=500;
static double eval(const Rec&r,bool back,double&dscale,double err){
 // near[s]=guard-attack
 int king[2]={0,0};for(int q=0;q<81;q++){if((r.sq[q]&15)==8)king[r.sq[q]>>4]=q;}
 static thread_local int li[200],ln[2][100];static thread_local double lx[200];int a=0,nn[2]={0,0};static thread_local double nx[2][100];
 double s=0;double near[2]={0,0};
 auto add=[&](int i,double x){li[a]=i;lx[a++]=x;s+=w[i]*x;};
 auto addn=[&](int k,int i,double x){ln[k][nn[k]]=i;nx[k][nn[k]++]=x;near[k]+=w[i]*x;};
 double hs[2]={0,0};
 for(int h=0;h<2;h++)for(int t=1;t<8;t++)if(int c=r.hand[h][t-1]){add(H+t,h?-c:c);hs[h]+=c*HW[t];}
 for(int q=0;q<81;q++){int pc=r.sq[q];if(!pc)continue;int t=pc&15,sd=pc>>4,cl=CLS[t];double sg=sd?-1:1;if(t!=8)add(V+t,sg);
  int o=sd?80-q:q;add(P+cl*81+o,sg);
  for(int k=0;k<2;k++){int kq=k?80-king[k]:king[k],pq=k?80-q:q;int dy=pq/9-kq/9,dx=abs(pq%9-kq%9);if(abs(dy)>3||dx>3||t==8)continue;int z=1+(dy+3)*4+dx;
   addn(k,(k==sd?O:E)+cl*29+z,k==sd?1:-1);}
  if(t==8)addn(sd,K+o,1);}
 add(T,r.side?-1:1);
 double m[2];for(int k=0;k<2;k++){m[k]=w[C1]+w[C2]*hs[k^1]/32;s+=(k?-1:1)*near[k]*m[k];}
 if(back){for(int i=0;i<a;i++)g[li[i]]+=err*lx[i];}
 dscale=0;
 if(back)for(int k=0;k<2;k++){double e=(k?-1:1)*err;for(int i=0;i<nn[k];i++)g[ln[k][i]]+=e*m[k]*nx[k][i];g[C2]+=e*near[k]*hs[k^1]/32;}
 return s;}
int main(int c,char**v){
 double l2=atof(v[2]);int ep=atoi(v[3]);std::vector<Rec> d;for(int i=4;i<c;i++){FILE*f=fopen(v[i],"rb");Rec r;while(fread(&r,sizeof r,1,f)==1)d.push_back(r);fclose(f);}
 size_t nt=d.size()*9/10;/* 検証は最後のファイルの終わり */printf("n %zu\n",d.size());
 for(int t=0;t<16;t++)w[V+t]=IV[t];for(int t=0;t<8;t++)w[H+t]=IH[t];w[C1]=1;w[C2]=0.3;if(getenv("LAM"))LAM=atof(getenv("LAM"));

 auto sb=[](int type,int row,int col)->int{static const int KC[9]={25,30,20,5,0,0,10,30,25};switch(type){case 1:return (6-row)*4+(row==5&&col==2?15:0)+(col==7?(6-row)*6:0);case 3:return row==8?0:5;case 4:return (row<4?4:8-row)*6+(col==0||col==8?-10:0);case 5:return row==7?8:row<7?(row-7)*3:0;case 8:return row>=7?KC[col]+(row==8?5:0):(row-7)*25;}return 0;};
 for(int t=1;t<9;t++)for(int q=0;q<81;q++)w[P+CLS[t]*81+q]=sb(t,q/9,q%9);
 {const int G[4]={0,14,8,0},A[4]={0,45,30,12};for(int t=4;t<16;t++){if(t==6||t==7||t==8||t==13)continue;for(int z=0;z<28;z++){int f=std::max(abs(z/4-3),z%4);w[O+CLS[t]*29+1+z]=G[f];w[E+CLS[t]*29+1+z]=A[f];}}}
 static double w0[N];memcpy(w0,w,sizeof w);
 auto sig=[](double x){return 1/(1+exp(-x));};
 auto target=[&](const Rec&r){return LAM*(r.result+1)/2+(1-LAM)*sig(r.score/KS);};
 auto val=[&]{const double keepL=LAM;struct Rs{double k;~Rs(){LAM=k;}}rs{keepL};LAM=1;double L=0,z;for(size_t i=nt;i<d.size();i++){double p=sig(eval(d[i],false,z,0)/KS),t=target(d[i]);L-=t*log(p+1e-12)+(1-t)*log(1-p+1e-12);}return L/(d.size()-nt);};
 // KS を初めの値に合わせる
 double bK=0,bL=9;for(double k=200;k<=1500;k+=100){double L=0;for(size_t i=0;i<d.size();i+=11){double z;double p=sig(eval(d[i],false,z,0)/k);double t=(d[i].result+1)/2.;L-=t*log(p+1e-12)+(1-t)*log(1-p+1e-12);}if(L<bL*1e9&&(bK==0||L<bL)){bL=L;bK=k;}}KS=bK;printf("K %.0f init val %.5f\n",KS,val());
 // 全部の局面の勾配で Adam。事前分布：大きさの標準偏差 S0、隣どうしの差の標準偏差 S1。1局の局面は互いに似ているので、有効な数は l2 の分だけ少ないとみなす
 const double Neff=nt/l2,S0=getenv("S0")?atof(getenv("S0")):100,S1=getenv("S1")?atof(getenv("S1")):60;
 for(int e=0;e<ep;e++){memset(g,0,sizeof g);
  static double gt[4][N];
  double lr=4.0*pow(0.02,(double)e/ep);
  for(size_t i=e%4;i<nt;i+=4){const Rec&r=d[i];double z;double p=sig(eval(r,false,z,0)/KS);eval(r,true,z,(p-target(r))/KS*4/nt);}
  auto reg=[&](int i,double t,double sd){g[i]+=(w[i]-t)/(sd*sd*Neff);};
  auto dif=[&](int i,int j,double sd){double q=(w[i]-w[j])/(sd*sd*Neff);g[i]+=q;g[j]-=q;};
  for(int i=0;i<P;i++)reg(i,w0[i],100);
  for(int cl=0;cl<=NC;cl++){int b=cl<NC?P+cl*81:K;for(int q=0;q<81;q++){reg(b+q,0,S0);if(q%9<8)dif(b+q,b+q+1,S1);if(q<72)dif(b+q,b+q+9,S1);if(q%9<4&&cl!=6&&cl<9)dif(b+q,b+q/9*9+8-q%9,S1);}}
  for(int k=0;k<2;k++)for(int cl=0;cl<NC;cl++){int b=(k?E:O)+cl*29;for(int z=0;z<28;z++){if(z==12)continue;reg(b+1+z,0,S0);if(z%4<3&&z!=12&&z+1!=12)dif(b+1+z,b+2+z,S1);if(z<24&&z+4!=12&&z!=12)dif(b+1+z,b+5+z,S1);}}
  g[T]=0;g[C1]=0;st0++;
  for(int i=0;i<N;i++){double gr=g[i];m1[i]=.9*m1[i]+.1*gr;m2[i]=.99*m2[i]+.01*gr*gr;w[i]-=lr*(i==C2?0.03:1)*(m1[i]/(1-pow(.9,st0)))/(sqrt(m2[i]/(1-pow(.99,st0)))+1e-12);}
  if(w[C2]<0)w[C2]=0;
  if(e%50==49||e==ep-1){printf("it %d val %.5f c2 %.3f\n",e,val(),w[C2]);fflush(stdout);}}
 // PST の平均を駒の価値へ移す（盤に出現する回数の重みは使わず、単純平均）
 double freq[NC][81]={};for(auto&r:d)for(int q=0;q<81;q++)if(r.sq[q])freq[CLS[r.sq[q]&15]][r.sq[q]>>4?80-q:q]++;
 for(int cl=0;cl<NC;cl++){double a=0,n=0;for(int q=0;q<81;q++){a+=freq[cl][q]*w[P+cl*81+q];n+=freq[cl][q];}a/=n+1;for(int q=0;q<81;q++)w[P+cl*81+q]-=a;for(int t=1;t<16;t++)if(CLS[t]==cl&&t!=8)w[V+t]+=a;}
 double num=0,den=0;for(int t=1;t<8;t++){num+=IV[t]+IH[t];den+=w[V+t]+w[H+t];}double sc=num/den;printf("scale %.3f\n",sc);
 FILE*f=fopen(v[1],"w");auto cl8=[&](double x){x=round(x*sc);return (int)std::max(-127.,std::min(127.,x));};
 auto arr=[&](const char*n,int off,int cnt,int per,bool wide=false){for(int i=0;i<cnt;i++)fprintf(f,"%s%d,%s",i%per?" ":"  ",wide?(int)round(w[off+i]*sc):cl8(w[off+i]),i%per==per-1||i==cnt-1?"\n":"");};
 fprintf(f,"const int16_t PIECE_VALUE[16] = {\n");arr("",V,16,16,true);fprintf(f,"};\nconst int16_t HAND_VALUE[8] = {\n");arr("",H,8,8,true);fprintf(f,"};\n");
 fprintf(f,"const int8_t SQUARE_VALUE[11][81] = {\n");arr("",P,NC*81,9);fprintf(f,"};\nconst int8_t GUARD_VALUE[11][29] = {\n");arr("",O,NC*29,29);fprintf(f,"};\nconst int8_t ATTACK_VALUE[11][29] = {\n");arr("",E,NC*29,29);
 fprintf(f,"};\nconst int8_t KING_VALUE[81] = {\n");arr("",K,81,9);fprintf(f,"};\n// c2 %.4f\nconst int NEAR_SCALE = %d;\nconst int TEMPO = %d;\n",w[C2],(int)round(w[C2]*32),(int)round(w[T]*sc));fclose(f);
}
