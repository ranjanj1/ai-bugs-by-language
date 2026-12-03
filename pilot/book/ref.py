import sys
from heapq import heappush,heappop
from collections import deque
def main():
    data=sys.stdin.buffer.read().decode().split('\n'); n=int(data[0]); out=[]
    # book sides: price -> deque of order lists [id,trader,side,type,price,shown,hidden,peak,alive]
    lev=({},{}); heap=([],[]); R={}
    shown=({},{}); cnt=({},{}); hid=({},{})
    def rest(o,s):
        p=o[4]; d=lev[s].get(p)
        if d is None: d=lev[s][p]=deque(); heappush(heap[s],-p if s==0 else p); shown[s][p]=0; cnt[s][p]=0
        d.append(o); shown[s][p]+=o[5]; cnt[s][p]+=1; R[o[0]]=o
    def best(s):
        h=heap[s]
        while h:
            p=-h[0] if s==0 else h[0]
            if cnt[s][p]: return p
            heappop(h); del lev[s][p],shown[s][p],cnt[s][p]
        return None
    def remove(o):
        s=o[2]; o[8]=0; shown[s][o[4]]-=o[5]; cnt[s][o[4]]-=1; del R[o[0]]
    def front(s,p):
        d=lev[s][p]
        while not d[0][8]: d.popleft()
        return d[0]
    def match(id,tr,s,lim,q):
        t=1-s
        while q:
            p=best(t)
            if p is None or (lim is not None and (p>lim if s==0 else p<lim)): break
            o=front(t,p)
            if o[1]==tr: out.append('X %d %d'%(o[0],o[5]+o[6])); remove(o); continue
            k=min(q,o[5]); out.append('T %d %d %d %d'%(id,o[0],p,k)); q-=k; o[5]-=k; shown[t][p]-=k
            if o[5]==0:
                if o[6]==0: remove(o)
                else:
                    x=min(o[7],o[6]); o[5]=x; o[6]-=x; shown[t][p]+=x
                    d=lev[t][p]; d.popleft(); d.append(o)
        return q
    def incoming(id,tr,s,ty,price,q,peak):
        if ty=='POST':
            p=best(1-s)
            if p is not None and (p<=price if s==0 else p>=price): out.append('K %d'%id); return
        if ty=='FOK':
            need=q
            for p in sorted(lev[1-s],reverse=(s==1)):
                if (p>price if s==0 else p<price): break
                for o in lev[1-s][p]:
                    if o[8] and o[1]!=tr:
                        need-=o[5]+o[6]
                        if need<=0: break
                if need<=0: break
            if need>0: out.append('K %d'%id); return
        q=match(id,tr,s,None if ty=='MKT' else price,q)
        if q:
            if ty in('MKT','IOC'): out.append('D %d %d'%(id,q))
            elif ty=='FOK': raise Exception
            else:
                sh=min(peak,q) if ty=='ICE' else q
                rest([id,tr,s,ty,price,sh,q-sh,peak,1,0],s); out.append('R %d %d'%(id,q))
    def topk(s,k):
        import heapq
        ps=[p for p in lev[s] if cnt[s][p]]
        return heapq.nlargest(k,ps) if s==0 else heapq.nsmallest(k,ps)
    for i in range(1,n+1):
        f=data[i].split(' '); c=f[0]
        if c=='NEW':
            id=int(f[1])
            if id in R: out.append('E %d'%id); continue
            incoming(id,f[2],0 if f[3]=='B' else 1,f[4],int(f[5]),int(f[6]),int(f[7]) if len(f)>7 else 0)
        elif c=='CXL':
            o=R.get(int(f[1]))
            if o is None: out.append('E '+f[1])
            else: out.append('C %s %d'%(f[1],o[5]+o[6])); remove(o)
        elif c=='MOD':
            o=R.get(int(f[1]))
            if o is None: out.append('E '+f[1]); continue
            p,q=int(f[2]),int(f[3]); cur=o[5]+o[6]
            if p==o[4] and q<=cur:
                cut=cur-q; h=min(cut,o[6]); o[6]-=h; o[5]-=cut-h; shown[o[2]][p]-=cut-h; out.append('M %s %d'%(f[1],q))
            else: remove(o); incoming(o[0],o[1],o[2],o[3],p,q,min(o[7],q))
        else:
            k=int(f[1]); r='TOP'
            for s in (0,1):
                ps=sorted((p for p in lev[s] if cnt[s][p]),reverse=(s==0))[:k] if len(lev[s])<200 else topk(s,k)
                for p in ps: r+=' %d:%d:%d'%(p,shown[s][p],cnt[s][p])
                if s==0: r+=' |'
            out.append(r)
    sys.stdout.write('\n'.join(out)+'\n')
main()
