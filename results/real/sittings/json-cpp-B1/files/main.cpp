// JSON tool: CANON, GET, MERGE, DIFF, SUM with exact number arithmetic.
#include <algorithm>
#include <climits>
#include <cstdint>
#include <iostream>
#include <map>
#include <numeric>
#include <string>
#include <vector>

using namespace std;
using u32 = u32string;
using ll = long long;

static const ll BASE = 1000000000LL;

// Exact number: value = (neg ? -1 : 1) * digits * 10^exp.
// digits has no leading or trailing zeros; zero is digits == "" (neg == false, exp == 0).
struct Num {
    bool neg = false;
    string digits;
    ll exp = 0;
};

enum Kind : unsigned char { NUL, BOOL, NUM, STR, ARR, OBJ };

struct Val {
    Kind kind = NUL;
    bool b = false;
    Num n;
    u32 s;
    vector<Val> items;  // array elements, or object values (parallel to keys)
    vector<u32> keys;   // object member names, sorted by code point, unique
};

// ---------------- UTF-8 helpers ----------------

static char32_t decodeUtf8At(const string& t, size_t& p) {
    unsigned char c = (unsigned char)t[p];
    int len;
    char32_t cp;
    if (c >= 0xF0) { len = 4; cp = c & 0x07; }
    else if (c >= 0xE0) { len = 3; cp = c & 0x0F; }
    else if (c >= 0xC0) { len = 2; cp = c & 0x1F; }
    else { p++; return c; }
    p++;
    for (int i = 1; i < len; i++) {
        if (p < t.size() && ((unsigned char)t[p] & 0xC0) == 0x80) {
            cp = (cp << 6) | ((unsigned char)t[p] & 0x3F);
            p++;
        } else {
            break;
        }
    }
    return cp;
}

static void putUtf8(string& o, uint32_t c) {
    if (c < 0x80) {
        o += char(c);
    } else if (c < 0x800) {
        o += char(0xC0 | (c >> 6));
        o += char(0x80 | (c & 0x3F));
    } else if (c < 0x10000) {
        o += char(0xE0 | (c >> 12));
        o += char(0x80 | ((c >> 6) & 0x3F));
        o += char(0x80 | (c & 0x3F));
    } else {
        o += char(0xF0 | (c >> 18));
        o += char(0x80 | ((c >> 12) & 0x3F));
        o += char(0x80 | ((c >> 6) & 0x3F));
        o += char(0x80 | (c & 0x3F));
    }
}

static u32 toU32(const string& s) {
    u32 r;
    size_t p = 0;
    while (p < s.size()) r.push_back(decodeUtf8At(s, p));
    return r;
}

static void appendU4(string& o, uint32_t c) {
    static const char* hx = "0123456789abcdef";
    o += "\\u";
    o += hx[(c >> 12) & 15];
    o += hx[(c >> 8) & 15];
    o += hx[(c >> 4) & 15];
    o += hx[c & 15];
}

// ---------------- Parser ----------------

static bool isDig(char c) { return c >= '0' && c <= '9'; }

static void skipWs(const string& t, size_t& p) {
    while (p < t.size() && t[p] == ' ') p++;
}

static bool hex4(const string& t, size_t at, uint32_t& v) {
    if (at + 4 > t.size()) return false;
    v = 0;
    for (size_t i = 0; i < 4; i++) {
        char c = t[at + i];
        uint32_t d;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
        else return false;
        v = v * 16 + d;
    }
    return true;
}

static bool parseString(const string& t, size_t& p, u32& out) {
    // t[p] == '"'
    p++;
    out.clear();
    while (true) {
        if (p >= t.size()) return false;
        unsigned char c = (unsigned char)t[p];
        if (c == '"') { p++; return true; }
        if (c < 0x20) return false;
        if (c != '\\') {
            if (c < 0x80) { out.push_back(c); p++; }
            else out.push_back(decodeUtf8At(t, p));
            continue;
        }
        p++;
        if (p >= t.size()) return false;
        char e = t[p++];
        switch (e) {
            case '"': out.push_back(U'"'); break;
            case '\\': out.push_back(U'\\'); break;
            case '/': out.push_back(U'/'); break;
            case 'b': out.push_back(U'\b'); break;
            case 'f': out.push_back(U'\f'); break;
            case 'n': out.push_back(U'\n'); break;
            case 'r': out.push_back(U'\r'); break;
            case 't': out.push_back(U'\t'); break;
            case 'u': {
                uint32_t cu;
                if (!hex4(t, p, cu)) return false;
                p += 4;
                if (cu >= 0xD800 && cu <= 0xDBFF && p + 6 <= t.size() &&
                    t[p] == '\\' && t[p + 1] == 'u') {
                    uint32_t lo;
                    if (hex4(t, p + 2, lo) && lo >= 0xDC00 && lo <= 0xDFFF) {
                        p += 6;
                        out.push_back(char32_t(0x10000 + ((cu - 0xD800) << 10) + (lo - 0xDC00)));
                        break;
                    }
                }
                out.push_back(char32_t(cu));  // lone surrogates kept as-is
                break;
            }
            default:
                return false;
        }
    }
}

