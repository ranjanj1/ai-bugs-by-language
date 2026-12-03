"""Same-answer audit (RULES.md): for every test, programs that got it wrong are grouped by what they printed; a group with programs
in 3 or more languages is a candidate (the spec may read two ways, or a reference may be wrong). Identical outputs always share
their first differing line and its text, so grouping on (task, test, line, printed text) finds every such group (and maybe more).
  python3 -I analysis/audit.py [--dev]  ->  analysis/data/audit.json  (candidates + decisions)
Decisions are made by reading the spec, written by hand in the experiment's results/real/audit-decisions.json as
{"<task>|<test>": {"decision": "keep" | "drop" | "fix-ref", "why": "..."}}, and copied into audit.json here."""
import json, sys
from collections import defaultdict
from pathlib import Path

EXP = Path(__file__).resolve().parents[1]
OUT = Path(__file__).resolve().parent / 'data/audit.json'
DEV = '--dev' in sys.argv
PHASES = ['pilot', 'probe', 'probe2', 'probe3', 'probe4'] if DEV else ['real']

groups = defaultdict(list)
wrong_tests = 0
# only complete repeats are analysed (RULES.md), so only their programs enter the audit: a repeat is complete when it has as many
# scored sittings as the largest one
scored = [(s, json.loads((s.parent / 'done.json').read_text())) for ph in PHASES for s in (EXP / 'results' / ph / 'sittings').glob('*/score.json')]
per_rep = defaultdict(int)
for _, j in scored: per_rep[j.get('rep')] += 1
FULL = {k for k, n in per_rep.items() if n == max(per_rep.values())} if not DEV else set(per_rep)
for s, j in scored:
        if j.get('rep') not in FULL: continue
        if DEV and j.get('model') != 'claude-haiku-5-5': continue
        r = json.loads(s.read_text())
        for k, v in r['tests'].items():
            if v['v'] != 'wrong': continue
            wrong_tests += 1
            groups[(j['task'].split('/')[-1], k, v.get('line'), v.get('got'))].append({'id': j['id'], 'lang': j['lang'], 'want': v.get('want')})

cands = []
for (task, test, line, got), ps in sorted(groups.items(), key=lambda kv: (kv[0][0], kv[0][1], kv[0][2] or 0)):
    langs = sorted({p['lang'] for p in ps})
    if len(langs) >= 3:
        cands.append({'task': task, 'test': test, 'line': line, 'got': got, 'want': ps[0]['want'], 'langs': langs, 'programs': [p['id'] for p in ps]})

dec_f = EXP / 'results' / ('real' if not DEV else 'probe4') / 'audit-decisions.json'
dec = json.loads(dec_f.read_text()) if dec_f.exists() else {}
# groups that a reference fix resolved no longer show up after rescoring: keep them from the audit taken before the fix
snap_f = EXP / 'results' / 'real' / 'audit' / 'candidates-before-fix.json'
if not DEV and snap_f.exists():
    have = {(c['task'], c['test'], c['line'], c['got']) for c in cands}
    for c in json.loads(snap_f.read_text())['candidates']:
        if dec.get(f"{c['task']}|{c['test']}", {}).get('decision') == 'fix-ref' and (c['task'], c['test'], c['line'], c['got']) not in have:
            cands.append({k: c[k] for k in ('task', 'test', 'line', 'got', 'want', 'langs', 'programs')})
    cands.sort(key=lambda c: (c['task'], c['test'], c['line'] or 0))
for c in cands:
    c['decision'] = dec.get(f"{c['task']}|{c['test']}", {}).get('decision', 'pending')
    c['why'] = dec.get(f"{c['task']}|{c['test']}", {}).get('why', '')
res = {'source': 'pilot-dev' if DEV else 'real', 'wrong_tests': wrong_tests, 'candidates': cands,
       'dropped': sorted({f"{c['task']}|{c['test']}" for c in cands if c['decision'] == 'drop'}),
       'fixed': sorted({f"{c['task']}|{c['test']}" for c in cands if c['decision'] == 'fix-ref'}),
       'pending': sum(c['decision'] == 'pending' for c in cands)}
OUT.write_text(json.dumps(res, indent=1))
print(res['source'], 'wrong test results', wrong_tests, 'candidate groups', len(cands), 'pending', res['pending'])
for c in cands:
    print(' ', c['task'], c['test'], 'line', c['line'], c['langs'], repr(c['got'])[:60], 'vs', repr(c['want'])[:60], c['decision'])
