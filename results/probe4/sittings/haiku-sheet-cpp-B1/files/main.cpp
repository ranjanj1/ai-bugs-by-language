#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <iterator>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace {

using i64 = std::int64_t;
using i128 = __int128;

constexpr i64 I64_MAX = 9223372036854775807LL;
constexpr i64 I64_MIN = -9223372036854775807LL - 1;
constexpr int COLS = 1024;  // cell key = row * COLS + column (column 1..702)

// ---------------------------------------------------------------- values

enum class VT : std::uint8_t { Empty, Num, Text, Bool, Err };
enum ErrK : std::uint8_t { E_NUM, E_VALUE, E_DIV0, E_SYNTAX, E_CYCLE };

struct Value {
    VT t = VT::Empty;
    ErrK e = E_NUM;
    bool b = false;
    i64 n = 0;
    std::string s;
};

Value mkNum(i64 x) { Value v; v.t = VT::Num; v.n = x; return v; }
Value mkBool(bool x) { Value v; v.t = VT::Bool; v.b = x; return v; }
Value mkText(std::string x) { Value v; v.t = VT::Text; v.s = std::move(x); return v; }
Value mkErr(ErrK e) { Value v; v.t = VT::Err; v.e = e; return v; }

const char* errName(ErrK e) {
    switch (e) {
        case E_NUM: return "#NUM!";
        case E_VALUE: return "#VALUE!";
        case E_DIV0: return "#DIV/0!";
        case E_SYNTAX: return "#SYNTAX!";
        case E_CYCLE: return "#CYCLE!";
    }
    return "#SYNTAX!";
}

std::string toText(const Value& v) {
    switch (v.t) {
        case VT::Num: return std::to_string(v.n);
        case VT::Text: return v.s;
        case VT::Bool: return v.b ? "TRUE" : "FALSE";
        case VT::Empty: return "";
        case VT::Err: return errName(v.e);
    }
    return "";
}

// ---------------------------------------------------------------- AST

enum Op : std::uint8_t {
    OP_ADD, OP_SUB, OP_MUL, OP_DIV, OP_MOD, OP_POW, OP_CAT,
    OP_EQ, OP_NE, OP_LT, OP_LE, OP_GT, OP_GE,
    OP_NEG, OP_POS
};

enum Fn : std::uint8_t {
    F_SUM, F_MIN, F_MAX, F_COUNT, F_IF, F_IFERROR, F_AND, F_OR,
    F_NOT, F_ABS, F_LEN, F_UPPER, F_MID, F_TEXTJOIN
};

enum class NK : std::uint8_t { Num, NumErr, Str, Bool, Cell, Range, Unary, Binary, Func };

struct Node {
    NK k = NK::Num;
    std::uint8_t op = 0;
    bool bval = false;
    i64 n = 0;
    std::string s;
    int key = 0;                      // Cell
    int r1 = 0, c1 = 0, r2 = 0, c2 = 0;  // Range (normalised corners)
    std::vector<Node> kids;
};

// ---------------------------------------------------------------- sheet

struct Cell {
    enum Kind : std::uint8_t { KNum, KText, KFormula, KNumErr };
    Kind kind = KText;
    i64 num = 0;
    std::string text;
    Node root;
    bool parseErr = false;
    // final value cache, valid while valGen == S.gen
    int valGen = -1;
    Value val;
    // Tarjan SCC bookkeeping for the current evaluation session
    int stamp = -1;
    int idx = 0, low = 0;
    bool onT = false, onPath = false, selfRef = false;
    Value pval;  // provisional value while the SCC is still open
};

struct Sheet {
    std::map<int, Cell> cells;
    int gen = 0;
    int stamp = 0;
    int counter = 0;
    std::int64_t openHits = 0; // count of provisional (not yet final) values handed out
    std::vector<Cell*> path;   // DFS path of formula cells being evaluated
    std::vector<Cell*> tstack; // Tarjan stack
};

Sheet S;

Value eval(const Node& n);
Value refCell(int key);

// ---------------------------------------------------------------- names

bool isDig(char c) { return c >= '0' && c <= '9'; }
bool isUp(char c) { return c >= 'A' && c <= 'Z'; }
bool isAlp(char c) { return isUp(c) || (c >= 'a' && c <= 'z'); }

std::string upperAscii(std::string s) {
    for (char& c : s)
        if (c >= 'a' && c <= 'z') c = char(c - 32);
    return s;
}

std::string trimBoth(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t')) --b;
    return s.substr(a, b - a);
}

// "A1", "ZZ999": returns key or -1 when not a valid cell name.
int cellKeyFromName(const std::string& s) {
    size_t i = 0;
    while (i < s.size() && isUp(s[i])) ++i;
    if (i < 1 || i > 2 || i >= s.size()) return -1;
    for (size_t k = i; k < s.size(); ++k)
        if (!isDig(s[k])) return -1;
    if (s[i] == '0' || s.size() - i > 3) return -1;
    int row = std::stoi(s.substr(i));
    if (row < 1 || row > 999) return -1;
    int col = 0;
    for (size_t k = 0; k < i; ++k) col = col * 26 + (s[k] - 'A' + 1);
    return row * COLS + col;
}

