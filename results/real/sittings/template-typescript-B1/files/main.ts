import { readFileSync } from "node:fs";

// ============================================================================
// Errors
// ============================================================================

// Any template error makes the whole output "ERROR".
function fail(): never {
  throw new Error("ERROR");
}

// ============================================================================
// Data values
// ============================================================================

type Val =
  | { k: "s"; v: string } // text
  | { k: "n"; v: string } // whole number, kept as written
  | { k: "b"; v: boolean } // true / false
  | { k: "l"; items: (Val | undefined)[] } // list
  | { k: "o"; map: Map<string, Val> }; // object (members in insertion order)

const INDEX_RE = /^(0|[1-9][0-9]*)$/;
const NAME_RE = /^[\p{L}\p{Nd}_]+$/u;
const ZERO_NUM_RE = /^-?0+$/;
const NUMBER_RE = /^-?[0-9]+$/;
const DATA_LINE_RE = /^([\p{L}\p{Nd}_]+(?:\.[\p{L}\p{Nd}_]+)*) = ([\s\S]*)$/u;

function parseValue(text: string): Val | undefined {
  if (text.startsWith('"')) {
    let out = "";
    let j = 1;
    while (j < text.length) {
      const c = text[j];
      if (c === '"') return { k: "s", v: out };
      if (c === "\\" && j + 1 < text.length) {
        const d = text[j + 1];
        if (d === '"') {
          out += '"';
          j += 2;
          continue;
        }
        if (d === "\\") {
          out += "\\";
          j += 2;
          continue;
        }
        if (d === "n") {
          out += "\n";
          j += 2;
          continue;
        }
      }
      out += c;
      j++;
    }
    return undefined; // unterminated string
  }
  if (text === "true") return { k: "b", v: true };
  if (text === "false") return { k: "b", v: false };
  if (text === "[]") return { k: "l", items: [] };
  if (text === "{}") return { k: "o", map: new Map() };
  if (NUMBER_RE.test(text)) return { k: "n", v: text };
  return undefined;
}

let dataRoot: Val | undefined;

// A name that is a whole number in a path makes the thing before it a list.
function newContainer(nextSeg: string): Val {
  return INDEX_RE.test(nextSeg)
    ? { k: "l", items: [] }
    : { k: "o", map: new Map() };
}

function setPath(segs: string[], value: Val): void {
  let cur: Val = (dataRoot ??= newContainer(segs[0]));
  for (let i = 0; i < segs.length; i++) {
    const seg = segs[i];
    const last = i === segs.length - 1;
    if (cur.k === "l") {
      if (!INDEX_RE.test(seg)) return;
      const idx = Number(seg);
      if (last) {
        cur.items[idx] = value;
        return;
      }
      let child = cur.items[idx];
      if (child === undefined) {
        child = newContainer(segs[i + 1]);
        cur.items[idx] = child;
      }
      cur = child;
    } else if (cur.k === "o") {
      if (last) {
        cur.map.set(seg, value);
        return;
      }
      let child = cur.map.get(seg);
      if (child === undefined) {
        child = newContainer(segs[i + 1]);
        cur.map.set(seg, child);
      }
      cur = child;
    } else {
      return; // inconsistent data; cannot happen
    }
  }
}

function applyDataLine(line: string): void {
  const m = DATA_LINE_RE.exec(line);
  if (m === null) return;
  const value = parseValue(m[2].trimEnd());
  if (value === undefined) return;
  setPath(m[1].split("."), value);
}

// ============================================================================
// Input sections
// ============================================================================

interface RawSection {
  header: string;
  lines: string[];
}

function splitSections(input: string): RawSection[] {
  const lines = input.split("\n");
  if (lines.length > 0 && lines[lines.length - 1] === "") lines.pop();
  const sections: RawSection[] = [];
  let current: RawSection | undefined;
  for (const line of lines) {
    if (line.startsWith("=== ")) {
      current = { header: line.slice(4).trim(), lines: [] };
      sections.push(current);
    } else if (current !== undefined) {
      current.lines.push(line);
    }
  }
  return sections;
}

function contentOf(sec: RawSection): string {
  let s = "";
  for (const line of sec.lines) s += line + "\n";
  return s;
}

const partials = new Map<string, string>();

// ============================================================================
// Template parsing
// ============================================================================

type Kind = "sec" | "inv" | "each" | "if";

