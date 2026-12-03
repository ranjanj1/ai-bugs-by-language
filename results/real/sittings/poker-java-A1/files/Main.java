import java.io.BufferedReader;
import java.io.IOException;
import java.io.InputStreamReader;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.TreeSet;

/*
 * Poker pots with jokers.
 *
 * Per player: the 7 cards (2 hole + 5 board) give real-card counts cnt[v] and
 * cs[s][v] (value v in 2..14, A = 14, suit s in 0..3) and j jokers. A joker can
 * become any card, so a 5-card target hand H is reachable iff the number of
 * cards of H that cannot be matched to a real card is at most j.
 *
 * The best hand is found category by category, from best to worst. Inside a
 * category the lexicographically largest feasible hand is searched directly,
 * and each search is exact, so the first category with a feasible hand gives
 * the answer.
 */
public class Main {

    static final String[] KIND_NAMES = {
            "FIVE", "STRAIGHTFLUSH", "FOUR", "FULL", "FLUSH",
            "STRAIGHT", "THREE", "TWOPAIR", "PAIR", "HIGH"
    };
    static final int FIVE = 0, SF = 1, FOUR = 2, FULL = 3, FLUSH = 4,
            STRAIGHT = 5, THREE = 6, TWOPAIR = 7, PAIR = 8, HIGH = 9;

    // All non-increasing 5-tuples of values 2..14, in descending lexicographic order.
    static int[][] FT;
    static int[][] FGV; // distinct values of each tuple, high to low
    static int[][] FGM; // multiplicity of each distinct value
    static int FN;

    static int handsDone = 0;

    static final class Res {
        final int kind;
        final int[] vals;
        final long score;

        Res(int kind, int[] vals, long score) {
            this.kind = kind;
            this.vals = vals;
            this.score = score;
        }
    }

    public static void main(String[] args) throws IOException {
        initFlushTables();
        BufferedReader br = new BufferedReader(new InputStreamReader(System.in));
        StringBuilder out = new StringBuilder();
        List<String> cur = new ArrayList<>();
        String line;
        while ((line = br.readLine()) != null) {
            String t = line.trim();
            if (t.isEmpty()) {
                if (!cur.isEmpty()) {
                    processHand(cur, out);
                    cur.clear();
                }
                continue;
            }
            if (isBoardLine(t) && !cur.isEmpty() && isBoardLine(cur.get(0))) {
                processHand(cur, out);
                cur.clear();
            }
            cur.add(t);
        }
        if (!cur.isEmpty()) {
            processHand(cur, out);
        }
        System.out.print(out);
        System.out.flush();
    }

    static void initFlushTables() {
        List<int[]> list = new ArrayList<>();
        for (int a = 14; a >= 2; a--) {
            for (int b = a; b >= 2; b--) {
                for (int c = b; c >= 2; c--) {
                    for (int d = c; d >= 2; d--) {
                        for (int e = d; e >= 2; e--) {
                            list.add(new int[]{a, b, c, d, e});
                        }
                    }
                }
            }
        }
        FN = list.size();
        FT = list.toArray(new int[0][]);
        FGV = new int[FN][];
        FGM = new int[FN][];
        for (int i = 0; i < FN; i++) {
            int[] t = FT[i];
            int[] gv = new int[5];
            int[] gm = new int[5];
            int g = -1;
            for (int k = 0; k < 5; k++) {
                if (k == 0 || t[k] != t[k - 1]) {
                    g++;
                    gv[g] = t[k];
                    gm[g] = 1;
                } else {
                    gm[g]++;
                }
            }
            FGV[i] = Arrays.copyOf(gv, g + 1);
            FGM[i] = Arrays.copyOf(gm, g + 1);
        }
    }

    static int[] windowVals(int top) {
        if (top == 5) {
            return new int[]{14, 2, 3, 4, 5};
        }
        return new int[]{top, top - 1, top - 2, top - 3, top - 4};
    }

    static int[] straightVals(int top) {
        if (top == 5) {
            return new int[]{5, 4, 3, 2, 1};
        }
        return new int[]{top, top - 1, top - 2, top - 3, top - 4};
    }

