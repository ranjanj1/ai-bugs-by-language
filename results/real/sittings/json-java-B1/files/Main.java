import java.io.BufferedOutputStream;
import java.io.FileDescriptor;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.UncheckedIOException;
import java.math.BigDecimal;
import java.math.BigInteger;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Comparator;
import java.util.HashMap;
import java.util.List;
import java.util.Map;
import java.util.TreeMap;
import java.util.TreeSet;

@SuppressWarnings("unchecked")
public class Main {

    // JSON null marker (Java null is avoided so that map lookups stay unambiguous)
    static final Object NULL = new Object();
    // "no such part" marker for GET navigation
    static final Object MISSING = new Object();

    static final int MAX_DEPTH = 2000;
    static final int MAX_NUMBER_CHARS = 400;

    // Compares strings by code point (not UTF-16 unit), lone surrogates compare as their own value.
    static final Comparator<String> CMP = Main::compareCP;

    static final class ParseError extends RuntimeException {
        ParseError() {
            super(null, null, false, false);
        }
    }

    public static void main(String[] args) throws Exception {
        // Run on a thread with a large stack so 2000-deep recursion is safe.
        Thread t = new Thread(null, () -> {
            try {
                run();
            } catch (IOException e) {
                throw new UncheckedIOException(e);
            }
        }, "worker", 256L * 1024 * 1024);
        t.start();
        t.join();
    }

    static void run() throws IOException {
        byte[] data = System.in.readAllBytes();
        String all = new String(data, StandardCharsets.UTF_8);
        StringBuilder out = new StringBuilder();
        int len = all.length();
        int start = 0;
        while (start < len) {
            int nl = all.indexOf('\n', start);
            if (nl < 0) nl = len;
            String line = all.substring(start, nl);
            start = nl + 1;
            if (!line.isEmpty()) {
                out.append(process(line)).append('\n');
            }
        }
        BufferedOutputStream os = new BufferedOutputStream(new FileOutputStream(FileDescriptor.out), 1 << 16);
        os.write(out.toString().getBytes(StandardCharsets.UTF_8));
        os.flush();
    }

    static String arg(String[] f, int i) {
        return i < f.length ? f[i] : "";
    }

    static String process(String line) {
        String[] f = line.split("\t", -1);
        try {
            switch (f[0]) {
                case "CANON": {
                    Object j = parseJson(arg(f, 1));
                    return canon(j);
                }
                case "GET": {
                    Object j = parseJson(arg(f, 2));
                    List<String> segs = parsePointer(arg(f, 1));
                    if (segs == null) return "NONE";
                    Object v = navigate(j, segs);
                    return v == MISSING ? "NONE" : canon(v);
                }
                case "MERGE": {
                    Object j = parseJson(arg(f, 1));
                    Object k = parseJson(arg(f, 2));
                    return canon(mergePatch(j, k));
                }
                case "DIFF": {
                    Object j = parseJson(arg(f, 1));
                    Object k = parseJson(arg(f, 2));
                    List<String> out = new ArrayList<>();
                    diff("", j, k, out);
                    if (out.isEmpty()) return "SAME";
                    return String.join("\n", out);
                }
                case "SUM": {
                    Object j = parseJson(arg(f, 1));
                    return sumCanon(j);
                }
                default:
                    return "ERROR";
            }
        } catch (ParseError e) {
            return "ERROR";
        }
    }

    // ---------------------------------------------------------------- comparison

    static int compareCP(String a, String b) {
        int i = 0, j = 0;
        int na = a.length(), nb = b.length();
        while (i < na && j < nb) {
            int ca = a.codePointAt(i);
            int cb = b.codePointAt(j);
            if (ca != cb) return ca < cb ? -1 : 1;
            i += Character.charCount(ca);
            j += Character.charCount(cb);
        }
        boolean ra = i < na, rb = j < nb;
        if (ra == rb) return 0;
        return ra ? 1 : -1;
    }

