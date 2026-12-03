"use strict";
var __createBinding = (this && this.__createBinding) || (Object.create ? (function(o, m, k, k2) {
    if (k2 === undefined) k2 = k;
    var desc = Object.getOwnPropertyDescriptor(m, k);
    if (!desc || ("get" in desc ? !m.__esModule : desc.writable || desc.configurable)) {
      desc = { enumerable: true, get: function() { return m[k]; } };
    }
    Object.defineProperty(o, k2, desc);
}) : (function(o, m, k, k2) {
    if (k2 === undefined) k2 = k;
    o[k2] = m[k];
}));
var __setModuleDefault = (this && this.__setModuleDefault) || (Object.create ? (function(o, v) {
    Object.defineProperty(o, "default", { enumerable: true, value: v });
}) : function(o, v) {
    o["default"] = v;
});
var __importStar = (this && this.__importStar) || (function () {
    var ownKeys = function(o) {
        ownKeys = Object.getOwnPropertyNames || function (o) {
            var ar = [];
            for (var k in o) if (Object.prototype.hasOwnProperty.call(o, k)) ar[ar.length] = k;
            return ar;
        };
        return ownKeys(o);
    };
    return function (mod) {
        if (mod && mod.__esModule) return mod;
        var result = {};
        if (mod != null) for (var k = ownKeys(mod), i = 0; i < k.length; i++) if (k[i] !== "default") __createBinding(result, mod, k[i]);
        __setModuleDefault(result, mod);
        return result;
    };
})();
Object.defineProperty(exports, "__esModule", { value: true });
const fs = __importStar(require("node:fs"));
// ============================================================================
// Errors
// ============================================================================
class QErr extends Error {
    kind;
    constructor(kind) {
        super(kind);
        this.kind = kind;
    }
}
function fail(kind) {
    throw new QErr(kind);
}
const ZERO = { n: 0n, d: 1n };
const ONE = { n: 1n, d: 1n };
const MINUS_ONE = { n: -1n, d: 1n };
function mk(n, d) {
    if (d === 0n)
        fail('DIVZERO');
    if (d < 0n) {
        n = -n;
        d = -d;
    }
    let a = n < 0n ? -n : n;
    let b = d;
    while (b !== 0n) {
        const t = a % b;
        a = b;
        b = t;
    }
    if (a > 1n) {
        n /= a;
        d /= a;
    }
    return { n, d };
}
function fAdd(a, b) {
    return mk(a.n * b.d + b.n * a.d, a.d * b.d);
}
function fSub(a, b) {
    return mk(a.n * b.d - b.n * a.d, a.d * b.d);
}
function fMul(a, b) {
    return mk(a.n * b.n, a.d * b.d);
}
// Caller guarantees b != 0.
function fDiv(a, b) {
    return mk(a.n * b.d, a.d * b.n);
}
function fNeg(a) {
    return { n: -a.n, d: a.d };
}
function fAbs(a) {
    return { n: a.n < 0n ? -a.n : a.n, d: a.d };
}
function fEq(a, b) {
    return a.n === b.n && a.d === b.d;
}
function fStr(a) {
    return a.d === 1n ? a.n.toString() : `(${a.n}/${a.d})`;
}
// ============================================================================
// Dimensions
// ============================================================================
const BASE_UNITS = ['m', 'kg', 's', 'A', 'K', 'mol', 'bit'];
function zeroDim() {
    return BASE_UNITS.map(() => ZERO);
}
function baseDim(i) {
    return BASE_UNITS.map((_, j) => (j === i ? ONE : ZERO));
}
function dimAdd(a, b) {
    return a.map((x, i) => fAdd(x, b[i]));
}
function dimSub(a, b) {
    return a.map((x, i) => fSub(x, b[i]));
}
function dimScale(a, f) {
    return a.map((x) => fMul(x, f));
}
function dimEq(a, b) {
    return a.every((x, i) => fEq(x, b[i]));
}
function dimIsZero(a) {
    return a.every((x) => x.n === 0n);
}
function dimStr(a) {
    let s = '';
    for (let i = 0; i < a.length; i++) {
        const e = a[i];
        if (e.n === 0n)
            continue;
        s += ' ' + BASE_UNITS[i];
        if (!(e.n === 1n && e.d === 1n))
            s += '^' + fStr(e);
    }
    return s;
}
// ============================================================================
// State
// ============================================================================
const units = new Map();
BASE_UNITS.forEach((name, i) => units.set(name, { v: ONE, dim: baseDim(i) }));
const prefixes = new Map();
const vars = new Map();
// Unit reading: exact name; else one prefix + exact unit (longest prefix);
// else if name ends in 's' and is longer than 1, drop it and try again once.
function tryOnce(name) {
    const e = units.get(name);
    if (e !== undefined)
        return e;
    for (let i = name.length - 1; i >= 1; i--) {
        const p = prefixes.get(name.slice(0, i));
        if (p === undefined)
            continue;
        const u = units.get(name.slice(i));
        if (u !== undefined)
            return { v: fMul(p, u.v), dim: u.dim };
    }
    return undefined;
}
function resolveUnit(name) {
    const r = tryOnce(name);
    if (r !== undefined)
        return r;
    if (name.length > 1 && name.endsWith('s'))
        return tryOnce(name.slice(0, -1));
    return undefined;
}
// ============================================================================
// Integer roots, powers
// ============================================================================
// Floor of the k-th root of x >= 0, or null if x is not a perfect k-th power.
function exactIntRoot(x, k) {
    if (x < 2n)
        return x;
    const K = BigInt(k);
    const bits = x.toString(2).length;
    let r = 1n << BigInt(Math.ceil(bits / k));
    for (;;) {
        const nr = ((K - 1n) * r + x / r ** (K - 1n)) / K;
        if (nr >= r)
            break;
        r = nr;
    }
    return r ** K === x ? r : null;
}
function powInt(v, k) {
    if (k === 0)
        return ONE;
    if (v.n === 0n) {
        if (k < 0)
            fail('DIVZERO');
        return ZERO;
    }
    const K = BigInt(Math.abs(k));
    const n = v.n ** K;
    const d = v.d ** K;
    return k > 0 ? mk(n, d) : mk(d, n);
}
// v ^ (p/q) with q in 2..9, p != 0 (p/q reduced).
function powRat(v, e) {
    const p = e.n;
    const q = Number(e.d);
    if (v.n === 0n) {
        if (p > 0n)
            return ZERO;
        fail('DIVZERO');
    }
    if (v.n < 0n && q % 2 === 0)
        fail('DOMAIN');
    const an = v.n < 0n ? -v.n : v.n;
    const rn = exactIntRoot(an, q);
    const rd = exactIntRoot(v.d, q);
    if (rn === null || rd === null)
        fail('IRRATIONAL');
    const r = mk(v.n < 0n ? -rn : rn, rd);
    return powInt(r, Number(p));
}
function powQ(b, e) {
    const v = e.d === 1n ? powInt(b.v, Number(e.n)) : powRat(b.v, e);
    return { v, dim: dimScale(b.dim, e) };
}
// ============================================================================
// Number literals and formatting
// ============================================================================
function parseNumLit(s) {
    const m = /^(\d+)(?:\.(\d+))?(?:e([+-]?)(\d+))?$/.exec(s);
    if (m === null)
        fail('SYNTAX');
    const ip = m[1];
    const fp = m[2] ?? '';
    let n = BigInt(ip + fp);
    let d = 10n ** BigInt(fp.length);
    if (m[4] !== undefined) {
        const p = 10n ** BigInt(m[4]);
        if (m[3] === '-')
            d *= p;
        else
            n *= p;
    }
    return mk(n, d);
}
function cmpPow10(n, d, E) {
    // compares n/d with 10^E
    if (E >= 0) {
        const r = d * 10n ** BigInt(E);
        return n < r ? -1 : n > r ? 1 : 0;
    }
    const l = n * 10n ** BigInt(-E);
    return l < d ? -1 : l > d ? 1 : 0;
}
// For n/d > 0: returns M, E with M having 12 digits (or M = 10^11 after carry),
// such that value rounded to 12 significant digits (half to even) = M * 10^(E-11).
function round12(n, d) {
    let E = n.toString().length - d.toString().length;
    while (cmpPow10(n, d, E + 1) >= 0)
        E++;
    while (cmpPow10(n, d, E) < 0)
        E--;
    const p = E - 11;
    let num = n;
    let den = d;
    if (p >= 0)
        den = d * 10n ** BigInt(p);
    else
        num = n * 10n ** BigInt(-p);
    let M = num / den;
    const rem = num - M * den;
    const t = 2n * rem;
    if (t > den || (t === den && M % 2n === 1n))
        M += 1n;
    if (M === 10n ** 12n) {
        M = 10n ** 11n;
        E += 1;
    }
    return { M, E };
}
function formatNumber(x) {
    if (x.n === 0n)
        return '0';
    const neg = x.n < 0n;
    const { M, E } = round12(neg ? -x.n : x.n, x.d);
    const full = M.toString();
    const sign = neg ? '-' : '';
    if (E < -6 || E > 14) {
        const sig = full.replace(/0+$/, '');
        const mant = sig.length > 1 ? sig[0] + '.' + sig.slice(1) : sig;
        return sign + mant + 'e' + E;
    }
    let ip;
    let fp;
    if (E >= 0) {
        if (E >= 11) {
            ip = full + '0'.repeat(E - 11);
            fp = '';
        }
        else {
            ip = full.slice(0, E + 1);
            fp = full.slice(E + 1);
        }
    }
    else {
        ip = '0';
        fp = '0'.repeat(-E - 1) + full;
    }
    fp = fp.replace(/0+$/, '');
    return sign + ip + (fp.length > 0 ? '.' + fp : '');
}
// X / 10^S in plain decimal notation, no trailing zeros. X >= 0.
function decimalPlain(X, S) {
    if (S === 0)
        return X.toString();
    const scale = 10n ** BigInt(S);
    const ip = X / scale;
    const fp = (X % scale).toString().padStart(S, '0').replace(/0+$/, '');
    return fp.length > 0 ? `${ip}.${fp}` : ip.toString();
}
function isDigit(c) {
    return c !== undefined && c >= '0' && c <= '9';
}
function isLetter(c) {
    return c !== undefined && ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'));
}
function tokenize(line) {
    const toks = [];
    const len = line.length;
    let i = 0;
    while (i < len) {
        const c = line[i];
        if (c === ' ' || c === '\t' || c === '\r') {
            i++;
            continue;
        }
        if (isDigit(c)) {
            let j = i;
            while (isDigit(line[j]))
                j++;
            if (line[j] === '.' && isDigit(line[j + 1])) {
                j++;
                while (isDigit(line[j]))
                    j++;
            }
            if (line[j] === 'e') {
                if (isDigit(line[j + 1])) {
                    j += 1;
                    while (isDigit(line[j]))
                        j++;
                }
                else if ((line[j + 1] === '+' || line[j + 1] === '-') && isDigit(line[j + 2])) {
                    j += 2;
                    while (isDigit(line[j]))
                        j++;
                }
            }
            toks.push({ t: 'num', s: line.slice(i, j) });
            i = j;
            continue;
        }
        if (isLetter(c)) {
            let j = i;
            while (isLetter(line[j]))
                j++;
            toks.push({ t: 'word', s: line.slice(i, j) });
            i = j;
            continue;
        }
        if (c === '$') {
            let j = i + 1;
            while (isLetter(line[j]))
                j++;
            if (j === i + 1)
                fail('SYNTAX');
            toks.push({ t: 'var', s: line.slice(i, j) });
            i = j;
            continue;
        }
        if ('+-*/^()=,'.includes(c)) {
            toks.push({ t: 'op', s: c });
            i++;
            continue;
        }
        fail('SYNTAX');
    }
    return toks;
}
const RESERVED = new Set(['per', 'IN']);
class Parser {
    toks;
    pos = 0;
    constructor(toks) {
        this.toks = toks;
    }
    peek() {
        return this.toks[this.pos];
    }
    // operator text at the current position, or ''
    opAt() {
        const t = this.peek();
        return t !== undefined && t.t === 'op' ? t.s : '';
    }
    // word text at the current position, or ''
    wordAt() {
        const t = this.peek();
        return t !== undefined && t.t === 'word' ? t.s : '';
    }
    expectOp(s) {
        if (this.opAt() !== s)
            fail('SYNTAX');
        this.pos++;
    }
    atEnd() {
        return this.pos >= this.toks.length;
    }
    parseSum() {
        let e = this.parseProduct();
        for (;;) {
            const op = this.opAt();
            if (op !== '+' && op !== '-')
                break;
            this.pos++;
            const r = this.parseProduct();
            e = { k: 'bin', op, l: e, r };
        }
        return e;
    }
    parseProduct() {
        let e = this.parseFactor();
        for (;;) {
            let op = this.opAt();
            if (op === '*' || op === '/') {
                this.pos++;
            }
            else if (this.wordAt() === 'per') {
                this.pos++;
                op = '/';
            }
            else {
                break;
            }
            const r = this.parseFactor();
            e = { k: 'bin', op: op, l: e, r };
        }
        return e;
    }
    parseFactor() {
        const op = this.opAt();
        if (op === '-') {
            this.pos++;
            return { k: 'neg', e: this.parseFactor() };
        }
        if (op === '+') {
            this.pos++;
            return this.parseFactor();
        }
        return this.parseJuxta();
    }
    parseJuxta() {
        let e = this.parsePower();
        for (;;) {
            const t = this.peek();
            if (t === undefined)
                break;
            if (t.t === 'num')
                fail('SYNTAX');
            const startsAtom = t.t === 'var' ||
                (t.t === 'op' && t.s === '(') ||
                (t.t === 'word' && t.s !== 'per' && t.s !== 'IN');
            if (!startsAtom)
                break;
            const r = this.parsePower();
            e = { k: 'bin', op: '*', l: e, r };
        }
        return e;
    }
    parsePower() {
        const a = this.parseAtom();
        if (this.opAt() === '^') {
            this.pos++;
            const ex = this.parseExponent();
            return { k: 'pow', b: a, e: ex };
        }
        return a;
    }
    parseAtom() {
        const t = this.peek();
        if (t === undefined)
            fail('SYNTAX');
        this.pos++;
        if (t.t === 'num')
            return { k: 'num', v: parseNumLit(t.s) };
        if (t.t === 'var')
            return { k: 'var', name: t.s };
        if (t.t === 'op') {
            if (t.s !== '(')
                fail('SYNTAX');
            const e = this.parseSum();
            this.expectOp(')');
            return e;
        }
        // word
        if ((t.s === 'sqrt' || t.s === 'abs') && this.opAt() === '(') {
            this.pos++;
            const e = this.parseSum();
            this.expectOp(')');
            return { k: 'fn', f: t.s, e };
        }
        if (RESERVED.has(t.s))
            fail('SYNTAX');
        return { k: 'unit', name: t.s };
    }
    parseExponent() {
        const t = this.peek();
        if ((t !== undefined && t.t === 'num') || this.opAt() === '-') {
            let neg = false;
            if (this.opAt() === '-') {
                neg = true;
                this.pos++;
            }
            const nt = this.peek();
            if (nt === undefined || nt.t !== 'num' || !/^\d+$/.test(nt.s))
                fail('SYNTAX');
            this.pos++;
            let v = BigInt(nt.s);
            if (neg)
                v = -v;
            if (v < -60n || v > 60n)
                fail('SYNTAX');
            return { n: v, d: 1n };
        }
        if (this.opAt() === '(') {
            this.pos++;
            let neg = false;
            if (this.opAt() === '-') {
                neg = true;
                this.pos++;
            }
            const a = this.peek();
            if (a === undefined || a.t !== 'num' || !/^\d+$/.test(a.s))
                fail('SYNTAX');
            this.pos++;
            this.expectOp('/');
            const b = this.peek();
            if (b === undefined || b.t !== 'num' || !/^\d+$/.test(b.s))
                fail('SYNTAX');
            this.pos++;
            this.expectOp(')');
            let p = BigInt(a.s);
            if (neg)
                p = -p;
            const q = BigInt(b.s);
            if (q === 0n)
                fail('SYNTAX');
            const f = mk(p, q);
            if (f.d > 9n)
                fail('SYNTAX');
            if (f.n < -60n * f.d || f.n > 60n * f.d)
                fail('SYNTAX');
            return f;
        }
        fail('SYNTAX');
    }
}
function isPlainName(t) {
    return t !== undefined && t.t === 'word' && !RESERVED.has(t.s);
}
function parseCommand(line) {
    const toks = tokenize(line);
    if (toks.length === 0)
        return null;
    const head = toks[0];
    if (head.t !== 'word')
        fail('SYNTAX');
    const p = new Parser(toks);
    switch (head.s) {
        case 'UNIT': {
            const nt = toks[1];
            if (!isPlainName(nt) || !/^[A-Za-z]{1,12}$/.test(nt.s))
                fail('SYNTAX');
            const eq = toks[2];
            if (eq === undefined || eq.t !== 'op' || eq.s !== '=')
                fail('SYNTAX');
            p.pos = 3;
            const expr = p.parseSum();
            if (!p.atEnd())
                fail('SYNTAX');
            return { kind: 'UNIT', name: nt.s, expr };
        }
        case 'PREFIX': {
            const nt = toks[1];
            if (!isPlainName(nt) || !/^[A-Za-z]+$/.test(nt.s))
                fail('SYNTAX');
            const eq = toks[2];
            if (eq === undefined || eq.t !== 'op' || eq.s !== '=')
                fail('SYNTAX');
            p.pos = 3;
            const expr = p.parseSum();
            if (!p.atEnd())
                fail('SYNTAX');
            return { kind: 'PREFIX', name: nt.s, expr };
        }
        case 'LET': {
            const nt = toks[1];
            if (nt === undefined || nt.t !== 'var')
                fail('SYNTAX');
            const eq = toks[2];
            if (eq === undefined || eq.t !== 'op' || eq.s !== '=')
                fail('SYNTAX');
            p.pos = 3;
            const expr = p.parseSum();
            if (!p.atEnd())
                fail('SYNTAX');
            return { kind: 'LET', name: nt.s, expr };
        }
        case 'SHOW': {
            p.pos = 1;
            const expr = p.parseSum();
            let list = null;
            if (p.wordAt() === 'IN') {
                p.pos++;
                list = [];
                for (;;) {
                    const ut = toks[p.pos];
                    if (!isPlainName(ut))
                        fail('SYNTAX');
                    list.push(ut.s);
                    p.pos++;
                    if (p.atEnd())
                        break;
                    p.expectOp(',');
                }
            }
            if (!p.atEnd())
                fail('SYNTAX');
            return { kind: 'SHOW', expr, units: list };
        }
        default:
            fail('SYNTAX');
    }
}
// NAME checks: every unit and variable reference must resolve.
function checkNames(e) {
    switch (e.k) {
        case 'num':
            return;
        case 'unit':
            if (resolveUnit(e.name) === undefined)
                fail('NAME');
            return;
        case 'var':
            if (!vars.has(e.name))
                fail('NAME');
            return;
        case 'neg':
            checkNames(e.e);
            return;
        case 'pow':
            checkNames(e.b);
            return;
        case 'fn':
            checkNames(e.e);
            return;
        case 'bin':
            checkNames(e.l);
            checkNames(e.r);
            return;
    }
}
function evalExpr(e) {
    switch (e.k) {
        case 'num':
            return { v: e.v, dim: zeroDim() };
        case 'unit': {
            const u = resolveUnit(e.name);
            if (u === undefined)
                fail('NAME');
            return { v: u.v, dim: u.dim };
        }
        case 'var': {
            const q = vars.get(e.name);
            if (q === undefined)
                fail('NAME');
            return { v: q.v, dim: q.dim };
        }
        case 'neg': {
            const x = evalExpr(e.e);
            return { v: fNeg(x.v), dim: x.dim };
        }
        case 'bin': {
            const l = evalExpr(e.l);
            const r = evalExpr(e.r);
            switch (e.op) {
                case '+':
                case '-':
                    if (!dimEq(l.dim, r.dim))
                        fail('DIMENSION');
                    return {
                        v: e.op === '+' ? fAdd(l.v, r.v) : fSub(l.v, r.v),
                        dim: l.dim,
                    };
                case '*':
                    return { v: fMul(l.v, r.v), dim: dimAdd(l.dim, r.dim) };
                case '/':
                    if (r.v.n === 0n)
                        fail('DIVZERO');
                    return { v: fDiv(l.v, r.v), dim: dimSub(l.dim, r.dim) };
            }
            break;
        }
        case 'pow': {
            const b = evalExpr(e.b);
            return powQ(b, e.e);
        }
        case 'fn': {
            const x = evalExpr(e.e);
            if (e.f === 'sqrt')
                return powQ(x, { n: 1n, d: 2n });
            return { v: fAbs(x.v), dim: x.dim };
        }
    }
    throw new Error('unreachable');
}
// Returns the output line for the command, or null when it prints nothing.
function execute(cmd) {
    switch (cmd.kind) {
        case 'UNIT': {
            if (units.has(cmd.name))
                fail('NAME');
            checkNames(cmd.expr);
            const q = evalExpr(cmd.expr);
            units.set(cmd.name, q);
            return null;
        }
        case 'PREFIX': {
            if (prefixes.has(cmd.name))
                fail('NAME');
            checkNames(cmd.expr);
            const q = evalExpr(cmd.expr);
            if (!dimIsZero(q.dim))
                fail('DIMENSION');
            if (q.v.n === 0n)
                fail('DIVZERO');
            prefixes.set(cmd.name, q.v);
            return null;
        }
        case 'LET': {
            checkNames(cmd.expr);
            const q = evalExpr(cmd.expr);
            vars.set(cmd.name, q);
            return null;
        }
        case 'SHOW': {
            checkNames(cmd.expr);
            const targets = [];
            if (cmd.units !== null) {
                for (const name of cmd.units) {
                    const q = resolveUnit(name);
                    if (q === undefined)
                        fail('NAME');
                    targets.push({ name, q });
                }
            }
            const val = evalExpr(cmd.expr);
            if (cmd.units === null) {
                return formatNumber(val.v) + dimStr(val.dim);
            }
            return formatIn(val, targets);
        }
    }
}
function formatIn(val, targets) {
    const k = targets.length;
    if (k === 1) {
        const t = targets[0];
        if (!dimEq(val.dim, t.q.dim))
            fail('DIMENSION');
        if (t.q.v.n === 0n)
            fail('DIVZERO');
        return formatNumber(fDiv(val.v, t.q.v)) + ' ' + t.name;
    }
    // several units
    if (!dimEq(val.dim, targets[0].q.dim))
        fail('DIMENSION');
    for (let i = 1; i < k; i++) {
        if (!dimEq(targets[i].q.dim, targets[0].q.dim))
            fail('UNITS');
    }
    for (let i = 0; i < k - 1; i++) {
        const big = targets[i].q.v;
        const small = targets[i + 1].q.v;
        if (small.n === 0n)
            fail('UNITS');
        const r = fDiv(big, small);
        if (r.d !== 1n || r.n <= 0n)
            fail('UNITS');
    }
    const last = targets[k - 1].q.v;
    // whole-number multiples of the last unit (each is an exact integer)
    const multiples = [];
    for (let i = 0; i < k - 1; i++) {
        const m = fDiv(targets[i].q.v, last);
        multiples.push(m.n);
    }
    const neg = val.v.n < 0n;
    let scaled = 0n;
    let S = 0;
    if (val.v.n !== 0n) {
        const A = fDiv({ n: val.v.n < 0n ? -val.v.n : val.v.n, d: val.v.d }, last);
        const { M, E } = round12(A.n, A.d);
        S = Math.max(0, 11 - E);
        scaled = M * 10n ** BigInt(Math.max(E - 11, 0));
    }
    const scale = 10n ** BigInt(S);
    let rem = scaled;
    const parts = [];
    for (let i = 0; i < k - 1; i++) {
        const unitScaled = multiples[i] * scale;
        const cnt = rem / unitScaled;
        rem -= cnt * unitScaled;
        if (cnt > 0n)
            parts.push(cnt.toString() + ' ' + targets[i].name);
    }
    parts.push(decimalPlain(rem, S) + ' ' + targets[k - 1].name);
    const body = parts.join(' ');
    return neg ? '-' + body : body;
}
// ============================================================================
// Main
// ============================================================================
const input = fs.readFileSync(0, 'utf8');
const out = [];
for (const line of input.split('\n')) {
    try {
        const cmd = parseCommand(line);
        if (cmd === null)
            continue;
        const res = execute(cmd);
        if (res !== null)
            out.push(res);
    }
    catch (e) {
        if (e instanceof QErr) {
            out.push('ERROR ' + e.kind);
        }
        else {
            throw e;
        }
    }
}
if (out.length > 0) {
    process.stdout.write(out.join('\n') + '\n');
}
