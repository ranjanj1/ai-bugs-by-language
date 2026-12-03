import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Comparator;
import java.util.HashMap;
import java.util.List;
import java.util.PriorityQueue;

public class Main {

    record Entry(int c, int a, int b) {}

    static final class IntList {
        int[] a = new int[4];
        int size;

        void add(int v) {
            if (size == a.length) a = Arrays.copyOf(a, size * 2);
            a[size++] = v;
        }
    }

    static int T;                 // capacity of token ids (256 + k)
    static byte[][] tokBytes;     // byte string of every token
    static IntList[] occ;         // pair index -> unique words that may contain it

    // Token order: byte string (unsigned, prefix smaller), then id.
    static int cmpTok(int x, int y) {
        if (x == y) return 0;
        int c = Arrays.compareUnsigned(tokBytes[x], tokBytes[y]);
        if (c != 0) return c;
        return Integer.compare(x, y);
    }

    // Best first: larger count, then smaller first token, then smaller second token.
    static final Comparator<Entry> ORDER = (e1, e2) -> {
        if (e1.c() != e2.c()) return Integer.compare(e2.c(), e1.c());
        int r = cmpTok(e1.a(), e2.a());
        if (r != 0) return r;
        return cmpTok(e1.b(), e2.b());
    };

    static void addOcc(int p, int u) {
        IntList l = occ[p];
        if (l == null) {
            l = new IntList();
            occ[p] = l;
        }
        if (l.size > 0 && l.a[l.size - 1] == u) return;
        l.add(u);
    }

    // Lines without their '\n'. A final segment without '\n' counts only if non-empty.
    static List<byte[]> splitLines(byte[] d) {
        List<byte[]> res = new ArrayList<>();
        int start = 0;
        for (int i = 0; i < d.length; i++) {
            if (d[i] == '\n') {
                res.add(Arrays.copyOfRange(d, start, i));
                start = i + 1;
            }
        }
        if (start < d.length) res.add(Arrays.copyOfRange(d, start, d.length));
        return res;
    }

    static boolean isMarker(byte[] ln, byte ch) {
        int n = ln.length;
        if (n > 0 && ln[n - 1] == '\r') n--;
        return n == 3 && ln[0] == ch && ln[1] == ch && ln[2] == ch;
    }

    // A word is a space plus the characters up to the next space; each space starts a new word.
    static List<byte[]> splitWords(byte[] line) {
        List<byte[]> res = new ArrayList<>();
        int n = line.length, start = 0;
        for (int i = 0; i < n; i++) {
            if (line[i] == ' ' && i != start) {
                res.add(Arrays.copyOfRange(line, start, i));
                start = i;
            }
        }
        if (n > start) res.add(Arrays.copyOfRange(line, start, n));
        return res;
    }

    static int[] encodeWord(byte[] w, int[] rank, int[] la, int[] lb) {
        int len = w.length;
        int[] s = new int[len];
        for (int i = 0; i < len; i++) s[i] = w[i] & 0xFF;
        while (true) {
            int best = Integer.MAX_VALUE;
            for (int i = 0; i + 1 < len; i++) {
                int r = rank[s[i] * T + s[i + 1]];
                if (r >= 0 && r < best) best = r;
            }
            if (best == Integer.MAX_VALUE) break;
            int A = la[best - 256], B = lb[best - 256];
            int i = 0, j = 0;
            while (i < len) {
                if (i + 1 < len && s[i] == A && s[i + 1] == B) {
                    s[j++] = best;
                    i += 2;
                } else {
                    s[j++] = s[i++];
                }
            }
            len = j;
        }
        return Arrays.copyOf(s, len);
    }

    static void emitByte(ByteArrayOutputStream out, int c) {
        if (c == '\n') {
            out.write('\\');
            out.write('n');
        } else if (c == '\r') {
            out.write('\\');
            out.write('r');
        } else if (c == '\t') {
            out.write('\\');
            out.write('t');
        } else {
            out.write(c);
        }
    }

    static final byte[] FFFD = {(byte) 0xEF, (byte) 0xBF, (byte) 0xBD};