    // ---------------------------------------------------------------- parsing

    static Object parseJson(String text) {
        return new Parser(text).parseTop();
    }

    static boolean isDigit(char c) {
        return c >= '0' && c <= '9';
    }

    static final class Parser {
        private final String s;
        private final int n;
        private int pos;
        private int depth;

        Parser(String s) {
            this.s = s;
            this.n = s.length();
        }

        Object parseTop() {
            skipWs();
            Object v = value();
            skipWs();
            if (pos != n) throw new ParseError();
            return v;
        }

        private void skipWs() {
            while (pos < n && s.charAt(pos) == ' ') pos++;
        }

        private Object value() {
            if (pos >= n) throw new ParseError();
            char c = s.charAt(pos);
            switch (c) {
                case '{':
                    return object();
                case '[':
                    return array();
                case '"':
                    return string();
                case 't':
                    literal("true");
                    return Boolean.TRUE;
                case 'f':
                    literal("false");
                    return Boolean.FALSE;
                case 'n':
                    literal("null");
                    return NULL;
                default:
                    if (c == '-' || isDigit(c)) return number();
                    throw new ParseError();
            }
        }

        private void literal(String lit) {
            if (!s.startsWith(lit, pos)) throw new ParseError();
            pos += lit.length();
        }

        private Object object() {
            if (++depth > MAX_DEPTH) throw new ParseError();
            pos++; // '{'
            Map<String, Object> m = new TreeMap<>(CMP);
            skipWs();
            if (pos < n && s.charAt(pos) == '}') {
                pos++;
                depth--;
                return m;
            }
            while (true) {
                skipWs();
                if (pos >= n || s.charAt(pos) != '"') throw new ParseError();
                String key = string();
                skipWs();
                if (pos >= n || s.charAt(pos) != ':') throw new ParseError();
                pos++;
                skipWs();
                Object v = value();
                m.put(key, v); // last occurrence wins
                skipWs();
                if (pos >= n) throw new ParseError();
                char c = s.charAt(pos++);
                if (c == '}') break;
                if (c != ',') throw new ParseError();
            }
            depth--;
            return m;
        }

        private Object array() {
            if (++depth > MAX_DEPTH) throw new ParseError();
            pos++; // '['
            List<Object> l = new ArrayList<>();
            skipWs();
            if (pos < n && s.charAt(pos) == ']') {
                pos++;
                depth--;
                return l;
            }
            while (true) {
                skipWs();
                l.add(value());
                skipWs();
                if (pos >= n) throw new ParseError();
                char c = s.charAt(pos++);
                if (c == ']') break;
                if (c != ',') throw new ParseError();
            }
            depth--;
            return l;
        }

        private int hex4() {
            if (pos + 4 > n) throw new ParseError();
            int v = 0;
            for (int i = 0; i < 4; i++) {
                int d = hexVal(s.charAt(pos + i));
                if (d < 0) throw new ParseError();
                v = v * 16 + d;
            }
            pos += 4;
            return v;
        }

        private String string() {
            pos++; // opening quote
            StringBuilder sb = new StringBuilder();
            while (true) {
                if (pos >= n) throw new ParseError();
                char c = s.charAt(pos++);
                if (c == '"') return sb.toString();
                if (c < 0x20) throw new ParseError();
                if (c != '\\') {
                    sb.append(c);
                    continue;
                }
                if (pos >= n) throw new ParseError();
                char e = s.charAt(pos++);
                switch (e) {
                    case '"': sb.append('"'); break;
                    case '\\': sb.append('\\'); break;
                    case '/': sb.append('/'); break;
                    case 'b': sb.append('\b'); break;
                    case 'f': sb.append('\f'); break;
                    case 'n': sb.append('\n'); break;
                    case 'r': sb.append('\r'); break;
                    case 't': sb.append('\t'); break;
                    case 'u': {
                        char hi = (char) hex4();
                        sb.append(hi);
                        if (Character.isHighSurrogate(hi) && pos + 1 < n
                                && s.charAt(pos) == '\\' && s.charAt(pos + 1) == 'u') {
                            int save = pos;
                            pos += 2;
                            char lo = (char) hex4();
                            if (Character.isLowSurrogate(lo)) {
                                sb.append(lo);
                            } else {
                                pos = save; // not a pair: handle that escape on its own
                            }
                        }
                        break;
                    }
                    default:
                        throw new ParseError();
                }
            }
        }

