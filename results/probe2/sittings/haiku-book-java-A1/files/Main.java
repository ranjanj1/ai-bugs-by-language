import java.io.*;
import java.util.*;

public class Main {
    static final int BUY = 0, SELL = 1;
    static final int LIM = 0, MKT = 1, IOC = 2, FOK = 3, POST = 4, ICE = 5;

    static final class Level {
        long price;
        int pidx;
        Order head, tail;
        int count;
        long shownSum;
    }

    static final class Order {
        long id;
        int trader;
        int side;
        int type;
        long price;
        int pidx;
        long rem;      // total remaining (shown + hidden)
        long shown;    // currently shown part
        long peak;
        Order prev, next;
        Level level;
    }

    // Price compression: P distinct prices, indices 0..P-1 in ascending order.
    static int P = 1;
    static long[] vals = {0};

    // Dynamic segment tree pool (range sums over price indices). Node 0 = empty.
    static int[] lc = new int[1 << 20];
    static int[] rc = new int[1 << 20];
    static long[] sm = new long[1 << 20];
    static int cnt = 1;

    // roots[side] = global tree for side; roots[2 + 2*trader + side] = trader tree.
    static int[] roots = new int[2];

    static final TreeMap<Integer, Level> bidBook = new TreeMap<Integer, Level>(Comparator.<Integer>reverseOrder());
    static final TreeMap<Integer, Level> askBook = new TreeMap<Integer, Level>();
    static final HashMap<Long, Order> resting = new HashMap<Long, Order>();
    static final StringBuilder out = new StringBuilder();

    static TreeMap<Integer, Level> book(int side) {
        return side == BUY ? bidBook : askBook;
    }

    static int newNode() {
        if (cnt >= lc.length) {
            int nc = lc.length * 2;
            lc = Arrays.copyOf(lc, nc);
            rc = Arrays.copyOf(rc, nc);
            sm = Arrays.copyOf(sm, nc);
        }
        return cnt++;
    }

    static int upd(int node, int lo, int hi, int pos, long d) {
        if (node == 0) node = newNode();
        sm[node] += d;
        if (lo < hi) {
            int mid = (lo + hi) >>> 1;
            if (pos <= mid) {
                int c = upd(lc[node], lo, mid, pos, d);
                lc[node] = c;
            } else {
                int c = upd(rc[node], mid + 1, hi, pos, d);
                rc[node] = c;
            }
        }
        return node;
    }

    static long qry(int node, int lo, int hi, int l, int r) {
        if (node == 0 || r < lo || hi < l) return 0;
        if (l <= lo && hi <= r) return sm[node];
        int mid = (lo + hi) >>> 1;
        return qry(lc[node], lo, mid, l, r) + qry(rc[node], mid + 1, hi, l, r);
    }

    // Adjust total remaining of a resting order by delta (updates aggregate trees).
    static void changeRem(Order o, long delta) {
        o.rem += delta;
        roots[o.side] = upd(roots[o.side], 0, P - 1, o.pidx, delta);
        int k = 2 + 2 * o.trader + o.side;
        roots[k] = upd(roots[k], 0, P - 1, o.pidx, delta);
    }

    static void append(Level lv, Order o) {
        o.level = lv;
        o.next = null;
        o.prev = lv.tail;
        if (lv.tail == null) lv.head = o;
        else lv.tail.next = o;
        lv.tail = o;
    }

    static void detach(Order o) {
        Level lv = o.level;
        if (o.prev == null) lv.head = o.next;
        else o.prev.next = o.next;
        if (o.next == null) lv.tail = o.prev;
        else o.next.prev = o.prev;
        o.prev = null;
        o.next = null;
    }

    // Take a resting order off its level (does not touch aggregate trees or id map).
    static void unlink(Order o) {
        Level lv = o.level;
        detach(o);
        lv.count--;
        lv.shownSum -= o.shown;
        o.shown = 0;
        if (lv.count == 0) book(o.side).remove(lv.pidx);
        o.level = null;
    }

    // Fully remove a resting order (cancel or fully traded).
    static void removeOrder(Order o) {
        unlink(o);
        changeRem(o, -o.rem);
        resting.remove(o.id);
    }

    static boolean acceptable(Order in, Level lv) {
        if (in.type == MKT) return true;
        if (in.side == BUY) return lv.pidx <= in.pidx;
        return lv.pidx >= in.pidx;
    }

