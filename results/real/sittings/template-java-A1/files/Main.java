import java.nio.charset.StandardCharsets;
import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashMap;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

public class Main {

    // ------------------------------------------------------------------
    // Errors
    // ------------------------------------------------------------------

    static final class TemplateError extends RuntimeException {
        TemplateError() {
            super(null, null, false, false);
        }
    }

    static TemplateError fail() {
        return new TemplateError();
    }

    // ------------------------------------------------------------------
    // Data values
    // ------------------------------------------------------------------

    static abstract class Val {
    }

    static final class ObjV extends Val {
        final LinkedHashMap<String, Val> map = new LinkedHashMap<>();
    }

    static final class ListV extends Val {
        final ArrayList<Val> items = new ArrayList<>();
    }

    static final class StrV extends Val {
        final String s;

        StrV(String s) {
            this.s = s;
        }
    }

    static final class NumV extends Val {
        final String text;

        NumV(String text) {
            this.text = text;
        }
    }

    static final class BoolV extends Val {
        final boolean b;

        BoolV(boolean b) {
            this.b = b;
        }
    }

    // ------------------------------------------------------------------
    // Template tree
    // ------------------------------------------------------------------

    static abstract class Tpl {
    }

    static final class Lit extends Tpl {
        final String text;

        Lit(String text) {
            this.text = text;
        }
    }

    static final class VarRef extends Tpl {
        final String ref;
        final boolean escape;

        VarRef(String ref, boolean escape) {
            this.ref = ref;
            this.escape = escape;
        }
    }

    static final class PartRef extends Tpl {
        final String name;
        final String indent;

        PartRef(String name, String indent) {
            this.name = name;
            this.indent = indent;
        }
    }

    static final class Sec extends Tpl {
        static final int SECTION = 0, INVERTED = 1, EACH = 2, IF = 3;
        final int kind;
        final String ref;
        final String closeKey;
        final ArrayList<Tpl> body = new ArrayList<>();
        ArrayList<Tpl> elseBody = null;
        ArrayList<Tpl> cur = body; // where new nodes go while parsing

        Sec(int kind, String ref, String closeKey) {
            this.kind = kind;
            this.ref = ref;
            this.closeKey = closeKey;
        }
    }

    // Token produced while scanning a template.
    static final class Tok {
        static final int VAR = 0, SEC = 1, ELSE = 2, CLOSE = 3, COMMENT = 4, PART = 5, DELIM = 6;
        int type;
        int start, end;
        String ref = "";
        boolean escape;
        int kind;
        String closeKey = "";
        boolean standalone;
        String indent = "";
    }

    // A context (stack frame) used while rendering.
    static final class Frame {
        static final int PLAIN = 0, LIST = 1, EACHOBJ = 2;
        final int kind;
        final Val value;
        final int index;
        final boolean first, last;
        final String key;

        Frame(int kind, Val value, int index, boolean first, boolean last, String key) {
            this.kind = kind;
            this.value = value;
            this.index = index;
            this.first = first;
            this.last = last;
            this.key = key;
        }
    }

    // ------------------------------------------------------------------
    // Small helpers
    // ------------------------------------------------------------------

    static boolean isHs(char c) {
        return c == ' ' || c == '\t';
    }

    static int firstSpace(String s) {
        for (int i = 0; i < s.length(); i++) {
            if (Character.isWhitespace(s.charAt(i))) return i;
        }
        return -1;
    }

    static List<String> splitLines(String s) {
        ArrayList<String> res = new ArrayList<>();
        int st = 0;
        for (int i = 0; i < s.length(); i++) {
            if (s.charAt(i) == '\n') {
                res.add(s.substring(st, i));
                st = i + 1;
            }
        }
        if (st < s.length()) res.add(s.substring(st));
        return res;
    }

    // Canonical whole numbers used as path segments: 0, 1, 2, ... (at most 9 digits).
    static boolean isIndex(String s) {
        int n = s.length();
        if (n == 0 || n > 9) return false;
        if (n > 1 && s.charAt(0) == '0') return false;
        for (int i = 0; i < n; i++) {
            char c = s.charAt(i);
            if (c < '0' || c > '9') return false;
        }
        return true;
    }

    static Val makeContainer(String nextName) {
        return isIndex(nextName) ? new ListV() : new ObjV();
    }

