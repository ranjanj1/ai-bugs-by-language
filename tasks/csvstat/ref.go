package main
import ("bufio";"fmt";"io";"math/big";"os";"regexp";"sort";"strconv";"strings")
// second reference: character state machine for the CSV, big.Int values scaled by 10^8
type bad string
func die(s string) { panic(bad(s)) }
func b(x int64) *big.Int { return big.NewInt(x) }
var S=b(100000000)
func readCSV(t string) [][]string {
 var recs [][]string; var rec []string; var f []byte; st:=0; any:=false // 0 start field,1 plain,2 quoted,3 after quote
 endF:=func(){ rec=append(rec,string(f)); f=nil; st=0 }
 endR:=func(){ if any { endF(); recs=append(recs,rec) }; rec=nil; f=nil; st=0; any=false }
 for i:=0;i<len(t);i++ { c:=t[i]
  if st==2 { if c=='"' { if i+1<len(t)&&t[i+1]=='"' { f=append(f,'"'); i++ } else {st=3} } else {f=append(f,c)}; continue }
  if c=='\r'&&i+1<len(t)&&t[i+1]=='\n' {continue}
  switch { case c=='\n': endR()
  case c==',': any=true; endF()
  case st==3: die("CSV")
  case c=='"'&&st==0: st=2; any=true
  default: st=1; any=true; f=append(f,c) } }
 if st==2 {die("CSV")}
 endR(); return recs }
