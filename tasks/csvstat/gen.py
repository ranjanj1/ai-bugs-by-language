import sys,random;sys.path.insert(0,'../../tools');import genlib
cs=[]
D='k,v,t\na,1,x\nb,2,\na,3,y\nb,,z\nc,q,"w"\na,1.5,x\n'
def add(req,t): cs.append((req+'\n'+t).rstrip('\n').split('\n') if t.endswith('\n') else (req+'\n'+t).split('\n'))
for q in ['SHOW count','KEY k SHOW k,count,sum(v),mean(v),min(v),max(v),median(v),dev(v),filled(v),uniq(t),first(t),last(t)','KEY k SHOW sum(v),k SORT 1','KEY k SHOW sum(v),k SORT -1','KEY k SHOW k,p0(v),p1(v),p34(v),p50(v),p99(v),p100(v)','KEY k,t SHOW k,t,count SORT -3,-2','KEY t SHOW t,count SORT 1 TOP 2','KEY k SHOW last(t),k SORT -1','KEY k SHOW k TOP 1','KEY k SHOW k SORT 1 TOP 99']: add(q,D)
for q in ['','SHOW','KEY k','KEY SHOW count','show count','SHOW count SORT','SHOW count SORT 2','SHOW count SORT 0','SHOW count SORT -1','SHOW count SORT 01','SHOW count TOP 0','SHOW count TOP','SHOW count TOP 1000001','SHOW count TOP 1 SORT 1','SHOW p101(v)','SHOW p05(v)','SHOW p(v)','SHOW avg(v)','SHOW sum()','SHOW sum(v','SHOW sum','SHOW k','KEY k SHOW v','KEY z SHOW count','SHOW sum(z)','KEY k SHOW k,','KEY k,, SHOW k','SHOW  count','SHOW count ','SHOW count(v)','KEY count SHOW count','SHOW col(v)','KEY k SHOW k SORT 1,,2']: add(q,D)
H='n\n'
nums=['1','-1','+1','1.5','1.','.5','1,234','1,234,567','12,34','1234,567','0,123','001','1,23','1,2345','1,234.5','-1,234.567891','1.1234567','5%','(5)','(5%)','(5)%','(-5)','(+5)','( 5 )','()','(1,000.25%)',' 7 ','7 %','--1','1e3','∞','٣','999999999999999','1000000000000000','999,999,999,999,999.999999','-0','(0)','0.00','0.00005','-0.00005','0.00004','12%%','%','-','(','1 2','$5']
for x in nums: pass
add('KEY n SHOW n,sum(n),count','n\n'+'\n'.join('"%s"'%x for x in nums)+'\n')
add('SHOW sum(n),mean(n),median(n),dev(n),min(n),max(n),filled(n),uniq(n),count','n\n'+'\n'.join('"%s"'%x for x in nums)+'\n')
for q,t in [('SHOW count,first(a),last(b)','a,b\r\n"x\r\ny",2\r\n\r\n3,"4"\r\n'),('SHOW count,first(a),last(b)','\n\n\r\na,b\n\n1,2\n\n'),('SHOW count','a,b\n1,2,3\n'),('SHOW count','a,b\n"1"x,2\n'),('SHOW count','a,b\n"1,2\n'),('SHOW count',''),('SHOW count','\n\n'),('SHOW count,first(a)','a'),('SHOW count,filled(b),last(a)','a,b\n1\n,\n,,'),('SHOW count,filled(b)','a,b\n,\n""\n" "\n'),('KEY a SHOW a,count','a ,b, a\n1,2,3\n1,2,4'),('SHOW last(a)','a,b\nx"y"z,""""\n'),('SHOW last(b),last(a)','a,b\n"p|q\\r","a""b"\n'),('SHOW last(a),last(b)','a,b\nx\ry,"z\r"\n'),('SHOW count','a,b\n"1"\r,2\n'),('SHOW last(b)','a,b\n1,2\r'),('SHOW last(c),count','a,"b\nb", c \n1,2,é😀\n'),('SHOW count','"a\n'),('SHOW sum(zz)','"a\n'),('SHOW count,sum(a)','a,b\n'),('KEY a SHOW a,count','a,b\n'),('SHOW sum(zz)','a\n1,2\n'),('SHOW count','a\n1,\n'),('SHOW count,first(a)','a\n"",\n'),('SHOW count,filled(a)','a\n""\n\n""'),('SHOW last(a)',' "a"\n" x"\n'),('SHOW count,uniq(a)','a\n1\n1.0\n 1\n"1"\n'),('SHOW count,last(a)','﻿a\n1\n' if False else 'a\n1\n')]: add(q,t)
add('KEY k SHOW k,dev(v),mean(v) SORT -2,1','k,v\n'+'\n'.join('%s,%s'%x for x in [('a',1),('a',2),('b','0.0001'),('b','0.0002'),('c',5),('c',5),('d','999999999999999'),('d','-999999999999999'),('d','0.5'),('e',1),('f','0.1'),('f','0.2'),('f','0.3'),('g','0.00005'),('g','0.00015'),('h','1'),('h','2.0001'),('i','3'),('i','3.0001')])+'\n')
add('KEY k SHOW k,sum(v),mean(v) SORT 3,2','k,v\n'+'\n'.join('%s,%s'%x for x in [('a','0.1'),('a','0.2'),('b','0.3'),('c','0.30000'),('d','0.300001'),('e','9007199254740993'[:15]),('e','0.000001'),('z','-0.00004'),('y','-0.00005'),('x','0.00015'),('w','1.00005'),('v','2.00015')])+'\n')
add('KEY t SHOW t SORT 1','t\n😀\n￿\né\nz\nZ\na\n""\n"a b"\n-\n')
def rnd(s):
    r=random.Random(s);rows=[]
    hd=['k','v','w','t']
    for _ in range(r.choice([0,3,20,200])):
        f=[r.choice(['a','b','','"a"','é']),r.choice(['%d'%r.randint(-50,50),'%.2f'%r.uniform(-9,9),'"%s"'%format(r.randint(0,10**6),','),'(%d)'%r.randint(1,9),'%d%%'%r.randint(1,200),'x','','"1,2"']),r.choice(['1','2','3','0.333333','999999999999999','']),r.choice(['x','"y,z"','"q\nr"','""','"a""b"','p|q','x '])]
        rows.append(','.join(f[:r.choice([4,4,4,4,3,2])]))
    it=['k','count']+r.sample(['sum(v)','mean(v)','min(w)','max(v)','median(v)','dev(v)','dev(w)','p50(v)','p25(w)','p90(v)','uniq(t)','filled(w)','first(t)','last(t)','mean(w)','sum(w)'],4)
    q='KEY k'+r.choice(['','',',t'])+' SHOW '+','.join(it)+(' SORT '+','.join(r.choice(['','-'])+str(r.randint(1,6)) for _ in range(r.randint(1,2))) if r.random()<.7 else '')+(' TOP %d'%r.randint(1,4) if r.random()<.3 else '')
    nl=r.choice(['\n','\n','\r\n'])
    return (q+'\n'+nl.join([','.join(hd)]+rows)+r.choice(['',nl,nl+nl])).split('\n')
for s in range(1,15): cs.append(rnd(s))
r=random.Random(4)
add('KEY k SHOW k,count,sum(v),median(v),dev(v),uniq(t),last(t) SORT -3 TOP 20','k,v,t\n'+'\n'.join('%d,"%s",%s'%(r.randrange(500),format(r.randint(-10**9,10**9),',')+'.%02d'%r.randrange(100),r.choice(['x','"y\nz"','','"a""b"'])) for _ in range(150000))+'\n')
genlib.write(cs)
