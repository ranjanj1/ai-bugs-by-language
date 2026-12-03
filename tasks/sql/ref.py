import sys,re
class Er(Exception): pass
KW=set('SELECT DISTINCT FROM WHERE GROUP BY HAVING ORDER LIMIT OFFSET JOIN LEFT ON AS AND OR NOT IS NULL IN BETWEEN LIKE CASE WHEN THEN ELSE END ASC DESC COALESCE LENGTH UPPER ABS COUNT SUM MIN MAX TABLE INSERT VALUES'.split())
AG={'COUNT','SUM','MIN','MAX'}
def lex(s):
    o=[];i=0
    R=re.compile(r" *(?:([0-9]+)|([A-Za-z][A-Za-z0-9_]*)|'((?:[^']|'')*)'|(<>|<=|>=|\|\||[=<>+\-*/%(),.]))")
    s=s.rstrip(' ')
    while i<len(s):
        m=R.match(s,i)
        if not m: raise Er('SYNTAX')
        if m[1] is not None:
            v=int(m[1]); o.append(('n',v))
        elif m[2] is not None: o.append(('k',m[2].upper()) if m[2].upper() in KW else ('i',m[2]))
        elif m[3] is not None: o.append(('s',m[3].replace("''","'")))
        else: o.append(('o',m[4]))
        i=m.end()
    o.append(('e',''));return o
MX=2**63-1
def rng(v):
    if not -MX-1<=v<=MX: raise Er('RANGE')
    return v
class P:
    def __init__(s,t): s.t=t;s.i=0
    def pk(s,k,*v): return s.t[s.i][0]==k and s.t[s.i][1] in v
    def op(s,*v):
        if s.pk('o',*v): s.i+=1; return s.t[s.i-1][1]
    def kw(s,*v):
        if s.pk('k',*v): s.i+=1; return s.t[s.i-1][1]
    def need(s,x):
        if not x: raise Er('SYNTAX')
        return x
    def ident(s):
        s.need(s.t[s.i][0]=='i'); s.i+=1; return s.t[s.i-1][1]
    def expr(s):
        st=s.i; e=s._or(); return e
    def wrap(s,st,e): return e+(tuple(s.t[st:s.i]),)
    def _or(s):
        st=s.i;a=s._and()
        while s.kw('OR'): b=s._and(); a=('or',a,b,tuple(s.t[st:s.i]))
        return a
    def _and(s):
        st=s.i;a=s._not()
        while s.kw('AND'): b=s._not(); a=('and',a,b,tuple(s.t[st:s.i]))
        return a
    def _not(s):
        st=s.i
        if s.kw('NOT'): e=s._not(); return ('not',e,tuple(s.t[st:s.i]))
        return s.cmp()
    def cmp(s):
        st=s.i;a=s.add();T=lambda:tuple(s.t[st:s.i])
        o=s.op('=','<>','<','<=','>','>=')
        if o: b=s.add(); return ('cmp',o,a,b,T())
        if s.kw('IS'):
            n=s.kw('NOT'); s.need(s.kw('NULL')); return ('isn',bool(n),a,T())
        sv=s.i; n=bool(s.kw('NOT'))
        if s.kw('IN'):
            s.need(s.op('(')); L=[s.expr()]
            while s.op(','): L.append(s.expr())
            s.need(s.op(')')); return ('in',n,a,L,T())
        if s.kw('BETWEEN'):
            x=s.add(); s.need(s.kw('AND')); y=s.add(); return ('btw',n,a,x,y,T())
        if s.kw('LIKE'):
            x=s.add(); return ('like',n,a,x,T())
        if n: raise Er('SYNTAX')
        return a
    def add(s):
        st=s.i;a=s.mul()
        while 1:
            o=s.op('+','-','||')
            if not o: return a
            b=s.mul(); a=('ar',o,a,b,tuple(s.t[st:s.i]))
    def mul(s):
        st=s.i;a=s.sign()
        while 1:
            o=s.op('*','/','%')
            if not o: return a
            b=s.sign(); a=('ar',o,a,b,tuple(s.t[st:s.i]))
    def sign(s):
        st=s.i
        if s.op('-'): e=s.sign(); return ('neg',e,tuple(s.t[st:s.i]))
        return s.prim()
    def prim(s):
        st=s.i; k,v=s.t[s.i]; s.i+=1;T=lambda:tuple(s.t[st:s.i])
        if k=='n':
            if v>MX: raise Er('SYNTAX')
            return ('lit',v,T())
        if k=='s': return ('lit',v,T())
        if k=='o' and v=='(':
            e=s.expr(); s.need(s.op(')')); return ('par',e,T())
        if k=='i':
            if s.op('.'): c=s.ident(); return ('col',v,c,T())
            return ('col',None,v,T())
        if k=='k':
            if v=='NULL': return ('lit',None,T())
            if v=='CASE':
                W=[]
                while s.kw('WHEN'): c=s.expr(); s.need(s.kw('THEN')); W.append((c,s.expr()))
                s.need(W); el=s.expr() if s.kw('ELSE') else None; s.need(s.kw('END')); return ('case',W,el,T())
            if v in AG:
                s.need(s.op('('))
                if v=='COUNT' and s.op('*'): s.need(s.op(')')); return ('agg','COUNT*',False,None,T())
                d=bool(v=='COUNT' and s.kw('DISTINCT')); e=s.expr(); s.need(s.op(')')); return ('agg',v,d,e,T())
            if v in('COALESCE','LENGTH','UPPER','ABS'):
                s.need(s.op('(')); L=[s.expr()]
                while s.op(','): L.append(s.expr())
                s.need(s.op(')')); s.need(v=='COALESCE' or len(L)==1); return ('fn',v,L,T())
        raise Er('SYNTAX')
