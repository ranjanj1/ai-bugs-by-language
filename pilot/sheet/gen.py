import random,os
ex=open('spec.md').read().split('Example input\n\n')[1].split('\n\n')[0].replace('    ','').split('\n')
cases=[ex]
def F(*a): return ['SET A%d %s'%(i+1,x) for i,x in enumerate(a)]
D=['DUMP']
cases.append(F('=-2^2','=2^-1','=2^3^2','=(-2)^63','=2^63','=2^62+(2^62-1)','=0^0','=(-1)^9223372036854775807','=1^999999999999','=0^5','=-2^63','=(-9223372036854775807-1)/-1','=(-9223372036854775807-1)%-1','=-9223372036854775808','=7/-2','=-7/2','=7%-3','=-7%3','=-7%-3','=1/0','=1%0','=--5','=+-+5','=2*-3','=ABS(-9223372036854775807-1)','=3037000500*3037000500','=9223372036854775807+1','=-(-9223372036854775807-1)','=100000000000^2','=-3^3','=2^-0','=10^18','=10^19','=(0-10)^19','=-1^2','=5-3-1','=100/10/5','=100/7%3*2','=2^2^3','=(0-9223372036854775807)-1')+D)
cases.append(F('007','-0','-','+5','9223372036854775808','-9223372036854775808','1.5',' 5','=','= ','="5"+1','="-07"*2','="abc"*2','="abc"+1/0','="abc"+99999999999999999999','="99999999999999999999"+"abc"','=TRUE+TRUE','=TRUE&1','=B9&"x"','=B9','=-B9','="a""b"','=""','=""&B9','=LEN("")','=LEN(A8)','=A8+1','=1=1','=1="1"','="a"<TRUE','=5<"a"','=FALSE<TRUE','="B"<"a"','=B9=0','=B9=""','=B9=FALSE','=B9=C9','=B9<1','=B9>"a"','=1<2<3','="a"="A"','=1&2=12','=1&2="12"','=1+2&3+4','=A5+1','=UPPER("aßéZz")','=UPPER(TRUE)','=LEN(-12)','=true','=False','=tRUE&""')+D)
cases.append(F('=sum(1,2','=SUM()','=FOO(1)','=A0','=A01','=a1','=ABC1','=A1000','=1 2','=1+','=*2','=(1','=1)','="x','=A1:B2','=SUM((B1:B2))','=IF(1)','=IF(1,2,3,4)','=NOT()','=ABS(1,2)','=SUM(B1:B2','=IFERROR(FOO(1),2)','=IF(FALSE,A1:A2,1)','=1,2','=SUM(1,)','=TEXTJOIN(",")','=TEXTJOIN(B1:B2,1)','=COUNT(B1:B2)','= sum ( 1 , 2 ) ','=MAX(b1)','=1..2','=1.5','=#','=SUM(B1 : B2)','=TRUE()','=-','=--','=1<>2','=1< >2','=1><2','=1==2','="a"&','=MID("a",1)','=LEN(B1:B2)','=AND(B1:B2)','=1e5','=A','=1A','=A1B')+D)
cases.append(['SET B1 3','SET B2 x','SET B3 =TRUE','SET B4 5','SET B5 -2','SET C1 7','SET C3 10','SET D1 ="4"']+F('=SUM(B1:B5)','=SUM(B5:B1)','=SUM(C5:B1)','=MIN(B1:C5)','=MAX(B1:C5)','=COUNT(B1:D9)','=SUM(D1)','=SUM(D1+0)','=SUM(D1&"")','=SUM("4",TRUE,E9)','=COUNT("4",TRUE,E9,"x",1/0)','=COUNT(E9+0)','=COUNT(E9&"")','=SUM("x",1/0)','=MIN(B2)','=MAX(B2:B3)','=MIN(-5,B1:B5)','=SUM(B2,1)','=SUM(1,"x")','=TEXTJOIN("-",B1:C5)','=TEXTJOIN(E9,B1:C3,"",1=1)','=TEXTJOIN(", ","",E9,"")','=TEXTJOIN(5,1,2)','=IF(B2,1,2)','=IF(E9,1)','=IF(0,1/0,"ok")','=IF(D1,1,2)','=IF(1/0,1,2)','=IF(-1,E9)','=IF(TRUE,E9)&"z"','=LEN(IF(TRUE,E9))','=AND(0,1/0)','=AND(1,1/0)','=OR(1,"x")','=OR(0,"x",1)','=AND("x",0)','=OR(E9)','=NOT(E9)','=NOT("x")','=MID("héllo wörld",2,4)','=MID("abc",0,1)','=MID("abc",4,1)','=MID("abc",2,-1)','=MID("abc","2","1")','=MID("abc",2,9223372036854775807)','=MID("abc","x",1/0)','=MID(12345,2,3)','=MID("a😀b👍c",2,3)','=LEN("a😀b👍c")','="😀"<"￿"','="é"<"z"','=SUM(9223372036854775807,1,-5)','=SUM(9223372036854775807,1)','=COUNT(IF(TRUE,E9))','=SUM(IF(TRUE,B2))','=IFERROR(1/0,E9)','=IFERROR(A13,"caught")','=IFERROR(E9,1)&"q"','=MAX(1/0,FOO)','=MIN(B1,1/0,"x")','=SUM(E1:ZZ999)')+['SET ZZ999 1','SET AA1 2','SET Z1 =AA1','SET AB2 😀 text ','GET ZZ1','GET A1','GET AB2','GET E1']+D)
cases.append(['SET A1 =B1','SET B1 =C1+1','SET C1 =IFERROR(A1,5)','SET D1 =IFERROR(B1,7)','SET E1 =D1+A1','SET F1 =F1','SET G1 =IF(TRUE,1,G1)','SET H1 =IFERROR(1,H1)','SET I1 =AND(FALSE,I1)','SET J1 =AND(TRUE,J1)','SET K1 =SUM(A1:L1)','SET L1 =COUNT(K1)','SET M1 =COUNT(A1:B1)','SET N1 =IFERROR(N1,1)','SET O1 =IF(FALSE,O1)','SET P1 =IFERROR(Q1,R1)','SET Q1 =P1','SET R1 =IFERROR(P1,3)','SET S1 =IF(IFERROR(T1,0)=0,U1,1)','SET T1 =S1','SET U1 =IFERROR(S1,9)','SET V1 =U1&"!"','SET W1 =IFERROR(V1,"w")','SET X1 =Y1*0','SET Y1 =Z1','SET Z1 =IF(X2,Y1,4)','DUMP','SET X2 1','DUMP','GET X1','SET F1 2','SET A1','SET A1 ','DUMP','GET A1','SET C1 =IFERROR(A1,5)','GET D1','SET B1 =1/0','SET J1 =OR(TRUE,J1)','SET N1 =SUM(N2:N9)','SET N3 =N1','GET N1','GET N3','DUMP'])
n=3000
cases.append(['SET A%d =A%d+1'%(i,i+1) for i in range(1,999)]+['SET A999 =B1+1']+['SET B%d =B%d+1'%(i,i+1) for i in range(1,999)]+['SET B999 =C1']+['SET C%d =IFERROR(C%d+1,0)'%(i,i+1) for i in range(1,990)]+['GET A1','SET C990 =5','GET A1','SET C990 =C1','GET C500','GET B1','GET A1','SET C990 ="x"','GET C1','GET C989'])
cases.append(['SET A%d =A%d'%(i,i%600+1) for i in range(1,601)]+['SET B%d =IFERROR(SUM(A1:A%d)+B%d,%d)'%(i,i,i-1,i) for i in range(2,400)]+['SET B1 1']+['DUMP','SET A600 1']+['DUMP']*3)
o=[]
for r in range(1,100):
    for c in range(30):
        cn='ABCDEFGHIJKLMNOPQRSTUVWXYZ'[c] if c<26 else 'A'+'ABCD'[c-26]
        o.append('SET %s%d %s'%(cn,r,'=%s%d%%97+%d'%(cn,r-1,c) if r>1 else str(c)))
