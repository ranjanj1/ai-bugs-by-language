import * as fs from "node:fs";

// ---------------------------------------------------------------------------
// Types
// ---------------------------------------------------------------------------

interface Version {
  major: bigint;
  minor: bigint;
  patch: bigint;
  pre: string[]; // empty when there is no prerelease
}

// A partial version as written in a range. null = missing or wildcard.
interface Part {
  major: bigint | null;
  minor: bigint | null;
  patch: bigint | null;
  pre: string[];
}

interface Cond {
  test: (v: Version) => boolean;
  // "M.m.p" of the versions written in this condition that carry a prerelease
  keys: string[];
}

// A range: alternatives (||), each alternative is a list of conditions (AND).
type Range = Cond[][];

interface Entry {
  version: Version;
  text: string;
  deps: Array<{ name: string; range: Range }>;
}

interface Dep {
  target: number; // package id
  fit: number; // bitmask over the entries of the target package
}

interface State {
  dom: number[]; // per package id: bitmask of entries still possible
  needed: boolean[];
}

// ---------------------------------------------------------------------------
// Constants and state
// ---------------------------------------------------------------------------

const NUM_RE = /^(0|[1-9][0-9]{0,29})$/;
const IDENT_RE = /^[0-9A-Za-z-]+$/;
const DIGITS_RE = /^[0-9]+$/;
const ZPRE: string[] = ["0"];
const OPS: string[] = ["<=", ">=", "<", ">", "=", "~", "^"];
const ALWAYS = (_v: Version): boolean => true;
const NEVER = (_v: Version): boolean => false;

const pkgs = new Map<string, Entry[]>();

// ---------------------------------------------------------------------------
// Parsing helpers
// ---------------------------------------------------------------------------

function splitFirst(s: string): [string, string] {
  const t = s.trim();
  const m = /\s/.exec(t);
  if (m === null) return [t, ""];
  return [t.slice(0, m.index), t.slice(m.index).trim()];
}

function tokens(s: string): string[] {
  const t = s.trim();
  return t === "" ? [] : t.split(/\s+/);
}

function parsePreList(s: string): string[] | null {
  const parts = s.split(".");
  for (const p of parts) {
    if (!IDENT_RE.test(p)) return null;
    if (DIGITS_RE.test(p) && p.length > 1 && p[0] === "0") return null;
  }
  return parts;
}

function isBuildList(s: string): boolean {
  for (const p of s.split(".")) {
    if (!IDENT_RE.test(p)) return false;
  }
  return true;
}

// Parses a partial version (optional leading "v", wildcards allowed).
function parsePart(input: string): Part | null {
  let s = input;
  if (s.startsWith("v")) s = s.slice(1);
  let head = s;
  let hasBuild = false;
  let hasPre = false;
  const plus = s.indexOf("+");
  if (plus >= 0) {
    if (!isBuildList(s.slice(plus + 1))) return null;
    hasBuild = true;
    head = s.slice(0, plus);
  }
  let core = head;
  let pre: string[] = [];
  const dash = head.indexOf("-");
  if (dash >= 0) {
    const pl = parsePreList(head.slice(dash + 1));
    if (pl === null) return null;
    pre = pl;
    hasPre = true;
    core = head.slice(0, dash);
  }
  const parts = core.split(".");
  if (parts.length > 3) return null;
  const nums: Array<bigint | null> = [];
  let wild = false;
  for (const part of parts) {
    const isWild = part === "x" || part === "X" || part === "*";
    if (!isWild && !NUM_RE.test(part)) return null;
    if (wild || isWild) {
      wild = true;
      nums.push(null);
    } else {
      nums.push(BigInt(part));
    }
  }
  const major = nums[0] ?? null;
  const minor = nums[1] ?? null;
  const patch = nums[2] ?? null;
  if ((hasPre || hasBuild) && (major === null || minor === null || patch === null)) {
    return null;
  }
  return { major, minor, patch, pre };
}

// A full version as used in ADD, CMP, SORT, FIT lists and as ADD/range ends.
function parseFullVersion(s: string): Version | null {
  if (s.startsWith("v")) return null;
  const p = parsePart(s);
  if (p === null) return null;
  const { major, minor, patch } = p;
  if (major === null || minor === null || patch === null) return null;
  return { major, minor, patch, pre: p.pre };
}

// ---------------------------------------------------------------------------
// Ordering
// ---------------------------------------------------------------------------

