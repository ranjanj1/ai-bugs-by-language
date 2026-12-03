export {};

// ---------- values ----------

class Err {
    readonly text: string;
    constructor(text: string) {
        this.text = text;
    }
}

const ERR_NUM = new Err("#NUM!");
const ERR_VALUE = new Err("#VALUE!");
const ERR_DIV = new Err("#DIV/0!");
const ERR_CYCLE = new Err("#CYCLE!");
const ERR_SYNTAX = new Err("#SYNTAX!");

type Value = bigint | string | boolean | null | Err;

const MIN64 = -(1n << 63n);
const MAX64 = (1n << 63n) - 1n;

function checkRange(n: bigint): bigint | Err {
    return n < MIN64 || n > MAX64 ? ERR_NUM : n;
}

// null means: not in whole-number form
function parseWhole(s: string): bigint | Err | null {
    const start = s.charCodeAt(0) === 45 ? 1 : 0;
    if (start >= s.length) return null;
    for (let j = start; j < s.length; j++) {
        const c = s.charCodeAt(j);
        if (c < 48 || c > 57) return null;
    }
    let k = start;
    while (k < s.length - 1 && s.charCodeAt(k) === 48) k++;
    if (s.length - k > 19) return ERR_NUM;
    let n = BigInt(s.substring(k));
    if (start === 1) n = -n;
    return checkRange(n);
}

function toNumber(v: Value): bigint | Err {
    if (typeof v === "bigint") return v;
    if (v === null) return 0n;
    if (typeof v === "boolean") return v ? 1n : 0n;
    if (typeof v === "string") {
        const n = parseWhole(v);
        return n === null ? ERR_VALUE : n;
    }
    return v;
}

function toText(v: Value): string {
    if (typeof v === "string") return v;
    if (typeof v === "bigint") return v.toString();
    if (typeof v === "boolean") return v ? "TRUE" : "FALSE";
    if (v === null) return "";
    return v.text;
}

function toTruth(v: Value): boolean | Err {
    if (typeof v === "boolean") return v;
    if (typeof v === "bigint") return v !== 0n;
    if (v === null) return false;
    if (typeof v === "string") return ERR_VALUE;
    return v;
}

function compareText(a: string, b: string): number {
    if (a === b) return 0;
    const n = Math.min(a.length, b.length);
    for (let i = 0; i < n; i++) {
        let x = a.charCodeAt(i);
        let y = b.charCodeAt(i);
        if (x !== y) {
            // reorder UTF-16 units so that surrogates sort above U+E000..U+FFFF
            if (x >= 0xd800) x = x >= 0xe000 ? x - 0x800 : x + 0x2000;
            if (y >= 0xd800) y = y >= 0xe000 ? y - 0x800 : y + 0x2000;
            return x - y;
        }
    }
    return a.length - b.length;
}

function compareValues(a: Value, b: Value): number {
    if (a === null) {
        if (b === null) return 0;
        a = typeof b === "bigint" ? 0n : typeof b === "string" ? "" : false;
    }
    if (b === null) {
        b = typeof a === "bigint" ? 0n : typeof a === "string" ? "" : false;
    }
    const ra = typeof a === "bigint" ? 0 : typeof a === "string" ? 1 : 2;
    const rb = typeof b === "bigint" ? 0 : typeof b === "string" ? 1 : 2;
    if (ra !== rb) return ra - rb;
    if (typeof a === "string") return compareText(a, b as string);
    if (typeof a === "bigint") {
        const y = b as bigint;
        return a < y ? -1 : a > y ? 1 : 0;
    }
    return Number(a) - Number(b);
}

// ---------- operators and simple functions ----------

const B_EQ = 0, B_NE = 1, B_LT = 2, B_LE = 3, B_GT = 4, B_GE = 5;
const B_CAT = 6, B_ADD = 7, B_SUB = 8, B_MUL = 9, B_DIV = 10, B_MOD = 11, B_POW = 12;

function power(a: bigint, b: bigint): bigint | Err {
    if (b < 0n) return ERR_NUM;
    if (b === 0n) return 1n;
    if (a === 0n || a === 1n) return a;
    if (a === -1n) return (b & 1n) === 0n ? 1n : -1n;
    if (b >= 64n) return ERR_NUM;
    return checkRange(a ** b);
}

