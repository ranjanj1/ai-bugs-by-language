#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <iterator>
#include <numeric>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace {

using i128 = __int128;
using u128 = unsigned __int128;
using u64 = std::uint64_t;
using i64 = std::int64_t;
using u32 = std::uint32_t;
using sv = std::string_view;

struct Fail {
    const char* kind;
};

[[noreturn]] void fail(const char* kind) { throw Fail{kind}; }

// ---------------------------------------------------------------------------
// Unsigned big integers (used only for the exact standard deviation).
// ---------------------------------------------------------------------------
struct BigU {
    std::vector<u32> d;  // little-endian limbs, no zero top limb
};

void normU(BigU& a) {
    while (!a.d.empty() && a.d.back() == 0) a.d.pop_back();
}

BigU bigFromU128(u128 x) {
    BigU r;
    while (x != 0) {
        r.d.push_back(static_cast<u32>(x));
        x >>= 32;
    }
    return r;
}

BigU bigFromU64(u64 x) { return bigFromU128(x); }

int bigCmp(const BigU& a, const BigU& b) {
    if (a.d.size() != b.d.size()) return a.d.size() < b.d.size() ? -1 : 1;
    for (size_t i = a.d.size(); i-- > 0;) {
        if (a.d[i] != b.d[i]) return a.d[i] < b.d[i] ? -1 : 1;
    }
    return 0;
}

BigU bigAdd(const BigU& a, const BigU& b) {
    BigU r;
    const size_t n = std::max(a.d.size(), b.d.size()) + 1;
    r.d.resize(n);
    u64 carry = 0;
    for (size_t i = 0; i < n; ++i) {
        u64 s = carry;
        if (i < a.d.size()) s += a.d[i];
        if (i < b.d.size()) s += b.d[i];
        r.d[i] = static_cast<u32>(s);
        carry = s >> 32;
    }
    normU(r);
    return r;
}

// Requires a >= b.
BigU bigSub(const BigU& a, const BigU& b) {
    BigU r;
    r.d.resize(a.d.size());
    i64 borrow = 0;
    for (size_t i = 0; i < a.d.size(); ++i) {
        i64 s = static_cast<i64>(a.d[i]) - borrow;
        if (i < b.d.size()) s -= static_cast<i64>(b.d[i]);
        if (s < 0) {
            s += i64{1} << 32;
            borrow = 1;
        } else {
            borrow = 0;
        }
        r.d[i] = static_cast<u32>(s);
    }
    normU(r);
    return r;
}

BigU bigMul(const BigU& a, const BigU& b) {
    BigU r;
    if (a.d.empty() || b.d.empty()) return r;
    r.d.assign(a.d.size() + b.d.size() + 1, 0);
    for (size_t i = 0; i < a.d.size(); ++i) {
        u64 carry = 0;
        for (size_t j = 0; j < b.d.size(); ++j) {
            u64 cur = static_cast<u64>(r.d[i + j]) + static_cast<u64>(a.d[i]) * b.d[j] + carry;
            r.d[i + j] = static_cast<u32>(cur);
            carry = cur >> 32;
        }
        size_t k = i + b.d.size();
        while (carry != 0) {
            u64 cur = static_cast<u64>(r.d[k]) + carry;
            r.d[k] = static_cast<u32>(cur);
            carry = cur >> 32;
            ++k;
        }
    }
    normU(r);
    return r;
}

double bigToDouble(const BigU& a) {
    double x = 0;
    for (size_t i = a.d.size(); i-- > 0;) x = x * 4294967296.0 + static_cast<double>(a.d[i]);
    return x;
}

// ---------------------------------------------------------------------------
// Small string helpers
// ---------------------------------------------------------------------------
sv trimSp(sv s) {
    size_t b = 0, e = s.size();
    while (b < e && s[b] == ' ') ++b;
    while (e > b && s[e - 1] == ' ') --e;
    return s.substr(b, e - b);
}

bool allDigits(sv s) {
    if (s.empty()) return false;
    for (char c : s) {
        if (c < '0' || c > '9') return false;
    }
    return true;
}

