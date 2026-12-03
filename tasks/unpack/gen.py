import sys,random;sys.path.insert(0,'../../tools');import genlib
class W:
    def __init__(s): s.b=[]
    def p(s,v,k): s.b+=[v>>i&1 for i in range(k-1,-1,-1)]
    def al(s,fill=0):
        while len(s.b)%8: s.b.append(fill)
    def hex(s):
        s.al(); return ''.join('%02x'%int(''.join(map(str,s.b[i:i+8])),2) for i in range(0,len(s.b),8))
def mk(L):
    d={};code=0;pl=0
    for s,l in sorted(((s,l) for s,l in enumerate(L) if l),key=lambda x:(x[1],x[0])):
        code<<=l-pl;pl=l;d[s]=(code,l);code+=1
    return d
FL=mk([9]*256+[8]*128)
def lsym(n):
    if n<=10: return n+254,0,0
    for s in range(511,264,-1):
        q,r=divmod(s-265,4)
        if q>15: continue
        b=11+8*(2**q-1)+r*2**(q+1)
        if n>=b: return s,n-b,q+1
def dsym(n):
    if n<=4: return n-1,0,0
    for d in range(31,3,-1):
        q,r=divmod(d-4,2);b=5+4*(2**q-1)+r*2**(q+1)
        if n>=b: return d,n-b,q+1
def huff(syms,n,mx=12):
    # simple: balanced canonical lengths that fill the space exactly
    syms=sorted(set(syms));k=len(syms);L=[0]*n
    if k==1: syms.append((syms[0]+1)%n);syms.sort();k=2
    l=0
    while 1<<l<k: l+=1
    short=(1<<l)-k
    r=random.Random(k)
    r.shuffle(syms)
    for i,s in enumerate(syms): L[s]=l-1 if i<short else l
    return L
def emit(w,ops,lit,dist):
    for o in ops:
        if o[0]=='l': w.p(*lit[o[1]])
        elif o[0]=='raw': w.p(o[1],o[2])
        else:
            s,x,e=lsym(o[1]);w.p(*lit[s]);w.p(x,e)
            if o[2]=='rep': d,x,e=0,0,0
            else: d,x,e=dsym(o[2])
            if dist is None: w.p(d,5)
            else: w.p(*dist[d])
            w.p(x,e)
    w.p(*lit[256])
def table(w,X,Y,r=None,plain=False):
    L=X+Y;w.p(len(X)-257,9);w.p(len(Y)-1,5);i=0
    while i<len(L):
        j=i
        while j<len(L) and L[j]==L[i]: j+=1
        n=j-i
        if not plain and L[i]==0 and n>=19: k=min(n,146);w.p(15,4);w.p(k-19,7);i+=k
        elif not plain and L[i]==0 and n>=3: k=min(n,18);w.p(14,4);w.p(k-3,4);i+=k
        elif not plain and i and L[i-1]==L[i] and n>=3: k=min(n,6);w.p(13,4);w.p(k-3,2);i+=k
        else: w.p(L[i],4);i+=1
def run(ops,out,ver,st):
    for o in ops:
        if o[0]=='l': out.append(o[1])
        elif o[0]=='c':
            d=st[0] if o[2]=='rep' else o[2]; st[0]=d
            for _ in range(o[1]): out.append(out[-d])
def tail(w,out,ver,ck=None,size=None):
    w.al();a,b=1,0
    for x in out: a=(a+x)%65521;b=(b+a*3)%65521
    v=b*65536+a
    if ver==2: v^=0xffffffff
    w.p(v if ck is None else ck,32);w.p(len(out) if size is None else size,32)
def build(blocks,ver=1,**kw):
    w=W();w.p(0x5a4b,16);w.p(ver,8);out=bytearray();st=[0]
    for i,(ty,ops) in enumerate(blocks):
        w.p(int(i==len(blocks)-1),1);w.p(ty,2)
        if ty==0:
            w.al(1);w.p(len(ops),16);w.p(len(ops)^0xffff,16)
            for x in ops:w.p(x,8)
            out+=bytes(ops);continue
        run(ops,out,ver,st)
        if ty==1: emit(w,ops,FL,None)
        else:
            ls=[256]+[o[1] for o in ops if o[0]=='l']+[lsym(o[1])[0] for o in ops if o[0]=='c'];ds=[0 if o[2]=='rep' else dsym(o[2])[0] for o in ops if o[0]=='c']
            X=huff(ls,max(max(ls)+1,257))
            Y=[0] if not ds else [0]*ds[0]+[1] if len(set(ds))==1 else huff(ds,max(ds)+1)
            table(w,X,Y);emit(w,ops,mk(X),mk(Y))
    tail(w,out,ver,**kw);return w.hex()
T=lambda s:[('l',c) for c in s.encode()]
def brk(h,r):
    o=[];i=0
    while i<len(h): k=r.choice([32,64,40,7]);o.append(h[i:i+k] if r.random()<.7 else h[i:i+k].upper());i+=k
    return o
