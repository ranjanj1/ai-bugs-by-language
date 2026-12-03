import { readFileSync } from "node:fs";

// ---------- pattern model ----------

type Tok =
  | { k: "star" }
  | { k: "any" }
  | { k: "lit"; cp: number }
  | { k: "cls"; neg: boolean; ranges: [number, number][] };

interface Part {
  glob: boolean; // a whole "**" part of an anchored pattern
  toks: Tok[];
}

interface Pattern {
  line: number;
  negated: boolean;
  folderOnly: boolean;
  anchored: boolean;
  hasGlob: boolean;
  parts: Part[];
}

interface Decision {
  ignored: boolean;
  line: number; // 0 when no pattern matched
}

function toCps(s: string): number[] {
  return Array.from(s, (ch) => ch.codePointAt(0) as number);
}

// Remove trailing spaces, except a space that has a backslash right before it.
function trimLine(s: string): string {
  let end = s.length;
  while (end > 0 && s[end - 1] === " " && !(end >= 2 && s[end - 2] === "\\")) {
    end--;
  }
  return s.slice(0, end);
}

// Turn one pattern piece (no slashes) into tokens. Returns null if the piece
// makes the whole pattern match nothing.
function tokenize(s: string): Tok[] | null {
  const cps = toCps(s);
  const n = cps.length;
  const toks: Tok[] = [];
  let i = 0;
  while (i < n) {
    const c = cps[i] as number;
    if (c === 0x5c) {
      // backslash: next character is ordinary
      if (i + 1 >= n) return null;
      toks.push({ k: "lit", cp: cps[i + 1] as number });
      i += 2;
    } else if (c === 0x2a) {
      // '*': several in a row mean one
      const last = toks[toks.length - 1];
      if (last === undefined || last.k !== "star") toks.push({ k: "star" });
      i += 1;
    } else if (c === 0x3f) {
      // '?'
      toks.push({ k: "any" });
      i += 1;
    } else if (c === 0x5b) {
      // '[' bracket expression
      let j = i + 1;
      let neg = false;
      if (j < n && (cps[j] === 0x21 || cps[j] === 0x5e)) {
        neg = true;
        j += 1;
      }
      const items: { cp: number; esc: boolean }[] = [];
      let first = true;
      let closed = false;
      while (j < n) {
        const d = cps[j] as number;
        if (d === 0x5d && !first) {
          closed = true;
          break;
        }
        if (d === 0x5c) {
          if (j + 1 >= n) return null;
          items.push({ cp: cps[j + 1] as number, esc: true });
          j += 2;
        } else {
          items.push({ cp: d, esc: false });
          j += 1;
        }
        first = false;
      }
      if (!closed) return null;
      const ranges: [number, number][] = [];
      let p = 0;
      while (p < items.length) {
        const a = items[p] as { cp: number; esc: boolean };
        const b = items[p + 1];
        const e = items[p + 2];
        if (b !== undefined && !b.esc && b.cp === 0x2d && e !== undefined) {
          ranges.push([a.cp, e.cp]);
          p += 3;
        } else {
          ranges.push([a.cp, a.cp]);
          p += 1;
        }
      }
      toks.push({ k: "cls", neg, ranges });
      i = j + 1;
    } else {
      toks.push({ k: "lit", cp: c });
      i += 1;
    }
  }
  return toks;
}

// Returns null if the line has no effect or matches nothing.
function parsePattern(line: number, raw: string): Pattern | null {
  let s = trimLine(raw);
  if (s.length === 0 || s[0] === "#") return null;
  let negated = false;
  if (s[0] === "!") {
    negated = true;
    s = s.slice(1);
  }
  let folderOnly = false;
  if (s.endsWith("/")) {
    folderOnly = true;
    s = s.slice(0, -1);
  }
  if (s.length === 0) return null;
  const anchored = s.includes("/");
  if (anchored && s[0] === "/") s = s.slice(1);
  if (s.length === 0) return null;

  const pieces = anchored ? s.split("/") : [s];
  const parts: Part[] = [];
  for (const piece of pieces) {
    if (anchored && piece === "**") {
      parts.push({ glob: true, toks: [] });
      continue;
    }
    const toks = tokenize(piece);
    if (toks === null) return null;
    parts.push({ glob: false, toks });
  }
  return {
    line,
    negated,
    folderOnly,
    anchored,
    hasGlob: parts.some((p) => p.glob),
    parts,
  };
}

// ---------- matching ----------

function tokMatch(t: Tok, c: number): boolean {
  switch (t.k) {
    case "any":
      return true;
    case "lit":
      return t.cp === c;
    case "cls": {
      let inside = false;
      for (const [lo, hi] of t.ranges) {
        if (lo <= c && c <= hi) {
          inside = true;
          break;
        }
      }
      return inside !== t.neg;
    }
    case "star":
      return false;
  }
}

