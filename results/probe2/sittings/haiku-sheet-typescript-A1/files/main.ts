import { Worker, isMainThread, parentPort, workerData } from 'node:worker_threads';

// ============================================================================
// Values
// ============================================================================

interface NumV { t: 'n'; v: bigint; }
interface StrV { t: 's'; v: string; }
interface BoolV { t: 'b'; v: boolean; }
interface EmptyV { t: 'z'; }
interface ErrV { t: 'e'; e: string; }
type Val = NumV | StrV | BoolV | EmptyV | ErrV;

const EMPTY: EmptyV = { t: 'z' };
const ZERO: NumV = { t: 'n', v: 0n };
const ONE: NumV = { t: 'n', v: 1n };
const MINUS_ONE: NumV = { t: 'n', v: -1n };
const TRUE_V: BoolV = { t: 'b', v: true };
const FALSE_V: BoolV = { t: 'b', v: false };
const EMPTY_STR: StrV = { t: 's', v: '' };
const E_NUM: ErrV = { t: 'e', e: '#NUM!' };
const E_VALUE: ErrV = { t: 'e', e: '#VALUE!' };
const E_DIV0: ErrV = { t: 'e', e: '#DIV/0!' };
const E_CYCLE: ErrV = { t: 'e', e: '#CYCLE!' };
const E_SYNTAX: ErrV = { t: 'e', e: '#SYNTAX!' };

const I64_MIN = -(2n ** 63n);
const I64_MAX = 2n ** 63n - 1n;

/** Wraps an integer as a value, or #NUM! if it does not fit in 64 bits. */
function num(x: bigint): NumV | ErrV {
  return x >= I64_MIN && x <= I64_MAX ? { t: 'n', v: x } : E_NUM;
}

/** Arithmetic conversion. */
function toNum(v: Val): NumV | ErrV {
  switch (v.t) {
    case 'n': return v;
    case 'b': return v.v ? ONE : ZERO;
    case 'z': return ZERO;
    case 's': return /^-?[0-9]+$/.test(v.v) ? num(BigInt(v.v)) : E_VALUE;
    default: return v;
  }
}

/** Text conversion (never called with an error). */
function toText(v: Val): string {
  switch (v.t) {
    case 'n': return v.v.toString();
    case 's': return v.v;
    case 'b': return v.v ? 'TRUE' : 'FALSE';
    default: return '';
  }
}

/** Truth-value conversion as used by IF, AND, OR, NOT. */
function truthOf(v: Val): BoolV | ErrV {
  switch (v.t) {
    case 'b': return v;
    case 'n': return v.v !== 0n ? TRUE_V : FALSE_V;
    case 'z': return FALSE_V;
    case 's': return E_VALUE;
    default: return v;
  }
}

function cmpCP(a: string, b: string): number {
  let i = 0;
  let j = 0;
  for (;;) {
    if (i >= a.length) return j >= b.length ? 0 : -1;
    if (j >= b.length) return 1;
    const ca = a.codePointAt(i) as number;
    const cb = b.codePointAt(j) as number;
    if (ca !== cb) return ca < cb ? -1 : 1;
    i += ca > 0xffff ? 2 : 1;
    j += cb > 0xffff ? 2 : 1;
  }
}

function rank(v: Val): number {
  return v.t === 'n' ? 0 : v.t === 's' ? 1 : 2;
}

function defaultOf(v: Val): Val {
  if (v.t === 'n') return ZERO;
  if (v.t === 's') return EMPTY_STR;
  return FALSE_V;
}

/** Three-way comparison of two non-error values. */
function cmpVals(a0: Val, b0: Val): number {
  if (a0.t === 'z' && b0.t === 'z') return 0;
  const a: Val = a0.t === 'z' ? defaultOf(b0) : a0;
  const b: Val = b0.t === 'z' ? defaultOf(a0) : b0;
  const ra = rank(a);
  const rb = rank(b);
  if (ra !== rb) return ra - rb;
  if (a.t === 'n' && b.t === 'n') return a.v < b.v ? -1 : a.v > b.v ? 1 : 0;
  if (a.t === 's' && b.t === 's') return cmpCP(a.v, b.v);
  if (a.t === 'b' && b.t === 'b') return (a.v ? 1 : 0) - (b.v ? 1 : 0);
  return 0;
}

