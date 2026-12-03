// second reference: brute force by assigning jokers greedily per hand kind from rank/suit counts of all 7 cards (no 5-subsets)
#include <algorithm>
#include <array>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>
using namespace std; typedef long long ll;
const string R="23456789TJQKA";const char*KN[]={"","HIGH","PAIR","TWOPAIR","THREE","STRAIGHT","FLUSH","FULL","FOUR","STRAIGHTFLUSH","FIVE"};
typedef pair<int,vector<int>> V;
V best(const vector<string>&cs){int J=0,c[13]={},sc[4][13]={};for(auto&s:cs){if(s=="*")J++;else{int r=R.find(s[0]),u=string("cdhs").find(s[1]);c[r]++;sc[u][r]++;}}
 for(int r=12;r>=0;r--)if(c[r]+J>=5)return{10,vector<int>(5,r)};
 auto run=[&](int hi,auto has){int m=0;vector<int>v;for(int i=0;i<5;i++){int r=hi-i>=0?hi-i:12;v.push_back(r);if(!has(r))m++;}return make_pair(m<=J,v);};
 for(int hi=12;hi>=3;hi--)for(int u=0;u<4;u++){auto x=run(hi,[&](int r){return sc[u][r]>0;});if(x.first)return{9,x.second};}
 // four: kicker from real cards of other ranks or a spare joker (any rank)
 for(int r=12;r>=0;r--)if(c[r]+J>=4){int use=max(0,4-c[r]);int k=-1;if(J-use>0){k=r==12?11:12;}else for(int q=12;q>=0;q--)if(q!=r&&c[q]){k=q;break;}if(k>=0)return{8,{r,r,r,r,k}};}
 for(int a=12;a>=0;a--)for(int b=12;b>=0;b--)if(a!=b&&max(0,3-c[a])+max(0,2-c[b])<=J)return{7,{a,a,a,b,b}};
 V fl{0,{}};for(int u=0;u<4;u++){vector<int>v;for(int r=12;r>=0;r--)for(int k=0;k<sc[u][r];k++)v.push_back(r);if((int)v.size()+J>=5){for(int k=0;k<J;k++)v.insert(v.begin(),12);sort(v.rbegin(),v.rend());v.resize(5);fl=max(fl,V{6,v});}}
 if(fl.first)return fl;
 for(int hi=12;hi>=3;hi--){auto x=run(hi,[&](int r){return c[r]>0;});if(x.first)return{5,x.second};}
 for(int r=12;r>=0;r--)if(c[r]+J>=3){vector<int>v(3,r);int j=J-max(0,3-c[r]);for(int q=12;q>=0&&v.size()<5;q--)if(q!=r&&(c[q]||j>0)){if(!c[q])j--;v.push_back(q);}return{4,v};}
 {V b{0,{}};for(int x=12;x>=0;x--)for(int y=x-1;y>=0;y--){int j=J-max(0,2-c[x])-max(0,2-c[y]);if(j<0)continue;for(int q=12;q>=0;q--)if(q!=x&&q!=y&&(c[q]||j>0)){b=max(b,V{3,{x,x,y,y,q}});break;}}if(b.first)return b;}
 for(int r=12;r>=0;r--)if(c[r]+J>=2){vector<int>v(2,r);int j=J-max(0,2-c[r]);for(int q=12;q>=0&&v.size()<5;q--)if(q!=r&&(c[q]||j>0)){if(!c[q])j--;v.push_back(q);}return{2,v};}
 vector<int>v;for(int r=12;r>=0&&v.size()<5;r--)if(c[r])v.push_back(r);return{1,v};}
int main(){string l;vector<vector<string>>B(1);while(getline(cin,l)){if(l.empty())B.push_back({});else B.back().push_back(l);}while(B.size()&&B.back().empty())B.pop_back();
 for(size_t h=0;h<B.size();h++){if(h)cout<<"\n";vector<string>bd;{istringstream f(B[h][0]);string x;f>>x;while(f>>x)bd.push_back(x);}
  struct P{string n;ll c;bool in;V v;ll w=0;};vector<P>p;for(size_t i=1;i<B[h].size();i++){istringstream f(B[h][i]);P q;string s;f>>q.n>>q.c>>s;q.in=s=="IN";if(q.in){auto cs=bd;while(f>>s)cs.push_back(s);q.v=best(cs);}p.push_back(q);}
  vector<int>in;set<ll>lv;for(size_t i=0;i<p.size();i++)if(p[i].in){in.push_back(i);lv.insert(p[i].c);}
  string pots;ll pr=0;size_t k=0;for(ll a:lv){k++;ll amt=0;for(auto&q:p){ll t=k==lv.size()?q.c:min(q.c,a);amt+=max(0LL,t-pr);}pr=a;vector<int>w;for(int i:in)if(p[i].c>=a){if(w.empty()||p[w[0]].v<p[i].v)w={i};else if(p[w[0]].v==p[i].v)w.push_back(i);}
   for(size_t j=0;j<w.size();j++)p[w[j]].w+=amt/(ll)w.size()+((ll)j<amt%(ll)w.size());if(amt){pots+=" "+to_string(amt)+":";for(size_t j=0;j<w.size();j++)pots+=(j?"+":"")+p[w[j]].n;}}
  for(int i:in){if(in.size()==1)cout<<p[i].n<<" - - "<<p[i].w<<"\n";else{cout<<p[i].n<<" "<<KN[p[i].v.first]<<" ";for(int r:p[i].v.second)cout<<R[r];cout<<" "<<p[i].w<<"\n";}}
  cout<<"POTS"<<pots<<"\n";}}
