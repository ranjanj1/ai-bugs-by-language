"""Score one program folder. usage: score.py <task_dir> <lang> <program_file> [--json out]
Buckets fixed before any run (RULES.md): no_file, no_compile, then per test pass / wrong / crash / slow.
Program verdict: clean if every test passes; else wrong if any test finished normally with wrong output; else crash; else slow."""
import sys,os,json,subprocess,tempfile,time,shutil,threading,signal,pathlib
sys.path.insert(0,os.path.dirname(__file__)); from common import *
LIMIT=10.0; MEM=2*1024*1024  # KB
PROF='''(version 1)(allow default)(deny network*)(deny file-write* (subpath "/Users"))(deny file-read* (subpath "%s"))(allow file-write* (subpath "%s"))'''
def norm(b):
    L=[x.rstrip(b' \t\r') for x in b.split(b'\n')]
    while L and not L[-1]: L.pop()
    return L
def env(d): return {'PATH':PATH,'HOME':str(d),'TMPDIR':str(d),'LANG':'en_US.UTF-8','GOCACHE':str(pathlib.Path.home()/'Library/Caches/go-build')}
def rss(pid):
    try: return int(subprocess.run(['ps','-o','rss=','-p',str(pid)],capture_output=True,text=True).stdout or 0)
    except Exception: return 0
def execute(cmd,d,inp,limit=LIMIT):
    prof=PROF%(EXP,d)
    t=time.time()
    with open(inp,'rb') as fi, tempfile.TemporaryFile() as fo, tempfile.TemporaryFile() as fe:
        p=subprocess.Popen(['/usr/bin/sandbox-exec','-p',prof,'/bin/sh','-c','exec '+cmd],cwd=d,stdin=fi,stdout=fo,stderr=fe,env=env(d),start_new_session=True)
        why=None; nextm=0.3
        while True:
            try: p.wait(0.02 if time.time()-t<1 else .1); break
            except subprocess.TimeoutExpired: pass
            e=time.time()-t
            if e>limit: why='slow'
            elif e>nextm:
                nextm+=.4
                if rss(p.pid)>MEM: why='memory'
            if why:
                try: os.killpg(p.pid,signal.SIGKILL)
                except ProcessLookupError: pass
                p.wait(); break
        dt=time.time()-t
        fo.seek(0);out=fo.read(200_000_000);fe.seek(0);err=fe.read(4000)
    return p.returncode,out,err,dt,why
def build(lang,d):
    L=LANGS[lang]; c=L['build'] or L.get('check')
    if lang=='typescript' and not (d/'node_modules').exists(): os.symlink(TC/'ts/node_modules',d/'node_modules')
    e=env(d)
    r=subprocess.run(['/bin/sh','-c',c],cwd=d,env=e,capture_output=True,timeout=180)
    return r.returncode,(r.stdout+r.stderr).decode('utf8','replace')[:6000]
def score(task,lang,src,only=None):
    res={'task':task.name,'lang':lang,'tests':{}}
    if not src or not src.exists(): res['verdict']='no_file'; return res
    d=pathlib.Path(tempfile.mkdtemp(prefix='sc'+os.urandom(3).hex(),dir='/private/tmp')).resolve()
    try:
        shutil.copy(src,d/LANGS[lang]['file'])
        rc,msg=build(lang,d); res['build_rc']=rc; res['build_msg']=msg
        if rc: res['verdict']='no_compile'; return res
        for inp in sorted((task/'tests').glob('*.in')):
            if only and inp.stem not in only: continue
            exp=norm(inp.with_suffix('.out').read_bytes())
            for attempt in (1,2):
                rc,out,err,dt,why=execute(LANGS[lang]['run'],d,inp)
                if why!='slow': break       # a timeout is re-run once; slow only if both attempts time out
            if why=='slow': v='slow'
            elif why=='memory' or rc!=0: v='crash'
            else: v='pass' if norm(out)==exp else 'wrong'
            r={'v':v,'s':round(dt,3),'rc':rc}
            if v=='crash': r['err']=(why or '')+err.decode('utf8','replace')[:600]
            if v=='wrong':
                o=norm(out); k=next((i for i,(a,b) in enumerate(zip(o,exp)) if a!=b),min(len(o),len(exp)))
                r['line']=k+1; r['got']=(o[k] if k<len(o) else b'<end>').decode('utf8','replace')[:300]; r['want']=(exp[k] if k<len(exp) else b'<end>').decode('utf8','replace')[:300]; r['lines_wrong']=sum(a!=b for a,b in zip(o,exp))+abs(len(o)-len(exp))
            res['tests'][inp.stem]=r
        vs=[r['v'] for r in res['tests'].values()]
        res['verdict']=next((x for x in('wrong','crash','slow') if x in vs),'clean')
        res['passed']=vs.count('pass'); res['total']=len(vs)
        return res
    finally: shutil.rmtree(d,ignore_errors=True)
if __name__=='__main__':
    r=score(pathlib.Path(sys.argv[1]).resolve(),sys.argv[2],pathlib.Path(sys.argv[3]))
    if '--json' in sys.argv: json.dump(r,open(sys.argv[sys.argv.index('--json')+1],'w'),indent=1)
    print(r['verdict'],r.get('passed'),'/',r.get('total'),{k:(v['v'],v['s']) for k,v in r['tests'].items() if v['v']!='pass'},(r.get('build_msg') or '')[:300])