        private Object number() {
            int start = pos;
            if (s.charAt(pos) == '-') pos++;
            if (pos >= n) throw new ParseError();
            char c = s.charAt(pos);
            if (c == '0') {
                pos++;
            } else if (c >= '1' && c <= '9') {
                while (pos < n && isDigit(s.charAt(pos))) pos++;
            } else {
                throw new ParseError();
            }
            if (pos < n && s.charAt(pos) == '.') {
                pos++;
                if (pos >= n || !isDigit(s.charAt(pos))) throw new ParseError();
                while (pos < n && isDigit(s.charAt(pos))) pos++;
            }
            if (pos < n && (s.charAt(pos) == 'e' || s.charAt(pos) == 'E')) {
                pos++;
                if (pos < n && (s.charAt(pos) == '+' || s.charAt(pos) == '-')) pos++;
                int ds = pos;
                while (pos < n && isDigit(s.charAt(pos))) pos++;
                int nd = pos - ds;
                if (nd < 1 || nd > 4) throw new ParseError();
            }
            if (pos - start > MAX_NUMBER_CHARS) throw new ParseError();
            return new BigDecimal(s.substring(start, pos));
        }
    }

    static int hexVal(char c) {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    }

    // ---------------------------------------------------------------- canonical output

    static String canon(Object v) {
        StringBuilder sb = new StringBuilder();
        writeCanon(v, sb);
        return sb.toString();
    }

    static void writeCanon(Object v, StringBuilder sb) {
        if (v == NULL) {
            sb.append("null");
        } else if (v instanceof Boolean b) {
            sb.append(b ? "true" : "false");
        } else if (v instanceof BigDecimal d) {
            sb.append(canonNum(d));
        } else if (v instanceof String str) {
            writeString(str, sb);
        } else if (v instanceof List<?> list) {
            sb.append('[');
            boolean first = true;
            for (Object o : list) {
                if (!first) sb.append(',');
                first = false;
                writeCanon(o, sb);
            }
            sb.append(']');
        } else if (v instanceof Map<?, ?> m) {
            sb.append('{');
            boolean first = true;
            for (Map.Entry<?, ?> en : m.entrySet()) {
                if (!first) sb.append(',');
                first = false;
                writeString((String) en.getKey(), sb);
                sb.append(':');
                writeCanon(en.getValue(), sb);
            }
            sb.append('}');
        }
    }

    static void writeString(String s, StringBuilder sb) {
        sb.append('"');
        int n = s.length();
        for (int i = 0; i < n; i++) {
            char c = s.charAt(i);
            switch (c) {
                case '"': sb.append("\\\""); break;
                case '\\': sb.append("\\\\"); break;
                case '\b': sb.append("\\b"); break;
                case '\f': sb.append("\\f"); break;
                case '\n': sb.append("\\n"); break;
                case '\r': sb.append("\\r"); break;
                case '\t': sb.append("\\t"); break;
                default:
                    if (c < 0x20) {
                        appendU(sb, c);
                    } else if (Character.isSurrogate(c)) {
                        if (Character.isHighSurrogate(c) && i + 1 < n && Character.isLowSurrogate(s.charAt(i + 1))) {
                            sb.append(c).append(s.charAt(i + 1));
                            i++;
                        } else {
                            appendU(sb, c);
                        }
                    } else {
                        sb.append(c);
                    }
            }
        }
        sb.append('"');
    }

