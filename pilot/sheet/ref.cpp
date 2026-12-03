// second reference: iterative need-discovery. Each cell is evaluated with a "known values" map; on an unknown need the
// evaluation is abandoned, the need is pushed, and the cell is re-evaluated later. SCCs are found on the needs graph.
#include <algorithm>
#include <climits>
#include <cstring>
#include <iostream>
#include <map>
#include <set>
#include <string>
#include <vector>
using namespace std; typedef __int128 L; typedef long long ll;
enum K{EMP,NUM,TXT,BOO,ERR};
struct V{K k=EMP; ll n=0; string s;};
static V N(L v){V r; if(v<(L)LLONG_MIN||v>(L)LLONG_MAX){r.k=ERR;r.s="#NUM!";}else{r.k=NUM;r.n=(ll)v;}return r;}
static V E(const char*s){V r;r.k=ERR;r.s=s;return r;} static V T(string s){V r;r.k=TXT;r.s=s;return r;} static V B(bool b){V r;r.k=BOO;r.n=b;return r;}
struct Node{char t; string o; V v; vector<Node*> a; int r1,c1,r2,c2;};
struct Tok{char k; string s;};
struct Bad{};
typedef pair<int,int> C;
static bool cellOf(const string&s,C&c){size_t i=0;int col=0;while(i<s.size()&&isupper((unsigned char)s[i])){col=col*26+s[i]-64;i++;} if(i<1||i>2||i==s.size()||s.size()-i>3||s[i]=='0')return false; int r=0;for(;i<s.size();i++){if(!isdigit((unsigned char)s[i]))return false;r=r*10+s[i]-48;} c={r,col};return true;}
static string up(string s){for(auto&c:s)if(c>='a'&&c<='z')c-=32;return s;}
static bool isnum(const string&s){size_t i=s.size()&&s[0]=='-';if(i>=s.size())return false;for(;i<s.size();i++)if(s[i]<'0'||s[i]>'9')return false;return true;}
static V big(const string&s){bool neg=s[0]=='-';L v=0;for(size_t i=neg;i<s.size();i++){v=v*10+(s[i]-48);if(v>((L)1<<70))v=(L)1<<70;}return N(neg?-v:v);}
map<string,pair<int,int>> AR={{"SUM",{1,999}},{"MIN",{1,999}},{"MAX",{1,999}},{"COUNT",{1,999}},{"IF",{2,3}},{"IFERROR",{2,2}},{"AND",{1,999}},{"OR",{1,999}},{"NOT",{1,1}},{"ABS",{1,1}},{"LEN",{1,1}},{"UPPER",{1,1}},{"MID",{3,3}},{"TEXTJOIN",{2,999}}};
struct Par{ vector<Tok> t; size_t p=0;
 Par(const string&s){size_t i=0;while(i<s.size()){char c=s[i];if(c==' '){i++;continue;}
  if(c=='"'){string r;i++;for(;;){if(i>=s.size())throw Bad();if(s[i]=='"'){if(i+1<s.size()&&s[i+1]=='"'){r+='"';i+=2;continue;}i++;break;}r+=s[i++];}t.push_back({'s',r});}
  else if(isdigit((unsigned char)c)){string r;while(i<s.size()&&isdigit((unsigned char)s[i]))r+=s[i++];t.push_back({'n',r});}
  else if(isalpha((unsigned char)c)&&!(c&0x80)){string r;while(i<s.size()&&!(s[i]&0x80)&&isalnum((unsigned char)s[i]))r+=s[i++];t.push_back({'w',r});}
  else {string two=s.substr(i,2);if(two=="<>"||two=="<="||two==">="){t.push_back({'o',two});i+=2;}else if(strchr("=<>&+-*/%^(),:",c)){t.push_back({'o',string(1,c)});i++;}else throw Bad();}}
  t.push_back({'e',""});}
 bool is(const char*o){return t[p].k=='o'&&t[p].s==o;}
 Node*mk(char k,string o,vector<Node*>a){Node*n=new Node();n->t=k;n->o=o;n->a=a;return n;}
 Node*lev(int l){static const vector<vector<string>> ops={{"=","<>","<","<=",">",">="},{"&"},{"+","-"},{"*","/","%"}};
  if(l==4)return sign(); Node*a=lev(l+1);for(;;){bool f=false;for(auto&o:ops[l])if(is(o.c_str())){p++;a=mk('b',o,{a,lev(l+1)});f=true;break;}if(!f)return a;}}
 Node*sign(){if(is("-")||is("+")){string o=t[p++].s;return mk('u',o,{sign()});}Node*a=prim();if(is("^")){p++;return mk('b',"^",{a,sign()});}return a;}
 Node*prim(){Tok k=t[p++];if(k.k=='s'){Node*n=mk('k',"",{});n->v=T(k.s);return n;}if(k.k=='n'){Node*n=mk('k',"",{});n->v=big(k.s);return n;}
  if(k.k=='o'&&k.s=="("){Node*e=lev(0);if(!is(")"))throw Bad();p++;return mk('p',"",{e});}
  if(k.k!='w')throw Bad(); string f=up(k.s);
  if(is("(")){p++;if(!AR.count(f))throw Bad();vector<Node*>a;if(is(")"))p++;else for(;;){
    if(t[p].k=='w'&&t[p+1].k=='o'&&t[p+1].s==":"){C x,y;bool ok=f=="SUM"||f=="MIN"||f=="MAX"||f=="COUNT"||(f=="TEXTJOIN"&&a.size()); if(!ok||!cellOf(t[p].s,x)||t[p+2].k!='w'||!cellOf(t[p+2].s,y))throw Bad();p+=3;Node*n=mk('r',"",{});n->r1=min(x.first,y.first);n->r2=max(x.first,y.first);n->c1=min(x.second,y.second);n->c2=max(x.second,y.second);a.push_back(n);}
    else a.push_back(lev(0)); if(is(")")){p++;break;}if(!is(","))throw Bad();p++;}
   auto q=AR[f];if((int)a.size()<q.first||(int)a.size()>q.second)throw Bad();return mk('f',f,a);}
  if(f=="TRUE"||f=="FALSE"){Node*n=mk('k',"",{});n->v=B(f=="TRUE");return n;}
  C c;if(!cellOf(k.s,c))throw Bad();Node*n=mk('c',"",{});n->r1=c.first;n->c1=c.second;return n;}
};
struct Cell{Node*f=nullptr;V v;}; map<C,Cell> cells; map<C,V> val;
struct Need{C c;};
map<C,int> idx,low; set<C> onstk; vector<C> stk; set<C> selfl; C me;
V get(C c){auto it=cells.find(c);if(it==cells.end())return V();auto j=val.find(c);if(j!=val.end())return j->second;if(idx.count(c)){low[me]=min(low[me],c<me||me<c?idx[c]:idx[c]);if(c==me)selfl.insert(c);return E("#CYCLE!");}throw Need{c};}
string txt(const V&v){if(v.k==EMP)return"";if(v.k==NUM)return to_string(v.n);if(v.k==BOO)return v.n?"TRUE":"FALSE";return v.s;}
V num(const V&v){switch(v.k){case EMP:return N(0);case NUM:case ERR:return v;case BOO:return N(v.n);default:return isnum(v.s)?big(v.s):E("#VALUE!");}}
V truth(const V&v){if(v.k==EMP)return B(0);if(v.k==ERR)return v;if(v.k==TXT)return E("#VALUE!");return B(v.n!=0);}
size_t cps(const string&s){size_t n=0;for(unsigned char c:s)if((c&0xC0)!=0x80)n++;return n;}
V ev(Node*e){
 if(e->t=='k')return e->v; if(e->t=='c')return get({e->r1,e->c1}); if(e->t=='p')return ev(e->a[0]);
 if(e->t=='u'){V v=num(ev(e->a[0]));if(v.k==ERR)return v;return e->o=="-"?N(-(L)v.n):v;}
 if(e->t=='b'){V a=ev(e->a[0]),b=ev(e->a[1]);if(a.k==ERR)return a;if(b.k==ERR)return b;const string&o=e->o;
  if(o=="&")return T(txt(a)+txt(b));
  if(o=="="||o=="<>"||o[0]=='<'||o[0]=='>'){ auto fill=[](V&x,const V&y){if(x.k==EMP){if(y.k==TXT)x=T("");else if(y.k==BOO)x=B(0);else x=N(0);}};fill(a,b);fill(b,a);
   int c; if(a.k!=b.k)c=a.k<b.k?-1:1;else if(a.k==TXT){c=a.s.compare(b.s);c=c<0?-1:c>0;}else c=a.n<b.n?-1:a.n>b.n;
   bool r=o=="="?c==0:o=="<>"?c!=0:o=="<"?c<0:o=="<="?c<=0:o==">"?c>0:c>=0;return B(r);}
  a=num(a);b=num(b);if(a.k==ERR)return a;if(b.k==ERR)return b;L x=a.n,y=b.n;
  if(o=="+")return N(x+y);if(o=="-")return N(x-y);if(o=="*")return N(x*y);
  if(o=="^"){if(y<0)return E("#NUM!");if(y==0)return N(1);if(x==0||x==1)return N(x);if(x==-1)return N(y%2?-1:1);L r=1;for(L i=0;i<y;i++){r*=x;if(r>((L)1<<63)||r<-((L)1<<63))return E("#NUM!");}return N(r);}
  if(y==0)return E("#DIV/0!");L q=x/y,m=x%y;if(m!=0&&((m<0)!=(y<0))){q--;m+=y;}return N(o=="/"?q:m);}
 const string&f=e->o;auto&A=e->a;
 if(f=="IF"){V c=truth(ev(A[0]));if(c.k==ERR)return c;if(c.n)return ev(A[1]);return A.size()>2?ev(A[2]):B(0);}
 if(f=="IFERROR"){V v=ev(A[0]);return v.k==ERR?ev(A[1]):v;}
 if(f=="AND"||f=="OR"){for(auto x:A){V c=truth(ev(x));if(c.k==ERR)return c;if((bool)c.n==(f=="OR"))return c;}return B(f=="AND");}
 if(f=="SUM"||f=="MIN"||f=="MAX"||f=="COUNT"||f=="TEXTJOIN"){vector<pair<V,bool>>vs;for(auto x:A){if(x->t=='r'){for(auto it=cells.lower_bound({x->r1,0});it!=cells.end()&&it->first.first<=x->r2;){if(it->first.second>x->c2){it=cells.lower_bound({it->first.first+1,x->c1});continue;}if(it->first.second<x->c1){it=cells.lower_bound({it->first.first,x->c1});continue;}vs.push_back({get(it->first),true});++it;}}else vs.push_back({ev(x),x->t=='c'});}
  if(f!="COUNT")for(auto&p:vs)if(p.first.k==ERR)return p.first;
  if(f=="TEXTJOIN"){string s;bool first=true;for(size_t i=1;i<vs.size();i++){if(vs[i].first.k==EMP)continue;if(!first)s+=txt(vs[0].first);first=false;s+=txt(vs[i].first);}return T(s);}
  vector<ll>n;for(auto&p:vs){if(p.second){if(p.first.k==NUM)n.push_back(p.first.n);}else{V v=num(p.first);if(v.k==ERR){if(f!="COUNT")return v;}else n.push_back(v.n);}}
  if(f=="COUNT")return N(n.size());if(f=="SUM"){L s=0;for(ll x:n)s+=x;return N(s);}if(n.empty())return N(0);return N(f=="MIN"?*min_element(n.begin(),n.end()):*max_element(n.begin(),n.end()));}
 vector<V>vs;for(auto x:A)vs.push_back(ev(x));for(auto&v:vs)if(v.k==ERR)return v;
 if(f=="NOT"){V c=truth(vs[0]);return c.k==ERR?c:B(!c.n);} if(f=="ABS"){V n=num(vs[0]);return n.k==ERR?n:N(n.n<0?-(L)n.n:(L)n.n);}
 if(f=="LEN")return N(cps(txt(vs[0])));if(f=="UPPER")return T(up(txt(vs[0])));
 V s=num(vs[1]),n=num(vs[2]);if(s.k==ERR)return s;if(n.k==ERR)return n;if(s.n<1||n.n<0)return E("#VALUE!");
 string t=txt(vs[0]),r;ll pos=0;for(size_t i=0;i<t.size();){size_t j=i+1;while(j<t.size()&&((unsigned char)t[j]&0xC0)==0x80)j++;pos++;if(pos>=s.n&&pos-s.n<n.n)r+=t.substr(i,j-i);i=j;}return T(r);}