function binary(op: number, a: Value, b: Value): Value {
    if (a instanceof Err) return a;
    if (b instanceof Err) return b;
    switch (op) {
        case B_EQ: return compareValues(a, b) === 0;
        case B_NE: return compareValues(a, b) !== 0;
        case B_LT: return compareValues(a, b) < 0;
        case B_LE: return compareValues(a, b) <= 0;
        case B_GT: return compareValues(a, b) > 0;
        case B_GE: return compareValues(a, b) >= 0;
        case B_CAT: return toText(a) + toText(b);
    }
    const x = toNumber(a);
    if (x instanceof Err) return x;
    const y = toNumber(b);
    if (y instanceof Err) return y;
    switch (op) {
        case B_ADD: return checkRange(x + y);
        case B_SUB: return checkRange(x - y);
        case B_MUL: return checkRange(x * y);
        case B_DIV: {
            if (y === 0n) return ERR_DIV;
            let q = x / y;
            if (x % y !== 0n && (x < 0n) !== (y < 0n)) q -= 1n;
            return checkRange(q);
        }
        case B_MOD: {
            if (y === 0n) return ERR_DIV;
            let r = x % y;
            if (r !== 0n && (r < 0n) !== (y < 0n)) r += y;
            return r;
        }
        default: return power(x, y);
    }
}

const F_NOT = 0, F_ABS = 1, F_LEN = 2, F_UPPER = 3, F_MID = 4;

function codePointCount(s: string): number {
    let n = 0;
    for (let i = 0; i < s.length; i++) {
        const c = s.charCodeAt(i);
        if (c < 0xdc00 || c > 0xdfff) n++;
    }
    return n;
}

function mid(t: Value, s: Value, c: Value): Value {
    if (t instanceof Err) return t;
    if (s instanceof Err) return s;
    if (c instanceof Err) return c;
    const text = toText(t);
    const start = toNumber(s);
    if (start instanceof Err) return start;
    const count = toNumber(c);
    if (count instanceof Err) return count;
    if (start < 1n || count < 0n) return ERR_VALUE;
    const len = text.length;
    if (start > BigInt(len)) return "";
    let skip = Number(start) - 1;
    let i = 0;
    while (skip > 0 && i < len) {
        i += (text.codePointAt(i) as number) > 0xffff ? 2 : 1;
        skip--;
    }
    const begin = i;
    let take = count > BigInt(len) ? len : Number(count);
    while (take > 0 && i < len) {
        i += (text.codePointAt(i) as number) > 0xffff ? 2 : 1;
        take--;
    }
    return text.substring(begin, i);
}

function unaryFunction(fn: number, v: Value): Value {
    if (v instanceof Err) return v;
    switch (fn) {
        case F_NOT: {
            const t = toTruth(v);
            return t instanceof Err ? t : !t;
        }
        case F_ABS: {
            const n = toNumber(v);
            if (n instanceof Err) return n;
            return checkRange(n < 0n ? -n : n);
        }
        case F_LEN: return BigInt(codePointCount(toText(v)));
        default: return toText(v).replace(/[a-z]+/g, (m) => m.toUpperCase());
    }
}

// ---------- compiled formulas ----------

const OP_CONST = 0, OP_REF = 1, OP_NEG = 2, OP_POS = 3, OP_BIN = 4, OP_FUNC = 5, OP_JMP = 6;
const OP_IFTEST = 7, OP_IFERR = 8, OP_BOOL = 9;
const OP_AGG_BEGIN = 10, OP_AGG_REF = 11, OP_AGG_EXPR = 12, OP_AGG_RANGE = 13, OP_AGG_END = 14;
const OP_TJ_BEGIN = 15, OP_TJ_VAL = 16, OP_TJ_RANGE = 17, OP_TJ_END = 18;

const A_SUM = 0, A_MIN = 1, A_MAX = 2, A_COUNT = 3;

const COLS = 703;

interface Area {
    r1: number;
    c1: number;
    r2: number;
    c2: number;
    id: number;
}

