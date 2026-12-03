import * as fs from "node:fs";

// ===========================================================================
// Errors
// ===========================================================================

class CalcError extends Error {
  readonly kind: string;
  constructor(kind: string) {
    super(kind);
    this.kind = kind;
  }
}

function err(kind: string): CalcError {
  return new CalcError(kind);
}

// ===========================================================================
// Exact rationals: BigInt numerator, positive BigInt denominator, reduced.
// ===========================================================================

function babs(x: bigint): bigint {
  return x < 0n ? -x : x;
}

function bgcd(a: bigint, b: bigint): bigint {
  let x = babs(a);
  let y = babs(b);
  while (y !== 0n) {
    const t = x % y;
    x = y;
    y = t;
  }
  return x;
}

class Rat {
  readonly n: bigint;
  readonly d: bigint;

  constructor(n: bigint, d: bigint = 1n) {
    if (d === 0n) throw new Error("internal: zero denominator");
    let nn = n;
    let dd = d;
    if (dd < 0n) {
      nn = -nn;
      dd = -dd;
    }
    const g = bgcd(nn, dd);
    if (g > 1n) {
      nn /= g;
      dd /= g;
    }
    this.n = nn;
    this.d = dd;
  }
}

const ZERO = new Rat(0n);
const ONE = new Rat(1n);
const NEG_ONE = new Rat(-1n);
const HALF = new Rat(1n, 2n);

function radd(a: Rat, b: Rat): Rat {
  return new Rat(a.n * b.d + b.n * a.d, a.d * b.d);
}
function rsub(a: Rat, b: Rat): Rat {
  return new Rat(a.n * b.d - b.n * a.d, a.d * b.d);
}
function rmul(a: Rat, b: Rat): Rat {
  return new Rat(a.n * b.n, a.d * b.d);
}
// caller guarantees b != 0
function rdiv(a: Rat, b: Rat): Rat {
  return new Rat(a.n * b.d, a.d * b.n);
}
function rneg(a: Rat): Rat {
  return new Rat(-a.n, a.d);
}
function rabs(a: Rat): Rat {
  return new Rat(babs(a.n), a.d);
}
// caller guarantees a != 0 when k < 0
function rpowInt(a: Rat, k: bigint): Rat {
  if (k >= 0n) return new Rat(a.n ** k, a.d ** k);
  return new Rat(a.d ** (-k), a.n ** (-k));
}
function rfloor(a: Rat): bigint {
  let q = a.n / a.d;
  if (a.n < 0n && q * a.d !== a.n) q -= 1n;
  return q;
}

// floor of the k-th root of x (x >= 0, k >= 1)
function iroot(x: bigint, k: bigint): bigint {
  if (x < 2n) return x;
  const bits = BigInt(x.toString(2).length);
  let g = 1n << (bits / k + 2n); // guaranteed >= floor(root)
  for (;;) {
    const t = ((k - 1n) * g + x / g ** (k - 1n)) / k;
    if (t >= g) return g;
    g = t;
  }
}

// ===========================================================================
// Dimensions and quantities
// ===========================================================================

const BASE_NAMES: string[] = ["m", "kg", "s", "A", "K", "mol", "bit"];

type Dims = Rat[];

interface Q {
  v: Rat;
  d: Dims;
}

function zeroDims(): Dims {
  return BASE_NAMES.map(() => ZERO);
}
function baseDims(i: number): Dims {
  return BASE_NAMES.map((_, j) => (j === i ? ONE : ZERO));
}
function dimsEq(a: Dims, b: Dims): boolean {
  return a.every((x, i) => x.n === b[i].n && x.d === b[i].d);
}
function dimsAdd(a: Dims, b: Dims): Dims {
  return a.map((x, i) => radd(x, b[i]));
}
function dimsScale(a: Dims, r: Rat): Dims {
  return a.map((x) => rmul(x, r));
}
function isDimless(a: Dims): boolean {
  return a.every((x) => x.n === 0n);
}

// ===========================================================================
// Interpreter state
// ===========================================================================

const units = new Map<string, Q>();
const prefixes = new Map<string, Rat>();
const vars = new Map<string, Q>();
const RESERVED = new Set<string>(["IN", "per"]);

function lookupExact(name: string): Q | undefined {
  const u = units.get(name);
  if (u !== undefined) return u;
  const bi = BASE_NAMES.indexOf(name);
  if (bi >= 0) return { v: ONE, d: baseDims(bi) };
  return undefined;
}

