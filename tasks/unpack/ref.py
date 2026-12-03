import sys
class Er(Exception): pass
def main():
    t=sys.stdin.read(); h=[c for c in t if c not in' \n']
    if any(c not in'0123456789abcdefABCDEF' for c in h) or len(h)%2: raise Er('HEX')
    B=bytes.fromhex(''.join(h)); N=len(B)*8; pos=0
    val=int.from_bytes(B,'big') if B else 0
    def bits(k):
        nonlocal pos
        if pos+k>N: raise Er('END')
        a=pos>>3;e=(pos+k+7)>>3
        v=int.from_bytes(B[a:e],'big')>>(e*8-pos-k)&((1<<k)-1); pos+=k; return v
    if bits(16)!=0x5a4b: raise Er('MAGIC')
    ver=bits(8)
    if ver not in(1,2): raise Er('VERSION')
    out=bytearray();last=0
    def mk(L):
        # dict (len,code)->sym
        d={};code=0;pl=0
        for s,l in sorted(((s,l) for s,l in enumerate(L) if l),key=lambda x:(x[1],x[0])):
            code<<=l-pl; pl=l; d[l,code]=s; code+=1
        return d
    def full(L): return sum(1<<(12-l) for l in L if l)==4096
    def sym(d,ml):
        c=0
        for l in range(1,ml+1):
            c=c*2+bits(1)
            if (l,c) in d: return d[l,c]
        raise Er('CODE')
    fixed=mk([9]*256+[8]*128)
    while 1:
        fin=bits(1);ty=bits(2)
        if ty==3: raise Er('TYPE')
        if ty==0:
            pos=(pos+7)//8*8
            n=bits(16);c=bits(16)
            if c!=n^0xffff: raise Er('LENGTH')
            for _ in range(n): out.append(bits(8))
        else:
            if ty==1: lit=fixed;dist=None
            else:
                A=bits(9)+257;
                if A>512: raise Er('TABLE')
                Bn=bits(5)+1;L=[]
                while len(L)<A+Bn:
                    u=bits(4)
                    if u<13: L.append(u); continue
                    if u==13:
                        r=3+bits(2)
                        if not L: raise Er('TABLE')
                        v=L[-1]
                    elif u==14: r=3+bits(4);v=0
                    else: r=19+bits(7);v=0
                    if len(L)+r>A+Bn: raise Er('TABLE')
                    L+=[v]*r
                X,Y=L[:A],L[A:]
                if not full(X): raise Er('TABLE')
                us=[l for l in Y if l]
                if us and us!=[1] and not full(Y): raise Er('TABLE')
                if not X[256]: raise Er('TABLE')
                lit=mk(X);dist=mk(Y)
            while 1:
                s=sym(lit,12)
                if s<256: out.append(s); continue
                if s==256: break
                if s<=264: n=s-254
                else:
                    q,r=divmod(s-265,4)
                    if q>15: raise Er('CODE')
                    n=11+8*(2**q-1)+r*2**(q+1)+bits(q+1)
                if dist is None: d=bits(5)
                else:
                    if not dist: raise Er('CODE')
                    d=sym(dist,1 if len(dist)==1 else 12)
                if d<4: dd=d+1
                else:
                    q,r=divmod(d-4,2); dd=5+4*(2**q-1)+r*2**(q+1)+bits(q+1)
                if ver==2 and d==0: dd=last
                if dd==0 or dd>len(out): raise Er('DISTANCE')
                last=dd;st=len(out)-dd
                if dd>=n: out+=out[st:st+n]
                else:
                    seg=bytes(out[st:]); out+=(seg*(n//dd+1))[:n]
        if fin: break
    pos=(pos+7)//8*8
    a,b=1,0
    ck=bits(32)
    for x in out: a=(a+x)%65521; b=(b+a*3)%65521
    v=b*65536+a
    if ver==2: v^=0xffffffff
    if ck!=v: raise Er('SUM')
    if bits(32)!=len(out): raise Er('SIZE')
    if pos!=N: raise Er('EXTRA')
    f=2166136261
    for x in out: f=(f^x)*16777619&0xffffffff
    L=['OK %d %08x'%(len(out),f)];ln=''
    for x in out[:200]:
        e='\\\\' if x==92 else '\\n' if x==10 else chr(x) if 32<=x<=126 else '\\x%02x'%x
        if len(ln)+len(e)>64: L.append(ln);ln=''
        ln+=e
    if ln: L.append(ln)
    print('\n'.join(L))
try: main()
except Er as e: print('ERROR',e)
