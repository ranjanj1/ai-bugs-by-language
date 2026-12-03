"use strict";
// Multi-currency ledger with exact decimal arithmetic.
// All amounts are BigInt counts of the smallest currency unit.
Object.defineProperty(exports, "__esModule", { value: true });
class Fail extends Error {
    reason;
    constructor(reason) {
        super(reason);
        this.reason = reason;
    }
}
function fail(reason) {
    throw new Fail(reason);
}
const RATE_DEC = 20;
const PCT_DEC = 10;
const NAME_RE = /^[A-Za-z0-9]{1,12}$/;
const CODE_RE = /^[A-Z]{3}$/;
const DIGITS_RE = /^[0-8]$/;
const AMOUNT_RE = /^[0-9]+(?:\.[0-9]+)?$/;
const PCT_RE = /^-?[0-9]+(?:\.[0-9]+)?$/;
const PAIR_RE = /^([A-Za-z0-9]{1,12}):([0-9]{1,12})$/;
function pow10(n) {
    return 10n ** BigInt(n);
}
// Half-even rounding of n / d, for n >= 0 and d > 0.
function divRound(n, d) {
    const q = n / d;
    const twice = 2n * (n % d);
    if (twice > d || (twice === d && q % 2n === 1n))
        return q + 1n;
    return q;
}
// Half-even rounding of n / d for any sign of n (symmetric around zero), d > 0.
function divRoundSigned(n, d) {
    return n < 0n ? -divRound(-n, d) : divRound(n, d);
}
// Splits a syntax-checked unsigned decimal into its integer and fraction digit strings.
function splitDec(s) {
    const i = s.indexOf(".");
    return i < 0 ? [s, ""] : [s.slice(0, i), s.slice(i + 1)];
}
// Smallest-unit value of an unsigned amount for a currency with d decimals,
// or null if the amount has more significant decimals than d.
function toUnits(s, d) {
    const [ip, fp] = splitDec(s);
    const f = fp.replace(/0+$/, "");
    if (f.length > d)
        return null;
    const intPart = BigInt(ip) * pow10(d);
    return d === 0 ? intPart : intPart + BigInt(f.padEnd(d, "0"));
}
// Amount used in DEP, WD, XFER, SPLIT: must be valid and non-zero.
function amountOf(s, d) {
    const u = toUnits(s, d);
    if (u === null || u === 0n)
        fail("AMOUNT");
    return u;
}
// Account limit: must be valid, zero is fine.
function limitOf(s, d) {
    const u = toUnits(s, d);
    if (u === null)
        fail("AMOUNT");
    return u;
}
// Rate as an integer scaled by 10^RATE_DEC. Syntax error if too many decimals or zero.
function parseRate(s) {
    if (!AMOUNT_RE.test(s))
        fail("SYNTAX");
    const [ip, fp] = splitDec(s);
    if (fp.length > RATE_DEC)
        fail("SYNTAX");
    const r = BigInt(ip + fp.padEnd(RATE_DEC, "0"));
    if (r === 0n)
        fail("SYNTAX");
    return r;
}
// Percent as a signed integer scaled by 10^PCT_DEC.
function parsePct(s) {
    if (!PCT_RE.test(s))
        fail("SYNTAX");
    const neg = s.startsWith("-");
    const [ip, fp] = splitDec(neg ? s.slice(1) : s);
    if (fp.length > PCT_DEC)
        fail("SYNTAX");
    const v = BigInt(ip + fp.padEnd(PCT_DEC, "0"));
    return neg ? -v : v;
}
// Prints an amount with exactly d decimals (no dot when d is 0).
function fmt(v, d) {
    const neg = v < 0n;
    let s = (neg ? -v : v).toString();
    if (d > 0) {
        s = s.padStart(d + 1, "0");
        s = s.slice(0, s.length - d) + "." + s.slice(s.length - d);
    }
    return (neg ? "-" : "") + s;
}
function newState() {
    return { cur: new Map(), acc: new Map(), rate: new Map() };
}
function cloneState(s) {
    const acc = new Map();
    for (const [k, a] of s.acc)
        acc.set(k, { ...a });
    return { cur: new Map(s.cur), acc, rate: new Map(s.rate) };
}
function getAcc(st, name) {
    const a = st.acc.get(name);
    if (a === undefined)
        fail("UNKNOWN");
    return a;
}
function decOf(st, code) {
    const d = st.cur.get(code);
    if (d === undefined)
        fail("UNKNOWN");
    return d;
}
function cmdCur(f, st) {
    if (f.length !== 3)
        fail("SYNTAX");
    const [, code, digits] = f;
    if (!CODE_RE.test(code) || !DIGITS_RE.test(digits))
        fail("SYNTAX");
    if (st.cur.has(code))
        fail("EXISTS");
    st.cur.set(code, Number(digits));
    return "OK";
}
function cmdAcc(f, st) {
    if (f.length !== 3 && f.length !== 4)
        fail("SYNTAX");
    const [, name, code] = f;
    if (!NAME_RE.test(name) || !CODE_RE.test(code))
        fail("SYNTAX");
    if (f.length === 4 && !AMOUNT_RE.test(f[3]))
        fail("SYNTAX");
    if (st.acc.has(name))
        fail("EXISTS");
    const d = decOf(st, code);
    const limit = f.length === 4 ? limitOf(f[3], d) : 0n;
    st.acc.set(name, { cur: code, bal: 0n, limit });
    return "OK";
}
function cmdRate(f, st) {
    if (f.length !== 4)
        fail("SYNTAX");
    const [, from, to, rs] = f;
    if (!CODE_RE.test(from) || !CODE_RE.test(to))
        fail("SYNTAX");
    const r = parseRate(rs);
    decOf(st, from);
    decOf(st, to);
    st.rate.set(from + to, r);
    return "OK";
}
function cmdDep(f, st) {
    if (f.length !== 3)
        fail("SYNTAX");
    const [, name, amt] = f;
    if (!NAME_RE.test(name) || !AMOUNT_RE.test(amt))
        fail("SYNTAX");
    const a = getAcc(st, name);
    const u = amountOf(amt, decOf(st, a.cur));
    a.bal += u;
    return "OK";
}
function cmdWd(f, st) {
    if (f.length !== 3)
        fail("SYNTAX");
    const [, name, amt] = f;
    if (!NAME_RE.test(name) || !AMOUNT_RE.test(amt))
        fail("SYNTAX");
    const a = getAcc(st, name);
    const u = amountOf(amt, decOf(st, a.cur));
    if (a.bal - u < -a.limit)
        fail("FUNDS");
    a.bal -= u;
    return "OK";
}
function cmdXfer(f, st) {
    if (f.length !== 4)
        fail("SYNTAX");
    const [, an, bn, amt] = f;
    if (!NAME_RE.test(an) || !NAME_RE.test(bn) || !AMOUNT_RE.test(amt))
        fail("SYNTAX");
    const A = getAcc(st, an);
    const B = getAcc(st, bn);
    const da = decOf(st, A.cur);
    const db = decOf(st, B.cur);
    // Converts a's smallest units into b's smallest units.
    let convert = (u) => u;
    if (A.cur !== B.cur) {
        const mul = st.rate.get(A.cur + B.cur);
        if (mul !== undefined) {
            // 1 unit of a = mul/10^RATE_DEC units of b
            convert = (u) => divRound(u * mul * pow10(db), pow10(da + RATE_DEC));
        }
        else {
            const div = st.rate.get(B.cur + A.cur);
            if (div === undefined)
                fail("NORATE");
            // 1 unit of b = div/10^RATE_DEC units of a, so divide
            convert = (u) => divRound(u * pow10(RATE_DEC + db), div * pow10(da));
        }
    }
    const u = amountOf(amt, da);
    if (A.bal - u < -A.limit)
        fail("FUNDS");
    const credit = convert(u);
    A.bal -= u;
    B.bal += credit;
    return "OK";
}
function cmdSplit(f, st) {
    if (f.length < 4)
        fail("SYNTAX");
    const [, an, amt] = f;
    if (!NAME_RE.test(an) || !AMOUNT_RE.test(amt))
        fail("SYNTAX");
    // Weights per account, merged when an account is listed more than once.
    // Map keeps first-listing order, which is the tie-break order.
    const weights = new Map();
    for (const p of f.slice(3)) {
        const m = PAIR_RE.exec(p);
        if (m === null)
            fail("SYNTAX");
        weights.set(m[1], (weights.get(m[1]) ?? 0n) + BigInt(m[2]));
    }
    const A = getAcc(st, an);
    const names = [...weights.keys()];
    const targets = names.map((n) => getAcc(st, n));
    for (const t of targets) {
        if (t.cur !== A.cur)
            fail("CURRENCY");
    }
    const u = amountOf(amt, decOf(st, A.cur));
    const w = names.map((n) => weights.get(n));
    let total = 0n;
    for (const x of w)
        total += x;
    if (total === 0n)
        fail("WEIGHT");
    if (A.bal - u < -A.limit)
        fail("FUNDS");
    const n = names.length;
    const share = new Array(n);
    const frac = new Array(n);
    let given = 0n;
    for (let i = 0; i < n; i++) {
        const num = u * w[i];
        share[i] = num / total;
        frac[i] = num % total;
        given += share[i];
    }
    // Leftover units (always fewer than n) go to the largest fractions, ties to earlier listing.
    const leftover = Number(u - given);
    const order = Array.from({ length: n }, (_, i) => i).sort((i, j) => {
        if (frac[i] !== frac[j])
            return frac[i] > frac[j] ? -1 : 1;
        return i - j;
    });
    for (let k = 0; k < leftover; k++)
        share[order[k]] += 1n;
    A.bal -= u;
    for (let i = 0; i < n; i++)
        targets[i].bal += share[i];
    return "OK";
}
function cmdInt(f, st) {
    if (f.length !== 3)
        fail("SYNTAX");
    const [, name, pct] = f;
    if (!NAME_RE.test(name))
        fail("SYNTAX");
    const p = parsePct(pct);
    const a = getAcc(st, name);
    a.bal += divRoundSigned(a.bal * p, pow10(PCT_DEC) * 100n);
    return "OK";
}
function cmdBal(f, st) {
    if (f.length !== 2)
        fail("SYNTAX");
    const [, name] = f;
    if (!NAME_RE.test(name))
        fail("SYNTAX");
    const a = getAcc(st, name);
    return fmt(a.bal, decOf(st, a.cur));
}
function cmdTotal(f, st) {
    if (f.length !== 2)
        fail("SYNTAX");
    const [, code] = f;
    if (!CODE_RE.test(code))
        fail("SYNTAX");
    const d = decOf(st, code);
    let t = 0n;
    for (const a of st.acc.values()) {
        if (a.cur === code)
            t += a.bal;
    }
    return fmt(t, d);
}
function execCmd(line, ctx) {
    const f = line.split(" ");
    switch (f[0]) {
        case "CUR":
            return cmdCur(f, ctx.st);
        case "ACC":
            return cmdAcc(f, ctx.st);
        case "RATE":
            return cmdRate(f, ctx.st);
        case "DEP":
            return cmdDep(f, ctx.st);
        case "WD":
            return cmdWd(f, ctx.st);
        case "XFER":
            return cmdXfer(f, ctx.st);
        case "SPLIT":
            return cmdSplit(f, ctx.st);
        case "INT":
            return cmdInt(f, ctx.st);
        case "BAL":
            return cmdBal(f, ctx.st);
        case "TOTAL":
            return cmdTotal(f, ctx.st);
        case "BEGIN":
            if (f.length !== 1)
                fail("SYNTAX");
            ctx.stack.push(cloneState(ctx.st));
            return "OK";
        case "ROLLBACK":
            if (f.length !== 1)
                fail("SYNTAX");
            if (ctx.stack.length === 0)
                fail("UNKNOWN");
            ctx.st = ctx.stack.pop();
            return "OK";
        case "COMMIT":
            if (f.length !== 1)
                fail("SYNTAX");
            if (ctx.stack.length === 0)
                fail("UNKNOWN");
            ctx.stack.pop();
            return "OK";
        default:
            fail("SYNTAX");
    }
}
function solve(input) {
    const ctx = { st: newState(), stack: [] };
    const out = [];
    for (let line of input.split("\n")) {
        if (line.endsWith("\r"))
            line = line.slice(0, -1);
        if (line === "")
            continue;
        try {
            out.push(execCmd(line, ctx));
        }
        catch (e) {
            if (e instanceof Fail)
                out.push("ERR " + e.reason);
            else
                throw e;
        }
    }
    return out.map((s) => s + "\n").join("");
}
let input = "";
process.stdin.setEncoding("utf8");
process.stdin.on("data", (chunk) => {
    input += chunk;
});
process.stdin.on("end", () => {
    process.stdout.write(solve(input));
});