R=random.Random(1);cs=[]
def add(h): cs.append(brk(h,R))
ex=build([(1,T('abcabc')+[('c',9,3)]+T('\n\\é'))])
add(build([(0,list(range(256)))]));add(build([(0,[]),(1,[]),(2,[])]))
add(build([(1,T('x')+[('c',300,1)]+T('yz')+[('c',11,3),('c',18,2),('c',19,5),('c',2000,7),('c',3,1),('c',10,4),('c',70000,9)])]))
add(build([(2,T('hello hello hello ')+[('c',12,6),('c',40,18)]),(0,list(b'mid')),(2,T('abc')+[('c',5,3)]),(2,T('only'))],2))
add(build([(1,T('abcd')+[('c',4,4),('c',3,'rep'),('c',5,2)]),(0,[1,2,3,4,5]),(2,T('q')+[('c',7,'rep'),('c',6,'rep')])],2))
add(build([(1,T('ab')+[('c',4,'rep')])],2) if False else build([(1,T('ab')+[('c',4,1)])],2))
add(build([(1,T('abc'))],2,ck=5));add(build([(1,T('abc'))],1,size=4));add(build([(1,T('abc'))])+'00');add(build([(1,T('abc'))])[:-2]);add('5a4b');add('');add('5a');add('5a4c01');add('5a4b03');add('5a4b0');add('5a4b01 zz');add('5a4b01e0');add('5a4b0100');add('5a4b01000003fffd');add('5a4b01000003fffc6162')
def custom(f,ver=1,end=True):
    w=W();w.p(0x5a4b,16);w.p(ver,8);w.p(1,1);f(w)
    return w.hex()
def ow(ty,ops_bits):
    def f(w):
        w.p(ty,2)
        for v,k in ops_bits: w.p(v,k)
        w.p(0,64)
    return f
add(custom(ow(1,[FL[97],FL[257],(1,5)])));add(custom(ow(1,[FL[97],FL[257],(0,5)]),2));add(custom(ow(1,[FL[97],FL[330],(0,40)])));add(custom(ow(1,[(0x1ff,9)])))
def tb(X,Y,ops,plain=False):
    def f(w):
        w.p(2,2);table(w,X,Y,plain=plain)
        for v,k in ops:w.p(v,k)
        w.p(0,80)
    return f
X0=[0]*97+[1]+[0]*158+[1];add(custom(tb(X0,[0],[(1,1)])));add(custom(tb(X0,[1],[(0,1),(1,1)])))
X1=[0]*97+[2]+[0]*158+[1,2];add(custom(tb(X1,[1],[(2,2),(3,2),(1,1)])));add(custom(tb(X1,[0,0],[(2,2),(3,2),(1,1)])));add(custom(tb(X1,[2],[(0,9)])));add(custom(tb(X1,[1,1,1],[(0,9)])));add(custom(tb(X1,[0,1],[(2,2),(3,2),(0,1)])));add(custom(tb([0]*97+[1]+[0]*159+[1],[1],[(0,4)])));add(custom(tb([0]*97+[2]+[0]*158+[2],[1],[(0,4)])));add(custom(tb([1,1]+[0]*254+[1],[1],[(0,4)])));add(custom(tb([0]*97+[12]+[0]*158+[1],[1],[(0,4)])))
def rawt(vals):
    def f(w):
        w.p(2,2)
        for v,k in vals:w.p(v,k)
        w.p(0,90)
    return f
add(custom(rawt([(300,9)])));add(custom(rawt([(0,9),(0,5),(13,4),(0,2)])));add(custom(rawt([(0,9),(0,5),(15,4),(127,7),(15,4),(127,7)])));add(custom(rawt([(0,9),(0,5),(1,4),(13,4),(3,2)]+[(15,4),(127,7)]+[(14,4),(0,4)])))
# repeat across the boundary of both parts
def f(w):
    w.p(2,2);w.p(0,9);w.p(3,5);w.p(15,4);w.p(127,7);w.p(15,4);w.p(90,7);w.p(2,4);w.p(2,4);w.p(13,4);w.p(0,2);w.p(13,4);w.p(0,2)
    w.p(0,80)
add(custom(f))
def rnd(s):
    r=random.Random(s);ver=r.choice([1,2]);bl=[];n=0;used=False
    for _ in range(r.randint(1,5)):
        ty=r.choice([0,1,2,2,2])
        if ty==0: k=r.choice([0,1,50,300]);bl.append((0,[r.randrange(256) for _ in range(k)]));n+=k;continue
        ops=[];al=r.choice([b'ab',b'abcdefgh \n',bytes(range(256))])
        for _ in range(r.choice([0,1,30,300])):
            if n and r.random()<.3:
                L=min(r.choice([3,4,9,10,11,12,18,19,20,43,44,100,259,1000]),1000)
                d=r.randint(1,min(n,r.choice([1,2,4,5,8,9,40,5000])))
                if ver==2 and (d==1): 
                    if not used: ops.append(('l',r.choice(al)));n+=1;continue
                    d='rep'
                ops.append(('c',L,d));n+=L;used=True
            else: ops.append(('l',r.choice(al)));n+=1
        bl.append((ty,ops))
    h=build(bl,ver)
    if r.random()<.35:
        k=r.randrange(len(h));h=h[:k]+r.choice('0123456789abcdef')+h[k+1:]
    if r.random()<.08: h=h[:r.randrange(len(h))]
    return brk(h,r)
for s in range(1,22): cs.append(rnd(s))
add(build([(2,[('l',r) for r in [R.randrange(256) for _ in range(60000)]]),(2,T('ab')+[('c',60000,2)]*45)]))
genlib.write(cs)