bool isIdent(sv s) {
    if (s.empty()) return false;
    for (char c : s) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                        (c >= '0' && c <= '9') || c == '_';
        if (!ok) return false;
    }
    return true;
}

std::vector<sv> splitBy(sv s, char sep) {
    std::vector<sv> out;
    size_t start = 0;
    while (true) {
        const size_t p = s.find(sep, start);
        if (p == sv::npos) {
            out.push_back(s.substr(start));
            break;
        }
        out.push_back(s.substr(start, p - start));
        start = p + 1;
    }
    return out;
}

// ---------------------------------------------------------------------------
// Numbers. Values are stored exactly as integers scaled by 1e8.
// ---------------------------------------------------------------------------

// Unsigned body: digits with optional comma groups, optional '.' + 1..6 digits,
// optional trailing '%'.
bool parseUnsigned(sv t, i128& out) {
    bool pct = false;
    if (!t.empty() && t.back() == '%') {
        pct = true;
        t.remove_suffix(1);
    }
    sv ip = t;
    sv fp;
    const size_t dot = t.find('.');
    if (dot != sv::npos) {
        ip = t.substr(0, dot);
        fp = t.substr(dot + 1);
        if (fp.empty() || fp.size() > 6 || !allDigits(fp)) return false;
    }
    if (ip.empty()) return false;

    std::string digits;
    if (ip.find(',') == sv::npos) {
        digits.append(ip.data(), ip.size());
    } else {
        const std::vector<sv> groups = splitBy(ip, ',');
        for (size_t i = 0; i < groups.size(); ++i) {
            const size_t sz = groups[i].size();
            if (i == 0) {
                if (sz < 1 || sz > 3) return false;
            } else if (sz != 3) {
                return false;
            }
            digits.append(groups[i].data(), sz);
        }
    }
    if (digits.size() > 15 || !allDigits(digits)) return false;

    i128 X = 0;
    for (char c : digits) X = X * 10 + (c - '0');
    for (char c : fp) X = X * 10 + (c - '0');
    // value = X / 10^f, percent divides by 100, scale to 1e8 (exponent >= 0 always)
    const int e = 8 - static_cast<int>(fp.size()) - (pct ? 2 : 0);
    i128 scale = 1;
    for (int i = 0; i < e; ++i) scale *= 10;
    out = X * scale;
    return true;
}

std::optional<i128> parseNumber(sv field) {
    sv s = trimSp(field);
    if (s.empty()) return std::nullopt;
    i128 v = 0;
    if (s.front() == '(') {
        if (s.size() < 2 || s.back() != ')') return std::nullopt;
        if (!parseUnsigned(s.substr(1, s.size() - 2), v)) return std::nullopt;
        return -v;
    }
    bool neg = false;
    if (s.front() == '+' || s.front() == '-') {
        neg = s.front() == '-';
        s.remove_prefix(1);
    }
    if (!parseUnsigned(s, v)) return std::nullopt;
    return neg ? -v : v;
}

// Round p/q (q > 0) to an integer, half away from zero.
i128 roundDiv(i128 p, i128 q) {
    const bool neg = p < 0;
    const u128 ap = neg ? static_cast<u128>(-p) : static_cast<u128>(p);
    const u128 uq = static_cast<u128>(q);
    const u128 r = (2 * ap + uq) / (2 * uq);
    return neg ? -static_cast<i128>(r) : static_cast<i128>(r);
}

std::string u128ToStr(u128 x) {
    if (x == 0) return "0";
    char buf[48];
    int p = 48;
    while (x != 0) {
        buf[--p] = static_cast<char>('0' + static_cast<int>(x % 10));
        x /= 10;
    }
    return std::string(buf + p, static_cast<size_t>(48 - p));
}

