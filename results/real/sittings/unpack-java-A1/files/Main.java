import java.io.IOException;
import java.util.Arrays;

public class Main {

    static final class Fail extends RuntimeException {
        Fail(String name) {
            super(name, null, false, false);
        }
    }

    static final class Huff {
        final int[] count = new int[16];
        int[] symbol;
    }

    static final int DIST_EMPTY = 0;
    static final int DIST_SINGLE = 1;
    static final int DIST_NORMAL = 2;

    static final class Dist {
        int kind;
        int sym;
        Huff huff;
    }

    static final long FULL = 1L << 15;
    static final char[] HEXD = "0123456789abcdef".toCharArray();

    static byte[] data;
    static long totalBits;
    static long pos;
    static int version;
    static byte[] out = new byte[1 << 16];
    static int outLen;
    static int lastDist;

    public static void main(String[] args) throws IOException {
        String text;
        try {
            text = run();
        } catch (Fail f) {
            text = "ERROR " + f.getMessage() + "\n";
        }
        System.out.print(text);
        System.out.flush();
    }

    static String run() throws IOException {
        byte[] raw = System.in.readAllBytes();
        data = new byte[raw.length / 2 + 1];
        int nd = 0;
        int half = -1;
        for (byte rb : raw) {
            int c = rb & 0xFF;
            int v;
            if (c >= '0' && c <= '9') {
                v = c - '0';
            } else if (c >= 'a' && c <= 'f') {
                v = c - 'a' + 10;
            } else if (c >= 'A' && c <= 'F') {
                v = c - 'A' + 10;
            } else if (c == ' ' || c == '\n') {
                continue;
            } else {
                throw new Fail("HEX");
            }
            if (half < 0) {
                half = v;
            } else {
                data[nd++] = (byte) (half * 16 + v);
                half = -1;
            }
        }
        if (half >= 0) throw new Fail("HEX");
        totalBits = (long) nd * 8;
        pos = 0;

        if (readBits(16) != 0x5A4BL) throw new Fail("MAGIC");
        long ver = readBits(8);
        if (ver != 1 && ver != 2) throw new Fail("VERSION");
        version = (int) ver;

        while (true) {
            int last = (int) readBits(1);
            int type = (int) readBits(2);
            if (type == 0) {
                storedBlock();
            } else if (type == 1) {
                fixedBlock();
            } else if (type == 2) {
                dynamicBlock();
            } else {
                throw new Fail("TYPE");
            }
            if (last == 1) break;
        }

        pos = (pos + 7) & ~7L;
        long sum = readBits(32);
        long a = 1;
        long b = 0;
        for (int i = 0; i < outLen; i++) {
            a = (a + (out[i] & 0xFF)) % 65521L;
            b = (b + a * 3) % 65521L;
        }
        long check = (b << 16) | a;
        if (version == 2) check = (~check) & 0xFFFFFFFFL;
        if (sum != check) throw new Fail("SUM");

        long size = readBits(32);
        if (size != outLen) throw new Fail("SIZE");
        if (totalBits - pos > 0) throw new Fail("EXTRA");

        long h = 0x811c9dc5L;
        for (int i = 0; i < outLen; i++) {
            h = ((h ^ (out[i] & 0xFF)) * 16777619L) & 0xFFFFFFFFL;
        }

        StringBuilder sb = new StringBuilder();
        sb.append("OK ").append(outLen).append(' ').append(hex8(h)).append('\n');

        int n = Math.min(200, outLen);
        StringBuilder line = new StringBuilder();
        for (int i = 0; i < n; i++) {
            int x = out[i] & 0xFF;
            String tok;
            if (x == '\\') {
                tok = "\\\\";
            } else if (x == '\n') {
                tok = "\\n";
            } else if (x >= 32 && x <= 126) {
                tok = String.valueOf((char) x);
            } else {
                tok = "\\x" + HEXD[x >> 4] + HEXD[x & 15];
            }
            if (line.length() + tok.length() > 64) {
                sb.append(line).append('\n');
                line.setLength(0);
            }
            line.append(tok);
        }
        if (line.length() > 0) sb.append(line).append('\n');
        return sb.toString();
    }

    static String hex8(long v) {
        String s = Long.toHexString(v);
        while (s.length() < 8) s = "0" + s;
        return s;
    }

    static long readBits(int k) {
        if (pos + k > totalBits) throw new Fail("END");
        long v = 0;
        for (int i = 0; i < k; i++) {
            int bit = (data[(int) (pos >>> 3)] >>> (7 - (int) (pos & 7))) & 1;
            v = (v << 1) | bit;
            pos++;
        }
        return v;
    }

    static void ensure(int extra) {
        long need = (long) outLen + extra;
        if (need > out.length) {
            long cap = Math.max(need, out.length * 2L);
            out = Arrays.copyOf(out, (int) cap);
        }
    }

    static void emit(int b) {
        if (outLen == out.length) {
            out = Arrays.copyOf(out, out.length * 2);
        }
        out[outLen++] = (byte) b;
    }

    static void storedBlock() {
        pos = (pos + 7) & ~7L;
        int n = (int) readBits(16);
        int nn = (int) readBits(16);
        if ((n ^ 0xFFFF) != nn) throw new Fail("LENGTH");
        if (pos + 8L * n > totalBits) throw new Fail("END");
        int start = (int) (pos >>> 3);
        ensure(n);
        System.arraycopy(data, start, out, outLen, n);
        outLen += n;
        pos += 8L * n;
    }

