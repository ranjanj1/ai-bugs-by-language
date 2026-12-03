import java.io.*;
import java.util.*;

public class Main {
    static final String[] KINDS = {"FIVE", "STRAIGHTFLUSH", "FOUR", "FULL", "FLUSH",
                                   "STRAIGHT", "THREE", "TWOPAIR", "PAIR", "HIGH"};
    static final String RANK_CHARS = "23456789TJQKA";
    // key: encode(counts) * 2 + flushForced  ->  best score of completing counts to 5 cards
    static final HashMap<Long, Long> TABLE = new HashMap<>();

    public static void main(String[] args) throws IOException {
        buildTable();
        BufferedReader br = new BufferedReader(new InputStreamReader(System.in));
        List<List<String>> hands = new ArrayList<>();
        List<String> cur = new ArrayList<>();
        String line;
        while ((line = br.readLine()) != null) {
            String t = line.trim();
            if (t.isEmpty()) {
                if (!cur.isEmpty()) {
                    hands.add(cur);
                    cur = new ArrayList<>();
                }
            } else {
                cur.add(t);
            }
        }
        if (!cur.isEmpty()) hands.add(cur);

        StringBuilder out = new StringBuilder();
        for (int h = 0; h < hands.size(); h++) {
            if (h > 0) out.append('\n');
            solveHand(hands.get(h), out);
        }
        PrintWriter pw = new PrintWriter(new BufferedWriter(new OutputStreamWriter(System.out)));
        pw.print(out);
        pw.flush();
    }

    // ---------- precomputation ----------

    static void buildTable() {
        List<List<int[]>> vecs = new ArrayList<>();
        for (int s = 0; s <= 5; s++) {
            List<int[]> l = new ArrayList<>();
            gen(new int[13], 0, s, l);
            vecs.add(l);
        }
        int[] r = new int[13];
        for (int k = 0; k <= 5; k++) {
            for (int[] mr : vecs.get(k)) {
                long b0 = Long.MIN_VALUE, b1 = Long.MIN_VALUE;
                for (int[] p : vecs.get(5 - k)) {
                    for (int i = 0; i < 13; i++) r[i] = mr[i] + p[i];
                    b0 = Math.max(b0, score(r, false));
                    b1 = Math.max(b1, score(r, true));
                }
                long key = encode(mr);
                TABLE.put(key * 2, b0);
                TABLE.put(key * 2 + 1, b1);
            }
        }
    }

    // all count vectors over 13 ranks summing to rem
    static void gen(int[] c, int idx, int rem, List<int[]> out) {
        if (idx == 12) {
            c[12] = rem;
            out.add(c.clone());
            return;
        }
        for (int v = 0; v <= rem; v++) {
            c[idx] = v;
            gen(c, idx + 1, rem - v, out);
        }
    }

    static long encode(int[] c) {
        long e = 0;
        for (int i = 0; i < 13; i++) e = e * 6 + c[i];
        return e;
    }

    // Score of a 5-card multiset given by rank counts (index i = rank i+2).
    // flush = all five cards share a suit. Higher is better.
    // score = ((9 - kindIndex) << 20) | code, code = five ranks in base 16 (A = 14, wheel A = 1).
    static long score(int[] c, boolean flush) {
        int distinct = 0, maxc = 0, pairs = 0, n = 0;
        int[] rs = new int[5];
        for (int i = 12; i >= 0; i--) {
            if (c[i] > 0) {
                distinct++;
                rs[n++] = i + 2;
                if (c[i] > maxc) maxc = c[i];
                if (c[i] == 2) pairs++;
            }
        }
        int straightHigh = 0;
        if (distinct == 5) {
            if (rs[0] - rs[4] == 4) straightHigh = rs[0];
            else if (rs[0] == 14 && rs[1] == 5 && rs[4] == 2) straightHigh = 5;
        }
        boolean straight = straightHigh > 0;
        int[] list = new int[5];
        int kind;
        if (maxc == 5) {
            kind = 0;
            grouped(c, list);
        } else if (flush && straight) {
            kind = 1;
            straightList(straightHigh, list);
        } else if (maxc == 4) {
            kind = 2;
            grouped(c, list);
        } else if (maxc == 3 && pairs >= 1) {
            kind = 3;
            grouped(c, list);
        } else if (flush) {
            kind = 4;
            sorted(c, list);
        } else if (straight) {
            kind = 5;
            straightList(straightHigh, list);
        } else if (maxc == 3) {
            kind = 6;
            grouped(c, list);
        } else if (pairs == 2) {
            kind = 7;
            grouped(c, list);
        } else if (pairs == 1) {
            kind = 8;
            grouped(c, list);
        } else {
            kind = 9;
            sorted(c, list);
        }
        long code = 0;
        for (int i = 0; i < 5; i++) code = code * 16 + list[i];
        return ((long) (9 - kind) << 20) | code;
    }

    // groups by (count desc, rank desc), expanded
    static void grouped(int[] c, int[] list) {
        int m = 0;
        for (int cnt = 5; cnt >= 1; cnt--) {
            for (int i = 12; i >= 0; i--) {
                if (c[i] == cnt) {
                    for (int t = 0; t < cnt; t++) list[m++] = i + 2;
                }
            }
        }
    }

    // all cards high to low
    static void sorted(int[] c, int[] list) {
        int m = 0;
        for (int i = 12; i >= 0; i--) {
            for (int t = 0; t < c[i]; t++) list[m++] = i + 2;
        }
    }

    static void straightList(int high, int[] list) {
        if (high == 5) {
            list[0] = 5; list[1] = 4; list[2] = 3; list[3] = 2; list[4] = 1;
        } else {
            for (int i = 0; i < 5; i++) list[i] = high - i;
        }
    }

