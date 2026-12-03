import * as fs from "node:fs";

// Exact numbers are kept as BigInt multiples of 1e-8: a number has at most
// 6 decimals and a percent adds 2 more, so every input value is an integer here.
const SCALE = 100000000n;

// A value used for output and for sorting. Rationals (p/q, q > 0) keep means,
// medians and variances exact until the final rounding.
type Val =
  | { t: "miss" }
  | { t: "num"; p: bigint; q: bigint }
  | { t: "text"; s: string };

interface Cell {
  val: Val;
  out: string;
}

type RItem =
  | { t: "count" }
  | { t: "plain"; name: string }
  | { t: "fn"; fn: string; name: string; n: number };

type Item =
  | { t: "count" }
  | { t: "key"; col: number }
  | { t: "fn"; fn: string; col: number; n: number };

interface Req {
  keys: string[];
  items: RItem[];
  sorts: { idx: number; desc: boolean }[];
  top: number;
}

const NAME_RE = /^[A-Za-z0-9_]+$/;
const CALL_RE = /^([A-Za-z0-9_]+)\(([A-Za-z0-9_]+)\)$/;
const PN_RE = /^p([0-9]+)$/;
const SORT_RE = /^(-?)([1-9][0-9]*)$/;
const TOP_RE = /^[1-9][0-9]*$/;
const NUM_RE = /^(\d{1,3}(?:,\d{3})+|\d+)(?:\.(\d{1,6}))?$/;
const FUNCS = new Set<string>([
  "filled",
  "uniq",
  "sum",
  "mean",
  "min",
  "max",
  "median",
  "dev",
  "first",
  "last",
]);

function fail(kind: string): void {
  process.stdout.write("ERROR " + kind + "\n");
}

function trimSp(s: string): string {
  let a = 0;
  let b = s.length;
  while (a < b && s[a] === " ") a++;
  while (b > a && s[b - 1] === " ") b--;
  return s.slice(a, b);
}

// ---------- number parsing ----------

function parseNumber(raw: string): bigint | null {
  let s = trimSp(raw);
  let neg = false;
  let pct = false;
  if (s.length >= 2 && s[0] === "(" && s[s.length - 1] === ")") {
    // Parenthesised form: unsigned, the percent sign (if any) goes inside.
    s = s.slice(1, -1);
    if (s.endsWith("%")) {
      pct = true;
      s = s.slice(0, -1);
    }
    neg = true;
  } else {
    if (s.endsWith("%")) {
      pct = true;
      s = s.slice(0, -1);
    }
    if (s.startsWith("-")) {
      neg = true;
      s = s.slice(1);
    } else if (s.startsWith("+")) {
      s = s.slice(1);
    }
  }
  const m = NUM_RE.exec(s);
  if (m === null) return null;
  const intDigits = m[1].replace(/,/g, "");
  if (intDigits.length > 15) return null;
  const frac = m[2] === undefined ? "" : m[2];
  const shift = 8 - frac.length - (pct ? 2 : 0);
  const v = BigInt(intDigits + frac) * 10n ** BigInt(shift);
  return neg ? -v : v;
}

// ---------- request parsing ----------

function parseNames(s: string): string[] | null {
  const parts = s.split(",");
  for (const p of parts) {
    if (!NAME_RE.test(p)) return null;
  }
  return parts;
}

function parseItems(s: string): RItem[] | null {
  const out: RItem[] = [];
  for (const p of s.split(",")) {
    if (NAME_RE.test(p)) {
      if (p === "count") {
        out.push({ t: "count" });
      } else {
        out.push({ t: "plain", name: p });
      }
      continue;
    }
    const m = CALL_RE.exec(p);
    if (m === null) return null;
    const fn = m[1];
    const name = m[2];
    const pm = PN_RE.exec(fn);
    if (pm !== null) {
      const d = pm[1];
      if (d.length > 1 && d[0] === "0") return null;
      const n = Number(d);
      if (n > 100) return null;
      out.push({ t: "fn", fn: "p", name, n });
      continue;
    }
    if (!FUNCS.has(fn)) return null;
    out.push({ t: "fn", fn, name, n: 0 });
  }
  return out;
}

