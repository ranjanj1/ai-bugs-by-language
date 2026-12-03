#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace std;

// ---------------------------------------------------------------------------
// Values and errors
// ---------------------------------------------------------------------------

enum ErrC { E_NUM, E_VALUE, E_DIV0, E_CYCLE, E_SYNTAX };
enum VK { V_NUM, V_TEXT, V_BOOL, V_EMPTY, V_ERR };

static const char* errStr(ErrC e) {
    switch (e) {
        case E_NUM: return "#NUM!";
        case E_VALUE: return "#VALUE!";
        case E_DIV0: return "#DIV/0!";
        case E_CYCLE: return "#CYCLE!";
        default: return "#SYNTAX!";
    }
}

struct Value {
    VK k = V_EMPTY;
    int64_t n = 0;  // number, bool (0/1), or error code
    string s;       // text
};

static Value mkNum(int64_t x) { Value v; v.k = V_NUM; v.n = x; return v; }
static Value mkBool(bool b) { Value v; v.k = V_BOOL; v.n = b ? 1 : 0; return v; }
static Value mkText(string s) { Value v; v.k = V_TEXT; v.s = std::move(s); return v; }
static Value mkErr(ErrC e) { Value v; v.k = V_ERR; v.n = (int64_t)e; return v; }

static Value fromI128(__int128 r) {
    if (r < (__int128)INT64_MIN || r > (__int128)INT64_MAX) return mkErr(E_NUM);
    return mkNum((int64_t)r);
}

// 0 = not whole-number form, 1 = ok (out set), 2 = whole-number form but out of range
static int parseWhole(const string& s, int64_t& out) {
    size_t n = s.size(), i = 0;
    bool neg = false;
    if (i < n && s[i] == '-') { neg = true; i++; }
    if (i >= n) return 0;
    for (size_t j = i; j < n; j++)
        if (s[j] < '0' || s[j] > '9') return 0;
    const __int128 LIM = (__int128)1 << 64;
    __int128 mag = 0;
    for (size_t j = i; j < n; j++) {
        mag = mag * 10 + (s[j] - '0');
        if (mag > LIM) mag = LIM;
    }
    if (neg) {
        if (mag > ((__int128)1 << 63)) return 2;
        out = (int64_t)(-mag);
    } else {
        if (mag > (((__int128)1 << 63) - 1)) return 2;
        out = (int64_t)mag;
    }
    return 1;
}

// Arithmetic conversion. Returns false with err set on failure.
static bool toNum(const Value& v, int64_t& out, ErrC& err) {
    switch (v.k) {
        case V_NUM: out = v.n; return true;
        case V_EMPTY: out = 0; return true;
        case V_BOOL: out = v.n; return true;
        case V_TEXT: {
            int r = parseWhole(v.s, out);
            if (r == 1) return true;
            err = (r == 2) ? E_NUM : E_VALUE;
            return false;
        }
        case V_ERR: err = (ErrC)v.n; return false;
    }
    return false;
}

// Truth-value conversion (IF, AND, OR, NOT).
static bool toTruth(const Value& v, bool& out, ErrC& err) {
    switch (v.k) {
        case V_BOOL: out = v.n != 0; return true;
        case V_NUM: out = v.n != 0; return true;
        case V_EMPTY: out = false; return true;
        case V_TEXT: err = E_VALUE; return false;
        case V_ERR: err = (ErrC)v.n; return false;
    }
    return false;
}

// Text conversion for & and text functions (errors must be handled by caller).
static string toText(const Value& v) {
    switch (v.k) {
        case V_NUM: return to_string(v.n);
        case V_TEXT: return v.s;
        case V_BOOL: return v.n ? "TRUE" : "FALSE";
        case V_ERR: return errStr((ErrC)v.n);
        default: return "";
    }
}

// ---------------------------------------------------------------------------
// Cell names: key = row * 1000 + col, col index A=0 .. ZZ=701
// ---------------------------------------------------------------------------

