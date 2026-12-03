import sys,re
from math import isqrt
# value: ('n',sign,coef,exp) | ('i',sign) | ('q',)
NaN=('q',)
P=28;M='HALF_EVEN'
class Bad(Exception): pass
def up(mode,sign,q,r,d):  # round |v| = q + r/d
    if r==0: return q
    h=2*r-d
    u={'UP':True,'DOWN':False,'CEILING':sign==0,'FLOOR':sign==1,'HALF_UP':h>=0,'HALF_DOWN':h>0,'HALF_EVEN':h>0 or h==0 and q&1}[mode]
    return q+1 if u else q
def nd(c): return len(str(c))
def fin(s,c,e):
    if c==0: return ('n',s,0,max(-9999,min(9999,e)))
    x=e+nd(c)-1
    if x>9999: return ('i',s)
    if x<-9999: return ('n',s,0,-9999)
    return ('n',s,c,e)
def rnd(s,c,e,extra=0,mode=None):  # extra: 1 if a nonzero tail below c exists (sticky)
    mode=mode or M
    k=nd(c)-P
    if c and k>0:
        d=10**k; q,r=divmod(c,d); r=r*2+extra; c=up(mode,s,q,r,2*d); e+=k
        if nd(c)>P: c//=10; e+=1
    return fin(s,c,e)
def R(v): return rnd(*v[1:]) if v[0]=='n' else v
def add(a,b):
    if a==NaN or b==NaN: return NaN
    if a[0]=='i' or b[0]=='i':
        if a[0]==b[0]=='i': return a if a[1]==b[1] else NaN
        return a if a[0]=='i' else b
    e=min(a[3],b[3]); x=a[2]*10**(a[3]-e)*(-1 if a[1] else 1)+b[2]*10**(b[3]-e)*(-1 if b[1] else 1)
    if x==0:
        s=1 if a[1] and b[1] or a[1]!=b[1] and M=='FLOOR' else 0
        return fin(s,0,e)
    return rnd(int(x<0),abs(x),e)
def flip(a): return a if a==NaN else (a[0],1-a[1])+a[2:]
def mul(a,b):
    if a==NaN or b==NaN: return NaN
    s=a[1]^b[1]
    if a[0]=='i' or b[0]=='i':
        o=b if a[0]=='i' else a
        return NaN if o[0]=='n' and o[2]==0 else ('i',s)
    return rnd(s,a[2]*b[2],a[3]+b[3])
def divide(s,n,d,e):
    # n/d * 10^e ; exact with at most P digits -> exponent closest to e
    k=0
    L=P+3+max(0,nd(d)-nd(n))
    q,r=divmod(n*10**L,d)
    if r==0:
        c,x=q,e-L
        while x<e and c%10==0: c//=10;x+=1
        # minimal length
        t,y=c,x
        while t%10==0: t//=10; y+=1
        if nd(t)<=P:
            while nd(c)>P: c//=10; x+=1
            return fin(s,c,x)
    return rnd(s,q,e-L,1 if r else 0)
def div(a,b):
    if a==NaN or b==NaN: return NaN
    s=a[1]^b[1]
    if a[0]=='i': return NaN if b[0]=='i' else ('i',s)
    if b[0]=='i': return ('n',s,0,-9999)
    if b[2]==0: return NaN if a[2]==0 else ('i',s)
    if a[2]==0: return fin(s,0,a[3]-b[3])
    return divide(s,a[2],b[2],a[3]-b[3])
def idiv(a,b,want):
    if a==NaN or b==NaN: return NaN
    s=a[1]^b[1]
    if a[0]=='i': return NaN if want=='%' or b[0]=='i' else ('i',s)
    if b[0]=='i': return ('n',s,0,0) if want=='/' else R(a)
    if b[2]==0:
        if want=='%' or a[2]==0: return NaN
        return ('i',s)
    e=min(a[3],b[3]); x=a[2]*10**(a[3]-e);y=b[2]*10**(b[3]-e); q,r=divmod(x,y)
    if q and nd(q)>P: return NaN
    return ('n',s,q,0) if want=='/' else rnd(a[1],r,e)
