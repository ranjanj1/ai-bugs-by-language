import java.io.BufferedReader;
import java.io.IOException;
import java.io.InputStreamReader;
import java.nio.charset.StandardCharsets;
import java.time.LocalDate;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.Locale;

public class Main {

    static final class Bad extends RuntimeException {
        Bad() {
            super(null, null, false, false);
        }
    }

    enum Kind {
        SEC(0, 59, true), MIN(0, 59, true), HOUR(0, 23, true),
        DOM(1, 31, false), MONTH(1, 12, true), DOW(0, 7, true), YEAR(1900, 2199, false);

        final int lo, hi;
        final boolean wrap;

        Kind(int lo, int hi, boolean wrap) {
            this.lo = lo;
            this.hi = hi;
            this.wrap = wrap;
        }
    }

    static final String[] MONTHS = {"JAN", "FEB", "MAR", "APR", "MAY", "JUN", "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"};
    static final String[] DAYS = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"};

    // Valid range: [MIN_SEC, MAX_SEC). Times are naive epoch seconds (no time zone).
    static final long MIN_SEC = LocalDate.of(1900, 1, 1).toEpochDay() * 86400L;
    static final long MAX_SEC = LocalDate.of(2200, 1, 1).toEpochDay() * 86400L;

    static final int NM = 300 * 12; // months 1900-01 .. 2199-12
    static final long[] mFirst = new long[NM + 1]; // epoch day of the 1st of each month (index NM = 2200-01-01)
    static final int[] mLen = new int[NM];         // month length
    static final int[] mFw = new int[NM];          // weekday of the 1st (0 = Sunday)

    static {
        for (int mi = 0; mi < NM; mi++) {
            LocalDate d = LocalDate.of(1900 + mi / 12, mi % 12 + 1, 1);
            mFirst[mi] = d.toEpochDay();
            mLen[mi] = d.lengthOfMonth();
            mFw[mi] = (int) Math.floorMod(mFirst[mi] + 4, 7L); // 1970-01-01 was a Thursday (4)
        }
        mFirst[NM] = LocalDate.of(2200, 1, 1).toEpochDay();
    }

    /** Compiled schedule. */
    static final class Sched {
        boolean every;
        long period;
        long[] masks;   // per month: bit d set when day d matches
        int[] tod;      // sorted seconds-of-day that match
        long[] prefix;  // prefix[mi] = matching times in months before mi
    }

    /** Parsed cron fields. */
    static final class Spec {
        final boolean[] sec = new boolean[60];
        final boolean[] min = new boolean[60];
        final boolean[] hour = new boolean[24];
        final boolean[] month = new boolean[13];
        final boolean[] year = new boolean[2200];
        final boolean[] domPlain = new boolean[32];
        final boolean[] domLast = new boolean[31]; // offsets o for "L-o" (o = 0 for "L")
        final boolean[] domNear = new boolean[32]; // n for "nW"
        boolean domLW;
        boolean domQ, dowQ, domStar, dowStar;
        final boolean[] dowRaw = new boolean[8];   // index 0..7 (7 = Sunday)
        final boolean[] dowLast = new boolean[7];  // "dL"
        final List<int[]> dowNth = new ArrayList<>(); // {weekday, n} for "d#n"
    }

    // ------------------------------------------------------------------ parsing helpers

