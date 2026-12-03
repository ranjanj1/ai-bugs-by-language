import sys,re,bisect
from datetime import date
MN=dict(zip('JAN FEB MAR APR MAY JUN JUL AUG SEP OCT NOV DEC'.split(),range(1,13)));DN=dict(zip('SUN MON TUE WED THU FRI SAT'.split(),range(7)))
EP=date(1970,1,1).toordinal();LO=date(1900,1,1).toordinal()-EP;HI=date(2199,12,31).toordinal()-EP
class Bad(Exception): pass
def num(s,names,lo,hi):
    if s in names: return names[s]
    if not re.fullmatch(r'[0-9]+',s): raise Bad
    v=int(s)
    if not lo<=v<=hi: raise Bad
    return v
def items(f,lo,hi,names,wrap,dow=False,special=None):
    S=set();sp=[]
    for it in f.split(','):
        if special:
            r=special(it)
            if r: sp.append(r); continue
        p=it.split('/')
        if len(p)>2: raise Bad
        k=1
        if len(p)==2:
            if not re.fullmatch('[0-9]+',p[1]) or not 1<=int(p[1])<=9999: raise Bad
            k=int(p[1])
        b=p[0];mx=6 if dow else hi
        if b=='*': seq=list(range(lo,mx+1))
        elif '-' in b:
            q=b.split('-')
            if len(q)!=2: raise Bad
            a,c=num(q[0],names,lo,hi),num(q[1],names,lo,hi)
            if dow:
                if a==7: a=0
                if a<=c: seq=[x%7 for x in range(a,c+1)]
                else: seq=list(range(a,7))+list(range(0,c+1))
            elif a<=c: seq=list(range(a,c+1))
            elif wrap: seq=list(range(a,hi+1))+list(range(lo,c+1))
            else: raise Bad
        else:
            a=num(b,names,lo,hi)
            if len(p)==1: seq=[a]
            else: seq=list(range(a,max(a,mx)+1))
            if dow: seq=[x%7 for x in seq]
        S|=set(seq[::k])
    return S,sp
def dim(y,m): return 31 if m==12 else (date(y,m+1,1)-date(y,m,1)).days
def domsp(it):
    if it=='L': return ('L',0)
    if it=='LW': return ('LW',)
    m=re.fullmatch(r'L-([0-9]+)',it)
    if m:
        if not 1<=int(m[1])<=30: raise Bad
        return ('L',int(m[1]))
    m=re.fullmatch(r'([0-9]+)W',it)
    if m:
        if not 1<=int(m[1])<=31: raise Bad
        return ('W',int(m[1]))
def dowsp(it):
    m=re.fullmatch(r'([0-9]+|[A-Z]{3})(?:#([0-9]+)|(L))',it)
    if m:
        d=num(m[1],DN,0,7)%7
        if m[2]:
            if not 1<=int(m[2])<=5: raise Bad
            return ('#',d,int(m[2]))
        return ('L',d)
def domday(r,y,m):
    n=dim(y,m)
    if r[0]=='L': return n-r[1]
    if r[0]=='LW':
        d=n
        while date(y,m,d).weekday()>4: d-=1
        return d
    if r[1]>n: return 0
    d=r[1];w=date(y,m,d).weekday()
    if w==5: return d-1 if d>1 else d+2
    if w==6: return d+1 if d<n else d-2
    return d
