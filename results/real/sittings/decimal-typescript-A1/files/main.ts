import { readFileSync } from "node:fs";

// ---------- types ----------

type Mode = "UP" | "DOWN" | "CEILING" | "FLOOR" | "HALF_UP" | "HALF_DOWN" | "HALF_EVEN";

type Fin = { tag: "fin"; neg: boolean; c: bigint; e: number };
type Num = { tag: "nan" } | { tag: "inf"; neg: boolean } | Fin;

type Tok = { k: "num" | "name" | "op"; s: string };

type Exact = { c: bigint; e: number };

// ---------- global state ----------

const NAN: Num = { tag: "nan" };
const MODES = new Set<string>(["UP", "DOWN", "CEILING", "FLOOR", "HALF_UP", "HALF_DOWN", "HALF_EVEN"]);
const FUNCS = new Map<string, number>([
  ["abs", 1],
  ["neg", 1],
  ["round", 2],
  ["strip", 1],
  ["min", 2],
  ["max", 2],
  ["cmp", 2],
  ["sqrt", 1],
]);

let prec = 28;
let mode: Mode = "HALF_EVEN";
const vars = new Map<string, Num>();

const NUM_RE = /^(?:\d+\.?\d*|\.\d+)(?:[eE][+-]?\d{1,4})?/;
const NAME_RE = /^[A-Za-z_]+/;
const OP_RE = /^(?:\/\/|[-+*\/%^(),])/;

function fail(): never {
  throw new Error("ERROR");
}

// ---------- basic helpers ----------

function pow10(k: number): bigint {
  return 10n ** BigInt(k);
}

function digits(c: bigint): number {
  return c === 0n ? 1 : c.toString().length;
}

function clampZeroExp(e: number): number {
  return Math.min(9999, Math.max(-9999, e));
}

function zeroNum(neg: boolean, e: number): Num {
  return { tag: "fin", neg, c: 0n, e: clampZeroExp(e) };
}

function infNum(neg: boolean): Num {
  return { tag: "inf", neg };
}

function gcd(a: bigint, b: bigint): bigint {
  while (b !== 0n) {
    const t = a % b;
    a = b;
    b = t;
  }
  return a;
}

function isqrt(n: bigint): bigint {
  if (n < 2n) return n;
  let x = 1n << BigInt(Math.ceil(n.toString(2).length / 2));
  for (;;) {
    const y = (x + n / x) >> 1n;
    if (y >= x) return x;
    x = y;
  }
}

function split25(d: bigint): { x: number; y: number; rest: bigint } {
  let x = 0;
  let y = 0;
  while (d % 2n === 0n) {
    d /= 2n;
    x++;
  }
  while (d % 5n === 0n) {
    d /= 5n;
    y++;
  }
  return { x, y, rest: d };
}

// ---------- rounding ----------

// Returns round(c / 10^dd) with the current rules. `sticky` means the true
// value is slightly above c (a nonzero fraction below the last digit kept).
function roundDrop(neg: boolean, c: bigint, dd: number, m: Mode, sticky: boolean): bigint {
  const p = pow10(dd);
  const q = c / p;
  const rem = c % p;
  if (rem === 0n && !sticky) return q;
  const twice = rem * 2n;
  let cmp: number;
  if (twice > p) cmp = 1;
  else if (twice < p) cmp = -1;
  else cmp = sticky ? 1 : 0;
  let inc = false;
  switch (m) {
    case "UP":
      inc = true;
      break;
    case "DOWN":
      inc = false;
      break;
    case "CEILING":
      inc = !neg;
      break;
    case "FLOOR":
      inc = neg;
      break;
    case "HALF_UP":
      inc = cmp >= 0;
      break;
    case "HALF_DOWN":
      inc = cmp > 0;
      break;
    case "HALF_EVEN":
      inc = cmp > 0 || (cmp === 0 && (q & 1n) === 1n);
      break;
  }
  return inc ? q + 1n : q;
}

// Rounds coefficient c (exponent e) to n significant digits.
function roundCoef(neg: boolean, c: bigint, e: number, n: number, m: Mode, sticky: boolean): [bigint, number] {
  const d = digits(c);
  if (d <= n) return [c, e];
  const dd = d - n;
  let q = roundDrop(neg, c, dd, m, sticky);
  let e2 = e + dd;
  if (digits(q) > n) {
    q /= 10n;
    e2 += 1;
  }
  return [q, e2];
}

