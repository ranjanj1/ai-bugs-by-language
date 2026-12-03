// Fixed-width text layout.
// Reads UTF-8 text from stdin, writes the laid-out text to stdout.

type Align = "left" | "right" | "center" | "justify";

const SHY = 0x00ad; // soft hyphen

// A word (non-space run) prepared for layout.
interface Word {
  cps: number[]; // code points
  cum: number[]; // cum[i] = total width of cps[0..i)
  shy: number[]; // indices of soft hyphens, ascending
  lastPos: number; // index of last code point with width > 0, or -1
}

function charWidth(c: number): number {
  if (
    (c >= 0x0300 && c <= 0x036f) ||
    c === 0x200b ||
    c === 0x200d ||
    (c >= 0xfe00 && c <= 0xfe0f) ||
    c === 0x00ad
  ) {
    return 0;
  }
  if (
    (c >= 0x1100 && c <= 0x115f) ||
    (c >= 0x2e80 && c <= 0x303e) ||
    (c >= 0x3041 && c <= 0x33ff) ||
    (c >= 0x3400 && c <= 0x4dbf) ||
    (c >= 0x4e00 && c <= 0x9fff) ||
    (c >= 0xac00 && c <= 0xd7a3) ||
    (c >= 0xff00 && c <= 0xff60) ||
    (c >= 0x1f300 && c <= 0x1f64f)
  ) {
    return 2;
  }
  return 1;
}

// Number of elements of a sorted (non-decreasing) array that are <= x.
function countLE(arr: readonly number[], x: number): number {
  let lo = 0;
  let hi = arr.length;
  while (lo < hi) {
    const mid = (lo + hi) >> 1;
    if (arr[mid] <= x) {
      lo = mid + 1;
    } else {
      hi = mid;
    }
  }
  return lo;
}

function makeWord(tok: string): Word {
  const cps: number[] = [];
  for (const ch of tok) {
    cps.push(ch.codePointAt(0) as number);
  }
  const n = cps.length;
  const cum: number[] = new Array<number>(n + 1);
  cum[0] = 0;
  const shy: number[] = [];
  let lastPos = -1;
  for (let i = 0; i < n; i++) {
    const c = cps[i];
    const w = charWidth(c);
    cum[i + 1] = cum[i] + w;
    if (c === SHY) shy.push(i);
    if (w > 0) lastPos = i;
  }
  return { cps, cum, shy, lastPos };
}

// Text of code points [from, to) with soft hyphens removed.
function partText(w: Word, from: number, to: number): string {
  let s = "";
  for (let i = from; i < to; i++) {
    const c = w.cps[i];
    if (c !== SHY) s += String.fromCodePoint(c);
  }
  return s;
}

// Rule 1: index of the last soft hyphen k (>= start) such that the part
// [start, k) has width > 0, the part (k, end) has width > 0, and the prefix
// width is <= limit. Returns -1 if there is none.
function findSplit(w: Word, start: number, limit: number): number {
  if (limit < 1) return -1;
  const T = w.cum[start] + limit;
  // Largest code point index i with cum[i] <= T.
  const i = countLE(w.cum, T) - 1;
  // Suffix after k must contain a positive-width character: k < lastPos.
  const X = Math.min(i, w.lastPos - 1);
  const j = countLE(w.shy, X) - 1;
  if (j < 0) return -1;
  const p = w.shy[j];
  if (p < start) return -1;
  if (w.cum[p] <= w.cum[start]) return -1; // prefix width must be > 0
  return p;
}

// Rule 3: end index (exclusive) of the characters taken from start.
// At least one character is taken; zero-width characters that follow are
// taken too (greedy fit already includes them).
function takeCount(w: Word, start: number, room: number): number {
  const n = w.cps.length;
  const i = countLE(w.cum, w.cum[start] + room) - 1;
  return Math.min(n, Math.max(i, start + 1));
}

