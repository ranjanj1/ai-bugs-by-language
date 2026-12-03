// Exact JSON tool: CANON, GET, MERGE, DIFF, SUM.
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

constexpr int kMaxDepth = 2000;
constexpr int kOff = 10600;   // decimal position p is stored at index p + kOff
constexpr int kSize = 21400;  // accumulator length; real positions stay within about +-10400

constexpr char kHex[] = "0123456789abcdef";

struct ParseError {};

inline bool isDig(char c) { return c >= '0' && c <= '9'; }

inline int hexVal(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

// Canonical number: value = sign * 0.d1d2...dn * 10^e, with d1 != 0 and dn != 0.
// Zero has an empty digit string (and is never negative).
struct Num {
    bool neg = false;
    std::string d;
    int e = 0;
};

bool sameNum(const Num& a, const Num& b) {
    return a.neg == b.neg && a.e == b.e && a.d == b.d;
}

struct Member;

struct Value {
    enum Kind : unsigned char { NUL, BOOL, NUM, STR, ARR, OBJ };
    Kind kind = NUL;
    bool b = false;
    Num num;
    std::string str;          // UTF-8; lone surrogates kept in their 3-byte form (WTF-8)
    std::vector<Value> arr;
    std::vector<Member> obj;  // sorted by key, keys unique
};

struct Member {
    std::string key;
    Value val;
};

// Builds the canonical number from sign, integer digits, fraction digits and exponent.
Num makeNum(bool neg, const std::string& intPart, const std::string& frac, long long ex) {
    std::string m = intPart + frac;
    long long q = ex - static_cast<long long>(frac.size());
    Num r;
    const std::size_t a = m.find_first_not_of('0');
    if (a == std::string::npos) return r;  // zero
    m.erase(0, a);
    const std::size_t b = m.find_last_not_of('0');
    const long long trailing = static_cast<long long>(m.size() - (b + 1));
    m.resize(b + 1);
    q += trailing;
    r.neg = neg;
    r.d = std::move(m);
    r.e = static_cast<int>(static_cast<long long>(r.d.size()) + q);
    return r;
}

void appendUtf8(std::string& o, std::uint32_t cp) {
    if (cp < 0x80) {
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

// Writes the canonical form of a number.
void appendNumber(std::string& out, const Num& n) {
    if (n.d.empty()) {
        out += '0';
        return;
    }
    if (n.neg) out += '-';
    const int len = static_cast<int>(n.d.size());
    const int e = n.e;
    if (e >= -5 && e <= 21) {
        if (e <= 0) {
            out += "0.";
            out.append(static_cast<std::size_t>(-e), '0');
            out += n.d;
        } else if (len <= e) {
            out += n.d;
            out.append(static_cast<std::size_t>(e - len), '0');
        } else {
            out.append(n.d, 0, static_cast<std::size_t>(e));
            out += '.';
            out.append(n.d, static_cast<std::size_t>(e), std::string::npos);
        }
    } else {
        out += n.d[0];
        if (len > 1) {
            out += '.';
            out.append(n.d, 1, std::string::npos);
        }
        out += 'e';
        const int x = e - 1;
        out += (x < 0) ? '-' : '+';
        out += std::to_string(x < 0 ? -x : x);
    }
}

// Appends the string content with the canonical escaping (no quotes).
void escapeInto(std::string& out, const std::string& s) {
    const std::size_t n = s.size();
    std::size_t i = 0;
    while (i < n) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if (c == 0xED && i + 2 < n) {
            const unsigned char c1 = static_cast<unsigned char>(s[i + 1]);
            if (c1 >= 0xA0 && c1 <= 0xBF) {
                const unsigned char c2 = static_cast<unsigned char>(s[i + 2]);
                const std::uint32_t cp = (static_cast<std::uint32_t>(c & 0x0F) << 12) |
                                         (static_cast<std::uint32_t>(c1 & 0x3F) << 6) |
                                         static_cast<std::uint32_t>(c2 & 0x3F);
                out += "\\u";
                out += kHex[(cp >> 12) & 0xF];
                out += kHex[(cp >> 8) & 0xF];
                out += kHex[(cp >> 4) & 0xF];
                out += kHex[cp & 0xF];
                i += 3;
                continue;
            }
        }
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    out += "\\u00";
                    out += kHex[c >> 4];
                    out += kHex[c & 0xF];
                } else {
                    out += static_cast<char>(c);
                }
                break;
        }
        ++i;
    }
}

