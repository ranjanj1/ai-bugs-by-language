import { readFileSync } from "node:fs";

type Span = [number, number];

const MIN_PER_DAY = 1440;

interface RawShift {
  day: number; // days since 1970-01-01 of the SHIFT date
  sMod: number; // start minute of day
  eMod: number; // end minute of day
  brk: number; // sum of BREAK minutes
  breaks: Span[]; // BREAKS ranges as [startMod, endMod]
}

interface Shift {
  startR: number; // absolute minutes, after rounding
  endR: number;
  brk: number;
  ranges: Span[]; // absolute unpaid ranges, clipped to this shift
}

interface Group {
  S: number;
  E: number;
  B: number;
  ranges: Span[];
}

interface RateEntry {
  key: number; // FROM day, or -Infinity when there is no FROM
  cents: number;
  idx: number;
}

// Days since 1970-01-01 (proleptic Gregorian).
function daysFromCivil(y: number, m: number, d: number): number {
  const yy = m <= 2 ? y - 1 : y;
  const era = Math.floor(yy / 400);
  const yoe = yy - era * 400;
  const mp = (m + 9) % 12;
  const doy = Math.floor((153 * mp + 2) / 5) + d - 1;
  const doe = yoe * 365 + Math.floor(yoe / 4) - Math.floor(yoe / 100) + doy;
  return era * 146097 + doe - 719468;
}

function parseDate(s: string): number {
  const p = s.split("-").map(Number);
  return daysFromCivil(p[0], p[1], p[2]);
}

function parseTime(s: string): number {
  const p = s.split(":").map(Number);
  return p[0] * 60 + p[1];
}

function parseCents(s: string): number {
  const dot = s.indexOf(".");
  const ip = dot < 0 ? s : s.slice(0, dot);
  const fp = dot < 0 ? "" : s.slice(dot + 1);
  const whole = ip === "" ? 0 : Number(ip);
  const frac = Number((fp + "00").slice(0, 2));
  return whole * 100 + frac;
}

// 1970-01-01 was a Thursday (day 0); Sunday is day % 7 == 3.
function isSunday(day: number): boolean {
  return ((day % 7) + 7) % 7 === 3;
}

// Night supplement (rule 2) for a minute with minute-of-day `mod` on day `day`,
// in a joined shift starting at absolute minute S.
function nightSupp(mod: number, day: number, S: number): number {
  if (mod >= 1380) return 25; // 23:00-24:00
  if (mod < 240) return S < day * MIN_PER_DAY ? 40 : 25; // 00:00-04:00
  if (mod < 360) return 25; // 04:00-06:00
  return 0;
}

// Rule 2 supplement from Sunday/holiday plus night (no overtime).
function suppOf(t: number, S: number, holidays: Set<number>): number {
  const day = Math.floor(t / MIN_PER_DAY);
  const mod = t - day * MIN_PER_DAY;
  const hol = holidays.has(day);
  const base = hol ? 125 : isSunday(day) ? 50 : 0;
  return base + nightSupp(mod, day, S);
}

function roundUp(x: number, n: number): number {
  const r = x % n;
  return r === 0 ? x : x + (n - r);
}

function roundDown(x: number, n: number): number {
  return x - (x % n);
}

function addClip(out: Span[], a: number, b: number, lo: number, hi: number): void {
  const x = Math.max(a, lo);
  const y = Math.min(b, hi);
  if (x < y) out.push([x, y]);
}

function mergeRanges(rs: Span[]): Span[] {
  const sorted = rs.slice().sort((p, q) => p[0] - q[0]);
  const res: Span[] = [];
  for (const r of sorted) {
    const last = res[res.length - 1] as Span | undefined;
    if (last !== undefined && r[0] <= last[1]) {
      if (r[1] > last[1]) last[1] = r[1];
    } else {
      res.push([r[0], r[1]]);
    }
  }
  return res;
}

function fmtCents(c: number): string {
  return `${Math.floor(c / 100)}.${String(c % 100).padStart(2, "0")}`;
}

