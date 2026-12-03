import * as fs from "fs";

// All instants and wall-clock times are minutes since 1970-01-01T00:00.
// All dates are days since 1970-01-01.

const FIRST_YEAR = 1985;
const LAST_YEAR = 2065;

function dayNumber(y: number, m: number, d: number): number {
    return Date.UTC(y, m - 1, d) / 86400000;
}

// 0 = Sunday
function weekday(day: number): number {
    return (((day + 4) % 7) + 7) % 7;
}

function daysInMonth(y: number, m: number): number {
    return new Date(Date.UTC(y, m, 0)).getUTCDate();
}

// Last date that occurrences are generated for.
const LIMIT_DAY = dayNumber(2061, 12, 31);
const LIMIT_MONTH = 2061 * 12 + 11;

function parseDate(s: string): number {
    const p = s.split("-");
    return dayNumber(Number(p[0]), Number(p[1]), Number(p[2]));
}

function parseTime(s: string): number {
    const p = s.split(":");
    return Number(p[0]) * 60 + Number(p[1]);
}

function parseInstant(s: string): number {
    const p = s.split("T");
    return parseDate(p[0]) * 1440 + parseTime(p[1]);
}

function parseOffset(s: string): number {
    const sign = s.charAt(0) === "-" ? -1 : 1;
    const v = sign * parseTime(s.slice(1));
    return v === 0 ? 0 : v;
}

function pad2(n: number): string {
    return n < 10 ? "0" + n : String(n);
}

function formatOffset(o: number): string {
    const a = Math.abs(o);
    return (o < 0 ? "-" : "+") + pad2(Math.floor(a / 60)) + ":" + pad2(a % 60);
}

interface Zone {
    std: number;
    dst: number;
    stdText: string;
    dstText: string;
    // Sorted transition instants; isStart[i] tells whether daylight time begins there.
    times: number[];
    isStart: boolean[];
}

interface Rule {
    month: number;
    week: number;
    dow: number;
    time: number;
}

function parseZoneRule(s: string): Rule {
    const parts = s.split("/");
    const p = parts[0].split(".");
    return { month: Number(p[0]), week: Number(p[1]), dow: Number(p[2]), time: parseTime(parts[1]) };
}

function ruleDay(y: number, r: Rule): number {
    const first = dayNumber(y, r.month, 1);
    let d = first + ((r.dow - weekday(first) + 7) % 7) + (r.week - 1) * 7;
    const last = first + daysInMonth(y, r.month) - 1;
    while (d > last) d -= 7;
    return d;
}

function makeZone(std: number, dst: number, start: Rule | null, end: Rule | null): Zone {
    const list: { t: number; s: boolean }[] = [];
    if (start !== null && end !== null) {
        for (let y = FIRST_YEAR; y <= LAST_YEAR; y++) {
            list.push({ t: ruleDay(y, start) * 1440 + start.time - std, s: true });
            list.push({ t: ruleDay(y, end) * 1440 + end.time - dst, s: false });
        }
        list.sort((a, b) => a.t - b.t);
    }
    return {
        std,
        dst,
        stdText: formatOffset(std),
        dstText: formatOffset(dst),
        times: list.map((x) => x.t),
        isStart: list.map((x) => x.s),
    };
}

function isDaylight(z: Zone, t: number): boolean {
    const times = z.times;
    let lo = 0;
    let hi = times.length;
    while (lo < hi) {
        const mid = (lo + hi) >> 1;
        if (times[mid] <= t) lo = mid + 1;
        else hi = mid;
    }
    if (lo === 0) {
        // Before every transition (or a fixed zone).
        return times.length > 0 && !z.isStart[0];
    }
    return z.isStart[lo - 1];
}

function localToUtc(z: Zone, local: number): number {
    if (z.times.length === 0) return local - z.std;
    // The earlier candidate wins if it is valid (repeated time). Otherwise the
    // standard-time reading is either valid, or the time is in a gap, in which
    // case it is also exactly the shifted instant.
    const early = local - z.dst;
    if (isDaylight(z, early)) return early;
    return local - z.std;
}

interface Meeting {
    id: string;
    zone: Zone;
    minutes: number;
    days: Int32Array; // occurrence dates, ascending, after COUNT / UNTIL / EXCEPT
    starts: Float64Array; // UTC start of each
}

