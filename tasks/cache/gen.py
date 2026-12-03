import sys,random;sys.path.insert(0,'../../tools');import genlib
cs=[]
def rnd(s,n=None,keys=None,C=None,dt=None,W=None,dump=.05):
    r=random.Random(s);n=n or r.choice([40,120,400,1500]);keys=keys or r.choice([4,10,40]);C=C or r.choice([50,300,2000,10**15]);dt=dt or r.choice([0,1,3])
    big=C==10**15;t=r.choice([0,5,10**14]);t0=t;o=[]
    K=lambda:r.choice(['k','K','x'])+str(r.randrange(keys))
    for _ in range(n):
        t+=r.randint(0,dt) if r.random()<.97 else r.randint(0,dt*20)
        x=r.random();S=r.choice([1,5,20,C//3,C//2,C]) if r.random()<.4 else r.randint(1,max(1,C//keys*2))
        S=max(1,min(S,10**15))
        if r.random()<.01: S=C+1 if C<10**15 else C
        if x<.4: o.append('%d SET %s %d%s'%(t,K(),S,' %d'%r.choice([1,2,5,30,200,10**15]) if r.random()<.35 else ''))
        elif x<.65: o.append('%d GET %s'%(t,K()))
        elif x<.7: o.append('%d TOUCH %s %d'%(t,K(),r.choice([0,1,4,50])))
        elif x<.74: o.append('%d DEL %s'%(t,K()))
        elif x<.79: o.append('%d PIN %s'%(t,K()))
        elif x<.85: o.append('%d UNPIN %s'%(t,K()))
        elif x<.9: o.append('%d RENAME %s %s'%(t,K(),K()))
        elif x<.95 or dump<.01: o.append('%d STAT'%t if dump>.01 or r.random()<.01 else '%d GET %s'%(t,K()))
        else: o.append('%d DUMP %d'%(t,r.randint(1,20)))
    W=W or max(1,r.choice([(t-t0)//40+1,(t-t0)//10+1,10**9]))
    return ['%d %d %d'%(n,C,min(W,10**9))]+o
for s in range(1,17): cs.append(rnd(s))
cs.append(rnd(50,200000,60000,10**9,1,None,.001))
r=random.Random(6)
o=['%d SET a%d 10'%(i//10,i) for i in range(90000)]+['%d GET a%d'%(9000+i//10,r.randrange(90000)) for i in range(50000)]+['%d SET b%d 700%s'%(14000+i//10,i,' 300' if i%3 else '') for i in range(55000)]+['%d STAT'%25000,'25001 DUMP 20','25002 SET z 900000','25003 STAT']
cs.append(['%d 900000 5000'%len(o)]+o)
genlib.write(cs)