std::string colLetters(int col) {
    int idx = col - 1;
    if (idx < 26) return std::string(1, char('A' + idx));
    return std::string{char('A' + idx / 26 - 1), char('A' + idx % 26)};
}

std::string cellName(int key) {
    return colLetters(key % COLS) + std::to_string(key / COLS);
}

// ---------------------------------------------------------------- lexer

enum class TT : std::uint8_t { Num, NumErr, Str, Bool, Cell, Func, Op, End };

struct Tok {
    TT t = TT::End;
    i64 n = 0;
    bool b = false;
    int key = 0;
    std::string s;
};

struct SyntaxError {};

std::vector<Tok> lex(const std::string& src) {
    std::vector<Tok> out;
    size_t i = 0, n = src.size();
    while (true) {
        while (i < n && (src[i] == ' ' || src[i] == '\t')) ++i;
        if (i >= n) break;
        char c = src[i];
        if (c == '"') {
            std::string str;
            size_t j = i + 1;
            bool closed = false;
            while (j < n) {
                if (src[j] == '"') {
                    if (j + 1 < n && src[j + 1] == '"') { str += '"'; j += 2; }
                    else { closed = true; ++j; break; }
                } else {
                    str += src[j];
                    ++j;
                }
            }
            if (!closed) throw SyntaxError{};
            Tok t;
            t.t = TT::Str;
            t.s = std::move(str);
            out.push_back(std::move(t));
            i = j;
        } else if (isDig(c)) {
            size_t j = i;
            while (j < n && isDig(src[j])) ++j;
            bool over = false;
            i64 v = 0;
            for (size_t k = i; k < j; ++k) {
                i64 d = src[k] - '0';
                if (!over) {
                    if (v > (I64_MAX - d) / 10) over = true;
                    else v = v * 10 + d;
                }
            }
            Tok t;
            t.t = over ? TT::NumErr : TT::Num;
            t.n = v;
            out.push_back(std::move(t));
            i = j;
        } else if (isAlp(c)) {
            size_t j = i;
            while (j < n && isAlp(src[j])) ++j;
            size_t k = j;
            while (k < n && isDig(src[k])) ++k;
            if (k == j) {
                // a name without digits: function name (followed by '') or TRUE/FALSE
                std::string u = upperAscii(src.substr(i, j - i));
                size_t p = k;
                while (p < n && (src[p] == ' ' || src[p] == '\t')) ++p;
                Tok t;
                if (p < n && src[p] == '(') {
                    t.t = TT::Func;
                    t.s = u;
                } else if (u == "TRUE" || u == "FALSE") {
                    t.t = TT::Bool;
                    t.b = (u == "TRUE");
                } else {
                    throw SyntaxError{};
                }
                out.push_back(std::move(t));
            } else {
                int key = cellKeyFromName(src.substr(i, k - i));
                if (key < 0) throw SyntaxError{};
                Tok t;
                t.t = TT::Cell;
                t.key = key;
                out.push_back(std::move(t));
            }
            i = k;
        } else {
            char nx = (i + 1 < n) ? src[i + 1] : '\0';
            Tok t;
            t.t = TT::Op;
            size_t len = 1;
            switch (c) {
                case '+': case '-': case '*': case '/': case '%': case '^':
                case '&': case '=': case '(': case ')': case ',': case ':':
                    t.s = std::string(1, c);
                    break;
                case '<':
                    if (nx == '>') { t.s = "<>"; len = 2; }
                    else if (nx == '=') { t.s = "<="; len = 2; }
                    else t.s = "<";
                    break;
                case '>':
                    if (nx == '=') { t.s = ">="; len = 2; }
                    else t.s = ">";
                    break;
                default:
                    throw SyntaxError{};
            }
            out.push_back(std::move(t));
            i += len;
        }
    }
    Tok e;
    e.t = TT::End;
    out.push_back(std::move(e));
    return out;
}

// ---------------------------------------------------------------- parser

bool lookupFn(const std::string& name, std::uint8_t& id) {
    static const std::pair<const char*, Fn> table[] = {
        {"SUM", F_SUM}, {"MIN", F_MIN}, {"MAX", F_MAX}, {"COUNT", F_COUNT},
        {"IF", F_IF}, {"IFERROR", F_IFERROR}, {"AND", F_AND}, {"OR", F_OR},
        {"NOT", F_NOT}, {"ABS", F_ABS}, {"LEN", F_LEN}, {"UPPER", F_UPPER},
        {"MID", F_MID}, {"TEXTJOIN", F_TEXTJOIN}};
    std::string u = upperAscii(name);
    for (const auto& e : table) {
        if (u == e.first) {
            id = e.second;
            return true;
        }
    }
    return false;
}

