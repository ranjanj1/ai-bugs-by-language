"use strict";
Object.defineProperty(exports, "__esModule", { value: true });
const node_fs_1 = require("node:fs");
// ---------------------------------------------------------------------------
// Errors and constants
// ---------------------------------------------------------------------------
function fail() {
    throw new Error("invalid");
}
const MIN_YEAR = 1900;
const MAX_YEAR = 2199;
const MDAYS = [31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31];
const MONTH_NAMES = ["jan", "feb", "mar", "apr", "may", "jun", "jul", "aug", "sep", "oct", "nov", "dec"];
const DAY_NAMES = ["sun", "mon", "tue", "wed", "thu", "fri", "sat"];
// ---------------------------------------------------------------------------
// Calendar helpers (proleptic Gregorian, day 0 = 1970-01-01, a Thursday)
// ---------------------------------------------------------------------------
function isLeap(y) {
    return (y % 4 === 0 && y % 100 !== 0) || y % 400 === 0;
}
function daysInMonth(y, m) {
    return m === 2 && isLeap(y) ? 29 : MDAYS[m - 1];
}
function daysFromCivil(y, m, d) {
    const yy = m <= 2 ? y - 1 : y;
    const era = Math.floor(yy / 400);
    const yoe = yy - era * 400;
    const mp = m > 2 ? m - 3 : m + 9;
    const doy = Math.floor((153 * mp + 2) / 5) + d - 1;
    const doe = yoe * 365 + Math.floor(yoe / 4) - Math.floor(yoe / 100) + doy;
    return era * 146097 + doe - 719468;
}
function civil(z) {
    const zz = z + 719468;
    const era = Math.floor(zz / 146097);
    const doe = zz - era * 146097;
    const yoe = Math.floor((doe - Math.floor(doe / 1460) + Math.floor(doe / 36524) - Math.floor(doe / 146096)) / 365);
    const doy = doe - (365 * yoe + Math.floor(yoe / 4) - Math.floor(yoe / 100));
    const mp = Math.floor((5 * doy + 2) / 153);
    const d = doy - Math.floor((153 * mp + 2) / 5) + 1;
    const m = mp < 10 ? mp + 3 : mp - 9;
    const y = yoe + era * 400;
    return { y: m <= 2 ? y + 1 : y, m, d };
}
// 0 = Sunday ... 6 = Saturday
function weekdayOf(z) {
    return ((z % 7) + 7 + 4) % 7;
}
const MIN_DAY = daysFromCivil(MIN_YEAR, 1, 1);
const MAX_DAY = daysFromCivil(MAX_YEAR, 12, 31);
const MIN_T = MIN_DAY * 86400;
const MAX_T = (MAX_DAY + 1) * 86400 - 1;
const SEC_SPEC = { min: 0, max: 59, names: null, nameBase: 0, wrap: true, starLo: 0, starHi: 59, isDow: false };
const MIN_SPEC = { min: 0, max: 59, names: null, nameBase: 0, wrap: true, starLo: 0, starHi: 59, isDow: false };
const HOUR_SPEC = { min: 0, max: 23, names: null, nameBase: 0, wrap: true, starLo: 0, starHi: 23, isDow: false };
const DOM_SPEC = { min: 1, max: 31, names: null, nameBase: 0, wrap: false, starLo: 1, starHi: 31, isDow: false };
const MON_SPEC = { min: 1, max: 12, names: MONTH_NAMES, nameBase: 1, wrap: true, starLo: 1, starHi: 12, isDow: false };
const DOW_SPEC = { min: 0, max: 7, names: DAY_NAMES, nameBase: 0, wrap: true, starLo: 0, starHi: 6, isDow: true };
const YEAR_SPEC = { min: MIN_YEAR, max: MAX_YEAR, names: null, nameBase: 0, wrap: false, starLo: MIN_YEAR, starHi: MAX_YEAR, isDow: false };
function range(a, b) {
    const r = [];
    for (let i = a; i <= b; i++)
        r.push(i);
    return r;
}
function parseVal(s, spec) {
    let v;
    if (/^\d+$/.test(s)) {
        v = Number(s);
    }
    else if (spec.names !== null) {
        const idx = spec.names.indexOf(s);
        if (idx < 0)
            fail();
        v = idx + spec.nameBase;
    }
    else {
        fail();
    }
    if (v < spec.min || v > spec.max)
        fail();
    return v;
}
// One item of a comma list: *, value, a-b, each optionally with /k.
function parseItem(item, spec) {
    const parts = item.split("/");
    if (parts.length > 2)
        fail();
    const hasStep = parts.length === 2;
    let step = 1;
    if (hasStep) {
        if (!/^\d+$/.test(parts[1]))
            fail();
        step = Number(parts[1]);
        if (step < 1 || step > 9999)
            fail();
    }
    const base = parts[0];
    let list;
    if (base === "*") {
        list = range(spec.starLo, spec.starHi);
    }
    else if (base.includes("-")) {
        const ab = base.split("-");
        if (ab.length !== 2)
            fail();
        let a = parseVal(ab[0], spec);
        const b = parseVal(ab[1], spec);
        if (spec.isDow && a === 7)
            a = 0;
        if (a <= b) {
            list = range(a, b);
        }
        else if (!spec.wrap) {
            fail();
        }
        else if (spec.isDow) {
            list = [...range(a, 6), ...range(0, b)];
        }
        else {
            list = [...range(a, spec.max), ...range(spec.min, b)];
        }
    }
    else {
        const v = parseVal(base, spec);
        if (!hasStep)
            return [v];
        if (spec.isDow && v === 7)
            return [7];
        list = range(v, spec.isDow ? 6 : spec.max);
    }
    if (hasStep)
        list = list.filter((_, i) => i % step === 0);
    return list;
}
function parseNumSet(text, spec) {
    const set = new Uint8Array(spec.max + 1);
    for (const item of text.split(",")) {
        for (const v of parseItem(item, spec))
            set[v] = 1;
    }
    return set;
}
function parseDom(text) {
    const out = { num: new Uint8Array(32), L: false, LW: false, Ln: [], W: [] };
    if (text === "?") {
        for (let d = 1; d <= 31; d++)
            out.num[d] = 1;
        return out;
    }
    for (const item of text.split(",")) {
        let m;
        if (item === "l") {
            out.L = true;
        }
        else if (item === "lw") {
            out.LW = true;
        }
        else if ((m = /^l-(\d+)$/.exec(item)) !== null) {
            const n = Number(m[1]);
            if (n < 1 || n > 30)
                fail();
            out.Ln.push(n);
        }
        else if ((m = /^(\d+)w$/.exec(item)) !== null) {
            const n = Number(m[1]);
            if (n < 1 || n > 31)
                fail();
            out.W.push(n);
        }
        else {
            for (const v of parseItem(item, DOM_SPEC))
                out.num[v] = 1;
        }
    }
    return out;
}
function parseDow(text) {
    const out = { num: new Uint8Array(7), nth: [], last: [] };
    if (text === "?") {
        for (let w = 0; w < 7; w++)
            out.num[w] = 1;
        return out;
    }
    const raw = new Uint8Array(8);
    for (const item of text.split(",")) {
        let m;
        if ((m = /^([a-z]+|\d+)#(\d+)$/.exec(item)) !== null) {
            const d = parseVal(m[1], DOW_SPEC) % 7;
            const n = Number(m[2]);
            if (n < 1 || n > 5)
                fail();
            out.nth.push([d, n]);
        }
        else if ((m = /^([a-z]+|\d+)l$/.exec(item)) !== null) {
            out.last.push(parseVal(m[1], DOW_SPEC) % 7);
        }
        else {
            for (const v of parseItem(item, DOW_SPEC))
                raw[v] = 1;
        }
    }
    if (raw[7] === 1)
        raw[0] = 1;
    for (let w = 0; w < 7; w++)
        out.num[w] = raw[w];
    return out;
}
function setToList(set) {
    const r = [];
    for (let i = 0; i < set.length; i++)
        if (set[i] === 1)
            r.push(i);
    return r;
}
function buildCron(f) {
    if (f.length !== 7)
        fail();
    const [rs, rmi, rh, rdom, rmo, rdw, ry] = f;
    if (rdom === "?" && rdw === "?")
        fail();
    const domStar = rdom.startsWith("*") || rdom === "?";
    const dowStar = rdw.startsWith("*") || rdw === "?";
    const sec = parseNumSet(rs, SEC_SPEC);
    const min = parseNumSet(rmi, MIN_SPEC);
    const hour = parseNumSet(rh, HOUR_SPEC);
    const month = parseNumSet(rmo, MON_SPEC);
    const year = parseNumSet(ry, YEAR_SPEC);
    const dom = parseDom(rdom);
    const dow = parseDow(rdw);
    const secCount = setToList(sec).length;
    const secPre = [0];
    for (let i = 0; i < 60; i++)
        secPre.push(secPre[i] + sec[i]);
    return {
        kind: "cron",
        sec,
        min,
        hour,
        month,
        year,
        minList: setToList(min),
        hourList: setToList(hour),
        secPre,
        todCount: secCount * setToList(min).length * setToList(hour).length,
        dom,
        dow,
        useOr: !domStar && !dowStar,
    };
}
const MACROS = new Map([
    ["@yearly", ["0", "0", "0", "1", "1", "*"]],
    ["@monthly", ["0", "0", "0", "1", "*", "*"]],
    ["@weekly", ["0", "0", "0", "*", "*", "0"]],
    ["@daily", ["0", "0", "0", "*", "*", "*"]],
    ["@hourly", ["0", "0", "*", "*", "*", "*"]],
]);
function parseSchedule(tokens) {
    const t = tokens.map((x) => x.toLowerCase());
    if (t.length === 1 && t[0].startsWith("@")) {
        const f = MACROS.get(t[0]);
        if (f === undefined)
            fail();
        return buildCron([...f, "*"]);
    }
    if (t.length === 2 && t[0] === "@every") {
        const m = /^(\d+)([smh])$/.exec(t[1]);
        if (m === null)
            fail();
        const n = Number(m[1]);
        if (n < 1 || n > 1e9)
            fail();
        const unit = m[2] === "s" ? 1 : m[2] === "m" ? 60 : 3600;
        return { kind: "every", step: n * unit };
    }
    if (t.length === 6)
        return buildCron([...t, "*"]);
    if (t.length === 7)
        return buildCron(t);
    fail();
}
// ---------------------------------------------------------------------------
// Day matching
// ---------------------------------------------------------------------------
// Weekday (0 = Sunday) of the nearest Monday-Friday to day n, or -1.
function nearestWeekday(y, m, ld, n) {
    if (n > ld)
        return -1;
    const w = weekdayOf(daysFromCivil(y, m, n));
    if (w === 6)
        return n > 1 ? n - 1 : 3;
    if (w === 0)
        return n < ld ? n + 1 : n - 2;
    return n;
}
function lastWeekdayOfMonth(y, m, ld) {
    const w = weekdayOf(daysFromCivil(y, m, ld));
    if (w === 6)
        return ld - 1;
    if (w === 0)
        return ld - 2;
    return ld;
}
const SPECIAL = new Uint8Array(32);
// Fills out[1..ld] with 1 for matching days of the month; returns ld.
function fillMonth(c, y, m, out) {
    const ld = daysInMonth(y, m);
    const first = weekdayOf(daysFromCivil(y, m, 1));
    SPECIAL.fill(0);
    const dom = c.dom;
    if (dom.L)
        SPECIAL[ld] = 1;
    for (const n of dom.Ln)
        if (ld - n >= 1)
            SPECIAL[ld - n] = 1;
    for (const n of dom.W) {
        const nd = nearestWeekday(y, m, ld, n);
        if (nd > 0)
            SPECIAL[nd] = 1;
    }
    if (dom.LW)
        SPECIAL[lastWeekdayOfMonth(y, m, ld)] = 1;
    const dow = c.dow;
    for (let d = 1; d <= ld; d++) {
        const w = (first + d - 1) % 7;
        const domM = dom.num[d] === 1 || SPECIAL[d] === 1;
        let dowM = dow.num[w] === 1;
        if (!dowM) {
            for (const [wd, n] of dow.nth) {
                if (wd === w && Math.floor((d - 1) / 7) + 1 === n) {
                    dowM = true;
                    break;
                }
            }
        }
        if (!dowM) {
            for (const wd of dow.last) {
                if (wd === w && d + 7 > ld) {
                    dowM = true;
                    break;
                }
            }
        }
        out[d] = (c.useOr ? domM || dowM : domM && dowM) ? 1 : 0;
    }
    return ld;
}
// ---------------------------------------------------------------------------
// Time-of-day search
// ---------------------------------------------------------------------------
// Smallest allowed time of day >= start (seconds in [0, 86400)), or -1.
function firstTod(c, start) {
    const h0 = Math.floor(start / 3600);
    const m0 = Math.floor((start % 3600) / 60);
    const s0 = start % 60;
    for (let h = h0; h < 24; h++) {
        if (c.hour[h] === 0)
            continue;
        for (let m = h === h0 ? m0 : 0; m < 60; m++) {
            if (c.min[m] === 0)
                continue;
            for (let s = h === h0 && m === m0 ? s0 : 0; s < 60; s++) {
                if (c.sec[s] === 1)
                    return h * 3600 + m * 60 + s;
            }
        }
    }
    return -1;
}
// Largest allowed time of day <= limit (seconds in [0, 86400)), or -1.
function lastTod(c, limit) {
    const h0 = Math.floor(limit / 3600);
    const m0 = Math.floor((limit % 3600) / 60);
    const s0 = limit % 60;
    for (let h = h0; h >= 0; h--) {
        if (c.hour[h] === 0)
            continue;
        for (let m = h === h0 ? m0 : 59; m >= 0; m--) {
            if (c.min[m] === 0)
                continue;
            for (let s = h === h0 && m === m0 ? s0 : 59; s >= 0; s--) {
                if (c.sec[s] === 1)
                    return h * 3600 + m * 60 + s;
            }
        }
    }
    return -1;
}
// Number of allowed times of day in [a, b).
function countTod(c, a, b) {
    let cnt = 0;
    for (const h of c.hourList) {
        for (const m of c.minList) {
            const base = h * 3600 + m * 60;
            const lo = Math.min(60, Math.max(0, a - base));
            const hi = Math.min(60, Math.max(0, b - base));
            if (hi > lo)
                cnt += c.secPre[hi] - c.secPre[lo];
        }
    }
    return cnt;
}
// ---------------------------------------------------------------------------
// Searches (all times are naive seconds since 1970-01-01 00:00:00)
// ---------------------------------------------------------------------------
function nextCron(c, t0) {
    const startDay = Math.floor(t0 / 86400);
    const startTod = t0 - startDay * 86400;
    const sc = civil(startDay);
    const buf = new Uint8Array(32);
    for (let y = sc.y; y <= MAX_YEAR; y++) {
        if (c.year[y] === 0)
            continue;
        for (let m = y === sc.y ? sc.m : 1; m <= 12; m++) {
            if (c.month[m] === 0)
                continue;
            const ld = fillMonth(c, y, m, buf);
            const ms = daysFromCivil(y, m, 1);
            for (let d = 1; d <= ld; d++) {
                if (buf[d] === 0)
                    continue;
                const day = ms + d - 1;
                if (day < startDay)
                    continue;
                const r = firstTod(c, day === startDay ? startTod : 0);
                if (r >= 0)
                    return day * 86400 + r;
            }
        }
    }
    return null;
}
function prevCron(c, t1) {
    const startDay = Math.floor(t1 / 86400);
    const startTod = t1 - startDay * 86400;
    const sc = civil(startDay);
    const buf = new Uint8Array(32);
    for (let y = sc.y; y >= MIN_YEAR; y--) {
        if (c.year[y] === 0)
            continue;
        for (let m = y === sc.y ? sc.m : 12; m >= 1; m--) {
            if (c.month[m] === 0)
                continue;
            const ld = fillMonth(c, y, m, buf);
            const ms = daysFromCivil(y, m, 1);
            for (let d = ld; d >= 1; d--) {
                if (buf[d] === 0)
                    continue;
                const day = ms + d - 1;
                if (day > startDay)
                    continue;
                const r = lastTod(c, day === startDay ? startTod : 86399);
                if (r >= 0)
                    return day * 86400 + r;
            }
        }
    }
    return null;
}
function countCron(c, lo, hi) {
    const dLo = Math.floor(lo / 86400);
    const dHi = Math.floor((hi - 1) / 86400);
    const a = civil(dLo);
    const b = civil(dHi);
    const buf = new Uint8Array(32);
    let total = 0;
    for (let y = a.y; y <= b.y; y++) {
        if (c.year[y] === 0)
            continue;
        const m0 = y === a.y ? a.m : 1;
        const m1 = y === b.y ? b.m : 12;
        for (let m = m0; m <= m1; m++) {
            if (c.month[m] === 0)
                continue;
            const ld = fillMonth(c, y, m, buf);
            const ms = daysFromCivil(y, m, 1);
            for (let d = 1; d <= ld; d++) {
                if (buf[d] === 0)
                    continue;
                const day = ms + d - 1;
                if (day < dLo || day > dHi)
                    continue;
                if (day !== dLo && day !== dHi) {
                    total += c.todCount;
                }
                else {
                    const ta = day === dLo ? lo - dLo * 86400 : 0;
                    const tb = day === dHi ? hi - dHi * 86400 : 86400;
                    total += countTod(c, ta, tb);
                }
            }
        }
    }
    return total;
}
function nextTime(s, t0) {
    const t = Math.max(t0, MIN_T);
    if (t > MAX_T)
        return null;
    if (s.kind === "every") {
        const k = Math.ceil(t / s.step) * s.step;
        return k <= MAX_T ? k : null;
    }
    return nextCron(s, t);
}
// Largest matching time <= t1.
function prevTime(s, t1) {
    const t = Math.min(t1, MAX_T);
    if (t < MIN_T)
        return null;
    if (s.kind === "every") {
        const k = Math.floor(t / s.step) * s.step;
        return k >= MIN_T ? k : null;
    }
    return prevCron(s, t);
}
// Number of matching times in [lo, hi), with MIN_T <= lo < hi <= MAX_T + 1.
function countTimes(s, lo, hi) {
    if (s.kind === "every") {
        return Math.ceil(hi / s.step) - Math.ceil(lo / s.step);
    }
    return countCron(s, lo, hi);
}
// ---------------------------------------------------------------------------
// Input / output
// ---------------------------------------------------------------------------
function pad(n, w) {
    return String(n).padStart(w, "0");
}
function fmt(t) {
    const day = Math.floor(t / 86400);
    const tod = t - day * 86400;
    const c = civil(day);
    const H = Math.floor(tod / 3600);
    const M = Math.floor((tod % 3600) / 60);
    const S = tod % 60;
    return `${pad(c.y, 4)}-${pad(c.m, 2)}-${pad(c.d, 2)} ${pad(H, 2)}:${pad(M, 2)}:${pad(S, 2)}`;
}
function parseDateTime(d, t) {
    const m1 = /^(\d{4})-(\d{2})-(\d{2})$/.exec(d);
    const m2 = /^(\d{2}):(\d{2}):(\d{2})$/.exec(t);
    if (m1 === null || m2 === null)
        fail();
    const y = Number(m1[1]);
    const mo = Number(m1[2]);
    const da = Number(m1[3]);
    const h = Number(m2[1]);
    const mi = Number(m2[2]);
    const se = Number(m2[3]);
    if (mo < 1 || mo > 12)
        fail();
    if (da < 1 || da > daysInMonth(y, mo))
        fail();
    if (h > 23 || mi > 59 || se > 59)
        fail();
    return daysFromCivil(y, mo, da) * 86400 + h * 3600 + mi * 60 + se;
}
function processLine(line) {
    const tk = line.split(/\s+/);
    const cmd = tk[0].toUpperCase();
    try {
        if (cmd === "NEXT") {
            if (tk.length < 5 || !/^\d+$/.test(tk[1]))
                return ["BAD"];
            const n = Number(tk[1]);
            if (n < 1 || n > 50)
                return ["BAD"];
            const from = parseDateTime(tk[2], tk[3]);
            const s = parseSchedule(tk.slice(4));
            const res = [];
            let t = from;
            while (res.length < n && t !== null) {
                const r = nextTime(s, t);
                if (r === null)
                    break;
                res.push(fmt(r));
                t = r + 1;
            }
            if (res.length < n)
                res.push("END");
            return res;
        }
        if (cmd === "COUNT") {
            if (tk.length < 6)
                return ["BAD"];
            const from = parseDateTime(tk[1], tk[2]);
            const to = parseDateTime(tk[3], tk[4]);
            const s = parseSchedule(tk.slice(5));
            const lo = Math.max(from, MIN_T);
            const hi = Math.min(to, MAX_T + 1);
            return [String(hi > lo ? countTimes(s, lo, hi) : 0)];
        }
        if (cmd === "LAST") {
            if (tk.length < 4)
                return ["BAD"];
            const before = parseDateTime(tk[1], tk[2]);
            const s = parseSchedule(tk.slice(3));
            const r = prevTime(s, before - 1);
            return [r === null ? "NONE" : fmt(r)];
        }
        return ["BAD"];
    }
    catch {
        return ["BAD"];
    }
}
const input = (0, node_fs_1.readFileSync)(0, "utf8");
const output = [];
for (const raw of input.split(/\r?\n/)) {
    const line = raw.trim();
    if (line.length === 0)
        continue;
    for (const o of processLine(line))
        output.push(o);
}
if (output.length > 0) {
    process.stdout.write(output.join("\n") + "\n");
}
