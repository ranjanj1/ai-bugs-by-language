export {};

const MIN_PER_DAY = 1440;
// Recurring rules that never match (e.g. M/12/31 from February) stop at this year.
const CAP_YEAR = 2200;

type Zone = {
  fixed: boolean;
  std: number; // offset in minutes (for FIXED: the only offset)
  dst: number; // daylight offset in minutes
  tTimes: number[]; // sorted UTC minutes of every DST transition
  tDst: boolean[]; // true if the transition at tTimes[i] starts daylight time
};

type Rule =
  | { kind: 'D'; k: number }
  | { kind: 'W'; k: number; offsets: number[] } // Monday-based offsets 0..6
  | { kind: 'M'; k: number; n: number }
  | { kind: 'N'; k: number; w: number; dd: number }; // dd: Sunday-based weekday

type Meeting = {
  id: string;
  zone: Zone;
  startDay: number; // day number of `date`
  timeMin: number; // minutes after local midnight
  minutes: number; // duration in elapsed minutes
  rule: Rule;
  count: number | null;
  untilDay: number | null;
  except: Set<number>;
  starts: number[] | null; // UTC minutes of every occurrence before GLOBAL_MAX_TO (lazy)
};

type Occ = { id: string; zone: Zone; s: number; e: number };

const SUN_INDEX: Record<string, number> = { SU: 0, MO: 1, TU: 2, WE: 3, TH: 4, FR: 5, SA: 6 };

// Largest "to" of any RANGE/CLASH; occurrence lists are generated up to this instant.
let GLOBAL_MAX_TO = -Infinity;

function pad(n: number, width: number): string {
  let s = String(n);
  while (s.length < width) {
    s = '0' + s;
  }
  return s;
}

// Howard Hinnant's civil-date algorithms. Day 0 = 1970-01-01.
function daysFromCivil(y: number, m: number, d: number): number {
  const yy = m <= 2 ? y - 1 : y;
  const era = Math.floor(yy / 400);
  const yoe = yy - era * 400;
  const mp = m > 2 ? m - 3 : m + 9;
  const doy = Math.floor((153 * mp + 2) / 5) + d - 1;
  const doe = yoe * 365 + Math.floor(yoe / 4) - Math.floor(yoe / 100) + doy;
  return era * 146097 + doe - 719468;
}

function civilFromDays(z0: number): [number, number, number] {
  const z = z0 + 719468;
  const era = Math.floor(z / 146097);
  const doe = z - era * 146097;
  const yoe = Math.floor(
    (doe - Math.floor(doe / 1460) + Math.floor(doe / 36524) - Math.floor(doe / 146096)) / 365,
  );
  const y = yoe + era * 400;
  const doy = doe - (365 * yoe + Math.floor(yoe / 4) - Math.floor(yoe / 100));
  const mp = Math.floor((5 * doy + 2) / 153);
  const d = doy - Math.floor((153 * mp + 2) / 5) + 1;
  const m = mp < 10 ? mp + 3 : mp - 9;
  return [m <= 2 ? y + 1 : y, m, d];
}

// 0 = Sunday ... 6 = Saturday
function weekday(z: number): number {
  return (((z + 4) % 7) + 7) % 7;
}

function isLeap(y: number): boolean {
  return (y % 4 === 0 && y % 100 !== 0) || y % 400 === 0;
}

function daysInMonth(y: number, m: number): number {
  if (m === 2) return isLeap(y) ? 29 : 28;
  return m === 4 || m === 6 || m === 9 || m === 11 ? 30 : 31;
}

// The w-th weekday dd (Sunday-based) of a month; w is 1..5 or -1..-5. null if it does not exist.
function nthWeekday(y: number, m: number, w: number, dd: number): number | null {
  const first = daysFromCivil(y, m, 1);
  const dim = daysInMonth(y, m);
  if (w > 0) {
    const day = 1 + ((dd - weekday(first) + 7) % 7) + 7 * (w - 1);
    return day > dim ? null : first + day - 1;
  }
  const last = first + dim - 1;
  const off = (weekday(last) - dd + 7) % 7;
  const day = dim - off - 7 * (-w - 1);
  return day < 1 ? null : first + day - 1;
}