void serialize(std::string& out, const Value& v) {
    switch (v.kind) {
        case Value::NUL:
            out += "null";
            break;
        case Value::BOOL:
            out += v.b ? "true" : "false";
            break;
        case Value::NUM:
            appendNumber(out, v.num);
            break;
        case Value::STR:
            out += '"';
            escapeInto(out, v.str);
            out += '"';
            break;
        case Value::ARR:
            out += '[';
            for (std::size_t i = 0; i < v.arr.size(); ++i) {
                if (i) out += ',';
                serialize(out, v.arr[i]);
            }
            out += ']';
            break;
        case Value::OBJ:
            out += '{';
            for (std::size_t i = 0; i < v.obj.size(); ++i) {
                if (i) out += ',';
                out += '"';
                escapeInto(out, v.obj[i].key);
                out += "\":";
                serialize(out, v.obj[i].val);
            }
            out += '}';
            break;
    }
}

// Sorts members by key; for equal keys the last occurrence wins.
void dedupeMembers(std::vector<Member>& ms) {
    std::stable_sort(ms.begin(), ms.end(),
                     [](const Member& x, const Member& y) { return x.key < y.key; });
    std::vector<Member> out;
    out.reserve(ms.size());
    for (std::size_t i = 0; i < ms.size(); ++i) {
        if (i + 1 < ms.size() && ms[i + 1].key == ms[i].key) continue;
        out.push_back(std::move(ms[i]));
    }
    ms.swap(out);
}

class Parser {
public:
    explicit Parser(std::string_view text) : s_(text) {}

    Value parseDocument() {
        Value v = parseValue(0);
        if (p_ != s_.size()) fail();
        return v;
    }

private:
    std::string_view s_;
    std::size_t p_ = 0;

    [[noreturn]] static void fail() { throw ParseError{}; }

    bool at(char c) const { return p_ < s_.size() && s_[p_] == c; }

    void skipSpaces() {
        while (p_ < s_.size() && s_[p_] == ' ') ++p_;
    }

    bool hex4(std::size_t pos, std::uint32_t& out) const {
        if (pos + 4 > s_.size()) return false;
        std::uint32_t v = 0;
        for (std::size_t k = 0; k < 4; ++k) {
            const int h = hexVal(s_[pos + k]);
            if (h < 0) return false;
            v = v * 16 + static_cast<std::uint32_t>(h);
        }
        out = v;
        return true;
    }

    void expectLiteral(std::string_view w) {
        if (s_.substr(p_, w.size()) != w) fail();
        p_ += w.size();
    }

    // Parses one value, consuming surrounding spaces.
    Value parseValue(int depth) {
        skipSpaces();
        if (p_ >= s_.size()) fail();
        Value v;
        const char c = s_[p_];
        if (c == '{') {
            if (depth + 1 > kMaxDepth) fail();
            ++p_;
            v.kind = Value::OBJ;
            skipSpaces();
            if (at('}')) {
                ++p_;
            } else {
                for (;;) {
                    skipSpaces();
                    if (!at('"')) fail();
                    Member m;
                    m.key = parseString();
                    skipSpaces();
                    if (!at(':')) fail();
                    ++p_;
                    m.val = parseValue(depth + 1);
                    v.obj.push_back(std::move(m));
                    skipSpaces();
                    if (at(',')) {
                        ++p_;
                        continue;
                    }
                    if (at('}')) {
                        ++p_;
                        break;
                    }
                    fail();
                }
                dedupeMembers(v.obj);
            }
        } else if (c == '[') {
            if (depth + 1 > kMaxDepth) fail();
            ++p_;
            v.kind = Value::ARR;
            skipSpaces();
            if (at(']')) {
                ++p_;
            } else {
                for (;;) {
                    v.arr.push_back(parseValue(depth + 1));
                    skipSpaces();
                    if (at(',')) {
                        ++p_;
                        continue;
                    }
                    if (at(']')) {
                        ++p_;
                        break;
                    }
                    fail();
                }
            }
        } else if (c == '"') {
            v.kind = Value::STR;
            v.str = parseString();
        } else if (c == '-' || isDig(c)) {
            v.kind = Value::NUM;
            v.num = parseNumber();
        } else if (c == 't') {
            expectLiteral("true");
            v.kind = Value::BOOL;
            v.b = true;
        } else if (c == 'f') {
            expectLiteral("false");
            v.kind = Value::BOOL;
            v.b = false;
        } else if (c == 'n') {
            expectLiteral("null");
            v.kind = Value::NUL;
        } else {
            fail();
        }
        skipSpaces();
        return v;
    }

