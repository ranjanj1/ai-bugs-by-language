import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashMap;
import java.util.Map;
import java.util.PriorityQueue;

public class Main {
    static final long MASK = (1L << 24) - 1;
    static int N;                 // 256 + k: maximum number of token ids
    static byte[][] tok;          // byte string of each token
    static int[][] lists;         // pair index -> words (training) that may contain the pair
    static int[] lsz;             // sizes of lists

    public static void main(String[] args) throws IOException {
        byte[] data = System.in.readAllBytes();

        ArrayList<int[]> lines = new ArrayList<>();
        int st = 0;
        for (int i = 0; i < data.length; i++) {
            if (data[i] == '\n') {
                lines.add(new int[]{st, i});
                st = i + 1;
            }
        }
        if (st < data.length) lines.add(new int[]{st, data.length});
        int nl = lines.size();
        if (nl == 0) return;

        int k = 0;
        {
            int[] hl = lines.get(0);
            String head = new String(data, hl[0], hl[1] - hl[0], StandardCharsets.ISO_8859_1).trim();
            String[] parts = head.split("\\s+");
            if (parts.length >= 2) k = Integer.parseInt(parts[1]);
        }

        int tEnd = 1;
        while (tEnd < nl && !isMarker(data, lines.get(tEnd), '-')) tEnd++;
        int eStart = Math.min(tEnd + 1, nl);
        int eEnd = eStart;
        while (eEnd < nl && !isMarker(data, lines.get(eEnd), '=')) eEnd++;
        int dStart = Math.min(eEnd + 1, nl);

        // ---- word frequencies from training lines ----
        HashMap<String, Integer> freq = new HashMap<>();
        for (int li = 1; li < tEnd; li++) {
            int[] ln = lines.get(li);
            for (int[] wr : words(data, ln[0], ln[1])) {
                freq.merge(new String(data, wr[0], wr[1] - wr[0], StandardCharsets.ISO_8859_1), 1, Integer::sum);
            }
        }
        int W = freq.size();
        int[][] seqs = new int[W][];
        int[] lens = new int[W];
        int[] fr = new int[W];
        int wi = 0;
        for (Map.Entry<String, Integer> en : freq.entrySet()) {
            String key = en.getKey();
            int L = key.length();
            int[] s = new int[L];
            for (int q = 0; q < L; q++) s[q] = key.charAt(q);   // ISO-8859-1: char == byte
            seqs[wi] = s;
            lens[wi] = L;
            fr[wi] = en.getValue();
            wi++;
        }
        freq = null;

        // ---- training ----
        N = 256 + k;
        int NN = N * N;
        int[] cnt = new int[NN];
        lists = new int[NN][];
        lsz = new int[NN];
        for (int w = 0; w < W; w++) {
            int[] s = seqs[w];
            int n = lens[w];
            int f = fr[w];
            for (int q = 0; q + 1 < n; q++) {
                int p = s[q] * N + s[q + 1];
                cnt[p] += f;
                addList(p, w);
            }
        }

        tok = new byte[N][];
        for (int i = 0; i < 256; i++) tok[i] = new byte[]{(byte) i};

        PriorityQueue<Long> pq = new PriorityQueue<>((x, y) -> cmpEntry(x, y));
        for (int p = 0; p < NN; p++) {
            if (cnt[p] >= 2) pq.add(((long) cnt[p] << 24) | p);
        }

        int[] mA = new int[k], mB = new int[k], mC = new int[k];
        int[] dirtyStamp = new int[NN];
        int[] dirty = new int[64];
        int M = 0;
        for (int m = 0; m < k; m++) {
            int bestP = -1, bestC = 0;
            while (!pq.isEmpty()) {
                long e = pq.poll();
                int p = (int) (e & MASK);
                int c = (int) (e >>> 24);
                int actual = cnt[p];
                if (actual <= 0) continue;
                if (actual != c) {
                    pq.add(((long) actual << 24) | p);
                    continue;
                }
                bestP = p;
                bestC = c;
                break;
            }
            if (bestP < 0 || bestC < 2) break;

            int a = bestP / N, b = bestP % N;
            int z = 256 + m;
            mA[m] = a;
            mB[m] = b;
            mC[m] = bestC;
            tok[z] = concat(tok[a], tok[b]);
            M = m + 1;

            int stamp = m + 1;
            int nd = 0;
            int[] L = lists[bestP];
            int ls = lsz[bestP];
            for (int t = 0; t < ls; t++) {
                int w = L[t];
                int[] s = seqs[w];
                int n = lens[w];
                int f = fr[w];
                boolean has = false;
                for (int q = 0; q + 1 < n; q++) {
                    if (s[q] == a && s[q + 1] == b) {
                        has = true;
                        break;
                    }
                }
                if (!has) continue;

                // remove all old adjacent pairs of this word
                for (int q = 0; q + 1 < n; q++) cnt[s[q] * N + s[q + 1]] -= f;

                // replace (a,b) left to right, non-overlapping, in place
                int j = 0, r = 0;
                while (r < n) {
                    if (r + 1 < n && s[r] == a && s[r + 1] == b) {
                        s[j++] = z;
                        r += 2;
                    } else {
                        s[j++] = s[r++];
                    }
                }
                n = j;
                lens[w] = n;

                // add all new adjacent pairs of this word
                for (int q = 0; q + 1 < n; q++) {
                    int x = s[q], y = s[q + 1];
                    int p2 = x * N + y;
                    cnt[p2] += f;
                    if (x == z || y == z) {
                        addList(p2, w);
                        if (dirtyStamp[p2] != stamp) {
                            dirtyStamp[p2] = stamp;
                            if (nd == dirty.length) dirty = Arrays.copyOf(dirty, nd * 2);
                            dirty[nd++] = p2;
                        }
                    }
                }
            }
            lists[bestP] = null;
            lsz[bestP] = 0;

            // pairs involving the new token may have grown: publish their final counts
            for (int d = 0; d < nd; d++) {
                int p2 = dirty[d];
                if (cnt[p2] > 0) pq.add(((long) cnt[p2] << 24) | p2);
            }
        }
        lists = null;
        lsz = null;

        // pair -> merged token (for encoding); reuse the stamp array
        Arrays.fill(dirtyStamp, -1);
        int[] pairTok = dirtyStamp;
        for (int m = 0; m < M; m++) {
            int idx = mA[m] * N + mB[m];
            if (pairTok[idx] < 0) pairTok[idx] = 256 + m;
        }

        StringBuilder out = new StringBuilder();
        for (int m = 0; m < M; m++) {
            out.append(256 + m).append(' ').append(mA[m]).append(' ')
               .append(mB[m]).append(' ').append(mC[m]).append('\n');
        }

        // ---- encoding ----
        for (int li = eStart; li < eEnd; li++) {
            int[] ln = lines.get(li);
            boolean firstId = true;
            for (int[] wr : words(data, ln[0], ln[1])) {
                int len = wr[1] - wr[0];
                int[] s = new int[len];
                for (int q = 0; q < len; q++) s[q] = data[wr[0] + q] & 0xFF;
                int cur = len;
                while (true) {
                    int best = Integer.MAX_VALUE;
                    for (int q = 0; q + 1 < cur; q++) {
                        int rk = pairTok[s[q] * N + s[q + 1]];
                        if (rk >= 0 && rk < best) best = rk;
                    }
                    if (best == Integer.MAX_VALUE) break;
                    int a = mA[best - 256], b = mB[best - 256];
                    int j = 0, q2 = 0;
                    while (q2 < cur) {
                        if (q2 + 1 < cur && s[q2] == a && s[q2 + 1] == b) {
                            s[j++] = best;
                            q2 += 2;
                        } else {
                            s[j++] = s[q2++];
                        }
                    }
                    cur = j;
                }
                for (int q = 0; q < cur; q++) {
                    if (!firstId) out.append(' ');
                    out.append(s[q]);
                    firstId = false;
                }
            }
            out.append('\n');
        }

        // ---- decoding ----
        ByteArrayOutputStream bo = new ByteArrayOutputStream();
        for (int li = dStart; li < nl; li++) {
            int[] ln = lines.get(li);
            bo.reset();
            boolean bad = false;
            int pos = ln[0];
            int end = ln[1];
            while (pos < end) {
                if (data[pos] == ' ') {
                    pos++;
                    continue;
                }
                long val = 0;
                boolean digits = true;
                while (pos < end && data[pos] != ' ') {
                    int c = data[pos] - '0';
                    if (c < 0 || c > 9) digits = false;
                    else val = Math.min(val * 10 + c, 1_000_000_000_000L);
                    pos++;
                }
                if (!digits || val >= 256 + M) {
                    bad = true;
                    break;
                }
                byte[] t = tok[(int) val];
                bo.write(t, 0, t.length);
            }
            if (bad) {
                out.append("BAD\n");
            } else {
                byte[] bytes = bo.toByteArray();
                decodeUtf8(bytes, bytes.length, out);
                out.append('\n');
            }
        }

        System.out.write(out.toString().getBytes(StandardCharsets.UTF_8));
        System.out.flush();
    }

