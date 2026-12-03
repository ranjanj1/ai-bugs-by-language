import sys,random;sys.path.insert(0,'../../tools');import genlib
def C(p,q): return [str(len(p))]+p+q
cs=[]
cs.append(C(['#c','','   ','!','/','a\\ ','b\\  ','\\#x','\\!y','c\\','!d','e/','!/','**/','x ','  y','\\\\z','q\\  ','!!bang'],['a ','b ','#x','!y','c\\','c','d','e','e/','x','  y','y','\\z','q ','f','f/','!bang','e/f','g/h/','#c']))
cs.append(C(['[a-c]x','[!a-c]y','[^a-c]z','[]a]p','[!]]q','[a\\]]r','[-a]s','[a-]t','[z-a]u','[!z-a]v','[a','[\\','[a\\-z]w','[é-ü]','?.txt','[a-c-e]m','[[]k','[a\\'],['ax','dx','ay','dy','az','éz',']p','ap','bp',']q','aq',']r','ar','\\r','-s','as','-t','at','zu','au','mu','zv','v','[a','a','-w','aw','mw','zw','é','ö','a.txt','ab.txt','é.txt','😀.txt','am','-m','em','dm','cm','[k','[\\']))
cs.append(C(['/a/**','b/**/c','**/d','**/e/f','/**/g','h/**/','i/**j','k**','***','!***.x','l/*/m','n/?','/**','!/o'],['a','a/','a/x','a/x/y','b/c','b/x/c','b/x/y/c','x/b/c','d','x/d','x/y/d','e/f','x/e/f','e/x/f','g','x/g','h','h/','h/x','h/x/','h/x/y','i/j','i/xj','i/x/j','kx','x/kx','l/x/m','l/m','l/x/y/m','n/a','n/ab','o','o/p','z.x']))
cs.append(C(['build','!build/keep','*.o','!src/*.o','/top','mid/dle','deep/**/z/','logs/*','!logs/important/','tmp/**','!tmp/**/a.txt','**/cache/**/data','!**/cache/x/data'],['build/keep','build/','src/a.o','src/b/a.o','top','x/top','mid/dle','x/mid/dle','deep/z','deep/z/','deep/a/b/z/q','logs/x','logs/important/','logs/important/y','logs/a/important/','tmp/a.txt','tmp/b/a.txt','tmp','cache/data','cache/x/data','q/cache/x/y/data','q/cache/x/data/','cache/x/data/y']))
def rnd(seed,np,nq):
    r=random.Random(seed); A=['a','b','ab','a.b','é','😀x','c','ba','.h','a b']
    def part(): return r.choice(A)
    def ppart():
        x=r.random()
        if x<.2: return '**'
        s=''
        for _ in range(r.randint(1,3)): s+=r.choice(['a','b','*','?','[ab]','[!a]','[a-c]','.','é','\\a','**','[^😀]','c','[]b]','[b-a]'])
        return s
    P=[]
    for _ in range(np):
        l=r.choice(['','','','!'])+r.choice(['','','/'])+'/'.join(ppart() for _ in range(r.choice([1,1,2,3,4])))+r.choice(['','','/',' '])
        P.append(l)
    return C(P,['/'.join(part() for _ in range(r.randint(1,5)))+r.choice(['','/']) for _ in range(nq)])
for s in range(1,12): cs.append(rnd(s,[3,6,12,40][s%4],[150,400][s%2]))
cs.append(C(['/'.join(['**','a']*28)+'/b','*a*a*a*a*a*a*a*a*a*a*a*a*a*a*a*b']+['x%d/**/y'%i for i in range(150)],['/'.join(['a']*60)+'x']+['/'.join(['a']*59)+'/b','a'*200,'a'*199+'b']+['q%d/%s'%(i,'/'.join(['a']*50)) for i in range(60)]+['x%d/z/y/w'%i for i in range(200)]))
genlib.write(cs)