function parseRequest(line: string): Req | null {
  const tk = line.split(" ");
  for (const t of tk) {
    if (t === "") return null;
  }
  let i = 0;
  let keys: string[] = [];
  if (tk[i] === "KEY") {
    if (i + 1 >= tk.length) return null;
    const names = parseNames(tk[i + 1]);
    if (names === null) return null;
    keys = names;
    i += 2;
  }
  if (tk[i] !== "SHOW" || i + 1 >= tk.length) return null;
  const items = parseItems(tk[i + 1]);
  if (items === null) return null;
  i += 2;
  const sorts: { idx: number; desc: boolean }[] = [];
  if (tk[i] === "SORT") {
    if (i + 1 >= tk.length) return null;
    for (const p of tk[i + 1].split(",")) {
      const m = SORT_RE.exec(p);
      if (m === null) return null;
      const k = Number(m[2]);
      if (k > items.length) return null;
      sorts.push({ idx: k - 1, desc: m[1] === "-" });
    }
    i += 2;
  }
  let top = Infinity;
  if (tk[i] === "TOP") {
    if (i + 1 >= tk.length) return null;
    const s = tk[i + 1];
    if (!TOP_RE.test(s)) return null;
    const v = Number(s);
    if (v > 1000000) return null;
    top = v;
    i += 2;
  }
  if (i !== tk.length) return null;
  return { keys, items, sorts, top };
}

// ---------- CSV parsing ----------

// Returns null on a CSV error. Empty records (nothing at all) are skipped.
function parseCsv(s: string): string[][] | null {
  const n = s.length;
  const records: string[][] = [];
  let pos = 0;
  while (pos < n) {
    if (s[pos] === "\n") {
      pos++;
      continue;
    }
    if (s[pos] === "\r" && pos + 1 < n && s[pos + 1] === "\n") {
      pos += 2;
      continue;
    }
    const fields: string[] = [];
    for (;;) {
      let field: string;
      if (pos < n && s[pos] === '"') {
        pos++;
        let buf = "";
        for (;;) {
          if (pos >= n) return null; // missing closing quote
          const ch = s[pos];
          if (ch === '"') {
            if (pos + 1 < n && s[pos + 1] === '"') {
              buf += '"';
              pos += 2;
              continue;
            }
            pos++;
            break;
          }
          buf += ch;
          pos++;
        }
        field = buf;
        if (pos < n) {
          const ch = s[pos];
          const crlf = ch === "\r" && pos + 1 < n && s[pos + 1] === "\n";
          if (!(ch === "," || ch === "\n" || crlf)) return null;
        }
      } else {
        const start = pos;
        while (pos < n) {
          const ch = s[pos];
          if (ch === "," || ch === "\n") break;
          if (ch === "\r" && pos + 1 < n && s[pos + 1] === "\n") break;
          pos++;
        }
        field = s.slice(start, pos);
      }
      fields.push(field);
      if (pos >= n) break;
      if (s[pos] === ",") {
        pos++;
        continue;
      }
      if (s[pos] === "\n") {
        pos++;
        break;
      }
      // Must be "\r\n" here (guaranteed by the field scanning above).
      pos += 2;
      break;
    }
    records.push(fields);
  }
  return records;
}

// ---------- comparison and formatting ----------

// Code point order.
function cmpCp(a: string, b: string): number {
  let i = 0;
  let j = 0;
  while (i < a.length && j < b.length) {
    const ca = a.codePointAt(i)!;
    const cb = b.codePointAt(j)!;
    if (ca !== cb) return ca < cb ? -1 : 1;
    i += ca > 0xffff ? 2 : 1;
    j += cb > 0xffff ? 2 : 1;
  }
  if (i < a.length) return 1;
  if (j < b.length) return -1;
  return 0;
}

// Compares two values for SORT. A missing value ("-") is last in both directions.
function cmpSort(a: Val, b: Val, desc: boolean): number {
  if (a.t === "miss") return b.t === "miss" ? 0 : 1;
  if (b.t === "miss") return -1;
  let c = 0;
  if (a.t === "num" && b.t === "num") {
    const l = a.p * b.q;
    const r = b.p * a.q;
    c = l < r ? -1 : l > r ? 1 : 0;
  } else if (a.t === "text" && b.t === "text") {
    c = cmpCp(a.s, b.s);
  }
  return desc ? -c : c;
}