    // Process an incoming order (NEW, or re-entry from MOD) with quantity qty.
    static void submit(Order in, long qty) {
        int opp = 1 - in.side;
        TreeMap<Integer, Level> ob = book(opp);

        if (in.type == FOK) {
            int lo, hi;
            if (in.side == BUY) {
                lo = 0;
                hi = in.pidx;
            } else {
                lo = in.pidx;
                hi = P - 1;
            }
            long total = qry(roots[opp], 0, P - 1, lo, hi);
            long own = qry(roots[2 + 2 * in.trader + opp], 0, P - 1, lo, hi);
            if (total - own < qty) {
                out.append("K ").append(in.id).append('\n');
                return;
            }
        } else if (in.type == POST) {
            if (!ob.isEmpty() && acceptable(in, ob.firstEntry().getValue())) {
                out.append("K ").append(in.id).append('\n');
                return;
            }
        }

        long need = qty;
        while (need > 0 && !ob.isEmpty()) {
            Level lv = ob.firstEntry().getValue();
            if (!acceptable(in, lv)) break;
            Order front = lv.head;
            if (front.trader == in.trader) {
                out.append("X ").append(front.id).append(' ').append(front.rem).append('\n');
                removeOrder(front);
                continue;
            }
            long t = Math.min(need, front.shown);
            out.append("T ").append(in.id).append(' ').append(front.id).append(' ')
               .append(lv.price).append(' ').append(t).append('\n');
            need -= t;
            front.shown -= t;
            lv.shownSum -= t;
            changeRem(front, -t);
            if (front.rem == 0) {
                removeOrder(front);
            } else if (front.shown == 0) {
                // iceberg: reveal next chunk and move to back of queue
                front.shown = Math.min(front.peak, front.rem);
                lv.shownSum += front.shown;
                detach(front);
                append(lv, front);
            }
        }

        if (need == 0) return;

        if (in.type == MKT || in.type == IOC) {
            out.append("D ").append(in.id).append(' ').append(need).append('\n');
            return;
        }
        if (in.type == FOK) {
            // Not reachable: feasibility was checked above.
            out.append("K ").append(in.id).append('\n');
            return;
        }

        // LIM, POST, ICE rest on the book.
        TreeMap<Integer, Level> mine = book(in.side);
        Level lv = mine.get(in.pidx);
        if (lv == null) {
            lv = new Level();
            lv.price = in.price;
            lv.pidx = in.pidx;
            mine.put(in.pidx, lv);
        }
        in.rem = 0;
        changeRem(in, need);
        in.shown = (in.type == ICE) ? Math.min(in.peak, need) : need;
        lv.shownSum += in.shown;
        lv.count++;
        append(lv, in);
        resting.put(in.id, in);
        out.append("R ").append(in.id).append(' ').append(need).append('\n');
    }

    static void cancel(long id) {
        Order o = resting.get(id);
        if (o == null) {
            out.append("E ").append(id).append('\n');
            return;
        }
        long r = o.rem;
        removeOrder(o);
        out.append("C ").append(id).append(' ').append(r).append('\n');
    }

    static void modify(long id, long price, long qty) {
        Order o = resting.get(id);
        if (o == null) {
            out.append("E ").append(id).append('\n');
            return;
        }
        if (o.price == price && qty <= o.rem) {
            // keeps place: hidden reduced first, then shown
            long newShown = Math.min(o.shown, qty);
            o.level.shownSum += newShown - o.shown;
            o.shown = newShown;
            changeRem(o, qty - o.rem);
            out.append("M ").append(id).append(' ').append(qty).append('\n');
            return;
        }
        // taken out and re-entered as a new incoming order
        unlink(o);
        changeRem(o, -o.rem);
        resting.remove(id);
        o.price = price;
        o.pidx = Arrays.binarySearch(vals, price);
        if (o.type == ICE) o.peak = Math.min(o.peak, qty);
        submit(o, qty);
    }

    static void top(int n) {
        out.append("TOP");
        int c = 0;
        for (Level lv : bidBook.values()) {
            if (c++ >= n) break;
            out.append(' ').append(lv.price).append(':').append(lv.shownSum).append(':').append(lv.count);
        }
        out.append(" |");
        c = 0;
        for (Level lv : askBook.values()) {
            if (c++ >= n) break;
            out.append(' ').append(lv.price).append(':').append(lv.shownSum).append(':').append(lv.count);
        }
        out.append('\n');
    }

