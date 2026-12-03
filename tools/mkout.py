"""Build tests/*.out from ref.py and require the second reference to agree on every test. usage: mkout.py <task_dir>"""
import sys,subprocess,pathlib,tempfile
t=pathlib.Path(sys.argv[1]).resolve(); tmp=pathlib.Path(tempfile.mkdtemp())
second=next(p for p in t.glob('ref.*') if p.suffix!='.py')
if second.suffix=='.go': subprocess.run(['go','build','-o',tmp/'r',second],check=True); c2=[tmp/'r']
elif second.suffix=='.cpp': subprocess.run(['clang++','-std=c++23','-O2','-o',tmp/'r',second],check=True); c2=[tmp/'r']
elif second.suffix=='.rs': subprocess.run(['rustc','--edition','2024','-O','-o',tmp/'r',second],check=True); c2=[tmp/'r']
elif second.suffix in('.mjs','.js'): c2=['node',second]
import time
import re
sp=(t/'spec.md').read_text(); out_ex='\n'.join(l[4:] if l.startswith('    ') else l for l in sp.split('Example output\n\n')[1].rstrip().split('\n'))
bad=0;mx=0
for i in sorted((t/'tests').glob('*.in')):
    s=time.time();a=subprocess.run(['python3',t/'ref.py'],stdin=open(i),capture_output=True,check=True,timeout=60).stdout;mx=max(mx,time.time()-s)
    b=subprocess.run(c2,stdin=open(i),capture_output=True,check=True,timeout=60).stdout
    if a.strip()!=b.strip(): print('DISAGREE',i.name); bad+=1
    i.with_suffix('.out').write_bytes(a)
    if i.stem=='00' and '--fix' in sys.argv: (t/'spec.md').write_text(sp.split('Example output\n\n')[0]+'Example output\n\n'+'\n'.join('    '+l for l in a.decode().rstrip('\n').split('\n'))+'\n')
    elif i.stem=='00' and a.decode().strip()!=out_ex.strip(): print('EXAMPLE in spec differs from reference'); bad+=1
print(t.name,'tests',len(list((t/'tests').glob('*.in'))),'disagreements',bad,'second:',second.suffix,'slowest python ref %.2fs'%mx); sys.exit(bad>0)