function main(): void {
  const text = readFileSync(0, "utf8");
  const holidays = new Set<number>();
  let roundN = 1;
  const rateMap = new Map<string, RateEntry[]>();
  const rawMap = new Map<string, RawShift[]>();
  const order: string[] = [];
  let rateIdx = 0;

  for (const rawLine of text.split("\n")) {
    const line = rawLine.trim();
    if (line.length === 0) continue;
    const tok = line.split(/\s+/);
    const kind = tok[0];
    if (kind === "RATE") {
      const name = tok[1];
      let key = -Infinity;
      if (tok.length >= 5 && tok[3] === "FROM") key = parseDate(tok[4]);
      let list = rateMap.get(name);
      if (list === undefined) {
        list = [];
        rateMap.set(name, list);
      }
      list.push({ key, cents: parseCents(tok[2]), idx: rateIdx++ });
    } else if (kind === "HOLIDAY") {
      holidays.add(parseDate(tok[1]));
    } else if (kind === "ROUND") {
      roundN = Number(tok[1]);
    } else if (kind === "SHIFT") {
      const name = tok[1];
      const raw: RawShift = {
        day: parseDate(tok[2]),
        sMod: parseTime(tok[3]),
        eMod: parseTime(tok[4]),
        brk: 0,
        breaks: [],
      };
      let i = 5;
      while (i < tok.length) {
        if (tok[i] === "BREAK") {
          raw.brk += Number(tok[i + 1]);
          i += 2;
        } else if (tok[i] === "BREAKS") {
          const parts = tok[i + 1].split("-");
          raw.breaks.push([parseTime(parts[0]), parseTime(parts[1])]);
          i += 2;
        } else {
          i++;
        }
      }
      let list = rawMap.get(name);
      if (list === undefined) {
        list = [];
        rawMap.set(name, list);
        order.push(name);
      }
      list.push(raw);
    }
  }

  const out: string[] = [];
  let totalMinutes = 0;
  let totalCents = 0;

  for (const name of order) {
    // 1. Build shifts with rounding; drop shifts with no time.
    const shifts: Shift[] = [];
    for (const r of rawMap.get(name) ?? []) {
      const dayBase = r.day * MIN_PER_DAY;
      const startAbs = dayBase + r.sMod;
      const endAbs = dayBase + r.eMod + (r.eMod <= r.sMod ? MIN_PER_DAY : 0);
      let startR = startAbs;
      let endR = endAbs;
      if (roundN > 1) {
        startR = roundUp(startAbs, roundN);
        endR = roundDown(endAbs, roundN);
      }
      if (endR <= startR) continue;
      const startDayBase = Math.floor(startR / MIN_PER_DAY) * MIN_PER_DAY;
      const ranges: Span[] = [];
      for (const [s, e] of r.breaks) {
        const eff = e <= s ? e + MIN_PER_DAY : e;
        addClip(ranges, startDayBase + s, startDayBase + eff, startR, endR);
        addClip(
          ranges,
          startDayBase + s + MIN_PER_DAY,
          startDayBase + eff + MIN_PER_DAY,
          startR,
          endR,
        );
      }
      shifts.push({ startR, endR, brk: r.brk, ranges });
    }
    shifts.sort((a, b) => a.startR - b.startR);

    // 2. Join overlapping or touching shifts.
    const groups: Group[] = [];
    for (const sh of shifts) {
      const last = groups[groups.length - 1] as Group | undefined;
      if (last !== undefined && sh.startR <= last.E) {
        if (sh.endR > last.E) last.E = sh.endR;
        last.B += sh.brk;
        for (const rg of sh.ranges) last.ranges.push(rg);
      } else {
        groups.push({ S: sh.startR, E: sh.endR, B: sh.brk, ranges: sh.ranges.slice() });
      }
    }

    // Rates for this person, chosen per calendar day.
    const entries = rateMap.get(name) ?? [];
    const rateCache = new Map<number, number>();
    const rateOf = (day: number): number => {
      const hit = rateCache.get(day);
      if (hit !== undefined) return hit;
      let best: RateEntry | undefined;
      for (const e of entries) {
        if (
          e.key <= day &&
          (best === undefined || e.key > best.key || (e.key === best.key && e.idx > best.idx))
        ) {
          best = e;
        }
      }
      const v = best === undefined ? 0 : best.cents;
      rateCache.set(day, v);
      return v;
    };

    let minutes = 0;
    let regular = 0;
    let nightCnt = 0;
    let sundayCnt = 0;
    let holidayCnt = 0;
    let overtimeCnt = 0;
    let N = 0; // sum of rateCents * (100 + supplement); pay in cents = N / 6000
    let curWk = Number.NaN;
    let wkCount = 0;

    for (const g of groups) {
      const rs = mergeRanges(g.ranges);
      const span = g.E - g.S;

      // Candidate worked minutes (not in break ranges), in time order.
      const cand = new Int32Array(span);
      const sup = new Uint8Array(span);
      let C = 0;
      let ri = 0;
      for (let t = g.S; t < g.E; t++) {
        while (ri < rs.length && rs[ri][1] <= t) ri++;
        if (ri < rs.length && rs[ri][0] <= t) continue;
        cand[C] = t;
        sup[C] = suppOf(t, g.S, holidays);
        C++;
      }

      // Rule 1 and rule 4: decide how many minutes are taken away.
      const bR = span - C; // minutes removed by break ranges
      const removedBreak = Math.min(g.B, C);
      const w = C - removedBreak;
      const b = bR + removedBreak;
      let x = 0;
      if (w > 540 && b < 45) {
        x = Math.min(45 - b, w - 540);
        if (x < 30 - b) x = 30 - b;
        x = Math.min(x, Math.max(0, w - 360));
      } else if (w > 360 && w <= 540 && b < 30) {
        x = Math.min(30 - b, w - 360);
      }
      const T = removedBreak + x;

      // Remove the T minutes with the lowest supplement; among equals, the latest.
      const removed = new Uint8Array(C);
      if (T > 0) {
        const cnt = new Array<number>(256).fill(0);
        for (let i = 0; i < C; i++) cnt[sup[i]]++;
        let remain = T;
        for (let v = 0; v < 256 && remain > 0; v++) {
          const c = cnt[v];
          if (c === 0) continue;
          if (remain >= c) {
            for (let i = 0; i < C; i++) {
              if (sup[i] === v) removed[i] = 1;
            }
            remain -= c;
          } else {
            for (let i = C - 1; i >= 0 && remain > 0; i--) {
              if (sup[i] === v) {
                removed[i] = 1;
                remain--;
              }
            }
          }
        }
      }

      // Remaining worked minutes, in time order: overtime (rule 3), weekly overtime, pay.
      let k = 0;
      for (let i = 0; i < C; i++) {
        if (removed[i] === 1) continue;
        k++;
        const t = cand[i];
        const day = Math.floor(t / MIN_PER_DAY);
        const mod = t - day * MIN_PER_DAY;
        const hol = holidays.has(day);
        const sun = !hol && isSunday(day);
        const base = hol ? 125 : sun ? 50 : 0;
        const night = nightSupp(mod, day, g.S);
        const shiftOT = k > 600 ? 50 : k > 480 ? 25 : 0;

        // Monday-to-Sunday week index by calendar day (1970-01-05 was a Monday).
        const wk = Math.floor((day - 4) / 7);
        if (wk !== curWk) {
          curWk = wk;
          wkCount = 0;
        }
        wkCount++;
        const ot = shiftOT === 0 && wkCount > 2400 ? 25 : shiftOT;

        const total = base + night + ot;
        N += rateOf(day) * (100 + total);
        minutes++;
        if (total === 0) regular++;
        if (night > 0) nightCnt++;
        if (hol) holidayCnt++;
        else if (sun) sundayCnt++;
        if (ot > 0) overtimeCnt++;
      }
    }

    // Round half up to cents: N / 6000 cents.
    const cents = Number((BigInt(N) + 3000n) / 6000n);
    out.push(
      `${name} ${minutes} ${regular} ${nightCnt} ${sundayCnt} ${holidayCnt} ${overtimeCnt} ${fmtCents(cents)}`,
    );
    totalMinutes += minutes;
    totalCents += cents;
  }

  out.push(`TOTAL ${totalMinutes} ${fmtCents(totalCents)}`);
  process.stdout.write(out.join("\n") + "\n");
}

main();