bool arityOk(std::uint8_t id, size_t n) {
    switch (id) {
        case F_SUM: case F_MIN: case F_MAX: case F_COUNT: case F_AND: case F_OR:
            return n >= 1;
        case F_TEXTJOIN: return n >= 2;
        case F_IF: return n == 2 || n == 3;
        case F_IFERROR: return n == 2;
        case F_NOT: case F_ABS: case F_LEN: case F_UPPER: return n == 1;
        case F_MID: return n == 3;
    }
    return false;
}

Node mkBinNode(std::uint8_t op, Node l, Node r) {
    Node n;
    n.k = NK::Binary;
    n.op = op;
    n.kids.push_back(std::move(l));
    n.kids.push_back(std::move(r));
    return n;
}

struct Parser {
    std::vector<Tok> toks;
    size_t p = 0;

    const Tok& cur() const { return toks[p]; }
    const Tok& at(size_t k) const { return (p + k < toks.size()) ? toks[p + k] : toks.back(); }
    bool isOp(const char* s) const { return cur().t == TT::Op && cur().s == s; }
    bool atOp(size_t k, const char* s) const { return at(k).t == TT::Op && at(k).s == s; }
    void expectOp(const char* s) {
        if (!isOp(s)) throw SyntaxError{};
        ++p;
    }

    Node parseCmp() {
        Node l = parseConcat();
        for (;;) {
            std::uint8_t op;
            if (isOp("=")) op = OP_EQ;
            else if (isOp("<>")) op = OP_NE;
            else if (isOp("<")) op = OP_LT;
            else if (isOp("<=")) op = OP_LE;
            else if (isOp(">")) op = OP_GT;
            else if (isOp(">=")) op = OP_GE;
            else break;
            ++p;
            Node r = parseConcat();
            l = mkBinNode(op, std::move(l), std::move(r));
        }
        return l;
    }

    Node parseConcat() {
        Node l = parseSum();
        while (isOp("&")) {
            ++p;
            Node r = parseSum();
            l = mkBinNode(OP_CAT, std::move(l), std::move(r));
        }
        return l;
    }

    Node parseSum() {
        Node l = parseProd();
        for (;;) {
            std::uint8_t op;
            if (isOp("+")) op = OP_ADD;
            else if (isOp("-")) op = OP_SUB;
            else break;
            ++p;
            Node r = parseProd();
            l = mkBinNode(op, std::move(l), std::move(r));
        }
        return l;
    }

    Node parseProd() {
        Node l = parseUnary();
        for (;;) {
            std::uint8_t op;
            if (isOp("*")) op = OP_MUL;
            else if (isOp("/")) op = OP_DIV;
            else if (isOp("%")) op = OP_MOD;
            else break;
            ++p;
            Node r = parseUnary();
            l = mkBinNode(op, std::move(l), std::move(r));
        }
        return l;
    }

    Node parseUnary() {
        if (isOp("-") || isOp("+")) {
            std::uint8_t op = isOp("-") ? OP_NEG : OP_POS;
            ++p;
            Node c = parseUnary();
            Node n;
            n.k = NK::Unary;
            n.op = op;
            n.kids.push_back(std::move(c));
            return n;
        }
        return parsePower();
    }

    Node parsePower() {
        Node b = parsePrimary();
        if (isOp("^")) {
            ++p;
            Node e = parseUnary();  // right-associative; exponent may carry a sign
            return mkBinNode(OP_POW, std::move(b), std::move(e));
        }
        return b;
    }

    Node parsePrimary() {
        const Tok& t = cur();
        Node n;
        switch (t.t) {
            case TT::Num:
                n.k = NK::Num; n.n = t.n; ++p; return n;
            case TT::NumErr:
                n.k = NK::NumErr; ++p; return n;
            case TT::Str:
                n.k = NK::Str; n.s = t.s; ++p; return n;
            case TT::Bool:
                n.k = NK::Bool; n.bval = t.b; ++p; return n;
            case TT::Cell:
                n.k = NK::Cell; n.key = t.key; ++p; return n;
            case TT::Func:
                return parseFunc();
            case TT::Op:
                if (t.s == "(") {
                    ++p;
                    Node e = parseCmp();
                    expectOp(")");
                    return e;
                }
                break;
            default:
                break;
        }
        throw SyntaxError{};
    }

