"use strict";
// Summarise a CSV table according to a one-line request.
// Standard library only (plus the Node process/Buffer globals).
Object.defineProperty(exports, "__esModule", { value: true });
class Fail extends Error {
    kind;
    constructor(kind) {
        super(kind);
        this.kind = kind;
    }
}
function fail(kind) {
    throw new Fail(kind);
}
const NONE = { t: "none" };
const SCALE = 100000000n; // every number is an exact multiple of 1e-8
const NAME_RE = /^[\p{L}\p{Nd}_]+$/u;
const FUNC_RE = /^([\p{L}\p{Nd}_]+)\(([\p{L}\p{Nd}_]+)\)$/u;
const PN_RE = /^p(0|[1-9][0-9]*)$/;
const SIMPLE_FUNCS = new Set([
    "filled", "uniq", "sum", "mean", "min", "max", "median", "dev", "first", "last",
]);
// Unsigned number (digits, optional grouping, optional 1-6 decimals, optional %).
const NUM_SIGNED = /^([+-]?)((?:\d{1,3}(?:,\d{3})+)|\d+)(?:\.(\d{1,6}))?(%?)$/;
const NUM_PAREN = /^\(((?:\d{1,3}(?:,\d{3})+)|\d+)(?:\.(\d{1,6}))?(%?)\)$/;
// ---------- small helpers ----------
function trimSpaces(s) {
    let a = 0;
    let b = s.length;
    while (a < b && s.charCodeAt(a) === 32)
        a++;
    while (b > a && s.charCodeAt(b - 1) === 32)
        b--;
    return s.slice(a, b);
}
function isqrt(n) {
    if (n < 2n)
        return n;
    const bits = n.toString(2).length;
    let x = 1n << BigInt(Math.ceil(bits / 2)); // >= sqrt(n)
    for (;;) {
        const y = (x + n / x) >> 1n;
        if (y >= x)
            return x;
        x = y;
    }
}
function cmpRat(a, b) {
    const l = a.n * b.d;
    const r = b.n * a.d;
    return l < r ? -1 : l > r ? 1 : 0;
}
function cmpBig(a, b) {
    return a < b ? -1 : a > b ? 1 : 0;
}
// Maps UTF-16 code units so that comparing them gives code point order.
function utf16Key(c) {
    if (c >= 0xd800 && c <= 0xdfff)
        return c + 0x2000;
    if (c >= 0xe000)
        return c - 0x800;
    return c;
}
function cmpStr(a, b) {
    const n = Math.min(a.length, b.length);
    for (let i = 0; i < n; i++) {
        const x = a.charCodeAt(i);
        const y = b.charCodeAt(i);
        if (x !== y)
            return utf16Key(x) - utf16Key(y);
    }
    return a.length - b.length;
}
// Formats a non-negative integer m meaning m / 10^4, with sign if neg and m != 0.
function fmtFrac(neg, m) {
    if (m === 0n)
        return "0";
    const ip = m / 10000n;
    const fp = (m % 10000n).toString().padStart(4, "0").replace(/0+$/, "");
    return (neg ? "-" : "") + ip.toString() + (fp === "" ? "" : "." + fp);
}
// Rounds r to 4 decimals, half away from zero.
function fmtRat(r) {
    const neg = r.n < 0n;
    const a = neg ? -r.n : r.n;
    const m = (a * 20000n + r.d) / (2n * r.d); // floor(a*1e4/d + 1/2)
    return fmtFrac(neg, m);
}
function ratCell(r) {
    return { t: "num", r, s: fmtRat(r) };
}
function esc(s) {
    return s.replace(/[\\|\n\r]/g, (ch) => ch === "\n" ? "\\n" : ch === "\r" ? "\\r" : "\\" + ch);
}
function cellText(c) {
    if (c.t === "none")
        return "-";
    if (c.t === "txt")
        return esc(c.s);
    return c.s;
}
// Missing values always sort last; otherwise compare and apply direction.
function cmpCell(a, b, dir) {
    if (a.t === "none" || b.t === "none") {
        if (a.t === b.t)
            return 0;
        return a.t === "none" ? 1 : -1;
    }
    let c = 0;
    if (a.t === "num" && b.t === "num")
        c = cmpRat(a.r, b.r);
    else if (a.t === "txt" && b.t === "txt")
        c = cmpStr(a.s, b.s);
    return c * dir;
}
// ---------- numbers ----------
// Returns the value scaled by 1e8 (exact), or null if the cell is not a number.
function parseNum(cell) {
    const s = trimSpaces(cell);
    let neg;
    let ip;
    let fp;
    let pct;
    const m1 = NUM_SIGNED.exec(s);
    if (m1 !== null) {
        neg = m1[1] === "-";
        ip = m1[2];
        fp = m1[3] ?? "";
        pct = m1[4];
    }
    else {
        const m2 = NUM_PAREN.exec(s);
        if (m2 === null)
            return null;
        neg = true;
        ip = m2[1];
        fp = m2[2] ?? "";
        pct = m2[3];
    }
    const intDigits = ip.replace(/,/g, "");
    if (intDigits.length > 15)
        return null;
    const D = BigInt(intDigits + fp);
    const shift = 8 - fp.length - (pct === "%" ? 2 : 0);
    const X = D * 10n ** BigInt(shift);
    return neg ? -X : X;
}
// Sample standard deviation of xs (scaled by 1e8), xs.length >= 2.
function devCell(xs) {
    const n = BigInt(xs.length);
    let sum = 0n;
    let sumSq = 0n;
    for (const x of xs) {
        sum += x;
        sumSq += x * x;
    }
    // variance = p / q exactly
    const p = n * sumSq - sum * sum;
    const q = 10n ** 16n * n * (n - 1n);
    // X = floor(4 * variance * 1e8); largest m with (2m-1)^2 <= X gives round(sqrt) = m
    const X = (4n * SCALE * p) / q;
    let m = 0n;
    if (X >= 1n) {
        let o = isqrt(X);
        if (o % 2n === 0n)
            o -= 1n;
        m = (o + 1n) / 2n;
    }
    return { t: "num", r: { n: p, d: q }, s: fmtFrac(false, m) };
}
function numStat(fn, pn, xs) {
    const len = xs.length;
    if (fn === "dev")
        return len < 2 ? NONE : devCell(xs);
    if (len === 0)
        return NONE;
    if (fn === "sum") {
        let s = 0n;
        for (const x of xs)
            s += x;
        return ratCell({ n: s, d: SCALE });
    }
    if (fn === "mean") {
        let s = 0n;
        for (const x of xs)
            s += x;
        return ratCell({ n: s, d: SCALE * BigInt(len) });
    }
    if (fn === "min" || fn === "max") {
        let m = xs[0];
        for (const x of xs) {
            if (fn === "min" ? x < m : x > m)
                m = x;
        }
        return ratCell({ n: m, d: SCALE });
    }
    const sorted = xs.slice().sort(cmpBig);
    if (fn === "median") {
        const h = Math.floor(len / 2);
        if (len % 2 === 1)
            return ratCell({ n: sorted[h], d: SCALE });
        return ratCell({ n: sorted[h - 1] + sorted[h], d: 2n * SCALE });
    }
    // pN: r = ceil(N/100 * n), at least 1
    const r = Math.max(1, Math.ceil((pn * len) / 100));
    return ratCell({ n: sorted[r - 1], d: SCALE });
}
// ---------- request ----------
function parseItem(s) {
    if (s === "count")
        return { k: "count" };
    if (NAME_RE.test(s))
        return { k: "plain", name: s };
    const m = FUNC_RE.exec(s);
    if (m === null)
        fail("REQUEST");
    const fn = m[1];
    const col = m[2];
    if (SIMPLE_FUNCS.has(fn))
        return { k: "fn", fn, n: 0, col };
    const pm = PN_RE.exec(fn);
    if (pm === null)
        fail("REQUEST");
    const digits = pm[1];
    if (digits.length > 3 || Number(digits) > 100)
        fail("REQUEST");
    return { k: "fn", fn: "p", n: Number(digits), col };
}
function parseRequest(line) {
    const toks = line.split(" ");
    const at = (j) => {
        const v = toks[j];
        if (v === undefined)
            return fail("REQUEST");
        return v;
    };
    let i = 0;
    let keyNames = [];
    if (toks[i] === "KEY") {
        keyNames = at(i + 1).split(",");
        if (!keyNames.every((k) => NAME_RE.test(k)))
            fail("REQUEST");
        i += 2;
    }
    if (toks[i] !== "SHOW")
        fail("REQUEST");
    const items = at(i + 1).split(",").map(parseItem);
    i += 2;
    let sort = [];
    if (toks[i] === "SORT") {
        sort = at(i + 1).split(",").map((p) => {
            const m = /^(-?)([1-9][0-9]*)$/.exec(p);
            if (m === null)
                return fail("REQUEST");
            const v = Number(m[2]);
            if (v > items.length)
                return fail("REQUEST");
            return { idx: v - 1, dir: m[1] === "-" ? -1 : 1 };
        });
        i += 2;
    }
    let top = Infinity;
    if (toks[i] === "TOP") {
        const s = at(i + 1);
        if (!/^[1-9][0-9]*$/.test(s) || Number(s) > 1000000)
            fail("REQUEST");
        top = Number(s);
        i += 2;
    }
    if (i !== toks.length)
        fail("REQUEST");
    return { keyNames, items, sort, top };
}
// ---------- CSV ----------
// Returns the non-empty records. Throws CSV on malformed quoting.
function parseCsv(t) {
    const recs = [];
    const n = t.length;
    let i = 0;
    while (i < n) {
        if (t[i] === "\n") {
            i++;
            continue;
        }
        if (t[i] === "\r" && t[i + 1] === "\n") {
            i += 2;
            continue;
        }
        const fields = [];
        for (;;) {
            let f = "";
            if (t[i] === '"') {
                i++;
                for (;;) {
                    const j = t.indexOf('"', i);
                    if (j < 0)
                        fail("CSV");
                    f += t.slice(i, j);
                    if (t[j + 1] === '"') {
                        f += '"';
                        i = j + 2;
                    }
                    else {
                        i = j + 1;
                        break;
                    }
                }
                if (i < n && t[i] !== "," && t[i] !== "\n" && !(t[i] === "\r" && t[i + 1] === "\n")) {
                    fail("CSV");
                }
            }
            else {
                let j = i;
                while (j < n && t[j] !== "," && t[j] !== "\n" && !(t[j] === "\r" && t[j + 1] === "\n")) {
                    j++;
                }
                f = t.slice(i, j);
                i = j;
            }
            fields.push(f);
            if (i >= n)
                break;
            if (t[i] === ",") {
                i++;
                continue;
            }
            if (t[i] === "\n") {
                i++;
                break;
            }
            i += 2; // "\r\n"
            break;
        }
        recs.push(fields);
    }
    return recs;
}
// ---------- main logic ----------
function solve(input) {
    const nl = input.indexOf("\n");
    let reqLine = nl < 0 ? input : input.slice(0, nl);
    const rest = nl < 0 ? "" : input.slice(nl + 1);
    if (reqLine.endsWith("\r"))
        reqLine = reqLine.slice(0, -1);
    const req = parseRequest(reqLine);
    const records = parseCsv(rest);
    if (records.length === 0)
        fail("CSV");
    const header = records[0].map(trimSpaces);
    const width = header.length;
    const colIndex = new Map();
    header.forEach((name, idx) => {
        if (!colIndex.has(name))
            colIndex.set(name, idx);
    });
    const colOf = (name) => {
        const idx = colIndex.get(name);
        if (idx === undefined)
            return fail("COLUMN");
        return idx;
    };
    const keyCols = req.keyNames.map(colOf);
    const items = req.items.map((it) => {
        if (it.k === "count")
            return { k: "count" };
        if (it.k === "plain") {
            const c = colOf(it.name);
            if (!keyCols.includes(c))
                fail("COLUMN");
            return { k: "key", c };
        }
        return { k: "fn", fn: it.fn, n: it.n, c: colOf(it.col) };
    });
    const data = records.slice(1);
    for (const rec of data) {
        if (rec.length > width)
            fail("FIELDS");
    }
    const rows = data.map((rec) => {
        const row = rec.slice();
        while (row.length < width)
            row.push("");
        return row;
    });
    // Groups, in order of first appearance.
    const groups = [];
    if (keyCols.length === 0) {
        groups.push(rows.map((_, i) => i));
    }
    else {
        const groupOf = new Map();
        rows.forEach((row, ri) => {
            const key = JSON.stringify(keyCols.map((c) => row[c]));
            let g = groupOf.get(key);
            if (g === undefined) {
                g = groups.length;
                groupOf.set(key, g);
                groups.push([]);
            }
            groups[g].push(ri);
        });
    }
    const numCache = new Map();
    const numsOf = (c) => {
        let a = numCache.get(c);
        if (a === undefined) {
            a = rows.map((r) => parseNum(r[c]));
            numCache.set(c, a);
        }
        return a;
    };
    const cellOf = (it, g) => {
        if (it.k === "count")
            return ratCell({ n: BigInt(g.length), d: 1n });
        if (it.k === "key")
            return { t: "txt", s: rows[g[0]][it.c] };
        const c = it.c;
        const fn = it.fn;
        if (fn === "filled") {
            let cnt = 0;
            for (const ri of g)
                if (rows[ri][c] !== "")
                    cnt++;
            return ratCell({ n: BigInt(cnt), d: 1n });
        }
        if (fn === "uniq") {
            const set = new Set();
            for (const ri of g) {
                const v = rows[ri][c];
                if (v !== "")
                    set.add(v);
            }
            return ratCell({ n: BigInt(set.size), d: 1n });
        }
        if (fn === "first") {
            for (const ri of g) {
                const v = rows[ri][c];
                if (v !== "")
                    return { t: "txt", s: v };
            }
            return NONE;
        }
        if (fn === "last") {
            for (let j = g.length - 1; j >= 0; j--) {
                const v = rows[g[j]][c];
                if (v !== "")
                    return { t: "txt", s: v };
            }
            return NONE;
        }
        const nums = numsOf(c);
        const xs = [];
        for (const ri of g) {
            const v = nums[ri];
            if (v !== null)
                xs.push(v);
        }
        return numStat(fn, it.n, xs);
    };
    const cells = groups.map((g) => items.map((it) => cellOf(it, g)));
    const order = groups.map((_, i) => i);
    if (req.sort.length > 0) {
        order.sort((x, y) => {
            for (const k of req.sort) {
                const c = cmpCell(cells[x][k.idx], cells[y][k.idx], k.dir);
                if (c !== 0)
                    return c;
            }
            return x - y;
        });
    }
    const take = Math.min(req.top, order.length);
    let out = "";
    for (let j = 0; j < take; j++) {
        out += cells[order[j]].map(cellText).join("|") + "\n";
    }
    return out;
}
function run(input) {
    try {
        return solve(input);
    }
    catch (e) {
        if (e instanceof Fail)
            return `ERROR ${e.kind}\n`;
        throw e;
    }
}
const chunks = [];
process.stdin.on("data", (chunk) => {
    chunks.push(chunk);
});
process.stdin.on("end", () => {
    process.stdout.write(run(Buffer.concat(chunks).toString("utf8")));
});
