import sys
class Bad(Exception): pass
sys.setrecursionlimit(100000)
MISSING=object()
L=sys.stdin.buffer.read().decode().split('\n')
if L[-1]=='': L.pop()
data={};parts={};main='';cur=None;buf=[]
def flush():
    global main
    t=''.join(x+'\n' for x in buf)
    if cur=='main': main=t
    elif cur and cur.startswith('part '): parts[cur[5:]]=t
def val(s):
    if s=='true': return True
    if s=='false': return False
    if s=='[]': return []
    if s=='{}': return {}
    if s[0]=='"':
        o='';i=1
        while i<len(s)-1:
            if s[i]=='\\': i+=1; o+={'n':'\n'}.get(s[i],s[i])
            else: o+=s[i]
            i+=1
        return ('t',o)
    return ('n',s)
def put(p,v):
    c=data
    for i,n in enumerate(p):
        last=i==len(p)-1
        nxt=v if last else ([] if p[i+1].isdigit() else {})
        if isinstance(c,list):
            n=int(n)
            if n==len(c): c.append(nxt)
            elif last: c[n]=nxt
        else:
            if last or n not in c: c[n]=nxt
        c=c[n]
for l in L:
    if l.startswith('=== '): flush(); cur=l[4:]; buf=[]
    else:
        buf.append(l)
        if cur=='data' and l.strip():
            a,b=l.split(' = ',1); put(a.split('.'),val(b))
flush()
def parse(t):
    # tokens: ('x',text) or (sign,name,indent or None)
    o='{{';c='}}';i=0;tok=[]
    while True:
        j=t.find(o,i)
        if j<0: tok.append(('x',t[i:])); break
        tok.append(('x',t[i:j])); k=j+len(o)
        if o=='{{' and c=='}}' and t.startswith('{',k):
            e=t.find('}}}',k+1)
            if e<0: raise Bad
            tag=('&',t[k+1:e].strip(' \t\n')); e+=3
        else:
            e=t.find(c,k)
            if e<0: raise Bad
            b=t[k:e].strip(' \t\n'); e+=len(c)
            if b[:1] and b[0] in '#^/!>&': tag=(b[0],b[1:].strip(' \t\n'))
            elif b[:1]=='=':
                w=b[1:].strip(' \t\n')
                if not w.endswith('='): raise Bad
                w=w[:-1].split()
                if len(w)!=2: raise Bad
                o,c=w; tag=('=','=')
            elif b=='else': tag=('else','else')
            else: tag=('v',b)
        if tag[0]!='!' and tag[1]=='': raise Bad
        s=tag[0]
        ind=None
        if s not in('v','&'):
            ls=t.rfind('\n',0,j)+1
            ne=t.find('\n',e)
            if ne>=0 and t[ls:j].strip(' \t')=='' and t[e:ne].strip(' \t')=='':
                # only this tag on the line(s)
                ind=t[ls:j]
                if tok[-1][0]=='x': tok[-1]=('x',tok[-1][1][:len(tok[-1][1])-len(ind)])
                e=ne+1
        tok.append((s,tag[1],ind)); i=e
    # tree
    root=[];st=[(None,root)];
    stack=[[None,root,None]]
    for x in tok:
        s=x[0]
        if s in('#','^'):
            kind='sec' if s=='#' else 'inv';name=x[1]
            w=name.split()
            if s=='#' and len(w)>1 and w[0] in('each','if'): kind=w[0];name=' '.join(w[1:])
            node=[kind,name,[],None]; stack[-1][1].append(node); stack.append([node,node[2],False])
        elif s=='/':
            if len(stack)==1: raise Bad
            n=stack.pop()[0]
            if x[1]!=(n[0] if n[0] in('each','if') else n[1]): raise Bad
        elif s=='else':
            n=stack[-1][0]
            if n is None or n[0] not in('each','if') or n[3] is not None: raise Bad
            n[3]=[]; stack[-1][1]=n[3]
        elif s in('!','='): pass
        elif s=='x': stack[-1][1].append(['x',x[1]])
        else: stack[-1][1].append([s,x[1],x[2] if s=='>' else None])
    if len(stack)>1: raise Bad
    return root
def find(n,ctx):
    # ctx: list of (value, loop or None) outermost first
    up=0
    while n.startswith('../'): up+=1; n=n[3:]
    if up>=len(ctx): return MISSING
    ctx=ctx[:len(ctx)-up]
    if n=='.': return ctx[-1][0]
    if n.startswith('@'):
        for v,lp in reversed(ctx):
            if lp: return lp.get(n,MISSING)
        return MISSING
    p=n.split('.')
    for v,_ in reversed(ctx):
        if isinstance(v,dict) and p[0] in v:
            v=v[p[0]]
            for q in p[1:]:
                if isinstance(v,dict) and q in v: v=v[q]
                elif isinstance(v,list) and q.isdigit() and str(int(q))==q and int(q)<len(v): v=v[int(q)]
                else: return MISSING
            return v
    return MISSING
def empty(v):
    return v is MISSING or v is False or v==[] and isinstance(v,list) or v==('t','') or isinstance(v,tuple) and v[0]=='n' and int(v[1])==0
def show(v):
    if v is MISSING: return ''
    if v is True: return 'true'
    if v is False: return 'false'
    if isinstance(v,list): return ','.join(map(show,v))
    if isinstance(v,dict): return '[object]'
    return v[1]
def esc(s): return s.replace('&','&amp;').replace('<','&lt;').replace('>','&gt;').replace('"','&quot;').replace("'",'&#39;')
def loop(i,n,k=None): return {'@index':('n',str(i)),'@first':i==0,'@last':i==n-1,'@key':('t',k) if k is not None else ('n',str(i))}
cache={}
def get(name,ind):
    if (name,ind) not in cache:
        t=parts.get(name,'')
        if ind: t=''.join((ind+l if l not in('\n','') else l) for l in t.splitlines(True)) if False else '\n'.join(ind+l if l else l for l in t.split('\n'))
        cache[name,ind]=parse(t)
    return cache[name,ind]
def run(nodes,ctx,out):
    for n in nodes:
        k=n[0]
        if k=='x': out.append(n[1])
        elif k=='v': out.append(esc(show(find(n[1],ctx))))
        elif k=='&': out.append(show(find(n[1],ctx)))
        elif k=='>': run(get(n[1],n[2] or ''),ctx,out)
        else:
            v=find(n[1],ctx)
            if k=='if':
                if not empty(v): run(n[2],ctx,out)
                elif n[3] is not None: run(n[3],ctx,out)
            elif k=='inv':
                if empty(v): run(n[2],ctx,out)
            elif k=='each' and isinstance(v,(list,dict)) and len(v):
                if isinstance(v,list):
                    for i,x in enumerate(v): run(n[2],ctx+[(x,loop(i,len(v)))],out)
                else:
                    for i,(kk,x) in enumerate(v.items()): run(n[2],ctx+[(x,loop(i,len(v),kk))],out)
            elif k=='each':
                if n[3] is not None: run(n[3],ctx,out)
            elif not empty(v):
                if isinstance(v,list):
                    for i,x in enumerate(v): run(n[2],ctx+[(x,loop(i,len(v)))],out)
                else: run(n[2],ctx+[(v,None)],out)
try:
    out=[]; run(parse(main),[(data,None)],out); s=''.join(out)
except Bad: s='ERROR\n'
sys.stdout.buffer.write(s.encode())
