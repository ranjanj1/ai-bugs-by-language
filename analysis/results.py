"""Results for the film, read from scored sittings in the experiment folder; nothing is typed by hand.
  python3 -I analysis/results.py          ->  analysis/data/results.json  (the real runs, complete repeats only)
  python3 -I analysis/results.py --dev    ->  the Haiku pilot sittings, to build scenes before the real
                                                                             block is complete (marked source "pilot-dev"; never shipped)
Headline (RULES.md): share of programs with verdict `wrong`. Also: share with any bug (not clean). 95% intervals: cluster bootstrap
over tasks, 10,000 draws, seed 7. Round B minus round A per language uses the same resampled tasks for both rounds."""
import json, random, sys
from collections import Counter, defaultdict
from pathlib import Path

EXP = Path(__file__).resolve().parents[1]
OUT = Path(__file__).resolve().parent / 'data/results.json'
LANE = {'python': 'py', 'typescript': 'ts', 'go': 'go', 'rust': 'rs', 'java': 'java', 'cpp': 'cpp'}
VERD = ['no_file', 'no_compile', 'wrong', 'crash', 'slow', 'clean']
DRAWS, SEED = 10_000, 7
DEV = '--dev' in sys.argv

# tests dropped by the same-answer audit (tools/audit.py; RULES.md): removed for every language, verdicts recomputed as score.py does
AUD = Path(__file__).resolve().parent / 'data/audit.json'
AUDIT = json.loads(AUD.read_text()) if AUD.exists() else {}
if AUDIT.get('source') != ('pilot-dev' if DEV else 'real'): AUDIT = {}
if AUDIT.get('pending'): print(f"WARNING: {AUDIT['pending']} audit groups still pending a decision")
DROP = set(AUDIT.get('dropped', []))
FLAG = {f"{c['task']}|{c['test']}" for c in AUDIT.get('candidates', [])}  # never shown as an example

def load(phase, keep=lambda j: True):
    rows = []
    for s in sorted((EXP / 'results' / phase / 'sittings').glob('*/score.json')):
        j = json.loads((s.parent / 'done.json').read_text())
        if not keep(j): continue
        r = json.loads(s.read_text())
        task = j['task'].split('/')[-1]
        if r.get('tests') and r['verdict'] not in ('no_file', 'no_compile'):
            r['tests'] = {k: v for k, v in r['tests'].items() if f'{task}|{k}' not in DROP}
            vs = [v['v'] for v in r['tests'].values()]
            r['verdict'] = next((x for x in ('wrong', 'crash', 'slow') if x in vs), 'clean'); r['passed'] = vs.count('pass'); r['total'] = len(vs)
        bad = [(k, v) for k, v in sorted(r['tests'].items()) if v['v'] != 'pass']
        wr = [(k, v) for k, v in bad if v['v'] == 'wrong']
        first = next(((k, v) for k, v in wr if f'{task}|{k}' not in FLAG), wr[0] if wr else None)
        rows.append({'id': j['id'], 'task': j['task'].split('/')[-1], 'lane': LANE[j['lang']], 'round': j['round'], 'rep': j['rep'],
                     'v': r['verdict'], 'passed': r.get('passed', 0), 'total': r.get('total', 0), 'cost': j.get('cost', 0), 'wall': j.get('wall', 0),
                     'turns': j.get('turns', 0), 'out': j.get('out_tokens', 0), 'end': j.get('end', 0), 'start': j.get('start', 0),
                     'first_wrong': None if not first else {'test': first[0], **{k: first[1].get(k) for k in ('line', 'got', 'want', 'lines_wrong')}},
                     'tests_wrong': len(wr), 'flagged': bool(wr) and all(f'{task}|{k}' in FLAG for k, _ in wr), 'build_msg': (r.get('build_msg') or '')[:300]})
    return rows

if DEV:
    rows = []
    for ph in ['pilot', 'probe', 'probe2', 'probe3', 'probe4']:
        rows += load(ph, lambda j: j.get('model') == 'claude-haiku-5-5')
    source = 'pilot-dev'
else:
    allr = load('real')
    plan = json.loads((Path(__file__).resolve().parent / 'data/facts.json').read_text())['planned']
    per = plan['tasks'] * plan['langs'] * plan['rounds']
    reps = sorted({r['rep'] for r in allr})
    full = [k for k in reps if sum(r['rep'] == k for r in allr) == per]
    rows = [r for r in allr if r['rep'] in full]
    if not rows: sys.exit(f'no complete repeat yet ({len(allr)} scored)')
    source = 'real'

tasks = sorted({r['task'] for r in rows})
by_task = defaultdict(list)
for r in rows: by_task[r['task']].append(r)
rng = random.Random(SEED)
draws = [[rng.choice(tasks) for _ in tasks] for _ in range(DRAWS)]

def share(sel, hit):
    n = sum(1 for r in rows if sel(r)); return (sum(1 for r in rows if sel(r) and hit(r)) / n) if n else None

def _agg(sel, hit):
    a = {t: [0, 0] for t in tasks}
    for r in rows:
        if sel(r): a[r['task']][0] += 1; a[r['task']][1] += hit(r)
    return a

def _q(vals):
    vals.sort(); return [vals[int(0.025 * len(vals))], vals[int(0.975 * len(vals)) - 1]] if vals else None

def ci(sel, hit):
    a, vals = _agg(sel, hit), []
    for d in draws:
        n = sum(a[t][0] for t in d)
        if n: vals.append(sum(a[t][1] for t in d) / n)
    return _q(vals)