static void makeNum(bool neg, const string& all, ll k, Num& out) {
    size_t a = all.find_first_not_of('0');
    if (a == string::npos) {
        out = Num();
        return;
    }
    size_t b = all.find_last_not_of('0');
    out.neg = neg;
    out.digits = all.substr(a, b - a + 1);
    out.exp = k + (ll)(all.size() - 1 - b);
}

static bool parseNumber(const string& t, size_t& p, Num& out) {
    bool neg = false;
    if (t[p] == '-') { neg = true; p++; }
    if (p >= t.size() || !isDig(t[p])) return false;
    size_t intStart = p;
    if (t[p] == '0') {
        p++;
    } else {
        while (p < t.size() && isDig(t[p])) p++;
    }
    string all = t.substr(intStart, p - intStart);
    ll fracLen = 0;
    if (p < t.size() && t[p] == '.') {
        p++;
        if (p >= t.size() || !isDig(t[p])) return false;
        size_t fs = p;
        while (p < t.size() && isDig(t[p])) p++;
        all.append(t, fs, p - fs);
        fracLen = (ll)(p - fs);
    }
    ll X = 0;
    if (p < t.size() && (t[p] == 'e' || t[p] == 'E')) {
        p++;
        bool eneg = false;
        if (p < t.size() && (t[p] == '+' || t[p] == '-')) {
            eneg = t[p] == '-';
            p++;
        }
        if (p >= t.size() || !isDig(t[p])) return false;
        while (p < t.size() && isDig(t[p])) {
            if (X < 1000000000000LL) X = X * 10 + (t[p] - '0');
            p++;
        }
        if (eneg) X = -X;
    }
    makeNum(neg, all, X - fracLen, out);
    return true;
}

// Sorts object members by name and keeps only the last value for each name.
static void sortDedupe(Val& v) {
    size_t n = v.keys.size();
    vector<size_t> idx(n);
    iota(idx.begin(), idx.end(), 0);
    stable_sort(idx.begin(), idx.end(), [&](size_t a, size_t b) { return v.keys[a] < v.keys[b]; });
    vector<u32> nk;
    vector<Val> nv;
    nk.reserve(n);
    nv.reserve(n);
    for (size_t i = 0; i < n; i++) {
        if (i + 1 < n && v.keys[idx[i]] == v.keys[idx[i + 1]]) continue;  // a later duplicate follows
        nk.push_back(std::move(v.keys[idx[i]]));
        nv.push_back(std::move(v.items[idx[i]]));
    }
    v.keys = std::move(nk);
    v.items = std::move(nv);
}

static bool parseValue(const string& t, size_t& p, Val& v) {
    skipWs(t, p);
    if (p >= t.size()) return false;
    char c = t[p];
    if (c == '{') {
        p++;
        v.kind = OBJ;
        skipWs(t, p);
        if (p < t.size() && t[p] == '}') { p++; return true; }
        while (true) {
            skipWs(t, p);
            if (p >= t.size() || t[p] != '"') return false;
            u32 key;
            if (!parseString(t, p, key)) return false;
            skipWs(t, p);
            if (p >= t.size() || t[p] != ':') return false;
            p++;
            Val child;
            if (!parseValue(t, p, child)) return false;
            v.keys.push_back(std::move(key));
            v.items.push_back(std::move(child));
            skipWs(t, p);
            if (p >= t.size()) return false;
            if (t[p] == ',') { p++; continue; }
            if (t[p] == '}') { p++; break; }
            return false;
        }
        sortDedupe(v);
        return true;
    }
    if (c == '[') {
        p++;
        v.kind = ARR;
        skipWs(t, p);
        if (p < t.size() && t[p] == ']') { p++; return true; }
        while (true) {
            Val child;
            if (!parseValue(t, p, child)) return false;
            v.items.push_back(std::move(child));
            skipWs(t, p);
            if (p >= t.size()) return false;
            if (t[p] == ',') { p++; continue; }
            if (t[p] == ']') { p++; return true; }
            return false;
        }
    }
    if (c == '"') {
        v.kind = STR;
        return parseString(t, p, v.s);
    }
    if (c == 't' && t.compare(p, 4, "true") == 0) {
        p += 4;
        v.kind = BOOL;
        v.b = true;
        return true;
    }
    if (c == 'f' && t.compare(p, 5, "false") == 0) {
        p += 5;
        v.kind = BOOL;
        v.b = false;
        return true;
    }
    if (c == 'n' && t.compare(p, 4, "null") == 0) {
        p += 4;
        v.kind = NUL;
        return true;
    }
    if (c == '-' || isDig(c)) {
        v.kind = NUM;
        return parseNumber(t, p, v.n);
    }
    return false;
}

