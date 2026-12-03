import java.io.BufferedReader;
import java.io.BufferedWriter;
import java.io.IOException;
import java.io.InputStreamReader;
import java.io.OutputStreamWriter;
import java.util.HashMap;
import java.util.PriorityQueue;
import java.util.TreeSet;

public class Main {

    // One cache entry. count/base/lastUse/order are only changed while the item is detached
    // from evictSet (or while it is pinned / not in the set), so the TreeSet order stays valid.
    static final class Item {
        String key;
        long size;
        boolean hasExp;
        long expiry;
        long count;     // use count as of time `base`
        long base;      // base time for fading
        long lastUse;
        boolean pinned;
        long order;
        boolean alive = true;
        boolean inSet;  // currently in evictSet (unpinned and alive)
        int fver;       // invalidates pending fade events
        int xver;       // invalidates pending expiry events
    }

    static final class Ev {
        final long time;
        final Item item;
        final int ver;

        Ev(long time, Item item, int ver) {
            this.time = time;
            this.item = item;
            this.ver = ver;
        }
    }

    static long C;
    static long W;

    static final HashMap<String, Item> map = new HashMap<>();

    // Eviction order: faded count, then last use, then order number.
    static final TreeSet<Item> evictSet = new TreeSet<Item>(Main::compareItems);

    // Fade events: at base+W, a non-zero count is halved. Only scheduled for unpinned items with count > 0.
    static final PriorityQueue<Ev> fadeQ = new PriorityQueue<Ev>((a, b) -> Long.compare(a.time, b.time));
    // Expiry events.
    static final PriorityQueue<Ev> expQ = new PriorityQueue<Ev>((a, b) -> Long.compare(a.time, b.time));

    static long total;        // sum of all sizes
    static long unpinnedSum;  // sum of sizes of unpinned entries
    static long pinnedCount;
    static long hits;
    static long misses;
    static long evicted;
    static long expired;
    static long orderCounter;

    static int compareItems(Item a, Item b) {
        if (a.count != b.count) return Long.compare(a.count, b.count);
        if (a.lastUse != b.lastUse) return Long.compare(a.lastUse, b.lastUse);
        return Long.compare(a.order, b.order);
    }

    public static void main(String[] args) throws IOException {
        BufferedReader br = new BufferedReader(new InputStreamReader(System.in), 1 << 16);
        String first = nextLine(br);
        if (first == null) return;
        String[] h = first.trim().split("\\s+");
        long n = Long.parseLong(h[0]);
        C = Long.parseLong(h[1]);
        W = Long.parseLong(h[2]);

        StringBuilder out = new StringBuilder();
        for (long i = 0; i < n; i++) {
            String line = nextLine(br);
            if (line == null) break;
            String[] tk = line.trim().split("\\s+");
            long t = Long.parseLong(tk[0]);
            String op = tk[1];

            processTime(t);

            switch (op) {
                case "SET" -> {
                    long ttl = tk.length >= 5 ? Long.parseLong(tk[4]) : 0;
                    doSet(tk[2], Long.parseLong(tk[3]), ttl, t, out);
                }
                case "GET" -> doGet(tk[2], t, out);
                case "TOUCH" -> {
                    Item it = map.get(tk[2]);
                    if (it == null) {
                        out.append("MISS\n");
                    } else {
                        setExpiry(it, Long.parseLong(tk[3]), t);
                        out.append("OK\n");
                    }
                }
                case "DEL" -> {
                    Item it = map.get(tk[2]);
                    if (it == null) {
                        out.append("MISS\n");
                    } else {
                        removeEntry(it);
                        out.append("OK\n");
                    }
                }
                case "PIN" -> doPin(tk[2], out);
                case "UNPIN" -> doUnpin(tk[2], t, out);
                case "RENAME" -> doRename(tk[2], tk[3], out);
                case "STAT" -> out.append(map.size()).append(' ')
                        .append(total).append(' ')
                        .append(pinnedCount).append(' ')
                        .append(hits).append(' ')
                        .append(misses).append(' ')
                        .append(evicted).append(' ')
                        .append(expired).append('\n');
                case "DUMP" -> doDump(Long.parseLong(tk[2]), t, out);
                default -> {
                }
            }
        }

        BufferedWriter bw = new BufferedWriter(new OutputStreamWriter(System.out), 1 << 16);
        bw.write(out.toString());
        bw.flush();
    }

    static String nextLine(BufferedReader br) throws IOException {
        String s;
        while ((s = br.readLine()) != null) {
            if (!s.isBlank()) return s;
        }
        return null;
    }

    // Halve the count once per full W since base; move base forward accordingly.
    static void advance(Item it, long t) {
        long k = (t - it.base) / W;
        if (k > 0) {
            it.count = k >= 63 ? 0 : (it.count >> k);
            it.base += k * W;
        }
    }

    // Count as it would be at time t, without modifying the item.
    static long fadedCount(Item it, long t) {
        long k = (t - it.base) / W;
        return k >= 63 ? 0 : (it.count >> k);
    }

