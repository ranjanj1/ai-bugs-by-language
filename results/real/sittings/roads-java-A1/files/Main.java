import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.Arrays;

public class Main {
    static final long INF = Long.MAX_VALUE / 4;
    static final int DAY = 1440;

    static int N;
    static int[] head, nxt, eTo;
    static long[] eMin, eToll;
    static int[] eOF, eOT, eSF, eST, eSP;
    static boolean[] eSlow;
    static int E = 0;

    static String[] tok;
    static int pos = 0;

    // Binary min-heap ordered by arrival time t; payload is (cost, roads, node).
    static final class Heap {
        long[] kt = new long[1 << 16];
        long[] kc = new long[1 << 16];
        int[] kk = new int[1 << 16];
        int[] kv = new int[1 << 16];
        int size = 0;
        long tT, tC;
        int tK, tV;

        void push(long t, long c, int k, int v) {
            if (size == kt.length) {
                int n = kt.length * 2;
                kt = Arrays.copyOf(kt, n);
                kc = Arrays.copyOf(kc, n);
                kk = Arrays.copyOf(kk, n);
                kv = Arrays.copyOf(kv, n);
            }
            int i = size++;
            while (i > 0) {
                int p = (i - 1) >>> 1;
                if (kt[p] <= t) break;
                kt[i] = kt[p];
                kc[i] = kc[p];
                kk[i] = kk[p];
                kv[i] = kv[p];
                i = p;
            }
            kt[i] = t;
            kc[i] = c;
            kk[i] = k;
            kv[i] = v;
        }

        void pop() {
            tT = kt[0];
            tC = kc[0];
            tK = kk[0];
            tV = kv[0];
            size--;
            if (size == 0) return;
            long t = kt[size], c = kc[size];
            int k = kk[size], v = kv[size];
            int i = 0;
            while (true) {
                int l = 2 * i + 1;
                if (l >= size) break;
                int r = l + 1;
                int m = (r < size && kt[r] < kt[l]) ? r : l;
                if (kt[m] >= t) break;
                kt[i] = kt[m];
                kc[i] = kc[m];
                kk[i] = kk[m];
                kv[i] = kv[m];
                i = m;
            }
            kt[i] = t;
            kc[i] = c;
            kk[i] = k;
            kv[i] = v;
        }
    }

    static void addEdge(int u, int v, long mins, long toll, int of, int ot,
                        int sf, int st, int sp, boolean slow) {
        int e = E++;
        eTo[e] = v;
        eMin[e] = mins;
        eToll[e] = toll;
        eOF[e] = of;
        eOT[e] = ot;
        eSF[e] = sf;
        eST[e] = st;
        eSP[e] = sp;
        eSlow[e] = slow;
        nxt[e] = head[u];
        head[u] = e;
    }

    // Is tod in the window [from, to) with wrap-around; from == to means always.
    static boolean inWin(int tod, int from, int to) {
        if (from == to) return true;
        if (from < to) return tod >= from && tod < to;
        return tod >= from || tod < to;
    }

    static int mod(int x) {
        x %= DAY;
        if (x < 0) x += DAY;
        return x;
    }

    // Arrival at the far end if we depart at absolute time T (must be feasible).
    static long cand(int e, long T) {
        int tod = (int) (T % DAY);
        if (!inWin(tod, eOF[e], eOT[e])) return INF;
        long d = eMin[e];
        if (eSlow[e] && inWin(tod, eSF[e], eST[e])) {
            d = (eMin[e] * (100 + eSP[e]) + 99) / 100; // ceil
        }
        return T + d;
    }

    // Earliest arrival over an edge when we reach its start at absolute time t (waiting allowed).
    // The optimal departure is t itself or the first time >= t at a breakpoint time-of-day.
    static long arrive(int e, long t) {
        int tod = (int) (t % DAY);
        long best = cand(e, t);
        best = Math.min(best, cand(e, t + mod(eOF[e] - tod)));
        best = Math.min(best, cand(e, t + mod(eOT[e] - tod)));
        best = Math.min(best, cand(e, t + mod(eSF[e] - tod)));
        best = Math.min(best, cand(e, t + mod(eST[e] - tod)));
        return best;
    }

    // Unconstrained: only earliest arrival matters.
    static String simple(int s, int d, long start, boolean[] avoid, Heap h) {
        long[] dist = new long[N + 1];
        Arrays.fill(dist, INF);
        dist[s] = start;
        h.size = 0;
        h.push(start, 0, 0, s);
        while (h.size > 0) {
            h.pop();
            long t = h.tT;
            int v = h.tV;
            if (t > dist[v]) continue;
            if (v == d) return Long.toString(t);
            for (int e = head[v]; e != -1; e = nxt[e]) {
                int w = eTo[e];
                if (avoid[w]) continue;
                long nt = arrive(e, t);
                if (nt < dist[w]) {
                    dist[w] = nt;
                    h.push(nt, 0, 0, w);
                }
            }
        }
        return "NO";
    }