static bool parseText(const string& t, Val& out) {
    size_t p = 0;
    if (!parseValue(t, p, out)) return false;
    skipWs(t, p);
    return p == t.size();
}

// ---------------- Output ----------------

static void appendNum(string& out, const Num& n) {
    if (n.digits.empty()) {
        out += '0';
        return;
    }
    if (n.neg) out += '-';
    const string& D = n.digits;
    ll len = (ll)D.size();
    ll e = len + n.exp;  // value = 0.D * 10^e
    if (e >= -5 && e <= 21) {
        if (e <= 0) {
            out += "0.";
            out.append((size_t)(-e), '0');
            out += D;
        } else if (len <= e) {
            out += D;
            out.append((size_t)(e - len), '0');
        } else {
            out.append(D, 0, (size_t)e);
            out += '.';
            out.append(D, (size_t)e, string::npos);
        }
    } else {
        out += D[0];
        if (len > 1) {
            out += '.';
            out.append(D, 1, string::npos);
        }
        out += 'e';
        ll x = e - 1;
        out += (x < 0) ? '-' : '+';
        out += to_string(x < 0 ? -x : x);
    }
}

static void appendStr(string& out, const u32& s) {
    out += '"';
    for (char32_t c : s) {
        switch (c) {
            case U'"': out += "\\\""; break;
            case U'\\': out += "\\\\"; break;
            case U'\b': out += "\\b"; break;
            case U'\f': out += "\\f"; break;
            case U'\n': out += "\\n"; break;
            case U'\r': out += "\\r"; break;
            case U'\t': out += "\\t"; break;
            default:
                if (c < 0x20 || (c >= 0xD800 && c <= 0xDFFF)) appendU4(out, c);
                else putUtf8(out, c);
        }
    }
    out += '"';
}

static void appendCanon(string& out, const Val& v) {
    switch (v.kind) {
        case NUL: out += "null"; break;
        case BOOL: out += v.b ? "true" : "false"; break;
        case NUM: appendNum(out, v.n); break;
        case STR: appendStr(out, v.s); break;
        case ARR:
            out += '[';
            for (size_t i = 0; i < v.items.size(); i++) {
                if (i) out += ',';
                appendCanon(out, v.items[i]);
            }
            out += ']';
            break;
        case OBJ:
            out += '{';
            for (size_t i = 0; i < v.items.size(); i++) {
                if (i) out += ',';
                appendStr(out, v.keys[i]);
                out += ':';
                appendCanon(out, v.items[i]);
            }
            out += '}';
            break;
    }
}

// ---------------- GET ----------------

static bool unescapePtrSeg(const string& raw, string& out) {
    out.clear();
    for (size_t i = 0; i < raw.size(); i++) {
        if (raw[i] == '~') {
            if (i + 1 >= raw.size()) return false;
            if (raw[i + 1] == '0') out += '~';
            else if (raw[i + 1] == '1') out += '/';
            else return false;
            i++;
        } else {
            out += raw[i];
        }
    }
    return true;
}

static const Val* getPtr(const Val& root, const string& ptr) {
    if (ptr.empty()) return &root;
    if (ptr[0] != '/') return nullptr;
    const Val* cur = &root;
    size_t p = 1;
    while (true) {
        size_t q = ptr.find('/', p);
        string raw = ptr.substr(p, q == string::npos ? string::npos : q - p);
        string name;
        if (!unescapePtrSeg(raw, name)) return nullptr;
        if (cur->kind == OBJ) {
            u32 key = toU32(name);
            auto it = lower_bound(cur->keys.begin(), cur->keys.end(), key);
            if (it == cur->keys.end() || *it != key) return nullptr;
            cur = &cur->items[(size_t)(it - cur->keys.begin())];
        } else if (cur->kind == ARR) {
            if (name.empty() || name.size() > 18) return nullptr;
            if (name.size() > 1 && name[0] == '0') return nullptr;
            ll idx = 0;
            for (char c : name) {
                if (!isDig(c)) return nullptr;
                idx = idx * 10 + (c - '0');
            }
            if (idx >= (ll)cur->items.size()) return nullptr;
            cur = &cur->items[(size_t)idx];
        } else {
            return nullptr;
        }
        if (q == string::npos) break;
        p = q + 1;
    }
    return cur;
}

