"""usage: scoreall.py <phase> — score every finished sitting not scored yet (or --all to rescore)"""
import sys,os,json;sys.path.insert(0,os.path.dirname(__file__));import score as S;from common import *
R=EXP/'results'/sys.argv[1]
for d in sorted((R/'sittings').iterdir()):
    if not (d/'done.json').exists() or ((d/'score.json').exists() and '--all' not in sys.argv): continue
    j=json.load(open(d/'done.json')); f=d/'files'/LANGS[j['lang']]['file']
    r=S.score(EXP/j['task'],j['lang'],f); json.dump(r,open(d/'score.json','w'),indent=1)
    print(j['id'],r['verdict'],r.get('passed'),'/',r.get('total'),[k+':'+v['v'] for k,v in r['tests'].items() if v['v']!='pass'][:8],(r.get('build_msg') or '')[:160] if r['verdict']=='no_compile' else '',flush=True)
