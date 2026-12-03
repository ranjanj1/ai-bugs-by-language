import sys
from fractions import Fraction as Fr
from datetime import date,timedelta
def pd(s): return date(int(s[:4]),int(s[5:7]),int(s[8:]))
def cents(s): a,b=s.split('.'); return int(a+b)
def pct(s): return Fr(s)/100
def rnd(x):
    n=abs(x); r=(2*n.numerator+n.denominator)//(2*n.denominator)
    return -r if x<0 else r
def leap(y): return y%4==0 and (y%100!=0 or y%400==0)
def dim(y,m): return [31,29 if leap(y) else 28,31,30,31,30,31,31,30,31,30,31][m-1]
def yf(b,a,c):
    if b=='30/360':
        d1=min(a.day,30); d2=30 if c.day==31 and d1==30 else c.day
        return Fr(360*(c.year-a.year)+30*(c.month-a.month)+d2-d1,360)
    n=(c-a).days
    if b!='ACT/ACT': return Fr(n,int(b[4:]))
    t=Fr(0)
    while a<c:
        e=min(c,date(a.year+1,1,1)); t+=Fr((e-a).days,366 if leap(a.year) else 365); a=e
    return t
def fm(v): s='%03d'%abs(v); return ('-' if v<0 else '')+s[:-2]+'.'+s[-2:]
def plan(h,opt,out):
    name,amt,st,rate,basis=h[1],cents(h[2]),pd(h[3]),pct(h[4]),h[5]
    k=1;eom=False;n=0;meth=None;p=0;skip=set();rates={};extra=[];fee=0;up=0;stop=None
    for f in opt:
        c=f[0]
        if c=='TERM': n=int(f[1])
        elif c=='EVERY': k=int(f[1])
        elif c=='EOM': eom=True
        elif c=='METHOD': meth=f[1]; p=cents(f[2]) if len(f)>2 else 0
        elif c=='SKIP': skip={int(x) for x in f[1:]}
        elif c=='RATE': rates[pd(f[1])]=pct(f[2])
        elif c=='EXTRA': extra.append((pd(f[1]),len(extra),cents(f[2])))
        elif c=='FEE': fee=cents(f[1])
        elif c=='ROUNDUP': up=cents(f[1])
        elif c=='STOP': stop=int(f[1])
    extra.sort(); out.append(name)
    last=eom and st.day==dim(st.year,st.month)
    def due(i):
        m=st.month-1+i*k; y=st.year+m//12; m=m%12+1
        return date(y,m,dim(y,m) if last else min(st.day,dim(y,m)))
    bal=amt;ti=tt=0;prev=st;ld=st;x=0;tx=0
    def rate_at(d):
        r=rate
        for q in sorted(rates):
            if q<=d: r=rates[q]
        return r
    for i in range(1,n+1):
        d=due(i); acc=Fr(0); a=prev
        # breakpoints in [prev,d)
        while 1:
            while x<len(extra) and extra[x][0]<=a and extra[x][0]<d:
                t=min(extra[x][2],bal); bal-=t; tx+=t; x+=1
            nxt=[d]+[q for q in rates if a<q<d]+([extra[x][0]] if x<len(extra) and extra[x][0]<d else [])
            b=min(nxt)
            acc+=bal*rate_at(a)*(yf(basis,a,b)); a=b
            if a>=d: break
        it=rnd(acc)
        if bal==0 and it==0: break
        ti+=it; ld=d
        if i in skip and i!=n and i!=stop:
            bal+=it; out.append(f'{i} {d} {fm(it)} SKIPPED {fm(bal)}')
        else:
            if meth=='level': pr=min(p-it,bal)
            elif meth=='equal': pr=min(rnd(Fr(amt,n)),bal)
            else: pr=0
            if i==n or i==stop: pr=bal
            elif up:
                t=it+pr+fee; t2=-(-t//up)*up; pr=min(bal,pr+t2-t) 
            bal-=pr; tot=it+pr+fee; tt+=tot
            out.append(f'{i} {d} {fm(it)} {fm(pr)} {fm(fee)} {fm(tot)} {fm(bal)}')
        prev=d
    out.append(f'TOTAL {fm(ti)} {fm(tt+tx)} {(ld-st).days}')
out=[];h=None
for l in sys.stdin:
    f=l.split()
    if not f: continue
    if f[0]=='LOAN': h=f;opt=[]
    elif f[0]=='END': plan(h,opt,out)
    else: opt.append(f)
print('\n'.join(out))