    static Res make(int kind, int[] vals) {
        long sc = ((long) (9 - kind)) << 20;
        for (int i = 0; i < 5; i++) {
            sc |= ((long) vals[i]) << (4 * (4 - i));
        }
        return new Res(kind, vals, sc);
    }

    /** Best hand for a player with real-card counts cnt/cs and j jokers. */
    static Res evaluate(int[] cnt, int[][] cs, int j) {
        // FIVE: five of one rank
        for (int v = 14; v >= 2; v--) {
            if (Math.max(0, 5 - cnt[v]) <= j) {
                return make(FIVE, new int[]{v, v, v, v, v});
            }
        }

        // STRAIGHTFLUSH
        for (int top = 14; top >= 5; top--) {
            int[] w = windowVals(top);
            for (int s = 0; s < 4; s++) {
                int cost = 0;
                for (int v : w) {
                    if (cs[s][v] == 0) {
                        cost++;
                    }
                }
                if (cost <= j) {
                    return make(SF, straightVals(top));
                }
            }
        }

        // FOUR: four of one rank plus a kicker
        for (int v = 14; v >= 2; v--) {
            int c4 = Math.max(0, 4 - cnt[v]);
            if (c4 > j) {
                continue;
            }
            int spare = j - c4;
            for (int k = 14; k >= 2; k--) {
                if (k == v) {
                    continue;
                }
                int ck = cnt[k] > 0 ? 0 : 1;
                if (ck <= spare) {
                    return make(FOUR, new int[]{v, v, v, v, k});
                }
            }
        }

        // FULL: three of a, two of b
        for (int a = 14; a >= 2; a--) {
            int c3 = Math.max(0, 3 - cnt[a]);
            if (c3 > j) {
                continue;
            }
            for (int b = 14; b >= 2; b--) {
                if (b == a) {
                    continue;
                }
                int c2 = Math.max(0, 2 - cnt[b]);
                if (c3 + c2 <= j) {
                    return make(FULL, new int[]{a, a, a, b, b});
                }
            }
        }

        // FLUSH: five cards of one suit, ranks may repeat
        int bestIdx = -1;
        for (int s = 0; s < 4; s++) {
            int limit = bestIdx < 0 ? FN : bestIdx;
            int[] csS = cs[s];
            for (int idx = 0; idx < limit; idx++) {
                int[] gv = FGV[idx];
                int[] gm = FGM[idx];
                int cost = 0;
                for (int g = 0; g < gv.length; g++) {
                    int over = gm[g] - csS[gv[g]];
                    if (over > 0) {
                        cost += over;
                        if (cost > j) {
                            break;
                        }
                    }
                }
                if (cost <= j) {
                    bestIdx = idx;
                    break;
                }
            }
        }
        if (bestIdx >= 0) {
            return make(FLUSH, FT[bestIdx].clone());
        }

        // STRAIGHT
        for (int top = 14; top >= 5; top--) {
            int cost = 0;
            for (int v : windowVals(top)) {
                if (cnt[v] == 0) {
                    cost++;
                }
            }
            if (cost <= j) {
                return make(STRAIGHT, straightVals(top));
            }
        }

        // THREE: three of a, kickers x > y
        for (int a = 14; a >= 2; a--) {
            int c3 = Math.max(0, 3 - cnt[a]);
            if (c3 > j) {
                continue;
            }
            int spare = j - c3;
            for (int x = 14; x >= 2; x--) {
                if (x == a) {
                    continue;
                }
                int cx = cnt[x] > 0 ? 0 : 1;
                for (int y = x - 1; y >= 2; y--) {
                    if (y == a) {
                        continue;
                    }
                    int cy = cnt[y] > 0 ? 0 : 1;
                    if (cx + cy <= spare) {
                        return make(THREE, new int[]{a, a, a, x, y});
                    }
                }
            }
        }

        // TWOPAIR: pairs a > b, kicker x
        for (int a = 14; a >= 2; a--) {
            int ca = Math.max(0, 2 - cnt[a]);
            if (ca > j) {
                continue;
            }
            for (int b = a - 1; b >= 2; b--) {
                int cb = Math.max(0, 2 - cnt[b]);
                if (ca + cb > j) {
                    continue;
                }
                int spare = j - ca - cb;
                for (int x = 14; x >= 2; x--) {
                    if (x == a || x == b) {
                        continue;
                    }
                    int cx = cnt[x] > 0 ? 0 : 1;
                    if (cx <= spare) {
                        return make(TWOPAIR, new int[]{a, a, b, b, x});
                    }
                }
            }
        }

        // PAIR: pair a, kickers x > y > z
        for (int a = 14; a >= 2; a--) {
            int ca = Math.max(0, 2 - cnt[a]);
            if (ca > j) {
                continue;
            }
            int spare = j - ca;
            for (int x = 14; x >= 2; x--) {
                if (x == a) {
                    continue;
                }
                int cx = cnt[x] > 0 ? 0 : 1;
                for (int y = x - 1; y >= 2; y--) {
                    if (y == a) {
                        continue;
                    }
                    int cy = cnt[y] > 0 ? 0 : 1;
                    for (int z = y - 1; z >= 2; z--) {
                        if (z == a) {
                            continue;
                        }
                        int cz = cnt[z] > 0 ? 0 : 1;
                        if (cx + cy + cz <= spare) {
                            return make(PAIR, new int[]{a, a, x, y, z});
                        }
                    }
                }
            }
        }

        // HIGH: five distinct ranks, lexicographically largest feasible
        for (int a = 14; a >= 2; a--) {
            for (int b = a - 1; b >= 2; b--) {
                for (int c = b - 1; c >= 2; c--) {
                    for (int d = c - 1; d >= 2; d--) {
                        for (int e = d - 1; e >= 2; e--) {
                            int cost = (cnt[a] == 0 ? 1 : 0) + (cnt[b] == 0 ? 1 : 0)
                                    + (cnt[c] == 0 ? 1 : 0) + (cnt[d] == 0 ? 1 : 0)
                                    + (cnt[e] == 0 ? 1 : 0);
                            if (cost <= j) {
                                return make(HIGH, new int[]{a, b, c, d, e});
                            }
                        }
                    }
                }
            }
        }
        // Not reached for valid input: some 5 of the 7 cards are always feasible.
        return make(HIGH, new int[]{14, 13, 12, 11, 10});
    }