    Node parseFunc() {
        std::string name = cur().s;
        ++p;
        expectOp("(");
        std::uint8_t id = 0;
        if (!lookupFn(name, id)) throw SyntaxError{};
        Node f;
        f.k = NK::Func;
        f.op = id;
        if (isOp(")")) {
            ++p;
        } else {
            for (;;) {
                if (cur().t == TT::Cell && atOp(1, ":") && at(2).t == TT::Cell &&
                    (atOp(3, ",") || atOp(3, ")"))) {
                    int a = cur().key, b = at(2).key;
                    int ra = a / COLS, ca = a % COLS, rb = b / COLS, cb = b % COLS;
                    Node r;
                    r.k = NK::Range;
                    r.r1 = std::min(ra, rb);
                    r.r2 = std::max(ra, rb);
                    r.c1 = std::min(ca, cb);
                    r.c2 = std::max(ca, cb);
                    p += 3;
                    f.kids.push_back(std::move(r));
                } else {
                    f.kids.push_back(parseCmp());
                }
                if (isOp(",")) { ++p; continue; }
                if (isOp(")")) { ++p; break; }
                throw SyntaxError{};
            }
        }
        if (!arityOk(id, f.kids.size())) throw SyntaxError{};
        for (size_t i = 0; i < f.kids.size(); ++i) {
            if (f.kids[i].k != NK::Range) continue;
            bool ok = (id == F_SUM || id == F_MIN || id == F_MAX || id == F_COUNT) ||
                      (id == F_TEXTJOIN && i >= 1);
            if (!ok) throw SyntaxError{};
        }
        return f;
    }
};

// Returns the root node; bad is set when the formula has the value #SYNTAX!.
Node parseFormula(const std::string& body, bool& bad) {
    bad = false;
    try {
        Parser ps;
        ps.toks = lex(body);
        Node r = ps.parseCmp();
        if (ps.cur().t != TT::End) throw SyntaxError{};
        return r;
    } catch (const SyntaxError&) {
        bad = true;
        return Node{};
    }
}

// ---------------------------------------------------------------- conversions

// 0 = ok, 1 = not in whole-number form, 2 = whole-number form but out of range.
int parseWhole(const std::string& s, i64& out) {
    size_t i = 0;
    bool neg = false;
    if (i < s.size() && s[i] == '-') { neg = true; ++i; }
    if (i >= s.size()) return 1;
    for (size_t k = i; k < s.size(); ++k)
        if (!isDig(s[k])) return 1;
    const i128 LIM = (i128)1 << 63;
    bool over = false;
    i128 v = 0;
    for (size_t k = i; k < s.size(); ++k) {
        if (!over) {
            v = v * 10 + (s[k] - '0');
            if (v > LIM) over = true;
        }
    }
    if (neg) {
        if (over || v > LIM) return 2;
        out = (i64)(-v);
        return 0;
    }
    if (over || v > (i128)I64_MAX) return 2;
    out = (i64)v;
    return 0;
}

Value toNum(const Value& v) {
    switch (v.t) {
        case VT::Num: return v;
        case VT::Empty: return mkNum(0);
        case VT::Bool: return mkNum(v.b ? 1 : 0);
        case VT::Err: return v;
        case VT::Text: {
            i64 out = 0;
            int st = parseWhole(v.s, out);
            if (st == 0) return mkNum(out);
            return mkErr(st == 1 ? E_VALUE : E_NUM);
        }
    }
    return mkErr(E_VALUE);
}

// Arithmetic conversion without building a Value: false when v is (or becomes) an error.
bool asNumber(const Value& v, i64& out, ErrK& err) {
    switch (v.t) {
        case VT::Num: out = v.n; return true;
        case VT::Empty: out = 0; return true;
        case VT::Bool: out = v.b ? 1 : 0; return true;
        case VT::Err: err = v.e; return false;
        case VT::Text: {
            int st = parseWhole(v.s, out);
            if (st == 0) return true;
            err = (st == 1) ? E_VALUE : E_NUM;
            return false;
        }
    }
    err = E_VALUE;
    return false;
}

Value toBool(const Value& v) {
    switch (v.t) {
        case VT::Bool: return mkBool(v.b);
        case VT::Num: return mkBool(v.n != 0);
        case VT::Empty: return mkBool(false);
        case VT::Text: return mkErr(E_VALUE);
        case VT::Err: return v;
    }
    return mkErr(E_VALUE);
}

int rankOf(VT t) {
    switch (t) {
        case VT::Num: return 0;
        case VT::Text: return 1;
        case VT::Bool: return 2;
        default: return 3;
    }
}

Value defaultLike(const Value& v) {
    switch (v.t) {
        case VT::Num: return mkNum(0);
        case VT::Text: return mkText("");
        case VT::Bool: return mkBool(false);
        default: return Value{};
    }
}

// Both operands are non-error.
int compareValues(const Value& a, const Value& b) {
    if (a.t == VT::Empty && b.t == VT::Empty) return 0;
    if (a.t == VT::Empty) return compareValues(defaultLike(b), b);
    if (b.t == VT::Empty) return compareValues(a, defaultLike(a));
    if (a.t != b.t) return rankOf(a.t) < rankOf(b.t) ? -1 : 1;
    switch (a.t) {
        case VT::Num: return a.n < b.n ? -1 : (a.n > b.n ? 1 : 0);
        case VT::Text: {
            int c = a.s.compare(b.s);
            return c < 0 ? -1 : (c > 0 ? 1 : 0);
        }
        case VT::Bool: return (int)a.b - (int)b.b;
        default: return 0;
    }
}

