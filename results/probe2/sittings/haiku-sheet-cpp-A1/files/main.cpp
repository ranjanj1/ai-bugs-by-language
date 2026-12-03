// Spreadsheet evaluator: reads commands (SET / GET / DUMP) from stdin.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// ---------------------------------------------------------------- values

enum Kind : int { K_EMPTY, K_NUM, K_TXT, K_BOOL, K_ERR };
enum ErrCode : int { E_NUM = 1, E_VALUE, E_DIV0, E_CYCLE, E_SYNTAX };

struct Value {
    Kind k = K_EMPTY;
    int64_t n = 0;  // number, truth value (0/1), or error code
    std::string s;  // text
};

Value mkNum(int64_t x) { Value v; v.k = K_NUM; v.n = x; return v; }
Value mkBool(bool b) { Value v; v.k = K_BOOL; v.n = b ? 1 : 0; return v; }
Value mkTxt(std::string s) { Value v; v.k = K_TXT; v.s = std::move(s); return v; }
Value mkErr(int64_t e) { Value v; v.k = K_ERR; v.n = e; return v; }

std::string errText(int64_t e) {
    switch (e) {
        case E_NUM: return "#NUM!";
        case E_VALUE: return "#VALUE!";
        case E_DIV0: return "#DIV/0!";
        case E_CYCLE: return "#CYCLE!";
        default: return "#SYNTAX!";
    }
}

std::string textOf(const Value& v) {
    switch (v.k) {
        case K_NUM: return std::to_string(v.n);
        case K_TXT: return v.s;
        case K_BOOL: return v.n ? "TRUE" : "FALSE";
        case K_ERR: return errText(v.n);
        default: return "";
    }
}

bool isDig(char c) { return c >= '0' && c <= '9'; }
bool isUp(char c) { return c >= 'A' && c <= 'Z'; }
bool isLow(char c) { return c >= 'a' && c <= 'z'; }

std::string asciiUpper(std::string s) {
    for (char& c : s)
        if (isLow(c)) c = char(c - 'a' + 'A');
    return s;
}

// Parses digits (already validated) with optional sign into int64. False if out of range.
bool parseDigits(std::string_view d, bool neg, int64_t& out) {
    const uint64_t top = uint64_t(1) << 63;
    const uint64_t limit = neg ? top : top - 1;
    uint64_t u = 0;
    for (char c : d) {
        uint64_t dg = uint64_t(c - '0');
        if (u > (limit - dg) / 10) return false;
        u = u * 10 + dg;
    }
    out = neg ? static_cast<int64_t>(uint64_t(0) - u) : static_cast<int64_t>(u);
    return true;
}

// 0 = not the whole-number form, 1 = whole number in range, 2 = whole-number form but out of range.
int parseWhole(std::string_view s, int64_t& out) {
    bool neg = false;
    size_t i = 0;
    if (!s.empty() && s[0] == '-') { neg = true; i = 1; }
    if (i >= s.size()) return 0;
    for (size_t j = i; j < s.size(); ++j)
        if (!isDig(s[j])) return 0;
    return parseDigits(s.substr(i), neg, out) ? 1 : 2;
}

Value toNumber(const Value& v) {
    switch (v.k) {
        case K_NUM: return v;
        case K_EMPTY: return mkNum(0);
        case K_BOOL: return mkNum(v.n);
        case K_TXT: {
            int64_t x = 0;
            int r = parseWhole(v.s, x);
            if (r == 1) return mkNum(x);
            if (r == 2) return mkErr(E_NUM);
            return mkErr(E_VALUE);
        }
        default: return v;
    }
}

Value toBool(const Value& v) {
    switch (v.k) {
        case K_BOOL: return v;
        case K_NUM: return mkBool(v.n != 0);
        case K_EMPTY: return mkBool(false);
        case K_TXT: return mkErr(E_VALUE);
        default: return v;
    }
}

