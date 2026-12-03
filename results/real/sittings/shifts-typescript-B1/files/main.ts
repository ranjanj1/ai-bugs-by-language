// Pay calculation for work shifts. Reads standard input, writes standard output.

const MINUTES_PER_DAY = 1440;
const DAY_MS = 86400000;

interface RawShift {
  day: number;
  startTime: number;
  endTime: number;
  breakMinutes: number;
  breakRanges: [number, number][];
}

interface Shift {
  start: number; // absolute minutes (day number * 1440 + minute of day)
  end: number;
  breakMinutes: number;
  takenRanges: [number, number][]; // absolute [lo, hi) intervals taken away by BREAKS ranges
}

interface Group {
  start: number;
  end: number;
  shifts: Shift[];
}

interface FromRate {
  day: number;
  cents: number;
  order: number;
}

interface PersonRates {
  base: number | null;
  froms: FromRate[];
}

interface Stats {
  minutes: number;
  regular: number;
  night: number;
  sunday: number;
  holiday: number;
  overtime: number;
  weighted: number; // sum over minutes of rateCents * percent multiplier (exact integer)
}

interface WeekState {
  number: number;
  count: number;
}

function dayNumber(text: string): number {
  const [y, m, d] = text.split("-").map(Number);
  return Math.round(Date.UTC(y, m - 1, d) / DAY_MS);
}

function clockMinutes(text: string): number {
  const [h, m] = text.split(":").map(Number);
  return h * 60 + m;
}

function parseCents(text: string): number {
  const dot = text.indexOf(".");
  const whole = dot < 0 ? text : text.slice(0, dot);
  const frac = dot < 0 ? "" : text.slice(dot + 1);
  return Number(whole) * 100 + Number((frac + "00").slice(0, 2));
}

// Day 0 (1970-01-01) was a Thursday; 0 = Sunday.
function isSunday(day: number): boolean {
  return (((day + 4) % 7) + 7) % 7 === 0;
}

function rateCentsOn(rates: PersonRates | undefined, day: number): number {
  if (rates === undefined) return 0;
  let best = rates.base ?? 0;
  let bestDay = -1;
  let bestOrder = -1;
  for (const f of rates.froms) {
    if (f.day <= day && (f.day > bestDay || (f.day === bestDay && f.order > bestOrder))) {
      bestDay = f.day;
      bestOrder = f.order;
      best = f.cents;
    }
  }
  return best;
}

function formatCents(c: bigint): string {
  return `${c / 100n}.${(c % 100n).toString().padStart(2, "0")}`;
}

