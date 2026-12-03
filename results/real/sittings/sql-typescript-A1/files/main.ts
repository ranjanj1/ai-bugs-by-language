import * as fs from 'node:fs';

// ===================== values and errors =====================

type Value = null | bigint | string;
type NN = bigint | string;

class SqlError extends Error {
  readonly kind: string;
  constructor(kind: string) {
    super(kind);
    this.kind = kind;
  }
}

function syn(): SqlError {
  return new SqlError('SYNTAX');
}

function nam(): SqlError {
  return new SqlError('NAME');
}

function val(): SqlError {
  return new SqlError('VALUE');
}

const MAX64 = 9223372036854775807n;
const MIN64 = -9223372036854775808n;
const TWO63 = 9223372036854775808n;

function checkRange(x: bigint): bigint {
  if (x > MAX64 || x < MIN64) throw val();
  return x;
}

function numLit(s: string): bigint {
  const n = BigInt(s);
  if (n > MAX64) throw syn();
  return n;
}

function toText(v: NN): string {
  return typeof v === 'bigint' ? v.toString() : v;
}

function boolVal(b: boolean | null): Value {
  if (b === null) return null;
  return b ? 1n : 0n;
}

function negBool(v: Value): Value {
  if (v === null) return null;
  return v === 0n ? 1n : 0n;
}

// Condition truth: number != 0 is true, 0 is false, NULL is unknown, text is an error.
function truth(v: Value): boolean | null {
  if (v === null) return null;
  if (typeof v === 'string') throw val();
  return v !== 0n;
}

// Compare two strings by code point.
function cmpStr(a: string, b: string): number {
  let i = 0;
  let j = 0;
  while (i < a.length && j < b.length) {
    const ca = a.codePointAt(i) as number;
    const cb = b.codePointAt(j) as number;
    if (ca !== cb) return ca < cb ? -1 : 1;
    i += ca > 0xffff ? 2 : 1;
    j += cb > 0xffff ? 2 : 1;
  }
  if (i < a.length) return 1;
  if (j < b.length) return -1;
  return 0;
}

// Compare two non-NULL values: numbers < texts; numbers numerically; texts by code point.
function cmpNN(a: NN, b: NN): number {
  if (typeof a === 'bigint') {
    if (typeof b === 'bigint') return a < b ? -1 : a > b ? 1 : 0;
    return -1;
  }
  if (typeof b === 'string') return cmpStr(a, b);
  return 1;
}

// Sort order: NULL first, then cmpNN.
function cmpSort(a: Value, b: Value): number {
  if (a === null) return b === null ? 0 : -1;
  if (b === null) return 1;
  return cmpNN(a, b);
}

function valKey(v: Value): string {
  if (v === null) return 'N';
  if (typeof v === 'bigint') return 'I' + v.toString() + ';';
  return 'S' + v.length + ':' + v;
}

function keyOf(vs: Value[]): string {
  return vs.map((v) => valKey(v)).join('|');
}

function showVal(v: Value): string {
  if (v === null) return 'NULL';
  if (typeof v === 'bigint') return v.toString();
  return v;
}

// ===================== tokens =====================

interface Tok {
  t: 'kw' | 'id' | 'num' | 'str' | 'sym' | 'eof';
  v: string;
}

const KEYWORDS = new Set<string>([
  'TABLE', 'INSERT', 'VALUES', 'SELECT', 'DISTINCT', 'FROM', 'WHERE', 'GROUP', 'BY',
  'HAVING', 'ORDER', 'LIMIT', 'OFFSET', 'AS', 'JOIN', 'LEFT', 'ON', 'AND', 'OR', 'NOT',
  'IS', 'NULL', 'IN', 'BETWEEN', 'LIKE', 'CASE', 'WHEN', 'THEN', 'ELSE', 'END', 'ASC',
  'DESC', 'COUNT', 'SUM', 'MIN', 'MAX', 'COALESCE', 'LENGTH', 'UPPER', 'ABS',
]);

const KNOWN_FN = new Set<string>(['COALESCE', 'LENGTH', 'UPPER', 'ABS']);