static bool cellParse(const string& s, int& row, int& col) {
    size_t n = s.size(), i = 0;
    while (i < n && s[i] >= 'A' && s[i] <= 'Z') i++;
    size_t L = i;
    if (L < 1 || L > 2) return false;
    size_t d = n - i;
    if (d < 1 || d > 3) return false;
    if (s[i] == '0') return false;
    int r = 0;
    for (size_t j = i; j < n; j++) {
        if (s[j] < '0' || s[j] > '9') return false;
        r = r * 10 + (s[j] - '0');
    }
    if (r < 1 || r > 999) return false;
    row = r;
    col = (L == 1) ? (s[0] - 'A') : 26 + (s[0] - 'A') * 26 + (s[1] - 'A');
    return true;
}

static string keyName(int key) {
    int row = key / 1000, col = key % 1000;
    string s;
    if (col < 26) {
        s += char('A' + col);
    } else {
        s += char('A' + (col - 26) / 26);
        s += char('A' + (col - 26) % 26);
    }
    s += to_string(row);
    return s;
}

// ---------------------------------------------------------------------------
// AST
// ---------------------------------------------------------------------------

enum NK { N_LIT, N_CELL, N_RANGE, N_PAREN, N_UN, N_BIN, N_FUNC };
enum Op { OP_EQ, OP_NE, OP_LT, OP_LE, OP_GT, OP_GE, OP_CAT, OP_ADD, OP_SUB, OP_MUL,
          OP_DIV, OP_MOD, OP_POW, OP_NEG, OP_POS };
enum Fn { F_SUM, F_MIN, F_MAX, F_COUNT, F_TEXTJOIN, F_IF, F_IFERROR, F_AND, F_OR,
          F_NOT, F_ABS, F_LEN, F_UPPER, F_MID };

struct Node;
typedef unique_ptr<Node> NodeP;

struct Node {
    NK kind = N_LIT;
    Value lit;
    int key = 0;                // N_CELL
    int r1 = 0, c1 = 0, r2 = 0, c2 = 0;  // N_RANGE (normalized)
    Op op = OP_EQ;              // N_UN, N_BIN
    Fn fn = F_SUM;              // N_FUNC
    vector<NodeP> kids;
};

struct SyntaxError {};

// ---------------------------------------------------------------------------
// Tokenizer and parser
// ---------------------------------------------------------------------------

enum TT { T_NUM, T_STR, T_ID, T_LP, T_RP, T_COMMA, T_COLON, T_OP, T_END };
struct Tok {
    TT t;
    string s;
};

static bool isDig(char c) { return c >= '0' && c <= '9'; }
static bool isAlpha(char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); }

static vector<Tok> tokenize(const string& s) {
    vector<Tok> out;
    size_t i = 0, n = s.size();
    while (i < n) {
        char c = s[i];
        if (c == ' ' || c == '\t') { i++; continue; }
        if (isDig(c)) {
            size_t j = i;
            while (j < n && isDig(s[j])) j++;
            out.push_back({T_NUM, s.substr(i, j - i)});
            i = j;
            continue;
        }
        if (isAlpha(c)) {
            size_t j = i;
            while (j < n && isAlpha(s[j])) j++;
            while (j < n && isDig(s[j])) j++;
            out.push_back({T_ID, s.substr(i, j - i)});
            i = j;
            continue;
        }
        if (c == '"') {
            string buf;
            size_t j = i + 1;
            bool closed = false;
            while (j < n) {
                if (s[j] == '"') {
                    if (j + 1 < n && s[j + 1] == '"') { buf += '"'; j += 2; }
                    else { j++; closed = true; break; }
                } else {
                    buf += s[j];
                    j++;
                }
            }
            if (!closed) throw SyntaxError{};
            out.push_back({T_STR, buf});
            i = j;
            continue;
        }
        if (c == '(') { out.push_back({T_LP, ""}); i++; continue; }
        if (c == ')') { out.push_back({T_RP, ""}); i++; continue; }
        if (c == ',') { out.push_back({T_COMMA, ""}); i++; continue; }
        if (c == ':') { out.push_back({T_COLON, ""}); i++; continue; }
        if (c == '+' || c == '-' || c == '*' || c == '/' || c == '%' || c == '^' ||
            c == '&' || c == '=') {
            out.push_back({T_OP, string(1, c)});
            i++;
            continue;
        }
        if (c == '<') {
            if (i + 1 < n && s[i + 1] == '>') { out.push_back({T_OP, "<>"}); i += 2; }
            else if (i + 1 < n && s[i + 1] == '=') { out.push_back({T_OP, "<="}); i += 2; }
            else { out.push_back({T_OP, "<"}); i++; }
            continue;
        }
        if (c == '>') {
            if (i + 1 < n && s[i + 1] == '=') { out.push_back({T_OP, ">="}); i += 2; }
            else { out.push_back({T_OP, ">"}); i++; }
            continue;
        }
        throw SyntaxError{};
    }
    out.push_back({T_END, ""});
    return out;
}