// Cell keys: row * 1000 + column index (A=0 ... ZZ=701). Row-major ordering.
int makeKey(std::string_view letters, std::string_view digits) {
    if (letters.empty() || letters.size() > 2) return -1;
    for (char c : letters)
        if (!isUp(c)) return -1;
    if (digits.empty() || digits.size() > 3 || digits[0] == '0') return -1;
    int row = 0;
    for (char c : digits) {
        if (!isDig(c)) return -1;
        row = row * 10 + (c - '0');
    }
    if (row < 1 || row > 999) return -1;
    int col = letters.size() == 1 ? (letters[0] - 'A')
                                  : 26 + (letters[0] - 'A') * 26 + (letters[1] - 'A');
    return row * 1000 + col;
}

int parseCellName(std::string_view s) {
    size_t i = 0;
    while (i < s.size() && isUp(s[i])) ++i;
    size_t j = i;
    while (j < s.size() && isDig(s[j])) ++j;
    if (j != s.size()) return -1;
    return makeKey(s.substr(0, i), s.substr(i));
}

std::string keyName(int key) {
    int row = key / 1000, col = key % 1000;
    std::string s;
    if (col < 26) {
        s += char('A' + col);
    } else {
        int c = col - 26;
        s += char('A' + c / 26);
        s += char('A' + c % 26);
    }
    s += std::to_string(row);
    return s;
}

// ---------------------------------------------------------------- lexing / parsing

struct SyntaxErr {};

enum TokType { T_NUM, T_STR, T_CELL, T_IDENT, T_LP, T_RP, T_COMMA, T_COLON, T_OP };

struct Tok {
    TokType t = T_NUM;
    std::string text;
    int key = -1;
    char op = 0;  // operator: + - * / % ^ & and comparisons = N(<>) < L(<=) > G(>=)
};

enum NodeType { N_LIT, N_CELL, N_RANGE, N_GROUP, N_UNARY, N_BIN, N_CMP, N_CONCAT, N_FUNC };
enum Fn {
    F_SUM, F_MIN, F_MAX, F_COUNT, F_TEXTJOIN, F_IF, F_IFERROR, F_AND, F_OR,
    F_NOT, F_ABS, F_LEN, F_UPPER, F_MID
};

struct Node;
using NodeP = std::unique_ptr<Node>;

struct Node {
    NodeType t = N_LIT;
    Value lit;
    int key = -1;                  // N_CELL
    int r1 = 0, r2 = 0, c1 = 0, c2 = 0;  // N_RANGE: rows and column indexes
    char op = 0;                   // N_UNARY, N_BIN, N_CMP
    int fn = -1;                   // N_FUNC
    std::vector<NodeP> kids;
};

NodeP mkNode(NodeType t) {
    NodeP n = std::make_unique<Node>();
    n->t = t;
    return n;
}

NodeP binNode(NodeType t, char op, NodeP a, NodeP b) {
    NodeP n = mkNode(t);
    n->op = op;
    n->kids.push_back(std::move(a));
    n->kids.push_back(std::move(b));
    return n;
}

