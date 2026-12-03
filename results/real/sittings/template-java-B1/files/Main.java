import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

public class Main {

    // ======================= data values =======================

    static abstract class Node {}

    static final class ObjNode extends Node {
        final LinkedHashMap<String, Node> map = new LinkedHashMap<>();
    }

    static final class ListNode extends Node {
        final ArrayList<Node> items = new ArrayList<>();
    }

    static final class StrNode extends Node {
        final String s;
        StrNode(String s) { this.s = s; }
    }

    static final class NumNode extends Node {
        final String s;
        NumNode(String s) { this.s = s; }
    }

    static final class BoolNode extends Node {
        final boolean b;
        BoolNode(boolean b) { this.b = b; }
    }

    // ======================= errors =======================

    static final class TemplateError extends RuntimeException {
        TemplateError() { super("ERROR", null, false, false); }
    }

    static TemplateError fail() { return new TemplateError(); }

    // ======================= template model =======================

    static final int K_SECTION = 0, K_INVERTED = 1, K_EACH = 2, K_IF = 3;

    static abstract class TNode {}

    static final class TText extends TNode {
        final String s;
        TText(String s) { this.s = s; }
    }

    static final class TVar extends TNode {
        final String name;
        final boolean escape;
        TVar(String name, boolean escape) { this.name = name; this.escape = escape; }
    }

    static final class TSection extends TNode {
        final int kind;
        final String name;
        final List<TNode> body;
        final List<TNode> elseBody;
        TSection(int kind, String name, List<TNode> body, List<TNode> elseBody) {
            this.kind = kind;
            this.name = name;
            this.body = body;
            this.elseBody = elseBody;
        }
    }

    static final class TPartial extends TNode {
        final String name;
        final String indent; // null when not a standalone tag
        TPartial(String name, String indent) { this.name = name; this.indent = indent; }
    }

    static final class Block {
        final int kind;          // -1 for the root
        final String name;
        final String closeName;
        final List<TNode> body = new ArrayList<>();
        List<TNode> elseBody = null;
        Block(int kind, String name, String closeName) {
            this.kind = kind;
            this.name = name;
            this.closeName = closeName;
        }
    }

    static final int TAG_VAR = 0, TAG_SECTION = 1, TAG_INVERTED = 2, TAG_EACH = 3, TAG_IF = 4,
            TAG_CLOSE = 5, TAG_ELSE = 6, TAG_COMMENT = 7, TAG_PARTIAL = 8, TAG_DELIM = 9;

    static final class Tag {
        int type;
        String name = "";
        boolean escape;
        String newOpen, newClose;
    }

    static boolean startsKeyword(String rest, String kw) {
        return rest.length() > kw.length() && rest.startsWith(kw)
                && Character.isWhitespace(rest.charAt(kw.length()));
    }

    static Tag classify(boolean triple, String inner) {
        Tag t = new Tag();
        if (triple) {
            String b = inner.strip();
            if (b.isEmpty()) throw fail();
            t.type = TAG_VAR;
            t.name = b;
            t.escape = false;
            return t;
        }
        String body = inner.strip();
        if (body.isEmpty()) throw fail();
        if (body.equals("else")) {
            t.type = TAG_ELSE;
            return t;
        }
        char c = body.charAt(0);
        String rest = body.substring(1).strip();
        switch (c) {
            case '!':
                t.type = TAG_COMMENT;
                return t;
            case '#':
                if (rest.isEmpty()) throw fail();
                if (startsKeyword(rest, "each")) {
                    t.type = TAG_EACH;
                    t.name = rest.substring(4).strip();
                } else if (startsKeyword(rest, "if")) {
                    t.type = TAG_IF;
                    t.name = rest.substring(2).strip();
                } else {
                    t.type = TAG_SECTION;
                    t.name = rest;
                }
                return t;
            case '^':
                if (rest.isEmpty()) throw fail();
                t.type = TAG_INVERTED;
                t.name = rest;
                return t;
            case '/':
                if (rest.isEmpty()) throw fail();
                t.type = TAG_CLOSE;
                t.name = rest;
                return t;
            case '>':
                if (rest.isEmpty()) throw fail();
                t.type = TAG_PARTIAL;
                t.name = rest;
                return t;
            case '&':
                if (rest.isEmpty()) throw fail();
                t.type = TAG_VAR;
                t.name = rest;
                t.escape = false;
                return t;
            case '=': {
                if (body.length() < 2 || body.charAt(body.length() - 1) != '=') throw fail();
                String[] toks = body.substring(1, body.length() - 1).strip().split("\\s+");
                if (toks.length != 2) throw fail();
                for (String k : toks) {
                    if (k.isEmpty() || k.length() > 3 || k.indexOf('=') >= 0) throw fail();
                }
                t.type = TAG_DELIM;
                t.newOpen = toks[0];
                t.newClose = toks[1];
                return t;
            }
            default:
                t.type = TAG_VAR;
                t.name = body;
                t.escape = true;
                return t;
        }
    }

