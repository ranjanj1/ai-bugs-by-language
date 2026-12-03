import sys,random;sys.path.insert(0,'../../tools');import genlib
cs=[]
cs.append('''1.5
1.50
.5
5.
00.500
1E+3
1e-7
1e-6
0.000001
0.0000001
1E-10
12345E+2
0
0.00
0E+3
0E-10
-0
-0.0
neg(0)
neg(0.00)
neg(-0.0)
1e5
123e-1
1e9999
1e-9999
9.99e9999 + 1e9999
1e-9999/10
1e-9999 / 3
1e9998*100
-1e9998*100
0e9999*10
0e-9999*0.1
inf
-inf
NaN
-nan
INF - Inf
inf + inf
inf*0
inf*-2
-inf*-inf
inf/0
inf/-0
inf/neg(0)
1/inf
-1/inf
5//inf
-5//inf
5%inf
inf//2
inf//-2
inf%2
inf/inf
1/0
-1/0
1/neg(0)
0/0
0/5
0.00/5
0/5.00
0//0
5//0
5%0
0%5
neg(0)%5
-7%3
7%-3
-7//3
7.5//2
7.5%2
-7.5%0.20
-6%3
1e40//3
1e28//1
9999999999999999999999999999//1
1e30%7
nan^0
0^0
0.0^0
0^2
0.0^3
neg(0)^3
0^-1
neg(0)^-3
neg(0)^-2
2^10
2^-1
2^0.5
2^2.0
2^1000
2^999
10^-5
1.10^2
(-2)^3
(-2)^-3
-2^2
2^-2^2
2^3^2
inf^2
(-inf)^3
(-inf)^-3
inf^0
3^-2
7^999
0.5^999
1.5^-3
6/2
1/4
2.40/2
100/20
1E+2/2
2/3
1/3
10/3
1e3/8
1.000/8
1000/10
1000/1e1
1000.0/10
240/0.02
1/1024
7/128
1/3*3
1e20+1e-20
1-1
1.00-1
-1+1
neg(0)+neg(0)
neg(0)-0
0-0
0+neg(0)
+neg(0)
-0.00
+1.23456789012345678901234567890
abs(-1.50)
abs(neg(0))
strip(1.500)
strip(100)
strip(0.000)
strip(neg(0.0))
strip(inf)
round(2.5,0)
round(3.5,0)
round(-2.5,0)
round(1.005,2)
round(1234,-2)
round(1250,-2)
round(1350,-2)
round(5,-1)
round(15,-1)
round(0.04,1)
round(-0.04,1)
round(1,3)
round(0,3)
round(1e27,1)
round(1e26,1)
round(inf,2)
round(nan,2)
round(1,1.5)
round(1,100)
round(1,99)
round(1e-99,99)
round(1,2.0)
round(1,2e0)
min(1,2)
min(1.0,1)
max(1.0,1)
max(1,1.00)
min(nan,1)
min(-inf,1)
max(inf,inf)
min(0,neg(0))
min(neg(0),0)
cmp(1,1.00)
cmp(0,neg(0))
cmp(-inf,inf)
cmp(inf,inf)
cmp(1,nan)
cmp(1e9999,1e-9999)
sqrt(4)
sqrt(4.00)
sqrt(400)
sqrt(4e2)
sqrt(4e3)
sqrt(2)
sqrt(0.25)
sqrt(0)
sqrt(0.000)
sqrt(neg(0))
sqrt(neg(0.0))
sqrt(-1)
sqrt(inf)
sqrt(1e-9999)
sqrt(1e9999)
sqrt(152415787532388367501905199875019052100)
sqrt(10)
sqrt(1e1)
sqrt(1e2)
sqrt(2.25)
sqrt(0.0001)
sqrt(100.0)'''.split('\n'))
cs.append('''1 +
* 2
(1
1)
1 2
1..2
.
1e
1e+
1e12345
1e1234
1e01234
foo
abs
abs()
abs(1,2)
round(1)
min(1)
Abs(1)
LET abs 1
LET x
LET x 5
x
X
LET X x+1
X*x
LET y 1/0
y
LET z foo
z
LET x 1 +
x
LET nan 1
LET Inf 1
LET LET 3
LET+1
1 // 2
1 / / 2
1 ** 2
1 - - 1
1 -- 1
1+-+-1
2^^3
2^-+-1
$
1,2
()
abs((1))
 ( ( -3 ) ) 
LET a 1.10
LET b a*a
b
PREC 2
a
b
+b
b+0
b*1
abs(b)
neg(b)
strip(b)
1.25
1.35
99.5
99.4
995
PREC 1
0.95
95
9.5+0
15
25
1/3
2/3
1/8
125/100
PREC 60
1/7
2^199
sqrt(3)'''.split('\n'))
o=[]
for m in 'UP DOWN CEILING FLOOR HALF_UP HALF_DOWN HALF_EVEN'.split():
    for p in (1,3): 
        o+=['ROUND '+m,'PREC %d'%p]+['1.25','-1.25','+1.35','0.9995','-0.9995','99.95','1-1','1.00-1.0','-1+1','neg(0)+neg(0)','0+neg(0)','2/3','-2/3','1/3','1e9999*9.996','-1e9999*9.996','round(2.5,0)','round(-2.5,0)','round(0.5,0)','round(1.5,0)','round(-0.4,0)','round(2.51,0)','round(1.49,0)','sqrt(2)','sqrt(8)','3^5','(-3)^5','7^-2','-(0)','100.1','-100.1','100.5+0','1000+1','1000-1','2.5*1','7//2','-7.5%2','1e-9999/3','1.005+1.005','0.1+0.0001','-(-1.245)','min(1.2501,9)','abs(-1.2501)','neg(1.2501)']