std::vector<Tok> tokenize(const std::string& s) {
    std::vector<Tok> out;
    size_t i = 0, n = s.size();
    while (i < n) {
        char c = s[i];
        if (c == ' ') { ++i; continue; }
        if (isDig(c)) {
            size_t j = i;
            while (j < n && isDig(s[j])) ++j;
            out.push_back(Tok{T_NUM, s.substr(i, j - i), -1, 0});
            i = j;
            continue;
        }
        if (c == '"') {
            std::string v;
            size_t j = i + 1;
            bool closed = false;
            while (j < n) {
                if (s[j] == '"') {
                    if (j + 1 < n && s[j + 1] == '"') { v += '"'; j += 2; continue; }
                    closed = true;
                    ++j;
                    break;
                }
                v += s[j++];
            }
            if (!closed) throw SyntaxErr{};
            out.push_back(Tok{T_STR, v, -1, 0});
            i = j;
            continue;
        }
        if (isUp(c) || isLow(c)) {
            size_t j = i;
            while (j < n && (isUp(s[j]) || isLow(s[j]))) ++j;
            std::string letters = s.substr(i, j - i);
            if (j < n && isDig(s[j])) {
                size_t k = j;
                while (k < n && isDig(s[k])) ++k;
                int key = makeKey(letters, s.substr(j, k - j));
                if (key < 0) throw SyntaxErr{};
                out.push_back(Tok{T_CELL, "", key, 0});
                i = k;
            } else {
                out.push_back(Tok{T_IDENT, letters, -1, 0});
                i = j;
            }
            continue;
        }
        switch (c) {
            case '(': out.push_back(Tok{T_LP, "", -1, 0}); ++i; break;
            case ')': out.push_back(Tok{T_RP, "", -1, 0}); ++i; break;
            case ',': out.push_back(Tok{T_COMMA, "", -1, 0}); ++i; break;
            case ':': out.push_back(Tok{T_COLON, "", -1, 0}); ++i; break;
            case '+': case '-': case '*': case '/': case '%': case '^': case '&': case '=':
                out.push_back(Tok{T_OP, "", -1, c});
                ++i;
                break;
            case '<':
                if (i + 1 < n && s[i + 1] == '>') { out.push_back(Tok{T_OP, "", -1, 'N'}); i += 2; }
                else if (i + 1 < n && s[i + 1] == '=') { out.push_back(Tok{T_OP, "", -1, 'L'}); i += 2; }
                else { out.push_back(Tok{T_OP, "", -1, '<'}); ++i; }
                break;
            case '>':
                if (i + 1 < n && s[i + 1] == '=') { out.push_back(Tok{T_OP, "", -1, 'G'}); i += 2; }
                else { out.push_back(Tok{T_OP, "", -1, '>'}); ++i; }
                break;
            default:
                throw SyntaxErr{};
        }
    }
    return out;
}

int lookupFn(const std::string& up) {
    static const struct { const char* name; int id; } table[] = {
        {"SUM", F_SUM}, {"MIN", F_MIN}, {"MAX", F_MAX}, {"COUNT", F_COUNT},
        {"TEXTJOIN", F_TEXTJOIN}, {"IF", F_IF}, {"IFERROR", F_IFERROR},
        {"AND", F_AND}, {"OR", F_OR}, {"NOT", F_NOT}, {"ABS", F_ABS},
        {"LEN", F_LEN}, {"UPPER", F_UPPER}, {"MID", F_MID}};
    for (const auto& e : table)
        if (up == e.name) return e.id;
    return -1;
}

bool arityOk(int fn, size_t n) {
    switch (fn) {
        case F_SUM: case F_MIN: case F_MAX: case F_COUNT: case F_AND: case F_OR: return n >= 1;
        case F_TEXTJOIN: return n >= 2;
        case F_IF: return n == 2 || n == 3;
        case F_IFERROR: return n == 2;
        case F_NOT: case F_ABS: case F_LEN: case F_UPPER: return n == 1;
        case F_MID: return n == 3;
        default: return false;
    }
}

bool rangeAllowed(int fn, size_t argIndex) {
    if (fn == F_SUM || fn == F_MIN || fn == F_MAX || fn == F_COUNT) return true;
    if (fn == F_TEXTJOIN) return argIndex >= 1;
    return false;
}

struct Parser {
    const std::vector<Tok>& t;
    size_t p = 0;
    explicit Parser(const std::vector<Tok>& toks) : t(toks) {}

    bool atType(TokType ty) const { return p < t.size() && t[p].t == ty; }
    bool atOp(std::string_view ops) const {
        return p < t.size() && t[p].t == T_OP && ops.find(t[p].op) != std::string_view::npos;
    }

    NodeP parseExpr() { return parseCmp(); }

    NodeP parseCmp() {
        NodeP left = parseConcat();
        while (atOp("=NL<G>")) {
            char op = t[p++].op;
            NodeP right = parseConcat();
            left = binNode(N_CMP, op, std::move(left), std::move(right));
        }
        return left;
    }

    NodeP parseConcat() {
        NodeP left = parseSum();
        while (atOp("&")) {
            ++p;
            NodeP right = parseSum();
            left = binNode(N_CONCAT, '&', std::move(left), std::move(right));
        }
        return left;
    }

