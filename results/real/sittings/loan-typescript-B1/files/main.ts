import { readFileSync } from "node:fs";

// ---------------------------------------------------------------------------
// Types
// ---------------------------------------------------------------------------

type Basis = "30/360" | "ACT/360" | "ACT/365" | "ACT/ACT";
type Method = "level" | "equal" | "bullet";

interface RateChange {
  date: number; // day number
  rate: bigint; // percent scaled by 10^6
}

interface ExtraRepayment {
  date: number; // day number
  amount: bigint; // cents
}

interface Loan {
  name: string;
  amount: bigint; // cents
  start: number; // day number
  baseRate: bigint; // percent scaled by 10^6
  basis: Basis;
  term: number;
  every: number;
  eom: boolean;
  method: Method;
  levelPay: bigint; // cents
  skip: Set<number>;
  rates: RateChange[];
  extras: ExtraRepayment[];
  fee: bigint; // cents
  roundup: bigint; // cents, 0 = none
  stop: number; // 0 = none
}

// ---------------------------------------------------------------------------
// Exact integer helpers
// ---------------------------------------------------------------------------

// Year-fraction common denominator: lcm(360, 365, 366) = 1603080.
// A year fraction X/L is then an integer numerator X.
const L = 1603080n;
const L_360 = L / 360n;
const L_365 = L / 365n;
const L_366 = L / 366n;
// interest_cents = balance_cents * rate_scaled * X / (L * 10^8)
const INTEREST_DEN = L * 100000000n;

// floor(a / b) for b > 0
function floorDiv(a: bigint, b: bigint): bigint {
  const q = a / b;
  return a % b !== 0n && a < 0n ? q - 1n : q;
}

// ceil(a / b) for b > 0
function ceilDiv(a: bigint, b: bigint): bigint {
  return -floorDiv(-a, b);
}

// round(a / b) half away from zero, for b != 0
function roundDiv(a: bigint, b: bigint): bigint {
  if (b < 0n) {
    a = -a;
    b = -b;
  }
  if (a >= 0n) {
    return (2n * a + b) / (2n * b);
  }
  return -((-2n * a + b) / (2n * b));
}

function minBig(a: bigint, b: bigint): bigint {
  return a < b ? a : b;
}

// Parse a decimal string into an integer scaled by 10^scale (rounded half up
// if it has more digits than the scale).
function parseScaled(text: string, scale: number): bigint {
  let s = text;
  let neg = false;
  if (s.startsWith("-")) {
    neg = true;
    s = s.slice(1);
  } else if (s.startsWith("+")) {
    s = s.slice(1);
  }
  const dot = s.indexOf(".");
  const intPart = dot < 0 ? s : s.slice(0, dot);
  const fracPart = dot < 0 ? "" : s.slice(dot + 1);
  const padded = (fracPart + "0".repeat(scale)).slice(0, scale);
  let v =
    BigInt(intPart === "" ? "0" : intPart) * 10n ** BigInt(scale) +
    BigInt(padded === "" ? "0" : padded);
  if (fracPart.length > scale && fracPart.charCodeAt(scale) >= 53) {
    v += 1n; // next digit >= '5'
  }
  return neg ? -v : v;
}

// ---------------------------------------------------------------------------
// Calendar helpers (day numbers relative to 1970-01-01, proleptic Gregorian)
// ---------------------------------------------------------------------------

function fdiv(a: number, b: number): number {
  return Math.floor(a / b);
}

function daysFromCivil(y0: number, m: number, d: number): number {
  const y = m <= 2 ? y0 - 1 : y0;
  const era = fdiv(y, 400);
  const yoe = y - era * 400;
  const mp = (m + 9) % 12;
  const doy = fdiv(153 * mp + 2, 5) + d - 1;
  const doe = yoe * 365 + fdiv(yoe, 4) - fdiv(yoe, 100) + doy;
  return era * 146097 + doe - 719468;
}

function civilFromDays(z0: number): [number, number, number] {
  const z = z0 + 719468;
  const era = fdiv(z, 146097);
  const doe = z - era * 146097;
  const yoe = fdiv(
    doe - fdiv(doe, 1460) + fdiv(doe, 36524) - fdiv(doe, 146096),
    365,
  );
  const doy = doe - (365 * yoe + fdiv(yoe, 4) - fdiv(yoe, 100));
  const mp = fdiv(5 * doy + 2, 153);
  const d = doy - fdiv(153 * mp + 2, 5) + 1;
  const m = mp < 10 ? mp + 3 : mp - 9;
  const y = yoe + era * 400 + (m <= 2 ? 1 : 0);
  return [y, m, d];
}

function isLeap(y: number): boolean {
  return (y % 4 === 0 && y % 100 !== 0) || y % 400 === 0;
}

function daysInMonth(y: number, m: number): number {
  const table = [31, isLeap(y) ? 29 : 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31];
  return table[m - 1];
}