    static char rankChar(int v) {
        switch (v) {
            case 1:
            case 14:
                return 'A';
            case 13:
                return 'K';
            case 12:
                return 'Q';
            case 11:
                return 'J';
            case 10:
                return 'T';
            default:
                return (char) ('0' + v);
        }
    }

    static int rankValue(char c) {
        if (c >= '2' && c <= '9') {
            return c - '0';
        }
        switch (Character.toUpperCase(c)) {
            case 'T':
                return 10;
            case 'J':
                return 11;
            case 'Q':
                return 12;
            case 'K':
                return 13;
            case 'A':
                return 14;
            default:
                return -1;
        }
    }

    static int suitIndex(char c) {
        switch (Character.toLowerCase(c)) {
            case 'c':
                return 0;
            case 'd':
                return 1;
            case 'h':
                return 2;
            case 's':
                return 3;
            default:
                return -1;
        }
    }

    static boolean isCardToken(String t) {
        if (t.equals("*")) {
            return true;
        }
        return t.length() == 2 && rankValue(t.charAt(0)) > 0 && suitIndex(t.charAt(1)) >= 0;
    }

    /** Returns -1 for a joker, otherwise value * 4 + suit. */
    static int parseCard(String t) {
        if (t.equals("*")) {
            return -1;
        }
        return rankValue(t.charAt(0)) * 4 + suitIndex(t.charAt(1));
    }

    static boolean isBoardLine(String t) {
        String[] tk = t.split("\\s+");
        return tk.length >= 2 && tk[0].equals("BOARD") && isCardToken(tk[1]);
    }

