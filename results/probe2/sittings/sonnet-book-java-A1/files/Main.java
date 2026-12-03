import java.io.*;
import java.util.*;

public class Main {
    static final int LIM = 0, MKT = 1, IOC = 2, FOK = 3, POST = 4, ICE = 5;
    static final int BID = 0, ASK = 1;

    /** Treap keyed by price holding quantities, with subtree sums. */
    static final class Node {
        long key, val, sum;
        int pri;
        Node l, r;

        Node(long key, long val) {
            this.key = key;
            this.val = val;
            this.sum = val;
            this.pri = RND.nextInt();
        }
    }

    static final SplittableRandom RND = new SplittableRandom();

    static long sum(Node t) {
        return t == null ? 0 : t.sum;
    }

    static Node add(Node t, long key, long d) {
        if (t == null) return new Node(key, d);
        t.sum += d;
        if (key == t.key) {
            t.val += d;
        } else if (key < t.key) {
            t.l = add(t.l, key, d);
            if (t.l.pri > t.pri) {
                Node c = t.l;
                t.l = c.r;
                c.r = t;
                c.sum = t.sum;
                t.sum = t.val + sum(t.l) + sum(t.r);
                return c;
            }
        } else {
            t.r = add(t.r, key, d);
            if (t.r.pri > t.pri) {
                Node c = t.r;
                t.r = c.l;
                c.l = t;
                c.sum = t.sum;
                t.sum = t.val + sum(t.l) + sum(t.r);
                return c;
            }
        }
        return t;
    }

    /** Sum of quantities at prices <= key. */
    static long prefix(Node t, long key) {
        long s = 0;
        while (t != null) {
            if (key < t.key) {
                t = t.l;
            } else {
                s += sum(t.l) + t.val;
                t = t.r;
            }
        }
        return s;
    }

    static final class Trader {
        final Node[] sums = new Node[2];
    }

    static final class Order {
        long id;
        Trader trader;
        int side, type;
        long price, total, shown, peak;
        long pend;
        Order prev, next;
        Level level;
    }

    static final class Level {
        final long price;
        Order head, tail;
        long shown;
        int count;

        Level(long price) {
            this.price = price;
        }

        void append(Order o) {
            o.prev = tail;
            o.next = null;
            if (tail == null) head = o;
            else tail.next = o;
            tail = o;
        }

        void unlink(Order o) {
            if (o.prev == null) head = o.next;
            else o.prev.next = o.next;
            if (o.next == null) tail = o.prev;
            else o.next.prev = o.prev;
            o.prev = null;
            o.next = null;
        }
    }

    @SuppressWarnings("unchecked")
    static final TreeMap<Long, Level>[] book = new TreeMap[2];
    static final Node[] global = new Node[2];
    static final HashMap<Long, Order> orders = new HashMap<>();
    static final ArrayList<Order> touched = new ArrayList<>();

    static final byte[] out = new byte[1 << 16];
    static int outLen = 0;
    static final byte[] digits = new byte[24];
    static OutputStream os;

    static void flush() throws IOException {
        os.write(out, 0, outLen);
        outLen = 0;
    }

    static void ch(char c) throws IOException {
        if (outLen == out.length) flush();
        out[outLen++] = (byte) c;
    }

    static void num(long v) throws IOException {
        if (outLen + 24 > out.length) flush();
        int n = 0;
        do {
            digits[n++] = (byte) ('0' + (v % 10));
            v /= 10;
        } while (v != 0);
        while (n > 0) out[outLen++] = digits[--n];
    }

    static void line(char c, long a) throws IOException {
        ch(c);
        ch(' ');
        num(a);
        ch('\n');
    }

    static void line(char c, long a, long b) throws IOException {
        ch(c);
        ch(' ');
        num(a);
        ch(' ');
        num(b);
        ch('\n');
    }

    static void rest(Order o) {
        Level lv = book[o.side].get(o.price);
        if (lv == null) {
            lv = new Level(o.price);
            book[o.side].put(o.price, lv);
        }
        o.level = lv;
        o.shown = Math.min(o.peak, o.total);
        lv.append(o);
        lv.shown += o.shown;
        lv.count++;
        orders.put(o.id, o);
        global[o.side] = add(global[o.side], o.price, o.total);
        o.trader.sums[o.side] = add(o.trader.sums[o.side], o.price, o.total);
    }

    static void remove(Order o) {
        Level lv = o.level;
        lv.unlink(o);
        lv.shown -= o.shown;
        lv.count--;
        if (lv.count == 0) book[o.side].remove(lv.price);
        orders.remove(o.id);
        if (o.total != 0) {
            global[o.side] = add(global[o.side], o.price, -o.total);
            o.trader.sums[o.side] = add(o.trader.sums[o.side], o.price, -o.total);
        }
    }

    static boolean crosses(int side, long limit, long restingPrice) {
        return side == BID ? restingPrice <= limit : restingPrice >= limit;
    }

