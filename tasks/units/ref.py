import sys,re
from fractions import Fraction as F
class Er(Exception): pass
BASE=['m','kg','s','A','K','mol','bit'];Z=(F(0),)*7
U={b:(F(1),tuple(F(int(i==j)) for j in range(7))) for i,b in enumerate(BASE)};PX={};V={}
TK=re.compile(r' *(?:([0-9]+(?:\.[0-9]+)?(?:e[+-]?[0-9]+)?)|(\$[A-Za-z]+)|([A-Za-z]+)|([-+*/^()=,]))')
def lex(s):
    s=s.rstrip(' ');i=0;o=[]
    while i<len(s):
        m=TK.match(s,i)
        if not m: raise Er('SYNTAX')
        k=m.lastindex;o.append(('nvwo'[k-1],m[k]));i=m.end()
    o.append(('e',''));return o
def unit(n):
    def one(n):
        if n in U: return U[n]
        for k in range(len(n)-1,0,-1):
            if n[:k] in PX and n[k:] in U: v,d=U[n[k:]]; return (v*PX[n[:k]],d)
    r=one(n)
    if r is None and len(n)>1 and n.endswith('s'): r=one(n[:-1])
    return r
class P:
    def __init__(s,t): s.t=t;s.i=0;s.bad=False
    def pk(s): return s.t[s.i]
    def op(s,*v):
        if s.t[s.i][0]=='o' and s.t[s.i][1] in v: s.i+=1; return s.t[s.i-1][1]
    def need(s,v):
        if not s.op(v): raise Er('SYNTAX')
    def sum(s):
        a=s.prod()
        while 1:
            o=s.op('+','-')
            if not o: return a
            a=(o,a,s.prod())
    def prod(s):
        a=s.fac()
        while 1:
            o=s.op('*','/')
            if not o and s.pk()==('w','per'): s.i+=1;o='/'
            if not o: return a
            a=(o,a,s.fac())
    def fac(s):
        o=s.op('-','+')
        if o: e=s.fac(); return ('neg',e) if o=='-' else e
        a=s.pw()
        while (s.pk()[0] in'vw' and s.pk()[0]!='e' and s.pk()!=('w','per') and s.pk()!=('w','IN')) or s.pk()==('o','('): a=('*',a,s.pw())
        if s.pk()[0]=='n': raise Er('SYNTAX')
        return a
    def pw(s):
        a=s.atom()
        if s.op('^'):
            def whole():
                n=bool(s.op('-'));k,v=s.pk()
                if k!='n' or not v.isdigit(): raise Er('SYNTAX')
                s.i+=1; return -int(v) if n else int(v)
            if s.op('('):
                p=whole();s.need('/');k,v=s.pk()
                if k!='n' or not v.isdigit() or int(v)==0: raise Er('SYNTAX')
                s.i+=1;s.need(')');e=F(p,int(v))
            else: e=F(whole())
            return ('^',a,e)
        return a
    def atom(s):
        k,v=s.pk();s.i+=1
        if k=='n': return ('k',(F(v),Z))
        if k=='v':
            if v not in V: s.bad=True; return ('k',(F(1),Z))
            return ('k',V[v])
        if k=='w':
            if v in('sqrt','abs') and s.pk()==('o','('):
                s.i+=1;e=s.sum();s.need(')'); return ('^',e,F(1,2)) if v=='sqrt' else ('abs',e)
            if v in('per','IN'): raise Er('SYNTAX')
            u=unit(v)
            if u is None: s.bad=True; return ('k',(F(1),Z))
            return ('k',u)
        if k=='o' and v=='(':
            e=s.sum();s.need(')'); return e
        raise Er('SYNTAX')
