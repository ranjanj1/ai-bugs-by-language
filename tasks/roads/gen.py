import sys,random;sys.path.insert(0,'../../tools');import genlib
cs=[]
def road(r,a,b,mx):
    s='R %d %d %d %d'%(a,b,r.randint(1,mx),r.choice([0,0,1,5,r.randint(0,100)]))
    if r.random()<.35: 
        x,y=r.randrange(1440),r.randrange(1440); s+=' OPEN %d %d'%((x,y) if r.random()<.95 else (x,x))
    if r.random()<.35:
        x,y=r.randrange(1440),r.randrange(1440); s+=' SLOW %d %d %d'%((x,y if r.random()<.95 else x)+(r.choice([-90,-50,-33,10,50,300,1000]),))
    if r.random()<.2: s+=' ONEWAY'
    return s
def rnd(s):
    r=random.Random(s);N=r.choice([2,4,7,12]);M=r.choice([N,2*N,4*N]);q=30
    o=['%d %d %d'%(N,M,q)]+[road(r,r.randint(1,N),r.randint(1,N),r.choice([10,200,3000])) for _ in range(M)]
    for _ in range(q):
        if r.random()<.4: b,k=-1,-1
        else: b,k=r.choice([-1,0,3,20,100,10**15]),r.randint(1,8)
        o.append('Q %d %d %d %d %d%s'%(r.randint(1,N),r.randint(1,N),r.choice([r.randrange(3000),10**9-r.randrange(1500)]),b,k,' AVOID '+' '.join(str(r.randint(1,N)) for _ in range(r.randint(1,2))) if r.random()<.2 else ''))
    return o
cs.append('''3 4 12
R 1 2 100 1000000000 SLOW 0 0 -90
R 2 3 7 1000000000 SLOW 100 200 -33
R 1 3 1000000 0 OPEN 5 5
R 3 1 3 0 OPEN 1439 0 SLOW 1439 0 1000
Q 1 2 0 -1 -1
Q 2 3 99 -1 -1
Q 2 3 95 -1 3
Q 2 3 199 -1 1
Q 2 3 200 -1 1
Q 3 1 0 -1 1
Q 3 1 1439 -1 1
Q 3 1 1000000000 -1 -1
Q 1 3 0 1000000000 10
Q 1 3 0 2000000000 10
Q 1 1 77 0 1
Q 1 1 77 -1 -1 AVOID 1'''.split('\n'))
for s in range(1,18): cs.append(rnd(s))
r=random.Random(9);N,M=20000,60000
R=[road(r,r.randint(1,N),r.randint(1,N),2000) for _ in range(M-N+1)]+[road(r,i,i+1,2000) for i in range(1,N)]
cs.append(['%d %d %d'%(N,M,30)]+R+['Q %d %d %d -1 -1'%(r.randint(1,N),r.randint(1,N),r.randrange(10**9)) for _ in range(30)])
# fronts: layered graph with time/toll trade-offs, 10 layers
o=[];w=3;Lx=10
node=lambda i,j:1+(i-1)*w+j if i>0 else 0
R=[]
for j in range(w): R.append('R %d %d %d %d'%(31,1+j,r.randint(1,50),r.randint(0,50)))
for i in range(0,9):
    for a in range(w):
        for b in range(w):
            for _ in range(4): R.append('R %d %d %d %d%s'%(1+i*w+a,1+(i+1)*w+b,r.randint(1,80),r.randint(0,80),' SLOW %d %d %d'%(r.randrange(1440),r.randrange(1440),r.choice([-50,50])) if r.random()<.4 else ''))
for a in range(w): R.append('R %d %d 5 5'%(1+8*w+a,32))
q=['Q 31 32 %d %d 10'%(r.randrange(3000),r.choice([-1,150,250,400,600])) for _ in range(40)]
cs.append(['32 %d %d'%(len(R),len(q))]+R+q)
genlib.write(cs)