    // Constrained: labels (arrival, toll, roads). Pareto dominance per node over (toll, roads),
    // which is valid because labels are popped in nondecreasing arrival time.
    static String constrained(int s, int d, long start, long budget, int K,
                              boolean[] avoid, Heap h) {
        int W = K + 1;
        long[] best = new long[(N + 1) * W];
        Arrays.fill(best, INF); // best[v*W + j] = min toll over accepted labels at v with roads <= j
        h.size = 0;
        h.push(start, 0, 0, s);
        boolean have = false;
        long ansT = 0, ansC = 0;
        int ansK = 0;
        while (h.size > 0) {
            h.pop();
            long t = h.tT, c = h.tC;
            int k = h.tK, v = h.tV;
            if (have && t > ansT) break;
            int base = v * W;
            if (best[base + k] <= c) continue; // dominated by an accepted label
            for (int j = k; j < W; j++) {
                if (best[base + j] > c) best[base + j] = c;
            }
            if (v == d) {
                if (!have) {
                    have = true;
                    ansT = t;
                    ansC = c;
                    ansK = k;
                } else if (t == ansT && (c < ansC || (c == ansC && k < ansK))) {
                    ansC = c;
                    ansK = k;
                }
                continue; // a trip ends at d; never expand from d
            }
            if (have && t >= ansT) continue;
            for (int e = head[v]; e != -1; e = nxt[e]) {
                int w = eTo[e];
                if (avoid[w]) continue;
                long nc = c + eToll[e];
                if (budget >= 0 && nc > budget) continue;
                int nk = k + 1;
                if (nk > K) continue;
                if (best[w * W + nk] <= nc) continue;
                long nt = arrive(e, t);
                if (have && nt > ansT) continue;
                h.push(nt, nc, nk, w);
            }
        }
        if (!have) return "NO";
        return ansT + " " + ansC + " " + ansK;
    }

    public static void main(String[] args) throws IOException {
        byte[] data = System.in.readAllBytes();
        tok = new String(data, StandardCharsets.US_ASCII).trim().split("\\s+");
        N = Integer.parseInt(tok[pos++]);
        int M = Integer.parseInt(tok[pos++]);
        int Q = Integer.parseInt(tok[pos++]);

        int cap = 2 * M;
        head = new int[N + 1];
        Arrays.fill(head, -1);
        nxt = new int[cap];
        eTo = new int[cap];
        eMin = new long[cap];
        eToll = new long[cap];
        eOF = new int[cap];
        eOT = new int[cap];
        eSF = new int[cap];
        eST = new int[cap];
        eSP = new int[cap];
        eSlow = new boolean[cap];

        for (int i = 0; i < M; i++) {
            pos++; // "R"
            int a = Integer.parseInt(tok[pos++]);
            int b = Integer.parseInt(tok[pos++]);
            long mins = Long.parseLong(tok[pos++]);
            long toll = Long.parseLong(tok[pos++]);
            int of = 0, ot = 0, sf = 0, st = 0, sp = 0;
            boolean slow = false, oneway = false;
            while (pos < tok.length) {
                String p = tok[pos];
                if (p.equals("OPEN")) {
                    of = Integer.parseInt(tok[pos + 1]);
                    ot = Integer.parseInt(tok[pos + 2]);
                    pos += 3;
                } else if (p.equals("SLOW")) {
                    sf = Integer.parseInt(tok[pos + 1]);
                    st = Integer.parseInt(tok[pos + 2]);
                    sp = Integer.parseInt(tok[pos + 3]);
                    slow = true;
                    pos += 4;
                } else if (p.equals("ONEWAY")) {
                    oneway = true;
                    pos++;
                } else {
                    break;
                }
            }
            if (a == b) continue; // self-loops never help
            addEdge(a, b, mins, toll, of, ot, sf, st, sp, slow);
            if (!oneway) addEdge(b, a, mins, toll, of, ot, sf, st, sp, slow);
        }

        Heap h = new Heap();
        StringBuilder sb = new StringBuilder();
        for (int q = 0; q < Q; q++) {
            pos++; // "Q"
            int s = Integer.parseInt(tok[pos++]);
            int d = Integer.parseInt(tok[pos++]);
            long start = Long.parseLong(tok[pos++]);
            long budget = Long.parseLong(tok[pos++]);
            int maxr = Integer.parseInt(tok[pos++]);
            boolean[] avoid = new boolean[N + 1];
            if (pos < tok.length && tok[pos].equals("AVOID")) {
                pos++;
                while (pos < tok.length && Character.isDigit(tok[pos].charAt(0))) {
                    avoid[Integer.parseInt(tok[pos++])] = true;
                }
            }
            boolean unconstrained = budget < 0 && maxr < 0;
            String ans;
            if (avoid[s] || avoid[d]) {
                ans = "NO";
            } else if (s == d) {
                ans = unconstrained ? Long.toString(start) : start + " 0 0";
            } else if (unconstrained) {
                ans = simple(s, d, start, avoid, h);
            } else {
                // maxroads is always given when budget is; the cap 10 is only a fallback.
                int K = maxr >= 1 ? maxr : 10;
                ans = constrained(s, d, start, budget, K, avoid, h);
            }
            sb.append(ans).append('\n');
        }
        System.out.print(sb);
    }
}
