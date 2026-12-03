import java.io.*;
import java.nio.charset.StandardCharsets;
import java.util.*;

public class Main {
    // ---- road data ----
    static int[] rMin, rOF, rOT, rSF, rST, rPct;
    static long[] rToll;
    static int[] adjStart, arcRoad, arcTo;

    // ---- per-query work arrays ----
    static boolean[] avoid;
    static int[] head;
    static long[] bestT;

    // ---- labels (state = town reached at time T with toll C and R roads) ----
    static long[] lT, lC;
    static int[] lR, lN, lNext;
    static int lCount;

    // ---- binary heap of label ids, ordered by (T, C, R) ----
    static int[] heap;
    static int heapSize;

    public static void main(String[] args) throws IOException {
        byte[] data = System.in.readAllBytes();
        ArrayList<String> tk = new ArrayList<>();
        int n = data.length, i = 0;
        while (i < n) {
            while (i < n && data[i] <= ' ') i++;
            if (i >= n) break;
            int st = i;
            while (i < n && data[i] > ' ') i++;
            tk.add(new String(data, st, i - st, StandardCharsets.US_ASCII));
        }

        int p = 0;
        int N = Integer.parseInt(tk.get(p++));
        int M = Integer.parseInt(tk.get(p++));
        int Q = Integer.parseInt(tk.get(p++));

        int[] ra = new int[M], rb = new int[M];
        rMin = new int[M];
        rToll = new long[M];
        rOF = new int[M];
        rOT = new int[M];
        rSF = new int[M];
        rST = new int[M];
        rPct = new int[M];
        boolean[] one = new boolean[M];

        for (int r = 0; r < M; r++) {
            p++; // 'R'
            ra[r] = Integer.parseInt(tk.get(p++));
            rb[r] = Integer.parseInt(tk.get(p++));
            rMin[r] = Integer.parseInt(tk.get(p++));
            rToll[r] = Long.parseLong(tk.get(p++));
            while (p < tk.size()) {
                String w = tk.get(p);
                if (w.equalsIgnoreCase("OPEN")) {
                    rOF[r] = Integer.parseInt(tk.get(p + 1));
                    rOT[r] = Integer.parseInt(tk.get(p + 2));
                    p += 3;
                } else if (w.equalsIgnoreCase("SLOW")) {
                    rSF[r] = Integer.parseInt(tk.get(p + 1));
                    rST[r] = Integer.parseInt(tk.get(p + 2));
                    rPct[r] = Integer.parseInt(tk.get(p + 3));
                    p += 4;
                } else if (w.equalsIgnoreCase("ONEWAY")) {
                    one[r] = true;
                    p++;
                } else {
                    break;
                }
            }
        }

        // adjacency (CSR) of directed arcs; self-loops never help, skip them
        int[] deg = new int[N + 2];
        for (int r = 0; r < M; r++) {
            if (ra[r] == rb[r]) continue;
            deg[ra[r]]++;
            if (!one[r]) deg[rb[r]]++;
        }
        adjStart = new int[N + 2];
        for (int v = 1; v <= N; v++) adjStart[v + 1] = adjStart[v] + deg[v];
        int E = adjStart[N + 1];
        arcRoad = new int[E];
        arcTo = new int[E];
        int[] pos = Arrays.copyOf(adjStart, N + 2);
        for (int r = 0; r < M; r++) {
            if (ra[r] == rb[r]) continue;
            arcRoad[pos[ra[r]]] = r;
            arcTo[pos[ra[r]]] = rb[r];
            pos[ra[r]]++;
            if (!one[r]) {
                arcRoad[pos[rb[r]]] = r;
                arcTo[pos[rb[r]]] = ra[r];
                pos[rb[r]]++;
            }
        }

        avoid = new boolean[N + 1];
        head = new int[N + 1];
        bestT = new long[N + 1];
        heap = new int[1 << 16];
        lT = new long[1 << 16];
        lC = new long[1 << 16];
        lR = new int[1 << 16];
        lN = new int[1 << 16];
        lNext = new int[1 << 16];

        StringBuilder out = new StringBuilder();
        for (int q = 0; q < Q; q++) {
            p++; // 'Q'
            int s = Integer.parseInt(tk.get(p++));
            int d = Integer.parseInt(tk.get(p++));
            long start = Long.parseLong(tk.get(p++));
            long budget = Long.parseLong(tk.get(p++));
            int k = Integer.parseInt(tk.get(p++));
            ArrayList<Integer> av = new ArrayList<>();
            if (p < tk.size() && tk.get(p).equalsIgnoreCase("AVOID")) {
                p++;
                while (p < tk.size() && Character.isDigit(tk.get(p).charAt(0))) {
                    int t = Integer.parseInt(tk.get(p++));
                    avoid[t] = true;
                    av.add(t);
                }
            }
            out.append(solve(s, d, start, budget, k)).append('\n');
            for (int t : av) avoid[t] = false;
        }
        System.out.print(out);
    }

