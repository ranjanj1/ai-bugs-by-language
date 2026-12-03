import sys
from datetime import date
EP=date(1970,1,5).toordinal()  # a Monday
def pd(s): return date(int(s[:4]),int(s[5:7]),int(s[8:])).toordinal()-EP
def hm(s): return int(s[:2])*60+int(s[3:])
rates={};hol=set();sh={};R=1
for l in sys.stdin:
    f=l.split()
    if not f: continue
    if f[0]=='RATE': rates.setdefault(f[1],{})[pd(f[4]) if len(f)>3 else -10**9]=int(f[2].replace('.',''))
    elif f[0]=='HOLIDAY': hol.add(pd(f[1]))
    elif f[0]=='ROUND': R=int(f[1])
    else:
        a=pd(f[2])*1440;s=hm(f[3]);e=hm(f[4]);br=0;rg=[]
        for i in range(5,len(f),2):
            if f[i]=='BREAK': br+=int(f[i+1])
            else: x,y=f[i+1].split('-');rg.append((hm(x),hm(y)))
        sh.setdefault(f[1],[]).append((a,s,e+1440 if e<=s else e,br,rg))
tm=tp=0
for name,L in sh.items():
    J=[]
    for a,s,e,br,rg in L:
        s=-(-s//R)*R;e=e//R*R
        if e<=s: continue
        s+=a;e+=a;un=set()
        for x,y in rg:
            for d in (0,1440):
                p,q=a+d+x,a+d+(y if y>x else y+1440)
                # taken on the day of the start and on the next day
                un|=set(range(max(p,s),min(q,e)))
        J.append([s,e,br,un])
    J.sort(key=lambda x:(x[0],x[1]));M=[]
    for s,e,br,un in J:
        if M and s<=M[-1][1]: m=M[-1];m[1]=max(m[1],e);m[2]+=br;m[3]|=un
        else: M.append([s,e,br,set(un)])
    rt=sorted(rates[name].items());wk={};tot=dict(m=0,r=0,n=0,s=0,h=0,o=0);pay=0
    for s,e,br,un in M:
        W=[]
        for t in range(s,e):
            if t in un: continue
            d,h=divmod(t,1440);night=h>=1380 or h<360;p=0;ty=''
            if d in hol: p=125;ty='h'
            elif d%7==6: p=50;ty='s'
            if night: p+=40 if h<240 and s<d*1440 else 25
            W.append((t,p,night,ty))
        def take(n):
            if n<=0: return
            o=sorted(range(len(W)),key=lambda i:(W[i][1],-W[i][0]))[:n];k=set(o)
            W[:]=[w for i,w in enumerate(W) if i not in k]
        had=len(W);take(br);tk=(e-s)-len(W)  # breaks in total within the shift
        w=len(W);need=0
        if w>540 and tk<45: need=max(min(45-tk,w-540),min(30-tk,w-360))
        elif w>360 and tk<30: need=min(30-tk,w-360)
        take(need)
        for i,(t,p,night,ty) in enumerate(W):
            d=t//1440;k=d//7;wk[k]=wk.get(k,0)+1;o=50 if i>=600 else 25 if i>=480 else 25 if wk[k]>2400 else 0
            x=p+o;r=[v for q,v in rt if q<=d][-1];pay+=r*(100+x)
            tot['m']+=1;tot['r']+=x==0;tot['n']+=night;tot['s']+=ty=='s';tot['h']+=ty=='h';tot['o']+=o>0
    c=(2*pay+6000)//12000
    tm+=tot['m'];tp+=c
    print(name,tot['m'],tot['r'],tot['n'],tot['s'],tot['h'],tot['o'],'%d.%02d'%divmod(c,100))
print('TOTAL',tm,'%d.%02d'%divmod(tp,100))
