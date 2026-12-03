package main
import ("bufio";"fmt";"math/big";"os";"regexp";"strings";"strconv")
// second reference: exact rationals (big.Rat style pairs) and one generic "to precision" routine working on num/den
type D struct { k byte; neg bool; c *big.Int; e int } // k: n i q
var P=28; var mode="HALF_EVEN"
type bad struct{}
func die() { panic(bad{}) }
func bi(x int64) *big.Int { return big.NewInt(x) }
func p10(n int) *big.Int { return new(big.Int).Exp(bi(10),bi(int64(n)),nil) }
func nd(c *big.Int) int { return len(new(big.Int).Abs(c).String()) }
func isNeg(d D) int { if d.neg {return -1}; return 1 }
var Q=D{k:'q'}
func inf(n bool) D { return D{k:'i',neg:n} }
func fin(n bool,c *big.Int,e int) D { if c.Sign()==0 { return D{'n',n,c,max(-9999,min(9999,e))} }; x:=e+nd(c)-1; if x>9999 {return inf(n)}; if x< -9999 {return D{'n',n,bi(0),-9999}}; return D{'n',n,c,e} }
func incr(m string,n bool,q,r,d *big.Int) bool { if r.Sign()==0 {return false}; h:=new(big.Int).Lsh(r,1).Cmp(d)
 switch m { case "UP":return true; case "DOWN":return false; case "CEILING":return !n; case "FLOOR":return n; case "HALF_UP":return h>=0; case "HALF_DOWN":return h>0 }; return h>0||h==0&&q.Bit(0)==1 }
// quotient n/d * 10^e, ideal exponent id; exact when possible with <=P digits (exponent as close to id as possible), else rounded
func quo(neg bool,n,d *big.Int,e,id int,m string) D {
 // find k with exactly P digits: floor(n*10^k/d) has P digits
 k:=P-(nd(n)-nd(d)); f:=func(k int) (*big.Int,*big.Int,*big.Int) { a,b:=new(big.Int).Set(n),new(big.Int).Set(d); if k>=0 {a.Mul(a,p10(k))} else {b.Mul(b,p10(-k))}; q,r:=new(big.Int).QuoRem(a,b,new(big.Int)); return q,r,b }
 q,r,b:=f(k); for nd(q)>P { k--; q,r,b=f(k) }; for nd(q)<P { k++; q,r,b=f(k) }
 x:=e-k
 if r.Sign()==0 { // exact: strip toward id from below, or pad is impossible beyond P digits
  for x<id { s,t:=new(big.Int).QuoRem(q,bi(10),new(big.Int)); if t.Sign()!=0 {break}; q=s; x++ }
  return fin(neg,q,x) }
 if incr(m,neg,q,r,b) { q.Add(q,bi(1)); if nd(q)>P { q.Quo(q,bi(10)); x++ } }
 return fin(neg,q,x) }
func rnd(n bool,c *big.Int,e int) D { if c.Sign()==0||nd(c)<=P { return fin(n,c,e) }; k:=nd(c)-P; q,r:=new(big.Int).QuoRem(c,p10(k),new(big.Int)); e+=k; if incr(mode,n,q,r,p10(k)) { q.Add(q,bi(1)); if nd(q)>P { q.Quo(q,bi(10)); e++ } }; return fin(n,q,e) }
func R(d D) D { if d.k!='n' {return d}; return rnd(d.neg,d.c,d.e) }
func sc(d D,e int) *big.Int { x:=new(big.Int).Mul(d.c,p10(d.e-e)); if d.neg {x.Neg(x)}; return x }
func flip(d D) D { if d.k!='q' {d.neg=!d.neg}; return d }
func z(d D) bool { return d.k=='n'&&d.c.Sign()==0 }
func add(a,b D) D { if a.k=='q'||b.k=='q' {return Q}; if a.k=='i'&&b.k=='i' { if a.neg==b.neg {return a}; return Q }; if a.k=='i' {return a}; if b.k=='i' {return b}
 e:=min(a.e,b.e); s:=new(big.Int).Add(sc(a,e),sc(b,e)); if s.Sign()==0 { return fin(a.neg&&b.neg||a.neg!=b.neg&&mode=="FLOOR",s,e) }; return rnd(s.Sign()<0,s.Abs(s),e) }
func mul(a,b D) D { if a.k=='q'||b.k=='q' {return Q}; n:=a.neg!=b.neg; if a.k=='i'||b.k=='i' { if z(a)||z(b) {return Q}; return inf(n) }; return rnd(n,new(big.Int).Mul(a.c,b.c),a.e+b.e) }
func div(a,b D) D { if a.k=='q'||b.k=='q' {return Q}; n:=a.neg!=b.neg; if a.k=='i' { if b.k=='i' {return Q}; return inf(n) }; if b.k=='i' { return D{'n',n,bi(0),-9999} }; if z(b) { if z(a) {return Q}; return inf(n) }; if z(a) { return fin(n,bi(0),a.e-b.e) }; return quo(n,a.c,b.c,a.e-b.e,a.e-b.e,mode) }
func idiv(a,b D) (D,D) { if a.k=='q'||b.k=='q' {return Q,Q}; n:=a.neg!=b.neg; if a.k=='i' { if b.k=='i' {return Q,Q}; return inf(n),Q }; if b.k=='i' { return D{'n',n,bi(0),0},R(a) }; if z(b) { if z(a) {return Q,Q}; return inf(n),Q }
 e:=min(a.e,b.e); x,y:=sc(a,e),sc(b,e); x.Abs(x); y.Abs(y); q,r:=x.QuoRem(x,y,new(big.Int)); if q.Sign()!=0&&nd(q)>P {return Q,Q}; return D{'n',n,q,0},rnd(a.neg,r,e) }
