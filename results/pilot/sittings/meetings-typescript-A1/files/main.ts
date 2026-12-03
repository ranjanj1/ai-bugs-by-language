import { readFileSync } from "node:fs";

// All instants are minutes since 1970-01-01T00:00 (UTC or local); all dates are
// day numbers since 1970-01-01.

const FIRST_YEAR = 1988;
const LAST_YEAR = 2063;
const DAY_NAMES = ["MO", "TU", "WE", "TH", "FR", "SA", "SU"];

interface Zone {
  std: number;
  dst: number;
  times: number[]; // UTC instants of transitions, ascending
  toDst: boolean[]; // whether the transition switches daylight time on
}

interface Meeting {
  id: string;
  zone: Zone;
  minutes: number;
  starts: Int32Array; // ascending UTC start instants
}

function dayNumber(year: number, month0: number, day: number): number {
  return Math.round(Date.UTC(year, month0, day) / 86400000);
}

// Monday = 0 ... Sunday = 6
function weekday(d: number): number {
  return (((d + 3) % 7) + 7) % 7;
}

function parseDate(s: string): number {
  const p = s.split("-");
  return dayNumber(Number(p[0]), Number(p[1]) - 1, Number(p[2]));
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
  const v = parseTime(s.slice(1));
  return s[0] === "-" ? 0 - v : v;
}

function two(n: number): string {
  return n < 10 ? "0" + n : String(n);
}

const timeStrings: string[] = [];
for (let i = 0; i < 1440; i++) {
  timeStrings.push(two(Math.floor(i / 60)) + ":" + two(i % 60));
}
const dateStrings = new Map<number, string>();

function formatMinute(m: number): string {
  const d = Math.floor(m / 1440);
  let s = dateStrings.get(d);
  if (s === undefined) {
    s = new Date(d * 86400000).toISOString().slice(0, 10) + "T";
    dateStrings.set(d, s);
  }
  return s + timeStrings[m - d * 1440];
}

const offsetStrings = new Map<number, string>();

function formatOffset(o: number): string {
  let s = offsetStrings.get(o);
  if (s === undefined) {
    const a = Math.abs(o);
    s = (o < 0 ? "-" : "+") + two(Math.floor(a / 60)) + ":" + two(a % 60);
    offsetStrings.set(o, s);
  }
  return s;
}

// Returns a function giving the local minute of the yearly change.
function parseChange(s: string): (year: number) => number {
  const [datePart, timePart] = s.split("/");
  const [month, week, day] = datePart.split(".").map(Number);
  const time = parseTime(timePart);
  return (year: number): number => {
    const first = dayNumber(year, month - 1, 1);
    const next = dayNumber(year, month, 1);
    const sundayBased = (weekday(first) + 1) % 7;
    let d = first + ((day - sundayBased + 7) % 7) + 7 * (week - 1);
    while (d >= next) d -= 7;
    return d * 1440 + time;
  };
}

function makeZone(std: number, dst: number, start: string, end: string): Zone {
  const startOf = parseChange(start);
  const endOf = parseChange(end);
  const changes: { t: number; on: boolean }[] = [];
  for (let y = FIRST_YEAR; y <= LAST_YEAR; y++) {
    changes.push({ t: startOf(y) - std, on: true });
    changes.push({ t: endOf(y) - dst, on: false });
  }
  changes.sort((a, b) => a.t - b.t);
  return {
    std,
    dst,
    times: changes.map((c) => c.t),
    toDst: changes.map((c) => c.on),
  };
}

function isDst(z: Zone, u: number): boolean {
  const times = z.times;
  if (times.length === 0) return false;
  let lo = 0;
  let hi = times.length;
  while (lo < hi) {
    const mid = (lo + hi) >> 1;
    if (times[mid] <= u) lo = mid + 1;
    else hi = mid;
  }
  return lo === 0 ? !z.toDst[0] : z.toDst[lo - 1];
}

function offsetAt(z: Zone, u: number): number {
  return isDst(z, u) ? z.dst : z.std;
}

function localToUtc(z: Zone, t: number): number {
  // The daylight reading is the earlier one, so it wins when both are valid.
  // A skipped time read with the standard offset lands later by the gap.
  const early = t - z.dst;
  if (isDst(z, early)) return early;
  return t - z.std;
}

const LAST_DAY = dayNumber(2061, 11, 31);

// Dates fitting the rule, ascending, on or after `date`, up to `until`, at most `count`.
function ruleDates(date: number, rule: string, count: number, until: number): number[] {
  const out: number[] = [];
  const limit = Math.min(until, LAST_DAY);
  const parts = rule.split("/");
  const k = Number(parts[1]);
  const kind = parts[0];
  if (kind === "D") {
    for (let d = date; d <= limit && out.length < count; d += k) out.push(d);
  } else if (kind === "W") {
    const days = [...new Set(parts[2].split(",").map((n) => DAY_NAMES.indexOf(n)))];
    days.sort((a, b) => a - b);
    for (let w = date - weekday(date); w <= limit && out.length < count; w += 7 * k) {
      for (const x of days) {
        const d = w + x;
        if (d >= date && d <= limit && out.length < count) out.push(d);
      }
    }
  } else {
    const base = new Date(date * 86400000);
    let month = base.getUTCFullYear() * 12 + base.getUTCMonth();
    let monthDay = 0;
    let nth = 0;
    let wd = 0;
    if (kind === "M") {
      monthDay = Number(parts[2]);
    } else {
      const spec = parts[2];
      nth = Number(spec.slice(0, -2));
      wd = DAY_NAMES.indexOf(spec.slice(-2));
    }
    while (out.length < count) {
      const year = Math.floor(month / 12);
      const first = dayNumber(year, month % 12, 1);
      if (!(first <= limit)) break;
      const next = dayNumber(year, (month % 12) + 1, 1);
      let d: number;
      if (kind === "M") {
        d = first + monthDay - 1;
      } else if (nth > 0) {
        d = first + ((wd - weekday(first) + 7) % 7) + 7 * (nth - 1);
      } else {
        const last = next - 1;
        d = last - ((weekday(last) - wd + 7) % 7) - 7 * (-nth - 1);
      }
      if (d >= first && d < next && d >= date && d <= limit) out.push(d);
      month += k;
    }
  }
  return out;
}