    NodeP parseSum() {
        NodeP left = parseProd();
        while (atOp("+-")) {
            char op = t[p++].op;
            NodeP right = parseProd();
            left = binNode(N_BIN, op, std::move(left), std::move(right));
        }
        return left;
    }

    NodeP parseProd() {
        NodeP left = parseUnary();
        while (atOp("*/%")) {
            char op = t[p++].op;
            NodeP right = parseUnary();
            left = binNode(N_BIN, op, std::move(left), std::move(right));
        }
        return left;
    }

    NodeP parseUnary() {
        if (atOp("+-")) {
            char op = t[p++].op;
            NodeP kid = parseUnary();
            NodeP n = mkNode(N_UNARY);
            n->op = op;
            n->kids.push_back(std::move(kid));
            return n;
        }
        return parsePower();
    }

    NodeP parsePower() {
        NodeP left = parsePrimary();
        if (atOp("^")) {
            ++p;
            NodeP right = parseUnary();  // right-associative; allows a sign on the right
            return binNode(N_BIN, '^', std::move(left), std::move(right));
        }
        return left;
    }

    NodeP parsePrimary() {
        if (p >= t.size()) throw SyntaxErr{};
        const Tok& tk = t[p];
        switch (tk.t) {
            case T_NUM: {
                NodeP n = mkNode(N_LIT);
                int64_t x = 0;
                n->lit = parseDigits(tk.text, false, x) ? mkNum(x) : mkErr(E_NUM);
                ++p;
                return n;
            }
            case T_STR: {
                NodeP n = mkNode(N_LIT);
                n->lit = mkTxt(tk.text);
                ++p;
                return n;
            }
            case T_CELL: {
                NodeP n = mkNode(N_CELL);
                n->key = tk.key;
                ++p;
                return n;
            }
            case T_LP: {
                ++p;
                NodeP e = parseExpr();
                if (!atType(T_RP)) throw SyntaxErr{};
                ++p;
                NodeP g = mkNode(N_GROUP);
                g->kids.push_back(std::move(e));
                return g;
            }
            case T_IDENT: {
                std::string up = asciiUpper(tk.text);
                if (p + 1 < t.size() && t[p + 1].t == T_LP) return parseCall(up);
                if (up == "TRUE" || up == "FALSE") {
                    NodeP n = mkNode(N_LIT);
                    n->lit = mkBool(up == "TRUE");
                    ++p;
                    return n;
                }
                throw SyntaxErr{};
            }
            default:
                throw SyntaxErr{};
        }
    }

    NodeP parseCall(const std::string& up) {
        int fn = lookupFn(up);
        if (fn < 0) throw SyntaxErr{};
        p += 2;  // name and '('
        NodeP n = mkNode(N_FUNC);
        n->fn = fn;
        if (atType(T_RP)) {
            ++p;
        } else {
            while (true) {
                size_t idx = n->kids.size();
                if (rangeAllowed(fn, idx) && p + 3 < t.size() && t[p].t == T_CELL &&
                    t[p + 1].t == T_COLON && t[p + 2].t == T_CELL &&
                    (t[p + 3].t == T_COMMA || t[p + 3].t == T_RP)) {
                    int ka = t[p].key, kb = t[p + 2].key;
                    int ra = ka / 1000, ca = ka % 1000, rb = kb / 1000, cb = kb % 1000;
                    NodeP r = mkNode(N_RANGE);
                    r->r1 = std::min(ra, rb);
                    r->r2 = std::max(ra, rb);
                    r->c1 = std::min(ca, cb);
                    r->c2 = std::max(ca, cb);
                    p += 3;
                    n->kids.push_back(std::move(r));
                } else {
                    n->kids.push_back(parseExpr());
                }
                if (atType(T_COMMA)) { ++p; continue; }
                if (atType(T_RP)) { ++p; break; }
                throw SyntaxErr{};
            }
        }
        if (!arityOk(fn, n->kids.size())) throw SyntaxErr{};
        return n;
    }
};

