import sys,random;sys.path.insert(0,'../../tools');import genlib
from datetime import date,timedelta
cs=[]
N=lambda e,f='2024-01-30 11:22:33',n=8:'NEXT %d %s %s'%(n,f,e)
cs.append([N(e) for e in ['0 0 0 * * *','* * * * * *','0 0 0 31 * *','0 0 0 29 2 *','0 0 0 29 2 * 2100-2110','0 0 0 L * *','0 0 0 L-30 * *','0 0 0 L-29 2 *','0 0 0 LW * *','0 0 0 1W * *','0 0 0 31W * *','0 0 0 30W 2 *','0 0 0 15W,L * *','0 0 0 * * 1#5','0 0 0 * * 5L','0 0 0 * * sunL,7#1','0 0 0 13 * 5','0 0 0 */10 * 5','0 0 0 13 * */3','0 0 0 13 * ?','0 0 0 ? * 1-5','0 0 0 ? * ?','0 0 22-2 * * *','0 0 22-2/2 * * *','50-10/7 0 0 * * *','0 0 0 * NOV-feb *','0 0 0 * nov-FEB/2 *','0 0 0 * * 5-7','0 0 0 * * 0-7','0 0 0 * * 7-2','0 0 0 * * 6-1','0 0 0 * * 6-0/2','0 0 0 * * 0-7/7','0 0 0 * * 5/1','0 0 0 * * 7/1','0 0 0 * * FRI-MON/2','0 5/20 3 * * *','0 0 0 5/10 * *','0 0 0 1 1 * 1999','0 0 0 1 1 * 2199','0 0 0 1 1 * 2190/4','0 0 0 1 1 * */100','0 0 0 1 JAN-JAN *','00 007 03 01 01 00','  0   0 0 1  1 * ']])
cs.append([N(e,n=1) for e in ['','0 0 0 1 1','0 0 0 1 1 * 2024 1','60 0 0 * * *','0 60 * * * *','0 0 24 * * *','0 0 0 0 * *','0 0 0 32 * *','0 0 0 * 0 *','0 0 0 * 13 *','0 0 0 * * 8','0 0 0 * * * 1899','0 0 0 * * * 2200','0 0 0 5-1 * *','0 0 0 * * * 2030-2020','0 0 0 1,,2 * *','0 0 0 , * *','a 0 0 * * *','0 0 0 * JANU *','0 0 0 * * MOND','0 0 0 JAN * *','*/0 0 0 * * *','*/10000 0 0 * * *','*/9999 0 0 * * *','0 0 0 1/2/3 * *','0 0 0 1-2-3 * *','0 0 0 -1 * *','0 0 0 L-31 * *','0 0 0 L-0 * *','0 0 0 0W * *','0 0 0 32W * *','0 0 0 W * *','0 0 0 L/2 * *','0 0 0 1W/2 * *','0 0 0 * * 1#6','0 0 0 * * 1#0','0 0 0 * * 8#1','0 0 0 * * L','0 0 0 * * 8L','0 0 0 * * #1','0 0 0 * * 1#','0 0 0 ?,1 * *','0 0 0 * ? *','? 0 0 * * *','0 0 0 1-L * *','0 0 0 * * 1-FRI','0 0 0 * * MON-5','0 0 0 * 1-DEC *','0 0 0 * * 1L-2','0 0 0 +1 * *','@yearly','@YEARLY','@monthly','@weekly','@daily','@hourly','@never','@yearly x','@every 5s','@every 5','@every s','@every 0s','@every 1000000000h','@every 1000000001s','@EVERY 007M','@every 5 s','@every  5s','@','0 0 0 */2,5 * 1','0 0 0 5,*/2 * 1','0 0 0 1 * ,','99999999999999999999 0 0 * * *','*/99999999999999999999 * * * * *','0 0 0 LW/1 * *','0 0 0 l * *','0 0 0 lw,l-1 * frIl','0 0 0 * * ? *','0 0 0 ? * * ?']])
cs.append(['COUNT 1900-01-01 00:00:00 2199-12-31 23:59:59 * * * * * *','COUNT 1900-01-01 00:00:00 2199-12-31 23:59:59 * * * * * * 2000','COUNT 2000-01-01 00:00:00 2000-01-01 00:00:00 * * * * * *','COUNT 2001-01-01 00:00:00 2000-01-01 00:00:00 * * * * * *','COUNT 1999-12-31 23:59:59 2000-01-01 00:00:01 * * * * * *','COUNT 1900-01-01 00:00:00 2199-12-31 00:00:00 0 0 0 29 2 *','COUNT 1900-01-01 00:00:00 2199-12-31 00:00:00 0 0 0 13 * 5','COUNT 1900-01-01 00:00:00 2199-12-31 00:00:00 0 0 0 ? * 1#5','COUNT 1900-01-01 00:00:00 2199-12-31 00:00:00 @every 7h','COUNT 1969-12-31 23:59:50 1970-01-01 00:00:10 @every 3s','COUNT 1900-01-01 00:00:00 1970-01-01 00:00:00 @every 7s','LAST 1900-01-01 00:00:00 * * * * * *','LAST 1900-01-01 00:00:01 * * * * * *','LAST 2024-03-01 00:00:00 0 0 0 29 2 *','LAST 2024-02-29 00:00:00 0 0 0 29 2 *','LAST 2024-02-29 00:00:01 0 0 0 29 2 *','LAST 2199-12-31 23:59:59 @every 1000000000s','LAST 1960-05-05 05:05:05 @every 11s','LAST 1900-01-01 12:00:00 @every 1000000000h','NEXT 3 1900-01-01 00:00:00 @every 1000000000s','NEXT 5 1960-01-01 00:00:00 @every 100000000h','NEXT 5 2199-12-31 23:59:57 * * * * * *','NEXT 3 2199-12-31 23:59:59 0 0 0 1 1 *','NEXT 2 1969-12-31 23:59:55 @every 7s','NEXT 4 1900-02-27 00:00:00 0 0 0 28-29 2 *','LAST 2024-05-01 00:00:00 bad','COUNT 2024-05-01 00:00:00 2024-06-01 00:00:00 0 0 0 1 1'])
def rnd(s):
    r=random.Random(s);o=[]
    def F(lo,hi,wrap=True,names=None):
        def v():
            x=r.randint(lo,hi); return names[x-lo] if names and r.random()<.3 and x-lo<len(names) else str(x)
        L=[]
        for _ in range(r.choice([1,1,1,2,3])):
            x=r.random()
            if x<.25: i='*'
            elif x<.6: i=v()
            else:
                a,b=r.randint(lo,hi),r.randint(lo,hi)
                if a>b and not wrap: a,b=b,a
                i='%d-%d'%(a,b)
            if r.random()<.3: i+='/%d'%r.choice([1,2,3,5,7,40])
            L.append(i)
        return ','.join(L)
    def t(): return '%s %02d:%02d:%02d'%(date(1900,1,1)+timedelta(r.randrange(109500)),r.randrange(24),r.randrange(60),r.randrange(60))
    for _ in range(60):
        dom=F(1,31,False) if r.random()<.6 else ','.join(r.choice(['L','LW','L-%d'%r.randint(1,30),'%dW'%r.randint(1,31),'1W','31W','%d'%r.randint(1,31)]) for _ in range(r.randint(1,2)))
        if r.random()<.2: dom='?'
        dow=F(0,7,True,'SUN MON TUE WED THU FRI SAT'.split()) if r.random()<.6 else ','.join(r.choice(['%d#%d'%(r.randint(0,7),r.randint(1,5)),'%dL'%r.randint(0,7),'friL','mon#2','%d'%r.randint(0,7)]) for _ in range(r.randint(1,2)))
        if r.random()<.2 and dom!='?': dow='?'
        e=' '.join([F(0,59),F(0,59),F(0,23),dom,F(1,12,True,'JAN FEB MAR APR MAY JUN JUL AUG SEP OCT NOV DEC'.split()),dow])
        if r.random()<.2: e+=' '+F(1900,2199,False)
        if r.random()<.1: e='@every %d%s'%(r.choice([1,7,90,100000,10**9]),r.choice('smh'))
        if r.random()<.05: k=r.randrange(len(e)); e=e[:k]+r.choice('#/-,WL9')+e[k:]
        o.append(r.choice(['NEXT %d %s %s'%(r.randint(1,6),t(),e),'NEXT %d %s %s'%(r.randint(1,6),t(),e),'COUNT %s %s %s'%(t(),t(),e),'LAST %s %s'%(t(),e)]))
    return o
for s in range(1,13): cs.append(rnd(s))
genlib.write(cs)