// Processes one joined shift: applies breaks, computes supplements and overtime.
function processGroup(
  g: Group,
  holidays: Set<number>,
  rates: PersonRates | undefined,
  st: Stats,
  week: WeekState,
): void {
  const L = g.end - g.start;
  // state: 1 = worked, 0 = taken by BREAKS ranges, 2 = removed by BREAK minutes / rule 4
  const state = new Uint8Array(L).fill(1);
  let breakTotal = 0;
  for (const sh of g.shifts) {
    breakTotal += sh.breakMinutes;
    for (const [lo, hi] of sh.takenRanges) {
      for (let m = lo; m < hi; m++) state[m - g.start] = 0;
    }
  }

  // Rule 2 supplement percent per minute (holiday / Sunday / night), without overtime.
  const sup = new Uint8Array(L);
  const count = new Array<number>(256).fill(0);
  let worked0 = 0;
  let cacheDay = Number.NaN;
  let hol = false;
  let sun = false;
  for (let i = 0; i < L; i++) {
    const minute = g.start + i;
    const day = Math.floor(minute / MINUTES_PER_DAY);
    if (day !== cacheDay) {
      cacheDay = day;
      hol = holidays.has(day);
      sun = isSunday(day);
    }
    const mod = minute - day * MINUTES_PER_DAY;
    const night = mod >= 1380 || mod < 360;
    const early = mod < 240 && g.start < day * MINUTES_PER_DAY;
    const p = (hol ? 125 : sun ? 50 : 0) + (night ? (early ? 40 : 25) : 0);
    sup[i] = p;
    if (state[i] === 1) {
      count[p]++;
      worked0++;
    }
  }

  // Rule 1 (BREAK minutes) and rule 4 (minimum break).
  const breakTaken = Math.min(breakTotal, worked0);
  const worked1 = worked0 - breakTaken;
  const b = (L - worked0) + breakTaken;
  let extra = 0;
  if (worked1 > 540 && b < 45) {
    extra = Math.min(45 - b, worked1 - 540);
    if (extra < 30 - b) extra = 30 - b;
    extra = Math.min(extra, worked1 - 360);
  } else if (worked1 > 360 && worked1 <= 540 && b < 30) {
    extra = Math.min(30 - b, worked1 - 360);
  }

  // Remove breakTaken + extra worked minutes: lowest supplement first, latest in time among equals.
  let need = breakTaken + extra;
  const fullRemove = new Uint8Array(256);
  let partial = -1;
  for (let p = 0; p < 256 && need > 0; p++) {
    if (count[p] <= need) {
      fullRemove[p] = 1;
      need -= count[p];
    } else {
      partial = p;
      break;
    }
  }
  for (let i = 0; i < L; i++) {
    if (state[i] === 1 && fullRemove[sup[i]] === 1) state[i] = 2;
  }
  for (let i = L - 1; i >= 0 && need > 0 && partial >= 0; i--) {
    if (state[i] === 1 && sup[i] === partial) {
      state[i] = 2;
      need--;
    }
  }

  // Pay minutes in time order: shift overtime, then weekly overtime.
  let k = 0;
  let rateDay = Number.NaN;
  let rateCents = 0;
  for (let i = 0; i < L; i++) {
    if (state[i] !== 1) continue;
    const minute = g.start + i;
    const day = Math.floor(minute / MINUTES_PER_DAY);
    if (day !== rateDay) {
      rateDay = day;
      rateCents = rateCentsOn(rates, day);
    }
    k++;
    const shiftOt = k > 600 ? 50 : k > 480 ? 25 : 0;
    const weekNo = Math.floor((day + 3) / 7);
    if (weekNo !== week.number) {
      week.number = weekNo;
      week.count = 0;
    }
    week.count++;
    const weekOt = shiftOt === 0 && week.count > 2400 ? 25 : 0;
    const ot = shiftOt + weekOt;
    const p = sup[i];
    const mod = minute - day * MINUTES_PER_DAY;
    const isHol = holidays.has(day);
    const isSun = isSunday(day);
    const night = mod >= 1380 || mod < 360;

    st.minutes++;
    if (p === 0 && ot === 0) st.regular++;
    if (night) st.night++;
    if (isSun && !isHol) st.sunday++;
    if (isHol) st.holiday++;
    if (ot > 0) st.overtime++;
    st.weighted += rateCents * (100 + p + ot);
  }
}