    // Ordering of heap entries: count descending, then first token (bytes, then id) ascending,
    // then second token (bytes, then id) ascending.
    static int cmpEntry(long e1, long e2) {
        long c1 = e1 >>> 24, c2 = e2 >>> 24;
        if (c1 != c2) return c1 > c2 ? -1 : 1;
        int p1 = (int) (e1 & MASK), p2 = (int) (e2 & MASK);
        if (p1 == p2) return 0;
        int a1 = p1 / N, b1 = p1 % N, a2 = p2 / N, b2 = p2 % N;
        int r = cmpTok(a1, a2);
        if (r != 0) return r;
        return cmpTok(b1, b2);
    }

    static int cmpTok(int x, int y) {
        if (x == y) return 0;
        int r = Arrays.compareUnsigned(tok[x], tok[y]);
        if (r != 0) return r;
        return Integer.compare(x, y);
    }

    static void addList(int p, int w) {
        int sz = lsz[p];
        if (sz > 0 && lists[p][sz - 1] == w) return;
        int[] arr = lists[p];
        if (arr == null) {
            arr = new int[2];
            lists[p] = arr;
        } else if (sz == arr.length) {
            arr = Arrays.copyOf(arr, sz * 2);
            lists[p] = arr;
        }
        arr[sz] = w;
        lsz[p] = sz + 1;
    }

