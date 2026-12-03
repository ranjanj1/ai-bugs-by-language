import re
import sys
from collections import deque

SOFT = "­"

_width_cache = {}


def cw(c):
    """Display width of one character (code point)."""
    r = _width_cache.get(c)
    if r is not None:
        return r
    o = ord(c)
    if (0x300 <= o <= 0x36F) or o in (0x200B, 0x200D, 0xAD) or (0xFE00 <= o <= 0xFE0F):
        r = 0
    elif (
        (0x1100 <= o <= 0x115F)
        or (0x2E80 <= o <= 0x303E)
        or (0x3041 <= o <= 0x33FF)
        or (0x3400 <= o <= 0x4DBF)
        or (0x4E00 <= o <= 0x9FFF)
        or (0xAC00 <= o <= 0xD7A3)
        or (0xFF00 <= o <= 0xFF60)
        or (0x1F300 <= o <= 0x1F64F)
    ):
        r = 2
    else:
        r = 1
    _width_cache[c] = r
    return r


def swid(s):
    return sum(cw(c) for c in s)


def wrap_paragraph(text_lines, width, a, b, align):
    """Lay out one paragraph; return the output lines."""
    words = []
    for ln in text_lines:
        words.extend(t for t in re.split(r"[ \t]+", ln) if t)

    rows = []  # each row: list of printed segments (strings)
    cur = []   # segments of the line being built
    used = 0   # width of the line being built (segments + spaces)
    queue = deque(words)

    while queue:
        w = queue.popleft()
        idx = len(rows)
        indent = a if idx == 0 else b
        room = width - indent
        ww = swid(w)
        need = (used + 1 + ww) if cur else ww
        if need <= room:
            cur.append(w.replace(SOFT, ""))
            used = need
            continue

        # Rule 1: split at the last soft hyphen that works.
        pos = [i for i, c in enumerate(w) if c == SOFT]
        if pos:
            pw = [0]
            for c in w:
                pw.append(pw[-1] + cw(c))
            done = False
            for p in reversed(pos):
                pre_w = pw[p]
                rest_w = ww - pw[p + 1]
                if pre_w == 0 or rest_w == 0:
                    continue
                extra = (1 if cur else 0) + pre_w + 1
                if used + extra <= room:
                    cur.append(w[:p].replace(SOFT, "") + "-")
                    rows.append(cur)
                    cur = []
                    used = 0
                    queue.appendleft(w[p + 1:])
                    done = True
                    break
            if done:
                continue

        # Rule 2: end the line, try the word on the next line.
        if cur:
            rows.append(cur)
            cur = []
            used = 0
            queue.appendleft(w)
            continue

        # Rule 3: take as many characters as fit (at least one).
        n = 0
        cum = 0
        for k, c in enumerate(w):
            cwid = cw(c)
            if k > 0 and cwid > 0 and cum + cwid > room:
                break
            cum += cwid
            n = k + 1
        taken = w[:n]
        rest = w[n:]
        rows.append([taken.replace(SOFT, "")])
        if rest:
            queue.appendleft(rest)

    if cur:
        rows.append(cur)

    out = []
    count = len(rows)
    for i, segs in enumerate(rows):
        indent = a if i == 0 else b
        room = width - indent
        gaps = len(segs) - 1
        text_w = sum(swid(s) for s in segs) + gaps
        free = room - text_w
        is_last = i == count - 1
        if align == "justify" and not is_last and gaps >= 1 and free > 0:
            base, extra = divmod(free, gaps)
            parts = [segs[0]]
            for j in range(gaps):
                if i % 2 == 0:
                    g = base + (1 if j < extra else 0)
                else:
                    g = base + (1 if j >= gaps - extra else 0)
                parts.append(" " * (1 + g))
                parts.append(segs[j + 1])
            text = "".join(parts)
            pad = 0
        else:
            text = " ".join(segs)
            if align == "right":
                pad = max(free, 0)
            elif align == "center":
                pad = max(free, 0) // 2
            else:
                pad = 0
        out.append(" " * indent + " " * pad + text)
    return out


def pre_line(line, width):
    s = line.replace(SOFT, "")
    buf = []
    col = 0
    for c in s:
        if c == "\t":
            n = 8 - col % 8
            buf.append(" " * n)
            col += n
        else:
            buf.append(c)
            col += cw(c)
    expanded = "".join(buf)
    kept = []
    cum = 0
    for c in expanded:
        wc = cw(c)
        if cum + wc > width:
            break
        cum += wc
        kept.append(c)
    return "".join(kept)


_INT_RE = re.compile(r"[0-9]+")


def is_int(s):
    return _INT_RE.fullmatch(s) is not None


def main():
    data = sys.stdin.buffer.read().decode("utf-8", errors="replace")
    lines = data.split("\n")
    if lines and lines[-1] == "":
        lines.pop()

    width = 40
    a = 0
    b = 0
    align = "left"
    out = []
    para = []
    in_pre = False
    prev_blank = False

    def flush():
        if para:
            out.extend(wrap_paragraph(para, width, a, b, align))
            para.clear()

    for line in lines:
        if in_pre:
            if line == ".end":
                in_pre = False
                prev_blank = False
            else:
                out.append(pre_line(line, width))
            continue

        if line.strip(" \t") == "":
            flush()
            if not prev_blank:
                out.append("")
            prev_blank = True
            continue

        prev_blank = False
        if line.startswith("."):
            flush()
            parts = [p for p in re.split(r"[ \t]+", line) if p]
            cmd = parts[0]
            if cmd == ".width" and len(parts) == 2 and is_int(parts[1]) \
                    and 5 <= int(parts[1]) <= 200:
                width = int(parts[1])
            elif cmd == ".indent" and len(parts) == 3 and is_int(parts[1]) \
                    and is_int(parts[2]):
                a = int(parts[1])
                b = int(parts[2])
            elif cmd == ".align" and len(parts) == 2 and \
                    parts[1] in ("left", "right", "center", "justify"):
                align = parts[1]
            elif cmd == ".pre" and len(parts) == 1:
                in_pre = True
            elif cmd == ".break" and len(parts) == 1:
                pass
            else:
                out.append("? " + line)
        else:
            para.append(line)

    flush()

    sys.stdout.buffer.write("".join(l + "\n" for l in out).encode("utf-8"))


if __name__ == "__main__":
    main()