function parseOffset(s: string): number {
  const m = /^([+-])(\d{2}):(\d{2})$/.exec(s);
  if (!m) throw new Error(`bad offset ${s}`);
  const mins = Number(m[2]) * 60 + Number(m[3]);
  return m[1] === '-' ? -mins : mins;
}

function parseTime(s: string): number {
  const [h, m] = s.split(':').map(Number);
  return h * 60 + m;
}

function parseDate(s: string): number {
  const [y, m, d] = s.split('-').map(Number);
  return daysFromCivil(y, m, d);
}

function parseDateTime(s: string): number {
  const [d, t] = s.split('T');
  return parseDate(d) * MIN_PER_DAY + parseTime(t);
}

function parseSwitch(s: string): { month: number; week: number; day: number; tod: number } {
  const [dp, tp] = s.split('/');
  const [month, week, day] = dp.split('.').map(Number);
  return { month, week, day, tod: parseTime(tp) };
}

function buildZone(std: number, dst: number, startS: string, endS: string): Zone {
  const sw = parseSwitch(startS);
  const ew = parseSwitch(endS);
  const items: { t: number; toDst: boolean }[] = [];
  for (let y = 1880; y <= 2120; y++) {
    const sd = nthWeekday(y, sw.month, sw.week === 5 ? -1 : sw.week, sw.day);
    const ed = nthWeekday(y, ew.month, ew.week === 5 ? -1 : ew.week, ew.day);
    // Start is given in standard local time, end in daylight local time.
    if (sd !== null) items.push({ t: sd * MIN_PER_DAY + sw.tod - std, toDst: true });
    if (ed !== null) items.push({ t: ed * MIN_PER_DAY + ew.tod - dst, toDst: false });
  }
  items.sort((a, b) => a.t - b.t);
  return {
    fixed: false,
    std,
    dst,
    tTimes: items.map((x) => x.t),
    tDst: items.map((x) => x.toDst),
  };
}

// Offset in force at UTC instant t (minutes).
function offsetAt(z: Zone, t: number): number {
  if (z.fixed) return z.std;
  // lo = number of transitions at or before t
  let lo = 0;
  let hi = z.tTimes.length;
  while (lo < hi) {
    const mid = (lo + hi) >> 1;
    if (z.tTimes[mid] <= t) lo = mid + 1;
    else hi = mid;
  }
  const inDst = lo === 0 ? !z.tDst[0] : z.tDst[lo - 1];
  return inDst ? z.dst : z.std;
}

// UTC instant of a local wall-clock time (minutes).
function localToUtc(z: Zone, local: number): number {
  if (z.fixed) return local - z.std;
  const viaStd = local - z.std;
  const viaDst = local - z.dst;
  const okDst = offsetAt(z, viaDst) === z.dst;
  // Ambiguous (repeated) time: take the first occurrence, which is the earlier instant.
  if (okDst) return viaDst;
  // Normal time, or a skipped time: in a gap the occurrence starts later by the gap length,
  // which is exactly the instant computed with the pre-gap (standard) offset.
  return viaStd;
}

function parseRule(tok: string): Rule {
  const p = tok.split('/');
  const k = Number(p[1]);
  if (p[0] === 'D') return { kind: 'D', k };
  if (p[0] === 'W') {
    const offs = p[2].split(',').map((c) => (SUN_INDEX[c] + 6) % 7);
    offs.sort((a, b) => a - b);
    const uniq = offs.filter((v, i) => offs.indexOf(v) === i);
    return { kind: 'W', k, offsets: uniq };
  }
  if (p[0] === 'M') return { kind: 'M', k, n: Number(p[2]) };
  const ws = p[2];
  return { kind: 'N', k, w: parseInt(ws, 10), dd: SUN_INDEX[ws.slice(-2)] };
}

