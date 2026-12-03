import sys,re,threading
sys.setrecursionlimit(1000000);threading.stack_size(512<<20)
LO,HI=-2**63,2**63-1
class Er(str): pass
SY,NU,VA,DZ,CY=[Er(x) for x in('#SYNTAX!','#NUM!','#VALUE!','#DIV/0!','#CYCLE!')]
EMPTY=None
TOK=re.compile(r' *(?:("(?:[^"]|"")*")|([0-9]+)|([A-Za-z][A-Za-z0-9]*)|(<>|<=|>=|[=<>&+\-*/%^(),:])|(\S))')
CELL=re.compile(r'[A-Z]{1,2}[1-9][0-9]{0,2}\Z')
RF={'SUM','MIN','MAX','COUNT','TEXTJOIN'}
AR={'SUM':(1,999),'MIN':(1,999),'MAX':(1,999),'COUNT':(1,999),'IF':(2,3),'IFERROR':(2,2),'AND':(1,999),'OR':(1,999),'NOT':(1,1),'ABS':(1,1),'LEN':(1,1),'UPPER':(1,1),'MID':(3,3),'TEXTJOIN':(2,999)}
def key(c):
    m=re.match(r'([A-Z]+)(\d+)',c); col=0
    for ch in m[1]: col=col*26+ord(ch)-64
    return int(m[2]),col
class Bad(Exception): pass
class P:
    def __init__(s,t):
        s.t=[];i=0;t=t.rstrip(' ')
        while i<len(t):
            m=TOK.match(t,i)
            if not m or m[5]: raise Bad
            s.t.append(('s',m[1][1:-1].replace('""','"')) if m[1] is not None else ('n',int(m[2])) if m[2] else ('w',m[3]) if m[3] else ('o',m[4])); i=m.end()
        s.t.append(('e','')); s.i=0
    def op(s,*o):
        k,v=s.t[s.i]
        if k=='o' and v in o: s.i+=1; return v
    def bin(s,ops,sub):
        a=sub()
        while 1:
            o=s.op(*ops)
            if not o: return a
            a=('b',o,a,sub())
    def expr(s): return s.bin(('=','<>','<','<=','>','>='),s.cat)
    def cat(s): return s.bin(('&',),s.add)
    def add(s): return s.bin('+-',s.mul)
    def mul(s): return s.bin('*/%',s.sign)
    def sign(s):
        o=s.op('-','+')
        if o: return ('u',o,s.sign())
        return s.pow()
    def pow(s):
        a=s.prim()
        if s.op('^'): return ('b','^',a,s.sign())
        return a
    def prim(s):
        k,v=s.t[s.i]; s.i+=1
        if k=='s': return ('k',v)
        if k=='n': return ('k',v if v<=HI else NU)
        if k=='o' and v=='(':
            e=s.expr()
            if not s.op(')'): raise Bad
            return ('p',e)
        if k=='w':
            if s.t[s.i]==('o','('):
                f=v.upper()
                if f not in AR: raise Bad
                s.i+=1;a=[]
                if not s.op(')'):
                    while 1:
                        a.append(s.arg(f,len(a)))
                        if s.op(')'): break
                        if not s.op(','): raise Bad
                if not AR[f][0]<=len(a)<=AR[f][1]: raise Bad
                return ('f',f,a)
            if v.upper() in('TRUE','FALSE'): return ('k',v.upper()=='TRUE')
            if CELL.match(v): return ('c',v)
        raise Bad
    def arg(s,f,i):
        if s.t[s.i][0]=='w' and s.t[s.i+1]==('o',':'):
            a,b=s.t[s.i][1],s.t[s.i+2]
            if f not in RF or (f=='TEXTJOIN' and i==0) or not CELL.match(a) or b[0]!='w' or not CELL.match(b[1]): raise Bad
            s.i+=3; return ('r',a,b[1])
        return s.expr()
def parse(t):
    try:
        p=P(t); e=p.expr()
        if p.t[p.i][0]!='e': raise Bad
        return e
    except Bad: return ('k',SY)
def lit(t): return re.fullmatch(r'-?[0-9]+',t)
def num(v):
    if v is EMPTY: return 0
    if isinstance(v,(Er,bool)): return v if isinstance(v,Er) else int(v)
    if isinstance(v,int): return v
    if lit(v): return rng(int(v))
    return VA
def rng(v): return v if LO<=v<=HI else NU
def txt(v): return '' if v is EMPTY else ('TRUE' if v else 'FALSE') if isinstance(v,bool) else str(v)
def truth(v):
    if v is EMPTY: return False
    if isinstance(v,Er): return v
    if isinstance(v,str): return VA
    return bool(v)
def kind(v): return 2 if isinstance(v,bool) else 0 if isinstance(v,int) else 1
cells={};val={}
idx={};low={};stk=[];on=set();cur=[]
def get(c):
    if c not in cells: return EMPTY
    if c in val: 
        return val[c]
    if c in idx:
        low[cur[-1]]=min(low[cur[-1]],idx[c]); 
        if c==cur[-1]: selfl.add(c)
        return CY
    v=visit(c)
    if cur and c in on: low[cur[-1]]=min(low[cur[-1]],low[c]); return CY
    return v
selfl=set()
def visit(c):
    idx[c]=low[c]=len(idx); stk.append(c); on.add(c); cur.append(c)
    k,x=cells[c]
    v=x if k=='v' else ev(x)
    if v is EMPTY: v=0
    cur.pop()
    if low[c]==idx[c]:
        g=[]
        while 1:
            w=stk.pop(); on.discard(w); g.append(w)
            if w==c: break
        if len(g)>1 or c in selfl:
            for w in g: val[w]=CY
        else: val[c]=v
        return val[c]
    return CY
