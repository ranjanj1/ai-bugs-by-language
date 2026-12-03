import * as fs from "node:fs";

// ---------------------------------------------------------------------------
// Data model
// ---------------------------------------------------------------------------

type Value =
  | { t: "str"; s: string }
  | { t: "num"; raw: string }
  | { t: "bool"; b: boolean }
  | { t: "list"; items: Value[] }
  | { t: "obj"; m: Map<string, Value> };

class TemplateError extends Error {}

function fail(): never {
  throw new TemplateError("ERROR");
}

const MAX_PARTIAL_DEPTH = 200;

function isIndexName(s: string): boolean {
  return /^(0|[1-9][0-9]*)$/.test(s);
}

function num(raw: string): Value {
  return { t: "num", raw };
}

function bool(b: boolean): Value {
  return { t: "bool", b };
}

function unescapeText(s: string): string {
  let out = "";
  for (let i = 0; i < s.length; i++) {
    const c = s[i];
    if (c === "\\" && i + 1 < s.length) {
      const d = s[i + 1];
      if (d === '"' || d === "\\") {
        out += d;
        i++;
        continue;
      }
      if (d === "n") {
        out += "\n";
        i++;
        continue;
      }
    }
    out += c;
  }
  return out;
}

function parseValue(v: string): Value {
  if (v.startsWith('"')) {
    const inner = v.length >= 2 && v.endsWith('"') ? v.slice(1, -1) : v.slice(1);
    return { t: "str", s: unescapeText(inner) };
  }
  if (v === "true") return bool(true);
  if (v === "false") return bool(false);
  if (v === "[]") return { t: "list", items: [] };
  if (v === "{}") return { t: "obj", m: new Map<string, Value>() };
  if (/^[+-]?[0-9]+$/.test(v)) return num(v);
  return { t: "str", s: v };
}

function getChild(c: Value, key: string): Value | undefined {
  if (c.t === "obj") return c.m.get(key);
  if (c.t === "list" && isIndexName(key)) return c.items[Number(key)];
  return undefined;
}

function putChild(c: Value, key: string, v: Value): void {
  if (c.t === "obj") {
    c.m.set(key, v);
  } else if (c.t === "list" && isIndexName(key)) {
    c.items[Number(key)] = v;
  }
}

// A numeric name makes the thing before it a list (decided when that thing is created).
function setPath(root: Value, path: string[], value: Value): void {
  let cur: Value = root;
  for (let i = 0; i < path.length; i++) {
    if (cur.t !== "obj" && cur.t !== "list") return;
    const key = path[i];
    if (i === path.length - 1) {
      putChild(cur, key, value);
      return;
    }
    let child: Value | undefined = getChild(cur, key);
    if (child === undefined) {
      const made: Value = isIndexName(path[i + 1])
        ? { t: "list", items: [] }
        : { t: "obj", m: new Map<string, Value>() };
      putChild(cur, key, made);
      child = made;
    }
    cur = child;
  }
}

// ---------------------------------------------------------------------------
// Template model and parser
// ---------------------------------------------------------------------------

interface Ref {
  up: number;
  path: string[];
  special: string | null;
}

function parseRef(text: string): Ref {
  let s = text.trim();
  let up = 0;
  while (s.startsWith("../")) {
    up++;
    s = s.slice(3);
  }
  if (s === ".") return { up, path: [], special: null };
  if (s.startsWith("@")) return { up, path: [], special: s };
  if (s === "") fail();
  const parts = s.split(".");
  for (const p of parts) {
    if (p === "") fail();
  }
  return { up, path: parts, special: null };
}

type TNode =
  | { k: "text"; s: string }
  | { k: "var"; ref: Ref; esc: boolean }
  | { k: "sec"; ref: Ref; inv: boolean; body: TNode[] }
  | { k: "each"; ref: Ref; body: TNode[]; elseBody: TNode[] | null }
  | { k: "if"; ref: Ref; body: TNode[]; elseBody: TNode[] | null }
  | { k: "partial"; name: string; indent: string };

type Tok =
  | { t: "var"; name: string; esc: boolean }
  | { t: "sec"; kind: "sec" | "inv" | "each" | "if"; name: string; key: string }
  | { t: "close"; key: string }
  | { t: "else" }
  | { t: "partial"; name: string }
  | { t: "comment" }
  | { t: "delim"; open: string; close: string };