    Num parseNumber() {
        const std::size_t start = p_;
        bool neg = false;
        if (at('-')) {
            neg = true;
            ++p_;
        }
        if (p_ >= s_.size()) fail();
        const std::size_t intStart = p_;
        if (s_[p_] == '0') {
            ++p_;
        } else if (s_[p_] >= '1' && s_[p_] <= '9') {
            while (p_ < s_.size() && isDig(s_[p_])) ++p_;
        } else {
            fail();
        }
        const std::string intPart(s_.substr(intStart, p_ - intStart));
        std::string frac;
        if (at('.')) {
            ++p_;
            const std::size_t fs = p_;
            while (p_ < s_.size() && isDig(s_[p_])) ++p_;
            if (p_ == fs) fail();
            frac = std::string(s_.substr(fs, p_ - fs));
        }
        long long ex = 0;
        if (at('e') || at('E')) {
            ++p_;
            bool eneg = false;
            if (at('+') || at('-')) {
                eneg = at('-');
                ++p_;
            }
            const std::size_t es = p_;
            while (p_ < s_.size() && isDig(s_[p_])) ++p_;
            const std::size_t nd = p_ - es;
            if (nd == 0 || nd > 4) fail();
            for (std::size_t i = es; i < p_; ++i) ex = ex * 10 + (s_[i] - '0');
            if (eneg) ex = -ex;
        }
        if (p_ - start > 400) fail();
        return makeNum(neg, intPart, frac, ex);
    }

    // Parses a string starting at the opening quote.
    std::string parseString() {
        ++p_;
        std::string out;
        for (;;) {
            if (p_ >= s_.size()) fail();
            const unsigned char c = static_cast<unsigned char>(s_[p_]);
            if (c == '"') {
                ++p_;
                return out;
            }
            if (c < 0x20) fail();
            if (c != '\\') {
                out += static_cast<char>(c);
                ++p_;
                continue;
            }
            if (p_ + 1 >= s_.size()) fail();
            const char e = s_[p_ + 1];
            p_ += 2;
            switch (e) {
                case '"': out += '"'; break;
                case '\\': out += '\\'; break;
                case '/': out += '/'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'u': {
                    std::uint32_t cp = 0;
                    if (!hex4(p_, cp)) fail();
                    p_ += 4;
                    if (cp >= 0xD800 && cp <= 0xDBFF && p_ + 6 <= s_.size() &&
                        s_[p_] == '\\' && s_[p_ + 1] == 'u') {
                        std::uint32_t lo = 0;
                        if (hex4(p_ + 2, lo) && lo >= 0xDC00 && lo <= 0xDFFF) {
                            cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                            p_ += 6;
                        }
                    }
                    appendUtf8(out, cp);
                    break;
                }
                default:
                    fail();
            }
        }
    }
};

Value parseText(std::string_view t) {
    Parser ps(t);
    return ps.parseDocument();
}

// Decodes a pointer into its reference tokens. Returns false if it is invalid.
bool decodePointer(std::string_view p, std::vector<std::string>& toks) {
    if (p.empty()) return true;
    if (p[0] != '/') return false;
    const std::size_t n = p.size();
    std::size_t i = 1;
    for (;;) {
        std::string tok;
        while (i < n && p[i] != '/') {
            if (p[i] == '~') {
                if (i + 1 < n && p[i + 1] == '0') {
                    tok += '~';
                } else if (i + 1 < n && p[i + 1] == '1') {
                    tok += '/';
                } else {
                    return false;
                }
                i += 2;
            } else {
                tok += p[i];
                ++i;
            }
        }
        toks.push_back(std::move(tok));
        if (i >= n) return true;
        ++i;  // skip '/'
    }
}

const Value* findPart(const Value& root, const std::vector<std::string>& toks) {
    const Value* cur = &root;
    for (const std::string& t : toks) {
        if (cur->kind == Value::OBJ) {
            auto it = std::lower_bound(cur->obj.begin(), cur->obj.end(), t,
                                       [](const Member& m, const std::string& k) { return m.key < k; });
            if (it == cur->obj.end() || it->key != t) return nullptr;
            cur = &it->val;
        } else if (cur->kind == Value::ARR) {
            if (t.empty() || t.size() > 18) return nullptr;
            if (t.size() > 1 && t[0] == '0') return nullptr;
            std::size_t idx = 0;
            for (char c : t) {
                if (!isDig(c)) return nullptr;
                idx = idx * 10 + static_cast<std::size_t>(c - '0');
            }
            if (idx >= cur->arr.size()) return nullptr;
            cur = &cur->arr[idx];
        } else {
            return nullptr;
        }
    }
    return cur;
}