    // UTF-8 decoding; each maximal invalid part (valid prefix of a character, or one byte) gives one U+FFFD.
    static void decodeUtf8(byte[] b, ByteArrayOutputStream out) {
        int n = b.length, i = 0;
        while (i < n) {
            int c = b[i] & 0xFF;
            if (c < 0x80) {
                emitByte(out, c);
                i++;
                continue;
            }
            int need, lo = 0x80, hi = 0xBF;
            if (c >= 0xC2 && c <= 0xDF) {
                need = 1;
            } else if (c >= 0xE0 && c <= 0xEF) {
                need = 2;
                if (c == 0xE0) lo = 0xA0;
                if (c == 0xED) hi = 0x9F;
            } else if (c >= 0xF0 && c <= 0xF4) {
                need = 3;
                if (c == 0xF0) lo = 0x90;
                if (c == 0xF4) hi = 0x8F;
            } else {
                out.writeBytes(FFFD);
                i++;
                continue;
            }
            int j = i + 1, k = 0;
            boolean ok = true;
            while (k < need) {
                if (j >= n) {
                    ok = false;
                    break;
                }
                int d = b[j] & 0xFF;
                int l = (k == 0) ? lo : 0x80, h = (k == 0) ? hi : 0xBF;
                if (d < l || d > h) {
                    ok = false;
                    break;
                }
                j++;
                k++;
            }
            if (!ok) {
                out.writeBytes(FFFD);
                i = j;
            } else {
                out.write(b, i, j - i);
                i = j;
            }
        }
    }

    static void decodeLine(byte[] ln, int numTokens, ByteArrayOutputStream out) {
        int n = ln.length;
        if (n > 0 && ln[n - 1] == '\r') n--;
        ByteArrayOutputStream bytes = new ByteArrayOutputStream();
        boolean bad = false;
        int i = 0;
        while (i < n && !bad) {
            while (i < n && ln[i] == ' ') i++;
            if (i >= n) break;
            int st = i;
            while (i < n && ln[i] != ' ') i++;
            if (i - st > 9) {
                bad = true;
                break;
            }
            int v = 0;
            for (int q = st; q < i; q++) {
                int d = ln[q] - '0';
                if (d < 0 || d > 9) {
                    bad = true;
                    break;
                }
                v = v * 10 + d;
            }
            if (bad) break;
            if (v >= numTokens) {
                bad = true;
                break;
            }
            bytes.writeBytes(tokBytes[v]);
        }
        if (bad) {
            out.writeBytes("BAD".getBytes(StandardCharsets.US_ASCII));
        } else {
            decodeUtf8(bytes.toByteArray(), out);
        }
        out.write('\n');
    }

    static void puts(ByteArrayOutputStream out, String s) {
        out.writeBytes(s.getBytes(StandardCharsets.ISO_8859_1));
    }

