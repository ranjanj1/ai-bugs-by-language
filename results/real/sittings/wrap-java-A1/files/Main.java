import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;

public class Main {
    static final int LEFT = 0, RIGHT = 1, CENTER = 2, JUSTIFY = 3;
    static int width = 40;
    static int indA = 0, indB = 0;
    static int align = LEFT;
    static final StringBuilder out = new StringBuilder();

    // Display width of a code point.
    static int cw(int c) {
        if ((c >= 0x0300 && c <= 0x036F) || c == 0x200B || c == 0x200D
                || (c >= 0xFE00 && c <= 0xFE0F) || c == 0x00AD) {
            return 0;
        }
        if ((c >= 0x1100 && c <= 0x115F) || (c >= 0x2E80 && c <= 0x303E)
                || (c >= 0x3041 && c <= 0x33FF) || (c >= 0x3400 && c <= 0x4DBF)
                || (c >= 0x4E00 && c <= 0x9FFF) || (c >= 0xAC00 && c <= 0xD7A3)
                || (c >= 0xFF00 && c <= 0xFF60) || (c >= 0x1F300 && c <= 0x1F64F)) {
            return 2;
        }
        return 1;
    }

    static final class Word {
        final int[] cps;
        final int[] pre;   // pre[i] = total width of cps[0..i)
        final int[] shys;  // indices of soft hyphens, ascending

        Word(int[] cps) {
            this.cps = cps;
            this.pre = new int[cps.length + 1];
            int cnt = 0;
            for (int i = 0; i < cps.length; i++) {
                pre[i + 1] = pre[i] + cw(cps[i]);
                if (cps[i] == 0x00AD) cnt++;
            }
            shys = new int[cnt];
            int j = 0;
            for (int i = 0; i < cps.length; i++) {
                if (cps[i] == 0x00AD) shys[j++] = i;
            }
        }
    }

    static final class Line {
        int indent, room, used, lineNo;
        boolean last;
        final List<String> parts = new ArrayList<>();
    }

    static final class Layout {
        final List<Line> lines = new ArrayList<>();
        Line cur;
        int lineNo = 0;

        void newLine() {
            lineNo++;
            cur = new Line();
            cur.lineNo = lineNo;
            cur.indent = (lineNo == 1) ? indA : indB;
            cur.room = Math.max(1, width - cur.indent);
            cur.used = 0;
        }

        void finishLine() {
            lines.add(cur);
            newLine();
        }

        void run(List<Word> words) {
            newLine();
            int wi = 0;
            Word w = null;
            int ws = 0;
            while (true) {
                if (w == null) {
                    if (wi == words.size()) break;
                    w = words.get(wi++);
                    ws = 0;
                }
                int n = w.cps.length;
                int wW = w.pre[n] - w.pre[ws];
                int sp = cur.parts.isEmpty() ? 0 : 1;

                // Fits on the current line.
                if (cur.used + sp + wW <= cur.room) {
                    cur.used += sp + wW;
                    cur.parts.add(printable(w.cps, ws, n));
                    w = null;
                    continue;
                }

                // Rule 1: split at a soft hyphen.
                int k = findSplit(w, ws, cur.room - cur.used - sp - 1);
                if (k >= 0) {
                    cur.used += sp + (w.pre[k] - w.pre[ws]) + 1;
                    cur.parts.add(printable(w.cps, ws, k) + "-");
                    ws = k + 1;
                    finishLine();
                    continue;
                }

                // Rule 2: end the line if it already has words.
                if (!cur.parts.isEmpty()) {
                    finishLine();
                    continue;
                }

                // Rule 3: take as many characters as fit (at least one).
                int e = ws, cum = 0;
                while (e < n) {
                    int c = w.pre[e + 1] - w.pre[e];
                    if (e == ws || c == 0 || cum + c <= cur.room) {
                        cum += c;
                        e++;
                    } else {
                        break;
                    }
                }
                cur.used = cum;
                cur.parts.add(printable(w.cps, ws, e));
                if (e == n) {
                    w = null;
                } else {
                    ws = e;
                }
                finishLine();
            }
            if (!cur.parts.isEmpty()) {
                cur.last = true;
                lines.add(cur);
            } else if (!lines.isEmpty()) {
                lines.get(lines.size() - 1).last = true;
            }
        }
    }

    // Largest soft hyphen index k >= ws such that the part before it (from ws)
    // has width in (0, limit] and the part after it has width > 0; -1 if none.
    static int findSplit(Word w, int ws, int limit) {
        int[] s = w.shys;
        int lo = 0, hi = s.length;
        while (lo < hi) {
            int m = (lo + hi) >>> 1;
            if (s[m] < ws) lo = m + 1; else hi = m;
        }
        int first = lo;
        int a = first, b = s.length - 1, found = -1;
        while (a <= b) {
            int m = (a + b) >>> 1;
            if (w.pre[s[m]] - w.pre[ws] <= limit) {
                found = m;
                a = m + 1;
            } else {
                b = m - 1;
            }
        }
        int n = w.cps.length;
        for (int idx = found; idx >= first; idx--) {
            int k = s[idx];
            int pw = w.pre[k] - w.pre[ws];
            int sw = w.pre[n] - w.pre[k + 1];
            if (pw > 0 && sw > 0) return k;
        }
        return -1;
    }

    // Code points a..b-1 without soft hyphens.
    static String printable(int[] cps, int a, int b) {
        StringBuilder sb = new StringBuilder();
        for (int i = a; i < b; i++) {
            if (cps[i] != 0x00AD) sb.appendCodePoint(cps[i]);
        }
        return sb.toString();
    }