// Format magnitude mag given at scale 1e4 (4 decimals, trailing zeros removed).
std::string fmtDec(bool neg, u128 mag) {
    if (mag == 0) neg = false;
    u128 ip = mag / 10000;
    u128 fp = mag % 10000;
    std::string s;
    if (neg) s.push_back('-');
    s += u128ToStr(ip);
    if (fp != 0) {
        char d[4];
        for (int i = 3; i >= 0; --i) {
            d[i] = static_cast<char>('0' + static_cast<int>(fp % 10));
            fp /= 10;
        }
        int len = 4;
        while (d[len - 1] == '0') --len;
        s.push_back('.');
        s.append(d, static_cast<size_t>(len));
    }
    return s;
}

// Smallest-error integer R with R = round_half_away(sqrt(V / K) * 1e4 ... ) i.e.
// the largest R >= 0 with (2R-1)^2 * K <= 4V (R = 0 always allowed).
// K = n(n-1)*1e8, V = n*sum(a^2) - (sum a)^2 (a = value * 1e8).
u128 findDevR(const BigU& V, u64 K) {
    const BigU rhs = bigMul(V, bigFromU64(4));
    const BigU Kb = bigFromU64(K);
    auto ok = [&](u128 R) -> bool {
        if (R == 0) return true;
        const BigU t = bigFromU128(2 * R - 1);
        const BigU lhs = bigMul(bigMul(t, t), Kb);
        return bigCmp(lhs, rhs) <= 0;
    };
    const double g = std::sqrt(bigToDouble(V) / static_cast<double>(K));
    const u128 guess = static_cast<u128>(g + 0.5);

    u128 lo = 0, hi = 0;
    if (ok(guess)) {
        lo = guess;
        u128 step = 1;
        while (true) {
            const u128 c = lo + step;
            if (!ok(c)) {
                hi = c;
                break;
            }
            lo = c;
            step <<= 1;
        }
    } else {
        hi = guess;
        u128 step = 1;
        while (true) {
            const u128 c = hi > step ? hi - step : 0;
            if (ok(c)) {
                lo = c;
                break;
            }
            hi = c;
            step <<= 1;
        }
    }
    while (hi - lo > 1) {
        const u128 mid = lo + (hi - lo) / 2;
        if (ok(mid)) {
            lo = mid;
        } else {
            hi = mid;
        }
    }
    return lo;
}

// ---------------------------------------------------------------------------
// Request
// ---------------------------------------------------------------------------
enum Kind {
    K_COUNT,
    K_PLAIN,  // plain column name, resolved to K_KEY
    K_KEY,
    K_FILLED,
    K_UNIQ,
    K_SUM,
    K_MEAN,
    K_MIN,
    K_MAX,
    K_MEDIAN,
    K_DEV,
    K_PN,
    K_FIRST,
    K_LAST
};

struct ItemSpec {
    Kind kind;
    std::string name;
    int N = 0;
    int col = -1;
};

struct Request {
    bool hasKey = false;
    std::vector<std::string> keyNames;
    std::vector<ItemSpec> items;
    std::vector<std::pair<size_t, bool>> sortKeys;  // item index, descending
    size_t top = 0;                                  // 0 = no limit
};

ItemSpec parseItem(sv t) {
    if (t.empty()) fail("REQUEST");
    const size_t lp = t.find('(');
    if (lp == sv::npos) {
        if (t == "count") return ItemSpec{K_COUNT, "", 0, -1};
        if (!isIdent(t)) fail("REQUEST");
        return ItemSpec{K_PLAIN, std::string(t), 0, -1};
    }
    if (t.back() != ')') fail("REQUEST");
    const sv fn = t.substr(0, lp);
    const sv arg = t.substr(lp + 1, t.size() - lp - 2);
    if (!isIdent(arg)) fail("REQUEST");

    ItemSpec it{K_COUNT, std::string(arg), 0, -1};
    if (fn == "filled") {
        it.kind = K_FILLED;
    } else if (fn == "uniq") {
        it.kind = K_UNIQ;
    } else if (fn == "sum") {
        it.kind = K_SUM;
    } else if (fn == "mean") {
        it.kind = K_MEAN;
    } else if (fn == "min") {
        it.kind = K_MIN;
    } else if (fn == "max") {
        it.kind = K_MAX;
    } else if (fn == "median") {
        it.kind = K_MEDIAN;
    } else if (fn == "dev") {
        it.kind = K_DEV;
    } else if (fn == "first") {
        it.kind = K_FIRST;
    } else if (fn == "last") {
        it.kind = K_LAST;
    } else if (fn.size() >= 2 && fn[0] == 'p' && allDigits(fn.substr(1))) {
        if (fn[1] == '0' && fn.size() > 2) fail("REQUEST");  // leading zero
        int N = 0;
        for (char c : fn.substr(1)) {
            N = N * 10 + (c - '0');
            if (N > 100) fail("REQUEST");
        }
        it.kind = K_PN;
        it.N = N;
    } else {
        fail("REQUEST");
    }
    return it;
}

