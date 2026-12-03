import java.io.BufferedReader;
import java.io.BufferedWriter;
import java.io.IOException;
import java.io.InputStreamReader;
import java.io.OutputStreamWriter;
import java.io.PrintWriter;
import java.io.UncheckedIOException;
import java.math.BigDecimal;
import java.math.BigInteger;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Comparator;
import java.util.List;
import java.util.Map;
import java.util.TreeMap;
import java.util.TreeSet;

public class Main {
    static final int T_NULL = 0, T_BOOL = 1, T_NUM = 2, T_STR = 3, T_ARR = 4, T_OBJ = 5;
    static final int MAX_DEPTH = 2000;
    static final int MAX_NUM_LEN = 400;
    static final Comparator<String> CP_CMP = Main::compareCodePoints;

    static final class JV {
        final int t;
        boolean b;
        BigDecimal n;
        String s;
        ArrayList<JV> a;
        TreeMap<String, JV> o;

        JV(int t) {
            this.t = t;
            if (t == T_ARR) {
                a = new ArrayList<>();
            } else if (t == T_OBJ) {
                o = new TreeMap<>(CP_CMP);
            }
        }
    }

    static final class ParseError extends RuntimeException {
        private static final long serialVersionUID = 1L;

        ParseError() {
            super(null, null, false, false);
        }
    }

    static final class Parser {
        private final String s;
        private final int n;
        private int pos;

        private Parser(String s) {
            this.s = s;
            this.n = s.length();
            this.pos = 0;
        }

        static JV parseText(String text) {
            Parser p = new Parser(text);
            p.skipWs();
            JV v = p.value(0);
            p.skipWs();
            if (p.pos != p.n) throw new ParseError();
            return v;
        }

        private void skipWs() {
            while (pos < n && s.charAt(pos) == ' ') pos++;
        }

        private int peek() {
            return pos < n ? s.charAt(pos) : -1;
        }

        private void expect(char c) {
            if (peek() != c) throw new ParseError();
            pos++;
        }

        private void lit(String w) {
            if (!s.startsWith(w, pos)) throw new ParseError();
            pos += w.length();
        }

        private JV value(int depth) {
            skipWs();
            int c = peek();
            if (c == '{') return object(depth + 1);
            if (c == '[') return array(depth + 1);
            if (c == '"') {
                JV v = new JV(T_STR);
                v.s = rawString();
                return v;
            }
            if (c == 't') {
                lit("true");
                JV v = new JV(T_BOOL);
                v.b = true;
                return v;
            }
            if (c == 'f') {
                lit("false");
                JV v = new JV(T_BOOL);
                v.b = false;
                return v;
            }
            if (c == 'n') {
                lit("null");
                return new JV(T_NULL);
            }
            if (c == '-' || (c >= '0' && c <= '9')) return number();
            throw new ParseError();
        }

        private JV object(int depth) {
            if (depth > MAX_DEPTH) throw new ParseError();
            pos++; // '{'
            JV v = new JV(T_OBJ);
            skipWs();
            if (peek() == '}') {
                pos++;
                return v;
            }
            while (true) {
                skipWs();
                if (peek() != '"') throw new ParseError();
                String key = rawString();
                skipWs();
                expect(':');
                JV val = value(depth);
                v.o.put(key, val); // last duplicate wins
                skipWs();
                int c = peek();
                if (c == ',') {
                    pos++;
                    continue;
                }
                if (c == '}') {
                    pos++;
                    return v;
                }
                throw new ParseError();
            }
        }

        private JV array(int depth) {
            if (depth > MAX_DEPTH) throw new ParseError();
            pos++; // '['
            JV v = new JV(T_ARR);
            skipWs();
            if (peek() == ']') {
                pos++;
                return v;
            }
            while (true) {
                v.a.add(value(depth));
                skipWs();
                int c = peek();
                if (c == ',') {
                    pos++;
                    continue;
                }
                if (c == ']') {
                    pos++;
                    return v;
                }
                throw new ParseError();
            }
        }

