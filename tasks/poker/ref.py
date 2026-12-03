import sys
from itertools import combinations
from functools import lru_cache
R='23456789TJQKA';KN=['','HIGH','PAIR','TWOPAIR','THREE','STRAIGHT','FLUSH','FULL','FOUR','STRAIGHTFLUSH','FIVE']
def best5(cards,j):
    # cards: list of (rank 0..12, suit) real, j jokers, len+j==5. best value tuple (kind, ranks)
    rs=sorted((c[0] for c in cards),reverse=True); n=len(rs); cnt={}
    for r in rs: cnt[r]=cnt.get(r,0)+1
    suited=len({c[1] for c in cards})<=1
    if len(cnt)<=1: return (10,(rs[0] if rs else 12,)*5)
    cand=[]
    st=None
    if len(cnt)==n:
        for hi in range(12,2,-1):
            S=[hi-i if hi-i>=0 else 12 for i in range(5)]
            if all(r in S for r in rs): st=tuple(S); break
    if st and suited: return (9,st)
    g=sorted(cnt.items(),key=lambda x:(-x[1],-x[0]))
    # four
    def four():
        bs=None
        for r in range(13):
            need=4-min(4,cnt.get(r,0))
            if need<=j:
                rest=[x for x in rs if x!=r]; extra=[r]*(max(0,cnt.get(r,0)-4))
                o=rest+extra; jj=j-need
                if len(o)>1: continue
                k=o[0] if o else max(x for x in range(13) if x!=r)
                if k==r: continue
                v=(8,(r,)*4+(k,))
                if bs is None or v>bs: bs=v
        return bs
    v=four()
    if v: return v
    if len(cnt)==2:
        a,b=max(cnt),min(cnt)
        best=None
        for x,y in((a,b),(b,a)):
            if cnt[x]<=3 and cnt[y]<=2:
                v=(7,(x,)*3+(y,)*2)
                if best is None or v>best: best=v
        if best: return best
    if suited:
        return (6,tuple(sorted(rs+[12]*j,reverse=True)))
    if st: return (5,st)
    # three / pair / high with jokers joining the top; search small choices
    best=None
    from itertools import combinations_with_replacement as cw
    for add in cw(range(12,-1,-1),j):
        c=dict(cnt)
        for a in add: c[a]=c.get(a,0)+1
        gg=sorted(c.items(),key=lambda x:(-x[1],-x[0])); sh=tuple(x[1] for x in gg)
        k={(3,1,1):4,(2,2,1):3,(2,1,1,1):2,(1,1,1,1,1):1}.get(sh)
        if k:
            v=(k,tuple(r for r,m in gg for _ in range(m)))
            if best is None or v>best: best=v
    return best
def flush_note(): pass
@lru_cache(None)
def best(cards):
    real=[c for c in cards if c!=(-1,-1)];J=len(cards)-len(real)
    b=None
    for j in range(0,min(5,J)+1):
        for c in set(combinations(sorted(real),5-j)):
            v=best5(list(c),j)
            if b is None or v>b: b=v
    return b
def card(s): return (-1,-1) if s=='*' else (R.index(s[0]),'cdhs'.index(s[1]))
def main():
    out=[]
    for blk in sys.stdin.read().strip('\n').split('\n\n'):
        L=blk.split('\n');bd=[card(x) for x in L[0].split()[1:]];P=[]
        for l in L[1:]:
            f=l.split();P.append([f[0],int(f[1]),f[2]=='IN',best(tuple(sorted(bd+[card(x) for x in f[3:]]))) if f[2]=='IN' else None,0])
        ins=[p for p in P if p[2]]
        lv=sorted({p[1] for p in ins});pots=[];pr=0
        for i,a in enumerate(lv):
            top=a if i<len(lv)-1 else 10**18
            amt=sum(max(0,min(p[1],top)-pr) for p in P); pr=a
            el=[p for p in ins if p[1]>=a]; mx=max(p[3] for p in el); w=[p for p in el if p[3]==mx]
            if len(ins)==1: w=el
            q,r=divmod(amt,len(w))
            for k,p in enumerate(w): p[4]+=q+(k<r)
            if amt: pots.append(' %d:%s'%(amt,'+'.join(p[0] for p in w)))
        o=[]
        for p in ins:
            o.append('%s - - %d'%(p[0],p[4]) if len(ins)==1 else '%s %s %s %d'%(p[0],KN[p[3][0]],''.join(R[r] for r in p[3][1]),p[4]))
        o.append('POTS'+''.join(pots)); out.append('\n'.join(o))
    print('\n\n'.join(out))
main()
