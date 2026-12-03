import sys,heapq
def main():
    D=sys.stdin.read().split('\n');N,M,Q=map(int,D[0].split());adj=[[] for _ in range(N+1)]
    for l in D[1:M+1]:
        f=l.split();a,b,m,c=map(int,f[1:5]);op=None;sl=None;one=False;i=5
        while i<len(f):
            if f[i]=='OPEN': op=(int(f[i+1]),int(f[i+2]));i+=3
            elif f[i]=='SLOW': sl=(int(f[i+1]),int(f[i+2]),int(f[i+3]));i+=4
            else: one=True;i+=1
        if op and op[0]==op[1]: op=None
        ms=m if not sl else -(-m*(100+sl[2])//100)
        r=(b,m,c,op,sl,ms);adj[a].append(r)
        if not one and a!=b: adj[b].append((a,)+r[1:])
    def arr(t,r):
        _,m,c,op,sl,ms=r
        best=None
        # candidate start times: now, next open, next start/end of slow (if open)
        def nxt(t,x): return t+(x-t)%1440
        def isopen(u):
            if not op: return True
            d=u%1440; return op[0]<=d<op[1] if op[0]<op[1] else d>=op[0] or d<op[1]
        def dur(u):
            if not sl: return m
            d=u%1440;a,b,_=sl
            return ms if (a==b or (a<=d<b if a<b else d>=a or d<b)) else m
        c0=[t]
        if op: c0.append(nxt(t,op[0]))
        if sl: c0+=[nxt(t,sl[0]),nxt(t,sl[1])]
        for u in c0:
            if isopen(u):
                v=u+dur(u)
                if best is None or v<best: best=v
        return best
    def simple(s,d,st,av):
        dist={s:st};h=[(st,s)]
        while h:
            t,u=heapq.heappop(h)
            if t>dist[u]: continue
            if u==d: return str(t)
            for r in adj[u]:
                v=r[0]
                if v in av: continue
                if not r[3] and not r[4]: x=t+r[1]
                else: x=arr(t,r)
                if x is not None and x<dist.get(v,1<<62): dist[v]=x;heapq.heappush(h,(x,v))
        return 'NO'
    def hard(s,d,st,bud,k,av):
        # per number of roads: pareto fronts (time,toll) per town
        cur={s:[(st,0)]};best=None;allf={s:[(st,0)]}
        if s==d: return '%d 0 0'%st
        for n in range(1,k+1):
            new={}
            for u,F in cur.items():
                for r in adj[u]:
                    v=r[0]
                    if v in av or v==s: continue
                    for t,c in F:
                        c2=c+r[2]
                        if bud>=0 and c2>bud: continue
                        x=arr(t,r)
                        if x is None: continue
                        new.setdefault(v,set()).add((x,c2))
            cur={}
            for v,S in new.items():
                old=allf.get(v,[]);mg=sorted(S);keep=[]
                for x,c in mg:
                    if any(a<=x and b<=c for a,b in old) or (keep and keep[-1][1]<=c): continue
                    keep.append((x,c))
                if keep: cur[v]=keep; allf[v]=old+keep
            if d in cur:
                for x,c in cur[d]:
                    q=(x,c,n)
                    if best is None or q<best: best=q
                del cur[d]
            if not cur: break
        return 'NO' if best is None else '%d %d %d'%best
    out=[]
    for l in D[M+1:M+1+Q]:
        f=l.split();s,d,st,b,k=map(int,f[1:6]);av=set(map(int,f[7:]))
        if s in av or d in av: out.append('NO')
        elif k<0: out.append(simple(s,d,st,av))
        else: out.append(hard(s,d,st,b,k,av))
    print('\n'.join(out))
main()