def whole(v):
    if v[0]!='n': return None
    if v[3]>=0:
        if v[2] and v[3]>6: return None
        x=v[2]*10**v[3]
    else:
        q,r=divmod(v[2],10**-v[3])
        if r: return None
        x=q
    return -x if v[1] else x
def power(a,b):
    if a==NaN or b==NaN: return NaN
    k=whole(b)
    if k is None or not -999<=k<=999: return NaN
    if k==0: return NaN if a[0]=='n' and a[2]==0 else ('n',0,1,0)
    s=a[1] if k&1 else 0
    if a[0]=='i': return ('i',s) if k>0 else ('n',s,0,0)
    if a[2]==0: return fin(s,0,a[3]*k) if k>0 else ('i',s)
    c=a[2]**abs(k);e=a[3]*abs(k)
    if k>0: return rnd(s,c,e)
    return divide(s,1,c,-e)
def cmpv(a,b):
    def key(v):
        return (2*(1-2*v[1]),) if v[0]=='i' else (0,)
    if a[0]=='i' or b[0]=='i': x,y=key(a),key(b); return (x>y)-(x<y)
    e=min(a[3],b[3]); x=a[2]*10**(a[3]-e)*(1-2*a[1]);y=b[2]*10**(b[3]-e)*(1-2*b[1]); return (x>y)-(x<y)