// Rounds to the context precision and applies overflow / underflow rules.
function finalize(neg: boolean, c: bigint, e: number, sticky = false): Num {
  if (c === 0n) return zeroNum(neg, e);
  const [c2, e2] = roundCoef(neg, c, e, prec, mode, sticky);
  const x = e2 + digits(c2) - 1;
  if (x > 9999) return infNum(neg);
  if (x < -9999) return { tag: "fin", neg, c: 0n, e: -9999 };
  return { tag: "fin", neg, c: c2, e: e2 };
}

// If K * 10^B is representable exactly with at most n digits, returns the
// coefficient/exponent closest to the ideal exponent I. Otherwise null.
function exactHelper(K: bigint, B: number, I: number, n: number): Exact | null {
  let t = 0;
  let ks = K;
  while (ks % 10n === 0n) {
    ks /= 10n;
    t++;
  }
  const S = digits(ks);
  if (S > n) return null;
  const v = B + t; // exponent of the last nonzero digit
  const lo = B + t + S - n; // lowest exponent that keeps <= n digits
  let E = I;
  if (E < lo) E = lo;
  if (E > v) E = v;
  const c = E <= B ? K * pow10(B - E) : K / pow10(E - B);
  return { c, e: E };
}

// Exact quotient n1 / (2^x 5^y) * 10^i0, if it is representable in n digits.
function exactFromFactors(n1: bigint, x: number, y: number, i0: number): Exact | null {
  const M = Math.max(x, y);
  const p = M - x;
  const q = M - y;
  if (p > 200 || q > 200) return null; // would have more than 60 digits
  const K = n1 * 2n ** BigInt(p) * 5n ** BigInt(q);
  return exactHelper(K, i0 - M, i0, prec);
}

// Rounded N / D * 10^i0 for N, D > 0 (rounded to context precision).
function roundedDivide(neg: boolean, N: bigint, D: bigint, i0: number): Num {
  const s = Math.max(0, prec + 3 + digits(D) - digits(N));
  const scaled = N * pow10(s);
  const q = scaled / D;
  const r = scaled % D;
  const [c, e] = roundCoef(neg, q, i0 - s, prec, mode, r !== 0n);
  return finalize(neg, c, e);
}

// Division of positive coefficients N / D * 10^i0 with the division rules.
function divCoreSmall(neg: boolean, N: bigint, D: bigint, i0: number): Num {
  const g = gcd(N, D);
  const f = split25(D / g);
  if (f.rest === 1n) {
    const r = exactFromFactors(N / g, f.x, f.y, i0);
    if (r !== null) return finalize(neg, r.c, r.e);
  }
  return roundedDivide(neg, N, D, i0);
}

// 1 / (c^m) * 10^i0, for c > 0 and m > 0.
function reciprocalPow(neg: boolean, c: bigint, m: number, i0: number): Num {
  const f = split25(c);
  if (f.rest === 1n) {
    const r = exactFromFactors(1n, f.x * m, f.y * m, i0);
    if (r !== null) return finalize(neg, r.c, r.e);
  }
  return roundedDivide(neg, 1n, c ** BigInt(m), i0);
}

// ---------- number construction and simple operations ----------

function literal(text: string): Num {
  const ei = text.search(/[eE]/);
  const mant = ei >= 0 ? text.slice(0, ei) : text;
  const ex = ei >= 0 ? Number(text.slice(ei + 1)) : 0;
  const dot = mant.indexOf(".");
  const intPart = dot >= 0 ? mant.slice(0, dot) : mant;
  const fracPart = dot >= 0 ? mant.slice(dot + 1) : "";
  const c = BigInt(intPart + fracPart);
  return finalize(false, c, ex - fracPart.length);
}

function negNum(x: Num): Num {
  if (x.tag === "nan") return x;
  if (x.tag === "inf") return infNum(!x.neg);
  if (x.c === 0n) return zeroNum(false, x.e);
  return finalize(!x.neg, x.c, x.e);
}

function plusNum(x: Num): Num {
  if (x.tag === "nan") return x;
  if (x.tag === "inf") return x;
  if (x.c === 0n) return zeroNum(false, x.e);
  return finalize(x.neg, x.c, x.e);
}