interface TagInfo {
  a: number; // index of the opening delimiter
  b: number; // index just after the closing delimiter
  tok: Tok;
  standalone: boolean;
  lineStart: number; // start of the removed range (when standalone)
  removeEnd: number; // end of the removed range (when standalone)
  indent: string; // spaces/tabs before the tag (when standalone)
}

const BLANK_RE = /^[ \t]*$/;

function classifyTag(content: string): Tok {
  const t = content.trim();
  if (t === "") fail();
  const sign = t[0];
  const rest = t.slice(1).trim();
  if (sign === "!") return { t: "comment" };
  if (sign === "=") {
    if (t.length < 2 || !t.endsWith("=")) fail();
    const parts = t.slice(1, -1).trim().split(/\s+/);
    if (parts.length !== 2) fail();
    for (const p of parts) {
      if (p.length < 1 || p.length > 3 || p.includes("=")) fail();
    }
    return { t: "delim", open: parts[0], close: parts[1] };
  }
  if (sign === "#") {
    if (rest === "") fail();
    if (/^each\s/.test(rest)) {
      return { t: "sec", kind: "each", name: rest.slice(4).trim(), key: "each" };
    }
    if (/^if\s/.test(rest)) {
      return { t: "sec", kind: "if", name: rest.slice(2).trim(), key: "if" };
    }
    return { t: "sec", kind: "sec", name: rest, key: rest };
  }
  if (sign === "^") {
    if (rest === "") fail();
    return { t: "sec", kind: "inv", name: rest, key: rest };
  }
  if (sign === "/") {
    if (rest === "") fail();
    return { t: "close", key: rest };
  }
  if (sign === ">") {
    if (rest === "") fail();
    return { t: "partial", name: rest };
  }
  if (sign === "&") {
    if (rest === "") fail();
    return { t: "var", name: rest, esc: false };
  }
  if (t === "else") return { t: "else" };
  return { t: "var", name: t, esc: true };
}

// Lexes the template text, tracking delimiter changes in order.
function scanTags(text: string): TagInfo[] {
  const tags: TagInfo[] = [];
  let open = "{{";
  let close = "}}";
  let pos = 0;
  for (;;) {
    const a = text.indexOf(open, pos);
    if (a < 0) break;
    let tok: Tok;
    let b: number;
    if (open === "{{" && close === "}}" && text[a + 2] === "{") {
      // triple-brace: unescaped variable
      const ce = text.indexOf("}}}", a + 3);
      if (ce < 0) fail();
      const name = text.slice(a + 3, ce).trim();
      if (name === "") fail();
      tok = { t: "var", name, esc: false };
      b = ce + 3;
    } else {
      const cs = a + open.length;
      const ce = text.indexOf(close, cs);
      if (ce < 0) fail();
      tok = classifyTag(text.slice(cs, ce));
      b = ce + close.length;
      if (tok.t === "delim") {
        open = tok.open;
        close = tok.close;
      }
    }

    let standalone = false;
    let lineStart = a;
    let removeEnd = b;
    let indent = "";
    if (tok.t !== "var") {
      const ls = a === 0 ? 0 : text.lastIndexOf("\n", a - 1) + 1;
      const before = text.slice(ls, a);
      let le = text.indexOf("\n", b);
      if (le < 0) le = text.length;
      const after = text.slice(b, le);
      if (BLANK_RE.test(before) && BLANK_RE.test(after)) {
        standalone = true;
        lineStart = ls;
        removeEnd = le < text.length ? le + 1 : text.length;
        indent = before;
      }
    }
    tags.push({ a, b, tok, standalone, lineStart, removeEnd, indent });
    pos = b;
  }
  return tags;
}

interface OpenSec {
  kind: "sec" | "inv" | "each" | "if";
  key: string;
  ref: Ref;
  body: TNode[];
  elseBody: TNode[] | null;
}

