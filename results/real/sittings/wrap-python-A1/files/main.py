import bisect
import re
import sys

SH = '­'  # soft hyphen
TOKEN_RE = re.compile(r'[ \t]+')
NUM_RE = re.compile(r'[0-9]+')
ALIGNS = ('left', 'right', 'center', 'justify')


def cw(o):
    """Display width of the code point o."""
    if o < 0x300:
        return 0 if o == 0xAD else 1
    if o <= 0x36F:
        return 0
    if o == 0x200B or o == 0x200D:
        return 0
    if 0xFE00 <= o <= 0xFE0F:
        return 0
    if 0x1100 <= o <= 0x115F:
        return 2
    if 0x2E80 <= o <= 0x303E:
        return 2
    if 0x3041 <= o <= 0x33FF:
        return 2
    if 0x3400 <= o <= 0x4DBF:
        return 2
    if 0x4E00 <= o <= 0x9FFF:
        return 2
    if 0xAC00 <= o <= 0xD7A3:
        return 2
    if 0xFF00 <= o <= 0xFF60:
        return 2
    if 0x1F300 <= o <= 0x1F64F:
        return 2
    return 1


def make_word(s):
    """Precompute prefix widths, soft hyphen positions and the last positive-width index."""
    n = len(s)
    ps = [0] * (n + 1)
    acc = 0
    lastpos = -1
    sh = []
    for i, c in enumerate(s):
        o = ord(c)
        w = cw(o)
        if w:
            lastpos = i
        elif o == 0xAD:
            sh.append(i)
        acc += w
        ps[i + 1] = acc
    return s, ps, sh, lastpos


def layout(words, W, A, B):
    """Greedy fill. Returns a list of (indent, pieces, used_width, room) for each line."""
    items = [make_word(w) for w in words]
    nw = len(items)
    specs = []
    indent = A
    room = W - A
    pieces = []
    used = 0
    pos = 0
    off = 0

    while pos < nw:
        s, ps, sh, lastpos = items[pos]
        n = len(s)
        if off >= n:
            pos += 1
            off = 0
            continue
        rem = ps[n] - ps[off]
        need = used + 1 + rem if pieces else rem
        if need <= room:
            pieces.append(s[off:].replace(SH, ''))
            used = need
            pos += 1
            off = 0
            continue

        # The word does not fit on the current line.
        sp = 1 if pieces else 0
        avail = room - used - sp

        # Rule 1: split at the last soft hyphen that works.
        split = -1
        if sh and lastpos >= 1:
            # Largest index K with ps[K] <= ps[off] + avail - 1  (prefix width + 1 <= avail)
            K = bisect.bisect_right(ps, ps[off] + avail - 1) - 1
            # Suffix after hyphen k must have positive width: k < lastpos
            lim = min(K, lastpos - 1)
            if lim >= 0:
                idx = bisect.bisect_right(sh, lim) - 1
                if idx >= 0:
                    k = sh[idx]
                    if k >= off and ps[k] > ps[off]:
                        split = k
        if split >= 0:
            P = ps[split] - ps[off]
            pieces.append(s[off:split].replace(SH, '') + '-')
            used = used + sp + P + 1
            specs.append((indent, pieces, used, room))
            pieces = []
            used = 0
            indent = B
            room = W - B
            off = split + 1
            continue

        # Rule 2: move the word to the next line.
        if pieces:
            specs.append((indent, pieces, used, room))
            pieces = []
            used = 0
            indent = B
            room = W - B
            continue

        # Rule 3: the word alone on the line is too wide; take as many characters as fit.
        j = off + 1  # at least one character
        t = ps[j] - ps[off]
        while j < n:
            w = ps[j + 1] - ps[j]
            if w > 0 and t + w > room:
                break
            t += w
            j += 1
        pieces.append(s[off:j].replace(SH, ''))
        specs.append((indent, pieces, t, room))
        pieces = []
        used = 0
        indent = B
        room = W - B
        if j >= n:
            pos += 1
            off = 0
        else:
            off = j

    if pieces:
        specs.append((indent, pieces, used, room))
    return specs