        private String rawString() {
            expect('"');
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
                        if (pos + 4 > n) throw new ParseError();
                        int v = 0;
                        for (int k = 0; k < 4; k++) {
                            int h = hex(s.charAt(pos + k));
                            if (h < 0) throw new ParseError();
                            v = v * 16 + h;
                        }
                        pos += 4;
                        sb.append((char) v);
                        break;
                    }
                    default:
                        throw new ParseError();
                }
            }
        }

        private JV number() {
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
                if (!(pos < n && isDigit(s.charAt(pos)))) throw new ParseError();
                while (pos < n && isDigit(s.charAt(pos))) pos++;
            }
            if (pos < n && (s.charAt(pos) == 'e' || s.charAt(pos) == 'E')) {
                pos++;
                if (pos < n && (s.charAt(pos) == '+' || s.charAt(pos) == '-')) pos++;
                int es = pos;
                while (pos < n && isDigit(s.charAt(pos))) pos++;
                int ed = pos - es;
                if (ed == 0 || ed > 4) throw new ParseError();
            }
            if (pos - start > MAX_NUM_LEN) throw new ParseError();
            JV v = new JV(T_NUM);
            v.n = new BigDecimal(s.substring(start, pos));
            return v;
        }
    }

    static boolean isDigit(char c) {
        return c >= '0' && c <= '9';
    }

    static int hex(char c) {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    }

    static int compareCodePoints(String a, String b) {
        int i = 0, j = 0;
        int na = a.length(), nb = b.length();
        while (i < na && j < nb) {
            int ca = a.codePointAt(i), cb = b.codePointAt(j);
            if (ca != cb) return ca < cb ? -1 : 1;
            i += Character.charCount(ca);
            j += Character.charCount(cb);
        }
        if (i < na) return 1;
        if (j < nb) return -1;
        return 0;
    }

    static void appendU(StringBuilder sb, int v) {
        String h = Integer.toHexString(v);
        sb.append("\\u");
        for (int k = h.length(); k < 4; k++) sb.append('0');
        sb.append(h);
    }

    static void writeStr(StringBuilder sb, String s) {
        sb.append('"');
        int i = 0, len = s.length();
        while (i < len) {
            int cp = s.codePointAt(i);
            i += Character.charCount(cp);
            if (cp >= 0xD800 && cp <= 0xDFFF) {
                appendU(sb, cp);
                continue;
            }
            switch (cp) {
                case '"': sb.append("\\\""); break;
                case '\\': sb.append("\\\\"); break;
                case '\b': sb.append("\\b"); break;
                case '\f': sb.append("\\f"); break;
                case '\n': sb.append("\\n"); break;
                case '\r': sb.append("\\r"); break;
                case '\t': sb.append("\\t"); break;
                default:
                    if (cp < 0x20) appendU(sb, cp);
                    else sb.appendCodePoint(cp);
            }
        }
        sb.append('"');
    }

    static String ptrEsc(String name) {
        StringBuilder sb = new StringBuilder();
        int i = 0, len = name.length();
        while (i < len) {
            int cp = name.codePointAt(i);
            i += Character.charCount(cp);
            if (cp >= 0xD800 && cp <= 0xDFFF) appendU(sb, cp);
            else if (cp == '~') sb.append("~0");
            else if (cp == '/') sb.append("~1");
            else sb.appendCodePoint(cp);
        }
        return sb.toString();
    }

    static String canonNum(BigDecimal v) {
        if (v.signum() == 0) return "0";
        boolean neg = v.signum() < 0;
        BigDecimal a = v.abs().stripTrailingZeros();
        String d = a.unscaledValue().toString();
        int nd = d.length();
        int e = nd - a.scale(); // value = 0.d1d2... * 10^e
        StringBuilder sb = new StringBuilder();
        if (neg) sb.append('-');
        if (e >= -5 && e <= 21) {
            if (e <= 0) {
                sb.append("0.");
                for (int k = 0; k < -e; k++) sb.append('0');
                sb.append(d);
            } else if (e >= nd) {
                sb.append(d);
                for (int k = 0; k < e - nd; k++) sb.append('0');
            } else {
                sb.append(d, 0, e);
                sb.append('.');
                sb.append(d, e, nd);
            }
        } else {
            sb.append(d.charAt(0));
            if (nd > 1) {
                sb.append('.');
                sb.append(d, 1, nd);
            }
            sb.append('e');
            int x = e - 1;
            sb.append(x < 0 ? '-' : '+');
            sb.append(Math.abs(x));
        }
        return sb.toString();
    }

    static void writeCanon(StringBuilder sb, JV v) {
        switch (v.t) {
            case T_NULL:
                sb.append("null");
                break;
            case T_BOOL:
                sb.append(v.b ? "true" : "false");
                break;
            case T_NUM:
                sb.append(canonNum(v.n));
                break;
            case T_STR:
                writeStr(sb, v.s);
                break;
            case T_ARR: {
                sb.append('[');
                for (int i = 0; i < v.a.size(); i++) {
                    if (i > 0) sb.append(',');
                    writeCanon(sb, v.a.get(i));
                }
                sb.append(']');
                break;
            }
            default: {
                sb.append('{');
                boolean first = true;
                for (Map.Entry<String, JV> en : v.o.entrySet()) {
                    if (!first) sb.append(',');
                    first = false;
                    writeStr(sb, en.getKey());
                    sb.append(':');
                    writeCanon(sb, en.getValue());
                }
                sb.append('}');
                break;
            }
        }
    }

    static String canonical(JV v) {
        StringBuilder sb = new StringBuilder();
        writeCanon(sb, v);
        return sb.toString();
    }

    static List<String> decodePointer(String p) {
        List<String> segs = new ArrayList<>();
        if (p.isEmpty()) return segs;
        if (p.charAt(0) != '/') return null;
        int i = 1;
        while (true) {
            int slash = p.indexOf('/', i);
            String raw = slash < 0 ? p.substring(i) : p.substring(i, slash);
            String name = unescapePtr(raw);
            if (name == null) return null;
            segs.add(name);
            if (slash < 0) break;
            i = slash + 1;
        }
        return segs;
    }

    static String unescapePtr(String raw) {
        if (raw.indexOf('~') < 0) return raw;
        StringBuilder sb = new StringBuilder();
        for (int k = 0; k < raw.length(); k++) {
            char c = raw.charAt(k);
            if (c != '~') {
                sb.append(c);
                continue;
            }
            if (k + 1 >= raw.length()) return null;
            char d = raw.charAt(++k);
            if (d == '0') sb.append('~');
            else if (d == '1') sb.append('/');
            else return null;
        }
        return sb.toString();
    }

    static int arrayIndex(String seg, int size) {
        int len = seg.length();
        if (len == 0 || len > 9) return -1;
        for (int k = 0; k < len; k++) {
            if (!isDigit(seg.charAt(k))) return -1;
        }
        if (len > 1 && seg.charAt(0) == '0') return -1;
        int idx = Integer.parseInt(seg);
        return idx < size ? idx : -1;
    }

    static String get(String p, JV j) {
        List<String> segs = decodePointer(p);
        if (segs == null) return "NONE";
        JV cur = j;
        for (String seg : segs) {
            if (cur.t == T_OBJ) {
                cur = cur.o.get(seg);
                if (cur == null) return "NONE";
            } else if (cur.t == T_ARR) {
                int idx = arrayIndex(seg, cur.a.size());
                if (idx < 0) return "NONE";
                cur = cur.a.get(idx);
            } else {
                return "NONE";
            }
        }
        return canonical(cur);
    }

    // RFC 7396 merge; target == null means "absent".
    static JV merge(JV target, JV patch) {
        if (patch.t != T_OBJ) return patch;
        if (target == null || target.t != T_OBJ) target = new JV(T_OBJ);
        for (Map.Entry<String, JV> en : patch.o.entrySet()) {
            String name = en.getKey();
            JV pv = en.getValue();
            if (pv.t == T_NULL) {
                target.o.remove(name);
            } else {
                target.o.put(name, merge(target.o.get(name), pv));
            }
        }
        return target;
    }

    static boolean scalarEq(JV x, JV y) {
        if (x.t != y.t) return false;
        switch (x.t) {
            case T_NULL: return true;
            case T_BOOL: return x.b == y.b;
            case T_NUM: return x.n.compareTo(y.n) == 0;
            case T_STR: return x.s.equals(y.s);
            default: return false;
        }
    }

    static void diff(JV j, JV k, String ptr, List<String> out) {
        if (j.t == T_OBJ && k.t == T_OBJ) {
            TreeSet<String> keys = new TreeSet<>(CP_CMP);
            keys.addAll(j.o.keySet());
            keys.addAll(k.o.keySet());
            for (String key : keys) {
                String cp = ptr + "/" + ptrEsc(key);
                JV jv = j.o.get(key);
                JV kv = k.o.get(key);
                if (jv != null && kv != null) diff(jv, kv, cp, out);
                else if (jv != null) out.add("-" + cp);
                else out.add("+" + cp);
            }
        } else if (j.t == T_ARR && k.t == T_ARR) {
            int lj = j.a.size(), lk = k.a.size();
            int m = Math.max(lj, lk);
            for (int i = 0; i < m; i++) {
                String cp = ptr + "/" + i;
                if (i < lj && i < lk) diff(j.a.get(i), k.a.get(i), cp, out);
                else if (i < lj) out.add("-" + cp);
                else out.add("+" + cp);
            }
        } else if (!scalarEq(j, k)) {
            out.add("*" + ptr);
        }
    }

    static void collectSum(JV v, TreeMap<Integer, BigInteger> buckets) {
        switch (v.t) {
            case T_NUM:
                buckets.merge(v.n.scale(), v.n.unscaledValue(), BigInteger::add);
                break;
            case T_ARR:
                for (JV x : v.a) collectSum(x, buckets);
                break;
            case T_OBJ:
                for (JV x : v.o.values()) collectSum(x, buckets);
                break;
            default:
                break;
        }
    }

    static String arg(String[] f, int i) {
        return i < f.length ? f[i] : "";
    }

    static String process(String line) {
        String[] f = line.split("\t", -1);
        String cmd = f[0];
        try {
            switch (cmd) {
                case "CANON": {
                    JV j = Parser.parseText(arg(f, 1));
                    return canonical(j);
                }
                case "GET": {
                    String p = arg(f, 1);
                    JV j = Parser.parseText(arg(f, 2));
                    return get(p, j);
                }
                case "MERGE": {
                    JV j = Parser.parseText(arg(f, 1));
                    JV k = Parser.parseText(arg(f, 2));
                    return canonical(merge(j, k));
                }
                case "DIFF": {
                    JV j = Parser.parseText(arg(f, 1));
                    JV k = Parser.parseText(arg(f, 2));
                    List<String> out = new ArrayList<>();
                    diff(j, k, "", out);
                    if (out.isEmpty()) return "SAME";
                    return String.join("\n", out);
                }
                case "SUM": {
                    JV j = Parser.parseText(arg(f, 1));
                    TreeMap<Integer, BigInteger> buckets = new TreeMap<>();
                    collectSum(j, buckets);
                    BigDecimal total = BigDecimal.ZERO;
                    for (Map.Entry<Integer, BigInteger> en : buckets.entrySet()) {
                        total = total.add(new BigDecimal(en.getValue(), en.getKey()));
                    }
                    return canonNum(total);
                }
                default:
                    return "ERROR";
            }
        } catch (ParseError e) {
            return "ERROR";
        }
    }

    static void run() throws IOException {
        BufferedReader in = new BufferedReader(new InputStreamReader(System.in, StandardCharsets.UTF_8));
        PrintWriter out = new PrintWriter(new BufferedWriter(new OutputStreamWriter(System.out, StandardCharsets.UTF_8)));
        String line;
        while ((line = in.readLine()) != null) {
            if (line.isEmpty()) continue;
            out.print(process(line));
            out.print('\n');
        }
        out.flush();
    }

    static void runSafe() {
        try {
            run();
        } catch (IOException e) {
            throw new UncheckedIOException(e);
        }
    }

    public static void main(String[] args) throws InterruptedException {
        Thread t = new Thread(null, Main::runSafe, "main-worker", 1L << 29);
        t.start();
        t.join();
    }
}
