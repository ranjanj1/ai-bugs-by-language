"use strict";
Object.defineProperty(exports, "__esModule", { value: true });
const node_fs_1 = require("node:fs");
const MODES = ["UP", "DOWN", "CEILING", "FLOOR", "HALF_UP", "HALF_DOWN", "HALF_EVEN"];
const EMAX = 9999;
const NAN = { kind: 2, neg: false, c: 0n, e: 0 };
function infinite(neg) {
    return { kind: 1, neg, c: 0n, e: 0 };
}
function clampZ(e) {
    return e > EMAX ? EMAX : e < -EMAX ? -EMAX : e;
}
function zero(neg, e) {
    return { kind: 0, neg, c: 0n, e: clampZ(e) };
}
// Finite value without any rounding or range checks.
function mk(neg, c, e) {
    return { kind: 0, neg, c, e };
}
let prec = 28;
let mode = "HALF_EVEN";
const vars = new Map();
function ndig(c) {
    return c.toString().length;
}
function babs(x) {
    return x < 0n ? -x : x;
}
function pow10(k) {
    return 10n ** BigInt(k);
}
function gcd(a, b) {
    while (b !== 0n) {
        const t = a % b;
        a = b;
        b = t;
    }
    return a;
}
function isqrt(n) {
    if (n < 2n)
        return n;
    let x = 1n << BigInt(Math.ceil(n.toString(2).length / 2));
    for (;;) {
        const y = (x + n / x) >> 1n;
        if (y >= x)
            return x;
        x = y;
    }
}
// Whether the kept digits get incremented. `inexact`: discarded part is nonzero.
// `gt` / `eq`: discarded part is above / exactly at one half of the last kept unit.
function incOf(neg, keep, inexact, gt, eq, md) {
    if (!inexact)
        return false;
    switch (md) {
        case "UP":
            return true;
        case "DOWN":
            return false;
        case "CEILING":
            return !neg;
        case "FLOOR":
            return neg;
        case "HALF_UP":
            return gt || eq;
        case "HALF_DOWN":
            return gt;
        default:
            return gt || (eq && (keep & 1n) === 1n);
    }
}
// Drops the last j (>= 1) digits of the decimal integer `str` and rounds the kept
// part. `sticky` means the true value has a further nonzero fraction below `str`.
// Returns the kept integer, possibly with one more digit than expected (carry).
function roundDrop(neg, str, j, sticky, md) {
    let s = str;
    if (s.length < j)
        s = "0".repeat(j - s.length) + s;
    const cut = s.length - j;
    const keep = cut === 0 ? 0n : BigInt(s.slice(0, cut));
    const dropped = s.slice(cut);
    if (!sticky && !/[1-9]/.test(dropped))
        return keep;
    const half = "5" + "0".repeat(j - 1);
    const eq = dropped === half && !sticky;
    const gt = dropped > half || (dropped === half && sticky);
    return incOf(neg, keep, true, gt, eq, md) ? keep + 1n : keep;
}
// If a rounded coefficient grew to prec+1 digits, drop its last zero (one exponent up).
function carryFix(k) {
    if (ndig(k) > prec)
        return { c: k / 10n, shift: 1 };
    return { c: k, shift: 0 };
}
// Final range checks for a coefficient that already has at most prec digits.
function finish(neg, c, e) {
    if (c === 0n)
        return zero(neg, e);
    const x = e + ndig(c) - 1;
    if (x > EMAX)
        return infinite(neg);
    if (x < -EMAX)
        return zero(neg, -EMAX);
    return mk(neg, c, e);
}
// Rounds an exact value c * 10^e to the current precision, then range-checks it.
function fin(neg, c, e) {
    if (c === 0n)
        return zero(neg, e);
    const str = c.toString();
    const d = str.length;
    if (d <= prec)
        return finish(neg, c, e);
    const j = d - prec;
    const cf = carryFix(roundDrop(neg, str, j, false, mode));
    return finish(neg, cf.c, e + j + cf.shift);
}
// Correctly rounded value of (N / D) * 10^E, N > 0, D > 0, to the current precision.
function roundRat(neg, N, D, E) {
    let s = prec + 1 - (ndig(N) - ndig(D));
    let str = "";
    let rem = 0n;
    for (;;) {
        let num = N;
        let den = D;
        if (s >= 0)
            num = N * pow10(s);
        else
            den = D * pow10(-s);
        const C = num / den;
        rem = num % den;
        str = C.toString();
        if (str.length >= prec + 1)
            break;
        s++;
    }
    const j = str.length - prec;
    const cf = carryFix(roundDrop(neg, str, j, rem !== 0n, mode));
    return finish(neg, cf.c, E - s + j + cf.shift);
}
// Signed integers of both operands aligned to the smaller exponent.
function alignSigned(a, b) {
    const E = Math.min(a.e, b.e);
    let A = a.c * pow10(a.e - E);
    if (a.neg)
        A = -A;
    let B = b.c * pow10(b.e - E);
    if (b.neg)
        B = -B;
    return { E, A, B };
}
// ---------------------------------------------------------------------------
// Arithmetic
// ---------------------------------------------------------------------------
function divFin(neg, a, b) {
    const d = a.e - b.e;
    const g = gcd(a.c, b.c);
    const p0 = b.c / g;
    let p = p0;
    let t2 = 0;
    let t5 = 0;
    while (p % 2n === 0n) {
        p /= 2n;
        t2++;
    }
    while (p % 5n === 0n) {
        p /= 5n;
        t5++;
    }
    if (p === 1n) {
        // The quotient terminates: exact value = m * 10^t with m not ending in 0.
        const M = Math.max(t2, t5);
        let m = ((a.c / g) * pow10(M)) / p0;
        let tz = 0;
        while (m % 10n === 0n) {
            m /= 10n;
            tz++;
        }
        const t = d - M + tz;
        const dm = ndig(m);
        if (dm <= prec) {
            const X = Math.min(Math.max(d, t + dm - prec), t);
            return finish(neg, m * pow10(t - X), X);
        }
    }
    return roundRat(neg, a.c, b.c, d);
}
function divide(a, b) {
    if (a.kind === 2 || b.kind === 2)
        return NAN;
    const neg = a.neg !== b.neg;
    if (a.kind === 1)
        return b.kind === 1 ? NAN : infinite(neg);
    if (b.kind === 1)
        return zero(neg, -EMAX);
    if (a.c === 0n)
        return b.c === 0n ? NAN : zero(neg, a.e - b.e);
    if (b.c === 0n)
        return infinite(neg);
    return divFin(neg, a, b);
}
function intDiv(a, b) {
    if (a.kind === 2 || b.kind === 2)
        return NAN;
    const neg = a.neg !== b.neg;
    if (a.kind === 1)
        return b.kind === 1 ? NAN : infinite(neg);
    if (b.kind === 1)
        return zero(neg, 0);
    if (b.c === 0n)
        return a.c === 0n ? NAN : infinite(neg);
    if (a.c === 0n)
        return zero(neg, 0);
    const { A, B } = alignSigned(a, b);
    const q = babs(A / B);
    if (ndig(q) > prec)
        return NAN;
    if (q === 0n)
        return zero(neg, 0);
    return mk(neg, q, 0);
}
function modulo(a, b) {
    if (a.kind === 2 || b.kind === 2 || a.kind === 1)
        return NAN;
    if (b.kind === 0 && b.c === 0n)
        return NAN;
    if (b.kind === 1)
        return a.c === 0n ? zero(a.neg, a.e) : fin(a.neg, a.c, a.e);
    if (a.c === 0n)
        return zero(a.neg, Math.min(a.e, b.e));
    const { E, A, B } = alignSigned(a, b);
    const Q = A / B;
    if (ndig(babs(Q)) > prec)
        return NAN;
    const R = A - B * Q;
    if (R === 0n)
        return zero(a.neg, E);
    return fin(R < 0n, babs(R), E);
}
function addD(a, b) {
    if (a.kind === 2 || b.kind === 2)
        return NAN;
    if (a.kind === 1 || b.kind === 1) {
        if (a.kind === 1 && b.kind === 1)
            return a.neg === b.neg ? a : NAN;
        return a.kind === 1 ? a : b;
    }
    const { E, A, B } = alignSigned(a, b);
    const S = A + B;
    if (S === 0n) {
        const neg = (a.neg && b.neg) || (a.neg !== b.neg && mode === "FLOOR");
        return zero(neg, E);
    }
    return fin(S < 0n, babs(S), E);
}
function subD(a, b) {
    return addD(a, { kind: b.kind, neg: !b.neg, c: b.c, e: b.e });
}
function mulD(a, b) {
    if (a.kind === 2 || b.kind === 2)
        return NAN;
    const neg = a.neg !== b.neg;
    if (a.kind === 1 || b.kind === 1) {
        const o = a.kind === 1 ? b : a;
        if (o.kind === 0 && o.c === 0n)
            return NAN;
        return infinite(neg);
    }
    if (a.c === 0n || b.c === 0n)
        return zero(neg, a.e + b.e);
    return fin(neg, a.c * b.c, a.e + b.e);
}
// Sign change (negate = true) or plus, both with rounding; zeros become positive.
function unary(a, negate) {
    if (a.kind === 2)
        return NAN;
    const neg = negate ? !a.neg : a.neg;
    if (a.kind === 1)
        return infinite(neg);
    if (a.c === 0n)
        return zero(false, a.e);
    return fin(neg, a.c, a.e);
}
// Whole number in -999..999 (also accepts 2.0), else null.
function wholeSmall(b) {
    if (b.kind !== 0)
        return null;
    if (b.c === 0n)
        return 0;
    let v;
    if (b.e >= 0) {
        if (b.e > 3)
            return null;
        v = b.c * pow10(b.e);
    }
    else {
        const k = -b.e;
        if (ndig(b.c) < k)
            return null;
        const p = pow10(k);
        if (b.c % p !== 0n)
            return null;
        v = b.c / p;
    }
    if (v > 999n)
        return null;
    const n = Number(v);
    return b.neg ? -n : n;
}
// a^(-k) for finite nonzero a and k >= 1: 1 divided by the exact power.
function powNeg(neg, a, k) {
    const Ep = a.e * k;
    let r = a.c;
    let x = 0;
    let y = 0;
    while (r % 2n === 0n) {
        r /= 2n;
        x++;
    }
    while (r % 5n === 0n) {
        r /= 5n;
        y++;
    }
    if (r === 1n) {
        // a.c = 2^x 5^y, so 1/(a.c^k) = 2^(-xk) 5^(-yk) terminates.
        const xk = x * k;
        const yk = y * k;
        const q = Math.abs(xk - yk);
        if (q <= 400) {
            const mp = xk >= yk ? 5n ** BigInt(q) : 2n ** BigInt(q);
            const dm = ndig(mp);
            if (dm <= prec) {
                const M = Math.max(xk, yk);
                const t = -Ep - M;
                const d = -Ep;
                const X = Math.min(Math.max(d, t + dm - prec), t);
                return finish(neg, mp * pow10(t - X), X);
            }
        }
    }
    return roundRat(neg, 1n, a.c ** BigInt(k), -Ep);
}
// ---- Fast path for huge powers -------------------------------------------
// Exact m^k of a big power costs milliseconds to print, so for large results the
// leading digits are computed with truncation instead. The result is used only when
// the discarded tail is clearly away from every rounding decision point; otherwise
// the caller falls back to the exact computation.
const APPROX_MIN_DIGITS = 200;
// Number of decimal digits of m^k is large enough for the approximate path.
function bigPower(m, k) {
    return Math.floor(k * Math.log10(Number(m))) + 1 > APPROX_MIN_DIGITS;
}
// Splits c = m * 10^z with m not ending in 0.
function stripZeros(c) {
    let m = c;
    let z = 0;
    while (m % 10n === 0n) {
        m /= 10n;
        z++;
    }
    return { m, z };
}
function normA(x, s, K) {
    const d = ndig(x);
    if (d > K)
        return { A: x / pow10(d - K), s: s + (d - K) };
    return { A: x * pow10(K - d), s: s - (K - d) };
}
function powApprox(m, k, K) {
    let base = normA(m, 0, K);
    let acc = null;
    let n = k;
    for (;;) {
        if (n & 1)
            acc = acc === null ? base : normA(acc.A * base.A, acc.s + base.s, K);
        n >>= 1;
        if (n === 0)
            break;
        base = normA(base.A * base.A, base.s * 2, K);
    }
    return acc ?? normA(1n, 0, K);
}
// Rounds the K+1 (or K) digit integer Q, whose true value is within `err` units of Q,
// to prec digits. Returns null when the tail is too close to a decision point.
function roundApprox(neg, Q, j, err) {
    const P = pow10(j);
    const tail = Q % P;
    if (tail <= err || tail >= P - err)
        return null;
    const H = 5n * pow10(j - 1);
    const diff = tail > H ? tail - H : H - tail;
    if (diff <= err)
        return null;
    const kept = Q / P;
    return carryFix(kept + (incOf(neg, kept, true, tail > H, false, mode) ? 1n : 0n));
}
// Approximate m^k * 10^off for k >= 1, m not ending in 0; null means "use exact path".
function powPosApprox(neg, m, off, k) {
    const K = prec + 60;
    const { A, s } = powApprox(m, k, K);
    const err = 1000000n;
    if (A < pow10(K - 1) + err || A > pow10(K) - err)
        return null;
    const j = K - prec;
    const cf = roundApprox(neg, A, j, err);
    if (cf === null)
        return null;
    return finish(neg, cf.c, off + s + j + cf.shift);
}
// Approximate m^(-k) * 10^off; null when m = 2^x or 5^y (exact case) or the tail is unclear.
function powNegApprox(neg, m, off, k) {
    const isPow = (p) => {
        let x = m;
        while (x % p === 0n)
            x /= p;
        return x === 1n;
    };
    if (isPow(2n) || isPow(5n))
        return null;
    const K = prec + 60;
    const { A, s } = powApprox(m, k, K);
    const errA = 1000000n;
    if (A < pow10(K - 1) + errA || A > pow10(K) - errA)
        return null;
    // 1/(m^k) = Q * 10^(-2K - s) with Q = floor(10^(2K) / A), K+1 digits.
    const Q = pow10(2 * K) / A;
    const j = K + 1 - prec;
    const cf = roundApprox(neg, Q, j, 10000000n);
    if (cf === null)
        return null;
    return finish(neg, cf.c, off + j - 2 * K - s + cf.shift);
}
function powD(a, b) {
    if (a.kind === 2 || b.kind === 2)
        return NAN;
    const bv = wholeSmall(b);
    if (bv === null)
        return NAN;
    if (bv === 0) {
        if (a.kind === 0 && a.c === 0n)
            return NAN;
        return mk(false, 1n, 0);
    }
    const sgn = a.neg && Math.abs(bv) % 2 === 1;
    if (a.kind === 0 && a.c === 0n) {
        return bv > 0 ? zero(sgn, a.e * bv) : infinite(sgn);
    }
    if (a.kind === 1)
        return bv > 0 ? infinite(sgn) : zero(sgn, 0);
    // a = m * 10^t with m not ending in 0, so a^b = m^b * 10^(t*b).
    const { m, z } = stripZeros(a.c);
    const t = a.e + z;
    if (bv > 0) {
        if (bigPower(m, bv)) {
            const r = powPosApprox(sgn, m, t * bv, bv);
            if (r !== null)
                return r;
        }
        return fin(sgn, a.c ** BigInt(bv), a.e * bv);
    }
    if (bigPower(m, -bv)) {
        const r = powNegApprox(sgn, m, -t * -bv, -bv);
        if (r !== null)
            return r;
    }
    return powNeg(sgn, a, -bv);
}
function sqrtD(a) {
    if (a.kind === 2)
        return NAN;
    if (a.kind === 1)
        return a.neg ? NAN : infinite(false);
    const he = Math.floor(a.e / 2);
    if (a.c === 0n)
        return zero(a.neg, he);
    if (a.neg)
        return NAN;
    // value = Cp * 10^(2h)
    let Cp = a.c;
    let h;
    if (a.e % 2 !== 0) {
        Cp = a.c * 10n;
        h = (a.e - 1) / 2;
    }
    else {
        h = a.e / 2;
    }
    const R0 = isqrt(Cp);
    if (R0 * R0 === Cp) {
        let m = R0;
        let tz = 0;
        while (m % 10n === 0n) {
            m /= 10n;
            tz++;
        }
        const t = h + tz;
        const dm = ndig(m);
        if (dm <= prec) {
            const X = Math.min(Math.max(he, t + dm - prec), t);
            return finish(false, m * pow10(t - X), X);
        }
    }
    // Inexact (or too many digits): round sqrt(Cp * 10^(2s)) with HALF_EVEN.
    const s = Math.max(0, Math.ceil((2 * prec + 1 - ndig(Cp)) / 2));
    const Y = Cp * pow10(2 * s);
    const R = isqrt(Y);
    const str = R.toString();
    const j = str.length - prec;
    const cf = carryFix(roundDrop(false, str, j, R * R !== Y, "HALF_EVEN"));
    return finish(false, cf.c, h - s + j + cf.shift);
}
// round(x, k): quantize to exponent -k using the current mode.
function roundFn(x, kd) {
    if (x.kind === 2 || kd.kind === 2)
        return NAN;
    const k = wholeSmall(kd);
    if (k === null || k < -99 || k > 99)
        return NAN;
    if (x.kind === 1)
        return x;
    const T = -k;
    if (x.c === 0n)
        return zero(x.neg, T);
    let coef;
    if (x.e === T)
        coef = x.c;
    else if (x.e > T)
        coef = x.c * pow10(x.e - T);
    else
        coef = roundDrop(x.neg, x.c.toString(), T - x.e, false, mode);
    if (coef === 0n)
        return zero(x.neg, T);
    if (ndig(coef) > prec)
        return NAN;
    return mk(x.neg, coef, T);
}
function stripFn(x) {
    if (x.kind !== 0)
        return x;
    if (x.c === 0n)
        return zero(x.neg, 0);
    let c = x.c;
    let e = x.e;
    while (c % 10n === 0n) {
        c /= 10n;
        e++;
    }
    return mk(x.neg, c, e);
}
// Value comparison: -1, 0, 1, or null if a NaN is involved.
function cmpVal(a, b) {
    if (a.kind === 2 || b.kind === 2)
        return null;
    const sa = a.kind === 1 ? (a.neg ? -2 : 2) : a.c === 0n ? 0 : a.neg ? -1 : 1;
    const sb = b.kind === 1 ? (b.neg ? -2 : 2) : b.c === 0n ? 0 : b.neg ? -1 : 1;
    if (sa !== sb)
        return sa < sb ? -1 : 1;
    if (sa === 0 || Math.abs(sa) === 2)
        return 0;
    const { A, B } = alignSigned(a, b);
    const m = A < B ? -1 : A > B ? 1 : 0;
    return sa > 0 ? m : -m;
}
// Rounds a finite nonzero value to the precision; other values unchanged.
function rnd(x) {
    if (x.kind !== 0)
        return x;
    if (x.c === 0n)
        return zero(x.neg, x.e);
    return fin(x.neg, x.c, x.e);
}
function absFn(x) {
    if (x.kind === 2)
        return NAN;
    if (x.kind === 1)
        return infinite(false);
    if (x.c === 0n)
        return zero(false, x.e);
    return fin(false, x.c, x.e);
}
function negFn(x) {
    if (x.kind === 2)
        return NAN;
    return { kind: x.kind, neg: !x.neg, c: x.c, e: x.e };
}
// ---------------------------------------------------------------------------
// Formatting
// ---------------------------------------------------------------------------
function fmt(x) {
    if (x.kind === 2)
        return "NaN";
    if (x.kind === 1)
        return x.neg ? "-Infinity" : "Infinity";
    const D = x.c.toString();
    const X = x.e + D.length - 1;
    const sign = x.neg ? "-" : "";
    if (x.e <= 0 && X >= -6) {
        const k = -x.e;
        if (k === 0)
            return sign + D;
        let digs = D;
        if (digs.length <= k)
            digs = "0".repeat(k - digs.length + 1) + digs;
        return sign + digs.slice(0, digs.length - k) + "." + digs.slice(digs.length - k);
    }
    const mant = D.length > 1 ? D[0] + "." + D.slice(1) : D;
    return sign + mant + "E" + (X >= 0 ? "+" : "-") + Math.abs(X);
}
const FUNCS = new Map([
    ["abs", 1],
    ["neg", 1],
    ["round", 2],
    ["strip", 1],
    ["min", 2],
    ["max", 2],
    ["cmp", 2],
    ["sqrt", 1],
]);
function isDigit(ch) {
    return ch !== undefined && ch >= "0" && ch <= "9";
}
function isLetter(ch) {
    return ch !== undefined && ((ch >= "a" && ch <= "z") || (ch >= "A" && ch <= "Z"));
}
// Underscore is accepted in name tokens only so that ROUND can take HALF_EVEN etc.;
// LET rejects names that are not all letters, and unknown names are ERROR.
function isNameChar(ch) {
    return isLetter(ch) || ch === "_";
}
function tokenize(s) {
    const out = [];
    let i = 0;
    while (i < s.length) {
        const ch = s[i];
        if (ch === " " || ch === "\t") {
            i++;
            continue;
        }
        if (isDigit(ch) || ch === ".") {
            let j = i;
            while (isDigit(s[j]))
                j++;
            const intPart = s.slice(i, j);
            let frac = "";
            if (s[j] === ".") {
                j++;
                const fs = j;
                while (isDigit(s[j]))
                    j++;
                frac = s.slice(fs, j);
            }
            if (intPart.length + frac.length === 0)
                throw new Error("bad number");
            let ex = 0;
            if (s[j] === "e" || s[j] === "E") {
                let k = j + 1;
                let sign = 1;
                if (s[k] === "+" || s[k] === "-") {
                    if (s[k] === "-")
                        sign = -1;
                    k++;
                }
                const ds = k;
                while (isDigit(s[k]))
                    k++;
                const nd = k - ds;
                if (nd > 0) {
                    if (nd > 4)
                        throw new Error("exponent too long");
                    ex = sign * Number(s.slice(ds, k));
                    j = k;
                }
            }
            out.push({ t: "num", raw: s.slice(i, j), c: BigInt(intPart + frac), e: ex - frac.length });
            i = j;
            continue;
        }
        if (isNameChar(ch)) {
            let j = i;
            while (isNameChar(s[j]))
                j++;
            out.push({ t: "name", v: s.slice(i, j) });
            i = j;
            continue;
        }
        if (ch === "/" && s[i + 1] === "/") {
            out.push({ t: "op", v: "//" });
            i += 2;
            continue;
        }
        if ("+-*/%^(),".includes(ch)) {
            out.push({ t: "op", v: ch });
            i++;
            continue;
        }
        throw new Error("bad character");
    }
    return out;
}
function parseTokens(toks) {
    let pos = 0;
    const fail = () => {
        throw new Error("syntax");
    };
    const opAt = () => {
        const t = toks[pos];
        return t !== undefined && t.t === "op" ? t.v : null;
    };
    function expr() {
        let l = term();
        for (;;) {
            const o = opAt();
            if (o !== "+" && o !== "-")
                break;
            pos++;
            const r = term();
            l = { k: "bin", op: o, l, r };
        }
        return l;
    }
    function term() {
        let l = unary();
        for (;;) {
            const o = opAt();
            if (o !== "*" && o !== "/" && o !== "//" && o !== "%")
                break;
            pos++;
            const r = unary();
            l = { k: "bin", op: o, l, r };
        }
        return l;
    }
    function unary() {
        const o = opAt();
        if (o === "+" || o === "-") {
            pos++;
            const x = unary();
            return o === "-" ? { k: "neg", x } : { k: "pos", x };
        }
        return power();
    }
    function power() {
        const base = primary();
        if (opAt() === "^") {
            pos++;
            const r = powRhs();
            return { k: "bin", op: "^", l: base, r };
        }
        return base;
    }
    // Right operand of ^: may carry a sign; right associative.
    function powRhs() {
        const o = opAt();
        if (o === "+" || o === "-") {
            pos++;
            const x = powRhs();
            return o === "-" ? { k: "neg", x } : { k: "pos", x };
        }
        return power();
    }
    function primary() {
        const t = toks[pos];
        if (t === undefined)
            return fail();
        if (t.t === "num") {
            pos++;
            return { k: "lit", c: t.c, e: t.e };
        }
        if (t.t === "name") {
            pos++;
            if (opAt() === "(") {
                const arity = FUNCS.get(t.v);
                if (arity === undefined)
                    return fail();
                pos++;
                const args = [expr()];
                if (opAt() === ",") {
                    pos++;
                    args.push(expr());
                }
                if (opAt() !== ")")
                    return fail();
                pos++;
                if (args.length !== arity)
                    return fail();
                return { k: "call", fn: t.v, args };
            }
            const low = t.v.toLowerCase();
            if (low === "nan")
                return { k: "nan" };
            if (low === "inf")
                return { k: "inf" };
            return { k: "var", name: t.v };
        }
        if (opAt() === "(") {
            pos++;
            const x = expr();
            if (opAt() !== ")")
                return fail();
            pos++;
            return x;
        }
        return fail();
    }
    const root = expr();
    if (pos !== toks.length)
        fail();
    return root;
}
// ---------------------------------------------------------------------------
// Evaluation
// ---------------------------------------------------------------------------
function minMax(x, y, isMin) {
    const c = cmpVal(x, y);
    if (c === null)
        return NAN;
    if (isMin)
        return rnd(c <= 0 ? x : y);
    return rnd(c >= 0 ? x : y);
}
function callFn(name, args) {
    const x = args[0];
    const y = args[1];
    switch (name) {
        case "abs":
            return absFn(x);
        case "neg":
            return negFn(x);
        case "round":
            return roundFn(x, y);
        case "strip":
            return stripFn(x);
        case "min":
            return minMax(x, y, true);
        case "max":
            return minMax(x, y, false);
        case "cmp": {
            const c = cmpVal(x, y);
            if (c === null)
                return NAN;
            if (c < 0)
                return mk(true, 1n, 0);
            if (c > 0)
                return mk(false, 1n, 0);
            return zero(false, 0);
        }
        case "sqrt":
            return sqrtD(x);
    }
    throw new Error("unknown function");
}
function evalNode(n) {
    switch (n.k) {
        case "lit":
            return fin(false, n.c, n.e);
        case "nan":
            return NAN;
        case "inf":
            return infinite(false);
        case "var": {
            const v = vars.get(n.name);
            if (v === undefined)
                throw new Error("unknown name");
            return v;
        }
        case "neg":
            return unary(evalNode(n.x), true);
        case "pos":
            return unary(evalNode(n.x), false);
        case "bin": {
            const l = evalNode(n.l);
            const r = evalNode(n.r);
            switch (n.op) {
                case "+":
                    return addD(l, r);
                case "-":
                    return subD(l, r);
                case "*":
                    return mulD(l, r);
                case "/":
                    return divide(l, r);
                case "//":
                    return intDiv(l, r);
                case "%":
                    return modulo(l, r);
                case "^":
                    return powD(l, r);
            }
            throw new Error("bad operator");
        }
        case "call": {
            const args = n.args.map(evalNode);
            return callFn(n.fn, args);
        }
    }
}
// ---------------------------------------------------------------------------
// Line processing
// ---------------------------------------------------------------------------
// Returns the output line, or null when the command prints nothing.
function processLine(line) {
    try {
        const toks = tokenize(line);
        if (toks.length === 0)
            return "ERROR";
        // A keyword starts a command only when its argument has the command's shape;
        // otherwise the line is an expression (so PREC, ROUND, LET can also be names).
        const first = toks[0];
        const second = toks[1];
        if (first.t === "name" && first.v === "PREC" && toks.length === 2 && second?.t === "num") {
            if (!/^[0-9]+$/.test(second.raw))
                return "ERROR";
            const n = Number(second.raw);
            if (n < 1 || n > 60)
                return "ERROR";
            prec = n;
            return null;
        }
        if (first.t === "name" && first.v === "ROUND" && toks.length === 2 && second?.t === "name") {
            if (!MODES.includes(second.v))
                return "ERROR";
            mode = second.v;
            return null;
        }
        if (first.t === "name" && first.v === "LET" && toks.length >= 3 && second?.t === "name") {
            const nm = second.v;
            const low = nm.toLowerCase();
            if (!/^[A-Za-z]+$/.test(nm) || low === "nan" || low === "inf" || FUNCS.has(nm))
                return "ERROR";
            const value = evalNode(parseTokens(toks.slice(2)));
            vars.set(nm, value);
            return null;
        }
        return fmt(evalNode(parseTokens(toks)));
    }
    catch {
        return "ERROR";
    }
}
const text = (0, node_fs_1.readFileSync)(0, "utf8");
const rawLines = text.split("\n");
if (rawLines.length > 0 && rawLines[rawLines.length - 1] === "")
    rawLines.pop();
const outLines = [];
for (const raw of rawLines) {
    const r = processLine(raw.endsWith("\r") ? raw.slice(0, -1) : raw);
    if (r !== null)
        outLines.push(r);
}
if (outLines.length > 0)
    process.stdout.write(outLines.join("\n") + "\n");
