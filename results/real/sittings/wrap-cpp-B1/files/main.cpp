// Fixed-width text layout tool.
// Reads UTF-8 from stdin, writes laid-out text to stdout.

#include <algorithm>
#include <cstdio>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

using namespace std;
using S = u32string;     // a sequence of code points
using Line = vector<S>;  // one output line as a list of pieces (words)

static int W = 40;
static int indA = 0;  // indent of the first line of a paragraph
static int indB = 0;  // indent of the other lines
static int alignMode = 0;  // 0 left, 1 right, 2 center, 3 justify
static string out;

static int cwidth(char32_t c) {
    if ((c >= 0x0300 && c <= 0x036F) || c == 0x200B || c == 0x200D ||
        (c >= 0xFE00 && c <= 0xFE0F) || c == 0x00AD)
        return 0;
    if ((c >= 0x1100 && c <= 0x115F) || (c >= 0x2E80 && c <= 0x303E) ||
        (c >= 0x3041 && c <= 0x33FF) || (c >= 0x3400 && c <= 0x4DBF) ||
        (c >= 0x4E00 && c <= 0x9FFF) || (c >= 0xAC00 && c <= 0xD7A3) ||
        (c >= 0xFF00 && c <= 0xFF60) || (c >= 0x1F300 && c <= 0x1F64F))
        return 2;
    return 1;
}

static int swidth(const S& s) {
    int t = 0;
    for (char32_t c : s) t += cwidth(c);
    return t;
}

static void putCp(string& o, char32_t c) {
    if (c < 0x80) {
        o += (char)c;
    } else if (c < 0x800) {
        o += (char)(0xC0 | (c >> 6));
        o += (char)(0x80 | (c & 0x3F));
    } else if (c < 0x10000) {
        o += (char)(0xE0 | (c >> 12));
        o += (char)(0x80 | ((c >> 6) & 0x3F));
        o += (char)(0x80 | (c & 0x3F));
    } else {
        o += (char)(0xF0 | (c >> 18));
        o += (char)(0x80 | ((c >> 12) & 0x3F));
        o += (char)(0x80 | ((c >> 6) & 0x3F));
        o += (char)(0x80 | (c & 0x3F));
    }
}

static void putS(string& o, const S& s, size_t a, size_t b) {
    for (size_t i = a; i < b; ++i) putCp(o, s[i]);
}

// Copy of s[a..b) without soft hyphens.
static S stripSH(const S& s, size_t a, size_t b) {
    S r;
    for (size_t i = a; i < b; ++i)
        if (s[i] != 0xAD) r.push_back(s[i]);
    return r;
}

static S decodeUtf8(const string& d) {
    S r;
    size_t i = 0, n = d.size();
    while (i < n) {
        unsigned char c = (unsigned char)d[i];
        int len;
        char32_t cp;
        if (c < 0x80) { cp = c; len = 1; }
        else if ((c >> 5) == 6) { cp = c & 0x1F; len = 2; }
        else if ((c >> 4) == 14) { cp = c & 0x0F; len = 3; }
        else if ((c >> 3) == 30) { cp = c & 0x07; len = 4; }
        else { r.push_back(0xFFFD); ++i; continue; }
        if (i + len > n) { r.push_back(0xFFFD); ++i; continue; }
        bool ok = true;
        for (int k = 1; k < len; ++k) {
            unsigned char e = (unsigned char)d[i + k];
            if ((e >> 6) != 2) { ok = false; break; }
            cp = (cp << 6) | (e & 0x3F);
        }
        if (!ok) { r.push_back(0xFFFD); ++i; continue; }
        r.push_back(cp);
        i += len;
    }
    return r;
}

