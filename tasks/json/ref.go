package main
import ("bufio";"fmt";"io";"math/big";"os";"sort";"strings";"strconv")
// strings are []rune-like int32 slices kept as string of code points encoded in our own form: "cp,cp,.." avoided; we use []rune with lone surrogates allowed
type val struct { k byte; o map[string]*val; a []*val; s string; n *big.Int; e int }
// s: each code point as 4 bytes big endian so that plain string comparison is code point order
func enc(r []int) string { b:=make([]byte,0,len(r)*4); for _,c:=range r { b=append(b,byte(c>>24),byte(c>>16),byte(c>>8),byte(c)) }; return string(b) }
func dec(s string) []int { var r []int; for i:=0;i<len(s);i+=4 { r=append(r,int(s[i])<<24|int(s[i+1])<<16|int(s[i+2])<<8|int(s[i+3])) }; return r }
type bad struct{}
type P struct { t []rune; i int }
func (p *P) at() rune { if p.i<len(p.t) {return p.t[p.i]}; return -1 }
func (p *P) ws() { for p.at()==' ' {p.i++} }
func fail() { panic(bad{}) }
func (p *P) lit(s string) bool { if strings.HasPrefix(string(p.t[p.i:min(len(p.t),p.i+len(s))]),s) { p.i+=len(s); return true }; return false }
func dig(r rune) bool { return r>='0'&&r<='9' }
func (p *P) v() *val {
 p.ws()
 switch c:=p.at(); {
 case c=='{': p.i++; v:=&val{k:'o',o:map[string]*val{}}; p.ws(); if p.at()=='}' {p.i++;return v}
  for { p.ws(); if p.at()!='"' {fail()}; k:=p.str(); p.ws(); if p.at()!=':' {fail()}; p.i++; v.o[k]=p.v(); p.ws(); d:=p.at(); p.i++; if d=='}' {return v}; if d!=',' {fail()} }
 case c=='[': p.i++; v:=&val{k:'a'}; p.ws(); if p.at()==']' {p.i++;return v}
  for { v.a=append(v.a,p.v()); p.ws(); d:=p.at(); p.i++; if d==']' {return v}; if d!=',' {fail()} }
 case c=='"': return &val{k:'s',s:p.str()}
 case c=='t': if !p.lit("true") {fail()}; return &val{k:'l',s:"true"}
 case c=='f': if !p.lit("false") {fail()}; return &val{k:'l',s:"false"}
 case c=='n': if !p.lit("null") {fail()}; return &val{k:'l',s:"null"}
 case c=='-'||dig(c):
  neg:=false; if c=='-' {neg=true;p.i++}; st:=p.i
  if !dig(p.at()) {fail()}
  if p.at()=='0' {p.i++} else { for dig(p.at()) {p.i++} }
  ds:=string(p.t[st:p.i]); e:=0
  if p.at()=='.' { p.i++; q:=p.i; for dig(p.at()) {p.i++}; if q==p.i {fail()}; ds+=string(p.t[q:p.i]); e=-(p.i-q) }
  if p.at()=='e'||p.at()=='E' { p.i++; sg:=1; if p.at()=='+' {p.i++} else if p.at()=='-' {sg=-1;p.i++}; q:=p.i; for dig(p.at()) {p.i++}; if q==p.i {fail()}; x,_:=strconv.Atoi(string(p.t[q:p.i])); e+=sg*x }
  ds=strings.TrimLeft(ds,"0"); tr:=strings.TrimRight(ds,"0"); e+=len(ds)-len(tr); n:=new(big.Int); if tr=="" {return &val{k:'n',n:n}}; n.SetString(tr,10); if neg {n.Neg(n)}
  return &val{k:'n',n:n,e:e}
 }
 fail(); return nil }
