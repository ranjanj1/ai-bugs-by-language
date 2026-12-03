#include <cstddef>
#include <cstdint>
#include <iostream>
#include <iterator>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace {

using std::string;
using std::u32string;
using std::vector;

// Decode UTF-8 into code points. Invalid bytes map to U+DC80..U+DCFF so they never crash.
u32string decodeUtf8(const string& s) {
    u32string out;
    out.reserve(s.size());
    size_t i = 0;
    const size_t n = s.size();
    while (i < n) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        if (c < 0x80) {
            out.push_back(static_cast<char32_t>(c));
            ++i;
            continue;
        }
        size_t len = 0;
        char32_t cp = 0;
        if ((c & 0xE0) == 0xC0) { len = 2; cp = c & 0x1F; }
        else if ((c & 0xF0) == 0xE0) { len = 3; cp = c & 0x0F; }
        else if ((c & 0xF8) == 0xF0) { len = 4; cp = c & 0x07; }
        bool ok = len > 0 && i + len <= n;
        if (ok) {
            for (size_t k = 1; k < len; ++k) {
                unsigned char cc = static_cast<unsigned char>(s[i + k]);
                if ((cc & 0xC0) != 0x80) { ok = false; break; }
                cp = (cp << 6) | (cc & 0x3F);
            }
        }
        if (ok) {
            out.push_back(cp);
            i += len;
        } else {
            out.push_back(static_cast<char32_t>(0xDC00 + c));
            ++i;
        }
    }
    return out;
}

enum class TK : std::uint8_t { Lit, Any, Star, Set };

struct Tok {
    TK t = TK::Lit;
    char32_t c = 0;
    bool neg = false;
    vector<std::pair<char32_t, char32_t>> ranges;
};

struct Seg {
    bool globstar = false;
    vector<Tok> toks;
};

struct Pat {
    bool valid = false;
    bool neg = false;
    bool folderOnly = false;
    bool anchored = false;
    bool hasGlobstar = false;
    vector<Seg> segs;
};

struct Decision {
    size_t pat = 0;      // 1-based pattern line number, 0 if none matched
    bool ignored = false;
};

struct Node {
    std::map<u32string, size_t> ch;
    bool done = false;
    Decision dec;
};

Tok makeTok(TK t, char32_t c = 0) {
    Tok k;
    k.t = t;
    k.c = c;
    return k;
}

// Turns one segment of a pattern into tokens. Returns false if it matches nothing
// (unused trailing backslash or unclosed bracket).
bool tokenize(const u32string& s, vector<Tok>& out) {
    const size_t n = s.size();
    size_t i = 0;
    while (i < n) {
        char32_t c = s[i];
        if (c == U'\\') {
            if (i + 1 >= n) return false;
            out.push_back(makeTok(TK::Lit, s[i + 1]));
            i += 2;
        } else if (c == U'*') {
            if (out.empty() || out.back().t != TK::Star) out.push_back(makeTok(TK::Star));
            ++i;
        } else if (c == U'?') {
            out.push_back(makeTok(TK::Any));
            ++i;
        } else if (c == U'[') {
            size_t j = i + 1;
            Tok t = makeTok(TK::Set);
            if (j < n && (s[j] == U'!' || s[j] == U'^')) {
                t.neg = true;
                ++j;
            }
            bool first = true;
            bool closed = false;
            while (j < n) {
                if (s[j] == U']' && !first) {
                    ++j;
                    closed = true;
                    break;
                }
                first = false;
                char32_t lo;
                if (s[j] == U'\\') {
                    if (j + 1 >= n) return false;
                    lo = s[j + 1];
                    j += 2;
                } else {
                    lo = s[j];
                    ++j;
                }
                if (j + 1 < n && s[j] == U'-' && s[j + 1] != U']') {
                    ++j;  // skip '-'
                    char32_t hi;
                    if (s[j] == U'\\') {
                        if (j + 1 >= n) return false;
                        hi = s[j + 1];
                        j += 2;
                    } else {
                        hi = s[j];
                        ++j;
                    }
                    t.ranges.emplace_back(lo, hi);  // backwards range stays empty
                } else {
                    t.ranges.emplace_back(lo, lo);
                }
            }
            if (!closed) return false;
            out.push_back(std::move(t));
            i = j;
        } else {
            out.push_back(makeTok(TK::Lit, c));
            ++i;
        }
    }
    return true;
}

