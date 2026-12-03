import sys

MAX_PARTIAL_DEPTH = 200

PARTS = {}          # partial name -> template text
PARTIAL_CACHE = {}  # (name, indent) -> parsed tokens

_ESC_TABLE = str.maketrans({
    "&": "&amp;",
    "<": "&lt;",
    ">": "&gt;",
    '"': "&quot;",
    "'": "&#39;",
})


class TemplateError(Exception):
    pass


class Num:
    """A whole number kept exactly as written."""
    __slots__ = ("text",)

    def __init__(self, text):
        self.text = text


class Frame:
    """One context on the context stack."""
    __slots__ = ("value", "list_turn", "each_turn", "index", "count", "key")

    def __init__(self, value, list_turn=False, each_turn=False,
                 index=0, count=0, key=None):
        self.value = value
        self.list_turn = list_turn
        self.each_turn = each_turn
        self.index = index
        self.count = count
        self.key = key


# ---------------------------------------------------------------- data

def is_digits(s):
    return len(s) > 0 and all("0" <= c <= "9" for c in s)


def parse_value(s):
    if s.startswith('"'):
        out = []
        i = 1
        n = len(s)
        while i < n:
            c = s[i]
            if c == "\\" and i + 1 < n:
                nx = s[i + 1]
                if nx == "n":
                    out.append("\n")
                elif nx == '"' or nx == "\\":
                    out.append(nx)
                else:
                    out.append("\\" + nx)
                i += 2
            elif c == '"':
                break
            else:
                out.append(c)
                i += 1
        return "".join(out)
    s = s.strip()
    if s == "true":
        return True
    if s == "false":
        return False
    if s == "[]":
        return []
    if s == "{}":
        return {}
    return Num(s)


def set_path(root, segs, value):
    cur = root
    last = len(segs) - 1
    for i, seg in enumerate(segs):
        if isinstance(cur, list):
            idx = int(seg)
            if i == last:
                while len(cur) < idx:
                    cur.append(None)
                if idx < len(cur):
                    cur[idx] = value
                else:
                    cur.append(value)
            else:
                while len(cur) <= idx:
                    cur.append(None)
                if cur[idx] is None:
                    cur[idx] = [] if is_digits(segs[i + 1]) else {}
                cur = cur[idx]
        else:
            if i == last:
                cur[seg] = value
            else:
                if cur.get(seg) is None:
                    cur[seg] = [] if is_digits(segs[i + 1]) else {}
                cur = cur[seg]


def add_data_line(root, line):
    line = line.rstrip("\r")
    idx = line.find(" = ")
    if idx < 0:
        return
    path = line[:idx].strip()
    if not path:
        return
    value = parse_value(line[idx + 3:])
    set_path(root, path.split("."), value)


# ---------------------------------------------------------------- parsing

def target(node):
    return node["else"] if node["else"] is not None else node["body"]


def classify(s):
    """Classify the stripped content of a normal tag."""
    if s == "":
        raise TemplateError("empty tag name")
    c = s[0]
    if c == "!":
        return ("comment",)
    if c == "#":
        rest = s[1:].strip()
        if rest == "":
            raise TemplateError("empty tag name")
        words = rest.split(None, 1)
        if len(words) == 2 and words[0] in ("each", "if"):
            return ("open", words[0], words[1].strip())
        return ("open", "section", rest)
    if c == "^":
        name = s[1:].strip()
        if name == "":
            raise TemplateError("empty tag name")
        return ("open", "inv", name)
    if c == "/":
        name = s[1:].strip()
        if name == "":
            raise TemplateError("empty tag name")
        return ("close", name)
    if c == ">":
        name = s[1:].strip()
        if name == "":
            raise TemplateError("empty tag name")
        return ("partial", name)
    if c == "&":
        name = s[1:].strip()
        if name == "":
            raise TemplateError("empty tag name")
        return ("var", name, False)
    if s == "else":
        return ("else",)
    return ("var", s, True)