class Instr {
    op: number;
    arg: number;
    arg2: number = 0;
    val: Value = null;
    area: Area | null = null;
    constructor(op: number, arg: number) {
        this.op = op;
        this.arg = arg;
    }
}

// returns the cell key, or -1 if the string is not a cell name
function cellKey(s: string): number {
    const m = /^([A-Z]{1,2})([1-9][0-9]{0,2})$/.exec(s);
    if (m === null) return -1;
    const letters = m[1];
    let col = letters.charCodeAt(0) - 64;
    if (letters.length === 2) col = col * 26 + letters.charCodeAt(1) - 64;
    return Number(m[2]) * COLS + col;
}

function cellName(key: number): string {
    const col = key % COLS;
    const row = (key - col) / COLS;
    if (col <= 26) return String.fromCharCode(64 + col) + row;
    const d = col - 27;
    return String.fromCharCode(65 + Math.floor(d / 26), 65 + (d % 26)) + row;
}

const T_NUM = 0, T_STR = 1, T_WORD = 2, T_OP = 3, T_END = 4;

interface Token {
    type: number;
    s: string;
}

class SyntaxFail {}

function isWordChar(c: number): boolean {
    return (c >= 48 && c <= 57) || (c >= 65 && c <= 90) || (c >= 97 && c <= 122);
}

function tokenize(src: string, from: number): Token[] {
    const out: Token[] = [];
    let i = from;
    const n = src.length;
    while (i < n) {
        const ch = src[i];
        if (ch === " ") {
            i++;
        } else if (ch === '"') {
            let s = "";
            i++;
            for (;;) {
                if (i >= n) throw new SyntaxFail();
                if (src[i] === '"') {
                    if (src[i + 1] === '"') {
                        s += '"';
                        i += 2;
                    } else {
                        i++;
                        break;
                    }
                } else {
                    s += src[i];
                    i++;
                }
            }
            out.push({ type: T_STR, s });
        } else if (isWordChar(src.charCodeAt(i))) {
            let j = i + 1;
            while (j < n && isWordChar(src.charCodeAt(j))) j++;
            const w = src.substring(i, j);
            out.push({ type: /^[0-9]+$/.test(w) ? T_NUM : T_WORD, s: w });
            i = j;
        } else if (ch === "<" && (src[i + 1] === "=" || src[i + 1] === ">")) {
            out.push({ type: T_OP, s: ch + src[i + 1] });
            i += 2;
        } else if (ch === ">" && src[i + 1] === "=") {
            out.push({ type: T_OP, s: ">=" });
            i += 2;
        } else if ("=<>&+-*/%^(),:".includes(ch)) {
            out.push({ type: T_OP, s: ch });
            i++;
        } else {
            throw new SyntaxFail();
        }
    }
    out.push({ type: T_END, s: "" });
    return out;
}

class Compiler {
    private tokens: Token[];
    private pos = 0;
    readonly code: Instr[] = [];

    constructor(tokens: Token[]) {
        this.tokens = tokens;
    }

    compile(): Instr[] {
        this.comparison();
        if (this.tokens[this.pos].type !== T_END) throw new SyntaxFail();
        return this.code;
    }

    private emit(op: number, arg: number = 0): Instr {
        const ins = new Instr(op, arg);
        this.code.push(ins);
        return ins;
    }

    private emitConst(v: Value): void {
        this.emit(OP_CONST).val = v;
    }

    private peekOp(offset: number = 0): string {
        const t = this.tokens[this.pos + offset];
        return t !== undefined && t.type === T_OP ? t.s : "";
    }

    private expect(op: string): void {
        if (this.peekOp() !== op) throw new SyntaxFail();
        this.pos++;
    }

    private comparison(): void {
        this.joining();
        for (;;) {
            let op: number;
            switch (this.peekOp()) {
                case "=": op = B_EQ; break;
                case "<>": op = B_NE; break;
                case "<": op = B_LT; break;
                case "<=": op = B_LE; break;
                case ">": op = B_GT; break;
                case ">=": op = B_GE; break;
                default: return;
            }
            this.pos++;
            this.joining();
            this.emit(OP_BIN, op);
        }
    }

