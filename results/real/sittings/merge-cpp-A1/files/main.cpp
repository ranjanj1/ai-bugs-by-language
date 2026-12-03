#include <algorithm>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <queue>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {

std::vector<std::string> tokStr;            // byte string of every token
std::vector<std::pair<int, int>> children;  // children[id - 256] = pair merged into id

// Compare byte strings as unsigned bytes; a prefix is smaller.
int cmpBytes(const std::string& x, const std::string& y) {
    const size_t m = std::min(x.size(), y.size());
    if (m != 0) {
        const int r = std::memcmp(x.data(), y.data(), m);
        if (r != 0) return r < 0 ? -1 : 1;
    }
    if (x.size() != y.size()) return x.size() < y.size() ? -1 : 1;
    return 0;
}

struct Entry {
    long long count;
    int a;
    int b;
};

// true if x must be selected before y.
// Order: larger count, then smaller bytes(a), then smaller bytes(b), then smaller id(a), then id(b).
bool better(const Entry& x, const Entry& y) {
    if (x.count != y.count) return x.count > y.count;
    int r = cmpBytes(tokStr[x.a], tokStr[y.a]);
    if (r != 0) return r < 0;
    r = cmpBytes(tokStr[x.b], tokStr[y.b]);
    if (r != 0) return r < 0;
    if (x.a != y.a) return x.a < y.a;
    return x.b < y.b;
}

// std::priority_queue is a max-heap: Lower(x, y) means x has lower priority than y.
struct Lower {
    bool operator()(const Entry& x, const Entry& y) const { return better(y, x); }
};

inline uint64_t pk(int a, int b) {
    return (static_cast<uint64_t>(static_cast<uint32_t>(a)) << 32) | static_cast<uint32_t>(b);
}
inline int keyA(uint64_t k) { return static_cast<int>(k >> 32); }
inline int keyB(uint64_t k) { return static_cast<int>(static_cast<uint32_t>(k & 0xFFFFFFFFu)); }

struct Merge {
    int id;
    int a;
    int b;
    long long count;
};

// Split before every space: a word is an optional leading space plus the
// characters up to the next space; every space starts a new word.
void splitWords(std::string_view line, std::vector<std::string_view>& out) {
    out.clear();
    const size_t n = line.size();
    if (n == 0) return;
    size_t start = 0;
    for (size_t i = 1; i < n; ++i) {
        if (line[i] == ' ') {
            out.push_back(line.substr(start, i - start));
            start = i;
        }
    }
    out.push_back(line.substr(start));
}

std::string readAll() {
    std::string s;
    char buf[1 << 16];
    size_t r;
    while ((r = std::fread(buf, 1, sizeof buf, stdin)) > 0) s.append(buf, r);
    return s;
}

// Lines without '\n'; a trailing '\r' is also removed (CRLF input).
std::vector<std::string_view> splitLines(std::string_view data) {
    std::vector<std::string_view> lines;
    size_t pos = 0;
    while (pos < data.size()) {
        const size_t e = data.find('\n', pos);
        std::string_view line = (e == std::string_view::npos) ? data.substr(pos) : data.substr(pos, e - pos);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        lines.push_back(line);
        if (e == std::string_view::npos) break;
        pos = e + 1;
    }
    return lines;
}

