import java.io.BufferedReader;
import java.io.BufferedWriter;
import java.io.IOException;
import java.io.InputStreamReader;
import java.io.OutputStreamWriter;
import java.io.PrintWriter;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;

public class Main {
    static final long DAY = 86400L;
    static final int YEAR_LO = 1980;
    static final int YEAR_HI = 2080;
    static final long BOUND_DAY = daysFromCivil(2070, 1, 1);
    static final long[] MONTH_DAYS = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};

    static final class Zone {
        final long std;
        final long dst;
        long[] tInst = new long[0];      // sorted UTC instants where the offset state changes
        boolean[] tNew = new boolean[0]; // true if the state after tInst[i] is daylight time

        Zone(long std, long dst) {
            this.std = std;
            this.dst = dst;
        }
    }

    static final class Meeting {
        final String id;
        final Zone zone;
        final long dur;      // seconds
        final long[] starts; // sorted UTC start instants (epoch seconds)

        Meeting(String id, Zone zone, long dur, long[] starts) {
            this.id = id;
            this.zone = zone;
            this.dur = dur;
            this.starts = starts;
        }
    }

    static final class Occ {
        final Meeting m;
        final long s;
        final long e;

        Occ(Meeting m, long s, long e) {
            this.m = m;
            this.s = s;
            this.e = e;
        }
    }

    static final class LongBuf {
        long[] a = new long[256];
        int n = 0;

        void add(long v) {
            if (n == a.length) a = Arrays.copyOf(a, n * 2);
            a[n++] = v;
        }
    }

    static final Map<String, Zone> zones = new HashMap<>();
    static final List<Meeting> meetings = new ArrayList<>();

    public static void main(String[] args) throws IOException {
        BufferedReader in = new BufferedReader(new InputStreamReader(System.in));
        StringBuilder out = new StringBuilder();
        String line;
        while ((line = in.readLine()) != null) {
            line = line.trim();
            if (line.isEmpty()) continue;
            String[] t = line.split("\\s+");
            String cmd = t[0];
            if (cmd.equals("FIXED")) {
                defineFixed(t);
            } else if (cmd.equals("ZONE")) {
                defineZone(t);
            } else if (cmd.equals("MEET")) {
                defineMeet(t);
            } else if (cmd.equals("RANGE")) {
                doRange(t, out);
            } else if (cmd.equals("CLASH")) {
                doClash(t, out);
            }
        }
        PrintWriter pw = new PrintWriter(new BufferedWriter(new OutputStreamWriter(System.out)));
        pw.print(out);
        pw.flush();
    }

    // ---------------------------------------------------------------- commands

    static void defineFixed(String[] t) {
        long off = parseOffset(t[2]);
        zones.put(t[1], new Zone(off, off));
    }

    static void defineZone(String[] t) {
        long std = parseOffset(t[2]);
        long dst = parseOffset(t[3]);
        long[] sr = parseRule(t[4]); // month, week, dow, time-of-day seconds
        long[] er = parseRule(t[5]);
        int n = 2 * (YEAR_HI - YEAR_LO + 1);
        long[][] tr = new long[n][];
        int k = 0;
        for (long y = YEAR_LO; y <= YEAR_HI; y++) {
            long s = ruleDay(y, sr[0], sr[1], sr[2]) * DAY + sr[3] - std; // start: local standard time
            long e = ruleDay(y, er[0], er[1], er[2]) * DAY + er[3] - dst; // end: local daylight time
            tr[k++] = new long[]{s, 1};
            tr[k++] = new long[]{e, 0};
        }
        Arrays.sort(tr, (a, b) -> Long.compare(a[0], b[0]));
        Zone z = new Zone(std, dst);
        z.tInst = new long[n];
        z.tNew = new boolean[n];
        for (int i = 0; i < n; i++) {
            z.tInst[i] = tr[i][0];
            z.tNew[i] = tr[i][1] == 1;
        }
        zones.put(t[1], z);
    }

    static void defineMeet(String[] t) {
        Zone z = zones.get(t[2]);
        long startDay = parseDate(t[3]);
        long tsec = parseTime(t[4]);
        long minutes = Long.parseLong(t[5]);
        String rule = t[6];

        long untilDay = Long.MAX_VALUE;
        long count = Long.MAX_VALUE;
        Set<Long> except = new HashSet<>();
        int i = 7;
        while (i < t.length) {
            String w = t[i];
            if (w.equals("COUNT") && i + 1 < t.length) {
                count = Long.parseLong(t[i + 1]);
                i += 2;
            } else if (w.equals("UNTIL") && i + 1 < t.length) {
                untilDay = parseDate(t[i + 1]);
                i += 2;
            } else if (w.equals("EXCEPT") && i + 1 < t.length) {
                for (String d : t[i + 1].split(",")) {
                    if (!d.isEmpty()) except.add(parseDate(d));
                }
                i += 2;
            } else {
                i++;
            }
        }

        long limit = Math.min(BOUND_DAY, untilDay);
        LongBuf days = new LongBuf();
        genDays(rule, startDay, limit, days);

        // COUNT counts rule dates, including those removed by EXCEPT.
        long take = Math.min((long) days.n, Math.max(0L, count));
        long[] starts = new long[(int) take];
        int cnt = 0;
        for (int j = 0; j < take; j++) {
            long d = days.a[j];
            if (except.contains(d)) continue;
            starts[cnt++] = localToUtc(z, d * DAY + tsec);
        }
        starts = Arrays.copyOf(starts, cnt);
        Arrays.sort(starts);
        meetings.add(new Meeting(t[1], z, minutes * 60, starts));
    }

    static void doRange(String[] t, StringBuilder out) {
        long from = parseUtc(t[1]);
        long to = parseUtc(t[2]);
        List<Occ> list = new ArrayList<>();
        for (Meeting m : meetings) {
            long[] st = m.starts;
            // occurrence [s, s+dur) meets [from, to) iff s < to and s + dur > from
            int lo = lowerBound(st, from - m.dur + 1);
            int hi = lowerBound(st, to);
            for (int i = lo; i < hi; i++) {
                list.add(new Occ(m, st[i], st[i] + m.dur));
            }
        }
        if (list.isEmpty()) {
            out.append("NONE\n");
            return;
        }
        list.sort((a, b) -> {
            if (a.s != b.s) return Long.compare(a.s, b.s);
            int c = a.m.id.compareTo(b.m.id);
            if (c != 0) return c;
            return Long.compare(a.e, b.e);
        });
        for (Occ o : list) {
            out.append(o.m.id).append(' ');
            appendUtc(out, o.s);
            out.append(' ');
            appendUtc(out, o.e);
            out.append(' ');
            appendLocal(out, o.m.zone, o.s);
            out.append(' ');
            appendLocal(out, o.m.zone, o.e);
            out.append('\n');
        }
    }

    static void doClash(String[] t, StringBuilder out) {
        long from = parseUtc(t[1]);
        long to = parseUtc(t[2]);
        LongBuf ss = new LongBuf();
        LongBuf ee = new LongBuf();
        for (Meeting m : meetings) {
            long[] st = m.starts;
            int lo = lowerBound(st, from - m.dur + 1);
            int hi = lowerBound(st, to);
            for (int i = lo; i < hi; i++) {
                ss.add(st[i]);
                ee.add(st[i] + m.dur);
            }
        }
        int n = ss.n;
        long[] s = Arrays.copyOf(ss.a, n);
        long[] e = Arrays.copyOf(ee.a, n);
        Arrays.sort(s);
        Arrays.sort(e);
        // Two intervals with positive length are disjoint iff one ends at or before the other starts,
        // and exactly one of those holds. So count disjoint pairs as sum over j of #{i : e_i <= s_j}.
        long disjoint = 0;
        for (int j = 0; j < n; j++) {
            disjoint += upperBound(e, s[j]);
        }
        long all = (long) n * (n - 1) / 2;
        out.append(all - disjoint).append('\n');
    }

    // ---------------------------------------------------------------- zones

    // Returns the offset (seconds) in force at UTC instant t.
    static long offsetAt(Zone z, long t) {
        long[] ti = z.tInst;
        if (ti.length == 0) return z.std;
        int lo = 0;
        int hi = ti.length;
        while (lo < hi) {
            int mid = (lo + hi) >>> 1;
            if (ti[mid] <= t) lo = mid + 1;
            else hi = mid;
        }
        boolean dst = (lo == 0) ? !z.tNew[0] : z.tNew[lo - 1];
        return dst ? z.dst : z.std;
    }

    // Converts a local wall-clock time (seconds, as if UTC) to a UTC instant.
    static long localToUtc(Zone z, long local) {
        long best = Long.MAX_VALUE;
        long t1 = local - z.std;
        if (offsetAt(z, t1) == z.std) best = Math.min(best, t1);
        long t2 = local - z.dst;
        if (offsetAt(z, t2) == z.dst) best = Math.min(best, t2);
        // Skipped local time (gap): the occurrence starts later by the gap, which equals local - std.
        if (best == Long.MAX_VALUE) best = local - z.std;
        return best; // ambiguous local time (overlap): earliest instant
    }

    // Day number (epoch days) of the rule date in year y, month m.
    // w is 1..4 for the nth such weekday, 5 for the last one. dowSun: 0 = Sunday .. 6 = Saturday.
    static long ruleDay(long y, long m, long w, long dowSun) {
        long dw = (dowSun + 6) % 7; // Monday-based: Monday 0 .. Sunday 6
        long first = daysFromCivil(y, m, 1);
        if (w == 5) {
            long last = first + dim(y, m) - 1;
            return last - Math.floorMod(mondayIdx(last) - dw, 7L);
        }
        return first + Math.floorMod(dw - mondayIdx(first), 7L) + 7L * (w - 1);
    }

    static long[] parseRule(String s) {
        String[] ab = s.split("/");
        String[] p = ab[0].split("\\.");
        return new long[]{
                Long.parseLong(p[0]),
                Long.parseLong(p[1]),
                Long.parseLong(p[2]),
                parseTime(ab[1])
        };
    }

    // ---------------------------------------------------------------- occurrence generation

    // Appends, in increasing order, the local epoch days of rule occurrences in [startDay, limit].
    static void genDays(String rule, long startDay, long limit, LongBuf out) {
        String[] p = rule.split("/");
        if (p[0].equals("D")) {
            long k = Math.max(1L, Long.parseLong(p[1]));
            for (long d = startDay; d <= limit; d += k) out.add(d);
        } else if (p[0].equals("W")) {
            long k = Math.max(1L, Long.parseLong(p[1]));
            boolean[] sel = new boolean[7];
            for (String dd : p[2].split(",")) sel[dowCode(dd)] = true;
            long w0 = startDay - mondayIdx(startDay); // Monday of the week containing startDay
            for (long j = 0; w0 + 7 * j <= limit; j++) {
                if (j % k != 0) continue;
                for (int o = 0; o < 7; o++) {
                    if (!sel[o]) continue;
                    long d = w0 + 7 * j + o;
                    if (d >= startDay && d <= limit) out.add(d);
                }
            }
        } else if (p[0].equals("M")) {
            long k = Math.max(1L, Long.parseLong(p[1]));
            long n = Long.parseLong(p[2]);
            long[] c = civil(startDay);
            long mi0 = c[0] * 12 + (c[1] - 1);
            for (long i = 0; ; i++) {
                long mi = mi0 + i;
                long y = Math.floorDiv(mi, 12L);
                long m = Math.floorMod(mi, 12L) + 1;
                long first = daysFromCivil(y, m, 1);
                if (first > limit) break;
                if (i % k != 0) continue;
                if (n >= 1 && n <= dim(y, m)) {
                    long d = first + n - 1;
                    if (d >= startDay && d <= limit) out.add(d);
                }
            }
        } else if (p[0].equals("N")) {
            long k = Math.max(1L, Long.parseLong(p[1]));
            String ws = p[2];
            int w = Integer.parseInt(ws.substring(0, ws.length() - 2));
            int code = dowCode(ws.substring(ws.length() - 2));
            long[] c = civil(startDay);
            long mi0 = c[0] * 12 + (c[1] - 1);
            for (long i = 0; ; i++) {
                long mi = mi0 + i;
                long y = Math.floorDiv(mi, 12L);
                long m = Math.floorMod(mi, 12L) + 1;
                long first = daysFromCivil(y, m, 1);
                if (first > limit) break;
                if (i % k != 0) continue;
                long len = dim(y, m);
                long d;
                boolean ok;
                if (w > 0) {
                    d = first + Math.floorMod(code - mondayIdx(first), 7L) + 7L * (w - 1);
                    ok = d < first + len;
                } else {
                    long last = first + len - 1;
                    d = last - Math.floorMod(mondayIdx(last) - code, 7L) - 7L * (-w - 1);
                    ok = d >= first;
                }
                if (ok && d >= startDay && d <= limit) out.add(d);
            }
        }
    }

    // ---------------------------------------------------------------- date helpers

    // Monday = 0 .. Sunday = 6
    static long mondayIdx(long day) {
        return Math.floorMod(day + 3, 7L); // 1970-01-01 was a Thursday
    }

    // Monday = 0 .. Sunday = 6
    static int dowCode(String s) {
        switch (s) {
            case "MO": return 0;
            case "TU": return 1;
            case "WE": return 2;
            case "TH": return 3;
            case "FR": return 4;
            case "SA": return 5;
            default: return 6;
        }
    }

    static long dim(long y, long m) {
        if (m == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0)) return 29;
        return MONTH_DAYS[(int) m - 1];
    }

    // Days since 1970-01-01 for a proleptic Gregorian date.
    static long daysFromCivil(long y, long m, long d) {
        if (m <= 2) y -= 1;
        long era = Math.floorDiv(y, 400L);
        long yoe = y - era * 400;
        long mp = (m + 9) % 12;
        long doy = (153 * mp + 2) / 5 + d - 1;
        long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
        return era * 146097 + doe - 719468;
    }

    // {year, month, day} for an epoch day.
    static long[] civil(long z) {
        z += 719468;
        long era = Math.floorDiv(z, 146097L);
        long doe = z - era * 146097;
        long yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
        long y = yoe + era * 400;
        long doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
        long mp = (5 * doy + 2) / 153;
        long d = doy - (153 * mp + 2) / 5 + 1;
        long m = mp < 10 ? mp + 3 : mp - 9;
        return new long[]{m <= 2 ? y + 1 : y, m, d};
    }

    // ---------------------------------------------------------------- parsing

    static long parseOffset(String s) {
        long sign = 1;
        int i = 0;
        char c = s.charAt(0);
        if (c == '+') {
            i = 1;
        } else if (c == '-') {
            sign = -1;
            i = 1;
        }
        String[] p = s.substring(i).split(":");
        long hh = Long.parseLong(p[0]);
        long mm = p.length > 1 ? Long.parseLong(p[1]) : 0;
        return sign * (hh * 3600 + mm * 60);
    }

    static long parseTime(String s) {
        String[] p = s.split(":");
        return Long.parseLong(p[0]) * 3600 + Long.parseLong(p[1]) * 60;
    }

    static long parseDate(String s) {
        String[] p = s.split("-");
        return daysFromCivil(Long.parseLong(p[0]), Long.parseLong(p[1]), Long.parseLong(p[2]));
    }

    // "YYYY-MM-DDTHH:MM" -> UTC epoch seconds
    static long parseUtc(String s) {
        int k = s.indexOf('T');
        return parseDate(s.substring(0, k)) * DAY + parseTime(s.substring(k + 1));
    }

    // ---------------------------------------------------------------- search

    static int lowerBound(long[] a, long key) {
        int lo = 0;
        int hi = a.length;
        while (lo < hi) {
            int mid = (lo + hi) >>> 1;
            if (a[mid] < key) lo = mid + 1;
            else hi = mid;
        }
        return lo;
    }

    static int upperBound(long[] a, long key) {
        int lo = 0;
        int hi = a.length;
        while (lo < hi) {
            int mid = (lo + hi) >>> 1;
            if (a[mid] <= key) lo = mid + 1;
            else hi = mid;
        }
        return lo;
    }

    // ---------------------------------------------------------------- output

    static void appendPadded(StringBuilder sb, long v, int width) {
        String s = Long.toString(v);
        for (int i = s.length(); i < width; i++) sb.append('0');
        sb.append(s);
    }

    // Appends YYYY-MM-DDTHH:MM for a wall-clock value given in seconds since epoch.
    static void appendDateTime(StringBuilder sb, long sec) {
        long day = Math.floorDiv(sec, DAY);
        long sod = Math.floorMod(sec, DAY);
        long[] c = civil(day);
        appendPadded(sb, c[0], 4);
        sb.append('-');
        appendPadded(sb, c[1], 2);
        sb.append('-');
        appendPadded(sb, c[2], 2);
        sb.append('T');
        appendPadded(sb, sod / 3600, 2);
        sb.append(':');
        appendPadded(sb, (sod % 3600) / 60, 2);
    }

    static void appendUtc(StringBuilder sb, long t) {
        appendDateTime(sb, t);
        sb.append('Z');
    }

    static void appendLocal(StringBuilder sb, Zone z, long t) {
        long off = offsetAt(z, t);
        appendDateTime(sb, t + off);
        sb.append(off < 0 ? '-' : '+');
        long a = Math.abs(off);
        appendPadded(sb, a / 3600, 2);
        sb.append(':');
        appendPadded(sb, (a % 3600) / 60, 2);
    }
}