    private joining(): void {
        this.sums();
        while (this.peekOp() === "&") {
            this.pos++;
            this.sums();
            this.emit(OP_BIN, B_CAT);
        }
    }

    private sums(): void {
        this.products();
        for (;;) {
            const s = this.peekOp();
            if (s !== "+" && s !== "-") return;
            this.pos++;
            this.products();
            this.emit(OP_BIN, s === "+" ? B_ADD : B_SUB);
        }
    }

    private products(): void {
        this.sign();
        for (;;) {
            const s = this.peekOp();
            if (s !== "*" && s !== "/" && s !== "%") return;
            this.pos++;
            this.sign();
            this.emit(OP_BIN, s === "*" ? B_MUL : s === "/" ? B_DIV : B_MOD);
        }
    }

    private sign(): void {
        const s = this.peekOp();
        if (s === "-" || s === "+") {
            this.pos++;
            this.sign();
            this.emit(s === "-" ? OP_NEG : OP_POS);
        } else {
            this.power();
        }
    }

    private power(): void {
        this.primary();
        if (this.peekOp() === "^") {
            this.pos++;
            this.sign();
            this.emit(OP_BIN, B_POW);
        }
    }

    private primary(): void {
        const t = this.tokens[this.pos];
        if (t.type === T_NUM) {
            this.pos++;
            this.emitConst(parseWhole(t.s) as bigint | Err);
        } else if (t.type === T_STR) {
            this.pos++;
            this.emitConst(t.s);
        } else if (t.type === T_WORD) {
            this.pos++;
            const key = cellKey(t.s);
            if (key >= 0) {
                this.emit(OP_REF, key);
                return;
            }
            if (!/^[A-Za-z]+$/.test(t.s)) throw new SyntaxFail();
            const name = t.s.toUpperCase();
            if (name === "TRUE") this.emitConst(true);
            else if (name === "FALSE") this.emitConst(false);
            else this.call(name);
        } else if (this.peekOp() === "(") {
            this.pos++;
            this.comparison();
            this.expect(")");
        } else {
            throw new SyntaxFail();
        }
    }

    private call(name: string): void {
        this.expect("(");
        switch (name) {
            case "SUM": this.aggregate(A_SUM); break;
            case "MIN": this.aggregate(A_MIN); break;
            case "MAX": this.aggregate(A_MAX); break;
            case "COUNT": this.aggregate(A_COUNT); break;
            case "IF": this.ifCall(); break;
            case "IFERROR": {
                this.comparison();
                this.expect(",");
                const test = this.emit(OP_IFERR);
                this.comparison();
                test.arg = this.code.length;
                break;
            }
            case "AND": this.boolCall(false); break;
            case "OR": this.boolCall(true); break;
            case "NOT": this.fixed(F_NOT, 1); break;
            case "ABS": this.fixed(F_ABS, 1); break;
            case "LEN": this.fixed(F_LEN, 1); break;
            case "UPPER": this.fixed(F_UPPER, 1); break;
            case "MID": this.fixed(F_MID, 3); break;
            case "TEXTJOIN": this.textJoin(); break;
            default: throw new SyntaxFail();
        }
        this.expect(")");
    }

    private fixed(fn: number, count: number): void {
        for (let i = 0; i < count; i++) {
            if (i > 0) this.expect(",");
            this.comparison();
        }
        this.emit(OP_FUNC, fn);
    }

    private ifCall(): void {
        this.comparison();
        this.expect(",");
        const test = this.emit(OP_IFTEST);
        this.comparison();
        const jump = this.emit(OP_JMP);
        test.arg = this.code.length;
        if (this.peekOp() === ",") {
            this.pos++;
            this.comparison();
        } else {
            this.emitConst(false);
        }
        jump.arg = this.code.length;
        test.arg2 = this.code.length;
    }

    private boolCall(isOr: boolean): void {
        const steps: Instr[] = [];
        for (;;) {
            this.comparison();
            const step = this.emit(OP_BOOL);
            step.arg2 = isOr ? 1 : 0;
            steps.push(step);
            if (this.peekOp() !== ",") break;
            this.pos++;
        }
        this.emitConst(!isOr);
        for (const s of steps) s.arg = this.code.length;
    }