    static void appendU(StringBuilder sb, char c) {
        String h = Integer.toHexString(c);
        sb.append("\\u");
        for (int k = h.length(); k < 4; k++) sb.append('0');
        sb.append(h);
    }

    // Name as it appears in a pointer: tilde -> ~0, slash -> ~1, lone surrogate halves as backslash-u escapes.
    static String ptrName(String name) {
        StringBuilder sb = new StringBuilder();
        int n = name.length();
        for (int i = 0; i < n; i++) {
            char c = name.charAt(i);
            if (c == '~') {
                sb.append("~0");
            } else if (c == '/') {
                sb.append("~1");
            } else if (Character.isSurrogate(c)) {
                if (Character.isHighSurrogate(c) && i + 1 < n && Character.isLowSurrogate(name.charAt(i + 1))) {
                    sb.append(c).append(name.charAt(i + 1));
                    i++;
                } else {
                    appendU(sb, c);
                }
            } else {
                sb.append(c);
            }
        }
        return sb.toString();
    }

    // Canonical number: 0.DDD x 10^e with DDD not starting/ending in 0.
    static String canonNum(BigDecimal x) {
        if (x.signum() == 0) return "0";
        boolean neg = x.signum() < 0;
        BigDecimal a = x.abs().stripTrailingZeros();
        String digits = a.unscaledValue().toString();
        int nd = digits.length();
        int e = nd - a.scale();
        StringBuilder sb = new StringBuilder();
        if (neg) sb.append('-');
        if (e >= -5 && e <= 21) {
            if (e <= 0) {
                sb.append("0.");
                for (int i = 0; i < -e; i++) sb.append('0');
                sb.append(digits);
            } else if (e < nd) {
                sb.append(digits, 0, e).append('.').append(digits, e, nd);
            } else {
                sb.append(digits);
                for (int i = 0; i < e - nd; i++) sb.append('0');
            }
        } else {
            sb.append(digits.charAt(0));
            if (nd > 1) sb.append('.').append(digits, 1, nd);
            int x2 = e - 1;
            sb.append('e').append(x2 < 0 ? '-' : '+').append(Math.abs(x2));
        }
        return sb.toString();
    }

    // ---------------------------------------------------------------- pointers

    // Returns null if the pointer is invalid.
    static List<String> parsePointer(String p) {
        List<String> segs = new ArrayList<>();
        if (p.isEmpty()) return segs;
        if (p.charAt(0) != '/') return null;
        int n = p.length();
        int start = 1;
        while (true) {
            int slash = p.indexOf('/', start);
            int end = slash < 0 ? n : slash;
            String seg = unescape(p.substring(start, end));
            if (seg == null) return null;
            segs.add(seg);
            if (slash < 0) break;
            start = slash + 1;
        }
        return segs;
    }

