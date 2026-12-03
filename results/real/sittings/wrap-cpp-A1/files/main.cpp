// Text layout for a fixed-width terminal.
// Build: clang++ -std=c++23 -O2 -o main main.cpp
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

namespace {

enum Align { kLeft, kRight, kCenter, kJustify };

const uint32_t kSoftHyphen = 0x00AD;
const uint32_t kRawByteBase = 0x110000;  // invalid UTF-8 bytes are kept as raw bytes

int gWidth = 40;
int gIndentFirst = 0;
int gIndentRest = 0;
Align gAlign = kLeft;
bool gInPre = false;
bool gPrevBlank = false;
std::string gOut;

// Current paragraph: characters of all its words (no spaces/tabs) and word ranges [start, end).
std::vector<uint32_t> gPara;
std::vector<std::pair<int, int>> gWords;

struct Seg {
    int start;
    int end;
    bool hyphen;  // a '-' is printed after the characters
};

struct Line {
    std::vector<Seg> segs;
    int textWidth = 0;  // width of the segments plus one space between segments
};

int charWidth(uint32_t c) {
    if (c == 0x00AD) return 0;
    if ((c >= 0x0300 && c <= 0x036F) || c == 0x200B || c == 0x200D || (c >= 0xFE00 && c <= 0xFE0F)) return 0;
    if ((c >= 0x1100 && c <= 0x115F) || (c >= 0x2E80 && c <= 0x303E) || (c >= 0x3041 && c <= 0x33FF) ||
        (c >= 0x3400 && c <= 0x4DBF) || (c >= 0x4E00 && c <= 0x9FFF) || (c >= 0xAC00 && c <= 0xD7A3) ||
        (c >= 0xFF00 && c <= 0xFF60) || (c >= 0x1F300 && c <= 0x1F64F))
        return 2;
    return 1;
}

std::vector<uint32_t> decodeUtf8(const std::string& s) {
    std::vector<uint32_t> r;
    r.reserve(s.size());
    const size_t n = s.size();
    size_t i = 0;
    while (i < n) {
        const unsigned char b = static_cast<unsigned char>(s[i]);
        if (b < 0x80) {
            r.push_back(b);
            i++;
            continue;
        }
        uint32_t cp = 0;
        size_t len = 0;
        if (b >= 0xC2 && b <= 0xDF) {
            cp = b & 0x1F;
            len = 2;
        } else if (b >= 0xE0 && b <= 0xEF) {
            cp = b & 0x0F;
            len = 3;
        } else if (b >= 0xF0 && b <= 0xF4) {
            cp = b & 0x07;
            len = 4;
        } else {
            r.push_back(kRawByteBase + b);
            i++;
            continue;
        }
        bool ok = i + len <= n;
        for (size_t k = 1; ok && k < len; k++) {
            const unsigned char cb = static_cast<unsigned char>(s[i + k]);
            if ((cb & 0xC0) != 0x80) {
                ok = false;
            } else {
                cp = (cp << 6) | (cb & 0x3F);
            }
        }
        if (!ok) {
            r.push_back(kRawByteBase + b);
            i++;
            continue;
        }
        r.push_back(cp);
        i += len;
    }
    return r;
}

void appendUtf8(std::string& o, uint32_t cp) {
    if (cp >= kRawByteBase) {
        o += static_cast<char>(cp - kRawByteBase);
    } else if (cp < 0x80) {
        o += static_cast<char>(cp);
    } else if (cp < 0x800) {
        o += static_cast<char>(0xC0 | (cp >> 6));
        o += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        o += static_cast<char>(0xE0 | (cp >> 12));
        o += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        o += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        o += static_cast<char>(0xF0 | (cp >> 18));
        o += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        o += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        o += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

bool isBlank(const std::string& s) {
    for (char c : s) {
        if (c != ' ' && c != '\t') return false;
    }
    return true;
}

std::vector<std::string> splitFields(const std::string& s) {
    std::vector<std::string> f;
    std::string cur;
    for (char c : s) {
        if (c == ' ' || c == '\t') {
            if (!cur.empty()) {
                f.push_back(cur);
                cur.clear();
            }
        } else {
            cur += c;
        }
    }
    if (!cur.empty()) f.push_back(cur);
    return f;
}

bool parseInt(const std::string& s, long long& v) {
    if (s.empty() || s.size() > 9) return false;
    v = 0;
    for (char c : s) {
        if (c < '0' || c > '9') return false;
        v = v * 10 + (c - '0');
    }
    return true;
}

// Adds the words of a paragraph line to the current paragraph.
void addTextLine(const std::string& line) {
    bool open = false;
    int start = 0;
    for (uint32_t c : decodeUtf8(line)) {
        if (c == ' ' || c == '\t') {
            if (open) {
                gWords.emplace_back(start, static_cast<int>(gPara.size()));
                open = false;
            }
        } else {
            if (!open) {
                start = static_cast<int>(gPara.size());
                open = true;
            }
            gPara.push_back(c);
        }
    }
    if (open) gWords.emplace_back(start, static_cast<int>(gPara.size()));
}

int indentOf(int lineIndex) {
    return lineIndex == 0 ? gIndentFirst : gIndentRest;
}

// Breaks the current paragraph into lines and appends them to gOut.
void layoutParagraph() {
    const int N = static_cast<int>(gPara.size());
    std::vector<int> P(N + 1, 0);        // prefix sums of widths
    std::vector<int> cw(N, 0);           // width of each character
    std::vector<int> prevSoft(N, -1);    // last soft hyphen at or before i
    std::vector<int> prevPos(N, -1);     // last positive-width character at or before i
    std::vector<int> nextPos(N + 1, N);  // first positive-width character at or after i
    for (int i = 0; i < N; i++) {
        cw[i] = charWidth(gPara[i]);
        P[i + 1] = P[i] + cw[i];
        prevSoft[i] = gPara[i] == kSoftHyphen ? i : (i > 0 ? prevSoft[i - 1] : -1);
        prevPos[i] = cw[i] > 0 ? i : (i > 0 ? prevPos[i - 1] : -1);
    }
    for (int i = N - 1; i >= 0; i--) nextPos[i] = cw[i] > 0 ? i : nextPos[i + 1];

    std::vector<Line> lines;
    Line cur;
    int lineIndex = 0;

    auto closeLine = [&]() {
        lines.push_back(std::move(cur));
        cur = Line();
        lineIndex++;
    };
    auto addSeg = [&](int s, int e, bool hyphen, int w) {
        if (!cur.segs.empty()) cur.textWidth += 1;
        cur.textWidth += w;
        cur.segs.push_back(Seg{s, e, hyphen});
    };

    size_t wi = 0;
    int pos = gWords[0].first;
    int wend = gWords[0].second;
    auto advanceWord = [&]() {
        wi++;
        if (wi < gWords.size()) {
            pos = gWords[wi].first;
            wend = gWords[wi].second;
        }
    };

    while (wi < gWords.size()) {
        const int room = gWidth - indentOf(lineIndex);
        const int ww = P[wend] - P[pos];
        const int need = cur.segs.empty() ? ww : cur.textWidth + 1 + ww;
        if (need <= room) {
            addSeg(pos, wend, false, ww);
            advanceWord();
            continue;
        }

        // Rule 1: split at the last soft hyphen that works.
        const int used1 = cur.segs.empty() ? 0 : cur.textWidth + 1;
        const int allow = room - used1 - 1;  // max width of the part before the hyphen
        if (allow >= 0) {
            const int firstPos = nextPos[pos];
            const int lastPos = prevPos[wend - 1];
            if (firstPos < wend && lastPos >= pos) {
                // k: largest index whose prefix width from pos is <= allow.
                const int k = static_cast<int>(std::upper_bound(P.begin(), P.end(), P[pos] + allow) - P.begin()) - 1;
                // Part before must have width > 0 (h > firstPos); part after must have width > 0 (h < lastPos).
                int upper = std::min(lastPos - 1, k);
                upper = std::min(upper, wend - 1);
                if (upper > firstPos) {
                    const int h = prevSoft[upper];
                    if (h > firstPos) {
                        addSeg(pos, h, true, P[h] - P[pos] + 1);
                        closeLine();
                        pos = h + 1;
                        continue;
                    }
                }
            }
        }

        // Rule 2: the line has words; end it and retry the word on the next line.
        if (!cur.segs.empty()) {
            closeLine();
            continue;
        }

        // Rule 3: the word alone is too wide; take characters that fit (at least one).
        int q = pos;
        int used = 0;
        while (q < wend) {
            const int c = cw[q];
            if (q == pos) {
                used += c;
                q++;
            } else if (c == 0) {
                q++;
            } else if (used + c <= room) {
                used += c;
                q++;
            } else {
                break;
            }
        }
        addSeg(pos, q, false, used);
        closeLine();
        if (q >= wend) {
            advanceWord();
        } else {
            pos = q;
        }
    }
    if (!cur.segs.empty()) closeLine();

    // Output.
    const int nl = static_cast<int>(lines.size());
    for (int li = 0; li < nl; li++) {
        const Line& L = lines[li];
        const int indent = indentOf(li);
        const int room = gWidth - indent;
        const int freeCols = std::max(0, room - L.textWidth);
        const int nseg = static_cast<int>(L.segs.size());
        const bool isLast = li == nl - 1;

        int before = 0;
        bool spread = false;
        const int gaps = nseg - 1;
        int base = 0;
        int extra = 0;
        switch (gAlign) {
            case kLeft:
                break;
            case kRight:
                before = freeCols;
                break;
            case kCenter:
                before = freeCols / 2;
                break;
            case kJustify:
                if (!isLast && nseg >= 2) {
                    spread = true;
                    base = freeCols / gaps;
                    extra = freeCols % gaps;
                }
                break;
        }

        gOut.append(static_cast<size_t>(indent), ' ');
        gOut.append(static_cast<size_t>(before), ' ');
        for (int i = 0; i < nseg; i++) {
            const Seg& sg = L.segs[i];
            for (int j = sg.start; j < sg.end; j++) {
                if (gPara[j] != kSoftHyphen) appendUtf8(gOut, gPara[j]);
            }
            if (sg.hyphen) gOut += '-';
            if (i + 1 < nseg) {
                int sp = 1;
                if (spread) {
                    sp += base;
                    const bool fromLeft = (li % 2 == 0);
                    if (fromLeft ? (i < extra) : (i >= gaps - extra)) sp++;
                }
                gOut.append(static_cast<size_t>(sp), ' ');
            }
        }
        gOut += '\n';
    }
}

void flushParagraph() {
    if (gWords.empty()) return;
    layoutParagraph();
    gPara.clear();
    gWords.clear();
}

// Prints a line of a .pre block: tabs expanded, cut to the width, soft hyphens not printed.
void emitPreLine(const std::string& line) {
    std::vector<uint32_t> expanded;
    int col = 0;
    for (uint32_t c : decodeUtf8(line)) {
        if (c == '\t') {
            const int n = 8 - col % 8;
            for (int k = 0; k < n; k++) expanded.push_back(' ');
            col += n;
        } else {
            expanded.push_back(c);
            col += charWidth(c);
        }
    }
    int used = 0;
    size_t keep = 0;
    for (; keep < expanded.size(); keep++) {
        const int w = charWidth(expanded[keep]);
        if (used + w > gWidth) break;
        used += w;
    }
    for (size_t i = 0; i < keep; i++) {
        if (expanded[i] != kSoftHyphen) appendUtf8(gOut, expanded[i]);
    }
    gOut += '\n';
}

// Handles a line starting with '.' outside a .pre block. The paragraph is already flushed.
void handleCommand(const std::string& line) {
    const std::vector<std::string> f = splitFields(line);
    const std::string& cmd = f[0];
    long long a = 0;
    long long b = 0;
    bool ok = false;
    if (cmd == ".width" && f.size() == 2 && parseInt(f[1], a) && a >= 5 && a <= 200) {
        gWidth = static_cast<int>(a);
        ok = true;
    } else if (cmd == ".indent" && f.size() == 3 && parseInt(f[1], a) && parseInt(f[2], b)) {
        gIndentFirst = static_cast<int>(a);
        gIndentRest = static_cast<int>(b);
        ok = true;
    } else if (cmd == ".align" && f.size() == 2) {
        if (f[1] == "left") {
            gAlign = kLeft;
            ok = true;
        } else if (f[1] == "right") {
            gAlign = kRight;
            ok = true;
        } else if (f[1] == "center") {
            gAlign = kCenter;
            ok = true;
        } else if (f[1] == "justify") {
            gAlign = kJustify;
            ok = true;
        }
    } else if (cmd == ".pre" && f.size() == 1) {
        gInPre = true;
        ok = true;
    } else if (cmd == ".break" && f.size() == 1) {
        ok = true;
    }
    if (!ok) {
        gOut += "? ";
        gOut += line;
        gOut += '\n';
    }
}

void processLine(const std::string& line) {
    if (gInPre) {
        if (line == ".end") {
            gInPre = false;
            gPrevBlank = false;
        } else {
            emitPreLine(line);
        }
        return;
    }
    if (isBlank(line)) {
        flushParagraph();
        if (!gPrevBlank) gOut += '\n';
        gPrevBlank = true;
        return;
    }
    if (line[0] == '.') {
        flushParagraph();
        gPrevBlank = false;
        handleCommand(line);
        return;
    }
    gPrevBlank = false;
    addTextLine(line);
}

}  // namespace

int main() {
    std::string input;
    char buf[1 << 16];
    size_t got = 0;
    while ((got = std::fread(buf, 1, sizeof buf, stdin)) > 0) {
        input.append(buf, got);
    }

    size_t p = 0;
    while (p < input.size()) {
        const size_t nl = input.find('\n', p);
        std::string line;
        if (nl == std::string::npos) {
            line = input.substr(p);
            p = input.size();
        } else {
            line = input.substr(p, nl - p);
            p = nl + 1;
        }
        processLine(line);
    }
    flushParagraph();

    std::fwrite(gOut.data(), 1, gOut.size(), stdout);
    return 0;
}
