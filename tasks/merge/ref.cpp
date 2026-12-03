#include <algorithm>
#include <cstdio>
#include <iostream>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>
using namespace std; typedef long long ll; typedef pair<int,int> P;
vector<string> tok;
static int cmpb(const string&a,const string&b){int c=a.compare(b);return c;}
struct K{ll c;P p;bool operator<(const K&o)const{if(c!=o.c)return c>o.c;int x=cmpb(tok[p.first],tok[o.p.first]);if(x)return x<0;x=cmpb(tok[p.second],tok[o.p.second]);if(x)return x<0;return p<o.p;}};
vector<string> words(const string&l){vector<string>o;string c;bool st=false;for(char ch:l){if(ch==' '){if(st)o.push_back(c);c=" ";st=true;}else{c+=ch;st=true;}}if(st)o.push_back(c);return o;}
int main(){for(int i=0;i<256;i++)tok.push_back(string(1,(char)i));string l;getline(cin,l);int k=stoi(l.substr(6));vector<string>tr,en,de;int s=0;while(getline(cin,l)){if(s==0&&l=="---"){s=1;continue;}if(s==1&&l=="==="){s=2;continue;}(s==0?tr:s==1?en:de).push_back(l);}
 map<string,ll>C;for(auto&x:tr)for(auto&w:words(x))C[w]++;vector<vector<int>>W;vector<ll>M;for(auto&c:C){vector<int>v;for(unsigned char b:c.first)v.push_back(b);W.push_back(v);M.push_back(c.second);}
 map<P,ll>cnt;map<P,set<int>>wh;for(size_t n=0;n<W.size();n++)for(size_t i=0;i+1<W[n].size();i++){P p{W[n][i],W[n][i+1]};cnt[p]+=M[n];wh[p].insert(n);}
 set<K>S;for(auto&c:cnt)S.insert({c.second,c.first});map<P,int>rank;string out;
 for(int q=0;q<k&&!S.empty();q++){K t=*S.begin();if(t.c<2)break;P p=t.p;int n=tok.size();tok.push_back(tok[p.first]+tok[p.second]);rank[p]=n;out+=to_string(n)+" "+to_string(p.first)+" "+to_string(p.second)+" "+to_string(t.c)+"\n";map<P,ll>d;auto ws=wh[p];
  for(int x:ws){auto&w=W[x];for(size_t i=0;i+1<w.size();i++)d[{w[i],w[i+1]}]-=M[x];vector<int>o;for(size_t i=0;i<w.size();){if(i+1<w.size()&&w[i]==p.first&&w[i+1]==p.second){o.push_back(n);i+=2;}else o.push_back(w[i++]);}w=o;for(size_t i=0;i+1<w.size();i++){P r{w[i],w[i+1]};d[r]+=M[x];wh[r].insert(x);}}
  for(auto&e:d){if(!e.second)continue;ll o=cnt[e.first];if(o>0)S.erase({o,e.first});o+=e.second;cnt[e.first]=o;if(o>0)S.insert({o,e.first});}}
 unordered_map<string,string>memo;auto enc=[&](const string&w)->const string&{auto it=memo.find(w);if(it!=memo.end())return it->second;vector<int>v;for(unsigned char b:w)v.push_back(b);int N=v.size();vector<int>nx(N),pv(N);set<pair<int,int>>h;auto rk=[&](int i){if(i<0||i>=N||nx[i]>=N)return -1;auto r=rank.find({v[i],v[nx[i]]});return r==rank.end()?-1:r->second;};for(int i=0;i<N;i++){nx[i]=i+1;pv[i]=i-1;}vector<int>cr(N,-1);auto upd=[&](int i){if(i<0||i>=N)return;if(cr[i]>=0)h.erase({cr[i],i});cr[i]=rk(i);if(cr[i]>=0)h.insert({cr[i],i});};for(int i=0;i<N;i++)upd(i);
  while(!h.empty()){auto[r,i]=*h.begin();int j=nx[i];if(cr[j]>=0){h.erase({cr[j],j});cr[j]=-1;}v[i]=r;nx[i]=nx[j];if(nx[j]<N)pv[nx[j]]=i;v[j]=-1;upd(i);upd(pv[i]);}
  string o;for(int i=0;i<N;i=nx[i])o+=" "+to_string(v[i]);return memo[w]=o;};
 for(auto&x:en){string o;for(auto&w:words(x))o+=enc(w);out+=(o.empty()?o:o.substr(1))+"\n";}
 for(auto&x:de){string b;bool bad=false;size_t i=0;while(i<x.size()){size_t j=x.find(' ',i);if(j==string::npos)j=x.size();string f=x.substr(i,j-i);i=j+1;if(f.empty())continue;bool dg=f.size()<9;for(char c:f)if(!isdigit((unsigned char)c))dg=false;if(!dg||stoul(f)>=tok.size()){bad=true;break;}b+=tok[stoul(f)];}if(bad){out+="BAD\n";continue;}
  for(size_t p=0;p<b.size();){unsigned char c=b[p];auto at=[&](size_t q)->int{return q<b.size()?(unsigned char)b[q]:-1;};int n=0,lo=0x80,hi=0xBF;if(c<0x80){if(c=='\n')out+="\\n";else if(c=='\r')out+="\\r";else if(c=='\t')out+="\\t";else out+=(char)c;p++;continue;}if(c>=0xC2&&c<=0xDF)n=1;else if(c>=0xE0&&c<=0xEF){n=2;if(c==0xE0)lo=0xA0;if(c==0xED)hi=0x9F;}else if(c>=0xF0&&c<=0xF4){n=3;if(c==0xF0)lo=0x90;if(c==0xF4)hi=0x8F;}size_t q=p+1;int got=0;for(;got<n;got++){int d=at(q);if(d<(got?0x80:lo)||d>(got?0xBF:hi))break;q++;}if(n&&got==n)out+=b.substr(p,q-p);else out+="\xEF\xBF\xBD";p=q;}out+="\n";}
 fwrite(out.data(),1,out.size(),stdout);}