static string upperAscii(const string& s) {
    string r = s;
    for (auto& c : r)
        if (c >= 'a' && c <= 'z') c = char(c - 'a' + 'A');
    return r;
}

struct FnInfo {
    const char* name;
    Fn fn;
    int mn;
    int mx;  // -1 = unbounded
};

static const FnInfo FN_TABLE[] = {
    {"SUM", F_SUM, 1, -1},       {"MIN", F_MIN, 1, -1},
    {"MAX", F_MAX, 1, -1},       {"COUNT", F_COUNT, 1, -1},
    {"TEXTJOIN", F_TEXTJOIN, 2, -1}, {"IF", F_IF, 2, 3},
    {"IFERROR", F_IFERROR, 2, 2}, {"AND", F_AND, 1, -1},
    {"OR", F_OR, 1, -1},         {"NOT", F_NOT, 1, 1},
    {"ABS", F_ABS, 1, 1},        {"LEN", F_LEN, 1, 1},
    {"UPPER", F_UPPER, 1, 1},    {"MID", F_MID, 3, 3},
};

struct Parser {
    vector<Tok> t;
    size_t p = 0;

    static NodeP mk(NK k) {
        NodeP n(new Node());
        n->kind = k;
        return n;
    }

    static NodeP binNode(Op op, NodeP a, NodeP b) {
        NodeP n = mk(N_BIN);
        n->op = op;
        n->kids.push_back(std::move(a));
        n->kids.push_back(std::move(b));
        return n;
    }

    NodeP parseCmp() {
        NodeP l = parseCat();
        while (t[p].t == T_OP) {
            const string& s = t[p].s;
            Op op;
            if (s == "=") op = OP_EQ;
            else if (s == "<>") op = OP_NE;
            else if (s == "<") op = OP_LT;
            else if (s == "<=") op = OP_LE;
            else if (s == ">") op = OP_GT;
            else if (s == ">=") op = OP_GE;
            else break;
            p++;
            NodeP r = parseCat();
            l = binNode(op, std::move(l), std::move(r));
        }
        return l;
    }

    NodeP parseCat() {
        NodeP l = parseSum();
        while (t[p].t == T_OP && t[p].s == "&") {
            p++;
            NodeP r = parseSum();
            l = binNode(OP_CAT, std::move(l), std::move(r));
        }
        return l;
    }

    NodeP parseSum() {
        NodeP l = parseProd();
        while (t[p].t == T_OP && (t[p].s == "+" || t[p].s == "-")) {
            Op op = (t[p].s == "+") ? OP_ADD : OP_SUB;
            p++;
            NodeP r = parseProd();
            l = binNode(op, std::move(l), std::move(r));
        }
        return l;
    }

    NodeP parseProd() {
        NodeP l = parseUnary();
        while (t[p].t == T_OP && (t[p].s == "*" || t[p].s == "/" || t[p].s == "%")) {
            Op op = (t[p].s == "*") ? OP_MUL : (t[p].s == "/") ? OP_DIV : OP_MOD;
            p++;
            NodeP r = parseUnary();
            l = binNode(op, std::move(l), std::move(r));
        }
        return l;
    }