    /** Handles an incoming order whose total field holds its full quantity. */
    static void submit(Order in) throws IOException {
        int side = in.side;
        int opp = 1 - side;
        TreeMap<Long, Level> other = book[opp];
        if (in.type == POST) {
            if (!other.isEmpty() && crosses(side, in.price, other.firstKey())) {
                line('K', in.id);
                return;
            }
        } else if (in.type == FOK) {
            long avail;
            Node g = global[opp];
            Node mine = in.trader.sums[opp];
            if (side == BID) {
                avail = prefix(g, in.price) - prefix(mine, in.price);
            } else {
                avail = (sum(g) - prefix(g, in.price - 1)) - (sum(mine) - prefix(mine, in.price - 1));
            }
            if (avail < in.total) {
                line('K', in.id);
                return;
            }
        }

        long rem = in.total;
        boolean market = in.type == MKT;
        while (rem > 0) {
            Map.Entry<Long, Level> e = other.firstEntry();
            if (e == null) break;
            Level lv = e.getValue();
            if (!market && !crosses(side, in.price, lv.price)) break;
            long levelDelta = 0;
            while (rem > 0 && lv.head != null) {
                Order r = lv.head;
                if (r.trader == in.trader) {
                    line('X', r.id, r.total);
                    remove(r);
                    continue;
                }
                long t = Math.min(rem, r.shown);
                ch('T');
                ch(' ');
                num(in.id);
                ch(' ');
                num(r.id);
                ch(' ');
                num(lv.price);
                ch(' ');
                num(t);
                ch('\n');
                rem -= t;
                r.shown -= t;
                r.total -= t;
                lv.shown -= t;
                levelDelta += t;
                if (r.pend == 0) touched.add(r);
                r.pend += t;
                if (r.shown == 0) {
                    if (r.total > 0) {
                        r.shown = Math.min(r.peak, r.total);
                        lv.shown += r.shown;
                        if (lv.head != lv.tail) {
                            lv.unlink(r);
                            lv.append(r);
                        }
                    } else {
                        remove(r);
                    }
                }
            }
            if (levelDelta != 0) global[opp] = add(global[opp], lv.price, -levelDelta);
        }
        for (int i = 0; i < touched.size(); i++) {
            Order r = touched.get(i);
            r.trader.sums[r.side] = add(r.trader.sums[r.side], r.price, -r.pend);
            r.pend = 0;
        }
        touched.clear();

        if (rem > 0) {
            if (in.type == MKT || in.type == IOC) {
                line('D', in.id, rem);
            } else {
                in.total = rem;
                rest(in);
                line('R', in.id, rem);
            }
        }
    }

    static void top(int n) throws IOException {
        ch('T');
        ch('O');
        ch('P');
        for (int s = 0; s < 2; s++) {
            if (s == 1) {
                ch(' ');
                ch('|');
            }
            int k = 0;
            for (Level lv : book[s].values()) {
                ch(' ');
                num(lv.price);
                ch(':');
                num(lv.shown);
                ch(':');
                num(lv.count);
                if (++k == n) break;
            }
        }
        ch('\n');
    }

    public static void main(String[] args) throws IOException {
        BufferedReader in = new BufferedReader(new InputStreamReader(System.in), 1 << 16);
        os = System.out;
        book[BID] = new TreeMap<>(Collections.reverseOrder());
        book[ASK] = new TreeMap<>();
        HashMap<String, Trader> traders = new HashMap<>();
        int n = Integer.parseInt(in.readLine().trim());
        for (int i = 0; i < n; i++) {
            String s = in.readLine();
            if (s == null) break;
            String[] f = s.trim().split(" ");
            switch (f[0]) {
                case "NEW": {
                    long id = Long.parseLong(f[1]);
                    if (orders.containsKey(id)) {
                        line('E', id);
                        break;
                    }
                    Order o = new Order();
                    o.id = id;
                    o.trader = traders.computeIfAbsent(f[2], key -> new Trader());
                    o.side = f[3].equals("B") ? BID : ASK;
                    switch (f[4]) {
                        case "LIM": o.type = LIM; break;
                        case "MKT": o.type = MKT; break;
                        case "IOC": o.type = IOC; break;
                        case "FOK": o.type = FOK; break;
                        case "POST": o.type = POST; break;
                        default: o.type = ICE; break;
                    }
                    o.price = Long.parseLong(f[5]);
                    o.total = Long.parseLong(f[6]);
                    o.peak = o.type == ICE ? Long.parseLong(f[7]) : Long.MAX_VALUE;
                    submit(o);
                    break;
                }
                case "CXL": {
                    long id = Long.parseLong(f[1]);
                    Order o = orders.get(id);
                    if (o == null) {
                        line('E', id);
                    } else {
                        line('C', id, o.total);
                        remove(o);
                    }
                    break;
                }
                case "MOD": {
                    long id = Long.parseLong(f[1]);
                    long price = Long.parseLong(f[2]);
                    long qty = Long.parseLong(f[3]);
                    Order o = orders.get(id);
                    if (o == null) {
                        line('E', id);
                    } else if (price == o.price && qty <= o.total) {
                        long delta = o.total - qty;
                        long shown = Math.min(o.shown, qty);
                        o.level.shown -= o.shown - shown;
                        o.shown = shown;
                        o.total = qty;
                        if (delta != 0) {
                            global[o.side] = add(global[o.side], o.price, -delta);
                            o.trader.sums[o.side] = add(o.trader.sums[o.side], o.price, -delta);
                        }
                        line('M', id, qty);
                    } else {
                        remove(o);
                        o.price = price;
                        o.total = qty;
                        if (o.type == ICE) o.peak = Math.min(o.peak, qty);
                        submit(o);
                    }
                    break;
                }
                default: {
                    top(Integer.parseInt(f[1]));
                    break;
                }
            }
        }
        flush();
        os.flush();
    }
}