// Flips the sign without rounding (used by neg() and for subtraction).
function flipNoRound(x: Num): Num {
  if (x.tag === "nan") return x;
  if (x.tag === "inf") return infNum(!x.neg);
  return { tag: "fin", neg: !x.neg, c: x.c, e: x.e };
}

function roundNum(x: Num): Num {
  if (x.tag !== "fin") return x;
  return finalize(x.neg, x.c, x.e);
}

function addNum(a: Num, b0: Num, sub: boolean): Num {
  const b = sub ? flipNoRound(b0) : b0;
  if (a.tag === "nan" || b.tag === "nan") return NAN;
  if (a.tag === "inf" || b.tag === "inf") {
    if (a.tag === "inf" && b.tag === "inf") return a.neg === b.neg ? a : NAN;
    return a.tag === "inf" ? a : b;
  }
  const e = Math.min(a.e, b.e);
  const va = (a.neg ? -a.c : a.c) * pow10(a.e - e);
  const vb = (b.neg ? -b.c : b.c) * pow10(b.e - e);
  const s = va + vb;
  if (s === 0n) {
    const negRes = (a.neg && b.neg) || (a.neg !== b.neg && mode === "FLOOR");
    return zeroNum(negRes, e);
  }
  return finalize(s < 0n, s < 0n ? -s : s, e);
}

function mulNum(a: Num, b: Num): Num {
  if (a.tag === "nan" || b.tag === "nan") return NAN;
  const neg = a.neg !== b.neg;
  if (a.tag === "inf" || b.tag === "inf") {
    const other = a.tag === "inf" ? b : a;
    if (other.tag === "fin" && other.c === 0n) return NAN;
    return infNum(neg);
  }
  return finalize(neg, a.c * b.c, a.e + b.e);
}

function divNum(a: Num, b: Num): Num {
  if (a.tag === "nan" || b.tag === "nan") return NAN;
  const neg = a.neg !== b.neg;
  if (a.tag === "inf") return b.tag === "inf" ? NAN : infNum(neg);
  if (b.tag === "inf") return zeroNum(neg, -9999);
  if (b.c === 0n) return a.c === 0n ? NAN : infNum(neg);
  if (a.c === 0n) return zeroNum(neg, a.e - b.e);
  return divCoreSmall(neg, a.c, b.c, a.e - b.e);
}

function intDivNum(a: Num, b: Num): Num {
  if (a.tag === "nan" || b.tag === "nan") return NAN;
  const neg = a.neg !== b.neg;
  if (a.tag === "inf") return b.tag === "inf" ? NAN : infNum(neg);
  if (b.tag === "inf") return zeroNum(neg, 0);
  if (b.c === 0n) return a.c === 0n ? NAN : infNum(neg);
  if (a.c === 0n) return zeroNum(neg, 0);
  let num = a.c;
  let den = b.c;
  if (a.e >= b.e) num *= pow10(a.e - b.e);
  else den *= pow10(b.e - a.e);
  const qi = num / den;
  if (digits(qi) > prec) return NAN;
  if (qi === 0n) return zeroNum(neg, 0);
  return finalize(neg, qi, 0);
}

function remNum(a: Num, b: Num): Num {
  if (a.tag === "nan" || b.tag === "nan") return NAN;
  if (b.tag === "fin" && b.c === 0n) return NAN;
  if (a.tag === "inf") return NAN;
  if (b.tag === "inf") return finalize(a.neg, a.c, a.e);
  const e = Math.min(a.e, b.e);
  const va = (a.neg ? -a.c : a.c) * pow10(a.e - e);
  const vb = (b.neg ? -b.c : b.c) * pow10(b.e - e);
  const absA = va < 0n ? -va : va;
  const absB = vb < 0n ? -vb : vb;
  if (digits(absA / absB) > prec) return NAN;
  const r = va % vb;
  if (r === 0n) return zeroNum(a.neg, e);
  return finalize(a.neg, r < 0n ? -r : r, e);
}