    NodeP parseUnary() {
        if (t[p].t == T_OP && (t[p].s == "+" || t[p].s == "-")) {
            Op op = (t[p].s == "-") ? OP_NEG : OP_POS;
            p++;
            NodeP n = mk(N_UN);
            n->op = op;
            n->kids.push_back(parseUnary());
            return n;
        }
        return parsePow();
    }

    NodeP parsePow() {
        NodeP l = parsePrimary();
        if (t[p].t == T_OP && t[p].s == "^") {
            p++;
            NodeP r = parsePowRhs();
            return binNode(OP_POW, std::move(l), std::move(r));
        }
        return l;
    }

    // Exponent side: may carry signs, and is itself a power (right associative).
    NodeP parsePowRhs() {
        if (t[p].t == T_OP && (t[p].s == "+" || t[p].s == "-")) {
            Op op = (t[p].s == "-") ? OP_NEG : OP_POS;
            p++;
            NodeP n = mk(N_UN);
            n->op = op;
            n->kids.push_back(parsePowRhs());
            return n;
        }
        return parsePow();
    }

    NodeP parseArg() {
        if (t[p].t == T_ID && t[p + 1].t == T_COLON && t[p + 2].t == T_ID) {
            int r1, c1, r2, c2;
            if (cellParse(t[p].s, r1, c1) && cellParse(t[p + 2].s, r2, c2)) {
                p += 3;
                NodeP n = mk(N_RANGE);
                n->r1 = min(r1, r2);
                n->r2 = max(r1, r2);
                n->c1 = min(c1, c2);
                n->c2 = max(c1, c2);
                return n;
            }
        }
        return parseCmp();
    }

    NodeP parseCall(const string& id) {
        string up = upperAscii(id);
        int idx = -1;
        const int cntFns = (int)(sizeof(FN_TABLE) / sizeof(FN_TABLE[0]));
        for (int i = 0; i < cntFns; i++)
            if (up == FN_TABLE[i].name) idx = i;
        if (idx < 0) throw SyntaxError{};
        const FnInfo& fi = FN_TABLE[idx];
        p++;  // '('
        NodeP n = mk(N_FUNC);
        n->fn = fi.fn;
        if (t[p].t == T_RP) {
            p++;
        } else {
            for (;;) {
                n->kids.push_back(parseArg());
                if (t[p].t == T_COMMA) { p++; continue; }
                if (t[p].t == T_RP) { p++; break; }
                throw SyntaxError{};
            }
        }
        int cnt = (int)n->kids.size();
        if (cnt < fi.mn || (fi.mx >= 0 && cnt > fi.mx)) throw SyntaxError{};
        for (int i = 0; i < cnt; i++) {
            if (n->kids[i]->kind == N_RANGE) {
                bool ok = (fi.fn == F_SUM || fi.fn == F_MIN || fi.fn == F_MAX ||
                           fi.fn == F_COUNT) ||
                          (fi.fn == F_TEXTJOIN && i >= 1);
                if (!ok) throw SyntaxError{};
            }
        }
        return n;
    }

    NodeP parsePrimary() {
        const Tok& k = t[p];
        switch (k.t) {
            case T_NUM: {
                string s = k.s;
                p++;
                NodeP n = mk(N_LIT);
                int64_t v = 0;
                int r = parseWhole(s, v);
                n->lit = (r == 1) ? mkNum(v) : mkErr(E_NUM);
                return n;
            }
            case T_STR: {
                string s = k.s;
                p++;
                NodeP n = mk(N_LIT);
                n->lit = mkText(s);
                return n;
            }
            case T_LP: {
                p++;
                NodeP inner = parseCmp();
                if (t[p].t != T_RP) throw SyntaxError{};
                p++;
                NodeP n = mk(N_PAREN);
                n->kids.push_back(std::move(inner));
                return n;
            }
            case T_ID: {
                string id = k.s;
                p++;
                if (t[p].t == T_LP) return parseCall(id);
                string up = upperAscii(id);
                if (up == "TRUE" || up == "FALSE") {
                    NodeP n = mk(N_LIT);
                    n->lit = mkBool(up == "TRUE");
                    return n;
                }
                int row = 0, col = 0;
                if (cellParse(id, row, col)) {
                    NodeP n = mk(N_CELL);
                    n->key = row * 1000 + col;
                    return n;
                }
                throw SyntaxError{};
            }
            default:
                throw SyntaxError{};
        }
    }
};