function parseDate(text: string): number {
  const parts = text.split("-");
  if (parts.length !== 3) {
    throw new Error(`bad date: ${text}`);
  }
  return daysFromCivil(Number(parts[0]), Number(parts[1]), Number(parts[2]));
}

function pad(n: number, width: number): string {
  return String(n).padStart(width, "0");
}

function fmtDate(n: number): string {
  const [y, m, d] = civilFromDays(n);
  return `${pad(y, 4)}-${pad(m, 2)}-${pad(d, 2)}`;
}

// Cents -> "12.34" / "-12.34"
function fmtAmt(c: bigint): string {
  const neg = c < 0n;
  const a = neg ? -c : c;
  const s = `${a / 100n}.${(a % 100n).toString().padStart(2, "0")}`;
  return neg && a !== 0n ? `-${s}` : s;
}

// ---------------------------------------------------------------------------
// Day counting
// ---------------------------------------------------------------------------

// 30/360 (US) days between two dates, as defined in the task.
function days30(p: number, q: number): number {
  const [y1, m1, dd1] = civilFromDays(p);
  const [y2, m2, dd2] = civilFromDays(q);
  const d1 = dd1 === 31 ? 30 : dd1;
  const d2 = dd2 === 31 && d1 === 30 ? 30 : dd2;
  return 360 * (y2 - y1) + 30 * (m2 - m1) + (d2 - d1);
}

// Number of leap years in [0, y), up to a constant (only differences are used).
function leapYearsBefore(y: number): number {
  const n = y - 1;
  return fdiv(n, 4) - fdiv(n, 100) + fdiv(n, 400);
}

// Number of days from a fixed origin up to day d that lie in leap years.
function leapDaysBefore(d: number): number {
  const [y] = civilFromDays(d);
  const jan1 = daysFromCivil(y, 1, 1);
  return 366 * leapYearsBefore(y) + (isLeap(y) ? d - jan1 : 0);
}

// Length of the segment [p, q) in units of 1/L of a year, for the basis.
function yearWeight(basis: Basis, p: number, q: number): bigint {
  switch (basis) {
    case "30/360":
      return BigInt(days30(p, q)) * L_360;
    case "ACT/360":
      return BigInt(q - p) * L_360;
    case "ACT/365":
      return BigInt(q - p) * L_365;
    default: {
      // ACT/ACT: each day is 1/365 or, in a leap year, 1/366
      const leap = BigInt(leapDaysBefore(q) - leapDaysBefore(p));
      const nonLeap = BigInt(q - p) - leap;
      return nonLeap * L_365 + leap * L_366;
    }
  }
}

// ---------------------------------------------------------------------------
// Schedule
// ---------------------------------------------------------------------------

// Due date of payment i: i*every months after start, same day of month or
// the last day of the month if shorter (or last day with EOM).
function dueDate(ln: Loan, i: number): number {
  const [y, m, d] = civilFromDays(ln.start);
  const idx = y * 12 + (m - 1) + i * ln.every;
  const ny = fdiv(idx, 12);
  const nm = idx - ny * 12 + 1;
  const dim = daysInMonth(ny, nm);
  const startIsMonthEnd = d === daysInMonth(y, m);
  const day = ln.eom && startIsMonthEnd ? dim : Math.min(d, dim);
  return daysFromCivil(ny, nm, day);
}

// Rate in effect on day t: the last RATE line with the latest date <= t.
function rateAt(ln: Loan, t: number): bigint {
  let r = ln.baseRate;
  for (const e of ln.rates) {
    if (e.date <= t) {
      r = e.rate;
    } else {
      break;
    }
  }
  return r;
}