// ============================================================================
// Tokens, AST, parser
// ============================================================================

type Tok =
  | { k: 'num'; s: string }
  | { k: 'str'; s: string }
  | { k: 'word'; s: string }
  | { k: 'op'; s: string };

interface RangeN { k: 'range'; r1: number; c1: number; r2: number; c2: number; }

type Node =
  | { k: 'lit'; v: Val }
  | { k: 'ref'; id: number }
  | RangeN
  | { k: 'paren'; e: Node }
  | { k: 'un'; op: string; e: Node }
  | { k: 'bin'; op: string; a: Node; b: Node }
  | { k: 'fn'; name: string; args: Node[] };

const CMP_OPS = new Set(['=', '<>', '<', '<=', '>', '>=']);
const AMP_OPS = new Set(['&']);
const SUM_OPS = new Set(['+', '-']);
const PROD_OPS = new Set(['*', '/', '%']);
const OP_CHARS = '=<>&+-*/%^(),:';
const CELL_RE = /^[A-Z]{1,2}[1-9][0-9]{0,2}$/;
const LETTERS_RE = /^[A-Za-z]+$/;
const RANGE_FNS = new Set(['SUM', 'MIN', 'MAX', 'COUNT', 'TEXTJOIN']);

interface FnSpec { min: number; max: number; }
const FNS = new Map<string, FnSpec>([
  ['SUM', { min: 1, max: Infinity }],
  ['MIN', { min: 1, max: Infinity }],
  ['MAX', { min: 1, max: Infinity }],
  ['COUNT', { min: 1, max: Infinity }],
  ['TEXTJOIN', { min: 2, max: Infinity }],
  ['IF', { min: 2, max: 3 }],
  ['IFERROR', { min: 2, max: 2 }],
  ['AND', { min: 1, max: Infinity }],
  ['OR', { min: 1, max: Infinity }],
  ['NOT', { min: 1, max: 1 }],
  ['ABS', { min: 1, max: 1 }],
  ['LEN', { min: 1, max: 1 }],
  ['UPPER', { min: 1, max: 1 }],
  ['MID', { min: 3, max: 3 }],
]);

function isDigit(c: string): boolean {
  return c >= '0' && c <= '9';
}