    static void addTo(ArrayDeque<Block> stack, TNode node) {
        Block b = stack.peek();
        (b.elseBody != null ? b.elseBody : b.body).add(node);
    }

    static void addText(ArrayDeque<Block> stack, String s) {
        if (!s.isEmpty()) addTo(stack, new TText(s));
    }

    /** Parses a template text into nodes. Throws TemplateError if malformed. */
    static List<TNode> parse(String src) {
        int n = src.length();
        Block root = new Block(-1, null, null);
        ArrayDeque<Block> stack = new ArrayDeque<>();
        stack.push(root);
        String od = "{{", cd = "}}";
        int pos = 0, textStart = 0;

        while (true) {
            int idx = src.indexOf(od, pos);
            if (idx < 0) break;
            boolean triple = od.equals("{{") && cd.equals("}}") && src.startsWith("{{{", idx);
            int cstart = idx + (triple ? 3 : od.length());
            String closer = triple ? "}}}" : cd;
            int ce = src.indexOf(closer, cstart);
            if (ce < 0) throw fail();
            int end = ce + closer.length();
            Tag tag = classify(triple, src.substring(cstart, ce));

            // Standalone check: only spaces/tabs around the tag on its line(s).
            int ls = idx;
            while (ls > 0 && (src.charAt(ls - 1) == ' ' || src.charAt(ls - 1) == '\t')) ls--;
            int re = end;
            while (re < n && (src.charAt(re) == ' ' || src.charAt(re) == '\t')) re++;
            boolean standalone = tag.type != TAG_VAR
                    && (ls == 0 || src.charAt(ls - 1) == '\n')
                    && (re == n || src.charAt(re) == '\n');

            String indent = null;
            if (standalone) {
                addText(stack, src.substring(textStart, ls));
                indent = src.substring(ls, idx);
                pos = (re < n) ? re + 1 : n;
                textStart = pos;
            } else {
                addText(stack, src.substring(textStart, idx));
                pos = end;
                textStart = end;
            }

            switch (tag.type) {
                case TAG_VAR:
                    addTo(stack, new TVar(tag.name, tag.escape));
                    break;
                case TAG_SECTION:
                    stack.push(new Block(K_SECTION, tag.name, tag.name));
                    break;
                case TAG_INVERTED:
                    stack.push(new Block(K_INVERTED, tag.name, tag.name));
                    break;
                case TAG_EACH:
                    stack.push(new Block(K_EACH, tag.name, "each"));
                    break;
                case TAG_IF:
                    stack.push(new Block(K_IF, tag.name, "if"));
                    break;
                case TAG_CLOSE: {
                    if (stack.size() == 1) throw fail();
                    Block b = stack.pop();
                    if (!b.closeName.equals(tag.name)) throw fail();
                    addTo(stack, new TSection(b.kind, b.name, b.body, b.elseBody));
                    break;
                }
                case TAG_ELSE: {
                    Block b = stack.peek();
                    if ((b.kind != K_EACH && b.kind != K_IF) || b.elseBody != null) throw fail();
                    b.elseBody = new ArrayList<>();
                    break;
                }
                case TAG_COMMENT:
                    break;
                case TAG_PARTIAL:
                    addTo(stack, new TPartial(tag.name, indent));
                    break;
                case TAG_DELIM:
                    od = tag.newOpen;
                    cd = tag.newClose;
                    break;
                default:
                    throw fail();
            }
        }
        addText(stack, src.substring(textStart));
        if (stack.size() != 1) throw fail();
        return root.body;
    }

