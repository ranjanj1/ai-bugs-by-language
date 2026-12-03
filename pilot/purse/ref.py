import sys,re
NAME=re.compile(r'[A-Za-z0-9]{1,12}\Z');CODE=re.compile(r'[A-Z]{3}\Z');AMT=re.compile(r'[0-9]+(\.[0-9]+)?\Z')
class Err(Exception): pass
def rdiv(n,d):
    if d<0:n,d=-n,-d
    q,r=divmod(n,d)
    if 2*r>d or (2*r==d and q&1): q+=1
    return q
def need(c):
    if not c: raise Err('SYNTAX')
def amt(s,dig,zero=False):
    i,_,f=s.partition('.'); f=f.rstrip('0')
    if len(f)>dig: raise Err('AMOUNT')
    v=int(i+f.ljust(dig,'0'))
    if v==0 and not zero: raise Err('AMOUNT')
    return v
def fmt(v,d):
    s=str(abs(v)).rjust(d+1,'0'); s=s[:-d]+'.'+s[-d:] if d else s
    return ('-' if v<0 else '')+s
cur={};acc={};rate={};st=[]   # acc name->[code,limit,bal]
def get(a):
    if a not in acc: raise Err('UNKNOWN')
    return acc[a]
def funds(a,v):
    if a[2]-v<-a[1]: raise Err('FUNDS')
def dec(s,maxd):
    i,_,f=s.partition('.')
    need(len(f)<=maxd); return int(i+f),10**len(f)
def run(f):
    global cur,acc,rate
    c,n=f[0],len(f)
    if c=='CUR':
        need(n==3 and CODE.match(f[1]) and re.match(r'[0-8]\Z',f[2]))
        if f[1] in cur: raise Err('EXISTS')
        cur[f[1]]=int(f[2])
    elif c=='ACC':
        need(n in(3,4) and NAME.match(f[1]) and CODE.match(f[2]) and (n==3 or AMT.match(f[3])))
        if f[1] in acc: raise Err('EXISTS')
        if f[2] not in cur: raise Err('UNKNOWN')
        acc[f[1]]=[f[2],amt(f[3],cur[f[2]],True) if n==4 else 0,0]
    elif c=='RATE':
        need(n==4 and CODE.match(f[1]) and CODE.match(f[2]) and AMT.match(f[3])); r=dec(f[3],20); need(r[0]>0)
        if f[1] not in cur or f[2] not in cur: raise Err('UNKNOWN')
        rate[f[1],f[2]]=r
    elif c in('DEP','WD'):
        need(n==3 and NAME.match(f[1]) and AMT.match(f[2])); a=get(f[1]); v=amt(f[2],cur[a[0]])
        if c=='WD': funds(a,v); v=-v
        a[2]+=v
    elif c=='XFER':
        need(n==4 and NAME.match(f[1]) and NAME.match(f[2]) and AMT.match(f[3])); a,b=get(f[1]),get(f[2])
        p,q=a[0],b[0]
        if p==q: k=(1,1)
        elif (p,q) in rate: k=rate[p,q]
        elif (q,p) in rate: k=rate[q,p][::-1]
        else: raise Err('NORATE')
        v=amt(f[3],cur[p]); funds(a,v)
        w=rdiv(v*k[0]*10**cur[q],k[1]*10**cur[p])
        a[2]-=v;b[2]+=w
    elif c=='SPLIT':
        need(n>=4 and NAME.match(f[1]) and AMT.match(f[2]))
        L=[]
        for x in f[3:]:
            need(re.match(r'[A-Za-z0-9]{1,12}:[0-9]{1,12}\Z',x)); b,w=x.split(':'); L.append((b,int(w)))
        a=get(f[1]); B=[(get(b),w) for b,w in L]
        if any(b[0]!=a[0] for b,_ in B): raise Err('CURRENCY')
        v=amt(f[2],cur[a[0]]); T=sum(w for _,w in B)
        if T==0: raise Err('WEIGHT')
        funds(a,v)
        sh=[v*w//T for _,w in B]; fr=[v*w%T for _,w in B]
        left=v-sum(sh)
        for i in sorted(range(len(B)),key=lambda i:-fr[i])[:left]: sh[i]+=1
        a[2]-=v
        for (b,_),s in zip(B,sh): b[2]+=s
    elif c=='INT':
        need(n==3 and NAME.match(f[1])); neg=f[2].startswith('-'); s=f[2][1:] if neg else f[2]
        need(AMT.match(s)); p=dec(s,10); a=get(f[1])
        a[2]+=rdiv(a[2]*p[0]*(-1 if neg else 1),p[1]*100)
    elif c=='BAL':
        need(n==2 and NAME.match(f[1])); a=get(f[1]); return fmt(a[2],cur[a[0]])
    elif c=='TOTAL':
        need(n==2 and CODE.match(f[1]))
        if f[1] not in cur: raise Err('UNKNOWN')
        return fmt(sum(a[2] for a in acc.values() if a[0]==f[1]),cur[f[1]])
    elif c in('BEGIN','COMMIT','ROLLBACK'):
        need(n==1)
        if c=='BEGIN': st.append((dict(cur),{k:list(v) for k,v in acc.items()},dict(rate)))
        else:
            if not st: raise Err('UNKNOWN')
            s=st.pop()
            if c=='ROLLBACK': cur,acc,rate=s
    else: raise Err('SYNTAX')
    return 'OK'
for line in sys.stdin:
    line=line.rstrip('\n')
    if not line: continue
    try: print(run(line.split(' ')))
    except Err as e: print('ERR',e)
