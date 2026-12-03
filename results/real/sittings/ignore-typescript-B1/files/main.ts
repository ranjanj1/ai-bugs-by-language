import * as fs from "node:fs";

// ---------- glob tokens ----------

interface Tok {
  star: boolean; // matches any number of characters (within a part)
  neg: boolean; // class is negated
  ranges: Array<[number, number]>; // inclusive code point ranges (class members)
}

interface PPart {
  star2: boolean; // exactly "**" in an anchored pattern
  toks: Tok[];
}

interface Pattern {
  line: number;
  neg: boolean;
  folderOnly: boolean;
  anchored: boolean;
  hasStar2: boolean;
  minParts: number; // number of parts that are not "**"
  parts: PPart[];
}

interface Decision {
  ignored: boolean;
  num: number;
}

function cpOf(ch: string): number {
  return ch.codePointAt(0) as number;
}

// Spaces at the end are dropped, except a space that has a backslash right before it.
function trimTrailingSpaces(s: string): string {
  let end = s.length;
  while (end > 0 && s[end - 1] === " " && !(end >= 2 && s[end - 2] === "\\")) {
    end--;
  }
  return s.slice(0, end);
}

// Parses a bracket expression starting at c[start] === "[".
// Returns null if there is no closing "]" (the whole pattern then matches nothing).
function parseBracket(c: string[], start: number): { tok: Tok; next: number } | null {
  let j = start + 1;
  let neg = false;
  if (j < c.length && (c[j] === "!" || c[j] === "^")) {
    neg = true;
    j++;
  }
  const ranges: Array<[number, number]> = [];
  let first = true;
  for (;;) {
    if (j >= c.length) return null;
    if (c[j] === "]" && !first) {
      j++;
      break;
    }
    first = false;
    let lo: number;
    if (c[j] === "\\") {
      if (j + 1 >= c.length) return null;
      lo = cpOf(c[j + 1]);
      j += 2;
    } else {
      lo = cpOf(c[j]);
      j += 1;
    }
    if (j + 1 < c.length && c[j] === "-" && c[j + 1] !== "]") {
      j += 1; // skip the "-"
      let hi: number;
      if (c[j] === "\\") {
        if (j + 1 >= c.length) return null;
        hi = cpOf(c[j + 1]);
        j += 2;
      } else {
        hi = cpOf(c[j]);
        j += 1;
      }
      if (lo <= hi) ranges.push([lo, hi]); // backwards range contains nothing
    } else {
      ranges.push([lo, lo]);
    }
  }
  return { tok: { star: false, neg, ranges }, next: j };
}

// Compiles one part (no slashes) of a pattern. Returns null if the part is invalid.
function compileGlob(part: string): Tok[] | null {
  const c = Array.from(part);
  const toks: Tok[] = [];
  let i = 0;
  while (i < c.length) {
    const ch = c[i];
    if (ch === "*") {
      while (i < c.length && c[i] === "*") i++;
      toks.push({ star: true, neg: false, ranges: [] });
    } else if (ch === "?") {
      toks.push({ star: false, neg: true, ranges: [] }); // negated empty class = any character
      i++;
    } else if (ch === "[") {
      const r = parseBracket(c, i);
      if (r === null) return null;
      toks.push(r.tok);
      i = r.next;
    } else if (ch === "\\") {
      if (i + 1 >= c.length) return null; // unused trailing backslash
      const cp = cpOf(c[i + 1]);
      toks.push({ star: false, neg: false, ranges: [[cp, cp]] });
      i += 2;
    } else {
      const cp = cpOf(ch);
      toks.push({ star: false, neg: false, ranges: [[cp, cp]] });
      i++;
    }
  }
  return toks;
}

function matchTok(t: Tok, cp: number): boolean {
  let inside = false;
  for (const [lo, hi] of t.ranges) {
    if (cp >= lo && cp <= hi) {
      inside = true;
      break;
    }
  }
  return t.neg ? !inside : inside;
}

// Matches one part (as code points) against a list of star / single-character tokens.
function globMatch(toks: Tok[], text: number[]): boolean {
  const m = toks.length;
  const n = text.length;
  let i = 0;
  let j = 0;
  let starI = -1;
  let starJ = 0;
  while (j < n) {
    if (i < m && toks[i].star) {
      starI = i;
      starJ = j;
      i++;
    } else if (i < m && matchTok(toks[i], text[j])) {
      i++;
      j++;
    } else if (starI >= 0) {
      i = starI + 1;
      starJ++;
      j = starJ;
    } else {
      return false;
    }
  }
  while (i < m && toks[i].star) i++;
  return i === m;
}

