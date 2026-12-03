#include <algorithm>
#include <cstdio>
#include <iostream>
#include <queue>
#include <set>
#include <sstream>
#include <string>
#include <tuple>
#include <unordered_set>
#include <vector>
using namespace std; typedef long long ll; typedef tuple<ll,ll,int,int> S; // time,toll,roads,town
struct R{int to;ll m,c;int o1,o2,s1,s2;ll ms;};vector<vector<R>> g;
static bool inr(int d,int a,int b){return a==b||(a<b?(a<=d&&d<b):(d>=a||d<b));}
// second reference: earliest arrival by minute-of-day table when the road has rules (scan every minute of the next day)
ll arr(ll t,const R&r){if(r.o1<0&&r.s1<0)return t+r.m;ll best=-1;for(int w=0;w<1440;w++){if(best>=0&&t+w>=best)break;int d=(t+w)%1440;if(r.o1>=0&&!inr(d,r.o1,r.o2))continue;ll v=t+w+(r.s1>=0&&inr(d,r.s1,r.s2)?r.ms:r.m);if(best<0||v<best)best=v;}return best;}
int main(){ios::sync_with_stdio(false);string l;getline(cin,l);int N,M,Q;{istringstream f(l);f>>N>>M>>Q;}g.resize(N+1);while(M--){getline(cin,l);istringstream f(l);string x;int a;R r;r.o1=r.s1=-1;bool one=false;f>>x>>a>>r.to>>r.m>>r.c;r.ms=0;while(f>>x){if(x=="OPEN")f>>r.o1>>r.o2;else if(x=="SLOW"){ll p;f>>r.s1>>r.s2>>p;r.ms=(r.m*(100+p)+99)/100;}else one=true;}g[a].push_back(r);if(!one){R q=r;q.to=a;g[r.to].push_back(q);}}
 while(Q--){getline(cin,l);istringstream f(l);string x;int s,d,k;ll st,b;f>>x>>s>>d>>st>>b>>k;unordered_set<int>av;f>>x;int v;while(f>>v)av.insert(v);if(av.count(s)||av.count(d)){puts("NO");continue;}
  if(k<0){vector<ll>D(N+1,-1);priority_queue<pair<ll,int>,vector<pair<ll,int>>,greater<>>h;h.push({st,s});D[s]=st;ll ans=-1;while(!h.empty()){auto[t,u]=h.top();h.pop();if(t>D[u])continue;if(u==d){ans=t;break;}for(auto&r:g[u]){if(av.count(r.to))continue;ll y=arr(t,r);if(y>=0&&(D[r.to]<0||y<D[r.to])){D[r.to]=y;h.push({y,r.to});}}}if(ans<0)puts("NO");else printf("%lld\n",ans);}
  else{// label setting in (time,toll,roads) order with dominance on toll and roads
   vector<vector<pair<ll,int>>>F(N+1);priority_queue<S,vector<S>,greater<>>h;h.push({st,0,0,s});bool ok=false;while(!h.empty()){auto[t,c,n,u]=h.top();h.pop();bool dom=false;for(auto&p:F[u])if(p.first<=c&&p.second<=n){dom=true;break;}if(dom)continue;F[u].push_back({c,n});if(u==d){printf("%lld %lld %d\n",t,c,n);ok=true;break;}if(n==k)continue;for(auto&r:g[u]){if(av.count(r.to))continue;if(b>=0&&c+r.c>b)continue;ll y=arr(t,r);if(y>=0)h.push({y,c+r.c,n+1,r.to});}}if(!ok)puts("NO");}}}