function isLetter(c: string): boolean {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

function isDigit(c: string): boolean {
  return c >= '0' && c <= '9';
}

function tokenize(s: string): Tok[] {
  const out: Tok[] = [];
  const n = s.length;
  let i = 0;
  while (i < n) {
    const c = s[i];
    if (c === ' ' || c === '\t' || c === '\r') {
      i++;
      continue;
    }
    if (c === "'") {
      let j = i + 1;
      let buf = '';
      for (;;) {
        if (j >= n) throw syn();
        const d = s[j];
        if (d === "'") {
          if (j + 1 < n && s[j + 1] === "'") {
            buf += "'";
            j += 2;
            continue;
          }
          j++;
          break;
        }
        buf += d;
        j++;
      }
      out.push({ t: 'str', v: buf });
      i = j;
      continue;
    }
    if (isDigit(c)) {
      let j = i;
      while (j < n && isDigit(s[j])) j++;
      out.push({ t: 'num', v: s.slice(i, j) });
      i = j;
      continue;
    }
    if (isLetter(c)) {
      let j = i;
      while (j < n && (isLetter(s[j]) || isDigit(s[j]) || s[j] === '_')) j++;
      const w = s.slice(i, j);
      const up = w.toUpperCase();
      if (KEYWORDS.has(up)) out.push({ t: 'kw', v: up });
      else out.push({ t: 'id', v: w });
      i = j;
      continue;
    }
    const two = s.slice(i, i + 2);
    if (two === '<=' || two === '>=' || two === '<>' || two === '||') {
      out.push({ t: 'sym', v: two });
      i += 2;
      continue;
    }
    if ('(),.*/%+-=<>'.includes(c)) {
      out.push({ t: 'sym', v: c });
      i++;
      continue;
    }
    throw syn();
  }
  out.push({ t: 'eof', v: '' });
  return out;
}

// ===================== AST =====================

type Expr =
  | { k: 'lit'; v: Value; canon: string }
  | { k: 'col'; q: string | null; name: string; canon: string; si: number; ci: number }
  | { k: 'neg'; e: Expr; canon: string }
  | { k: 'not'; e: Expr; canon: string }
  | { k: 'bin'; op: string; l: Expr; r: Expr; canon: string }
  | { k: 'isnull'; e: Expr; neg: boolean; canon: string }
  | { k: 'in'; e: Expr; list: Expr[]; neg: boolean; canon: string }
  | { k: 'between'; e: Expr; lo: Expr; hi: Expr; neg: boolean; canon: string }
  | { k: 'like'; e: Expr; p: Expr; neg: boolean; canon: string }
  | { k: 'case'; whens: { c: Expr; r: Expr }[]; els: Expr | null; canon: string }
  | { k: 'fn'; name: string; args: Expr[]; canon: string }
  | { k: 'agg'; name: string; star: boolean; distinct: boolean; arg: Expr | null; canon: string };

type AggExpr = Extract<Expr, { k: 'agg' }>;

function litCanon(v: Value): string {
  if (v === null) return 'NULL';
  if (typeof v === 'bigint') return v.toString();
  return "'" + v.split("'").join("''") + "'";
}

function mkLit(v: Value): Expr {
  return { k: 'lit', v, canon: litCanon(v) };
}

function mkCol(q: string | null, name: string): Expr {
  return { k: 'col', q, name, canon: q === null ? name : q + '.' + name, si: -1, ci: -1 };
}

function mkBin(op: string, l: Expr, r: Expr): Expr {
  return { k: 'bin', op, l, r, canon: '(' + l.canon + ' ' + op + ' ' + r.canon + ')' };
}

type Item = { star: true } | { star: false; e: Expr; as: string | null };

interface SourceAst {
  table: string;
  alias: string | null;
  left: boolean;
  on: Expr | null;
}

interface OrderKey {
  ord: bigint | null;
  e: Expr | null;
  desc: boolean;
}

interface SelectAst {
  distinct: boolean;
  items: Item[];
  sources: SourceAst[];
  where: Expr | null;
  groupBy: Expr[];
  having: Expr | null;
  orderBy: OrderKey[];
  limit: bigint | null;
  offset: bigint;
}

type Stmt =
  | { kind: 'table'; name: string; cols: string[] }
  | { kind: 'insert'; name: string; rows: Value[][] }
  | { kind: 'select'; ast: SelectAst };

// ===================== parser =====================

class Parser {
  private pos = 0;
  private aggOk = false;
  private inAgg = false;

  constructor(private readonly toks: Tok[]) {}

  private peek(o = 0): Tok {
    const i = this.pos + o;
    return i < this.toks.length ? this.toks[i] : this.toks[this.toks.length - 1];
  }

  private isKw(v: string, o = 0): boolean {
    const t = this.peek(o);
    return t.t === 'kw' && t.v === v;
  }

  private isSym(v: string, o = 0): boolean {
    const t = this.peek(o);
    return t.t === 'sym' && t.v === v;
  }

  private acceptKw(v: string): boolean {
    if (this.isKw(v)) {
      this.pos++;
      return true;
    }
    return false;
  }

  private acceptSym(v: string): boolean {
    if (this.isSym(v)) {
      this.pos++;
      return true;
    }
    return false;
  }

  private expectKw(v: string): void {
    if (!this.acceptKw(v)) throw syn();
  }

  private expectSym(v: string): void {
    if (!this.acceptSym(v)) throw syn();
  }

  private ident(): string {
    const t = this.peek();
    if (t.t !== 'id') throw syn();
    this.pos++;
    return t.v;
  }

  private numTok(): bigint {
    const t = this.peek();
    if (t.t !== 'num') throw syn();
    this.pos++;
    return numLit(t.v);
  }

  private expectEnd(): void {
    if (this.peek().t !== 'eof') throw syn();
  }

  private parseAlias(): string | null {
    if (this.acceptKw('AS')) return this.ident();
    return null;
  }

  parseStatement(): Stmt {
    if (this.acceptKw('TABLE')) {
      const name = this.ident();
      this.expectSym('(');
      const cols: string[] = [this.ident()];
      while (this.acceptSym(',')) cols.push(this.ident());
      this.expectSym(')');
      this.expectEnd();
      return { kind: 'table', name, cols };
    }
    if (this.acceptKw('INSERT')) {
      const name = this.ident();
      this.expectKw('VALUES');
      const rows: Value[][] = [];
      for (;;) {
        this.expectSym('(');
        const vals: Value[] = [this.parseLit()];
        while (this.acceptSym(',')) vals.push(this.parseLit());
        this.expectSym(')');
        rows.push(vals);
        if (!this.acceptSym(',')) break;
      }
      this.expectEnd();
      return { kind: 'insert', name, rows };
    }
    if (this.acceptKw('SELECT')) {
      return { kind: 'select', ast: this.parseSelect() };
    }
    throw syn();
  }

  private parseLit(): Value {
    const neg = this.acceptSym('-');
    const t = this.peek();
    if (t.t === 'num') {
      this.pos++;
      const n = BigInt(t.v);
      if (n > (neg ? TWO63 : MAX64)) throw syn();
      return neg ? -n : n;
    }
    if (neg) throw syn();
    if (t.t === 'str') {
      this.pos++;
      return t.v;
    }
    if (this.acceptKw('NULL')) return null;
    throw syn();
  }

  private parseSelect(): SelectAst {
    const distinct = this.acceptKw('DISTINCT');
    const items: Item[] = [];
    this.aggOk = true;
    this.inAgg = false;
    if (this.acceptSym('*')) {
      items.push({ star: true });
    } else {
      for (;;) {
        const e = this.parseCond();
        const as = this.parseAlias();
        items.push({ star: false, e, as });
        if (!this.acceptSym(',')) break;
      }
    }
    this.expectKw('FROM');

    this.aggOk = false;
    const sources: SourceAst[] = [];
    const firstTable = this.ident();
    sources.push({ table: firstTable, alias: this.parseAlias(), left: false, on: null });
    for (;;) {
      let left = false;
      if (this.isKw('LEFT')) {
        this.pos++;
        this.expectKw('JOIN');
        left = true;
      } else if (this.isKw('JOIN')) {
        this.pos++;
      } else {
        break;
      }
      const table = this.ident();
      const alias = this.parseAlias();
      this.expectKw('ON');
      const on = this.parseCond();
      sources.push({ table, alias, left, on });
    }

    let where: Expr | null = null;
    if (this.acceptKw('WHERE')) where = this.parseCond();

    const groupBy: Expr[] = [];
    if (this.acceptKw('GROUP')) {
      this.expectKw('BY');
      groupBy.push(this.parseCond());
      while (this.acceptSym(',')) groupBy.push(this.parseCond());
    }

    let having: Expr | null = null;
    if (this.acceptKw('HAVING')) {
      this.aggOk = true;
      having = this.parseCond();
    }

    this.aggOk = true;
    const orderBy: OrderKey[] = [];
    if (this.acceptKw('ORDER')) {
      this.expectKw('BY');
      orderBy.push(this.parseOrderKey());
      while (this.acceptSym(',')) orderBy.push(this.parseOrderKey());
    }

    let limit: bigint | null = null;
    let offset = 0n;
    if (this.acceptKw('LIMIT')) {
      limit = this.numTok();
      if (this.acceptKw('OFFSET')) offset = this.numTok();
    }
    this.expectEnd();
    return { distinct, items, sources, where, groupBy, having, orderBy, limit, offset };
  }

  private parseOrderKey(): OrderKey {
    const t = this.peek();
    const isOrd =
      t.t === 'num' &&
      (this.isSym(',', 1) || this.isKw('ASC', 1) || this.isKw('DESC', 1) || this.isKw('LIMIT', 1) || this.peek(1).t === 'eof');
    const key: OrderKey = { ord: null, e: null, desc: false };
    if (isOrd) {
      this.pos++;
      key.ord = numLit(t.v);
    } else {
      key.e = this.parseCond();
    }
    key.desc = this.acceptKw('DESC');
    if (!key.desc) this.acceptKw('ASC');
    return key;
  }

  // ---- expressions ----

  private parseCond(): Expr {
    return this.parseOr();
  }

  private parseOr(): Expr {
    let l = this.parseAnd();
    while (this.acceptKw('OR')) {
      const r = this.parseAnd();
      l = mkBin('OR', l, r);
    }
    return l;
  }

  private parseAnd(): Expr {
    let l = this.parseNot();
    while (this.acceptKw('AND')) {
      const r = this.parseNot();
      l = mkBin('AND', l, r);
    }
    return l;
  }

  private parseNot(): Expr {
    if (this.acceptKw('NOT')) {
      const e = this.parseNot();
      return { k: 'not', e, canon: '(NOT ' + e.canon + ')' };
    }
    return this.parseCmp();
  }

  private parseCmp(): Expr {
    const l = this.parseAdd();
    const t = this.peek();
    if (
      t.t === 'sym' &&
      (t.v === '=' || t.v === '<>' || t.v === '<' || t.v === '<=' || t.v === '>' || t.v === '>=')
    ) {
      this.pos++;
      const r = this.parseAdd();
      return mkBin(t.v, l, r);
    }
    if (this.acceptKw('IS')) {
      const isNeg = this.acceptKw('NOT');
      this.expectKw('NULL');
      return {
        k: 'isnull',
        e: l,
        neg: isNeg,
        canon: '(' + l.canon + (isNeg ? ' IS NOT NULL)' : ' IS NULL)'),
      };
    }
    let neg = false;
    if (this.isKw('NOT') && (this.isKw('IN', 1) || this.isKw('BETWEEN', 1) || this.isKw('LIKE', 1))) {
      this.pos++;
      neg = true;
    }
    if (this.acceptKw('IN')) {
      this.expectSym('(');
      const list: Expr[] = [this.parseCond()];
      while (this.acceptSym(',')) list.push(this.parseCond());
      this.expectSym(')');
      const canon = '(' + l.canon + (neg ? ' NOT IN (' : ' IN (') + list.map((x) => x.canon).join(', ') + '))';
      return { k: 'in', e: l, list, neg, canon };
    }
    if (this.acceptKw('BETWEEN')) {
      const lo = this.parseAdd();
      this.expectKw('AND');
      const hi = this.parseAdd();
      const canon = '(' + l.canon + (neg ? ' NOT' : '') + ' BETWEEN ' + lo.canon + ' AND ' + hi.canon + ')';
      return { k: 'between', e: l, lo, hi, neg, canon };
    }
    if (this.acceptKw('LIKE')) {
      const p = this.parseAdd();
      const canon = '(' + l.canon + (neg ? ' NOT' : '') + ' LIKE ' + p.canon + ')';
      return { k: 'like', e: l, p, neg, canon };
    }
    return l;
  }

  private parseAdd(): Expr {
    let l = this.parseMul();
    for (;;) {
      const t = this.peek();
      if (t.t === 'sym' && (t.v === '+' || t.v === '-' || t.v === '||')) {
        this.pos++;
        const r = this.parseMul();
        l = mkBin(t.v, l, r);
      } else {
        return l;
      }
    }
  }

  private parseMul(): Expr {
    let l = this.parseUnary();
    for (;;) {
      const t = this.peek();
      if (t.t === 'sym' && (t.v === '*' || t.v === '/' || t.v === '%')) {
        this.pos++;
        const r = this.parseUnary();
        l = mkBin(t.v, l, r);
      } else {
        return l;
      }
    }
  }

  private parseUnary(): Expr {
    if (this.isSym('-')) {
      const nt = this.peek(1);
      if (nt.t === 'num') {
        // A minus directly before a number literal is part of the literal.
        this.pos += 2;
        const n = BigInt(nt.v);
        if (n > TWO63) throw syn();
        return mkLit(-n);
      }
      this.pos++;
      const e = this.parseUnary();
      return { k: 'neg', e, canon: '(-' + e.canon + ')' };
    }
    return this.parsePrimary();
  }

  private parsePrimary(): Expr {
    const t = this.peek();
    if (t.t === 'num') {
      this.pos++;
      return mkLit(numLit(t.v));
    }
    if (t.t === 'str') {
      this.pos++;
      return mkLit(t.v);
    }
    if (t.t === 'kw') {
      switch (t.v) {
        case 'NULL':
          this.pos++;
          return mkLit(null);
        case 'CASE':
          return this.parseCase();
        case 'COALESCE':
        case 'LENGTH':
        case 'UPPER':
        case 'ABS':
          this.pos++;
          return this.parseFnCall(t.v);
        case 'COUNT':
        case 'SUM':
        case 'MIN':
        case 'MAX':
          this.pos++;
          return this.parseAgg(t.v);
        default:
          throw syn();
      }
    }
    if (t.t === 'sym' && t.v === '(') {
      this.pos++;
      const e = this.parseCond();
      this.expectSym(')');
      return e;
    }
    if (t.t === 'id') {
      this.pos++;
      if (this.acceptSym('.')) {
        const name = this.ident();
        return mkCol(t.v, name);
      }
      if (this.isSym('(')) return this.parseFnCall(t.v);
      return mkCol(null, t.v);
    }
    throw syn();
  }

  private parseCase(): Expr {
    this.pos++; // CASE
    const whens: { c: Expr; r: Expr }[] = [];
    while (this.acceptKw('WHEN')) {
      const c = this.parseCond();
      this.expectKw('THEN');
      const r = this.parseCond();
      whens.push({ c, r });
    }
    if (whens.length === 0) throw syn();
    let els: Expr | null = null;
    if (this.acceptKw('ELSE')) els = this.parseCond();
    this.expectKw('END');
    let canon = 'CASE';
    for (const w of whens) canon += ' WHEN ' + w.c.canon + ' THEN ' + w.r.canon;
    if (els !== null) canon += ' ELSE ' + els.canon;
    canon += ' END';
    return { k: 'case', whens, els, canon };
  }

  // Called after the function name has been consumed; the next token is '('.
  private parseFnCall(name: string): Expr {
    this.expectSym('(');
    const args: Expr[] = [];
    if (!this.isSym(')')) {
      args.push(this.parseCond());
      while (this.acceptSym(',')) args.push(this.parseCond());
    }
    this.expectSym(')');
    if (name === 'COALESCE') {
      if (args.length === 0) throw syn();
    } else if (name === 'LENGTH' || name === 'UPPER' || name === 'ABS') {
      if (args.length !== 1) throw syn();
    }
    const canon = name + '(' + args.map((a) => a.canon).join(', ') + ')';
    return { k: 'fn', name, args, canon };
  }

  // Called after the aggregate name has been consumed; the next token is '('.
  private parseAgg(name: string): Expr {
    if (!this.aggOk || this.inAgg) throw syn();
    this.expectSym('(');
    let star = false;
    let distinct = false;
    let arg: Expr | null = null;
    this.inAgg = true;
    if (this.isSym('*')) {
      if (name !== 'COUNT') throw syn();
      this.pos++;
      star = true;
    } else {
      if (this.acceptKw('DISTINCT')) {
        if (name !== 'COUNT') throw syn();
        distinct = true;
      }
      arg = this.parseCond();
    }
    this.inAgg = false;
    this.expectSym(')');
    let canon: string;
    if (star) {
      canon = 'COUNT(*)';
    } else {
      canon = name + '(' + (distinct ? 'DISTINCT ' : '') + (arg === null ? '' : arg.canon) + ')';
    }
    return { k: 'agg', name, star, distinct, arg, canon };
  }
}

// ===================== static helpers =====================

function children(e: Expr): Expr[] {
  switch (e.k) {
    case 'lit':
    case 'col':
      return [];
    case 'neg':
    case 'not':
      return [e.e];
    case 'bin':
      return [e.l, e.r];
    case 'isnull':
      return [e.e];
    case 'in':
      return [e.e, ...e.list];
    case 'between':
      return [e.e, e.lo, e.hi];
    case 'like':
      return [e.e, e.p];
    case 'case': {
      const out: Expr[] = [];
      for (const w of e.whens) out.push(w.c, w.r);
      if (e.els !== null) out.push(e.els);
      return out;
    }
    case 'fn':
      return e.args;
    case 'agg':
      return e.arg === null ? [] : [e.arg];
    default:
      return [];
  }
}

function hasAgg(e: Expr): boolean {
  if (e.k === 'agg') return true;
  for (const c of children(e)) {
    if (hasAgg(c)) return true;
  }
  return false;
}

interface SrcInfo {
  alias: string;
  cols: string[];
  rows: Value[][];
  left: boolean;
  on: Expr | null;
}

// Resolve column references to (source, column) positions; report NAME errors.
function resolve(e: Expr, scope: SrcInfo[]): void {
  if (e.k === 'col') {
    if (e.q !== null) {
      const q = e.q;
      let si = -1;
      for (let i = 0; i < scope.length; i++) {
        if (scope[i].alias === q) {
          si = i;
          break;
        }
      }
      if (si < 0) throw nam();
      const ci = scope[si].cols.indexOf(e.name);
      if (ci < 0) throw nam();
      e.si = si;
      e.ci = ci;
    } else {
      let cnt = 0;
      let fsi = -1;
      let fci = -1;
      for (let i = 0; i < scope.length; i++) {
        const ci = scope[i].cols.indexOf(e.name);
        if (ci >= 0) {
          cnt++;
          fsi = i;
          fci = ci;
        }
      }
      if (cnt !== 1) throw nam();
      e.si = fsi;
      e.ci = fci;
    }
    return;
  }
  if (e.k === 'fn' && !KNOWN_FN.has(e.name)) throw nam();
  for (const c of children(e)) resolve(c, scope);
}

// Outside aggregates, every column must be inside an expression written like a GROUP BY expression.
function checkGrouped(e: Expr, groupSet: Set<string>): void {
  if (groupSet.has(e.canon)) return;
  if (e.k === 'agg') return;
  if (e.k === 'col') throw nam();
  for (const c of children(e)) checkGrouped(c, groupSet);
}

// ===================== evaluation =====================

interface Env {
  row: Value[][] | null; // the current (or representative) joined row: one array per source
  group: Value[][][] | null; // rows of the current group, when evaluating in a grouped context
}

// GROUP BY expression canonical texts for the query being run.
let curGroupSet: Set<string> = new Set<string>();

function likeMatch(s: string[], p: string[]): boolean {
  let si = 0;
  let pi = 0;
  let starP = -1;
  let starS = 0;
  while (si < s.length) {
    if (pi < p.length && p[pi] === '%') {
      starP = pi;
      starS = si;
      pi++;
    } else if (pi < p.length && (p[pi] === '_' || p[pi] === s[si])) {
      si++;
      pi++;
    } else if (starP >= 0) {
      pi = starP + 1;
      starS++;
      si = starS;
    } else {
      return false;
    }
  }
  while (pi < p.length && p[pi] === '%') pi++;
  return pi === p.length;
}

function evalE(e: Expr, env: Env): Value {
  if (env.group !== null && curGroupSet.has(e.canon)) {
    return evalE(e, { row: env.row, group: null });
  }
  switch (e.k) {
    case 'lit':
      return e.v;
    case 'col':
      return env.row === null ? null : env.row[e.si][e.ci];
    case 'neg': {
      const v = evalE(e.e, env);
      if (v === null) return null;
      if (typeof v === 'string') throw val();
      return checkRange(-v);
    }
    case 'not': {
      const t = truth(evalE(e.e, env));
      return boolVal(t === null ? null : !t);
    }
    case 'bin':
      return evalBin(e.op, e.l, e.r, env);
    case 'isnull': {
      const v = evalE(e.e, env);
      return boolVal((v === null) !== e.neg);
    }
    case 'in': {
      const a = evalE(e.e, env);
      const vals: Value[] = e.list.map((x) => evalE(x, env));
      let r: Value = null;
      if (a !== null) {
        let found = false;
        let anyNull = false;
        for (const v of vals) {
          if (v === null) anyNull = true;
          else if (cmpNN(a, v) === 0) found = true;
        }
        r = found ? 1n : anyNull ? null : 0n;
      }
      return e.neg ? negBool(r) : r;
    }
    case 'between': {
      const a = evalE(e.e, env);
      const lo = evalE(e.lo, env);
      const hi = evalE(e.hi, env);
      let ge: boolean | null = null;
      let le: boolean | null = null;
      if (a !== null && lo !== null) ge = cmpNN(a, lo) >= 0;
      if (a !== null && hi !== null) le = cmpNN(a, hi) <= 0;
      let t: boolean | null;
      if (ge === false || le === false) t = false;
      else if (ge === null || le === null) t = null;
      else t = true;
      if (e.neg && t !== null) t = !t;
      return boolVal(t);
    }
    case 'like': {
      const a = evalE(e.e, env);
      const p = evalE(e.p, env);
      if (a === null || p === null) return null;
      const m = likeMatch(Array.from(toText(a)), Array.from(toText(p)));
      return boolVal(e.neg ? !m : m);
    }
    case 'case': {
      for (const w of e.whens) {
        if (truth(evalE(w.c, env)) === true) return evalE(w.r, env);
      }
      return e.els === null ? null : evalE(e.els, env);
    }
    case 'fn':
      return evalFn(e.name, e.args, env);
    case 'agg':
      return evalAgg(e, env);
    default:
      throw syn();
  }
}

function evalBin(op: string, l: Expr, r: Expr, env: Env): Value {
  if (op === 'AND') {
    const ta = truth(evalE(l, env));
    const tb = truth(evalE(r, env));
    if (ta === false || tb === false) return 0n;
    if (ta === null || tb === null) return null;
    return 1n;
  }
  if (op === 'OR') {
    const ta = truth(evalE(l, env));
    const tb = truth(evalE(r, env));
    if (ta === true || tb === true) return 1n;
    if (ta === null || tb === null) return null;
    return 0n;
  }
  const a = evalE(l, env);
  const b = evalE(r, env);
  if (a === null || b === null) return null;
  switch (op) {
    case '||':
      return toText(a) + toText(b);
    case '=':
      return boolVal(cmpNN(a, b) === 0);
    case '<>':
      return boolVal(cmpNN(a, b) !== 0);
    case '<':
      return boolVal(cmpNN(a, b) < 0);
    case '<=':
      return boolVal(cmpNN(a, b) <= 0);
    case '>':
      return boolVal(cmpNN(a, b) > 0);
    case '>=':
      return boolVal(cmpNN(a, b) >= 0);
    case '+':
    case '-':
    case '*':
    case '/':
    case '%': {
      if (typeof a === 'string' || typeof b === 'string') throw val();
      if (op === '+') return checkRange(a + b);
      if (op === '-') return checkRange(a - b);
      if (op === '*') return checkRange(a * b);
      if (b === 0n) return null;
      if (op === '/') return checkRange(a / b);
      return a % b;
    }
    default:
      throw syn();
  }
}

function evalFn(name: string, args: Expr[], env: Env): Value {
  switch (name) {
    case 'COALESCE': {
      for (const a of args) {
        const v = evalE(a, env);
        if (v !== null) return v;
      }
      return null;
    }
    case 'LENGTH': {
      const v = evalE(args[0], env);
      if (v === null) return null;
      return BigInt(Array.from(toText(v)).length);
    }
    case 'UPPER': {
      const v = evalE(args[0], env);
      if (v === null) return null;
      return toText(v).replace(/[a-z]/g, (c) => c.toUpperCase());
    }
    case 'ABS': {
      const v = evalE(args[0], env);
      if (v === null) return null;
      if (typeof v === 'string') throw val();
      return checkRange(v < 0n ? -v : v);
    }
    default:
      throw syn();
  }
}

function evalAgg(e: AggExpr, env: Env): Value {
  const grp = env.group;
  if (grp === null) throw syn();
  if (e.star) return BigInt(grp.length);
  const arg = e.arg;
  if (arg === null) throw syn();
  const vals: NN[] = [];
  for (const r of grp) {
    const v = evalE(arg, { row: r, group: null });
    if (v !== null) vals.push(v);
  }
  let list: NN[] = vals;
  if (e.distinct) {
    const seen = new Set<string>();
    list = [];
    for (const v of vals) {
      const k = valKey(v);
      if (!seen.has(k)) {
        seen.add(k);
        list.push(v);
      }
    }
  }
  switch (e.name) {
    case 'COUNT':
      return BigInt(list.length);
    case 'SUM': {
      if (list.length === 0) return null;
      let s = 0n;
      for (const v of list) {
        if (typeof v === 'string') throw val();
        s += v;
      }
      return checkRange(s);
    }
    case 'MIN':
    case 'MAX': {
      if (list.length === 0) return null;
      let best: NN = list[0];
      for (let i = 1; i < list.length; i++) {
        const c = cmpNN(list[i], best);
        if (e.name === 'MIN' ? c < 0 : c > 0) best = list[i];
      }
      return best;
    }
    default:
      throw syn();
  }
}

// ===================== SELECT execution =====================

interface ItemX {
  e: Expr;
  name: string | null;
}

interface KeyX {
  idx: number; // >= 0: refers to this item; -1: evaluate e
  e: Expr | null;
  desc: boolean;
}

interface Unit {
  row: Value[][] | null;
  group: Value[][][] | null;
}

interface OutRow {
  items: Value[];
  keys: Value[];
}

const tables = new Map<string, { cols: string[]; rows: Value[][] }>();

function runSelect(ast: SelectAst): string[] {
  // Sources and aliases.
  const scope: SrcInfo[] = [];
  for (const s of ast.sources) {
    const t = tables.get(s.table);
    if (t === undefined) throw nam();
    const alias = s.alias ?? s.table;
    for (const x of scope) {
      if (x.alias === alias) throw nam();
    }
    scope.push({ alias, cols: t.cols, rows: t.rows, left: s.left, on: s.on });
  }
  // ON conditions see only the sources up to their own.
  for (let k = 1; k < scope.length; k++) {
    const on = scope[k].on;
    if (on !== null) resolve(on, scope.slice(0, k + 1));
  }

  // Items.
  const items: ItemX[] = [];
  for (const it of ast.items) {
    if (it.star) {
      for (let si = 0; si < scope.length; si++) {
        const src = scope[si];
        for (let ci = 0; ci < src.cols.length; ci++) {
          const cn = src.cols[ci];
          items.push({
            e: { k: 'col', q: src.alias, name: cn, canon: src.alias + '.' + cn, si, ci },
            name: cn,
          });
        }
      }
    } else {
      resolve(it.e, scope);
      const ex = it.e;
      let name: string | null = it.as;
      if (name === null && ex.k === 'col') name = ex.name;
      items.push({ e: ex, name });
    }
  }

  // ORDER BY keys.
  const keys: KeyX[] = [];
  for (const k of ast.orderBy) {
    if (k.ord !== null) {
      const n = Number(k.ord);
      if (n < 1 || n > items.length) throw nam();
      keys.push({ idx: n - 1, e: null, desc: k.desc });
      continue;
    }
    const ex = k.e;
    if (ex === null) throw syn();
    if (ex.k === 'col' && ex.q === null) {
      const nm = ex.name;
      const idx = items.findIndex((it) => it.name === nm);
      if (idx >= 0) {
        keys.push({ idx, e: null, desc: k.desc });
        continue;
      }
    }
    resolve(ex, scope);
    keys.push({ idx: -1, e: ex, desc: k.desc });
  }

  if (ast.distinct) {
    for (const key of keys) {
      const ke = key.e;
      if (ke !== null) {
        const kc = ke.canon;
        if (!items.some((it) => it.e.canon === kc)) throw nam();
      }
    }
  }

  // WHERE, GROUP BY, HAVING.
  const where = ast.where;
  if (where !== null) resolve(where, scope);
  for (const g of ast.groupBy) resolve(g, scope);
  const having = ast.having;
  if (having !== null) resolve(having, scope);

  // Grouping.
  let grouped = ast.groupBy.length > 0;
  for (const it of items) {
    if (hasAgg(it.e)) grouped = true;
  }
  if (having !== null && hasAgg(having)) grouped = true;
  for (const k of keys) {
    if (k.e !== null && hasAgg(k.e)) grouped = true;
  }
  curGroupSet = new Set<string>(ast.groupBy.map((g) => g.canon));
  if (grouped) {
    for (const it of items) checkGrouped(it.e, curGroupSet);
    if (having !== null) checkGrouped(having, curGroupSet);
    for (const k of keys) {
      if (k.e !== null) checkGrouped(k.e, curGroupSet);
    }
  }

  // Joined rows.
  let combos: Value[][][] = scope[0].rows.map((r) => [r]);
  for (let k = 1; k < scope.length; k++) {
    const src = scope[k];
    const on = src.on;
    const nullRow: Value[] = src.cols.map(() => null);
    const next: Value[][][] = [];
    for (const c of combos) {
      let matched = false;
      for (const r of src.rows) {
        const nc = [...c, r];
        if (on === null || truth(evalE(on, { row: nc, group: null })) === true) {
          next.push(nc);
          matched = true;
        }
      }
      if (!matched && src.left) next.push([...c, nullRow]);
    }
    combos = next;
  }

  if (where !== null) {
    combos = combos.filter((c) => truth(evalE(where, { row: c, group: null })) === true);
  }

  // Units: groups (when grouped) or single rows.
  let units: Unit[];
  if (grouped) {
    if (ast.groupBy.length === 0) {
      units = [{ row: combos.length > 0 ? combos[0] : null, group: combos }];
    } else {
      const index = new Map<string, number>();
      const groups: Value[][][][] = [];
      for (const c of combos) {
        const kv = ast.groupBy.map((g) => evalE(g, { row: c, group: null }));
        const key = keyOf(kv);
        const gi = index.get(key);
        if (gi === undefined) {
          index.set(key, groups.length);
          groups.push([c]);
        } else {
          groups[gi].push(c);
        }
      }
      units = groups.map((g) => ({ row: g[0], group: g }));
    }
  } else {
    units = combos.map((c) => ({ row: c, group: null }));
  }

  // Evaluate HAVING, items and keys per unit.
  const outs: OutRow[] = [];
  for (const u of units) {
    const env: Env = { row: u.row, group: u.group };
    if (having !== null && truth(evalE(having, env)) !== true) continue;
    const iv = items.map((it) => evalE(it.e, env));
    const kv = keys.map((k) => (k.e === null ? iv[k.idx] : evalE(k.e, env)));
    outs.push({ items: iv, keys: kv });
  }

  // DISTINCT.
  let rows: OutRow[] = outs;
  if (ast.distinct) {
    const seen = new Set<string>();
    rows = outs.filter((r) => {
      const k = keyOf(r.items);
      if (seen.has(k)) return false;
      seen.add(k);
      return true;
    });
  }

  // ORDER BY (stable).
  if (keys.length > 0) {
    rows.sort((a, b) => {
      for (let i = 0; i < keys.length; i++) {
        let c = cmpSort(a.keys[i], b.keys[i]);
        if (keys[i].desc) c = -c;
        if (c !== 0) return c;
      }
      return 0;
    });
  }

  // OFFSET / LIMIT.
  const len = rows.length;
  const lenB = BigInt(len);
  const start = ast.offset >= lenB ? len : Number(ast.offset);
  let end = len;
  if (ast.limit !== null) {
    const lim = ast.limit >= lenB ? len : Number(ast.limit);
    end = Math.min(len, start + lim);
  }
  const sel = rows.slice(start, end);

  const lines: string[] = [];
  for (const r of sel) lines.push(r.items.map((v) => showVal(v)).join('|'));
  lines.push('(' + sel.length + ' rows)');
  return lines;
}

// ===================== main =====================

function main(): void {
  const input = fs.readFileSync(0, 'utf8');
  const out: string[] = [];
  for (const line of input.split('\n')) {
    if (line.trim() === '') continue;
    try {
      const stmt = new Parser(tokenize(line)).parseStatement();
      if (stmt.kind === 'table') {
        tables.set(stmt.name, { cols: stmt.cols, rows: [] });
      } else if (stmt.kind === 'insert') {
        const t = tables.get(stmt.name);
        if (t === undefined) throw nam();
        for (const r of stmt.rows) {
          const row: Value[] = [];
          for (let i = 0; i < t.cols.length; i++) row.push(i < r.length ? r[i] : null);
          t.rows.push(row);
        }
      } else {
        const lines = runSelect(stmt.ast);
        for (const l of lines) out.push(l);
      }
    } catch (err) {
      if (err instanceof SqlError) {
        out.push('ERROR ' + err.kind);
      } else {
        throw err;
      }
    }
  }
  if (out.length > 0) {
    process.stdout.write(out.join('\n') + '\n');
  }
}

main();
