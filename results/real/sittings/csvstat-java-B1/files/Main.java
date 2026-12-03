import java.io.IOException;
import java.math.BigInteger;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Collections;
import java.util.HashMap;
import java.util.HashSet;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.Set;

public class Main {

    /** Thrown for every error; the kind is printed as "ERROR kind". */
    static final class Fail extends RuntimeException {
        final String kind;

        Fail(String kind) {
            super(null, null, false, false);
            this.kind = kind;
        }
    }

    // Item kinds
    static final int K_COUNT = 0, K_PLAIN = 1, K_FILLED = 2, K_UNIQ = 3, K_SUM = 4, K_MEAN = 5,
            K_MIN = 6, K_MAX = 7, K_MEDIAN = 8, K_DEV = 9, K_FIRST = 10, K_LAST = 11, K_PCT = 12;

    static final class Item {
        int kind;
        int pct;
        String name;   // column name (plain item or function argument)
        int col = -1;  // resolved column index
    }

    static final class Request {
        final List<String> keys = new ArrayList<>();
        final List<Item> items = new ArrayList<>();
        final List<int[]> sorts = new ArrayList<>(); // {item index (0-based), 1 = descending}
        int top = Integer.MAX_VALUE;
    }

    // Value types
    static final int T_MISSING = 0, T_NUM = 1, T_DEV = 2, T_TEXT = 3;

    /** A computed item value. NUM/DEV: value p/q with q > 0. TEXT: string s. */
    static final class Val {
        final int t;
        final BigInteger p, q;
        final String s;

        Val(int t, BigInteger p, BigInteger q, String s) {
            this.t = t;
            this.p = p;
            this.q = q;
            this.s = s;
        }
    }

    static final Val MISSING = new Val(T_MISSING, null, null, null);

    static final class Group {
        final List<Integer> rows; // record indices
        Val[] vals;

        Group(List<Integer> rows) {
            this.rows = rows;
        }
    }

    static final BigInteger ONE = BigInteger.ONE;
    static final BigInteger TWO = BigInteger.TWO;
    static final BigInteger E4 = BigInteger.valueOf(10_000L);
    static final BigInteger E6 = BigInteger.valueOf(1_000_000L);
    static final BigInteger E8 = BigInteger.valueOf(100_000_000L);
    static final BigInteger E16 = E8.multiply(E8);
    static final BigInteger TWENTY_THOUSAND = BigInteger.valueOf(20_000L);
    static final BigInteger FOUR_E8 = BigInteger.valueOf(400_000_000L);
    static final BigInteger HUNDRED = BigInteger.valueOf(100L);

    public static void main(String[] args) throws IOException {
        byte[] data = System.in.readAllBytes();
        String input = new String(data, StandardCharsets.UTF_8);
        String out;
        try {
            out = run(input);
        } catch (Fail f) {
            out = "ERROR " + f.kind + "\n";
        }
        byte[] bytes = out.getBytes(StandardCharsets.UTF_8);
        System.out.write(bytes, 0, bytes.length);
        System.out.flush();
    }

