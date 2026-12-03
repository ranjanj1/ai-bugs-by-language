import sys,random;sys.path.insert(0,'../../tools');import genlib
B='''UNIT min = 60 s
UNIT h = 60 min
UNIT day = 24h
PREFIX k = 1000
PREFIX M = 1e6
PREFIX m = 1/1000
PREFIX mi = 2
PREFIX d = 0.1
PREFIX da = 10
UNIT N = kg m / s^2
UNIT J = N m
UNIT W = J per s
UNIT g = kg/1000
UNIT ft = 0.3048 m
UNIT inch = ft/12
UNIT yd = 3 ft
UNIT ys = 2 s
UNIT n = 1e-9
UNIT bits = 3 bit
UNIT zero = 0 m'''.split('\n')
cs=[]
def S(l): return B+[x if x.split(' ')[0] in('LET','UNIT','PREFIX','SHOW','show','') else 'SHOW '+x for x in l]
cs.append(S(['5 km per 2 h','3 m^2','3m 4','3 (4 m)','3 m 4 s','m s^-1','1/2 m','1/2m','6 / 2 m s','6 / 2 * m','-2^2','2^-2','(-2)^2','-2 m^2','2^(1/2)','4^(1/2)','8^(2/3)','(-8)^(1/3)','(-8)^(2/3)','(-4)^(1/2)','(-8)^(2/6)','4^(2/4)','16^(-3/4)','0^0','0^-1','0^(1/2)','0^(-1/2)','0^(0/5)','m^(1/2)','(4 m)^(1/2)','sqrt(2)','sqrt(9 m^2 s^-4)','sqrt(m)','abs(-3 m)','abs -3','sqrt 4','1/0','1/(m-m)','5 / zero','m + s','m + 1','(1 m)^60','1^(1/0)','2^1.5','2^(1.5/2)','2^x','2^','2 ^ - 3','2 ^ (-3/1)','2^(3)','2^(3/-1)','2^+2','2^2^2','5km','5e3m','5e m','5em','5e+','1e-3 km','1.5e2','1.','.5','1e400','1e-400','1 - - 1','1 + + 1','1 * - 2','2 per 4','2 per','per 2','()','','(','3)','3 $','$x','$x $y','m m','mm','mmm','kkm','dam','dm','daN','dag','Mis','mins','hs','ms','mss','ss','s','yds','days','inchs','inches','kmins','minn','mi','mibit','bits','kbits','n','nn','kn','zzz','IN','3 IN','3 m in','7 m IN m,','7 m IN','7 m IN 3','7 m IN m s','7 m IN per','7 m IN (m)','x + 1/0','1/0 + (m+s)','(m+s) + 1/0','sqrt(-1) + (m + s)','sqrt(-2)','sqrt(1/2)','sqrt(1/4)','sqrt(0.25)']))
cs.append(S(['100000 s IN h, min, s','-100000.5 s IN h, min, s','59.9999999999999 s IN min, s','3599.99999999999999 s IN h, min, s','3600 s IN h, min, s','0 s IN h, min, s','-0.1 s IN h, min, s','1 day IN day, min','5 km IN km, m, mm','5.25 ft IN ft, inch','1 yd IN yd, ft, inch','1 m IN ft, inch','1 m IN yd, m','1 h IN min, h','1 h IN h, h','1 h IN m, s','1 h IN h, m','1 h IN s, m','1 m IN zero','1 m IN m, zero','1 m IN zero, m','3 kN / 2 m^2 IN N','3 kN IN N','3 kN IN J','1 W h IN J','1 kW h IN MJ','1 km per h IN m','1e20 s IN day, s','1.23456789012345e7 s IN h, s','1e-9 s IN min, s','123456789.123456 s IN min, s','12345678901.5 s IN s','7.25 mins IN h','7.25 h IN mins','90 s IN mins','90 s IN mins, ss','2 m IN km','1 m IN foo','foo IN m','1/0 IN foo','1/0 IN s','m+s IN m','1 m IN m,s']))
cs.append(S(['1/3','2/3','1e15','999999999999999','123456789012345','99999999999999.95','0.000001','0.0000001','0.00000123456789012345','1e14','1e14 + 0.5','1234567890125','12345678901.25','123456789012.5','123456789013.5','1234567890125e-1','0.1 + 0.2','100','1000 m','-1e-9','1.25e-9','3e20','999999999999.5','9999999999995','1e0','12.50','1/7 m^(1/2)','m^(-3/2) s^(2/4)','5 m/m','0 m','-0','m^0','(s^2)^(1/2)','(m^(1/3))^3','kg A K mol bit m s','1 / (s m kg)','2^60','2^-60','(1/3)^60','(2 m)^-3','3^(60/2)','(27/8)^(1/3)','1e-7','9.9999999999999e-7','9.99999999999949e14','9.99999999999951e14']))
cs.append(S(['UNIT m = 3 s','UNIT h = 1','UNIT foo = bar','UNIT foo = 1/0','UNIT foo = 3 h','foo','kfoo IN h','foos','UNIT foos = 1 s','foos','kfoos','UNIT per = 1','UNIT IN = 1','UNIT $a = 1','UNIT a1 = 1','UNIT toolongnameaa = 1','UNIT = 1','UNIT x 1','UNIT x =','UNIT x = 1 2','LET $a = 5 m','LET $a = $a + 1 km','$a','LET a = 1','LET $b = $c','LET $c = m + s','$c','LET $ab=2','$ab$a','2$ab','$ab 2','$ab(3)','$ab^2 m','PREFIX k = 2','PREFIX q = 1 m','PREFIX q = 0','PREFIX q = 1/0','PREFIX q = 3','3 qm','qkm','PREFIX per = 2','PREFIX s = 100','ss','sss','sm','UNIT sm = 7 A','sm','UNIT kh = 1 K','khs','kh','kks','show 3','SHOW','FOO 3','LET $x = sqrt(2)','UNIT sqrt = 5 m','sqrt','sqrt (4)','sqrt 4','3 sqrt','sqrt * 2','UNIT abs = 2','abs(3)','UNIT e = 9 s','5e','5 e','5e2','5e-','LET $e = 1','UNIT t = 2 t','UNIT neg = -5 m','3 m IN neg','3 m IN neg, m','-3 m IN neg','UNIT half = 1/2','3 half IN half','3 IN half','PREFIX km = 5','kmm','kms','kmg']))
def rnd(s):
    r=random.Random(s);o=list(B)
    us=['m','s','kg','km','min','h','N','kN','J','mW','g','ft','inchs','days','ms','dam','foo','$a','$b','kbit','n']
    def e(d):
        x=r.random()
        if d<=0 or x<.3: return r.choice(['%d'%r.randint(0,12),'%.2f'%r.uniform(0,50),'1e%d'%r.randint(-5,9)])+r.choice(['',' ',' '])+r.choice(us+['','']) if r.random()<.7 else r.choice(us)
        if x<.5: return e(d-1)+r.choice([' + ',' - ','+'])+e(d-1)
        if x<.75: return e(d-1)+r.choice([' * ',' / ',' per ','/'])+e(d-1)
        if x<.85: return '('+e(d-1)+')'+r.choice(['','^2','^-1','^(1/2)','^(2/3)','^0'])
        if x<.9: return '-'+e(d-1)
        return r.choice(['sqrt','abs'])+'('+e(d-1)+')'
    for _ in range(60):
        x=r.random()
        if x<.15: o.append('LET %s = %s'%(r.choice(['$a','$b']),e(1)))
        else: o.append('SHOW '+e(r.choice([1,1,2,3]))+r.choice(['','','',' IN m',' IN h, min, s',' IN km',' IN s',' IN N',' IN kms, m, mm']))
    for _ in range(25):
        v='%s s'%r.choice(['%d'%r.randint(0,10**7),'%.4f'%r.uniform(-10**5,10**5)]);o.append('SHOW '+v+r.choice([' IN day, h, min, s',' IN h, min',' IN min, ms',' IN day',' IN ys, s']))
    return o
for s in range(1,15): cs.append(rnd(s))
genlib.write(cs)