    static Val child(Val v, String name) {
        if (v instanceof ObjV o) return o.map.get(name);
        if (v instanceof ListV l && isIndex(name)) {
            int i = Integer.parseInt(name);
            return i < l.items.size() ? l.items.get(i) : null;
        }
        return null;
    }

    static void put(Val v, String key, Val x) {
        if (v instanceof ObjV o) {
            o.map.put(key, x);
        } else if (v instanceof ListV l && isIndex(key)) {
            int i = Integer.parseInt(key);
            if (i < l.items.size()) l.items.set(i, x);
            else l.items.add(x);
        }
    }

    static Val parseValue(String raw) {
        String v = raw.strip();
        if (v.startsWith("\"")) {
            StringBuilder sb = new StringBuilder();
            int i = 1;
            while (i < v.length()) {
                char c = v.charAt(i);
                if (c == '\\' && i + 1 < v.length()) {
                    char nx = v.charAt(i + 1);
                    if (nx == 'n') sb.append('\n');
                    else if (nx == '"' || nx == '\\') sb.append(nx);
                    else sb.append(c).append(nx);
                    i += 2;
                } else if (c == '"') {
                    break;
                } else {
                    sb.append(c);
                    i++;
                }
            }
            return new StrV(sb.toString());
        }
        if (v.equals("true")) return new BoolV(true);
        if (v.equals("false")) return new BoolV(false);
        if (v.equals("[]")) return new ListV();
        if (v.equals("{}")) return new ObjV();
        return new NumV(v);
    }

    static Val buildData(List<String> lines) {
        Val root = null;
        for (String line : lines) {
            int idx = line.indexOf(" = ");
            if (idx < 0) continue;
            String path = line.substring(0, idx).strip();
            if (path.isEmpty()) continue;
            Val value = parseValue(line.substring(idx + 3));
            String[] parts = path.split("\\.", -1);
            if (root == null) root = makeContainer(parts[0]);
            Val cur = root;
            for (int i = 0; i < parts.length - 1; i++) {
                Val next = child(cur, parts[i]);
                if (next == null) {
                    next = makeContainer(parts[i + 1]);
                    put(cur, parts[i], next);
                }
                cur = next;
            }
            put(cur, parts[parts.length - 1], value);
        }
        return root == null ? new ObjV() : root;
    }

    static boolean isEmpty(Val v) {
        if (v == null) return true;
        if (v instanceof BoolV b) return !b.b;
        if (v instanceof StrV s) return s.s.isEmpty();
        if (v instanceof NumV n) {
            for (int i = 0; i < n.text.length(); i++) {
                char c = n.text.charAt(i);
                if (c >= '1' && c <= '9') return false;
            }
            return true;
        }
        if (v instanceof ListV l) return l.items.isEmpty();
        return false; // objects (even {}) are not empty
    }

    static String printVal(Val v) {
        if (v instanceof StrV s) return s.s;
        if (v instanceof NumV n) return n.text;
        if (v instanceof BoolV b) return b.b ? "true" : "false";
        if (v instanceof ListV l) {
            StringBuilder sb = new StringBuilder();
            for (int i = 0; i < l.items.size(); i++) {
                if (i > 0) sb.append(',');
                sb.append(printVal(l.items.get(i)));
            }
            return sb.toString();
        }
        return "[object]";
    }

