import sys,random;sys.path.insert(0,'../../tools');import genlib
def hand(r,pj,decks,bias):
    D=[a+b for a in '23456789TJQKA' for b in 'cdhs']*decks
    if bias==1: D=[c for c in D if c[1] in 'cd']
    if bias==2: D=[c for c in D if c[0] in 'A2345TK']
    if bias==3: D=[c for c in D if c[0] in 'QKA']
    r.shuffle(D)
    c=lambda:'*' if r.random()<pj or not D else D.pop()
    o=['BOARD '+' '.join(c() for _ in range(5))];n=r.randint(2,6);k=0
    am=[0,1,5,100,100,101,333,10**15]
    L=[]
    for i in range(n):
        f=r.random()<.3 and not(i==n-1 and not any(x[2] for x in L))
        L.append(('p'+'abcdefghijkl'[i],r.choice(am),not f))
    for nm,a,i in L: o.append('%s %d %s'%(nm,a,'IN %s %s'%(c(),c()) if i else 'FOLD'))
    return o
def rnd(s):
    r=random.Random(s);o=[]
    for i in range(40):
        if i:o.append('')
        o+=hand(r,r.choice([0,0,.1,.2,.4,.7]),r.choice([1,2,5]),r.randrange(4))
    return o
cs=[]
cs.append('''BOARD * * * * *
a 1 IN * *
b 2 IN 2c 2d
c 2 IN 2c 3d

BOARD Ac 2c 3c 4c 9d
a 5 IN * 9h
b 5 IN 5c 6c
c 5 IN 5d 9s

BOARD As As As Ks Ks
a 10 IN As 2d
b 10 IN * 2d
c 3 IN Qs Js

BOARD Kc Kd Qh Qs 2c
a 10 IN * 3d
b 10 IN Kh 2d
c 10 IN Ac Ad
d 7 IN * *

BOARD 2c 3c 4c 5c Kd
a 10 IN Ad Ah
b 10 IN 6d 7d
c 10 IN * Kh
d 10 IN Ac 2d

BOARD 2c 7d 9h Js Kd
a 100 FOLD
b 30 IN Ac Qd
c 30 IN Ad Qh
d 20 IN As 3c
e 30 IN Ah Qc

BOARD 2c 7d 9h Js Kd
a 100 FOLD
b 30 IN Ac Qd
c 5 FOLD

BOARD 2c 7d 9h Js Kd
a 0 IN 3c 4d
b 0 IN 3d 4c

BOARD * 7d 9h Js Kd
a 4 IN 3c 4d
b 4 IN Ad 4c
c 4 IN Kc Kh
d 4 IN 8c Tc
e 4 IN Qd *

BOARD 9c 9d 9h 9s 2c
a 4 IN 9c Ad
b 4 IN * 3d
c 4 IN Kd Kh

BOARD * 5c 5d 8h 8s
a 4 IN 5h 2d
b 4 IN 8c Ad
c 4 IN Kd Kh
d 4 IN Ac *'''.split('\n'))
for s in range(1,18): cs.append(rnd(s))
r=random.Random(3);o=[]
for i in range(1500):
    if i:o.append('')
    o+=hand(r,.5,3,0)
cs.append(o)
genlib.write(cs)
