#include <cstdint>
#include <cstdio>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>
using namespace std; typedef vector<int> VI;
struct E{const char*n;};vector<uint8_t>B;size_t P=0;
int bit(){if(P>=B.size()*8)throw E{"END"};int v=B[P/8]>>(7-P%8)&1;P++;return v;}
uint32_t bits(int k){if(P+k>B.size()*8)throw E{"END"};uint32_t v=0;while(k--)v=v<<1|bit();return v;}
struct H{int cnt[13]={};VI sy;int used=0;H(){}H(const VI&L){for(int l:L)if(l){cnt[l]++;used++;}for(int l=1;l<13;l++)for(size_t s=0;s<L.size();s++)if(L[s]==l)sy.push_back(s);}
 bool full(){int left=1;for(int l=1;l<13;l++){left=left*2-cnt[l];if(left<0)return false;}return left==0;}
 int get(int mx=12){int code=0,first=0,ix=0;for(int l=1;l<=mx;l++){code|=bit();if(code-first<cnt[l])return sy[ix+code-first];ix+=cnt[l];first+=cnt[l];first<<=1;code<<=1;}throw E{"CODE"};}};
int main(){string t((istreambuf_iterator<char>(cin)),{});string out;try{string h;for(char c:t){if(c==' '||c=='\n')continue;if(!isxdigit((unsigned char)c))throw E{"HEX"};h+=c;}if(h.size()%2)throw E{"HEX"};for(size_t i=0;i<h.size();i+=2)B.push_back(stoi(h.substr(i,2),nullptr,16));
 if(bits(16)!=0x5A4B)throw E{"MAGIC"};int ver=bits(8);if(ver!=1&&ver!=2)throw E{"VERSION"};size_t last=0;VI fl(384,9);for(int i=256;i<384;i++)fl[i]=8;H fixed(fl);
 for(bool fin=false;!fin;){fin=bit();int ty=bits(2);if(ty==3)throw E{"TYPE"};if(ty==0){P=(P+7)/8*8;uint32_t n=bits(16),c=bits(16);if((n^c)!=0xffff)throw E{"LENGTH"};while(n--)out+=(char)bits(8);continue;}
  H lit,dist;if(ty==1)lit=fixed;else{int A=bits(9)+257;if(A>512)throw E{"TABLE"};int D=bits(5)+1;VI L;while((int)L.size()<A+D){int u=bits(4),r=1,v=u;if(u==13){r=3+bits(2);if(L.empty())throw E{"TABLE"};v=L.back();}else if(u==14){r=3+bits(4);v=0;}else if(u==15){r=19+bits(7);v=0;}if((int)L.size()+r>A+D)throw E{"TABLE"};L.insert(L.end(),r,v);}
   lit=H(VI(L.begin(),L.begin()+A));dist=H(VI(L.begin()+A,L.end()));if(!lit.full())throw E{"TABLE"};if(!(dist.used==0||(dist.used==1&&dist.cnt[1]==1))&&!dist.full())throw E{"TABLE"};if(!L[256])throw E{"TABLE"};}
  for(;;){int s=lit.get();if(s<256){out+=(char)s;continue;}if(s==256)break;size_t n;if(s<265)n=s-254;else{int q=(s-265)/4,r=(s-265)%4;if(q>15)throw E{"CODE"};n=11+8*((1u<<q)-1)+((size_t)r<<(q+1))+bits(q+1);}
   int d;if(ty==1)d=bits(5);else{if(!dist.used)throw E{"CODE"};d=dist.get(dist.used==1?1:12);}size_t dd;if(d<4)dd=d+1;else{int q=(d-4)/2,r=(d-4)%2;dd=5+4*((1u<<q)-1)+((size_t)r<<(q+1))+bits(q+1);}if(ver==2&&d==0)dd=last;if(!dd||dd>out.size())throw E{"DISTANCE"};last=dd;while(n--)out+=out[out.size()-dd];}}
 P=(P+7)/8*8;uint32_t ck=bits(32);uint32_t a=1,b=0,f=2166136261u;for(unsigned char x:out){a=(a+x)%65521;b=(b+a*3)%65521;f=(f^x)*16777619u;}uint32_t v=b*65536+a;if(ver==2)v=~v;if(v!=ck)throw E{"SUM"};if(bits(32)!=out.size())throw E{"SIZE"};if(P!=B.size()*8)throw E{"EXTRA"};
 printf("OK %zu %08x\n",out.size(),f);string ln;for(size_t i=0;i<out.size()&&i<200;i++){unsigned char x=out[i];char bf[8];string e;if(x=='\\')e="\\\\";else if(x=='\n')e="\\n";else if(x>=32&&x<127)e=string(1,x);else{snprintf(bf,8,"\\x%02x",x);e=bf;}if(ln.size()+e.size()>64){puts(ln.c_str());ln="";}ln+=e;}if(ln.size())puts(ln.c_str());}
 catch(E e){printf("ERROR %s\n",e.n);}}