function solve(input: string): string {
  let roundTo = 1;
  let rateOrder = 0;
  const holidays = new Set<number>();
  const rates = new Map<string, PersonRates>();
  const shiftLines = new Map<string, RawShift[]>();

  for (const line of input.split("\n")) {
    const t = line.trim().split(/\s+/);
    if (t[0] === "") continue;
    switch (t[0]) {
      case "RATE": {
        const name = t[1];
        let pr = rates.get(name);
        if (pr === undefined) {
          pr = { base: null, froms: [] };
          rates.set(name, pr);
        }
        const cents = parseCents(t[2]);
        rateOrder++;
        if (t.length >= 5 && t[3] === "FROM") {
          pr.froms.push({ day: dayNumber(t[4]), cents, order: rateOrder });
        } else {
          pr.base = cents;
        }
        break;
      }
      case "HOLIDAY":
        holidays.add(dayNumber(t[1]));
        break;
      case "ROUND":
        roundTo = Number(t[1]);
        break;
      case "SHIFT": {
        const name = t[1];
        const breakRanges: [number, number][] = [];
        let breakMinutes = 0;
        let i = 5;
        while (i < t.length) {
          if (t[i] === "BREAK") {
            breakMinutes += Number(t[i + 1]);
            i += 2;
          } else if (t[i] === "BREAKS") {
            const [a, b] = t[i + 1].split("-");
            breakRanges.push([clockMinutes(a), clockMinutes(b)]);
            i += 2;
          } else {
            i++;
          }
        }
        let list = shiftLines.get(name);
        if (list === undefined) {
          list = [];
          shiftLines.set(name, list);
        }
        list.push({
          day: dayNumber(t[2]),
          startTime: clockMinutes(t[3]),
          endTime: clockMinutes(t[4]),
          breakMinutes,
          breakRanges,
        });
        break;
      }
      default:
        break;
    }
  }

  const out: string[] = [];
  let totalMinutes = 0;
  let totalCents = 0n;

  for (const [name, raws] of shiftLines) {
    const shifts: Shift[] = [];
    for (const r of raws) {
      let start = r.day * MINUTES_PER_DAY + r.startTime;
      let end = r.day * MINUTES_PER_DAY + r.endTime;
      if (r.endTime <= r.startTime) end += MINUTES_PER_DAY;
      start = Math.ceil(start / roundTo) * roundTo;
      end = Math.floor(end / roundTo) * roundTo;
      if (end <= start) continue; // no time

      const dayStart = Math.floor(start / MINUTES_PER_DAY) * MINUTES_PER_DAY;
      const takenRanges: [number, number][] = [];
      for (const [a, b] of r.breakRanges) {
        const lo0 = dayStart + a;
        const hi0 = dayStart + b + (b <= a ? MINUTES_PER_DAY : 0);
        for (const off of [0, MINUTES_PER_DAY]) {
          const lo = Math.max(lo0 + off, start);
          const hi = Math.min(hi0 + off, end);
          if (lo < hi) takenRanges.push([lo, hi]);
        }
      }
      shifts.push({ start, end, breakMinutes: r.breakMinutes, takenRanges });
    }

    shifts.sort((x, y) => x.start - y.start);
    const groups: Group[] = [];
    for (const sh of shifts) {
      const last = groups.at(-1);
      if (last !== undefined && sh.start <= last.end) {
        last.end = Math.max(last.end, sh.end);
        last.shifts.push(sh);
      } else {
        groups.push({ start: sh.start, end: sh.end, shifts: [sh] });
      }
    }

    const st: Stats = { minutes: 0, regular: 0, night: 0, sunday: 0, holiday: 0, overtime: 0, weighted: 0 };
    const week: WeekState = { number: -1, count: 0 };
    const personRates = rates.get(name);
    for (const g of groups) {
      processGroup(g, holidays, personRates, st, week);
    }

    // pay in cents, rounded half up: N / 6000 cents (rate/60 per minute, percent /100)
    const pay = (BigInt(st.weighted) + 3000n) / 6000n;
    totalMinutes += st.minutes;
    totalCents += pay;
    out.push(
      `${name} ${st.minutes} ${st.regular} ${st.night} ${st.sunday} ${st.holiday} ${st.overtime} ${formatCents(pay)}`,
    );
  }

  out.push(`TOTAL ${totalMinutes} ${formatCents(totalCents)}`);
  return out.join("\n") + "\n";
}

function readStdin(): Promise<string> {
  return new Promise((resolve, reject) => {
    const chunks: Buffer[] = [];
    process.stdin.on("data", (chunk: Buffer) => {
      chunks.push(chunk);
    });
    process.stdin.on("end", () => {
      resolve(Buffer.concat(chunks).toString("utf8"));
    });
    process.stdin.on("error", reject);
  });
}

readStdin().then((text) => {
  process.stdout.write(solve(text));
});