// Splits a paragraph (list of words) into laid-out lines of pieces.
static vector<Line> layoutParagraph(const vector<S>& words) {
    vector<Line> lines;
    Line cur;
    long long used = 0;  // width of the text on the current line
    auto indentOf = [&](size_t idx) { return idx == 0 ? indA : indB; };
    auto emit = [&]() {
        lines.push_back(std::move(cur));
        cur.clear();
        used = 0;
    };

    for (const S& buf : words) {
        size_t n = buf.size();
        // suf[i] = width of buf[i..n)
        vector<int> suf(n + 1, 0);
        for (size_t i = n; i-- > 0;) suf[i] = suf[i + 1] + cwidth(buf[i]);
        // index of the last character with nonzero width (-1 if none)
        long long lastNZ = -1;
        for (size_t i = 0; i < n; ++i)
            if (cwidth(buf[i]) > 0) lastNZ = (long long)i;

        size_t off = 0;  // start of the pending part of the word
        while (off < n) {
            int room = W - indentOf(lines.size());
            long long ww = suf[off];
            long long need = cur.empty() ? ww : used + 1 + ww;
            if (need <= room) {
                used = need;
                cur.push_back(stripSH(buf, off, n));
                off = n;
                break;
            }

            // Rule 1: split at the last soft hyphen that works.
            long long avail = room - (cur.empty() ? 0 : used + 1);
            long long best = -1;
            long long pw = 0;  // width of buf[off..p)
            for (size_t p = off; p < n; ++p) {
                if ((long long)p >= lastNZ) break;  // rest would have no width
                if (pw + 1 > avail) break;          // prefix too wide
                if (buf[p] == 0xAD && pw > 0) best = (long long)p;
                pw += cwidth(buf[p]);
            }
            if (best >= 0) {
                S piece = stripSH(buf, off, (size_t)best);
                piece.push_back(U'-');
                cur.push_back(piece);
                emit();
                off = (size_t)best + 1;
                continue;
            }

            // Rule 2: move the word to the next line.
            if (!cur.empty()) {
                emit();
                continue;
            }

            // Rule 3: the word alone is too wide; take what fits.
            size_t k = off;
            int cum = 0;
            while (k < n) {
                int w = cwidth(buf[k]);
                if (cum + w > room) break;
                cum += w;
                ++k;
            }
            if (k == off) ++k;
            while (k < n && cwidth(buf[k]) == 0) ++k;
            cur.push_back(stripSH(buf, off, k));
            emit();
            off = k;
        }
    }
    if (!cur.empty()) emit();
    return lines;
}

static void formatParagraph(const vector<Line>& lines) {
    size_t n = lines.size();
    for (size_t i = 0; i < n; ++i) {
        const Line& pieces = lines[i];
        int ind = (i == 0) ? indA : indB;
        long long room = W - ind;
        long long tw = 0;
        for (const S& p : pieces) tw += swidth(p);
        if (!pieces.empty()) tw += (long long)pieces.size() - 1;
        long long freeCols = max(0LL, room - tw);

        string line;
        auto addSpaces = [&](long long k) {
            if (k > 0) line.append((size_t)k, ' ');
        };

        if (alignMode == 1) {
            addSpaces(ind + freeCols);
        } else if (alignMode == 2) {
            addSpaces(ind + freeCols / 2);
        } else {
            addSpaces(ind);
        }

        bool spread = alignMode == 3 && i + 1 < n && pieces.size() >= 2 && freeCols > 0;
        if (spread) {
            size_t g = pieces.size() - 1;
            long long base = freeCols / (long long)g;
            long long extra = freeCols % (long long)g;
            for (size_t j = 0; j < pieces.size(); ++j) {
                putS(line, pieces[j], 0, pieces[j].size());
                if (j < g) {
                    long long add = base;
                    bool plus;
                    if (i % 2 == 0)
                        plus = (long long)j < extra;                 // from the left
                    else
                        plus = (long long)j >= (long long)g - extra;  // from the right
                    if (plus) ++add;
                    addSpaces(1 + add);
                }
            }
        } else {
            for (size_t j = 0; j < pieces.size(); ++j) {
                putS(line, pieces[j], 0, pieces[j].size());
                if (j + 1 < pieces.size()) addSpaces(1);
            }
        }
        out += line;
        out += '\n';
    }
}

static void flushParagraph(vector<S>& words) {
    if (words.empty()) return;
    vector<Line> lines = layoutParagraph(words);
    formatParagraph(lines);
    words.clear();
}

