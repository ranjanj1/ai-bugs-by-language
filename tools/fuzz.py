import sys,os,subprocess,pathlib,tempfile,re
t=pathlib.Path(sys.argv[1]).resolve();a,b=int(sys.argv[2]),int(sys.argv[3]);os.chdir(t);tmp=tempfile.mkdtemp()
src=open('gen.py').read().replace('genlib.write(cs)','');g={'__name__':'x'};exec(compile(src,'gen','exec'),g)
sec=next(p for p in t.glob('ref.*') if p.suffix!='.py')
if sec.suffix=='.go': subprocess.run(['go','build','-o',tmp+'/r',sec],check=True);c=[tmp+'/r']
elif sec.suffix=='.cpp': subprocess.run(['clang++','-std=c++23','-O2','-o',tmp+'/r',sec],check=True);c=[tmp+'/r']
else: c=['node',sec]
bad=0
for s in range(a,b):
    L=g['rnd'](s); i=('\n'.join(L)+'\n').encode()
    x=subprocess.run(['python3','ref.py'],input=i,capture_output=True);y=subprocess.run(c,input=i,capture_output=True)
    if x.stdout.strip()!=y.stdout.strip() or x.returncode or y.returncode:
        bad+=1
        if bad<4:
            X=x.stdout.decode().split('\n');Y=y.stdout.decode().split('\n');k=next((k for k,(p,q) in enumerate(zip(X,Y)) if p!=q),-1);print('seed',s,x.returncode,y.returncode,k,X[k][:120],'|',Y[k][:120],x.stderr[-200:],y.stderr[-200:])
print(t.name,'fuzz',b-a,'bad',bad)
