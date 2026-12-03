#!/usr/bin/env python3
"""Fill text templates.

Input is divided into sections: "=== data", "=== part NAME" and "=== main".
The output is the filled main template, or "ERROR" on any template error.
Only the Python standard library is used.
"""

import sys
import threading

MAX_PARTIAL_DEPTH = 200

# Tags that are removed together with their line when they stand alone on it.
STANDALONE_KINDS = frozenset(("open", "close", "else", "comment", "partial", "delim"))
# Tags that produce a node in the parse tree.
EMIT_KINDS = frozenset(("var", "open", "close", "else"))

PARTIALS = {}        # partial name -> template text
PARTIAL_CACHE = {}   # (name, indent) -> parsed template


class TplError(Exception):
    """Any template error; the whole output then becomes ERROR."""


class Num(str):
    """A whole number, kept exactly as it is written."""


class Frame:
    """One context on the context stack."""
    __slots__ = ("value", "is_list", "is_each", "index", "first", "last", "key")

    def __init__(self, value, is_list=False, is_each=False, index=0,
                 first=False, last=False, key=None):
        self.value = value
        self.is_list = is_list    # a turn of a list (section or each)
        self.is_each = is_each    # a turn of an each (list or object)
        self.index = index
        self.first = first
        self.last = last
        self.key = key


# ---------------------------------------------------------------- data

def parse_value(s):
    if s.startswith('"'):
        out = []
        i = 1
        n = len(s)
        while i < n:
            c = s[i]
            if c == '"':
                break
            if c == "\\" and i + 1 < n:
                d = s[i + 1]
                if d == "n":
                    out.append("\n")
                elif d == '"':
                    out.append('"')
                elif d == "\\":
                    out.append("\\")
                else:
                    out.append(c + d)
                i += 2
                continue
            out.append(c)
            i += 1
        return "".join(out)
    if s == "true":
        return True
    if s == "false":
        return False
    if s == "[]":
        return []
    if s == "{}":
        return {}
    return Num(s)


def _slot_get(parent, k):
    if isinstance(parent, list):
        return parent[k] if k < len(parent) else None
    return parent.get(k)


def _slot_put(parent, k, v):
    if isinstance(parent, list):
        while len(parent) <= k:
            parent.append(None)
        parent[k] = v
    else:
        parent[k] = v


def set_path(holder, segs, value):
    """Store value at the path segs. holder is a dict whose "_" slot is the root.

    A container created for a segment becomes a list when that segment is "0"
    (the first index of a list), otherwise an object.
    """
    parent, k = holder, "_"
    last = len(segs) - 1
    for i, seg in enumerate(segs):
        node = _slot_get(parent, k)
        if not isinstance(node, (dict, list)):
            node = [] if seg == "0" else {}
            _slot_put(parent, k, node)
        if isinstance(node, list):
            if not seg.isdigit():
                raise ValueError("name used in a list")
            key = int(seg)
        else:
            key = seg
        if i == last:
            _slot_put(node, key, value)
            return
        parent, k = node, key


def parse_data(lines):
    holder = {"_": None}
    for line in lines:
        if not line.strip():
            continue
        idx = line.find(" = ")
        if idx < 0:
            continue
        segs = line[:idx].split(".")
        value = parse_value(line[idx + 3:])
        try:
            set_path(holder, segs, value)
        except (ValueError, TypeError, IndexError):
            pass
    root = holder["_"]
    return root if root is not None else {}


# ---------------------------------------------------------- templates

def parse_name(raw):
    """Split off the leading ../ parts: returns (number of ../, rest)."""
    k = 0
    while raw.startswith("../"):
        k += 1
        raw = raw[3:]
    return (k, raw)


def make_token(content, triple):
    """Classify the text between the delimiters.

    Returns (token, new_delimiters_or_None).
    """
    if triple:
        name = content.strip()
        if not name:
            raise TplError("empty tag name")
        return ("var", parse_name(name), False), None
    c = content.strip()
    if not c:
        raise TplError("empty tag name")
    s0 = c[0]
    rest = c[1:].strip()
    if s0 == "#" or s0 == "^":
        if not rest:
            raise TplError("empty tag name")
        if s0 == "^":
            return ("open", "inverted", parse_name(rest), rest), None
        parts = rest.split(None, 1)
        if len(parts) == 2 and parts[0] in ("each", "if"):
            return ("open", parts[0], parse_name(parts[1].strip()), parts[0]), None
        return ("open", "section", parse_name(rest), rest), None
    if s0 == "/":
        if not rest:
            raise TplError("empty tag name")
        return ("close", rest), None
    if s0 == "!":
        return ("comment",), None
    if s0 == ">":
        if not rest:
            raise TplError("empty tag name")
        return ("partial", rest), None
    if s0 == "=":
        inner = c[1:]
        if not inner.endswith("="):
            raise TplError("bad delimiter change")
        parts = inner[:-1].split()
        if len(parts) != 2 or not all(1 <= len(x) <= 3 and "=" not in x for x in parts):
            raise TplError("bad delimiter change")
        return ("delim",), (parts[0], parts[1])
    if s0 == "&":
        if not rest:
            raise TplError("empty tag name")
        return ("var", parse_name(rest), False), None
    if c == "else":
        return ("else",), None
    return ("var", parse_name(c), True), None