def diff_ci(sel1, sel2, hit):
    """share(sel2) - share(sel1) on the same resampled tasks."""
    a, b, vals = _agg(sel1, hit), _agg(sel2, hit), []
    for d in draws:
        na, nb = sum(a[t][0] for t in d), sum(b[t][0] for t in d)
        if na and nb: vals.append(sum(b[t][1] for t in d) / nb - sum(a[t][1] for t in d) / na)
    return _q(vals)

WRONG = lambda r: r['v'] == 'wrong'
ANY = lambda r: r['v'] != 'clean'

def cell(sel):
    rs = [r for r in rows if sel(r)]
    if not rs: return None
    return {'n': len(rs), 'counts': {v: sum(r['v'] == v for r in rs) for v in VERD if any(r['v'] == v for r in rs)},
            'wrong': share(sel, WRONG), 'wrong_ci': ci(sel, WRONG), 'any': share(sel, ANY), 'any_ci': ci(sel, ANY),
            'tests_passed': sum(r['passed'] for r in rs) / max(1, sum(r['total'] for r in rs))}

lanes = [l for l in ['py', 'ts', 'go', 'java', 'rs', 'cpp'] if any(r['lane'] == l for r in rows)]
cells = {f'{l}|{rd}': cell(lambda r, l=l, rd=rd: r['lane'] == l and r['round'] == rd) for l in lanes for rd in 'AB'}
res = {
    'source': source, 'dropped_tests': sorted(DROP), 'audit_pending': AUDIT.get('pending', 0), 'reps': sorted({r['rep'] for r in rows}), 'n': len(rows), 'tasks': tasks, 'lanes': lanes,
    'draws': DRAWS, 'seed': SEED,
    'all': cell(lambda r: True),
    'round': {rd: cell(lambda r, rd=rd: r['round'] == rd) for rd in 'AB'},
    'lane': {l: cell(lambda r, l=l: r['lane'] == l) for l in lanes},
    'cells': {k: v for k, v in cells.items() if v},
    'ab_diff': {l: {'wrong': (cells[f'{l}|B'] or {}).get('wrong', 0) - (cells[f'{l}|A'] or {}).get('wrong', 0), 'wrong_ci': diff_ci(lambda r, l=l: r['lane'] == l and r['round'] == 'A', lambda r, l=l: r['lane'] == l and r['round'] == 'B', WRONG),
                    'any': (cells[f'{l}|B'] or {}).get('any', 0) - (cells[f'{l}|A'] or {}).get('any', 0), 'any_ci': diff_ci(lambda r, l=l: r['lane'] == l and r['round'] == 'A', lambda r, l=l: r['lane'] == l and r['round'] == 'B', ANY)}
                for l in lanes if cells.get(f'{l}|A') and cells.get(f'{l}|B')},
    'ab_all': {'wrong_ci': diff_ci(lambda r: r['round'] == 'A', lambda r: r['round'] == 'B', WRONG), 'any_ci': diff_ci(lambda r: r['round'] == 'A', lambda r: r['round'] == 'B', ANY)},
    # every pair of languages, both rounds together: second minus first, same resampled tasks
    'pairs': {f'{a}|{b}': {'wrong': share(lambda r, b=b: r['lane'] == b, WRONG) - share(lambda r, a=a: r['lane'] == a, WRONG),
                           'wrong_ci': diff_ci(lambda r, a=a: r['lane'] == a, lambda r, b=b: r['lane'] == b, WRONG)}
              for i, a in enumerate(lanes) for b in lanes[i + 1:]},
    # per task, per lane|round: the verdicts of each repeat, in repeat order
    'matrix': {t: {f'{l}|{rd}': [r['v'] for r in sorted(by_task[t], key=lambda r: r['rep']) if r['lane'] == l and r['round'] == rd]
                   for l in lanes for rd in 'AB'} for t in tasks},
    'wrong_examples': [{k: r[k] for k in ('id', 'task', 'lane', 'round', 'rep', 'passed', 'total', 'tests_wrong', 'flagged', 'first_wrong')}
                       for r in rows if r['v'] == 'wrong'],
    'no_compile_examples': [{k: r[k] for k in ('id', 'task', 'lane', 'round', 'build_msg')} for r in rows if r['v'] in ('no_compile', 'no_file')],
    'cost': {'usd_equiv': round(sum(r['cost'] for r in rows), 2), 'hours': round(sum(r['wall'] for r in rows) / 3600, 1),
             'turns_mean': round(sum(r['turns'] for r in rows) / len(rows), 1), 'out_tokens': sum(r['out'] for r in rows),
             'by_round': {rd: {'turns_mean': round(sum(r['turns'] for r in rows if r['round'] == rd) / max(1, sum(r['round'] == rd for r in rows)), 1),
                               'wall_mean_s': round(sum(r['wall'] for r in rows if r['round'] == rd) / max(1, sum(r['round'] == rd for r in rows)))} for rd in 'AB'}},
    'stream': [{'id': r['id'], 'lane': r['lane'], 'round': r['round'], 'task': r['task'], 'v': r['v']} for r in sorted(rows, key=lambda r: r['end'])],
}
OUT.write_text(json.dumps(res, indent=1))
print(source, 'programs', len(rows), 'tasks', len(tasks), 'reps', res['reps'])
print('all   wrong %.2f %s  any %.2f %s' % (res['all']['wrong'], res['all']['wrong_ci'], res['all']['any'], res['all']['any_ci']))
for l in lanes:
    c = res['lane'][l]; print(f"{l:5} n {c['n']:3} wrong {c['wrong']:.2f} {[round(x, 2) for x in c['wrong_ci']]}  any {c['any']:.2f}  {c['counts']}")
for rd in 'AB':
    c = res['round'][rd]; print(f"round {rd} n {c['n']} wrong {c['wrong']:.2f} any {c['any']:.2f}")
