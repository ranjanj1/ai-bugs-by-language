import java.io.BufferedReader;
import java.io.IOException;
import java.io.InputStreamReader;
import java.nio.charset.StandardCharsets;
import java.time.LocalDate;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;

public class Main {

    static final int FIRST_YEAR = 1900;
    static final int LAST_YEAR = 2199;
    static final int NMONTHS = (LAST_YEAR - FIRST_YEAR + 1) * 12; // 3600

    // Per month index i (0 = 1900-01): epoch day of the 1st, length, weekday of the 1st (0 = Sunday).
    // Index NMONTHS is 2200-01 (exclusive end).
    static final long[] MF_EPOCH = new long[NMONTHS + 1];
    static final int[] MLEN = new int[NMONTHS + 1];
    static final int[] MFDOW = new int[NMONTHS + 1];

    static final long T_MIN;   // 1900-01-01 00:00:00 (as seconds, wall clock treated as UTC)
    static final long T_END;   // 2200-01-01 00:00:00 (exclusive)
    static final long NONE = Long.MIN_VALUE;
    static final boolean[] NO_DAYS = new boolean[32];
    static final Map<String, Spec> CACHE = new HashMap<>();

    static final String[] MONTH_NAMES = {"JAN", "FEB", "MAR", "APR", "MAY", "JUN",
                                         "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"};
    static final String[] DAY_NAMES = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"};

    static final int SEC = 0, MIN = 1, HOUR = 2, DOM = 3, MON = 4, DOW = 5, YEAR = 6;

    static {
        for (int i = 0; i <= NMONTHS; i++) {
            LocalDate d = LocalDate.of(FIRST_YEAR + i / 12, i % 12 + 1, 1);
            MF_EPOCH[i] = d.toEpochDay();
            MLEN[i] = d.lengthOfMonth();
            MFDOW[i] = (int) Math.floorMod(MF_EPOCH[i] + 4, 7L); // 1970-01-01 was a Thursday
        }
        T_MIN = MF_EPOCH[0] * 86400L;
        T_END = MF_EPOCH[NMONTHS] * 86400L;
    }

    /** A compiled time expression. */
    static final class Spec {
        final boolean[] sec = new boolean[60];
        final boolean[] min = new boolean[60];
        final boolean[] hour = new boolean[24];
        final boolean[] mon = new boolean[13];
        final boolean[] year = new boolean[LAST_YEAR - FIRST_YEAR + 1];

        final boolean[] dom = new boolean[32];        // plain day-of-month values 1..31
        final boolean[] domLastOff = new boolean[31]; // L-n, index n (1..30)
        final boolean[] domNearW = new boolean[32];   // nW, index n (1..31)
        boolean domLast;                               // L
        boolean domLW;                                 // LW
        boolean domStar;

        final boolean[] dow = new boolean[7];          // plain weekday values 0..6 (Sunday = 0)
        final boolean[][] dowNth = new boolean[7][6];  // d#n, [weekday][n]
        final boolean[] dowLast = new boolean[7];      // dL
        boolean dowStar;

        final boolean[][] pat = new boolean[28][];     // cached day-match patterns by (weekday of 1st, length)
        int[] tods;                                    // sorted seconds-of-day that match
        long[] pref;                                   // prefix counts of matching days per month (lazy)

        boolean every;                                 // @every form
        long period;                                   // seconds
    }

    static RuntimeException bad() {
        return new IllegalArgumentException("bad expression");
    }

    // ------------------------------------------------------------------ main

    public static void main(String[] args) throws IOException {
        BufferedReader in = new BufferedReader(new InputStreamReader(System.in, StandardCharsets.UTF_8));
        StringBuilder out = new StringBuilder();
        String line;
        while ((line = in.readLine()) != null) {
            String t = line.trim();
            if (t.isEmpty()) continue;
            try {
                runCommand(t, out);
            } catch (RuntimeException e) {
                out.append("BAD\n");
            }
        }
        System.out.print(out);
        System.out.flush();
    }