def kids(e):
    t=e[0]
    if t in('or','and'): return [e[1],e[2]]
    if t in('not','neg','par'): return [e[1]]
    if t in('cmp','ar','like'): return [e[2],e[3]]
    if t=='isn': return [e[2]]
    if t=='in': return [e[2]]+e[3]
    if t=='btw': return [e[2],e[3],e[4]]
    if t=='case': return [x for w in e[1] for x in w]+([e[2]] if e[2] else [])
    if t=='fn': return list(e[2])
    if t=='agg': return [e[3]] if e[3] else []
    return []
def hasagg(e): return e[0]=='agg' or any(map(hasagg,kids(e)))
def chk(e,ok):   # SYNTAX: aggregates
    if e[0]=='agg':
        if not ok or any(map(hasagg,kids(e))): raise Er('SYNTAX')
        return
    for k in kids(e): chk(k,ok)
tables={}
def parse(toks):
    p=P(toks); p.need(p.kw('SELECT')); q={}
    q['dist']=bool(p.kw('DISTINCT'))
    if p.op('*'): q['items']=None
    else:
        L=[]
        while 1:
            e=p.expr(); n=p.ident() if p.kw('AS') else None; L.append((e,n))
            if not p.op(','): break
        q['items']=L
    p.need(p.kw('FROM'))
    def src():
        t=p.ident(); a=p.ident() if p.kw('AS') else t; return t,a
    S=[(src(),None,False)]
    while 1:
        l=bool(p.kw('LEFT'))
        if p.kw('JOIN'): s=src(); p.need(p.kw('ON')); S.append((s,p.expr(),l))
        elif l: raise Er('SYNTAX')
        else: break
    q['src']=S; q['where']=p.expr() if p.kw('WHERE') else None
    def lst():
        L=[p.expr()]
        while p.op(','): L.append(p.expr())
        return L
    q['group']=None
    if p.kw('GROUP'): p.need(p.kw('BY')); q['group']=lst()
    q['hav']=p.expr() if p.kw('HAVING') else None
    q['ord']=[]
    if p.kw('ORDER'):
        p.need(p.kw('BY'))
        while 1:
            e=p.expr(); d=p.kw('ASC','DESC')=='DESC'; q['ord'].append((e,d))
            if not p.op(','): break
    q['lim']=None;q['off']=0
    def num():
        k,v=p.t[p.i]; p.need(k=='n' and v<=MX); p.i+=1; return v
    if p.kw('LIMIT'):
        q['lim']=num()
        if p.kw('OFFSET'): q['off']=num()
    p.need(p.t[p.i][0]=='e')
    for _,o,_2 in S:
        if o: chk(o,False)
    for e in [q['where']]+(q['group'] or []):
        if e: chk(e,False)
    for e,_ in q['items'] or []: chk(e,True)
    if q['hav']: chk(q['hav'],True)
    for e,_ in q['ord']: chk(e,True)
    return q