// Returns nullptr on syntax error.
static NodeP parseFormula(const string& body) {
    try {
        Parser P;
        P.t = tokenize(body);
        NodeP root = P.parseCmp();
        if (P.t[P.p].t != T_END) return nullptr;
        return root;
    } catch (const SyntaxError&) {
        return nullptr;
    }
}

// ---------------------------------------------------------------------------
// Sheet state and evaluation
// ---------------------------------------------------------------------------

struct Cell {
    int key = 0;
    bool hasFormula = false;
    NodeP root;
    Value constVal;
    int state = 0;      // 0 = not evaluated, 1 = in progress, 2 = done
    bool onCyc = false;
    Value memo;
};

static map<int, Cell> cells;   // non-empty cells only, ordered by (row, col)
static vector<Cell*> stk;      // evaluation stack
static bool dirty = false;

static Value evalNode(const Node* n);

static Value cellValue(int key) {
    auto it = cells.find(key);
    if (it == cells.end()) return Value();  // empty
    Cell& c = it->second;
    if (!c.hasFormula) return c.constVal;
    if (c.state == 2) return c.memo;
    if (c.state == 1) {
        // Cycle: every cell from this one up to the top of the stack is on it.
        for (size_t i = stk.size(); i-- > 0;) {
            stk[i]->onCyc = true;
            if (stk[i] == &c) break;
        }
        return mkErr(E_CYCLE);
    }
    c.state = 1;
    stk.push_back(&c);
    Value v = evalNode(c.root.get());
    stk.pop_back();
    if (c.onCyc) v = mkErr(E_CYCLE);
    else if (v.k == V_EMPTY) v = mkNum(0);
    c.memo = v;
    c.state = 2;
    return v;
}

// Visits the non-empty cells of a range in row-major order.
template <class F>
static void forEachRange(const Node* k, F& f) {
    int hi = k->r2 * 1000 + 999;
    auto it = cells.lower_bound(k->r1 * 1000);
    for (; it != cells.end() && it->first <= hi; ++it) {
        int col = it->first % 1000;
        if (col < k->c1 || col > k->c2) continue;
        Value v = cellValue(it->first);
        f(v);
    }
}

static int kindRank(VK k) {
    switch (k) {
        case V_NUM: return 0;
        case V_TEXT: return 1;
        case V_BOOL: return 2;
        default: return 0;
    }
}

static Value zeroOf(VK k) {
    if (k == V_TEXT) return mkText("");
    if (k == V_BOOL) return mkBool(false);
    return mkNum(0);
}

// Both operands are non-error here.
static int cmpValues(Value a, Value b) {
    if (a.k == V_EMPTY && b.k == V_EMPTY) return 0;
    if (a.k == V_EMPTY) a = zeroOf(b.k);
    else if (b.k == V_EMPTY) b = zeroOf(a.k);
    int ra = kindRank(a.k), rb = kindRank(b.k);
    if (ra != rb) return ra < rb ? -1 : 1;
    switch (a.k) {
        case V_NUM:
            return a.n < b.n ? -1 : (a.n > b.n ? 1 : 0);
        case V_BOOL:
            return a.n < b.n ? -1 : (a.n > b.n ? 1 : 0);
        case V_TEXT: {
            size_t m = min(a.s.size(), b.s.size());
            int c = (m == 0) ? 0 : memcmp(a.s.data(), b.s.data(), m);
            if (c != 0) return c < 0 ? -1 : 1;
            if (a.s.size() == b.s.size()) return 0;
            return a.s.size() < b.s.size() ? -1 : 1;
        }
        default:
            return 0;
    }
}

static __int128 floorDiv(__int128 X, __int128 Y) {
    __int128 q = X / Y;
    if ((X % Y != 0) && ((X < 0) != (Y < 0))) q--;
    return q;
}

