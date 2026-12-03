import sys,heapq
from collections import Counter,defaultdict
raw=sys.stdin.buffer.read().split(b'\n')
if raw[-1]==b'': raw.pop()
k=int(raw[0].split()[1]);i=raw.index(b'---');j=raw.index(b'===',i);tr,en,de=raw[1:i],raw[i+1:j],raw[j+1:]
def words(l):
    o=[];p=l.split(b' ')
    if p[0]!=b'': o.append(p[0])
    for x in p[1:]: o.append(b' '+x)
    return o
C=Counter()
for l in tr:
    for w in words(l): C[w]+=1
W=[(list(w),c) for w,c in C.items()]
tok=[bytes([b]) for b in range(256)]
cnt=defaultdict(int);where=defaultdict(set)
for n,(w,c) in enumerate(W):
    for a,b in zip(w,w[1:]): cnt[a,b]+=c;where[a,b].add(n)
def key(p): return (-cnt[p],tok[p[0]],tok[p[1]],p)
h=[key(p) for p in cnt];heapq.heapify(h);out=[];rank={}
def rep(w,a,b,n):
    o=[];i=0
    while i<len(w):
        if i+1<len(w) and w[i]==a and w[i+1]==b: o.append(n);i+=2
        else: o.append(w[i]);i+=1
    return o
for _ in range(k):
    while h and -h[0][0]!=cnt.get(h[0][3],0): heapq.heappop(h)
    if not h or -h[0][0]<2: break
    c,_,_,p=heapq.heappop(h);n=len(tok);tok.append(tok[p[0]]+tok[p[1]]);rank[p]=n;out.append('%d %d %d %d'%(n,p[0],p[1],-c));ch=set()
    for x in list(where[p]):
        w,m=W[x]
        for q in zip(w,w[1:]): cnt[q]-=m;ch.add(q)
        w=rep(w,p[0],p[1],n);W[x]=(w,m)
        for q in zip(w,w[1:]): cnt[q]+=m;ch.add(q);where[q].add(x)
    cnt.pop(p,None)
    for q in ch:
        if cnt.get(q,0)>0: heapq.heappush(h,key(q))
memo={}
def enc(w):
    if w in memo: return memo[w]
    v=list(w);N=len(v);nx=list(range(1,N+1));pv=list(range(-1,N-1));hp=[]
    # heap of (rank, position)
    def add(i):
        j=nx[i]
        if j<N:
            r=rank.get((v[i],v[j]))
            if r is not None: heapq.heappush(hp,(r,i,v[i],v[j]))
    for i in range(N-1): add(i)
    dead=[False]*N
    while hp:
        r,i,a,b=heapq.heappop(hp)
        if dead[i] or v[i]!=a: continue
        j=nx[i]
        if j>=N or v[j]!=b: continue
        v[i]=r;dead[j]=True;nx[i]=nx[j]
        if nx[j]<N: pv[nx[j]]=i
        if pv[i]>=0: add(pv[i])
        add(i)
    o=[v[i] for i in range(N) if not dead[i]];memo[w]=o;return o
for l in en: out.append(' '.join(str(t) for w in words(l) for t in enc(w)))
for l in de:
    f=l.decode().split()
    if any(not x.isdigit() or int(x)>=len(tok) for x in f): out.append('BAD');continue
    s=b''.join(tok[int(x)] for x in f).decode('utf8','replace');out.append(s.replace('\n','\\n').replace('\r','\\r').replace('\t','\\t'))
sys.stdout.buffer.write(('\n'.join(out)+'\n').encode())