def rank(v): return (0,v) if isinstance(v,int) else (1,v)
def txt(v): return str(v)
class Q:
    def __init__(s,q): s.q=q; s.cols=[]  # (alias,col)
    def find(s,a,c,n=None):
        cs=s.cols if n is None else s.cols[:n]
        m=[i for i,(x,y) in enumerate(cs) if y==c and (a is None or x==a)]
        if len(m)!=1: raise Er('NAME')
        return m[0]
    def names(s,e,n=None):
        if e[0]=='col': s.find(e[1],e[2],n)
        for k in kids(e): s.names(k,n)
    def gnames(s,e,G):
        if e[-1] in G or e[0]=='agg': return
        if e[0]=='col': raise Er('NAME')
        for k in kids(e): s.gnames(k,G)
    def ev(s,e,row,grp=None,G=None,gv=None):
        t=e[0]
        if grp is not None and e[-1] in G: return gv[G.index(e[-1])]
        E=lambda x:s.ev(x,row,grp,G,gv)
        if t=='lit': return e[1]
        if t=='par': return E(e[1])
        if t=='col': return row[s.find(e[1],e[2],len(row))]
        if t=='agg': return s.agg(e,grp)
        if t=='neg':
            v=E(e[1])
            if v is None: return None
            if isinstance(v,str): raise Er('TYPE')
            return rng(-v)
        if t=='ar':
            a,b=E(e[2]),E(e[3]);o=e[1]
            if o!='||' and (isinstance(a,str) or isinstance(b,str)): raise Er('TYPE')
            if a is None or b is None: return None
            if o=='||': return txt(a)+txt(b)
            if o=='+': return rng(a+b)
            if o=='-': return rng(a-b)
            if o=='*': return rng(a*b)
            if b==0: return None
            q=abs(a)//abs(b); q=-q if (a<0)!=(b<0) else q
            return rng(q) if o=='/' else a-b*q
        if t=='cmp': return cmpv(e[1],E(e[2]),E(e[3]))
        if t=='isn': return int((E(e[2]) is None)!=e[1])
        if t=='not': return no(tr(E(e[1])))
        if t=='and': return an(tr2(E(e[1]),E(e[2])))
        if t=='or':
            a,b=tr2(E(e[1]),E(e[2]))
            return 1 if a==1 or b==1 else None if a is None or b is None else 0
        if t=='in':
            x=E(e[2]); L=[E(y) for y in e[3]]
            r=1 if x is not None and any(cmpv('=',x,y)==1 for y in L) else None if x is None or None in L else 0
            return no(r) if e[1] else r
        if t=='btw':
            x,y,z=E(e[2]),E(e[3]),E(e[4]); r=an((cmpv('>=',x,y),cmpv('<=',x,z))); return no(r) if e[1] else r
        if t=='like':
            a,b=E(e[2]),E(e[3])
            if a is None or b is None: return None
            r=int(like(txt(a),txt(b))); return 1-r if e[1] else r
        if t=='case':
            for c,x in e[1]:
                if tr(E(c))==1: return E(x)
            return E(e[2]) if e[2] else None
        f=e[1]
        if f=='COALESCE':
            for x in e[2]:
                v=E(x)
                if v is not None: return v
            return None
        v=E(e[2][0])
        if v is None: return None
        if f=='LENGTH': return len(txt(v))
        if f=='UPPER': return re.sub('[a-z]',lambda m:m[0].upper(),txt(v))
        if isinstance(v,str): raise Er('TYPE')
        return rng(abs(v))
    def agg(s,e,grp):
        if e[1]=='COUNT*': return len(grp)
        vs=[];er=None
        for r in grp:
            try: vs.append(s.ev(e[3],r))
            except Er as x:
                if er is None or x.args[0]=='TYPE': er=x
        if er: raise er
        vs=[v for v in vs if v is not None]
        if e[1]=='COUNT': return len({rank(v) for v in vs}) if e[2] else len(vs)
        if e[1]=='SUM':
            if any(isinstance(v,str) for v in vs): raise Er('TYPE')
            return rng(sum(vs)) if vs else None
        if not vs: return None
        return (min if e[1]=='MIN' else max)(vs,key=rank)
def tr(v):
    if isinstance(v,str): raise Er('TYPE')
    return None if v is None else int(v!=0)
def tr2(a,b): 
    return tr(a),tr(b)
def an(p):
    a,b=p; return 0 if a==0 or b==0 else None if a is None or b is None else 1
def no(v): return None if v is None else 1-v
def cmpv(o,a,b):
    if a is None or b is None: return None
    x,y=rank(a),rank(b)
    return int({'=':x==y,'<>':x!=y,'<':x<y,'<=':x<=y,'>':x>y,'>=':x>=y}[o])
def like(s,p):
    r=''.join('.*' if c=='%' else '.' if c=='_' else re.escape(c) for c in re.sub('%+','%',p))
    i=j=0;st=-1;mk=0
    while i<len(s):
        if j<len(p) and p[j]=='%': st=j;mk=i;j+=1
        elif j<len(p) and (p[j]=='_' or p[j]==s[i]): i+=1;j+=1
        elif st>=0: j=st+1;mk+=1;i=mk
        else: return False
    return all(c=='%' for c in p[j:])