    static String run(String input) {
        int nl = input.indexOf('\n');
        String reqLine = nl < 0 ? input : input.substring(0, nl);
        String csv = nl < 0 ? "" : input.substring(nl + 1);
        if (reqLine.endsWith("\r")) {
            reqLine = reqLine.substring(0, reqLine.length() - 1);
        }

        Request req = parseRequest(reqLine);            // REQUEST errors first
        List<String[]> recs = parseCsv(csv);            // CSV errors
        if (recs.isEmpty()) {
            throw new Fail("CSV");
        }
        String[] header = recs.get(0);

        // Column names: trimmed header fields, first occurrence wins.
        Map<String, Integer> colOf = new HashMap<>();
        for (int i = 0; i < header.length; i++) {
            colOf.putIfAbsent(trimSpaces(header[i]), i);
        }

        // COLUMN errors
        Set<Integer> keySet = new HashSet<>();
        int[] keyCols = new int[req.keys.size()];
        for (int j = 0; j < keyCols.length; j++) {
            Integer c = colOf.get(req.keys.get(j));
            if (c == null) {
                throw new Fail("COLUMN");
            }
            keyCols[j] = c;
            keySet.add(c);
        }
        for (Item it : req.items) {
            if (it.kind == K_COUNT) {
                continue;
            }
            Integer c = colOf.get(it.name);
            if (c == null) {
                throw new Fail("COLUMN");
            }
            if (it.kind == K_PLAIN && !keySet.contains(c)) {
                throw new Fail("COLUMN");
            }
            it.col = c;
        }

        // FIELDS error
        for (int i = 1; i < recs.size(); i++) {
            if (recs.get(i).length > header.length) {
                throw new Fail("FIELDS");
            }
        }

        // Grouping
        int total = recs.size();
        List<Group> groups = new ArrayList<>();
        if (keyCols.length == 0) {
            List<Integer> rows = new ArrayList<>();
            for (int r = 1; r < total; r++) {
                rows.add(r);
            }
            groups.add(new Group(rows));
        } else {
            Map<List<String>, List<Integer>> map = new LinkedHashMap<>();
            for (int r = 1; r < total; r++) {
                String[] rec = recs.get(r);
                List<String> key = new ArrayList<>(keyCols.length);
                for (int c : keyCols) {
                    key.add(cell(rec, c));
                }
                map.computeIfAbsent(key, k -> new ArrayList<>()).add(r);
            }
            for (List<Integer> rows : map.values()) {
                groups.add(new Group(rows));
            }
        }

        // Item values per group
        Map<Integer, BigInteger[]> numCache = new HashMap<>();
        for (Group g : groups) {
            g.vals = new Val[req.items.size()];
            for (int k = 0; k < req.items.size(); k++) {
                g.vals[k] = compute(req.items.get(k), g, recs, numCache);
            }
        }

        // Sort (stable) and TOP
        groups.sort((x, y) -> compareGroups(x, y, req.sorts));
        int shown = (int) Math.min((long) req.top, (long) groups.size());
        StringBuilder sb = new StringBuilder();
        for (int gi = 0; gi < shown; gi++) {
            Group g = groups.get(gi);
            for (int k = 0; k < g.vals.length; k++) {
                if (k > 0) {
                    sb.append('|');
                }
                sb.append(display(g.vals[k]));
            }
            sb.append('\n');
        }
        return sb.toString();
    }

    // ---------------------------------------------------------------- request

    static Request parseRequest(String line) {
        String[] t = line.split(" ", -1);
        int n = t.length;
        int pos = 0;
        Request req = new Request();

        if (pos < n && t[pos].equals("KEY")) {
            pos++;
            if (pos >= n) {
                throw new Fail("REQUEST");
            }
            for (String nm : t[pos].split(",", -1)) {
                if (!isIdent(nm)) {
                    throw new Fail("REQUEST");
                }
                req.keys.add(nm);
            }
            pos++;
        }

        if (pos >= n || !t[pos].equals("SHOW")) {
            throw new Fail("REQUEST");
        }
        pos++;
        if (pos >= n) {
            throw new Fail("REQUEST");
        }
        for (String tok : t[pos].split(",", -1)) {
            req.items.add(parseItem(tok));
        }
        pos++;

        if (pos < n && t[pos].equals("SORT")) {
            pos++;
            if (pos >= n) {
                throw new Fail("REQUEST");
            }
            for (String tok : t[pos].split(",", -1)) {
                req.sorts.add(parseSort(tok, req.items.size()));
            }
            pos++;
        }

        if (pos < n && t[pos].equals("TOP")) {
            pos++;
            if (pos >= n) {
                throw new Fail("REQUEST");
            }
            req.top = parseTop(t[pos]);
            pos++;
        }

        if (pos != n) {
            throw new Fail("REQUEST");
        }
        return req;
    }

