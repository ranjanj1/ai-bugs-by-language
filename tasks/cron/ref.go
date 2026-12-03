package main
import ("bufio";"fmt";"os";"strconv";"strings";"time")
// second reference: day-by-day scan over a table of 300 years with per-month special days; all time-of-day combos counted by looping
const mnames="JAN FEB MAR APR MAY JUN JUL AUG SEP OCT NOV DEC"; const dnames="SUN MON TUE WED THU FRI SAT"
type bad struct{}
func die() { panic(bad{}) }
func digits(s string) bool { if s=="" {return false}; for _,c:=range s { if c<'0'||c>'9' {return false} }; return true }
func num(s string, names string, base,lo,hi int) int { for i,n:=range strings.Fields(names) { if n==s {return i+base} }; if !digits(s) {die()}; s2:=strings.TrimLeft(s,"0"); if len(s2)>9 {die()}; v,_:=strconv.Atoi(s); if v<lo||v>hi {die()}; return v }
type fld struct { on map[int]bool; sp []string }
func parse(f,names string,base,lo,hi int,wrap bool,dow bool,sp func(string) bool) fld {
 r:=fld{on:map[int]bool{}}
 for _,it:=range strings.Split(f,",") {
  if sp!=nil && sp(it) { r.sp=append(r.sp,it); continue }
  b,ks,has:=strings.Cut(it,"/"); k:=1
  if has { if !digits(ks)||len(strings.TrimLeft(ks,"0"))>4 {die()}; k,_=strconv.Atoi(ks); if k<1 {die()} }
  top:=hi; if dow {top=6}
  var seq []int
  if b=="*" { for v:=lo;v<=top;v++ {seq=append(seq,v)}
  } else if x,y,ok:=strings.Cut(b,"-");ok { a,c:=num(x,names,base,lo,hi),num(y,names,base,lo,hi); if dow&&a==7 {a=0}
   if a>c { if !wrap {die()}; if dow { c+=7 } else { c+=hi-lo+1 } ; for v:=a;v<=c;v++ { if dow {seq=append(seq,v%7)} else { seq=append(seq,(v-lo)%(hi-lo+1)+lo) } }
   } else { for v:=a;v<=c;v++ { if dow {seq=append(seq,v%7)} else {seq=append(seq,v)} } }
  } else { a:=num(b,names,base,lo,hi); e:=a; if has&&top>a {e=top}; for v:=a;v<=e;v++ { if dow {seq=append(seq,v%7)} else {seq=append(seq,v)} } }
  for i:=0;i<len(seq);i+=k { r.on[seq[i]]=true }
 }
 return r }
type job struct { every int64; days []int64; isd map[int64]int; h,m,s [60]bool; nd int64; tods []int32 }
func dim(y,m int) int { return time.Date(y,time.Month(m)+1,0,0,0,0,0,time.UTC).Day() }
func wdy(y,m,d int) int { return int(time.Date(y,time.Month(m),d,0,0,0,0,time.UTC).Weekday()) }
const DAY=86400
func dn(y,m,d int) int64 { return time.Date(y,time.Month(m),d,0,0,0,0,time.UTC).Unix()/DAY - b2i(time.Date(y,time.Month(m),d,0,0,0,0,time.UTC).Unix()%DAY<0) }
func b2i(b bool) int64 { if b {return 1}; return 0 }
func mkjob(e string) (j *job) {
 defer func(){ if r:=recover();r!=nil { if _,ok:=r.(bad);!ok {panic(r)}; j=nil } }()
 e=strings.ToUpper(strings.Trim(e," ")); f:=strings.Fields(e)
 if len(f)>0&&f[0]=="@EVERY" { if len(f)!=2 {die()}; u:=f[1][len(f[1])-1]; mult:=map[byte]int64{'S':1,'M':60,'H':3600}[u]; n:=f[1][:len(f[1])-1]; if mult==0||!digits(n)||len(strings.TrimLeft(n,"0"))>10 {die()}; v,_:=strconv.ParseInt(n,10,64); if v<1||v>1000000000 {die()}; return &job{every:v*mult} }
 if strings.HasPrefix(e,"@") { w:=map[string]string{"@YEARLY":"0 0 0 1 1 *","@MONTHLY":"0 0 0 1 * *","@WEEKLY":"0 0 0 * * 0","@DAILY":"0 0 0 * * *","@HOURLY":"0 0 * * * *"}[e]; if w=="" {die()}; f=strings.Fields(w) }
 if len(f)!=6&&len(f)!=7 {die()}
 j=&job{}
 S:=parse(f[0],"",0,0,59,true,false,nil); M:=parse(f[1],"",0,0,59,true,false,nil); H:=parse(f[2],"",0,0,23,true,false,nil); Mo:=parse(f[4],mnames,1,1,12,true,false,nil)
 var Y fld; if len(f)==7 { Y=parse(f[6],"",0,1900,2199,false,false,nil) }
 if f[3]=="?"&&f[5]=="?" {die()}
 rng:=func(s string,lo,hi int) int { if !digits(s)||len(strings.TrimLeft(s,"0"))>4 {die()}; v,_:=strconv.Atoi(s); if v<lo||v>hi {die()}; return v }
 dsp:=func(it string) bool { if it=="L"||it=="LW" {return true}; if strings.HasPrefix(it,"L-")&&digits(it[2:]) { rng(it[2:],1,30); return true }; if strings.HasSuffix(it,"W")&&digits(it[:len(it)-1]) { rng(it[:len(it)-1],1,31); return true }; return false }
 wsp:=func(it string) bool { if a,b,ok:=strings.Cut(it,"#");ok { num(a,dnames,0,0,7); rng(b,1,5); return true }; if strings.HasSuffix(it,"L")&&len(it)>1 { num(it[:len(it)-1],dnames,0,0,7); return true }; return false }
 df,wf:=f[3],f[5]; if df=="?" {df="*"}; if wf=="?" {wf="*"}
 D:=parse(df,"",0,1,31,false,false,dsp); W:=parse(wf,dnames,0,0,7,true,true,wsp)
 either:=df[0]!='*'&&wf[0]!='*'
 for a:=0;a<24;a++ { if H.on[a] { for b:=0;b<60;b++ { if M.on[b] { for c:=0;c<60;c++ { if S.on[c] { j.tods=append(j.tods,int32(a*3600+b*60+c)) } } } } } }
 for y:=1900;y<2200;y++ { if len(f)==7&&!Y.on[y] {continue}
  for m:=1;m<=12;m++ { if !Mo.on[m] {continue}; n:=dim(y,m); spd:=map[int]bool{}
   for _,s:=range D.sp { switch { case s=="L": spd[n]=true; case s=="LW": d:=n; for wdy(y,m,d)%6==0 {d--}; spd[d]=true
    case s[0]=='L': v,_:=strconv.Atoi(s[2:]); spd[n-v]=true
    default: v,_:=strconv.Atoi(s[:len(s)-1]); if v<=n { // nearest weekday in the month by distance, earlier direction rule
      best:=0; for _,o:=range []int{0,-1,1,-2,2} { x:=v+o; if x<1||x>n||wdy(y,m,x)%6==0 {continue}; if wdy(y,m,v)==0&&o==-2 { if v+1<=n {continue} }; best=x; break }; spd[best]=true } } }
   first:=wdy(y,m,1); b0:=dn(y,m,1)
   for d:=1;d<=n;d++ { w:=(first+d-1)%7; a:=D.on[d]||spd[d]; b:=W.on[w]
    for _,s:=range W.sp { if x,z,ok:=strings.Cut(s,"#");ok { v,_:=strconv.Atoi(z); if num(x,dnames,0,0,7)%7==w&&(d+6)/7==v {b=true} } else if num(s[:len(s)-1],dnames,0,0,7)%7==w&&d+7>n {b=true} }
    if (either&&(a||b))||(!either&&a&&b) { j.days=append(j.days,b0+int64(d-1)) } } } }
 return j }
