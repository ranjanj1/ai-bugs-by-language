// Work out when jobs run: NEXT / COUNT / LAST over cron-like expressions.
// All times are naive local wall-clock times, held as integer seconds since 1970-01-01 00:00:00.
import { readFileSync } from 'node:fs';

const DAY = 86400;

// ---------------------------------------------------------------------------
// Calendar helpers (proleptic Gregorian)
// ---------------------------------------------------------------------------

function floorDiv(a: number, b: number): number {
  let q = Math.floor(a / b);
  const r = a - q * b;
  if (r < 0) q -= 1;
  else if (r >= b) q += 1;
  return q;
}

function isLeap(y: number): boolean {
  return (y % 4 === 0 && y % 100 !== 0) || y % 400 === 0;
}

function daysInMonth(y: number, m: number): number {
  if (m === 2) return isLeap(y) ? 29 : 28;
  return m === 4 || m === 6 || m === 9 || m === 11 ? 30 : 31;
}

// Days since 1970-01-01 for a civil date.
function daysFromCivil(year: number, month: number, day: number): number {
  const y = month <= 2 ? year - 1 : year;
  const era = Math.floor(y / 400);
  const yoe = y - era * 400;
  const mp = (month + 9) % 12;
  const doy = Math.floor((153 * mp + 2) / 5) + day - 1;
  const doe = yoe * 365 + Math.floor(yoe / 4) - Math.floor(yoe / 100) + doy;
  return era * 146097 + doe - 719468;
}

function civilFromDays(days: number): [number, number, number] {
  const z = days + 719468;
  const era = Math.floor(z / 146097);
  const doe = z - era * 146097;
  const yoe = Math.floor(
    (doe - Math.floor(doe / 1460) + Math.floor(doe / 36524) - Math.floor(doe / 146096)) / 365,
  );
  const doy = doe - (365 * yoe + Math.floor(yoe / 4) - Math.floor(yoe / 100));
  const mp = Math.floor((5 * doy + 2) / 153);
  const d = doy - Math.floor((153 * mp + 2) / 5) + 1;
  const m = mp < 10 ? mp + 3 : mp - 9;
  const y = yoe + era * 400 + (m <= 2 ? 1 : 0);
  return [y, m, d];
}

// 0 = Sunday ... 6 = Saturday. 1970-01-01 was a Thursday.
function weekdayOfDay(days: number): number {
  const w = (days + 4) % 7;
  return w < 0 ? w + 7 : w;
}

function ymOfDay(day: number): [number, number] {
  const [y, m] = civilFromDays(day);
  return [y, m];
}

const MIN_T = daysFromCivil(1900, 1, 1) * DAY; // 1900-01-01 00:00:00
const MAX_T = daysFromCivil(2200, 1, 1) * DAY - 1; // 2199-12-31 23:59:59

function pad(n: number, w: number): string {
  return String(n).padStart(w, '0');
}

function formatTime(t: number): string {
  const days = floorDiv(t, DAY);
  const sod = t - days * DAY;
  const [y, m, d] = civilFromDays(days);
  const hh = Math.floor(sod / 3600);
  const mi = Math.floor((sod % 3600) / 60);
  const ss = sod % 60;
  return `${pad(y, 4)}-${pad(m, 2)}-${pad(d, 2)} ${pad(hh, 2)}:${pad(mi, 2)}:${pad(ss, 2)}`;
}

function parseDateTime(dateTok: string, timeTok: string): number | null {
  const dm = /^(\d{4})-(\d{2})-(\d{2})$/.exec(dateTok);
  const tm = /^(\d{2}):(\d{2}):(\d{2})$/.exec(timeTok);
  if (dm === null || tm === null) return null;
  const y = Number(dm[1]);
  const mo = Number(dm[2]);
  const d = Number(dm[3]);
  const h = Number(tm[1]);
  const mi = Number(tm[2]);
  const s = Number(tm[3]);
  if (mo < 1 || mo > 12 || d < 1 || d > daysInMonth(y, mo)) return null;
  if (h > 23 || mi > 59 || s > 59) return null;
  return daysFromCivil(y, mo, d) * DAY + h * 3600 + mi * 60 + s;
}