// Compiles a whole pattern (after the "!" was seen). Returns null if it can never match.
function compilePattern(raw: string, lineNo: number): Pattern | null {
  let body = trimTrailingSpaces(raw);
  if (body === "") return null;
  if (body.startsWith("#")) return null;

  let neg = false;
  if (body.startsWith("!")) {
    neg = true;
    body = body.slice(1);
  }

  let folderOnly = false;
  if (body.endsWith("/")) {
    folderOnly = true;
    body = body.slice(0, -1);
  }
  if (body === "") return null;

  const anchored = body.includes("/");
  if (anchored && body.startsWith("/")) body = body.slice(1);
  if (body === "") return null;

  const parts: PPart[] = [];
  let hasStar2 = false;
  let minParts = 0;
  for (const seg of body.split("/")) {
    if (anchored && seg === "**") {
      parts.push({ star2: true, toks: [] });
      hasStar2 = true;
      continue;
    }
    const toks = compileGlob(seg);
    if (toks === null) return null;
    parts.push({ star2: false, toks });
    minParts++;
  }
  return { line: lineNo, neg, folderOnly, anchored, hasStar2, minParts, parts };
}

// Anchored match: pattern parts must match the whole list of path parts.
function anchoredMatch(parts: PPart[], path: number[][]): boolean {
  const m = parts.length;
  const n = path.length;
  // next[j]: can parts[i+1..] match path[j..]
  let next: boolean[] = new Array<boolean>(n + 1).fill(false);
  next[n] = true; // i == m: nothing left in the pattern
  for (let i = m - 1; i >= 0; i--) {
    const cur: boolean[] = new Array<boolean>(n + 1).fill(false);
    const p = parts[i];
    if (p.star2) {
      if (i === m - 1) {
        // last part: one or more whole parts
        for (let j = 0; j < n; j++) cur[j] = true;
      } else {
        // zero or more whole parts
        cur[n] = next[n];
        for (let j = n - 1; j >= 0; j--) cur[j] = next[j] || cur[j + 1];
      }
    } else {
      cur[n] = false;
      for (let j = n - 1; j >= 0; j--) cur[j] = next[j + 1] && globMatch(p.toks, path[j]);
    }
    next = cur;
  }
  return next[0];
}

// cps: the parts of the path as code points; the last part is the name.
function matchPattern(p: Pattern, cps: number[][]): boolean {
  if (p.anchored) {
    const n = cps.length;
    if (!p.hasStar2) {
      if (p.parts.length !== n) return false;
    } else if (p.minParts > n) {
      return false;
    }
    // Cheap rejections on the first and last parts before the full check.
    const first = p.parts[0];
    if (!first.star2 && !globMatch(first.toks, cps[0])) return false;
    const last = p.parts[p.parts.length - 1];
    if (!last.star2 && !globMatch(last.toks, cps[n - 1])) return false;
    return anchoredMatch(p.parts, cps);
  }
  return globMatch(p.parts[0].toks, cps[cps.length - 1]);
}

// Last matching pattern decides.
function decide(pats: Pattern[], cps: number[][], isFolder: boolean): Decision {
  let best: Pattern | null = null;
  for (const p of pats) {
    if (p.folderOnly && !isFolder) continue;
    if (matchPattern(p, cps)) best = p;
  }
  if (best === null) return { ignored: false, num: 0 };
  return { ignored: !best.neg, num: best.line };
}

function main(): void {
  const data = fs.readFileSync(0, "utf8");
  const lines = data.split("\n").map((l) => (l.endsWith("\r") ? l.slice(0, -1) : l));

  const n = parseInt((lines[0] ?? "0").trim(), 10) || 0;

  const pats: Pattern[] = [];
  for (let k = 0; k < n; k++) {
    const p = compilePattern(lines[k + 1] ?? "", k + 1);
    if (p !== null) pats.push(p);
  }

  const folderCache = new Map<string, Decision>();
  const out: string[] = [];

  for (let idx = n + 1; idx < lines.length; idx++) {
    const line = lines[idx];
    if (line === "") continue;

    const isFolder = line.endsWith("/");
    const body = isFolder ? line.slice(0, -1) : line;
    const parts = body.split("/");
    const cps = parts.map((p) => Array.from(p, cpOf));

    let result: string | null = null;

    // Ancestor folders, outermost first.
    for (let k = 1; k < parts.length; k++) {
      const key = parts.slice(0, k).join("/");
      let d = folderCache.get(key);
      if (d === undefined) {
        d = decide(pats, cps.slice(0, k), true);
        folderCache.set(key, d);
      }
      if (d.ignored) {
        result = `I ${d.num}`;
        break;
      }
    }

    if (result === null) {
      const d = decide(pats, cps, isFolder);
      result = `${d.ignored ? "I" : "K"} ${d.num}`;
    }
    out.push(result);
  }

  process.stdout.write(out.map((s) => s + "\n").join(""));
}

main();
