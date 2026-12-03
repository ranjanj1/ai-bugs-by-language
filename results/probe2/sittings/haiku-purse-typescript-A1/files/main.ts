// Multi-currency ledger with exact decimal arithmetic.
// All amounts are BigInt counts of the currency's smallest unit.

class Fail {
  reason: string;
  constructor(reason: string) {
    this.reason = reason;
  }
}

function fail(reason: string): Fail {
  return new Fail(reason);
}

interface Account {
  cur: string;
  dec: number;
  limit: bigint; // smallest units, >= 0
  bal: bigint; // smallest units
}

interface Rate {
  mul: boolean; // true: multiply (from -> to rate); false: divide (to -> from rate)
  r: bigint; // rate scaled by 10^20
}

const NAME_RE = /^[A-Za-z0-9]{1,12}$/;
const CODE_RE = /^[A-Z]{3}$/;
const DIGITS_RE = /^[0-8]$/;
const AMOUNT_RE = /^[0-9]+(\.[0-9]+)?$/;
const SIGNED_PCT_RE = /^-?[0-9]+(\.[0-9]+)?$/;
const LEG_RE = /^([A-Za-z0-9]{1,12}):([0-9]{1,12})$/;

const currencies = new Map<string, number>();
const accounts = new Map<string, Account>();
const rates = new Map<string, bigint>(); // key "FROM TO" -> rate scaled by 10^20

// Undo log for transactions. Entries are recorded only while a transaction is open.
const undoLog: Array<() => void> = [];
const txMarks: number[] = []; // undoLog length at each open BEGIN

function note(undo: () => void): void {
  if (txMarks.length > 0) undoLog.push(undo);
}

function setBal(acc: Account, value: bigint): void {
  const old = acc.bal;
  note(() => {
    acc.bal = old;
  });
  acc.bal = value;
}

// Round n/d to an integer, ties to even. d must be > 0.
function divRoundHalfEven(n: bigint, d: bigint): bigint {
  const neg = n < 0n;
  const an = neg ? -n : n;
  let q = an / d;
  const r = an % d;
  const twice = 2n * r;
  if (twice > d || (twice === d && q % 2n === 1n)) q += 1n;
  return neg ? -q : q;
}

// Splits "int.frac" into its two parts; frac is "" when there is no dot.
function splitDecimal(s: string): [string, string] {
  const dot = s.indexOf(".");
  return dot < 0 ? [s, ""] : [s.slice(0, dot), s.slice(dot + 1)];
}

// Amount text to smallest units of a currency with `dec` decimals.
// Returns null if the amount has more significant decimals than the currency allows.
function parseUnits(s: string, dec: number): bigint | null {
  const [ip, fp0] = splitDecimal(s);
  const fp = fp0.replace(/0+$/, "");
  if (fp.length > dec) return null;
  return BigInt(ip + fp.padEnd(dec, "0"));
}

// Rate text to an integer scaled by 10^20. Returns null if it has more than 20 decimals.
function parseRate(s: string): bigint | null {
  const [ip, fp] = splitDecimal(s);
  if (fp.length > 20) return null;
  return BigInt(ip + fp.padEnd(20, "0"));
}

// Signed percent text to an integer scaled by 10^10. Returns null if more than 10 decimals.
function parsePercent(s: string): bigint | null {
  const neg = s.startsWith("-");
  const body = neg ? s.slice(1) : s;
  const [ip, fp] = splitDecimal(body);
  if (fp.length > 10) return null;
  const v = BigInt(ip + fp.padEnd(10, "0"));
  return neg ? -v : v;
}

function formatAmount(u: bigint, dec: number): string {
  const neg = u < 0n;
  let digits = (neg ? -u : u).toString();
  if (dec > 0) {
    digits = digits.padStart(dec + 1, "0");
    digits = digits.slice(0, digits.length - dec) + "." + digits.slice(digits.length - dec);
  }
  return (neg ? "-" : "") + digits;
}

function findAccount(name: string): Account {
  const acc = accounts.get(name);
  if (acc === undefined) throw fail("UNKNOWN");
  return acc;
}

// Converts u (units of the source currency, fromDec decimals) into units of the target currency.
function convert(u: bigint, fromDec: number, toDec: number, rate: Rate): bigint {
  const fdec = BigInt(fromDec);
  const tdec = BigInt(toDec);
  if (rate.mul) {
    // value_to = u/10^from * r/10^20 ; units_to = value_to * 10^to
    return divRoundHalfEven(u * rate.r * 10n ** tdec, 10n ** (fdec + 20n));
  }
  // value_to = (u/10^from) / (r/10^20) ; units_to = value_to * 10^to
  return divRoundHalfEven(u * 10n ** (20n + tdec), rate.r * 10n ** fdec);
}

