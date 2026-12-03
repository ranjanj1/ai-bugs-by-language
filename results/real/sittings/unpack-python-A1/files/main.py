import sys
from itertools import accumulate

HEX_CHARS = b'0123456789abcdefABCDEF'
KRAFT_FULL = 1 << 12  # Kraft sum of a complete code, with lengths scaled to max length 12
ADLER_MOD = 65521


class Fail(Exception):
    def __init__(self, name):
        Exception.__init__(self, name)
        self.name = name


def parse_input(raw):
    # Only spaces and newlines may appear besides hex digits.
    s = raw.translate(None, b' \n')
    if s.translate(None, HEX_CHARS):
        raise Fail('HEX')
    if len(s) % 2:
        raise Fail('HEX')
    return bytes.fromhex(s.decode('ascii'))


class Stream:
    def __init__(self, data):
        self.P = data + bytes(8)  # zero padding so peeks never run off the end
        self.total = len(data) * 8
        self.pos = 0

    def read(self, k):
        p = self.pos
        if p + k > self.total:
            raise Fail('END')
        i = p >> 3
        off = p & 7
        nb = (off + k + 7) >> 3
        chunk = int.from_bytes(self.P[i:i + nb], 'big')
        self.pos = p + k
        return (chunk >> (nb * 8 - off - k)) & ((1 << k) - 1)

    def align(self):
        self.pos = (self.pos + 7) & ~7

    def decode(self, table):
        tsym, tlen = table
        p = self.pos
        i = p >> 3
        P = self.P
        w = (P[i] << 16) | (P[i + 1] << 8) | P[i + 2]
        v = (w >> (12 - (p & 7))) & 4095
        L = tlen[v]
        if p + L > self.total:
            raise Fail('END')
        s = tsym[v]
        if s < 0:
            raise Fail('CODE')
        self.pos = p + L
        return s


def kraft(lengths):
    return sum(1 << (12 - L) for L in lengths if L)


def build(lengths):
    """Canonical code table with 12-bit lookup. Assumes the code is complete."""
    used = sorted((L, s) for s, L in enumerate(lengths) if L)
    tsym = [0] * 4096
    tlen = [0] * 4096
    code = -1
    prevL = used[0][0]
    for L, s in used:
        code = (code + 1) << (L - prevL)
        prevL = L
        lo = code << (12 - L)
        hi = (code + 1) << (12 - L)
        tsym[lo:hi] = [s] * (hi - lo)
        tlen[lo:hi] = [L] * (hi - lo)
    return (tsym, tlen)


def make_lit(lengths):
    if lengths[256] == 0:
        raise Fail('TABLE')
    if kraft(lengths) != KRAFT_FULL:
        raise Fail('TABLE')
    return build(lengths)


def make_dist(lengths):
    nz = [s for s, L in enumerate(lengths) if L]
    if not nz:
        return None  # no distance codes: any distance is CODE
    if len(nz) == 1 and lengths[nz[0]] == 1:
        # single symbol with code "0"; bit 1 is CODE
        return ([nz[0]] * 2048 + [-1] * 2048, [1] * 4096)
    if kraft(lengths) != KRAFT_FULL:
        raise Fail('TABLE')
    return build(lengths)


def decode_codes(st, lit, dist, version, out, box):
    while True:
        s = st.decode(lit)
        if s < 256:
            out.append(s)
            continue
        if s == 256:
            return
        # length
        if s <= 264:
            length = s - 254
        else:
            t = s - 265
            q = t >> 2
            r = t & 3
            if q > 15:
                raise Fail('CODE')
            length = 11 + 8 * ((1 << q) - 1) + r * (1 << (q + 1)) + st.read(q + 1)
        # distance
        if dist is None:
            raise Fail('CODE')
        d = st.decode(dist)
        if d < 4:
            if d == 0 and version == 2:
                if box[0] is None:
                    raise Fail('DISTANCE')
                distance = box[0]
            else:
                distance = d + 1
        else:
            t = d - 4
            q = t >> 1
            r = t & 1
            distance = 5 + 4 * ((1 << q) - 1) + r * (1 << (q + 1)) + st.read(q + 1)
        if distance > len(out):
            raise Fail('DISTANCE')
        box[0] = distance
        # copy, byte by byte semantics (overlap allowed)
        start = len(out) - distance
        if length <= distance:
            out += out[start:start + length]
        else:
            pat = out[start:]
            reps, rem = divmod(length, distance)
            out += pat * reps
            out += pat[:rem]