// Parses a whole template (starts with the default delimiters). Throws on errors.
function buildTemplate(text: string): TNode[] {
  const tags = scanTags(text);
  const root: TNode[] = [];
  const stack: OpenSec[] = [];
  const target = (): TNode[] => {
    if (stack.length === 0) return root;
    const top = stack[stack.length - 1];
    return top.elseBody !== null ? top.elseBody : top.body;
  };
  const emit = (s: string): void => {
    if (s.length > 0) target().push({ k: "text", s });
  };

  let cursor = 0;
  for (const tg of tags) {
    if (tg.standalone) {
      emit(text.slice(cursor, tg.lineStart));
      cursor = tg.removeEnd;
    } else {
      emit(text.slice(cursor, tg.a));
      cursor = tg.b;
    }

    const tok = tg.tok;
    switch (tok.t) {
      case "var":
        target().push({ k: "var", ref: parseRef(tok.name), esc: tok.esc });
        break;
      case "comment":
      case "delim":
        break;
      case "sec":
        stack.push({
          kind: tok.kind,
          key: tok.key,
          ref: parseRef(tok.name),
          body: [],
          elseBody: null,
        });
        break;
      case "close": {
        const top = stack.pop();
        if (top === undefined || top.key !== tok.key) fail();
        if (top.kind === "each") {
          target().push({ k: "each", ref: top.ref, body: top.body, elseBody: top.elseBody });
        } else if (top.kind === "if") {
          target().push({ k: "if", ref: top.ref, body: top.body, elseBody: top.elseBody });
        } else {
          target().push({ k: "sec", ref: top.ref, inv: top.kind === "inv", body: top.body });
        }
        break;
      }
      case "else": {
        const top = stack[stack.length - 1];
        if (top === undefined || (top.kind !== "each" && top.kind !== "if") || top.elseBody !== null) {
          fail();
        }
        top.elseBody = [];
        break;
      }
      case "partial":
        target().push({ k: "partial", name: tok.name, indent: tg.indent });
        break;
    }
  }
  emit(text.slice(cursor));
  if (stack.length > 0) fail();
  return root;
}

// ---------------------------------------------------------------------------
// Rendering
// ---------------------------------------------------------------------------

interface Frame {
  value: Value;
  listTurn: boolean; // made by a turn of a list (section or each)
  eachTurn: boolean; // made by a turn of an each (list or object)
  index: number;
  length: number;
  key: Value | undefined; // @key for each turns
}

function plainFrame(value: Value): Frame {
  return { value, listTurn: false, eachTurn: false, index: 0, length: 0, key: undefined };
}

function isEmpty(v: Value | undefined): boolean {
  if (v === undefined) return true;
  if (v.t === "str") return v.s === "";
  if (v.t === "num") return /^[+-]?0+$/.test(v.raw);
  if (v.t === "bool") return !v.b;
  if (v.t === "list") return v.items.length === 0;
  return false;
}

function printValue(v: Value | undefined): string {
  if (v === undefined) return "";
  if (v.t === "str") return v.s;
  if (v.t === "num") return v.raw;
  if (v.t === "bool") return v.b ? "true" : "false";
  if (v.t === "list") return v.items.map((x) => printValue(x)).join(",");
  return "[object]";
}

const HTML_ESCAPES: Record<string, string> = {
  "&": "&amp;",
  "<": "&lt;",
  ">": "&gt;",
  '"': "&quot;",
  "'": "&#39;",
};