    // If the next argument is a range, consumes it and returns it.
    private tryRange(): Area | null {
        const a = this.tokens[this.pos];
        if (a.type !== T_WORD || this.peekOp(1) !== ":") return null;
        const k1 = cellKey(a.s);
        const b = this.tokens[this.pos + 2];
        if (k1 < 0 || b.type !== T_WORD) throw new SyntaxFail();
        const k2 = cellKey(b.s);
        if (k2 < 0) throw new SyntaxFail();
        this.pos += 3;
        const after = this.peekOp();
        if (after !== "," && after !== ")") throw new SyntaxFail();
        const ca = k1 % COLS, cb = k2 % COLS;
        const ra = (k1 - ca) / COLS, rb = (k2 - cb) / COLS;
        const r1 = Math.min(ra, rb), r2 = Math.max(ra, rb);
        const c1 = Math.min(ca, cb), c2 = Math.max(ca, cb);
        return { r1, c1, r2, c2, id: (r1 * COLS + c1) * 1000000 + (r2 * COLS + c2) };
    }

    private aggregate(kind: number): void {
        this.emit(OP_AGG_BEGIN);
        for (;;) {
            const area = this.tryRange();
            if (area !== null) {
                this.emit(OP_AGG_RANGE).area = area;
            } else {
                const t = this.tokens[this.pos];
                const after = this.peekOp(1);
                const bare = t.type === T_WORD && cellKey(t.s) >= 0 && (after === "," || after === ")");
                this.comparison();
                this.emit(bare ? OP_AGG_REF : OP_AGG_EXPR);
            }
            if (this.peekOp() !== ",") break;
            this.pos++;
        }
        this.emit(OP_AGG_END, kind);
    }

    private textJoin(): void {
        this.comparison();
        this.emit(OP_TJ_BEGIN);
        this.expect(",");
        for (;;) {
            const area = this.tryRange();
            if (area !== null) {
                this.emit(OP_TJ_RANGE).area = area;
            } else {
                this.comparison();
                this.emit(OP_TJ_VAL);
            }
            if (this.peekOp() !== ",") break;
            this.pos++;
        }
        this.emit(OP_TJ_END);
    }
}

// ---------- cells ----------

const SMALL = 1e12;

class Cell {
    key: number;
    code: Instr[] | null = null;
    value: Value = null;
    num: number = NaN; // the value as a number if it is a small integer
    epoch: number = -1;
    onStack: boolean = false;
    index: number = 0;
    low: number = 0;
    selfRef: boolean = false;
    constructor(key: number) {
        this.key = key;
    }
    setValue(v: Value): void {
        this.value = v;
        if (typeof v === "bigint") {
            const n = Number(v);
            this.num = n >= -SMALL && n <= SMALL ? n : NaN;
        } else {
            this.num = NaN;
        }
    }
}

const grid: (Cell | undefined)[] = new Array<Cell | undefined>(1000 * COLS).fill(undefined);
const sorted: Cell[] = []; // non-empty cells by key
let epoch = 0;

function lowerBound(key: number, from: number): number {
    let lo = from, hi = sorted.length;
    while (lo < hi) {
        const m = (lo + hi) >> 1;
        if (sorted[m].key < key) lo = m + 1;
        else hi = m;
    }
    return lo;
}

// ---------- evaluation ----------

class Acc {
    argErr: Err | null = null;
    convErr: Err | null = null;
    sum: bigint = 0n;
    min: bigint | null = null;
    max: bigint | null = null;
    count: number = 0;
    add(n: bigint): void {
        this.sum += n;
        if (this.min === null || n < this.min) this.min = n;
        if (this.max === null || n > this.max) this.max = n;
        this.count++;
    }
}

interface RangeResult {
    sum: bigint;
    min: bigint | null;
    max: bigint | null;
    count: number;
    err: Err | null;
}

class Partial {
    small = 0;
    big: bigint = 0n;
    smin = Infinity;
    smax = -Infinity;
    bmin: bigint | null = null;
    bmax: bigint | null = null;
    count = 0;
    err: Err | null = null;
    tainted = false; // touched a cell that is still being resolved