func lower(n int,f func(int) bool) int { lo,hi:=0,n; for lo<hi { m:=(lo+hi)/2; if f(m) {lo=m+1} else {hi=m} }; return lo }
var lo=dn(1900,1,1)*DAY; var hi=(dn(2199,12,31)+1)*DAY
func cdiv(a,b int64) int64 { q:=a/b; if a%b>0 {q++}; return q }
func (j *job) rank(t int64) int64 { if j.every>0 { t=max(lo,min(t,hi)); return cdiv(t,j.every)-cdiv(lo,j.every) }
 d:=t/DAY; if t%DAY<0 {d--}; r:=int32(t-d*DAY); i:=lower(len(j.days),func(i int)bool{return j.days[i]<d}); c:=int64(i)*int64(len(j.tods)); if i<len(j.days)&&j.days[i]==d { c+=int64(lower(len(j.tods),func(i int)bool{return j.tods[i]<r})) }; return c }
func (j *job) kth(k int64) (int64,bool) { if k<0 {return 0,false}; if j.every>0 { t:=(cdiv(lo,j.every)+k)*j.every; return t,t<hi }; n:=int64(len(j.tods)); if n==0||k/n>=int64(len(j.days)) {return 0,false}; return j.days[k/n]*DAY+int64(j.tods[k%n]),true }
func pt(s string) int64 { t,e:=time.Parse("2006-01-02 15:04:05",s); if e!=nil {panic(e)}; return t.Unix() }
func ft(t int64) string { return time.Unix(t,0).UTC().Format("2006-01-02 15:04:05") }
func main(){ sc:=bufio.NewScanner(os.Stdin); sc.Buffer(make([]byte,1<<20),1<<20); w:=bufio.NewWriter(os.Stdout); defer w.Flush(); memo:=map[string]*job{}
 get:=func(e string) *job { if j,ok:=memo[e];ok {return j}; j:=mkjob(e); memo[e]=j; return j }
 for sc.Scan() { l:=sc.Text(); if l=="" {continue}; p:=strings.SplitN(l," ",2); switch p[0] {
  case "NEXT": q:=strings.SplitN(p[1]," ",4); j:=get(q[3]); if j==nil { fmt.Fprintln(w,"BAD"); continue }; n,_:=strconv.Atoi(q[0]); k:=j.rank(pt(q[1]+" "+q[2])); for i:=0;i<n;i++ { t,ok:=j.kth(k+int64(i)); if !ok { fmt.Fprintln(w,"END"); break }; fmt.Fprintln(w,ft(t)) }
  case "COUNT": q:=strings.SplitN(p[1]," ",5); j:=get(q[4]); if j==nil { fmt.Fprintln(w,"BAD"); continue }; fmt.Fprintln(w,max(0,j.rank(pt(q[2]+" "+q[3]))-j.rank(pt(q[0]+" "+q[1]))))
  default: q:=strings.SplitN(p[1]," ",3); j:=get(q[2]); if j==nil { fmt.Fprintln(w,"BAD"); continue }; t,ok:=j.kth(j.rank(pt(q[0]+" "+q[1]))-1); if ok { fmt.Fprintln(w,ft(t)) } else { fmt.Fprintln(w,"NONE") } } } }
