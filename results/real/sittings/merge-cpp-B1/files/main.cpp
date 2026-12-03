#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <queue>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

using namespace std;

// Token id -> byte string. Bytes 0..255 are the first 256 tokens.
static vector<string> tokBytes;

// Total order on tokens: by byte string (unsigned, prefix smaller), then by id.
static int cmpTok(int x, int y) {
    int c = tokBytes[x].compare(tokBytes[y]);
    if (c != 0) return c < 0 ? -1 : 1;
    if (x == y) return 0;
    return x < y ? -1 : 1;
}

struct Ent {
    long long c;
    int a, b;
};

// Max-heap order: higher count first; then smaller first token, then smaller second token.
struct EntLess {
    bool operator()(const Ent& x, const Ent& y) const {
        if (x.c != y.c) return x.c < y.c;
        int r = cmpTok(x.a, y.a);
        if (r == 0) r = cmpTok(x.b, y.b);
        return r > 0;
    }
};

// A word starts at every space (and at the line start); a space right after a space is its own word.
static void splitWords(string_view s, vector<string_view>& out) {
    out.clear();
    if (s.empty()) return;
    size_t start = 0;
    for (size_t i = 1; i < s.size(); i++) {
        if (s[i] == ' ') {
            out.push_back(s.substr(start, i - start));
            start = i;
        }
    }
    out.push_back(s.substr(start));
}

static string_view stripCR(string_view s) {
    if (!s.empty() && s.back() == '\r') s.remove_suffix(1);
    return s;
}

// Print bytes as text: invalid UTF-8 -> U+FFFD per maximal subpart; \n \r \t escaped.
static void appendDecoded(const string& bytes, string& out) {
    static const char FFFD[] = "\xEF\xBF\xBD";
    size_t n = bytes.size();
    size_t i = 0;
    while (i < n) {
        unsigned char b = static_cast<unsigned char>(bytes[i]);
        if (b < 0x80) {
            if (b == '\n') out += "\\n";
            else if (b == '\r') out += "\\r";
            else if (b == '\t') out += "\\t";
            else out += static_cast<char>(b);
            i++;
            continue;
        }
        int need;
        unsigned char lo = 0x80, hi = 0xBF;
        if (b >= 0xC2 && b <= 0xDF) {
            need = 1;
        } else if (b >= 0xE0 && b <= 0xEF) {
            need = 2;
            if (b == 0xE0) lo = 0xA0;
            if (b == 0xED) hi = 0x9F;
        } else if (b >= 0xF0 && b <= 0xF4) {
            need = 3;
            if (b == 0xF0) lo = 0x90;
            if (b == 0xF4) hi = 0x8F;
        } else {
            out += FFFD;
            i++;
            continue;
        }
        size_t j = i + 1;
        int got = 0;
        while (got < need && j < n) {
            unsigned char c = static_cast<unsigned char>(bytes[j]);
            unsigned char l = got == 0 ? lo : 0x80;
            unsigned char h = got == 0 ? hi : 0xBF;
            if (c < l || c > h) break;
            j++;
            got++;
        }
        if (got == need) out.append(bytes, i, need + 1);
        else out += FFFD;
        i = j;
    }
}

