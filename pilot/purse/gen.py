import random,os
ex=open('spec.md').read().split('Example input\n\n')[1].split('\n\n')[0].replace('    ','').split('\n')
cases=[ex]
cases.append('''CUR USD 2
CUR USD 2
CUR usd 2
CUR KWD 3
CUR XXX 9
CUR YY 1
CUR ZZZ 08
CUR TTT 8
CUR JPY 0
ACC a USD
ACC a USD
ACC A USD 5.000
ACC b USD 0
ACC c USD 0.001
ACC d QQQ
ACC a QQQ
ACC toolongname12 USD
ACC toolongname1 USD
ACC e_ USD
ACC f USD -1
ACC g USD .5
ACC g USD 5.
ACC k KWD 1.234
ACC t TTT
ACC j JPY 100.00
DEP a 0
DEP a 0.00
DEP a 00012.5000
DEP a 1.005
DEP a -1
DEP a 1e3
DEP zz 1.005
DEP a
DEP a 1 1
dep a 1
BAL a
WD a 12.51
WD a 12.50
WD A 5.01
WD A 5
BAL A
BAL toolongname1
DEP j 1.0
DEP j 1.5
XFER a k 0.001
XFER a k 5
XFER a k 0
RATE USD KWD 0
RATE USD KWD 0.00
RATE USD KWD 0.123456789012345678901
RATE USD KWD 0.12345678901234567890
RATE USD QQQ 1
RATE USD USD 2
DEP a 100
XFER a k 0.01
BAL k
XFER a a 100.00
XFER a a 100.01
BAL a
XFER a zz 1
XFER k a 1.234
BAL a
BAL k
XFER k a 1.2344
XFER k a 0.0010
BAL a
RATE KWD USD 0.00000000000000000001
XFER k a 1
BAL a
SPLIT a 1
SPLIT a 1 b
SPLIT a 1 b:
SPLIT a 1 b:-1
SPLIT a 1 b:1234567890123
SPLIT a 1 b:0
SPLIT a 0 b:0
SPLIT a 1 b:0 k:1
SPLIT a 1.001 b:0
SPLIT a 1.001 b:0 k:1
SPLIT a 1 b:0 q:1
SPLIT a 99999 b:0
SPLIT a 99999 b:1
SPLIT a 0.07 b:1 A:1 a:1
BAL b
BAL A
BAL a
SPLIT a 0.01 b:999999999999 A:1
SPLIT a 0.02 b:1 b:1 b:1
BAL b
SPLIT a 0.10 b:0 A:3 toolongname1:0 b:7
BAL b
BAL
TOTAL USD
TOTAL QQQ
TOTAL usd
COMMIT
ROLLBACK
COMMIT now
BEGIN x
BEGIN'''.split('\n'))
cases.append('''CUR USD 2
BEGIN
CUR EUR 2
ACC a USD 50
DEP a 10
BEGIN
RATE USD EUR 0.9
ACC e EUR
XFER a e 5
BAL e
COMMIT
BEGIN
XFER a e 0.05
BAL e
XFER e a 0.01
BAL a
ROLLBACK
BAL a
BAL e
BEGIN
RATE USD EUR 2
ROLLBACK
XFER a e 1
BAL e
ROLLBACK
BAL e
ACC a USD
BAL a
CUR EUR 3
ACC e EUR
RATE EUR USD 3
DEP e 1
XFER e a 0.333
BAL a
XFER a e 0.01
BAL e
TOTAL EUR
COMMIT'''.split('\n'))
# half-even ties incl. negative
c=['CUR USD 2','CUR JPY 0','CUR BIG 8','RATE USD JPY 0.5','RATE BIG USD 0.5','ACC u USD 1000','ACC j JPY 1000','ACC b BIG 99999999999999999999999999999999999999999999999999.99999999']
for k in (1,2,3,5,7,9,11,13): c+=['XFER u j %d'%k,'BAL j']
for k in ('0.01','0.02','0.03','0.05','0.07','0.01000001','0.00999999','12345678901234567890123456789012345678901234567890.00000001'): c+=['XFER b u '+k,'BAL u','BAL b']
for k in ('1','-1','0.5','-0.5','2.5','0.0000000001','100','-100','33.3333333333','0','-0','-0.0','1.12345678901','+1','--1','-','1.'): c+=['INT u '+k,'BAL u','INT j '+k,'BAL j','INT b '+k,'BAL b']
c+=['TOTAL USD','TOTAL BIG','WD j 1','BAL j','ACC z USD','INT z 5','BAL z','INT z -5','BAL z']
cases.append(c)
c=['CUR USD 2','ACC u USD 100','WD u 0.50','INT u 1','BAL u','INT u 100','BAL u','INT u -50','BAL u','INT u -1','BAL u','DEP u 0.50','BAL u','INT u -100','BAL u','DEP u 0.05','INT u -10','BAL u','INT u -50','BAL u','WD u 0.07','INT u 50','BAL u']
cases.append(c)
def rnd(seed,n=120,bad=.12):
    r=random.Random(seed); cs={'USD':2,'JPY':0,'KWD':3,'BTC':8}; o=['CUR %s %d'%x for x in cs.items()]
    ac=[]
    for i in range(6): k=r.choice(list(cs)); ac.append(('a%d'%i,k)); o.append('ACC a%d %s%s'%(i,k,r.choice(['',' 0',' 10',' 5000',' 99999999999999999999999999'])))
    def am(d,big=False):
        x=r.random()
        if x<.05: return '0'
        i=str(r.randrange(10**r.choice([1,2,3,4,22 if x<.3 else 3])))
        d2=r.choice([0,d,d,d,d+1 if r.random()<bad else d]); return i+('.'+''.join(r.choice('0123456789') for _ in range(d2)) if d2 else '')
    for _ in range(n):
        c=r.choice(['DEP','DEP','WD','XFER','XFER','SPLIT','SPLIT','INT','BAL','TOTAL','BEGIN','COMMIT','ROLLBACK','RATE'])
        a,k=r.choice(ac);d=cs[k]
        if c in('DEP','WD'): o.append('%s %s %s'%(c,a,am(d)))
        elif c=='XFER': o.append('XFER %s %s %s'%(a,r.choice(ac)[0],am(d)))
        elif c=='SPLIT':
            same=[x for x,y in ac if y==k or r.random()<bad/3]
            o.append('SPLIT %s %s %s'%(a,am(d),' '.join('%s:%d'%(r.choice(same),r.choice([0,1,1,2,3,7,10,333333333333])) for _ in range(r.randint(1,7)))))
        elif c=='INT': o.append('INT %s %s%s'%(a,r.choice(['','-']),r.choice(['1','0.5','2.5','12.3456789','50','0.0001','10'])))
        elif c=='BAL': o.append('BAL '+a)
        elif c=='TOTAL': o.append('TOTAL '+k)
        elif c=='RATE': x,y=r.choice(list(cs)),r.choice(list(cs)); o.append('RATE %s %s %s'%(x,y,r.choice(['0.5','2','0.333333333333','150.25','0.00000001','7','1'])))
        else: o.append(c)
        if r.random()<.5: o.append('BAL '+r.choice(ac)[0])
    for x,_ in ac:o.append('BAL '+x)
    return o
for s in range(1,15): cases.append(rnd(s,random.Random(s).choice([80,200,700])))
os.makedirs('tests',exist_ok=True)
for i,c in enumerate(cases): open('tests/%02d.in'%i,'w').write('\n'.join(c)+'\n')
