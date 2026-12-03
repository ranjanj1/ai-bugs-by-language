package main
import ("bufio";"fmt";"math/big";"os";"sort";"strconv";"strings";"time")
func at(s string) int { v,_:=strconv.Atoi(s); return v }
func pd(s string) int { t,_:=time.Parse("2006-01-02",s); return int(t.Sub(time.Date(1970,1,5,0,0,0,0,time.UTC)).Hours()/24) }
func hm(s string) int { return at(s[:2])*60+at(s[3:]) }
type rate struct{ d,c int }
type sh struct { s,e,br int; rg [][2]int }
func main(){
 sc:=bufio.NewScanner(os.Stdin); sc.Buffer(make([]byte,1<<20),1<<20)
 R:=1; rates:=map[string][]rate{}; hol:=map[int]bool{}; type raw struct{ n string; a,s,e,br int; rg [][2]int }; var L []raw
 for sc.Scan() { f:=strings.Fields(sc.Text()); if len(f)==0 {continue}
  switch f[0] { case "RATE": d:= -1<<40; if len(f)>3 {d=pd(f[4])}; rates[f[1]]=append(rates[f[1]],rate{d,at(strings.Replace(f[2],".","",1))})
  case "HOLIDAY": hol[pd(f[1])]=true
  case "ROUND": R=at(f[1])
  case "SHIFT": x:=raw{n:f[1],a:pd(f[2])*1440,s:hm(f[3]),e:hm(f[4])}; if x.e<=x.s {x.e+=1440}; for i:=5;i<len(f);i+=2 { if f[i]=="BREAK" {x.br+=at(f[i+1])} else { p:=strings.Split(f[i+1],"-"); x.rg=append(x.rg,[2]int{hm(p[0]),hm(p[1])}) } }; L=append(L,x) } }
 var order []string; seen:=map[string]bool{}; by:=map[string][]sh{}
 for _,x:=range L { if !seen[x.n] { seen[x.n]=true; order=append(order,x.n) }
  s:=(x.s+R-1)/R*R; e:=x.e/R*R; if e<=s {continue}; q:=sh{s:x.a+s,e:x.a+e,br:x.br}
  for _,g:=range x.rg { b:=g[1]; if b<=g[0] {b+=1440}; for d:=0;d<2;d++ { lo,hi:=max(q.s,x.a+d*1440+g[0]),min(q.e,x.a+d*1440+b); if lo<hi {q.rg=append(q.rg,[2]int{lo,hi})} } }
  by[x.n]=append(by[x.n],q) }
 tm:=0; tp:=new(big.Int)
 for _,n:=range order { v:=by[n]; sort.SliceStable(v,func(i,j int)bool{return v[i].s<v[j].s}); var m []sh
  for _,x:=range v { if len(m)>0&&x.s<=m[len(m)-1].e { l:=&m[len(m)-1]; l.e=max(l.e,x.e); l.br+=x.br; l.rg=append(l.rg,x.rg...) } else { m=append(m,x) } }
  rt:=rates[n]; sort.SliceStable(rt,func(i,j int)bool{return rt[i].d<rt[j].d})
  wk:=map[int]int{}; pay:=new(big.Int); var c [6]int
  for _,x:=range m {
   type mn struct { t,p int; night bool; ty int; dead bool }; var w []mn
   for t:=x.s;t<x.e;t++ { in:=false; for _,g:=range x.rg { if t>=g[0]&&t<g[1] {in=true} }; if in {continue}
    d:=t/1440; h:=t%1440; if h<0 {h+=1440;d--}; z:=mn{t:t}; if hol[d] { z.p=125;z.ty=2 } else if ((d%7)+7)%7==6 { z.p=50;z.ty=1 }
    if h>=23*60||h<6*60 { z.night=true; if h<4*60&&x.s<t-h { z.p+=40 } else { z.p+=25 } }; w=append(w,z) }
   take:=func(k int) { // remove one at a time from each supplement class, lowest first, latest first
    cl:=map[int]bool{}; for _,z:=range w {cl[z.p]=true}; var ps []int; for p:=range cl {ps=append(ps,p)}; sort.Ints(ps)
    for _,p:=range ps { for i:=len(w)-1;i>=0&&k>0;i-- { if w[i].p==p { w[i].dead=true; k-- } } }
    var y []mn; for _,z:=range w { if !z.dead {y=append(y,z)} }; w=y }
   take(x.br); W:=len(w); b:=x.e-x.s-W; k:=0
   if W>540&&b<45 { k=min(45-b,W-540); if k<30-b { k=min(30-b,W-360) } } else if W>360&&W<=540&&b<30 { k=min(30-b,W-360) }
   if k>0 {take(k)}
   for i,z:=range w { d:=z.t/1440; if z.t<0&&z.t%1440!=0 {d--}; k:=d/7; if d<0&&d%7!=0 {k--}; wk[k]++; o:=0; if i>=600 {o=50} else if i>=480||wk[k]>2400 {o=25}
    r:=0; for _,q:=range rt { if q.d<=d {r=q.c} }
    pay.Add(pay,big.NewInt(int64(r*(100+z.p+o)))); c[0]++; if z.p+o==0 {c[1]++}; if z.night {c[2]++}; if z.ty==1 {c[3]++}; if z.ty==2 {c[4]++}; if o>0 {c[5]++} } }
  pay.Add(pay,big.NewInt(3000)); pay.Quo(pay,big.NewInt(6000)); tm+=c[0]; tp.Add(tp,pay)
  p:=func(x *big.Int) string { s:=x.String(); for len(s)<3 {s="0"+s}; return s[:len(s)-2]+"."+s[len(s)-2:] }
  fmt.Println(n,c[0],c[1],c[2],c[3],c[4],c[5],p(pay)); if n==order[len(order)-1] { fmt.Println("TOTAL",tm,p(tp)) } }
 if len(order)==0 { fmt.Println("TOTAL 0 0.00") } }