def parse_template(T):
    """Parse a template text into tokens. Raises TemplateError."""
    open_d = "{{"
    close_d = "}}"
    n = len(T)
    root = {"kind": None, "name": None, "body": [], "else": None}
    stack = [root]
    pos = 0
    while True:
        idx = T.find(open_d, pos)
        if idx < 0:
            if pos < n:
                target(stack[-1]).append(("text", T[pos:]))
            break

        p = idx + len(open_d)
        standalone_ok = False
        if open_d == "{{" and T.startswith("{{{", idx):
            e = T.find("}}}", idx + 3)
            if e < 0:
                raise TemplateError("tag not closed")
            name = T[idx + 3:e].strip()
            if name == "":
                raise TemplateError("empty tag name")
            tag = ("var", name, False)
            tag_end = e + 3
        elif T.startswith("=", p):
            e = T.find("=" + close_d, p + 1)
            if e < 0:
                raise TemplateError("tag not closed")
            words = T[p + 1:e].split()
            if len(words) != 2 or any(len(w) > 3 or "=" in w for w in words):
                raise TemplateError("bad delimiters")
            tag = ("delim", words[0], words[1])
            tag_end = e + 1 + len(close_d)
            standalone_ok = True
        else:
            e = T.find(close_d, p)
            if e < 0:
                raise TemplateError("tag not closed")
            tag = classify(T[p:e].strip())
            tag_end = e + len(close_d)
            standalone_ok = tag[0] in ("comment", "open", "close", "else", "partial")

        standalone = False
        indent = ""
        le = n
        if standalone_ok:
            ls = T.rfind("\n", 0, idx) + 1
            prefix = T[ls:idx]
            le = T.find("\n", tag_end)
            if le < 0:
                le = n
            suffix = T[tag_end:le]
            if prefix.strip(" \t") == "" and suffix.strip(" \t") == "":
                standalone = True
                indent = prefix

        piece = T[pos:idx]
        if standalone:
            piece = piece[:max(0, len(piece) - len(indent))]
            pos = min(le + 1, n)
        else:
            pos = tag_end
        if piece:
            target(stack[-1]).append(("text", piece))

        k = tag[0]
        if k == "var":
            target(stack[-1]).append(("var", tag[1], tag[2]))
        elif k == "comment":
            pass
        elif k == "delim":
            open_d, close_d = tag[1], tag[2]
        elif k == "open":
            stack.append({"kind": tag[1], "name": tag[2], "body": [], "else": None})
        elif k == "else":
            top = stack[-1]
            if len(stack) == 1 or top["kind"] not in ("if", "each") or top["else"] is not None:
                raise TemplateError("else outside if/each or second else")
            top["else"] = []
        elif k == "close":
            if len(stack) == 1:
                raise TemplateError("close without open")
            top = stack.pop()
            kind = top["kind"]
            if kind == "each":
                ok = tag[1] == "each"
            elif kind == "if":
                ok = tag[1] == "if"
            else:
                ok = tag[1] == top["name"]
            if not ok:
                raise TemplateError("section closed in wrong order")
            target(stack[-1]).append(
                ("sec", kind, top["name"], top["body"], top["else"]))
        elif k == "partial":
            target(stack[-1]).append(("part", tag[1], indent))

    if len(stack) != 1:
        raise TemplateError("section not closed")
    return root["body"]


def indent_text(text, ind):
    """Put the indentation before every line of a partial's text."""
    parts = text.split("\n")
    last = parts.pop()
    out = [ind + p + "\n" for p in parts]
    if last:
        out.append(ind + last)
    return "".join(out)


def get_partial(name, indent):
    """Return parsed tokens of a partial, or None if it does not exist."""
    if name not in PARTS:
        return None
    key = (name, indent)
    toks = PARTIAL_CACHE.get(key)
    if toks is None:
        text = PARTS[name]
        if indent:
            text = indent_text(text, indent)
        toks = parse_template(text)
        PARTIAL_CACHE[key] = toks
    return toks


# ---------------------------------------------------------------- values

def find_frame(stack, t, pred):
    for j in range(t, -1, -1):
        f = stack[j]
        if pred(f):
            return f
    return None


def lookup(stack, name):
    k = 0
    while name.startswith("../"):
        k += 1
        name = name[3:]
    if name == "..":
        k += 1
        name = "."
    if name == "":
        name = "."
    t = len(stack) - 1 - k
    if t < 0:
        return None
    if name == ".":
        return stack[t].value
    if name[0] == "@":
        if name == "@index":
            f = find_frame(stack, t, lambda f: f.list_turn)
            return None if f is None else Num(str(f.index))
        if name == "@first":
            f = find_frame(stack, t, lambda f: f.list_turn)
            return None if f is None else (f.index == 0)
        if name == "@last":
            f = find_frame(stack, t, lambda f: f.list_turn)
            return None if f is None else (f.index == f.count - 1)
        if name == "@key":
            f = find_frame(stack, t, lambda f: f.each_turn)
            return None if f is None else f.key
        return None
    parts = name.split(".")
    v = None
    found = False
    for j in range(t, -1, -1):
        val = stack[j].value
        if isinstance(val, dict) and parts[0] in val:
            v = val[parts[0]]
            found = True
            break
    if not found:
        return None
    for r in parts[1:]:
        if isinstance(v, dict) and r in v:
            v = v[r]
        else:
            return None
    return v


