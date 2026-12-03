package main
import ("bufio";"fmt";"os";"strings";"io")
func cw(r rune) int {
 switch { case r>=0x300&&r<=0x36f,r==0x200b,r==0x200d,r>=0xfe00&&r<=0xfe0f,r==0xad: return 0
 case r>=0x1100&&r<=0x115f,r>=0x2e80&&r<=0x303e,r>=0x3041&&r<=0x33ff,r>=0x3400&&r<=0x4dbf,r>=0x4e00&&r<=0x9fff,r>=0xac00&&r<=0xd7a3,r>=0xff00&&r<=0xff60,r>=0x1f300&&r<=0x1f64f: return 2 }
 return 1 }
func wd(r []rune) int { n:=0; for _,c:=range r {n+=cw(c)}; return n }
func clean(r []rune) []rune { var o []rune; for _,c:=range r { if c!=0xad {o=append(o,c)} }; return o }
var width=40; var i1,i2=0,0; var al="left"; var out *bufio.Writer
type line struct { w [][]rune }
func para(lines []string) {
 var q [][]rune
 for _,l:=range lines { for _,f:=range strings.FieldsFunc(l,func(r rune)bool{return r==' '||r=='\t'}) { if len(clean([]rune(f)))>0 {q=append(q,[]rune(f))} } }
 var ls []line; var cur [][]rune
 room:=func() int { if len(ls)==0 {return width-i1}; return width-i2 }
 used:=func() int { u:=0; for i,x:=range cur { u+=wd(x); if i>0 {u++} }; return u }
 for len(q)>0 {
  x:=q[0]; q=q[1:]
  rest:=room()-used(); if len(cur)>0 {rest--}
  if wd(x)<=rest { cur=append(cur,clean(x)); continue }
  best:=-1
  for i,c:=range x { if c==0xad && wd(x[:i])>0 && wd(x[i+1:])>0 && wd(x[:i])+1<=rest { best=i } }
  if best>=0 { cur=append(cur,append(clean(x[:best]),'-')); ls=append(ls,line{cur}); cur=nil; q=append([][]rune{x[best+1:]},q...); continue }
  if len(cur)>0 { ls=append(ls,line{cur}); cur=nil; q=append([][]rune{x},q...); continue }
  // forced
  k:=0; t:=0; seen:=false
  for k<len(x) { c:=cw(x[k]); if c>0 && t+c>rest && seen {break}; if c>0 {seen=true}; t+=c; k++ }
  ls=append(ls,line{[][]rune{clean(x[:k])}}); if k<len(x) && len(clean(x[k:]))>0 { q=append([][]rune{x[k:]},q...) }
 }
 if len(cur)>0 {ls=append(ls,line{cur})}
 for n,l:=range ls {
  ind:=i2; if n==0 {ind=i1}
  tw:=0; for i,x:=range l.w { tw+=wd(x); if i>0 {tw++} }
  free:=width-ind-tw; if free<0 {free=0}
  var sb strings.Builder; sb.WriteString(strings.Repeat(" ",ind))
  if al=="right" {sb.WriteString(strings.Repeat(" ",free))}; if al=="center" {sb.WriteString(strings.Repeat(" ",free/2))}
  g:=len(l.w)-1; gaps:=make([]int,g); for i:=range gaps {gaps[i]=1}
  if al=="justify" && n<len(ls)-1 && g>0 { for i:=range gaps {gaps[i]+=free/g}; for i:=0;i<free%g;i++ { if n%2==0 {gaps[i]++} else {gaps[g-1-i]++} } }
  for i,x:=range l.w { if i>0 {sb.WriteString(strings.Repeat(" ",gaps[i-1]))}; sb.WriteString(string(x)) }
  fmt.Fprintln(out,sb.String())
 }
}
func main(){
 out=bufio.NewWriter(os.Stdout); defer out.Flush()
 b,_:=io.ReadAll(os.Stdin); L:=strings.Split(string(b),"\n"); if L[len(L)-1]=="" {L=L[:len(L)-1]}
 var p []string; pre,blank:=false,false
 fl:=func(){ if len(p)>0 {para(p)}; p=nil }
 for _,l:=range L {
  if pre { if l==".end" {pre=false;continue}
   var t []rune; c:=0; for _,r:=range l { if r=='\t' { t=append(t,' ');c++; for c%8!=0 {t=append(t,' ');c++} } else {t=append(t,r);c+=cw(r)} }
   k,s:=0,0; for k<len(t)&&s+cw(t[k])<=width {s+=cw(t[k]);k++}; fmt.Fprintln(out,string(t[:k])); continue }
  if strings.Trim(l," \t")=="" { fl(); if !blank {fmt.Fprintln(out)}; blank=true; continue }
  blank=false
  if l[0]!='.' {p=append(p,l);continue}
  fl(); f:=strings.Split(l," "); a,bb:=0,0
  switch { case f[0]==".width"&&len(f)==2: fmt.Sscan(f[1],&width)
  case f[0]==".indent"&&len(f)==3: fmt.Sscan(f[1],&a);fmt.Sscan(f[2],&bb);i1,i2=a,bb
  case l==".align left",l==".align right",l==".align center",l==".align justify": al=f[1]
  case l==".pre": pre=true
  case l==".break":
  default: fmt.Fprintln(out,"? "+l) } }
 fl()
}
