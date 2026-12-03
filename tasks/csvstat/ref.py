import sys,re
from math import isqrt
class Er(Exception): pass
raw=sys.stdin.buffer.read().decode()
req,_,text=raw.partition('\n'); req=req.rstrip('\r')
def parse_req(s):
    w=s.split(' ');i=0;key=[];srt=[];top=None
    def names(x):
        L=x.split(',')
        if not all(re.fullmatch(r'\w+',n,re.A) for n in L): raise Er('REQUEST')
        return L
    if i<len(w) and w[i]=='KEY':
        if len(w)<2: raise Er('REQUEST')
        key=names(w[1]); i=2
    if i+1>=len(w) or w[i]!='SHOW': raise Er('REQUEST')
    items=[]
    for x in w[i+1].split(','):
        if x=='count': items.append(('count',None)); continue
        m=re.fullmatch(r'(\w+)(?:\((\w+)\))?',x,re.A)
        if not m: raise Er('REQUEST')
        if m[2] is None: items.append(('col',m[1])); continue
        f=m[1]
        if not(f in('filled','uniq','sum','mean','min','max','median','dev','first','last') or re.fullmatch(r'p(0|[1-9]\d?|100)',f,re.A)): raise Er('REQUEST')
        items.append((f,m[2]))
    i+=2
    if i<len(w) and w[i]=='SORT':
        if i+1>=len(w): raise Er('REQUEST')
        for x in w[i+1].split(','):
            m=re.fullmatch(r'(-?)([1-9]\d*)',x,re.A)
            if not m or int(m[2])>len(items): raise Er('REQUEST')
            srt.append((int(m[2])-1,m[1]=='-'))
        i+=2
    if i<len(w) and w[i]=='TOP':
        if i+1>=len(w) or not re.fullmatch(r'[1-9]\d*',w[i+1],re.A) or int(w[i+1])>10**6: raise Er('REQUEST')
        top=int(w[i+1]); i+=2
    if i!=len(w): raise Er('REQUEST')
    return key,items,srt,top
def csv(t):
    i=0;n=len(t);recs=[];rec=[]
    R=re.compile(r'[^,\n]*')
    while i<=n:
        if i==n and not rec: break
        # start of field
        if not rec and (t.startswith('\n',i) or t.startswith('\r\n',i)):
            i+=1 if t[i]=='\n' else 2; continue
        if i<n and t[i]=='"':
            o=[];i+=1
            while 1:
                j=t.find('"',i)
                if j<0: raise Er('CSV')
                o.append(t[i:j])
                if t.startswith('"',j+1): o.append('"'); i=j+2
                else: i=j+1; break
            f=''.join(o)
            if not(i==n or t[i] in',\n' or t.startswith('\r\n',i)): raise Er('CSV')
            if i<n and t[i]=='\r': i+=1
        else:
            m=R.match(t,i);f=m[0];i=m.end()
            if i<n and t[i]=='\n' and f.endswith('\r'): f=f[:-1]
        rec.append(f)
        if i<n and t[i]==',': 
            i+=1
            if i==n: rec.append(''); recs.append(rec); rec=[]; break
            continue
        recs.append(rec);rec=[];i+=1
    return recs
NUM=re.compile(r'([+-]?)(\d{1,3}(?:,\d{3})+|\d+)(?:\.(\d{1,6}))?(%?)',re.A)
S=10**8
memo={}
def num(s):
    if s in memo: return memo[s]
    x=s.strip(' ');neg=False;v=None
    par=x.startswith('(') and x.endswith(')')
    if par: x=x[1:-1]; neg=True
    m=NUM.fullmatch(x)
    if m and not(par and m[1]):
        d=m[2].replace(',','')
        if len(d)<=15:
            v=int(d+(m[3] or '').ljust(6,'0'))*(1 if m[4] else 100)
            if neg or m[1]=='-': v=-v
    memo[s]=v;return v
def fmt(n,d):  # n/d, value scaled by S : print n/(d*S)
    d*=S;neg=n<0;n=abs(n)
    q=(2*n*10**4+d)//(2*d)
    return fq(q,neg)
def fq(q,neg):
    a,b=divmod(q,10**4);s=str(a)
    if b: s+='.'+('%04d'%b).rstrip('0')
    return '-'+s if neg and q else s
def esc(s): return s.replace('\\','\\\\').replace('\n','\\n').replace('\r','\\r').replace('|','\\|')
def main():
    key,items,srt,top=parse_req(req)
    recs=csv(text)
    if not recs: raise Er('CSV')
    H=[h.strip(' ') for h in recs[0]]
    def col(n):
        if n not in H: raise Er('COLUMN')
        return H.index(n)
    K=[col(k) for k in key];I=[]
    for f,c in items:
        if f=='col':
            if c not in key: raise Er('COLUMN')
        I.append((f,None if c is None else col(c)))
    W=len(H);G={}
    if not key: G[()]=[]
    for r in recs[1:]:
        if len(r)>W: raise Er('FIELDS')
        r=r+['']*(W-len(r)); G.setdefault(tuple(r[k] for k in K),[]).append(r)
    rows=[]
    from fractions import Fraction as F
    for g in G.values():
        out=[];sk=[];cache={}
        for f,c in I:
            if f=='count': out.append(str(len(g)));sk.append(len(g));continue
            if f=='col': t=g[0][c];out.append(esc(t));sk.append(t);continue
            if f in('first','last'):
                t=[r[c] for r in g if r[c]!='']
                if t: t=t[0] if f=='first' else t[-1]; out.append(esc(t));sk.append(t)
                else: out.append('-');sk.append(None)
                continue
            if f in('filled','uniq'):
                t=[r[c] for r in g if r[c]!=''];n=len(t) if f=='filled' else len(set(t));out.append(str(n));sk.append(n);continue
            if c not in cache: cache[c]=sorted(v for v in (num(r[c]) for r in g) if v is not None)
            x=cache[c];n=len(x)
            if n==0 or f=='dev' and n<2: out.append('-');sk.append(None);continue
            if f=='dev':
                s=sum(x);num_=n*sum(v*v for v in x)-s*s;den=n*(n-1)   # variance = num_/den (scaled S^2)
                # sd*10^4 = sqrt(num_*10^8/(den*S^2)); round half up: floor(sqrt(4*q)+1)/2
                A=num_*10**8;B=den*S*S
                q=(isqrt(4*A//B)+1)//2
                out.append(fq(q,False));sk.append(F(num_,den));continue
            if f=='sum': a,b=sum(x),1
            elif f=='mean': a,b=sum(x),n
            elif f=='min': a,b=x[0],1
            elif f=='max': a,b=x[-1],1
            elif f=='median': a,b=(x[n//2],1) if n%2 else (x[n//2-1]+x[n//2],2)
            else: N=int(f[1:]); a,b=x[max(1,-(-N*n//100))-1],1
            out.append(fmt(a,b));sk.append(F(a,b))
        rows.append((out,sk))
    for i,d in reversed(srt):
        has=[r for r in rows if r[1][i] is not None];no=[r for r in rows if r[1][i] is None]
        has.sort(key=lambda r:r[1][i],reverse=d);rows=has+no
    if top: rows=rows[:top]
    return '\n'.join('|'.join(o) for o,_ in rows)
try: r=main()
except Er as e: r='ERROR '+e.args[0]
sys.stdout.buffer.write((r+'\n').encode())