// ---------------- MERGE ----------------

static Val mergePatch(Val target, const Val& patch) {
    if (patch.kind != OBJ) return patch;
    if (target.kind != OBJ) {
        Val empty;
        empty.kind = OBJ;
        target = std::move(empty);
    }
    map<u32, Val> m;
    for (size_t i = 0; i < target.keys.size(); i++) {
        m.emplace(std::move(target.keys[i]), std::move(target.items[i]));
    }
    for (size_t i = 0; i < patch.keys.size(); i++) {
        const u32& key = patch.keys[i];
        if (patch.items[i].kind == NUL) {
            m.erase(key);
        } else {
            Val base;
            auto it = m.find(key);
            if (it != m.end()) base = std::move(it->second);
            m[key] = mergePatch(std::move(base), patch.items[i]);
        }
    }
    Val r;
    r.kind = OBJ;
    r.keys.reserve(m.size());
    r.items.reserve(m.size());
    for (auto& kv : m) {
        r.keys.push_back(kv.first);
        r.items.push_back(std::move(kv.second));
    }
    return r;
}

// ---------------- DIFF ----------------

static void appendPtrSeg(string& o, const u32& name) {
    for (char32_t c : name) {
        if (c == U'/') o += "~1";
        else if (c == U'~') o += "~0";
        else if (c >= 0xD800 && c <= 0xDFFF) appendU4(o, c);
        else putUtf8(o, c);
    }
}

static bool scalarEq(const Val& a, const Val& b) {
    if (a.kind != b.kind) return false;
    switch (a.kind) {
        case NUL: return true;
        case BOOL: return a.b == b.b;
        case NUM: return a.n.neg == b.n.neg && a.n.exp == b.n.exp && a.n.digits == b.n.digits;
        case STR: return a.s == b.s;
        default: return false;
    }
}

static void emitLine(string& out, char sign, const string& ptr) {
    out += sign;
    out += ptr;
    out += '\n';
}

static void diffRec(const Val& a, const Val& b, string& ptr, string& out) {
    if (a.kind == OBJ && b.kind == OBJ) {
        size_t na = a.keys.size(), nb = b.keys.size();
        size_t i = 0, j = 0;
        while (i < na || j < nb) {
            bool onlyA = i < na && (j >= nb || a.keys[i] < b.keys[j]);
            bool onlyB = !onlyA && j < nb && (i >= na || b.keys[j] < a.keys[i]);
            size_t old = ptr.size();
            if (onlyA) {
                ptr += '/';
                appendPtrSeg(ptr, a.keys[i]);
                emitLine(out, '-', ptr);
                i++;
            } else if (onlyB) {
                ptr += '/';
                appendPtrSeg(ptr, b.keys[j]);
                emitLine(out, '+', ptr);
                j++;
            } else {
                ptr += '/';
                appendPtrSeg(ptr, a.keys[i]);
                diffRec(a.items[i], b.items[j], ptr, out);
                i++;
                j++;
            }
            ptr.resize(old);
        }
    } else if (a.kind == ARR && b.kind == ARR) {
        size_t na = a.items.size(), nb = b.items.size();
        size_t n = max(na, nb);
        for (size_t i = 0; i < n; i++) {
            size_t old = ptr.size();
            ptr += '/';
            ptr += to_string(i);
            if (i < na && i < nb) diffRec(a.items[i], b.items[i], ptr, out);
            else if (i < na) emitLine(out, '-', ptr);
            else emitLine(out, '+', ptr);
            ptr.resize(old);
        }
    } else if (!scalarEq(a, b)) {
        emitLine(out, '*', ptr);
    }
}

// ---------------- SUM ----------------

static void collectNums(const Val& v, vector<const Num*>& out) {
    if (v.kind == NUM) {
        out.push_back(&v.n);
    } else if (v.kind == ARR || v.kind == OBJ) {
        for (const Val& c : v.items) collectNums(c, out);
    }
}

// Propagates carries so every limb is in [0, BASE).
static void normalizeLimbs(vector<ll>& a) {
    ll carry = 0;
    for (size_t i = 0; i < a.size(); i++) {
        ll v = a[i] + carry;
        a[i] = v % BASE;
        carry = v / BASE;
    }
    while (carry) {
        a.push_back(carry % BASE);
        carry /= BASE;
    }
}