    static Item parseItem(String tok) {
        Item it = new Item();
        if (tok.equals("count")) {
            it.kind = K_COUNT;
            return it;
        }
        int open = tok.indexOf('(');
        if (open < 0) {
            if (!isIdent(tok)) {
                throw new Fail("REQUEST");
            }
            it.kind = K_PLAIN;
            it.name = tok;
            return it;
        }
        if (!tok.endsWith(")")) {
            throw new Fail("REQUEST");
        }
        String fn = tok.substring(0, open);
        String arg = tok.substring(open + 1, tok.length() - 1);
        if (!isIdent(arg)) {
            throw new Fail("REQUEST");
        }
        it.name = arg;

        if (fn.length() >= 2 && fn.charAt(0) == 'p' && allDigits(fn.substring(1))) {
            String ds = fn.substring(1);
            if (ds.length() > 1 && ds.charAt(0) == '0') {
                throw new Fail("REQUEST");
            }
            if (ds.length() > 3) {
                throw new Fail("REQUEST");
            }
            int nn = Integer.parseInt(ds);
            if (nn > 100) {
                throw new Fail("REQUEST");
            }
            it.kind = K_PCT;
            it.pct = nn;
            return it;
        }
        switch (fn) {
            case "filled": it.kind = K_FILLED; break;
            case "uniq": it.kind = K_UNIQ; break;
            case "sum": it.kind = K_SUM; break;
            case "mean": it.kind = K_MEAN; break;
            case "min": it.kind = K_MIN; break;
            case "max": it.kind = K_MAX; break;
            case "median": it.kind = K_MEDIAN; break;
            case "dev": it.kind = K_DEV; break;
            case "first": it.kind = K_FIRST; break;
            case "last": it.kind = K_LAST; break;
            default: throw new Fail("REQUEST");
        }
        return it;
    }

    static int[] parseSort(String tok, int nItems) {
        boolean desc = tok.startsWith("-");
        String d = desc ? tok.substring(1) : tok;
        if (d.isEmpty() || d.length() > 9 || d.charAt(0) == '0' || !allDigits(d)) {
            throw new Fail("REQUEST");
        }
        int v = Integer.parseInt(d);
        if (v < 1 || v > nItems) {
            throw new Fail("REQUEST");
        }
        return new int[] {v - 1, desc ? 1 : 0};
    }

    static int parseTop(String tok) {
        if (tok.isEmpty() || tok.length() > 7 || tok.charAt(0) == '0' || !allDigits(tok)) {
            throw new Fail("REQUEST");
        }
        long v = Long.parseLong(tok);
        if (v < 1 || v > 1_000_000L) {
            throw new Fail("REQUEST");
        }
        return (int) v;
    }