    static void processHand(List<String> lines, StringBuilder out) {
        String[] bt = lines.get(0).split("\\s+");
        List<Integer> boardCodes = new ArrayList<>();
        for (int i = 1; i < bt.length; i++) {
            boardCodes.add(parseCard(bt[i]));
        }

        int n = lines.size() - 1;
        String[] names = new String[n];
        long[] chips = new long[n];
        boolean[] in = new boolean[n];
        List<List<Integer>> holes = new ArrayList<>();
        int numIn = 0;
        for (int p = 0; p < n; p++) {
            String[] tk = lines.get(p + 1).split("\\s+");
            names[p] = tk[0];
            chips[p] = Long.parseLong(tk[1]);
            in[p] = tk.length > 2 && tk[2].equalsIgnoreCase("IN");
            List<Integer> h = new ArrayList<>();
            if (in[p]) {
                for (int i = 3; i < tk.length; i++) {
                    h.add(parseCard(tk[i]));
                }
                numIn++;
            }
            holes.add(h);
        }

        // Best hand for each IN player (only needed when at least two are IN).
        Res[] res = new Res[n];
        if (numIn >= 2) {
            for (int p = 0; p < n; p++) {
                if (!in[p]) {
                    continue;
                }
                int[] cnt = new int[15];
                int[][] cs = new int[4][15];
                int j = 0;
                for (int c : boardCodes) {
                    if (c < 0) {
                        j++;
                    } else {
                        cnt[c >> 2]++;
                        cs[c & 3][c >> 2]++;
                    }
                }
                for (int c : holes.get(p)) {
                    if (c < 0) {
                        j++;
                    } else {
                        cnt[c >> 2]++;
                        cs[c & 3][c >> 2]++;
                    }
                }
                res[p] = evaluate(cnt, cs, j);
            }
        }

        // Pots. Levels are the distinct amounts of IN players.
        TreeSet<Long> levelSet = new TreeSet<>();
        for (int p = 0; p < n; p++) {
            if (in[p]) {
                levelSet.add(chips[p]);
            }
        }
        long[] won = new long[n];
        StringBuilder potStr = new StringBuilder("POTS");
        long prev = 0;
        int k = levelSet.size();
        int idx = 0;
        for (long lvl : levelSet) {
            idx++;
            boolean last = (idx == k);
            long amount = 0;
            for (int p = 0; p < n; p++) {
                long c = Math.min(chips[p], lvl) - prev;
                if (c > 0) {
                    amount += c;
                }
            }
            if (last) {
                for (int p = 0; p < n; p++) {
                    if (!in[p]) {
                        long e = chips[p] - lvl;
                        if (e > 0) {
                            amount += e;
                        }
                    }
                }
            }

            // Eligible: IN players whose amount is at least this level.
            List<Integer> win = new ArrayList<>();
            long best = Long.MIN_VALUE;
            for (int p = 0; p < n; p++) {
                if (!in[p] || chips[p] < lvl) {
                    continue;
                }
                if (numIn == 1) {
                    win.add(p);
                    continue;
                }
                long sc = res[p].score;
                if (win.isEmpty() || sc > best) {
                    best = sc;
                    win.clear();
                    win.add(p);
                } else if (sc == best) {
                    win.add(p);
                }
            }

            int w = win.size();
            long share = amount / w;
            long rem = amount % w;
            for (int t = 0; t < w; t++) {
                won[win.get(t)] += share + (t < rem ? 1 : 0);
            }
            if (amount > 0) {
                potStr.append(' ').append(amount).append(':');
                for (int t = 0; t < w; t++) {
                    if (t > 0) {
                        potStr.append('+');
                    }
                    potStr.append(names[win.get(t)]);
                }
            }
            prev = lvl;
        }

        StringBuilder sb = new StringBuilder();
        if (handsDone > 0) {
            sb.append('\n');
        }
        for (int p = 0; p < n; p++) {
            if (!in[p]) {
                continue;
            }
            sb.append(names[p]).append(' ');
            if (numIn == 1) {
                sb.append("- - ");
            } else {
                sb.append(KIND_NAMES[res[p].kind]).append(' ');
                for (int v : res[p].vals) {
                    sb.append(rankChar(v));
                }
                sb.append(' ');
            }
            sb.append(won[p]).append('\n');
        }
        sb.append(potStr).append('\n');
        out.append(sb);
        handsDone++;
    }
}
