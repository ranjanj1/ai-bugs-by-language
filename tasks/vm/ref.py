import sys,re
M32=0xffffffff
class E(Exception): pass
TK=re.compile(r'[ \t]*(?:(0[xX][0-9a-fA-F]+|[0-9]+)(?![A-Za-z0-9_])|\'([ -~])\'|([A-Za-z_][A-Za-z0-9_]*)|(<<|>>|[-+*/%&^|~()\[\],#:])|("(?:[^"\\]|\\[n"\\])*")|(\.[A-Za-z]+))')
def lex(s):
    o=[];i=0;s=s.rstrip(' \t')
    while i<len(s):
        m=TK.match(s,i)
        if not m: raise E
        k=m.lastindex;o.append(('n',int(m[1],0) if m[1][:2].lower()=='0x' else int(m[1])) if k==1 else ('n',ord(m[2])) if k==2 else ('i',m[3]) if k==3 else ('o',m[4]) if k==4 else ('s',m[5]) if k==5 else ('d',m[6].lower())); i=m.end()
    o.append(('e',''));return o
def strip(l):
    i=0;q=False
    while i<len(l):
        c=l[i]
        if q:
            if c=='\\': i+=1
            elif c=='"': q=False
        elif c=='"': q=True
        elif c=="'" and i+2<len(l) and l[i+2]=="'": i+=2
        elif c==';': return l[:i]
        i+=1
    return l
def wrap(v): return (v+2**63)%2**64-2**63
def isreg(n):
    n=n.lower()
    if n=='sp': return 7
    if re.fullmatch('r[0-7]',n): return int(n[1])
    return None
class P:
    def __init__(s,t): s.t=t;s.i=0
    def op(s,*v):
        if s.t[s.i][0]=='o' and s.t[s.i][1] in v: s.i+=1; return s.t[s.i-1][1]
    def need(s,v):
        if not s.op(v): raise E
    def end(s):
        if s.t[s.i][0]!='e': raise E
    LV=[['|'],['^'],['&'],['<<','>>'],['+','-'],['*','/','%']]
    def expr(s,l=0):
        if l==6: return s.un()
        a=s.expr(l+1)
        while 1:
            o=s.op(*s.LV[l])
            if not o: return a
            a=(o,a,s.expr(l+1))
    def un(s):
        o=s.op('-','~')
        if o: return ('u'+o,s.un())
        k,v=s.t[s.i];s.i+=1
        if k=='n': return ('n',wrap(v))
        if k=='i':
            if isreg(v) is not None: raise E
            return ('v',v)
        if (k,v)==('o','('):
            e=s.expr(); s.need(')'); return e
        raise E
    def reg(s):
        k,v=s.t[s.i]
        if k=='i' and isreg(v) is not None: s.i+=1; return isreg(v)
        return None
    def d(s):
        r=s.reg()
        if r is None: raise E
        return r
    def src(s):
        if s.op('#'): return ('#',s.expr())
        return ('r',s.d())
    def m(s):
        s.need('['); r=s.reg()
        if r is None: e=s.expr(); s.need(']'); return (None,e)
        o=s.op('+','-')
        e=s.expr() if o else ('n',0)
        if o=='-': e=('u-',e)
        s.need(']'); return (r,e)