// ---------------------------------------------------------------------------
// Expression model
// ---------------------------------------------------------------------------

type CronSchedule = {
  kind: 'cron';
  secs: number[]; // sorted seconds-of-day at which the job runs on a matching day
  years: boolean[]; // index year - 1900
  months: boolean[]; // index 1..12
  domDays: boolean[]; // index 1..31, static day-of-month items
  domL: boolean; // L
  domLW: boolean; // LW
  domLast: number[]; // n of L-n
  domNW: number[]; // n of nW
  dowDays: boolean[]; // index 0..6, static weekday items
  dowNth: [number, number][]; // [weekday, n] of d#n
  dowLast: number[]; // weekday of dL
  useAnd: boolean; // true: day must match both fields; false: either
  cache: (Uint8Array | undefined)[]; // per (month length, first weekday) day-match patterns
};

type EverySchedule = {
  kind: 'every';
  period: number; // seconds
};

type Schedule = CronSchedule | EverySchedule;

type FieldSpec = {
  lo: number; // smallest allowed value
  hi: number; // largest allowed value (literal values and the end of a/k)
  starHi: number; // end of '*' (and end of the first part of a wrapped range)
  wrap: boolean; // whether a > b goes round the end
  names: string[] | null;
  nameBase: number; // value of names[0]
  dow: boolean;
};

const MONTH_NAMES = ['JAN', 'FEB', 'MAR', 'APR', 'MAY', 'JUN', 'JUL', 'AUG', 'SEP', 'OCT', 'NOV', 'DEC'];
const DOW_NAMES = ['SUN', 'MON', 'TUE', 'WED', 'THU', 'FRI', 'SAT'];

const SEC_SPEC: FieldSpec = { lo: 0, hi: 59, starHi: 59, wrap: true, names: null, nameBase: 0, dow: false };
const MIN_SPEC: FieldSpec = { lo: 0, hi: 59, starHi: 59, wrap: true, names: null, nameBase: 0, dow: false };
const HOUR_SPEC: FieldSpec = { lo: 0, hi: 23, starHi: 23, wrap: true, names: null, nameBase: 0, dow: false };
const DOM_SPEC: FieldSpec = { lo: 1, hi: 31, starHi: 31, wrap: false, names: null, nameBase: 0, dow: false };
const MON_SPEC: FieldSpec = { lo: 1, hi: 12, starHi: 12, wrap: true, names: MONTH_NAMES, nameBase: 1, dow: false };
const DOW_SPEC: FieldSpec = { lo: 0, hi: 7, starHi: 6, wrap: true, names: DOW_NAMES, nameBase: 0, dow: true };
const YEAR_SPEC: FieldSpec = { lo: 1900, hi: 2199, starHi: 2199, wrap: false, names: null, nameBase: 0, dow: false };

const MACROS = new Map<string, string[]>([
  ['@YEARLY', ['0', '0', '0', '1', '1', '*']],
  ['@MONTHLY', ['0', '0', '0', '1', '*', '*']],
  ['@WEEKLY', ['0', '0', '0', '*', '*', '0']],
  ['@DAILY', ['0', '0', '0', '*', '*', '*']],
  ['@HOURLY', ['0', '0', '*', '*', '*', '*']],
]);

// A single value: digits (range-checked) or a name (case already normalised to upper case).
function parseValue(s: string, spec: FieldSpec): number | null {
  if (/^\d+$/.test(s)) {
    const v = Number(s);
    return v >= spec.lo && v <= spec.hi ? v : null;
  }
  if (spec.names !== null && /^[A-Z]{3}$/.test(s)) {
    const idx = spec.names.indexOf(s);
    if (idx >= 0) return idx + spec.nameBase;
  }
  return null;
}