cs.append(o)
def rnd(s):
    r=random.Random(s);o=[]
    def lit():
        d=''.join(r.choice('0123456789') for _ in range(r.choice([1,1,2,3,6,20,40])))
        k=r.randint(0,len(d)); t=d if r.random()<.4 else d[:k]+'.'+d[k:]
        if r.random()<.2: t+='e%d'%r.choice([0,1,-1,5,-9,30,-30,9990,-9990])
        return t
    def e(d):
        x=r.random()
        if d<=0 or x<.25: return lit() if r.random()<.9 else r.choice(['inf','nan','0','a','b','1e3','0.00'])
        if x<.65: return e(d-1)+' '+r.choice(['+','-','*','/','//','%','+','-','*','/'])+' '+e(d-1)
        if x<.72: return '('+e(d-1)+')'
        if x<.78: return '-'+e(d-1)
        if x<.85: return '('+e(d-1)+')^'+r.choice(['2','3','-1','-2','0','7','25','-20','2.0','0.5'])
        f=r.choice(['abs','neg','strip','sqrt','round','cmp','min','max'])
        if f in('abs','neg','strip','sqrt'): return '%s(%s)'%(f,e(d-1))
        if f=='round': return 'round(%s, %d)'%(e(d-1),r.randint(-4,6))
        return '%s(%s, %s)'%(f,e(d-1),e(d-1))
    o+=['LET a 1.50','LET b -0.0']
    for _ in range(90):
        x=r.random()
        if x<.06: o.append('PREC %d'%r.choice([1,2,3,5,9,16,28,60]))
        elif x<.14: o.append('ROUND '+r.choice('UP DOWN CEILING FLOOR HALF_UP HALF_DOWN HALF_EVEN'.split()))
        elif x<.2: o.append('LET %s %s'%(r.choice('ab'),e(2)))
        else: o.append(e(r.choice([1,2,3])))
    return [x for x in o if len(x)<400]
for s in range(1,15): cs.append(rnd(s))
genlib.write(cs)