    finish(): RangeResult {
        let min = this.bmin;
        let max = this.bmax;
        if (this.smin !== Infinity) {
            const a = BigInt(this.smin);
            const b = BigInt(this.smax);
            if (min === null || a < min) min = a;
            if (max === null || b > max) max = b;
        }
        return { sum: this.big + BigInt(this.small), min, max, count: this.count, err: this.err };
    }
}

const rangeCache = new Map<number, RangeResult>();

interface Join {
    sep: string;
    parts: string[];
    err: Err | null;
}

class Frame {
    cell: Cell;
    pc = 0;
    stack: Value[] = [];
    aggs: Acc[] = [];
    joins: Join[] = [];
    ri = 0;
    part: Partial | null = null;
    constructor(cell: Cell) {
        this.cell = cell;
    }
}

let counter = 0;
const tarjan: Cell[] = [];

function unvisited(c: Cell): boolean {
    return c.code !== null && c.epoch !== epoch;
}

function openCell(c: Cell): Frame {
    c.epoch = epoch;
    c.index = c.low = counter++;
    c.onStack = true;
    c.selfRef = false;
    tarjan.push(c);
    return new Frame(c);
}

// value of a visited cell as seen from the cell `from`
function readCell(from: Cell, c: Cell): Value {
    if (c.onStack) {
        if (c === from) from.selfRef = true;
        if (c.index < from.low) from.low = c.index;
        return ERR_CYCLE;
    }
    return c.value;
}

function mergeRange(acc: Acc, r: RangeResult): void {
    if (acc.argErr === null) acc.argErr = r.err;
    acc.sum += r.sum;
    if (r.min !== null && (acc.min === null || r.min < acc.min)) acc.min = r.min;
    if (r.max !== null && (acc.max === null || r.max > acc.max)) acc.max = r.max;
    acc.count += r.count;
}

// Processes a range instruction. Returns a cell that must be evaluated first, or null when done.
function scanRange(f: Frame, area: Area, isJoin: boolean): Cell | null {
    let part = f.part;
    const { r1, c1, r2, c2 } = area;
    if (part === null) {
        part = f.part = new Partial();
        f.ri = lowerBound(r1 * COLS + c1, 0);
    }
    const join = isJoin ? f.joins[f.joins.length - 1] : null;
    const last = r2 * COLS + c2;
    const from = f.cell;
    let i = f.ri;
    const n = sorted.length;
    while (i < n) {
        const c = sorted[i];
        const key = c.key;
        if (key > last) break;
        const col = key % COLS;
        if (col < c1) {
            i = lowerBound(key - col + c1, i + 1);
            continue;
        }
        if (col > c2) {
            i = lowerBound(key - col + COLS + c1, i + 1);
            continue;
        }
        if (unvisited(c)) {
            f.ri = i;
            return c;
        }
        let v: Value;
        if (c.code !== null && c.onStack) {
            part.tainted = true;
            v = readCell(from, c);
        } else {
            v = c.value;
        }
        if (join !== null) {
            if (v instanceof Err) {
                if (join.err === null) join.err = v;
            } else if (v !== null && join.err === null) {
                join.parts.push(toText(v));
            }
        } else if (typeof v === "bigint") {
            part.count++;
            const x = c.num;
            if (x === x) {
                part.small += x;
                if (x < part.smin) part.smin = x;
                if (x > part.smax) part.smax = x;
            } else {
                part.big += v;
                if (part.bmin === null || v < part.bmin) part.bmin = v;
                if (part.bmax === null || v > part.bmax) part.bmax = v;
            }
        } else if (v instanceof Err) {
            if (part.err === null) part.err = v;
        }
        i++;
    }
    if (join === null) {
        const result = part.finish();
        if (!part.tainted) rangeCache.set(area.id, result);
        mergeRange(f.aggs[f.aggs.length - 1], result);
    }
    f.part = null;
    return null;
}