    static boolean allDigits(String s) {
        if (s.isEmpty()) return false;
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i);
            if (c < '0' || c > '9') return false;
        }
        return true;
    }

    /** s must be all digits. Values too large to matter are capped. */
    static int parseDigits(String s) {
        int i = 0;
        while (i < s.length() - 1 && s.charAt(i) == '0') i++;
        String t = s.substring(i);
        if (t.length() > 6) return 1_000_000;
        return Integer.parseInt(t);
    }

    static long parseLongCap(String s) {
        int i = 0;
        while (i < s.length() - 1 && s.charAt(i) == '0') i++;
        String t = s.substring(i);
        if (t.length() > 15) return Long.MAX_VALUE / 4;
        return Long.parseLong(t);
    }

    static int parseValue(String s, Kind k) {
        String u = s.toUpperCase(Locale.ROOT);
        if (allDigits(u)) return parseDigits(u);
        if (k == Kind.MONTH) {
            for (int i = 0; i < 12; i++) if (MONTHS[i].equals(u)) return i + 1;
        }
        if (k == Kind.DOW) {
            for (int i = 0; i < 7; i++) if (DAYS[i].equals(u)) return i;
        }
        throw new Bad();
    }

    /** Adds one generic item (value, range, optionally with /step, or *) to target. */
    static void addItem(String item, Kind k, boolean[] target) {
        boolean dow = k == Kind.DOW;
        int lo = k.lo, hi = k.hi;
        String base = item;
        int step = 1;
        boolean hasStep = false;
        int slash = item.indexOf('/');
        if (slash >= 0) {
            if (item.indexOf('/', slash + 1) >= 0) throw new Bad();
            base = item.substring(0, slash);
            String st = item.substring(slash + 1);
            if (!allDigits(st)) throw new Bad();
            step = parseDigits(st);
            if (step < 1 || step > 9999) throw new Bad();
            hasStep = true;
        }
        List<Integer> seq = new ArrayList<>();
        if (base.equals("*")) {
            int top = dow ? 6 : hi;
            for (int v = lo; v <= top; v++) seq.add(v);
        } else {
            int dash = base.indexOf('-');
            if (dash >= 0) {
                if (base.indexOf('-', dash + 1) >= 0) throw new Bad();
                int a = parseValue(base.substring(0, dash), k);
                int b = parseValue(base.substring(dash + 1), k);
                if (a < lo || a > hi || b < lo || b > hi) throw new Bad();
                if (dow && a == 7) a = 0; // a range starting with 7 starts with 0
                if (a <= b) {
                    for (int v = a; v <= b; v++) seq.add(v);
                } else if (k.wrap) {
                    for (int v = a; v <= (dow ? 6 : hi); v++) seq.add(v);
                    for (int v = lo; v <= b; v++) seq.add(v);
                } else {
                    throw new Bad();
                }
            } else {
                int a = parseValue(base, k);
                if (a < lo || a > hi) throw new Bad();
                if (!hasStep) {
                    seq.add(a);
                } else if (dow && a == 7) {
                    seq.add(7);
                } else {
                    for (int v = a; v <= hi; v++) seq.add(v);
                }
            }
        }
        for (int i = 0; i < seq.size(); i += step) target[seq.get(i)] = true;
    }

    static void addField(String f, Kind k, boolean[] target) {
        for (String it : f.split(",", -1)) {
            if (it.isEmpty()) throw new Bad();
            addItem(it, k, target);
        }
    }

    static void addDomItem(String item, Spec sp) {
        String u = item.toUpperCase(Locale.ROOT);
        if (u.equals("L")) {
            sp.domLast[0] = true;
            return;
        }
        if (u.equals("LW")) {
            sp.domLW = true;
            return;
        }
        if (u.startsWith("L-")) {
            String r = u.substring(2);
            if (!allDigits(r)) throw new Bad();
            int n = parseDigits(r);
            if (n < 1 || n > 30) throw new Bad();
            sp.domLast[n] = true;
            return;
        }
        if (u.endsWith("W")) {
            String r = u.substring(0, u.length() - 1);
            if (!allDigits(r)) throw new Bad();
            int n = parseDigits(r);
            if (n < 1 || n > 31) throw new Bad();
            sp.domNear[n] = true;
            return;
        }
        addItem(item, Kind.DOM, sp.domPlain);
    }

    static int dowValue(String s) {
        if (s.isEmpty()) throw new Bad();
        int v = parseValue(s, Kind.DOW);
        if (v < 0 || v > 7) throw new Bad();
        return v == 7 ? 0 : v;
    }

    static void addDowItem(String item, Spec sp) {
        String u = item.toUpperCase(Locale.ROOT);
        int hash = u.indexOf('#');
        if (hash >= 0) {
            if (u.indexOf('#', hash + 1) >= 0) throw new Bad();
            String n = u.substring(hash + 1);
            if (!allDigits(n)) throw new Bad();
            int nn = parseDigits(n);
            if (nn < 1 || nn > 5) throw new Bad();
            sp.dowNth.add(new int[]{dowValue(u.substring(0, hash)), nn});
            return;
        }
        if (u.length() > 1 && u.endsWith("L")) {
            sp.dowLast[dowValue(u.substring(0, u.length() - 1))] = true;
            return;
        }
        addItem(item, Kind.DOW, sp.dowRaw);
    }

    static Spec parseSpec(String[] f) {
        Spec sp = new Spec();
        addField(f[0], Kind.SEC, sp.sec);
        addField(f[1], Kind.MIN, sp.min);
        addField(f[2], Kind.HOUR, sp.hour);

        String dom = f[3];
        if (dom.equals("?")) {
            sp.domQ = true;
            sp.domStar = true;
        } else {
            if (dom.startsWith("*")) sp.domStar = true;
            for (String it : dom.split(",", -1)) {
                if (it.isEmpty()) throw new Bad();
                addDomItem(it, sp);
            }
        }

        addField(f[4], Kind.MONTH, sp.month);

        String dow = f[5];
        if (dow.equals("?")) {
            sp.dowQ = true;
            sp.dowStar = true;
        } else {
            if (dow.startsWith("*")) sp.dowStar = true;
            for (String it : dow.split(",", -1)) {
                if (it.isEmpty()) throw new Bad();
                addDowItem(it, sp);
            }
        }
        if (sp.domQ && sp.dowQ) throw new Bad();

        if (f.length == 7) {
            addField(f[6], Kind.YEAR, sp.year);
        } else {
            Arrays.fill(sp.year, 1900, 2200, true);
        }
        return sp;
    }

    // ------------------------------------------------------------------ calendar helpers

    /** Day of month n (1..31) nearest weekday rule, for a month of length len whose day 1 is weekday fw. */
    static int nearestDay(int n, int len, int fw) {
        int wd = (fw + n - 1) % 7;
        if (wd == 6) return n > 1 ? n - 1 : n + 2;   // Saturday
        if (wd == 0) return n < len ? n + 1 : n - 2; // Sunday
        return n;
    }

    static int lastWeekdayDay(int len, int fw) {
        int wd = (fw + len - 1) % 7;
        if (wd == 6) return len - 1;
        if (wd == 0) return len - 2;
        return len;
    }

    static Sched buildCron(Spec sp) {
        boolean andMode = sp.domStar || sp.dowStar;

        // table[(len-28)*7 + fw] = bitmask of matching days for a month with that length and first weekday
        long[] table = new long[28];
        for (int li = 0; li < 4; li++) {
            int len = 28 + li;
            for (int fw = 0; fw < 7; fw++) {
                boolean[] domDay = new boolean[len + 1];
                boolean[] dowDay = new boolean[len + 1];
                if (sp.domQ) {
                    for (int d = 1; d <= len; d++) domDay[d] = true;
                } else {
                    for (int d = 1; d <= len; d++) if (sp.domPlain[d]) domDay[d] = true;
                    for (int o = 0; o <= 30; o++) if (sp.domLast[o] && len - o >= 1) domDay[len - o] = true;
                    for (int n = 1; n <= 31; n++) {
                        if (sp.domNear[n] && n <= len) domDay[nearestDay(n, len, fw)] = true;
                    }
                    if (sp.domLW) domDay[lastWeekdayDay(len, fw)] = true;
                }
                for (int d = 1; d <= len; d++) {
                    int wd = (fw + d - 1) % 7;
                    boolean ok = sp.dowQ || (wd == 0 ? (sp.dowRaw[0] || sp.dowRaw[7]) : sp.dowRaw[wd]);
                    if (!ok) {
                        for (int[] nth : sp.dowNth) {
                            if (nth[0] == wd && (d - 1) / 7 + 1 == nth[1]) {
                                ok = true;
                                break;
                            }
                        }
                    }
                    if (!ok && sp.dowLast[wd] && d + 7 > len) ok = true;
                    dowDay[d] = ok;
                }
                long m = 0L;
                for (int d = 1; d <= len; d++) {
                    boolean ok = andMode ? (domDay[d] && dowDay[d]) : (domDay[d] || dowDay[d]);
                    if (ok) m |= 1L << d;
                }
                table[li * 7 + fw] = m;
            }
        }

        Sched s = new Sched();
        s.masks = new long[NM];
        for (int mi = 0; mi < NM; mi++) {
            boolean yearOk = sp.year[1900 + mi / 12];
            boolean monthOk = sp.month[mi % 12 + 1];
            s.masks[mi] = (yearOk && monthOk) ? table[(mLen[mi] - 28) * 7 + mFw[mi]] : 0L;
        }

        int cnt = 0;
        for (int h = 0; h < 24; h++) {
            if (!sp.hour[h]) continue;
            for (int mm = 0; mm < 60; mm++) {
                if (!sp.min[mm]) continue;
                for (int ss = 0; ss < 60; ss++) if (sp.sec[ss]) cnt++;
            }
        }
        s.tod = new int[cnt];
        int k = 0;
        for (int h = 0; h < 24; h++) {
            if (!sp.hour[h]) continue;
            for (int mm = 0; mm < 60; mm++) {
                if (!sp.min[mm]) continue;
                for (int ss = 0; ss < 60; ss++) if (sp.sec[ss]) s.tod[k++] = h * 3600 + mm * 60 + ss;
            }
        }

        s.prefix = new long[NM + 1];
        for (int mi = 0; mi < NM; mi++) {
            s.prefix[mi + 1] = s.prefix[mi] + (long) Long.bitCount(s.masks[mi]) * cnt;
        }
        return s;
    }

    static Sched cronSched(String[] f) {
        return buildCron(parseSpec(f));
    }

    static Sched compileExpr(String[] tk, int start) {
        int cnt = tk.length - start;
        if (cnt <= 0) throw new Bad();
        if (tk[start].startsWith("@")) {
            String w = tk[start].toLowerCase(Locale.ROOT);
            if (cnt == 1) {
                String[] f;
                switch (w) {
                    case "@yearly": f = new String[]{"0", "0", "0", "1", "1", "*"}; break;
                    case "@monthly": f = new String[]{"0", "0", "0", "1", "*", "*"}; break;
                    case "@weekly": f = new String[]{"0", "0", "0", "*", "*", "0"}; break;
                    case "@daily": f = new String[]{"0", "0", "0", "*", "*", "*"}; break;
                    case "@hourly": f = new String[]{"0", "0", "*", "*", "*", "*"}; break;
                    default: throw new Bad();
                }
                return cronSched(f);
            }
            if (cnt == 2 && w.equals("@every")) {
                String v = tk[start + 1].toLowerCase(Locale.ROOT);
                if (v.length() < 2) throw new Bad();
                char u = v.charAt(v.length() - 1);
                String digits = v.substring(0, v.length() - 1);
                long mult;
                if (u == 's') mult = 1;
                else if (u == 'm') mult = 60;
                else if (u == 'h') mult = 3600;
                else throw new Bad();
                if (!allDigits(digits)) throw new Bad();
                long n = parseLongCap(digits);
                if (n < 1 || n > 1_000_000_000L) throw new Bad();
                Sched s = new Sched();
                s.every = true;
                s.period = n * mult;
                return s;
            }
            throw new Bad();
        }
        if (cnt != 6 && cnt != 7) throw new Bad();
        return cronSched(Arrays.copyOfRange(tk, start, tk.length));
    }

    // ------------------------------------------------------------------ queries

    static int monthIndex(LocalDate ld) {
        return (ld.getYear() - 1900) * 12 + ld.getMonthValue() - 1;
    }

    static int lowerBound(int[] a, int x) { // first index with a[i] >= x
        int lo = 0, hi = a.length;
        while (lo < hi) {
            int mid = (lo + hi) >>> 1;
            if (a[mid] < x) lo = mid + 1;
            else hi = mid;
        }
        return lo;
    }

    static int upperBound(int[] a, int x) { // first index with a[i] > x
        int lo = 0, hi = a.length;
        while (lo < hi) {
            int mid = (lo + hi) >>> 1;
            if (a[mid] <= x) lo = mid + 1;
            else hi = mid;
        }
        return lo;
    }

    static long ceilDiv(long a, long b) {
        return -Math.floorDiv(-a, b);
    }

    static void doNext(StringBuilder out, Sched s, int n, long from) {
        int found = 0;
        long start = Math.max(from, MIN_SEC);
        if (start < MAX_SEC) {
            if (s.every) {
                long p = s.period;
                long t = ceilDiv(start, p) * p;
                while (found < n && t < MAX_SEC) {
                    appendTime(out, t);
                    found++;
                    t += p;
                }
            } else {
                long day = Math.floorDiv(start, 86400L);
                int sod = (int) Math.floorMod(start, 86400L);
                LocalDate ld = LocalDate.ofEpochDay(day);
                int mi = monthIndex(ld);
                int dd = ld.getDayOfMonth();
                search:
                for (int m = mi; m < NM; m++) {
                    long mask = s.masks[m];
                    if (m == mi) mask &= ~((1L << dd) - 1);
                    while (mask != 0) {
                        int d = Long.numberOfTrailingZeros(mask);
                        mask &= mask - 1;
                        int j = (m == mi && d == dd) ? lowerBound(s.tod, sod) : 0;
                        for (; j < s.tod.length; j++) {
                            appendTime(out, (mFirst[m] + d - 1) * 86400L + s.tod[j]);
                            found++;
                            if (found == n) break search;
                        }
                    }
                }
            }
        }
        if (found < n) out.append("END\n");
    }

    static void doLast(StringBuilder out, Sched s, long before) {
        long t0 = Math.min(before - 1, MAX_SEC - 1);
        if (t0 < MIN_SEC) {
            out.append("NONE\n");
            return;
        }
        if (s.every) {
            long t = Math.floorDiv(t0, s.period) * s.period;
            if (t >= MIN_SEC) appendTime(out, t);
            else out.append("NONE\n");
            return;
        }
        long day = Math.floorDiv(t0, 86400L);
        int sod = (int) Math.floorMod(t0, 86400L);
        LocalDate ld = LocalDate.ofEpochDay(day);
        int mi = monthIndex(ld);
        int dd = ld.getDayOfMonth();
        for (int m = mi; m >= 0; m--) {
            long mask = s.masks[m];
            if (m == mi) mask &= (1L << (dd + 1)) - 1;
            while (mask != 0) {
                int d = 63 - Long.numberOfLeadingZeros(mask);
                mask &= ~(1L << d);
                int j;
                if (m == mi && d == dd) {
                    j = upperBound(s.tod, sod) - 1;
                    if (j < 0) continue;
                } else {
                    j = s.tod.length - 1;
                }
                appendTime(out, (mFirst[m] + d - 1) * 86400L + s.tod[j]);
                return;
            }
        }
        out.append("NONE\n");
    }

    /** Matching times t with MIN_SEC <= t < X. */
    static long cntCron(Sched s, long x) {
        if (x <= MIN_SEC) return 0;
        if (x >= MAX_SEC) return s.prefix[NM];
        long day = Math.floorDiv(x, 86400L);
        int sod = (int) Math.floorMod(x, 86400L);
        LocalDate ld = LocalDate.ofEpochDay(day);
        int mi = monthIndex(ld);
        int dd = ld.getDayOfMonth();
        long mask = s.masks[mi];
        long res = s.prefix[mi] + (long) Long.bitCount(mask & ((1L << dd) - 1)) * s.tod.length;
        if (((mask >>> dd) & 1L) != 0) res += lowerBound(s.tod, sod);
        return res;
    }

    static long cntEvery(long p, long x) {
        long c = Math.min(Math.max(x, MIN_SEC), MAX_SEC);
        return ceilDiv(c, p) - ceilDiv(MIN_SEC, p);
    }

    static long countTimes(Sched s, long from, long to) {
        long a, b;
        if (s.every) {
            a = cntEvery(s.period, from);
            b = cntEvery(s.period, to);
        } else {
            a = cntCron(s, from);
            b = cntCron(s, to);
        }
        return Math.max(0L, b - a);
    }

    // ------------------------------------------------------------------ I/O

    static long parseDateTime(String d, String t) {
        String[] a = d.split("-");
        String[] b = t.split(":");
        if (a.length != 3 || b.length != 3) throw new Bad();
        LocalDate ld = LocalDate.of(Integer.parseInt(a[0]), Integer.parseInt(a[1]), Integer.parseInt(a[2]));
        return ld.toEpochDay() * 86400L
                + Integer.parseInt(b[0]) * 3600L
                + Integer.parseInt(b[1]) * 60L
                + Integer.parseInt(b[2]);
    }

    static void pad(StringBuilder sb, int v, int w) {
        String s = Integer.toString(v);
        for (int i = s.length(); i < w; i++) sb.append('0');
        sb.append(s);
    }

    static void appendTime(StringBuilder out, long e) {
        long day = Math.floorDiv(e, 86400L);
        int sod = (int) Math.floorMod(e, 86400L);
        LocalDate ld = LocalDate.ofEpochDay(day);
        pad(out, ld.getYear(), 4);
        out.append('-');
        pad(out, ld.getMonthValue(), 2);
        out.append('-');
        pad(out, ld.getDayOfMonth(), 2);
        out.append(' ');
        pad(out, sod / 3600, 2);
        out.append(':');
        pad(out, sod / 60 % 60, 2);
        out.append(':');
        pad(out, sod % 60, 2);
        out.append('\n');
    }

    static void process(String line, StringBuilder out) {
        String[] tk = line.split("\\s+");
        String cmd = tk[0].toUpperCase(Locale.ROOT);
        switch (cmd) {
            case "NEXT": {
                if (!allDigits(tk[1])) throw new Bad();
                int n = parseDigits(tk[1]);
                if (n < 1 || n > 50) throw new Bad();
                long from = parseDateTime(tk[2], tk[3]);
                Sched s = compileExpr(tk, 4);
                doNext(out, s, n, from);
                break;
            }
            case "COUNT": {
                long from = parseDateTime(tk[1], tk[2]);
                long to = parseDateTime(tk[3], tk[4]);
                Sched s = compileExpr(tk, 5);
                out.append(countTimes(s, from, to)).append('\n');
                break;
            }
            case "LAST": {
                long before = parseDateTime(tk[1], tk[2]);
                Sched s = compileExpr(tk, 3);
                doLast(out, s, before);
                break;
            }
            default:
                throw new Bad();
        }
    }

    public static void main(String[] args) throws IOException {
        BufferedReader br = new BufferedReader(new InputStreamReader(System.in, StandardCharsets.UTF_8));
        StringBuilder out = new StringBuilder();
        String line;
        while ((line = br.readLine()) != null) {
            String t = line.trim();
            if (t.isEmpty()) continue;
            StringBuilder local = new StringBuilder();
            try {
                process(t, local);
            } catch (RuntimeException e) {
                local.setLength(0);
                local.append("BAD\n");
            }
            out.append(local);
        }
        System.out.print(out);
        System.out.flush();
    }
}