    static String unescape(String s) {
        if (s.indexOf('~') < 0) return s;
        StringBuilder sb = new StringBuilder();
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i);
            if (c != '~') {
                sb.append(c);
                continue;
            }
            if (i + 1 >= s.length()) return null;
            char d = s.charAt(++i);
            if (d == '0') sb.append('~');
            else if (d == '1') sb.append('/');
            else return null;
        }
        return sb.toString();
    }

    static Object navigate(Object v, List<String> segs) {
        for (String seg : segs) {
            if (v instanceof Map<?, ?> m) {
                if (!m.containsKey(seg)) return MISSING;
                v = m.get(seg);
            } else if (v instanceof List<?> l) {
                int idx = parseIndex(seg);
                if (idx < 0 || idx >= l.size()) return MISSING;
                v = l.get(idx);
            } else {
                return MISSING;
            }
        }
        return v;
    }

    // Index without leading zeros, digits only; -1 if not an index.
    static int parseIndex(String s) {
        int n = s.length();
        if (n == 0 || n > 9) return -1;
        if (n > 1 && s.charAt(0) == '0') return -1;
        int r = 0;
        for (int i = 0; i < n; i++) {
            char c = s.charAt(i);
            if (!isDigit(c)) return -1;
            r = r * 10 + (c - '0');
        }
        return r;
    }

    // ---------------------------------------------------------------- merge patch

    static Object mergePatch(Object target, Object patch) {
        if (!(patch instanceof Map)) return patch;
        Map<String, Object> t;
        if (target instanceof Map) {
            t = (Map<String, Object>) target;
        } else {
            t = new TreeMap<>(CMP);
        }
        for (Map.Entry<String, Object> en : ((Map<String, Object>) patch).entrySet()) {
            String name = en.getKey();
            Object pv = en.getValue();
            if (pv == NULL) {
                t.remove(name);
            } else {
                t.put(name, mergePatch(t.get(name), pv));
            }
        }
        return t;
    }

    // ---------------------------------------------------------------- diff

    static void diff(String path, Object a, Object b, List<String> out) {
        boolean ao = a instanceof Map, bo = b instanceof Map;
        boolean aa = a instanceof List, ba = b instanceof List;
        if (ao && bo) {
            Map<String, Object> ma = (Map<String, Object>) a;
            Map<String, Object> mb = (Map<String, Object>) b;
            TreeSet<String> keys = new TreeSet<>(CMP);
            keys.addAll(ma.keySet());
            keys.addAll(mb.keySet());
            for (String k : keys) {
                String cp = path + "/" + ptrName(k);
                boolean ina = ma.containsKey(k), inb = mb.containsKey(k);
                if (ina && inb) {
                    diff(cp, ma.get(k), mb.get(k), out);
                } else if (ina) {
                    out.add("-" + cp);
                } else {
                    out.add("+" + cp);
                }
            }
        } else if (aa && ba) {
            List<Object> la = (List<Object>) a;
            List<Object> lb = (List<Object>) b;
            int na = la.size(), nb = lb.size();
            int m = Math.max(na, nb);
            for (int i = 0; i < m; i++) {
                String cp = path + "/" + i;
                if (i < na && i < nb) {
                    diff(cp, la.get(i), lb.get(i), out);
                } else if (i < na) {
                    out.add("-" + cp);
                } else {
                    out.add("+" + cp);
                }
            }
        } else if (!scalarEqual(a, b)) {
            out.add("*" + path);
        }
    }

    static boolean scalarEqual(Object a, Object b) {
        if (a == NULL || b == NULL) return a == b;
        if (a instanceof Boolean && b instanceof Boolean) return a.equals(b);
        if (a instanceof BigDecimal && b instanceof BigDecimal) {
            return ((BigDecimal) a).compareTo((BigDecimal) b) == 0;
        }
        if (a instanceof String && b instanceof String) return a.equals(b);
        return false;
    }

    // ---------------------------------------------------------------- sum

    static String sumCanon(Object j) {
        List<BigDecimal> nums = new ArrayList<>();
        collect(j, nums);
        if (nums.isEmpty()) return "0";
        // Bring every number to the largest scale so the sum is an exact BigInteger addition.
        int maxScale = Integer.MIN_VALUE;
        for (BigDecimal d : nums) maxScale = Math.max(maxScale, d.scale());
        HashMap<Integer, BigInteger> pow = new HashMap<>();
        BigInteger total = BigInteger.ZERO;
        for (BigDecimal d : nums) {
            int k = maxScale - d.scale();
            BigInteger u = d.unscaledValue();
            if (k > 0) {
                u = u.multiply(pow.computeIfAbsent(k, kk -> BigInteger.TEN.pow(kk)));
            }
            total = total.add(u);
        }
        return canonNum(new BigDecimal(total, maxScale));
    }

    static void collect(Object v, List<BigDecimal> out) {
        if (v instanceof BigDecimal d) {
            out.add(d);
        } else if (v instanceof List<?> l) {
            for (Object o : l) collect(o, out);
        } else if (v instanceof Map<?, ?> m) {
            for (Object o : m.values()) collect(o, out);
        }
    }
}