int main() {
    string input;
    {
        static char buf[1 << 16];
        size_t r;
        while ((r = fread(buf, 1, sizeof buf, stdin)) > 0) input.append(buf, r);
    }
    vector<string_view> lines;
    {
        string_view all(input);
        size_t start = 0;
        for (size_t i = 0; i < all.size(); i++) {
            if (all[i] == '\n') {
                lines.push_back(all.substr(start, i - start));
                start = i + 1;
            }
        }
        if (start < all.size()) lines.push_back(all.substr(start));
    }

    size_t li = 0;
    long long K = 0;
    if (li < lines.size()) {
        string_view s = stripCR(lines[li]);
        size_t p = 0;
        while (p < s.size() && (s[p] < '0' || s[p] > '9')) p++;
        while (p < s.size() && s[p] >= '0' && s[p] <= '9') {
            K = K * 10 + (s[p] - '0');
            p++;
        }
        li++;
    }

    // ---- Training text: word -> number of occurrences ----
    unordered_map<string_view, long long> freq;
    vector<string_view> words;
    for (; li < lines.size(); li++) {
        string_view s = lines[li];
        if (stripCR(s) == "---") {
            li++;
            break;
        }
        splitWords(s, words);
        for (auto w : words) freq[w]++;
    }

    if (K > 3000) K = 3000;  // spec maximum; keeps the dense pair tables bounded
    tokBytes.reserve(256 + K + 1);
    for (int b = 0; b < 256; b++) tokBytes.push_back(string(1, static_cast<char>(b)));

    // Dense pair tables indexed by a * T + b (token ids are always < T).
    const int T = 256 + static_cast<int>(K);
    const size_t PT = static_cast<size_t>(T) * static_cast<size_t>(T);
    vector<int> cnt(PT, 0);    // pair -> number of (overlapping) occurrences, weighted by word frequency
    vector<int> head(PT, -1);  // pair -> first entry of its occurrence list (may contain stale entries)
    vector<char> tflag(PT, 0);
    // Occurrence pool: linked lists of left-node indices per pair.
    vector<int> pNode, pNext;

    // Flat token list for each distinct word; node index = position in these arrays.
    vector<int> tk, pv, nx, wt;
    vector<char> alive;
    {
        size_t total = 0;
        for (auto& e : freq) total += e.first.size();
        tk.reserve(total);
        pv.reserve(total);
        nx.reserve(total);
        alive.reserve(total);
        wt.reserve(total);
        pNode.reserve(total * 2);
        pNext.reserve(total * 2);
    }
    for (auto& e : freq) {
        string_view w = e.first;
        int f = static_cast<int>(e.second);
        int base = static_cast<int>(tk.size());
        int len = static_cast<int>(w.size());
        for (int i = 0; i < len; i++) {
            tk.push_back(static_cast<unsigned char>(w[i]));
            pv.push_back(i == 0 ? -1 : base + i - 1);
            nx.push_back(i + 1 < len ? base + i + 1 : -1);
            alive.push_back(1);
            wt.push_back(f);
        }
        for (int i = 0; i + 1 < len; i++) {
            size_t pid = static_cast<size_t>(tk[base + i]) * T + tk[base + i + 1];
            cnt[pid] += f;
            pNode.push_back(base + i);
            pNext.push_back(head[pid]);
            head[pid] = static_cast<int>(pNode.size()) - 1;
        }
    }

    // ---- Training ----
    vector<int> mA, mB;
    string out;
    priority_queue<Ent, vector<Ent>, EntLess> pq;
    for (size_t pid = 0; pid < PT; pid++) {
        if (cnt[pid] >= 2) {
            pq.push(Ent{cnt[pid], static_cast<int>(pid / T), static_cast<int>(pid % T)});
        }
    }

    vector<int> lst;
    vector<size_t> touched;
    auto touch = [&](size_t pid) {
        if (!tflag[pid]) {
            tflag[pid] = 1;
            touched.push_back(pid);
        }
    };
    auto addOcc = [&](size_t pid, int node) {
        pNode.push_back(node);
        pNext.push_back(head[pid]);
        head[pid] = static_cast<int>(pNode.size()) - 1;
    };

    for (long long m = 0; m < K; m++) {
        Ent best{0, 0, 0};
        bool found = false;
        while (!pq.empty()) {
            Ent t = pq.top();
            pq.pop();
            size_t pid = static_cast<size_t>(t.a) * T + t.b;
            if (cnt[pid] == t.c && t.c >= 2) {
                best = t;
                found = true;
                break;
            }
        }
        if (!found) break;

        int N = 256 + static_cast<int>(m);
        mA.push_back(best.a);
        mB.push_back(best.b);
        out += to_string(N) + ' ' + to_string(best.a) + ' ' + to_string(best.b) + ' ' +
               to_string(best.c) + '\n';
        {
            string nb = tokBytes[best.a] + tokBytes[best.b];
            tokBytes.push_back(std::move(nb));
        }

        size_t K0 = static_cast<size_t>(best.a) * T + best.b;
        lst.clear();
        for (int idx = head[K0]; idx != -1; idx = pNext[idx]) lst.push_back(pNode[idx]);
        head[K0] = -1;
        sort(lst.begin(), lst.end());

        touched.clear();
        for (int i : lst) {
            if (!alive[i]) continue;
            int j = nx[i];
            if (j < 0 || tk[i] != best.a || tk[j] != best.b) continue;
            int f = wt[i];
            int p = pv[i];
            int q = nx[j];
            cnt[K0] -= f;
            if (p >= 0) {
                size_t kp = static_cast<size_t>(tk[p]) * T + tk[i];
                cnt[kp] -= f;
                touch(kp);
            }
            if (q >= 0) {
                size_t kq = static_cast<size_t>(tk[j]) * T + tk[q];
                cnt[kq] -= f;
                touch(kq);
            }
            // merge j into i
            tk[i] = N;
            alive[j] = 0;
            nx[i] = q;
            if (q >= 0) pv[q] = i;
            if (p >= 0) {
                size_t kp = static_cast<size_t>(tk[p]) * T + N;
                cnt[kp] += f;
                addOcc(kp, p);
                touch(kp);
            }
            if (q >= 0) {
                size_t kq = static_cast<size_t>(N) * T + tk[q];
                cnt[kq] += f;
                addOcc(kq, i);
                touch(kq);
            }
        }

        for (size_t pid : touched) {
            tflag[pid] = 0;
            if (cnt[pid] >= 2) {
                pq.push(Ent{cnt[pid], static_cast<int>(pid / T), static_cast<int>(pid % T)});
            }
        }
    }

    // ---- Encoding ----
    int M = static_cast<int>(mA.size());
    vector<int> rankOf(PT, -1);
    for (int m = 0; m < M; m++) rankOf[static_cast<size_t>(mA[m]) * T + mB[m]] = m;

    vector<int> etk, epv, enx;
    vector<char> ealive;
    vector<pair<int, int>> hv;
    auto encodeWord = [&](string_view w, vector<int>& dst) {
        int n = static_cast<int>(w.size());
        etk.resize(n);
        epv.resize(n);
        enx.resize(n);
        ealive.assign(n, 1);
        for (int i = 0; i < n; i++) {
            etk[i] = static_cast<unsigned char>(w[i]);
            epv[i] = i - 1;
            enx[i] = (i + 1 < n) ? i + 1 : -1;
        }
        // Min-heap of (rank, left node): the learned-first pair is always replaced next.
        hv.clear();
        auto rankAt = [&](int i) -> int {
            int j = enx[i];
            if (j < 0) return -1;
            return rankOf[static_cast<size_t>(etk[i]) * T + etk[j]];
        };
        auto tryPush = [&](int i) {
            if (i < 0) return;
            int r = rankAt(i);
            if (r >= 0) {
                hv.push_back({r, i});
                push_heap(hv.begin(), hv.end(), greater<pair<int, int>>());
            }
        };
        for (int i = 0; i < n; i++) tryPush(i);
        while (!hv.empty()) {
            pop_heap(hv.begin(), hv.end(), greater<pair<int, int>>());
            pair<int, int> top = hv.back();
            hv.pop_back();
            int r = top.first, i = top.second;
            if (!ealive[i]) continue;
            if (rankAt(i) != r) continue;
            int j = enx[i];
            etk[i] = 256 + r;
            ealive[j] = 0;
            int q = enx[j];
            enx[i] = q;
            if (q >= 0) epv[q] = i;
            tryPush(epv[i]);
            tryPush(i);
        }
        for (int i = 0; i >= 0; i = enx[i]) dst.push_back(etk[i]);
    };

    vector<int> lineIds;
    for (; li < lines.size(); li++) {
        if (stripCR(lines[li]) == "===") {
            li++;
            break;
        }
        lineIds.clear();
        splitWords(lines[li], words);
        for (auto w : words) encodeWord(w, lineIds);
        for (size_t t = 0; t < lineIds.size(); t++) {
            if (t) out += ' ';
            out += to_string(lineIds[t]);
        }
        out += '\n';
    }

    // ---- Decoding ----
    long long total = 256 + M;
    string bytes;
    for (; li < lines.size(); li++) {
        string_view s = stripCR(lines[li]);
        bytes.clear();
        bool bad = false;
        size_t p = 0;
        while (p < s.size()) {
            if (s[p] == ' ') {
                p++;
                continue;
            }
            size_t q = p;
            while (q < s.size() && s[q] != ' ') q++;
            string_view num = s.substr(p, q - p);
            p = q;
            bool valid = num.size() <= 9;
            long long v = 0;
            for (char c : num) {
                if (c < '0' || c > '9') {
                    valid = false;
                    break;
                }
                v = v * 10 + (c - '0');
            }
            if (!valid || v >= total) {
                bad = true;
                break;
            }
            bytes += tokBytes[v];
        }
        if (bad) {
            out += "BAD\n";
        } else {
            appendDecoded(bytes, out);
            out += '\n';
        }
    }

    fwrite(out.data(), 1, out.size(), stdout);
    return 0;
}
