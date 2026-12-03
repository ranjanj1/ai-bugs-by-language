import itertools
import sys


class Err(Exception):
    def __init__(self, name):
        super().__init__(name)
        self.name = name


HEX_DIGITS = b'0123456789abcdefABCDEF'


def parse_hex(raw):
    if raw.translate(None, b' \n' + HEX_DIGITS):
        raise Err('HEX')
    digits = raw.translate(None, b' \n')
    if len(digits) % 2:
        raise Err('HEX')
    return bytes.fromhex(digits.decode('ascii'))


class Bits:
    """MSB-first bit reader over a bytes object."""
    __slots__ = ('data', 'n', 'bi', 'buf', 'nb')

    def __init__(self, data):
        self.data = data
        self.n = len(data)
        self.bi = 0      # index of next byte not yet loaded into buf
        self.buf = 0     # holds exactly nb bits (the next unread bits)
        self.nb = 0

    def remaining(self):
        return self.nb + 8 * (self.n - self.bi)

    def _fill(self, k):
        while self.nb < k and self.bi < self.n:
            self.buf = (self.buf << 8) | self.data[self.bi]
            self.bi += 1
            self.nb += 8

    def read(self, k):
        if k == 0:
            return 0
        if self.remaining() < k:
            raise Err('END')
        if self.nb < k:
            self._fill(k)
        self.nb -= k
        v = self.buf >> self.nb
        self.buf &= (1 << self.nb) - 1
        return v

    def peek(self, k):
        """Next k bits, zero-padded past the end of the data."""
        if self.nb < k:
            self._fill(k)
        if self.nb >= k:
            return self.buf >> (self.nb - k)
        return self.buf << (k - self.nb)

    def consume(self, k):
        self.nb -= k
        self.buf &= (1 << self.nb) - 1

    def align(self):
        r = self.nb % 8
        self.nb -= r
        self.buf &= (1 << self.nb) - 1


def make_table(lengths, is_dist=False):
    """Canonical Huffman table. Returns (L, lut): lut[peek L bits] = sym<<4 | len, or -1.
    L == 0 means an empty distance code."""
    used = [(l, s) for s, l in enumerate(lengths) if l]
    if is_dist:
        if not used:
            return (0, None)
        if len(used) == 1 and used[0][0] == 1:
            return (1, [(used[0][1] << 4) | 1, -1])
    k = sum(1 << (15 - l) for l, _ in used)
    if k != 1 << 15:
        raise Err('TABLE')
    used.sort()
    L = used[-1][0]
    lut = [-1] * (1 << L)
    code = 0
    prev = 0
    for l, s in used:
        code <<= (l - prev)
        prev = l
        base = code << (L - l)
        span = 1 << (L - l)
        lut[base:base + span] = [(s << 4) | l] * span
        code += 1
    return (L, lut)


def decode(bits, tab):
    L, lut = tab
    if L == 0:
        raise Err('CODE')
    rem = bits.remaining()
    if rem >= L:
        e = lut[bits.peek(L)]
        if e < 0:
            raise Err('CODE')
        bits.consume(e & 15)
        return e >> 4
    # Near the end of the data: decide bit by bit so END/CODE are exact.
    p = bits.peek(L)
    for l in range(1, L + 1):
        if l > rem:
            raise Err('END')
        e = lut[(p >> (L - l)) << (L - l)]
        if e >= 0 and (e & 15) == l:
            bits.consume(l)
            return e >> 4
    raise Err('CODE')


def read_lengths(bits, total):
    lengths = []
    while len(lengths) < total:
        c = bits.read(4)
        if c <= 12:
            lengths.append(c)
            continue
        if c == 13:
            r = bits.read(2) + 3
            if not lengths:
                raise Err('TABLE')
            val = lengths[-1]
        elif c == 14:
            r = bits.read(4) + 3
            val = 0
        else:
            r = bits.read(7) + 19
            val = 0
        if len(lengths) + r > total:
            raise Err('TABLE')
        lengths.extend([val] * r)
    return lengths