// Returns the value as a small integer if it is whole and within [lo, hi].
function smallWhole(x: Num, lo: number, hi: number): number | null {
  if (x.tag !== "fin") return null;
  if (x.c === 0n) return 0;
  let v: bigint;
  if (x.e >= 0) {
    if (digits(x.c) + x.e > 4) return null;
    v = x.c * pow10(x.e);
  } else {
    const d = -x.e;
    if (d > digits(x.c)) return null;
    if (x.c % pow10(d) !== 0n) return null;
    v = x.c / pow10(d);
  }
  const n = Number(v);
  const signed = x.neg ? -n : n;
  return signed >= lo && signed <= hi ? signed : null;
}

function powNum(a: Num, b: Num): Num {
  if (a.tag === "nan" || b.tag === "nan") return NAN;
  const k = smallWhole(b, -999, 999);
  if (k === null) return NAN;
  if (k === 0) {
    if (a.tag === "fin" && a.c === 0n) return NAN;
    return finalize(false, 1n, 0);
  }
  const m = Math.abs(k);
  const odd = m % 2 === 1;
  const negRes = a.neg && odd;
  if (a.tag === "inf") return k > 0 ? infNum(negRes) : zeroNum(negRes, 0);
  if (a.c === 0n) return k > 0 ? zeroNum(negRes, a.e * k) : infNum(negRes);
  if (k > 0) return finalize(negRes, a.c ** BigInt(k), a.e * k);
  return reciprocalPow(negRes, a.c, m, 0 - a.e * m);
}

// ---------- comparison ----------

function sgn(x: Num): number {
  if (x.tag === "nan") return 0;
  if (x.tag === "inf") return x.neg ? -1 : 1;
  if (x.c === 0n) return 0;
  return x.neg ? -1 : 1;
}

function magCmp(a: Fin, b: Fin): number {
  const A1 = a.e + digits(a.c) - 1;
  const A2 = b.e + digits(b.c) - 1;
  if (A1 !== A2) return A1 < A2 ? -1 : 1;
  const m = Math.min(a.e, b.e);
  const x = a.c * pow10(a.e - m);
  const y = b.c * pow10(b.e - m);
  return x < y ? -1 : x > y ? 1 : 0;
}

function cmpNum(a: Num, b: Num): number {
  if (a.tag === "nan" || b.tag === "nan") return 0;
  const sa = sgn(a);
  const sb = sgn(b);
  if (sa !== sb) return sa < sb ? -1 : 1;
  if (sa === 0) return 0;
  let mag: number;
  if (a.tag === "inf" || b.tag === "inf") {
    if (a.tag === "inf" && b.tag === "inf") mag = 0;
    else mag = a.tag === "inf" ? 1 : -1;
  } else {
    mag = magCmp(a, b);
  }
  return sa > 0 ? mag : -mag;
}

function minMax(a: Num, b: Num, isMax: boolean): Num {
  if (a.tag === "nan" || b.tag === "nan") return NAN;
  const c = cmpNum(a, b);
  const pick = isMax ? (c >= 0 ? a : b) : c <= 0 ? a : b;
  return roundNum(pick);
}

function cmpFn(a: Num, b: Num): Num {
  if (a.tag === "nan" || b.tag === "nan") return NAN;
  const r = cmpNum(a, b);
  if (r === 0) return zeroNum(false, 0);
  return { tag: "fin", neg: r < 0, c: 1n, e: 0 };
}

// ---------- functions ----------

function absNum(x: Num): Num {
  if (x.tag === "nan") return NAN;
  if (x.tag === "inf") return infNum(false);
  return finalize(false, x.c, x.e);
}

function roundFn(x: Num, kn: Num): Num {
  const k = smallWhole(kn, -99, 99);
  if (k === null || x.tag === "nan") return NAN;
  if (x.tag === "inf") return x;
  const E = -k;
  let q: bigint;
  if (x.e >= E) q = x.c * pow10(x.e - E);
  else q = roundDrop(x.neg, x.c, E - x.e, mode, false);
  if (digits(q) > prec) return NAN;
  return { tag: "fin", neg: x.neg, c: q, e: E };
}

function stripFn(x: Num): Num {
  if (x.tag !== "fin") return x;
  if (x.c === 0n) return zeroNum(x.neg, 0);
  let c = x.c;
  let e = x.e;
  while (c % 10n === 0n) {
    c /= 10n;
    e += 1;
  }
  return { tag: "fin", neg: x.neg, c, e };
}