class J:
    def __init__(s,e):
        s.ev=0
        e=e.strip(' ').upper();f=e.split()
        if e.startswith('@'):
            m=re.fullmatch(r'@EVERY +([0-9]+)([SMH])',e)
            if m:
                n=int(m[1])
                if not 1<=n<=10**9: raise Bad
                s.ev=n*{'S':1,'M':60,'H':3600}[m[2]]; return
            w={'@YEARLY':'0 0 0 1 1 *','@MONTHLY':'0 0 0 1 * *','@WEEKLY':'0 0 0 * * 0','@DAILY':'0 0 0 * * *','@HOURLY':'0 0 * * * *'}
            if e not in w: raise Bad
            f=w[e].split()
        if len(f) not in(6,7): raise Bad
        sec,_=items(f[0],0,59,{},True);mi,_=items(f[1],0,59,{},True);h,_=items(f[2],0,23,{},True);mon,_=items(f[4],1,12,MN,True)
        yr=items(f[6],1900,2199,{},False)[0] if len(f)>6 else set(range(1900,2200))
        if f[3]=='?' and f[5]=='?': raise Bad
        dom,ds=(set(range(1,32)),[]) if f[3]=='?' else items(f[3],1,31,{},False,special=domsp)
        dow,ws=(set(range(7)),[]) if f[5]=='?' else items(f[5],0,7,DN,True,True,dowsp)
        either=f[3][0] not in'*?' and f[5][0] not in'*?'
        s.tod=sorted(a*3600+b*60+c for a in h for b in mi for c in sec) if len(h)*len(mi)*len(sec)<3000 else None
        s.h,s.m,s.s=sorted(h),sorted(mi),sorted(sec)
        s.n=len(h)*len(mi)*len(sec)
        days=[]
        for y in sorted(yr):
            for mo in sorted(mon):
                A=dom|{domday(r,y,mo) for r in ds};n=dim(y,mo);fw=(date(y,mo,1).weekday()+1)%7;base=date(y,mo,1).toordinal()-EP-1
                for d in range(1,n+1):
                    w=(fw+d-1)%7
                    b=w in dow or any(x[1]==w and ((d-1)//7+1==x[2] if x[0]=='#' else d>n-7) for x in ws)
                    a=d in A
                    if (a or b) if either else (a and b): days.append(base+d)
        s.days=days
    def below(s,t):  # number of runs in tod < t
        H,r=divmod(t,3600);M,S=divmod(r,60)
        b=bisect.bisect_left
        i=b(s.h,H);c=i*len(s.m)*len(s.s)
        if i<len(s.h) and s.h[i]==H:
            j=b(s.m,M);c+=j*len(s.s)
            if j<len(s.m) and s.m[j]==M: c+=b(s.s,S)
        return c
    def rank(s,t):  # runs before instant t
        if s.ev:
            lo=LO*86400; t=min(max(t,lo),(HI+1)*86400)
            return -(-t//s.ev)-(-(-lo//s.ev))
        d,r=divmod(t,86400);i=bisect.bisect_left(s.days,d);c=i*s.n
        if i<len(s.days) and s.days[i]==d: c+=s.below(r)
        return c
    def kth(s,k):
        if k<0: return None
        if s.ev:
            t=(-(-LO*86400//s.ev)+k)*s.ev
            return t if t<(HI+1)*86400 else None
        if k>=len(s.days)*s.n: return None
        q,r=divmod(k,s.n);a,r=divmod(r,len(s.m)*len(s.s));b,c=divmod(r,len(s.s))
        return s.days[q]*86400+s.h[a]*3600+s.m[b]*60+s.s[c]
def pt(a,b): return (date(int(a[:4]),int(a[5:7]),int(a[8:])).toordinal()-EP)*86400+int(b[:2])*3600+int(b[3:5])*60+int(b[6:])
def ft(t):
    d,r=divmod(t,86400);return '%s %02d:%02d:%02d'%(date.fromordinal(d+EP).isoformat(),r//3600,r//60%60,r%60)
memo={}
def job(e):
    if e not in memo:
        try: memo[e]=J(e)
        except Bad: memo[e]=None
    return memo[e]
out=[]
for l in sys.stdin:
    l=l.rstrip('\n')
    if not l: continue
    c=l.split(' ')[0]
    if c=='NEXT':
        _,n,a,b,e=l.split(' ',4);j=job(e)
        if not j: out.append('BAD'); continue
        k=j.rank(pt(a,b))
        for i in range(int(n)):
            t=j.kth(k+i)
            if t is None: out.append('END'); break
            out.append(ft(t))
    elif c=='COUNT':
        _,a,b,x,y,e=l.split(' ',5);j=job(e)
        out.append('BAD' if not j else str(max(0,j.rank(pt(x,y))-j.rank(pt(a,b)))))
    else:
        _,a,b,e=l.split(' ',3);j=job(e)
        if not j: out.append('BAD'); continue
        t=j.kth(j.rank(pt(a,b))-1);out.append('NONE' if t is None else ft(t))
print('\n'.join(out))
