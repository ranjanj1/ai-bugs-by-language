import java.io.IOException;
import java.util.Arrays;

public class Main {

    // Thrown for every error; name is the error name printed after "ERROR ".
    static final class Fail extends RuntimeException {
        final String name;

        Fail(String name) {
            super(null, null, false, false);
            this.name = name;
        }
    }

    // A canonical prefix code built from code lengths.
    static final class Code {
        int[] count = new int[13];   // count[len] for len 1..12
        int[] syms;                  // symbols sorted by (length, symbol)
        int nsym;                    // number of symbols with length > 0
        long kraft;                  // sum of 2^(12-len), complete when == 4096
    }

    static byte[] in;
    static int pos = 0;
    static int curByte = 0;
    static int bitsLeft = 0;
    static int version;
    static byte[] out = new byte[1 << 16];
    static int outLen = 0;
    static int lastDist = 0;   // 0 means no copy yet

    static Code fixedLit;
    static Code fixedDist;

    static boolean isWs(byte c) {
        return c == ' ' || c == '\n';
    }

    static int hexVal(byte c) {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    }

    // Reads the next byte from the hex text, lazily, so that errors are
    // reported in the order they are reached.
    static int nextByte() {
        while (pos < in.length && isWs(in[pos])) pos++;
        if (pos >= in.length) throw new Fail("END");
        int hi = hexVal(in[pos]);
        if (hi < 0) throw new Fail("HEX");
        pos++;
        while (pos < in.length && isWs(in[pos])) pos++;
        if (pos >= in.length) throw new Fail("HEX");
        int lo = hexVal(in[pos]);
        if (lo < 0) throw new Fail("HEX");
        pos++;
        return hi * 16 + lo;
    }

    // Reads k bits, highest bit first.
    static long readBits(int k) {
        long v = 0;
        for (int i = 0; i < k; i++) {
            if (bitsLeft == 0) {
                curByte = nextByte();
                bitsLeft = 8;
            }
            bitsLeft--;
            v = (v << 1) | ((curByte >> bitsLeft) & 1);
        }
        return v;
    }

    static void align() {
        bitsLeft = 0;
    }

    static void emit(int b) {
        if (outLen == out.length) out = Arrays.copyOf(out, out.length * 2);
        out[outLen++] = (byte) b;
    }

    // Builds the canonical code for the given lengths (0 = unused symbol).
    static Code build(int[] lens) {
        Code c = new Code();
        int n = lens.length;
        for (int l : lens) c.count[l]++;
        c.count[0] = 0;
        c.syms = new int[n];
        int k = 0;
        for (int len = 1; len <= 12; len++)
            for (int s = 0; s < n; s++)
                if (lens[s] == len) c.syms[k++] = s;
        c.nsym = k;
        long kraft = 0;
        for (int len = 1; len <= 12; len++)
            kraft += ((long) c.count[len]) << (12 - len);
        c.kraft = kraft;
        return c;
    }

    // Decodes one symbol from a complete code, reading the bits one at a time.
    static int decodeSym(Code c) {
        int code = 0, first = 0, index = 0;
        for (int len = 1; len <= 12; len++) {
            code |= (int) readBits(1);
            int cnt = c.count[len];
            if (code - cnt < first) return c.syms[index + (code - first)];
            index += cnt;
            first += cnt;
            first <<= 1;
            code <<= 1;
        }
        throw new Fail("CODE");
    }

    static int decodeDist(Code d) {
        if (d.nsym == 0) throw new Fail("CODE");
        if (d.nsym == 1) {
            // the only symbol has length 1 and code 0; bit 1 is not a code
            if (readBits(1) == 0) return d.syms[0];
            throw new Fail("CODE");
        }
        return decodeSym(d);
    }

    static void huffBlock(Code lit, Code dist) {
        while (true) {
            int s = decodeSym(lit);
            if (s < 256) {
                emit(s);
                continue;
            }
            if (s == 256) return;

            int len;
            if (s <= 264) {
                len = s - 254;
            } else {
                int q = (s - 265) / 4;
                int r = (s - 265) % 4;
                if (q > 15) throw new Fail("CODE");
                len = (int) (11 + 8 * ((1L << q) - 1) + r * (1L << (q + 1)) + readBits(q + 1));
            }

            int d = decodeDist(dist);
            int distance;
            if (version == 2 && d == 0) {
                if (lastDist == 0) throw new Fail("DISTANCE");
                distance = lastDist;
            } else if (d < 4) {
                distance = d + 1;
            } else {
                int q = (d - 4) / 2;
                int r = (d - 4) % 2;
                distance = (int) (5 + 4 * ((1L << q) - 1) + r * (1L << (q + 1)) + readBits(q + 1));
            }
            if (distance > outLen) throw new Fail("DISTANCE");
            lastDist = distance;

            for (int i = 0; i < len; i++) {
                emit(out[outLen - distance]);
            }
        }
    }