function isLetter(c: string): boolean {
  return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

/** Cell id = row * 1024 + column (column A = 1 ... ZZ = 702). */
function cellId(name: string): number {
  let i = 0;
  let col = 0;
  while (i < name.length && name[i] >= 'A' && name[i] <= 'Z') {
    col = col * 26 + (name.charCodeAt(i) - 64);
    i++;
  }
  const row = parseInt(name.slice(i), 10);
  return row * 1024 + col;
}

function cellName(id: number): string {
  const row = Math.floor(id / 1024);
  let col = id % 1024;
  let s = '';
  while (col > 0) {
    const m = (col - 1) % 26;
    s = String.fromCharCode(65 + m) + s;
    col = Math.floor((col - 1) / 26);
  }
  return s + String(row);
}

function rangeNode(a: number, b: number): RangeN {
  const ra = Math.floor(a / 1024);
  const ca = a % 1024;
  const rb = Math.floor(b / 1024);
  const cb = b % 1024;
  return {
    k: 'range',
    r1: Math.min(ra, rb),
    c1: Math.min(ca, cb),
    r2: Math.max(ra, rb),
    c2: Math.max(ca, cb),
  };
}

/** Returns null when the source is not a valid formula body. */
function lex(src: string): Tok[] | null {
  const toks: Tok[] = [];
  const n = src.length;
  let i = 0;
  while (i < n) {
    const ch = src[i];
    if (ch === ' ') {
      i++;
    } else if (isDigit(ch)) {
      let j = i + 1;
      while (j < n && isDigit(src[j])) j++;
      toks.push({ k: 'num', s: src.slice(i, j) });
      i = j;
    } else if (isLetter(ch)) {
      let j = i + 1;
      while (j < n && (isLetter(src[j]) || isDigit(src[j]))) j++;
      toks.push({ k: 'word', s: src.slice(i, j) });
      i = j;
    } else if (ch === '"') {
      let j = i + 1;
      let out = '';
      let closed = false;
      while (j < n) {
        if (src[j] === '"') {
          if (j + 1 < n && src[j + 1] === '"') {
            out += '"';
            j += 2;
          } else {
            closed = true;
            j++;
            break;
          }
        } else {
          out += src[j];
          j++;
        }
      }
      if (!closed) return null;
      toks.push({ k: 'str', s: out });
      i = j;
    } else {
      const two = src.slice(i, i + 2);
      if (two === '<>' || two === '<=' || two === '>=') {
        toks.push({ k: 'op', s: two });
        i += 2;
      } else if (OP_CHARS.includes(ch)) {
        toks.push({ k: 'op', s: ch });
        i++;
      } else {
        return null;
      }
    }
  }
  return toks;
}

class ParseFail extends Error {}

class Parser {
  pos = 0;

  constructor(private readonly toks: Tok[]) {}

  private isOp(s: string): boolean {
    const t = this.toks[this.pos];
    return t !== undefined && t.k === 'op' && t.s === s;
  }

  private leftAssoc(ops: Set<string>, sub: () => Node): Node {
    let left = sub();
    for (;;) {
      const t = this.toks[this.pos];
      if (t === undefined || t.k !== 'op' || !ops.has(t.s)) return left;
      this.pos++;
      const right = sub();
      left = { k: 'bin', op: t.s, a: left, b: right };
    }
  }

  parseComparison(): Node {
    return this.leftAssoc(CMP_OPS, () => this.parseJoin());
  }

  parseJoin(): Node {
    return this.leftAssoc(AMP_OPS, () => this.parseSum());
  }

  parseSum(): Node {
    return this.leftAssoc(SUM_OPS, () => this.parseProduct());
  }

  parseProduct(): Node {
    return this.leftAssoc(PROD_OPS, () => this.parseSign());
  }

  /** Unary sign (may repeat); also used for the right operand of ^. */
  parseSign(): Node {
    const t = this.toks[this.pos];
    if (t !== undefined && t.k === 'op' && (t.s === '-' || t.s === '+')) {
      this.pos++;
      return { k: 'un', op: t.s, e: this.parseSign() };
    }
    return this.parsePower();
  }

  parsePower(): Node {
    const base = this.parsePrimary();
    if (this.isOp('^')) {
      this.pos++;
      return { k: 'bin', op: '^', a: base, b: this.parseSign() };
    }
    return base;
  }

  parsePrimary(): Node {
    const t = this.toks[this.pos];
    if (t === undefined) throw new ParseFail();
    if (t.k === 'num') {
      this.pos++;
      return { k: 'lit', v: num(BigInt(t.s)) };
    }
    if (t.k === 'str') {
      this.pos++;
      return { k: 'lit', v: { t: 's', v: t.s } };
    }
    if (t.k === 'word') {
      this.pos++;
      return this.parseWord(t.s);
    }
    if (t.k === 'op' && t.s === '(') {
      this.pos++;
      const e = this.parseComparison();
      if (!this.isOp(')')) throw new ParseFail();
      this.pos++;
      return { k: 'paren', e };
    }
    throw new ParseFail();
  }

  private parseWord(s: string): Node {
    if (this.isOp('(')) {
      const name = s.toUpperCase();
      const spec = FNS.get(name);
      if (spec === undefined) throw new ParseFail();
      this.pos++;
      const args: Node[] = [];
      if (this.isOp(')')) {
        this.pos++;
      } else {
        for (;;) {
          args.push(this.parseComparison());
          if (this.isOp(',')) {
            this.pos++;
            continue;
          }
          if (this.isOp(')')) {
            this.pos++;
            break;
          }
          throw new ParseFail();
        }
      }
      if (args.length < spec.min || args.length > spec.max) throw new ParseFail();
      return { k: 'fn', name, args };
    }
    if (LETTERS_RE.test(s)) {
      const u = s.toUpperCase();
      if (u === 'TRUE') return { k: 'lit', v: TRUE_V };
      if (u === 'FALSE') return { k: 'lit', v: FALSE_V };
      throw new ParseFail();
    }
    if (CELL_RE.test(s)) {
      const id = cellId(s);
      if (this.isOp(':')) {
        this.pos++;
        const t = this.toks[this.pos];
        if (t === undefined || t.k !== 'word' || !CELL_RE.test(t.s)) throw new ParseFail();
        this.pos++;
        return rangeNode(id, cellId(t.s));
      }
      return { k: 'ref', id };
    }
    throw new ParseFail();
  }
}

/** Ranges may appear only as direct arguments of the range-accepting functions. */
function rangesOk(n: Node): boolean {
  switch (n.k) {
    case 'range': return false;
    case 'lit': return true;
    case 'ref': return true;
    case 'paren': return rangesOk(n.e);
    case 'un': return rangesOk(n.e);
    case 'bin': return rangesOk(n.a) && rangesOk(n.b);
    case 'fn': {
      for (let i = 0; i < n.args.length; i++) {
        const a = n.args[i];
        if (a.k === 'range') {
          if (!RANGE_FNS.has(n.name) || (n.name === 'TEXTJOIN' && i === 0)) return false;
        } else if (!rangesOk(a)) {
          return false;
        }
      }
      return true;
    }
    default: return false;
  }
}

/** Returns null for any syntax error (the formula's value is then #SYNTAX!). */
function parseFormula(src: string): Node | null {
  const toks = lex(src);
  if (toks === null || toks.length === 0) return null;
  const p = new Parser(toks);
  try {
    const root = p.parseComparison();
    if (p.pos !== toks.length || !rangesOk(root)) return null;
    return root;
  } catch (e) {
    if (e instanceof ParseFail) return null;
    throw e;
  }
}

// ============================================================================
// Sheet state and evaluation
// ============================================================================

type Content = { k: 'v'; v: Val } | { k: 'f'; root: Node | null };

const SIZE = 1024 * 1000;
const contents: (Content | null)[] = new Array<Content | null>(SIZE).fill(null);
const memo: (Val | undefined)[] = new Array<Val | undefined>(SIZE).fill(undefined);
const memoGen = new Int32Array(SIZE);
const onStack = new Int32Array(SIZE).fill(-1);
const flagged = new Uint8Array(SIZE);
const evalStack: number[] = [];
/** Ids of non-empty cells, sorted (row-major). */
const nonEmpty: number[] = [];
/** Bumped on every SET; memoized values are valid only for the current generation. */
let gen = 1;

function lowerBound(arr: number[], x: number): number {
  let lo = 0;
  let hi = arr.length;
  while (lo < hi) {
    const mid = (lo + hi) >> 1;
    if (arr[mid] < x) lo = mid + 1;
    else hi = mid;
  }
  return lo;
}

/** Ids of non-empty cells inside the rectangle, row by row, then by column. */
function rangeIds(r: RangeN): number[] {
  const out: number[] = [];
  const hi = r.r2 * 1024 + 1023;
  for (let i = lowerBound(nonEmpty, r.r1 * 1024); i < nonEmpty.length; i++) {
    const k = nonEmpty[i];
    if (k > hi) break;
    const c = k & 1023;
    if (c >= r.c1 && c <= r.c2) out.push(k);
  }
  return out;
}

/** Value of a cell, evaluating its formula if needed (with cycle detection). */
function cellValue(id: number): Val {
  const c = contents[id];
  if (c === null) return EMPTY;
  if (c.k === 'v') return c.v;
  const root = c.root;
  if (root === null) return E_SYNTAX;
  if (memoGen[id] === gen) return memo[id] as Val;
  const at = onStack[id];
  if (at >= 0) {
    // Every cell from the cycle's entry point to the top of the stack lies on the cycle.
    for (let i = at; i < evalStack.length; i++) flagged[evalStack[i]] = 1;
    return E_CYCLE;
  }
  onStack[id] = evalStack.length;
  evalStack.push(id);
  let v: Val = evalNode(root);
  if (v.t === 'z') v = ZERO;
  evalStack.pop();
  onStack[id] = -1;
  if (flagged[id] !== 0) {
    flagged[id] = 0;
    v = E_CYCLE;
  }
  memo[id] = v;
  memoGen[id] = gen;
  return v;
}

function evalNode(n: Node): Val {
  switch (n.k) {
    case 'lit': return n.v;
    case 'ref': return cellValue(n.id);
    case 'range': return E_SYNTAX;
    case 'paren': return evalNode(n.e);
    case 'un': {
      const v = evalNode(n.e);
      if (v.t === 'e') return v;
      const x = toNum(v);
      if (x.t === 'e') return x;
      return n.op === '+' ? x : num(-x.v);
    }
    case 'bin': return evalBin(n.op, n.a, n.b);
    case 'fn': return evalFn(n.name, n.args);
    default: return E_SYNTAX;
  }
}

function evalBin(op: string, an: Node, bn: Node): Val {
  const a = evalNode(an);
  const b = evalNode(bn);
  if (a.t === 'e') return a;
  if (b.t === 'e') return b;
  if (op === '&') return { t: 's', v: toText(a) + toText(b) };
  if (CMP_OPS.has(op)) {
    const c = cmpVals(a, b);
    let r: boolean;
    if (op === '=') r = c === 0;
    else if (op === '<>') r = c !== 0;
    else if (op === '<') r = c < 0;
    else if (op === '<=') r = c <= 0;
    else if (op === '>') r = c > 0;
    else r = c >= 0;
    return r ? TRUE_V : FALSE_V;
  }
  const x = toNum(a);
  if (x.t === 'e') return x;
  const y = toNum(b);
  if (y.t === 'e') return y;
  return arith(op, x.v, y.v);
}

function arith(op: string, x: bigint, y: bigint): Val {
  switch (op) {
    case '+': return num(x + y);
    case '-': return num(x - y);
    case '*': return num(x * y);
    case '/': {
      if (y === 0n) return E_DIV0;
      let q = x / y;
      if (x % y !== 0n && (x < 0n) !== (y < 0n)) q -= 1n;
      return num(q);
    }
    case '%': {
      if (y === 0n) return E_DIV0;
      let r = x % y;
      if (r !== 0n && (r < 0n) !== (y < 0n)) r += y;
      return num(r);
    }
    default: return power(x, y);
  }
}

function power(x: bigint, y: bigint): Val {
  if (y < 0n) return E_NUM;
  if (y === 0n) return ONE;
  if (x === 0n) return ZERO;
  if (x === 1n) return ONE;
  if (x === -1n) return y % 2n === 0n ? ONE : MINUS_ONE;
  if (y >= 64n) return E_NUM;
  return num(x ** y);
}

function evalFn(name: string, args: Node[]): Val {
  switch (name) {
    case 'SUM':
    case 'MIN':
    case 'MAX':
    case 'COUNT':
      return aggregate(name, args);
    case 'TEXTJOIN':
      return textJoin(args);
    case 'IF':
      return ifFn(args);
    case 'IFERROR': {
      const x = evalNode(args[0]);
      if (x.t === 'e') return evalNode(args[1]);
      return x;
    }
    case 'AND':
      return andOr(true, args);
    case 'OR':
      return andOr(false, args);
    case 'NOT': {
      const t = truthOf(evalNode(args[0]));
      if (t.t === 'e') return t;
      return t.v ? FALSE_V : TRUE_V;
    }
    case 'ABS': {
      const v = evalNode(args[0]);
      if (v.t === 'e') return v;
      const x = toNum(v);
      if (x.t === 'e') return x;
      return num(x.v < 0n ? -x.v : x.v);
    }
    case 'LEN': {
      const v = evalNode(args[0]);
      if (v.t === 'e') return v;
      return num(BigInt(Array.from(toText(v)).length));
    }
    case 'UPPER': {
      const v = evalNode(args[0]);
      if (v.t === 'e') return v;
      return { t: 's', v: toText(v).replace(/[a-z]+/g, (m) => m.toUpperCase()) };
    }
    case 'MID':
      return midFn(args);
    default:
      return E_SYNTAX;
  }
}

interface AggState {
  err: ErrV | null;
  total: bigint;
  cnt: bigint;
  mn: bigint | null;
  mx: bigint | null;
}

function aggAdd(st: AggState, v: Val, cellish: boolean, isCount: boolean): void {
  if (v.t === 'e') {
    if (!isCount && st.err === null) st.err = v;
    return;
  }
  let x: bigint;
  if (cellish) {
    // A value from a range or a bare cell name: only numbers are used.
    if (v.t !== 'n') return;
    x = v.v;
  } else {
    const c = toNum(v);
    if (c.t === 'e') {
      if (!isCount && st.err === null) st.err = c;
      return;
    }
    x = c.v;
  }
  st.total += x;
  st.cnt += 1n;
  if (st.mn === null || x < st.mn) st.mn = x;
  if (st.mx === null || x > st.mx) st.mx = x;
}

function aggregate(name: string, args: Node[]): Val {
  const st: AggState = { err: null, total: 0n, cnt: 0n, mn: null, mx: null };
  const isCount = name === 'COUNT';
  for (const a of args) {
    if (a.k === 'range') {
      for (const id of rangeIds(a)) aggAdd(st, cellValue(id), true, isCount);
    } else if (a.k === 'ref') {
      aggAdd(st, cellValue(a.id), true, isCount);
    } else {
      aggAdd(st, evalNode(a), false, isCount);
    }
  }
  if (st.err !== null) return st.err;
  if (name === 'SUM') return num(st.total);
  if (name === 'COUNT') return num(st.cnt);
  if (name === 'MIN') return num(st.mn ?? 0n);
  return num(st.mx ?? 0n);
}

interface TjState {
  err: ErrV | null;
  pieces: string[];
}

function tjAdd(st: TjState, v: Val): void {
  if (v.t === 'e') {
    if (st.err === null) st.err = v;
    return;
  }
  if (v.t === 'z') return;
  st.pieces.push(toText(v));
}

function textJoin(args: Node[]): Val {
  const st: TjState = { err: null, pieces: [] };
  const sepV = evalNode(args[0]);
  let sep = '';
  if (sepV.t === 'e') st.err = sepV;
  else sep = toText(sepV);
  for (let i = 1; i < args.length; i++) {
    const a = args[i];
    if (a.k === 'range') {
      for (const id of rangeIds(a)) tjAdd(st, cellValue(id));
    } else {
      tjAdd(st, evalNode(a));
    }
  }
  if (st.err !== null) return st.err;
  const s: StrV = { t: 's', v: st.pieces.join(sep) };
  return s;
}

function ifFn(args: Node[]): Val {
  const c = evalNode(args[0]);
  if (c.t === 'e') return c;
  const t = truthOf(c);
  if (t.t === 'e') return t;
  if (t.v) return evalNode(args[1]);
  if (args.length === 3) return evalNode(args[2]);
  return FALSE_V;
}

function andOr(isAnd: boolean, args: Node[]): Val {
  for (const a of args) {
    const t = truthOf(evalNode(a));
    if (t.t === 'e') return t;
    if (isAnd && !t.v) return FALSE_V;
    if (!isAnd && t.v) return TRUE_V;
  }
  return isAnd ? TRUE_V : FALSE_V;
}

function midFn(args: Node[]): Val {
  const vs = args.map((a) => evalNode(a));
  for (const v of vs) {
    if (v.t === 'e') return v;
  }
  const text = toText(vs[0]);
  const st = toNum(vs[1]);
  if (st.t === 'e') return st;
  const ct = toNum(vs[2]);
  if (ct.t === 'e') return ct;
  if (st.v < 1n || ct.v < 0n) return E_VALUE;
  const cps = Array.from(text);
  const len = BigInt(cps.length);
  if (st.v > len) return EMPTY_STR;
  const from = Number(st.v) - 1;
  const cnt = ct.v > len ? cps.length : Number(ct.v);
  return { t: 's', v: cps.slice(from, from + cnt).join('') };
}

function showVal(v: Val): string {
  switch (v.t) {
    case 'n': return v.v.toString();
    case 's': return v.v;
    case 'b': return v.v ? 'TRUE' : 'FALSE';
    case 'e': return v.e;
    default: return '';
  }
}

function setCell(name: string, content: string): void {
  if (!CELL_RE.test(name)) return;
  const id = cellId(name);
  gen++;
  const existed = contents[id] !== null;
  if (content === '') {
    contents[id] = null;
    if (existed) nonEmpty.splice(lowerBound(nonEmpty, id), 1);
    return;
  }
  let c: Content;
  if (content[0] === '=') {
    c = { k: 'f', root: parseFormula(content.slice(1)) };
  } else if (/^-?[0-9]+$/.test(content)) {
    c = { k: 'v', v: num(BigInt(content)) };
  } else {
    c = { k: 'v', v: { t: 's', v: content } };
  }
  contents[id] = c;
  if (!existed) nonEmpty.splice(lowerBound(nonEmpty, id), 0, id);
}

function solve(input: string): string {
  const text = input.charCodeAt(0) === 0xfeff ? input.slice(1) : input;
  const out: string[] = [];
  for (const raw of text.split('\n')) {
    const line = raw.endsWith('\r') ? raw.slice(0, -1) : raw;
    if (line.length === 0) continue;
    const sp = line.indexOf(' ');
    const verb = sp < 0 ? line : line.slice(0, sp);
    const rest = sp < 0 ? '' : line.slice(sp + 1);
    if (verb === 'SET') {
      const sp2 = rest.indexOf(' ');
      const name = sp2 < 0 ? rest : rest.slice(0, sp2);
      const content = sp2 < 0 ? '' : rest.slice(sp2 + 1);
      setCell(name, content);
    } else if (verb === 'GET') {
      const name = rest.trim();
      if (CELL_RE.test(name)) out.push(showVal(cellValue(cellId(name))));
    } else if (verb === 'DUMP') {
      for (const id of nonEmpty) {
        out.push(cellName(id) + ': ' + showVal(cellValue(id)));
      }
    }
  }
  return out.length > 0 ? out.join('\n') + '\n' : '';
}

// ============================================================================
// Entry point. Evaluation recurses along reference chains (up to ~3000 deep),
// so it runs in a worker thread with a large stack. Main thread reads stdin.
// ============================================================================

function runAndPrint(input: string): void {
  let worker: Worker;
  try {
    worker = new Worker(__filename, {
      workerData: input,
      resourceLimits: { stackSizeMb: 256 },
    });
  } catch {
    process.stdout.write(solve(input));
    return;
  }
  worker.on('message', (out: string) => {
    process.stdout.write(out);
  });
  worker.on('error', (err: Error) => {
    process.stderr.write(String(err) + '\n');
    process.exitCode = 1;
  });
}

if (isMainThread) {
  const chunks: Buffer[] = [];
  process.stdin.on('data', (c: Buffer) => {
    chunks.push(c);
  });
  process.stdin.on('end', () => {
    runAndPrint(Buffer.concat(chunks).toString('utf8'));
  });
} else {
  parentPort?.postMessage(solve(String(workerData)));
}
