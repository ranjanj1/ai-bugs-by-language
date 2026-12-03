#include <cstdio>
#include <iostream>
#include <list>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>
#include <sstream>
#include <algorithm>
using namespace std; typedef long long ll;
struct O{ll id;string tr;int s;string ty;ll p,sh,hid,peak;};
struct Lv{list<O> q;ll shown=0;};
map<ll,Lv> bk[2]; // bids keyed by -price so begin() is best
unordered_map<ll,pair<int,list<O>::iterator>> R; string out;
ll key(int s,ll p){return s==0?-p:p;}
void P(initializer_list<string> l){bool f=true;for(auto&x:l){if(!f)out+=' ';out+=x;f=false;}out+='\n';}
#define S(x) to_string(x)
void rem(list<O>::iterator it){int s=it->s;auto l=bk[s].find(key(s,it->p));l->second.shown-=it->sh;R.erase(it->id);l->second.q.erase(it);if(l->second.q.empty())bk[s].erase(l);}
void inc(ll id,string tr,int s,string ty,ll price,ll q,ll peak){int t=1-s;
 auto cross=[&](ll k){ll p=t==0?-k:k;return ty=="MKT"||(s==0?p<=price:p>=price);};
 if(ty=="POST"&&!bk[t].empty()&&cross(bk[t].begin()->first)){P({"K",S(id)});return;}
 if(ty=="FOK"){ll a=0;for(auto&l:bk[t]){if(!cross(l.first)||a>=q)break;for(auto&o:l.second.q)if(o.tr!=tr){a+=o.sh+o.hid;if(a>=q)break;}}if(a<q){P({"K",S(id)});return;}}
 while(q>0&&!bk[t].empty()&&cross(bk[t].begin()->first)){Lv&L=bk[t].begin()->second;auto o=L.q.begin();
  if(o->tr==tr){P({"X",S(o->id),S(o->sh+o->hid)});rem(o);continue;}
  ll k=min(q,o->sh);P({"T",S(id),S(o->id),S(o->p),S(k)});q-=k;o->sh-=k;L.shown-=k;
  if(o->sh==0){if(o->hid==0)rem(o);else{o->sh=min(o->peak,o->hid);o->hid-=o->sh;L.shown+=o->sh;L.q.splice(L.q.end(),L.q,o);}}}
 if(q==0)return; if(ty=="MKT"||ty=="IOC"){P({"D",S(id),S(q)});return;}
 ll sh=ty=="ICE"?min(peak,q):q;Lv&L=bk[s][key(s,price)];L.q.push_back({id,tr,s,ty,price,sh,q-sh,peak});L.shown+=sh;R[id]={s,prev(L.q.end())};P({"R",S(id),S(q)});}
int main(){ios::sync_with_stdio(false);string l;getline(cin,l);int n=stoi(l);while(n--){getline(cin,l);istringstream f(l);string c;f>>c;
 if(c=="NEW"){ll id,p,q,k=0;string tr,s,ty;f>>id>>tr>>s>>ty>>p>>q>>k;if(R.count(id))P({"E",S(id)});else inc(id,tr,s=="S",ty,p,q,k);}
 else if(c=="CXL"){ll id;f>>id;auto r=R.find(id);if(r==R.end())P({"E",S(id)});else{auto o=r->second.second;P({"C",S(id),S(o->sh+o->hid)});rem(o);}}
 else if(c=="MOD"){ll id,p,q;f>>id>>p>>q;auto r=R.find(id);if(r==R.end()){P({"E",S(id)});continue;}auto o=r->second.second;ll cur=o->sh+o->hid;
  if(p==o->p&&q<=cur){ll cut=cur-q,h=min(cut,o->hid);o->hid-=h;o->sh-=cut-h;bk[o->s][key(o->s,p)].shown-=cut-h;P({"M",S(id),S(q)});}
  else{O x=*o;rem(o);inc(x.id,x.tr,x.s,x.ty,p,q,min(x.peak,q));}}
 else{int k;f>>k;out+="TOP";for(int s=0;s<2;s++){int i=0;for(auto&L:bk[s]){if(i++==k)break;out+=" "+S(s==0?-L.first:L.first)+":"+S(L.second.shown)+":"+S(L.second.q.size());}if(!s)out+=" |";}out+='\n';}}
 fputs(out.c_str(),stdout);}