    static void storedBlock() {
        align();
        int n = (int) readBits(16);
        int nc = (int) readBits(16);
        if (nc != (~n & 0xFFFF)) throw new Fail("LENGTH");
        for (int i = 0; i < n; i++) {
            emit((int) readBits(8));
        }
    }

    static void tableBlock() {
        int a = (int) readBits(9) + 257;
        if (a > 512) throw new Fail("TABLE");
        int b = (int) readBits(5) + 1;
        int total = a + b;
        int[] lens = new int[total];
        int p = 0;
        while (p < total) {
            int sym = (int) readBits(4);
            if (sym <= 12) {
                lens[p++] = sym;
            } else if (sym == 13) {
                int c = 3 + (int) readBits(2);
                if (p == 0 || p + c > total) throw new Fail("TABLE");
                int prev = lens[p - 1];
                for (int i = 0; i < c; i++) lens[p++] = prev;
            } else if (sym == 14) {
                int c = 3 + (int) readBits(4);
                if (p + c > total) throw new Fail("TABLE");
                p += c; // zeros
            } else {
                int c = 19 + (int) readBits(7);
                if (p + c > total) throw new Fail("TABLE");
                p += c; // zeros
            }
        }

        int[] litLens = Arrays.copyOfRange(lens, 0, a);
        int[] distLens = Arrays.copyOfRange(lens, a, total);

        if (litLens[256] == 0) throw new Fail("TABLE");
        Code lit = build(litLens);
        if (lit.kraft != 4096) throw new Fail("TABLE");

        Code dist = build(distLens);
        if (dist.nsym == 0 || dist.nsym == 1) {
            // allowed: no symbols, or exactly one symbol with length 1
            if (dist.nsym == 1 && distLens[dist.syms[0]] != 1) throw new Fail("TABLE");
        } else if (dist.kraft != 4096) {
            throw new Fail("TABLE");
        }

        huffBlock(lit, dist);
    }

    static void run() {
        long magic = readBits(16);
        if (magic != 0x5A4B) throw new Fail("MAGIC");
        long v = readBits(8);
        if (v != 1 && v != 2) throw new Fail("VERSION");
        version = (int) v;

        int[] fl = new int[384];
        for (int i = 0; i < 384; i++) fl[i] = i < 256 ? 9 : 8;
        fixedLit = build(fl);
        int[] fd = new int[32];
        Arrays.fill(fd, 5);
        fixedDist = build(fd);

        int last;
        do {
            last = (int) readBits(1);
            int type = (int) readBits(2);
            if (type == 0) {
                storedBlock();
            } else if (type == 1) {
                huffBlock(fixedLit, fixedDist);
            } else if (type == 2) {
                tableBlock();
            } else {
                throw new Fail("TYPE");
            }
        } while (last == 0);

        align();
        long sum = readBits(32);
        int a = 1, b = 0;
        for (int i = 0; i < outLen; i++) {
            a = (a + (out[i] & 0xff)) % 65521;
            b = (b + a * 3) % 65521;
        }
        long computed = (long) b * 65536L + a;
        if (version == 2) computed ^= 0xFFFFFFFFL;
        if (sum != computed) throw new Fail("SUM");

        long size = readBits(32);
        if (size != outLen) throw new Fail("SIZE");

        while (pos < in.length && isWs(in[pos])) pos++;
        if (pos < in.length) {
            nextByte(); // reports HEX if the leftover is not a byte
            throw new Fail("EXTRA");
        }
    }

    static String report() {
        StringBuilder sb = new StringBuilder();
        int h = 0x811c9dc5;
        for (int i = 0; i < outLen; i++) {
            h ^= (out[i] & 0xff);
            h *= 16777619;
        }
        sb.append("OK ").append(outLen).append(' ').append(String.format("%08x", h)).append('\n');

        int n = Math.min(200, outLen);
        int lineLen = 0;
        for (int i = 0; i < n; i++) {
            int x = out[i] & 0xff;
            String t;
            if (x == '\\') t = "\\\\";
            else if (x == 10) t = "\\n";
            else if (x >= 32 && x <= 126) t = String.valueOf((char) x);
            else t = String.format("\\x%02x", x);
            if (lineLen + t.length() > 64) {
                sb.append('\n');
                lineLen = 0;
            }
            sb.append(t);
            lineLen += t.length();
        }
        if (n > 0) sb.append('\n');
        return sb.toString();
    }

    public static void main(String[] args) throws IOException {
        in = System.in.readAllBytes();
        String result;
        try {
            run();
            result = report();
        } catch (Fail f) {
            result = "ERROR " + f.name + "\n";
        }
        System.out.print(result);
        System.out.flush();
    }
}