def select(line):
    q=parse(lex(line)); s=Q(q)
    als=set()
    for (t,a),on,l in q['src']:
        if t not in tables or a in als: raise Er('NAME')
        als.add(a)
    bounds=[]
    for (t,a),on,l in q['src']: s.cols+=[(a,c) for c in tables[t][0]]; bounds.append(len(s.cols))
    for (x,on,l),n in zip(q['src'],bounds):
        if on: s.names(on,n)
    if q['where']: s.names(q['where'])
    for g in q['group'] or []: s.names(g)
    items=q['items'] if q['items'] is not None else [(('col',a,c,('*',a,c)),None) for a,c in s.cols]
    nm=[n or (e[2] if e[0]=='col' else None) for e,n in items]
    for e,_ in items: s.names(e)
    if q['hav']: s.names(q['hav'])
    ok=[]
    for e,d in q['ord']:
        if e[0]=='lit' and isinstance(e[1],int):
            if not 1<=e[1]<=len(items): raise Er('NAME')
            ok.append((e[1]-1,d))
        elif e[0]=='col' and e[1] is None and e[2] in nm: ok.append((nm.index(e[2]),d))
        else:
            if q['dist']: raise Er('NAME')
            s.names(e); ok.append((e,d))
    grouped=q['group'] is not None or any(hasagg(e) for e,_ in items) or (q['hav'] and hasagg(q['hav'])) or any(hasagg(e) for e,_ in q['ord'])
    G=[g[-1] for g in q['group'] or []]
    if grouped:
        # '*' items: a column is fine if written the same as a GROUP BY expression
        if q['items'] is None: items=[(('col',None,c,(('i',c),)) if (('i',c),) in G else ('col',a,c,(('i',a),('o','.'),('i',c))),None) for a,c in s.cols]
        for e,_ in items: s.gnames(e,G)
        if q['hav']: s.gnames(q['hav'],G)
        for e,_ in ok:
            if not isinstance(e,int): s.gnames(e,G)
    errs=[]
    def safe(f):
        try: return f()
        except Er as x: errs.append(x.args[0]); return None
    rows=[tuple(r) for r in tables[q['src'][0][0][0]][1]]
    for (t,a),on,l in q['src'][1:]:
        R=tables[t][1]; nr=[]
        for r in rows:
            hit=False
            for x in R:
                w=r+tuple(x)
                if safe(lambda:tr(s.ev(on,w)))==1: nr.append(w); hit=True
            if l and not hit: nr.append(r+(None,)*len(tables[t][0]))
        rows=nr
    if q['where']: rows=[r for r in rows if safe(lambda:tr(s.ev(q['where'],r)))==1]
    out=[]
    if grouped:
        gs={}
        if q['group'] is None: gs[()]=((),rows)
        for r in rows if q['group'] is not None else []:
            k=tuple(safe(lambda:s.ev(g,r)) for g in q['group'])
            kk=tuple(None if v is None else rank(v) for v in k)
            gs.setdefault(kk,(k,[]))[1].append(r)
        src=[(g,k) for k,g in gs.values()]
        if q['hav']: src=[(g,k) for g,k in src if safe(lambda:tr(s.ev(q['hav'],(),g,G,k)))==1]
        ctx=[lambda e,g=g,k=k:s.ev(e,(),g,G,k) for g,k in src]
    else:
        if q['hav']: rows=[r for r in rows if safe(lambda:tr(s.ev(q['hav'],r)))==1]
        ctx=[lambda e,r=r:s.ev(e,r) for r in rows]
    for c in ctx:
        v=[safe(lambda:c(e)) for e,_ in items]
        k=[v[o] if isinstance(o,int) else safe(lambda:c(o)) for o,d in ok]
        out.append((v,k))
    if errs: raise Er('VALUE')
    if q['dist']:
        seen=set();n=[]
        for v,k in out:
            kk=tuple(None if x is None else rank(x) for x in v)
            if kk not in seen: seen.add(kk); n.append((v,k))
        out=n
    for i in range(len(ok)-1,-1,-1):
        out.sort(key=lambda x:(-1,0) if x[1][i] is None else rank(x[1][i]),reverse=ok[i][1])
    out=out[q['off']:]
    if q['lim'] is not None: out=out[:q['lim']]
    return ['|'.join('NULL' if x is None else txt(x) for x in v) for v,_ in out]+['(%d rows)'%len(out)]
def main():
    o=[]
    for line in sys.stdin.buffer.read().decode().split('\n'):
        if not line.strip(' '): continue
        w=line.split()[0].upper()
        if w in('TABLE','INSERT'):
            t=lex(line)
            n=t[1][1]
            if w=='TABLE': tables[n]=([x[1] for x in t[3:-2] if x[0]=='i'],[])
            else:
                row=None;neg=1
                for k,v in t[3:]:
                    if (k,v)==('o','('): row=[]
                    elif (k,v)==('o',')'): tables[n][1].append(tuple(row))
                    elif (k,v)==('o','-'): neg=-1
                    elif k in'ns' or v=='NULL': row.append(None if k=='k' else v*neg if k=='n' else v); neg=1
            continue
        try: o+=select(line)
        except Er as e: o.append('ERROR '+e.args[0])
    sys.stdout.buffer.write(('\n'.join(o)+'\n').encode())
main()
