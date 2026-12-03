import sys,random;sys.path.insert(0,'../../tools');import genlib
from datetime import date,timedelta
cs=[]
def rnd(s):
    r=random.Random(s);o=[];P=['ann','bob','Cy','dee'][:r.randint(1,4)];b=date(r.choice([1990,1999,2023,2024,2100]),r.choice([1,2,12]),r.randint(1,20))
    for p in P:
        for _ in range(r.randint(1,2)): o.append('RATE %s %d.%02d'%(p,r.randint(1,60),r.choice([0,50,33,99])))
        for _ in range(r.randint(0,3)): o.append('RATE %s %d.%02d FROM %s'%(p,r.randint(1,60),r.choice([0,50,33,99]),b+timedelta(r.randint(-3,15))))
    for _ in range(r.randint(0,4)): o.append('HOLIDAY %s'%(b+timedelta(r.randint(0,14))))
    if r.random()<.5: o.append('ROUND %d'%r.choice([1,5,6,10,12,15,20,30]))
    T=lambda:'%02d:%02d'%(r.randrange(24),r.choice([0,0,30,15,7,59]))
    for _ in range(r.choice([2,8,25])):
        x='SHIFT %s %s %s %s'%(r.choice(P),b+timedelta(r.randint(0,14)),T(),T())
        k=r.random()
        if k<.4: x+=''.join(' BREAK %d'%r.choice([0,10,15,29,30,45,60,400]) for _ in range(r.randint(1,2)))
        elif k<.7: x+=''.join(' BREAKS %s-%s'%(T(),T()) if r.random()<.5 else ' BREAKS %02d:00-%02d:%02d'%((lambda h:(h,h,r.randint(1,59)))(r.randrange(24))) for _ in range(r.randint(1,3)))
        o.append(x)
    r.shuffle(o); return o
cs.append('''RATE a 12.00
SHIFT a 2024-03-04 08:00 14:00
SHIFT a 2024-03-05 08:00 14:01
SHIFT a 2024-03-06 08:00 14:29
SHIFT a 2024-03-07 08:00 14:30
SHIFT a 2024-03-08 08:00 17:00 BREAK 10
SHIFT a 2024-03-09 08:00 18:00 BREAK 20
SHIFT a 2024-03-11 08:00 17:40 BREAK 30
SHIFT a 2024-03-12 08:00 17:50 BREAK 30
SHIFT a 2024-03-13 08:00 17:10 BREAK 5
RATE b 10.01
SHIFT b 2024-03-09 18:00 18:00
SHIFT b 2024-03-10 18:00 02:00
SHIFT b 2024-03-17 00:00 06:00
SHIFT b 2024-03-16 23:59 00:00
RATE c 9.99
SHIFT c 2024-03-04 06:00 05:00 BREAK 0
SHIFT c 2024-03-05 06:00 05:00 BREAK 120
SHIFT c 2024-03-06 12:00 12:30 BREAK 45
HOLIDAY 2024-03-10'''.split('\n'))
cs.append(['RATE q 10000.00']+['SHIFT q %s 00:00 00:00 BREAK 60'%(date(2024,1,1)+timedelta(i)) for i in range(60)]+['HOLIDAY 2024-01-01'])
for s in range(1,19): cs.append(rnd(s))
r=random.Random(2);cs.append(['RATE p%d %d.37'%(i,i+9) for i in range(40)]+['SHIFT p%d %s %02d:%02d %02d:%02d%s'%(r.randrange(40),date(2000,1,1)+timedelta(r.randrange(300)),r.randrange(24),r.randrange(60),r.randrange(24),r.randrange(60),r.choice(['',' BREAK 30',' BREAKS 12:00-13:00'])) for _ in range(2900)])
genlib.write(cs)
