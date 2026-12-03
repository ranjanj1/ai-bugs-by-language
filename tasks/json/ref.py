import sys,re,threading
sys.setrecursionlimit(100000);threading.stack_size(256<<20)
class Bad(Exception): pass
NUM=re.compile(r'(-?)(0|[1-9][0-9]*)(?:\.([0-9]+))?(?:[eE]([+-]?)([0-9]+))?')
def number(m):
    f=m[3] or ''; e=int((m[4] or '')+m[5]) if m[5] else 0
    d=(m[2]+f); ex=e-len(f); v=int(d)
    if v==0: return ('n',0,0)
    while v%10==0: v//=10; ex+=1
    return ('n',-v if m[1] else v,ex)
class P:
    def __init__(s,t): s.t=t; s.i=0
    def ws(s):
        while s.i<len(s.t) and s.t[s.i]==' ': s.i+=1
    def val(s):
        s.ws()
        if s.i>=len(s.t): raise Bad
        c=s.t[s.i]
        if c=='{':
            s.i+=1; o={}; s.ws()
            if s.t[s.i:s.i+1]=='}': s.i+=1; return ('o',o)
            while 1:
                s.ws()
                if s.t[s.i:s.i+1]!='"': raise Bad
                k=s.str(); s.ws()
                if s.t[s.i:s.i+1]!=':': raise Bad
                s.i+=1; o[k]=s.val(); s.ws(); c=s.t[s.i:s.i+1]; s.i+=1
                if c=='}': return ('o',o)
                if c!=',': raise Bad
        if c=='[':
            s.i+=1; a=[]; s.ws()
            if s.t[s.i:s.i+1]==']': s.i+=1; return ('a',a)
            while 1:
                a.append(s.val()); s.ws(); c=s.t[s.i:s.i+1]; s.i+=1
                if c==']': return ('a',a)
                if c!=',': raise Bad
        if c=='"': return ('s',s.str())
        for w in('true','false','null'):
            if s.t.startswith(w,s.i): s.i+=len(w); return ('l',w)
        m=NUM.match(s.t,s.i)
        if not m: raise Bad
        s.i=m.end(); return number(m)
    def str(s):
        s.i+=1; o=[]
        while 1:
            if s.i>=len(s.t): raise Bad
            c=s.t[s.i]; s.i+=1
            if c=='"': break
            if c<' ': raise Bad
            if c!='\\': o.append(ord(c)); continue
            c=s.t[s.i:s.i+1]; s.i+=1
            if c and c in'"\\/bfnrt': o.append({'b':8,'f':12,'n':10,'r':13,'t':9}.get(c,ord(c)))
            elif c=='u':
                h=s.t[s.i:s.i+4]
                if not re.fullmatch('[0-9a-fA-F]{4}',h): raise Bad
                s.i+=4; o.append(('u',int(h,16)))
            else: raise Bad
        r=[];k=0
        while k<len(o):
            x=o[k]
            if isinstance(x,tuple):
                x=x[1]
                if 0xd800<=x<0xdc00 and k+1<len(o) and isinstance(o[k+1],tuple) and 0xdc00<=o[k+1][1]<0xe000:
                    x=0x10000+(x-0xd800)*1024+o[k+1][1]-0xdc00; k+=1
            r.append(chr(x)); k+=1
        return ''.join(r)
def parse(t):
    p=P(t); v=p.val(); p.ws()
    if p.i!=len(t): raise Bad
    return v
def esc1(c):
    o=ord(c)
    if c in'"\\': return '\\'+c
    if o<32: return {8:'\\b',12:'\\f',10:'\\n',13:'\\r',9:'\\t'}.get(o,'\\u%04x'%o)
    if 0xd800<=o<0xe000: return '\\u%04x'%o
    return c
def num(v,ex):
    if v==0: return '0'
    D=str(abs(v)); e=len(D)+ex; sg='-' if v<0 else ''
    if -5<=e<=21:
        if e<=0: return sg+'0.'+'0'*-e+D
        if e>=len(D): return sg+D+'0'*(e-len(D))
        return sg+D[:e]+'.'+D[e:]
    x=e-1
    return sg+D[0]+('.'+D[1:] if len(D)>1 else '')+'e'+('-' if x<0 else '+')+str(abs(x))