function cmdCur(f: string[]): string {
  if (f.length !== 3) throw fail("SYNTAX");
  const code = f[1];
  const digits = f[2];
  if (!CODE_RE.test(code) || !DIGITS_RE.test(digits)) throw fail("SYNTAX");
  if (currencies.has(code)) throw fail("EXISTS");
  currencies.set(code, Number(digits));
  note(() => {
    currencies.delete(code);
  });
  return "OK";
}

function cmdAcc(f: string[]): string {
  if (f.length !== 3 && f.length !== 4) throw fail("SYNTAX");
  const name = f[1];
  const code = f[2];
  const limitText: string | null = f.length === 4 ? f[3] : null;
  if (!NAME_RE.test(name) || !CODE_RE.test(code)) throw fail("SYNTAX");
  if (limitText !== null && !AMOUNT_RE.test(limitText)) throw fail("SYNTAX");
  if (accounts.has(name)) throw fail("EXISTS");
  const dec = currencies.get(code);
  if (dec === undefined) throw fail("UNKNOWN");
  let limit = 0n;
  if (limitText !== null) {
    const u = parseUnits(limitText, dec);
    if (u === null) throw fail("AMOUNT");
    limit = u;
  }
  accounts.set(name, { cur: code, dec, limit, bal: 0n });
  note(() => {
    accounts.delete(name);
  });
  return "OK";
}

function cmdRate(f: string[]): string {
  if (f.length !== 4) throw fail("SYNTAX");
  const from = f[1];
  const to = f[2];
  const text = f[3];
  if (!CODE_RE.test(from) || !CODE_RE.test(to) || !AMOUNT_RE.test(text)) throw fail("SYNTAX");
  const r = parseRate(text);
  if (r === null || r === 0n) throw fail("SYNTAX");
  if (!currencies.has(from) || !currencies.has(to)) throw fail("UNKNOWN");
  const key = from + " " + to;
  const old = rates.get(key);
  rates.set(key, r);
  note(() => {
    if (old === undefined) rates.delete(key);
    else rates.set(key, old);
  });
  return "OK";
}

function cmdDep(f: string[]): string {
  if (f.length !== 3) throw fail("SYNTAX");
  const name = f[1];
  const text = f[2];
  if (!NAME_RE.test(name) || !AMOUNT_RE.test(text)) throw fail("SYNTAX");
  const acc = findAccount(name);
  const u = parseUnits(text, acc.dec);
  if (u === null || u === 0n) throw fail("AMOUNT");
  setBal(acc, acc.bal + u);
  return "OK";
}

function cmdWd(f: string[]): string {
  if (f.length !== 3) throw fail("SYNTAX");
  const name = f[1];
  const text = f[2];
  if (!NAME_RE.test(name) || !AMOUNT_RE.test(text)) throw fail("SYNTAX");
  const acc = findAccount(name);
  const u = parseUnits(text, acc.dec);
  if (u === null || u === 0n) throw fail("AMOUNT");
  const nb = acc.bal - u;
  if (nb < -acc.limit) throw fail("FUNDS");
  setBal(acc, nb);
  return "OK";
}

function cmdXfer(f: string[]): string {
  if (f.length !== 4) throw fail("SYNTAX");
  const an = f[1];
  const bn = f[2];
  const text = f[3];
  if (!NAME_RE.test(an) || !NAME_RE.test(bn) || !AMOUNT_RE.test(text)) throw fail("SYNTAX");
  const a = findAccount(an);
  const b = findAccount(bn);

  let rate: Rate | null = null;
  if (a.cur !== b.cur) {
    const direct = rates.get(a.cur + " " + b.cur);
    if (direct !== undefined) {
      rate = { mul: true, r: direct };
    } else {
      const inverse = rates.get(b.cur + " " + a.cur);
      if (inverse === undefined) throw fail("NORATE");
      rate = { mul: false, r: inverse };
    }
  }

  const u = parseUnits(text, a.dec);
  if (u === null || u === 0n) throw fail("AMOUNT");
  const nb = a.bal - u;
  if (nb < -a.limit) throw fail("FUNDS");
  const received = rate === null ? u : convert(u, a.dec, b.dec, rate);

  setBal(a, nb);
  setBal(b, b.bal + received); // read b.bal after a's update (a and b may be the same account)
  return "OK";
}

