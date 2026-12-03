import random,os
ex=open('spec.md').read().split('Example input\n\n')[1].split('\n\n')[0].replace('    ','').split('\n')
cases=[ex]
def rnd(seed,n,ntr,spread,ids,w,big=False,top=.03,base=1000):
    r=random.Random(seed);o=[]
    T=['ann','bob','cat','dan','eve','Zed','z','abcdef'][:ntr]
    for _ in range(n):
        x=r.random()
        if x<top: o.append('TOP %d'%r.randint(1,10)); continue
        if x<top+w: o.append('CXL %d'%r.randrange(ids)); continue
        q=r.randint(1,10**12) if big else r.choice([1,2,3,5,10,20,50,100])
        p=base+r.randint(-spread,spread)
        if x<top+2*w: o.append('MOD %d %d %d'%(r.randrange(ids),p,q)); continue
        s=r.choice('BS'); ty=r.choice(['LIM','LIM','LIM','MKT','IOC','FOK','POST','ICE','ICE'])
        pk=' %d'%r.choice([q,1 if not big else max(1,q//5),max(1,q//3),max(1,q-1)]) if ty=='ICE' else ''
        o.append('NEW %d %s %s %s %d %d%s'%(r.randrange(ids)+(2**53-10**7 if big else 0),r.choice(T),s,ty,0 if ty=='MKT' else p,q,pk))
    return [str(len(o))]+o
for s in range(1,9): cases.append(rnd(s,[60,150,300,400][s%4],[2,3,5,8][s%4],[1,2,4,10][s//2%4],[12,30,80,200][s%4],.1))
cases.append(rnd(50,3000,3,3,60,.15)); cases.append(rnd(51,3000,8,30,900,.12)); cases.append(rnd(52,400,4,2,100,.08,True,base=5*10**11))
cases.append(rnd(53,200000,8,40,50000,.12,top=.0005))
cases.append(rnd(54,200000,8,20000,200000,.15,top=.0005,base=10**6))
# one deep price level with cancels from the middle
r=random.Random(5);o=['NEW %d %s S LIM 100 5'%(i,r.choice(['a','b'])) for i in range(90000)]
p=list(range(90000));r.shuffle(p);o+=['CXL %d'%i for i in p[:60000]];o+=['TOP 1','MOD %d 100 3'%p[60001],'MOD %d 100 6'%p[60002],'NEW 1000000 c B LIM 100 100000','NEW 1000001 a B IOC 100 40000','TOP 1']
cases.append([str(len(o))]+o)
# iceberg with many refills
o=['NEW 1 a S ICE 100 50000 1','NEW 2 b S ICE 100 40000 1','NEW 3 a S LIM 100 2','NEW 4 c B FOK 100 90003','NEW 5 c B FOK 100 90002','TOP 3','NEW 6 a S ICE 100 10 4','NEW 7 c B LIM 100 3','MOD 6 100 6','TOP 1','MOD 6 100 2','TOP 1','MOD 6 100 1','MOD 6 100 9','TOP 1','MOD 6 99 2','TOP 2','NEW 8 b B POST 99 1','NEW 9 a B POST 99 1','NEW 10 a B POST 98 1','MOD 10 99 1','CXL 10','TOP 1','NEW 11 c B LIM 98 5','MOD 6 98 8','TOP 10','CXL 6','CXL 6','NEW 12 d S POST 98 1','NEW 12 d S POST 99 1','MOD 12 99 1','MOD 12 99 2','MOD 12 98 2','MOD 12 99 2','TOP 1']
cases.append([str(len(o))]+o)
# thousands of price levels with many FOKs that fail late + frequent TOP
r=random.Random(9);o=['NEW %d a S LIM %d 1'%(i,10**6+i) for i in range(20000)]
o+=['NEW %d b B LIM %d 1'%(50000+i,10**6-1-i) for i in range(20000)]
for i in range(800): o+=['TOP 10','NEW %d c B LIM %d 2'%(100000+i,10**6+20000),'NEW %d d S IOC 1 1'%(200000+i)]
for i in range(100): o+=['NEW %d a B FOK %d 5'%(300000+i,10**6+40000)]
cases.append([str(len(o))]+o)
os.makedirs('tests',exist_ok=True)
for i,c in enumerate(cases): open('tests/%02d.in'%i,'w').write('\n'.join(c)+'\n')