    static String escape(String s) {
        StringBuilder sb = new StringBuilder(s.length() + 16);
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i);
            switch (c) {
                case '&' -> sb.append("&amp;");
                case '<' -> sb.append("&lt;");
                case '>' -> sb.append("&gt;");
                case '"' -> sb.append("&quot;");
                case '\'' -> sb.append("&#39;");
                default -> sb.append(c);
            }
        }
        return sb.toString();
    }

    // Prefix every line that has at least one character with the indentation.
    static String indentText(String s, String indent) {
        if (indent.isEmpty()) return s;
        StringBuilder sb = new StringBuilder(s.length() + 16);
        boolean lineStart = true;
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i);
            if (lineStart) {
                if (c != '\n') sb.append(indent);
                lineStart = false;
            }
            sb.append(c);
            if (c == '\n') lineStart = true;
        }
        return sb.toString();
    }

    // ------------------------------------------------------------------
    // Template parsing
    // ------------------------------------------------------------------

    static ArrayList<Tpl> parseTemplate(String src) {
        int n = src.length();
        boolean[] skip = new boolean[n];
        ArrayList<Tok> toks = new ArrayList<>();
        String open = "{{";
        String close = "}}";
        int i = 0;

        // 1. Scan tags with the current delimiters.
        while (true) {
            int idx = src.indexOf(open, i);
            if (idx < 0) break;
            int cs = idx + open.length();
            boolean triple = false;
            String closer = close;
            if (open.equals("{{") && close.equals("}}") && cs < n && src.charAt(cs) == '{') {
                triple = true;
                cs++;
                closer = "}}}";
            }
            int end = src.indexOf(closer, cs);
            if (end < 0) throw fail();
            String content = src.substring(cs, end);

            Tok t = new Tok();
            t.start = idx;
            t.end = end + closer.length();

            if (triple) {
                String name = content.strip();
                if (name.isEmpty()) throw fail();
                t.type = Tok.VAR;
                t.ref = name;
                t.escape = false;
            } else {
                String s = content.strip();
                if (s.isEmpty()) throw fail();
                char c = s.charAt(0);
                if (s.equals("else")) {
                    t.type = Tok.ELSE;
                } else if (c == '#') {
                    String r = s.substring(1).strip();
                    if (r.isEmpty()) throw fail();
                    t.type = Tok.SEC;
                    int sp = firstSpace(r);
                    String kw = sp < 0 ? r : r.substring(0, sp);
                    if (sp >= 0 && (kw.equals("each") || kw.equals("if"))) {
                        t.kind = kw.equals("each") ? Sec.EACH : Sec.IF;
                        t.ref = r.substring(sp).strip();
                        t.closeKey = kw;
                    } else {
                        t.kind = Sec.SECTION;
                        t.ref = r;
                        t.closeKey = r;
                    }
                } else if (c == '^') {
                    String r = s.substring(1).strip();
                    if (r.isEmpty()) throw fail();
                    t.type = Tok.SEC;
                    t.kind = Sec.INVERTED;
                    t.ref = r;
                    t.closeKey = r;
                } else if (c == '/') {
                    String r = s.substring(1).strip();
                    if (r.isEmpty()) throw fail();
                    t.type = Tok.CLOSE;
                    t.ref = r;
                } else if (c == '!') {
                    t.type = Tok.COMMENT;
                } else if (c == '>') {
                    String r = s.substring(1).strip();
                    if (r.isEmpty()) throw fail();
                    t.type = Tok.PART;
                    t.ref = r;
                } else if (c == '&') {
                    String r = s.substring(1).strip();
                    if (r.isEmpty()) throw fail();
                    t.type = Tok.VAR;
                    t.ref = r;
                    t.escape = false;
                } else if (c == '=') {
                    if (s.length() < 2 || s.charAt(s.length() - 1) != '=') throw fail();
                    String inner = s.substring(1, s.length() - 1).strip();
                    String[] d = inner.split("\\s+");
                    if (d.length != 2) throw fail();
                    for (String x : d) {
                        if (x.isEmpty() || x.length() > 3 || x.indexOf('=') >= 0) throw fail();
                    }
                    open = d[0];
                    close = d[1];
                    t.type = Tok.DELIM;
                } else {
                    t.type = Tok.VAR;
                    t.ref = s;
                    t.escape = true;
                }
            }
            toks.add(t);
            i = t.end;
        }

        // 2. Standalone tags: the whole line (with its newline) is removed.
        for (Tok t : toks) {
            if (t.type == Tok.VAR) continue;
            int ls = src.lastIndexOf('\n', t.start - 1) + 1;
            boolean ok = true;
            for (int j = ls; j < t.start && ok; j++) ok = isHs(src.charAt(j));
            int nl = src.indexOf('\n', t.end);
            int le = nl < 0 ? n : nl;
            for (int j = t.end; j < le && ok; j++) ok = isHs(src.charAt(j));
            if (ok) {
                t.standalone = true;
                t.indent = src.substring(ls, t.start);
                int stop = nl < 0 ? n : nl + 1;
                Arrays.fill(skip, ls, stop, true);
            }
        }

        // 3. Build the tree.
        ArrayList<Tpl> root = new ArrayList<>();
        ArrayDeque<Sec> stack = new ArrayDeque<>();
        StringBuilder lit = new StringBuilder();
        int pos = 0;
        for (Tok t : toks) {
            for (int j = pos; j < t.start; j++) {
                if (!skip[j]) lit.append(src.charAt(j));
            }
            pos = t.end;
            ArrayList<Tpl> target = stack.isEmpty() ? root : stack.peek().cur;
            if (lit.length() > 0) {
                target.add(new Lit(lit.toString()));
                lit.setLength(0);
            }
            if (t.type == Tok.VAR) {
                target.add(new VarRef(t.ref, t.escape));
            } else if (t.type == Tok.SEC) {
                Sec s = new Sec(t.kind, t.ref, t.closeKey);
                target.add(s);
                stack.push(s);
            } else if (t.type == Tok.ELSE) {
                if (stack.isEmpty()) throw fail();
                Sec top = stack.peek();
                if ((top.kind != Sec.EACH && top.kind != Sec.IF) || top.elseBody != null) throw fail();
                top.elseBody = new ArrayList<>();
                top.cur = top.elseBody;
            } else if (t.type == Tok.CLOSE) {
                if (stack.isEmpty()) throw fail();
                Sec top = stack.pop();
                if (!top.closeKey.equals(t.ref)) throw fail();
            } else if (t.type == Tok.PART) {
                target.add(new PartRef(t.ref, t.standalone ? t.indent : ""));
            }
            // COMMENT and DELIM produce nothing.
        }
        for (int j = pos; j < n; j++) {
            if (!skip[j]) lit.append(src.charAt(j));
        }
        if (!stack.isEmpty()) throw fail();
        if (lit.length() > 0) root.add(new Lit(lit.toString()));
        return root;
    }

    // ------------------------------------------------------------------
    // Rendering
    // ------------------------------------------------------------------

    static final class Renderer {
        final ArrayList<Frame> frames = new ArrayList<>();
        final StringBuilder out = new StringBuilder();
        final Map<String, String> partials;
        final Map<String, ArrayList<Tpl>> cache = new HashMap<>();

        Renderer(Map<String, String> partials) {
            this.partials = partials;
        }

        void render(List<Tpl> nodes, int depth) {
            for (Tpl node : nodes) {
                if (node instanceof Lit l) {
                    out.append(l.text);
                } else if (node instanceof VarRef v) {
                    Val x = resolve(v.ref);
                    if (x != null) {
                        String p = printVal(x);
                        out.append(v.escape ? escape(p) : p);
                    }
                } else if (node instanceof Sec s) {
                    section(s, depth);
                } else if (node instanceof PartRef p) {
                    partial(p, depth);
                }
            }
        }

        void runWith(Frame f, List<Tpl> body, int depth) {
            frames.add(f);
            render(body, depth);
            frames.remove(frames.size() - 1);
        }

        void section(Sec s, int depth) {
            Val v = resolve(s.ref);
            if (s.kind == Sec.SECTION) {
                if (isEmpty(v)) return;
                if (v instanceof ListV lv) {
                    int n = lv.items.size();
                    for (int i = 0; i < n; i++) {
                        runWith(new Frame(Frame.LIST, lv.items.get(i), i, i == 0, i == n - 1, null),
                                s.body, depth);
                    }
                } else {
                    runWith(new Frame(Frame.PLAIN, v, 0, false, false, null), s.body, depth);
                }
            } else if (s.kind == Sec.INVERTED) {
                if (isEmpty(v)) render(s.body, depth);
            } else if (s.kind == Sec.IF) {
                if (!isEmpty(v)) render(s.body, depth);
                else if (s.elseBody != null) render(s.elseBody, depth);
            } else { // EACH
                if (v instanceof ListV lv && !lv.items.isEmpty()) {
                    int n = lv.items.size();
                    for (int i = 0; i < n; i++) {
                        runWith(new Frame(Frame.LIST, lv.items.get(i), i, i == 0, i == n - 1, null),
                                s.body, depth);
                    }
                } else if (v instanceof ObjV ov && !ov.map.isEmpty()) {
                    for (Map.Entry<String, Val> e : ov.map.entrySet()) {
                        runWith(new Frame(Frame.EACHOBJ, e.getValue(), 0, false, false, e.getKey()),
                                s.body, depth);
                    }
                } else if (s.elseBody != null) {
                    render(s.elseBody, depth);
                }
            }
        }

        void partial(PartRef p, int depth) {
            String src = partials.get(p.name);
            if (src == null) return; // missing partial is empty
            if (depth + 1 > 200) throw fail();
            String key = p.name + "\u0000" + p.indent;
            ArrayList<Tpl> nodes = cache.get(key);
            if (nodes == null) {
                nodes = parseTemplate(indentText(src, p.indent));
                cache.put(key, nodes);
            }
            render(nodes, depth + 1);
        }

        // Resolves a tag reference to a value, or null if missing.
        Val resolve(String ref) {
            int k = 0;
            String r = ref;
            while (r.startsWith("../")) {
                k++;
                r = r.substring(3);
            }
            int start = frames.size() - 1 - k;
            if (start < 0) return null;
            if (r.equals(".")) return frames.get(start).value;
            if (r.startsWith("@")) return special(r, start);

            String[] parts = r.split("\\.", -1);
            Val cur = null;
            for (int f = start; f >= 0 && cur == null; f--) {
                Val v = frames.get(f).value;
                if (v instanceof ObjV o) cur = o.map.get(parts[0]);
            }
            if (cur == null) return null;
            for (int i = 1; i < parts.length; i++) {
                cur = child(cur, parts[i]);
                if (cur == null) return null;
            }
            return cur;
        }

        Val special(String name, int start) {
            for (int f = start; f >= 0; f--) {
                Frame fr = frames.get(f);
                switch (name) {
                    case "@index" -> {
                        if (fr.kind == Frame.LIST) return new NumV(String.valueOf(fr.index));
                    }
                    case "@first" -> {
                        if (fr.kind == Frame.LIST) return new BoolV(fr.first);
                    }
                    case "@last" -> {
                        if (fr.kind == Frame.LIST) return new BoolV(fr.last);
                    }
                    case "@key" -> {
                        if (fr.kind == Frame.LIST) return new NumV(String.valueOf(fr.index));
                        if (fr.kind == Frame.EACHOBJ) return new StrV(fr.key);
                    }
                    default -> {
                        return null;
                    }
                }
            }
            return null;
        }
    }

    // ------------------------------------------------------------------
    // Driver
    // ------------------------------------------------------------------

    static final class Block {
        final String type;
        final String name;
        final StringBuilder body = new StringBuilder();

        Block(String type, String name) {
            this.type = type;
            this.name = name;
        }
    }

    static String solve(String input) {
        try {
            ArrayList<Block> blocks = new ArrayList<>();
            Block cur = null;
            for (String line : splitLines(input)) {
                if (line.startsWith("=== ")) {
                    String rest = line.substring(4).strip();
                    cur = null;
                    if (rest.equals("data") || rest.equals("main")) {
                        cur = new Block(rest, "");
                    } else if (rest.startsWith("part ")) {
                        cur = new Block("part", rest.substring(5).strip());
                    }
                    if (cur != null) blocks.add(cur);
                } else if (cur != null) {
                    cur.body.append(line).append('\n');
                }
            }

            ArrayList<String> dataLines = new ArrayList<>();
            String mainSrc = "";
            HashMap<String, String> partials = new HashMap<>();
            for (Block b : blocks) {
                if (b.type.equals("data")) {
                    dataLines.addAll(splitLines(b.body.toString()));
                } else if (b.type.equals("main")) {
                    mainSrc = b.body.toString();
                } else {
                    partials.put(b.name, b.body.toString());
                }
            }

            Val root = buildData(dataLines);
            ArrayList<Tpl> mainNodes = parseTemplate(mainSrc);

            Renderer r = new Renderer(partials);
            r.frames.add(new Frame(Frame.PLAIN, root, 0, false, false, null));
            r.render(mainNodes, 0);
            return r.out.toString();
        } catch (TemplateError e) {
            return "ERROR\n";
        }
    }

    public static void main(String[] args) throws Exception {
        String input = new String(System.in.readAllBytes(), StandardCharsets.UTF_8);
        String[] result = new String[1];
        Thread worker = new Thread(null, () -> result[0] = solve(input), "solver", 1L << 29);
        worker.start();
        worker.join();
        if (result[0] != null) {
            System.out.write(result[0].getBytes(StandardCharsets.UTF_8));
            System.out.flush();
        }
    }
}
