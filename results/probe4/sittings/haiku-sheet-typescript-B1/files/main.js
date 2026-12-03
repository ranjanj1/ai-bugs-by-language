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
const node_worker_threads_1 = require("node:worker_threads");
const E_NUM = { e: '#NUM!' };
const E_VALUE = { e: '#VALUE!' };
const E_DIV0 = { e: '#DIV/0!' };
const E_SYNTAX = { e: '#SYNTAX!' };
const E_CYCLE = { e: '#CYCLE!' };
const MAX64 = 9223372036854775807n;
const MIN64 = -9223372036854775808n;
function isErr(v) {
    return typeof v === 'object' && v !== null;
}
function fits(x) {
    return x >= MIN64 && x <= MAX64;
}
function numOrErr(x) {
    return fits(x) ? x : E_NUM;
}
const INT_RE = /^-?[0-9]+$/;
// Arithmetic conversion: empty 0, TRUE 1, FALSE 0, whole-number text, else #VALUE!.
function toNum(v) {
    if (v === null)
        return 0n;
    if (typeof v === 'bigint')
        return v;
    if (typeof v === 'boolean')
        return v ? 1n : 0n;
    if (typeof v === 'string') {
        if (!INT_RE.test(v))
            return E_VALUE;
        return numOrErr(BigInt(v));
    }
    return v;
}
// Text conversion of a non-error value.
function toText(v) {
    if (v === null)
        return '';
    if (typeof v === 'bigint')
        return v.toString();
    if (typeof v === 'boolean')
        return v ? 'TRUE' : 'FALSE';
    if (typeof v === 'string')
        return v;
    return v.e;
}
// Truth-value conversion used by IF, AND, OR, NOT.
function truth(v) {
    if (v === null)
        return false;
    if (typeof v === 'bigint')
        return v !== 0n;
    if (typeof v === 'boolean')
        return v;
    if (typeof v === 'string')
        return E_VALUE;
    return v;
}
// Compare strings by Unicode code point.
function cmpStr(a, b) {
    let i = 0;
    let j = 0;
    while (i < a.length && j < b.length) {
        const x = a.codePointAt(i);
        const y = b.codePointAt(j);
        if (x !== y)
            return x < y ? -1 : 1;
        i += x > 0xffff ? 2 : 1;
        j += y > 0xffff ? 2 : 1;
    }
    if (i < a.length)
        return 1;
    if (j < b.length)
        return -1;
    return 0;
}
function rank(v) {
    if (typeof v === 'bigint')
        return 0;
    if (typeof v === 'string')
        return 1;
    return 2;
}
function zeroLike(v) {
    if (v === null)
        return null;
    if (typeof v === 'bigint')
        return 0n;
    if (typeof v === 'string')
        return '';
    if (typeof v === 'boolean')
        return false;
    return v;
}
// Compare two non-error values. Empty counts as the zero of the other kind.
function cmpVal(a0, b0) {
    let a = a0;
    let b = b0;
    if (a === null) {
        if (b === null)
            return 0;
        a = zeroLike(b);
    }
    else if (b === null) {
        b = zeroLike(a);
    }
    const ra = rank(a);
    const rb = rank(b);
    if (ra !== rb)
        return ra < rb ? -1 : 1;
    if (typeof a === 'bigint' && typeof b === 'bigint')
        return a < b ? -1 : a > b ? 1 : 0;
    if (typeof a === 'string' && typeof b === 'string')
        return cmpStr(a, b);
    if (typeof a === 'boolean' && typeof b === 'boolean')
        return a === b ? 0 : a ? 1 : -1;
    return 0;
}
function cmpOp(op, a, b) {
    const c = cmpVal(a, b);
    switch (op) {
        case '=':
            return c === 0;
        case '<>':
            return c !== 0;
        case '<':
            return c < 0;
        case '<=':
            return c <= 0;
        case '>':
            return c > 0;
        default:
            return c >= 0;
    }
}
// ============================================================================
// Cell references
// ============================================================================
// key = row * 1000 + col, col in 1..702, row in 1..999. Numeric order = row-major order.
function keyOf(col, row) {
    return row * 1000 + col;
}
function colNum(letters) {
    if (letters.length === 1)
        return letters.charCodeAt(0) - 64;
    return (letters.charCodeAt(0) - 64) * 26 + (letters.charCodeAt(1) - 64);
}
function colName(c) {
    if (c <= 26)
        return String.fromCharCode(64 + c);
    const a = Math.floor((c - 1) / 26);
    const b = c - 26 * a;
    return String.fromCharCode(64 + a) + String.fromCharCode(64 + b);
}
function cellName(k) {
    return colName(k % 1000) + String(Math.floor(k / 1000));
}
const NAME_RE = /^([A-Z]{1,2})([1-9][0-9]{0,2})$/;
function keyFromName(name) {
    const m = NAME_RE.exec(name);
    return keyOf(colNum(m[1]), Number(m[2]));
}
// ============================================================================
// Cell records
// ============================================================================
// Evaluation states of a formula cell (valid only when rec.epoch === epoch).
const ST_CALL = 1; // being evaluated (on the call stack)
const ST_PENDING = 2; // finished, waiting for its component root
const ST_FINAL = 3;
// Incremented on every SET: all memoized results become stale.
let epoch = 0;
// Largest magnitude for the JS-number fast path of SUM. With at most a few
// thousand cells per formula, partial sums of such values stay exact.
const FAST_LIM = 1073741824n; // 2^30
function smallInt(v) {
    return typeof v === 'bigint' && v <= FAST_LIM && v >= -FAST_LIM ? Number(v) : NaN;
}
// One record per cell that is ever named. Records are never removed, so
// formula trees can hold direct references to them.
const recs = new Map();
function recOf(key) {
    let r = recs.get(key);
    if (r === undefined) {
        r = {
            key,
            present: false,
            formula: false,
            syntax: false,
            ast: null,
            value: null,
            fast: NaN,
            epoch: -1,
            status: 0,
            index: 0,
            low: 0,
            self: false,
            result: null,
        };
        recs.set(key, r);
    }
    return r;
}
// Non-empty cells in row-major order.
let sorted = [];
// First index in `sorted` whose key is >= key.
function lowerBound(key) {
    let lo = 0;
    let hi = sorted.length;
    while (lo < hi) {
        const mid = (lo + hi) >> 1;
        if (sorted[mid].key < key)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo;
}
function insertSorted(rec) {
    sorted.splice(lowerBound(rec.key), 0, rec);
}
function removeSorted(rec) {
    const i = lowerBound(rec.key);
    if (sorted[i] === rec)
        sorted.splice(i, 1);
}
class FormulaSyntax extends Error {
}
function isDigit(c) {
    return c >= '0' && c <= '9';
}
function isLetter(c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}
function tokenize(src) {
    const toks = [];
    const n = src.length;
    let i = 0;
    while (i < n) {
        const c = src[i];
        if (c === ' ') {
            i++;
            continue;
        }
        if (isDigit(c)) {
            let j = i + 1;
            while (j < n && isDigit(src[j]))
                j++;
            toks.push({ t: 'num', s: src.slice(i, j) });
            i = j;
            continue;
        }
        if (c === '"') {
            let j = i + 1;
            let s = '';
            for (;;) {
                if (j >= n)
                    throw new FormulaSyntax();
                if (src[j] === '"') {
                    if (j + 1 < n && src[j + 1] === '"') {
                        s += '"';
                        j += 2;
                        continue;
                    }
                    j++;
                    break;
                }
                s += src[j];
                j++;
            }
            toks.push({ t: 'str', s });
            i = j;
            continue;
        }
        if (isLetter(c)) {
            let j = i;
            while (j < n && isLetter(src[j]))
                j++;
            const letters = src.slice(i, j);
            let k = j;
            while (k < n && isDigit(src[k]))
                k++;
            if (k > j) {
                const digits = src.slice(j, k);
                if (!/^[A-Z]{1,2}$/.test(letters) || !/^[1-9][0-9]{0,2}$/.test(digits)) {
                    throw new FormulaSyntax();
                }
                toks.push({ t: 'cell', key: keyOf(colNum(letters), Number(digits)) });
                i = k;
                continue;
            }
            const up = letters.toUpperCase();
            if (up === 'TRUE' || up === 'FALSE')
                toks.push({ t: 'bool', v: up === 'TRUE' });
            else
                toks.push({ t: 'id', s: up });
            i = j;
            continue;
        }
        const two = src.slice(i, i + 2);
        if (two === '<>' || two === '<=' || two === '>=') {
            toks.push({ t: 'op', s: two });
            i += 2;
            continue;
        }
        if ('=<>+-*/%^&(),:'.includes(c)) {
            toks.push({ t: 'op', s: c });
            i++;
            continue;
        }
        throw new FormulaSyntax();
    }
    return toks;
}
const INF = Number.POSITIVE_INFINITY;
const FUNCS = new Map([
    ['SUM', { min: 1, max: INF, rangeFrom: 0 }],
    ['MIN', { min: 1, max: INF, rangeFrom: 0 }],
    ['MAX', { min: 1, max: INF, rangeFrom: 0 }],
    ['COUNT', { min: 1, max: INF, rangeFrom: 0 }],
    ['TEXTJOIN', { min: 2, max: INF, rangeFrom: 1 }],
    ['IF', { min: 2, max: 3, rangeFrom: INF }],
    ['IFERROR', { min: 2, max: 2, rangeFrom: INF }],
    ['AND', { min: 1, max: INF, rangeFrom: INF }],
    ['OR', { min: 1, max: INF, rangeFrom: INF }],
    ['NOT', { min: 1, max: 1, rangeFrom: INF }],
    ['ABS', { min: 1, max: 1, rangeFrom: INF }],
    ['LEN', { min: 1, max: 1, rangeFrom: INF }],
    ['UPPER', { min: 1, max: 1, rangeFrom: INF }],
    ['MID', { min: 3, max: 3, rangeFrom: INF }],
]);
const CMP_OPS = new Set(['=', '<>', '<', '<=', '>', '>=']);
class Parser {
    toks;
    p = 0;
    constructor(toks) {
        this.toks = toks;
    }
    parse() {
        const e = this.cmp();
        if (this.p !== this.toks.length)
            throw new FormulaSyntax();
        return e;
    }
    peekOp(s) {
        const t = this.toks[this.p];
        return t !== undefined && t.t === 'op' && t.s === s;
    }
    expectOp(s) {
        if (!this.peekOp(s))
            throw new FormulaSyntax();
        this.p++;
    }
    cmp() {
        let left = this.concat();
        for (;;) {
            const t = this.toks[this.p];
            if (t === undefined || t.t !== 'op' || !CMP_OPS.has(t.s))
                return left;
            this.p++;
            const right = this.concat();
            left = { k: 'bin', op: t.s, a: left, b: right };
        }
    }
    concat() {
        let left = this.sum();
        while (this.peekOp('&')) {
            this.p++;
            const right = this.sum();
            left = { k: 'bin', op: '&', a: left, b: right };
        }
        return left;
    }
    sum() {
        let left = this.prod();
        for (;;) {
            const t = this.toks[this.p];
            if (t === undefined || t.t !== 'op' || (t.s !== '+' && t.s !== '-'))
                return left;
            this.p++;
            const right = this.prod();
            left = { k: 'bin', op: t.s, a: left, b: right };
        }
    }
    prod() {
        let left = this.unary();
        for (;;) {
            const t = this.toks[this.p];
            if (t === undefined || t.t !== 'op' || (t.s !== '*' && t.s !== '/' && t.s !== '%'))
                return left;
            this.p++;
            const right = this.unary();
            left = { k: 'bin', op: t.s, a: left, b: right };
        }
    }
    unary() {
        const t = this.toks[this.p];
        if (t !== undefined && t.t === 'op' && (t.s === '+' || t.s === '-')) {
            this.p++;
            return { k: 'un', op: t.s, a: this.unary() };
        }
        return this.pow();
    }
    pow() {
        const base = this.primary();
        if (this.peekOp('^')) {
            this.p++;
            return { k: 'bin', op: '^', a: base, b: this.powRhs() };
        }
        return base;
    }
    powRhs() {
        const t = this.toks[this.p];
        if (t !== undefined && t.t === 'op' && (t.s === '+' || t.s === '-')) {
            this.p++;
            return { k: 'un', op: t.s, a: this.powRhs() };
        }
        return this.pow();
    }
    primary() {
        const t = this.toks[this.p];
        if (t === undefined)
            throw new FormulaSyntax();
        if (t.t === 'num') {
            this.p++;
            const v = BigInt(t.s);
            return { k: 'lit', v: fits(v) ? v : E_NUM };
        }
        if (t.t === 'str') {
            this.p++;
            return { k: 'lit', v: t.s };
        }
        if (t.t === 'bool') {
            this.p++;
            return { k: 'lit', v: t.v };
        }
        if (t.t === 'cell') {
            this.p++;
            return { k: 'ref', rec: recOf(t.key) };
        }
        if (t.t === 'op' && t.s === '(') {
            this.p++;
            const e = this.cmp();
            this.expectOp(')');
            return e;
        }
        if (t.t === 'id') {
            this.p++;
            if (!this.peekOp('('))
                throw new FormulaSyntax();
            this.p++;
            return this.call(t.s);
        }
        throw new FormulaSyntax();
    }
    // The '(' has been consumed.
    call(name) {
        const info = FUNCS.get(name);
        if (info === undefined)
            throw new FormulaSyntax();
        const args = [];
        if (this.peekOp(')')) {
            this.p++;
        }
        else {
            for (;;) {
                args.push(this.arg(args.length >= info.rangeFrom));
                if (this.peekOp(',')) {
                    this.p++;
                    continue;
                }
                this.expectOp(')');
                break;
            }
        }
        if (args.length < info.min || args.length > info.max)
            throw new FormulaSyntax();
        return { k: 'fn', name, args };
    }
    arg(allowRange) {
        const a = this.toks[this.p];
        const b = this.toks[this.p + 1];
        const c = this.toks[this.p + 2];
        const d = this.toks[this.p + 3];
        if (a !== undefined &&
            a.t === 'cell' &&
            b !== undefined &&
            b.t === 'op' &&
            b.s === ':' &&
            c !== undefined &&
            c.t === 'cell' &&
            d !== undefined &&
            d.t === 'op' &&
            (d.s === ',' || d.s === ')')) {
            if (!allowRange)
                throw new FormulaSyntax();
            this.p += 3;
            const r1 = Math.floor(a.key / 1000);
            const c1 = a.key % 1000;
            const r2 = Math.floor(c.key / 1000);
            const c2 = c.key % 1000;
            return {
                k: 'range',
                r1: Math.min(r1, r2),
                r2: Math.max(r1, r2),
                c1: Math.min(c1, c2),
                c2: Math.max(c1, c2),
            };
        }
        return this.cmp();
    }
}
// Returns null when the formula body has a syntax error.
function compileFormula(body) {
    try {
        return new Parser(tokenize(body)).parse();
    }
    catch (e) {
        if (e instanceof FormulaSyntax)
            return null;
        throw e;
    }
}
// ============================================================================
// Spreadsheet state
// ============================================================================
function setCell(key, content) {
    const rec = recOf(key);
    // Every memoized value depends on the contents, so drop them all.
    epoch++;
    if (content === null) {
        if (rec.present) {
            rec.present = false;
            removeSorted(rec);
        }
        return;
    }
    if (content.startsWith('=')) {
        const ast = compileFormula(content.slice(1));
        rec.formula = true;
        rec.syntax = ast === null;
        rec.ast = ast;
        rec.value = null;
        rec.fast = NaN;
    }
    else {
        rec.formula = false;
        rec.syntax = false;
        rec.ast = null;
        rec.value = INT_RE.test(content) ? numOrErr(BigInt(content)) : content;
        rec.fast = smallInt(rec.value);
    }
    if (!rec.present) {
        rec.present = true;
        insertSorted(rec);
    }
}
// ============================================================================
// Evaluation with cycle detection (Tarjan's SCC algorithm run during evaluation)
//
// A cell whose evaluation reaches a cell still being evaluated is on a cycle.
// Every cell in a non-trivial strongly connected component (or with a self
// reference that was actually evaluated) gets #CYCLE!. Other cells keep their
// computed value, which only ever uses final values of their inputs.
// ============================================================================
const frames = []; // call stack
const tstack = []; // Tarjan stack
let counter = 0;
// Current value of a cell.
function valueOfRec(rec) {
    if (!rec.present)
        return null;
    if (!rec.formula)
        return rec.value;
    if (rec.syntax)
        return E_SYNTAX;
    if (rec.epoch === epoch && rec.status === ST_FINAL)
        return rec.result;
    return demand(rec);
}
function demand(rec) {
    const parent = frames.length > 0 ? frames[frames.length - 1] : undefined;
    if (rec.epoch === epoch) {
        if (rec.status === ST_FINAL)
            return rec.result;
        // In progress or pending: this cell is on a cycle together with the caller.
        if (parent !== undefined) {
            if (rec === parent)
                parent.self = true;
            if (rec.index < parent.low)
                parent.low = rec.index;
        }
        return E_CYCLE;
    }
    rec.epoch = epoch;
    rec.status = ST_CALL;
    rec.index = counter;
    rec.low = counter;
    counter++;
    rec.self = false;
    rec.result = E_CYCLE;
    rec.fast = NaN;
    tstack.push(rec);
    frames.push(rec);
    const v = computeCell(rec);
    frames.pop();
    if (rec.low === rec.index) {
        if (tstack[tstack.length - 1] === rec) {
            // Singleton component.
            tstack.pop();
            if (rec.self) {
                rec.result = E_CYCLE;
            }
            else {
                rec.result = v;
                rec.fast = smallInt(v);
            }
            rec.status = ST_FINAL;
        }
        else {
            // Component root: everything above it on the Tarjan stack is on the cycle.
            for (;;) {
                const m = tstack.pop();
                m.result = E_CYCLE;
                m.status = ST_FINAL;
                m.fast = NaN;
                if (m === rec)
                    break;
            }
        }
        return rec.result;
    }
    // Part of a cycle whose root is still open: its value is #CYCLE!.
    rec.result = E_CYCLE;
    rec.status = ST_PENDING;
    if (parent !== undefined && rec.low < parent.low)
        parent.low = rec.low;
    return E_CYCLE;
}
function computeCell(rec) {
    const v = ev(rec.ast);
    // An empty final result of a formula is the number 0.
    return v === null ? 0n : v;
}
// ============================================================================
// Expression evaluation
// ============================================================================
function floorDiv(x, y) {
    let q = x / y;
    if (x % y !== 0n && (x < 0n) !== (y < 0n))
        q -= 1n;
    return q;
}
function power(x, y) {
    if (y < 0n)
        return E_NUM;
    if (y === 0n)
        return 1n;
    if (x === 0n)
        return 0n;
    if (x === 1n)
        return 1n;
    if (x === -1n)
        return y % 2n === 0n ? 1n : -1n;
    if (y >= 64n)
        return E_NUM;
    return numOrErr(x ** y);
}
function arith(op, x, y) {
    switch (op) {
        case '+':
            return numOrErr(x + y);
        case '-':
            return numOrErr(x - y);
        case '*':
            return numOrErr(x * y);
        case '/':
            if (y === 0n)
                return E_DIV0;
            return numOrErr(floorDiv(x, y));
        case '%': {
            if (y === 0n)
                return E_DIV0;
            const q = floorDiv(x, y);
            return numOrErr(x - y * q);
        }
        default:
            return power(x, y);
    }
}
function ev(n) {
    switch (n.k) {
        case 'lit':
            return n.v;
        case 'ref':
            return valueOfRec(n.rec);
        case 'range':
            return E_SYNTAX; // ranges are only handled inside functions
        case 'un': {
            const a = ev(n.a);
            if (isErr(a))
                return a;
            const x = toNum(a);
            if (isErr(x))
                return x;
            if (n.op === '+')
                return x;
            return numOrErr(-x);
        }
        case 'bin': {
            const a = ev(n.a);
            const b = ev(n.b);
            if (n.op === '&') {
                if (isErr(a))
                    return a;
                if (isErr(b))
                    return b;
                return toText(a) + toText(b);
            }
            if (isErr(a))
                return a;
            if (isErr(b))
                return b;
            if (CMP_OPS.has(n.op))
                return cmpOp(n.op, a, b);
            const x = toNum(a);
            if (isErr(x))
                return x;
            const y = toNum(b);
            if (isErr(y))
                return y;
            return arith(n.op, x, y);
        }
        case 'fn':
            return callFn(n.name, n.args);
    }
}
function callFn(name, args) {
    switch (name) {
        case 'SUM':
        case 'MIN':
        case 'MAX':
        case 'COUNT':
            return aggregate(name, args);
        case 'IF': {
            const c = truth(ev(args[0]));
            if (isErr(c))
                return c;
            if (c)
                return ev(args[1]);
            return args.length === 3 ? ev(args[2]) : false;
        }
        case 'IFERROR': {
            const x = ev(args[0]);
            if (isErr(x))
                return ev(args[1]);
            return x;
        }
        case 'AND':
        case 'OR': {
            const isAnd = name === 'AND';
            for (const a of args) {
                const t = truth(ev(a));
                if (isErr(t))
                    return t;
                if (isAnd && !t)
                    return false;
                if (!isAnd && t)
                    return true;
            }
            return isAnd;
        }
        case 'NOT': {
            const t = truth(ev(args[0]));
            if (isErr(t))
                return t;
            return !t;
        }
        case 'ABS': {
            const x = toNum(ev(args[0]));
            if (isErr(x))
                return x;
            return numOrErr(x < 0n ? -x : x);
        }
        case 'LEN': {
            const v = ev(args[0]);
            if (isErr(v))
                return v;
            return BigInt([...toText(v)].length);
        }
        case 'UPPER': {
            const v = ev(args[0]);
            if (isErr(v))
                return v;
            return toText(v).replace(/[a-z]+/g, (s) => s.toUpperCase());
        }
        case 'MID':
            return mid(args);
        case 'TEXTJOIN':
            return textjoin(args);
        default:
            return E_SYNTAX;
    }
}
function takeNum(acc, x) {
    acc.n++;
    if (acc.isSum) {
        acc.bigSum += x;
        return;
    }
    if (acc.best === null) {
        acc.best = x;
    }
    else if (acc.isMin ? x < acc.best : x > acc.best) {
        acc.best = x;
    }
}
// A value found in a range or through a cell-name argument.
function absorbCell(acc, v) {
    if (isErr(v)) {
        if (!acc.countOnly && acc.err === null)
            acc.err = v;
        return;
    }
    if (typeof v === 'bigint')
        takeNum(acc, v);
}
// Any other argument, turned into a number as for arithmetic.
function absorbExpr(acc, v) {
    if (isErr(v)) {
        if (!acc.countOnly && acc.err === null)
            acc.err = v;
        return;
    }
    const x = toNum(v);
    if (isErr(x)) {
        if (!acc.countOnly && acc.err === null)
            acc.err = x;
        return;
    }
    takeNum(acc, x);
}
function aggregate(name, args) {
    const acc = {
        countOnly: name === 'COUNT',
        isSum: name === 'SUM',
        isMin: name === 'MIN',
        err: null,
        n: 0,
        fastSum: 0,
        bigSum: 0n,
        best: null,
    };
    for (const a of args) {
        if (a.k === 'range') {
            const hi = a.r2 * 1000 + 999;
            for (let i = lowerBound(a.r1 * 1000); i < sorted.length; i++) {
                const rec = sorted[i];
                if (rec.key > hi)
                    break;
                const col = rec.key % 1000;
                if (col < a.c1 || col > a.c2)
                    continue;
                const v = valueOfRec(rec);
                if (acc.isSum && !Number.isNaN(rec.fast)) {
                    acc.fastSum += rec.fast;
                    acc.n++;
                    continue;
                }
                absorbCell(acc, v);
            }
        }
        else if (a.k === 'ref') {
            absorbCell(acc, valueOfRec(a.rec));
        }
        else {
            absorbExpr(acc, ev(a));
        }
    }
    if (acc.countOnly)
        return BigInt(acc.n);
    if (acc.err !== null)
        return acc.err;
    if (acc.isSum)
        return numOrErr(BigInt(acc.fastSum) + acc.bigSum);
    if (acc.n === 0)
        return 0n;
    return acc.best;
}
function mid(args) {
    const t = ev(args[0]);
    const s = ev(args[1]);
    const c = ev(args[2]);
    if (isErr(t))
        return t;
    if (isErr(s))
        return s;
    if (isErr(c))
        return c;
    const start = toNum(s);
    if (isErr(start))
        return start;
    const count = toNum(c);
    if (isErr(count))
        return count;
    if (start < 1n || count < 0n)
        return E_VALUE;
    const cps = [...toText(t)];
    if (start > BigInt(cps.length))
        return '';
    const from = Number(start) - 1;
    const cnt = count > BigInt(cps.length) ? cps.length : Number(count);
    return cps.slice(from, from + cnt).join('');
}
function collectValues(n, out) {
    if (n.k === 'range') {
        const hi = n.r2 * 1000 + 999;
        for (let i = lowerBound(n.r1 * 1000); i < sorted.length; i++) {
            const rec = sorted[i];
            if (rec.key > hi)
                break;
            const col = rec.key % 1000;
            if (col < n.c1 || col > n.c2)
                continue;
            out.push(valueOfRec(rec));
        }
    }
    else if (n.k === 'ref') {
        out.push(valueOfRec(n.rec));
    }
    else {
        out.push(ev(n));
    }
}
function textjoin(args) {
    const sep = ev(args[0]);
    const vals = [];
    for (let i = 1; i < args.length; i++)
        collectValues(args[i], vals);
    if (isErr(sep))
        return sep;
    for (const v of vals) {
        if (isErr(v))
            return v;
    }
    const parts = [];
    for (const v of vals) {
        if (v !== null)
            parts.push(toText(v));
    }
    return parts.join(toText(sep));
}
// ============================================================================
// Command processing
// ============================================================================
const SET_RE = /^[A-Z]{1,2}[1-9][0-9]{0,2}/;
function run(input) {
    const out = [];
    for (const raw of input.split('\n')) {
        const line = raw.endsWith('\r') ? raw.slice(0, -1) : raw;
        if (line.startsWith('SET ')) {
            const rest = line.slice(4);
            const m = SET_RE.exec(rest);
            if (m === null)
                continue;
            const after = rest.slice(m[0].length);
            let content;
            if (after === '') {
                content = null;
            }
            else if (after.charCodeAt(0) === 32) {
                const c = after.slice(1);
                content = c === '' ? null : c;
            }
            else {
                continue;
            }
            setCell(keyFromName(m[0]), content);
        }
        else if (line.startsWith('GET ')) {
            const name = line.slice(4).trim();
            if (!NAME_RE.test(name))
                continue;
            out.push(toText(valueOfRec(recOf(keyFromName(name)))));
        }
        else if (line.trim() === 'DUMP') {
            for (const rec of sorted) {
                out.push(cellName(rec.key) + ': ' + toText(valueOfRec(rec)));
            }
        }
    }
    return out.length > 0 ? out.join('\n') + '\n' : '';
}
// ============================================================================
// Entry point: the evaluator runs in a worker thread with a large stack, since
// reference chains of thousands of cells recurse deeply.
// ============================================================================
if (node_worker_threads_1.isMainThread) {
    const input = fs.readFileSync(0, 'utf8');
    const worker = new node_worker_threads_1.Worker(__filename, {
        workerData: input,
        resourceLimits: { stackSizeMb: 256 },
    });
    worker.once('message', (output) => {
        process.stdout.write(output);
    });
    worker.once('error', (err) => {
        process.stderr.write(String(err) + '\n');
        process.exitCode = 1;
    });
}
else {
    node_worker_threads_1.parentPort?.postMessage(run(node_worker_threads_1.workerData));
}
