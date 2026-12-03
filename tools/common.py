import json,os,pathlib
EXP=pathlib.Path(__file__).resolve().parent.parent
RUNS=pathlib.Path.home()/'Documents/Projects/code-runs'
TC=RUNS/'toolchains'
LANGS=json.load(open(EXP/'tools/langs.json')); ROUNDS=json.load(open(EXP/'tools/rounds.json'))
PATH=f'{TC}/bin:/usr/bin:/bin:/usr/sbin:/sbin'
def prompt(task_dir,lang,rnd):
    L=LANGS[lang]; cmds=[c for c in (L['build'],L['run']) if c]
    return ((EXP/'tools/prompt.txt').read_text().replace('{LANG}',L['name']).replace('{FILE}',L['file']).replace('{VERSIONS}',L['versions'])
      .replace('{COMMANDS}','\n'.join('    '+c for c in cmds)).replace('{ROUND}',ROUNDS[rnd]).replace('{TASK}',(task_dir/'spec.md').read_text().strip()))