// ---------------------------------------------------------------- cells

struct Rec {
    bool formula = false;
    bool syntaxErr = false;
    NodeP root;
    Value lit;   // literal content (non-formula)
    Value val;   // cached formula result
    long gen = 0;
    int state = 0;  // 0 idle, 1 in progress, 2 done (valid for gen)
    bool onCycle = false;
    size_t stackPos = 0;
};

std::map<int, Rec> cells;
std::vector<Rec*> stk;
long curGen = 1;  // bumped on every SET; caches from older generations are ignored

void parseFormula(const std::string& body, Rec& r) {
    try {
        std::vector<Tok> toks = tokenize(body);
        Parser ps(toks);
        NodeP root = ps.parseExpr();
        if (ps.p != toks.size()) throw SyntaxErr{};
        r.root = std::move(root);
    } catch (const SyntaxErr&) {
        r.syntaxErr = true;
        r.root.reset();
    }
}

Value evalNode(const Node& n);

Value cellValue(int key) {
    auto it = cells.find(key);
    if (it == cells.end()) return Value{};
    Rec& r = it->second;
    if (!r.formula) return r.lit;
    if (r.gen == curGen) {
        if (r.state == 2) return r.val;
        if (r.state == 1) {
            // Cycle: every cell from the first occurrence of r to the top of the stack is on it.
            for (size_t i = r.stackPos; i < stk.size(); ++i) stk[i]->onCycle = true;
            return mkErr(E_CYCLE);
        }
    }
    r.gen = curGen;
    r.state = 1;
    r.onCycle = false;
    r.stackPos = stk.size();
    stk.push_back(&r);
    Value v = r.syntaxErr ? mkErr(E_SYNTAX) : evalNode(*r.root);
    stk.pop_back();
    if (r.onCycle) v = mkErr(E_CYCLE);
    if (v.k == K_EMPTY) v = mkNum(0);
    r.val = v;
    r.state = 2;
    return v;
}

// Visits the values of a cell reference or range: non-empty cells only, by row then column.
template <class F>
void forEachRef(const Node& a, F&& f) {
    if (a.t == N_CELL) {
        f(cellValue(a.key));
        return;
    }
    for (int row = a.r1; row <= a.r2; ++row) {
        int lo = row * 1000 + a.c1, hi = row * 1000 + a.c2;
        for (auto it = cells.lower_bound(lo); it != cells.end() && it->first <= hi; ++it)
            f(cellValue(it->first));
    }
}

// ---------------------------------------------------------------- operators

int rankOf(Kind k) { return k == K_NUM ? 0 : (k == K_TXT ? 1 : 2); }

Value zeroLike(Kind k) {
    if (k == K_NUM) return mkNum(0);
    if (k == K_TXT) return mkTxt("");
    return mkBool(false);
}

// Both values are non-error.
int compareValues(const Value& x, const Value& y) {
    if (x.k == K_EMPTY && y.k == K_EMPTY) return 0;
    Value a = x, b = y;
    if (a.k == K_EMPTY) a = zeroLike(b.k);
    else if (b.k == K_EMPTY) b = zeroLike(a.k);
    if (a.k != b.k) return rankOf(a.k) < rankOf(b.k) ? -1 : 1;
    if (a.k == K_TXT) {
        int c = a.s.compare(b.s);
        return c < 0 ? -1 : (c > 0 ? 1 : 0);
    }
    return a.n < b.n ? -1 : (a.n > b.n ? 1 : 0);
}

Value power(int64_t a, int64_t b) {
    if (b < 0) return mkErr(E_NUM);
    if (a == 0) return mkNum(b == 0 ? 1 : 0);
    if (a == 1) return mkNum(1);
    if (a == -1) return mkNum(b % 2 == 0 ? 1 : -1);
    int64_t r = 1;
    for (int64_t i = 0; i < b; ++i) {  // |a| >= 2, so this stops within 64 steps
        __int128 x = static_cast<__int128>(r) * a;
        if (x > INT64_MAX || x < INT64_MIN) return mkErr(E_NUM);
        r = static_cast<int64_t>(x);
    }
    return mkNum(r);
}