def can(v,o):
    t=v[0]
    if t=='o':
        o.append('{')
        for i,k in enumerate(sorted(v[1])):
            if i:o.append(',')
            o.append('"'+''.join(map(esc1,k))+'":'); can(v[1][k],o)
        o.append('}')
    elif t=='a':
        o.append('[')
        for i,x in enumerate(v[1]):
            if i:o.append(',')
            can(x,o)
        o.append(']')
    elif t=='s': o.append('"'+''.join(map(esc1,v[1]))+'"')
    elif t=='l': o.append(v[1])
    else: o.append(num(v[1],v[2]))
def cs(v): o=[]; can(v,o); return ''.join(o)
def merge(j,k):
    if k[0]!='o': return k
    r=dict(j[1]) if j and j[0]=='o' else {}
    for n,x in k[1].items():
        if x==('l','null'): r.pop(n,None)
        else: r[n]=merge(r.get(n),x)
    return ('o',r)
def pn(s): 
    return '/'+''.join('\\u%04x'%ord(c) if 0xd800<=ord(c)<0xe000 else {'~':'~0','/':'~1'}.get(c,c) for c in s)
def diff(a,b,p,out):
    if a[0]==b[0]=='o':
        for n in sorted(set(a[1])|set(b[1])):
            q=p+pn(n)
            if n not in a[1]: out.append('+'+q)
            elif n not in b[1]: out.append('-'+q)
            else: diff(a[1][n],b[1][n],q,out)
    elif a[0]==b[0]=='a':
        for i in range(max(len(a[1]),len(b[1]))):
            q=p+'/%d'%i
            if i>=len(a[1]): out.append('+'+q)
            elif i>=len(b[1]): out.append('-'+q)
            else: diff(a[1][i],b[1][i],q,out)
    elif a!=b: out.append('*'+p)
def get(v,p):
    if p=='': return v
    if p[0]!='/': return None
    for n in p[1:].split('/'):
        if re.search('~(?![01])',n): return None
        n=n.replace('~1','/').replace('~0','~')
        if v[0]=='o':
            if n not in v[1]: return None
            v=v[1][n]
        elif v[0]=='a':
            if not re.fullmatch('0|[1-9][0-9]*',n) or len(n)>9 or int(n)>=len(v[1]): return None
            v=v[1][int(n)]
        else: return None
    return v
def total(v,acc):
    st=[v]
    while st:
        x=st.pop()
        if x[0]=='o': st+=x[1].values()
        elif x[0]=='a': st+=x[1]
        elif x[0]=='n' and x[1]: acc.append(x)
def run(f):
    c=f[0]
    if c=='CANON': return cs(parse(f[1]))
    if c=='GET':
        v=parse(f[2]); 
        bad=any(re.search('~(?![01])',n) for n in f[1].split('/'))
        r=None if bad else get(v,f[1]); return 'NONE' if r is None else cs(r)
    if c=='MERGE': return cs(merge(parse(f[1]),parse(f[2])))
    if c=='DIFF':
        a,b=parse(f[1]),parse(f[2]); o=[]; diff(a,b,'',o); return '\n'.join(o) or 'SAME'
    a=[]; total(parse(f[1]),a)
    if not a: return '0'
    m=min(x[2] for x in a); s=sum(x[1]*10**(x[2]-m) for x in a)
    if s==0: return '0'
    while s%10==0: s//=10; m+=1
    return num(s,m)
def main():
    sys.set_int_max_str_digits(0); o=[]
    for l in sys.stdin.buffer.read().decode().split('\n'):
        if not l: continue
        try: o.append(run(l.split('\t')))
        except Bad: o.append('ERROR')
    sys.stdout.buffer.write(('\n'.join(o)+'\n').encode())
t=threading.Thread(target=main);t.start();t.join()