// ---------------------------------------------------------------- arithmetic

Value fitRes(i128 r) {
    if (r < (i128)I64_MIN || r > (i128)I64_MAX) return mkErr(E_NUM);
    return mkNum((i64)r);
}

i128 floorDiv(i128 a, i128 b) {
    i128 q = a / b, r = a % b;
    if (r != 0 && ((r < 0) != (b < 0))) --q;
    return q;
}

Value powRes(i64 x, i64 y) {  // y >= 0
    if (y == 0) return mkNum(1);
    if (x == 0) return mkNum(0);
    if (x == 1) return mkNum(1);
    if (x == -1) return mkNum(y % 2 == 0 ? 1 : -1);
    i128 r = 1;
    for (i64 k = 0; k < y; ++k) {
        r *= x;  // |x| >= 2, so this leaves the range within ~64 steps
        if (r > (i128)I64_MAX || r < (i128)I64_MIN) return mkErr(E_NUM);
    }
    return mkNum((i64)r);
}

Value arith(std::uint8_t op, i64 x, i64 y) {
    i128 X = x, Y = y;
    switch (op) {
        case OP_ADD: return fitRes(X + Y);
        case OP_SUB: return fitRes(X - Y);
        case OP_MUL: return fitRes(X * Y);
        case OP_DIV:
            if (y == 0) return mkErr(E_DIV0);
            return fitRes(floorDiv(X, Y));
        case OP_MOD: {
            if (y == 0) return mkErr(E_DIV0);
            i128 q = floorDiv(X, Y);
            return mkNum((i64)(X - Y * q));
        }
        case OP_POW:
            if (y < 0) return mkErr(E_NUM);
            return powRes(x, y);
    }
    return mkErr(E_VALUE);
}

// ---------------------------------------------------------------- evaluation

// Visits the non-empty cells of a range in row-then-column order.
template <class F>
void forEachInRange(const Node& r, F&& f) {
    int lo = r.r1 * COLS + r.c1;
    int hi = r.r2 * COLS + r.c2;
    auto it = S.cells.lower_bound(lo);
    for (; it != S.cells.end() && it->first <= hi; ++it) {
        int col = it->first % COLS;
        if (col >= r.c1 && col <= r.c2) f(it->second);
    }
}

Value cellValue(Cell& c);

// Value of a cell, evaluating formulas on demand. Cycle handling uses Tarjan's
// SCC algorithm over the references that are actually evaluated: every cell in
// a non-trivial SCC (or with a self reference) is #CYCLE!; other cells keep the
// value they compute, which may be #CYCLE! from a neighbour.
Value refCell(int key) {
    auto it = S.cells.find(key);
    if (it == S.cells.end()) return Value{};
    return cellValue(it->second);
}

Value cellValue(Cell& c) {
    switch (c.kind) {
        case Cell::KNum: return mkNum(c.num);
        case Cell::KText: return mkText(c.text);
        case Cell::KNumErr: return mkErr(E_NUM);
        case Cell::KFormula: break;
    }
    if (c.parseErr) return mkErr(E_SYNTAX);
    if (c.valGen == S.gen) return c.val;

    if (c.stamp == S.stamp) {
        if (c.onPath) {
            // Needs its own value (directly or through the path): cycle.
            ++S.openHits;
            if (!S.path.empty()) {
                Cell* cur = S.path.back();
                if (cur == &c) cur->selfRef = true;
                cur->low = std::min(cur->low, c.idx);
            }
            return mkErr(E_CYCLE);
        }
        if (c.onT) {
            // Finished, but its SCC is still open: it is on a cycle with the caller.
            ++S.openHits;
            if (!S.path.empty()) {
                Cell* cur = S.path.back();
                cur->low = std::min(cur->low, c.idx);
            }
            return c.pval;
        }
    }

    c.stamp = S.stamp;
    c.idx = c.low = S.counter++;
    c.onT = c.onPath = true;
    c.selfRef = false;
    S.tstack.push_back(&c);
    S.path.push_back(&c);

    Value v = eval(c.root);
    if (v.t == VT::Empty) v = mkNum(0);  // a formula's final result is never empty

    S.path.pop_back();
    c.onPath = false;
    c.pval = std::move(v);

    if (c.low == c.idx) {
        size_t pos = S.tstack.size();
        while (S.tstack[pos - 1] != &c) --pos;
        size_t start = pos - 1;
        bool nontrivial = c.selfRef || (S.tstack.size() - start > 1);
        for (size_t k = start; k < S.tstack.size(); ++k) {
            Cell* m = S.tstack[k];
            m->onT = false;
            m->valGen = S.gen;
            m->val = nontrivial ? mkErr(E_CYCLE) : m->pval;
        }
        S.tstack.resize(start);
        return c.val;
    }
    // Not closed: the value is provisional and the caller is in the same SCC.
    ++S.openHits;
    if (!S.path.empty()) {
        Cell* par = S.path.back();
        par->low = std::min(par->low, c.low);
    }
    return c.pval;
}