static Value powVal(int64_t x, int64_t y) {
    if (y < 0) return mkErr(E_NUM);
    if (y == 0) return mkNum(1);
    if (x == 0) return mkNum(0);
    if (x == 1) return mkNum(1);
    if (x == -1) return mkNum((y % 2 == 0) ? 1 : -1);
    if (y >= 64) return mkErr(E_NUM);  // |x| >= 2
    __int128 r = 1;
    for (int64_t i = 0; i < y; i++) {
        r *= x;
        if (r < (__int128)INT64_MIN || r > (__int128)INT64_MAX) return mkErr(E_NUM);
    }
    return mkNum((int64_t)r);
}

static Value evalUnary(const Node* n) {
    Value v = evalNode(n->kids[0].get());
    if (v.k == V_ERR) return v;
    int64_t x = 0;
    ErrC e = E_VALUE;
    if (!toNum(v, x, e)) return mkErr(e);
    if (n->op == OP_POS) return mkNum(x);
    if (x == INT64_MIN) return mkErr(E_NUM);
    return mkNum(-x);
}

static Value evalBin(const Node* n) {
    Value a = evalNode(n->kids[0].get());
    Value b = evalNode(n->kids[1].get());
    if (a.k == V_ERR) return a;
    if (b.k == V_ERR) return b;
    Op op = n->op;
    switch (op) {
        case OP_EQ: return mkBool(cmpValues(a, b) == 0);
        case OP_NE: return mkBool(cmpValues(a, b) != 0);
        case OP_LT: return mkBool(cmpValues(a, b) < 0);
        case OP_LE: return mkBool(cmpValues(a, b) <= 0);
        case OP_GT: return mkBool(cmpValues(a, b) > 0);
        case OP_GE: return mkBool(cmpValues(a, b) >= 0);
        case OP_CAT: return mkText(toText(a) + toText(b));
        default: break;
    }
    int64_t x = 0, y = 0;
    ErrC e = E_VALUE;
    if (!toNum(a, x, e)) return mkErr(e);
    if (!toNum(b, y, e)) return mkErr(e);
    __int128 X = x, Y = y;
    switch (op) {
        case OP_ADD: return fromI128(X + Y);
        case OP_SUB: return fromI128(X - Y);
        case OP_MUL: return fromI128(X * Y);
        case OP_DIV:
            if (Y == 0) return mkErr(E_DIV0);
            return fromI128(floorDiv(X, Y));
        case OP_MOD: {
            if (Y == 0) return mkErr(E_DIV0);
            __int128 q = floorDiv(X, Y);
            return fromI128(X - Y * q);
        }
        case OP_POW: return powVal(x, y);
        default: return mkErr(E_VALUE);
    }
}

// SUM, MIN, MAX, COUNT
static Value evalAgg(const Node* n) {
    bool haveErr = false;
    ErrC err = E_NUM;
    bool isCount = (n->fn == F_COUNT);
    __int128 sum = 0;
    int64_t mn = 0, mx = 0, cnt = 0;
    bool any = false;

    auto useNum = [&](int64_t x) {
        cnt++;
        sum += x;
        if (!any) { mn = mx = x; any = true; }
        else { mn = min(mn, x); mx = max(mx, x); }
    };
    auto useErr = [&](ErrC e) {
        if (!haveErr && !isCount) { haveErr = true; err = e; }
    };
    auto inRange = [&](const Value& v) {
        if (v.k == V_NUM) useNum(v.n);
        else if (v.k == V_ERR) useErr((ErrC)v.n);
    };

    for (auto& kp : n->kids) {
        const Node* k = kp.get();
        if (k->kind == N_RANGE) {
            forEachRange(k, inRange);
            continue;
        }
        Value v = evalNode(k);
        if (k->kind == N_CELL) {
            // A bare cell name: only numbers used, errors passed on.
            inRange(v);
            continue;
        }
        if (v.k == V_ERR) { useErr((ErrC)v.n); continue; }
        int64_t x = 0;
        ErrC e = E_VALUE;
        if (toNum(v, x, e)) useNum(x);
        else useErr(e);
    }

    if (haveErr) return mkErr(err);
    switch (n->fn) {
        case F_SUM: return fromI128(sum);
        case F_MIN: return mkNum(any ? mn : 0);
        case F_MAX: return mkNum(any ? mx : 0);
        default: return mkNum(cnt);
    }
}

