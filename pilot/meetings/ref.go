package main

import ("bufio";"fmt";"os";"sort";"strconv";"strings";"time")

// independent approach: Go time.Time in UTC used as a plain calendar; transitions listed for 1985-2070 as a sorted table
type tr struct{ at int64; off int }
type zone struct{ t []tr; first int }
type meet struct{ id string; z *zone; d time.Time; min int; dur int; rule string; count int; until time.Time; hasU bool; ex map[string]bool }
type occ struct{ u,e int64; id string; z *zone }
func atoi(s string) int { v,_:=strconv.Atoi(s); return v }
func off(s string) int { v:=atoi(s[1:3])*60+atoi(s[4:6]); if s[0]=='-'{return -v}; return v }
func wdate(y int, spec string) (time.Time,int) {
 p:=strings.Split(spec,"/"); q:=strings.Split(p[0],".")
 m,w,d:=atoi(q[0]),atoi(q[1]),atoi(q[2]); hh:=atoi(p[1][:2])*60+atoi(p[1][3:])
 var c []time.Time
 for t:=time.Date(y,time.Month(m),1,0,0,0,0,time.UTC); int(t.Month())==m; t=t.AddDate(0,0,1){ if int(t.Weekday())==d {c=append(c,t)} }
 if w==5 {return c[len(c)-1],hh}
 return c[w-1],hh
}
func mk(f []string) *zone {
 z:=&zone{}
 if f[0]=="FIXED" {z.first=off(f[2]);return z}
 s,d:=off(f[2]),off(f[3]); z.first=s
 for y:=1980;y<2075;y++ {
  a,h:=wdate(y,f[4]); z.t=append(z.t,tr{a.Unix()/60+int64(h-s),d})
  b,h2:=wdate(y,f[5]); z.t=append(z.t,tr{b.Unix()/60+int64(h2-d),s})
 }
 sort.Slice(z.t,func(i,j int)bool{return z.t[i].at<z.t[j].at})
 return z
}
func (z *zone) at(u int64) int { i:=sort.Search(len(z.t),func(i int)bool{return z.t[i].at>u}); if i==0{return z.first}; return z.t[i-1].off }
func (z *zone) utc(l int64) int64 {
 // scan a window of candidate instants for the first matching one
 best:=int64(0);ok:=false
 cands:=map[int]bool{z.first:true}; for _,t:=range z.t {cands[t.off]=true}
 mn:=1<<30
 for o:=range cands { if o<mn {mn=o}; u:=l-int64(o); if z.at(u)==o && (!ok||u<best){best=u;ok=true} }
 if ok {return best}
 return l-int64(mn)
}
var dn=map[string]int{"MO":1,"TU":2,"WE":3,"TH":4,"FR":5,"SA":6,"SU":0}
func pd(s string) time.Time { t,_:=time.Parse("2006-01-02",s); return t }
func fits(m *meet, d time.Time) bool {
 r:=strings.Split(m.rule,"/"); k:=atoi(r[1])
 switch r[0] {
 case "D": return int(d.Sub(m.d).Hours()/24+0.5)%k==0
 case "W":
  mon:=func(t time.Time) time.Time { return t.AddDate(0,0,-((int(t.Weekday())+6)%7)) }
  wk:=int(mon(d).Sub(mon(m.d)).Hours()/24+0.5)/7
  if wk%k!=0 {return false}
  for _,x:=range strings.Split(r[2],",") { if dn[x]==int(d.Weekday()) {return true} }
  return false
 }
 mm:=(d.Year()-m.d.Year())*12+int(d.Month())-int(m.d.Month())
 if mm%k!=0 {return false}
 if r[0]=="M" {return d.Day()==atoi(r[2])}
 n:=len(r[2]); w:=atoi(r[2][:n-2]); if dn[r[2][n-2:]]!=int(d.Weekday()) {return false}
 if w>0 {return (d.Day()-1)/7+1==w}
 last:=time.Date(d.Year(),d.Month()+1,0,0,0,0,0,time.UTC).Day()
 return (last-d.Day())/7+1== -w
}
func (m *meet) occs(a,b int64) []occ {
 var r []occ; n:=0
 for d:=m.d;;d=d.AddDate(0,0,1) {
  if d.Unix()/60-3000>b {return r}
  if m.hasU && d.After(m.until) {return r}
  if !fits(m,d) {continue}
  n++
  if m.count>0 && n>m.count {return r}
  if m.ex[d.Format("2006-01-02")] {continue}
  u:=m.z.utc(d.Unix()/60+int64(m.min)); e:=u+int64(m.dur)
  if u<b && e>a { r=append(r,occ{u,e,m.id,m.z}) }
 }
}
func f(u int64) string { return time.Unix(u*60,0).UTC().Format("2006-01-02T15:04") }
func fo(o int) string { s:="+"; if o<0 {s="-";o=-o}; return fmt.Sprintf("%s%02d:%02d",s,o/60,o%60) }
func main(){
 sc:=bufio.NewScanner(os.Stdin); sc.Buffer(make([]byte,1<<20),1<<20)
 zs:=map[string]*zone{}; var ms []*meet
 w:=bufio.NewWriter(os.Stdout); defer w.Flush()
 for sc.Scan(){
  q:=strings.Fields(sc.Text()); if len(q)==0{continue}
  switch q[0]{
  case "FIXED","ZONE": zs[q[1]]=mk(q)
  case "MEET":
   m:=&meet{id:q[1],z:zs[q[2]],d:pd(q[3]),min:atoi(q[4][:2])*60+atoi(q[4][3:]),dur:atoi(q[5]),rule:q[6],ex:map[string]bool{}}
   for i:=7;i<len(q);i+=2 { switch q[i]{ case "COUNT":m.count=atoi(q[i+1]); case "UNTIL":m.until=pd(q[i+1]);m.hasU=true; default: for _,x:=range strings.Split(q[i+1],",") {m.ex[x]=true} } }
   ms=append(ms,m)
  default:
   t1,_:=time.Parse("2006-01-02T15:04",q[1]); t2,_:=time.Parse("2006-01-02T15:04",q[2]); a,b:=t1.Unix()/60,t2.Unix()/60
   var L []occ
   for _,m:=range ms {L=append(L,m.occs(a,b)...)}
   sort.SliceStable(L,func(i,j int)bool{ if L[i].u!=L[j].u {return L[i].u<L[j].u}; return L[i].id<L[j].id})
   if q[0]=="RANGE" {
    if len(L)==0 {fmt.Fprintln(w,"NONE")}
    for _,x:=range L { o1,o2:=x.z.at(x.u),x.z.at(x.e); fmt.Fprintf(w,"%s %sZ %sZ %s%s %s%s\n",x.id,f(x.u),f(x.e),f(x.u+int64(o1)),fo(o1),f(x.e+int64(o2)),fo(o2)) }
   } else {
    c:=0
    for i:=range L { for j:=i+1;j<len(L);j++ { if L[i].u<L[j].e && L[j].u<L[i].e {c++} } }
    fmt.Fprintln(w,c)
   }
  }
 }
}