function sqrtFn(x: Num): Num {
  if (x.tag === "nan") return NAN;
  if (x.tag === "inf") return x.neg ? NAN : infNum(false);
  if (x.c === 0n) return zeroNum(x.neg, Math.floor(x.e / 2));
  if (x.neg) return NAN;
  let c = x.c;
  let e = x.e;
  if (Math.abs(e % 2) === 1) {
    c *= 10n;
    e -= 1;
  }
  const I = e / 2; // exponent / 2 rounded down (e is even here)
  const s = isqrt(c);
  if (s * s === c) {
    const ex = exactHelper(s, I, I, prec);
    if (ex !== null) return finalize(false, ex.c, ex.e);
    const [q, e2] = roundCoef(false, s, I, prec, "HALF_EVEN", false);
    return finalize(false, q, e2);
  }
  let root = s;
  let N = c;
  let k = 0;
  while (digits(root) < prec + 2) {
    N *= 100n;
    k++;
    root = isqrt(N);
  }
  const [q, e2] = roundCoef(false, root, I - k, prec, "HALF_EVEN", root * root !== N);
  return finalize(false, q, e2);
}

function callFn(name: string, args: Num[]): Num {
  const arity = FUNCS.get(name);
  if (arity === undefined || arity !== args.length) fail();
  switch (name) {
    case "abs":
      return absNum(args[0]);
    case "neg":
      return flipNoRound(args[0]);
    case "round":
      return roundFn(args[0], args[1]);
    case "strip":
      return stripFn(args[0]);
    case "min":
      return minMax(args[0], args[1], false);
    case "max":
      return minMax(args[0], args[1], true);
    case "cmp":
      return cmpFn(args[0], args[1]);
    default:
      return sqrtFn(args[0]);
  }
}

// ---------- tokenizer and parser ----------

function tokenize(line: string): Tok[] {
  const out: Tok[] = [];
  let i = 0;
  while (i < line.length) {
    const ch = line[i];
    if (/\s/.test(ch)) {
      i++;
      continue;
    }
    const rest = line.slice(i);
    const mn = NUM_RE.exec(rest);
    if (mn) {
      out.push({ k: "num", s: mn[0] });
      i += mn[0].length;
      continue;
    }
    const mw = NAME_RE.exec(rest);
    if (mw) {
      out.push({ k: "name", s: mw[0] });
      i += mw[0].length;
      continue;
    }
    const mo = OP_RE.exec(rest);
    if (mo) {
      out.push({ k: "op", s: mo[0] });
      i += mo[0].length;
      continue;
    }
    fail();
  }
  return out;
}

class Parser {
  private pos = 0;

  constructor(private readonly toks: Tok[]) {}

  atEnd(): boolean {
    return this.pos >= this.toks.length;
  }

  private peek(): Tok | undefined {
    return this.toks[this.pos];
  }

  private isOp(s: string): boolean {
    const t = this.peek();
    return t !== undefined && t.k === "op" && t.s === s;
  }

  private next(): Tok {
    const t = this.peek();
    if (t === undefined) fail();
    this.pos++;
    return t;
  }

  private expectOp(s: string): void {
    if (!this.isOp(s)) fail();
    this.pos++;
  }

  parseExpr(): Num {
    let v = this.parseTerm();
    for (;;) {
      if (this.isOp("+")) {
        this.pos++;
        v = addNum(v, this.parseTerm(), false);
      } else if (this.isOp("-")) {
        this.pos++;
        v = addNum(v, this.parseTerm(), true);
      } else {
        return v;
      }
    }
  }

  private parseTerm(): Num {
    let v = this.parseUnary();
    for (;;) {
      if (this.isOp("*")) {
        this.pos++;
        v = mulNum(v, this.parseUnary());
      } else if (this.isOp("/")) {
        this.pos++;
        v = divNum(v, this.parseUnary());
      } else if (this.isOp("//")) {
        this.pos++;
        v = intDivNum(v, this.parseUnary());
      } else if (this.isOp("%")) {
        this.pos++;
        v = remNum(v, this.parseUnary());
      } else {
        return v;
      }
    }
  }