static Value evalTextJoin(const Node* n) {
    bool haveErr = false;
    ErrC err = E_NUM;
    string sep;
    Value sepV = evalNode(n->kids[0].get());
    if (sepV.k == V_ERR) { haveErr = true; err = (ErrC)sepV.n; }
    else sep = toText(sepV);

    vector<string> parts;
    auto add = [&](const Value& v) {
        if (v.k == V_ERR) {
            if (!haveErr) { haveErr = true; err = (ErrC)v.n; }
            return;
        }
        if (v.k == V_EMPTY) return;
        parts.push_back(toText(v));
    };
    for (size_t i = 1; i < n->kids.size(); i++) {
        const Node* k = n->kids[i].get();
        if (k->kind == N_RANGE) forEachRange(k, add);
        else {
            Value v = evalNode(k);
            add(v);
        }
    }
    if (haveErr) return mkErr(err);
    string out;
    for (size_t i = 0; i < parts.size(); i++) {
        if (i) out += sep;
        out += parts[i];
    }
    return mkText(out);
}

static Value evalFunc(const Node* n) {
    const auto& kids = n->kids;
    switch (n->fn) {
        case F_SUM:
        case F_MIN:
        case F_MAX:
        case F_COUNT:
            return evalAgg(n);
        case F_TEXTJOIN:
            return evalTextJoin(n);
        case F_IF: {
            Value c = evalNode(kids[0].get());
            if (c.k == V_ERR) return c;
            bool t = false;
            ErrC e = E_VALUE;
            if (!toTruth(c, t, e)) return mkErr(e);
            if (t) return evalNode(kids[1].get());
            if (kids.size() == 3) return evalNode(kids[2].get());
            return mkBool(false);
        }
        case F_IFERROR: {
            Value x = evalNode(kids[0].get());
            if (x.k != V_ERR) return x;
            return evalNode(kids[1].get());
        }
        case F_AND:
        case F_OR: {
            bool isAnd = (n->fn == F_AND);
            for (auto& kp : kids) {
                Value v = evalNode(kp.get());
                if (v.k == V_ERR) return v;
                bool t = false;
                ErrC e = E_VALUE;
                if (!toTruth(v, t, e)) return mkErr(e);
                if (isAnd && !t) return mkBool(false);
                if (!isAnd && t) return mkBool(true);
            }
            return mkBool(isAnd);
        }
        case F_NOT: {
            Value v = evalNode(kids[0].get());
            if (v.k == V_ERR) return v;
            bool t = false;
            ErrC e = E_VALUE;
            if (!toTruth(v, t, e)) return mkErr(e);
            return mkBool(!t);
        }
        case F_ABS: {
            Value v = evalNode(kids[0].get());
            if (v.k == V_ERR) return v;
            int64_t x = 0;
            ErrC e = E_VALUE;
            if (!toNum(v, x, e)) return mkErr(e);
            if (x == INT64_MIN) return mkErr(E_NUM);
            return mkNum(x < 0 ? -x : x);
        }
        case F_LEN: {
            Value v = evalNode(kids[0].get());
            if (v.k == V_ERR) return v;
            string s = toText(v);
            int64_t cnt = 0;
            for (char c : s)
                if ((static_cast<unsigned char>(c) & 0xC0) != 0x80) cnt++;
            return mkNum(cnt);
        }
        case F_UPPER: {
            Value v = evalNode(kids[0].get());
            if (v.k == V_ERR) return v;
            string s = toText(v);
            for (auto& c : s)
                if (c >= 'a' && c <= 'z') c = char(c - 'a' + 'A');
            return mkText(s);
        }
        case F_MID: {
            Value a = evalNode(kids[0].get());
            Value b = evalNode(kids[1].get());
            Value c = evalNode(kids[2].get());
            if (a.k == V_ERR) return a;
            if (b.k == V_ERR) return b;
            if (c.k == V_ERR) return c;
            int64_t st = 0, cnt = 0;
            ErrC e = E_VALUE;
            if (!toNum(b, st, e)) return mkErr(e);
            if (!toNum(c, cnt, e)) return mkErr(e);
            if (st < 1 || cnt < 0) return mkErr(E_VALUE);
            string s = toText(a);
            vector<size_t> starts;
            for (size_t i = 0; i < s.size(); i++)
                if ((static_cast<unsigned char>(s[i]) & 0xC0) != 0x80) starts.push_back(i);
            starts.push_back(s.size());
            int64_t total = (int64_t)starts.size() - 1;
            if (st - 1 >= total) return mkText("");
            int64_t avail = total - (st - 1);
            int64_t take = min(cnt, avail);
            size_t b0 = starts[(size_t)(st - 1)];
            size_t b1 = starts[(size_t)(st - 1 + take)];
            return mkText(s.substr(b0, b1 - b0));
        }
    }
    return mkErr(E_SYNTAX);
}