// Calls visit(dayNumber) for every rule date >= startDay, in increasing order.
// Stops as soon as visit returns false.
function forEachRuleDate(rule: Rule, startDay: number, visit: (day: number) => boolean): void {
  const CAP = daysFromCivil(CAP_YEAR, 1, 1);

  if (rule.kind === 'D') {
    const k = Math.max(1, rule.k);
    for (let d = startDay; d <= CAP; d += k) {
      if (!visit(d)) return;
    }
    return;
  }

  if (rule.kind === 'W') {
    const k = Math.max(1, rule.k);
    const monday0 = startDay - ((weekday(startDay) + 6) % 7);
    for (let w = 0; monday0 + 7 * k * w <= CAP; w++) {
      const ws = monday0 + 7 * k * w;
      for (const off of rule.offsets) {
        const d = ws + off;
        if (d < startDay) continue;
        if (!visit(d)) return;
      }
    }
    return;
  }

  // Month-based rules (M and N).
  const [sy, sm] = civilFromDays(startDay);
  const k = Math.max(1, rule.k);
  const base = sy * 12 + (sm - 1);
  for (let j = 0; ; j++) {
    const mi = base + k * j;
    const y = Math.floor(mi / 12);
    const m = mi - y * 12 + 1;
    if (y > CAP_YEAR) return;
    let d: number | null;
    if (rule.kind === 'M') {
      d = rule.n <= daysInMonth(y, m) ? daysFromCivil(y, m, rule.n) : null;
    } else {
      d = nthWeekday(y, m, rule.w, rule.dd);
    }
    if (d === null || d < startDay) continue;
    if (!visit(d)) return;
  }
}

// UTC start instants of every occurrence of m that starts before limit, after
// applying COUNT, UNTIL and EXCEPT.
function generateStarts(m: Meeting, limit: number): number[] {
  const out: number[] = [];
  let idx = 0;
  forEachRuleDate(m.rule, m.startDay, (day) => {
    idx++;
    if (m.count !== null && idx > m.count) return false;
    const u = localToUtc(m.zone, day * MIN_PER_DAY + m.timeMin);
    if (u >= limit) return false;
    const localDay = Math.floor((u + offsetAt(m.zone, u)) / MIN_PER_DAY);
    if (m.untilDay !== null && localDay > m.untilDay) return false;
    if (!m.except.has(localDay)) out.push(u);
    return true;
  });
  return out;
}

// Start instants of occurrences of m that cover at least one minute of [from, to).
function occurrencesIn(m: Meeting, from: number, to: number): number[] {
  let s = m.starts;
  if (s === null) {
    s = generateStarts(m, GLOBAL_MAX_TO);
    m.starts = s;
  }
  // Occurrence [x, x + minutes) overlaps [from, to) iff x < to and x > from - minutes.
  const threshold = from - m.minutes;
  let lo = 0;
  let hi = s.length;
  while (lo < hi) {
    const mid = (lo + hi) >> 1;
    if (s[mid] > threshold) hi = mid;
    else lo = mid + 1;
  }
  const res: number[] = [];
  for (let i = lo; i < s.length && s[i] < to; i++) {
    res.push(s[i]);
  }
  return res;
}

// YYYY-MM-DDTHH:MM for a minute count (used for both UTC and local wall-clock values).
function fmtMinutes(min: number): string {
  const day = Math.floor(min / MIN_PER_DAY);
  const rem = min - day * MIN_PER_DAY;
  const [y, m, d] = civilFromDays(day);
  return `${pad(y, 4)}-${pad(m, 2)}-${pad(d, 2)}T${pad(Math.floor(rem / 60), 2)}:${pad(rem % 60, 2)}`;
}

function fmtOff(off: number): string {
  const sign = off < 0 ? '-' : '+';
  const a = Math.abs(off);
  return `${sign}${pad(Math.floor(a / 60), 2)}:${pad(a % 60, 2)}`;
}