// The helpers below are kept out of line so that the recursion through
// eval() uses little stack per level (references can chain 3000 deep).
#define NOINL __attribute__((noinline))

NOINL Value evalUnary(const Node& n) {
    Value v = eval(n.kids[0]);
    if (v.t == VT::Err) return v;
    Value x = toNum(v);
    if (x.t == VT::Err) return x;
    if (n.op == OP_NEG) {
        if (x.n == I64_MIN) return mkErr(E_NUM);
        return mkNum(-x.n);
    }
    return x;
}

NOINL Value evalCat(const Node& n) {
    Value a = eval(n.kids[0]);
    Value b = eval(n.kids[1]);
    if (a.t == VT::Err) return a;
    if (b.t == VT::Err) return b;
    return mkText(toText(a) + toText(b));
}

NOINL Value evalCmp(const Node& n) {
    Value a = eval(n.kids[0]);
    Value b = eval(n.kids[1]);
    if (a.t == VT::Err) return a;
    if (b.t == VT::Err) return b;
    int c = compareValues(a, b);
    bool r = false;
    switch (n.op) {
        case OP_EQ: r = c == 0; break;
        case OP_NE: r = c != 0; break;
        case OP_LT: r = c < 0; break;
        case OP_LE: r = c <= 0; break;
        case OP_GT: r = c > 0; break;
        case OP_GE: r = c >= 0; break;
    }
    return mkBool(r);
}

NOINL Value evalArith(const Node& n) {
    Value a = eval(n.kids[0]);
    Value b = eval(n.kids[1]);
    if (a.t == VT::Err) return a;
    if (b.t == VT::Err) return b;
    i64 x = 0, y = 0;
    ErrK e = E_NUM;
    if (!asNumber(a, x, e)) return mkErr(e);
    if (!asNumber(b, y, e)) return mkErr(e);
    return arith(n.op, x, y);
}

Value evalBinary(const Node& n) {
    if (n.op == OP_CAT) return evalCat(n);
    if (n.op >= OP_EQ && n.op <= OP_GE) return evalCmp(n);
    return evalArith(n);
}

// Numeric summary of a range: numbers only, first error in visiting order.
struct RangeAgg {
    bool hasErr = false;
    ErrK err = E_NUM;
    i128 sum = 0;
    i64 cnt = 0;
    i64 mn = 0, mx = 0;
};

std::map<std::uint64_t, RangeAgg> rangeMemo;
int rangeMemoGen = -1;

NOINL RangeAgg computeRangeAgg(const Node& r) {
    RangeAgg a;
    forEachInRange(r, [&](Cell& c) {
        if (c.kind == Cell::KText) return;  // texts are ignored
        Value v = cellValue(c);
        if (v.t == VT::Err) {
            if (!a.hasErr) { a.hasErr = true; a.err = v.e; }
        } else if (v.t == VT::Num) {
            if (a.cnt == 0) { a.mn = v.n; a.mx = v.n; }
            else { a.mn = std::min(a.mn, v.n); a.mx = std::max(a.mx, v.n); }
            ++a.cnt;
            a.sum += v.n;
        }
    });
    return a;
}

// Memoised per generation. Only stored when no provisional value was read,
// so the stored result is final.
NOINL RangeAgg rangeAgg(const Node& r) {
    if (rangeMemoGen != S.gen) {
        rangeMemo.clear();
        rangeMemoGen = S.gen;
    }
    std::uint64_t key = ((std::uint64_t)(r.r1 * COLS + r.c1) << 20) | (std::uint64_t)(r.r2 * COLS + r.c2);
    auto it = rangeMemo.find(key);
    if (it != rangeMemo.end()) return it->second;
    std::int64_t before = S.openHits;
    RangeAgg a = computeRangeAgg(r);
    if (S.openHits == before) rangeMemo[key] = a;
    return a;
}

struct AggAcc {
    bool isCount = false;
    bool hasErr = false;
    ErrK err = E_NUM;
    i128 sum = 0;
    i64 mn = 0, mx = 0;
    i64 cnt = 0;

