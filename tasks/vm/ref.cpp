#include <cstdint>
#include <cstdio>
#include <functional>
#include <iostream>
#include <map>
#include <string>
#include <vector>
using namespace std; typedef int64_t i64; typedef uint64_t u64; typedef uint32_t u32; typedef int32_t i32;
struct X{char k;i64 v=0;string n;vector<X> a;};
static string low(string s){for(auto&c:s)if(c>='A'&&c<='Z')c+=32;return s;}
static int regOf(const string&s){string l=low(s);if(l=="sp")return 7;if(l.size()==2&&l[0]=='r'&&l[1]>='0'&&l[1]<='7')return l[1]-'0';return -1;}
struct Cur{string s;size_t p=0;void ws(){while(p<s.size()&&(s[p]==' '||s[p]=='\t'||s[p]=='\r'))p++;}
 char pk(){ws();return p<s.size()?s[p]:0;} bool eat(char c){if(pk()==c){p++;return true;}return false;}
 bool two(const char*t){ws();if(s.compare(p,2,t)==0){p+=2;return true;}return false;}
 string word(){ws();size_t q=p;while(p<s.size()&&(isalnum((unsigned char)s[p])||s[p]=='_'))p++;return s.substr(q,p-q);}
 X lev(int l){if(l==6)return un();X a=lev(l+1);for(;;){char o=0;char c=pk();
   if(l==0&&c=='|')o='|';else if(l==1&&c=='^')o='^';else if(l==2&&c=='&')o='&';else if(l==3){if(two("<<"))o='<';else if(two(">>"))o='>';}else if(l==4&&(c=='+'||c=='-'))o=c;else if(l==5&&(c=='*'||c=='/'||c=='%'))o=c;
   if(!o)return a;if(l!=3)p++;X b=lev(l+1);X r;r.k=o;r.a={a,b};a=r;}}
 X un(){char c=pk();if(c=='-'||c=='~'){p++;X r;r.k=c=='-'?'m':'~';r.a={un()};return r;}if(c=='('){p++;X e=lev(0);eat(')');return e;}
  X r;if(c=='\''){r.k='n';r.v=(unsigned char)s[p+1];p+=3;return r;}if(isdigit((unsigned char)c)){string w=word();r.k='n';if(w.size()>1&&(w[1]=='x'||w[1]=='X'))r.v=(i64)stoull(w.substr(2),nullptr,16);else r.v=(i64)stoull(w);return r;}
  r.k='v';r.n=word();return r;}
};
map<string,i64> addr;map<string,X> cons;
i64 ev(const X&e){switch(e.k){case'n':return e.v;case'v':{auto i=addr.find(e.n);if(i!=addr.end())return i->second;return ev(cons.at(e.n));}case'm':return(i64)(0-(u64)ev(e.a[0]));case'~':return ~ev(e.a[0]);}
 i64 a=ev(e.a[0]),b=ev(e.a[1]);switch(e.k){case'+':return(i64)((u64)a+(u64)b);case'-':return(i64)((u64)a-(u64)b);case'*':return(i64)((u64)a*(u64)b);case'/':return b==-1?(i64)(0-(u64)a):a/b;case'%':return b==-1?0:a%b;case'<':return(i64)((u64)a<<b);case'>':return a>>b;case'&':return a&b;case'|':return a|b;default:return a^b;}}