    // ======================= data building =======================

    static boolean isNumeric(String s) {
        if (s.isEmpty()) return false;
        for (int i = 0; i < s.length(); i++) {
            if (s.charAt(i) < '0' || s.charAt(i) > '9') return false;
        }
        return true;
    }

    static Node newContainer(String nextName) {
        return isNumeric(nextName) ? new ListNode() : new ObjNode();
    }

    static Node childOrCreate(Node cur, String name, String nextName) {
        if (cur instanceof ObjNode o) {
            Node c = o.map.get(name);
            if (c == null) {
                c = newContainer(nextName);
                o.map.put(name, c);
            }
            return c;
        }
        if (cur instanceof ListNode l && isNumeric(name) && name.length() <= 9) {
            int idx = Integer.parseInt(name);
            while (l.items.size() <= idx) l.items.add(newContainer(nextName));
            return l.items.get(idx);
        }
        return newContainer(nextName);
    }

    static void setLeaf(Node cur, String name, Node value) {
        if (cur instanceof ObjNode o) {
            o.map.put(name, value);
        } else if (cur instanceof ListNode l && isNumeric(name) && name.length() <= 9) {
            int idx = Integer.parseInt(name);
            while (l.items.size() < idx) l.items.add(new ObjNode());
            if (l.items.size() == idx) l.items.add(value);
            else l.items.set(idx, value);
        }
    }

    static Node parseValue(String v) {
        if (v.startsWith("\"")) {
            StringBuilder sb = new StringBuilder();
            for (int i = 1; i < v.length(); i++) {
                char c = v.charAt(i);
                if (c == '"') break;
                if (c == '\\' && i + 1 < v.length()) {
                    char d = v.charAt(++i);
                    switch (d) {
                        case '"' -> sb.append('"');
                        case '\\' -> sb.append('\\');
                        case 'n' -> sb.append('\n');
                        default -> sb.append('\\').append(d);
                    }
                } else {
                    sb.append(c);
                }
            }
            return new StrNode(sb.toString());
        }
        if (v.equals("true")) return new BoolNode(true);
        if (v.equals("false")) return new BoolNode(false);
        if (v.equals("[]")) return new ListNode();
        if (v.equals("{}")) return new ObjNode();
        return new NumNode(v);
    }

    static Node buildData(String text) {
        Node root = null;
        for (String line : text.split("\n", -1)) {
            int eq = line.indexOf(" = ");
            if (eq < 0) continue;
            String path = line.substring(0, eq).strip();
            if (path.isEmpty()) continue;
            Node value = parseValue(line.substring(eq + 3).strip());
            String[] names = path.split("\\.", -1);
            if (root == null) root = newContainer(names[0]);
            Node cur = root;
            for (int i = 0; i < names.length - 1; i++) {
                cur = childOrCreate(cur, names[i], names[i + 1]);
            }
            setLeaf(cur, names[names.length - 1], value);
        }
        return root == null ? new ObjNode() : root;
    }

    // ======================= rendering =======================

    static final int MAX_PARTIAL_DEPTH = 200;

    static final class Frame {
        final Node value;
        final boolean listTurn;   // turn of a list section or each over a list
        final boolean eachTurn;   // turn of an each (list or object)
        final int index;
        final int size;
        final Node key;
        Frame(Node value, boolean listTurn, boolean eachTurn, int index, int size, Node key) {
            this.value = value;
            this.listTurn = listTurn;
            this.eachTurn = eachTurn;
            this.index = index;
            this.size = size;
            this.key = key;
        }
    }

    static boolean isZero(String s) {
        int i = s.startsWith("-") ? 1 : 0;
        if (i >= s.length()) return false;
        for (int j = i; j < s.length(); j++) {
            if (s.charAt(j) != '0') return false;
        }
        return true;
    }

    static boolean isEmpty(Node v) {
        if (v == null) return true;
        if (v instanceof BoolNode b) return !b.b;
        if (v instanceof StrNode s) return s.s.isEmpty();
        if (v instanceof NumNode n) return isZero(n.s);
        if (v instanceof ListNode l) return l.items.isEmpty();
        return false;
    }