def inflate(bits, out, lit, dist, version, last_dist):
    while True:
        s = decode(bits, lit)
        if s < 256:
            out.append(s)
            continue
        if s == 256:
            return last_dist
        if s <= 264:
            length = s - 254
        else:
            t = s - 265
            q = t >> 2
            if q > 15:
                raise Err('CODE')
            r = t & 3
            length = 11 + 8 * ((1 << q) - 1) + (r << (q + 1)) + bits.read(q + 1)
        d = decode(bits, dist)
        if d == 0 and version == 2:
            if last_dist is None:
                raise Err('DISTANCE')
            dv = last_dist
        elif d < 4:
            dv = d + 1
        else:
            q = (d - 4) >> 1
            r = (d - 4) & 1
            dv = 5 + 4 * ((1 << q) - 1) + (r << (q + 1)) + bits.read(q + 1)
        if dv > len(out):
            raise Err('DISTANCE')
        last_dist = dv
        start = len(out) - dv
        if length <= dv:
            out += out[start:start + length]
        else:
            pat = out[start:]
            out += (pat * (length // dv + 1))[:length]


def run(data):
    bits = Bits(data)
    if bits.read(16) != 0x5A4B:
        raise Err('MAGIC')
    version = bits.read(8)
    if version != 1 and version != 2:
        raise Err('VERSION')

    out = bytearray()
    last_dist = None
    while True:
        final = bits.read(1)
        btype = bits.read(2)
        if btype == 0:
            bits.align()
            n = bits.read(16)
            nn = bits.read(16)
            if nn != n ^ 0xFFFF:
                raise Err('LENGTH')
            if bits.remaining() < 8 * n:
                raise Err('END')
            while n and bits.nb:
                out.append(bits.read(8))
                n -= 1
            if n:
                out += bits.data[bits.bi:bits.bi + n]
                bits.bi += n
        elif btype == 1:
            lit = make_table([9] * 256 + [8] * 128)
            dist = make_table([5] * 32, True)
            last_dist = inflate(bits, out, lit, dist, version, last_dist)
        elif btype == 2:
            v = bits.read(9)
            if v > 255:
                raise Err('TABLE')
            N = v + 257
            B = bits.read(5) + 1
            lengths = read_lengths(bits, N + B)
            lit_len = lengths[:N]
            dist_len = lengths[N:]
            if lit_len[256] == 0:
                raise Err('TABLE')
            lit = make_table(lit_len)
            dist = make_table(dist_len, True)
            last_dist = inflate(bits, out, lit, dist, version, last_dist)
        else:
            raise Err('TYPE')
        if final:
            break

    bits.align()
    stored = bits.read(32)
    n = len(out)
    a = (1 + sum(out)) % 65521
    b = (3 * (n + sum(itertools.accumulate(out)))) % 65521
    cs = b * 65536 + a
    if version == 2:
        cs ^= 0xFFFFFFFF
    if stored != cs:
        raise Err('SUM')
    size = bits.read(32)
    if size != n:
        raise Err('SIZE')
    if bits.remaining() > 0:
        raise Err('EXTRA')
    return out


def esc(x):
    if x == 0x5C:
        return '\\\\'
    if x == 0x0A:
        return '\\n'
    if 32 <= x <= 126:
        return chr(x)
    return '\\x%02x' % x


def main():
    raw = sys.stdin.buffer.read()
    try:
        out = run(parse_hex(raw))
    except Err as e:
        sys.stdout.write('ERROR %s\n' % e.name)
        return

    h = 0x811C9DC5
    for x in out:
        h = ((h ^ x) * 16777619) & 0xFFFFFFFF

    lines = ['OK %d %08x' % (len(out), h)]
    cur = ''
    for x in out[:200]:
        u = esc(x)
        if len(cur) + len(u) > 64:
            lines.append(cur)
            cur = u
        else:
            cur += u
    if cur:
        lines.append(cur)
    sys.stdout.write('\n'.join(lines) + '\n')


if __name__ == '__main__':
    main()