    void addErr(ErrK e) {
        if (!isCount && !hasErr) { hasErr = true; err = e; }
    }
    void addNum(i64 x) {
        if (cnt == 0) { mn = x; mx = x; }
        else { mn = std::min(mn, x); mx = std::max(mx, x); }
        ++cnt;
        sum += x;
    }
    void mergeRange(const RangeAgg& r) {
        if (r.hasErr) addErr(r.err);
        if (r.cnt > 0) {
            if (cnt == 0) { mn = r.mn; mx = r.mx; }
            else { mn = std::min(mn, r.mn); mx = std::max(mx, r.mx); }
            cnt += r.cnt;
            sum += r.sum;
        }
    }
    // value from a bare cell name: only numbers are used
    void feedCellValue(const Value& v) {
        if (v.t == VT::Err) addErr(v.e);
        else if (v.t == VT::Num) addNum(v.n);
    }
    // any other argument: turned into a number as for arithmetic
    void feedArg(const Value& v) {
        if (v.t == VT::Err) { addErr(v.e); return; }
        Value x = toNum(v);
        if (x.t == VT::Err) addErr(x.e);
        else addNum(x.n);
    }
};

NOINL Value evalAgg(const Node& n) {
    AggAcc a;
    a.isCount = (n.op == F_COUNT);
    for (const Node& k : n.kids) {
        if (k.k == NK::Range) {
            a.mergeRange(rangeAgg(k));
        } else if (k.k == NK::Cell) {
            a.feedCellValue(refCell(k.key));
        } else {
            a.feedArg(eval(k));
        }
    }
    if (n.op == F_COUNT) return mkNum(a.cnt);
    if (a.hasErr) return mkErr(a.err);
    if (n.op == F_SUM) {
        if (a.sum < (i128)I64_MIN || a.sum > (i128)I64_MAX) return mkErr(E_NUM);
        return mkNum((i64)a.sum);
    }
    if (a.cnt == 0) return mkNum(0);
    return mkNum(n.op == F_MIN ? a.mn : a.mx);
}

NOINL Value evalIf(const Node& n) {
    Value c = eval(n.kids[0]);
    if (c.t == VT::Err) return c;
    Value b = toBool(c);
    if (b.t == VT::Err) return b;
    if (b.b) return eval(n.kids[1]);
    if (n.kids.size() == 3) return eval(n.kids[2]);
    return mkBool(false);
}

NOINL Value evalAndOr(const Node& n) {
    bool isAnd = (n.op == F_AND);
    for (const Node& k : n.kids) {
        Value v = eval(k);
        if (v.t == VT::Err) return v;
        Value b = toBool(v);
        if (b.t == VT::Err) return b;
        if (isAnd && !b.b) return mkBool(false);
        if (!isAnd && b.b) return mkBool(true);
    }
    return mkBool(isAnd);
}

NOINL Value evalMid(const Node& n) {
    Value t = eval(n.kids[0]);
    Value s = eval(n.kids[1]);
    Value c = eval(n.kids[2]);
    if (t.t == VT::Err) return t;
    if (s.t == VT::Err) return s;
    if (c.t == VT::Err) return c;
    Value sn = toNum(s);
    if (sn.t == VT::Err) return sn;
    Value cn = toNum(c);
    if (cn.t == VT::Err) return cn;
    if (sn.n < 1 || cn.n < 0) return mkErr(E_VALUE);

    std::string str = toText(t);
    std::vector<size_t> starts;
    for (size_t i = 0; i < str.size(); ++i)
        if (((unsigned char)str[i] & 0xC0) != 0x80) starts.push_back(i);
    size_t ncp = starts.size();
    starts.push_back(str.size());
    if ((i128)sn.n > (i128)ncp) return mkText("");
    size_t from = (size_t)(sn.n - 1);
    i128 endCp = (i128)from + cn.n;
    size_t to = endCp > (i128)ncp ? ncp : (size_t)endCp;
    return mkText(str.substr(starts[from], starts[to] - starts[from]));
}

struct TextAcc {
    bool hasErr = false;
    ErrK err = E_NUM;
    std::string sep;
    std::string out;
    bool first = true;
    void addErr(ErrK e) {
        if (!hasErr) { hasErr = true; err = e; }
    }
    void add(const Value& v) {
        if (v.t == VT::Err) { addErr(v.e); return; }
        if (v.t == VT::Empty) return;
        if (!first) out += sep;
        first = false;
        out += toText(v);
    }
};

NOINL Value evalTextjoin(const Node& n) {
    TextAcc a;
    Value sepV = eval(n.kids[0]);
    if (sepV.t == VT::Err) a.addErr(sepV.e);
    else a.sep = toText(sepV);
    for (size_t i = 1; i < n.kids.size(); ++i) {
        const Node& k = n.kids[i];
        if (k.k == NK::Range) forEachInRange(k, [&](Cell& c) { a.add(cellValue(c)); });
        else if (k.k == NK::Cell) a.add(refCell(k.key));
        else a.add(eval(k));
    }
    if (a.hasErr) return mkErr(a.err);
    return mkText(std::move(a.out));
}

NOINL Value evalIfError(const Node& n) {
    Value x = eval(n.kids[0]);
    if (x.t == VT::Err) return eval(n.kids[1]);
    return x;
}