def render(specs, align):
    """Place each line in its room and return the output lines."""
    out = []
    n = len(specs)
    for idx, (indent, pieces, used, room) in enumerate(specs):
        free = room - used
        if free < 0:
            free = 0
        if align == 'right':
            out.append(' ' * (indent + free) + ' '.join(pieces))
        elif align == 'center':
            out.append(' ' * (indent + free // 2) + ' '.join(pieces))
        elif align == 'justify' and idx < n - 1 and len(pieces) > 1 and free > 0:
            g = len(pieces) - 1
            base, extra = divmod(free, g)
            parts = []
            for i in range(g):
                parts.append(pieces[i])
                if idx % 2 == 0:
                    # first, third, ... line of the paragraph: leftover gaps from the left
                    add = 1 if i < extra else 0
                else:
                    # second, fourth, ... line: leftover gaps from the right
                    add = 1 if i >= g - extra else 0
                parts.append(' ' * (1 + base + add))
            parts.append(pieces[-1])
            out.append(' ' * indent + ''.join(parts))
        else:
            out.append(' ' * indent + ' '.join(pieces))
    return out


def paragraph_lines(para, W, A, B, align):
    words = []
    for ln in para:
        for w in TOKEN_RE.split(ln):
            if w:
                words.append(w)
    if not words:
        return []
    return render(layout(words, W, A, B), align)


def pre_format(line, W):
    """Expand tabs to multiples of 8, cut to width W, remove soft hyphens."""
    col = 0
    buf = []
    for c in line:
        if c == '\t':
            sp = 8 - col % 8
            buf.append(' ' * sp)
            col += sp
        else:
            buf.append(c)
            col += cw(ord(c))
    expanded = ''.join(buf)
    cut = len(expanded)
    t = 0
    for i, c in enumerate(expanded):
        w = cw(ord(c))
        if t + w > W:
            cut = i
            break
        t += w
    return expanded[:cut].replace(SH, '')


def is_num(t):
    return len(t) <= 9 and NUM_RE.fullmatch(t) is not None


def main():
    data = sys.stdin.buffer.read().decode('utf-8', 'surrogateescape')
    lines = data.split('\n')
    if lines and lines[-1] == '':
        lines.pop()

    W = 40
    A = 0
    B = 0
    align = 'left'
    out = []
    para = []
    in_pre = False
    last_blank = False

    for line in lines:
        if in_pre:
            last_blank = False
            if line == '.end':
                in_pre = False
            else:
                out.append(pre_format(line, W))
            continue

        if line.strip(' \t') == '':
            if para:
                out.extend(paragraph_lines(para, W, A, B, align))
                para = []
            if not last_blank:
                out.append('')
            last_blank = True
            continue

        last_blank = False

        if line.startswith('.'):
            if para:
                out.extend(paragraph_lines(para, W, A, B, align))
                para = []
            toks = [t for t in TOKEN_RE.split(line) if t]
            cmd = toks[0]
            if cmd == '.width' and len(toks) == 2 and is_num(toks[1]) \
                    and 5 <= int(toks[1]) <= 200:
                W = int(toks[1])
            elif cmd == '.indent' and len(toks) == 3 and is_num(toks[1]) \
                    and is_num(toks[2]):
                A = int(toks[1])
                B = int(toks[2])
            elif cmd == '.align' and len(toks) == 2 and toks[1] in ALIGNS:
                align = toks[1]
            elif cmd == '.pre' and len(toks) == 1:
                in_pre = True
            elif cmd == '.break' and len(toks) == 1:
                pass
            else:
                out.append('? ' + line)
            continue

        para.append(line)

    if para:
        out.extend(paragraph_lines(para, W, A, B, align))

    text = ''.join(l + '\n' for l in out)
    sys.stdout.buffer.write(text.encode('utf-8', 'surrogateescape'))
    sys.stdout.buffer.flush()


if __name__ == '__main__':
    main()