F={}
for x in 'mov add sub adc sbc mul mulh div rem udiv urem and or xor shl shr sar ror cmp tst'.split(): F[x]='ds'
for x in 'not neg pop callr jmpr out outu outx outc in'.split(): F[x]='d'
for x in 'ld ldb ldbs st stb lea'.split(): F[x]='dm'
F['push']='s'
for x in 'jmp jz jnz jc jnc jn jnn jv jnv jlt jge jgt jle jb jae ja jbe call trap'.split(): F[x]='t'
for x in 'ret nop halt'.split(): F[x]=''
def main():
    lines=sys.stdin.buffer.read().decode().split('\n')
    names={} # name -> ('a',value)|('c',expr)
    code=[];mem=bytearray(4096);pend=[];inp=[];fix=[];pos=0;err=None;consts=[];defline={}
    errs=[]
    def ev(e,known=None,st=()):
        k=e[0]
        if k=='n': return e[1]
        if k=='v':
            if known is not None and e[1] not in known: raise E
            if e[1] not in names or e[1] in st: raise E
            n=names[e[1]]
            if n[0]=='a':
                if n[1] is None: raise E
                return n[1]
            return ev(n[1],known,st+(e[1],))
        if k=='u-': return wrap(-ev(e[1],known,st))
        if k=='u~': return ~ev(e[1],known,st)
        a,b=ev(e[1],known,st),ev(e[2],known,st)
        if k=='+': return wrap(a+b)
        if k=='-': return wrap(a-b)
        if k=='*': return wrap(a*b)
        if k in'/%':
            if b==0: raise E
            q=abs(a)//abs(b); q=-q if (a<0)!=(b<0) else q
            return wrap(q) if k=='/' else a-b*q
        if k in('<<','>>'):
            if not 0<=b<=63: raise E
            return wrap(a<<b) if k=='<<' else a>>b
        return a&b if k=='&' else a|b if k=='|' else a^b
    bad=set()
    for ln,raw in enumerate(lines,1):
        try:
            t=lex(strip(raw));i=0
            here=[]
            while t[i][0]=='i' and t[i+1]==('o',':'):
                n=t[i][1]
                if isreg(n) is not None or n in names: raise E
                names[n]=('a',None); pend.append(n); i+=2
            p=P(t);p.i=i
            if t[i][0]=='e': continue
            if t[i][0]=='d':
                D=t[i][1];p.i+=1
                if D=='.input':
                    while 1:
                        neg=p.op('-');k,v=t[p.i]
                        if k!='n' : raise E
                        src=v; p.i+=1; inp.append((-v if neg else v)&M32)
                        if not p.op(','): break
                    p.end(); continue
                if D=='.const':
                    k,n=t[p.i];p.i+=1
                    if k!='i' or isreg(n) is not None or n in names: raise E
                    names[n]=('c',('n',0)); e=p.expr(); p.end(); names[n]=('c',e); consts.append((ln,n)); continue
                if D in('.word','.byte'):
                    for n in pend: names[n]=('a',pos)
                    pend=[]
                    while 1:
                        e=p.expr(); fix.append((ln,pos,4 if D=='.word' else 1,e)); pos+=4 if D=='.word' else 1
                        if not p.op(','): break
                    p.end()
                    if pos>4096: raise E
                elif D=='.text':
                    if t[p.i][0]!='s': raise E
                    for n in pend: names[n]=('a',pos)
                    pend=[]
                    b=re.sub(r'\\(.)',lambda m:{'n':'\n'}.get(m[1],m[1]),t[p.i][1][1:-1]).encode(); p.i+=1;p.end()
                    if pos+len(b)>4096: raise E
                    mem[pos:pos+len(b)]=b;pos+=len(b)
                elif D in('.space','.org'):
                    e=p.expr();p.end()
                    v=ev(e)
                    for n in pend: names[n]=('a',pos)
                    pend=[]
                    if D=='.space':
                        if v<0 or pos+v>4096: raise E
                        mem[pos:pos+v]=bytes(v); pos+=v
                        fix.append((ln,pos-v,v,None))
                    else:
                        if not 0<=v<=4096: raise E
                        pos=v
                else: raise E
                continue
            if t[i][0]!='i': raise E
            o=t[i][1].lower();p.i+=1
            if o not in F: raise E
            for n in pend: names[n]=('a',len(code))
            pend=[]
            a=[];f=F[o]
            for q,c in enumerate(f):
                if q: p.need(',')
                a.append(p.d() if c=='d' else p.src() if c=='s' else p.m() if c=='m' else p.expr())
            p.end(); code.append((ln,o,a))
        except E: bad.add(ln)
    for n in pend: names[n]=('a',len(code))
    # labels whose own line failed keep None
    def tryev(ln,e):
        try: return ev(e)
        except E: bad.add(ln); return 0
    for ln,n in consts: tryev(ln,('v',n))
    for ln,a,w,e in fix:
        if e is None: mem[a:a+w]=bytes(w); continue
        v=tryev(ln,e)
        if a+w<=4096: mem[a:a+w]=(v&(256**w-1)).to_bytes(w,'little')
    C2=[]
    for ln,o,a in code:
        b=[]
        for x,c in zip(a,F[o]):
            if c=='s': x=x if x[0]=='r' else ('#',tryev(ln,x[1])&M32)
            elif c=='m': x=(x[0],tryev(ln,x[1])&M32)
            elif c=='t': x=tryev(ln,x)&M32
            b.append(x)
        C2.append((o,b))
    if bad: print('ERROR line',min(bad)); return
    run(C2,mem,inp)
