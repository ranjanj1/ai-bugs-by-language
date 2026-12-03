// Table summary over CSV text. See the task statement for the rules.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <numeric>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

using namespace std;
using i128 = __int128;
using u128 = unsigned __int128;
using u64 = unsigned long long;

[[noreturn]] static void failWith(const char* kind) {
    printf("ERROR %s\n", kind);
    exit(0);
}

// ---------------------------------------------------------------------------
// Unsigned big integers (base 2^32), used only for exact dev arithmetic.
// ---------------------------------------------------------------------------
struct Big {
    vector<uint32_t> d;  // little-endian, no leading zero limbs
};

static void normBig(Big& b) {
    while (!b.d.empty() && b.d.back() == 0) b.d.pop_back();
}

static Big bigFromU(u128 v) {
    Big b;
    while (v) {
        b.d.push_back((uint32_t)v);
        v >>= 32;
    }
    return b;
}

static int bigCmp(const Big& a, const Big& b) {
    if (a.d.size() != b.d.size()) return a.d.size() < b.d.size() ? -1 : 1;
    for (size_t i = a.d.size(); i-- > 0;)
        if (a.d[i] != b.d[i]) return a.d[i] < b.d[i] ? -1 : 1;
    return 0;
}

static Big bigAdd(const Big& a, const Big& b) {
    size_t n = max(a.d.size(), b.d.size());
    Big r;
    r.d.assign(n + 1, 0);
    u64 c = 0;
    for (size_t i = 0; i < n; i++) {
        u64 cur = c;
        if (i < a.d.size()) cur += a.d[i];
        if (i < b.d.size()) cur += b.d[i];
        r.d[i] = (uint32_t)cur;
        c = cur >> 32;
    }
    r.d[n] = (uint32_t)c;
    normBig(r);
    return r;
}

// requires a >= b
static Big bigSub(const Big& a, const Big& b) {
    Big r;
    r.d.assign(a.d.size(), 0);
    int64_t borrow = 0;
    for (size_t i = 0; i < a.d.size(); i++) {
        int64_t cur = (int64_t)a.d[i] - borrow - (i < b.d.size() ? (int64_t)b.d[i] : 0);
        if (cur < 0) {
            cur += (int64_t)1 << 32;
            borrow = 1;
        } else {
            borrow = 0;
        }
        r.d[i] = (uint32_t)cur;
    }
    normBig(r);
    return r;
}

static Big bigMul(const Big& a, const Big& b) {
    Big r;
    if (a.d.empty() || b.d.empty()) return r;
    r.d.assign(a.d.size() + b.d.size(), 0);
    for (size_t i = 0; i < a.d.size(); i++) {
        u64 c = 0;
        for (size_t j = 0; j < b.d.size(); j++) {
            u64 cur = (u64)a.d[i] * b.d[j] + r.d[i + j] + c;
            r.d[i + j] = (uint32_t)cur;
            c = cur >> 32;
        }
        r.d[i + b.d.size()] = (uint32_t)c;
    }
    normBig(r);
    return r;
}

// q = floor(a / dv) for dv > 0; returns the remainder.
static u64 bigDivSmall(const Big& a, u64 dv, Big& q) {
    q.d.assign(a.d.size(), 0);
    u128 rem = 0;
    for (size_t i = a.d.size(); i-- > 0;) {
        u128 cur = (rem << 32) | a.d[i];
        q.d[i] = (uint32_t)(cur / dv);
        rem = cur % dv;
    }
    normBig(q);
    return (u64)rem;
}

static int bigBits(const Big& a) {
    if (a.d.empty()) return 0;
    return (int)(a.d.size() - 1) * 32 + (32 - __builtin_clz(a.d.back()));
}

// floor(sqrt(f)), bit by bit.
static u128 bigIsqrt(const Big& f) {
    int L = bigBits(f);
    u128 s = 0;
    for (int b = L / 2 + 1; b >= 0; b--) {
        u128 cand = s | ((u128)1 << b);
        Big c = bigFromU(cand);
        if (bigCmp(bigMul(c, c), f) <= 0) s = cand;
    }
    return s;
}

// ---------------------------------------------------------------------------
// Numbers
// ---------------------------------------------------------------------------