def tokenize(text):
    """Split a template into text pieces and tokens.

    Text pieces are str; tokens are tuples. Standalone tag lines are removed
    here, and partial tokens carry the indentation of their line.
    """
    items = []
    od, cd = "{{", "}}"
    n = len(text)
    pos = 0   # first character not yet emitted
    i = 0     # where to search for the next opening delimiter
    while True:
        p = text.find(od, i)
        if p < 0:
            break
        triple = od == "{{" and cd == "}}" and text.startswith("{{{", p)
        if triple:
            cs = p + 3
            q = text.find("}}}", cs)
            clen = 3
        else:
            cs = p + len(od)
            q = text.find(cd, cs)
            clen = len(cd)
        if q < 0:
            raise TplError("unclosed tag")
        e = q + clen
        tok, new_delims = make_token(text[cs:q], triple)
        kind = tok[0]

        standalone = False
        ls = 0
        ne = -1
        pre = ""
        if kind in STANDALONE_KINDS:
            ls = text.rfind("\n", 0, p) + 1
            pre = text[ls:p]
            ne = text.find("\n", e)
            post = text[e:ne] if ne >= 0 else text[e:]
            standalone = pre.strip(" \t") == "" and post.strip(" \t") == ""

        if standalone:
            if ls > pos:
                items.append(text[pos:ls])
            indent = pre
            pos = ne + 1 if ne >= 0 else n
        else:
            if p > pos:
                items.append(text[pos:p])
            indent = ""
            pos = e

        if new_delims is not None:
            od, cd = new_delims
        if kind == "partial":
            items.append(("partial", tok[1], indent))
        elif kind in EMIT_KINDS:
            items.append(tok)
        i = e

    if pos < n:
        items.append(text[pos:])
    return items


def build_tree(items):
    """Nest sections. Section nodes are lists:
    ["sec", kind, (k, name), body, else_body_or_None, keyword]."""
    root = []
    stack = []

    def target():
        if not stack:
            return root
        top = stack[-1]
        return top[4] if top[4] is not None else top[3]

    for it in items:
        if isinstance(it, str):
            target().append(("text", it))
            continue
        kind = it[0]
        if kind == "var":
            target().append(("var", it[1], it[2]))
        elif kind == "open":
            node = ["sec", it[1], it[2], [], None, it[3]]
            target().append(node)
            stack.append(node)
        elif kind == "close":
            if not stack or stack[-1][5] != it[1]:
                raise TplError("section closed in the wrong order")
            stack.pop()
        elif kind == "else":
            if not stack:
                raise TplError("else outside a section")
            top = stack[-1]
            if top[1] not in ("each", "if") or top[4] is not None:
                raise TplError("else not allowed here")
            top[4] = []
        elif kind == "partial":
            target().append(("partial", it[1], it[2]))
    if stack:
        raise TplError("section not closed")
    return root


def parse_template(text):
    return build_tree(tokenize(text))


def indent_text(text, indent):
    """Put indent before every line of text that has characters in it."""
    parts = text.split("\n")
    out = []
    last = len(parts) - 1
    for j, line in enumerate(parts):
        if j == last:
            if line:
                out.append(indent + line)
        else:
            out.append((indent if line else "") + line + "\n")
    return "".join(out)


# ------------------------------------------------------------ lookup

def special(stack, s, name):
    if name == "@index" or name == "@first" or name == "@last":
        for j in range(s, -1, -1):
            f = stack[j]
            if f.is_list:
                if name == "@index":
                    return Num(str(f.index))
                return f.first if name == "@first" else f.last
        return None
    if name == "@key":
        for j in range(s, -1, -1):
            f = stack[j]
            if f.is_each:
                return f.key
        return None
    return None


def lookup(stack, k, name):
    """Value of name seen from the context k levels out (None = missing)."""
    s = len(stack) - 1 - k
    if s < 0:
        return None
    if name == ".":
        return stack[s].value
    if name[:1] == "@":
        return special(stack, s, name)
    segs = name.split(".")
    if "" in segs:
        return None
    first = segs[0]
    j = s
    while j >= 0:
        v = stack[j].value
        if isinstance(v, dict) and first in v:
            break
        j -= 1
    else:
        return None
    cur = v[first]
    for seg in segs[1:]:
        if isinstance(cur, dict) and seg in cur:
            cur = cur[seg]
        else:
            return None
    return cur


