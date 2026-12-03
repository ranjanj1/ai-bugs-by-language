import sys,heapq
def main():
    L=sys.stdin.read().split('\n');N,C,W=map(int,L[0].split());out=[]
    # entry: [key,size,exp,cnt,last,base,pin,ord,ver]
    E={};eh=[];vh=[];tot=0;hits=miss=evd=expd=0;no=0;fut=[]  # fut: (next fade time, ord, ver)
    def push(e):
        e[8]+=1
        if not e[6]: heapq.heappush(vh,(e[3],e[4],e[7],e[8],e))
        if e[3]>0: heapq.heappush(fut,(e[5]+W,e[7],e[8],e))
    def alive(e): return E.get(e[0]) is e
    def fade(e,t):
        k=(t-e[5])//W
        if k: e[3]>>=min(k,60); e[5]+=k*W
        return k
    def advance(t):
        nonlocal tot,expd
        while eh and eh[0][0]<=t:
            x,o,e=heapq.heappop(eh)
            if alive(e) and e[2]==x: del E[e[0]]; tot-=e[1]; expd+=1
        while fut and fut[0][0]<=t:
            _,o,v,e=heapq.heappop(fut)
            if alive(e) and e[8]==v: fade(e,t); push(e)
    def top():
        while vh and not(alive(vh[0][4]) and vh[0][4][8]==vh[0][3]): heapq.heappop(vh)
        return vh[0][4] if vh else None
    for i in range(1,N+1):
        f=L[i].split();t=int(f[0]);c=f[1];advance(t)
        if c=='SET':
            k,s=f[2],int(f[3]);x=t+int(f[4]) if len(f)>4 else None
            e=E.get(k);need=tot-(e[1] if e else 0)+s-C
            ev=[];ok=True
            if e and not e[6]: e[8]+=1   # hide from vh
            while need>0:
                v=top()
                if v is None: ok=False;break
                ev.append(heapq.heappop(vh)); need-=v[1]; v[8]+=1
            if not ok:
                for q in ev: push(q[4])
                if e: push(e)
                out.append('REJECT');continue
            for q in ev: v=q[4]; del E[v[0]]; tot-=v[1]; evd+=1
            if e:
                fade(e,t); tot+=s-e[1]; e[1]=s;e[2]=x;e[3]+=1;e[4]=t
            else:
                no+=1;e=E[k]=[k,s,x,1,t,t,False,no,0];tot+=s
            push(e)
            if x is not None: heapq.heappush(eh,(x,e[7],e))
            out.append(' '.join(['OK']+[q[4][0] for q in ev]))
        elif c=='STAT': out.append('%d %d %d %d %d %d %d'%(len(E),tot,sum(1 for e in E.values() if e[6]) if False else pins(E),hits,miss,evd,expd))
        elif c=='DUMP':
            n=int(f[2]);g=[]
            while len(g)<n:
                v=top()
                if v is None: break
                g.append(heapq.heappop(vh))
            for q in g: heapq.heappush(vh,q)
            out.append('DUMP'+''.join(' %s:%d'%(q[4][0],q[4][3]) for q in g))
        else:
            e=E.get(f[2])
            if e is None:
                if c=='GET': miss+=1
                out.append('MISS');continue
            if c=='GET': hits+=1;fade(e,t);e[3]+=1;e[4]=t;push(e);out.append('HIT %d'%e[1]);continue
            if c=='TOUCH':
                x=int(f[3]);e[2]=t+x if x else None
                if x: heapq.heappush(eh,(t+x,e[7],e))
            elif c=='DEL': del E[f[2]];tot-=e[1]
            elif c=='PIN':
                if not e[6]: e[6]=True;push(e)
            elif c=='UNPIN':
                if e[6]: e[6]=False;fade(e,t);push(e)
            else:
                n=f[3]
                if n!=f[2]:
                    o=E.pop(n,None)
                    if o: tot-=o[1]
                    del E[f[2]];e[0]=n;E[n]=e;push(e)
            out.append('OK')
    print('\n'.join(out))
def pins(E): return sum(1 for e in E.values() if e[6])
main()