def unpack(data):
    st = Stream(data)
    if st.read(16) != 0x5A4B:
        raise Fail('MAGIC')
    version = st.read(8)
    if version != 1 and version != 2:
        raise Fail('VERSION')

    fixed_lit = make_lit([9] * 256 + [8] * 128)
    fixed_dist = make_dist([5] * 32)

    out = bytearray()
    box = [None]  # last distance used (version 2)
    while True:
        last = st.read(1)
        btype = st.read(2)
        if btype == 0:
            st.align()
            n = st.read(16)
            nc = st.read(16)
            if (n ^ nc) != 0xFFFF:
                raise Fail('LENGTH')
            if st.pos + 8 * n > st.total:
                raise Fail('END')
            s0 = st.pos >> 3
            out += data[s0:s0 + n]
            st.pos += 8 * n
        elif btype == 1:
            decode_codes(st, fixed_lit, fixed_dist, version, out, box)
        elif btype == 2:
            A = st.read(9) + 257
            B = st.read(5) + 1
            if A > 512:
                raise Fail('TABLE')
            total = A + B
            lens = []
            while len(lens) < total:
                u = st.read(4)
                if u <= 12:
                    lens.append(u)
                elif u == 13:
                    c = 3 + st.read(2)
                    if not lens:
                        raise Fail('TABLE')
                    if len(lens) + c > total:
                        raise Fail('TABLE')
                    lens.extend([lens[-1]] * c)
                elif u == 14:
                    c = 3 + st.read(4)
                    if len(lens) + c > total:
                        raise Fail('TABLE')
                    lens.extend([0] * c)
                else:
                    c = 19 + st.read(7)
                    if len(lens) + c > total:
                        raise Fail('TABLE')
                    lens.extend([0] * c)
            lit = make_lit(lens[:A])
            dist = make_dist(lens[A:])
            decode_codes(st, lit, dist, version, out, box)
        else:
            raise Fail('TYPE')
        if last:
            break

    st.align()
    cs = st.read(32)
    expected = checksum(out)
    if version == 2:
        expected ^= 0xFFFFFFFF
    if cs != expected:
        raise Fail('SUM')
    size = st.read(32)
    if size != len(out):
        raise Fail('SIZE')
    if st.pos != st.total:
        raise Fail('EXTRA')
    return out


def checksum(out):
    # a = (1 + sum of bytes) mod M
    # b = (3 * sum over i of a_i) mod M, where a_i is a after byte i
    it = accumulate(out, initial=1)
    next(it)
    sa = sum(p % ADLER_MOD for p in it)
    a = (1 + sum(out)) % ADLER_MOD
    b = (3 * sa) % ADLER_MOD
    return (b << 16) | a


def fnv1a(out):
    h = 2166136261
    for x in out:
        h = ((h ^ x) * 16777619) & 0xFFFFFFFF
    return h


def render(first):
    lines = []
    cur = []
    curlen = 0
    for x in first:
        if 32 <= x <= 126:
            tok = '\\\\' if x == 92 else chr(x)
        elif x == 10:
            tok = '\\n'
        else:
            tok = '\\x%02x' % x
        if curlen + len(tok) > 64:
            lines.append(''.join(cur))
            cur = []
            curlen = 0
        cur.append(tok)
        curlen += len(tok)
    if cur:
        lines.append(''.join(cur))
    return lines


def main():
    raw = sys.stdin.buffer.read()
    try:
        data = parse_input(raw)
        out = unpack(data)
    except Fail as e:
        sys.stdout.write("ERROR %s\n" % e.name)
        return
    h = fnv1a(out)
    parts = ["OK %d %08x\n" % (len(out), h)]
    for ln in render(out[:200]):
        parts.append(ln + "\n")
    sys.stdout.write("".join(parts))


if __name__ == '__main__':
    main()