    static void runCommand(String t, StringBuilder out) {
        String[] tok = t.split("\\s+");
        String cmd = tok[0].toUpperCase(Locale.ROOT);
        if (cmd.equals("NEXT")) {
            int n = Integer.parseInt(tok[1]);
            long from = parseTime(tok[2], tok[3]);
            Spec sp = compile(tok, 4);
            List<Long> res = sp.every ? nextEvery(sp.period, from, n) : nextCron(sp, from, n);
            StringBuilder sb = new StringBuilder();
            for (long x : res) sb.append(fmt(x)).append('\n');
            if (res.size() < n) sb.append("END\n");
            out.append(sb);
        } else if (cmd.equals("COUNT")) {
            long from = parseTime(tok[1], tok[2]);
            long to = parseTime(tok[3], tok[4]);
            Spec sp = compile(tok, 5);
            long c;
            if (sp.every) {
                c = countEvery(sp.period, from, to);
            } else {
                if (sp.pref == null) sp.pref = buildPref(sp);
                long lo = Math.max(from, T_MIN);
                long hi = Math.min(to, T_END);
                c = hi <= lo ? 0 : countBefore(sp, hi) - countBefore(sp, lo);
            }
            out.append(c).append('\n');
        } else if (cmd.equals("LAST")) {
            long before = parseTime(tok[1], tok[2]);
            Spec sp = compile(tok, 3);
            long r = sp.every ? lastEvery(sp.period, before) : lastCron(sp, before);
            out.append(r == NONE ? "NONE" : fmt(r)).append('\n');
        } else {
            out.append("BAD\n");
        }
    }

    // ------------------------------------------------------------------ time helpers

    static long parseTime(String d, String t) {
        String[] a = d.split("-");
        String[] b = t.split(":");
        if (a.length != 3 || b.length != 3) throw bad();
        int y = Integer.parseInt(a[0]);
        int mo = Integer.parseInt(a[1]);
        int dd = Integer.parseInt(a[2]);
        int h = Integer.parseInt(b[0]);
        int mi = Integer.parseInt(b[1]);
        int s = Integer.parseInt(b[2]);
        if (h < 0 || h > 23 || mi < 0 || mi > 59 || s < 0 || s > 59) throw bad();
        long ed = LocalDate.of(y, mo, dd).toEpochDay();
        return ed * 86400L + h * 3600L + mi * 60L + s;
    }

    static String fmt(long t) {
        long day = Math.floorDiv(t, 86400L);
        int tod = (int) Math.floorMod(t, 86400L);
        LocalDate ld = LocalDate.ofEpochDay(day);
        StringBuilder sb = new StringBuilder(19);
        pad(sb, ld.getYear(), 4);
        sb.append('-');
        pad(sb, ld.getMonthValue(), 2);
        sb.append('-');
        pad(sb, ld.getDayOfMonth(), 2);
        sb.append(' ');
        pad(sb, tod / 3600, 2);
        sb.append(':');
        pad(sb, (tod / 60) % 60, 2);
        sb.append(':');
        pad(sb, tod % 60, 2);
        return sb.toString();
    }

    static void pad(StringBuilder sb, int v, int w) {
        String s = Integer.toString(v);
        for (int i = s.length(); i < w; i++) sb.append('0');
        sb.append(s);
    }

    static int lowerBound(int[] a, int x) { // first index with a[i] >= x
        int lo = 0, hi = a.length;
        while (lo < hi) {
            int mid = (lo + hi) >>> 1;
            if (a[mid] < x) lo = mid + 1; else hi = mid;
        }
        return lo;
    }

    static int upperBound(int[] a, int x) { // first index with a[i] > x
        int lo = 0, hi = a.length;
        while (lo < hi) {
            int mid = (lo + hi) >>> 1;
            if (a[mid] <= x) lo = mid + 1; else hi = mid;
        }
        return lo;
    }

    // ------------------------------------------------------------------ parsing

