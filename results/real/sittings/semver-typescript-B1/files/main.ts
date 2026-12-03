import { readFileSync } from 'node:fs';

// ============================================================
// Versions
// ============================================================

interface Ver {
  major: bigint;
  minor: bigint;
  patch: bigint;
  pre: string[] | null;
  raw: string;
}

const IDENT_RE = /^[0-9A-Za-z-]+$/;
const DIGITS_RE = /^[0-9]+$/;
const NUM_RE = /^(0|[1-9][0-9]*)$/;

function parseNum(s: string): bigint | null {
  if (s.length === 0 || s.length > 30 || !NUM_RE.test(s)) return null;
  return BigInt(s);
}

function parsePre(s: string): string[] | null {
  const parts = s.split('.');
  for (const p of parts) {
    if (!IDENT_RE.test(p)) return null;
    if (DIGITS_RE.test(p) && !NUM_RE.test(p)) return null;
  }
  return parts;
}

function validBuild(s: string): boolean {
  return s.split('.').every((p) => IDENT_RE.test(p));
}

interface Split {
  core: string;
  pre: string | null;
  build: string | null;
}

// Splits off build (after the first '+') and pre (after the first '-' of what remains).
function splitVer(text: string): Split {
  let s = text;
  let build: string | null = null;
  const plus = s.indexOf('+');
  if (plus >= 0) {
    build = s.slice(plus + 1);
    s = s.slice(0, plus);
  }
  let pre: string | null = null;
  const dash = s.indexOf('-');
  if (dash >= 0) {
    pre = s.slice(dash + 1);
    s = s.slice(0, dash);
  }
  return { core: s, pre, build };
}

// Full version: major.minor.patch[-pre][+build]
function parseFull(text: string): Ver | null {
  const sp = splitVer(text);
  if (sp.build !== null && !validBuild(sp.build)) return null;
  let pre: string[] | null = null;
  if (sp.pre !== null) {
    pre = parsePre(sp.pre);
    if (pre === null) return null;
  }
  const nums = sp.core.split('.');
  if (nums.length !== 3) return null;
  const major = parseNum(nums[0]);
  const minor = parseNum(nums[1]);
  const patch = parseNum(nums[2]);
  if (major === null || minor === null || patch === null) return null;
  return { major, minor, patch, pre, raw: text };
}

interface Part {
  major: bigint | null;
  minor: bigint | null;
  patch: bigint | null;
  pre: string[] | null;
}

// Partial version: optional leading 'v', parts may be missing or x/X/*.
function parsePartial(text: string): Part | null {
  const s = text.startsWith('v') ? text.slice(1) : text;
  const sp = splitVer(s);
  const parts = sp.core.split('.');
  if (parts.length > 3) return null;
  const vals: (bigint | null)[] = [null, null, null];
  for (let i = 0; i < parts.length; i++) {
    const p = parts[i];
    if (p === 'x' || p === 'X' || p === '*') break; // the rest count as missing
    const n = parseNum(p);
    if (n === null) return null;
    vals[i] = n;
  }
  const major = vals[0];
  const minor = vals[1];
  const patch = vals[2];
  const full = major !== null && minor !== null && patch !== null;
  let pre: string[] | null = null;
  if (sp.pre !== null) {
    if (!full) return null;
    pre = parsePre(sp.pre);
    if (pre === null) return null;
  }
  if (sp.build !== null && (!full || !validBuild(sp.build))) return null;
  return { major, minor, patch, pre };
}

// Order ignoring build.
function cmpPre(a: string[], b: string[]): number {
  const n = Math.min(a.length, b.length);
  for (let i = 0; i < n; i++) {
    const x = a[i];
    const y = b[i];
    if (x === y) continue;
    const xn = DIGITS_RE.test(x);
    const yn = DIGITS_RE.test(y);
    if (xn && yn) {
      if (x.length !== y.length) return x.length < y.length ? -1 : 1;
      return x < y ? -1 : 1;
    }
    if (xn) return -1;
    if (yn) return 1;
    return x < y ? -1 : 1;
  }
  if (a.length === b.length) return 0;
  return a.length < b.length ? -1 : 1;
}

function cmpVer(a: Ver, b: Ver): number {
  if (a.major !== b.major) return a.major < b.major ? -1 : 1;
  if (a.minor !== b.minor) return a.minor < b.minor ? -1 : 1;
  if (a.patch !== b.patch) return a.patch < b.patch ? -1 : 1;
  if (a.pre === null && b.pre === null) return 0;
  if (a.pre === null) return 1;
  if (b.pre === null) return -1;
  return cmpPre(a.pre, b.pre);
}

