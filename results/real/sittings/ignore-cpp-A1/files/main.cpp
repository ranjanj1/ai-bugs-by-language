// Decides which paths an ignore-pattern list leaves out.
// Reads N, then N pattern lines, then path lines until EOF.
// For each path prints "I n" (ignored) or "K n" (kept), n = deciding pattern line (0 = none).

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {

using u32 = std::uint32_t;
using CP = std::vector<u32>;  // a string as code points
using std::size_t;
using std::string;
using std::vector;

constexpr size_t NONE = static_cast<size_t>(-1);

// Token kinds of a compiled glob part.
constexpr std::uint8_t K_LIT = 0, K_ANY = 1, K_STAR = 2, K_CLS = 3;

struct Tok {
    std::uint8_t kind = K_LIT;
    u32 ch = 0;                                  // for K_LIT
    bool neg = false;                            // for K_CLS
    vector<std::pair<u32, u32>> ranges;          // for K_CLS (inclusive)
};

struct Pat {
    int num = 0;
    bool valid = false;        // false: no effect, or matches nothing
    bool neg = false;
    bool folderOnly = false;
    bool anchored = false;
    bool hasGlob = false;      // anchored pattern containing a "**" part
    size_t nonGlob = 0;        // number of parts that are not "**"
    vector<vector<Tok>> parts; // one entry for unanchored patterns
    vector<char> isGlobstar;   // per part: exactly "**" in an anchored pattern
};

struct Res {
    bool ignored = false;
    int num = 0;
};

// Decodes UTF-8 into code points; invalid bytes are taken as their own value.
CP decodeUtf8(const string& s) {
    CP out;
    out.reserve(s.size());
    size_t i = 0;
    const size_t n = s.size();
    while (i < n) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        u32 cp = 0;
        size_t len = 0;
        if (c < 0x80) {
            cp = c;
            len = 1;
        } else if ((c >> 5) == 0x6 && c >= 0xC2) {
            cp = c & 0x1F;
            len = 2;
        } else if ((c >> 4) == 0xE) {
            cp = c & 0x0F;
            len = 3;
        } else if ((c >> 3) == 0x1E && c <= 0xF4) {
            cp = c & 0x07;
            len = 4;
        } else {
            out.push_back(c);
            i += 1;
            continue;
        }
        if (i + len > n) {
            out.push_back(c);
            i += 1;
            continue;
        }
        bool ok = true;
        for (size_t k = 1; k < len; ++k) {
            const unsigned char cc = static_cast<unsigned char>(s[i + k]);
            if ((cc >> 6) != 0x2) {
                ok = false;
                break;
            }
            cp = (cp << 6) | (cc & 0x3F);
        }
        if (!ok) {
            out.push_back(c);
            i += 1;
            continue;
        }
        out.push_back(cp);
        i += len;
    }
    return out;
}

void stripCR(string& s) {
    if (!s.empty() && s.back() == '\r') s.pop_back();
}

// Parses a bracket expression whose '[' is at c[i].
// On success sets next to the index after the closing ']' and returns true.
// Returns false if the bracket is never closed (or ends with an unused backslash).
bool parseClass(const CP& c, size_t i, Tok& t, size_t& next) {
    const size_t n = c.size();
    size_t pos = i + 1;
    t.kind = K_CLS;
    if (pos < n && (c[pos] == '!' || c[pos] == '^')) {
        t.neg = true;
        ++pos;
    }
    bool first = true;
    for (;;) {
        if (pos >= n) return false;
        if (c[pos] == ']' && !first) {
            next = pos + 1;
            return true;
        }
        first = false;
        u32 lo;
        if (c[pos] == '\\') {
            if (pos + 1 >= n) return false;
            lo = c[pos + 1];
            pos += 2;
        } else {
            lo = c[pos];
            pos += 1;
        }
        // A '-' is a range operator only if it is neither first nor last in the list.
        if (pos + 1 < n && c[pos] == '-' && c[pos + 1] != ']') {
            pos += 1;  // skip '-'
            u32 hi;
            if (c[pos] == '\\') {
                if (pos + 1 >= n) return false;
                hi = c[pos + 1];
                pos += 2;
            } else {
                hi = c[pos];
                pos += 1;
            }
            if (lo <= hi) t.ranges.emplace_back(lo, hi);
        } else {
            t.ranges.emplace_back(lo, lo);
        }
    }
}

