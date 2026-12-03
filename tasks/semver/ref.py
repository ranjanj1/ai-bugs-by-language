import sys,re
class Bad(Exception): pass
N=r'(?:0|[1-9][0-9]*)'
PRE=r'(?:(?:0|[1-9][0-9]*|[0-9]*[A-Za-z-][0-9A-Za-z-]*)(?:\.(?:0|[1-9][0-9]*|[0-9]*[A-Za-z-][0-9A-Za-z-]*))*)'
BLD=r'(?:[0-9A-Za-z-]+(?:\.[0-9A-Za-z-]+)*)'
VER=re.compile(rf'({N})\.({N})\.({N})(?:-({PRE}))?(?:\+({BLD}))?')
def pk(p): return tuple((0,int(x),'') if x.isdigit() else (1,0,x) for x in p.split('.'))
def mk(a,b,c,p=None): return ((a,b,c),(1,) if p is None else (0,pk(p)))
def ver(s):
    m=VER.fullmatch(s)
    if not m or any(len(m[i])>30 for i in(1,2,3)): raise Bad
    return mk(int(m[1]),int(m[2]),int(m[3]),m[4])
PART=re.compile(rf'v?({N}|[xX*])(?:\.({N}|[xX*])(?:\.({N}|[xX*])(?:-({PRE}))?(?:\+{BLD})?)?)?')
def partial(s):
    m=PART.fullmatch(s)
    if not m: raise Bad
    ps=[]
    for i in(1,2,3):
        if m[i] is None or m[i] in'xX*': break
        if len(m[i])>30: raise Bad
        ps.append(int(m[i]))
    if len(ps)<3 and ('-' in s or '+' in s): raise Bad
    return ps,m[4]
ZP='0'
def nxt(ps): return mk(*([x for x in ps[:-1]]+[ps[-1]+1]+[0]*(3-len(ps))),ZP)
ANY=[];NO=[('<',mk(0,0,0,ZP))]
def cond(op,s):
    ps,p=partial(s);n=len(ps);lo=mk(*(ps+[0]*(3-n)),p if n==3 else None);tag=ps and n==3 and p is not None and tuple(ps)
    if n==0: r=NO if op in('>','<') else ANY
    elif op in('','='): r=[('=',lo)] if n==3 else [('>=',lo),('<',nxt(ps))]
    elif op=='>=': r=[('>=',lo)]
    elif op=='<': r=[('<',lo if n==3 else mk(*(ps+[0]*(3-n)),ZP))]
    elif op=='>': r=[('>',lo)] if n==3 else [('>=',mk(*(ps[:-1]+[ps[-1]+1]+[0]*(3-n))))]
    elif op=='<=': r=[('<=',lo)] if n==3 else [('<',nxt(ps))]
    elif op=='~': r=[('>=',lo),('<',nxt(ps[:2]))]
    else:
        k=next((i for i,x in enumerate(ps) if x>0),n-1); r=[('>=',lo),('<',nxt(ps[:k+1]))]
    return r,[tag] if tag else []
def rng(s):
    alts=[]
    for a in s.split('||'):
        C=[];T=[];a=a.strip(' ')
        toks=re.findall(r'(?:>=|<=|>|<|=|~|\^) *[^ ]+|[^ ]+',a);i=0
        while i<len(toks):
            if i+2<len(toks) and toks[i+1]=='-':
                if toks[i][0] in'><=~^' or toks[i+2][0] in'><=~^': raise Bad
                x,px=partial(toks[i]);y,py=partial(toks[i+2])
                if x: C.append(('>=',mk(*(x+[0]*(3-len(x))),px if len(x)==3 else None)))
                if len(y)==3: C.append(('<=',mk(*y,py)))
                elif y: C.append(('<',nxt(y)))
                T+=[tuple(q) for q,p in((x,px),(y,py)) if p is not None]; i+=3;continue
            m=re.fullmatch(r'(>=|<=|>|<|=|~|\^|) *(.*)',toks[i]);r,t=cond(m[1],m[2]);C+=r;T+=t;i+=1
        alts.append((C,T))
    return alts
def fits(v,R):
    for C,T in R:
        if v[1][0]==0 and v[0] not in T: continue
        if all({'=':v==w,'<':v<w,'<=':v<=w,'>':v>w,'>=':v>=w}[o] for o,w in C): return True
    return False
DB={}
def deps(s):
    o=[]
    for d in s.split(';'):
        n,_,r=d.strip(' ').partition(' '); o.append((n,rng(r)))
    return o
def solve(req):
    ch={}
    def rec(dem):
        todo=sorted(n for n in dem if n not in ch)
        if not todo: return True
        n=todo[0]
        for v,txt,d in DB.get(n,[]):
            if not all(fits(v,r) for r in dem[n]): continue
            if any(m in ch and not fits(ch[m][0],r) or m==n and not fits(v,r) for m,r in d): continue
            nd={k:list(x) for k,x in dem.items()}
            for m,r in d: nd.setdefault(m,[]).append(r)
            # forward check
            if any(m not in ch and m!=n and not any(all(fits(w[0],r) for r in nd[m]) for w in DB.get(m,[])) for m in nd): continue
            ch[n]=(v,txt)
            if rec(nd): return True
            del ch[n]
        return False
    dem={}
    for n,r in req: dem.setdefault(n,[]).append(r)
    return ', '.join('%s %s'%(n,ch[n][1]) for n in sorted(ch)) if rec(dem) else 'NONE'
def run(l):
    c,_,a=l.partition(' ')
    if c=='CMP':
        x,y=map(ver,a.split());return str((x>y)-(x<y))
    if c=='SORT': return ' '.join(sorted(a.split(),key=ver))
    if c=='FIT':
        i=a.rindex(' : ');R=rng(a[:i]);vs=[(ver(x),x) for x in a[i+3:].split()];return ' '.join(x for v,x in vs if fits(v,R)) or '-'
    if c=='BEST':
        n,_,r=a.partition(' ');R=rng(r)
        return next((t for v,t,d in DB.get(n,[]) if fits(v,R)),'-')
    if c=='SOLVE': return solve(deps(a))
    f=a.split(' ',2);v=ver(f[1]);d=deps(f[2]) if len(f)>2 and f[2].strip(' ') else []
    L=DB.setdefault(f[0],[]);L.insert(0,(v,f[1],d));L.sort(key=lambda x:x[0],reverse=True)
    return None
out=[]
for l in sys.stdin:
    l=l.rstrip('\n')
    if not l: continue
    try:
        r=run(l)
        if r is not None: out.append(r)
    except Bad: out.append('BAD')
print('\n'.join(out))