def fn(f,A):
    if f=='abs':
        a=A[0]; return a if a==NaN else R((a[0],0)+a[2:])
    if f=='neg': return flip(A[0])
    if f=='strip':
        a=A[0]
        if a[0]!='n': return a
        if a[2]==0: return ('n',a[1],0,0)
        c,e=a[2],a[3]
        while c%10==0: c//=10;e+=1
        return ('n',a[1],c,e)
    if f=='sqrt':
        a=A[0]
        if a==NaN: return NaN
        if a[0]=='n' and a[2]==0: return fin(a[1],0,a[3]//2)
        if a[1]: return NaN
        if a[0]=='i': return a
        c,e=a[2],a[3];id=e//2
        if e%2: c*=10
        h=e//2   # sqrt = sqrt(c)*10^h
        k=max(0,P+2-(nd(c)+1)//2); 
        r=isqrt(c*100**k); ex=r*r==c*100**k
        if ex:
            t,y=r,h-k
            while y<id and t%10==0: t//=10;y+=1
            u,z=t,y
            while u%10==0: u//=10;z+=1
            if nd(u)<=P:
                while nd(t)>P: t//=10;y+=1
                return fin(0,t,y)
        return rnd(0,r,h-k,0 if ex else 1,'HALF_EVEN')
    if NaN in A: return NaN
    a,b=A
    if f=='round':
        k=whole(b)
        if k is None or not -99<=k<=99: return NaN
        if a[0]=='i': return a
        if a[3]>=-k: c=a[2]*10**(a[3]+k) if a[2] else 0
        else:
            d=10**(-k-a[3]); q,r=divmod(a[2],d); c=up(M,a[1],q,r,d)
        if c and nd(c)>P: return NaN
        return fin(a[1],c,-k)
    c=cmpv(a,b)
    if f=='cmp': return ('n',int(c<0),abs(c),0)
    if f=='min': return R(b if c>0 else a)
    return R(b if c<0 else a)
FN={'abs':1,'neg':1,'strip':1,'sqrt':1,'round':2,'cmp':2,'min':2,'max':2}
TK=re.compile(r' *(?:((?:[0-9]+\.?[0-9]*|\.[0-9]+)(?:[eE][+-]?[0-9]+)?)|([A-Za-z]+)|(//|[-+*/%^(),]))')
def lex(s):
    s=s.rstrip(' ');o=[];i=0
    while i<len(s):
        m=TK.match(s,i)
        if not m: raise Bad
        if m[1]:
            ee=re.search('[eE]',m[1])
            if ee and len(re.sub('^[+-]','',m[1][ee.end():]))>4: raise Bad
            o.append(('n',m[1]))
        else: o.append(('w',m[2]) if m[2] else ('o',m[3]))
        i=m.end()
    o.append(('e',''));return o
V={}
class Ps:
    def __init__(s,t): s.t=t;s.i=0
    def op(s,*v):
        if s.t[s.i][0]=='o' and s.t[s.i][1] in v: s.i+=1; return s.t[s.i-1][1]
    def ex(s):
        a=s.tm()
        while 1:
            o=s.op('+','-')
            if not o: return a
            a=(o,a,s.tm())
    def tm(s):
        a=s.sg()
        while 1:
            o=s.op('*','/','//','%')
            if not o: return a
            a=(o,a,s.sg())
    def sg(s):
        o=s.op('-','+')
        if o: return ('u'+o,s.sg())
        a=s.pr()
        if s.op('^'): return ('^',a,s.sg())
        return a
    def pr(s):
        k,v=s.t[s.i];s.i+=1
        if k=='n': return ('lit',v)
        if k=='o' and v=='(':
            e=s.ex()
            if not s.op(')'): raise Bad
            return e
        if k=='w':
            if v in FN:
                if not s.op('('): raise Bad
                A=[s.ex()]
                while s.op(','): A.append(s.ex())
                if not s.op(')') or len(A)!=FN[v]: raise Bad
                return ('fn',v,A)
            if v.lower() in('nan','inf'): return ('val',NaN if v.lower()=='nan' else ('i',0))
            if v not in V: raise Bad
            return ('val',V[v])
        raise Bad
def lit(s):
    m=re.match(r'([0-9]*)\.?([0-9]*)(?:[eE]([+-]?[0-9]+))?$',s)
    return rnd(0,int(m[1]+m[2]),int(m[3] or 0)-len(m[2]))
def ev(e):
    t=e[0]
    if t=='lit': return lit(e[1])
    if t=='val': return e[1]
    if t=='fn': return fn(e[1],[ev(x) for x in e[2]])
    if t in('u-','u+'):
        a=ev(e[1])
        if a==NaN: return a
        if a[0]=='n' and a[2]==0: return ('n',0)+R(a)[2:]
        return R(flip(a) if t=='u-' else a)
    a,b=ev(e[1]),ev(e[2])
    if t=='+': return add(a,b)
    if t=='-': return add(a,flip(b))
    if t=='*': return mul(a,b)
    if t=='/': return div(a,b)
    if t=='//': return idiv(a,b,'/')
    if t=='%': return idiv(a,b,'%')
    return power(a,b)
def show(v):
    if v==NaN: return 'NaN'
    s='-' if v[1] else ''
    if v[0]=='i': return s+'Infinity'
    D=str(v[2]);e=v[3];x=e+len(D)-1
    if e<=0 and x>=-6:
        if e==0: return s+D
        D=D.rjust(-e+1,'0'); return s+D[:e]+'.'+D[e:]
    return s+D[0]+('.'+D[1:] if len(D)>1 else '')+'E'+('%+d'%x)
sys.set_int_max_str_digits(0)
out=[]
for l in sys.stdin:
    l=l.rstrip('\n')
    if not l.strip(): continue
    w=l.split()
    if w[0]=='PREC' and len(w)==2: P=int(w[1]); continue
    if w[0]=='ROUND' and len(w)==2: M=w[1]; continue
    try:
        nm=None
        if w[0]=='LET':
            m=re.match(r' *LET +([A-Za-z]+)(?: +|(?=[^A-Za-z ]))(.*)$',l)
            if not m: raise Bad
            nm=m[1];l=m[2]
            if nm in FN or nm.lower() in('nan','inf'): raise Bad
        p=Ps(lex(l));e=p.ex()
        if p.t[p.i][0]!='e': raise Bad
        v=ev(e)
        if nm: V[nm]=v
        else: out.append(show(v))
    except Bad: out.append('ERROR')
print('\n'.join(out))