type Node =
  | { t: "text"; s: string }
  | { t: "var"; name: string; raw: boolean }
  | { t: "sec"; kind: Kind; name: string; body: Node[]; alt: Node[] | null }
  | { t: "partial"; name: string; indent: string };

type Tag =
  | { k: "var"; name: string; raw: boolean }
  | { k: "open"; kind: Kind; name: string; closeName: string; keyword: boolean }
  | { k: "close"; name: string }
  | { k: "else" }
  | { k: "comment" }
  | { k: "partial"; name: string }
  | { k: "delim"; open: string; close: string };

interface Block {
  kind: Kind;
  name: string;
  closeName: string;
  keyword: boolean; // "#each name" or "#if name" (these allow else)
  body: Node[];
  alt: Node[] | null;
}

function classify(content: string, triple: boolean): Tag {
  const t = content.trim();
  if (triple) {
    if (t === "") fail();
    return { k: "var", name: t, raw: true };
  }
  const sig = t.charAt(0);
  if (sig === "!") return { k: "comment" };
  if (sig === "=") {
    const rest = t.slice(1).trim();
    if (!rest.endsWith("=")) fail();
    const parts = rest.slice(0, -1).trim().split(/\s+/);
    if (parts.length !== 2) fail();
    for (const d of parts) {
      if (d.length < 1 || d.length > 3 || d.includes("=")) fail();
    }
    return { k: "delim", open: parts[0], close: parts[1] };
  }
  if (sig === "/" || sig === ">" || sig === "&") {
    const name = t.slice(1).trim();
    if (name === "") fail();
    if (sig === "/") return { k: "close", name };
    if (sig === ">") return { k: "partial", name };
    return { k: "var", name, raw: true };
  }
  if (sig === "#" || sig === "^") {
    const rest = t.slice(1).trim();
    if (rest === "") fail();
    if (sig === "^") {
      return { k: "open", kind: "inv", name: rest, closeName: rest, keyword: false };
    }
    const m = /^(each|if)\s+(\S[\s\S]*)$/.exec(rest);
    if (m !== null) {
      const kind: Kind = m[1] === "each" ? "each" : "if";
      return { k: "open", kind, name: m[2].trim(), closeName: m[1], keyword: true };
    }
    return { k: "open", kind: "sec", name: rest, closeName: rest, keyword: false };
  }
  if (t === "") fail();
  if (t === "else") return { k: "else" };
  return { k: "var", name: t, raw: false };
}

function parseTemplate(src: string): Node[] {
  const root: Node[] = [];
  const stack: Block[] = [];
  const curList = (): Node[] => {
    if (stack.length === 0) return root;
    const b = stack[stack.length - 1];
    return b.alt ?? b.body;
  };

  let buf = ""; // pending text, not yet added to the current list
  const flush = (): void => {
    if (buf.length > 0) {
      curList().push({ t: "text", s: buf });
      buf = "";
    }
  };

  let open = "{{";
  let close = "}}";
  let i = 0;
  for (;;) {
    const p = src.indexOf(open, i);
    if (p < 0) {
      buf += src.slice(i);
      break;
    }
    buf += src.slice(i, p);

    const triple = open === "{{" && close === "}}" && src.startsWith("{{{", p);
    const cStart = p + (triple ? 3 : open.length);
    const closer = triple ? "}}}" : close;
    const cEnd = src.indexOf(closer, cStart);
    if (cEnd < 0) fail(); // tag not closed
    const tagEnd = cEnd + closer.length;
    const tag = classify(src.slice(cStart, cEnd), triple);

    // Standalone: only spaces/tabs around the tag on its line(s).
    let standalone = false;
    let ls = p;
    let skipTo = tagEnd;
    if (tag.k !== "var") {
      let a = p - 1;
      while (a >= 0 && (src[a] === " " || src[a] === "\t")) a--;
      let b = tagEnd;
      while (b < src.length && (src[b] === " " || src[b] === "\t")) b++;
      if ((a < 0 || src[a] === "\n") && (b >= src.length || src[b] === "\n")) {
        standalone = true;
        ls = a + 1;
        skipTo = b < src.length ? b + 1 : src.length;
      }
    }
    if (standalone) {
      // Remove the indentation before the tag (it is part of the removed line).
      buf = buf.slice(0, buf.length - (p - ls));
    }
    i = standalone ? skipTo : tagEnd;

    switch (tag.k) {
      case "var":
        flush();
        curList().push({ t: "var", name: tag.name, raw: tag.raw });
        break;
      case "open":
        flush();
        stack.push({
          kind: tag.kind,
          name: tag.name,
          closeName: tag.closeName,
          keyword: tag.keyword,
          body: [],
          alt: null,
        });
        break;
      case "close": {
        flush();
        const b = stack.pop();
        if (b === undefined || b.closeName !== tag.name) fail();
        curList().push({ t: "sec", kind: b.kind, name: b.name, body: b.body, alt: b.alt });
        break;
      }
      case "else": {
        const b = stack[stack.length - 1];
        if (b === undefined || !b.keyword || b.alt !== null) fail();
        flush();
        b.alt = [];
        break;
      }
      case "comment":
        break;
      case "partial":
        flush();
        curList().push({
          t: "partial",
          name: tag.name,
          indent: standalone ? src.slice(ls, p) : "",
        });
        break;
      case "delim":
        open = tag.open;
        close = tag.close;
        break;
    }
  }
  if (stack.length > 0) fail(); // section not closed
  flush();
  return root;
}