function cmpBig(a: bigint, b: bigint): number {
  return a < b ? -1 : a > b ? 1 : 0;
}

function comparePre(a: string[], b: string[]): number {
  const n = Math.min(a.length, b.length);
  for (let i = 0; i < n; i++) {
    const x = a[i];
    const y = b[i];
    const xNum = DIGITS_RE.test(x);
    const yNum = DIGITS_RE.test(y);
    if (xNum && yNum) {
      if (x.length !== y.length) return x.length < y.length ? -1 : 1;
      if (x !== y) return x < y ? -1 : 1;
    } else if (xNum) {
      return -1;
    } else if (yNum) {
      return 1;
    } else if (x !== y) {
      return x < y ? -1 : 1;
    }
  }
  if (a.length === b.length) return 0;
  return a.length < b.length ? -1 : 1;
}

function compareVersions(a: Version, b: Version): number {
  let c = cmpBig(a.major, b.major);
  if (c !== 0) return c;
  c = cmpBig(a.minor, b.minor);
  if (c !== 0) return c;
  c = cmpBig(a.patch, b.patch);
  if (c !== 0) return c;
  if (a.pre.length === 0) return b.pre.length === 0 ? 0 : 1;
  if (b.pre.length === 0) return -1;
  return comparePre(a.pre, b.pre);
}

// ---------------------------------------------------------------------------
// Range conditions
// ---------------------------------------------------------------------------

function ver(major: bigint, minor: bigint, patch: bigint, pre: string[] = []): Version {
  return { major, minor, patch, pre };
}

function ge(x: Version): (v: Version) => boolean {
  return (v) => compareVersions(v, x) >= 0;
}

function gt(x: Version): (v: Version) => boolean {
  return (v) => compareVersions(v, x) > 0;
}

function lt(x: Version): (v: Version) => boolean {
  return (v) => compareVersions(v, x) < 0;
}

function le(x: Version): (v: Version) => boolean {
  return (v) => compareVersions(v, x) <= 0;
}

function eqv(x: Version): (v: Version) => boolean {
  return (v) => compareVersions(v, x) === 0;
}

function allOf(...fs: Array<(v: Version) => boolean>): (v: Version) => boolean {
  return (v) => {
    for (const f of fs) {
      if (!f(v)) return false;
    }
    return true;
  };
}

// Condition from an operator (may be "") and a partial version.
function makeCond(op: string, p: Part): Cond {
  const M = p.major;
  const m = p.minor;
  const pt = p.patch;
  const keys: string[] = [];
  if (p.pre.length > 0 && M !== null && m !== null && pt !== null) {
    keys.push(`${M}.${m}.${pt}`);
  }
  const cond = (test: (v: Version) => boolean): Cond => ({ test, keys });

  if (M === null) {
    // Missing major: everything, except > and < which hold for nothing.
    return cond(op === ">" || op === "<" ? NEVER : ALWAYS);
  }

  const full = m !== null && pt !== null;
  const lo = ver(M, m ?? 0n, pt ?? 0n, p.pre);
  const nextMajor = ver(M + 1n, 0n, 0n, ZPRE);
  const nextMinor = m === null ? nextMajor : ver(M, m + 1n, 0n, ZPRE);
  const startOfMajor = ver(M, 0n, 0n, []);
  const startOfMinor = ver(M, m ?? 0n, 0n, []);
  const base = m === null ? startOfMajor : startOfMinor;

  switch (op) {
    case "":
    case "=":
      return cond(full ? eqv(lo) : allOf(ge(base), lt(nextMinor)));
    case ">=":
      return cond(ge(lo));
    case ">":
      if (full) return cond(gt(lo));
      if (m === null) return cond(ge(ver(M + 1n, 0n, 0n, [])));
      return cond(ge(ver(M, m + 1n, 0n, [])));
    case "<":
      if (full) return cond(lt(lo));
      return cond(lt(ver(M, m ?? 0n, 0n, ZPRE)));
    case "<=":
      if (full) return cond(le(lo));
      return cond(lt(nextMinor));
    case "~":
      return cond(allOf(ge(full ? lo : base), lt(nextMinor)));
    case "^": {
      if (m !== null && pt !== null) {
        let upper: Version;
        if (M > 0n) upper = nextMajor;
        else if (m > 0n) upper = ver(0n, m + 1n, 0n, ZPRE);
        else upper = ver(0n, 0n, pt + 1n, ZPRE);
        return cond(allOf(ge(lo), lt(upper)));
      }
      if (m === null) return cond(allOf(ge(startOfMajor), lt(nextMajor)));
      const upperPartial = M > 0n ? nextMajor : ver(0n, m + 1n, 0n, ZPRE);
      return cond(allOf(ge(startOfMinor), lt(upperPartial)));
    }
    default:
      return cond(NEVER);
  }
}