def is_empty(v):
    if v is None or v is False:
        return True
    if isinstance(v, Num):
        return v.lstrip("-").strip("0") == ""
    if isinstance(v, str):
        return v == ""
    if isinstance(v, list):
        return len(v) == 0
    return False


def to_str(v):
    if v is None:
        return ""
    if v is True:
        return "true"
    if v is False:
        return "false"
    if isinstance(v, str):
        return str(v)
    if isinstance(v, list):
        return ",".join(to_str(x) for x in v)
    return "[object]"


def esc(s):
    return (s.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")
            .replace('"', "&quot;").replace("'", "&#39;"))


# ------------------------------------------------------------ render

def render(nodes, stack, depth, out):
    for nd in nodes:
        t = nd[0]
        if t == "text":
            out.append(nd[1])
        elif t == "var":
            k, name = nd[1]
            s = to_str(lookup(stack, k, name))
            out.append(esc(s) if nd[2] else s)
        elif t == "partial":
            render_partial(nd[1], nd[2], stack, depth, out)
        else:
            render_sec(nd, stack, depth, out)


def render_sec(nd, stack, depth, out):
    kind = nd[1]
    k, name = nd[2]
    body = nd[3]
    els = nd[4]
    v = lookup(stack, k, name)
    if kind == "if":
        if not is_empty(v):
            render(body, stack, depth, out)
        elif els is not None:
            render(els, stack, depth, out)
    elif kind == "inverted":
        if is_empty(v):
            render(body, stack, depth, out)
    elif kind == "section":
        if is_empty(v):
            return
        if isinstance(v, list):
            last = len(v) - 1
            for i, el in enumerate(v):
                stack.append(Frame(el, is_list=True, index=i, first=(i == 0), last=(i == last)))
                render(body, stack, depth, out)
                stack.pop()
        else:
            stack.append(Frame(v))
            render(body, stack, depth, out)
            stack.pop()
    else:  # each
        if isinstance(v, list) and v:
            last = len(v) - 1
            for i, el in enumerate(v):
                stack.append(Frame(el, is_list=True, is_each=True, index=i,
                                   first=(i == 0), last=(i == last), key=Num(str(i))))
                render(body, stack, depth, out)
                stack.pop()
        elif isinstance(v, dict) and v:
            for key, val in v.items():
                stack.append(Frame(val, is_each=True, key=key))
                render(body, stack, depth, out)
                stack.pop()
        elif els is not None:
            render(els, stack, depth, out)


def render_partial(name, indent, stack, depth, out):
    if depth + 1 > MAX_PARTIAL_DEPTH:
        return
    if name not in PARTIALS:
        return
    key = (name, indent)
    nodes = PARTIAL_CACHE.get(key)
    if nodes is None:
        text = PARTIALS[name]
        if indent:
            text = indent_text(text, indent)
        nodes = parse_template(text)
        PARTIAL_CACHE[key] = nodes
    render(nodes, stack, depth + 1, out)


# -------------------------------------------------------------- main

def run():
    raw = sys.stdin.buffer.read().decode("utf-8-sig", errors="replace")
    all_lines = raw.split("\n")
    if all_lines and all_lines[-1] == "":
        all_lines.pop()

    sections = []
    cur = None
    for line in all_lines:
        if line.startswith("=== "):
            h = line[4:].strip()
            parts = h.split(None, 1)
            if h == "data":
                cur = ["data", None, []]
            elif h == "main":
                cur = ["main", None, []]
            elif len(parts) == 2 and parts[0] == "part":
                cur = ["part", parts[1].strip(), []]
            else:
                cur = ["other", None, []]
            sections.append(cur)
        elif cur is not None:
            cur[2].append(line)

    data_lines = []
    main_lines = []
    for kind, name, lines in sections:
        if kind == "data":
            data_lines.extend(lines)
        elif kind == "main":
            main_lines = lines
        elif kind == "part":
            PARTIALS[name] = "".join(line + "\n" for line in lines)

    root = parse_data(data_lines)
    main_text = "".join(line + "\n" for line in main_lines)

    try:
        nodes = parse_template(main_text)
        out = []
        render(nodes, [Frame(root)], 0, out)
        result = "".join(out)
    except TplError:
        result = "ERROR\n"

    sys.stdout.buffer.write(result.encode("utf-8"))
    sys.stdout.buffer.flush()


def main():
    sys.setrecursionlimit(1000000)
    try:
        threading.stack_size(256 * 1024 * 1024)
    except (ValueError, RuntimeError):
        pass
    t = threading.Thread(target=run)
    t.start()
    t.join()


if __name__ == "__main__":
    main()