// Compiles one path part of a pattern into tokens. Returns false if it is invalid.
bool compilePart(const CP& c, vector<Tok>& out) {
    const size_t n = c.size();
    size_t i = 0;
    while (i < n) {
        const u32 ch = c[i];
        Tok t;
        if (ch == '\\') {
            if (i + 1 >= n) return false;  // unused trailing backslash
            t.kind = K_LIT;
            t.ch = c[i + 1];
            out.push_back(std::move(t));
            i += 2;
        } else if (ch == '*') {
            if (out.empty() || out.back().kind != K_STAR) {
                t.kind = K_STAR;
                out.push_back(std::move(t));
            }
            i += 1;
        } else if (ch == '?') {
            t.kind = K_ANY;
            out.push_back(std::move(t));
            i += 1;
        } else if (ch == '[') {
            size_t next = 0;
            if (!parseClass(c, i, t, next)) return false;
            out.push_back(std::move(t));
            i = next;
        } else {
            t.kind = K_LIT;
            t.ch = ch;
            out.push_back(std::move(t));
            i += 1;
        }
    }
    return true;
}

bool matchOne(const Tok& t, u32 c) {
    if (t.kind == K_LIT) return c == t.ch;
    if (t.kind == K_ANY) return true;
    if (t.kind == K_CLS) {
        bool in = false;
        for (const auto& r : t.ranges) {
            if (c >= r.first && c <= r.second) {
                in = true;
                break;
            }
        }
        return in != t.neg;
    }
    return false;  // K_STAR is handled by the caller
}

// Glob match of one compiled part against one path part (whole text).
bool globMatch(const vector<Tok>& p, const CP& t) {
    const size_t P = p.size();
    const size_t T = t.size();
    size_t pi = 0, ti = 0;
    size_t starP = NONE, starT = 0;
    while (ti < T) {
        if (pi < P && p[pi].kind == K_STAR) {
            starP = pi;
            starT = ti;
            pi += 1;
        } else if (pi < P && matchOne(p[pi], t[ti])) {
            pi += 1;
            ti += 1;
        } else if (starP != NONE) {
            pi = starP + 1;
            starT += 1;
            ti = starT;
        } else {
            return false;
        }
    }
    while (pi < P && p[pi].kind == K_STAR) pi += 1;
    return pi == P;
}

// Parses one pattern line (raw text, without line break). Numbered from 1.
Pat parsePattern(const string& raw, int num) {
    Pat p;
    p.num = num;
    CP s = decodeUtf8(raw);

    // Drop trailing spaces, except a space with a backslash right before it.
    while (!s.empty() && s.back() == ' ' && !(s.size() >= 2 && s[s.size() - 2] == '\\')) {
        s.pop_back();
    }
    if (s.empty() || s[0] == '#') return p;  // no effect / comment

    if (s[0] == '!') {
        p.neg = true;
        s.erase(s.begin());
    }
    if (!s.empty() && s.back() == '/') {
        p.folderOnly = true;
        s.pop_back();
    }
    if (s.empty()) return p;  // no effect

    if (std::find(s.begin(), s.end(), u32('/')) != s.end()) {
        p.anchored = true;
        if (s[0] == '/') s.erase(s.begin());
    }
    if (s.empty()) return p;

    vector<CP> segs(1);
    for (u32 ch : s) {
        if (ch == '/') segs.emplace_back();
        else segs.back().push_back(ch);
    }

    for (const CP& seg : segs) {
        vector<Tok> toks;
        if (!compilePart(seg, toks)) return p;  // invalid: matches nothing
        const bool gs = p.anchored && seg.size() == 2 && seg[0] == '*' && seg[1] == '*';
        if (gs) p.hasGlob = true;
        else p.nonGlob += 1;
        p.parts.push_back(std::move(toks));
        p.isGlobstar.push_back(gs ? 1 : 0);
    }
    p.valid = true;
    return p;
}