// prefix + unit split; the longest prefix whose rest is a unit wins
function viaPrefix(name: string): Q | undefined {
  for (let i = name.length - 1; i >= 1; i--) {
    const pre = prefixes.get(name.slice(0, i));
    if (pre === undefined) continue;
    const u = lookupExact(name.slice(i));
    if (u !== undefined) return { v: rmul(u.v, pre), d: u.d };
  }
  return undefined;
}

function resolveUnit(name: string): Q | undefined {
  const direct = lookupExact(name);
  if (direct !== undefined) return direct;
  const p = viaPrefix(name);
  if (p !== undefined) return p;
  if (name.length > 1 && name.endsWith("s")) {
    const stem = name.slice(0, -1);
    const s1 = lookupExact(stem);
    if (s1 !== undefined) return s1;
    return viaPrefix(stem);
  }
  return undefined;
}

// ===========================================================================
// Tokenizer
// ===========================================================================

type Tok =
  | { t: "num"; v: Rat }
  | { t: "id"; s: string }
  | { t: "var"; s: string }
  | { t: "op"; s: string };

function isDigit(c: string): boolean {
  return c >= "0" && c <= "9" && c.length === 1;
}
function isLetter(c: string): boolean {
  return c.length === 1 && ((c >= "a" && c <= "z") || (c >= "A" && c <= "Z"));
}

function makeDecimal(intPart: string, fracPart: string, expStr: string): Rat {
  const digits = BigInt(intPart + fracPart);
  const e10 = Number(expStr) - fracPart.length;
  if (e10 >= 0) return new Rat(digits * 10n ** BigInt(e10));
  return new Rat(digits, 10n ** BigInt(-e10));
}

function tokenize(line: string): Tok[] {
  const toks: Tok[] = [];
  let i = 0;
  while (i < line.length) {
    const c = line.charAt(i);
    if (c === " " || c === "\t") {
      i++;
      continue;
    }
    if (isDigit(c)) {
      let j = i;
      while (isDigit(line.charAt(j))) j++;
      const intPart = line.slice(i, j);
      let fracPart = "";
      if (line.charAt(j) === "." && isDigit(line.charAt(j + 1))) {
        let k = j + 1;
        while (isDigit(line.charAt(k))) k++;
        fracPart = line.slice(j + 1, k);
        j = k;
      }
      let expStr = "0";
      if (line.charAt(j) === "e") {
        const c1 = line.charAt(j + 1);
        if (isDigit(c1)) {
          let k = j + 1;
          while (isDigit(line.charAt(k))) k++;
          expStr = line.slice(j + 1, k);
          j = k;
        } else if ((c1 === "+" || c1 === "-") && isDigit(line.charAt(j + 2))) {
          let k = j + 2;
          while (isDigit(line.charAt(k))) k++;
          expStr = (c1 === "-" ? "-" : "") + line.slice(j + 2, k);
          j = k;
        }
      }
      toks.push({ t: "num", v: makeDecimal(intPart, fracPart, expStr) });
      i = j;
      continue;
    }
    if (isLetter(c)) {
      let j = i;
      while (isLetter(line.charAt(j))) j++;
      toks.push({ t: "id", s: line.slice(i, j) });
      i = j;
      continue;
    }
    if (c === "$") {
      let j = i + 1;
      while (isLetter(line.charAt(j))) j++;
      if (j === i + 1) throw err("SYNTAX");
      toks.push({ t: "var", s: line.slice(i, j) });
      i = j;
      continue;
    }
    if ("+-*/^(),=".includes(c)) {
      toks.push({ t: "op", s: c });
      i++;
      continue;
    }
    throw err("SYNTAX");
  }
  return toks;
}

// ===========================================================================
// Parser
// ===========================================================================

type Expr =
  | { k: "num"; v: Rat }
  | { k: "unit"; name: string }
  | { k: "var"; name: string }
  | { k: "neg"; e: Expr }
  | { k: "bin"; op: "+" | "-" | "*" | "/"; l: Expr; r: Expr }
  | { k: "pow"; b: Expr; e: Rat }
  | { k: "sqrt"; e: Expr }
  | { k: "abs"; e: Expr };

class Parser {
  readonly toks: Tok[];
  pos: number;

  constructor(toks: Tok[]) {
    this.toks = toks;
    this.pos = 0;
  }

