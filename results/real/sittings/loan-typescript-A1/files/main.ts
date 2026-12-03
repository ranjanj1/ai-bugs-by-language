import { readFileSync } from "node:fs";

type Basis = "30/360" | "ACT/360" | "ACT/365" | "ACT/ACT";
type Method = "level" | "equal" | "bullet";

interface RateEvent {
  date: number; // day number
  rate: bigint; // percent * 10^6
  ord: number; // line order
}

interface ExtraEvent {
  date: number; // day number
  amount: bigint; // cents
  ord: number; // line order
}

interface Loan {
  name: string;
  amount: bigint; // cents
  start: number; // day number
  rate: bigint; // percent * 10^6
  basis: Basis;
  termN: number;
  every: number;
  eom: boolean;
  method: Method;
  levelP: bigint; // cents
  skip: Set<number>;
  rates: RateEvent[];
  extras: ExtraEvent[];
  fee: bigint; // cents
  roundUp: bigint | null; // cents
  stop: number | null;
}

// ---------- exact integer helpers ----------

// floor(a / b) for b > 0
function floorDiv(a: bigint, b: bigint): bigint {
  const q = a / b;
  return a % b !== 0n && a < 0n ? q - 1n : q;
}

// ceil(a / b) for b > 0
function ceilDiv(a: bigint, b: bigint): bigint {
  return -floorDiv(-a, b);
}

// n / d rounded half away from zero, for d > 0
function roundDiv(n: bigint, d: bigint): bigint {
  if (n >= 0n) return floorDiv(2n * n + d, 2n * d);
  return -floorDiv(-2n * n + d, 2n * d);
}

function ceilToMultiple(x: bigint, m: bigint): bigint {
  return ceilDiv(x, m) * m;
}

// Parses a decimal string into an integer with `dec` decimals (e.g. "12.5", dec=2 -> 1250).
function parseFixed(s: string, dec: number): bigint {
  let neg = false;
  let t = s;
  if (t.startsWith("-")) {
    neg = true;
    t = t.slice(1);
  } else if (t.startsWith("+")) {
    t = t.slice(1);
  }
  const dot = t.indexOf(".");
  const ip = dot < 0 ? t : t.slice(0, dot);
  const fp = dot < 0 ? "" : t.slice(dot + 1);
  const whole = BigInt((ip === "" ? "0" : ip) + fp);
  const len = fp.length;
  let v: bigint;
  if (len <= dec) {
    v = whole * 10n ** BigInt(dec - len);
  } else {
    v = roundDiv(whole, 10n ** BigInt(len - dec));
  }
  return neg ? -v : v;
}

// ---------- dates (day numbers, proleptic Gregorian) ----------

function daysFromCivil(y: number, m: number, d: number): number {
  const yy = m <= 2 ? y - 1 : y;
  const era = Math.floor(yy / 400);
  const yoe = yy - era * 400;
  const mp = (m + 9) % 12;
  const doy = Math.floor((153 * mp + 2) / 5) + d - 1;
  const doe = yoe * 365 + Math.floor(yoe / 4) - Math.floor(yoe / 100) + doy;
  return era * 146097 + doe - 719468;
}