// One item of a field: '*', 'a', 'a-b', optionally followed by '/k'.
// Marks the selected values in `set`. Returns false if the item is invalid.
function addItem(set: boolean[], item: string, spec: FieldSpec): boolean {
  let body = item;
  let step = 1;
  let hasStep = false;
  const slash = item.indexOf('/');
  if (slash >= 0) {
    body = item.slice(0, slash);
    const ks = item.slice(slash + 1);
    if (!/^\d+$/.test(ks)) return false;
    step = Number(ks);
    if (step < 1 || step > 9999) return false;
    hasStep = true;
  }
  const values: number[] = [];
  if (body === '*') {
    for (let v = spec.lo; v <= spec.starHi; v++) values.push(v);
  } else {
    const dash = body.indexOf('-');
    if (dash >= 0) {
      if (body.indexOf('-', dash + 1) >= 0) return false;
      const a0 = parseValue(body.slice(0, dash), spec);
      const b = parseValue(body.slice(dash + 1), spec);
      if (a0 === null || b === null) return false;
      let a = a0;
      // A range that starts with 7 is treated as if it started with 0 (day of week only).
      if (spec.dow && a === 7) a = 0;
      if (a <= b) {
        for (let v = a; v <= b; v++) values.push(v);
      } else {
        if (!spec.wrap) return false;
        for (let v = a; v <= spec.starHi; v++) values.push(v);
        for (let v = spec.lo; v <= b; v++) values.push(v);
      }
    } else {
      const a = parseValue(body, spec);
      if (a === null) return false;
      if (!hasStep) {
        set[a] = true;
        return true;
      }
      // a/k means a-max/k (for day of week, max is 7; so 7/k is just 7)
      for (let v = a; v <= spec.hi; v++) values.push(v);
    }
  }
  for (let i = 0; i < values.length; i += step) set[values[i]] = true;
  return true;
}

// A simple field (seconds, minutes, hours, month, year): a list of items.
function parseSimple(raw: string, spec: FieldSpec): boolean[] | null {
  const set: boolean[] = new Array<boolean>(spec.hi + 1).fill(false);
  for (const item of raw.split(',')) {
    if (!addItem(set, item, spec)) return null;
  }
  return set;
}

type DomParts = {
  days: boolean[]; // index 1..31
  L: boolean;
  LW: boolean;
  last: number[];
  nw: number[];
};

function parseDomField(raw: string): DomParts | null {
  const parts: DomParts = {
    days: new Array<boolean>(32).fill(false),
    L: false,
    LW: false,
    last: [],
    nw: [],
  };
  if (raw === '?') {
    for (let d = 1; d <= 31; d++) parts.days[d] = true;
    return parts;
  }
  for (const item of raw.split(',')) {
    if (item === 'L') {
      parts.L = true;
      continue;
    }
    if (item === 'LW') {
      parts.LW = true;
      continue;
    }
    let m = /^L-(\d+)$/.exec(item);
    if (m !== null) {
      const n = Number(m[1]);
      if (n < 1 || n > 30) return null;
      parts.last.push(n);
      continue;
    }
    m = /^(\d+)W$/.exec(item);
    if (m !== null) {
      const n = Number(m[1]);
      if (n < 1 || n > 31) return null;
      parts.nw.push(n);
      continue;
    }
    if (!addItem(parts.days, item, DOM_SPEC)) return null;
  }
  return parts;
}

type DowParts = {
  days: boolean[]; // index 0..6
  nth: [number, number][]; // [weekday, n]
  last: number[]; // weekday
};

function parseDowField(raw: string): DowParts | null {
  const days: boolean[] = new Array<boolean>(7).fill(false);
  const nth: [number, number][] = [];
  const last: number[] = [];
  if (raw === '?') {
    for (let w = 0; w < 7; w++) days[w] = true;
    return { days, nth, last };
  }
  const set: boolean[] = new Array<boolean>(8).fill(false);
  for (const item of raw.split(',')) {
    let m = /^([0-9]+|[A-Z]{3})#(\d+)$/.exec(item);
    if (m !== null) {
      const d = parseValue(m[1], DOW_SPEC);
      const n = Number(m[2]);
      if (d === null || n < 1 || n > 5) return null;
      nth.push([d % 7, n]);
      continue;
    }
    m = /^([0-9]+|[A-Z]{3})L$/.exec(item);
    if (m !== null) {
      const d = parseValue(m[1], DOW_SPEC);
      if (d === null) return null;
      last.push(d % 7);
      continue;
    }
    if (!addItem(set, item, DOW_SPEC)) return null;
  }
  for (let v = 0; v <= 7; v++) {
    if (set[v]) days[v % 7] = true;
  }
  return { days, nth, last };
}