  peek(): Tok | undefined {
    return this.toks[this.pos];
  }

  advance(): Tok {
    if (this.pos >= this.toks.length) throw err("SYNTAX");
    const t = this.toks[this.pos];
    this.pos++;
    return t;
  }

  isOp(t: Tok | undefined, s: string): boolean {
    return t !== undefined && t.t === "op" && t.s === s;
  }

  isId(t: Tok | undefined, s: string): boolean {
    return t !== undefined && t.t === "id" && t.s === s;
  }

  expectOp(s: string): void {
    if (!this.isOp(this.peek(), s)) throw err("SYNTAX");
    this.pos++;
  }

  expectEnd(): void {
    if (this.pos !== this.toks.length) throw err("SYNTAX");
  }

  readUnitName(): string {
    const t = this.advance();
    if (t.t !== "id" || RESERVED.has(t.s)) throw err("SYNTAX");
    return t.s;
  }

  readInt(): bigint {
    const t = this.advance();
    if (t.t !== "num" || t.v.d !== 1n) throw err("SYNTAX");
    return t.v.n;
  }

  // sum: product { (+|-) product }
  parseSum(): Expr {
    let l = this.parseProduct();
    for (;;) {
      const t = this.peek();
      if (t === undefined || t.t !== "op" || (t.s !== "+" && t.s !== "-")) break;
      this.pos++;
      const op: "+" | "-" = t.s === "+" ? "+" : "-";
      const r = this.parseProduct();
      l = { k: "bin", op, l, r };
    }
    return l;
  }

  // product: factor { (* | / | per) factor }
  parseProduct(): Expr {
    let l = this.parseFactor();
    for (;;) {
      const t = this.peek();
      if (t === undefined) break;
      const isPer = t.t === "id" && t.s === "per";
      const isMulDiv = t.t === "op" && (t.s === "*" || t.s === "/");
      if (!isPer && !isMulDiv) break;
      this.pos++;
      const op: "*" | "/" = t.t === "op" && t.s === "*" ? "*" : "/";
      const r = this.parseFactor();
      l = { k: "bin", op, l, r };
    }
    return l;
  }

  // factor: sign factor | juxta
  parseFactor(): Expr {
    const t = this.peek();
    if (t !== undefined && t.t === "op" && (t.s === "+" || t.s === "-")) {
      this.pos++;
      const e = this.parseFactor();
      if (t.s === "-") return { k: "neg", e };
      return e;
    }
    return this.parseJuxta();
  }

  // juxta: power { power }   (a number may only stand first)
  parseJuxta(): Expr {
    let l = this.parsePower();
    for (;;) {
      const t = this.peek();
      if (t === undefined) break;
      if (t.t === "num") throw err("SYNTAX");
      if (!this.startsAtom(t)) break;
      const r = this.parsePower();
      l = { k: "bin", op: "*", l, r };
    }
    return l;
  }

  startsAtom(t: Tok): boolean {
    if (t.t === "var") return true;
    if (t.t === "id") return !RESERVED.has(t.s);
    return t.t === "op" && t.s === "(";
  }

  // power: atom [ ^ exponent ]
  parsePower(): Expr {
    const b = this.parseAtom();
    if (this.isOp(this.peek(), "^")) {
      this.pos++;
      const e = this.parseExponent();
      return { k: "pow", b, e };
    }
    return b;
  }

  // exponent: [-] whole | ( [-] p / q )
  parseExponent(): Rat {
    let sign = 1n;
    let e: Rat;
    if (this.isOp(this.peek(), "(")) {
      this.pos++;
      if (this.isOp(this.peek(), "-")) {
        this.pos++;
        sign = -1n;
      }
      const p = this.readInt();
      this.expectOp("/");
      const q = this.readInt();
      this.expectOp(")");
      if (q === 0n) throw err("SYNTAX");
      e = new Rat(sign * p, q);
    } else {
      if (this.isOp(this.peek(), "-")) {
        this.pos++;
        sign = -1n;
      }
      e = new Rat(sign * this.readInt());
    }
    if (e.n > 60n * e.d || e.n < -60n * e.d) throw err("SYNTAX");
    if (e.d !== 1n && (e.d < 2n || e.d > 9n)) throw err("SYNTAX");
    return e;
  }