// round(p/q * 10^4), half away from zero; q > 0.
function roundScaled(p: bigint, q: bigint): bigint {
  const neg = p < 0n;
  const ap = neg ? -p : p;
  const r = (2n * ap * 10000n + q) / (2n * q);
  return neg ? -r : r;
}

// r is in units of 1e-4; print without trailing zeros and without a dot if integral.
function fmtScaled(r: bigint): string {
  const neg = r < 0n;
  const a = neg ? -r : r;
  const ip = a / 10000n;
  const fp = a % 10000n;
  let s = ip.toString();
  if (fp !== 0n) {
    s += "." + fp.toString().padStart(4, "0").replace(/0+$/, "");
  }
  return (neg ? "-" : "") + s;
}

function fmtNum(p: bigint, q: bigint): string {
  return fmtScaled(roundScaled(p, q));
}

function isqrt(n: bigint): bigint {
  if (n < 2n) return n;
  const bits = n.toString(2).length;
  let x = 1n << BigInt(Math.ceil(bits / 2));
  let y = (x + n / x) / 2n;
  while (y < x) {
    x = y;
    y = (x + n / x) / 2n;
  }
  return x;
}

// A = n*sum(v^2) - (sum v)^2 and B = n*(n-1)*SCALE^2 give variance = A/B
// (values in units of 1/SCALE). Returns round(sqrt(variance)) in units of 1e-4,
// computed exactly: the largest k with (2k-1)^2 <= 4*A*SCALE/B, i.e. round-half-up of the root.
function devScaled(A: bigint, B: bigint): bigint {
  const q = (4n * A * SCALE) / B;
  let t = isqrt(q);
  if (t % 2n === 0n) t -= 1n;
  return (t + 1n) / 2n;
}

function sortBig(arr: bigint[]): bigint[] {
  return arr.slice().sort((a, b) => (a < b ? -1 : a > b ? 1 : 0));
}

// Escapes texts for output.
function esc(s: string): string {
  return s.replace(/[\\\n\r|]/g, (m: string) => {
    if (m === "\\") return "\\\\";
    if (m === "\n") return "\\n";
    if (m === "\r") return "\\r";
    return "\\|";
  });
}

// ---------- main ----------