def cmpv(o,a,b):
    if a is EMPTY and b is EMPTY: a=b=0
    elif a is EMPTY: a={0:0,1:'',2:False}[kind(b)]
    elif b is EMPTY: b={0:0,1:'',2:False}[kind(a)]
    x,y=(kind(a),a),(kind(b),b)
    if x[0]!=y[0]: x,y=x[0],y[0]
    return {'=':x==y,'<>':x!=y,'<':x<y,'<=':x<=y,'>':x>y,'>=':x>=y}[o]
def arith(o,a,b):
    a,b=num(a),num(b)
    if isinstance(a,Er): return a
    if isinstance(b,Er): return b
    if o=='+': return rng(a+b)
    if o=='-': return rng(a-b)
    if o=='*': return rng(a*b)
    if o in'/%':
        if b==0: return DZ
        return rng(a//b if o=='/' else a%b)
    if b<0: return NU
    if a in(0,1): return 1 if b==0 else a
    if a==-1: return -1 if b&1 else 1
    if b>64: return NU
    return rng(a**b)
def rangecells(a,b):
    (r1,c1),(r2,c2)=key(a),key(b)
    r1,r2=sorted((r1,r2));c1,c2=sorted((c1,c2))
    if (r2-r1+1)*(c2-c1+1)>len(order):
        return [c for c in order if r1<=key(c)[0]<=r2 and c1<=key(c)[1]<=c2]
    o=[]
    for r in range(r1,r2+1):
        for c in range(c1,c2+1):
            n=chr(64+c) if c<=26 else chr(64+(c-1)//26)+chr(65+(c-1)%26)
            if n+str(r) in cells: o.append(n+str(r))
    return o
order=[]
def ev(e):
    t=e[0]
    if t=='k': return e[1]
    if t=='c': return get(e[1])
    if t=='p': return ev(e[1])
    if t=='u':
        v=ev(e[2])
        if isinstance(v,Er): return v
        v=num(v)
        if isinstance(v,Er): return v
        return rng(-v) if e[1]=='-' else v
    if t=='b':
        a=ev(e[2]);b=ev(e[3])
        if isinstance(a,Er): return a
        if isinstance(b,Er): return b
        if e[1]=='&': return txt(a)+txt(b)
        if e[1] in('=','<>','<','<=','>','>='): return cmpv(e[1],a,b)
        return arith(e[1],a,b)
    f,A=e[1],e[2]
    if f=='IF':
        c=truth(ev(A[0]))
        if isinstance(c,Er): return c
        return ev(A[1]) if c else ev(A[2]) if len(A)>2 else False
    if f=='IFERROR':
        v=ev(A[0]); return ev(A[1]) if isinstance(v,Er) else v
    if f in('AND','OR'):
        for x in A:
            c=truth(ev(x))
            if isinstance(c,Er): return c
            if c==(f=='OR'): return c
        return f=='AND'
    if f in RF:
        vs=[]   # (value, loose)
        for x in A:
            if x[0]=='r': vs+=[(get(c),1) for c in rangecells(x[1],x[2])]
            else: vs.append((ev(x),x[0]=='c'))
        if f!='COUNT':
            for v,_ in vs:
                if isinstance(v,Er): return v
        if f=='TEXTJOIN': return txt(vs[0][0]).join(txt(v) for v,_ in vs[1:] if v is not EMPTY)
        ns=[]
        for v,l in vs:
            if l:
                if isinstance(v,int) and not isinstance(v,bool): ns.append(v)
            else:
                n=num(v)
                if isinstance(n,Er):
                    if f!='COUNT': return n
                else: ns.append(n)
        if f=='COUNT': return len(ns)
        if f=='SUM': return rng(sum(ns))
        return (min if f=='MIN' else max)(ns) if ns else 0
    vs=[ev(x) for x in A]
    for v in vs:
        if isinstance(v,Er): return v
    if f=='NOT':
        c=truth(vs[0]); return c if isinstance(c,Er) else not c
    if f=='ABS':
        n=num(vs[0]); return n if isinstance(n,Er) else rng(abs(n))
    if f=='LEN': return len(txt(vs[0]))
    if f=='UPPER': return re.sub('[a-z]',lambda m:m[0].upper(),txt(vs[0]))
    s,n=num(vs[1]),num(vs[2])
    if isinstance(s,Er): return s
    if isinstance(n,Er): return n
    if s<1 or n<0: return VA
    return txt(vs[0])[s-1:s-1+n]
def main():
    global order
    out=[]
    def reset():
        val.clear();idx.clear();low.clear();selfl.clear()
    dirty=True
    for line in sys.stdin.buffer.read().decode('utf8').split('\n'):
        if not line: continue
        if line.startswith('SET '):
            rest=line[4:]; c,_,t=rest.partition(' '); dirty=True
            if t=='': cells.pop(c,None); continue
            if t[0]=='=': cells[c]=('f',parse(t[1:]))
            elif lit(t): cells[c]=('v',rng(int(t)))
            else: cells[c]=('v',t)
            continue
        if dirty: order=sorted(cells,key=key); reset(); dirty=False
        if line=='DUMP':
            for c in order: out.append(c+': '+txt(get(c)))
        else: out.append(txt(get(line[4:])))
    sys.stdout.buffer.write(('\n'.join(out)+'\n').encode())
t=threading.Thread(target=main);t.start();t.join()