static Value evalNode(const Node* n) {
    switch (n->kind) {
        case N_LIT: return n->lit;
        case N_CELL: return cellValue(n->key);
        case N_PAREN: return evalNode(n->kids[0].get());
        case N_UN: return evalUnary(n);
        case N_BIN: return evalBin(n);
        case N_FUNC: return evalFunc(n);
        case N_RANGE: return mkErr(E_VALUE);  // not reachable: parser rejects
    }
    return Value();
}

// ---------------------------------------------------------------------------
// Commands
// ---------------------------------------------------------------------------

static string fmtValue(const Value& v) {
    if (v.k == V_EMPTY) return "";
    return toText(v);
}

static void doSet(int key, const string& content) {
    dirty = true;
    if (content.empty()) {
        cells.erase(key);
        return;
    }
    Cell c;
    c.key = key;
    if (content[0] == '=') {
        NodeP root = parseFormula(content.substr(1));
        if (!root) {
            c.constVal = mkErr(E_SYNTAX);
        } else {
            c.hasFormula = true;
            c.root = std::move(root);
        }
    } else {
        int64_t v = 0;
        int r = parseWhole(content, v);
        if (r == 1) c.constVal = mkNum(v);
        else if (r == 2) c.constVal = mkErr(E_NUM);
        else c.constVal = mkText(content);
    }
    cells[key] = std::move(c);
}

static void resetIfDirty() {
    if (!dirty) return;
    for (auto& kv : cells) {
        kv.second.state = 0;
        kv.second.onCyc = false;
    }
    dirty = false;
}

int main() {
    ios::sync_with_stdio(false);
    cin.tie(nullptr);

    string out;
    string line;
    while (getline(cin, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        size_t sp = line.find(' ');
        string cmd = line.substr(0, sp);
        string rest = (sp == string::npos) ? string() : line.substr(sp + 1);

        if (cmd == "SET") {
            size_t sp2 = rest.find(' ');
            string name = rest.substr(0, sp2);
            string content = (sp2 == string::npos) ? string() : rest.substr(sp2 + 1);
            int row = 0, col = 0;
            if (!cellParse(name, row, col)) continue;
            doSet(row * 1000 + col, content);
        } else if (cmd == "GET") {
            size_t sp2 = rest.find(' ');
            string name = rest.substr(0, sp2);
            int row = 0, col = 0;
            if (!cellParse(name, row, col)) continue;
            resetIfDirty();
            Value v = cellValue(row * 1000 + col);
            out += fmtValue(v);
            out += '\n';
        } else if (cmd == "DUMP") {
            resetIfDirty();
            for (auto& kv : cells) {
                Value v = cellValue(kv.first);
                if (v.k == V_EMPTY) continue;
                out += keyName(kv.first);
                out += ": ";
                out += fmtValue(v);
                out += '\n';
            }
        }
    }
    fwrite(out.data(), 1, out.size(), stdout);
    return 0;
}
