import java.io.*;
import java.util.*;

public class Main {

    static final class Entry {
        String key;
        long size;
        long expiry = -1;   // -1 = no expiry
        long count;         // use count as of base
        long base;          // halving schedule base time
        long lastUse;
        final long order;
        boolean pinned;
        boolean inEvict;    // currently in evictSet
        long evTime = -1;   // next halving time, -1 = none scheduled

        Entry(String key, long size, long count, long base, long lastUse, long order) {
            this.key = key;
            this.size = size;
            this.count = count;
            this.base = base;
            this.lastUse = lastUse;
            this.order = order;
        }
    }

    static long W, C;
    static final HashMap<String, Entry> map = new HashMap<>();
    // non-pinned entries, ordered by eviction priority (faded count at current time)
    static final TreeSet<Entry> evictSet = new TreeSet<>(Main::cmpEvict);
    // scheduled halvings of non-pinned entries with count > 0
    static final TreeSet<Entry> events = new TreeSet<>(Main::cmpEvent);
    // entries with an expiry time
    static final TreeSet<Entry> expirySet = new TreeSet<>(Main::cmpExpiry);

    static long total, pinnedBytes, pinnedCount;
    static long hits, misses, evicted, expired, orderCounter;

    static int cmpEvict(Entry a, Entry b) {
        int c = Long.compare(a.count, b.count);
        if (c != 0) return c;
        c = Long.compare(a.lastUse, b.lastUse);
        if (c != 0) return c;
        return Long.compare(a.order, b.order);
    }

    static int cmpEvent(Entry a, Entry b) {
        int c = Long.compare(a.evTime, b.evTime);
        if (c != 0) return c;
        return Long.compare(a.order, b.order);
    }

    static int cmpExpiry(Entry a, Entry b) {
        int c = Long.compare(a.expiry, b.expiry);
        if (c != 0) return c;
        return Long.compare(a.order, b.order);
    }

    // Remove e from the ordered structures. Must be called before any field used by
    // the comparators changes.
    static void detach(Entry e) {
        if (e.inEvict) {
            evictSet.remove(e);
            e.inEvict = false;
        }
        if (e.evTime >= 0) {
            events.remove(e);
            e.evTime = -1;
        }
    }

    // Apply all halvings up to time t (floor((t - base) / W) of them).
    static void normalize(Entry e, long t) {
        long k = (t - e.base) / W;
        if (k > 0) {
            e.count = k >= 62 ? 0 : (e.count >> k);
            e.base += k * W;
        }
    }

    // Insert e back into the ordered structures (e must be detached and normalized).
    static void attach(Entry e) {
        if (!e.pinned) {
            evictSet.add(e);
            e.inEvict = true;
            if (e.count > 0) {
                e.evTime = e.base + W;   // always > current time after normalize
                events.add(e);
            }
        }
    }

    static void setExpiry(Entry e, long nv) {
        if (e.expiry >= 0) expirySet.remove(e);
        e.expiry = nv;
        if (nv >= 0) expirySet.add(e);
    }

    static void removeEntry(Entry e) {
        detach(e);
        if (e.expiry >= 0) {
            expirySet.remove(e);
            e.expiry = -1;
        }
        map.remove(e.key);
        total -= e.size;
        if (e.pinned) {
            pinnedBytes -= e.size;
            pinnedCount--;
        }
    }

    // Bring the state up to time t: expire entries and apply scheduled halvings.
    static void advance(long t) {
        while (!expirySet.isEmpty() && expirySet.first().expiry <= t) {
            Entry e = expirySet.pollFirst();
            e.expiry = -1;
            removeEntry(e);
            expired++;
        }
        while (!events.isEmpty() && events.first().evTime <= t) {
            Entry e = events.pollFirst();
            long when = e.evTime;
            e.evTime = -1;
            evictSet.remove(e);
            e.inEvict = false;
            normalize(e, when);
            attach(e);
        }
    }

    static void cmdSet(long t, String key, long size, long ttl, StringBuilder out) {
        Entry e = map.get(key);
        long selfSize = e == null ? 0 : e.size;
        long selfNonPinned = (e != null && !e.pinned) ? e.size : 0;
        long evictable = (total - pinnedBytes) - selfNonPinned;   // excluding this entry
        long need = (total - selfSize) + size - C;
        if (need > 0 && evictable < need) {
            out.append("REJECT\n");
            return;
        }
        if (e != null) {
            detach(e);
            normalize(e, t);
        }
        List<String> evictedKeys = new ArrayList<>();
        while (need > 0) {
            Entry v = evictSet.pollFirst();
            v.inEvict = false;
            evictedKeys.add(v.key);
            need -= v.size;
            removeEntry(v);
            evicted++;
        }
        if (e != null) {
            total += size - e.size;
            if (e.pinned) pinnedBytes += size - e.size;
            e.size = size;
            setExpiry(e, ttl >= 0 ? t + ttl : -1);
            e.count += 1;
            e.lastUse = t;
            attach(e);
        } else {
            Entry n = new Entry(key, size, 1, t, t, ++orderCounter);
            map.put(key, n);
            total += size;
            if (ttl >= 0) setExpiry(n, t + ttl);
            attach(n);
        }
        out.append("OK");
        for (String k : evictedKeys) out.append(' ').append(k);
        out.append('\n');
    }