// First index whose value is >= x.
function lowerBound(a: Int32Array, x: number): number {
  let lo = 0;
  let hi = a.length;
  while (lo < hi) {
    const mid = (lo + hi) >> 1;
    if (a[mid] < x) lo = mid + 1;
    else hi = mid;
  }
  return lo;
}

const zones = new Map<string, Zone>();
const meetings: Meeting[] = []; // kept sorted by id
let buffer: string[] = [];

function flush(): void {
  if (buffer.length > 0) {
    process.stdout.write(buffer.join("\n") + "\n");
    buffer = [];
  }
}

function emit(line: string): void {
  buffer.push(line);
  if (buffer.length >= 20000) flush();
}

function addMeeting(f: string[]): void {
  const zone = zones.get(f[2]);
  if (zone === undefined) return;
  const date = parseDate(f[3]);
  const time = parseTime(f[4]);
  const minutes = Number(f[5]);
  let count = Infinity;
  let until = Infinity;
  const except = new Set<number>();
  for (let i = 7; i + 1 < f.length; i += 2) {
    if (f[i] === "COUNT") count = Number(f[i + 1]);
    else if (f[i] === "UNTIL") until = parseDate(f[i + 1]);
    else if (f[i] === "EXCEPT") {
      for (const s of f[i + 1].split(",")) except.add(parseDate(s));
    }
  }
  const starts: number[] = [];
  for (const d of ruleDates(date, f[6], count, until)) {
    if (!except.has(d)) starts.push(localToUtc(zone, d * 1440 + time));
  }
  const sorted = Int32Array.from(starts);
  sorted.sort();
  const meeting: Meeting = { id: f[1], zone, minutes, starts: sorted };
  let pos = meetings.length;
  while (pos > 0 && meetings[pos - 1].id > meeting.id) pos--;
  meetings.splice(pos, 0, meeting);
}

// For every meeting, the half-open index interval of occurrences in [from, to).
function inRange(from: number, to: number): { spans: [number, number][]; total: number } {
  const spans: [number, number][] = [];
  let total = 0;
  for (const m of meetings) {
    const lo = lowerBound(m.starts, from - m.minutes + 1);
    const hi = Math.max(lo, lowerBound(m.starts, to));
    spans.push([lo, hi]);
    total += hi - lo;
  }
  return { spans, total };
}

function doRange(from: number, to: number): void {
  const { spans, total } = inRange(from, to);
  if (total === 0) {
    emit("NONE");
    return;
  }
  const keys = new Float64Array(total);
  const base = meetings.length;
  let n = 0;
  for (let i = 0; i < base; i++) {
    const starts = meetings[i].starts;
    const [lo, hi] = spans[i];
    for (let j = lo; j < hi; j++) keys[n++] = starts[j] * base + i;
  }
  keys.sort();
  for (let i = 0; i < total; i++) {
    const start = Math.floor(keys[i] / base);
    const m = meetings[keys[i] - start * base];
    const end = start + m.minutes;
    const so = offsetAt(m.zone, start);
    const eo = offsetAt(m.zone, end);
    emit(
      m.id + " " + formatMinute(start) + "Z " + formatMinute(end) + "Z " +
        formatMinute(start + so) + formatOffset(so) + " " +
        formatMinute(end + eo) + formatOffset(eo),
    );
  }
}

function doClash(from: number, to: number): void {
  const { spans, total } = inRange(from, to);
  const s = new Int32Array(total);
  const e = new Int32Array(total);
  let n = 0;
  for (let i = 0; i < meetings.length; i++) {
    const m = meetings[i];
    const [lo, hi] = spans[i];
    for (let j = lo; j < hi; j++) {
      s[n] = m.starts[j];
      e[n] = m.starts[j] + m.minutes;
      n++;
    }
  }
  s.sort();
  e.sort();
  // All pairs minus those where one ends at or before the other's start.
  let pairs = (total * (total - 1)) / 2;
  let p = 0;
  for (let j = 0; j < total; j++) {
    while (p < total && e[p] <= s[j]) p++;
    pairs -= p;
  }
  emit(String(pairs));
}

function main(): void {
  const lines = readFileSync(0, "utf8").split("\n");
  for (const raw of lines) {
    const line = raw.trim();
    if (line === "") continue;
    const f = line.split(/\s+/);
    switch (f[0]) {
      case "FIXED": {
        const o = parseOffset(f[2]);
        zones.set(f[1], { std: o, dst: o, times: [], toDst: [] });
        break;
      }
      case "ZONE":
        zones.set(f[1], makeZone(parseOffset(f[2]), parseOffset(f[3]), f[4], f[5]));
        break;
      case "MEET":
        addMeeting(f);
        break;
      case "RANGE":
        doRange(parseInstant(f[1]), parseInstant(f[2]));
        break;
      case "CLASH":
        doClash(parseInstant(f[1]), parseInstant(f[2]));
        break;
    }
  }
  flush();
}

main();