// ============================================================
// Ranges
// ============================================================

type Op = 'ge' | 'gt' | 'lt' | 'le' | 'eq';
type Con = { op: 'never' } | { op: Op; v: Ver; marker: Ver | null };
// marker: the version as written, when it was written in full with a pre-release
type Alt = Con[];
type Rng = Alt[];

function mkVer(major: bigint, minor: bigint, patch: bigint, pre: string[] | null): Ver {
  return { major, minor, patch, pre, raw: '' };
}

function con(op: Op, v: Ver, marker: Ver | null = null): Con {
  return { op, v, marker };
}

// First version after all versions with the given major (and minor, if present).
function nextUp(major: bigint, minor: bigint | null): Ver {
  if (minor === null) return mkVer(major + 1n, 0n, 0n, ['0']);
  return mkVer(major, minor + 1n, 0n, ['0']);
}

function caretUp(major: bigint, minor: bigint | null, patch: bigint | null): Ver {
  if (major > 0n) return mkVer(major + 1n, 0n, 0n, ['0']);
  if (minor === null) return mkVer(1n, 0n, 0n, ['0']);
  if (minor > 0n) return mkVer(0n, minor + 1n, 0n, ['0']);
  if (patch === null) return mkVer(0n, 1n, 0n, ['0']);
  return mkVer(0n, 0n, patch + 1n, ['0']);
}

function condsFor(op: string, p: Part): Con[] {
  if (p.major === null) {
    return op === '<' || op === '>' ? [{ op: 'never' }] : [];
  }
  const M = p.major;
  const full = p.minor !== null && p.patch !== null;
  const lo = mkVer(M, p.minor ?? 0n, p.patch ?? 0n, p.pre);
  const marker = p.pre !== null ? lo : null;
  const up = nextUp(M, p.minor);
  switch (op) {
    case '':
    case '=':
      return full ? [con('eq', lo, marker)] : [con('ge', lo), con('lt', up)];
    case '>=':
      return [con('ge', lo, marker)];
    case '>':
      return full ? [con('gt', lo, marker)] : [con('ge', up)];
    case '<':
      return full
        ? [con('lt', lo, marker)]
        : [con('lt', mkVer(M, lo.minor, 0n, ['0']))];
    case '<=':
      return full ? [con('le', lo, marker)] : [con('lt', up)];
    case '~':
      return [con('ge', lo, marker), con('lt', up)];
    case '^':
      return [con('ge', lo, marker), con('lt', caretUp(M, p.minor, p.patch))];
    default:
      return [];
  }
}

function hyphenConds(a: Part, b: Part): Con[] {
  const out: Con[] = [];
  if (a.major !== null) {
    const lo = mkVer(a.major, a.minor ?? 0n, a.patch ?? 0n, a.pre);
    out.push(con('ge', lo, a.pre !== null ? lo : null));
  }
  if (b.major !== null) {
    if (b.minor !== null && b.patch !== null) {
      const hi = mkVer(b.major, b.minor, b.patch, b.pre);
      out.push(con('le', hi, b.pre !== null ? hi : null));
    } else {
      out.push(con('lt', nextUp(b.major, b.minor)));
    }
  }
  return out;
}

function parseAlt(text: string): Alt | null {
  const toks = text.split(/\s+/).filter((t) => t !== '');
  const out: Con[] = [];
  let i = 0;
  while (i < toks.length) {
    const t = toks[i];
    if (i + 1 < toks.length && toks[i + 1] === '-') {
      if (i + 2 >= toks.length) return null;
      const a = parsePartial(t);
      const b = parsePartial(toks[i + 2]);
      if (a === null || b === null) return null;
      out.push(...hyphenConds(a, b));
      i += 3;
      continue;
    }
    const m = /^(<=|>=|<|>|=|~|\^)?(.*)$/.exec(t);
    const op = m?.[1] ?? '';
    let rest = m?.[2] ?? t;
    if (rest === '') {
      // operator on its own; the partial version is the next token
      if (i + 1 >= toks.length) return null;
      i++;
      rest = toks[i];
    }
    const p = parsePartial(rest);
    if (p === null) return null;
    out.push(...condsFor(op, p));
    i++;
  }
  return out;
}

function parseRange(text: string): Rng | null {
  const rng: Rng = [];
  for (const piece of text.split('||')) {
    const alt = parseAlt(piece);
    if (alt === null) return null;
    rng.push(alt);
  }
  return rng;
}

function checkCon(c: Con, v: Ver): boolean {
  if (c.op === 'never') return false;
  const r = cmpVer(v, c.v);
  switch (c.op) {
    case 'ge':
      return r >= 0;
    case 'gt':
      return r > 0;
    case 'lt':
      return r < 0;
    case 'le':
      return r <= 0;
    default:
      return r === 0;
  }
}