// Round p/q (q > 0) to an integer, halves away from zero.
static i128 roundRat(i128 p, i128 q) {
    bool neg = p < 0;
    u128 ap = neg ? (u128)(-p) : (u128)p;
    u128 r = (2 * ap + (u128)q) / ((u128)q * 2);
    return neg ? -(i128)r : (i128)r;
}

static string u128Str(u128 v) {
    if (v == 0) return "0";
    string s;
    while (v) {
        s += char('0' + (int)(v % 10));
        v /= 10;
    }
    return string(s.rbegin(), s.rend());
}

// R is the value times 10^4, already rounded.
static string fmtR(i128 R) {
    bool neg = R < 0;
    u128 a = neg ? (u128)(-R) : (u128)R;
    u128 ip = a / 10000, fp = a % 10000;
    string s;
    if (neg && a != 0) s += '-';
    s += u128Str(ip);
    if (fp != 0) {
        string f = u128Str(fp);
        while (f.size() < 4) f = "0" + f;
        while (!f.empty() && f.back() == '0') f.pop_back();
        s += '.';
        s += f;
    }
    return s;
}

static bool isDigitsView(string_view v) {
    if (v.empty()) return false;
    for (char c : v)
        if (c < '0' || c > '9') return false;
    return true;
}

// Parses a CSV cell as a number. Output is the value scaled by 10^8.
static bool parseNum(const string& raw, i128& out) {
    size_t b = 0, e = raw.size();
    while (b < e && raw[b] == ' ') b++;
    while (e > b && raw[e - 1] == ' ') e--;
    string_view t(raw.data() + b, e - b);
    if (t.empty()) return false;

    bool neg = false, pct = false;
    if (t.size() >= 2 && t.front() == '(' && t.back() == ')') {
        neg = true;  // parenthesised numbers are negative
        t = t.substr(1, t.size() - 2);
    } else if (t.front() == '-') {
        neg = true;
        t.remove_prefix(1);
    } else if (t.front() == '+') {
        t.remove_prefix(1);
    }
    if (!t.empty() && t.back() == '%') {
        pct = true;
        t.remove_suffix(1);
    }

    string_view ip = t, fp;
    size_t dot = t.find('.');
    if (dot != string_view::npos) {
        ip = t.substr(0, dot);
        fp = t.substr(dot + 1);
        if (fp.empty() || fp.size() > 6 || !isDigitsView(fp)) return false;
    }
    if (ip.empty()) return false;

    string digits;
    if (ip.find(',') == string_view::npos) {
        if (!isDigitsView(ip)) return false;
        digits = string(ip);
    } else {
        vector<string_view> grp;
        size_t st = 0;
        for (size_t i = 0; i <= ip.size(); i++) {
            if (i == ip.size() || ip[i] == ',') {
                grp.push_back(ip.substr(st, i - st));
                st = i + 1;
            }
        }
        for (size_t k = 0; k < grp.size(); k++) {
            if (!isDigitsView(grp[k])) return false;
            if (k == 0) {
                if (grp[k].size() > 3) return false;
            } else if (grp[k].size() != 3) {
                return false;
            }
            digits += grp[k];
        }
    }
    if (digits.size() > 15) return false;

    i128 I = 0;
    for (char c : digits) I = I * 10 + (c - '0');
    i128 F6 = 0;
    for (size_t k = 0; k < 6; k++) F6 = F6 * 10 + (k < fp.size() ? fp[k] - '0' : 0);
    i128 base = I * 1000000 + F6;      // value * 10^6
    i128 v = pct ? base : base * 100;  // value * 10^8
    out = neg ? -v : v;
    return true;
}