function cmdSplit(f: string[]): string {
  if (f.length < 4) throw fail("SYNTAX");
  const an = f[1];
  const text = f[2];
  if (!NAME_RE.test(an) || !AMOUNT_RE.test(text)) throw fail("SYNTAX");
  const legNames: string[] = [];
  const weights: bigint[] = [];
  for (let i = 3; i < f.length; i++) {
    const m = LEG_RE.exec(f[i]);
    if (m === null) throw fail("SYNTAX");
    legNames.push(m[1]);
    weights.push(BigInt(m[2]));
  }

  const src = findAccount(an);
  const legs = legNames.map((n) => findAccount(n));
  for (const leg of legs) {
    if (leg.cur !== src.cur) throw fail("CURRENCY");
  }

  const u = parseUnits(text, src.dec);
  if (u === null || u === 0n) throw fail("AMOUNT");

  let totalW = 0n;
  for (const w of weights) totalW += w;
  if (totalW === 0n) throw fail("WEIGHT");

  const nb = src.bal - u;
  if (nb < -src.limit) throw fail("FUNDS");

  // Largest-remainder allocation of u over the listings.
  const n = legs.length;
  const shares: bigint[] = [];
  const rem: bigint[] = [];
  let given = 0n;
  for (const w of weights) {
    const p = u * w;
    const q = p / totalW;
    shares.push(q);
    rem.push(p % totalW);
    given += q;
  }
  const left = Number(u - given); // always < n
  const order = Array.from({ length: n }, (_, i) => i);
  order.sort((x, y) => {
    if (rem[x] !== rem[y]) return rem[x] > rem[y] ? -1 : 1;
    return x - y;
  });
  for (let k = 0; k < left; k++) {
    shares[order[k]] += 1n;
  }

  setBal(src, nb);
  for (let i = 0; i < n; i++) {
    const leg = legs[i];
    setBal(leg, leg.bal + shares[i]);
  }
  return "OK";
}

function cmdInt(f: string[]): string {
  if (f.length !== 3) throw fail("SYNTAX");
  const name = f[1];
  const text = f[2];
  if (!NAME_RE.test(name) || !SIGNED_PCT_RE.test(text)) throw fail("SYNTAX");
  const pct = parsePercent(text);
  if (pct === null) throw fail("SYNTAX");
  const acc = findAccount(name);
  // interest units = bal * (pct/10^10) / 100 = bal * pct / 10^12, rounded
  const interest = divRoundHalfEven(acc.bal * pct, 10n ** 12n);
  setBal(acc, acc.bal + interest);
  return "OK";
}

function cmdBal(f: string[]): string {
  if (f.length !== 2) throw fail("SYNTAX");
  const name = f[1];
  if (!NAME_RE.test(name)) throw fail("SYNTAX");
  const acc = findAccount(name);
  return formatAmount(acc.bal, acc.dec);
}

function cmdTotal(f: string[]): string {
  if (f.length !== 2) throw fail("SYNTAX");
  const code = f[1];
  if (!CODE_RE.test(code)) throw fail("SYNTAX");
  const dec = currencies.get(code);
  if (dec === undefined) throw fail("UNKNOWN");
  let sum = 0n;
  for (const acc of accounts.values()) {
    if (acc.cur === code) sum += acc.bal;
  }
  return formatAmount(sum, dec);
}

function cmdBegin(f: string[]): string {
  if (f.length !== 1) throw fail("SYNTAX");
  txMarks.push(undoLog.length);
  return "OK";
}

function cmdRollback(f: string[]): string {
  if (f.length !== 1) throw fail("SYNTAX");
  const mark = txMarks.pop();
  if (mark === undefined) throw fail("UNKNOWN");
  while (undoLog.length > mark) {
    const undo = undoLog.pop();
    if (undo !== undefined) undo();
  }
  if (txMarks.length === 0) undoLog.length = 0;
  return "OK";
}

function cmdCommit(f: string[]): string {
  if (f.length !== 1) throw fail("SYNTAX");
  if (txMarks.length === 0) throw fail("UNKNOWN");
  txMarks.pop();
  // Keep the undo entries while an outer transaction is open; otherwise nothing can undo them.
  if (txMarks.length === 0) undoLog.length = 0;
  return "OK";
}

function execute(f: string[]): string {
  switch (f[0]) {
    case "CUR":
      return cmdCur(f);
    case "ACC":
      return cmdAcc(f);
    case "RATE":
      return cmdRate(f);
    case "DEP":
      return cmdDep(f);
    case "WD":
      return cmdWd(f);
    case "XFER":
      return cmdXfer(f);
    case "SPLIT":
      return cmdSplit(f);
    case "INT":
      return cmdInt(f);
    case "BAL":
      return cmdBal(f);
    case "TOTAL":
      return cmdTotal(f);
    case "BEGIN":
      return cmdBegin(f);
    case "ROLLBACK":
      return cmdRollback(f);
    case "COMMIT":
      return cmdCommit(f);
    default:
      throw fail("SYNTAX");
  }
}

function runLine(f: string[]): string {
  try {
    return execute(f);
  } catch (e) {
    if (e instanceof Fail) return "ERR " + e.reason;
    throw e;
  }
}

function processInput(text: string): string[] {
  const out: string[] = [];
  for (const raw of text.split("\n")) {
    const line = raw.trim();
    if (line === "") continue;
    out.push(runLine(line.split(" ")));
  }
  return out;
}

const chunks: string[] = [];
process.stdin.setEncoding("utf8");
process.stdin.on("data", (chunk: string) => {
  chunks.push(chunk);
});
process.stdin.on("end", () => {
  const out = processInput(chunks.join(""));
  if (out.length > 0) process.stdout.write(out.join("\n") + "\n");
});

export {};