Request parseRequest(sv line) {
    Request rq;
    const std::vector<sv> toks = splitBy(line, ' ');
    const size_t T = toks.size();
    size_t p = 0;

    if (p < T && toks[p] == "KEY") {
        if (p + 1 >= T) fail("REQUEST");
        for (sv nm : splitBy(toks[p + 1], ',')) {
            if (!isIdent(nm)) fail("REQUEST");
            rq.keyNames.emplace_back(nm);
        }
        rq.hasKey = true;
        p += 2;
    }

    if (p >= T || toks[p] != "SHOW") fail("REQUEST");
    ++p;
    if (p >= T) fail("REQUEST");
    for (sv t : splitBy(toks[p], ',')) rq.items.push_back(parseItem(t));
    ++p;

    if (p < T && toks[p] == "SORT") {
        ++p;
        if (p >= T) fail("REQUEST");
        for (sv k : splitBy(toks[p], ',')) {
            bool desc = false;
            if (!k.empty() && k[0] == '-') {
                desc = true;
                k.remove_prefix(1);
            }
            if (k.empty() || k[0] == '0' || !allDigits(k)) fail("REQUEST");
            size_t v = 0;
            for (char c : k) {
                v = v * 10 + static_cast<size_t>(c - '0');
                if (v > rq.items.size()) fail("REQUEST");
            }
            rq.sortKeys.emplace_back(v - 1, desc);
        }
        ++p;
    }

    if (p < T && toks[p] == "TOP") {
        ++p;
        if (p >= T) fail("REQUEST");
        const sv k = toks[p];
        if (k.empty() || k[0] == '0' || !allDigits(k)) fail("REQUEST");
        size_t v = 0;
        for (char c : k) {
            v = v * 10 + static_cast<size_t>(c - '0');
            if (v > 1000000) fail("REQUEST");
        }
        rq.top = v;
        ++p;
    }

    if (p != T) fail("REQUEST");
    return rq;
}

// ---------------------------------------------------------------------------
// CSV
// ---------------------------------------------------------------------------
bool parseCSV(sv s, std::vector<std::vector<std::string>>& recs) {
    size_t pos = 0;
    const size_t n = s.size();
    while (pos < n) {
        // empty record (empty line): skipped
        if (s[pos] == '\n') {
            ++pos;
            continue;
        }
        if (s[pos] == '\r' && pos + 1 < n && s[pos + 1] == '\n') {
            pos += 2;
            continue;
        }

        std::vector<std::string> fields;
        bool recDone = false;
        while (!recDone) {
            std::string f;
            if (pos < n && s[pos] == '"') {
                ++pos;
                bool closed = false;
                while (pos < n) {
                    const char c = s[pos];
                    if (c == '"') {
                        if (pos + 1 < n && s[pos + 1] == '"') {
                            f.push_back('"');
                            pos += 2;
                        } else {
                            ++pos;
                            closed = true;
                            break;
                        }
                    } else {
                        f.push_back(c);
                        ++pos;
                    }
                }
                if (!closed) return false;
                fields.push_back(std::move(f));
                if (pos >= n) {
                    recDone = true;
                } else if (s[pos] == ',') {
                    ++pos;
                } else if (s[pos] == '\n') {
                    ++pos;
                    recDone = true;
                } else if (s[pos] == '\r' && pos + 1 < n && s[pos + 1] == '\n') {
                    pos += 2;
                    recDone = true;
                } else {
                    return false;  // text after closing quote
                }
            } else {
                while (pos < n) {
                    const char c = s[pos];
                    if (c == ',' || c == '\n') break;
                    if (c == '\r' && pos + 1 < n && s[pos + 1] == '\n') break;
                    f.push_back(c);
                    ++pos;
                }
                fields.push_back(std::move(f));
                if (pos >= n) {
                    recDone = true;
                } else if (s[pos] == ',') {
                    ++pos;
                } else if (s[pos] == '\n') {
                    ++pos;
                    recDone = true;
                } else {
                    pos += 2;  // "\r\n"
                    recDone = true;
                }
            }
        }
        recs.push_back(std::move(fields));
    }
    return true;
}