// Runs a frame. Returns a cell that must be evaluated first, or null when the formula is finished.
function run(f: Frame): Cell | null {
    const code = f.cell.code as Instr[];
    const st = f.stack;
    while (f.pc < code.length) {
        const ins = code[f.pc];
        switch (ins.op) {
            case OP_CONST:
                st.push(ins.val);
                break;
            case OP_REF: {
                const c = grid[ins.arg];
                if (c === undefined) {
                    st.push(null);
                } else if (unvisited(c)) {
                    return c;
                } else if (c.code === null) {
                    st.push(c.value);
                } else {
                    st.push(readCell(f.cell, c));
                }
                break;
            }
            case OP_NEG:
            case OP_POS: {
                const v = st.pop() as Value;
                const n = toNumber(v);
                if (n instanceof Err) st.push(n);
                else st.push(ins.op === OP_NEG ? checkRange(-n) : n);
                break;
            }
            case OP_BIN: {
                const b = st.pop() as Value;
                const a = st.pop() as Value;
                st.push(binary(ins.arg, a, b));
                break;
            }
            case OP_FUNC: {
                if (ins.arg === F_MID) {
                    const c = st.pop() as Value;
                    const s = st.pop() as Value;
                    const t = st.pop() as Value;
                    st.push(mid(t, s, c));
                } else {
                    st.push(unaryFunction(ins.arg, st.pop() as Value));
                }
                break;
            }
            case OP_JMP:
                f.pc = ins.arg;
                continue;
            case OP_IFTEST: {
                const t = toTruth(st.pop() as Value);
                if (t instanceof Err) {
                    st.push(t);
                    f.pc = ins.arg2;
                    continue;
                }
                if (!t) {
                    f.pc = ins.arg;
                    continue;
                }
                break;
            }
            case OP_IFERR:
                if (!(st[st.length - 1] instanceof Err)) {
                    f.pc = ins.arg;
                    continue;
                }
                st.pop();
                break;
            case OP_BOOL: {
                const t = toTruth(st.pop() as Value);
                const isOr = ins.arg2 === 1;
                if (t instanceof Err || t === isOr) {
                    st.push(t);
                    f.pc = ins.arg;
                    continue;
                }
                break;
            }
            case OP_AGG_BEGIN:
                f.aggs.push(new Acc());
                break;
            case OP_AGG_REF: {
                const v = st.pop() as Value;
                const acc = f.aggs[f.aggs.length - 1];
                if (v instanceof Err) {
                    if (acc.argErr === null) acc.argErr = v;
                } else if (typeof v === "bigint") {
                    acc.add(v);
                }
                break;
            }
            case OP_AGG_EXPR: {
                const v = st.pop() as Value;
                const acc = f.aggs[f.aggs.length - 1];
                if (v instanceof Err) {
                    if (acc.argErr === null) acc.argErr = v;
                } else {
                    const x = toNumber(v);
                    if (x instanceof Err) {
                        if (acc.convErr === null) acc.convErr = x;
                    } else {
                        acc.add(x);
                    }
                }
                break;
            }
            case OP_AGG_RANGE: {
                const area = ins.area as Area;
                if (f.part === null) {
                    const cached = rangeCache.get(area.id);
                    if (cached !== undefined) {
                        mergeRange(f.aggs[f.aggs.length - 1], cached);
                        break;
                    }
                }
                const need = scanRange(f, area, false);
                if (need !== null) return need;
                break;
            }
            case OP_AGG_END: {
                const acc = f.aggs.pop() as Acc;
                if (ins.arg === A_COUNT) {
                    st.push(BigInt(acc.count));
                } else if (acc.argErr !== null) {
                    st.push(acc.argErr);
                } else if (acc.convErr !== null) {
                    st.push(acc.convErr);
                } else if (ins.arg === A_SUM) {
                    st.push(checkRange(acc.sum));
                } else if (ins.arg === A_MIN) {
                    st.push(acc.min === null ? 0n : acc.min);
                } else {
                    st.push(acc.max === null ? 0n : acc.max);
                }
                break;
            }
            case OP_TJ_BEGIN: {
                const v = st.pop() as Value;
                if (v instanceof Err) f.joins.push({ sep: "", parts: [], err: v });
                else f.joins.push({ sep: toText(v), parts: [], err: null });
                break;
            }
            case OP_TJ_VAL: {
                const v = st.pop() as Value;
                const join = f.joins[f.joins.length - 1];
                if (v instanceof Err) {
                    if (join.err === null) join.err = v;
                } else if (v !== null && join.err === null) {
                    join.parts.push(toText(v));
                }
                break;
            }
            case OP_TJ_RANGE: {
                const need = scanRange(f, ins.area as Area, true);
                if (need !== null) return need;
                break;
            }
            default: { // OP_TJ_END
                const join = f.joins.pop() as Join;
                st.push(join.err !== null ? join.err : join.parts.join(join.sep));
                break;
            }
        }
        f.pc++;
    }
    return null;
}