func (p *P) str() string {
 p.i++; var r []int; hi:= -1
 for { c:=p.at(); if c<32 {fail()}; p.i++
  if c=='"' {break}
  if c!='\\' { r=append(r,int(c)); hi=-1; continue }
  d:=p.at(); p.i++
  switch d { case '"','\\','/': r=append(r,int(d));hi=-1
  case 'b':r=append(r,8);hi=-1; case 'f':r=append(r,12);hi=-1; case 'n':r=append(r,10);hi=-1; case 'r':r=append(r,13);hi=-1; case 't':r=append(r,9);hi=-1
  case 'u': if p.i+4>len(p.t) {fail()}; x:=0; for j:=0;j<4;j++ { h:=p.t[p.i+j]; switch { case dig(h): x=x*16+int(h-'0'); case h>='a'&&h<='f': x=x*16+int(h-'a')+10; case h>='A'&&h<='F': x=x*16+int(h-'A')+10; default: fail() } }; p.i+=4
   if x>=0xdc00&&x<0xe000&&hi>=0 { r[len(r)-1]=0x10000+(hi-0xd800)*1024+x-0xdc00; hi=-1 } else { r=append(r,x); hi=-1; if x>=0xd800&&x<0xdc00 {hi=x} }
  default: fail() } }
 return enc(r) }
func parse(s string) *val { p:=&P{t:[]rune(s)}; v:=p.v(); p.ws(); if p.i!=len(p.t) {fail()}; return v }
func numS(n *big.Int, e0 int) string { if n.Sign()==0 {return "0"}; s:=n.String(); sg:=""; if s[0]=='-' {sg="-";s=s[1:]}; e:=len(s)+e0
 if e>=-5&&e<=21 { if e<=0 {return sg+"0."+strings.Repeat("0",-e)+s}; if e>=len(s) {return sg+s+strings.Repeat("0",e-len(s))}; return sg+s[:e]+"."+s[e:] }
 m:=s[:1]; if len(s)>1 {m+="."+s[1:]}; return fmt.Sprintf("%s%se%+d",sg,m,e-1) }
func strS(s string) string { var b strings.Builder; b.WriteByte('"'); for _,c:=range dec(s) { switch { case c=='"'||c=='\\': b.WriteByte('\\');b.WriteByte(byte(c)); case c==8:b.WriteString("\\b"); case c==9:b.WriteString("\\t"); case c==10:b.WriteString("\\n"); case c==12:b.WriteString("\\f"); case c==13:b.WriteString("\\r"); case c<32||(c>=0xd800&&c<0xe000): fmt.Fprintf(&b,"\\u%04x",c); default:b.WriteRune(rune(c)) } }; b.WriteByte('"'); return b.String() }
func keys(m map[string]*val) []string { var k []string; for x:=range m {k=append(k,x)}; sort.Strings(k); return k }
func can(v *val,b *strings.Builder) { switch v.k { case 'o': b.WriteByte('{'); for i,k:=range keys(v.o) { if i>0 {b.WriteByte(',')}; b.WriteString(strS(k)+":"); can(v.o[k],b) }; b.WriteByte('}')
 case 'a': b.WriteByte('['); for i,x:=range v.a { if i>0 {b.WriteByte(',')}; can(x,b) }; b.WriteByte(']')
 case 's': b.WriteString(strS(v.s)); case 'l': b.WriteString(v.s); default: b.WriteString(numS(v.n,v.e)) } }