// ---------------------------------------------------------------------------
// Groups, cells, output
// ---------------------------------------------------------------------------
struct Cell {
    bool miss = false;
    long long iv = 0;     // count / filled / uniq
    sv tv;                // key / first / last text
    i128 num = 0;         // numeric value = num / den (scale 1e8)
    i128 den = 1;
    BigU V;               // dev: variance numerator (scale 1e16 implied)
    u64 D = 0;            // dev: n(n-1)
};

void appendEscaped(std::string& out, sv s) {
    for (char c : s) {
        switch (c) {
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\\': out += "\\\\"; break;
            case '|': out += "\\|"; break;
            default: out.push_back(c); break;
        }
    }
}

void computeNumeric(const ItemSpec& it, const std::vector<size_t>& rows,
                    auto& text, Cell& c) {
    std::vector<i128> vals;
    vals.reserve(rows.size());
    for (size_t r : rows) {
        if (auto v = parseNumber(text(r, it.col))) vals.push_back(*v);
    }
    const size_t n = vals.size();
    switch (it.kind) {
        case K_SUM:
        case K_MEAN: {
            if (n == 0) {
                c.miss = true;
                return;
            }
            i128 s = 0;
            for (i128 v : vals) s += v;
            c.num = s;
            c.den = (it.kind == K_MEAN) ? static_cast<i128>(n) : 1;
            return;
        }
        case K_MIN: {
            if (n == 0) {
                c.miss = true;
                return;
            }
            c.num = *std::min_element(vals.begin(), vals.end());
            c.den = 1;
            return;
        }
        case K_MAX: {
            if (n == 0) {
                c.miss = true;
                return;
            }
            c.num = *std::max_element(vals.begin(), vals.end());
            c.den = 1;
            return;
        }
        case K_MEDIAN: {
            if (n == 0) {
                c.miss = true;
                return;
            }
            std::sort(vals.begin(), vals.end());
            if (n % 2 == 1) {
                c.num = vals[n / 2];
                c.den = 1;
            } else {
                c.num = vals[n / 2 - 1] + vals[n / 2];
                c.den = 2;
            }
            return;
        }
        case K_PN: {
            if (n == 0) {
                c.miss = true;
                return;
            }
            std::sort(vals.begin(), vals.end());
            u64 r = (static_cast<u64>(it.N) * n + 99) / 100;
            if (r < 1) r = 1;
            c.num = vals[r - 1];
            c.den = 1;
            return;
        }
        case K_DEV: {
            if (n < 2) {
                c.miss = true;
                return;
            }
            i128 A = 0;
            BigU B;
            for (i128 v : vals) {
                A += v;
                const u128 m = v < 0 ? static_cast<u128>(-v) : static_cast<u128>(v);
                const BigU mb = bigFromU128(m);
                B = bigAdd(B, bigMul(mb, mb));
            }
            const u128 am = A < 0 ? static_cast<u128>(-A) : static_cast<u128>(A);
            const BigU ab = bigFromU128(am);
            // V = n * sum(a^2) - (sum a)^2  >= 0
            c.V = bigSub(bigMul(B, bigFromU64(n)), bigMul(ab, ab));
            c.D = static_cast<u64>(n) * (n - 1);
            return;
        }
        default:
            return;
    }
}