def iroot(n,q):
    if n<2: return n
    x=1<<(-(-n.bit_length()//q))
    while 1:
        y=((q-1)*x+n//x**(q-1))//q
        if y>=x: break
        x=y
    return x if x**q==n else None
def power(a,e):
    v,d=a;p,q=e.numerator,e.denominator;nd=tuple(x*e for x in d)
    if v==0 and e<0: raise Er('DIVZERO')
    if q==1: return (v**p,nd)
    if v<0 and q%2==0: raise Er('DOMAIN')
    s=-1 if v<0 else 1;n,m=iroot(abs(v.numerator),q),iroot(v.denominator,q)
    if n is None or m is None: raise Er('IRRATIONAL')
    return ((F(n,m)*s)**p if not(v==0 and p==0) else F(1),nd)
def ev(e):
    k=e[0]
    if k=='k': return e[1]
    if k=='neg': v,d=ev(e[1]); return (-v,d)
    if k=='abs': v,d=ev(e[1]); return (abs(v),d)
    if k=='^': return power(ev(e[1]),e[2])
    a=ev(e[1]);b=ev(e[2])
    if k in'+-':
        if a[1]!=b[1]: raise Er('DIMENSION')
        return (a[0]+b[0] if k=='+' else a[0]-b[0],a[1])
    if k=='*': return (a[0]*b[0],tuple(x+y for x,y in zip(a[1],b[1])))
    if b[0]==0: raise Er('DIVZERO')
    return (a[0]/b[0],tuple(x-y for x,y in zip(a[1],b[1])))
def rnd(v):
    if v==0: return F(0),0
    a=abs(v);x=len(str(a.numerator))-len(str(a.denominator))
    while a>=F(10)**(x+1): x+=1
    while a<F(10)**x: x-=1
    s=F(10)**(x-11);n=round(a/s)
    if n==10**12: x+=1
    return F(n)*s*(1 if v>0 else -1),x
def plain(v):
    n=abs(v);k=0
    while n.denominator!=1: n*=10;k+=1
    s=str(n.numerator).rjust(k+1,'0')
    return ('-' if v<0 else '')+(s[:-k]+'.'+s[-k:] if k else s)
def num(v):
    r,x=rnd(v)
    if r==0: return '0'
    if x<-6 or x>14:
        m=r/F(10)**x; return plain(m)+'e%d'%x
    return plain(r)
def xs(e): return '' if e==1 else '^%d'%e if e.denominator==1 else '^(%d/%d)'%(e.numerator,e.denominator)
def run(l):
    w,_,r=l.partition(' ')
    if w in('UNIT','PREFIX','LET'):
        m=re.match(r' *(\$?[A-Za-z]+) *=(.*)$',r)
        if not m: raise Er('SYNTAX')
        n=m[1]
        if (n[0]=='$')!=(w=='LET') or len(n.lstrip('$'))>12 or n in('per','IN'): raise Er('SYNTAX')
        p=P(lex(m[2]));e=p.sum()
        if p.pk()[0]!='e': raise Er('SYNTAX')
        if p.bad or w=='UNIT' and n in U or w=='PREFIX' and n in PX: raise Er('NAME')
        v=ev(e)
        if w=='LET': V[n]=v
        elif w=='UNIT': U[n]=v
        else:
            if v[1]!=Z: raise Er('DIMENSION')
            if v[0]==0: raise Er('DIVZERO')
            PX[n]=v[0]
        return None
    if w!='SHOW': raise Er('SYNTAX')
    p=P(lex(r));e=p.sum();us=[]
    if p.pk()==('w','IN'):
        p.i+=1
        while 1:
            k,n=p.pk()
            if k!='w' or n in('per','IN'): raise Er('SYNTAX')
            p.i+=1;us.append(n)
            if not p.op(','): break
    if p.pk()[0]!='e': raise Er('SYNTAX')
    q=[unit(n) for n in us]
    if p.bad or None in q: raise Er('NAME')
    v,d=ev(e)
    if not us: return ' '.join([num(v)]+[b+xs(x) for b,x in zip(BASE,d) if x!=0])
    if any(x[1]!=d for x in q): raise Er('DIMENSION')
    if len(q)==1:
        if q[0][0]==0: raise Er('UNITS')
        return num(v/q[0][0])+' '+us[0]
    for a,b in zip(q,q[1:]):
        if b[0]==0 or (a[0]/b[0]).denominator!=1 or a[0]/b[0]<1: raise Er('UNITS')
    if q[-1][0]==0: raise Er('UNITS')
    t=rnd(abs(v/q[-1][0]))[0];neg=v/q[-1][0]<0;o=[]
    for n,x in zip(us[:-1],q[:-1]):
        k=x[0]/q[-1][0];c=t//k;t-=c*k
        if c: o.append('%d %s'%(c,n))
    o.append(plain(t)+' '+us[-1])
    return ('-' if neg and (len(o)>1 or t!=0) else '')+' '.join(o)
out=[]
for l in sys.stdin:
    l=l.rstrip('\n')
    if not l: continue
    try:
        r=run(l)
        if r is not None: out.append(r)
    except Er as e: out.append('ERROR '+e.args[0])
print('\n'.join(out))