    static boolean allDigits(String s) {
        if (s.isEmpty()) {
            return false;
        }
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i);
            if (c < '0' || c > '9') {
                return false;
            }
        }
        return true;
    }

    static boolean isIdent(String s) {
        if (s.isEmpty()) {
            return false;
        }
        for (int i = 0; i < s.length(); ) {
            int cp = s.codePointAt(i);
            if (!(cp == '_' || (cp >= '0' && cp <= '9') || Character.isLetter(cp))) {
                return false;
            }
            i += Character.charCount(cp);
        }
        return true;
    }

    // -------------------------------------------------------------------- CSV

    /** Returns all non-empty records; each record is its array of fields. */
    static List<String[]> parseCsv(String s) {
        List<String[]> recs = new ArrayList<>();
        int n = s.length();
        int i = 0;
        while (i < n) {
            char c = s.charAt(i);
            if (c == '\n') {                       // empty record: skipped
                i++;
                continue;
            }
            if (c == '\r' && i + 1 < n && s.charAt(i + 1) == '\n') {
                i += 2;                            // empty record: skipped
                continue;
            }
            List<String> fields = new ArrayList<>();
            while (true) {
                if (i < n && s.charAt(i) == '"') {
                    // quoted field
                    i++;
                    StringBuilder sb = new StringBuilder();
                    while (true) {
                        if (i >= n) {
                            throw new Fail("CSV");  // missing closing quote
                        }
                        char d = s.charAt(i);
                        if (d == '"') {
                            if (i + 1 < n && s.charAt(i + 1) == '"') {
                                sb.append('"');
                                i += 2;
                            } else {
                                i++;               // closing quote
                                break;
                            }
                        } else {
                            sb.append(d);
                            i++;
                        }
                    }
                    fields.add(sb.toString());
                    if (i >= n) {
                        recs.add(fields.toArray(new String[0]));
                        break;
                    }
                    char d = s.charAt(i);
                    if (d == ',') {
                        i++;
                        continue;
                    }
                    if (d == '\n') {
                        i++;
                        recs.add(fields.toArray(new String[0]));
                        break;
                    }
                    if (d == '\r' && i + 1 < n && s.charAt(i + 1) == '\n') {
                        i += 2;
                        recs.add(fields.toArray(new String[0]));
                        break;
                    }
                    throw new Fail("CSV");          // text after closing quote
                } else {
                    // unquoted field
                    int start = i;
                    while (i < n) {
                        char d = s.charAt(i);
                        if (d == ',' || d == '\n') {
                            break;
                        }
                        if (d == '\r' && i + 1 < n && s.charAt(i + 1) == '\n') {
                            break;
                        }
                        i++;
                    }
                    fields.add(s.substring(start, i));
                    if (i >= n) {
                        recs.add(fields.toArray(new String[0]));
                        break;
                    }
                    char d = s.charAt(i);
                    if (d == ',') {
                        i++;
                        continue;
                    }
                    if (d == '\n') {
                        i++;
                    } else {
                        i += 2;                    // \r\n
                    }
                    recs.add(fields.toArray(new String[0]));
                    break;
                }
            }
        }
        return recs;
    }

    static String cell(String[] rec, int col) {
        return col < rec.length ? rec[col] : "";
    }

    // ------------------------------------------------------------ computation

    static BigInteger[] numsFor(int col, List<String[]> recs, Map<Integer, BigInteger[]> cache) {
        BigInteger[] arr = cache.get(col);
        if (arr == null) {
            arr = new BigInteger[recs.size()];
            for (int r = 1; r < recs.size(); r++) {
                arr[r] = parseNumber(cell(recs.get(r), col));
            }
            cache.put(col, arr);
        }
        return arr;
    }

    static Val compute(Item it, Group g, List<String[]> recs, Map<Integer, BigInteger[]> cache) {
        List<Integer> rows = g.rows;
        switch (it.kind) {
            case K_COUNT:
                return num(BigInteger.valueOf(rows.size()), ONE, T_NUM);
            case K_PLAIN:
                return rows.isEmpty() ? MISSING : text(cell(recs.get(rows.get(0)), it.col));
            case K_FILLED: {
                long c = 0;
                for (int r : rows) {
                    if (!cell(recs.get(r), it.col).isEmpty()) {
                        c++;
                    }
                }
                return num(BigInteger.valueOf(c), ONE, T_NUM);
            }
            case K_UNIQ: {
                Set<String> set = new HashSet<>();
                for (int r : rows) {
                    String s = cell(recs.get(r), it.col);
                    if (!s.isEmpty()) {
                        set.add(s);
                    }
                }
                return num(BigInteger.valueOf(set.size()), ONE, T_NUM);
            }
            case K_FIRST:
                for (int r : rows) {
                    String s = cell(recs.get(r), it.col);
                    if (!s.isEmpty()) {
                        return text(s);
                    }
                }
                return MISSING;
            case K_LAST:
                for (int i = rows.size() - 1; i >= 0; i--) {
                    String s = cell(recs.get(rows.get(i)), it.col);
                    if (!s.isEmpty()) {
                        return text(s);
                    }
                }
                return MISSING;
            default:
                break;
        }

        // numeric functions: numbers of the column, other values ignored
        BigInteger[] nums = numsFor(it.col, recs, cache);
        List<BigInteger> vs = new ArrayList<>();
        for (int r : rows) {
            BigInteger v = nums[r];
            if (v != null) {
                vs.add(v);
            }
        }
        int n = vs.size();
        switch (it.kind) {
            case K_SUM:
                if (n == 0) {
                    return MISSING;
                }
                return num(sumOf(vs), E8, T_NUM);
            case K_MEAN:
                if (n == 0) {
                    return MISSING;
                }
                return num(sumOf(vs), BigInteger.valueOf(n).multiply(E8), T_NUM);
            case K_MIN:
                if (n == 0) {
                    return MISSING;
                }
                return num(Collections.min(vs), E8, T_NUM);
            case K_MAX:
                if (n == 0) {
                    return MISSING;
                }
                return num(Collections.max(vs), E8, T_NUM);
            case K_MEDIAN: {
                if (n == 0) {
                    return MISSING;
                }
                Collections.sort(vs);
                if (n % 2 == 1) {
                    return num(vs.get(n / 2), E8, T_NUM);
                }
                return num(vs.get(n / 2 - 1).add(vs.get(n / 2)), E8.multiply(TWO), T_NUM);
            }
            case K_PCT: {
                if (n == 0) {
                    return MISSING;
                }
                Collections.sort(vs);
                long r = Math.max(1L, (it.pct * (long) n + 99L) / 100L);
                return num(vs.get((int) r - 1), E8, T_NUM);
            }
            case K_DEV: {
                if (n < 2) {
                    return MISSING;
                }
                BigInteger s = sumOf(vs);
                BigInteger sq = BigInteger.ZERO;
                for (BigInteger v : vs) {
                    sq = sq.add(v.multiply(v));
                }
                BigInteger bn = BigInteger.valueOf(n);
                // variance = (n*Q - S^2) / (1e16 * n * (n-1)), with values scaled by 1e8
                BigInteger p = bn.multiply(sq).subtract(s.multiply(s));
                BigInteger q = E16.multiply(bn).multiply(bn.subtract(ONE));
                return num(p, q, T_DEV);
            }
            default:
                throw new IllegalStateException("unknown item kind");
        }
    }

    static BigInteger sumOf(List<BigInteger> vs) {
        BigInteger s = BigInteger.ZERO;
        for (BigInteger v : vs) {
            s = s.add(v);
        }
        return s;
    }

    static Val num(BigInteger p, BigInteger q, int t) {
        return new Val(t, p, q, null);
    }

    static Val text(String s) {
        return new Val(T_TEXT, null, null, s);
    }

    /**
     * Parses a number. Returns the value scaled by 10^8 (exact), or null if the
     * text is not a number.
     */
    static BigInteger parseNumber(String text) {
        String s = trimSpaces(text);
        if (s.isEmpty()) {
            return null;
        }
        if (s.charAt(0) == '(') {
            if (s.length() < 2 || s.charAt(s.length() - 1) != ')') {
                return null;
            }
            BigInteger mag = parseUnsigned(s.substring(1, s.length() - 1));
            return mag == null ? null : mag.negate();
        }
        if (s.charAt(s.length() - 1) == ')') {
            return null;
        }
        boolean neg = false;
        String rest = s;
        if (s.charAt(0) == '-' || s.charAt(0) == '+') {
            neg = s.charAt(0) == '-';
            rest = s.substring(1);
        }
        BigInteger mag = parseUnsigned(rest);
        if (mag == null) {
            return null;
        }
        return neg ? mag.negate() : mag;
    }

    /** Unsigned number with optional commas, optional dot part (1-6 digits), optional %. */
    static BigInteger parseUnsigned(String t) {
        int n = t.length();
        int i = 0;
        while (i < n && (isAsciiDigit(t.charAt(i)) || t.charAt(i) == ',')) {
            i++;
        }
        String intPart = t.substring(0, i);
        if (intPart.isEmpty()) {
            return null;
        }
        String digits;
        if (intPart.indexOf(',') >= 0) {
            String[] g = intPart.split(",", -1);
            if (g[0].isEmpty() || g[0].length() > 3) {
                return null;
            }
            for (int j = 1; j < g.length; j++) {
                if (g[j].length() != 3) {
                    return null;
                }
            }
            digits = String.join("", g);
        } else {
            digits = intPart;
        }
        if (digits.length() > 15) {
            return null;
        }
        String frac = "";
        if (i < n && t.charAt(i) == '.') {
            i++;
            int st = i;
            while (i < n && isAsciiDigit(t.charAt(i))) {
                i++;
            }
            frac = t.substring(st, i);
            if (frac.isEmpty() || frac.length() > 6) {
                return null;
            }
        }
        boolean pct = false;
        if (i < n && t.charAt(i) == '%') {
            pct = true;
            i++;
        }
        if (i != n) {
            return null;
        }
        String f6 = frac + "000000".substring(frac.length());
        BigInteger scaled6 = new BigInteger(digits).multiply(E6).add(new BigInteger(f6));
        // value * 1e8: number = scaled6 / 1e6; percent divides by 100
        return pct ? scaled6 : scaled6.multiply(HUNDRED);
    }

    static boolean isAsciiDigit(char c) {
        return c >= '0' && c <= '9';
    }

    static String trimSpaces(String s) {
        int a = 0, b = s.length();
        while (a < b && s.charAt(a) == ' ') {
            a++;
        }
        while (b > a && s.charAt(b - 1) == ' ') {
            b--;
        }
        return s.substring(a, b);
    }

    // --------------------------------------------------------------- sorting

    static int compareGroups(Group x, Group y, List<int[]> sorts) {
        for (int[] sk : sorts) {
            Val a = x.vals[sk[0]];
            Val b = y.vals[sk[0]];
            boolean am = a.t == T_MISSING;
            boolean bm = b.t == T_MISSING;
            if (am && bm) {
                continue;
            }
            if (am) {
                return 1;   // missing values come last in both directions
            }
            if (bm) {
                return -1;
            }
            int c = cmpVal(a, b);
            if (sk[1] == 1) {
                c = -c;
            }
            if (c != 0) {
                return c;
            }
        }
        return 0;
    }

    static int cmpVal(Val a, Val b) {
        if (a.t == T_TEXT) {
            return cmpCodePoints(a.s, b.s);
        }
        // exact comparison of p/q values (q > 0)
        return a.p.multiply(b.q).compareTo(b.p.multiply(a.q));
    }

    static int cmpCodePoints(String a, String b) {
        int i = 0, j = 0;
        while (i < a.length() && j < b.length()) {
            int ca = a.codePointAt(i);
            int cb = b.codePointAt(j);
            if (ca != cb) {
                return Integer.compare(ca, cb);
            }
            i += Character.charCount(ca);
            j += Character.charCount(cb);
        }
        return Integer.compare(a.length() - i, b.length() - j);
    }

    // ------------------------------------------------------------- formatting

    static String display(Val v) {
        switch (v.t) {
            case T_MISSING:
                return "-";
            case T_NUM:
                return formatRat(v.p, v.q);
            case T_DEV:
                return formatDev(v.p, v.q);
            default:
                return escape(v.s);
        }
    }

    /** Rounds p/q (q > 0) to 4 decimals, half away from zero, and formats it. */
    static String formatRat(BigInteger p, BigInteger q) {
        if (p.signum() == 0) {
            return "0";
        }
        boolean neg = p.signum() < 0;
        BigInteger m = p.abs();
        // floor((2*m*10^4 + q) / (2q)) = round-half-up of m*10^4/q
        BigInteger k = m.multiply(TWENTY_THOUSAND).add(q).divide(q.multiply(TWO));
        return fmtScaled(k, neg);
    }

    /** Sample standard deviation sqrt(p/q) rounded to 4 decimals, half away from zero. */
    static String formatDev(BigInteger p, BigInteger q) {
        if (p.signum() == 0) {
            return "0";
        }
        // Let X = p/q * 1e8 (so sqrt(X) = sd * 1e4) and Y = 4X.
        // round(sqrt(X)) = floor((sqrt(Y) + 1) / 2) = floor((floor(sqrt(Y)) + 1) / 2)
        BigInteger y = FOUR_E8.multiply(p).divide(q);
        BigInteger j = y.sqrt();
        BigInteger k = j.add(ONE).shiftRight(1);
        return fmtScaled(k, false);
    }

    /** k represents k / 10^4. */
    static String fmtScaled(BigInteger k, boolean neg) {
        if (k.signum() == 0) {
            return "0";
        }
        BigInteger[] qr = k.divideAndRemainder(E4);
        String s = qr[0].toString();
        int f = qr[1].intValue();
        if (f != 0) {
            String fs = String.valueOf(10000 + f).substring(1); // 4 digits
            int end = fs.length();
            while (fs.charAt(end - 1) == '0') {
                end--;
            }
            s = s + "." + fs.substring(0, end);
        }
        return neg ? "-" + s : s;
    }

    static String escape(String s) {
        StringBuilder sb = new StringBuilder(s.length() + 8);
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i);
            switch (c) {
                case '\n': sb.append("\\n"); break;
                case '\r': sb.append("\\r"); break;
                case '\\': sb.append("\\\\"); break;
                case '|': sb.append("\\|"); break;
                default: sb.append(c);
            }
        }
        return sb.toString();
    }
}
