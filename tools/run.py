"""Resumable queue. usage: run.py <phase> [workers]   (phase folder results/<phase>/queue.json made by mkqueue.py)
Runs each job once as a headless Claude Code sitting; stops at a plan limit and waits for the reset; never uses a paid API."""
import sys,os,json,subprocess,time,shutil,threading,pathlib,random,re,datetime
sys.path.insert(0,os.path.dirname(__file__)); from common import *
phase=sys.argv[1]; workers=int(sys.argv[2]) if len(sys.argv)>2 else 2
R=EXP/'results'/phase; Q=json.load(open(R/'queue.json')); HOME=pathlib.Path.home()
PROF=f'''(version 1)(allow default)
(deny file-read* file-write* (subpath "{HOME}/Documents"))
(deny file-read-data (subpath "{HOME}/.claude/projects"))
(deny file-read* (subpath "/private/tmp/claude-UID/-Users-me-Documents-Projects-video-maker"))
(deny file-read* (subpath "{HOME}/Library/Application Support/Claude/side-session-notes"))
(allow file-read* (subpath "{TC}"))
(allow file-read-metadata (literal "{HOME}/Documents") (literal "{HOME}/Documents/Projects") (literal "{RUNS}") (literal "{RUNS}/w"))
(allow file-read* file-write* (subpath "@D@"))
'''
CAP5=float(os.environ.get('CAP5','.85')); CAP7=float(os.environ.get('CAP7','.85'))
lock=threading.Lock(); pause_until=[0.0]
def log(s):
    with lock:
        line=datetime.datetime.now().strftime('%m-%d %H:%M:%S ')+s
        print(line,flush=True); open(R/'run.log','a').write(line+'\n')
def rerun(job,why):
    with lock: open(R/'reruns.log','a').write(json.dumps(dict(t=time.time(),job=job['id'],why=why))+'\n')