  // atom: number | unit | $variable | ( sum ) | sqrt( sum ) | abs( sum )
  parseAtom(): Expr {
    const t = this.advance();
    if (t.t === "num") return { k: "num", v: t.v };
    if (t.t === "var") return { k: "var", name: t.s };
    if (t.t === "op") {
      if (t.s !== "(") throw err("SYNTAX");
      const e = this.parseSum();
      this.expectOp(")");
      return e;
    }
    if (RESERVED.has(t.s)) throw err("SYNTAX");
    if ((t.s === "sqrt" || t.s === "abs") && this.isOp(this.peek(), "(")) {
      this.pos++;
      const e = this.parseSum();
      this.expectOp(")");
      if (t.s === "sqrt") return { k: "sqrt", e };
      return { k: "abs", e };
    }
    return { k: "unit", name: t.s };
  }
}

// ===========================================================================
// Commands
// ===========================================================================

type Cmd =
  | { k: "UNIT"; name: string; expr: Expr }
  | { k: "PREFIX"; name: string; expr: Expr }
  | { k: "LET"; name: string; expr: Expr }
  | { k: "SHOW"; expr: Expr; units: string[] | null };

function parseCommand(toks: Tok[]): Cmd | null {
  if (toks.length === 0) return null;
  const head = toks[0];
  if (head.t !== "id") throw err("SYNTAX");
  const p = new Parser(toks);

  if (head.s === "SHOW") {
    p.pos = 1;
    const expr = p.parseSum();
    let units: string[] | null = null;
    if (p.isId(p.peek(), "IN")) {
      p.pos++;
      const list: string[] = [p.readUnitName()];
      while (p.isOp(p.peek(), ",")) {
        p.pos++;
        list.push(p.readUnitName());
      }
      units = list;
    }
    p.expectEnd();
    return { k: "SHOW", expr, units };
  }

  if (head.s === "UNIT" || head.s === "PREFIX") {
    const nt = toks[1];
    if (nt === undefined || nt.t !== "id" || RESERVED.has(nt.s)) throw err("SYNTAX");
    if (head.s === "UNIT" && nt.s.length > 12) throw err("SYNTAX");
    p.pos = 2;
    p.expectOp("=");
    const expr = p.parseSum();
    p.expectEnd();
    if (head.s === "UNIT") return { k: "UNIT", name: nt.s, expr };
    return { k: "PREFIX", name: nt.s, expr };
  }

  if (head.s === "LET") {
    const vt = toks[1];
    if (vt === undefined || vt.t !== "var") throw err("SYNTAX");
    p.pos = 2;
    p.expectOp("=");
    const expr = p.parseSum();
    p.expectEnd();
    return { k: "LET", name: vt.s, expr };
  }

  throw err("SYNTAX");
}

// NAME check: unknown units and unset variables (before any calculation)
function checkNames(n: Expr): void {
  if (n.k === "unit") {
    if (resolveUnit(n.name) === undefined) throw err("NAME");
  } else if (n.k === "var") {
    if (!vars.has(n.name)) throw err("NAME");
  } else if (n.k === "neg" || n.k === "sqrt" || n.k === "abs") {
    checkNames(n.e);
  } else if (n.k === "bin") {
    checkNames(n.l);
    checkNames(n.r);
  } else if (n.k === "pow") {
    checkNames(n.b);
  }
}

// Power of a quantity with an exact rational exponent e (reduced; denominator 1 or 2..9)
function powQ(b: Q, e: Rat): Q {
  if (e.d === 1n) {
    const k = e.n;
    if (k === 0n) return { v: ONE, d: zeroDims() };
    if (b.v.n === 0n) {
      if (k < 0n) throw err("DIVZERO");
      return { v: ZERO, d: dimsScale(b.d, e) };
    }
    return { v: rpowInt(b.v, k), d: dimsScale(b.d, e) };
  }
  const q = e.d;
  const p = e.n;
  if (b.v.n === 0n) {
    if (p < 0n) throw err("DIVZERO");
    return { v: ZERO, d: dimsScale(b.d, e) };
  }
  let sign = 1n;
  if (b.v.n < 0n) {
    if (q % 2n === 0n) throw err("DOMAIN");
    sign = -1n;
  }
  const a = babs(b.v.n);
  const c = b.v.d;
  const rn = iroot(a, q);
  const rd = iroot(c, q);
  if (rn ** q !== a || rd ** q !== c) throw err("IRRATIONAL");
  let v = rpowInt(new Rat(rn, rd), p);
  if (sign < 0n && p % 2n !== 0n) v = rneg(v);
  return { v, d: dimsScale(b.d, e) };
}

