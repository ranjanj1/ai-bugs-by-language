import sys
from functools import lru_cache
def cls(p,i):
    neg=False; j=i
    if j<len(p) and p[j] in'!^': neg=True; j+=1
    L=[]; first=True
    while True:
        if j>=len(p): return None
        c=p[j]
        if c==']' and not first: break
        first=False
        if c=='\\':
            j+=1
            if j>=len(p): return None
            L.append((p[j],True))
        else: L.append((c,False))
        j+=1
    R=[];k=0
    while k<len(L):
        if k+2<len(L) and L[k+1]==('-',False) and True:
            R.append((L[k][0],L[k+2][0])); k+=3
        else: R.append((L[k][0],)*2); k+=1
    return neg,R,j+1
def comp(p):
    o=[];i=0
    while i<len(p):
        c=p[i]
        if c=='*':
            if not(o and o[-1]=='*'): o.append('*')
            i+=1
        elif c=='?': o.append('?'); i+=1
        elif c=='[':
            r=cls(p,i+1)
            if r is None: return None
            o.append((r[0],r[1])); i=r[2]
        elif c=='\\':
            if i+1>=len(p): return None
            o.append(('lit',p[i+1])); i+=2
        else: o.append(('lit',c)); i+=1
    return o
def one(t,c):
    if t=='?': return True
    if t[0]=='lit': return t[1]==c
    return any(a<=c<=b for a,b in t[1])!=t[0]
def m(pat,s):
    # iterative glob
    i=j=0; st=-1; mk=0
    while j<len(s):
        if i<len(pat) and pat[i]=='*': st=i;mk=j;i+=1
        elif i<len(pat) and pat[i]!='*' and one(pat[i],s[j]): i+=1;j+=1
        elif st>=0: i=st+1;mk+=1;j=mk
        else: return False
    while i<len(pat) and pat[i]=='*': i+=1
    return i==len(pat)
class P: pass
def parse(l):
    if l.strip(' ')=='' or l[0]=='#': return None
    while l.endswith(' '):
        if len(l)>1 and l[-2]=='\\':
            break
        l=l[:-1]
    r=P(); r.neg=False
    if l[0]=='!': r.neg=True; l=l[1:]
    if l=='': return None
    r.dir=False
    if l.endswith('/'): r.dir=True; l=l[:-1]
    if l=='': return None
    r.anch='/' in l
    if l[0]=='/': l=l[1:]
    r.bad=False
    ps=l.split('/'); r.parts=[]
    for x in ps:
        if r.anch and x=='**': r.parts.append('**'); continue
        c=comp(x)
        if c is None: r.bad=True
        r.parts.append(c)
    return r
def match(r,parts,isdir):
    if r.bad or (r.dir and not isdir): return False
    if not r.anch: return m(r.parts[0],parts[-1])
    n,k=len(r.parts),len(parts)
    @lru_cache(None)
    def f(i,j):
        if i==n: return j==k
        if r.parts[i]=='**':
            if i==n-1: return j<k
            return f(i+1,j) or (j<k and f(i,j+1))
        return j<k and m(r.parts[i],parts[j]) and f(i+1,j+1)
    return f(0,0)
L=sys.stdin.buffer.read().decode().split('\n')
n=int(L[0]); pats=[(i+1,parse(L[1+i])) for i in range(n)]; pats=[x for x in pats if x[1]][::-1]
cache={}
def decide(parts,isdir):
    k=(parts,isdir)
    if k not in cache:
        cache[k]=next(((not r.neg,i) for i,r in pats if match(r,parts,isdir)),(False,0))
    return cache[k]
for p in L[n+1:]:
    if not p: continue
    d=p.endswith('/'); ps=tuple(p.rstrip('/').split('/'))
    for q in range(1,len(ps)):
        a,i=decide(ps[:q],True)
        if a: break
    else: a,i=decide(ps,d)
    print('I' if a else 'K',i)