// Puts `indent` before every line of `text` that has any characters.
function indentText(text: string, indent: string): string {
  if (indent === "") return text;
  let out = "";
  let pos = 0;
  while (pos < text.length) {
    const nl = text.indexOf("\n", pos);
    const end = nl < 0 ? text.length : nl;
    const line = text.slice(pos, end);
    out += (line.length > 0 ? indent + line : line) + (nl < 0 ? "" : "\n");
    pos = nl < 0 ? text.length : nl + 1;
  }
  return out;
}

const partCache = new Map<string, Node[]>();

// Parsed only when used, so errors in unused partials are not reported.
function getPartial(name: string, indent: string): Node[] {
  const key = indent + "\u0000" + name;
  let nodes = partCache.get(key);
  if (nodes === undefined) {
    nodes = parseTemplate(indentText(partials.get(name) ?? "", indent));
    partCache.set(key, nodes);
  }
  return nodes;
}

// ============================================================================
// Rendering
// ============================================================================

// A context frame. Frame 0 is the whole data.
interface Ctx {
  val: Val | undefined;
  listTurn: boolean; // turn of a list section or each over a list
  index: number;
  first: boolean;
  last: boolean;
  hasKey: boolean; // turn of an each (list or object)
  key: Val | undefined;
}

const MAX_PARTIAL_DEPTH = 200;

function plainCtx(val: Val | undefined): Ctx {
  return { val, listTurn: false, index: 0, first: false, last: false, hasKey: false, key: undefined };
}

function lookup(name: string, ctx: Ctx[]): Val | undefined {
  let s = name;
  let up = 0;
  while (s.startsWith("../")) {
    up++;
    s = s.slice(3);
  }
  const start = ctx.length - 1 - up;
  if (start < 0) return undefined;

  if (s === ".") return ctx[start].val;

  if (s.startsWith("@")) {
    const what = s.slice(1);
    if (what !== "index" && what !== "first" && what !== "last" && what !== "key") {
      return undefined;
    }
    for (let j = start; j >= 0; j--) {
      const f = ctx[j];
      if (what === "index" && f.listTurn) return { k: "n", v: String(f.index) };
      if (what === "first" && f.listTurn) return { k: "b", v: f.first };
      if (what === "last" && f.listTurn) return { k: "b", v: f.last };
      if (what === "key" && f.hasKey) return f.key;
    }
    return undefined;
  }

  const segs = s.split(".");
  if (!segs.every((x) => NAME_RE.test(x))) return undefined;
  for (let j = start; j >= 0; j--) {
    const v = ctx[j].val;
    if (v !== undefined && v.k === "o" && v.map.has(segs[0])) {
      let cur: Val | undefined = v.map.get(segs[0]);
      for (let q = 1; q < segs.length; q++) {
        if (cur === undefined || cur.k !== "o") return undefined;
        cur = cur.map.get(segs[q]);
      }
      return cur;
    }
  }
  return undefined;
}

function isEmpty(v: Val | undefined): boolean {
  if (v === undefined) return true;
  switch (v.k) {
    case "b":
      return !v.v;
    case "s":
      return v.v === "";
    case "n":
      return ZERO_NUM_RE.test(v.v);
    case "l":
      return v.items.length === 0;
    case "o":
      return false;
  }
}