Value arith(char op, int64_t a, int64_t b) {
    switch (op) {
        case '+': {
            __int128 r = static_cast<__int128>(a) + b;
            if (r > INT64_MAX || r < INT64_MIN) return mkErr(E_NUM);
            return mkNum(static_cast<int64_t>(r));
        }
        case '-': {
            __int128 r = static_cast<__int128>(a) - b;
            if (r > INT64_MAX || r < INT64_MIN) return mkErr(E_NUM);
            return mkNum(static_cast<int64_t>(r));
        }
        case '*': {
            __int128 r = static_cast<__int128>(a) * b;
            if (r > INT64_MAX || r < INT64_MIN) return mkErr(E_NUM);
            return mkNum(static_cast<int64_t>(r));
        }
        case '/': {
            if (b == 0) return mkErr(E_DIV0);
            if (a == INT64_MIN && b == -1) return mkErr(E_NUM);
            int64_t q = a / b;
            if (a % b != 0 && ((a < 0) != (b < 0))) --q;
            return mkNum(q);
        }
        case '%': {
            if (b == 0) return mkErr(E_DIV0);
            __int128 A = a, B = b;
            __int128 q = A / B;
            if (A % B != 0 && ((A < 0) != (B < 0))) --q;
            __int128 rem = A - B * q;  // exact; always within int64
            return mkNum(static_cast<int64_t>(rem));
        }
        default:
            return power(a, b);
    }
}

Value evalUnary(const Node& n) {
    Value v = evalNode(*n.kids[0]);
    if (v.k == K_ERR) return v;
    Value x = toNumber(v);
    if (x.k == K_ERR) return x;
    if (n.op == '-') {
        if (x.n == INT64_MIN) return mkErr(E_NUM);
        return mkNum(-x.n);
    }
    return x;
}

Value evalBin(const Node& n) {
    Value a = evalNode(*n.kids[0]);
    Value b = evalNode(*n.kids[1]);
    if (a.k == K_ERR) return a;
    if (b.k == K_ERR) return b;
    Value x = toNumber(a);
    if (x.k == K_ERR) return x;
    Value y = toNumber(b);
    if (y.k == K_ERR) return y;
    return arith(n.op, x.n, y.n);
}

Value evalCmp(const Node& n) {
    Value a = evalNode(*n.kids[0]);
    Value b = evalNode(*n.kids[1]);
    if (a.k == K_ERR) return a;
    if (b.k == K_ERR) return b;
    int c = compareValues(a, b);
    bool r = false;
    switch (n.op) {
        case '=': r = c == 0; break;
        case 'N': r = c != 0; break;
        case '<': r = c < 0; break;
        case 'L': r = c <= 0; break;
        case '>': r = c > 0; break;
        default: r = c >= 0; break;  // 'G'
    }
    return mkBool(r);
}

Value evalConcat(const Node& n) {
    Value a = evalNode(*n.kids[0]);
    Value b = evalNode(*n.kids[1]);
    if (a.k == K_ERR) return a;
    if (b.k == K_ERR) return b;
    return mkTxt(textOf(a) + textOf(b));
}

// ---------------------------------------------------------------- functions

