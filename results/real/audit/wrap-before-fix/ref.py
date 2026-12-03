import sys
Z=[(0x300,0x36f),(0x200b,0x200b),(0x200d,0x200d),(0xfe00,0xfe0f),(0xad,0xad)]
W=[(0x1100,0x115f),(0x2e80,0x303e),(0x3041,0x33ff),(0x3400,0x4dbf),(0x4e00,0x9fff),(0xac00,0xd7a3),(0xff00,0xff60),(0x1f300,0x1f64f)]
def cw(c):
    o=ord(c)
    if any(a<=o<=b for a,b in Z): return 0
    if any(a<=o<=b for a,b in W): return 2
    return 1
def w(s): return sum(map(cw,s))
S='­'
out=[];st=dict(width=40,ind=(0,0),al='left');par=[];blank=False
def emit(words,n,last):
    ind=st['ind'][0 if n==0 else 1]; room=st['width']-ind
    tw=sum(map(w,words))+len(words)-1; free=max(0,room-tw)
    pre=' '*ind
    if st['al']=='justify' and not last and len(words)>1:
        g=len(words)-1;q,r=divmod(free,g); t=words[0]
        for i,x in enumerate(words[1:]):
            extra=(i<r) if n%2==0 else (i>=g-r)
            t+=' '*(1+q+extra)+x
        out.append(pre+t); return
    t=' '.join(words)
    if st['al']=='right': t=' '*free+t
    elif st['al']=='center': t=' '*(free//2)+t
    out.append(pre+t)
def flush():
    if not par: return
    words=[x for x in ' '.join(par).replace('\t',' ').split(' ') if x]
    par.clear(); words.reverse(); cur=[]; cw_=0; lines=[]
    while words:
        x=words.pop(); vis=x.replace(S,'')
        if vis=='' : 
            continue
        room=st['width']-st['ind'][0 if not lines else 1]
        left=room-cw_-(1 if cur else 0)
        if w(vis)<=left: cur.append(vis); cw_+=w(vis)+(len(cur)>1); continue
        done=False
        for i in range(len(x)-1,-1,-1):
            if x[i]==S:
                a=x[:i].replace(S,'')
                if w(a)>0 and w(x[i+1:])>0 and w(a)+1<=left:
                    cur.append(a+'-'); lines.append(cur); cur=[];cw_=0; words.append(x[i+1:]); done=True; break
        if done: continue
        if cur: lines.append(cur);cur=[];cw_=0; words.append(x); continue
        k=0;t=0
        while k<len(x) and t+cw(x[k])<=room: t+=cw(x[k]); k+=1
        if t==0:
            # at least one character with width
            while k<len(x) and cw(x[k])==0: k+=1
            k+=1
            while k<len(x) and cw(x[k])==0: k+=1
        lines.append([x[:k].replace(S,'')]); 
        if x[k:]: words.append(x[k:])
    if cur: lines.append(cur)
    for i,l in enumerate(lines): emit(l,i,i==len(lines)-1)
L=sys.stdin.buffer.read().decode().split('\n')
if L and L[-1]=='': L.pop()
pre=False
for l in L:
    if pre:
        if l=='.end': pre=False; continue
        t='';c=0
        for ch in l:
            if ch=='\t': k=8-c%8; t+=' '*k; c+=k
            else: t+=ch; c+=cw(ch)
        c=0;r=''
        for ch in t:
            if c+cw(ch)>st['width']: break
            c+=cw(ch); r+=ch
        out.append(r); continue
    if l.strip(' \t')=='':
        flush()
        if not blank: out.append('')
        blank=True; continue
    blank=False
    if l[0]=='.':
        flush(); f=l.split(' ')
        ok=True
        if f[0]=='.width' and len(f)==2: st['width']=int(f[1])
        elif f[0]=='.indent' and len(f)==3: st['ind']=(int(f[1]),int(f[2]))
        elif f[0]=='.align' and len(f)==2 and f[1] in('left','right','center','justify'): st['al']=f[1]
        elif l=='.pre': pre=True
        elif l=='.break': pass
        else: out.append('? '+l)
        continue
    par.append(l)
flush()
sys.stdout.buffer.write(('\n'.join(out)+'\n').encode())