const DAY_CODES: string[] = ["SU", "MO", "TU", "WE", "TH", "FR", "SA"];

function generateDates(first: number, rule: string, count: number, until: number, except: Set<number>): number[] {
    const result: number[] = [];
    const limit = Math.min(until, LIMIT_DAY);
    let used = 0;
    // Returns false once no further dates can be accepted.
    const offer = (d: number): boolean => {
        if (d < first) return true;
        if (d > limit || used >= count) return false;
        used++;
        if (!except.has(d)) result.push(d);
        return true;
    };

    const parts = rule.split("/");
    const kind = parts[0];
    const k = Number(parts[1]);
    const firstDate = new Date(first * 86400000);
    const firstMonth = firstDate.getUTCFullYear() * 12 + firstDate.getUTCMonth();

    if (kind === "D") {
        for (let d = first; d <= limit; d += k) {
            if (!offer(d)) break;
        }
    } else if (kind === "W") {
        const offsets: number[] = [];
        for (const code of parts[2].split(",")) {
            const off = (DAY_CODES.indexOf(code) + 6) % 7;
            if (offsets.indexOf(off) < 0) offsets.push(off);
        }
        offsets.sort((a, b) => a - b);
        const monday = first - ((weekday(first) + 6) % 7);
        let going = true;
        for (let w = monday; going && w <= limit; w += 7 * k) {
            for (const off of offsets) {
                if (!offer(w + off)) {
                    going = false;
                    break;
                }
            }
        }
    } else if (kind === "M") {
        const n = Number(parts[2]);
        for (let mi = firstMonth; mi <= LIMIT_MONTH; mi += k) {
            const y = Math.floor(mi / 12);
            const m = (mi % 12) + 1;
            if (n > daysInMonth(y, m)) continue;
            if (!offer(dayNumber(y, m, n))) break;
        }
    } else {
        const spec = parts[2];
        const w = parseInt(spec.slice(0, spec.length - 2), 10);
        const target = DAY_CODES.indexOf(spec.slice(spec.length - 2));
        for (let mi = firstMonth; mi <= LIMIT_MONTH; mi += k) {
            const y = Math.floor(mi / 12);
            const m = (mi % 12) + 1;
            const start = dayNumber(y, m, 1);
            const last = start + daysInMonth(y, m) - 1;
            let d: number;
            if (w > 0) {
                d = start + ((target - weekday(start) + 7) % 7) + (w - 1) * 7;
            } else {
                d = last - ((weekday(last) - target + 7) % 7) - (-w - 1) * 7;
            }
            if (d < start || d > last) continue;
            if (!offer(d)) break;
        }
    }
    return result;
}

let output = "";

function writeAll(s: string): void {
    const buf = Buffer.from(s, "utf8");
    let off = 0;
    while (off < buf.length) {
        try {
            off += fs.writeSync(1, buf, off, buf.length - off);
        } catch (e) {
            if ((e as { code?: string }).code !== "EAGAIN") throw e;
        }
    }
}

function emit(line: string): void {
    output += line + "\n";
    if (output.length > 65536) {
        writeAll(output);
        output = "";
    }
}

const timeText: string[] = [];
for (let i = 0; i < 1440; i++) {
    timeText.push("T" + pad2(Math.floor(i / 60)) + ":" + pad2(i % 60));
}

const dateCache = new Map<number, string>();

function formatInstant(t: number): string {
    const day = Math.floor(t / 1440);
    let s = dateCache.get(day);
    if (s === undefined) {
        const d = new Date(day * 86400000);
        s = d.getUTCFullYear() + "-" + pad2(d.getUTCMonth() + 1) + "-" + pad2(d.getUTCDate());
        dateCache.set(day, s);
    }
    return s + timeText[t - day * 1440];
}

const SCALE = 1024;
const keyBuffer = new Float64Array(1 << 19);

