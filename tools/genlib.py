import os,pathlib
def example(): return [l[4:] if l.startswith('    ') else l for l in open('spec.md').read().split('Example input\n\n')[1].split('\n\nExample output')[0].split('\n')]
def write(cases):
    os.makedirs('tests',exist_ok=True)
    for f in pathlib.Path('tests').glob('*'): f.unlink()
    for i,c in enumerate([example()]+cases): open('tests/%02d.in'%i,'w',encoding='utf8',newline='').write('\n'.join(c)+'\n')