    /**
     * Earliest arrival at d from s, leaving no earlier than start, with toll <= budget
     * (budget -1 = any) and roads <= k (k -1 = any). Ties: min toll, then min roads.
     *
     * Label-setting over (T, C, R) with Pareto dominance per town. Labels are popped in
     * lexicographic (T, C, R) order, so the first label popped at d is the answer.
     * When neither limit is given, C and R are not tracked and this is plain Dijkstra.
     */
    static String solve(int s, int d, long start, long budget, int k) {
        if (avoid[s] || avoid[d]) return "NO";
        boolean tracked = budget != -1 || k != -1;
        long B = budget == -1 ? Long.MAX_VALUE : budget;
        int K = k == -1 ? Integer.MAX_VALUE : k;

        Arrays.fill(head, -1);
        Arrays.fill(bestT, Long.MAX_VALUE);
        lCount = 0;
        heapSize = 0;

        int init = newLabel(start, 0, 0, s);
        bestT[s] = start;
        hpush(init);

        int ans = -1;
        while (heapSize > 0) {
            int L = hpop();
            int v = lN[L];
            long T = lT[L], C = lC[L];
            int R = lR[L];
            if (dominated(v, T, C, R)) continue;
            lNext[L] = head[v];
            head[v] = L;
            if (v == d) {
                ans = L;
                break;
            }
            for (int idx = adjStart[v]; idx < adjStart[v + 1]; idx++) {
                int u = arcTo[idx];
                if (avoid[u]) continue;
                int r = arcRoad[idx];
                long nC = C;
                int nR = R;
                if (tracked) {
                    nC = C + rToll[r];
                    nR = R + 1;
                    if (nC > B || nR > K) continue;
                }
                long A = arrive(r, T);
                if (!tracked) {
                    if (A >= bestT[u]) continue;
                    bestT[u] = A;
                }
                if (dominated(u, A, nC, nR)) continue;
                hpush(newLabel(A, nC, nR, u));
            }
        }

        if (ans < 0) return "NO";
        if (!tracked) return Long.toString(lT[ans]);
        return lT[ans] + " " + lC[ans] + " " + lR[ans];
    }

    /** True if a settled label at town v has T<=T, C<=C, R<=R. */
    static boolean dominated(int v, long T, long C, int R) {
        for (int S = head[v]; S != -1; S = lNext[S]) {
            if (lT[S] <= T && lC[S] <= C && lR[S] <= R) return true;
        }
        return false;
    }

    /**
     * Earliest arrival over road r when ready at its start town at time T, waiting allowed.
     * The best departure is T or the first occurrence >= T of a boundary time of the road
     * (open start, slow start, slow end); arrival is a function of time of day only.
     */
    static long arrive(int r, long T) {
        int tod0 = (int) (T % 1440);
        long base = T - tod0;
        long best = at(r, T, tod0, Long.MAX_VALUE);
        best = cand(r, base, T, rOF[r], best);
        best = cand(r, base, T, rSF[r], best);
        best = cand(r, base, T, rST[r], best);
        return best;
    }

    static long cand(int r, long base, long T, int b, long best) {
        long t = base + b;
        if (t < T) t += 1440;
        return at(r, t, b, best);
    }

    /** Arrival if departing at absolute time t (time of day tod), or best if closed. */
    static long at(int r, long t, int tod, long best) {
        int oF = rOF[r], oT = rOT[r];
        boolean open;
        if (oF == oT) open = true;
        else if (oF < oT) open = tod >= oF && tod < oT;
        else open = tod >= oF || tod < oT;
        if (!open) return best;

        int sF = rSF[r], sT = rST[r];
        boolean slow;
        if (sF == sT) slow = true;
        else if (sF < sT) slow = tod >= sF && tod < sT;
        else slow = tod >= sF || tod < sT;

        long tr = slow ? ((long) rMin[r] * (100 + rPct[r]) + 99) / 100 : rMin[r];
        long a = t + tr;
        return a < best ? a : best;
    }

    // ---- labels and heap ----

    static int newLabel(long T, long C, int R, int node) {
        if (lCount == lT.length) {
            int cap = lT.length * 2;
            lT = Arrays.copyOf(lT, cap);
            lC = Arrays.copyOf(lC, cap);
            lR = Arrays.copyOf(lR, cap);
            lN = Arrays.copyOf(lN, cap);
            lNext = Arrays.copyOf(lNext, cap);
        }
        int id = lCount++;
        lT[id] = T;
        lC[id] = C;
        lR[id] = R;
        lN[id] = node;
        lNext[id] = -1;
        return id;
    }

    static boolean less(int a, int b) {
        if (lT[a] != lT[b]) return lT[a] < lT[b];
        if (lC[a] != lC[b]) return lC[a] < lC[b];
        return lR[a] < lR[b];
    }

    static void hpush(int x) {
        if (heapSize == heap.length) heap = Arrays.copyOf(heap, heap.length * 2);
        int i = heapSize++;
        while (i > 0) {
            int par = (i - 1) >> 1;
            if (less(x, heap[par])) {
                heap[i] = heap[par];
                i = par;
            } else break;
        }
        heap[i] = x;
    }

    static int hpop() {
        int top = heap[0];
        int x = heap[--heapSize];
        int i = 0;
        while (true) {
            int c = 2 * i + 1;
            if (c >= heapSize) break;
            if (c + 1 < heapSize && less(heap[c + 1], heap[c])) c++;
            if (less(heap[c], x)) {
                heap[i] = heap[c];
                i = c;
            } else break;
        }
        if (heapSize > 0) heap[i] = x;
        return top;
    }
}