void addMember(Value& obj, std::string key, Value val) {
    Member m;
    m.key = std::move(key);
    m.val = std::move(val);
    obj.obj.push_back(std::move(m));
}

// RFC 7396 merge patch. j may be null (treated as "nothing").
Value mergePatch(const Value* j, const Value& k) {
    if (k.kind != Value::OBJ) return k;
    static const std::vector<Member> kNone;
    const std::vector<Member>& jm = (j && j->kind == Value::OBJ) ? j->obj : kNone;
    Value res;
    res.kind = Value::OBJ;
    std::size_t i = 0;
    for (const Member& km : k.obj) {
        while (i < jm.size() && jm[i].key < km.key) {
            addMember(res, jm[i].key, jm[i].val);
            ++i;
        }
        const bool have = i < jm.size() && jm[i].key == km.key;
        if (have) {
            if (km.val.kind != Value::NUL) addMember(res, km.key, mergePatch(&jm[i].val, km.val));
            ++i;
        } else if (km.val.kind != Value::NUL) {
            addMember(res, km.key, mergePatch(nullptr, km.val));
        }
    }
    while (i < jm.size()) {
        addMember(res, jm[i].key, jm[i].val);
        ++i;
    }
    return res;
}

bool scalarEqual(const Value& a, const Value& b) {
    if (a.kind != b.kind) return false;
    switch (a.kind) {
        case Value::NUL: return true;
        case Value::BOOL: return a.b == b.b;
        case Value::NUM: return sameNum(a.num, b.num);
        case Value::STR: return a.str == b.str;
        default: return false;
    }
}

void diffRec(const Value& a, const Value& b, std::string& ptr, std::vector<std::string>& lines) {
    if (a.kind == Value::OBJ && b.kind == Value::OBJ) {
        std::size_t ia = 0, ib = 0;
        while (ia < a.obj.size() || ib < b.obj.size()) {
            if (ib >= b.obj.size() || (ia < a.obj.size() && a.obj[ia].key < b.obj[ib].key)) {
                const std::size_t len = ptr.size();
                ptr += '/';
                escapeInto(ptr, a.obj[ia].key);
                lines.push_back("-" + ptr);
                ptr.resize(len);
                ++ia;
            } else if (ia >= a.obj.size() || b.obj[ib].key < a.obj[ia].key) {
                const std::size_t len = ptr.size();
                ptr += '/';
                escapeInto(ptr, b.obj[ib].key);
                lines.push_back("+" + ptr);
                ptr.resize(len);
                ++ib;
            } else {
                const std::size_t len = ptr.size();
                ptr += '/';
                escapeInto(ptr, a.obj[ia].key);
                diffRec(a.obj[ia].val, b.obj[ib].val, ptr, lines);
                ptr.resize(len);
                ++ia;
                ++ib;
            }
        }
    } else if (a.kind == Value::ARR && b.kind == Value::ARR) {
        const std::size_t na = a.arr.size(), nb = b.arr.size();
        const std::size_t n = std::max(na, nb);
        for (std::size_t idx = 0; idx < n; ++idx) {
            const std::size_t len = ptr.size();
            ptr += '/';
            ptr += std::to_string(idx);
            if (idx < na && idx < nb) {
                diffRec(a.arr[idx], b.arr[idx], ptr, lines);
            } else if (idx < na) {
                lines.push_back("-" + ptr);
            } else {
                lines.push_back("+" + ptr);
            }
            ptr.resize(len);
        }
    } else if (!scalarEqual(a, b)) {
        lines.push_back("*" + ptr);
    }
}

// Exact sum accumulator: positive and negative digit sums per decimal position.
struct SumAcc {
    std::vector<long long> pos;
    std::vector<long long> neg;
    SumAcc() : pos(kSize, 0), neg(kSize, 0) {}
};

void collect(const Value& v, SumAcc& acc) {
    switch (v.kind) {
        case Value::NUM: {
            if (v.num.d.empty()) return;
            std::vector<long long>& arr = v.num.neg ? acc.neg : acc.pos;
            const int e = v.num.e;
            for (std::size_t i = 0; i < v.num.d.size(); ++i) {
                const int idx = e - 1 - static_cast<int>(i) + kOff;
                arr[static_cast<std::size_t>(idx)] += v.num.d[i] - '0';
            }
            return;
        }
        case Value::ARR:
            for (const Value& x : v.arr) collect(x, acc);
            return;
        case Value::OBJ:
            for (const Member& m : v.obj) collect(m.val, acc);
            return;
        default:
            return;
    }
}