function parseFields(f: string[]): Schedule | null {
  const secSet = parseSimple(f[0], SEC_SPEC);
  const minSet = parseSimple(f[1], MIN_SPEC);
  const hourSet = parseSimple(f[2], HOUR_SPEC);
  const domRaw = f[3];
  const monRaw = f[4];
  const dowRaw = f[5];
  if (secSet === null || minSet === null || hourSet === null) return null;
  if (domRaw === '?' && dowRaw === '?') return null;
  const dom = parseDomField(domRaw);
  const dow = parseDowField(dowRaw);
  const monSet = parseSimple(monRaw, MON_SPEC);
  if (dom === null || dow === null || monSet === null) return null;

  const years: boolean[] = new Array<boolean>(300).fill(false);
  if (f.length === 7) {
    const ys = parseSimple(f[6], YEAR_SPEC);
    if (ys === null) return null;
    for (let y = 1900; y <= 2199; y++) years[y - 1900] = ys[y];
  } else {
    years.fill(true);
  }

  const secs: number[] = [];
  for (let h = 0; h <= 23; h++) {
    if (!hourSet[h]) continue;
    for (let mi = 0; mi <= 59; mi++) {
      if (!minSet[mi]) continue;
      for (let s = 0; s <= 59; s++) {
        if (secSet[s]) secs.push(h * 3600 + mi * 60 + s);
      }
    }
  }

  const useAnd = domRaw === '?' || domRaw.startsWith('*') || dowRaw === '?' || dowRaw.startsWith('*');

  return {
    kind: 'cron',
    secs,
    years,
    months: monSet,
    domDays: dom.days,
    domL: dom.L,
    domLW: dom.LW,
    domLast: dom.last,
    domNW: dom.nw,
    dowDays: dow.days,
    dowNth: dow.nth,
    dowLast: dow.last,
    useAnd,
    cache: new Array<Uint8Array | undefined>(28).fill(undefined),
  };
}

function parseExpression(toks: string[]): Schedule | null {
  if (toks.length === 0) return null;
  let fields: string[];
  if (toks[0].startsWith('@')) {
    if (toks[0] === '@EVERY') {
      if (toks.length !== 2) return null;
      const m = /^(\d+)([SMH])$/.exec(toks[1]);
      if (m === null) return null;
      const n = Number(m[1]);
      if (!(n >= 1 && n <= 1000000000)) return null;
      const unit = m[2] === 'S' ? 1 : m[2] === 'M' ? 60 : 3600;
      return { kind: 'every', period: n * unit };
    }
    if (toks.length !== 1) return null;
    const macro = MACROS.get(toks[0]);
    if (macro === undefined) return null;
    fields = macro;
  } else {
    fields = toks;
  }
  if (fields.length !== 6 && fields.length !== 7) return null;
  return parseFields(fields);
}

// ---------------------------------------------------------------------------
// Day matching
// ---------------------------------------------------------------------------

// Nearest weekday (Mon-Fri) to day n of the month, or -1 if the month has no day n.
function nearestWeekdayDay(n: number, last: number, firstDow: number): number {
  if (n > last) return -1;
  const w = (firstDow + n - 1) % 7;
  if (w === 6) return n - 1 >= 1 ? n - 1 : n + 2; // Saturday: Friday before, else Monday after
  if (w === 0) return n + 1 <= last ? n + 1 : n - 2; // Sunday: Monday after, else Friday before
  return n;
}

function lastWeekdayDay(last: number, firstDow: number): number {
  const wl = (firstDow + last - 1) % 7;
  if (wl === 6) return last - 1;
  if (wl === 0) return last - 2;
  return last;
}