function evalNode(n: Expr): Q {
  if (n.k === "num") return { v: n.v, d: zeroDims() };
  if (n.k === "unit") {
    const u = resolveUnit(n.name);
    if (u === undefined) throw err("NAME");
    return u;
  }
  if (n.k === "var") {
    const q = vars.get(n.name);
    if (q === undefined) throw err("NAME");
    return q;
  }
  if (n.k === "neg") {
    const q = evalNode(n.e);
    return { v: rneg(q.v), d: q.d };
  }
  if (n.k === "sqrt") return powQ(evalNode(n.e), HALF);
  if (n.k === "abs") {
    const q = evalNode(n.e);
    return { v: rabs(q.v), d: q.d };
  }
  if (n.k === "pow") return powQ(evalNode(n.b), n.e);
  // binary: left operand, right operand, then the operation
  const l = evalNode(n.l);
  const r = evalNode(n.r);
  if (n.op === "+" || n.op === "-") {
    if (!dimsEq(l.d, r.d)) throw err("DIMENSION");
    return { v: n.op === "+" ? radd(l.v, r.v) : rsub(l.v, r.v), d: l.d };
  }
  if (n.op === "*") return { v: rmul(l.v, r.v), d: dimsAdd(l.d, r.d) };
  if (r.v.n === 0n) throw err("DIVZERO");
  return { v: rdiv(l.v, r.v), d: dimsAdd(l.d, dimsScale(r.d, NEG_ONE)) };
}

// ===========================================================================
// Number formatting
// ===========================================================================

// Rounds |r| (nonzero) to 12 significant digits, half to even.
// Returns sign, the 12-digit integer m (10^11 <= m < 10^12) and the exponent e
// of the first digit, so |r| ~= m * 10^(e-11).
function sigParts(r: Rat): { neg: boolean; m: bigint; e: number } {
  const neg = r.n < 0n;
  const n = babs(r.n);
  const d = r.d;
  // n/d >= 10^k ?
  const geq = (k: number): boolean =>
    k >= 0 ? n >= d * 10n ** BigInt(k) : n * 10n ** BigInt(-k) >= d;
  let e = n.toString().length - d.toString().length;
  while (!geq(e)) e -= 1;
  while (geq(e + 1)) e += 1;
  const k = 11 - e;
  const p = k >= 0 ? n * 10n ** BigInt(k) : n;
  const q = k >= 0 ? d : d * 10n ** BigInt(-k);
  let m = p / q;
  const twice = 2n * (p - m * q);
  if (twice > q || (twice === q && m % 2n === 1n)) m += 1n;
  if (m === 10n ** 12n) {
    m = 10n ** 11n;
    e += 1;
  }
  return { neg, m, e };
}

// Value rounded to 12 significant digits, as an exact rational
function roundSig(r: Rat): Rat {
  if (r.n === 0n) return r;
  const { neg, m, e } = sigParts(r);
  const x = e - 11;
  const v = x >= 0 ? new Rat(m * 10n ** BigInt(x)) : new Rat(m, 10n ** BigInt(-x));
  return neg ? rneg(v) : v;
}

function formatNum(r: Rat): string {
  if (r.n === 0n) return "0";
  const { neg, m, e } = sigParts(r);
  const digits = m.toString().replace(/0+$/, "");
  let body: string;
  if (e < -6 || e > 14) {
    body =
      digits.slice(0, 1) +
      (digits.length > 1 ? "." + digits.slice(1) : "") +
      "e" +
      String(e);
  } else if (e >= 0) {
    const ip = digits.slice(0, e + 1).padEnd(e + 1, "0");
    const fp = digits.slice(e + 1);
    body = fp.length > 0 ? ip + "." + fp : ip;
  } else {
    body = "0." + "0".repeat(-e - 1) + digits;
  }
  return (neg ? "-" : "") + body;
}

// Exact plain decimal of a nonnegative rational whose denominator divides a power of 10
function toPlain(r: Rat): string {
  let p = 1n;
  let s = 0;
  while (p % r.d !== 0n) {
    p *= 10n;
    s += 1;
    if (s > 100000) throw new Error("internal: non-terminating decimal");
  }
  const digits = (r.n * (p / r.d)).toString().padStart(s + 1, "0");
  const ip = digits.slice(0, digits.length - s);
  const fp = digits.slice(digits.length - s).replace(/0+$/, "");
  return fp.length > 0 ? ip + "." + fp : ip;
}