def is_empty(v):
    if v is None:
        return True
    if isinstance(v, bool):
        return not v
    if isinstance(v, str):
        return v == ""
    if isinstance(v, Num):
        return v.text.strip("-0") == ""
    if isinstance(v, list):
        return len(v) == 0
    return False


def to_text(v):
    if v is None:
        return ""
    if isinstance(v, bool):
        return "true" if v else "false"
    if isinstance(v, str):
        return v
    if isinstance(v, Num):
        return v.text
    if isinstance(v, list):
        return ",".join(to_text(e) for e in v)
    return "[object]"


def esc(s):
    return s.translate(_ESC_TABLE)


# ---------------------------------------------------------------- rendering

def render(tokens, stack, depth, out):
    for tok in tokens:
        kind = tok[0]
        if kind == "text":
            out.append(tok[1])
        elif kind == "var":
            s = to_text(lookup(stack, tok[1]))
            out.append(esc(s) if tok[2] else s)
        elif kind == "sec":
            sk, name, body, els = tok[1], tok[2], tok[3], tok[4]
            if sk == "section":
                v = lookup(stack, name)
                if isinstance(v, list):
                    n = len(v)
                    for i in range(n):
                        stack.append(Frame(v[i], True, False, i, n))
                        render(body, stack, depth, out)
                        stack.pop()
                elif not is_empty(v):
                    stack.append(Frame(v))
                    render(body, stack, depth, out)
                    stack.pop()
            elif sk == "inv":
                if is_empty(lookup(stack, name)):
                    render(body, stack, depth, out)
            elif sk == "if":
                if not is_empty(lookup(stack, name)):
                    render(body, stack, depth, out)
                elif els is not None:
                    render(els, stack, depth, out)
            else:  # each
                v = lookup(stack, name)
                if isinstance(v, list) and len(v) > 0:
                    n = len(v)
                    for i in range(n):
                        stack.append(Frame(v[i], True, True, i, n, Num(str(i))))
                        render(body, stack, depth, out)
                        stack.pop()
                elif isinstance(v, dict) and len(v) > 0:
                    for key, el in v.items():
                        stack.append(Frame(el, False, True, 0, 0, key))
                        render(body, stack, depth, out)
                        stack.pop()
                elif els is not None:
                    render(els, stack, depth, out)
        elif kind == "part":
            toks = get_partial(tok[1], tok[2])
            if toks is not None:
                if depth + 1 > MAX_PARTIAL_DEPTH:
                    raise TemplateError("partials nested too deep")
                render(toks, stack, depth + 1, out)


# ---------------------------------------------------------------- main

def main():
    raw = sys.stdin.buffer.read()
    text = raw.decode("utf-8", errors="surrogateescape")
    if text.startswith("﻿"):
        text = text[1:]

    lines = text.split("\n")
    if lines and lines[-1] == "":
        lines.pop()

    sections = []
    cur = None
    for line in lines:
        if line.startswith("=== "):
            h = line[4:].strip()
            if h == "data":
                cur = ["data", None, []]
            elif h == "main":
                cur = ["main", None, []]
            elif h.startswith("part "):
                cur = ["part", h[5:].strip(), []]
            else:
                cur = ["other", None, []]
            sections.append(cur)
        elif cur is not None:
            cur[2].append(line)

    data = {}
    main_text = ""
    for kind, name, body_lines in sections:
        if kind == "data":
            for line in body_lines:
                try:
                    add_data_line(data, line)
                except (AttributeError, TypeError, ValueError, IndexError):
                    pass
        elif kind == "part":
            PARTS[name] = "".join(l + "\n" for l in body_lines)
        elif kind == "main":
            main_text = "".join(l + "\n" for l in body_lines)

    try:
        tokens = parse_template(main_text)
        out = []
        render(tokens, [Frame(data)], 0, out)
        result = "".join(out)
    except TemplateError:
        result = "ERROR\n"

    sys.stdout.buffer.write(result.encode("utf-8", errors="surrogateescape"))
    sys.stdout.buffer.flush()


if __name__ == "__main__":
    sys.setrecursionlimit(20000)
    main()
