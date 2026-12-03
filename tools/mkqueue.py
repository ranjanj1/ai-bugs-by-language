"""usage: mkqueue.py <phase> <tasks folder> <repeats> <seed>"""
import sys,os,json,random,hashlib;sys.path.insert(0,os.path.dirname(__file__));from common import *
phase,folder,rep,seed=sys.argv[1],sys.argv[2],int(sys.argv[3]),int(sys.argv[4]); r=random.Random(seed)
J=[dict(id=f'{t.name}-{l}-{rd}{k}',task=f'{folder}/{t.name}',lang=l,round=rd,rep=k) for t in sorted((EXP/folder).iterdir()) if t.is_dir() for l in LANGS for rd in ROUNDS for k in range(1,rep+1)]
# blocks: every repeat is finished before the next starts, shuffled inside, so a stop leaves balanced data
Q=[]
for k in range(1,rep+1):
    b=[j for j in J if j['rep']==k]; r.shuffle(b); Q+=b
for j in Q: j['dir']='w'+hashlib.sha1((str(seed)+j['id']).encode()).hexdigest()[:8]
(EXP/'results'/phase).mkdir(parents=True,exist_ok=True); json.dump(Q,open(EXP/'results'/phase/'queue.json','w'),indent=0); print(len(Q))