std::string sumText(const SumAcc& acc) {
    const int total = kSize + 20;
    auto normalize = [total](const std::vector<long long>& src) {
        std::vector<int> dig(static_cast<std::size_t>(total), 0);
        long long carry = 0;
        for (int i = 0; i < kSize; ++i) {
            const long long v = src[static_cast<std::size_t>(i)] + carry;
            dig[static_cast<std::size_t>(i)] = static_cast<int>(v % 10);
            carry = v / 10;
        }
        for (int i = kSize; i < total; ++i) {
            dig[static_cast<std::size_t>(i)] = static_cast<int>(carry % 10);
            carry /= 10;
        }
        return dig;
    };
    const std::vector<int> P = normalize(acc.pos);
    const std::vector<int> N = normalize(acc.neg);

    int cmp = 0;
    for (int i = total - 1; i >= 0; --i) {
        const auto u = static_cast<std::size_t>(i);
        if (P[u] != N[u]) {
            cmp = P[u] > N[u] ? 1 : -1;
            break;
        }
    }
    if (cmp == 0) return "0";

    const bool neg = cmp < 0;
    const std::vector<int>& big = neg ? N : P;
    const std::vector<int>& small = neg ? P : N;
    std::vector<int> R(static_cast<std::size_t>(total), 0);
    int borrow = 0;
    for (int i = 0; i < total; ++i) {
        const auto u = static_cast<std::size_t>(i);
        int v = big[u] - small[u] - borrow;
        if (v < 0) {
            v += 10;
            borrow = 1;
        } else {
            borrow = 0;
        }
        R[u] = v;
    }

    int hi = -1, lo = -1;
    for (int i = 0; i < total; ++i) {
        if (R[static_cast<std::size_t>(i)] != 0) {
            if (lo < 0) lo = i;
            hi = i;
        }
    }
    if (hi < 0) return "0";

    Num r;
    r.neg = neg;
    r.e = hi - kOff + 1;
    r.d.reserve(static_cast<std::size_t>(hi - lo + 1));
    for (int i = hi; i >= lo; --i) r.d += static_cast<char>('0' + R[static_cast<std::size_t>(i)]);
    std::string out;
    appendNumber(out, r);
    return out;
}

std::vector<std::string> splitTabs(const std::string& line) {
    std::vector<std::string> r;
    std::size_t st = 0;
    for (;;) {
        const std::size_t t = line.find('\t', st);
        if (t == std::string::npos) {
            r.push_back(line.substr(st));
            break;
        }
        r.push_back(line.substr(st, t - st));
        st = t + 1;
    }
    return r;
}

// Runs one command; throws ParseError when a JSON text is invalid.
std::string run(const std::vector<std::string>& f) {
    auto fld = [&f](std::size_t i) -> std::string_view {
        return i < f.size() ? std::string_view(f[i]) : std::string_view();
    };
    const std::string& cmd = f[0];
    std::string out;
    if (cmd == "CANON") {
        Value j = parseText(fld(1));
        serialize(out, j);
    } else if (cmd == "GET") {
        Value j = parseText(fld(2));
        std::vector<std::string> toks;
        if (!decodePointer(fld(1), toks)) return "NONE";
        const Value* part = findPart(j, toks);
        if (!part) return "NONE";
        serialize(out, *part);
    } else if (cmd == "MERGE") {
        Value j = parseText(fld(1));
        Value k = parseText(fld(2));
        Value r = mergePatch(&j, k);
        serialize(out, r);
    } else if (cmd == "DIFF") {
        Value j = parseText(fld(1));
        Value k = parseText(fld(2));
        std::vector<std::string> lines;
        std::string ptr;
        diffRec(j, k, ptr, lines);
        if (lines.empty()) return "SAME";
        for (std::size_t i = 0; i < lines.size(); ++i) {
            if (i) out += '\n';
            out += lines[i];
        }
    } else if (cmd == "SUM") {
        Value j = parseText(fld(1));
        SumAcc acc;
        collect(j, acc);
        out = sumText(acc);
    } else {
        return "ERROR";
    }
    return out;
}

}  // namespace

int main() {
    std::ios::sync_with_stdio(false);
    std::string line;
    std::string out;
    while (std::getline(std::cin, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        const std::vector<std::string> f = splitTabs(line);
        std::string res;
        try {
            res = run(f);
        } catch (const ParseError&) {
            res = "ERROR";
        }
        out += res;
        out += '\n';
    }
    std::fwrite(out.data(), 1, out.size(), stdout);
    return 0;
}