Cell computeCell(const ItemSpec& it, const std::vector<size_t>& rows, auto& text) {
    Cell c;
    switch (it.kind) {
        case K_COUNT:
            c.iv = static_cast<long long>(rows.size());
            break;
        case K_KEY:
            if (rows.empty()) {
                c.miss = true;
            } else {
                c.tv = text(rows[0], it.col);
            }
            break;
        case K_FILLED:
            for (size_t r : rows) {
                if (!text(r, it.col).empty()) ++c.iv;
            }
            break;
        case K_UNIQ: {
            std::unordered_set<sv> seen;
            for (size_t r : rows) {
                const sv v = text(r, it.col);
                if (!v.empty()) seen.insert(v);
            }
            c.iv = static_cast<long long>(seen.size());
            break;
        }
        case K_FIRST: {
            c.miss = true;
            for (size_t r : rows) {
                const sv v = text(r, it.col);
                if (!v.empty()) {
                    c.tv = v;
                    c.miss = false;
                    break;
                }
            }
            break;
        }
        case K_LAST: {
            c.miss = true;
            for (size_t i = rows.size(); i-- > 0;) {
                const sv v = text(rows[i], it.col);
                if (!v.empty()) {
                    c.tv = v;
                    c.miss = false;
                    break;
                }
            }
            break;
        }
        default:
            computeNumeric(it, rows, text, c);
            break;
    }
    return c;
}

int cmpCell(Kind kind, const Cell& x, const Cell& y) {
    switch (kind) {
        case K_COUNT:
        case K_FILLED:
        case K_UNIQ:
            return x.iv < y.iv ? -1 : (x.iv > y.iv ? 1 : 0);
        case K_KEY:
        case K_FIRST:
        case K_LAST: {
            const int c = x.tv.compare(y.tv);
            return c < 0 ? -1 : (c > 0 ? 1 : 0);
        }
        case K_DEV:
            // compare V1/D1 with V2/D2 (exact squares of the deviations)
            return bigCmp(bigMul(x.V, bigFromU64(y.D)), bigMul(y.V, bigFromU64(x.D)));
        default: {
            const i128 l = x.num * y.den;
            const i128 r = y.num * x.den;
            return l < r ? -1 : (l > r ? 1 : 0);
        }
    }
}

void appendItem(std::string& out, Kind kind, const Cell& c) {
    switch (kind) {
        case K_COUNT:
        case K_FILLED:
        case K_UNIQ:
            out += std::to_string(c.iv);
            return;
        case K_KEY:
        case K_FIRST:
        case K_LAST:
            if (c.miss) {
                out.push_back('-');
            } else {
                appendEscaped(out, c.tv);
            }
            return;
        case K_DEV:
            if (c.miss) {
                out.push_back('-');
                return;
            }
            out += fmtDec(false, findDevR(c.V, c.D * 100000000ULL));
            return;
        default: {
            if (c.miss) {
                out.push_back('-');
                return;
            }
            const i128 R = roundDiv(c.num, c.den * 10000);
            const bool neg = R < 0;
            const u128 mag = neg ? static_cast<u128>(-R) : static_cast<u128>(R);
            out += fmtDec(neg, mag);
            return;
        }
    }
}