func whole(d D) (int,bool) { if d.k!='n' {return 0,false}; if z(d) {return 0,true}; x:=new(big.Int).Set(d.c); if d.e>=0 { if d.e>8 {return 0,false}; x.Mul(x,p10(d.e)) } else { _,r:=x.QuoRem(x,p10(-d.e),new(big.Int)); if r.Sign()!=0 {return 0,false} }; if !x.IsInt64()||x.Int64()>100000 {return 0,false}; return int(x.Int64())*isNeg(d),true }
func pow(a,b D) D { if a.k=='q'||b.k=='q' {return Q}; k,ok:=whole(b); if !ok||k>999||k< -999 {return Q}; if k==0 { if z(a) {return Q}; return D{'n',false,bi(1),0} }; n:=a.neg&&k%2!=0
 if a.k=='i' { if k>0 {return inf(n)}; return D{'n',n,bi(0),0} }; if z(a) { if k>0 {return fin(n,bi(0),a.e*k)}; return inf(n) }
 ak:=k; if k<0 {ak=-k}; c:=new(big.Int).Exp(a.c,bi(int64(ak)),nil); if k>0 {return rnd(n,c,a.e*k)}; return quo(n,bi(1),c,a.e*k,a.e*k,mode) }
func cmp(a,b D) int { v:=func(d D) int { if d.k=='i' {return 2*isNeg(d)}; return 0 }; if a.k=='i'||b.k=='i' { x,y:=v(a),v(b); switch { case x<y:return -1; case x>y:return 1 }; return 0 }; e:=min(a.e,b.e); return sc(a,e).Cmp(sc(b,e)) }
func strip(a D) D { if a.k!='n' {return a}; if z(a) { return D{'n',a.neg,bi(0),0} }; c:=new(big.Int).Set(a.c); e:=a.e; for { q,r:=new(big.Int).QuoRem(c,bi(10),new(big.Int)); if r.Sign()!=0 {break}; c=q; e++ }; return D{'n',a.neg,c,e} }
func fl2(e int) int { if e>=0 {return e/2}; return -((-e+1)/2) }
func sqrt(a D) D { if a.k=='q' {return Q}; if z(a) { return fin(a.neg,bi(0),fl2(a.e)) }; if a.neg {return Q}; if a.k=='i' {return a}
 id:=fl2(a.e); c:=new(big.Int).Set(a.c); if a.e-2*id==1 { c.Mul(c,bi(10)) }
 // root of c scaled: want P digits: r=floor(sqrt(c*100^k)), k may be negative -> handled by sticky
 k:=P+1; cc:=new(big.Int).Mul(c,p10(2*k)); r:=new(big.Int).Sqrt(cc); ex:=new(big.Int).Mul(r,r).Cmp(cc)==0
 if ex { s:=strip(D{'n',false,r,id-k}); if nd(s.c)<=P { for s.e>id && nd(s.c)<P { s.c=new(big.Int).Mul(s.c,bi(10)); s.e-- }; return fin(false,s.c,s.e) } }
 x:=id-k; if !ex { r.Mul(r,bi(10)); r.Add(r,bi(1)); x-- }
 sv:=mode; mode="HALF_EVEN"; d:=rnd(false,r,x); mode=sv; return d }
var FN=map[string]int{"abs":1,"neg":1,"strip":1,"sqrt":1,"round":2,"cmp":2,"min":2,"max":2}
func call(f string,A []D) D { a:=A[0]; switch f { case "abs": a.neg=false; return R(a); case "neg": return flip(a); case "strip": return strip(a); case "sqrt": return sqrt(a) }
 b:=A[1]; if a.k=='q'||b.k=='q' {return Q}
 switch f { case "round": k,ok:=whole(b); if !ok||k>99||k< -99 {return Q}; if a.k=='i' {return a}; var c *big.Int; if a.e>= -k { if z(a) {c=bi(0)} else {c=new(big.Int).Mul(a.c,p10(a.e+k))} } else { d:=p10(-k-a.e); q,r:=new(big.Int).QuoRem(a.c,d,new(big.Int)); if incr(mode,a.neg,q,r,d) {q.Add(q,bi(1))}; c=q }; if c.Sign()!=0&&nd(c)>P {return Q}; return fin(a.neg,c,-k)
 case "cmp": x:=cmp(a,b); if x<0 {return D{'n',true,bi(1),0}}; return D{'n',false,bi(int64(x)),0}
 case "min": if cmp(a,b)>0 {a=b}; return R(a) }
 if cmp(a,b)<0 {a=b}; return R(a) }