function main(): void {
  const text = fs.readFileSync(0).toString("utf8");
  const nl = text.indexOf("\n");
  let reqLine = nl < 0 ? text : text.slice(0, nl);
  const csvText = nl < 0 ? "" : text.slice(nl + 1);
  if (reqLine.endsWith("\r")) reqLine = reqLine.slice(0, -1);

  const req = parseRequest(reqLine);
  if (req === null) {
    fail("REQUEST");
    return;
  }

  const records = parseCsv(csvText);
  if (records === null || records.length === 0) {
    fail("CSV");
    return;
  }

  const width = records[0].length;
  const hdr = records[0].map(trimSp);
  const colOf = (name: string): number => hdr.indexOf(name);

  const keyCols: number[] = [];
  for (const k of req.keys) {
    const c = colOf(k);
    if (c < 0) {
      fail("COLUMN");
      return;
    }
    keyCols.push(c);
  }

  const items: Item[] = [];
  for (const it of req.items) {
    if (it.t === "count") {
      items.push({ t: "count" });
      continue;
    }
    const c = colOf(it.name);
    if (c < 0) {
      fail("COLUMN");
      return;
    }
    if (it.t === "plain") {
      if (!keyCols.includes(c)) {
        fail("COLUMN");
        return;
      }
      items.push({ t: "key", col: c });
    } else {
      items.push({ t: "fn", fn: it.fn, col: c, n: it.n });
    }
  }

  const rows = records.slice(1);
  for (const r of rows) {
    if (r.length > width) {
      fail("FIELDS");
      return;
    }
    while (r.length < width) r.push("");
  }

  // Groups: lists of row indices, in order of first appearance.
  let groups: number[][];
  if (keyCols.length === 0) {
    const all: number[] = [];
    for (let i = 0; i < rows.length; i++) all.push(i);
    groups = [all];
  } else {
    const byKey = new Map<string, number[]>();
    groups = [];
    for (let i = 0; i < rows.length; i++) {
      const key = JSON.stringify(keyCols.map((c) => rows[i][c]));
      let g = byKey.get(key);
      if (g === undefined) {
        g = [];
        byKey.set(key, g);
        groups.push(g);
      }
      g.push(i);
    }
  }

  const numCache = new Map<number, (bigint | null)[]>();
  const numsOf = (c: number): (bigint | null)[] => {
    let arr = numCache.get(c);
    if (arr === undefined) {
      arr = rows.map((r) => parseNumber(r[c]));
      numCache.set(c, arr);
    }
    return arr;
  };

  const miss = (): Cell => ({ val: { t: "miss" }, out: "-" });
  const numCell = (p: bigint, q: bigint): Cell => ({
    val: { t: "num", p, q },
    out: fmtNum(p, q),
  });
  const textCell = (s: string): Cell => ({
    val: { t: "text", s },
    out: esc(s),
  });

  const cellOf = (item: Item, g: number[]): Cell => {
    if (item.t === "count") return numCell(BigInt(g.length), 1n);
    if (item.t === "key") return textCell(rows[g[0]][item.col]);
    const c = item.col;
    switch (item.fn) {
      case "filled": {
        let cnt = 0;
        for (const r of g) {
          if (rows[r][c] !== "") cnt++;
        }
        return numCell(BigInt(cnt), 1n);
      }
      case "uniq": {
        const seen = new Set<string>();
        for (const r of g) {
          const v = rows[r][c];
          if (v !== "") seen.add(v);
        }
        return numCell(BigInt(seen.size), 1n);
      }
      case "first": {
        for (const r of g) {
          const v = rows[r][c];
          if (v !== "") return textCell(v);
        }
        return miss();
      }
      case "last": {
        for (let k = g.length - 1; k >= 0; k--) {
          const v = rows[g[k]][c];
          if (v !== "") return textCell(v);
        }
        return miss();
      }
      default:
        break;
    }

    const nums = numsOf(c);
    const vals: bigint[] = [];
    for (const r of g) {
      const v = nums[r];
      if (v !== null) vals.push(v);
    }
    const n = vals.length;
    switch (item.fn) {
      case "sum": {
        if (n === 0) return miss();
        let t = 0n;
        for (const v of vals) t += v;
        return numCell(t, SCALE);
      }
      case "mean": {
        if (n === 0) return miss();
        let t = 0n;
        for (const v of vals) t += v;
        return numCell(t, BigInt(n) * SCALE);
      }
      case "min": {
        if (n === 0) return miss();
        let m = vals[0];
        for (const v of vals) if (v < m) m = v;
        return numCell(m, SCALE);
      }
      case "max": {
        if (n === 0) return miss();
        let m = vals[0];
        for (const v of vals) if (v > m) m = v;
        return numCell(m, SCALE);
      }
      case "median": {
        if (n === 0) return miss();
        const s = sortBig(vals);
        const mid = n >> 1;
        if (n % 2 === 1) return numCell(s[mid], SCALE);
        return numCell(s[mid - 1] + s[mid], 2n * SCALE);
      }
      case "p": {
        if (n === 0) return miss();
        const s = sortBig(vals);
        const r = Math.max(1, Math.floor((item.n * n + 99) / 100));
        return numCell(s[r - 1], SCALE);
      }
      case "dev": {
        if (n < 2) return miss();
        let t = 0n;
        let sq = 0n;
        for (const v of vals) {
          t += v;
          sq += v * v;
        }
        const bn = BigInt(n);
        const A = bn * sq - t * t;
        const B = bn * (bn - 1n) * SCALE * SCALE;
        return { val: { t: "num", p: A, q: B }, out: fmtScaled(devScaled(A, B)) };
      }
      default:
        return miss();
    }
  };

  interface GRow {
    idx: number;
    cells: Cell[];
  }
  const gs: GRow[] = groups.map((g, idx) => ({
    idx,
    cells: items.map((it) => cellOf(it, g)),
  }));

  const sorts = req.sorts;
  gs.sort((x, y) => {
    for (const s of sorts) {
      const c = cmpSort(x.cells[s.idx].val, y.cells[s.idx].val, s.desc);
      if (c !== 0) return c;
    }
    return x.idx - y.idx;
  });

  const limit = Math.min(req.top, gs.length);
  let out = "";
  for (let i = 0; i < limit; i++) {
    out += gs[i].cells.map((c) => c.out).join("|") + "\n";
  }
  process.stdout.write(out);
}

main();