// Match one path part (code points) against a token list with '*' wildcards.
function globMatch(toks: Tok[], s: number[]): boolean {
  const tn = toks.length;
  const sn = s.length;
  let ti = 0;
  let si = 0;
  let starTi = -1;
  let starSi = 0;
  while (si < sn) {
    const t = ti < tn ? toks[ti] : undefined;
    if (t !== undefined && t.k === "star") {
      starTi = ti;
      starSi = si;
      ti += 1;
    } else if (t !== undefined && tokMatch(t, s[si] as number)) {
      ti += 1;
      si += 1;
    } else if (starTi >= 0) {
      starSi += 1;
      si = starSi;
      ti = starTi + 1;
    } else {
      return false;
    }
  }
  while (ti < tn && (toks[ti] as Tok).k === "star") ti += 1;
  return ti === tn;
}

// Whole-path match of an anchored pattern, where "**" parts match whole parts.
function matchAnchored(parts: Part[], P: number[][]): boolean {
  const m = parts.length;
  const n = P.length;
  // next[k] = pattern parts from qi+1 can match path parts from k to the end
  let next = new Uint8Array(n + 1);
  next[n] = 1;
  for (let qi = m - 1; qi >= 0; qi--) {
    const part = parts[qi] as Part;
    const cur = new Uint8Array(n + 1);
    if (part.glob) {
      if (qi === m - 1) {
        // last part: one or more whole parts
        for (let k = 0; k < n; k++) cur[k] = 1;
      } else {
        // zero or more whole parts
        cur[n] = next[n] as number;
        for (let k = n - 1; k >= 0; k--) {
          cur[k] = next[k] === 1 || cur[k + 1] === 1 ? 1 : 0;
        }
      }
    } else {
      for (let k = 0; k < n; k++) {
        cur[k] = next[k + 1] === 1 && globMatch(part.toks, P[k] as number[]) ? 1 : 0;
      }
    }
    next = cur;
  }
  return next[0] === 1;
}

// P holds the code points of each path part; isDir says whether the path is a folder.
function matchPattern(pat: Pattern, P: number[][], isDir: boolean): boolean {
  if (pat.folderOnly && !isDir) return false;
  if (!pat.anchored) {
    const last = P[P.length - 1] as number[];
    return globMatch((pat.parts[0] as Part).toks, last);
  }
  if (!pat.hasGlob && pat.parts.length !== P.length) return false;
  return matchAnchored(pat.parts, P);
}

// The last matching pattern decides.
function decide(pats: Pattern[], P: number[][], isDir: boolean): Decision {
  for (let idx = pats.length - 1; idx >= 0; idx--) {
    const pat = pats[idx] as Pattern;
    if (matchPattern(pat, P, isDir)) {
      return { ignored: !pat.negated, line: pat.line };
    }
  }
  return { ignored: false, line: 0 };
}

// ---------- main ----------

function main(): void {
  let text = readFileSync(0, "utf8");
  if (text.charCodeAt(0) === 0xfeff) text = text.slice(1);
  const lines = text.split("\n").map((l) => (l.endsWith("\r") ? l.slice(0, -1) : l));

  const firstLine = lines.length > 0 ? (lines[0] as string) : "";
  const parsedN = parseInt(firstLine.trim(), 10);
  const N = Number.isNaN(parsedN) ? 0 : parsedN;

  const pats: Pattern[] = [];
  for (let i = 1; i <= N && i < lines.length; i++) {
    const pat = parsePattern(i, lines[i] as string);
    if (pat !== null) pats.push(pat);
  }

  const out: string[] = [];
  // decision of a folder path (always evaluated as a folder), keyed by its path
  const cache = new Map<string, Decision>();

  for (let i = N + 1; i < lines.length; i++) {
    const raw = lines[i] as string;
    if (raw.length === 0) continue;
    const isDir = raw.endsWith("/");
    const body = isDir ? raw.slice(0, -1) : raw;
    const segs = body.split("/");
    const P = segs.map(toCps);

    // Containing folders, outermost first.
    let res: Decision | null = null;
    let key = "";
    for (let j = 1; j < segs.length; j++) {
      key = j === 1 ? (segs[0] as string) : key + "/" + (segs[j - 1] as string);
      let d = cache.get(key);
      if (d === undefined) {
        d = decide(pats, P.slice(0, j), true);
        cache.set(key, d);
      }
      if (d.ignored) {
        res = d;
        break;
      }
    }
    if (res === null) res = decide(pats, P, isDir);
    out.push((res.ignored ? "I " : "K ") + String(res.line));
  }

  if (out.length > 0) process.stdout.write(out.join("\n") + "\n");
}

main();
