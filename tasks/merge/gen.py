import sys,random;sys.path.insert(0,'../../tools');import genlib
cs=[]
def rnd(s):
    r=random.Random(s);al=r.choice(['ab','abc ','aab  c','é😀a ','abcdefgh   ','a']);L=lambda n:''.join(r.choice(al) for _ in range(r.randint(0,n)))
    k=r.choice([0,1,3,10,60,3000]);n=r.choice([1,4,20,80]);tr=[L(r.choice([5,30,120])) for _ in range(n)]
    tr=[x for x in tr if x not in('---','===')]
    return ['TRAIN %d'%k]+tr+['---']+[L(60) for _ in range(12)]+['===']+[' '.join(str(r.choice([r.randrange(256),r.randrange(256,262),r.choice([0xe2,0x82,0xac,0xf0,0x9f,0x98,0x80,0xc3,0xa9,0xed,0xa0,0xc0,10,13,9,65]),r.randrange(300)])) for _ in range(r.randint(0,14))) for _ in range(14)]
for s in range(1,22): cs.append(rnd(s))
cs.append(['TRAIN 5','---','a b','','  ',' a','a ','===','226 130 65','192 128','237 160 128','240 159 152','240 159 152 128','244 144 128 128','255','128 128','224 128 128','194','','256','65 66  67' if False else '65 66','0','10 13 9 92','239 191 189','-1','1e2','99999999999999999999','195 169','195 195 169','240 128 128 128','244 143 191 191','245 128'])
cs.append(['TRAIN 50']+['a'*20000,'b'*19999+' '+'ab'*5000]+['---','a'*20000,'b'*20000,'ab'*10000,'ba'*10000]+['==='])
r=random.Random(8);V=[''.join(r.choice('etaoinshrdlucmfw') for _ in range(min(9,1+int(r.expovariate(.3))))) for _ in range(25000)]
cs.append(['TRAIN 1500']+[' '.join(V[min(24999,int(r.paretovariate(.8)))] for _ in range(60)) for _ in range(5000)]+['---']+[' '.join(r.choice(V) for _ in range(50)) for _ in range(700)]+['===']+[' '.join(str(r.randrange(256,1700)) for _ in range(30)) for _ in range(20)])
genlib.write(cs)