static int cmpLimbs(const vector<ll>& A, const vector<ll>& B) {
    for (size_t i = A.size(); i-- > 0;) {
        if (A[i] != B[i]) return A[i] < B[i] ? -1 : 1;
    }
    return 0;
}

static void sumCanon(const vector<const Num*>& nums, string& out) {
    ll base = LLONG_MAX, top = LLONG_MIN;
    bool any = false;
    for (const Num* n : nums) {
        if (n->digits.empty()) continue;
        any = true;
        base = min(base, n->exp);
        top = max(top, n->exp + (ll)n->digits.size());
    }
    if (!any) {
        out += '0';
        return;
    }
    size_t L = (size_t)((top - base) / 9) + 4;
    vector<ll> P(L, 0), N(L, 0);
    for (const Num* n : nums) {
        if (n->digits.empty()) continue;
        ll pos = n->exp - base;
        size_t q = (size_t)(pos / 9);
        int r = (int)(pos % 9);
        string T = n->digits + string((size_t)r, '0');
        vector<ll>& acc = n->neg ? N : P;
        ll len = (ll)T.size();
        for (ll g = 0; len - 9 * g > 0; g++) {
            ll end = len - 9 * g;
            ll start = max(0LL, end - 9);
            ll v = 0;
            for (ll k = start; k < end; k++) v = v * 10 + (T[(size_t)k] - '0');
            acc[q + (size_t)g] += v;
        }
    }
    normalizeLimbs(P);
    normalizeLimbs(N);
    size_t M = max(P.size(), N.size());
    P.resize(M, 0);
    N.resize(M, 0);
    bool neg = cmpLimbs(P, N) < 0;
    const vector<ll>& big = neg ? N : P;
    const vector<ll>& small = neg ? P : N;
    vector<ll> R(M, 0);
    ll borrow = 0;
    for (size_t i = 0; i < M; i++) {
        ll v = big[i] - small[i] - borrow;
        if (v < 0) {
            v += BASE;
            borrow = 1;
        } else {
            borrow = 0;
        }
        R[i] = v;
    }
    size_t topIdx = M;
    while (topIdx > 0 && R[topIdx - 1] == 0) topIdx--;
    string ds;
    if (topIdx == 0) {
        ds = "0";
    } else {
        ds = to_string(R[topIdx - 1]);
        for (size_t i = topIdx - 1; i-- > 0;) {
            string piece = to_string(R[i]);
            ds.append(9 - piece.size(), '0');
            ds += piece;
        }
    }
    Num num;
    makeNum(neg, ds, base, num);
    appendNum(out, num);
}

// ---------------- Main ----------------

int main() {
    ios::sync_with_stdio(false);
    cin.tie(nullptr);
    string out;
    string line;
    while (getline(cin, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;

        vector<string> f;
        size_t s = 0;
        while (true) {
            size_t t = line.find('\t', s);
            if (t == string::npos) {
                f.push_back(line.substr(s));
                break;
            }
            f.push_back(line.substr(s, t - s));
            s = t + 1;
        }
        auto arg = [&](size_t i) -> string { return i < f.size() ? f[i] : string(); };
        const string& cmd = f[0];

        if (cmd == "CANON") {
            Val j;
            if (!parseText(arg(1), j)) {
                out += "ERROR\n";
            } else {
                appendCanon(out, j);
                out += '\n';
            }
        } else if (cmd == "GET") {
            Val j;
            if (!parseText(arg(2), j)) {
                out += "ERROR\n";
            } else {
                const Val* r = getPtr(j, arg(1));
                if (!r) {
                    out += "NONE\n";
                } else {
                    appendCanon(out, *r);
                    out += '\n';
                }
            }
        } else if (cmd == "MERGE") {
            Val j, k;
            if (!parseText(arg(1), j) || !parseText(arg(2), k)) {
                out += "ERROR\n";
            } else {
                Val r = mergePatch(std::move(j), k);
                appendCanon(out, r);
                out += '\n';
            }
        } else if (cmd == "DIFF") {
            Val j, k;
            if (!parseText(arg(1), j) || !parseText(arg(2), k)) {
                out += "ERROR\n";
            } else {
                string body;
                string ptr;
                diffRec(j, k, ptr, body);
                if (body.empty()) out += "SAME\n";
                else out += body;
            }
        } else if (cmd == "SUM") {
            Val j;
            if (!parseText(arg(1), j)) {
                out += "ERROR\n";
            } else {
                vector<const Num*> nums;
                collectNums(j, nums);
                sumCanon(nums, out);
                out += '\n';
            }
        } else {
            out += "ERROR\n";
        }
    }
    cout << out;
    return 0;
}