class Flt(Exception): pass
def sg(v): return v-2**32 if v>>31 else v
def run(code,mem,inp):
    r=[0]*8;r[7]=4096;Z=N=C=V=0;pc=0;steps=0;h=0xffffffff;out=[];n=len(code);ii=0;last=0;col0=True
    def ld(a,k):
        if a+k>4096: raise Flt(3)
        return int.from_bytes(mem[a:a+k],'little')
    def st(a,v,k):
        if a+k>4096: raise Flt(3)
        mem[a:a+k]=(v&(256**k-1)).to_bytes(k,'little')
    def tgt(t):
        if not 0<=t<n: raise Flt(4)
        return t
    end=None
    while 1:
        if steps>=200000: end='LIMIT'; break
        try:
            if pc>=n: raise Flt(4)
            steps+=1; last=pc
            o,a=code[pc]; nx=pc+1
            f=F[o]
            if f=='ds':
                d=a[0];x=r[d];y=r[a[1][1]] if a[1][0]=='r' else a[1][1]
                if o in('add','adc','sub','sbc','cmp'):
                    c=C if o in('adc','sbc') else 0
                    if o[0]=='a': t=x+y+c; nc=t>>32; w=t&M32; nv=(~(x^y)&(x^w))>>31&1
                    else: t=x-y-c; nc=int(t<0); w=t&M32; nv=((x^y)&(x^w))>>31&1
                    C,V=nc,nv
                elif o=='mov': w=y
                elif o=='mul': w=x*y&M32
                elif o=='mulh': w=(sg(x)*sg(y)>>32)&M32
                elif o in('div','rem'):
                    if y==0: raise Flt(1)
                    p,q=sg(x),sg(y)
                    if p==-2**31 and q==-1: raise Flt(2)
                    k=abs(p)//abs(q);k=-k if (p<0)!=(q<0) else k
                    w=(k if o=='div' else p-q*k)&M32
                elif o in('udiv','urem'):
                    if y==0: raise Flt(1)
                    w=x//y if o=='udiv' else x%y
                elif o in('and','tst'): w=x&y
                elif o=='or': w=x|y
                elif o=='xor': w=x^y
                else:
                    k=y%32
                    if k==0: w=x
                    elif o=='shl': w=x<<k&M32; C=x>>(32-k)&1
                    elif o=='shr': w=x>>k; C=x>>(k-1)&1
                    elif o=='sar': w=(sg(x)>>k)&M32; C=x>>(k-1)&1
                    else: w=(x>>k|x<<(32-k))&M32; C=x>>(k-1)&1
                Z=int(w==0);N=w>>31
                if o not in('cmp','tst'): r[d]=w
            elif f=='dm':
                b,e=a[1];ad=((r[b] if b is not None else 0)+e)&M32;d=a[0]
                if o=='ld': r[d]=ld(ad,4)
                elif o=='ldb': r[d]=ld(ad,1)
                elif o=='ldbs': v=ld(ad,1); r[d]=(v-256 if v>127 else v)&M32
                elif o=='st': st(ad,r[d],4)
                elif o=='stb': st(ad,r[d],1)
                else: r[d]=ad
            elif o=='not': w=r[a[0]]^M32;r[a[0]]=w;Z=int(w==0);N=w>>31
            elif o=='neg': x=r[a[0]];w=-x&M32;C=int(x!=0);V=int(x==0x80000000);r[a[0]]=w;Z=int(w==0);N=w>>31
            elif o=='push':
                v=r[a[0][1]] if a[0][0]=='r' else a[0][1]; s=(r[7]-4)&M32; st(s,v,4); r[7]=s
            elif o=='pop':
                v=ld(r[7],4); r[7]=(r[7]+4)&M32; r[a[0]]=v
            elif o in('call','callr'):
                t=a[0] if o=='call' else r[a[0]]; s=(r[7]-4)&M32
                tgt(t); st(s,pc+1,4); r[7]=s; nx=t
            elif o=='ret': v=tgt(ld(r[7],4)); r[7]=(r[7]+4)&M32; nx=v
            elif o=='jmpr': nx=tgt(r[a[0]])
            elif o=='trap': h=a[0]
            elif o=='halt': end='HALT'; break
            elif o=='nop': pass
            elif o=='out': out.append('%d\n'%sg(r[a[0]]));col0=True
            elif o=='outu': out.append('%d\n'%r[a[0]]);col0=True
            elif o=='outx': out.append('%08x\n'%r[a[0]]);col0=True
            elif o=='outc':
                v=r[a[0]]
                if v>0x10ffff or 0xd800<=v<0xe000: raise Flt(5)
                out.append(chr(v)); col0=v==10
            elif o=='in':
                if ii<len(inp): r[a[0]]=inp[ii];ii+=1;C=0
                else: r[a[0]]=0;C=1
            else:
                c={'jmp':1,'jz':Z,'jnz':1-Z,'jc':C,'jnc':1-C,'jn':N,'jnn':1-N,'jv':V,'jnv':1-V,'jlt':N!=V,'jge':N==V,'jgt':N==V and not Z,'jle':N!=V or Z,'jb':C,'jae':1-C,'ja':not C and not Z,'jbe':C or Z}[o]
                if c: nx=tgt(a[0])
            pc=nx
        except Flt as x:
            k=x.args[0]
            if h!=0xffffffff:
                t=h;h=0xffffffff
                # handler target invalid: fault 4 with no handler at the same instruction
                if t<n: r[0]=k;r[1]=last;pc=t;continue
                k=4
            end='FAULT %d at %d'%(k,last);break
    s=''.join(out)
    if not col0: s+='\n'
    s+=end+'\n'+' '.join('r%d=%d'%(i,sg(v)) for i,v in enumerate(r))+'\nflags='+''.join(c if v else '-' for c,v in zip('ZNCV',(Z,N,C,V)))+'\n'
    sys.stdout.buffer.write(s.encode('utf8','surrogatepass'))
main()