// Day-of-month flags (index 1..last) for a month with `last` days whose 1st is weekday `firstDow`.
function buildFlags(c: CronSchedule, last: number, firstDow: number): Uint8Array {
  const domOk = new Uint8Array(32);
  const dowOk = new Uint8Array(32);
  for (let d = 1; d <= last; d++) {
    if (c.domDays[d]) domOk[d] = 1;
    if (c.dowDays[(firstDow + d - 1) % 7]) dowOk[d] = 1;
  }
  if (c.domL) domOk[last] = 1;
  if (c.domLW) domOk[lastWeekdayDay(last, firstDow)] = 1;
  for (const n of c.domLast) {
    const d = last - n;
    if (d >= 1) domOk[d] = 1;
  }
  for (const n of c.domNW) {
    const d = nearestWeekdayDay(n, last, firstDow);
    if (d >= 1) domOk[d] = 1;
  }
  for (const [wd, n] of c.dowNth) {
    const d = 1 + ((wd - firstDow + 7) % 7) + 7 * (n - 1);
    if (d <= last) dowOk[d] = 1;
  }
  const wl = (firstDow + last - 1) % 7;
  for (const wd of c.dowLast) {
    const d = last - ((wl - wd + 7) % 7);
    if (d >= 1) dowOk[d] = 1;
  }
  const res = new Uint8Array(32);
  for (let d = 1; d <= last; d++) {
    res[d] = c.useAnd ? domOk[d] & dowOk[d] : domOk[d] | dowOk[d];
  }
  return res;
}

function monthFlags(c: CronSchedule, y: number, m: number): Uint8Array {
  const last = daysInMonth(y, m);
  const firstDow = weekdayOfDay(daysFromCivil(y, m, 1));
  const key = (last - 28) * 7 + firstDow;
  const cached = c.cache[key];
  if (cached !== undefined) return cached;
  const flags = buildFlags(c, last, firstDow);
  c.cache[key] = flags;
  return flags;
}

// First index i with arr[i] >= x.
function lowerBound(arr: number[], x: number): number {
  let lo = 0;
  let hi = arr.length;
  while (lo < hi) {
    const mid = (lo + hi) >>> 1;
    if (arr[mid] < x) lo = mid + 1;
    else hi = mid;
  }
  return lo;
}

// First index i with arr[i] > x.
function upperBound(arr: number[], x: number): number {
  let lo = 0;
  let hi = arr.length;
  while (lo < hi) {
    const mid = (lo + hi) >>> 1;
    if (arr[mid] <= x) lo = mid + 1;
    else hi = mid;
  }
  return lo;
}

// ---------------------------------------------------------------------------
// Queries
// ---------------------------------------------------------------------------

// Up to n run times at or after `from`, in order.
function nextTimes(s: Schedule, from: number, n: number): number[] {
  const out: number[] = [];
  const start = Math.max(from, MIN_T);
  if (start > MAX_T) return out;

  if (s.kind === 'every') {
    const P = s.period;
    let t = P * (floorDiv(start - 1, P) + 1);
    while (t <= MAX_T && out.length < n) {
      out.push(t);
      t += P;
    }
    return out;
  }

  const day0 = floorDiv(start, DAY);
  const sod0 = start - day0 * DAY;
  const ym = ymOfDay(day0);
  let y = ym[0];
  let m = ym[1];
  while (y <= 2199 && out.length < n) {
    if (s.years[y - 1900] && s.months[m]) {
      const last = daysInMonth(y, m);
      const base = daysFromCivil(y, m, 1);
      const flags = monthFlags(s, y, m);
      for (let d = 1; d <= last && out.length < n; d++) {
        const D = base + d - 1;
        if (D < day0 || flags[d] === 0) continue;
        const i0 = D === day0 ? lowerBound(s.secs, sod0) : 0;
        for (let i = i0; i < s.secs.length && out.length < n; i++) {
          out.push(D * DAY + s.secs[i]);
        }
      }
    }
    m += 1;
    if (m > 12) {
      m = 1;
      y += 1;
    }
  }
  return out;
}