// SUM, MIN, MAX, COUNT.
Value aggregate(const Node& n) {
    const bool isCount = n.fn == F_COUNT;
    const size_t m = n.kids.size();
    std::vector<Value> ev(m);
    bool hasErr = false;
    Value err;
    // Phase 1: error values, leftmost first (before any conversion).
    for (size_t i = 0; i < m; ++i) {
        const Node& k = *n.kids[i];
        if (k.t == N_CELL || k.t == N_RANGE) {
            forEachRef(k, [&](const Value& v) {
                if (!isCount && v.k == K_ERR && !hasErr) { hasErr = true; err = v; }
            });
        } else {
            ev[i] = evalNode(k);
            if (!isCount && ev[i].k == K_ERR && !hasErr) { hasErr = true; err = ev[i]; }
        }
    }
    if (hasErr) return err;

    __int128 sum = 0;
    int64_t cnt = 0, best = 0;
    bool any = false;
    auto use = [&](int64_t x) {
        ++cnt;
        sum += x;
        if (!any) {
            best = x;
            any = true;
        } else if (n.fn == F_MIN) {
            if (x < best) best = x;
        } else if (n.fn == F_MAX) {
            if (x > best) best = x;
        }
    };
    // Phase 2: accumulate, in argument order.
    for (size_t i = 0; i < m; ++i) {
        const Node& k = *n.kids[i];
        if (k.t == N_CELL || k.t == N_RANGE) {
            forEachRef(k, [&](const Value& v) {
                if (v.k == K_NUM) use(v.n);
            });
        } else {
            Value x = toNumber(ev[i]);
            if (x.k == K_ERR) {
                if (isCount) continue;
                return x;
            }
            use(x.n);
        }
    }
    switch (n.fn) {
        case F_SUM:
            if (sum > INT64_MAX || sum < INT64_MIN) return mkErr(E_NUM);
            return mkNum(static_cast<int64_t>(sum));
        case F_COUNT:
            return mkNum(cnt);
        default:
            return mkNum(any ? best : 0);
    }
}

Value textJoin(const Node& n) {
    Value sep = evalNode(*n.kids[0]);
    bool hasErr = sep.k == K_ERR;
    Value err = sep;
    std::vector<std::string> parts;
    for (size_t i = 1; i < n.kids.size(); ++i) {
        const Node& k = *n.kids[i];
        auto take = [&](const Value& v) {
            if (v.k == K_ERR) {
                if (!hasErr) { hasErr = true; err = v; }
            } else if (v.k != K_EMPTY) {
                parts.push_back(textOf(v));
            }
        };
        if (k.t == N_CELL || k.t == N_RANGE) forEachRef(k, take);
        else take(evalNode(k));
    }
    if (hasErr) return err;
    std::string sepS = textOf(sep);
    std::string out;
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i) out += sepS;
        out += parts[i];
    }
    return mkTxt(std::move(out));
}

Value fIf(const Node& n) {
    Value c = toBool(evalNode(*n.kids[0]));
    if (c.k == K_ERR) return c;
    if (c.n != 0) return evalNode(*n.kids[1]);
    if (n.kids.size() == 3) return evalNode(*n.kids[2]);
    return mkBool(false);
}

Value fAndOr(const Node& n, bool isAnd) {
    for (const auto& k : n.kids) {
        Value b = toBool(evalNode(*k));
        if (b.k == K_ERR) return b;
        bool t = b.n != 0;
        if (isAnd && !t) return mkBool(false);
        if (!isAnd && t) return mkBool(true);
    }
    return mkBool(isAnd);
}

Value fMid(const Node& n) {
    Value t = evalNode(*n.kids[0]);
    Value st = evalNode(*n.kids[1]);
    Value cn = evalNode(*n.kids[2]);
    if (t.k == K_ERR) return t;
    if (st.k == K_ERR) return st;
    if (cn.k == K_ERR) return cn;
    Value sv = toNumber(st);
    if (sv.k == K_ERR) return sv;
    Value cv = toNumber(cn);
    if (cv.k == K_ERR) return cv;
    int64_t start = sv.n, count = cv.n;
    if (start < 1 || count < 0) return mkErr(E_VALUE);
    std::string str = textOf(t);
    size_t len = str.size();
    auto nextCp = [&](size_t p) {
        ++p;
        while (p < len && (static_cast<unsigned char>(str[p]) & 0xC0) == 0x80) ++p;
        return p;
    };
    size_t p = 0;
    for (int64_t k = 1; k < start && p < len; ++k) p = nextCp(p);
    if (p >= len) return mkTxt("");
    size_t q = p;
    for (int64_t k = 0; k < count && q < len; ++k) q = nextCp(q);
    return mkTxt(str.substr(p, q - p));
}