    public static void main(String[] args) throws IOException {
        byte[] data = System.in.readAllBytes();
        List<byte[]> lines = splitLines(data);

        int k = 0, idx = 0;
        if (!lines.isEmpty()) {
            String[] p = new String(lines.get(0), StandardCharsets.ISO_8859_1).trim().split("\\s+");
            if (p.length >= 2) k = Integer.parseInt(p[1]);
            idx = 1;
        }

        List<byte[]> trainLines = new ArrayList<>();
        List<byte[]> encLines = new ArrayList<>();
        List<byte[]> decLines = new ArrayList<>();
        int phase = 0;
        for (; idx < lines.size(); idx++) {
            byte[] ln = lines.get(idx);
            if (phase == 0) {
                if (isMarker(ln, (byte) '-')) {
                    phase = 1;
                } else {
                    trainLines.add(ln);
                }
            } else if (phase == 1) {
                if (isMarker(ln, (byte) '=')) {
                    phase = 2;
                } else {
                    encLines.add(ln);
                }
            } else {
                decLines.add(ln);
            }
        }

        // Distinct training words with their number of occurrences.
        HashMap<String, Integer> idMap = new HashMap<>();
        List<byte[]> uw = new ArrayList<>();
        int[] freqArr = new int[1024];
        for (byte[] ln : trainLines) {
            for (byte[] w : splitWords(ln)) {
                String key = new String(w, StandardCharsets.ISO_8859_1);
                Integer id = idMap.get(key);
                if (id == null) {
                    id = uw.size();
                    idMap.put(key, id);
                    uw.add(w);
                    if (id >= freqArr.length) freqArr = Arrays.copyOf(freqArr, freqArr.length * 2);
                }
                freqArr[id]++;
            }
        }
        idMap = null;
        int U = uw.size();
        int[] freq = Arrays.copyOf(freqArr, U);
        int[][] wseq = new int[U][];
        int[] wlen = new int[U];
        for (int u = 0; u < U; u++) {
            byte[] w = uw.get(u);
            int[] s = new int[w.length];
            for (int i = 0; i < w.length; i++) s[i] = w[i] & 0xFF;
            wseq[u] = s;
            wlen[u] = w.length;
        }

        T = 256 + k;
        tokBytes = new byte[T][];
        for (int i = 0; i < 256; i++) tokBytes[i] = new byte[]{(byte) i};

        int[] cnt = new int[T * T];
        int[] pairStamp = new int[T * T];
        int[] wStamp = new int[U];
        occ = new IntList[T * T];
        for (int u = 0; u < U; u++) {
            int[] s = wseq[u];
            for (int i = 0; i + 1 < wlen[u]; i++) {
                int p = s[i] * T + s[i + 1];
                cnt[p] += freq[u];
                addOcc(p, u);
            }
        }

        // Invariant: every pair with count > 0 has a queue entry with its current count.
        PriorityQueue<Entry> pq = new PriorityQueue<>(ORDER);
        for (int a = 0; a < 256; a++) {
            for (int b = 0; b < 256; b++) {
                int p = a * T + b;
                if (cnt[p] > 0) pq.add(new Entry(cnt[p], a, b));
            }
        }

        int[] la = new int[k], lb = new int[k], lc = new int[k];
        int L = 0;
        IntList touchedP = new IntList(), touchedOld = new IntList();
        for (int it = 0; it < k; it++) {
            Entry best = null;
            while (!pq.isEmpty()) {
                Entry e = pq.peek();
                if (cnt[e.a() * T + e.b()] == e.c()) {
                    best = e;
                    break;
                }
                pq.poll();
            }
            if (best == null || best.c() < 2) break;
            pq.poll();

            int a = best.a(), b = best.b(), n = 256 + it;
            int P = a * T + b;
            IntList list = occ[P];
            occ[P] = null;
            la[L] = a;
            lb[L] = b;
            lc[L] = best.c();
            L++;
            tokBytes[n] = Arrays.copyOf(tokBytes[a], tokBytes[a].length + tokBytes[b].length);
            System.arraycopy(tokBytes[b], 0, tokBytes[n], tokBytes[a].length, tokBytes[b].length);

            int st = it + 1;
            touchedP.size = 0;
            touchedOld.size = 0;
            if (list != null) {
                for (int li = 0; li < list.size; li++) {
                    int u = list.a[li];
                    if (wStamp[u] == st) continue;
                    wStamp[u] = st;
                    int[] s = wseq[u];
                    int len = wlen[u];
                    int f = freq[u];
                    for (int i = 0; i + 1 < len; i++) {
                        int p = s[i] * T + s[i + 1];
                        if (pairStamp[p] != st) {
                            pairStamp[p] = st;
                            touchedP.add(p);
                            touchedOld.add(cnt[p]);
                        }
                        cnt[p] -= f;
                    }
                    int i = 0, j = 0;
                    while (i < len) {
                        if (i + 1 < len && s[i] == a && s[i + 1] == b) {
                            s[j++] = n;
                            i += 2;
                        } else {
                            s[j++] = s[i++];
                        }
                    }
                    len = j;
                    wlen[u] = len;
                    for (i = 0; i + 1 < len; i++) {
                        int x = s[i], y = s[i + 1];
                        int p = x * T + y;
                        if (pairStamp[p] != st) {
                            pairStamp[p] = st;
                            touchedP.add(p);
                            touchedOld.add(cnt[p]);
                        }
                        cnt[p] += f;
                        if (x == n || y == n) addOcc(p, u);
                    }
                }
            }
            for (int t = 0; t < touchedP.size; t++) {
                int p = touchedP.a[t];
                if (cnt[p] != touchedOld.a[t] && cnt[p] > 0) {
                    pq.add(new Entry(cnt[p], p / T, p % T));
                }
            }
        }
        occ = null;
        cnt = null;
        pairStamp = null;

        ByteArrayOutputStream out = new ByteArrayOutputStream();
        for (int i = 0; i < L; i++) {
            puts(out, (256 + i) + " " + la[i] + " " + lb[i] + " " + lc[i] + "\n");
        }

        int[] rank = new int[T * T];
        Arrays.fill(rank, -1);
        for (int i = 0; i < L; i++) rank[la[i] * T + lb[i]] = 256 + i;

        for (byte[] ln : encLines) {
            boolean first = true;
            for (byte[] w : splitWords(ln)) {
                for (int t : encodeWord(w, rank, la, lb)) {
                    if (!first) out.write(' ');
                    first = false;
                    puts(out, Integer.toString(t));
                }
            }
            out.write('\n');
        }

        int numTokens = 256 + L;
        for (byte[] ln : decLines) {
            decodeLine(ln, numTokens, out);
        }

        System.out.write(out.toByteArray());
        System.out.flush();
    }
}