function parseMeeting(t: string[], zones: Map<string, Zone>): Meeting {
  const zone = zones.get(t[2]);
  if (!zone) throw new Error(`unknown zone ${t[2]}`);
  let count: number | null = null;
  let untilDay: number | null = null;
  const except = new Set<number>();
  let i = 7;
  while (i < t.length) {
    const kw = t[i];
    if (kw === 'COUNT') {
      count = Number(t[i + 1]);
      i += 2;
    } else if (kw === 'UNTIL') {
      untilDay = parseDate(t[i + 1]);
      i += 2;
    } else if (kw === 'EXCEPT') {
      for (const ds of t[i + 1].split(',')) {
        except.add(parseDate(ds));
      }
      i += 2;
    } else {
      i++;
    }
  }
  return {
    id: t[1],
    zone,
    startDay: parseDate(t[3]),
    timeMin: parseTime(t[4]),
    minutes: Number(t[5]),
    rule: parseRule(t[6]),
    count,
    untilDay,
    except,
    starts: null,
  };
}

function main(input: string): void {
  const parsed = input
    .split('\n')
    .map((l) => l.trim())
    .filter((l) => l.length > 0)
    .map((l) => l.split(/\s+/));

  for (const t of parsed) {
    if (t[0] === 'RANGE' || t[0] === 'CLASH') {
      GLOBAL_MAX_TO = Math.max(GLOBAL_MAX_TO, parseDateTime(t[2]));
    }
  }

  const zones = new Map<string, Zone>();
  const meetings: Meeting[] = [];
  const out: string[] = [];

  for (const t of parsed) {
    switch (t[0]) {
      case 'FIXED': {
        const off = parseOffset(t[2]);
        zones.set(t[1], { fixed: true, std: off, dst: off, tTimes: [], tDst: [] });
        break;
      }
      case 'ZONE': {
        zones.set(t[1], buildZone(parseOffset(t[2]), parseOffset(t[3]), t[4], t[5]));
        break;
      }
      case 'MEET': {
        meetings.push(parseMeeting(t, zones));
        break;
      }
      case 'RANGE': {
        const from = parseDateTime(t[1]);
        const to = parseDateTime(t[2]);
        const occs: Occ[] = [];
        for (const m of meetings) {
          for (const s of occurrencesIn(m, from, to)) {
            occs.push({ id: m.id, zone: m.zone, s, e: s + m.minutes });
          }
        }
        if (occs.length === 0) {
          out.push('NONE');
          break;
        }
        occs.sort((a, b) => {
          if (a.s !== b.s) return a.s - b.s;
          if (a.id !== b.id) return a.id < b.id ? -1 : 1;
          return a.e - b.e;
        });
        for (const o of occs) {
          const offS = offsetAt(o.zone, o.s);
          const offE = offsetAt(o.zone, o.e);
          out.push(
            `${o.id} ${fmtMinutes(o.s)}Z ${fmtMinutes(o.e)}Z ` +
              `${fmtMinutes(o.s + offS)}${fmtOff(offS)} ${fmtMinutes(o.e + offE)}${fmtOff(offE)}`,
          );
        }
        break;
      }
      case 'CLASH': {
        const from = parseDateTime(t[1]);
        const to = parseDateTime(t[2]);
        const starts: number[] = [];
        const ends: number[] = [];
        for (const m of meetings) {
          for (const s of occurrencesIn(m, from, to)) {
            starts.push(s);
            ends.push(s + m.minutes);
          }
        }
        const S = Float64Array.from(starts);
        S.sort();
        const E = Float64Array.from(ends);
        E.sort();
        // For occurrence i (in start order), the earlier occurrences that overlap it are those
        // with end > S[i]. Occurrences with end <= S[i] all come earlier in the order.
        let total = 0;
        for (let i = 0; i < S.length; i++) {
          const x = S[i];
          let lo = 0;
          let hi = E.length;
          while (lo < hi) {
            const mid = (lo + hi) >> 1;
            if (E[mid] > x) hi = mid;
            else lo = mid + 1;
          }
          total += i - lo;
        }
        out.push(String(total));
        break;
      }
      default:
        break;
    }
  }

  process.stdout.write(out.length > 0 ? out.join('\n') + '\n' : '');
}

const chunks: Buffer[] = [];
process.stdin.on('data', (chunk: Buffer) => {
  chunks.push(chunk);
});
process.stdin.on('end', () => {
  main(Buffer.concat(chunks).toString('utf8'));
});