// ---------------------------------------------------------------------------
// CSV
// ---------------------------------------------------------------------------
static bool parseCsv(const string& s, vector<vector<string>>& recs) {
    size_t p = 0, n = s.size();
    auto isCrlf = [&](size_t i) { return s[i] == '\r' && i + 1 < n && s[i + 1] == '\n'; };
    while (p < n) {
        if (s[p] == '\n') {
            p++;
            continue;
        }
        if (isCrlf(p)) {
            p += 2;
            continue;
        }
        vector<string> fields;
        for (;;) {
            string f;
            if (p < n && s[p] == '"') {
                p++;
                bool closed = false;
                while (p < n) {
                    if (s[p] == '"') {
                        if (p + 1 < n && s[p + 1] == '"') {
                            f += '"';
                            p += 2;
                        } else {
                            p++;
                            closed = true;
                            break;
                        }
                    } else {
                        f += s[p];
                        p++;
                    }
                }
                if (!closed) return false;
                if (p < n && !(s[p] == ',' || s[p] == '\n' || isCrlf(p))) return false;
            } else {
                while (p < n && s[p] != ',' && s[p] != '\n' && !isCrlf(p)) {
                    f += s[p];
                    p++;
                }
            }
            fields.push_back(std::move(f));
            if (p >= n) break;
            if (s[p] == ',') {
                p++;
                continue;
            }
            if (s[p] == '\n') p++;
            else p += 2;  // \r\n
            break;
        }
        recs.push_back(std::move(fields));
    }
    return true;
}

// ---------------------------------------------------------------------------
// Request
// ---------------------------------------------------------------------------
enum {
    T_COUNT,
    T_PLAIN,
    T_KEY,
    T_FILLED,
    T_UNIQ,
    T_SUM,
    T_MEAN,
    T_MIN,
    T_MAX,
    T_MEDIAN,
    T_DEV,
    T_PCT,
    T_FIRST,
    T_LAST
};

static bool isNumericType(int t) {
    return t == T_SUM || t == T_MEAN || t == T_MIN || t == T_MAX || t == T_MEDIAN || t == T_DEV ||
           t == T_PCT;
}

struct ReqItem {
    int type = 0;
    string name;
    int N = 0;
};

struct RItem {
    int type = 0;
    int col = -1;
    int N = 0;
};

struct ReqSort {
    int item;  // 1-based
    bool desc;
};

struct Request {
    vector<string> keyNames;
    vector<ReqItem> items;
    vector<ReqSort> sorts;
    long long top = -1;
};

static vector<string> splitStr(const string& s, char ch) {
    vector<string> out;
    size_t st = 0;
    for (size_t i = 0; i <= s.size(); i++) {
        if (i == s.size() || s[i] == ch) {
            out.push_back(s.substr(st, i - st));
            st = i + 1;
        }
    }
    return out;
}

static bool identCh(unsigned char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' ||
           c >= 0x80;
}

static bool isIdent(const string& s) {
    if (s.empty()) return false;
    for (unsigned char c : s)
        if (!identCh(c)) return false;
    return true;
}

static long long digitsValue(string_view v) {
    long long x = 0;
    for (char c : v) x = x * 10 + (c - '0');
    return x;
}

static bool parseItem(const string& s, ReqItem& x) {
    if (s == "count") {
        x.type = T_COUNT;
        return true;
    }
    size_t lp = s.find('(');
    if (lp == string::npos) {
        if (!isIdent(s)) return false;
        x.type = T_PLAIN;
        x.name = s;
        return true;
    }
    if (s.back() != ')') return false;
    string fn = s.substr(0, lp);
    string arg = s.substr(lp + 1, s.size() - lp - 2);
    if (!isIdent(arg)) return false;
    if (fn == "filled") x.type = T_FILLED;
    else if (fn == "uniq") x.type = T_UNIQ;
    else if (fn == "sum") x.type = T_SUM;
    else if (fn == "mean") x.type = T_MEAN;
    else if (fn == "min") x.type = T_MIN;
    else if (fn == "max") x.type = T_MAX;
    else if (fn == "median") x.type = T_MEDIAN;
    else if (fn == "dev") x.type = T_DEV;
    else if (fn == "first") x.type = T_FIRST;
    else if (fn == "last") x.type = T_LAST;
    else if (fn.size() >= 2 && fn[0] == 'p' && isDigitsView(string_view(fn).substr(1))) {
        string dg = fn.substr(1);
        if (dg.size() > 1 && dg[0] == '0') return false;
        if (dg.size() > 3) return false;
        long long N = digitsValue(dg);
        if (N > 100) return false;
        x.type = T_PCT;
        x.N = (int)N;
    } else {
        return false;
    }
    x.name = arg;
    return true;
}

