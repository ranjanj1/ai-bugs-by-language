"use strict";
Object.defineProperty(exports, "__esModule", { value: true });
const node_fs_1 = require("node:fs");
class SqlError extends Error {
    kind;
    constructor(kind) {
        super(kind);
        this.kind = kind;
    }
}
const MAXV = (1n << 63n) - 1n;
const MINV = -(1n << 63n);
function syntaxErr() {
    throw new SqlError('SYNTAX');
}
function checkRange(r) {
    if (r < MINV || r > MAXV)
        throw new SqlError('VALUE');
    return r;
}
function toText(v) {
    return typeof v === 'string' ? v : v.toString();
}
function fmt(v) {
    return v === null ? 'NULL' : toText(v);
}
function tv(b) {
    if (b === null)
        return null;
    return b ? 1n : 0n;
}
function notB(b) {
    return b === null ? null : !b;
}
function andB(a, b) {
    if (a === false || b === false)
        return false;
    if (a === null || b === null)
        return null;
    return true;
}
function orB(a, b) {
    if (a === true || b === true)
        return true;
    if (a === null || b === null)
        return null;
    return false;
}
// A condition: number != 0 is true, 0 false, NULL unknown, text is a value error.
function truth(v) {
    if (v === null)
        return null;
    if (typeof v === 'string')
        throw new SqlError('VALUE');
    return v !== 0n;
}
function cmpStr(a, b) {
    let i = 0;
    let j = 0;
    while (i < a.length && j < b.length) {
        const ca = a.codePointAt(i);
        const cb = b.codePointAt(j);
        if (ca !== cb)
            return ca < cb ? -1 : 1;
        i += ca > 0xffff ? 2 : 1;
        j += cb > 0xffff ? 2 : 1;
    }
    const ea = i >= a.length;
    const eb = j >= b.length;
    if (ea && eb)
        return 0;
    return ea ? -1 : 1;
}
// Both non-null. Numbers sort before texts; texts by code point.
function cmpVal(a, b) {
    if (typeof a === 'bigint') {
        if (typeof b === 'bigint')
            return a < b ? -1 : a > b ? 1 : 0;
        return -1;
    }
    if (typeof b === 'string')
        return cmpStr(a, b);
    return 1;
}
// Sort order: NULL first, then values.
function cmpSort(a, b) {
    if (a === null)
        return b === null ? 0 : -1;
    if (b === null)
        return 1;
    return cmpVal(a, b);
}
function cmpOp(c, op) {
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
        case '>=':
            return c >= 0;
        default:
            throw new Error('bad comparison');
    }
}
function cmpB(a, b, op) {
    if (a === null || b === null)
        return null;
    return cmpOp(cmpVal(a, b), op);
}
// Key for grouping / DISTINCT / COUNT(DISTINCT): equal values give equal keys.
function keyOf(v) {
    if (v === null)
        return 'N';
    if (typeof v === 'bigint')
        return 'n' + v.toString() + ';';
    return 's' + v.length + ':' + v;
}
// LIKE: % any sequence, _ one code point, everything else itself.
function likeMatch(s, p) {
    const sc = [...s];
    const pc = [...p];
    const m = sc.length;
    let prev = new Array(m + 1).fill(false);
    prev[0] = true;
    for (const pch of pc) {
        const cur = new Array(m + 1).fill(false);
        if (pch === '%') {
            cur[0] = prev[0];
            for (let i = 1; i <= m; i++)
                cur[i] = prev[i] || cur[i - 1];
        }
        else if (pch === '_') {
            for (let i = 1; i <= m; i++)
                cur[i] = prev[i - 1];
        }
        else {
            for (let i = 1; i <= m; i++)
                cur[i] = prev[i - 1] && sc[i - 1] === pch;
        }
        prev = cur;
    }
    return prev[m];
}
const KEYWORDS = new Set([
    'TABLE', 'INSERT', 'VALUES', 'SELECT', 'DISTINCT', 'FROM', 'AS', 'WHERE', 'GROUP', 'BY',
    'HAVING', 'ORDER', 'ASC', 'DESC', 'LIMIT', 'OFFSET', 'JOIN', 'LEFT', 'ON', 'AND', 'OR',
    'NOT', 'NULL', 'IS', 'IN', 'BETWEEN', 'LIKE', 'CASE', 'WHEN', 'THEN', 'ELSE', 'END',
    'COUNT', 'SUM', 'MIN', 'MAX', 'COALESCE', 'LENGTH', 'UPPER', 'ABS',
]);
const FUNC_NAMES = new Set(['COALESCE', 'LENGTH', 'UPPER', 'ABS', 'COUNT', 'SUM', 'MIN', 'MAX']);
const AGG_NAMES = new Set(['COUNT', 'SUM', 'MIN', 'MAX']);
const CMP_OPS = new Set(['=', '<>', '<', '<=', '>', '>=']);
function isLetter(c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}
function isDigit(c) {
    return c >= '0' && c <= '9';
}
function tokenize(line) {
    const out = [];
    const n = line.length;
    let i = 0;
    while (i < n) {
        const c = line[i];
        if (c === ' ' || c === '\t' || c === '\r') {
            i++;
            continue;
        }
        if (isLetter(c)) {
            let j = i + 1;
            while (j < n && (isLetter(line[j]) || isDigit(line[j]) || line[j] === '_'))
                j++;
            const w = line.slice(i, j);
            const up = w.toUpperCase();
            out.push(KEYWORDS.has(up) ? { t: 'kw', v: up } : { t: 'id', v: w });
            i = j;
            continue;
        }
        if (isDigit(c)) {
            let j = i + 1;
            while (j < n && isDigit(line[j]))
                j++;
            out.push({ t: 'num', v: line.slice(i, j) });
            i = j;
            continue;
        }
        if (c === "'") {
            let j = i + 1;
            let s = '';
            for (;;) {
                if (j >= n)
                    syntaxErr();
                const ch = line[j];
                if (ch === "'") {
                    if (line[j + 1] === "'") {
                        s += "'";
                        j += 2;
                        continue;
                    }
                    j++;
                    break;
                }
                s += ch;
                j++;
            }
            out.push({ t: 'str', v: s });
            i = j;
            continue;
        }
        const two = line.slice(i, i + 2);
        if (two === '<=' || two === '>=' || two === '<>' || two === '||') {
            out.push({ t: 'op', v: two });
            i += 2;
            continue;
        }
        if ('=<>+-*/%(),.'.includes(c)) {
            out.push({ t: 'op', v: c });
            i++;
            continue;
        }
        syntaxErr();
    }
    out.push({ t: 'eof', v: '' });
    return out;
}
// Tokens of the statement currently being analysed (used for "same tokens" checks).
let curToks = [];
function canonTok(t) {
    switch (t.t) {
        case 'num':
            return BigInt(t.v).toString();
        case 'str':
            return "'" + t.v.replace(/'/g, "''") + "'";
        default:
            return t.v;
    }
}
function tokCanon(ts, te) {
    return curToks.slice(ts, te).map(canonTok).join(' ');
}
function mk(k, init = {}) {
    return {
        k,
        op: '',
        neg: false,
        v: null,
        qual: null,
        name: '',
        src: -1,
        idx: -1,
        kids: [],
        nWhen: 0,
        hasElse: false,
        distinct: false,
        star: false,
        ts: 0,
        te: 0,
        gm: false,
        cs: null,
        ...init,
    };
}
// ============================================================================
// Parser
// ============================================================================
class Parser {
    p = 0;
    toks;
    constructor(toks) {
        this.toks = toks;
    }
    peek(o = 0) {
        return this.toks[Math.min(this.p + o, this.toks.length - 1)];
    }
    isKw(w, o = 0) {
        const t = this.peek(o);
        return t.t === 'kw' && t.v === w;
    }
    isOp(w, o = 0) {
        const t = this.peek(o);
        return t.t === 'op' && t.v === w;
    }
    eatKw(w) {
        if (this.isKw(w)) {
            this.p++;
            return true;
        }
        return false;
    }
    eatOp(w) {
        if (this.isOp(w)) {
            this.p++;
            return true;
        }
        return false;
    }
    expectKw(w) {
        if (!this.eatKw(w))
            syntaxErr();
    }
    expectOp(w) {
        if (!this.eatOp(w))
            syntaxErr();
    }
    expectId() {
        const t = this.peek();
        if (t.t !== 'id')
            syntaxErr();
        this.p++;
        return t.v;
    }
    expectNum() {
        const t = this.peek();
        if (t.t !== 'num')
            syntaxErr();
        this.p++;
        const v = BigInt(t.v);
        if (v > MAXV)
            syntaxErr();
        return v;
    }
    expectEnd() {
        if (this.peek().t !== 'eof')
            syntaxErr();
    }
    fin(n, s) {
        n.ts = s;
        n.te = this.p;
        return n;
    }
    // ---- statements ----
    parseTable() {
        this.expectKw('TABLE');
        const name = this.expectId();
        this.expectOp('(');
        const cols = [this.expectId()];
        while (this.eatOp(','))
            cols.push(this.expectId());
        this.expectOp(')');
        this.expectEnd();
        return { name, cols };
    }
    parseInsert() {
        this.expectKw('INSERT');
        const name = this.expectId();
        this.expectKw('VALUES');
        const rows = [];
        do {
            this.expectOp('(');
            const row = [this.parseLiteral()];
            while (this.eatOp(','))
                row.push(this.parseLiteral());
            this.expectOp(')');
            rows.push(row);
        } while (this.eatOp(','));
        this.expectEnd();
        return { name, rows };
    }
    parseLiteral() {
        if (this.eatOp('-')) {
            const t = this.peek();
            if (t.t !== 'num')
                syntaxErr();
            this.p++;
            return -BigInt(t.v);
        }
        const t = this.peek();
        if (t.t === 'num') {
            this.p++;
            return BigInt(t.v);
        }
        if (t.t === 'str') {
            this.p++;
            return t.v;
        }
        if (t.t === 'kw' && t.v === 'NULL') {
            this.p++;
            return null;
        }
        return syntaxErr();
    }
    parseSelect() {
        this.expectKw('SELECT');
        const distinct = this.eatKw('DISTINCT');
        const items = [];
        let star = false;
        if (this.eatOp('*')) {
            star = true;
        }
        else {
            do {
                const expr = this.parseExpr();
                let alias = null;
                if (this.eatKw('AS'))
                    alias = this.expectId();
                items.push({ expr, alias });
            } while (this.eatOp(','));
        }
        this.expectKw('FROM');
        const sources = [];
        const first = this.expectId();
        let firstAlias = first;
        if (this.eatKw('AS'))
            firstAlias = this.expectId();
        sources.push({ table: first, alias: firstAlias, kind: 'base', on: null });
        while (this.isKw('JOIN') || this.isKw('LEFT')) {
            let kind = 'inner';
            if (this.eatKw('LEFT'))
                kind = 'left';
            this.expectKw('JOIN');
            const tname = this.expectId();
            let alias = tname;
            if (this.eatKw('AS'))
                alias = this.expectId();
            this.expectKw('ON');
            const on = this.parseExpr();
            sources.push({ table: tname, alias, kind, on });
        }
        let where = null;
        if (this.eatKw('WHERE'))
            where = this.parseExpr();
        let groupBy = null;
        if (this.eatKw('GROUP')) {
            this.expectKw('BY');
            const g = [this.parseExpr()];
            while (this.eatOp(','))
                g.push(this.parseExpr());
            groupBy = g;
        }
        let having = null;
        if (this.eatKw('HAVING'))
            having = this.parseExpr();
        const order = [];
        if (this.eatKw('ORDER')) {
            this.expectKw('BY');
            do {
                const expr = this.parseExpr();
                let desc = false;
                if (this.eatKw('DESC'))
                    desc = true;
                else
                    this.eatKw('ASC');
                order.push({ expr, desc });
            } while (this.eatOp(','));
        }
        let limit = null;
        let offset = null;
        if (this.eatKw('LIMIT')) {
            limit = this.expectNum();
            if (this.eatKw('OFFSET'))
                offset = this.expectNum();
        }
        this.expectEnd();
        return { distinct, star, items, sources, where, groupBy, having, order, limit, offset };
    }
    // ---- expressions, loosest first ----
    parseExpr() {
        return this.parseOr();
    }
    parseOr() {
        const s = this.p;
        let l = this.parseAnd();
        while (this.eatKw('OR')) {
            const r = this.parseAnd();
            l = this.fin(mk('bin', { op: 'OR', kids: [l, r] }), s);
        }
        return l;
    }
    parseAnd() {
        const s = this.p;
        let l = this.parseNot();
        while (this.eatKw('AND')) {
            const r = this.parseNot();
            l = this.fin(mk('bin', { op: 'AND', kids: [l, r] }), s);
        }
        return l;
    }
    parseNot() {
        const s = this.p;
        if (this.eatKw('NOT')) {
            const e = this.parseNot();
            return this.fin(mk('un', { op: 'NOT', kids: [e] }), s);
        }
        return this.parseCmp();
    }
    parseCmp() {
        const s = this.p;
        const l = this.parseAdd();
        const t = this.peek();
        if (t.t === 'op' && CMP_OPS.has(t.v)) {
            this.p++;
            const r = this.parseAdd();
            return this.fin(mk('bin', { op: t.v, kids: [l, r] }), s);
        }
        if (this.eatKw('IS')) {
            const isNeg = this.eatKw('NOT');
            this.expectKw('NULL');
            return this.fin(mk('isnull', { neg: isNeg, kids: [l] }), s);
        }
        let neg = false;
        if (this.isKw('NOT') && (this.isKw('IN', 1) || this.isKw('BETWEEN', 1) || this.isKw('LIKE', 1))) {
            this.p++;
            neg = true;
        }
        if (this.eatKw('IN')) {
            this.expectOp('(');
            const kids = [l, this.parseExpr()];
            while (this.eatOp(','))
                kids.push(this.parseExpr());
            this.expectOp(')');
            return this.fin(mk('in', { neg, kids }), s);
        }
        if (this.eatKw('BETWEEN')) {
            const lo = this.parseAdd();
            this.expectKw('AND');
            const hi = this.parseAdd();
            return this.fin(mk('between', { neg, kids: [l, lo, hi] }), s);
        }
        if (this.eatKw('LIKE')) {
            const pat = this.parseAdd();
            return this.fin(mk('like', { neg, kids: [l, pat] }), s);
        }
        return l;
    }
    parseAdd() {
        const s = this.p;
        let l = this.parseMul();
        for (;;) {
            const t = this.peek();
            if (t.t !== 'op' || (t.v !== '+' && t.v !== '-' && t.v !== '||'))
                break;
            this.p++;
            const r = this.parseMul();
            l = this.fin(mk('bin', { op: t.v, kids: [l, r] }), s);
        }
        return l;
    }
    parseMul() {
        const s = this.p;
        let l = this.parseUnary();
        for (;;) {
            const t = this.peek();
            if (t.t !== 'op' || (t.v !== '*' && t.v !== '/' && t.v !== '%'))
                break;
            this.p++;
            const r = this.parseUnary();
            l = this.fin(mk('bin', { op: t.v, kids: [l, r] }), s);
        }
        return l;
    }
    parseUnary() {
        const s = this.p;
        if (this.eatOp('-')) {
            const t = this.peek();
            if (t.t === 'num') {
                // the digits of a literal must fit in 64 bits, the sign is applied to them
                this.p++;
                const v = BigInt(t.v);
                if (v > MAXV)
                    syntaxErr();
                return this.fin(mk('lit', { v: -v }), s);
            }
            const e = this.parseUnary();
            return this.fin(mk('un', { op: '-', kids: [e] }), s);
        }
        return this.parsePrimary();
    }
    parsePrimary() {
        const s = this.p;
        const t = this.peek();
        if (t.t === 'num') {
            this.p++;
            const v = BigInt(t.v);
            if (v > MAXV)
                syntaxErr();
            return this.fin(mk('lit', { v }), s);
        }
        if (t.t === 'str') {
            this.p++;
            return this.fin(mk('lit', { v: t.v }), s);
        }
        if (t.t === 'kw' && t.v === 'NULL') {
            this.p++;
            return this.fin(mk('lit', { v: null }), s);
        }
        if (t.t === 'op' && t.v === '(') {
            this.p++;
            const e = this.parseExpr();
            this.expectOp(')');
            return this.fin(e, s); // the parentheses are part of the written tokens
        }
        if (t.t === 'kw' && t.v === 'CASE') {
            return this.parseCase();
        }
        if (t.t === 'kw' && FUNC_NAMES.has(t.v)) {
            return this.parseFunc();
        }
        if (t.t === 'id') {
            this.p++;
            if (this.eatOp('.')) {
                const name = this.expectId();
                return this.fin(mk('col', { qual: t.v, name }), s);
            }
            return this.fin(mk('col', { qual: null, name: t.v }), s);
        }
        return syntaxErr();
    }
    parseCase() {
        const s = this.p;
        this.expectKw('CASE');
        const kids = [];
        let nWhen = 0;
        while (this.eatKw('WHEN')) {
            kids.push(this.parseExpr());
            this.expectKw('THEN');
            kids.push(this.parseExpr());
            nWhen++;
        }
        if (nWhen === 0)
            syntaxErr();
        let hasElse = false;
        if (this.eatKw('ELSE')) {
            hasElse = true;
            kids.push(this.parseExpr());
        }
        this.expectKw('END');
        return this.fin(mk('case', { kids, nWhen, hasElse }), s);
    }
    parseFunc() {
        const s = this.p;
        const name = this.peek().v;
        this.p++;
        this.expectOp('(');
        if (AGG_NAMES.has(name)) {
            if (name === 'COUNT' && this.eatOp('*')) {
                this.expectOp(')');
                return this.fin(mk('agg', { op: 'COUNT', star: true }), s);
            }
            let distinct = false;
            if (this.isKw('DISTINCT')) {
                if (name !== 'COUNT')
                    syntaxErr();
                this.p++;
                distinct = true;
            }
            const arg = this.parseExpr();
            this.expectOp(')');
            return this.fin(mk('agg', { op: name, distinct, kids: [arg] }), s);
        }
        const args = [this.parseExpr()];
        while (this.eatOp(','))
            args.push(this.parseExpr());
        this.expectOp(')');
        if (name !== 'COALESCE' && args.length !== 1)
            syntaxErr();
        return this.fin(mk('func', { op: name, kids: args }), s);
    }
}
// ============================================================================
// Static checks
// ============================================================================
// Aggregates only in items, HAVING and ORDER BY, never nested.
function checkAggPlacement(n, allowed) {
    if (n.k === 'agg') {
        if (!allowed)
            syntaxErr();
        for (const k of n.kids)
            checkAggPlacement(k, false);
        return;
    }
    for (const k of n.kids)
        checkAggPlacement(k, allowed);
}
function hasAgg(n) {
    return n.k === 'agg' || n.kids.some((k) => hasAgg(k));
}
function canonList(n) {
    return n.cs ?? [tokCanon(n.ts, n.te)];
}
// Every column outside an aggregate must lie inside an expression written
// the same as a GROUP BY expression.
function checkGroup(n, gs) {
    if (canonList(n).some((c) => gs.has(c))) {
        n.gm = true;
        return;
    }
    if (n.k === 'agg')
        return;
    if (n.k === 'col')
        throw new SqlError('NAME');
    for (const k of n.kids)
        checkGroup(k, gs);
}
// Resolves column references against the given sources (NAME errors).
function resolveExpr(n, scope) {
    if (n.k === 'col') {
        if (n.qual !== null) {
            const qual = n.qual;
            const si = scope.findIndex((s) => s.alias === qual);
            if (si < 0)
                throw new SqlError('NAME');
            const ci = scope[si].table.cols.indexOf(n.name);
            if (ci < 0)
                throw new SqlError('NAME');
            n.src = si;
            n.idx = ci;
        }
        else {
            let count = 0;
            let fs = -1;
            let fi = -1;
            scope.forEach((s, si) => {
                const ci = s.table.cols.indexOf(n.name);
                if (ci >= 0) {
                    count++;
                    fs = si;
                    fi = ci;
                }
            });
            if (count !== 1)
                throw new SqlError('NAME');
            n.src = fs;
            n.idx = fi;
        }
        return;
    }
    for (const k of n.kids)
        resolveExpr(k, scope);
}
function ev(n, c) {
    if (n.gm && c.g !== null)
        return ev(n, { t: c.t, g: null });
    switch (n.k) {
        case 'lit':
            return n.v;
        case 'col':
            return c.t[n.src][n.idx];
        case 'agg':
            if (c.g === null)
                throw new Error('aggregate outside group');
            return aggregate(n, c.g);
        case 'un': {
            const v = ev(n.kids[0], c);
            if (n.op === 'NOT')
                return tv(notB(truth(v)));
            if (v === null)
                return null;
            if (typeof v === 'string')
                throw new SqlError('VALUE');
            return checkRange(-v);
        }
        case 'bin':
            return evBin(n, c);
        case 'isnull': {
            const isNull = ev(n.kids[0], c) === null;
            return tv(n.neg ? !isNull : isNull);
        }
        case 'in': {
            const x = ev(n.kids[0], c);
            const vals = [];
            for (let i = 1; i < n.kids.length; i++)
                vals.push(ev(n.kids[i], c));
            let res;
            if (x === null) {
                res = null;
            }
            else {
                let found = false;
                let anyNull = false;
                for (const v of vals) {
                    if (v === null)
                        anyNull = true;
                    else if (cmpVal(x, v) === 0)
                        found = true;
                }
                res = found ? true : anyNull ? null : false;
            }
            return tv(n.neg ? notB(res) : res);
        }
        case 'between': {
            const x = ev(n.kids[0], c);
            const lo = ev(n.kids[1], c);
            const hi = ev(n.kids[2], c);
            const r = andB(cmpB(x, lo, '>='), cmpB(x, hi, '<='));
            return tv(n.neg ? notB(r) : r);
        }
        case 'like': {
            const x = ev(n.kids[0], c);
            const p = ev(n.kids[1], c);
            let r = null;
            if (x !== null && p !== null)
                r = likeMatch(toText(x), toText(p));
            return tv(n.neg ? notB(r) : r);
        }
        case 'case': {
            for (let i = 0; i < n.nWhen; i++) {
                if (truth(ev(n.kids[2 * i], c)) === true)
                    return ev(n.kids[2 * i + 1], c);
            }
            if (n.hasElse)
                return ev(n.kids[2 * n.nWhen], c);
            return null;
        }
        case 'func':
            return evFunc(n, c);
        default:
            throw new Error('unexpected node');
    }
}
function evBin(n, c) {
    const op = n.op;
    if (op === 'AND') {
        const a = truth(ev(n.kids[0], c));
        const b = truth(ev(n.kids[1], c));
        return tv(andB(a, b));
    }
    if (op === 'OR') {
        const a = truth(ev(n.kids[0], c));
        const b = truth(ev(n.kids[1], c));
        return tv(orB(a, b));
    }
    const a = ev(n.kids[0], c);
    const b = ev(n.kids[1], c);
    if (op === '||') {
        if (a === null || b === null)
            return null;
        return toText(a) + toText(b);
    }
    if (CMP_OPS.has(op)) {
        if (a === null || b === null)
            return null;
        return tv(cmpOp(cmpVal(a, b), op));
    }
    // arithmetic: a text operand is a value error
    if (typeof a === 'string' || typeof b === 'string')
        throw new SqlError('VALUE');
    if (a === null || b === null)
        return null;
    switch (op) {
        case '+':
            return checkRange(a + b);
        case '-':
            return checkRange(a - b);
        case '*':
            return checkRange(a * b);
        case '/':
            return b === 0n ? null : checkRange(a / b);
        case '%':
            return b === 0n ? null : checkRange(a % b);
        default:
            throw new Error('bad operator');
    }
}
function evFunc(n, c) {
    switch (n.op) {
        case 'COALESCE': {
            for (const k of n.kids) {
                const v = ev(k, c);
                if (v !== null)
                    return v;
            }
            return null;
        }
        case 'LENGTH': {
            const v = ev(n.kids[0], c);
            if (v === null)
                return null;
            return BigInt([...toText(v)].length);
        }
        case 'UPPER': {
            const v = ev(n.kids[0], c);
            if (v === null)
                return null;
            return toText(v).replace(/[a-z]/g, (ch) => ch.toUpperCase());
        }
        case 'ABS': {
            const v = ev(n.kids[0], c);
            if (v === null)
                return null;
            if (typeof v === 'string')
                throw new SqlError('VALUE');
            return checkRange(v < 0n ? -v : v);
        }
        default:
            throw new Error('unknown function');
    }
}
function aggregate(n, group) {
    if (n.op === 'COUNT' && n.star)
        return BigInt(group.length);
    const vals = [];
    for (const t of group) {
        const v = ev(n.kids[0], { t, g: null });
        if (v !== null)
            vals.push(v);
    }
    switch (n.op) {
        case 'COUNT': {
            if (n.distinct)
                return BigInt(new Set(vals.map((v) => keyOf(v))).size);
            return BigInt(vals.length);
        }
        case 'SUM': {
            if (vals.length === 0)
                return null;
            let sum = 0n;
            for (const v of vals) {
                if (typeof v === 'string')
                    throw new SqlError('VALUE');
                sum += v;
            }
            return checkRange(sum);
        }
        case 'MIN':
        case 'MAX': {
            if (vals.length === 0)
                return null;
            let best = vals[0];
            for (let i = 1; i < vals.length; i++) {
                const v = vals[i];
                const cm = cmpVal(v, best);
                if (n.op === 'MIN' ? cm < 0 : cm > 0)
                    best = v;
            }
            return best;
        }
        default:
            throw new Error('unknown aggregate');
    }
}
// If ON is exactly "left.col = right.col", returns the two column positions.
// Such a condition cannot raise an error, so a hash lookup gives the same rows.
function equiJoinKeys(on, j) {
    if (on.k !== 'bin' || on.op !== '=')
        return null;
    const x = on.kids[0];
    const y = on.kids[1];
    if (x.k !== 'col' || y.k !== 'col')
        return null;
    if (x.src === j && y.src < j)
        return { leftSrc: y.src, leftIdx: y.idx, rightIdx: x.idx };
    if (y.src === j && x.src < j)
        return { leftSrc: x.src, leftIdx: x.idx, rightIdx: y.idx };
    return null;
}
// FROM clause: nested loops in source order, ON filters, LEFT JOIN keeps unmatched rows.
function buildTuples(srcs) {
    let tuples = srcs[0].table.rows.map((r) => [r]);
    for (let j = 1; j < srcs.length; j++) {
        const s = srcs[j];
        const on = s.on;
        if (on === null)
            throw new Error('join without ON');
        const nullRow = s.table.cols.map(() => null);
        const next = [];
        const rows = s.table.rows;
        const eq = equiJoinKeys(on, j);
        if (eq !== null) {
            // hash join: right rows per key, kept in insertion order; NULL never matches
            const index = new Map();
            for (const r of rows) {
                const v = r[eq.rightIdx];
                if (v === null)
                    continue;
                const k = keyOf(v);
                let arr = index.get(k);
                if (arr === undefined) {
                    arr = [];
                    index.set(k, arr);
                }
                arr.push(r);
            }
            for (const tup of tuples) {
                const v = tup[eq.leftSrc][eq.leftIdx];
                const cands = v === null ? undefined : index.get(keyOf(v));
                let matched = false;
                if (cands !== undefined) {
                    for (const r of cands) {
                        next.push([...tup, r]);
                        matched = true;
                    }
                }
                if (!matched && s.kind === 'left')
                    next.push([...tup, nullRow]);
            }
            tuples = next;
            continue;
        }
        for (const tup of tuples) {
            // one scratch tuple per left row; only matching candidates are copied out
            const cand = tup.slice();
            cand.push(nullRow);
            const ctx = { t: cand, g: null };
            let matched = false;
            for (const r of rows) {
                cand[j] = r;
                if (truth(ev(on, ctx)) === true) {
                    next.push(cand.slice());
                    matched = true;
                }
            }
            if (!matched && s.kind === 'left') {
                cand[j] = nullRow;
                next.push(cand.slice());
            }
        }
        tuples = next;
    }
    return tuples;
}
const tables = new Map();
function runSelect(q) {
    // 1. aggregate placement (SYNTAX)
    for (const s of q.sources)
        if (s.on)
            checkAggPlacement(s.on, false);
    if (q.where)
        checkAggPlacement(q.where, false);
    if (q.groupBy)
        for (const g of q.groupBy)
            checkAggPlacement(g, false);
    for (const it of q.items)
        checkAggPlacement(it.expr, true);
    if (q.having)
        checkAggPlacement(q.having, true);
    for (const o of q.order)
        checkAggPlacement(o.expr, true);
    // 2. sources and join conditions (NAME)
    const srcs = [];
    for (const sd of q.sources) {
        const table = tables.get(sd.table);
        if (!table)
            throw new SqlError('NAME');
        if (srcs.some((s) => s.alias === sd.alias))
            throw new SqlError('NAME');
        srcs.push({ alias: sd.alias, table, kind: sd.kind, on: sd.on });
        if (sd.on)
            resolveExpr(sd.on, srcs);
    }
    // 3. items (NAME)
    const items = [];
    if (q.star) {
        srcs.forEach((s, si) => {
            s.table.cols.forEach((c, ci) => {
                items.push({
                    expr: mk('col', { qual: s.alias, name: c, src: si, idx: ci, cs: [c, s.alias + ' . ' + c] }),
                    name: c,
                });
            });
        });
    }
    else {
        for (const it of q.items) {
            resolveExpr(it.expr, srcs);
            let name = it.alias;
            if (name === null && it.expr.k === 'col')
                name = it.expr.name;
            items.push({ expr: it.expr, name });
        }
    }
    if (q.where)
        resolveExpr(q.where, srcs);
    const groupBy = q.groupBy;
    if (groupBy)
        for (const g of groupBy)
            resolveExpr(g, srcs);
    if (q.having)
        resolveExpr(q.having, srcs);
    // 4. ORDER BY keys (NAME)
    const keys = [];
    for (const o of q.order) {
        const e = o.expr;
        const single = e.te - e.ts === 1;
        let itemIdx = -1;
        if (e.k === 'lit' && single && typeof e.v === 'bigint') {
            const n = Number(e.v);
            if (n < 1 || n > items.length)
                throw new SqlError('NAME');
            itemIdx = n - 1;
        }
        else if (e.k === 'col' && e.qual === null && single) {
            itemIdx = items.findIndex((it) => it.name === e.name);
        }
        if (itemIdx >= 0) {
            keys.push({ itemIdx, expr: null, desc: o.desc });
            continue;
        }
        if (q.distinct)
            throw new SqlError('NAME');
        resolveExpr(e, srcs);
        keys.push({ itemIdx: -1, expr: e, desc: o.desc });
    }
    // 5. grouping rules (NAME)
    const anyAgg = items.some((it) => hasAgg(it.expr)) ||
        (q.having !== null && hasAgg(q.having)) ||
        keys.some((k) => k.expr !== null && hasAgg(k.expr));
    const grouped = groupBy !== null || anyAgg;
    if (grouped) {
        const gs = new Set();
        if (groupBy)
            for (const g of groupBy)
                gs.add(tokCanon(g.ts, g.te));
        for (const it of items)
            checkGroup(it.expr, gs);
        if (q.having)
            checkGroup(q.having, gs);
        for (const k of keys)
            if (k.expr)
                checkGroup(k.expr, gs);
    }
    // 6. evaluation (VALUE)
    const where = q.where;
    let tuples = buildTuples(srcs);
    if (where)
        tuples = tuples.filter((t) => truth(ev(where, { t, g: null })) === true);
    const recs = [];
    const emit = (ctx) => {
        const vals = items.map((it) => ev(it.expr, ctx));
        const kv = keys.map((k) => (k.expr === null ? vals[k.itemIdx] : ev(k.expr, ctx)));
        recs.push({ vals, keys: kv });
    };
    const having = q.having;
    if (grouped) {
        let groups;
        if (groupBy) {
            const map = new Map();
            for (const t of tuples) {
                let key = '';
                for (const g of groupBy)
                    key += keyOf(ev(g, { t, g: null }));
                let arr = map.get(key);
                if (arr === undefined) {
                    arr = [];
                    map.set(key, arr);
                }
                arr.push(t);
            }
            groups = [...map.values()];
        }
        else {
            groups = [tuples];
        }
        for (const grp of groups) {
            const ctx = { t: grp.length > 0 ? grp[0] : null, g: grp };
            if (having && truth(ev(having, ctx)) !== true)
                continue;
            emit(ctx);
        }
    }
    else {
        for (const t of tuples) {
            const ctx = { t, g: null };
            if (having && truth(ev(having, ctx)) !== true)
                continue;
            emit(ctx);
        }
    }
    // DISTINCT, ORDER BY, LIMIT
    let out = recs;
    if (q.distinct) {
        const seen = new Set();
        out = [];
        for (const r of recs) {
            const k = r.vals.map((v) => keyOf(v)).join('');
            if (!seen.has(k)) {
                seen.add(k);
                out.push(r);
            }
        }
    }
    if (keys.length > 0) {
        out.sort((a, b) => {
            for (let i = 0; i < keys.length; i++) {
                let c = cmpSort(a.keys[i], b.keys[i]);
                if (keys[i].desc)
                    c = -c;
                if (c !== 0)
                    return c;
            }
            return 0;
        });
    }
    const off = q.offset === null ? 0 : Number(q.offset);
    const lim = q.limit === null ? Infinity : Number(q.limit);
    const sliced = out.slice(off, off + lim);
    const lines = [];
    for (const r of sliced)
        lines.push(r.vals.map((v) => fmt(v)).join('|'));
    lines.push('(' + sliced.length + ' rows)');
    return lines;
}
// ============================================================================
// Driver
// ============================================================================
function execLine(line, outLines) {
    try {
        curToks = tokenize(line);
    }
    catch (e) {
        if (e instanceof SqlError) {
            outLines.push('ERROR ' + e.kind);
            return;
        }
        throw e;
    }
    const first = curToks[0];
    const parser = new Parser(curToks);
    try {
        if (first.t === 'kw' && first.v === 'TABLE') {
            const t = parser.parseTable();
            tables.set(t.name, { name: t.name, cols: t.cols, rows: [] });
        }
        else if (first.t === 'kw' && first.v === 'INSERT') {
            const ins = parser.parseInsert();
            const tb = tables.get(ins.name);
            if (!tb)
                throw new SqlError('NAME');
            for (const r of ins.rows)
                tb.rows.push(r);
        }
        else if (first.t === 'kw' && first.v === 'SELECT') {
            const q = parser.parseSelect();
            for (const l of runSelect(q))
                outLines.push(l);
        }
        else {
            syntaxErr();
        }
    }
    catch (e) {
        if (e instanceof SqlError) {
            outLines.push('ERROR ' + e.kind);
            return;
        }
        throw e;
    }
}
const input = (0, node_fs_1.readFileSync)(0, 'utf8');
const result = [];
for (const raw of input.split('\n')) {
    const line = raw.endsWith('\r') ? raw.slice(0, -1) : raw;
    if (line.trim() === '')
        continue;
    execLine(line, result);
}
if (result.length > 0)
    process.stdout.write(result.join('\n') + '\n');