function lowerBoundDays(a: Int32Array, v: number): number {
    let lo = 0;
    let hi = a.length;
    while (lo < hi) {
        const mid = (lo + hi) >> 1;
        if (a[mid] < v) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

// Keys of all occurrences in [from, to), sorted by start and then by meeting rank.
function collect(ranked: Meeting[], from: number, to: number): Float64Array {
    let n = 0;
    for (let r = 0; r < ranked.length; r++) {
        const m = ranked[r];
        const loDay = Math.floor((from - m.minutes + m.zone.std) / 1440) - 3;
        const hiDay = Math.floor((to + m.zone.dst) / 1440) + 3;
        const days = m.days;
        for (let i = lowerBoundDays(days, loDay); i < days.length && days[i] <= hiDay; i++) {
            const s = m.starts[i];
            if (s < to && s + m.minutes > from) {
                keyBuffer[n++] = s * SCALE + r;
            }
        }
    }
    return keyBuffer.subarray(0, n).sort();
}

function main(): void {
    const lines = fs.readFileSync(0, "utf8").split("\n");
    const zones = new Map<string, Zone>();
    const meetings: Meeting[] = [];
    let ranked: Meeting[] | null = null;

    for (const raw of lines) {
        const line = raw.trim();
        if (line === "") continue;
        const f = line.split(/\s+/);
        const cmd = f[0];
        if (cmd === "FIXED") {
            const o = parseOffset(f[2]);
            zones.set(f[1], makeZone(o, o, null, null));
        } else if (cmd === "ZONE") {
            zones.set(f[1], makeZone(parseOffset(f[2]), parseOffset(f[3]), parseZoneRule(f[4]), parseZoneRule(f[5])));
        } else if (cmd === "MEET") {
            const id = f[1];
            const zone = zones.get(f[2]) as Zone;
            const date = parseDate(f[3]);
            const time = parseTime(f[4]);
            const minutes = Number(f[5]);
            const rule = f[6];
            let count = Infinity;
            let until = Infinity;
            const except = new Set<number>();
            for (let i = 7; i + 1 < f.length; i += 2) {
                if (f[i] === "COUNT") count = Number(f[i + 1]);
                else if (f[i] === "UNTIL") until = parseDate(f[i + 1]);
                else if (f[i] === "EXCEPT") {
                    for (const d of f[i + 1].split(",")) except.add(parseDate(d));
                }
            }
            const days = Int32Array.from(generateDates(date, rule, count, until, except));
            const starts = new Float64Array(days.length);
            for (let i = 0; i < days.length; i++) {
                starts[i] = localToUtc(zone, days[i] * 1440 + time);
            }
            meetings.push({ id, zone, minutes, days, starts });
            ranked = null;
        } else if (cmd === "RANGE" || cmd === "CLASH") {
            if (ranked === null) {
                ranked = meetings.slice().sort((a, b) => (a.id < b.id ? -1 : a.id > b.id ? 1 : 0));
            }
            const from = parseInstant(f[1]);
            const to = parseInstant(f[2]);
            const keys = collect(ranked, from, to);
            if (cmd === "RANGE") {
                if (keys.length === 0) emit("NONE");
                for (let i = 0; i < keys.length; i++) {
                    const s = Math.floor(keys[i] / SCALE);
                    const m = ranked[keys[i] - s * SCALE];
                    const e = s + m.minutes;
                    const z = m.zone;
                    const sd = isDaylight(z, s);
                    const ed = isDaylight(z, e);
                    emit(
                        m.id + " " +
                        formatInstant(s) + "Z " +
                        formatInstant(e) + "Z " +
                        formatInstant(s + (sd ? z.dst : z.std)) + (sd ? z.dstText : z.stdText) + " " +
                        formatInstant(e + (ed ? z.dst : z.std)) + (ed ? z.dstText : z.stdText)
                    );
                }
            } else {
                let pairs = 0;
                for (let i = 0; i < keys.length; i++) {
                    const s = Math.floor(keys[i] / SCALE);
                    const e = s + ranked[keys[i] - s * SCALE].minutes;
                    const bound = e * SCALE;
                    let lo = i + 1;
                    let hi = keys.length;
                    while (lo < hi) {
                        const mid = (lo + hi) >> 1;
                        if (keys[mid] < bound) lo = mid + 1;
                        else hi = mid;
                    }
                    pairs += lo - i - 1;
                }
                emit(String(pairs));
            }
        }
    }
    if (output.length > 0) {
        writeAll(output);
        output = "";
    }
}

main();