static bool parseRequest(const string& line, Request& rq) {
    vector<string> tk = splitStr(line, ' ');
    for (const string& t : tk)
        if (t.empty()) return false;
    size_t i = 0, n = tk.size();

    if (i < n && tk[i] == "KEY") {
        if (i + 1 >= n) return false;
        for (const string& nm : splitStr(tk[i + 1], ',')) {
            if (!isIdent(nm)) return false;
            rq.keyNames.push_back(nm);
        }
        i += 2;
    }
    if (i >= n || tk[i] != "SHOW") return false;
    i++;
    if (i >= n) return false;
    for (const string& it : splitStr(tk[i], ',')) {
        ReqItem x;
        if (!parseItem(it, x)) return false;
        rq.items.push_back(x);
    }
    i++;

    if (i < n && tk[i] == "SORT") {
        i++;
        if (i >= n) return false;
        for (const string& s : splitStr(tk[i], ',')) {
            string_view v = s;
            bool desc = false;
            if (!v.empty() && v[0] == '-') {
                desc = true;
                v.remove_prefix(1);
            }
            if (!isDigitsView(v) || v.size() > 9 || (v.size() > 1 && v[0] == '0')) return false;
            long long k = digitsValue(v);
            if (k < 1 || k > (long long)rq.items.size()) return false;
            rq.sorts.push_back({(int)k, desc});
        }
        i++;
    }

    if (i < n && tk[i] == "TOP") {
        i++;
        if (i >= n) return false;
        string_view v = tk[i];
        if (!isDigitsView(v) || v.size() > 7 || (v.size() > 1 && v[0] == '0')) return false;
        long long k = digitsValue(v);
        if (k < 1 || k > 1000000) return false;
        rq.top = k;
        i++;
    }
    return i == n;
}

static string trimSpaces(const string& s) {
    size_t b = 0, e = s.size();
    while (b < e && s[b] == ' ') b++;
    while (e > b && s[e - 1] == ' ') e--;
    return s.substr(b, e - b);
}

// ---------------------------------------------------------------------------
// Evaluation
// ---------------------------------------------------------------------------
struct NumCol {
    vector<char> ok;
    vector<i128> v;
};

struct Res {
    int kind = 0;       // 0 = missing ("-"), 1 = number, 2 = text
    bool dev = false;   // number is a standard deviation; exact key is M / d
    i128 R = 0;         // value * 10^4, rounded
    i128 p = 0, q = 1;  // exact value = p / (q * 10^8)
    u64 d = 0;          // dev: n(n-1)
    Big M;              // dev: n*sum(x^2) - (sum x)^2, in units of 10^-16
    string text;
};

static void setRat(Res& r, i128 p, i128 q) {
    r.kind = 1;
    r.dev = false;
    r.p = p;
    r.q = q;
    r.R = roundRat(p, q * 10000);
}

// xs: values scaled by 10^8, size >= 2.
static void computeDev(const vector<i128>& xs, Res& out) {
    u64 n = xs.size();
    i128 S = 0;
    Big Q;
    for (i128 x : xs) {
        S += x;
        u128 ax = x < 0 ? (u128)(-x) : (u128)x;
        Big bx = bigFromU(ax);
        Q = bigAdd(Q, bigMul(bx, bx));
    }
    u128 aS = S < 0 ? (u128)(-S) : (u128)S;
    Big bS = bigFromU(aS);
    Big M = bigSub(bigMul(Q, bigFromU(n)), bigMul(bS, bS));
    u64 d = n * (n - 1);
    // variance = M / (d * 10^16); W = variance * 10^8 = M / (d * 10^8)
    // R = floor(sqrt(W) + 1/2) = floor((s + 1) / 2) with s = isqrt(floor(4W)).
    Big F;
    bigDivSmall(bigMul(M, bigFromU(4)), d * 100000000ULL, F);
    u128 s = bigIsqrt(F);
    out.kind = 1;
    out.dev = true;
    out.d = d;
    out.M = M;
    out.R = (i128)((s + 1) / 2);
}