// Does the pattern match the path formed by the first k parts of S (folder flag isFolder)?
bool patMatches(const Pat& p, const vector<CP>& S, size_t k, bool isFolder) {
    if (!p.valid) return false;
    if (p.folderOnly && !isFolder) return false;
    if (!p.anchored) {
        return k > 0 && globMatch(p.parts[0], S[k - 1]);
    }
    const size_t m = p.parts.size();
    if (!p.hasGlob) {
        if (k != m) return false;
        for (size_t j = 0; j < m; ++j) {
            if (!globMatch(p.parts[j], S[j])) return false;
        }
        return true;
    }
    if (k < p.nonGlob) return false;

    // dp over (pattern part i, path part j): does parts[i..] match S[j..k) entirely?
    vector<char> nxt(k + 1, 0), cur(k + 1, 0);
    for (size_t j = 0; j <= k; ++j) nxt[j] = (j == k) ? 1 : 0;
    for (size_t ii = m; ii-- > 0;) {
        if (p.isGlobstar[ii]) {
            if (ii == m - 1) {
                // Last part: one or more whole parts.
                for (size_t j = 0; j <= k; ++j) cur[j] = (j < k) ? 1 : 0;
            } else {
                // Zero or more whole parts.
                cur[k] = nxt[k];
                for (size_t j = k; j-- > 0;) cur[j] = nxt[j] || cur[j + 1];
            }
        } else {
            cur[k] = 0;
            for (size_t j = k; j-- > 0;) {
                cur[j] = (nxt[j + 1] && globMatch(p.parts[ii], S[j])) ? 1 : 0;
            }
        }
        std::swap(cur, nxt);
    }
    return nxt[0] != 0;
}

// The last pattern that matches decides: normal -> ignored, negated -> kept. None -> kept, 0.
Res decide(const vector<Pat>& pats, const vector<CP>& S, size_t k, bool isFolder) {
    for (size_t idx = pats.size(); idx-- > 0;) {
        const Pat& p = pats[idx];
        if (patMatches(p, S, k, isFolder)) {
            Res r;
            r.ignored = !p.neg;
            r.num = p.num;
            return r;
        }
    }
    return Res{};
}

}  // namespace

int main() {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);

    string line;
    if (!std::getline(std::cin, line)) return 0;
    long long n = 0;
    {
        size_t i = 0;
        while (i < line.size() && !(line[i] >= '0' && line[i] <= '9')) ++i;
        while (i < line.size() && line[i] >= '0' && line[i] <= '9') {
            n = n * 10 + (line[i] - '0');
            ++i;
        }
    }

    vector<Pat> pats;
    pats.reserve(static_cast<size_t>(n));
    for (long long i = 1; i <= n; ++i) {
        string pl;
        if (!std::getline(std::cin, pl)) pl.clear();
        stripCR(pl);
        pats.push_back(parsePattern(pl, static_cast<int>(i)));
    }

    string out;
    unordered_map<string, Res> memo;  // decisions of folder prefixes, keyed by "a/b/"
    string pathLine;
    while (std::getline(std::cin, pathLine)) {
        stripCR(pathLine);
        if (pathLine.empty()) continue;

        const bool isFolder = pathLine.back() == '/';
        const string base = isFolder ? pathLine.substr(0, pathLine.size() - 1) : pathLine;

        vector<CP> S;
        vector<size_t> ends;  // ends[i]: index in base where part i ends
        size_t st = 0;
        for (size_t i = 0; i <= base.size(); ++i) {
            if (i == base.size() || base[i] == '/') {
                S.push_back(decodeUtf8(base.substr(st, i - st)));
                ends.push_back(i);
                st = i + 1;
            }
        }

        Res result;
        bool decided = false;
        const size_t L = S.size();
        // Containing folders, outermost first; the first ignored one decides.
        for (size_t len = 1; len < L; ++len) {
            string key = base.substr(0, ends[len - 1]);
            key.push_back('/');
            Res r;
            auto it = memo.find(key);
            if (it != memo.end()) {
                r = it->second;
            } else {
                r = decide(pats, S, len, true);
                memo.emplace(std::move(key), r);
            }
            if (r.ignored) {
                result = r;
                decided = true;
                break;
            }
        }
        if (!decided) {
            result = decide(pats, S, L, isFolder);
        }

        out += result.ignored ? "I " : "K ";
        out += std::to_string(result.num);
        out += '\n';
    }

    std::cout << out;
    return 0;
}