    // ---------- per player ----------

    // fr/fs: ranks and suit indices of the player's non-joker cards (hole + board)
    // j: number of jokers among the player's 7 cards
    static long bestScore(int[] fr, int[] fs, int j) {
        int f = fr.length;
        long best = Long.MIN_VALUE;
        int[] c = new int[13];
        for (int mask = 0; mask < (1 << f); mask++) {
            int k = Integer.bitCount(mask);
            if (k > 5 || k < 5 - j) continue;
            Arrays.fill(c, 0);
            boolean mono = true;
            int suit = -1;
            for (int b = 0; b < f; b++) {
                if (((mask >> b) & 1) != 0) {
                    c[fr[b] - 2]++;
                    if (suit < 0) suit = fs[b];
                    else if (fs[b] != suit) mono = false;
                }
            }
            long v = TABLE.get(encode(c) * 2 + (mono ? 1 : 0));
            if (v > best) best = v;
        }
        return best;
    }

    static char rankChar(int v) {
        if (v == 1 || v == 14) return 'A';
        return RANK_CHARS.charAt(v - 2);
    }

    // ---------- per hand ----------

    static void solveHand(List<String> lines, StringBuilder out) {
        String[] bt = lines.get(0).split("\\s+");
        String[] boardToks = Arrays.copyOfRange(bt, 1, 6);
        int np = lines.size() - 1;
        String[] names = new String[np];
        long[] chips = new long[np];
        boolean[] in = new boolean[np];
        int[][] fr = new int[np][];
        int[][] fs = new int[np][];
        int[] jk = new int[np];
        long[] score = new long[np];
        int inCount = 0;

        for (int p = 0; p < np; p++) {
            String[] tk = lines.get(p + 1).split("\\s+");
            names[p] = tk[0];
            chips[p] = Long.parseLong(tk[1]);
            in[p] = tk[2].equals("IN");
            if (!in[p]) continue;
            inCount++;
            List<String> cards = new ArrayList<>();
            cards.add(tk[3]);
            cards.add(tk[4]);
            cards.addAll(Arrays.asList(boardToks));
            int[] tr = new int[7], ts = new int[7];
            int nf = 0, jc = 0;
            for (String cd : cards) {
                if (cd.equals("*")) {
                    jc++;
                } else {
                    tr[nf] = RANK_CHARS.indexOf(cd.charAt(0)) + 2;
                    ts[nf] = "cdhs".indexOf(cd.charAt(1));
                    nf++;
                }
            }
            fr[p] = Arrays.copyOf(tr, nf);
            fs[p] = Arrays.copyOf(ts, nf);
            jk[p] = jc;
        }

        if (inCount >= 2) {
            for (int p = 0; p < np; p++) {
                if (in[p]) score[p] = bestScore(fr[p], fs[p], jk[p]);
            }
        }

        // pots
        TreeSet<Long> levels = new TreeSet<>();
        for (int p = 0; p < np; p++) if (in[p]) levels.add(chips[p]);
        List<Long> potAmt = new ArrayList<>();
        List<List<Integer>> potElig = new ArrayList<>();
        long prev = 0;
        for (long a : levels) {
            long amt = 0;
            for (int p = 0; p < np; p++) {
                long part = Math.min(chips[p], a) - prev;
                if (part > 0) amt += part;
            }
            List<Integer> el = new ArrayList<>();
            for (int p = 0; p < np; p++) if (in[p] && chips[p] >= a) el.add(p);
            potAmt.add(amt);
            potElig.add(el);
            prev = a;
        }
        if (!levels.isEmpty()) {
            long extra = 0;
            for (int p = 0; p < np; p++) {
                if (!in[p] && chips[p] > prev) extra += chips[p] - prev;
            }
            int last = potAmt.size() - 1;
            potAmt.set(last, potAmt.get(last) + extra);
        }

        // winners and distribution
        long[] won = new long[np];
        List<String> potStrs = new ArrayList<>();
        for (int q = 0; q < potAmt.size(); q++) {
            long amt = potAmt.get(q);
            List<Integer> el = potElig.get(q);
            List<Integer> win = new ArrayList<>();
            if (el.size() == 1) {
                win.add(el.get(0));
            } else {
                long best = Long.MIN_VALUE;
                for (int p : el) best = Math.max(best, score[p]);
                for (int p : el) if (score[p] == best) win.add(p);
            }
            int w = win.size();
            long share = amt / w;
            long rem = amt % w;
            for (int i = 0; i < w; i++) {
                won[win.get(i)] += share + (i < rem ? 1 : 0);
            }
            if (amt > 0) {
                StringBuilder sb = new StringBuilder();
                sb.append(amt).append(':');
                for (int i = 0; i < w; i++) {
                    if (i > 0) sb.append('+');
                    sb.append(names[win.get(i)]);
                }
                potStrs.add(sb.toString());
            }
        }

        // output
        if (inCount == 1) {
            for (int p = 0; p < np; p++) {
                if (in[p]) {
                    out.append(names[p]).append(" - - ").append(won[p]).append('\n');
                }
            }
        } else {
            for (int p = 0; p < np; p++) {
                if (!in[p]) continue;
                long sc = score[p];
                int kind = 9 - (int) (sc >>> 20);
                long code = sc & 0xFFFFFL;
                StringBuilder rs = new StringBuilder();
                for (int i = 0; i < 5; i++) {
                    rs.append(rankChar((int) ((code >> (4 * (4 - i))) & 0xF)));
                }
                out.append(names[p]).append(' ').append(KINDS[kind]).append(' ')
                   .append(rs).append(' ').append(won[p]).append('\n');
            }
        }
        out.append("POTS");
        for (String s : potStrs) out.append(' ').append(s);
        out.append('\n');
    }
}