for k in range(28): o+=['SET A1 %d'%k,'SET AE%d =SUM(A%d:AD%d)'%(k+1,k+1,k+1),'DUMP']
cases.append(o)
def rnd(seed):
    r=random.Random(seed); C=[c+str(i) for c in r.choice(['ABC','ABCDE']) for i in range(1,r.choice([4,6,9]))]; C=r.sample(C,len(C))
    fs=['SUM','MIN','MAX','COUNT','IF','IFERROR','AND','OR','NOT','ABS','LEN','UPPER','MID','TEXTJOIN']
    def rr():
        a,b=r.choice(C),r.choice(C); return a+':'+b
    def e(d):
        x=r.random()
        if d<=0 or x<.3: return r.choice(C) if r.random()<.5 else r.choice(['0','1','2','7','10','9223372036854775807','"a"','"12"','""','TRUE','FALSE','"b c"','"é"'])
        if x<.55: return e(d-1)+r.choice([' ',''])+r.choice(['+','-','*','/','%','^','&','=','<>','<','<=','>','>='])+e(d-1)
        if x<.62: return r.choice('-+')+e(d-1)
        if x<.7: return '('+e(d-1)+')'
        f=r.choice(fs)
        n={'IF':r.choice([2,3]),'IFERROR':2,'NOT':1,'ABS':1,'LEN':1,'UPPER':1,'MID':3}.get(f) or r.randint(1,3)
        if f=='TEXTJOIN': n+=1
        a=[rr() if f in('SUM','MIN','MAX','COUNT','TEXTJOIN') and not(f=='TEXTJOIN' and i==0) and r.random()<.35 else e(d-1) for i in range(n)]
        return r.choice([f,f.lower(),f])+'('+','.join(a)+')'
    o=[]
    for _ in range(r.choice([40,150])):
        x=r.random(); c=r.choice(C)
        if x<.6: o.append('SET %s =%s'%(c,e(r.choice([1,2,3]))))
        elif x<.75: o.append('SET %s %s'%(c,r.choice(['5','-3','text','0','', '12','9223372036854775807','é😀'])))
        elif x<.95: o.append('GET '+c)
        else: o.append('DUMP')
    import re
    return [x for x in o if len(x)<300 and not re.search(r'[(,] *\([A-E][0-9]\) *[,)]',x)]+['DUMP']
for s in range(1,13): cases.append(rnd(s))
if __name__=='__main__':
    os.makedirs('tests',exist_ok=True)
    for i,c in enumerate(cases): open('tests/%02d.in'%i,'w').write('\n'.join(c)+'\n')