    static void detach(Item it) {
        if (it.inSet) {
            evictSet.remove(it);
            it.inSet = false;
        }
        it.fver++;
    }

    // Requires the item's count/base to be current as of the present time.
    static void attach(Item it) {
        if (!it.alive || it.pinned) return;
        evictSet.add(it);
        it.inSet = true;
        if (it.count > 0) {
            fadeQ.add(new Ev(it.base + W, it, it.fver));
        }
    }

    static void removeEntry(Item it) {
        if (it.inSet) {
            evictSet.remove(it);
            it.inSet = false;
        }
        it.fver++;
        it.alive = false;
        total -= it.size;
        if (it.pinned) {
            pinnedCount--;
        } else {
            unpinnedSum -= it.size;
        }
        map.remove(it.key);
    }

    static void setExpiry(Item it, long ttl, long t) {
        it.xver++;
        if (ttl > 0) {
            it.hasExp = true;
            it.expiry = t + ttl;
            expQ.add(new Ev(it.expiry, it, it.xver));
        } else {
            it.hasExp = false;
        }
    }

    static void processTime(long t) {
        while (!expQ.isEmpty() && expQ.peek().time <= t) {
            Ev ev = expQ.poll();
            Item it = ev.item;
            if (it.alive && it.hasExp && ev.ver == it.xver) {
                removeEntry(it);
                expired++;
            }
        }
        while (!fadeQ.isEmpty() && fadeQ.peek().time <= t) {
            Ev ev = fadeQ.poll();
            Item it = ev.item;
            if (!it.alive || !it.inSet || ev.ver != it.fver) continue;
            detach(it);
            advance(it, ev.time);
            attach(it);
        }
    }

    static void doSet(String key, long size, long ttl, long t, StringBuilder out) {
        Item ex = map.get(key);
        long oldSize = ex == null ? 0 : ex.size;
        long needed = total - oldSize + size - C;
        long sumEvictable = unpinnedSum - ((ex != null && !ex.pinned) ? ex.size : 0);
        if (needed > sumEvictable) {
            out.append("REJECT\n");
            return;
        }

        if (ex != null) detach(ex); // the entry being set is never evicted by its own SET

        StringBuilder ev = new StringBuilder("OK");
        while (needed > 0 && !evictSet.isEmpty()) {
            Item c = evictSet.first();
            ev.append(' ').append(c.key);
            needed -= c.size;
            evicted++;
            removeEntry(c);
        }

        if (ex != null) {
            long delta = size - ex.size;
            total += delta;
            if (!ex.pinned) unpinnedSum += delta;
            ex.size = size;
            advance(ex, t);
            ex.count += 1;
            ex.lastUse = t;
            setExpiry(ex, ttl, t);
            attach(ex);
        } else {
            Item ne = new Item();
            ne.key = key;
            ne.size = size;
            ne.count = 1;
            ne.base = t;
            ne.lastUse = t;
            ne.order = ++orderCounter;
            map.put(key, ne);
            total += size;
            unpinnedSum += size;
            setExpiry(ne, ttl, t);
            attach(ne);
        }
        out.append(ev).append('\n');
    }

    static void doGet(String key, long t, StringBuilder out) {
        Item it = map.get(key);
        if (it == null) {
            misses++;
            out.append("MISS\n");
            return;
        }
        hits++;
        detach(it);
        advance(it, t);
        it.count += 1;
        it.lastUse = t;
        attach(it);
        out.append("HIT ").append(it.size).append('\n');
    }

    static void doPin(String key, StringBuilder out) {
        Item it = map.get(key);
        if (it == null) {
            out.append("MISS\n");
            return;
        }
        if (!it.pinned) {
            detach(it);
            it.pinned = true;
            unpinnedSum -= it.size;
            pinnedCount++;
        }
        out.append("OK\n");
    }

    static void doUnpin(String key, long t, StringBuilder out) {
        Item it = map.get(key);
        if (it == null) {
            out.append("MISS\n");
            return;
        }
        if (it.pinned) {
            it.pinned = false;
            pinnedCount--;
            unpinnedSum += it.size;
            advance(it, t);
            attach(it);
        }
        out.append("OK\n");
    }

    static void doRename(String key, String nk, StringBuilder out) {
        Item it = map.get(key);
        if (it == null) {
            out.append("MISS\n");
            return;
        }
        if (key.equals(nk)) {
            out.append("OK\n");
            return;
        }
        Item other = map.get(nk);
        if (other != null) removeEntry(other);
        map.remove(key);
        it.key = nk;
        map.put(nk, it);
        out.append("OK\n");
    }

    static void doDump(long n, long t, StringBuilder out) {
        out.append("DUMP");
        long cnt = 0;
        for (Item it : evictSet) {
            if (cnt >= n) break;
            out.append(' ').append(it.key).append(':').append(fadedCount(it, t));
            cnt++;
        }
        out.append('\n');
    }
}