var V=map[string]D{}
var tk=regexp.MustCompile(`^(?:(([0-9]+\.?[0-9]*|\.[0-9]+)(?:[eE]([+-]?[0-9]+))?)|[A-Za-z]+|//|[-+*/%^(),])`)
type X func() D
type T struct { t []string; i int }
func (p *T) at() string { if p.i<len(p.t) {return p.t[p.i]}; return "" }
func (p *T) is(v ...string) string { for _,x:=range v { if p.at()==x { p.i++; return x } }; return "" }
func (p *T) ex() X { a:=p.tm(); for { o:=p.is("+","-"); if o=="" {return a}; l,r:=a,p.tm(); if o=="+" { a=func() D {x:=l(); return add(x,r())} } else { a=func() D {x:=l(); return add(x,flip(r()))} } } }
func (p *T) tm() X { a:=p.sg(); for { o:=p.is("*","/","//","%"); if o=="" {return a}; l,r:=a,p.sg(); switch o { case "*": a=func() D {return mul(l(),r())}; case "/": a=func() D {return div(l(),r())}; case "//": a=func() D {q,_:=idiv(l(),r()); return q}; default: a=func() D {_,m:=idiv(l(),r()); return m} } } }
func (p *T) sg() X { o:=p.is("-","+"); if o!="" { a:=p.sg(); return func() D { x:=a(); if x.k=='q' {return x}; if z(x) { x=R(x); x.neg=false; return x }; if o=="-" {x=flip(x)}; return R(x) } }; a:=p.pr(); if p.is("^")!="" { b:=p.sg(); return func() D {return pow(a(),b())} }; return a }
func (p *T) pr() X { s:=p.at(); p.i++; if s=="" {die()}
 if s[0]>='0'&&s[0]<='9'||s[0]=='.' { m:=tk.FindStringSubmatch(s); w,fr,_:=strings.Cut(m[2],"."); e:=0; if m[3]!="" { if len(strings.TrimLeft(m[3],"+-"))>4 {die()}; e,_=strconv.Atoi(m[3]) }; c,_:=new(big.Int).SetString("0"+w+fr,10); return func() D { return rnd(false,c,e-len(fr)) } }
 if s=="(" { e:=p.ex(); if p.is(")")=="" {die()}; return e }
 if n,ok:=FN[s];ok { if p.is("(")=="" {die()}; A:=[]X{p.ex()}; for p.is(",")!="" {A=append(A,p.ex())}; if p.is(")")==""||len(A)!=n {die()}; return func() D { var v []D; for _,x:=range A {v=append(v,x())}; return call(s,v) } }
 if strings.EqualFold(s,"nan") { return func() D {return Q} }; if strings.EqualFold(s,"inf") { return func() D {return inf(false)} }
 v,ok:=V[s]; if !ok {die()}; return func() D {return v} }
func show(d D) string { if d.k=='q' {return "NaN"}; s:=""; if d.neg {s="-"}; if d.k=='i' {return s+"Infinity"}; g:=d.c.String(); x:=d.e+len(g)-1; if d.e<=0&&x>= -6 { if d.e==0 {return s+g}; for len(g)< -d.e+1 {g="0"+g}; return s+g[:len(g)+d.e]+"."+g[len(g)+d.e:] }; m:=g[:1]; if len(g)>1 {m+="."+g[1:]}; return fmt.Sprintf("%s%sE%+d",s,m,x) }
func run(l string) (o string,ok bool) { defer func(){ if r:=recover();r!=nil { if _,b:=r.(bad);b { o,ok="ERROR",true } else {panic(r)} } }()
 name:=""; let:=regexp.MustCompile(`^ *LET(?: |$)`)
 if let.MatchString(l) { m:=regexp.MustCompile(`^ *LET +([A-Za-z]+)(.*)$`).FindStringSubmatch(l); if m==nil {die()}; name=m[1]; l=m[2]; if _,f:=FN[name];f||strings.EqualFold(name,"nan")||strings.EqualFold(name,"inf") {die()} }
 p:=&T{}; for l=strings.Trim(l," "); l!=""; l=strings.TrimLeft(l," ") { m:=tk.FindString(l); if m=="" {die()}; p.t=append(p.t,m); l=l[len(m):] }
 e:=p.ex(); if p.i!=len(p.t) {die()}; v:=e(); if name!="" { V[name]=v; return "",false }; return show(v),true }
func main(){ sc:=bufio.NewScanner(os.Stdin); w:=bufio.NewWriter(os.Stdout); defer w.Flush(); for sc.Scan() { l:=sc.Text(); f:=strings.Fields(l); if len(f)==0 {continue}; if len(f)==2&&f[0]=="PREC" { P,_=strconv.Atoi(f[1]); continue }; if len(f)==2&&f[0]=="ROUND" { mode=f[1]; continue }; if o,ok:=run(l);ok { fmt.Fprintln(w,o) } } }