def sit(job):
    out=R/'sittings'/job['id']; 
    if (out/'done.json').exists(): return
    d=RUNS/'w'/job['dir']; shutil.rmtree(d,ignore_errors=True); d.mkdir(parents=True); out.mkdir(parents=True,exist_ok=True)
    if job['lang']=='typescript': os.symlink(TC/'ts/node_modules',d/'node_modules')
    p=prompt(EXP/job['task'],job['lang'],job['round']); (out/'prompt.txt').write_text(p)
    tools='Read,Write,Edit'+(',Bash' if job['round']=='B' else '')
    cmd=['/usr/bin/sandbox-exec','-p',PROF.replace('@D@',str(d)),os.environ.get('CLAUDE_BIN',str(HOME/'.local/share/claude/versions/2.1.332')),'-p',p,'--model',job.get('model','claude-opus-5-5'),*(['--effort',job['effort']] if job.get('effort') else []),'--safe-mode','--strict-mcp-config','--no-session-persistence',
      '--tools',tools,'--allowedTools',*tools.split(','),'--disallowedTools','WebFetch','WebSearch','Bash(curl:*)','Bash(wget:*)','Bash(pip:*)','Bash(pip3:*)','Bash(npm:*)','Bash(git clone:*)','--output-format','stream-json','--verbose']
    env={'PATH':PATH,'HOME':str(HOME),'USER':os.environ.get('USER',''),'LOGNAME':os.environ.get('LOGNAME',''),'SHELL':'/bin/zsh','TERM':'xterm','LANG':'en_US.UTF-8','TMPDIR':os.environ.get('TMPDIR','/tmp'),'DISABLE_AUTOUPDATER':'1'}
    t=time.time(); fail=None
    with open(out/'stream.jsonl','wb') as so, open(out/'stderr.txt','wb') as se:
        pr=subprocess.Popen(cmd,cwd=d,env=env,stdin=subprocess.DEVNULL,stdout=so,stderr=se,start_new_session=True)
        try: pr.wait(2400)
        except subprocess.TimeoutExpired:
            os.killpg(pr.pid,9); pr.wait(); fail='wall'
    dt=time.time()-t; res=None; lim=None
    for line in open(out/'stream.jsonl',errors='replace'):
        try: e=json.loads(line)
        except Exception: continue
        if e.get('type')=='result': res=e
        if e.get('type')=='rate_limit_event': lim=e.get('rate_limit_info',e)
    txt=json.dumps(res)[:3000] if res else ''; err=open(out/'stderr.txt',errors='replace').read()[-600:]
    limited=bool(lim and lim.get('status')=='rejected') or bool(re.search(r'(usage|session|weekly|hit your).{0,20}limit',(res or {}).get('result') or '' if (res or {}).get('is_error') else err,re.I))
    if not fail and (res is None or res.get('is_error') or limited): fail='limit' if limited else 'error'
    if fail=='limit':
        rerun(job,'limit '+str(lim)+' '+((res or {}).get('result') or err)[:200]); 
        reset=(lim or {}).get('resetsAt') or 0
        with lock: pause_until[0]=max(pause_until[0],reset+90 if reset>time.time() else time.time()+900)
        shutil.rmtree(out); shutil.rmtree(d,ignore_errors=True); return 'limit'
    if fail=='error':
        rerun(job,'error '+(txt or err)[:400]); shutil.rmtree(out); shutil.rmtree(d,ignore_errors=True); time.sleep(60); return 'error'
    if fail=='wall':
        n=sum(1 for l in (open(R/'reruns.log') if (R/'reruns.log').exists() else []) if json.loads(l)['job']==job['id'] and json.loads(l)['why']=='wall')
        rerun(job,'wall')
        if n==0: shutil.rmtree(out); shutil.rmtree(d,ignore_errors=True); return 'wall'
    keep=out/'files'; keep.mkdir(exist_ok=True)
    for f in d.rglob('*'):
        if f.is_file() and not f.is_symlink() and 'node_modules' not in f.parts and f.stat().st_size<300_000: (keep/f.relative_to(d)).parent.mkdir(parents=True,exist_ok=True); shutil.copy(f,keep/f.relative_to(d))
    u=(res or {}).get('usage',{})
    json.dump(dict(job,wall=round(dt,1),turns=(res or {}).get('num_turns'),cost=(res or {}).get('total_cost_usd'),out_tokens=u.get('output_tokens'),end=time.time(),start=t,walled=fail=='wall',limit_info=lim),open(out/'done.json','w'))
    shutil.rmtree(d,ignore_errors=True)
    W=(lim or {}).get('unifiedWindows') or {}
    f5,w7=W.get('five_hour') or {},W.get('seven_day') or {}
    if f5.get('utilization',0)>=CAP5:   # leave room for sittings in flight; wait for the reset instead of losing them
        with lock: pause_until[0]=max(pause_until[0],f5['resetsAt']+90)
    if w7.get('utilization',0)>=CAP7: (R/'STOP').touch(); log('weekly cap reached, stopping')
    log(f"{job['id']} {dt:.0f}s turns {(res or {}).get('num_turns')} out {u.get('output_tokens')} ${(res or {}).get('total_cost_usd') or 0:.3f} {'5h %.2f wk %.2f'%(f5.get('utilization',0),w7.get('utilization',0))}")
todo=[j for j in Q if not (R/'sittings'/j['id']/'done.json').exists()]
log(f'start: {len(todo)} of {len(Q)} to run, {workers} workers'); it=iter(todo); errs=[0]
def work():
    while True:
        with lock: j=next(it,None)
        if j is None: return
        while True:
            while time.time()<pause_until[0] or (R/'STOP').exists():
                if (R/'STOP').exists(): return
                time.sleep(20)
            r=sit(j)
            if r is None: errs[0]=0; break
            log(f"{j['id']} {r}; will rerun"+(f" after {time.strftime('%H:%M',time.localtime(pause_until[0]))}" if r=='limit' else ''))
            if r=='error':
                errs[0]+=1
                if errs[0]>12: log('too many errors, stopping'); return
T=[threading.Thread(target=work) for _ in range(workers)]
[x.start() for x in T];[x.join() for x in T]
log('queue finished' if all((R/'sittings'/j['id']/'done.json').exists() for j in Q) else 'queue stopped early')