function runLoan(ln: Loan): string[] {
  const out: string[] = [ln.name];
  ln.rates.sort((a, b) => a.date - b.date); // stable: same date keeps line order

  let bal = ln.amount; // cents
  let sumInterest = 0n;
  let sumPaid = 0n;
  let sumExtra = 0n;
  let lastDue: number | null = null;

  // Extras taken on a given day, in line order, capped at the balance.
  const applyExtras = (date: number): void => {
    for (const e of ln.extras) {
      if (e.date === date) {
        const taken = minBig(e.amount, bal);
        bal -= taken;
        sumExtra += taken;
      }
    }
  };

  const equalPrincipal =
    ln.method === "equal" ? roundDiv(ln.amount, BigInt(ln.term)) : 0n;

  // Dates where the rate or the balance may change.
  const changeDates = [
    ...ln.rates.map((r) => r.date),
    ...ln.extras.map((e) => e.date),
  ];

  applyExtras(ln.start);

  let prev = ln.start;
  for (let i = 1; i <= ln.term; i++) {
    const due = dueDate(ln, i);

    // Interest of the period [prev, due), split at change dates strictly inside.
    const inner = [...new Set(changeDates.filter((t) => t > prev && t < due))].sort(
      (a, b) => a - b,
    );
    let weighted = 0n; // sum of balance * rate * yearWeight
    let cur = prev;
    for (const t of inner) {
      weighted += bal * rateAt(ln, cur) * yearWeight(ln.basis, cur, t);
      applyExtras(t); // takes effect before the interest of day t
      cur = t;
    }
    weighted += bal * rateAt(ln, cur) * yearWeight(ln.basis, cur, due);
    const interest = roundDiv(weighted, INTEREST_DEN);

    if (bal === 0n && interest === 0n) {
      break; // plan ends
    }

    sumInterest += interest;
    lastDue = due;

    const isLast = i === ln.term;
    if (ln.skip.has(i) && !isLast) {
      bal += interest;
      out.push(`${i} ${fmtDate(due)} ${fmtAmt(interest)} SKIPPED ${fmtAmt(bal)}`);
    } else {
      const isStop = i === ln.stop;
      let principal: bigint;
      if (isLast || isStop) {
        principal = bal;
      } else if (ln.method === "level") {
        principal = minBig(ln.levelPay - interest, bal);
      } else if (ln.method === "equal") {
        principal = minBig(equalPrincipal, bal);
      } else {
        principal = 0n;
      }

      const fee = ln.fee;
      if (ln.roundup > 0n && !isLast) {
        const base = interest + principal + fee;
        const up = ceilDiv(base, ln.roundup) * ln.roundup - base;
        const room = bal - principal;
        const extra = minBig(up, room);
        if (extra > 0n) {
          principal += extra;
        }
      }

      const total = interest + principal + fee;
      bal -= principal;
      sumPaid += total;
      out.push(
        `${i} ${fmtDate(due)} ${fmtAmt(interest)} ${fmtAmt(principal)} ${fmtAmt(fee)} ${fmtAmt(total)} ${fmtAmt(bal)}`,
      );
    }

    applyExtras(due); // extras on a due date come after that day's payment
    prev = due;
  }

  const days = lastDue === null ? 0 : lastDue - ln.start;
  out.push(`TOTAL ${fmtAmt(sumInterest)} ${fmtAmt(sumPaid + sumExtra)} ${days}`);
  return out;
}

// ---------------------------------------------------------------------------
// Input
// ---------------------------------------------------------------------------

function newLoan(tok: string[]): Loan {
  return {
    name: tok[1],
    amount: parseScaled(tok[2], 2),
    start: parseDate(tok[3]),
    baseRate: parseScaled(tok[4], 6),
    basis: tok[5].toUpperCase() as Basis,
    term: 0,
    every: 1,
    eom: false,
    method: "bullet",
    levelPay: 0n,
    skip: new Set<number>(),
    rates: [],
    extras: [],
    fee: 0n,
    roundup: 0n,
    stop: 0,
  };
}

function main(): void {
  const input = readFileSync(0, "utf8");
  const outLines: string[] = [];
  let cur: Loan | null = null;

  for (const raw of input.split(/\r?\n/)) {
    const tok = raw.trim().split(/\s+/).filter((t) => t.length > 0);
    if (tok.length === 0) {
      continue;
    }
    const kw = tok[0].toUpperCase();
    if (cur === null) {
      if (kw === "LOAN") {
        cur = newLoan(tok);
      }
      continue;
    }
    const ln: Loan = cur;
    switch (kw) {
      case "END":
        outLines.push(...runLoan(ln));
        cur = null;
        break;
      case "TERM":
        ln.term = Number(tok[1]);
        break;
      case "EVERY":
        ln.every = Number(tok[1]);
        break;
      case "EOM":
        ln.eom = true;
        break;
      case "METHOD": {
        const kind = tok[1].toLowerCase();
        if (kind === "level") {
          ln.method = "level";
          ln.levelPay = parseScaled(tok[2], 2);
        } else if (kind === "equal") {
          ln.method = "equal";
        } else if (kind === "bullet") {
          ln.method = "bullet";
        }
        break;
      }
      case "SKIP":
        for (const t of tok.slice(1)) {
          ln.skip.add(Number(t));
        }
        break;
      case "RATE":
        ln.rates.push({ date: parseDate(tok[1]), rate: parseScaled(tok[2], 6) });
        break;
      case "EXTRA":
        ln.extras.push({ date: parseDate(tok[1]), amount: parseScaled(tok[2], 2) });
        break;
      case "FEE":
        ln.fee = parseScaled(tok[1], 2);
        break;
      case "ROUNDUP":
        ln.roundup = parseScaled(tok[1], 2);
        break;
      case "STOP":
        ln.stop = Number(tok[1]);
        break;
      default:
        break;
    }
  }

  if (cur !== null) {
    outLines.push(...runLoan(cur));
  }

  process.stdout.write(outLines.map((l) => l + "\n").join(""));
}

main();