// Tarjan on the needs graph with an explicit path; a cell is re-run from scratch each time one of its needs gets settled.
void solve(C root){ if(!cells.count(root)||val.count(root))return; vector<C> path; auto open=[&](C c){path.push_back(c);int n=idx.size();idx[c]=low[c]=n;stk.push_back(c);onstk.insert(c);}; open(root);
 while(!path.empty()){ C c=path.back(); me=c; V v;
  try{ Cell&k=cells[c]; v=k.f?ev(k.f):k.v; }catch(Need n){ open(n.c); continue; }
  if(v.k==EMP)v=N(0); path.pop_back(); if(!path.empty())low[path.back()]=min(low[path.back()],low[c]);
  if(low[c]==idx[c]){ size_t i=stk.size();int n=0;do{i--;n++;}while(stk[i]!=c); for(size_t j=i;j<stk.size();j++)val[stk[j]]=(n>1||selfl.count(c))?E("#CYCLE!"):v; stk.resize(i); } } }
string cn(int c){string s;if(c>26)s+=(char)(64+(c-1)/26);s+=(char)(65+(c-1)%26);return s;}
int main(){ios::sync_with_stdio(false);string l;bool dirty=true;string out;while(getline(cin,l)){if(l.empty())continue;
 if(l.compare(0,4,"SET ")==0){dirty=true;size_t sp=l.find(' ',4);string c=l.substr(4,sp==string::npos?string::npos:sp-4),t=sp==string::npos?"":l.substr(sp+1);C k;cellOf(c,k);
  if(t.empty()){cells.erase(k);continue;}Cell x;if(t[0]=='='){try{Par p(t.substr(1));x.f=p.lev(0);if(p.t[p.p].k!='e')throw Bad();}catch(Bad){x.f=nullptr;x.v=E("#SYNTAX!");}}else if(isnum(t))x.v=big(t);else x.v=T(t);cells[k]=x;continue;}
 if(dirty){val.clear();idx.clear();low.clear();selfl.clear();stk.clear();dirty=false;}
 if(l=="DUMP"){vector<C>ks;for(auto&p:cells)ks.push_back(p.first);for(auto&k:ks){solve(k);out+=cn(k.second)+to_string(k.first)+": "+txt(val[k])+"\n";}}
 else{C k;cellOf(l.substr(4),k);solve(k);out+=(cells.count(k)?txt(val[k]):string(""))+"\n";}}
 cout<<out;}