// Parses one pattern line (already decoded). Lines with no effect give valid == false.
Pat parsePattern(u32string s) {
    Pat p;
    bool allSpace = true;
    for (char32_t c : s) {
        if (c != U' ') { allSpace = false; break; }
    }
    if (allSpace || s[0] == U'#') return p;

    // Drop trailing spaces, except a space with a backslash right before it.
    size_t e = s.size();
    while (e > 0 && s[e - 1] == U' ') {
        if (e >= 2 && s[e - 2] == U'\\') break;
        --e;
    }
    s.resize(e);

    if (s[0] == U'!') {
        p.neg = true;
        s.erase(0, 1);
    }
    if (s.empty()) return p;
    if (s.back() == U'/') {
        p.folderOnly = true;
        s.pop_back();
    }
    if (s.empty()) return p;

    p.anchored = s.find(U'/') != u32string::npos;
    if (p.anchored && s[0] == U'/') s.erase(0, 1);
    if (s.empty()) return p;

    vector<u32string> pieces;
    if (p.anchored) {
        size_t st = 0;
        for (size_t i = 0; i <= s.size(); ++i) {
            if (i == s.size() || s[i] == U'/') {
                pieces.push_back(s.substr(st, i - st));
                st = i + 1;
            }
        }
    } else {
        pieces.push_back(s);
    }

    for (const auto& pc : pieces) {
        Seg sg;
        if (p.anchored && pc == U"**") {
            sg.globstar = true;
            p.hasGlobstar = true;
        } else if (!tokenize(pc, sg.toks)) {
            return Pat{};
        }
        p.segs.push_back(std::move(sg));
    }
    p.valid = true;
    return p;
}

// Glob match of one part (no slashes) using * and ? and brackets.
bool tokMatch(const Tok& t, char32_t c) {
    switch (t.t) {
        case TK::Lit: return c == t.c;
        case TK::Any: return true;
        case TK::Set: {
            bool in = false;
            for (const auto& r : t.ranges) {
                if (r.first <= c && c <= r.second) { in = true; break; }
            }
            return in != t.neg;
        }
        default: return false;
    }
}

bool globMatch(const vector<Tok>& p, const u32string& s) {
    const size_t npos = static_cast<size_t>(-1);
    size_t pi = 0, si = 0;
    size_t starP = npos, starS = 0;
    while (si < s.size()) {
        if (pi < p.size() && p[pi].t == TK::Star) {
            starP = pi++;
            starS = si;
        } else if (pi < p.size() && tokMatch(p[pi], s[si])) {
            ++pi;
            ++si;
        } else if (starP != npos) {
            pi = starP + 1;
            si = ++starS;
        } else {
            return false;
        }
    }
    while (pi < p.size() && p[pi].t == TK::Star) ++pi;
    return pi == p.size();
}

// Anchored pattern against the whole path (m parts).
bool anchoredMatch(const Pat& p, const u32string* parts, size_t m) {
    const size_t k = p.segs.size();
    if (!p.hasGlobstar) {
        if (k != m) return false;
        for (size_t i = 0; i < k; ++i) {
            if (!globMatch(p.segs[i].toks, parts[i])) return false;
        }
        return true;
    }
    // dp[si][pi]: segments si.. match parts pi..
    const size_t W = m + 1;
    vector<char> dp((k + 1) * W, 0);
    auto at = [&](size_t si, size_t pi) -> char& { return dp[si * W + pi]; };
    for (size_t pi = 0; pi <= m; ++pi) at(k, pi) = (pi == m) ? 1 : 0;
    for (size_t si = k; si-- > 0;) {
        const Seg& sg = p.segs[si];
        for (size_t pi = m + 1; pi-- > 0;) {
            bool r;
            if (sg.globstar) {
                if (si + 1 == k) {
                    r = pi < m;  // one or more parts, last segment
                } else {
                    r = at(si + 1, pi) || (pi < m && at(si, pi + 1));  // zero or more
                }
            } else {
                r = pi < m && globMatch(sg.toks, parts[pi]) && at(si + 1, pi + 1);
            }
            at(si, pi) = r ? 1 : 0;
        }
    }
    return at(0, 0) != 0;
}