var numRe=regexp.MustCompile(`^([+-]?)([0-9]{1,3}(?:,[0-9]{3})+|[0-9]+)(?:\.([0-9]{1,6}))?(%?)$`)
func num(s string) *big.Int { s=strings.Trim(s," "); par:=len(s)>=2&&s[0]=='('&&s[len(s)-1]==')'; if par {s=s[1:len(s)-1]}; m:=numRe.FindStringSubmatch(s); if m==nil||par&&m[1]!="" {return nil}; d:=strings.ReplaceAll(m[2],",",""); if len(d)>15 {return nil}; v,_:=new(big.Int).SetString(d+m[3]+strings.Repeat("0",6-len(m[3])),10); if m[4]=="" {v.Mul(v,b(100))}; if par||m[1]=="-" {v.Neg(v)}; return v }
func dec(q *big.Int,neg bool) string { a,r:=new(big.Int).QuoRem(q,b(10000),new(big.Int)); s:=a.String(); if r.Sign()!=0 { s+="."+strings.TrimRight(fmt.Sprintf("%04d",r.Int64()),"0") }; if neg&&q.Sign()!=0 {s="-"+s}; return s }
type cell struct { out string; miss bool; r *big.Rat; t string; isT bool }
func main(){ raw,_:=io.ReadAll(os.Stdin); w:=bufio.NewWriter(os.Stdout); defer w.Flush()
 defer func(){ if r:=recover();r!=nil { if e,ok:=r.(bad);ok { fmt.Fprintln(w,"ERROR "+string(e)) } else {panic(r)} } }()
 req,text,_:=strings.Cut(string(raw),"\n"); req=strings.TrimSuffix(req,"\r")
 m:=regexp.MustCompile(`^(?:KEY ([A-Za-z0-9_]+(?:,[A-Za-z0-9_]+)*) )?SHOW ([^ ]+)(?: SORT ([^ ]+))?(?: TOP ([1-9][0-9]*))?$`).FindStringSubmatch(req); if m==nil {die("REQUEST")}
 var key []string; if m[1]!="" {key=strings.Split(m[1],",")}
 type item struct { f,c string; i int }; var items []item
 for _,x:=range strings.Split(m[2],",") { if x=="count" { items=append(items,item{f:"count"}); continue }; q:=regexp.MustCompile(`^([A-Za-z0-9_]+)(\(([A-Za-z0-9_]+)\))?$`).FindStringSubmatch(x); if q==nil {die("REQUEST")}; if q[2]=="" { items=append(items,item{f:"col",c:q[1]}); continue }
  if !regexp.MustCompile(`^(filled|uniq|sum|mean|min|max|median|dev|first|last|p(0|[1-9][0-9]?|100))$`).MatchString(q[1]) {die("REQUEST")}; items=append(items,item{f:q[1],c:q[3]}) }
 var srt []int; if m[3]!="" { for _,x:=range strings.Split(m[3],",") { if !regexp.MustCompile(`^-?[1-9][0-9]{0,8}$`).MatchString(x) {die("REQUEST")}; v,_:=strconv.Atoi(x); if v>len(items)||-v>len(items) {die("REQUEST")}; srt=append(srt,v) } }
 top:= -1; if m[4]!="" { v,e:=strconv.Atoi(m[4]); if e!=nil||v>1000000 {die("REQUEST")}; top=v }
 recs:=readCSV(text); if len(recs)==0 {die("CSV")}
 find:=func(n string) int { for i,h:=range recs[0] { if strings.Trim(h," ")==n {return i} }; die("COLUMN"); return 0 }
 var K []int; for _,k:=range key {K=append(K,find(k))}
 for i:=range items { if items[i].f=="col" { ok:=false; for _,k:=range key { if k==items[i].c {ok=true} }; if !ok {die("COLUMN")} }; if items[i].c!="" {items[i].i=find(items[i].c)} }
 W:=len(recs[0]); groups:=map[string]int{}; var G [][][]string; if len(key)==0 { G=append(G,nil); groups[""]=0 }
 for _,r:=range recs[1:] { if len(r)>W {die("FIELDS")}; for len(r)<W {r=append(r,"")}; var kb strings.Builder; for _,k:=range K { fmt.Fprintf(&kb,"%d:%s",len(r[k]),r[k]) }; g,ok:=groups[kb.String()]; if !ok { g=len(G); G=append(G,nil); groups[kb.String()]=g }; G[g]=append(G[g],r) }
 esc:=strings.NewReplacer("\\","\\\\","\n","\\n","\r","\\r","|","\\|")
 rat:=func(a,d *big.Int) *big.Rat { return new(big.Rat).SetFrac(a,d) }
 var rows [][]cell
 for _,g:=range G { var row []cell
  for _,it:=range items { cnt:=func(n int) cell { return cell{out:strconv.Itoa(n),r:rat(b(int64(n)),b(1))} }; txt:=func(t string) cell { return cell{out:esc.Replace(t),t:t,isT:true} }
   switch it.f { case "count": row=append(row,cnt(len(g))); continue
   case "col": row=append(row,txt(g[0][it.i])); continue
   case "filled","uniq","first","last": n:=0; u:=map[string]bool{}; f,l:="",""; for _,r:=range g { if v:=r[it.i];v!="" { n++; u[v]=true; if f=="" {f=v}; l=v } }
    switch it.f { case "filled": row=append(row,cnt(n)); case "uniq": row=append(row,cnt(len(u))); default: if it.f=="last" {f=l}; if f=="" { row=append(row,cell{out:"-",miss:true}) } else { row=append(row,txt(f)) } }; continue }
   var x []*big.Int; for _,r:=range g { if v:=num(r[it.i]);v!=nil {x=append(x,v)} }; n:=len(x); if n==0||it.f=="dev"&&n<2 { row=append(row,cell{out:"-",miss:true}); continue }
   sort.Slice(x,func(i,j int)bool{return x[i].Cmp(x[j])<0}); sum:=new(big.Int); for _,v:=range x {sum.Add(sum,v)}
   if it.f=="dev" { sq:=new(big.Int); for _,v:=range x { sq.Add(sq,new(big.Int).Mul(v,v)) }; a:=new(big.Int).Sub(new(big.Int).Mul(sq,b(int64(n))),new(big.Int).Mul(sum,sum)); d:=new(big.Int).Mul(b(int64(n)),b(int64(n-1)))
    // q = floor(sqrt(a*10^8/(d*S*S)) + 1/2): find by integer sqrt then adjust with exact comparison (2q-1)^2 * d*S*S <= 4*a*10^8
    A:=new(big.Int).Mul(a,b(400000000)); B:=new(big.Int).Mul(d,new(big.Int).Mul(S,S)); q:=new(big.Int).Sqrt(new(big.Int).Quo(A,B)); q.Rsh(q,1); for { t:=new(big.Int).Add(new(big.Int).Lsh(q,1),b(1)); t.Mul(t,t); if t.Mul(t,B).Cmp(A)<=0 {q.Add(q,b(1))} else {break} }
    row=append(row,cell{out:dec(q,false),r:rat(a,d)}); continue }
   a,d:=x[0],b(1); switch it.f { case "sum": a=sum; case "mean": a,d=sum,b(int64(n)); case "min": ; case "max": a=x[n-1]; case "median": if n%2==1 {a=x[n/2]} else { a,d=new(big.Int).Add(x[n/2-1],x[n/2]),b(2) }; default: N,_:=strconv.Atoi(it.f[1:]); a=x[max(1,(N*n+99)/100)-1] }
   nn:=new(big.Int).Abs(a); nn.Mul(nn,b(20000)); dd:=new(big.Int).Mul(d,S); nn.Add(nn,dd); q:=nn.Quo(nn,dd.Lsh(dd,1)); row=append(row,cell{out:dec(q,a.Sign()<0),r:rat(a,d)}) }
  rows=append(rows,row) }
 sort.SliceStable(rows,func(i,j int)bool{ for _,k:=range srt { d:=k<0; if d {k= -k}; p,q:=rows[i][k-1],rows[j][k-1]; if p.miss!=q.miss {return q.miss}; if p.miss {continue}; c:=0; if p.isT {c=strings.Compare(p.t,q.t)} else {c=p.r.Cmp(q.r)}; if c!=0 { if d {return c>0}; return c<0 } }; return false })
 for i,r:=range rows { if top>=0&&i>=top {break}; for j,c:=range r { if j>0 {w.WriteByte('|')}; w.WriteString(c.out) }; w.WriteByte('\n') } }
