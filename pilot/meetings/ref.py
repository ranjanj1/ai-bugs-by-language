import sys
from datetime import date, timedelta
EP=date(1970,1,1).toordinal()
DN=['MO','TU','WE','TH','FR','SA','SU']
def off(s):
    v=int(s[1:3])*60+int(s[4:6]); return -v if s[0]=='-' else v
def dm(y,m): return 31 if m==12 else (date(y,m+1,1)-date(y,m,1)).days
class Z:
    def __init__(s,f):
        if f[0]=='FIXED': s.std=s.dst=off(f[2]); s.fixed=True; return
        s.fixed=False; s.std=off(f[2]); s.dst=off(f[3]); s.a=s.p(f[4]); s.b=s.p(f[5]); s.c={}
    def p(s,x):
        l,t=x.split('/'); m,w,d=map(int,l.split('.')); return m,w,d,int(t[:2])*60+int(t[3:])
    def day(s,y,r):
        m,w,d,t=r
        if w==5:
            o=date(y,m,dm(y,m)); o-=timedelta((o.isoweekday()%7-d)%7)
        else:
            o=date(y,m,1); o+=timedelta((d-o.isoweekday()%7)%7+7*(w-1))
        return (o.toordinal()-EP)*1440+t
    def trans(s,y):
        if y not in s.c: s.c[y]=(s.day(y,s.a)-s.std, s.day(y,s.b)-s.dst)
        return s.c[y]
    def offset(s,u):
        if s.fixed: return s.std
        y=date.fromordinal((u+s.std)//1440+EP).year
        ev=[]
        for k in (y-1,y,y+1):
            a,b=s.trans(k); ev+=[(a,s.dst),(b,s.std)]
        ev.sort(); r=None
        for t,o in ev:
            if t<=u: r=o
        return r
    def toutc(s,l):
        if s.fixed: return l-s.std
        # dst first (earlier instant), valid if offset(u)==that
        for o in (s.dst,s.std):
            u=l-o
            if s.offset(u)==o: return u
        return l-s.std   # gap: local + gap
def pd(s): return date(int(s[:4]),int(s[5:7]),int(s[8:]))
def fmt(m):
    d=date.fromordinal(m//1440+EP); r=m%1440
    return '%04d-%02d-%02dT%02d:%02d'%(d.year,d.month,d.day,r//60,r%60)
def fo(o):
    a=abs(o); return '%s%02d:%02d'%('-' if o<0 else '+',a//60,a%60)
def pinst(s): return (pd(s[:10]).toordinal()-EP)*1440+int(s[11:13])*60+int(s[14:16])
def gen(m):
    r=m['rule'].split('/'); k=int(r[1]); d0=m['d']
    if r[0]=='D':
        d=d0
        while True: yield d; d+=timedelta(k)
    if r[0]=='W':
        ds=sorted(DN.index(x) for x in r[2].split(',')); w=d0-timedelta(d0.weekday())
        while True:
            for x in ds:
                e=w+timedelta(x)
                if e>=d0: yield e
            w+=timedelta(7*k)
    y,mo=d0.year,d0.month
    while True:
        e=None; n=dm(y,mo)
        if r[0]=='M':
            if int(r[2])<=n: e=date(y,mo,int(r[2]))
        else:
            w=int(r[2][:-2]); wd=DN.index(r[2][-2:])
            c=[x for x in range(1,n+1) if date(y,mo,x).weekday()==wd]
            if w>0 and w<=len(c): e=date(y,mo,c[w-1])
            if w<0 and -w<=len(c): e=date(y,mo,c[w])
        if e and e>=d0: yield e
        mo+=k
        while mo>12: mo-=12; y+=1
def occ(m,f,t):
    n=0
    for d in gen(m):
        n+=1
        if m['count'] and n>m['count']: return
        if m['until'] and d>m['until']: return
        l=(d.toordinal()-EP)*1440+m['t']
        if l-2000>t: return
        if d in m['ex']: continue
        if l+m['min']+3000<f: continue
        u=m['z'].toutc(l); e=u+m['min']
        if u<t and e>f: yield u,m['id'],e,m['z']
Zs={};M=[];out=[]
for line in sys.stdin:
    f=line.split()
    if not f: continue
    if f[0] in('FIXED','ZONE'): Zs[f[1]]=Z(f)
    elif f[0]=='MEET':
        m=dict(id=f[1],z=Zs[f[2]],d=pd(f[3]),t=int(f[4][:2])*60+int(f[4][3:]),min=int(f[5]),rule=f[6],count=0,until=None,ex=set())
        i=7
        while i<len(f):
            if f[i]=='COUNT': m['count']=int(f[i+1])
            elif f[i]=='UNTIL': m['until']=pd(f[i+1])
            else: m['ex']={pd(x) for x in f[i+1].split(',')}
            i+=2
        M.append(m)
    else:
        a,b=pinst(f[1]),pinst(f[2])
        L=sorted([x for m in M for x in occ(m,a,b)],key=lambda x:(x[0],x[1]))
        if f[0]=='RANGE':
            if not L: out.append('NONE')
            for u,i,e,z in L:
                o1,o2=z.offset(u),z.offset(e)
                out.append(f'{i} {fmt(u)}Z {fmt(e)}Z {fmt(u+o1)}{fo(o1)} {fmt(e+o2)}{fo(o2)}')
        else:
            import heapq
            h=[];c=0
            for u,i,e,z in L:
                while h and h[0]<=u: heapq.heappop(h)
                c+=len(h); heapq.heappush(h,e)
            out.append(str(c))
print('\n'.join(out))
