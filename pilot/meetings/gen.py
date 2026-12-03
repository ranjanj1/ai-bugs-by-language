import random,sys,os
from datetime import date,timedelta
D=['MO','TU','WE','TH','FR','SA','SU']
Z=['ZONE NY -05:00 -04:00 3.2.0/02:00 11.1.0/02:00','ZONE BER +01:00 +02:00 3.5.0/02:00 10.5.0/03:00',
'ZONE SYD +10:00 +11:00 10.1.0/02:00 4.1.0/03:00','FIXED IST +05:30','FIXED UTC +00:00','ZONE LHI +10:30 +11:00 10.1.0/02:00 4.1.0/02:00',
'ZONE CHA +12:45 +13:45 9.5.0/02:45 4.1.0/03:45','ZONE AZO -01:00 +00:00 3.5.0/00:00 10.5.0/01:00','FIXED MIN -09:30','ZONE CAI +02:00 +03:00 4.5.5/00:00 10.5.4/24:00'.replace('24:00','23:59')]
def dt(r,y0,y1): return date(y0,1,1)+timedelta(r.randrange((date(y1,1,1)-date(y0,1,1)).days))
def rule(r):
    c=r.choice('DWWMN')
    if c=='D': return 'D/%d'%r.choice([1,1,2,3,7,10])
    if c=='W': return 'W/%d/%s'%(r.choice([1,1,2,3]),','.join(r.sample(D,r.randint(1,4))))
    if c=='M': return 'M/%d/%d'%(r.choice([1,1,2,3,12]),r.choice([1,15,28,29,30,31,31]))
    return 'N/%d/%s%s'%(r.choice([1,1,2,3]),r.choice([1,2,3,4,5,5,-1,-1,-2,-5]),r.choice(D))
def case(seed):
    r=random.Random(seed); n=r.choice([2,4,8,20]); o=list(Z); r.shuffle(o); o=o[:r.randint(3,len(o))]; names=[x.split()[1] for x in o]
    y=r.choice([1995,2012,2024,2025,2040]); out=o[:]
    for i in range(n):
        d=dt(r,y,y+1); t='%02d:%02d'%(r.choice([0,1,2,2,2,3,9,23]),r.choice([0,15,30,45]))
        ext=''
        c=r.random()
        if c<.35: ext=' COUNT %d'%r.choice([1,3,10,40])
        elif c<.6: ext=' UNTIL %s'%(d+timedelta(r.choice([0,30,200,400])))
        ru=rule(r)
        if r.random()<.4: ext+=' EXCEPT '+','.join(str(d+timedelta(k)) for k in sorted(r.sample(range(0,60),r.choice([1,3,8]))))
        out.append('MEET m%s%d %s %s %s %d %s%s'%(r.choice('AazZ'),i,r.choice(names),d,t,r.choice([1,15,30,60,90,1440,3000,20000]),ru,ext))
    for _ in range(r.randint(2,5)):
        a=dt(r,y,y+2+r.choice([0,0,1])); b=a+timedelta(r.choice([1,7,31,120,400])-(1))
        f='%sT%02d:%02d'%(a,r.randrange(24),r.choice([0,30,59])); g='%sT%02d:%02d'%(b+timedelta(1),r.randrange(0,1),0)
        if f>=g: continue
        out.append('%s %s %s'%(r.choice(['RANGE','RANGE','CLASH']),f,g))
    return out
cases=[open('spec.md').read().split('Example input\n\n')[1].split('\n\n')[0].replace('    ','').split('\n')]
# DST focused
for z,days in ((Z[0],['2025-03-09','2025-11-02']),(Z[2],['2025-10-05','2025-04-06']),(Z[5],['2025-10-05','2025-04-06']),(Z[6],['2025-09-28','2025-04-06']),(Z[7],['2025-03-30','2025-10-26'])):
    out=[z]; nm=z.split()[1]; i=0
    for d in days:
        dd=date.fromisoformat(d)-timedelta(1)
        for h in range(0,5):
            for m in (0,15,30,45):
                out.append('MEET x%02d%02d%d %s %s %02d:%02d 45 D/1 COUNT 3'%(h,m,i,nm,dd,h,m))
        i+=1
    for d in days:
        dd=date.fromisoformat(d)
        out.append('RANGE %sT00:00 %sT00:00'%(dd-timedelta(3),dd+timedelta(3))); out.append('CLASH %sT00:00 %sT00:00'%(dd-timedelta(3),dd+timedelta(3)))
    cases.append(out)
cases.append(['FIXED U +00:00']+['MEET z%d U 1990-01-0%d 00:00 20000 D/1'%(i,i+1) for i in range(8)]+['CLASH 2029-01-01T00:00 2030-02-01T00:00','RANGE 2029-01-01T00:00 2029-01-02T00:00','RANGE 1990-01-01T00:00 1990-01-01T00:01','RANGE 1989-12-31T00:00 1990-01-01T00:00'.replace('1989-12-31','1990-01-01').replace('1990-01-01T00:00 1990-01-01T00:00','1990-01-01T00:00 1990-01-01T00:02')])
cases.append([Z[0],'MEET leap NY 2024-02-29 12:00 60 M/12/29','MEET l31 NY 2024-01-31 23:30 60 M/1/31 COUNT 6','MEET n5 NY 2024-01-01 08:00 10 N/1/5MO COUNT 5','MEET nm5 NY 2024-01-01 08:00 10 N/1/-5MO COUNT 5','MEET w2 NY 2024-01-03 08:00 10 W/2/SU,MO,WE COUNT 7','RANGE 2024-01-01T00:00 2025-01-30T00:00','RANGE 2027-06-01T00:00 2028-06-01T00:00'])
for s in range(1,15): cases.append(case(s))
os.makedirs('tests',exist_ok=True)
for i,c in enumerate(cases): open('tests/%02d.in'%i,'w').write('\n'.join(c)+'\n')