    static void appendPrinted(Node v, StringBuilder sb) {
        if (v == null) return;
        if (v instanceof StrNode s) sb.append(s.s);
        else if (v instanceof NumNode n) sb.append(n.s);
        else if (v instanceof BoolNode b) sb.append(b.b ? "true" : "false");
        else if (v instanceof ListNode l) {
            for (int i = 0; i < l.items.size(); i++) {
                if (i > 0) sb.append(',');
                appendPrinted(l.items.get(i), sb);
            }
        } else sb.append("[object]");
    }

    static String escapeHtml(String s) {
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

    static String indentText(String text, String indent) {
        StringBuilder sb = new StringBuilder(text.length() + 16);
        boolean lineStart = true;
        for (int i = 0; i < text.length(); i++) {
            char c = text.charAt(i);
            if (lineStart && c != '\n') sb.append(indent);
            sb.append(c);
            lineStart = (c == '\n');
        }
        return sb.toString();
    }

    static Node child(Node n, String name) {
        if (n instanceof ObjNode o) return o.map.get(name);
        if (n instanceof ListNode l && isNumeric(name) && name.length() <= 9) {
            int idx = Integer.parseInt(name);
            return idx < l.items.size() ? l.items.get(idx) : null;
        }
        return null;
    }

    static final class Renderer {
        final ArrayList<Frame> frames = new ArrayList<>();
        final Map<String, String> partials;
        final Map<String, List<TNode>> cache = new HashMap<>();
        final StringBuilder out = new StringBuilder();

        Renderer(Node root, Map<String, String> partials) {
            this.partials = partials;
            frames.add(new Frame(root, false, false, 0, 0, null));
        }

        void push(Frame f) { frames.add(f); }

        void pop() { frames.remove(frames.size() - 1); }

        void render(List<TNode> nodes, int depth) {
            for (TNode t : nodes) {
                if (t instanceof TText tt) {
                    out.append(tt.s);
                } else if (t instanceof TVar tv) {
                    StringBuilder sb = new StringBuilder();
                    appendPrinted(lookup(tv.name), sb);
                    out.append(tv.escape ? escapeHtml(sb.toString()) : sb.toString());
                } else if (t instanceof TSection ts) {
                    renderSection(ts, depth);
                } else if (t instanceof TPartial tp) {
                    renderPartial(tp, depth);
                }
            }
        }

        void renderSection(TSection ts, int depth) {
            Node v = lookup(ts.name);
            switch (ts.kind) {
                case K_SECTION -> {
                    if (isEmpty(v)) return;
                    if (v instanceof ListNode l) {
                        int n = l.items.size();
                        for (int i = 0; i < n; i++) {
                            push(new Frame(l.items.get(i), true, false, i, n, null));
                            render(ts.body, depth);
                            pop();
                        }
                    } else {
                        push(new Frame(v, false, false, 0, 0, null));
                        render(ts.body, depth);
                        pop();
                    }
                }
                case K_INVERTED -> {
                    if (isEmpty(v)) render(ts.body, depth);
                }
                case K_IF -> {
                    if (!isEmpty(v)) render(ts.body, depth);
                    else if (ts.elseBody != null) render(ts.elseBody, depth);
                }
                case K_EACH -> {
                    if (v instanceof ListNode l && !l.items.isEmpty()) {
                        int n = l.items.size();
                        for (int i = 0; i < n; i++) {
                            push(new Frame(l.items.get(i), true, true, i, n, new NumNode(Integer.toString(i))));
                            render(ts.body, depth);
                            pop();
                        }
                    } else if (v instanceof ObjNode o && !o.map.isEmpty()) {
                        for (Map.Entry<String, Node> e : o.map.entrySet()) {
                            push(new Frame(e.getValue(), false, true, 0, 0, new StrNode(e.getKey())));
                            render(ts.body, depth);
                            pop();
                        }
                    } else if (ts.elseBody != null) {
                        render(ts.elseBody, depth);
                    }
                }
                default -> throw fail();
            }
        }

        void renderPartial(TPartial tp, int depth) {
            String text = partials.get(tp.name);
            if (text == null) return;
            if (depth + 1 > MAX_PARTIAL_DEPTH) return;
            if (tp.indent != null && !tp.indent.isEmpty()) text = indentText(text, tp.indent);
            List<TNode> sub = cache.get(text);
            if (sub == null) {
                sub = parse(text);
                cache.put(text, sub);
            }
            render(sub, depth + 1);
        }

        Frame findTurn(int start, boolean wantList) {
            for (int f = start; f >= 0; f--) {
                Frame fr = frames.get(f);
                if (wantList ? fr.listTurn : fr.eachTurn) return fr;
            }
            return null;
        }

        Node special(String s, int start) {
            switch (s) {
                case "@index" -> {
                    Frame fr = findTurn(start, true);
                    return fr == null ? null : new NumNode(Integer.toString(fr.index));
                }
                case "@first" -> {
                    Frame fr = findTurn(start, true);
                    return fr == null ? null : new BoolNode(fr.index == 0);
                }
                case "@last" -> {
                    Frame fr = findTurn(start, true);
                    return fr == null ? null : new BoolNode(fr.index == fr.size - 1);
                }
                case "@key" -> {
                    Frame fr = findTurn(start, false);
                    return fr == null ? null : fr.key;
                }
                default -> {
                    return null;
                }
            }
        }

        Node lookup(String raw) {
            String s = raw;
            int k = 0;
            while (s.startsWith("../")) {
                k++;
                s = s.substring(3);
            }
            int start = frames.size() - 1 - k;
            if (start < 0) return null;
            if (s.equals(".")) return frames.get(start).value;
            if (s.startsWith("@")) return special(s, start);

            String[] parts = s.split("\\.", -1);
            Node base = null;
            boolean found = false;
            for (int f = start; f >= 0 && !found; f--) {
                Node v = frames.get(f).value;
                if (v instanceof ObjNode o) {
                    Node c = o.map.get(parts[0]);
                    if (c != null) {
                        base = c;
                        found = true;
                    }
                }
            }
            if (!found) return null;
            for (int i = 1; i < parts.length; i++) {
                base = child(base, parts[i]);
                if (base == null) return null;
            }
            return base;
        }
    }

    // ======================= driver =======================

    static String process(String all) {
        String[] lines = all.split("\n", -1);
        int count = lines.length;
        if (count > 0 && lines[count - 1].isEmpty()) count--;

        String dataText = "";
        String mainText = null;
        Map<String, String> partials = new HashMap<>();

        int kind = 0; // 0 = ignored, 1 = data, 2 = main, 3 = partial
        String partName = null;
        StringBuilder buf = new StringBuilder();

        for (int i = 0; i <= count; i++) {
            String line = i < count ? lines[i] : null;
            if (line == null || line.startsWith("=== ")) {
                switch (kind) {
                    case 1 -> dataText = buf.toString();
                    case 2 -> mainText = buf.toString();
                    case 3 -> partials.put(partName, buf.toString());
                    default -> { }
                }
                if (line == null) break;
                buf.setLength(0);
                String rest = line.substring(4).strip();
                if (rest.equals("data")) {
                    kind = 1;
                } else if (rest.equals("main")) {
                    kind = 2;
                } else if (rest.startsWith("part ")) {
                    kind = 3;
                    partName = rest.substring(5).strip();
                } else {
                    kind = 0;
                }
            } else if (kind != 0) {
                buf.append(line).append('\n');
            }
        }

        if (mainText == null) return "";
        Node root = buildData(dataText);
        List<TNode> main = parse(mainText);
        Renderer r = new Renderer(root, partials);
        r.render(main, 0);
        return r.out.toString();
    }

    static void runAll() throws IOException {
        String all = new String(System.in.readAllBytes(), StandardCharsets.UTF_8);
        String output;
        try {
            output = process(all);
        } catch (TemplateError e) {
            output = "ERROR\n";
        }
        byte[] bytes = output.getBytes(StandardCharsets.UTF_8);
        System.out.write(bytes, 0, bytes.length);
        System.out.flush();
    }

    public static void main(String[] args) throws Exception {
        Thread worker = new Thread(null, () -> {
            try {
                runAll();
            } catch (IOException e) {
                throw new RuntimeException(e);
            }
        }, "worker", 1L << 28);
        worker.start();
        worker.join();
    }
}