    static int parseType(String s) {
        switch (s) {
            case "LIM": return LIM;
            case "MKT": return MKT;
            case "IOC": return IOC;
            case "FOK": return FOK;
            case "POST": return POST;
            case "ICE": return ICE;
            default: return LIM;
        }
    }

    public static void main(String[] args) throws IOException {
        BufferedReader br = new BufferedReader(new InputStreamReader(System.in), 1 << 16);
        String line;
        do {
            line = br.readLine();
        } while (line != null && line.trim().isEmpty());
        if (line == null) return;
        int n = Integer.parseInt(line.trim());

        int[] kind = new int[n];
        long[] ids = new long[n];
        int[] trader = new int[n];
        int[] side = new int[n];
        int[] type = new int[n];
        long[] price = new long[n];
        long[] qty = new long[n];
        long[] peak = new long[n];
        int[] topN = new int[n];
        long[] pr = new long[2 * n + 1];
        int m = 0;
        HashMap<String, Integer> traderIds = new HashMap<String, Integer>();

        int count = 0;
        for (int i = 0; i < n; i++) {
            do {
                line = br.readLine();
            } while (line != null && line.trim().isEmpty());
            if (line == null) break;
            String[] f = line.trim().split("\\s+");
            count = i + 1;
            switch (f[0]) {
                case "NEW": {
                    kind[i] = 0;
                    ids[i] = Long.parseLong(f[1]);
                    Integer t = traderIds.get(f[2]);
                    if (t == null) {
                        t = traderIds.size();
                        traderIds.put(f[2], t);
                    }
                    trader[i] = t;
                    side[i] = f[3].equals("B") ? BUY : SELL;
                    type[i] = parseType(f[4]);
                    price[i] = Long.parseLong(f[5]);
                    qty[i] = Long.parseLong(f[6]);
                    peak[i] = (type[i] == ICE && f.length > 7) ? Long.parseLong(f[7]) : qty[i];
                    if (type[i] != MKT) pr[m++] = price[i];
                    break;
                }
                case "CXL": {
                    kind[i] = 1;
                    ids[i] = Long.parseLong(f[1]);
                    break;
                }
                case "MOD": {
                    kind[i] = 2;
                    ids[i] = Long.parseLong(f[1]);
                    price[i] = Long.parseLong(f[2]);
                    qty[i] = Long.parseLong(f[3]);
                    pr[m++] = price[i];
                    break;
                }
                case "TOP": {
                    kind[i] = 3;
                    topN[i] = Integer.parseInt(f[1]);
                    break;
                }
                default: {
                    kind[i] = -1;
                    break;
                }
            }
        }

        // Compress prices.
        Arrays.sort(pr, 0, m);
        int u = 0;
        for (int i = 0; i < m; i++) {
            if (u == 0 || pr[i] != pr[u - 1]) pr[u++] = pr[i];
        }
        if (u == 0) {
            vals = new long[] {0};
        } else {
            vals = Arrays.copyOf(pr, u);
        }
        P = vals.length;
        roots = new int[2 + 2 * traderIds.size()];

        for (int i = 0; i < count; i++) {
            switch (kind[i]) {
                case 0: {
                    if (resting.containsKey(ids[i])) {
                        out.append("E ").append(ids[i]).append('\n');
                        break;
                    }
                    Order o = new Order();
                    o.id = ids[i];
                    o.trader = trader[i];
                    o.side = side[i];
                    o.type = type[i];
                    o.price = price[i];
                    o.pidx = (type[i] == MKT) ? 0 : Arrays.binarySearch(vals, price[i]);
                    o.peak = peak[i];
                    submit(o, qty[i]);
                    break;
                }
                case 1:
                    cancel(ids[i]);
                    break;
                case 2:
                    modify(ids[i], price[i], qty[i]);
                    break;
                case 3:
                    top(topN[i]);
                    break;
                default:
                    break;
            }
        }

        PrintWriter pw = new PrintWriter(new BufferedWriter(new OutputStreamWriter(System.out), 1 << 16));
        pw.print(out.toString());
        pw.flush();
    }
}