function fitsAlt(v: Ver, alt: Alt): boolean {
  for (const c of alt) {
    if (!checkCon(c, v)) return false;
  }
  if (v.pre === null) return true;
  return alt.some(
    (c) =>
      c.op !== 'never' &&
      c.marker !== null &&
      c.marker.major === v.major &&
      c.marker.minor === v.minor &&
      c.marker.patch === v.patch,
  );
}

function fitsRng(v: Ver, rng: Rng): boolean {
  return rng.some((alt) => fitsAlt(v, alt));
}

// ============================================================
// Package store
// ============================================================

interface Dep {
  name: string;
  rng: Rng;
}

interface Entry {
  v: Ver;
  raw: string;
  idx: number;
  deps: Dep[];
}

const store = new Map<string, Entry[]>();
let addCounter = 0;

// Highest version first; among equal ones the one added last first.
function prefOrder(a: Entry, b: Entry): number {
  const c = cmpVer(b.v, a.v);
  if (c !== 0) return c;
  return b.idx - a.idx;
}

function candidates(name: string): Entry[] {
  return (store.get(name) ?? []).slice().sort(prefOrder);
}

// ============================================================
// SOLVE
// ============================================================

type Dom = Map<string, Entry[]>;

function supported(d: Dep, dom: Dom): boolean {
  const list = dom.get(d.name) ?? candidates(d.name);
  return list.some((e) => fitsRng(e.v, d.rng));
}

// Removes versions that cannot be part of any solution (sound pruning only).
function propagate(chosen: Map<string, Entry>, ranges: Map<string, Rng[]>): Dom | null {
  const dom: Dom = new Map();
  for (const [name, rngs] of ranges) {
    const fixed = chosen.get(name);
    const base = fixed !== undefined ? [fixed] : candidates(name);
    const list = base.filter((e) => rngs.every((r) => fitsRng(e.v, r)));
    if (list.length === 0) return null;
    dom.set(name, list);
  }
  let changed = true;
  while (changed) {
    changed = false;
    for (const [name, list] of dom) {
      const next = list.filter((e) => e.deps.every((d) => supported(d, dom)));
      if (next.length !== list.length) {
        if (next.length === 0) return null;
        dom.set(name, next);
        changed = true;
      }
    }
  }
  return dom;
}

// Packages that the pending packages can reach through dependencies (any version).
// Decided packages outside this set can never receive new ranges, so they do not matter.
function reachable(names: string[]): Set<string> {
  const seen = new Set(names);
  const stack = [...names];
  while (stack.length > 0) {
    const n = stack.pop() as string;
    for (const e of store.get(n) ?? []) {
      for (const d of e.deps) {
        if (!seen.has(d.name)) {
          seen.add(d.name);
          stack.push(d.name);
        }
      }
    }
  }
  return seen;
}

const rngIds = new Map<Rng, number>();
function rngId(r: Rng): number {
  let id = rngIds.get(r);
  if (id === undefined) {
    id = rngIds.size;
    rngIds.set(r, id);
  }
  return id;
}

// Failing states, keyed by everything that can influence the rest of the search.
const failed = new Set<string>();

function stateKey(
  chosen: Map<string, Entry>,
  ranges: Map<string, Rng[]>,
  pending: string[],
): string {
  const parts: string[] = [];
  for (const n of [...reachable(pending)].sort()) {
    const fixed = chosen.get(n);
    if (fixed !== undefined) {
      parts.push(`D${n}:${fixed.idx}`);
    } else {
      const ids = (ranges.get(n) ?? []).map(rngId).sort((x, y) => x - y);
      parts.push(`P${n}:${ids.join(',')}`);
    }
  }
  return parts.join('|');
}

function search(
  chosen: Map<string, Entry>,
  ranges: Map<string, Rng[]>,
): Map<string, Entry> | null {
  const pending = [...ranges.keys()].filter((n) => !chosen.has(n)).sort();
  if (pending.length === 0) {
    // Everything is decided: the newest ranges must still hold for the chosen versions.
    return propagate(chosen, ranges) === null ? null : chosen;
  }
  const key = stateKey(chosen, ranges, pending);
  if (failed.has(key)) return null;
  const dom = propagate(chosen, ranges);
  if (dom !== null) {
    const name = pending[0];
    for (const e of dom.get(name) ?? []) {
      const nc = new Map(chosen);
      nc.set(name, e);
      const nr = new Map(ranges);
      for (const d of e.deps) {
        nr.set(d.name, [...(nr.get(d.name) ?? []), d.rng]);
      }
      const res = search(nc, nr);
      if (res !== null) return res;
    }
  }
  failed.add(key);
  return null;
}