// Hyphen range "a - b".
function makeHyphen(a: Part, b: Part): Cond {
  const tests: Array<(v: Version) => boolean> = [];
  const keys: string[] = [];

  const aM = a.major;
  const aMi = a.minor;
  const aP = a.patch;
  if (aM !== null) {
    tests.push(ge(ver(aM, aMi ?? 0n, aP ?? 0n, a.pre)));
    if (a.pre.length > 0 && aMi !== null && aP !== null) {
      keys.push(`${aM}.${aMi}.${aP}`);
    }
  }

  const bM = b.major;
  const bMi = b.minor;
  const bP = b.patch;
  if (bM !== null) {
    if (bMi === null) {
      tests.push(lt(ver(bM + 1n, 0n, 0n, ZPRE)));
    } else if (bP === null) {
      tests.push(lt(ver(bM, bMi + 1n, 0n, ZPRE)));
    } else {
      tests.push(le(ver(bM, bMi, bP, b.pre)));
    }
    if (b.pre.length > 0 && bMi !== null && bP !== null) {
      keys.push(`${bM}.${bMi}.${bP}`);
    }
  }
  return { test: allOf(...tests), keys };
}

// One alternative: conditions separated by spaces. Returns null if invalid.
function parseAlt(s: string): Cond[] | null {
  const toks = tokens(s);
  const conds: Cond[] = [];
  let i = 0;
  while (i < toks.length) {
    const tok = toks[i];
    if (OPS.includes(tok)) {
      if (i + 1 >= toks.length) return null;
      const p = parsePart(toks[i + 1]);
      if (p === null) return null;
      conds.push(makeCond(tok, p));
      i += 2;
      continue;
    }
    const op = OPS.find((o) => tok.startsWith(o)) ?? "";
    const p = parsePart(tok.slice(op.length));
    if (p === null) return null;
    if (op === "" && i + 1 < toks.length && toks[i + 1] === "-") {
      if (i + 2 >= toks.length) return null;
      const b = parsePart(toks[i + 2]);
      if (b === null) return null;
      conds.push(makeHyphen(p, b));
      i += 3;
      continue;
    }
    conds.push(makeCond(op, p));
    i += 1;
  }
  return conds;
}

function parseRange(s: string): Range | null {
  const result: Range = [];
  for (const alt of s.split("||")) {
    const conds = parseAlt(alt);
    if (conds === null) return null;
    result.push(conds);
  }
  return result;
}

function matchesRange(r: Range, v: Version): boolean {
  const key = v.pre.length > 0 ? `${v.major}.${v.minor}.${v.patch}` : "";
  for (const conds of r) {
    let ok = true;
    for (const c of conds) {
      if (!c.test(v)) {
        ok = false;
        break;
      }
    }
    if (!ok) continue;
    if (key === "") return true;
    for (const c of conds) {
      if (c.keys.includes(key)) return true;
    }
  }
  return false;
}

function fitMask(r: Range, es: Entry[]): number {
  let m = 0;
  for (let k = 0; k < es.length; k++) {
    if (matchesRange(r, es[k].version)) m |= 1 << k;
  }
  return m;
}

function popcount(x: number): number {
  let c = 0;
  let y = x;
  while (y !== 0) {
    y &= y - 1;
    c++;
  }
  return c;
}

// ---------------------------------------------------------------------------
// SOLVE
// ---------------------------------------------------------------------------