function civil(z: number): [number, number, number] {
  const zz = z + 719468;
  const era = Math.floor(zz / 146097);
  const doe = zz - era * 146097;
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

function isLeap(y: number): boolean {
  return (y % 4 === 0 && y % 100 !== 0) || y % 400 === 0;
}

function daysInMonth(y: number, m: number): number {
  if (m === 2) return isLeap(y) ? 29 : 28;
  return m === 4 || m === 6 || m === 9 || m === 11 ? 30 : 31;
}

function parseDate(s: string): number {
  const [y, m, d] = s.split("-").map(Number);
  return daysFromCivil(y, m, d);
}

function fmtDate(z: number): string {
  const [y, m, d] = civil(z);
  return String(y).padStart(4, "0") + "-" + String(m).padStart(2, "0") + "-" + String(d).padStart(2, "0");
}

function fmtAmt(c: bigint): string {
  const neg = c < 0n;
  const a = neg ? -c : c;
  const s = (a / 100n).toString() + "." + (a % 100n).toString().padStart(2, "0");
  return neg ? "-" + s : s;
}

// ---------- day counting per basis ----------

// 30/360 day count between two dates (as specified).
function days30(a: number, b: number): number {
  const [y1, m1, d1] = civil(a);
  const [y2, m2, d2] = civil(b);
  const dd1 = d1 === 31 ? 30 : d1;
  const dd2 = d2 === 31 && dd1 === 30 ? 30 : d2;
  return 360 * (y2 - y1) + 30 * (m2 - m1) + (dd2 - dd1);
}

// Number of days in [a, b) that lie in a leap year.
function leapDays(a: number, b: number): number {
  if (b <= a) return 0;
  const [ya] = civil(a);
  const [yb] = civil(b - 1);
  let total = 0;
  for (let y = ya; y <= yb; y++) {
    if (!isLeap(y)) continue;
    const ys = daysFromCivil(y, 1, 1);
    const ye = daysFromCivil(y + 1, 1, 1);
    const lo = Math.max(a, ys);
    const hi = Math.min(b, ye);
    if (hi > lo) total += hi - lo;
  }
  return total;
}

// Weight of the segment [a, b): fraction = weight / basisDenominator(basis).
function segWeight(basis: Basis, a: number, b: number): bigint {
  if (basis === "30/360") return BigInt(days30(a, b));
  if (basis === "ACT/ACT") {
    // day in leap year: 1/366 = 365/(365*366); otherwise 1/365 = 366/(365*366)
    return 366n * BigInt(b - a) - BigInt(leapDays(a, b));
  }
  return BigInt(b - a); // ACT/360 and ACT/365
}

function basisDenominator(basis: Basis): bigint {
  if (basis === "ACT/ACT") return 365n * 366n;
  if (basis === "ACT/365") return 365n;
  return 360n;
}

// ---------- parsing ----------

function parseLoanLine(t: string[]): Loan {
  return {
    name: t[1],
    amount: parseFixed(t[2], 2),
    start: parseDate(t[3]),
    rate: parseFixed(t[4], 6),
    basis: t[5].toUpperCase() as Basis,
    termN: 0,
    every: 1,
    eom: false,
    method: "bullet",
    levelP: 0n,
    skip: new Set<number>(),
    rates: [],
    extras: [],
    fee: 0n,
    roundUp: null,
    stop: null,
  };
}

function applyOption(loan: Loan, t: string[], ord: number): void {
  switch (t[0]) {
    case "TERM":
      loan.termN = Number(t[1]);
      break;
    case "EVERY":
      loan.every = Number(t[1]);
      break;
    case "EOM":
      loan.eom = true;
      break;
    case "METHOD":
      if (t[1] === "level") {
        loan.method = "level";
        loan.levelP = parseFixed(t[2], 2);
      } else if (t[1] === "equal") {
        loan.method = "equal";
      } else {
        loan.method = "bullet";
      }
      break;
    case "SKIP":
      for (let j = 1; j < t.length; j++) loan.skip.add(Number(t[j]));
      break;
    case "RATE":
      loan.rates.push({ date: parseDate(t[1]), rate: parseFixed(t[2], 6), ord });
      break;
    case "EXTRA":
      loan.extras.push({ date: parseDate(t[1]), amount: parseFixed(t[2], 2), ord });
      break;
    case "FEE":
      loan.fee = parseFixed(t[1], 2);
      break;
    case "ROUNDUP": {
      const m = parseFixed(t[1], 2);
      loan.roundUp = m > 0n ? m : null;
      break;
    }
    case "STOP":
      loan.stop = Number(t[1]);
      break;
    default:
      break;
  }
}

// ---------- simulation ----------

function simulate(loan: Loan): string[] {
  const out: string[] = [loan.name];
  const start = loan.start;
  const [sy, sm, sd] = civil(start);
  const startIsEom = sd === daysInMonth(sy, sm);

  // i-th due date: i*every months after start
  const dueDate = (i: number): number => {
    const tm = sm - 1 + i * loan.every;
    const y = sy + Math.floor(tm / 12);
    const m = (tm % 12) + 1;
    const dim = daysInMonth(y, m);
    const d = startIsEom && loan.eom ? dim : Math.min(sd, dim);
    return daysFromCivil(y, m, d);
  };

  // Rate changes: sorted by date, the last line wins for equal dates.
  const rates: RateEvent[] = [];
  for (const r of [...loan.rates].sort((x, y) => x.date - y.date || x.ord - y.ord)) {
    if (rates.length > 0 && rates[rates.length - 1].date === r.date) {
      rates[rates.length - 1] = r;
    } else {
      rates.push(r);
    }
  }

  // Extras: sorted by date, then line order.
  const extras = [...loan.extras].sort((x, y) => x.date - y.date || x.ord - y.ord);

  const den = basisDenominator(loan.basis);
  const equalQ = loan.termN > 0 ? roundDiv(loan.amount, BigInt(loan.termN)) : 0n;

  let balance = loan.amount;
  let ep = 0; // next unapplied extra
  let rp = 0; // number of rate changes with date <= current day
  let sumInterest = 0n;
  let sumTotal = 0n;
  let sumExtra = 0n;
  let lastDue: number | null = null;

  // Applies all unapplied extras with date <= date (in order).
  const applyExtrasUpTo = (date: number): void => {
    while (ep < extras.length && extras[ep].date <= date) {
      const x = extras[ep];
      ep++;
      const taken = x.amount < balance ? x.amount : balance;
      balance -= taken;
      sumExtra += taken;
    }
  };

  applyExtrasUpTo(start);

  let prev = start;
  for (let i = 1; i <= loan.termN; i++) {
    const due = dueDate(i);

    // Interest for [prev, due), split at rate changes and extras.
    let num = 0n;
    let cur = prev;
    while (cur < due) {
      while (rp < rates.length && rates[rp].date <= cur) rp++;
      const rate = rp > 0 ? rates[rp - 1].rate : loan.rate;
      let nb = due;
      if (rp < rates.length && rates[rp].date < nb) nb = rates[rp].date;
      if (ep < extras.length && extras[ep].date < nb) nb = extras[ep].date;
      num += balance * rate * segWeight(loan.basis, cur, nb);
      cur = nb;
      if (cur < due) applyExtrasUpTo(cur);
    }
    const interest = roundDiv(num, 100000000n * den);

    // Plan ends if nothing is owed at this due date.
    if (balance === 0n && interest === 0n) break;

    const isLast = i === loan.termN || (loan.stop !== null && i === loan.stop);
    const skipped = !isLast && loan.skip.has(i);

    if (skipped) {
      balance += interest;
      out.push(`${i} ${fmtDate(due)} ${fmtAmt(interest)} SKIPPED ${fmtAmt(balance)}`);
    } else {
      let principal: bigint;
      if (isLast) {
        principal = balance;
      } else if (loan.method === "level") {
        principal = loan.levelP - interest;
        if (principal > balance) principal = balance;
      } else if (loan.method === "equal") {
        principal = equalQ;
        if (principal > balance) principal = balance;
      } else {
        principal = 0n;
      }

      if (loan.roundUp !== null && !isLast) {
        const base = interest + principal + loan.fee;
        const diff = ceilToMultiple(base, loan.roundUp) - base;
        const room = balance - principal;
        if (diff > 0n && room > 0n) {
          principal += diff < room ? diff : room;
        }
      }

      const total = interest + principal + loan.fee;
      balance -= principal;
      sumTotal += total;
      out.push(
        `${i} ${fmtDate(due)} ${fmtAmt(interest)} ${fmtAmt(principal)} ${fmtAmt(loan.fee)} ${fmtAmt(total)} ${fmtAmt(balance)}`,
      );
    }

    sumInterest += interest;
    lastDue = due;

    // Extras on the due date are taken after the payment of that day.
    applyExtrasUpTo(due);
    prev = due;

    if (loan.stop !== null && i === loan.stop) break;
  }

  const days = lastDue === null ? 0 : lastDue - start;
  out.push(`TOTAL ${fmtAmt(sumInterest)} ${fmtAmt(sumTotal + sumExtra)} ${days}`);
  return out;
}

// ---------- main ----------

function readInput(): string {
  try {
    return readFileSync(0, "utf8");
  } catch {
    return readFileSync("/dev/stdin", "utf8");
  }
}

function tokenize(line: string): string[] {
  return line
    .trim()
    .split(/\s+/)
    .filter((s) => s.length > 0);
}

function main(): void {
  const lines = readInput().split(/\r?\n/);
  const out: string[] = [];
  let ord = 0;
  let i = 0;
  while (i < lines.length) {
    const head = tokenize(lines[i]);
    i++;
    if (head.length === 0 || head[0] !== "LOAN") continue;
    const loan = parseLoanLine(head);
    while (i < lines.length) {
      const t = tokenize(lines[i]);
      i++;
      if (t.length === 0) continue;
      if (t[0] === "END") break;
      applyOption(loan, t, ord++);
    }
    for (const l of simulate(loan)) out.push(l);
  }
  process.stdout.write(out.map((l) => l + "\n").join(""));
}

main();