// Prints one line of a .pre block.
static void printPreLine(const S& line) {
    S ex;
    long long col = 0;
    for (char32_t c : line) {
        if (c == 0xAD) continue;  // soft hyphens are never printed
        if (c == U'\t') {
            int s = 8 - (int)(col % 8);
            ex.append((size_t)s, U' ');
            col += s;
        } else {
            ex.push_back(c);
            col += cwidth(c);
        }
    }
    int cum = 0;
    size_t k = 0;
    while (k < ex.size()) {
        int w = cwidth(ex[k]);
        if (cum + w > W) break;
        cum += w;
        ++k;
    }
    // Zero-width characters right after the last kept one are kept too; they
    // already fit above whenever they directly follow a kept character.
    putS(out, ex, 0, k);
    out += '\n';
}

static vector<S> splitWs(const S& s) {
    vector<S> r;
    S cur;
    for (char32_t c : s) {
        if (c == U' ' || c == U'\t') {
            if (!cur.empty()) { r.push_back(cur); cur.clear(); }
        } else {
            cur.push_back(c);
        }
    }
    if (!cur.empty()) r.push_back(cur);
    return r;
}

static bool parseInt(const S& s, int& v) {
    if (s.empty()) return false;
    size_t i = 0;
    bool neg = false;
    if (s[0] == U'-') { neg = true; i = 1; }
    if (i >= s.size()) return false;
    long long r = 0;
    for (; i < s.size(); ++i) {
        if (s[i] < U'0' || s[i] > U'9') return false;
        r = r * 10 + (s[i] - U'0');
        if (r > 1000000000LL) return false;
    }
    v = (int)(neg ? -r : r);
    return true;
}

int main() {
    ios::sync_with_stdio(false);
    string data((istreambuf_iterator<char>(cin)), istreambuf_iterator<char>());
    S all = decodeUtf8(data);

    vector<S> lines;
    {
        S cur;
        for (char32_t c : all) {
            if (c == U'\n') {
                lines.push_back(std::move(cur));
                cur.clear();
            } else {
                cur.push_back(c);
            }
        }
        if (!cur.empty()) lines.push_back(std::move(cur));
    }

    vector<S> words;
    bool inPre = false;
    bool prevBlank = false;

    for (const S& line : lines) {
        if (inPre) {
            if (line == S(U".end")) {
                inPre = false;
                prevBlank = false;
                continue;
            }
            printPreLine(line);
            continue;
        }

        bool blank = true;
        for (char32_t c : line) {
            if (c != U' ' && c != U'\t') { blank = false; break; }
        }
        if (blank) {
            flushParagraph(words);
            if (!prevBlank) out += '\n';
            prevBlank = true;
            continue;
        }
        prevBlank = false;

        if (line[0] == U'.') {
            flushParagraph(words);
            vector<S> tok = splitWs(line);
            bool handled = true;
            int v1 = 0, v2 = 0;
            if (tok.size() == 2 && tok[0] == S(U".width") && parseInt(tok[1], v1)) {
                W = v1;
            } else if (tok.size() == 3 && tok[0] == S(U".indent") &&
                       parseInt(tok[1], v1) && parseInt(tok[2], v2)) {
                indA = v1;
                indB = v2;
            } else if (tok.size() == 2 && tok[0] == S(U".align")) {
                if (tok[1] == S(U"left")) alignMode = 0;
                else if (tok[1] == S(U"right")) alignMode = 1;
                else if (tok[1] == S(U"center")) alignMode = 2;
                else if (tok[1] == S(U"justify")) alignMode = 3;
                else handled = false;
            } else if (tok.size() == 1 && tok[0] == S(U".pre")) {
                inPre = true;
            } else if (tok.size() == 1 && tok[0] == S(U".break")) {
                // paragraph already ended
            } else {
                handled = false;
            }
            if (!handled) {
                out += "? ";
                putS(out, line, 0, line.size());
                out += '\n';
            }
            continue;
        }

        for (S& w : splitWs(line)) words.push_back(std::move(w));
    }
    flushParagraph(words);

    fwrite(out.data(), 1, out.size(), stdout);
    return 0;
}