function escapeHtml(s: string): string {
  return s.replace(/[&<>"']/g, (c) => HTML_ESCAPES[c]);
}

function resolveSpecial(name: string, stack: Frame[], start: number): Value | undefined {
  if (name === "@key") {
    for (let j = start; j >= 0; j--) {
      if (stack[j].eachTurn) return stack[j].key;
    }
    return undefined;
  }
  if (name === "@index" || name === "@first" || name === "@last") {
    for (let j = start; j >= 0; j--) {
      const f = stack[j];
      if (!f.listTurn) continue;
      if (name === "@index") return num(String(f.index));
      if (name === "@first") return bool(f.index === 0);
      return bool(f.index === f.length - 1);
    }
  }
  return undefined;
}

function resolve(ref: Ref, stack: Frame[]): Value | undefined {
  const start = stack.length - 1 - ref.up;
  if (start < 0) return undefined;
  if (ref.special !== null) return resolveSpecial(ref.special, stack, start);
  if (ref.path.length === 0) return stack[start].value;
  for (let j = start; j >= 0; j--) {
    const v = stack[j].value;
    if (v.t === "obj" && v.m.has(ref.path[0])) {
      let cur: Value | undefined = v.m.get(ref.path[0]);
      for (let k = 1; k < ref.path.length; k++) {
        if (cur === undefined) return undefined;
        if (cur.t !== "obj") return undefined;
        cur = cur.m.get(ref.path[k]);
      }
      return cur;
    }
  }
  return undefined;
}

const partialSources = new Map<string, string>();
const partialCache = new Map<string, TNode[]>();

// Puts `ind` before every line of the text that has at least one character.
function indentText(text: string, ind: string): string {
  if (ind === "") return text;
  return text.replace(/^(?=[^\n])/gm, () => ind);
}

function partialNodes(name: string, indent: string): TNode[] {
  const key = indent + "\u0000" + name;
  const cached = partialCache.get(key);
  if (cached !== undefined) return cached;
  const nodes = buildTemplate(indentText(partialSources.get(name) ?? "", indent));
  partialCache.set(key, nodes);
  return nodes;
}

function render(nodes: TNode[], stack: Frame[], depth: number, out: string[]): void {
  for (const n of nodes) {
    if (n.k === "text") {
      out.push(n.s);
    } else if (n.k === "var") {
      const s = printValue(resolve(n.ref, stack));
      out.push(n.esc ? escapeHtml(s) : s);
    } else if (n.k === "sec") {
      const v = resolve(n.ref, stack);
      if (n.inv) {
        if (isEmpty(v)) render(n.body, stack, depth, out);
      } else if (v !== undefined && !isEmpty(v)) {
        if (v.t === "list") {
          const len = v.items.length;
          for (let i = 0; i < len; i++) {
            stack.push({
              value: v.items[i],
              listTurn: true,
              eachTurn: false,
              index: i,
              length: len,
              key: undefined,
            });
            render(n.body, stack, depth, out);
            stack.pop();
          }
        } else {
          stack.push(plainFrame(v));
          render(n.body, stack, depth, out);
          stack.pop();
        }
      }
    } else if (n.k === "each") {
      const v = resolve(n.ref, stack);
      if (v !== undefined && v.t === "list" && v.items.length > 0) {
        const len = v.items.length;
        for (let i = 0; i < len; i++) {
          stack.push({
            value: v.items[i],
            listTurn: true,
            eachTurn: true,
            index: i,
            length: len,
            key: num(String(i)),
          });
          render(n.body, stack, depth, out);
          stack.pop();
        }
      } else if (v !== undefined && v.t === "obj" && v.m.size > 0) {
        const len = v.m.size;
        let i = 0;
        for (const [k, mv] of v.m) {
          stack.push({
            value: mv,
            listTurn: false,
            eachTurn: true,
            index: i,
            length: len,
            key: { t: "str", s: k },
          });
          render(n.body, stack, depth, out);
          stack.pop();
          i++;
        }
      } else if (n.elseBody !== null) {
        render(n.elseBody, stack, depth, out);
      }
    } else if (n.k === "if") {
      const v = resolve(n.ref, stack);
      if (!isEmpty(v)) {
        render(n.body, stack, depth, out);
      } else if (n.elseBody !== null) {
        render(n.elseBody, stack, depth, out);
      }
    } else if (n.k === "partial") {
      if (partialSources.has(n.name)) {
        const nd = depth + 1;
        if (nd > MAX_PARTIAL_DEPTH) fail();
        render(partialNodes(n.name, n.indent), stack, nd, out);
      }
    }
  }
}

// ---------------------------------------------------------------------------
// Main
// ---------------------------------------------------------------------------

function main(): void {
  const input = fs.readFileSync(0, "utf8");
  const lines = input.split("\n");
  if (lines.length > 0 && lines[lines.length - 1] === "") lines.pop();

  const sections: { header: string; lines: string[] }[] = [];
  for (const line of lines) {
    if (line.startsWith("=== ")) {
      sections.push({ header: line.slice(4).trim(), lines: [] });
    } else if (sections.length > 0) {
      sections[sections.length - 1].lines.push(line);
    }
  }

  const data: Value = { t: "obj", m: new Map<string, Value>() };
  let mainText = "";
  for (const sec of sections) {
    if (sec.header === "data") {
      for (const line of sec.lines) {
        const m = /^(\S+) = (.*)$/.exec(line.trimEnd());
        if (m === null) continue;
        const path = m[1].split(".");
        if (path.some((p) => p === "")) continue;
        setPath(data, path, parseValue(m[2]));
      }
    } else if (sec.header === "main") {
      mainText = sec.lines.map((l) => l + "\n").join("");
    } else if (sec.header.startsWith("part ")) {
      const name = sec.header.slice(5).trim();
      partialSources.set(name, sec.lines.map((l) => l + "\n").join(""));
    }
  }

  let output = "";
  try {
    const nodes = buildTemplate(mainText);
    const out: string[] = [];
    render(nodes, [plainFrame(data)], 0, out);
    output = out.join("");
  } catch (e) {
    if (e instanceof TemplateError) {
      output = "ERROR\n";
    } else {
      throw e;
    }
  }
  process.stdout.write(output);
}

main();