function formatDims(d: Dims): string {
  const parts: string[] = [];
  d.forEach((x, i) => {
    if (x.n === 0n) return;
    let s = BASE_NAMES[i];
    if (x.d === 1n) {
      if (x.n !== 1n) s += "^" + x.n.toString();
    } else {
      s += "^(" + x.n.toString() + "/" + x.d.toString() + ")";
    }
    parts.push(s);
  });
  return parts.join(" ");
}

function formatQ(q: Q): string {
  const num = formatNum(q.v);
  const ds = formatDims(q.d);
  return ds === "" ? num : num + " " + ds;
}

// SHOW expr IN u1, u2, ...
function showIn(q: Q, names: string[], resolved: Q[]): string {
  for (const u of resolved) {
    if (!dimsEq(q.d, u.d)) throw err("DIMENSION");
  }
  const n = names.length;
  if (n === 1) {
    const u = resolved[0];
    if (u.v.n === 0n) throw err("DIVZERO");
    return formatNum(rdiv(q.v, u.v)) + " " + names[0];
  }

  // each unit must be a positive whole-number multiple of the next one
  for (let i = 0; i + 1 < n; i++) {
    const a = resolved[i].v;
    const b = resolved[i + 1].v;
    if (a.n === 0n || b.n === 0n) throw err("UNITS");
    const ratio = rdiv(a, b);
    if (ratio.d !== 1n || ratio.n <= 0n) throw err("UNITS");
  }

  const last = resolved[n - 1].v;
  const total = roundSig(rdiv(q.v, last)); // rounded value in the last unit
  const neg = total.n < 0n;
  let rem = rabs(total);
  const parts: string[] = [];
  for (let i = 0; i + 1 < n; i++) {
    const f = rdiv(resolved[i].v, last); // positive whole number of last units
    const w = rfloor(rdiv(rem, f));
    rem = rsub(rem, rmul(new Rat(w), f));
    if (w !== 0n) parts.push(w.toString() + " " + names[i]);
  }
  parts.push(toPlain(rem) + " " + names[n - 1]);
  if (neg) parts[0] = "-" + parts[0];
  return parts.join(" ");
}

// ===========================================================================
// Execution
// ===========================================================================

function runCommand(cmd: Cmd): string | null {
  if (cmd.k === "UNIT") {
    if (units.has(cmd.name) || BASE_NAMES.includes(cmd.name)) throw err("NAME");
    checkNames(cmd.expr);
    units.set(cmd.name, evalNode(cmd.expr));
    return null;
  }
  if (cmd.k === "PREFIX") {
    if (prefixes.has(cmd.name)) throw err("NAME");
    checkNames(cmd.expr);
    const q = evalNode(cmd.expr);
    if (!isDimless(q.d)) throw err("DIMENSION");
    if (q.v.n === 0n) throw err("DIVZERO");
    prefixes.set(cmd.name, q.v);
    return null;
  }
  if (cmd.k === "LET") {
    checkNames(cmd.expr);
    vars.set(cmd.name, evalNode(cmd.expr));
    return null;
  }
  // SHOW
  checkNames(cmd.expr);
  const resolved: Q[] = [];
  if (cmd.units !== null) {
    for (const name of cmd.units) {
      const u = resolveUnit(name);
      if (u === undefined) throw err("NAME");
      resolved.push(u);
    }
  }
  const q = evalNode(cmd.expr);
  if (cmd.units === null) return formatQ(q);
  return showIn(q, cmd.units, resolved);
}

function runLine(line: string): string | null {
  try {
    const cmd = parseCommand(tokenize(line));
    if (cmd === null) return null;
    return runCommand(cmd);
  } catch (e) {
    if (e instanceof CalcError) return "ERROR " + e.kind;
    throw e;
  }
}

function main(): void {
  const input = fs.readFileSync(0, "utf8");
  const out: string[] = [];
  for (const raw of input.split("\n")) {
    const line = raw.endsWith("\r") ? raw.slice(0, -1) : raw;
    if (line.trim() === "") continue;
    const result = runLine(line);
    if (result !== null) out.push(result);
  }
  if (out.length > 0) process.stdout.write(out.join("\n") + "\n");
}

main();