struct Op{char k;int r;X e;u32 v;};struct In{string o;vector<Op>a;};
unsigned char mem[4096];
struct Flt{int n;};
int main(){vector<In>code;vector<string>pend;vector<u32>inp;size_t pos=0;struct Fx{size_t p;int w;X e;};vector<Fx>fx;string l;
 while(getline(cin,l)){string t;bool q=false;for(size_t i=0;i<l.size();i++){char c=l[i];if(q){if(c=='\\'){t+=c;t+=l[++i];continue;}if(c=='"')q=false;}else if(c=='"')q=true;else if(c=='\''&&i+2<l.size()&&l[i+2]=='\''){t+=l.substr(i,3);i+=2;continue;}else if(c==';')break;t+=c;}
  Cur c{t};for(;;){size_t sv=c.p;string w=c.word();if(!w.empty()&&c.eat(':'))pend.push_back(w);else{c.p=sv;break;}}
  if(!c.pk())continue;auto setl=[&](i64 v){for(auto&n:pend)addr[n]=v;pend.clear();};
  if(c.pk()=='.'){c.p++;string d=low(c.word());
   if(d=="input"){do{bool neg=c.eat('-');u64 v=stoull(c.word());inp.push_back((u32)(neg?0-v:v));}while(c.eat(','));}
   else if(d=="const"){string n=c.word();cons[n]=c.lev(0);}
   else if(d=="word"||d=="byte"){setl(pos);int w=d=="word"?4:1;do{fx.push_back({pos,w,c.lev(0)});pos+=w;}while(c.eat(','));}
   else if(d=="text"){setl(pos);c.eat('"');while(c.s[c.p]!='"'){char ch=c.s[c.p++];if(ch=='\\'){ch=c.s[c.p++];if(ch=='n')ch='\n';}fx.push_back({pos++,1,X{'n',(unsigned char)ch}});}}
   else if(d=="space"){setl(pos);i64 n=ev(c.lev(0));while(n--)fx.push_back({pos++,1,X{'n',0}});}
   else{setl(pos);pos=ev(c.lev(0));}
   continue;}
  setl(code.size());In in;in.o=low(c.word());if(c.pk())do{Op o{};if(c.eat('#')){o.k='#';o.e=c.lev(0);}else if(c.eat('[')){o.k='m';size_t sv=c.p;string w=c.word();o.r=regOf(w);o.e=X{'n',0};if(o.r<0){c.p=sv;o.e=c.lev(0);}else if(c.eat('+'))o.e=c.lev(0);else if(c.eat('-')){X m;m.k='m';m.a={c.lev(0)};o.e=m;}c.eat(']');}
   else{size_t sv=c.p;string w=c.word();o.r=w.empty()?-1:regOf(w);if(o.r>=0)o.k='r';else{c.p=sv;o.k='t';o.e=c.lev(0);}}in.a.push_back(o);}while(c.eat(','));code.push_back(in);}
 for(auto&n:pend)addr[n]=code.size();
 for(auto&f:fx){u32 v=(u32)ev(f.e);for(int i=0;i<f.w;i++)mem[f.p+i]=v>>(8*i);}
 for(auto&i:code)for(auto&o:i.a)if(o.k!='r')o.v=(u32)ev(o.e);
 u32 r[8]={0,0,0,0,0,0,0,4096};bool Z=0,N=0,C=0,V=0;u32 pc=0,h=~0u,last=0;long steps=0;size_t ii=0;string out;string end;u32 n=code.size();
 auto rd=[&](u32 a,int k){if((u64)a+k>4096)throw Flt{3};u32 v=0;for(int i=0;i<k;i++)v|=(u32)mem[a+i]<<(8*i);return v;};auto wr=[&](u32 a,u32 v,int k){if((u64)a+k>4096)throw Flt{3};for(int i=0;i<k;i++)mem[a+i]=v>>(8*i);};
 auto tg=[&](u32 t){if(t>=n)throw Flt{4};return t;};auto zn=[&](u32 w){Z=w==0;N=w>>31;};
 auto utf=[&](u32 c){if(c<0x80)out+=(char)c;else if(c<0x800){out+=(char)(0xC0|c>>6);out+=(char)(0x80|(c&63));}else if(c<0x10000){out+=(char)(0xE0|c>>12);out+=(char)(0x80|(c>>6&63));out+=(char)(0x80|(c&63));}else{out+=(char)(0xF0|c>>18);out+=(char)(0x80|(c>>12&63));out+=(char)(0x80|(c>>6&63));out+=(char)(0x80|(c&63));}};
 for(;;){if(steps>=200000){end="LIMIT";break;}
  try{tg(pc);steps++;last=pc;In&I=code[pc];auto&a=I.a;const string&o=I.o;u32 nx=pc+1;auto val=[&](int i){return a[i].k=='r'?r[a[i].r]:a[i].v;};
   auto ad=[&]{return (a[1].r>=0?r[a[1].r]:0)+a[1].v;};
   if(o=="mov"){r[a[0].r]=val(1);zn(r[a[0].r]);}
   else if(o=="add"||o=="adc"){u32 x=val(0),y=val(1);u64 t=(u64)x+y+(o=="adc"&&C);u32 w=(u32)t;C=t>>32;V=(i32)((x^w)&(y^w))<0;r[a[0].r]=w;zn(w);}
   else if(o=="sub"||o=="sbc"||o=="cmp"){u32 x=val(0),y=val(1);u64 b=(u64)y+(o=="sbc"&&C);u32 w=(u32)(x-b);C=x<b;V=(i32)((x^y)&(x^w))<0;if(o!="cmp")r[a[0].r]=w;zn(w);}
   else if(o=="neg"){u32 x=val(0);C=x!=0;V=x==0x80000000u;r[a[0].r]=0-x;zn(0-x);} else if(o=="not"){r[a[0].r]=~val(0);zn(r[a[0].r]);}
   else if(o=="mul"){r[a[0].r]=val(0)*val(1);zn(r[a[0].r]);} else if(o=="mulh"){r[a[0].r]=(u32)(((i64)(i32)val(0)*(i64)(i32)val(1))>>32);zn(r[a[0].r]);}
   else if(o=="div"||o=="rem"){i32 x=val(0),y=val(1);if(!y)throw Flt{1};if(x==INT32_MIN&&y==-1)throw Flt{2};r[a[0].r]=o=="div"?x/y:x%y;zn(r[a[0].r]);}
   else if(o=="udiv"||o=="urem"){u32 x=val(0),y=val(1);if(!y)throw Flt{1};r[a[0].r]=o=="udiv"?x/y:x%y;zn(r[a[0].r]);}
   else if(o=="and"||o=="tst"){u32 w=val(0)&val(1);if(o=="and")r[a[0].r]=w;zn(w);} else if(o=="or"){r[a[0].r]|=val(1);zn(r[a[0].r]);} else if(o=="xor"){u32 w=val(0)^val(1);r[a[0].r]=w;zn(w);}
   else if(o=="shl"||o=="shr"||o=="sar"||o=="ror"){u32 x=val(0),k=val(1)&31,w=x;if(k){if(o=="shl"){w=x<<k;C=x>>(32-k)&1;}else{C=x>>(k-1)&1;w=o=="shr"?x>>k:o=="sar"?(u32)((i32)x>>k):(x>>k|x<<(32-k));}}r[a[0].r]=w;zn(w);}
   else if(o=="ld"){u32 v=rd(ad(),4);r[a[0].r]=v;} else if(o=="ldb"){r[a[0].r]=rd(ad(),1);} else if(o=="ldbs"){r[a[0].r]=(u32)(i32)(signed char)rd(ad(),1);} else if(o=="st")wr(ad(),r[a[0].r],4); else if(o=="stb")wr(ad(),r[a[0].r],1); else if(o=="lea")r[a[0].r]=ad();
   else if(o=="push"){u32 v=val(0);wr(r[7]-4,v,4);r[7]-=4;} else if(o=="pop"){u32 v=rd(r[7],4);r[7]+=4;r[a[0].r]=v;}
   else if(o=="call"||o=="callr"){u32 t=tg(val(0));wr(r[7]-4,pc+1,4);r[7]-=4;nx=t;} else if(o=="ret"){u32 t=tg(rd(r[7],4));r[7]+=4;nx=t;} else if(o=="jmpr")nx=tg(val(0)); else if(o=="trap")h=val(0);
   else if(o=="out")out+=to_string((i32)val(0))+"\n"; else if(o=="outu")out+=to_string(val(0))+"\n"; else if(o=="outx"){char b[16];snprintf(b,16,"%08x\n",val(0));out+=b;}
   else if(o=="outc"){u32 v=val(0);if(v>0x10FFFF||(v>=0xD800&&v<0xE000))throw Flt{5};utf(v);}
   else if(o=="in"){if(ii<inp.size()){r[a[0].r]=inp[ii++];C=0;}else{r[a[0].r]=0;C=1;}} else if(o=="nop"){} else if(o=="halt"){end="HALT";break;}
   else{bool L=N!=V;bool c=o=="jmp"?true:o=="jz"?Z:o=="jnz"?!Z:o=="jc"||o=="jb"?C:o=="jnc"||o=="jae"?!C:o=="jn"?N:o=="jnn"?!N:o=="jv"?V:o=="jnv"?!V:o=="jlt"?L:o=="jge"?!L:o=="jgt"?!L&&!Z:o=="jle"?L||Z:o=="ja"?!C&&!Z:C||Z;if(c)nx=tg(val(0));}
   pc=nx;
  }catch(Flt f){int k=f.n;if(h!=~0u){u32 t=h;h=~0u;if(t<n){r[0]=k;r[1]=last;pc=t;continue;}k=4;}end="FAULT "+to_string(k)+" at "+to_string(last);break;}}
 if(!out.empty()&&out.back()!='\n')out+='\n';out+=end+"\n";for(int i=0;i<8;i++)out+=(i?" r":"r")+to_string(i)+"="+to_string((i32)r[i]);out+=string("\nflags=")+(Z?'Z':'-')+(N?'N':'-')+(C?'C':'-')+(V?'V':'-')+"\n";fwrite(out.data(),1,out.size(),stdout);}