// Learns up to K merges from the words (with multiplicities in freq).
std::vector<Merge> train(long long K, const std::unordered_map<std::string, long long>& freq) {
    std::vector<Merge> merges;

    // Distinct words of length >= 2 (shorter words have no pairs).
    std::vector<std::vector<int>> wt;
    std::vector<long long> wf;
    wt.reserve(freq.size());
    wf.reserve(freq.size());
    for (const auto& kv : freq) {
        if (kv.second <= 0 || kv.first.size() < 2) continue;
        std::vector<int> v(kv.first.size());
        for (size_t i = 0; i < v.size(); ++i) v[i] = static_cast<unsigned char>(kv.first[i]);
        wt.push_back(std::move(v));
        wf.push_back(kv.second);
    }

    // Weighted pair counts and index pair -> words that may contain it.
    std::unordered_map<uint64_t, long long> cnt;
    std::unordered_map<uint64_t, std::vector<int>> idx;
    for (size_t wi = 0; wi < wt.size(); ++wi) {
        const std::vector<int>& v = wt[wi];
        for (size_t i = 0; i + 1 < v.size(); ++i) {
            const uint64_t key = pk(v[i], v[i + 1]);
            cnt[key] += wf[wi];
            std::vector<int>& lst = idx[key];
            if (lst.empty() || lst.back() != static_cast<int>(wi)) lst.push_back(static_cast<int>(wi));
        }
    }

    // Lazy max-heap of (count, pair). Entries are validated on pop.
    std::priority_queue<Entry, std::vector<Entry>, Lower> pq;
    for (const auto& kv : cnt) {
        if (kv.second > 0) pq.push(Entry{kv.second, keyA(kv.first), keyB(kv.first)});
    }

    for (long long step = 0; step < K; ++step) {
        Entry sel{0, 0, 0};
        bool found = false;
        while (!pq.empty()) {
            Entry e = pq.top();
            pq.pop();
            auto it = cnt.find(pk(e.a, e.b));
            const long long cur = (it == cnt.end()) ? 0 : it->second;
            if (cur <= 0) continue;
            if (cur != e.count) {
                pq.push(Entry{cur, e.a, e.b});
                continue;
            }
            sel = e;
            found = true;
            break;
        }
        if (!found || sel.count < 2) break;

        const int a = sel.a;
        const int b = sel.b;
        const int X = 256 + static_cast<int>(merges.size());
        tokStr.push_back(tokStr[a] + tokStr[b]);
        children.push_back({a, b});
        merges.push_back(Merge{X, a, b, sel.count});

        // Words that may contain (a, b).
        const uint64_t K0 = pk(a, b);
        std::vector<int> aff;
        auto ii = idx.find(K0);
        if (ii != idx.end()) {
            aff = std::move(ii->second);
            idx.erase(ii);
        }
        std::sort(aff.begin(), aff.end());
        aff.erase(std::unique(aff.begin(), aff.end()), aff.end());

        std::vector<uint64_t> touched;
        for (int wi : aff) {
            std::vector<int>& v = wt[wi];
            const size_t n = v.size();
            bool has = false;
            for (size_t i = 0; i + 1 < n; ++i) {
                if (v[i] == a && v[i + 1] == b) {
                    has = true;
                    break;
                }
            }
            if (!has) continue;

            const long long f = wf[wi];
            for (size_t i = 0; i + 1 < n; ++i) cnt[pk(v[i], v[i + 1])] -= f;

            // Left-to-right, non-overlapping replacement.
            std::vector<int> nv;
            nv.reserve(n);
            size_t i = 0;
            while (i < n) {
                if (i + 1 < n && v[i] == a && v[i + 1] == b) {
                    nv.push_back(X);
                    i += 2;
                } else {
                    nv.push_back(v[i]);
                    ++i;
                }
            }
            v.swap(nv);

            for (size_t j = 0; j + 1 < v.size(); ++j) {
                const uint64_t key = pk(v[j], v[j + 1]);
                cnt[key] += f;
                if (v[j] == X || v[j + 1] == X) {
                    touched.push_back(key);
                    std::vector<int>& lst = idx[key];
                    if (lst.empty() || lst.back() != wi) lst.push_back(wi);
                }
            }
        }

        cnt.erase(K0);  // (a, b) no longer occurs anywhere

        // Counts only increase for pairs containing the new token; push them.
        std::sort(touched.begin(), touched.end());
        touched.erase(std::unique(touched.begin(), touched.end()), touched.end());
        for (uint64_t key : touched) {
            auto it = cnt.find(key);
            if (it != cnt.end() && it->second > 0) {
                pq.push(Entry{it->second, keyA(key), keyB(key)});
            }
        }
    }
    return merges;
}

// Encodes one word: repeatedly merge the earliest-learned pair present.
std::vector<int> encodeWord(std::string_view w, const std::vector<int>& pairId, int T) {
    std::vector<int> t(w.size());
    for (size_t i = 0; i < w.size(); ++i) t[i] = static_cast<unsigned char>(w[i]);
    const size_t uT = static_cast<size_t>(T);
    while (t.size() >= 2) {
        int best = INT_MAX;
        for (size_t i = 0; i + 1 < t.size(); ++i) {
            const int r = pairId[static_cast<size_t>(t[i]) * uT + static_cast<size_t>(t[i + 1])];
            if (r >= 0 && r < best) best = r;
        }
        if (best == INT_MAX) break;
        const int a = children[best - 256].first;
        const int b = children[best - 256].second;
        std::vector<int> nt;
        nt.reserve(t.size());
        const size_t n = t.size();
        size_t i = 0;
        while (i < n) {
            if (i + 1 < n && t[i] == a && t[i + 1] == b) {
                nt.push_back(best);
                i += 2;
            } else {
                nt.push_back(t[i]);
                ++i;
            }
        }
        t.swap(nt);
    }
    return t;
}

void appendFFFD(std::string& out) { out += "\xEF\xBF\xBD"; }