// Number of run times t with from <= t < to.
function countTimes(s: Schedule, from: number, to: number): number {
  const a = Math.max(from, MIN_T);
  const b = Math.min(to, MAX_T + 1);
  if (a >= b) return 0;

  if (s.kind === 'every') {
    const P = s.period;
    return floorDiv(b - 1, P) - floorDiv(a - 1, P);
  }

  const dayA = floorDiv(a, DAY);
  const sodA = a - dayA * DAY;
  const dayB = floorDiv(b - 1, DAY);
  const sodB = b - dayB * DAY; // in 1..DAY: times on dayB are < sodB
  const ym = ymOfDay(dayA);
  let y = ym[0];
  let m = ym[1];
  let total = 0;
  while (y <= 2199) {
    const base = daysFromCivil(y, m, 1);
    if (base > dayB) break;
    if (s.years[y - 1900] && s.months[m]) {
      const last = daysInMonth(y, m);
      const flags = monthFlags(s, y, m);
      for (let d = 1; d <= last; d++) {
        const D = base + d - 1;
        if (D < dayA || D > dayB || flags[d] === 0) continue;
        if (D === dayA || D === dayB) {
          const lo = D === dayA ? sodA : 0;
          const hi = D === dayB ? sodB : DAY;
          total += lowerBound(s.secs, hi) - lowerBound(s.secs, lo);
        } else {
          total += s.secs.length;
        }
      }
    }
    m += 1;
    if (m > 12) {
      m = 1;
      y += 1;
    }
  }
  return total;
}

// Latest run time strictly before `before`, or null if none.
function lastTime(s: Schedule, before: number): number | null {
  const upper = Math.min(before - 1, MAX_T);
  if (upper < MIN_T) return null;

  if (s.kind === 'every') {
    const P = s.period;
    const t = P * floorDiv(upper, P);
    return t >= MIN_T ? t : null;
  }

  const day0 = floorDiv(upper, DAY);
  const sod0 = upper - day0 * DAY;
  const ym = ymOfDay(day0);
  let y = ym[0];
  let m = ym[1];
  while (y >= 1900) {
    if (s.years[y - 1900] && s.months[m]) {
      const last = daysInMonth(y, m);
      const base = daysFromCivil(y, m, 1);
      const flags = monthFlags(s, y, m);
      for (let d = last; d >= 1; d--) {
        const D = base + d - 1;
        if (D > day0 || flags[d] === 0) continue;
        const idx = D === day0 ? upperBound(s.secs, sod0) - 1 : s.secs.length - 1;
        if (idx >= 0) return D * DAY + s.secs[idx];
      }
    }
    m -= 1;
    if (m < 1) {
      m = 12;
      y -= 1;
    }
  }
  return null;
}

// ---------------------------------------------------------------------------
// Command handling
// ---------------------------------------------------------------------------

function handleLine(line: string): string[] {
  const toks = line.toUpperCase().split(/\s+/);
  const cmd = toks[0];

  if (cmd === 'NEXT') {
    if (toks.length < 5 || !/^\d+$/.test(toks[1])) return ['BAD'];
    const n = Number(toks[1]);
    if (n < 1 || n > 50) return ['BAD'];
    const from = parseDateTime(toks[2], toks[3]);
    if (from === null) return ['BAD'];
    const sched = parseExpression(toks.slice(4));
    if (sched === null) return ['BAD'];
    const times = nextTimes(sched, from, n);
    const res = times.map((t) => formatTime(t));
    if (times.length < n) res.push('END');
    return res;
  }

  if (cmd === 'COUNT') {
    if (toks.length < 6) return ['BAD'];
    const from = parseDateTime(toks[1], toks[2]);
    const to = parseDateTime(toks[3], toks[4]);
    if (from === null || to === null) return ['BAD'];
    const sched = parseExpression(toks.slice(5));
    if (sched === null) return ['BAD'];
    return [String(countTimes(sched, from, to))];
  }

  if (cmd === 'LAST') {
    if (toks.length < 4) return ['BAD'];
    const before = parseDateTime(toks[1], toks[2]);
    if (before === null) return ['BAD'];
    const sched = parseExpression(toks.slice(3));
    if (sched === null) return ['BAD'];
    const t = lastTime(sched, before);
    return [t === null ? 'NONE' : formatTime(t)];
  }

  return ['BAD'];
}

function main(): void {
  const input = readFileSync(0, 'utf8');
  const out: string[] = [];
  for (const raw of input.split('\n')) {
    const line = raw.trim();
    if (line.length === 0) continue;
    for (const s of handleLine(line)) out.push(s);
  }
  if (out.length > 0) {
    process.stdout.write(out.join('\n') + '\n');
  }
}

main();
