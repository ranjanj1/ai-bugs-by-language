#include <algorithm>
#include <cstdio>
#include <iostream>
#include <set>
#include <sstream>
#include <string>
#include <tuple>
#include <unordered_map>
#include <vector>
using namespace std; typedef long long ll;
// second reference: ordered sets keyed by current values; entries re-inserted when they fade
struct E{string k;ll s,x,c,l,b;bool p;ll o;};ll W;
typedef tuple<ll,ll,ll> K;
int main(){ios::sync_with_stdio(false);string ln;getline(cin,ln);ll N,C;{istringstream f(ln);f>>N>>C>>W;}vector<E*> byo(1,nullptr);unordered_map<string,E*>M;set<K>ev;set<pair<ll,ll>>ex,fd;ll tot=0,h=0,m=0,de=0,xp=0,pn=0;string out;
 auto in=[&](E*e){if(!e->p)ev.insert({e->c,e->l,e->o});if(e->x>=0)ex.insert({e->x,e->o});if(e->c>0)fd.insert({e->b+W,e->o});};
 auto rm=[&](E*e){if(!e->p)ev.erase({e->c,e->l,e->o});if(e->x>=0)ex.erase({e->x,e->o});fd.erase({e->b+W,e->o});};
 auto fade=[&](E*e,ll t){ll k=(t-e->b)/W;if(k>0){e->c=k>62?0:e->c>>k;e->b+=k*W;}};
 auto kill=[&](E*e){rm(e);M.erase(e->k);tot-=e->s;pn-=e->p;byo[e->o]=nullptr;delete e;};
 for(ll q=0;q<N;q++){getline(cin,ln);istringstream f(ln);ll t;string c;f>>t>>c;while(!ex.empty()&&ex.begin()->first<=t){kill(byo[ex.begin()->second]);xp++;}while(!fd.empty()&&fd.begin()->first<=t){E*e=byo[fd.begin()->second];rm(e);fade(e,t);in(e);}
  if(c=="STAT"){out+=to_string(M.size())+" "+to_string(tot)+" "+to_string(pn)+" "+to_string(h)+" "+to_string(m)+" "+to_string(de)+" "+to_string(xp)+"\n";continue;}
  if(c=="DUMP"){int n;f>>n;out+="DUMP";for(auto&k:ev){if(n--<=0)break;out+=" "+byo[get<2>(k)]->k+":"+to_string(get<0>(k));}out+="\n";continue;}
  string k;f>>k;auto it=M.find(k);E*e=it==M.end()?nullptr:it->second;
  if(c=="SET"){ll s,x=-1;f>>s;if(f>>x)x+=t;else x=-1;ll need=tot-(e?e->s:0)+s-C;vector<E*>v;for(auto j=ev.begin();need>0&&j!=ev.end();++j){E*a=byo[get<2>(*j)];if(a==e)continue;v.push_back(a);need-=a->s;}if(need>0){out+="REJECT\n";continue;}out+="OK";for(E*a:v){out+=" "+a->k;kill(a);de++;}out+="\n";if(e){rm(e);fade(e,t);tot+=s-e->s;e->s=s;e->x=x;e->c++;e->l=t;}else{e=new E{k,s,x,1,t,t,false,(ll)byo.size()};byo.push_back(e);M[k]=e;tot+=s;}in(e);continue;}
  if(!e){if(c=="GET")m++;out+="MISS\n";continue;}
  if(c=="GET"){h++;rm(e);fade(e,t);e->c++;e->l=t;in(e);out+="HIT "+to_string(e->s)+"\n";continue;}
  if(c=="TOUCH"){ll x;f>>x;rm(e);e->x=x?t+x:-1;in(e);}else if(c=="DEL")kill(e);else if(c=="PIN"){if(!e->p){rm(e);e->p=true;pn++;in(e);}}else if(c=="UNPIN"){if(e->p){rm(e);e->p=false;pn--;fade(e,t);in(e);}}else{string n;f>>n;if(n!=k){auto j=M.find(n);if(j!=M.end())kill(j->second);M.erase(k);e->k=n;M[n]=e;}}
  out+="OK\n";}
 fputs(out.c_str(),stdout);}