function toText(v: Val | undefined): string {
  if (v === undefined) return "";
  if (v.k === "s" || v.k === "n") return v.v;
  if (v.k === "b") return v.v ? "true" : "false";
  if (v.k === "l") return v.items.map((x) => toText(x)).join(",");
  return "[object]";
}

const ESCAPES: Record<string, string> = {
  "&": "&amp;",
  "<": "&lt;",
  ">": "&gt;",
  '"': "&quot;",
  "'": "&#39;",
};

function escapeHtml(s: string): string {
  return s.replace(/[&<>"']/g, (c) => ESCAPES[c]);
}

function render(nodes: Node[], ctx: Ctx[], depth: number, out: string[]): void {
  for (const n of nodes) {
    if (n.t === "text") {
      out.push(n.s);
    } else if (n.t === "var") {
      const s = toText(lookup(n.name, ctx));
      out.push(n.raw ? s : escapeHtml(s));
    } else if (n.t === "partial") {
      if (depth + 1 > MAX_PARTIAL_DEPTH) fail();
      render(getPartial(n.name, n.indent), ctx, depth + 1, out);
    } else {
      renderSection(n, ctx, depth, out);
    }
  }
}

function renderSection(
  n: { kind: Kind; name: string; body: Node[]; alt: Node[] | null },
  ctx: Ctx[],
  depth: number,
  out: string[],
): void {
  const v = lookup(n.name, ctx);

  if (n.kind === "inv") {
    if (isEmpty(v)) render(n.body, ctx, depth, out);
    return;
  }

  if (n.kind === "if") {
    if (!isEmpty(v)) render(n.body, ctx, depth, out);
    else if (n.alt !== null) render(n.alt, ctx, depth, out);
    return;
  }

  if (n.kind === "each") {
    if (v !== undefined && v.k === "l" && v.items.length > 0) {
      const items = v.items;
      const len = items.length;
      for (let i = 0; i < len; i++) {
        ctx.push({
          val: items[i],
          listTurn: true,
          index: i,
          first: i === 0,
          last: i === len - 1,
          hasKey: true,
          key: { k: "n", v: String(i) },
        });
        render(n.body, ctx, depth, out);
        ctx.pop();
      }
    } else if (v !== undefined && v.k === "o" && v.map.size > 0) {
      for (const [key, mv] of v.map) {
        ctx.push({
          val: mv,
          listTurn: false,
          index: 0,
          first: false,
          last: false,
          hasKey: true,
          key: { k: "s", v: key },
        });
        render(n.body, ctx, depth, out);
        ctx.pop();
      }
    } else if (n.alt !== null) {
      render(n.alt, ctx, depth, out);
    }
    return;
  }

  // Plain section "#name".
  if (v === undefined || isEmpty(v)) return;
  if (v.k === "l") {
    const items = v.items;
    const len = items.length;
    for (let i = 0; i < len; i++) {
      ctx.push({
        val: items[i],
        listTurn: true,
        index: i,
        first: i === 0,
        last: i === len - 1,
        hasKey: false,
        key: undefined,
      });
      render(n.body, ctx, depth, out);
      ctx.pop();
    }
  } else {
    ctx.push(plainCtx(v));
    render(n.body, ctx, depth, out);
    ctx.pop();
  }
}

// ============================================================================
// Main
// ============================================================================

function readInput(): string {
  let text: string;
  try {
    text = readFileSync(0, "utf8");
  } catch {
    text = "";
  }
  return text.startsWith("﻿") ? text.slice(1) : text;
}

function main(): void {
  let output: string;
  try {
    let mainText = "";
    for (const sec of splitSections(readInput())) {
      if (sec.header === "data") {
        for (const line of sec.lines) {
          applyDataLine(line.endsWith("\r") ? line.slice(0, -1) : line);
        }
      } else if (sec.header === "main") {
        mainText = contentOf(sec);
      } else if (sec.header.startsWith("part ")) {
        partials.set(sec.header.slice(5).trim(), contentOf(sec));
      }
    }

    const root: Val = dataRoot ?? { k: "o", map: new Map() };
    const nodes = parseTemplate(mainText);
    const out: string[] = [];
    render(nodes, [plainCtx(root)], 0, out);
    output = out.join("");
  } catch {
    output = "ERROR\n";
  }
  process.stdout.write(output);
}

main();