  private parseUnary(): Num {
    if (this.isOp("-")) {
      this.pos++;
      return negNum(this.parsePower());
    }
    if (this.isOp("+")) {
      this.pos++;
      return plusNum(this.parsePower());
    }
    return this.parsePower();
  }

  private parsePower(): Num {
    const base = this.parseAtom();
    if (this.isOp("^")) {
      this.pos++;
      return powNum(base, this.parseSignedPower());
    }
    return base;
  }

  private parseSignedPower(): Num {
    if (this.isOp("-")) {
      this.pos++;
      return negNum(this.parsePower());
    }
    if (this.isOp("+")) {
      this.pos++;
      return plusNum(this.parsePower());
    }
    return this.parsePower();
  }

  private parseAtom(): Num {
    const t = this.next();
    if (t.k === "num") return literal(t.s);
    if (t.k === "op" && t.s === "(") {
      const v = this.parseExpr();
      this.expectOp(")");
      return v;
    }
    if (t.k === "name") {
      if (!/^[A-Za-z]+$/.test(t.s)) fail();
      if (this.isOp("(")) {
        this.pos++;
        const args: Num[] = [];
        if (!this.isOp(")")) {
          args.push(this.parseExpr());
          while (this.isOp(",")) {
            this.pos++;
            args.push(this.parseExpr());
          }
        }
        this.expectOp(")");
        return callFn(t.s, args);
      }
      const low = t.s.toLowerCase();
      if (low === "nan") return NAN;
      if (low === "inf") return infNum(false);
      const v = vars.get(t.s);
      if (v === undefined) fail();
      return v;
    }
    fail();
  }
}

function evalTokens(toks: Tok[]): Num {
  const p = new Parser(toks);
  const v = p.parseExpr();
  if (!p.atEnd()) fail();
  return v;
}

// ---------- output formatting ----------

function fmt(x: Num): string {
  if (x.tag === "nan") return "NaN";
  if (x.tag === "inf") return x.neg ? "-Infinity" : "Infinity";
  const s = x.c.toString();
  const xe = x.e + s.length - 1;
  let body: string;
  if (x.e <= 0 && xe >= -6) {
    if (x.e === 0) {
      body = s;
    } else {
      const k = -x.e;
      const t = s.padStart(k + 1, "0");
      body = t.slice(0, t.length - k) + "." + t.slice(t.length - k);
    }
  } else {
    body = s[0] + (s.length > 1 ? "." + s.slice(1) : "") + "E" + (xe >= 0 ? "+" : "-") + String(Math.abs(xe));
  }
  return (x.neg ? "-" : "") + body;
}

// ---------- commands ----------

// Returns the output line, or null when the command prints nothing.
function runLine(line: string): string | null {
  const toks = tokenize(line);
  if (toks.length === 0) fail();
  const first = toks[0];

  if (first.k === "name" && first.s === "PREC") {
    if (toks.length !== 2 || toks[1].k !== "num" || !/^\d+$/.test(toks[1].s)) fail();
    const v = Number(toks[1].s);
    if (v < 1 || v > 60) fail();
    prec = v;
    return null;
  }

  if (first.k === "name" && first.s === "ROUND") {
    if (toks.length !== 2 || toks[1].k !== "name" || !MODES.has(toks[1].s)) fail();
    mode = toks[1].s as Mode;
    return null;
  }

  if (first.k === "name" && first.s === "LET") {
    if (toks.length < 3 || toks[1].k !== "name") fail();
    const name = toks[1].s;
    if (!/^[A-Za-z]+$/.test(name)) fail();
    const lower = name.toLowerCase();
    if (FUNCS.has(name) || lower === "nan" || lower === "inf") fail();
    const v = evalTokens(toks.slice(2));
    vars.set(name, v);
    return null;
  }

  return fmt(evalTokens(toks));
}

function main(): void {
  const text = readFileSync(0, "utf8");
  const lines = text.split("\n");
  if (lines.length > 0 && lines[lines.length - 1] === "") lines.pop();
  const out: string[] = [];
  for (const raw of lines) {
    const line = raw.endsWith("\r") ? raw.slice(0, -1) : raw;
    let res: string | null;
    try {
      res = runLine(line);
    } catch {
      res = "ERROR";
    }
    if (res !== null) out.push(res);
  }
  process.stdout.write(out.length > 0 ? out.join("\n") + "\n" : "");
}

main();