function solve(question: Array<{ name: string; range: Range }>): string {
  // Assign ids to package names (question names, then every reachable dep).
  const names: string[] = [];
  const idOf = new Map<string, number>();
  const getId = (name: string): number => {
    const known = idOf.get(name);
    if (known !== undefined) return known;
    const id = names.length;
    names.push(name);
    idOf.set(name, id);
    return id;
  };

  const qReqs: Dep[] = question.map((q) => ({
    target: getId(q.name),
    fit: fitMask(q.range, pkgs.get(q.name) ?? []),
  }));

  const entriesById: Entry[][] = [];
  const depsById: Dep[][][] = [];
  for (let i = 0; i < names.length; i++) {
    const es = pkgs.get(names[i]) ?? [];
    entriesById.push(es);
    depsById.push(
      es.map((e) =>
        e.deps.map((d) => ({
          target: getId(d.name),
          fit: fitMask(d.range, pkgs.get(d.name) ?? []),
        })),
      ),
    );
  }

  const N = names.length;
  const fullOf: number[] = entriesById.map((es) => (1 << es.length) - 1);
  // Preference order: highest version first; among equal, the one added last.
  const orderById: number[][] = entriesById.map((es) => {
    const idx = es.map((_, k) => k);
    idx.sort((a, b) => {
      const c = compareVersions(es[b].version, es[a].version);
      return c !== 0 ? c : b - a;
    });
    return idx;
  });

  // Computes the requirements implied by a partial choice and prunes the
  // candidate sets. Returns null if the choice is certainly infeasible.
  function propagate(choice: number[]): State | null {
    const reqMask: number[] = fullOf.slice();
    const needed: boolean[] = new Array<boolean>(N).fill(false);
    for (const q of qReqs) {
      needed[q.target] = true;
      reqMask[q.target] &= q.fit;
    }
    for (let i = 0; i < N; i++) {
      const c = choice[i];
      if (c < 0) continue;
      for (const d of depsById[i][c]) {
        needed[d.target] = true;
        reqMask[d.target] &= d.fit;
      }
    }
    const dom: number[] = new Array<number>(N);
    for (let i = 0; i < N; i++) {
      dom[i] = choice[i] >= 0 ? reqMask[i] & (1 << choice[i]) : reqMask[i];
    }
    // Support pruning: an entry stays only if each of its dependencies still
    // has some entry that fits.
    let changed = true;
    while (changed) {
      changed = false;
      for (let i = 0; i < N; i++) {
        if (!needed[i]) continue;
        const cur = dom[i];
        let next = cur;
        const depsOf = depsById[i];
        for (let e = 0; e < depsOf.length; e++) {
          if (((cur >> e) & 1) === 0) continue;
          for (const d of depsOf[e]) {
            if ((dom[d.target] & d.fit) === 0) {
              next &= ~(1 << e);
              break;
            }
          }
        }
        if (next !== cur) {
          dom[i] = next;
          changed = true;
        }
      }
    }
    for (let i = 0; i < N; i++) {
      if (needed[i] && dom[i] === 0) return null;
    }
    return { dom, needed };
  }

  // Memoized: is there a complete solution containing this choice?
  const memo = new Map<string, boolean>();

  function search(choice: number[]): boolean {
    const key = choice.join(",");
    const cached = memo.get(key);
    if (cached !== undefined) return cached;
    const res = searchUncached(choice);
    memo.set(key, res);
    return res;
  }

  function searchUncached(choice: number[]): boolean {
    const st = propagate(choice);
    if (st === null) return false;
    let best = -1;
    let bestCnt = 0;
    for (let i = 0; i < N; i++) {
      if (!st.needed[i] || choice[i] >= 0) continue;
      const cnt = popcount(st.dom[i]);
      if (best < 0 || cnt < bestCnt || (cnt === bestCnt && names[i] < names[best])) {
        best = i;
        bestCnt = cnt;
      }
    }
    if (best < 0) return true;
    const m = st.dom[best];
    for (let e = 0; e < entriesById[best].length; e++) {
      if (((m >> e) & 1) === 0) continue;
      const nc = choice.slice();
      nc[best] = e;
      if (search(nc)) return true;
    }
    return false;
  }

  // Greedy decision procedure from the task statement.
  const choice: number[] = new Array<number>(N).fill(-1);
  if (!search(choice)) return "NONE";
  for (;;) {
    const st = propagate(choice);
    if (st === null) return "NONE"; // not reachable: choice is always feasible
    let p = -1;
    for (let i = 0; i < N; i++) {
      if (!st.needed[i] || choice[i] >= 0) continue;
      if (p < 0 || names[i] < names[p]) p = i;
    }
    if (p < 0) break;
    let picked = -1;
    for (const e of orderById[p]) {
      if (((st.dom[p] >> e) & 1) === 0) continue;
      const nc = choice.slice();
      nc[p] = e;
      if (search(nc)) {
        picked = e;
        break;
      }
    }
    if (picked < 0) return "NONE"; // not reachable: a feasible candidate exists
    choice[p] = picked;
  }

  const decided: number[] = [];
  for (let i = 0; i < N; i++) {
    if (choice[i] >= 0) decided.push(i);
  }
  decided.sort((a, b) => (names[a] < names[b] ? -1 : names[a] > names[b] ? 1 : 0));
  return decided.map((i) => `${names[i]} ${entriesById[i][choice[i]].text}`).join(", ");
}