Value evalFunc(const Node& n) {
    switch (n.fn) {
        case F_SUM: case F_MIN: case F_MAX: case F_COUNT:
            return aggregate(n);
        case F_TEXTJOIN:
            return textJoin(n);
        case F_IF:
            return fIf(n);
        case F_IFERROR: {
            Value x = evalNode(*n.kids[0]);
            if (x.k != K_ERR) return x;
            return evalNode(*n.kids[1]);
        }
        case F_AND:
            return fAndOr(n, true);
        case F_OR:
            return fAndOr(n, false);
        case F_NOT: {
            Value b = toBool(evalNode(*n.kids[0]));
            if (b.k == K_ERR) return b;
            return mkBool(b.n == 0);
        }
        case F_ABS: {
            Value x = toNumber(evalNode(*n.kids[0]));
            if (x.k == K_ERR) return x;
            if (x.n == INT64_MIN) return mkErr(E_NUM);
            return mkNum(x.n < 0 ? -x.n : x.n);
        }
        case F_LEN: {
            Value v = evalNode(*n.kids[0]);
            if (v.k == K_ERR) return v;
            std::string s = textOf(v);
            int64_t c = 0;
            for (char ch : s)
                if ((static_cast<unsigned char>(ch) & 0xC0) != 0x80) ++c;
            return mkNum(c);
        }
        case F_UPPER: {
            Value v = evalNode(*n.kids[0]);
            if (v.k == K_ERR) return v;
            return mkTxt(asciiUpper(textOf(v)));
        }
        case F_MID:
            return fMid(n);
        default:
            return mkErr(E_SYNTAX);
    }
}

Value evalNode(const Node& n) {
    switch (n.t) {
        case N_LIT: return n.lit;
        case N_CELL: return cellValue(n.key);
        case N_GROUP: return evalNode(*n.kids[0]);
        case N_UNARY: return evalUnary(n);
        case N_BIN: return evalBin(n);
        case N_CMP: return evalCmp(n);
        case N_CONCAT: return evalConcat(n);
        case N_FUNC: return evalFunc(n);
        default: return mkErr(E_SYNTAX);  // ranges only occur as function arguments
    }
}

// ---------------------------------------------------------------- commands

void setCell(std::string_view name, const std::string& content) {
    ++curGen;
    int key = parseCellName(name);
    if (key < 0) return;
    if (content.empty()) {
        cells.erase(key);
        return;
    }
    Rec r;
    if (content[0] == '=') {
        r.formula = true;
        parseFormula(content.substr(1), r);
    } else {
        int64_t x = 0;
        int c = parseWhole(content, x);
        if (c == 0) r.lit = mkTxt(content);
        else if (c == 1) r.lit = mkNum(x);
        else r.lit = mkErr(E_NUM);
    }
    cells[key] = std::move(r);
}

int main() {
    std::ios::sync_with_stdio(false);
    std::string out;
    std::string line;
    while (std::getline(std::cin, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.compare(0, 4, "SET ") == 0) {
            std::string_view rest(line);
            rest.remove_prefix(4);
            size_t sp = rest.find(' ');
            std::string_view name = sp == std::string_view::npos ? rest : rest.substr(0, sp);
            std::string content = sp == std::string_view::npos ? std::string()
                                                               : std::string(rest.substr(sp + 1));
            setCell(name, content);
        } else if (line.compare(0, 4, "GET ") == 0) {
            std::string_view rest(line);
            rest.remove_prefix(4);
            size_t sp = rest.find(' ');
            if (sp != std::string_view::npos) rest = rest.substr(0, sp);
            int key = parseCellName(rest);
            Value v = key < 0 ? Value{} : cellValue(key);
            out += textOf(v);
            out += '\n';
        } else if (line.compare(0, 4, "DUMP") == 0) {
            for (auto& kv : cells) {
                Value v = cellValue(kv.first);
                if (v.k == K_EMPTY) continue;
                out += keyName(kv.first);
                out += ": ";
                out += textOf(v);
                out += '\n';
            }
        }
    }
    std::fwrite(out.data(), 1, out.size(), stdout);
    return 0;
}