    static byte[] concat(byte[] x, byte[] y) {
        byte[] r = Arrays.copyOf(x, x.length + y.length);
        System.arraycopy(y, 0, r, x.length, y.length);
        return r;
    }

    // Splits data[s..e) into words: every space starts a new word; the first word
    // runs from the start of the line to the first space (if the line does not start with one).
    static ArrayList<int[]> words(byte[] d, int s, int e) {
        ArrayList<int[]> res = new ArrayList<>();
        if (e <= s) return res;
        int start = s;
        for (int i = s + 1; i < e; i++) {
            if (d[i] == ' ') {
                res.add(new int[]{start, i});
                start = i;
            }
        }
        res.add(new int[]{start, e});
        return res;
    }

    static boolean isMarker(byte[] d, int[] r, char c) {
        int s = r[0], e = r[1];
        while (e > s && (d[e - 1] == ' ' || d[e - 1] == '\t' || d[e - 1] == '\r')) e--;
        while (s < e && (d[s] == ' ' || d[s] == '\t')) s++;
        if (e - s != 3) return false;
        return d[s] == c && d[s + 1] == c && d[s + 2] == c;
    }

    // UTF-8 decoding with maximal-subpart replacement (WHATWG style).
    static void decodeUtf8(byte[] buf, int len, StringBuilder sb) {
        int i = 0;
        while (i < len) {
            int b = buf[i] & 0xFF;
            if (b < 0x80) {
                emit(sb, b);
                i++;
                continue;
            }
            int need, cp, lo = 0x80, hi = 0xBF;
            if (b >= 0xC2 && b <= 0xDF) {
                need = 1;
                cp = b & 0x1F;
            } else if (b >= 0xE0 && b <= 0xEF) {
                need = 2;
                cp = b & 0x0F;
                if (b == 0xE0) lo = 0xA0;
                if (b == 0xED) hi = 0x9F;
            } else if (b >= 0xF0 && b <= 0xF4) {
                need = 3;
                cp = b & 0x07;
                if (b == 0xF0) lo = 0x90;
                if (b == 0xF4) hi = 0x8F;
            } else {
                sb.append('�');
                i++;
                continue;
            }
            int j = i + 1;
            boolean ok = true;
            for (int q = 0; q < need; q++) {
                if (j >= len) {
                    ok = false;
                    break;
                }
                int c = buf[j] & 0xFF;
                if (c < lo || c > hi) {
                    ok = false;
                    break;
                }
                cp = (cp << 6) | (c & 0x3F);
                lo = 0x80;
                hi = 0xBF;
                j++;
            }
            if (ok) {
                emit(sb, cp);
            } else {
                sb.append('�');
            }
            i = j;
        }
    }

    static void emit(StringBuilder sb, int cp) {
        if (cp == 10) sb.append("\\n");
        else if (cp == 13) sb.append("\\r");
        else if (cp == 9) sb.append("\\t");
        else sb.appendCodePoint(cp);
    }
}