// ---------------------------------------------------------------------------
// Commands
// ---------------------------------------------------------------------------

function handleAdd(rest: string): string | null {
  const [name, r1] = splitFirst(rest);
  const [vtok, depStr] = splitFirst(r1);
  if (name === "" || vtok === "") return "BAD";
  const version = parseFullVersion(vtok);
  if (version === null) return "BAD";
  const deps: Array<{ name: string; range: Range }> = [];
  if (depStr !== "") {
    for (const item of depStr.split(";")) {
      const [dn, dr] = splitFirst(item);
      if (dn === "" || dr === "") return "BAD";
      const range = parseRange(dr);
      if (range === null) return "BAD";
      deps.push({ name: dn, range });
    }
  }
  let list = pkgs.get(name);
  if (list === undefined) {
    list = [];
    pkgs.set(name, list);
  }
  list.push({ version, text: vtok, deps });
  return null;
}

function cmdCmp(rest: string): string {
  const toks = tokens(rest);
  if (toks.length !== 2) return "BAD";
  const a = parseFullVersion(toks[0]);
  const b = parseFullVersion(toks[1]);
  if (a === null || b === null) return "BAD";
  return String(Math.sign(compareVersions(a, b)));
}

function cmdSort(rest: string): string {
  const items: Array<{ v: Version; t: string }> = [];
  for (const t of tokens(rest)) {
    const v = parseFullVersion(t);
    if (v === null) return "BAD";
    items.push({ v, t });
  }
  items.sort((a, b) => compareVersions(a.v, b.v));
  return items.map((x) => x.t).join(" ");
}

function cmdFit(rest: string): string {
  const colon = rest.indexOf(":");
  if (colon < 0) return "BAD";
  const range = parseRange(rest.slice(0, colon));
  if (range === null) return "BAD";
  const vs: Version[] = [];
  const texts: string[] = [];
  for (const t of tokens(rest.slice(colon + 1))) {
    const v = parseFullVersion(t);
    if (v === null) return "BAD";
    vs.push(v);
    texts.push(t);
  }
  const out: string[] = [];
  for (let i = 0; i < vs.length; i++) {
    if (matchesRange(range, vs[i])) out.push(texts[i]);
  }
  return out.length === 0 ? "-" : out.join(" ");
}

function cmdBest(rest: string): string {
  const [name, rs] = splitFirst(rest);
  if (name === "") return "BAD";
  const range = parseRange(rs);
  if (range === null) return "BAD";
  let best: Entry | null = null;
  for (const e of pkgs.get(name) ?? []) {
    if (!matchesRange(range, e.version)) continue;
    if (best === null || compareVersions(e.version, best.version) >= 0) {
      best = e;
    }
  }
  return best === null ? "-" : best.text;
}

function cmdSolve(rest: string): string {
  if (rest.trim() === "") return "";
  const question: Array<{ name: string; range: Range }> = [];
  for (const item of rest.split(";")) {
    const [name, rs] = splitFirst(item);
    if (name === "" || rs === "") return "BAD";
    const range = parseRange(rs);
    if (range === null) return "BAD";
    question.push({ name, range });
  }
  return solve(question);
}

// ---------------------------------------------------------------------------
// Main
// ---------------------------------------------------------------------------

function main(): void {
  const input = fs.readFileSync(0, "utf8");
  const out: string[] = [];
  for (const raw of input.split("\n")) {
    const line = raw.trim();
    if (line === "") continue;
    const [cmd, rest] = splitFirst(line);
    switch (cmd) {
      case "ADD": {
        const r = handleAdd(rest);
        if (r !== null) out.push(r);
        break;
      }
      case "CMP":
        out.push(cmdCmp(rest));
        break;
      case "SORT":
        out.push(cmdSort(rest));
        break;
      case "FIT":
        out.push(cmdFit(rest));
        break;
      case "BEST":
        out.push(cmdBest(rest));
        break;
      case "SOLVE":
        out.push(cmdSolve(rest));
        break;
      default:
        break;
    }
  }
  if (out.length > 0) {
    process.stdout.write(out.join("\n") + "\n");
  }
}

main();