function layoutParagraph(
  tokens: string[],
  width: number,
  indA: number,
  indB: number,
  align: Align,
  out: string[],
): void {
  let parts: string[] = []; // words on the current line (printed form)
  let lineW = 0; // width of the current line's text (words and single spaces)
  let lineIdx = 0; // index of the current line within the paragraph

  const finish = (last: boolean): void => {
    const indent = lineIdx === 0 ? indA : indB;
    const room = width - indent;
    const free = Math.max(0, room - lineW);
    const n = parts.length;
    let body = "";
    let pad = 0;
    if (align === "justify" && !last && n > 1) {
      const gaps = n - 1;
      const base = Math.floor(free / gaps);
      const extra = free % gaps;
      for (let g = 0; g < n; g++) {
        body += parts[g];
        if (g < gaps) {
          let gw = 1 + base;
          if (lineIdx % 2 === 0) {
            // first, third, ... line: extra goes to the leftmost gaps
            if (g < extra) gw++;
          } else {
            // second, fourth, ... line: extra goes to the rightmost gaps
            if (g >= gaps - extra) gw++;
          }
          body += " ".repeat(gw);
        }
      }
    } else {
      body = parts.join(" ");
      if (align === "right") {
        pad = free;
      } else if (align === "center") {
        pad = Math.floor(free / 2);
      }
    }
    out.push(" ".repeat(indent + pad) + body + "\n");
    parts = [];
    lineW = 0;
    lineIdx++;
  };

  for (const tok of tokens) {
    const w = makeWord(tok);
    const L = w.cps.length;
    let start = 0;
    while (start < L) {
      const room = width - (lineIdx === 0 ? indA : indB);
      const spaceW = parts.length > 0 ? lineW + 1 : 0;
      const pendW = w.cum[L] - w.cum[start];

      // The rest of the word fits on this line.
      if (spaceW + pendW <= room) {
        parts.push(partText(w, start, L));
        lineW = spaceW + pendW;
        start = L;
        break;
      }

      // Rule 1: split at a soft hyphen.
      const k = findSplit(w, start, room - spaceW - 1);
      if (k >= 0) {
        const pw = w.cum[k] - w.cum[start];
        parts.push(partText(w, start, k) + "-");
        lineW = spaceW + pw + 1;
        finish(false);
        start = k + 1;
        continue;
      }

      // Rule 2: end the line and retry the word on the next line.
      if (parts.length > 0) {
        finish(false);
        continue;
      }

      // Rule 3: the word alone is too wide; take as many characters as fit.
      const e = takeCount(w, start, room);
      parts.push(partText(w, start, e));
      lineW = w.cum[e] - w.cum[start];
      finish(false);
      start = e;
    }
  }

  if (parts.length > 0) finish(true);
}

// A line inside a .pre block: tabs expanded to multiples of 8 columns, then
// cut so the total width is not more than the width.
function preLine(line: string, width: number): string {
  let res = "";
  let col = 0;
  outer: for (const ch of line) {
    if (ch === "\t") {
      const n = 8 - (col % 8);
      for (let i = 0; i < n; i++) {
        if (col + 1 > width) break outer;
        res += " ";
        col += 1;
      }
    } else {
      const c = ch.codePointAt(0) as number;
      const w = charWidth(c);
      if (col + w > width) break outer;
      res += ch;
      col += w;
    }
  }
  return res;
}

function run(input: string): string {
  const lines = input.split("\n");
  if (lines.length > 0 && lines[lines.length - 1] === "") lines.pop();

  const out: string[] = [];
  let width = 40;
  let indA = 0;
  let indB = 0;
  let align: Align = "left";
  let tokens: string[] = [];
  let inPre = false;
  let lastBlank = false;

  const flush = (): void => {
    if (tokens.length > 0) {
      layoutParagraph(tokens, width, indA, indB, align, out);
      tokens = [];
    }
  };

  for (const line of lines) {
    if (inPre) {
      if (line === ".end") {
        inPre = false;
      } else {
        out.push(preLine(line, width) + "\n");
      }
      lastBlank = false;
      continue;
    }

    if (/^[ \t]*$/.test(line)) {
      flush();
      if (!lastBlank) out.push("\n");
      lastBlank = true;
      continue;
    }
    lastBlank = false;

    if (line.startsWith(".")) {
      flush();
      const toks = line.split(/[ \t]+/).filter((t) => t.length > 0);
      const cmd = toks[0];
      let ok = false;
      if (cmd === ".width" && toks.length === 2 && /^[0-9]+$/.test(toks[1])) {
        width = Number(toks[1]);
        ok = true;
      } else if (
        cmd === ".indent" &&
        toks.length === 3 &&
        /^[0-9]+$/.test(toks[1]) &&
        /^[0-9]+$/.test(toks[2])
      ) {
        indA = Number(toks[1]);
        indB = Number(toks[2]);
        ok = true;
      } else if (
        cmd === ".align" &&
        toks.length === 2 &&
        ["left", "right", "center", "justify"].includes(toks[1])
      ) {
        align = toks[1] as Align;
        ok = true;
      } else if (cmd === ".pre" && toks.length === 1) {
        inPre = true;
        ok = true;
      } else if (cmd === ".break" && toks.length === 1) {
        ok = true;
      }
      if (!ok) out.push("? " + line + "\n");
      continue;
    }

    for (const t of line.split(/[ \t]+/)) {
      if (t.length > 0) tokens.push(t);
    }
  }
  flush();
  return out.join("");
}

const chunks: Buffer[] = [];
process.stdin.on("data", (chunk: Buffer) => {
  chunks.push(chunk);
});
process.stdin.on("end", () => {
  process.stdout.write(run(Buffer.concat(chunks).toString("utf8")));
});