func cs(v *val) string { var b strings.Builder; can(v,&b); return b.String() }
func merge(j,k *val) *val { if k.k!='o' {return k}; r:=&val{k:'o',o:map[string]*val{}}; if j!=nil&&j.k=='o' { for a,b:=range j.o {r.o[a]=b} }; for n,x:=range k.o { if x.k=='l'&&x.s=="null" {delete(r.o,n)} else {r.o[n]=merge(r.o[n],x)} }; return r }
func pn(s string) string { var b strings.Builder; b.WriteByte('/'); for _,c:=range dec(s) { switch { case c=='~':b.WriteString("~0"); case c=='/':b.WriteString("~1"); case c>=0xd800&&c<0xe000: fmt.Fprintf(&b,"\\u%04x",c); default:b.WriteRune(rune(c)) } }; return b.String() }
func diff(a,b *val,p string,o *[]string) {
 if a.k==b.k&&a.k=='o' { u:=map[string]*val{}; for k:=range a.o {u[k]=nil}; for k:=range b.o {u[k]=nil}; for _,k:=range keys(u) { q:=p+pn(k); x,y:=a.o[k],b.o[k]; if x==nil {*o=append(*o,"+"+q)} else if y==nil {*o=append(*o,"-"+q)} else {diff(x,y,q,o)} }; return }
 if a.k==b.k&&a.k=='a' { for i:=0;i<max(len(a.a),len(b.a));i++ { q:=p+"/"+strconv.Itoa(i); if i>=len(a.a) {*o=append(*o,"+"+q)} else if i>=len(b.a) {*o=append(*o,"-"+q)} else {diff(a.a[i],b.a[i],q,o)} }; return }
 if a.k==b.k { if a.k=='n' { if a.n.Cmp(b.n)==0&&a.e==b.e {return} } else if a.s==b.s {return} }
 *o=append(*o,"*"+p) }
func get(v *val,p string) *val { if p=="" {return v}; parts:=strings.Split(p,"/"); if parts[0]!="" {return nil}
 for _,n:=range parts[1:] { for i:=0;i<len(n);i++ { if n[i]=='~'&&(i+1>=len(n)||(n[i+1]!='0'&&n[i+1]!='1')) {return nil} } }
 for _,n:=range parts[1:] { n=strings.ReplaceAll(strings.ReplaceAll(n,"~1","/"),"~0","~")
  switch v.k { case 'o': var r []int; for _,c:=range n {r=append(r,int(c))}; x:=v.o[enc(r)]; if x==nil {return nil}; v=x
  case 'a': i,e:=strconv.ParseUint(n,10,31); if e!=nil||strconv.FormatUint(i,10)!=n||int(i)>=len(v.a) {return nil}; v=v.a[i]
  default: return nil } }; return v }
func walk(v *val,f func(*val)) { switch v.k {case 'o': for _,x:=range v.o {walk(x,f)}; case 'a': for _,x:=range v.a {walk(x,f)}; case 'n': if v.n.Sign()!=0 {f(v)} } }
func run(f []string) (s string) { defer func(){ if r:=recover();r!=nil { if _,ok:=r.(bad);ok {s="ERROR"} else {panic(r)} } }()
 switch f[0] { case "CANON": return cs(parse(f[1])); case "GET": v:=get(parse(f[2]),f[1]); if v==nil {return "NONE"}; return cs(v)
 case "MERGE": a:=parse(f[1]);b:=parse(f[2]); return cs(merge(a,b)); case "DIFF": a:=parse(f[1]);b:=parse(f[2]); var o []string; diff(a,b,"",&o); if len(o)==0 {return "SAME"}; return strings.Join(o,"\n") }
 v:=parse(f[1]); m:=1<<30; walk(v,func(x *val){m=min(m,x.e)}); t:=new(big.Int); walk(v,func(x *val){ p:=new(big.Int).Exp(big.NewInt(10),big.NewInt(int64(x.e-m)),nil); t.Add(t,p.Mul(p,x.n)) })
 if t.Sign()==0 {return "0"}; s=t.String(); z:=strings.TrimRight(s,"0"); n,_:=new(big.Int).SetString(z,10); return numS(n,m+len(s)-len(z)) }
func main(){ b,_:=io.ReadAll(os.Stdin); w:=bufio.NewWriter(os.Stdout); defer w.Flush(); for _,l:=range strings.Split(string(b),"\n") { if l!="" { fmt.Fprintln(w,run(strings.Split(l,"\t"))) } } }