function closeCell(f: Frame): void {
    const cell = f.cell;
    const result = f.stack.pop() as Value;
    cell.setValue(result === null ? 0n : result);
    if (cell.low !== cell.index) return;
    let w = tarjan.pop() as Cell;
    if (w === cell && !cell.selfRef) {
        w.onStack = false;
        return;
    }
    for (;;) {
        w.setValue(ERR_CYCLE);
        w.onStack = false;
        if (w === cell) break;
        w = tarjan.pop() as Cell;
    }
}

function evaluate(root: Cell): void {
    if (!unvisited(root)) return;
    const frames: Frame[] = [openCell(root)];
    while (frames.length > 0) {
        const f = frames[frames.length - 1];
        const need = run(f);
        if (need !== null) {
            frames.push(openCell(need));
        } else {
            closeCell(f);
            frames.pop();
            if (frames.length > 0) {
                const parent = frames[frames.length - 1].cell;
                if (f.cell.low < parent.low) parent.low = f.cell.low;
            }
        }
    }
}

// ---------- commands ----------

function setCell(key: number, content: string): void {
    epoch++;
    rangeCache.clear();
    const pos = lowerBound(key, 0);
    const exists = grid[key] !== undefined;
    if (content === "") {
        if (exists) {
            sorted.splice(pos, 1);
            grid[key] = undefined;
        }
        return;
    }
    const cell = new Cell(key);
    if (content.startsWith("=")) {
        try {
            cell.code = new Compiler(tokenize(content, 1)).compile();
        } catch (e) {
            if (!(e instanceof SyntaxFail)) throw e;
            cell.setValue(ERR_SYNTAX);
        }
    } else {
        const n = parseWhole(content);
        cell.setValue(n === null ? content : n);
    }
    grid[key] = cell;
    if (exists) sorted[pos] = cell;
    else sorted.splice(pos, 0, cell);
}

function main(input: string): void {
    let buffer: string[] = [];
    let size = 0;
    const flush = (): void => {
        if (buffer.length > 0) process.stdout.write(buffer.join(""));
        buffer = [];
        size = 0;
    };
    const print = (s: string): void => {
        buffer.push(s, "\n");
        size += s.length + 1;
        if (size > 1 << 20) flush();
    };

    for (let line of input.split("\n")) {
        if (line.endsWith("\r")) line = line.slice(0, -1);
        if (line.startsWith("SET ")) {
            const rest = line.slice(4);
            const sp = rest.indexOf(" ");
            const name = sp < 0 ? rest : rest.slice(0, sp);
            const content = sp < 0 ? "" : rest.slice(sp + 1);
            const key = cellKey(name);
            if (key >= 0) setCell(key, content);
        } else if (line.startsWith("GET ")) {
            const key = cellKey(line.slice(4).trim());
            if (key < 0) continue;
            const c = grid[key];
            if (c === undefined) {
                print("");
            } else {
                evaluate(c);
                print(toText(c.value));
            }
        } else if (line.trim() === "DUMP") {
            for (const c of sorted) {
                evaluate(c);
                print(cellName(c.key) + ": " + toText(c.value));
            }
        }
    }
    flush();
}

const chunks: Buffer[] = [];
process.stdin.on("data", (d: Buffer) => {
    chunks.push(d);
});
process.stdin.on("end", () => {
    main(Buffer.concat(chunks).toString("utf8"));
});
