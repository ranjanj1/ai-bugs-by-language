import sys,random;sys.path.insert(0,'../../tools');import genlib
from datetime import date,timedelta
cs=[]
def one(r,i):
    st=date(r.choice([1999,2000,2019,2023,2024,2096]),1,1)+timedelta(r.randrange(366))
    if r.random()<.4: st=date(st.year,r.choice([1,2,3,8,12]),r.choice([28,29,30,31]) if True else 1) if r.random()<.0 else (date(st.year,st.month%12+1,1)-timedelta(1))
    k=r.choice([1,1,1,2,3,6,12]);n=r.choice([1,2,3,5,12,24]);amt=r.choice(['1000.00','99999.99','0.05','250000.00','1000000000000000.00','333.33'])
    A=int(amt.replace('.',''))
    o=['TERM %d'%n]
    if k>1: o.append('EVERY %d'%k)
    if r.random()<.5: o.append('EOM')
    m=r.choice(['level','level','equal','bullet'])
    if m=='level': m+=' '+'%d.%02d'%divmod(max(1,int(A/n*r.choice([1.02,1.1,.5,.001,2]))),100)
    o.append('METHOD '+m)
    if r.random()<.3: o.append('SKIP '+' '.join(str(r.randint(1,n+1)) for _ in range(r.randint(1,3))))
    span=n*k*30
    for _ in range(r.choice([0,0,1,2,5])): o.append('RATE %s %s'%(st+timedelta(r.randint(1,span+20)),r.choice(['0','3.5','-0.5','12.345678','100','7'])))
    for _ in range(r.choice([0,0,1,2,4])):
        d=st+timedelta(r.randint(0,span+10)) if r.random()<.7 else st
        o.append('EXTRA %s %s'%(d,r.choice(['0.01','10.00','250.00','%d.%02d'%divmod(A//2,100),'%d.%02d'%divmod(A*2,100)])))
    if r.random()<.3: o.append('FEE '+r.choice(['1.50','0.01','25.00']))
    if r.random()<.35: o.append('ROUNDUP '+r.choice(['0.05','1.00','50.00','100.00']))
    if r.random()<.2: o.append('STOP %d'%r.randint(1,n+1))
    r.shuffle(o)
    return ['LOAN L%d %s %s %s %s'%(i,amt,st,r.choice(['5','0','6.5','4.375','0.000001','19.99','-1']),r.choice(['30/360','ACT/360','ACT/365','ACT/ACT']))]+o+['END']
def rnd(s):
    r=random.Random(s);o=[]
    for i in range(r.choice([3,8,20])): o+=one(r,i)
    return o
cs.append('''LOAN f 100000.00 2023-08-31 6 30/360
TERM 7
METHOD bullet
END
LOAN f2 100000.00 2023-08-30 6 30/360
EVERY 1
TERM 7
METHOD bullet
END
LOAN f3 100000.00 2024-02-29 6 30/360
EOM
TERM 13
METHOD bullet
END
LOAN f4 100000.00 2024-02-29 6 ACT/ACT
TERM 12
EVERY 12
METHOD bullet
END
LOAN f5 100000.00 2023-11-30 6 ACT/ACT
EOM
TERM 5
METHOD equal
RATE 2023-12-31 7
RATE 2024-02-29 8
RATE 2024-02-29 9
END'''.split('\n'))
cs.append('''LOAN x 100.00 2024-01-15 10 ACT/365
TERM 5
METHOD level 25.00
EXTRA 2024-02-15 10.00
EXTRA 2024-01-15 5.00
EXTRA 2024-02-14 5.00
EXTRA 2024-03-01 5000.00
EXTRA 2024-03-02 5.00
END
LOAN y 0.05 2024-01-31 50 ACT/360
TERM 3
METHOD equal
END
LOAN z 100.00 2024-01-31 12 30/360
TERM 3
METHOD equal
FEE 0.37
ROUNDUP 10.00
END
LOAN w 1000.00 2024-01-31 120 30/360
TERM 4
METHOD level 50.00
SKIP 2 4
STOP 3
END
LOAN q 1000.00 2024-01-31 0 30/360
TERM 4
METHOD level 600.00
ROUNDUP 1000.00
FEE 1.00
END
LOAN q2 1000.00 2024-01-31 0 30/360
TERM 4
METHOD bullet
EXTRA 2024-03-31 1000.00
END
LOAN q3 10.00 2024-01-01 0.5 ACT/365
TERM 2
EVERY 12
METHOD bullet
END'''.split('\n'))
for s in range(1,14): cs.append(rnd(s))
r=random.Random(5);o=[]
for i in range(60):
    o+=['LOAN big%d 123456789012345.67 1999-12-31 %s %s'%(i,r.choice(['3.141592','0.1','7']),r.choice(['30/360','ACT/ACT'])),'TERM 600','METHOD level 900000000000.00','ROUNDUP 0.05']+['RATE %d-%02d-%02d %d.5'%(2000+j,1+j%12,1+j%28,j%9) for j in range(1,12)]+['END']
cs.append(o)
genlib.write(cs)