// ============================================================
// Commands
// ============================================================

const out: string[] = [];

function bad(): void {
  out.push('BAD');
}

function cmdAdd(line: string): void {
  const m = /^ADD\s+(\S+)\s+(\S+)\s*(.*)$/.exec(line);
  if (m === null) {
    bad();
    return;
  }
  const name = m[1];
  const v = parseFull(m[2]);
  if (v === null) {
    bad();
    return;
  }
  const deps: Dep[] = [];
  const depStr = m[3].trim();
  if (depStr !== '') {
    for (const piece of depStr.split(';')) {
      const item = piece.trim();
      if (item === '') {
        bad();
        return;
      }
      const dname = item.split(/\s+/)[0];
      const rng = parseRange(item.slice(dname.length).trim());
      if (rng === null) {
        bad();
        return;
      }
      deps.push({ name: dname, rng });
    }
  }
  const list = store.get(name) ?? [];
  list.push({ v, raw: m[2], idx: addCounter++, deps });
  store.set(name, list);
}

function cmdCmp(args: string[]): void {
  if (args.length !== 2) {
    bad();
    return;
  }
  const a = parseFull(args[0]);
  const b = parseFull(args[1]);
  if (a === null || b === null) {
    bad();
    return;
  }
  out.push(String(cmpVer(a, b)));
}

function cmdSort(args: string[]): void {
  const vs: Ver[] = [];
  for (const a of args) {
    const v = parseFull(a);
    if (v === null) {
      bad();
      return;
    }
    vs.push(v);
  }
  vs.sort(cmpVer); // stable
  out.push(vs.map((v) => v.raw).join(' '));
}

function cmdFit(text: string): void {
  const idx = text.indexOf(':');
  if (idx < 0) {
    bad();
    return;
  }
  const rng = parseRange(text.slice(0, idx).trim());
  if (rng === null) {
    bad();
    return;
  }
  const vs: Ver[] = [];
  for (const tok of text.slice(idx + 1).trim().split(/\s+/)) {
    if (tok === '') continue;
    const v = parseFull(tok);
    if (v === null) {
      bad();
      return;
    }
    vs.push(v);
  }
  const fits = vs.filter((v) => fitsRng(v, rng)).map((v) => v.raw);
  out.push(fits.length > 0 ? fits.join(' ') : '-');
}

function cmdBest(text: string): void {
  const m = /^(\S+)(?:\s+(.*))?$/.exec(text.trim());
  if (m === null) {
    bad();
    return;
  }
  const rng = parseRange((m[2] ?? '').trim());
  if (rng === null) {
    bad();
    return;
  }
  const hit = candidates(m[1]).find((e) => fitsRng(e.v, rng));
  out.push(hit !== undefined ? hit.raw : '-');
}

function cmdSolve(text: string): void {
  const rest = text.trim();
  const ranges = new Map<string, Rng[]>();
  if (rest !== '') {
    for (const piece of rest.split(';')) {
      const item = piece.trim();
      if (item === '') {
        bad();
        return;
      }
      const name = item.split(/\s+/)[0];
      const rng = parseRange(item.slice(name.length).trim());
      if (rng === null) {
        bad();
        return;
      }
      const list = ranges.get(name) ?? [];
      list.push(rng);
      ranges.set(name, list);
    }
  }
  failed.clear(); // ADD lines may have changed the packages since the last SOLVE
  const res = search(new Map(), ranges);
  if (res === null) {
    out.push('NONE');
    return;
  }
  out.push(
    [...res.keys()]
      .sort()
      .map((n) => `${n} ${res.get(n)?.raw ?? ''}`)
      .join(', '),
  );
}

// ============================================================
// Main
// ============================================================

const input = readFileSync(0, 'utf8');
for (const rawLine of input.split('\n')) {
  const line = rawLine.trim();
  if (line === '') continue;
  const words = line.split(/\s+/);
  const cmd = words[0];
  switch (cmd) {
    case 'ADD':
      cmdAdd(line);
      break;
    case 'CMP':
      cmdCmp(words.slice(1));
      break;
    case 'SORT':
      cmdSort(words.slice(1));
      break;
    case 'FIT':
      cmdFit(line.slice(3));
      break;
    case 'BEST':
      cmdBest(line.slice(4));
      break;
    case 'SOLVE':
      cmdSolve(line.slice(5));
      break;
    default:
      bad();
  }
}
process.stdout.write(out.map((l) => l + '\n').join(''));