void run(const std::string& input, std::string& out) {
    const sv whole(input);
    const size_t nl = whole.find('\n');
    sv reqLine = nl == sv::npos ? whole : whole.substr(0, nl);
    const sv csvText = nl == sv::npos ? sv() : whole.substr(nl + 1);
    if (!reqLine.empty() && reqLine.back() == '\r') reqLine.remove_suffix(1);

    // 1. request syntax
    Request rq = parseRequest(reqLine);

    // 2. CSV
    std::vector<std::vector<std::string>> recs;
    if (!parseCSV(csvText, recs) || recs.empty()) fail("CSV");

    // 3. columns
    const size_t H = recs[0].size();
    std::unordered_map<sv, int> colIdx;
    for (size_t i = 0; i < H; ++i) {
        colIdx.emplace(trimSp(recs[0][i]), static_cast<int>(i));  // first one wins
    }
    auto findCol = [&colIdx](const std::string& name) -> int {
        const auto it = colIdx.find(sv(name));
        return it == colIdx.end() ? -1 : it->second;
    };

    std::vector<int> keyCols;
    for (const auto& kn : rq.keyNames) {
        const int c = findCol(kn);
        if (c < 0) fail("COLUMN");
        keyCols.push_back(c);
    }
    for (auto& it : rq.items) {
        if (it.kind == K_COUNT) continue;
        if (it.kind == K_PLAIN) {
            if (std::find(rq.keyNames.begin(), rq.keyNames.end(), it.name) == rq.keyNames.end()) {
                fail("COLUMN");
            }
            it.kind = K_KEY;
        }
        it.col = findCol(it.name);
        if (it.col < 0) fail("COLUMN");
    }

    // 4. field counts
    for (size_t i = 1; i < recs.size(); ++i) {
        if (recs[i].size() > H) fail("FIELDS");
    }

    const size_t R = recs.size() - 1;
    auto cellText = [&recs](size_t r, int c) -> sv {
        const auto& rec = recs[r + 1];
        const size_t uc = static_cast<size_t>(c);
        if (uc < rec.size()) return sv(rec[uc]);
        return sv();
    };

    // 5. groups (in order of first row)
    std::vector<std::vector<size_t>> groupRows;
    if (keyCols.empty()) {
        groupRows.emplace_back();
        groupRows[0].reserve(R);
        for (size_t r = 0; r < R; ++r) groupRows[0].push_back(r);
    } else {
        std::unordered_map<std::string, size_t> gid;
        std::string key;
        for (size_t r = 0; r < R; ++r) {
            key.clear();
            for (int c : keyCols) {
                const sv v = cellText(r, c);
                const u32 len = static_cast<u32>(v.size());
                for (int b = 0; b < 4; ++b) {
                    key.push_back(static_cast<char>((len >> (8 * b)) & 0xFFu));
                }
                key.append(v.data(), v.size());
            }
            const auto [it, inserted] = gid.try_emplace(key, groupRows.size());
            if (inserted) groupRows.emplace_back();
            groupRows[it->second].push_back(r);
        }
    }

    // 6. cells
    const size_t G = groupRows.size();
    const size_t K = rq.items.size();
    std::vector<std::vector<Cell>> cells(G);
    for (size_t g = 0; g < G; ++g) {
        cells[g].reserve(K);
        for (size_t k = 0; k < K; ++k) {
            cells[g].push_back(computeCell(rq.items[k], groupRows[g], cellText));
        }
    }

    // 7. sort (stable; missing values always last)
    std::vector<size_t> order(G);
    std::iota(order.begin(), order.end(), size_t{0});
    if (!rq.sortKeys.empty()) {
        std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) -> bool {
            for (const auto& sk : rq.sortKeys) {
                const size_t k = sk.first;
                const bool desc = sk.second;
                const Cell& x = cells[a][k];
                const Cell& y = cells[b][k];
                if (x.miss || y.miss) {
                    if (x.miss && y.miss) continue;
                    return y.miss;
                }
                const int c = cmpCell(rq.items[k].kind, x, y);
                if (c == 0) continue;
                return desc ? c > 0 : c < 0;
            }
            return false;
        });
    }

    // 8. output
    const size_t top = rq.top != 0 ? std::min(rq.top, G) : G;
    for (size_t i = 0; i < top; ++i) {
        const size_t g = order[i];
        for (size_t k = 0; k < K; ++k) {
            if (k != 0) out.push_back('|');
            appendItem(out, rq.items[k].kind, cells[g][k]);
        }
        out.push_back('\n');
    }
}

}  // namespace

int main() {
    std::ios::sync_with_stdio(false);
    const std::string input((std::istreambuf_iterator<char>(std::cin)),
                            std::istreambuf_iterator<char>());
    std::string out;
    try {
        run(input, out);
    } catch (const Fail& f) {
        out = std::string("ERROR ") + f.kind + "\n";
    }
    std::fwrite(out.data(), 1, out.size(), stdout);
    return 0;
}