NOINL Value evalNot(const Node& n) {
    Value v = eval(n.kids[0]);
    if (v.t == VT::Err) return v;
    Value b = toBool(v);
    if (b.t == VT::Err) return b;
    return mkBool(!b.b);
}

NOINL Value evalAbs(const Node& n) {
    Value v = eval(n.kids[0]);
    if (v.t == VT::Err) return v;
    Value x = toNum(v);
    if (x.t == VT::Err) return x;
    if (x.n == I64_MIN) return mkErr(E_NUM);
    return mkNum(x.n < 0 ? -x.n : x.n);
}

NOINL Value evalLen(const Node& n) {
    Value v = eval(n.kids[0]);
    if (v.t == VT::Err) return v;
    std::string s = toText(v);
    i64 cnt = 0;
    for (unsigned char ch : s)
        if ((ch & 0xC0) != 0x80) ++cnt;
    return mkNum(cnt);
}

NOINL Value evalUpper(const Node& n) {
    Value v = eval(n.kids[0]);
    if (v.t == VT::Err) return v;
    return mkText(upperAscii(toText(v)));
}

Value evalFunc(const Node& n) {
    switch (n.op) {
        case F_SUM: case F_MIN: case F_MAX: case F_COUNT: return evalAgg(n);
        case F_IF: return evalIf(n);
        case F_IFERROR: return evalIfError(n);
        case F_AND: case F_OR: return evalAndOr(n);
        case F_NOT: return evalNot(n);
        case F_ABS: return evalAbs(n);
        case F_LEN: return evalLen(n);
        case F_UPPER: return evalUpper(n);
        case F_MID: return evalMid(n);
        case F_TEXTJOIN: return evalTextjoin(n);
    }
    return mkErr(E_SYNTAX);
}

Value eval(const Node& n) {
    switch (n.k) {
        case NK::Num: return mkNum(n.n);
        case NK::NumErr: return mkErr(E_NUM);
        case NK::Str: return mkText(n.s);
        case NK::Bool: return mkBool(n.bval);
        case NK::Cell: return refCell(n.key);
        case NK::Unary: return evalUnary(n);
        case NK::Binary: return evalBinary(n);
        case NK::Func: return evalFunc(n);
        case NK::Range: break;
    }
    return mkErr(E_SYNTAX);
}

// ---------------------------------------------------------------- commands

// Evaluates a cell as a top-level request (GET / DUMP).
Value topValue(int key) {
    S.stamp++;
    S.counter = 0;
    S.path.clear();
    S.tstack.clear();
    return refCell(key);
}

void setCell(int key, const std::string& content) {
    ++S.gen;  // invalidates every cached value
    if (content.empty()) {
        S.cells.erase(key);
        return;
    }
    Cell c;
    if (content[0] == '=') {
        c.kind = Cell::KFormula;
        c.root = parseFormula(content.substr(1), c.parseErr);
    } else {
        i64 v = 0;
        int st = parseWhole(content, v);
        if (st == 0) {
            c.kind = Cell::KNum;
            c.num = v;
        } else if (st == 2) {
            c.kind = Cell::KNumErr;
        } else {
            c.kind = Cell::KText;
            c.text = content;
        }
    }
    S.cells[key] = std::move(c);
}

void handleLine(const std::string& line, std::string& out) {
    if (line.compare(0, 4, "SET ") == 0) {
        std::string rest = line.substr(4);
        size_t sp = rest.find(' ');
        std::string name = (sp == std::string::npos) ? rest : rest.substr(0, sp);
        std::string content = (sp == std::string::npos) ? std::string() : rest.substr(sp + 1);
        int key = cellKeyFromName(name);
        if (key >= 0) setCell(key, content);
    } else if (line.compare(0, 4, "GET ") == 0) {
        int key = cellKeyFromName(trimBoth(line.substr(4)));
        if (key >= 0) out += toText(topValue(key));
        out += '\n';
    } else if (trimBoth(line) == "DUMP") {
        for (auto& kv : S.cells) {
            Value v = topValue(kv.first);
            out += cellName(kv.first);
            out += ": ";
            out += toText(v);
            out += '\n';
        }
    }
}

}  // namespace

int main() {
    std::ios::sync_with_stdio(false);
    std::string input((std::istreambuf_iterator<char>(std::cin)), std::istreambuf_iterator<char>());
    std::string out;
    size_t pos = 0;
    if (input.size() >= 3 && input.compare(0, 3, "\xEF\xBB\xBF") == 0) pos = 3;
    while (pos < input.size()) {
        size_t nl = input.find('\n', pos);
        size_t end = (nl == std::string::npos) ? input.size() : nl;
        std::string line = input.substr(pos, end - pos);
        pos = (nl == std::string::npos) ? input.size() : nl + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        handleLine(line, out);
    }
    std::fwrite(out.data(), 1, out.size(), stdout);
    return 0;
}