    static void render(Line L) {
        for (int s = 0; s < L.indent; s++) out.append(' ');
        int m = L.parts.size();
        if (align == JUSTIFY && !L.last && m >= 2 && L.used < L.room) {
            int g = m - 1;
            int free = L.room - L.used;
            int base = free / g;
            int extra = free % g;
            out.append(L.parts.get(0));
            for (int j = 0; j < g; j++) {
                boolean more = (L.lineNo % 2 == 1) ? (j < extra) : (j >= g - extra);
                int sp = 1 + base + (more ? 1 : 0);
                for (int s = 0; s < sp; s++) out.append(' ');
                out.append(L.parts.get(j + 1));
            }
        } else {
            int slack = Math.max(0, L.room - L.used);
            int pad = (align == RIGHT) ? slack : (align == CENTER ? slack / 2 : 0);
            for (int s = 0; s < pad; s++) out.append(' ');
            for (int j = 0; j < m; j++) {
                if (j > 0) out.append(' ');
                out.append(L.parts.get(j));
            }
        }
        out.append('\n');
    }

    static void flush(List<Word> para) {
        if (para.isEmpty()) return;
        Layout L = new Layout();
        L.run(para);
        for (Line ln : L.lines) render(ln);
        para.clear();
    }

    static void error(String line) {
        out.append("? ").append(line).append('\n');
    }

    // Pre-formatted line: expand tabs to multiples of 8 columns, then cut to width.
    static String preLine(String s) {
        StringBuilder ex = new StringBuilder();
        int col = 0;
        int[] cps = s.codePoints().toArray();
        for (int c : cps) {
            if (c == '\t') {
                int k = 8 - (col % 8);
                for (int t = 0; t < k; t++) ex.append(' ');
                col += k;
            } else {
                ex.appendCodePoint(c);
                col += cw(c);
            }
        }
        int[] e = ex.toString().codePoints().toArray();
        StringBuilder res = new StringBuilder();
        int cum = 0;
        for (int c : e) {
            int w = cw(c);
            if (cum + w > width) break;
            cum += w;
            res.appendCodePoint(c);
        }
        return res.toString();
    }

    static boolean isBlank(String s) {
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i);
            if (c != ' ' && c != '\t') return false;
        }
        return true;
    }

    static String[] splitWords(String s) {
        List<String> r = new ArrayList<>();
        int st = -1;
        for (int i = 0; i <= s.length(); i++) {
            char c = i < s.length() ? s.charAt(i) : ' ';
            if (c == ' ' || c == '\t') {
                if (st >= 0) {
                    r.add(s.substring(st, i));
                    st = -1;
                }
            } else if (st < 0) {
                st = i;
            }
        }
        return r.toArray(new String[0]);
    }

    static Integer parseNum(String s) {
        if (s.isEmpty() || s.length() > 9) return null;
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i);
            if (c < '0' || c > '9') return null;
        }
        return Integer.valueOf(s);
    }

    static void process(List<String> in) {
        List<Word> para = new ArrayList<>();
        boolean lastBlank = false;
        int n = in.size();
        int i = 0;
        while (i < n) {
            String line = in.get(i++);
            if (isBlank(line)) {
                flush(para);
                if (!lastBlank) out.append('\n');
                lastBlank = true;
                continue;
            }
            lastBlank = false;
            if (line.charAt(0) != '.') {
                for (String t : splitWords(line)) {
                    para.add(new Word(t.codePoints().toArray()));
                }
                continue;
            }
            flush(para);
            String[] tok = splitWords(line);
            if (tok[0].equals(".width")) {
                Integer v = (tok.length == 2) ? parseNum(tok[1]) : null;
                if (v != null && v >= 5 && v <= 200) {
                    width = v;
                } else {
                    error(line);
                }
            } else if (tok[0].equals(".indent")) {
                Integer a = (tok.length == 3) ? parseNum(tok[1]) : null;
                Integer b = (tok.length == 3) ? parseNum(tok[2]) : null;
                if (a != null && b != null) {
                    indA = a;
                    indB = b;
                } else {
                    error(line);
                }
            } else if (tok[0].equals(".align")) {
                int al = -1;
                if (tok.length == 2) {
                    switch (tok[1]) {
                        case "left": al = LEFT; break;
                        case "right": al = RIGHT; break;
                        case "center": al = CENTER; break;
                        case "justify": al = JUSTIFY; break;
                        default: al = -1; break;
                    }
                }
                if (al >= 0) {
                    align = al;
                } else {
                    error(line);
                }
            } else if (tok[0].equals(".pre") && tok.length == 1) {
                while (i < n && !in.get(i).equals(".end")) {
                    out.append(preLine(in.get(i))).append('\n');
                    i++;
                }
                if (i < n) i++; // skip ".end"
            } else if (tok[0].equals(".break") && tok.length == 1) {
                // Ends the paragraph only (already done above).
            } else {
                error(line);
            }
        }
        flush(para);
    }

    public static void main(String[] args) throws IOException {
        String text = new String(System.in.readAllBytes(), StandardCharsets.UTF_8);
        List<String> lines = new ArrayList<>();
        int start = 0;
        for (int i = 0; i < text.length(); i++) {
            if (text.charAt(i) == '\n') {
                lines.add(text.substring(start, i));
                start = i + 1;
            }
        }
        if (start < text.length()) {
            lines.add(text.substring(start));
        }
        process(lines);
        byte[] bytes = out.toString().getBytes(StandardCharsets.UTF_8);
        System.out.write(bytes, 0, bytes.length);
        System.out.flush();
    }
}