bool patMatch(const Pat& p, const u32string* parts, size_t m, bool isFolder) {
    if (!p.valid) return false;
    if (p.folderOnly && !isFolder) return false;
    if (!p.anchored) return globMatch(p.segs[0].toks, parts[m - 1]);
    return anchoredMatch(p, parts, m);
}

// Last matching pattern decides.
Decision decide(const vector<Pat>& pats, const u32string* parts, size_t m, bool isFolder) {
    for (size_t i = pats.size(); i-- > 0;) {
        if (patMatch(pats[i], parts, m, isFolder)) {
            Decision d;
            d.pat = i + 1;
            d.ignored = !pats[i].neg;
            return d;
        }
    }
    return Decision{};
}

}  // namespace

int main() {
    std::ios::sync_with_stdio(false);
    string all((std::istreambuf_iterator<char>(std::cin)), std::istreambuf_iterator<char>());

    vector<string> lines;
    size_t st = 0;
    for (size_t i = 0; i < all.size(); ++i) {
        if (all[i] == '\n') {
            lines.push_back(all.substr(st, i - st));
            st = i + 1;
        }
    }
    if (st < all.size()) lines.push_back(all.substr(st));
    for (auto& l : lines) {
        if (!l.empty() && l.back() == '\r') l.pop_back();
    }
    if (lines.empty()) return 0;

    size_t N = 0;
    for (char c : lines[0]) {
        if (c >= '0' && c <= '9') N = N * 10 + static_cast<size_t>(c - '0');
    }

    vector<Pat> pats;
    pats.reserve(N);
    for (size_t i = 0; i < N; ++i) {
        size_t idx = 1 + i;
        string line = idx < lines.size() ? lines[idx] : string();
        pats.push_back(parsePattern(decodeUtf8(line)));
    }

    size_t begin = 1 + N;
    size_t end = lines.size();
    while (end > begin && lines[end - 1].empty()) --end;

    vector<Node> trie(1);
    string out;

    auto fmt = [](const Decision& d) -> string {
        if (d.pat == 0) return "K 0";
        return string(d.ignored ? "I " : "K ") + std::to_string(d.pat);
    };

    for (size_t li = begin; li < end; ++li) {
        const string& line = lines[li];
        bool isFolder = !line.empty() && line.back() == '/';
        string body = isFolder ? line.substr(0, line.size() - 1) : line;

        vector<u32string> parts;
        size_t ps = 0;
        for (size_t i = 0; i <= body.size(); ++i) {
            if (i == body.size() || body[i] == '/') {
                parts.push_back(decodeUtf8(body.substr(ps, i - ps)));
                ps = i + 1;
            }
        }
        const size_t m = parts.size();

        // Trie nodes for every prefix of the path (folder paths).
        vector<size_t> chain(m + 1, 0);
        for (size_t d = 1; d <= m; ++d) {
            size_t cur = chain[d - 1];
            auto it = trie[cur].ch.find(parts[d - 1]);
            if (it == trie[cur].ch.end()) {
                size_t id = trie.size();
                trie.emplace_back();
                trie[cur].ch.emplace(parts[d - 1], id);
                chain[d] = id;
            } else {
                chain[d] = it->second;
            }
        }

        string res;
        bool found = false;
        // Containing folders, outermost first.
        for (size_t d = 1; d < m && !found; ++d) {
            Node& nd = trie[chain[d]];
            if (!nd.done) {
                nd.dec = decide(pats, parts.data(), d, true);
                nd.done = true;
            }
            if (nd.dec.ignored) {
                res = fmt(nd.dec);
                found = true;
            }
        }
        if (!found) {
            if (isFolder) {
                Node& nd = trie[chain[m]];
                if (!nd.done) {
                    nd.dec = decide(pats, parts.data(), m, true);
                    nd.done = true;
                }
                res = fmt(nd.dec);
            } else {
                res = fmt(decide(pats, parts.data(), m, false));
            }
        }
        out += res;
        out += '\n';
    }

    std::cout << out;
    return 0;
}