    public static void main(String[] args) throws IOException {
        BufferedReader br = new BufferedReader(new InputStreamReader(System.in), 1 << 16);
        String line = nextNonBlank(br);
        StringTokenizer st = new StringTokenizer(line);
        long n = Long.parseLong(st.nextToken());
        C = Long.parseLong(st.nextToken());
        W = Long.parseLong(st.nextToken());

        StringBuilder out = new StringBuilder();
        for (long i = 0; i < n; i++) {
            line = nextNonBlank(br);
            if (line == null) break;
            String[] tok = line.trim().split("\\s+");
            long t = Long.parseLong(tok[0]);
            String op = tok[1];
            advance(t);
            switch (op) {
                case "SET": {
                    long size = Long.parseLong(tok[3]);
                    long ttl = tok.length >= 5 ? Long.parseLong(tok[4]) : -1;
                    cmdSet(t, tok[2], size, ttl, out);
                    break;
                }
                case "GET": {
                    Entry e = map.get(tok[2]);
                    if (e == null) {
                        misses++;
                        out.append("MISS\n");
                    } else {
                        hits++;
                        detach(e);
                        normalize(e, t);
                        e.count += 1;
                        e.lastUse = t;
                        attach(e);
                        out.append("HIT ").append(e.size).append('\n');
                    }
                    break;
                }
                case "TOUCH": {
                    long ttl = Long.parseLong(tok[3]);
                    Entry e = map.get(tok[2]);
                    if (e == null) {
                        out.append("MISS\n");
                    } else {
                        setExpiry(e, ttl == 0 ? -1 : t + ttl);
                        out.append("OK\n");
                    }
                    break;
                }
                case "DEL": {
                    Entry e = map.get(tok[2]);
                    if (e == null) {
                        out.append("MISS\n");
                    } else {
                        removeEntry(e);
                        out.append("OK\n");
                    }
                    break;
                }
                case "PIN": {
                    Entry e = map.get(tok[2]);
                    if (e == null) {
                        out.append("MISS\n");
                    } else {
                        if (!e.pinned) {
                            detach(e);
                            normalize(e, t);
                            e.pinned = true;
                            pinnedBytes += e.size;
                            pinnedCount++;
                            attach(e);   // pinned: stays out of the ordered structures
                        }
                        out.append("OK\n");
                    }
                    break;
                }
                case "UNPIN": {
                    Entry e = map.get(tok[2]);
                    if (e == null) {
                        out.append("MISS\n");
                    } else {
                        if (e.pinned) {
                            e.pinned = false;
                            pinnedBytes -= e.size;
                            pinnedCount--;
                            normalize(e, t);
                            attach(e);
                        }
                        out.append("OK\n");
                    }
                    break;
                }
                case "RENAME": {
                    String oldKey = tok[2];
                    String newKey = tok[3];
                    Entry e = map.get(oldKey);
                    if (e == null) {
                        out.append("MISS\n");
                    } else {
                        if (!oldKey.equals(newKey)) {
                            Entry f = map.get(newKey);
                            if (f != null) removeEntry(f);
                            map.remove(oldKey);
                            e.key = newKey;
                            map.put(newKey, e);
                        }
                        out.append("OK\n");
                    }
                    break;
                }
                case "STAT": {
                    out.append(map.size()).append(' ')
                       .append(total).append(' ')
                       .append(pinnedCount).append(' ')
                       .append(hits).append(' ')
                       .append(misses).append(' ')
                       .append(evicted).append(' ')
                       .append(expired).append('\n');
                    break;
                }
                case "DUMP": {
                    int want = Integer.parseInt(tok[2]);
                    out.append("DUMP");
                    int cnt = 0;
                    for (Entry e : evictSet) {
                        if (cnt >= want) break;
                        out.append(' ').append(e.key).append(':').append(e.count);
                        cnt++;
                    }
                    out.append('\n');
                    break;
                }
                default:
                    break;
            }
        }
        PrintWriter pw = new PrintWriter(new BufferedWriter(new OutputStreamWriter(System.out)));
        pw.print(out);
        pw.flush();
    }

    static String nextNonBlank(BufferedReader br) throws IOException {
        String s;
        while ((s = br.readLine()) != null) {
            if (!s.isBlank()) return s;
        }
        return null;
    }
}