    static void fixedBlock() {
        int[] ll = new int[384];
        for (int i = 0; i < 384; i++) ll[i] = (i < 256) ? 9 : 8;
        Huff lit = build(ll);
        int[] dl = new int[32];
        Arrays.fill(dl, 5);
        Dist dist = new Dist();
        dist.kind = DIST_NORMAL;
        dist.huff = build(dl);
        inflate(lit, dist);
    }

    static void dynamicBlock() {
        int A = (int) readBits(9) + 257;
        if (A > 512) throw new Fail("TABLE");
        int B = (int) readBits(5) + 1;
        int total = A + B;
        int[] lens = new int[total];
        int idx = 0;
        while (idx < total) {
            int sym = (int) readBits(4);
            if (sym <= 12) {
                lens[idx++] = sym;
            } else if (sym == 13) {
                if (idx == 0) throw new Fail("TABLE");
                int rep = 3 + (int) readBits(2);
                if (idx + rep > total) throw new Fail("TABLE");
                int prev = lens[idx - 1];
                for (int k = 0; k < rep; k++) lens[idx++] = prev;
            } else if (sym == 14) {
                int rep = 3 + (int) readBits(4);
                if (idx + rep > total) throw new Fail("TABLE");
                idx += rep;
            } else {
                int rep = 19 + (int) readBits(7);
                if (idx + rep > total) throw new Fail("TABLE");
                idx += rep;
            }
        }
        int[] litLens = Arrays.copyOfRange(lens, 0, A);
        if (kraft(litLens) != FULL) throw new Fail("TABLE");
        if (litLens[256] == 0) throw new Fail("TABLE");
        Huff lit = build(litLens);
        Dist dist = makeDist(Arrays.copyOfRange(lens, A, total));
        inflate(lit, dist);
    }

    static Dist makeDist(int[] lens) {
        int used = 0;
        int only = -1;
        for (int i = 0; i < lens.length; i++) {
            if (lens[i] > 0) {
                used++;
                only = i;
            }
        }
        Dist d = new Dist();
        if (used == 0) {
            d.kind = DIST_EMPTY;
        } else if (used == 1 && lens[only] == 1) {
            d.kind = DIST_SINGLE;
            d.sym = only;
        } else if (kraft(lens) == FULL) {
            d.kind = DIST_NORMAL;
            d.huff = build(lens);
        } else {
            throw new Fail("TABLE");
        }
        return d;
    }

    static long kraft(int[] lens) {
        long s = 0;
        for (int len : lens) {
            if (len > 0) s += 1L << (15 - len);
        }
        return s;
    }

    static Huff build(int[] lens) {
        Huff h = new Huff();
        int n = lens.length;
        int used = 0;
        for (int len : lens) {
            if (len > 0) {
                h.count[len]++;
                used++;
            }
        }
        int[] offs = new int[16];
        for (int len = 1; len < 15; len++) {
            offs[len + 1] = offs[len] + h.count[len];
        }
        h.symbol = new int[used];
        for (int i = 0; i < n; i++) {
            if (lens[i] > 0) {
                h.symbol[offs[lens[i]]++] = i;
            }
        }
        return h;
    }

    static int decode(Huff h) {
        int code = 0;
        int first = 0;
        int index = 0;
        for (int len = 1; len <= 15; len++) {
            code |= (int) readBits(1);
            int cnt = h.count[len];
            if (code - cnt < first) {
                return h.symbol[index + (code - first)];
            }
            index += cnt;
            first += cnt;
            first <<= 1;
            code <<= 1;
        }
        throw new Fail("CODE");
    }

    static int decodeDist(Dist d) {
        switch (d.kind) {
            case DIST_EMPTY:
                throw new Fail("CODE");
            case DIST_SINGLE:
                if (readBits(1) == 0) return d.sym;
                throw new Fail("CODE");
            default:
                return decode(d.huff);
        }
    }

    static int copyLength(int s) {
        if (s <= 264) return s - 254;
        int t = s - 265;
        int q = t / 4;
        int r = t % 4;
        if (q > 15) throw new Fail("CODE");
        int extra = (int) readBits(q + 1);
        return 11 + 8 * ((1 << q) - 1) + r * (1 << (q + 1)) + extra;
    }

    static int distanceOf(int ds) {
        if (ds < 4) return ds + 1;
        int t = ds - 4;
        int q = t / 2;
        int r = t % 2;
        int extra = (int) readBits(q + 1);
        return 5 + 4 * ((1 << q) - 1) + r * (1 << (q + 1)) + extra;
    }

    static void inflate(Huff lit, Dist dist) {
        while (true) {
            int s = decode(lit);
            if (s < 256) {
                emit(s);
                continue;
            }
            if (s == 256) return;
            int len = copyLength(s);
            int ds = decodeDist(dist);
            int d;
            if (version == 2 && ds == 0) {
                if (lastDist == 0) throw new Fail("DISTANCE");
                d = lastDist;
            } else {
                d = distanceOf(ds);
            }
            if (d > outLen) throw new Fail("DISTANCE");
            lastDist = d;
            ensure(len);
            for (int i = 0; i < len; i++) {
                out[outLen] = out[outLen - d];
                outLen++;
            }
        }
    }
}