static int cmpRes(const Res& x, const Res& y) {
    if (x.kind == 2) {
        int c = x.text.compare(y.text);
        return c < 0 ? -1 : (c > 0 ? 1 : 0);
    }
    if (x.dev) {
        return bigCmp(bigMul(x.M, bigFromU(y.d)), bigMul(y.M, bigFromU(x.d)));
    }
    i128 l = x.p * y.q, r = y.p * x.q;
    return l < r ? -1 : (l > r ? 1 : 0);
}

static Res evalItem(const RItem& it, const vector<int>& rows, const vector<vector<string>>& recs,
                    const NumCol* nc) {
    Res out;
    switch (it.type) {
        case T_COUNT:
            setRat(out, (i128)rows.size() * 100000000, 1);
            break;
        case T_KEY:
            out.kind = 2;
            out.text = recs[rows[0]][it.col];
            break;
        case T_FILLED: {
            i128 c = 0;
            for (int r : rows)
                if (!recs[r][it.col].empty()) c++;
            setRat(out, c * 100000000, 1);
            break;
        }
        case T_UNIQ: {
            vector<string_view> v;
            for (int r : rows) {
                const string& t = recs[r][it.col];
                if (!t.empty()) v.push_back(t);
            }
            sort(v.begin(), v.end());
            auto e = unique(v.begin(), v.end());
            setRat(out, (i128)(e - v.begin()) * 100000000, 1);
            break;
        }
        case T_FIRST:
            for (int r : rows) {
                const string& t = recs[r][it.col];
                if (!t.empty()) {
                    out.kind = 2;
                    out.text = t;
                    break;
                }
            }
            break;
        case T_LAST:
            for (size_t k = rows.size(); k-- > 0;) {
                const string& t = recs[rows[k]][it.col];
                if (!t.empty()) {
                    out.kind = 2;
                    out.text = t;
                    break;
                }
            }
            break;
        default: {
            vector<i128> xs;
            for (int r : rows)
                if (nc->ok[r]) xs.push_back(nc->v[r]);
            size_t n = xs.size();
            if (n == 0) break;  // missing
            switch (it.type) {
                case T_SUM: {
                    i128 S = 0;
                    for (i128 x : xs) S += x;
                    setRat(out, S, 1);
                    break;
                }
                case T_MEAN: {
                    i128 S = 0;
                    for (i128 x : xs) S += x;
                    setRat(out, S, (i128)n);
                    break;
                }
                case T_MIN:
                    setRat(out, *min_element(xs.begin(), xs.end()), 1);
                    break;
                case T_MAX:
                    setRat(out, *max_element(xs.begin(), xs.end()), 1);
                    break;
                case T_MEDIAN: {
                    sort(xs.begin(), xs.end());
                    if (n % 2 == 1) setRat(out, xs[n / 2], 1);
                    else setRat(out, xs[n / 2 - 1] + xs[n / 2], 2);
                    break;
                }
                case T_PCT: {
                    sort(xs.begin(), xs.end());
                    long long r = ((long long)it.N * (long long)n + 99) / 100;
                    if (r < 1) r = 1;
                    setRat(out, xs[r - 1], 1);
                    break;
                }
                case T_DEV:
                    if (n >= 2) computeDev(xs, out);
                    break;
                default:
                    break;
            }
            break;
        }
    }
    return out;
}

static void appendEscaped(string& out, const string& t) {
    for (char c : t) {
        switch (c) {
            case '\n':
                out += "\\n";
                break;
            case '\r':
                out += "\\r";
                break;
            case '\\':
                out += "\\\\";
                break;
            case '|':
                out += "\\|";
                break;
            default:
                out += c;
        }
    }
}