    static int parseNum(String s) {
        if (s.isEmpty()) throw bad();
        long v = 0;
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i);
            if (c < '0' || c > '9') throw bad();
            v = v * 10 + (c - '0');
            if (v > 1_000_000_000_000L) v = 1_000_000_000_001L; // clamp: stays invalid
        }
        return v > Integer.MAX_VALUE ? Integer.MAX_VALUE : (int) v;
    }

    static int domainLo(int kind) {
        switch (kind) {
            case MON:
            case DOM:
                return 1;
            case YEAR:
                return FIRST_YEAR;
            default:
                return 0;
        }
    }

    static int domainHi(int kind) {
        switch (kind) {
            case SEC:
            case MIN:
                return 59;
            case HOUR:
                return 23;
            case DOM:
                return 31;
            case MON:
                return 12;
            case DOW:
                return 7;
            default:
                return LAST_YEAR;
        }
    }

    static int parseValue(String s, int kind) {
        if (kind == MON) {
            for (int i = 0; i < 12; i++) if (MONTH_NAMES[i].equals(s)) return i + 1;
        } else if (kind == DOW) {
            for (int i = 0; i < 7; i++) if (DAY_NAMES[i].equals(s)) return i;
        }
        int v = parseNum(s);
        if (v < domainLo(kind) || v > domainHi(kind)) throw bad();
        return v;
    }

    /** Values of a generic item (value, a-b, *, each optionally /k), in cron order. */
    static List<Integer> itemValues(String item, int kind) {
        int slash = item.indexOf('/');
        String base = slash >= 0 ? item.substring(0, slash) : item;
        int step = 1;
        if (slash >= 0) {
            step = parseNum(item.substring(slash + 1));
            if (step < 1 || step > 9999) throw bad();
        }
        int L = domainLo(kind);
        int H = domainHi(kind);
        List<Integer> seq = new ArrayList<>();
        int dash = base.indexOf('-');
        if (base.equals("*")) {
            int top = kind == DOW ? 6 : H;
            for (int v = L; v <= top; v++) seq.add(v);
        } else if (dash >= 0) {
            int a = parseValue(base.substring(0, dash), kind);
            int b = parseValue(base.substring(dash + 1), kind);
            if (kind == DOW && a == 7) a = 0; // a range starting with 7 starts with 0
            if (a <= b) {
                for (int v = a; v <= b; v++) seq.add(v);
            } else {
                if (kind == DOM || kind == YEAR) throw bad();
                for (int v = a; v <= H; v++) seq.add(v);   // wrap round the end
                for (int v = L; v <= b; v++) seq.add(v);
            }
        } else {
            int a = parseValue(base, kind);
            if (slash < 0) {
                seq.add(a);
                return seq;
            }
            if (kind == DOW && a == 7) { // 7/k is only 7
                seq.add(7);
                return seq;
            }
            for (int v = a; v <= H; v++) seq.add(v);   // a/k means a-max/k
        }
        List<Integer> out = new ArrayList<>();
        for (int i = 0; i < seq.size(); i += step) out.add(seq.get(i));
        return out;
    }

    static void applyField(String field, int kind, Spec sp) {
        for (String item : field.split(",", -1)) {
            for (int v : itemValues(item, kind)) {
                switch (kind) {
                    case SEC: sp.sec[v] = true; break;
                    case MIN: sp.min[v] = true; break;
                    case HOUR: sp.hour[v] = true; break;
                    case MON: sp.mon[v] = true; break;
                    case YEAR: sp.year[v - FIRST_YEAR] = true; break;
                    default: break;
                }
            }
        }
    }

    static void applyDom(String field, Spec sp) {
        for (String item : field.split(",", -1)) {
            if (item.equals("L")) {
                sp.domLast = true;
            } else if (item.equals("LW")) {
                sp.domLW = true;
            } else if (item.startsWith("L-")) {
                int n = parseNum(item.substring(2));
                if (n < 1 || n > 30) throw bad();
                sp.domLastOff[n] = true;
            } else if (item.length() > 1 && item.charAt(item.length() - 1) == 'W') {
                int n = parseNum(item.substring(0, item.length() - 1));
                if (n < 1 || n > 31) throw bad();
                sp.domNearW[n] = true;
            } else {
                for (int v : itemValues(item, DOM)) sp.dom[v] = true;
            }
        }
    }

    static void applyDow(String field, Spec sp) {
        for (String item : field.split(",", -1)) {
            int hash = item.indexOf('#');
            if (hash >= 0) {
                int d = parseValue(item.substring(0, hash), DOW);
                if (d == 7) d = 0;
                int n = parseNum(item.substring(hash + 1));
                if (n < 1 || n > 5) throw bad();
                sp.dowNth[d][n] = true;
            } else if (item.length() > 1 && item.charAt(item.length() - 1) == 'L') {
                int d = parseValue(item.substring(0, item.length() - 1), DOW);
                if (d == 7) d = 0;
                sp.dowLast[d] = true;
            } else {
                for (int v : itemValues(item, DOW)) sp.dow[v % 7] = true;
            }
        }
    }

    static Spec build(String[] f) {
        if (f.length == 2 && f[0].equals("@EVERY")) {
            String u = f[1];
            if (u.length() < 2) throw bad();
            char unit = u.charAt(u.length() - 1);
            long mul;
            if (unit == 'S') mul = 1;
            else if (unit == 'M') mul = 60;
            else if (unit == 'H') mul = 3600;
            else throw bad();
            int n = parseNum(u.substring(0, u.length() - 1));
            if (n < 1 || n > 1_000_000_000) throw bad();
            Spec sp = new Spec();
            sp.every = true;
            sp.period = n * mul;
            return sp;
        }
        if (f.length == 1 && f[0].startsWith("@")) {
            String m;
            switch (f[0]) {
                case "@YEARLY": m = "0 0 0 1 1 *"; break;
                case "@MONTHLY": m = "0 0 0 1 * *"; break;
                case "@WEEKLY": m = "0 0 0 * * 0"; break;
                case "@DAILY": m = "0 0 0 * * *"; break;
                case "@HOURLY": m = "0 0 * * * *"; break;
                default: throw bad();
            }
            return build(m.split(" "));
        }
        if (f.length != 6 && f.length != 7) throw bad();

        Spec sp = new Spec();
        String dom = f[3];
        String dow = f[5];
        boolean domQ = dom.equals("?");
        boolean dowQ = dow.equals("?");
        if (domQ && dowQ) throw bad();
        sp.domStar = domQ || dom.startsWith("*");
        sp.dowStar = dowQ || dow.startsWith("*");
        if (domQ) Arrays.fill(sp.dom, 1, 32, true);
        else applyDom(dom, sp);
        if (dowQ) Arrays.fill(sp.dow, true);
        else applyDow(dow, sp);

        applyField(f[0], SEC, sp);
        applyField(f[1], MIN, sp);
        applyField(f[2], HOUR, sp);
        applyField(f[4], MON, sp);
        if (f.length == 7) applyField(f[6], YEAR, sp);
        else Arrays.fill(sp.year, true);

        int nh = 0, nm = 0, ns = 0;
        for (boolean b : sp.hour) if (b) nh++;
        for (boolean b : sp.min) if (b) nm++;
        for (boolean b : sp.sec) if (b) ns++;
        int[] t = new int[nh * nm * ns];
        int p = 0;
        for (int h = 0; h < 24; h++) {
            if (!sp.hour[h]) continue;
            for (int mi = 0; mi < 60; mi++) {
                if (!sp.min[mi]) continue;
                for (int s = 0; s < 60; s++) {
                    if (sp.sec[s]) t[p++] = h * 3600 + mi * 60 + s;
                }
            }
        }
        sp.tods = t;
        return sp;
    }

    static Spec compile(String[] tok, int from) {
        int m = tok.length - from;
        if (m <= 0) throw bad();
        String[] f = new String[m];
        StringBuilder key = new StringBuilder();
        for (int i = 0; i < m; i++) {
            f[i] = tok[from + i].toUpperCase(Locale.ROOT);
            key.append(f[i]).append(' ');
        }
        String k = key.toString();
        Spec sp = CACHE.get(k);
        if (sp == null) {
            sp = build(f);
            CACHE.put(k, sp);
        }
        return sp;
    }

    // ------------------------------------------------------------------ day matching

    static int nearestWeekday(int n, int last, int fd) {
        int wd = (fd + n - 1) % 7;
        if (wd == 6) return n > 1 ? n - 1 : n + 2;      // Saturday
        if (wd == 0) return n < last ? n + 1 : n - 2;   // Sunday
        return n;
    }

    static boolean[] computePattern(Spec sp, int fd, int last) {
        boolean[] domOK = new boolean[32];
        boolean[] dowOK = new boolean[32];
        boolean[] res = new boolean[32];
        for (int d = 1; d <= last; d++) {
            domOK[d] = sp.dom[d];
            int wd = (fd + d - 1) % 7;
            int k = (d - 1) / 7 + 1;
            dowOK[d] = sp.dow[wd] || sp.dowNth[wd][k] || (sp.dowLast[wd] && d + 7 > last);
        }
        if (sp.domLast) domOK[last] = true;
        for (int n = 1; n <= 30 && n < last; n++) {
            if (sp.domLastOff[n]) domOK[last - n] = true;
        }
        for (int n = 1; n <= last; n++) {
            if (sp.domNearW[n]) domOK[nearestWeekday(n, last, fd)] = true;
        }
        if (sp.domLW) {
            int lwd = (fd + last - 1) % 7;
            int lw = lwd == 6 ? last - 1 : (lwd == 0 ? last - 2 : last);
            domOK[lw] = true;
        }
        boolean and = sp.domStar || sp.dowStar;
        for (int d = 1; d <= last; d++) {
            res[d] = and ? (domOK[d] && dowOK[d]) : (domOK[d] || dowOK[d]);
        }
        return res;
    }

    /** Matching days of month index idx (index 1..last). Do not modify the result. */
    static boolean[] matchDays(Spec sp, int idx) {
        int yi = idx / 12;
        int mi = idx % 12 + 1;
        if (!sp.year[yi] || !sp.mon[mi]) return NO_DAYS;
        int last = MLEN[idx];
        int fd = MFDOW[idx];
        int slot = fd * 4 + (last - 28);
        if (sp.pat[slot] == null) sp.pat[slot] = computePattern(sp, fd, last);
        return sp.pat[slot];
    }

    static long[] buildPref(Spec sp) {
        long[] pref = new long[NMONTHS + 1];
        for (int i = 0; i < NMONTHS; i++) {
            boolean[] md = matchDays(sp, i);
            int c = 0;
            for (int d = 1; d <= MLEN[i]; d++) if (md[d]) c++;
            pref[i + 1] = pref[i] + c;
        }
        return pref;
    }

    /** Number of matching times t with T_MIN <= t < x. */
    static long countBefore(Spec sp, long x) {
        if (x <= T_MIN) return 0;
        if (x >= T_END) return sp.pref[NMONTHS] * sp.tods.length;
        long day = Math.floorDiv(x, 86400L);
        int tod = (int) Math.floorMod(x, 86400L);
        LocalDate ld = LocalDate.ofEpochDay(day);
        int idx = (ld.getYear() - FIRST_YEAR) * 12 + ld.getMonthValue() - 1;
        int dd = ld.getDayOfMonth();
        long total = sp.pref[idx] * sp.tods.length;
        boolean[] md = matchDays(sp, idx);
        int c = 0;
        for (int d = 1; d < dd; d++) if (md[d]) c++;
        total += (long) c * sp.tods.length;
        if (md[dd]) total += lowerBound(sp.tods, tod);
        return total;
    }

    // ------------------------------------------------------------------ cron search

    static List<Long> nextCron(Spec sp, long from, int n) {
        List<Long> out = new ArrayList<>();
        long start = Math.max(from, T_MIN);
        if (start >= T_END) return out;
        long day = Math.floorDiv(start, 86400L);
        int stod = (int) Math.floorMod(start, 86400L);
        LocalDate ld = LocalDate.ofEpochDay(day);
        int sidx = (ld.getYear() - FIRST_YEAR) * 12 + ld.getMonthValue() - 1;
        int sd = ld.getDayOfMonth();
        int sj = lowerBound(sp.tods, stod);
        for (int idx = sidx; idx < NMONTHS && out.size() < n; idx++) {
            boolean[] md = matchDays(sp, idx);
            int d0 = idx == sidx ? sd : 1;
            for (int d = d0; d <= MLEN[idx] && out.size() < n; d++) {
                if (!md[d]) continue;
                long ds = (MF_EPOCH[idx] + d - 1) * 86400L;
                int j = (idx == sidx && d == sd) ? sj : 0;
                for (; j < sp.tods.length && out.size() < n; j++) {
                    out.add(ds + sp.tods[j]);
                }
            }
        }
        return out;
    }

    static long lastCron(Spec sp, long before) {
        long bound = Math.min(before, T_END);
        if (bound <= T_MIN) return NONE;
        long limit = bound - 1; // inclusive upper limit
        long day = Math.floorDiv(limit, 86400L);
        int ltod = (int) Math.floorMod(limit, 86400L);
        LocalDate ld = LocalDate.ofEpochDay(day);
        int lidx = (ld.getYear() - FIRST_YEAR) * 12 + ld.getMonthValue() - 1;
        int ldd = ld.getDayOfMonth();
        for (int idx = lidx; idx >= 0; idx--) {
            boolean[] md = matchDays(sp, idx);
            int top = idx == lidx ? ldd : MLEN[idx];
            for (int d = top; d >= 1; d--) {
                if (!md[d]) continue;
                int j;
                if (idx == lidx && d == ldd) j = upperBound(sp.tods, ltod) - 1;
                else j = sp.tods.length - 1;
                if (j >= 0) return (MF_EPOCH[idx] + d - 1) * 86400L + sp.tods[j];
            }
        }
        return NONE;
    }

    // ------------------------------------------------------------------ @every

    static List<Long> nextEvery(long p, long from, int n) {
        List<Long> out = new ArrayList<>();
        long start = Math.max(from, T_MIN);
        if (start >= T_END) return out;
        long k = -Math.floorDiv(-start, p); // ceil(start / p)
        long t = k * p;
        while (t < T_END && out.size() < n) {
            out.add(t);
            t += p;
        }
        return out;
    }

    static long lastEvery(long p, long before) {
        long bound = Math.min(before, T_END);
        if (bound <= T_MIN) return NONE;
        long t = Math.floorDiv(bound - 1, p) * p;
        return t >= T_MIN ? t : NONE;
    }

    static long countEvery(long p, long from, long to) {
        long lo = Math.max(from, T_MIN);
        long hi = Math.min(to, T_END);
        if (hi <= lo) return 0;
        return Math.floorDiv(hi - 1, p) - Math.floorDiv(lo - 1, p);
    }
}