// Converts bytes to text: valid UTF-8 kept, maximal invalid parts -> U+FFFD,
// newline/carriage return/tab -> \n, \r, \t.
void decodeToText(const std::string& bytes, std::string& out) {
    const size_t n = bytes.size();
    size_t i = 0;
    while (i < n) {
        const unsigned c = static_cast<unsigned char>(bytes[i]);
        if (c < 0x80) {
            if (c == '\n') {
                out += "\\n";
            } else if (c == '\r') {
                out += "\\r";
            } else if (c == '\t') {
                out += "\\t";
            } else {
                out.push_back(static_cast<char>(c));
            }
            ++i;
            continue;
        }
        size_t len = 0;
        unsigned lo = 0x80;
        unsigned hi = 0xBF;
        if (c >= 0xC2 && c <= 0xDF) {
            len = 2;
        } else if (c >= 0xE0 && c <= 0xEF) {
            len = 3;
            if (c == 0xE0) lo = 0xA0;
            else if (c == 0xED) hi = 0x9F;
        } else if (c >= 0xF0 && c <= 0xF4) {
            len = 4;
            if (c == 0xF0) lo = 0x90;
            else if (c == 0xF4) hi = 0x8F;
        } else {
            appendFFFD(out);
            ++i;
            continue;
        }
        size_t j = i + 1;
        bool ok = true;
        for (size_t k = 1; k < len; ++k) {
            if (j >= n) {
                ok = false;
                break;
            }
            const unsigned d = static_cast<unsigned char>(bytes[j]);
            const unsigned l = (k == 1) ? lo : 0x80;
            const unsigned h = (k == 1) ? hi : 0xBF;
            if (d < l || d > h) {
                ok = false;
                break;
            }
            ++j;
        }
        if (ok) {
            out.append(bytes, i, len);
            i += len;
        } else {
            appendFFFD(out);
            i = j;  // j > i: the valid prefix [i, j) became one U+FFFD
        }
    }
}

}  // namespace

int main() {
    const std::string data = readAll();
    const std::vector<std::string_view> lines = splitLines(data);
    const size_t nl = lines.size();
    size_t li = 0;

    // "TRAIN k"
    long long K = 0;
    if (li < nl) {
        const std::string_view L = lines[li++];
        size_t p = 0;
        while (p < L.size() && (L[p] < '0' || L[p] > '9')) ++p;
        while (p < L.size() && L[p] >= '0' && L[p] <= '9') {
            K = K * 10 + (L[p] - '0');
            if (K > 1000000) K = 1000000;
            ++p;
        }
    }
    if (K > 3000) K = 3000;

    // Training lines up to "---".
    std::unordered_map<std::string, long long> freq;
    std::vector<std::string_view> ws;
    while (li < nl && lines[li] != "---") {
        splitWords(lines[li], ws);
        for (std::string_view w : ws) {
            if (w.size() >= 2) ++freq[std::string(w)];
        }
        ++li;
    }
    if (li < nl) ++li;

    // Lines to encode up to "===".
    std::vector<std::string_view> encLines;
    while (li < nl && lines[li] != "===") encLines.push_back(lines[li++]);
    if (li < nl) ++li;

    tokStr.resize(256);
    for (int i = 0; i < 256; ++i) tokStr[i] = std::string(1, static_cast<char>(i));

    const std::vector<Merge> merges = train(K, freq);
    freq.clear();

    const int T = static_cast<int>(tokStr.size());
    std::vector<int> pairId(static_cast<size_t>(T) * static_cast<size_t>(T), -1);
    for (const Merge& m : merges) {
        pairId[static_cast<size_t>(m.a) * static_cast<size_t>(T) + static_cast<size_t>(m.b)] = m.id;
    }

    std::string out;

    for (const Merge& m : merges) {
        out += std::to_string(m.id);
        out += ' ';
        out += std::to_string(m.a);
        out += ' ';
        out += std::to_string(m.b);
        out += ' ';
        out += std::to_string(m.count);
        out += '\n';
    }

    for (std::string_view line : encLines) {
        splitWords(line, ws);
        bool first = true;
        for (std::string_view w : ws) {
            for (int id : encodeWord(w, pairId, T)) {
                if (!first) out += ' ';
                first = false;
                out += std::to_string(id);
            }
        }
        out += '\n';
    }

    // Lines to decode until end of input.
    for (size_t k = li; k < nl; ++k) {
        const std::string_view line = lines[k];
        std::string bytes;
        bool bad = false;
        size_t p = 0;
        for (;;) {
            size_t e = line.find(' ', p);
            if (e == std::string_view::npos) e = line.size();
            const std::string_view piece = line.substr(p, e - p);
            if (!piece.empty()) {
                bool num = piece.size() <= 9;
                long long v = 0;
                for (size_t q = 0; num && q < piece.size(); ++q) {
                    const char ch = piece[q];
                    if (ch < '0' || ch > '9') {
                        num = false;
                    } else {
                        v = v * 10 + (ch - '0');
                    }
                }
                if (num && v < T) {
                    bytes += tokStr[static_cast<size_t>(v)];
                } else {
                    bad = true;
                }
            }
            if (e >= line.size()) break;
            p = e + 1;
        }
        if (bad) {
            out += "BAD";
        } else {
            decodeToText(bytes, out);
        }
        out += '\n';
    }

    std::fwrite(out.data(), 1, out.size(), stdout);
    return 0;
}