// ---------------------------------------------------------------------------
int main() {
    string input;
    {
        char buf[1 << 16];
        size_t k;
        while ((k = fread(buf, 1, sizeof buf, stdin)) > 0) input.append(buf, k);
    }
    size_t nl = input.find('\n');
    string line = input.substr(0, nl);
    string csv = nl == string::npos ? string() : input.substr(nl + 1);
    if (!line.empty() && line.back() == '\r') line.pop_back();

    Request rq;
    if (!parseRequest(line, rq)) failWith("REQUEST");

    vector<vector<string>> recs;
    if (!parseCsv(csv, recs) || recs.empty()) failWith("CSV");

    const size_t H = recs[0].size();
    unordered_map<string, int> colOf;
    for (size_t c = 0; c < H; c++) colOf.emplace(trimSpaces(recs[0][c]), (int)c);

    vector<char> isKey(H, 0);
    vector<int> keyCols;
    for (const string& nm : rq.keyNames) {
        auto it = colOf.find(nm);
        if (it == colOf.end()) failWith("COLUMN");
        keyCols.push_back(it->second);
        isKey[it->second] = 1;
    }
    vector<RItem> items;
    for (const ReqItem& ri : rq.items) {
        RItem x;
        x.type = ri.type;
        x.N = ri.N;
        if (ri.type != T_COUNT) {
            auto it = colOf.find(ri.name);
            if (it == colOf.end()) failWith("COLUMN");
            x.col = it->second;
            if (ri.type == T_PLAIN) {
                if (!isKey[x.col]) failWith("COLUMN");
                x.type = T_KEY;
            }
        }
        items.push_back(x);
    }

    for (size_t r = 1; r < recs.size(); r++) {
        if (recs[r].size() > H) failWith("FIELDS");
        recs[r].resize(H);
    }

    vector<int> numIdx(H, -1);
    vector<NumCol> numStore;
    for (const RItem& it : items) {
        if (!isNumericType(it.type) || numIdx[it.col] >= 0) continue;
        NumCol nc;
        nc.ok.assign(recs.size(), 0);
        nc.v.assign(recs.size(), 0);
        for (size_t r = 1; r < recs.size(); r++) nc.ok[r] = parseNum(recs[r][it.col], nc.v[r]);
        numIdx[it.col] = (int)numStore.size();
        numStore.push_back(std::move(nc));
    }

    vector<vector<int>> groups;
    if (keyCols.empty()) {
        groups.emplace_back();
        for (size_t r = 1; r < recs.size(); r++) groups[0].push_back((int)r);
    } else {
        unordered_map<string, int> gid;
        for (size_t r = 1; r < recs.size(); r++) {
            string enc;
            for (int c : keyCols) {
                const string& t = recs[r][c];
                uint32_t len = (uint32_t)t.size();
                enc.append(reinterpret_cast<const char*>(&len), sizeof len);
                enc += t;
            }
            auto it = gid.find(enc);
            if (it == gid.end()) {
                gid.emplace(enc, (int)groups.size());
                groups.push_back({(int)r});
            } else {
                groups[it->second].push_back((int)r);
            }
        }
    }

    const size_t G = groups.size();
    vector<vector<Res>> res(G);
    for (size_t g = 0; g < G; g++) {
        res[g].reserve(items.size());
        for (const RItem& it : items) {
            const NumCol* nc = isNumericType(it.type) ? &numStore[numIdx[it.col]] : nullptr;
            res[g].push_back(evalItem(it, groups[g], recs, nc));
        }
    }

    vector<int> order(G);
    iota(order.begin(), order.end(), 0);
    if (!rq.sorts.empty()) {
        stable_sort(order.begin(), order.end(), [&](int a, int b) {
            for (const ReqSort& sk : rq.sorts) {
                const Res& x = res[a][sk.item - 1];
                const Res& y = res[b][sk.item - 1];
                bool xm = x.kind == 0, ym = y.kind == 0;
                if (xm && ym) continue;
                if (xm) return false;  // missing values come last
                if (ym) return true;
                int c = cmpRes(x, y);
                if (sk.desc) c = -c;
                if (c != 0) return c < 0;
            }
            return false;
        });
    }

    size_t limit = G;
    if (rq.top > 0 && (size_t)rq.top < limit) limit = (size_t)rq.top;

    string out;
    for (size_t k = 0; k < limit; k++) {
        const vector<Res>& row = res[order[k]];
        for (size_t i = 0; i < row.size(); i++) {
            if (i) out += '|';
            const Res& x = row[i];
            if (x.kind == 0) out += '-';
            else if (x.kind == 1) out += fmtR(x.R);
            else appendEscaped(out, x.text);
        }
        out += '\n';
    }
    fwrite(out.data(), 1, out.size(), stdout);
    return 0;
}
