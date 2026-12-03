// main.cpp - answers SQL-like queries on small in-memory tables.
// Reads statements from standard input, one per line, and writes the results.
// Build: clang++ -std=c++23 -O2 -o main main.cpp

#include <algorithm>
#include <climits>
#include <cstddef>
#include <deque>
#include <iostream>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace {

// ============================================================ errors

// Raised for a statement that must print "ERROR <kind>".
struct QueryError {
    std::string kind;  // "SYNTAX", "NAME" or "VALUE"
};

[[noreturn]] void fail(const char* kind) { throw QueryError{kind}; }

// ============================================================ values

enum VKind : unsigned char { V_NULL = 0, V_INT = 1, V_TXT = 2 };

struct Value {
    VKind k = V_NULL;
    long long i = 0;
    std::string s;
};

Value makeNull() { return Value{}; }

Value makeInt(long long v) {
    Value x;
    x.k = V_INT;
    x.i = v;
    return x;
}

Value makeTxt(std::string v) {
    Value x;
    x.k = V_TXT;
    x.s = std::move(v);
    return x;
}

// Total order for sorting, grouping and DISTINCT: NULL < numbers < texts.
// Two NULLs compare equal.
int cmpTotal(const Value& a, const Value& b) {
    if (a.k != b.k) return a.k < b.k ? -1 : 1;
    if (a.k == V_INT) return a.i < b.i ? -1 : (a.i > b.i ? 1 : 0);
    if (a.k == V_TXT) {
        int c = a.s.compare(b.s);
        return c < 0 ? -1 : (c > 0 ? 1 : 0);
    }
    return 0;
}

struct KeyLess {
    bool operator()(const std::vector<Value>& a, const std::vector<Value>& b) const {
        size_t n = std::min(a.size(), b.size());
        for (size_t i = 0; i < n; i++) {
            int c = cmpTotal(a[i], b[i]);
            if (c != 0) return c < 0;
        }
        return a.size() < b.size();
    }
};

struct ValLess {
    bool operator()(const Value& a, const Value& b) const { return cmpTotal(a, b) < 0; }
};

std::string textOf(const Value& v) { return v.k == V_INT ? std::to_string(v.i) : v.s; }

// UTF-8 to code points. Bytes that are not valid UTF-8 are taken one by one.
std::u32string decodeUtf8(const std::string& s) {
    std::u32string out;
    size_t i = 0;
    while (i < s.size()) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        if (c < 0x80) {
            out.push_back(c);
            i++;
            continue;
        }
        size_t len = 0;
        char32_t cp = 0;
        if ((c & 0xE0) == 0xC0) {
            len = 2;
            cp = c & 0x1F;
        } else if ((c & 0xF0) == 0xE0) {
            len = 3;
            cp = c & 0x0F;
        } else if ((c & 0xF8) == 0xF0) {
            len = 4;
            cp = c & 0x07;
        }
        bool ok = len != 0 && i + len <= s.size();
        for (size_t k = 1; ok && k < len; k++) {
            unsigned char cc = static_cast<unsigned char>(s[i + k]);
            if ((cc & 0xC0) != 0x80) {
                ok = false;
            } else {
                cp = (cp << 6) | (cc & 0x3F);
            }
        }
        if (ok) {
            out.push_back(cp);
            i += len;
        } else {
            out.push_back(c);
            i++;
        }
    }
    return out;
}

// Truth of a value used as a condition: 0 false, 1 true, 2 unknown (NULL).
int truth(const Value& v) {
    if (v.k == V_NULL) return 2;
    if (v.k == V_TXT) fail("VALUE");
    return v.i != 0 ? 1 : 0;
}

Value fromTruth(int t) { return t == 2 ? makeNull() : makeInt(t); }

int and3(int a, int b) {
    if (a == 0 || b == 0) return 0;
    if (a == 2 || b == 2) return 2;
    return 1;
}

int or3(int a, int b) {
    if (a == 1 || b == 1) return 1;
    if (a == 2 || b == 2) return 2;
    return 0;
}

// Value of a digit string, or 2^63 + 1 when it is larger than that.
const unsigned long long kTwo63 = 9223372036854775808ULL;

unsigned long long digitsValue(const std::string& d) {
    unsigned long long v = 0;
    for (char c : d) {
        unsigned long long dg = static_cast<unsigned long long>(c - '0');
        if (v > (kTwo63 - dg) / 10) return kTwo63 + 1;
        v = v * 10 + dg;
    }
    return v;
}

// ============================================================ lexer

enum TokKind : unsigned char { T_KW, T_ID, T_NUM, T_STR, T_OP, T_END };

struct Token {
    TokKind kind;
    std::string text;  // keywords: upper case; strings: decoded contents
};

const std::set<std::string> kKeywords = {
    "TABLE",  "INSERT", "VALUES", "SELECT", "DISTINCT", "FROM",   "WHERE",  "GROUP",
    "BY",     "HAVING", "ORDER",  "LIMIT",  "OFFSET",   "JOIN",   "LEFT",   "ON",
    "AS",     "AND",    "OR",     "NOT",    "IS",       "NULL",   "IN",     "BETWEEN",
    "LIKE",   "CASE",   "WHEN",   "THEN",   "ELSE",     "END",    "ASC",    "DESC",
    "COALESCE", "LENGTH", "UPPER", "ABS",   "COUNT",    "SUM",    "MIN",    "MAX"};

// Never fails: characters that no rule accepts become an OP token "BAD",
// which makes the parser report a syntax error.
std::vector<Token> lex(const std::string& line) {
    std::vector<Token> out;
    const size_t n = line.size();
    size_t i = 0;
    auto isAlpha = [](char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); };
    auto isDigit = [](char c) { return c >= '0' && c <= '9'; };
    while (i < n) {
        char c = line[i];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f') {
            i++;
        } else if (isAlpha(c)) {
            size_t j = i;
            while (j < n && (isAlpha(line[j]) || isDigit(line[j]) || line[j] == '_')) j++;
            std::string w = line.substr(i, j - i);
            std::string up = w;
            for (char& ch : up) {
                if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
            }
            if (kKeywords.count(up)) {
                out.push_back({T_KW, up});
            } else {
                out.push_back({T_ID, w});
            }
            i = j;
        } else if (isDigit(c)) {
            size_t j = i;
            while (j < n && isDigit(line[j])) j++;
            out.push_back({T_NUM, line.substr(i, j - i)});
            i = j;
        } else if (c == '\'') {
            std::string v;
            size_t j = i + 1;
            bool closed = false;
            while (j < n) {
                if (line[j] == '\'') {
                    if (j + 1 < n && line[j + 1] == '\'') {
                        v.push_back('\'');
                        j += 2;
                        continue;
                    }
                    closed = true;
                    j++;
                    break;
                }
                v.push_back(line[j]);
                j++;
            }
            if (!closed) {
                out.push_back({T_OP, "BAD"});
                break;
            }
            out.push_back({T_STR, v});
            i = j;
        } else {
            std::string op;
            if (c == '<') {
                if (i + 1 < n && line[i + 1] == '=') {
                    op = "<=";
                } else if (i + 1 < n && line[i + 1] == '>') {
                    op = "<>";
                } else {
                    op = "<";
                }
            } else if (c == '>') {
                op = (i + 1 < n && line[i + 1] == '=') ? ">=" : ">";
            } else if (c == '|') {
                op = (i + 1 < n && line[i + 1] == '|') ? "||" : "BAD";
            } else if (std::string("(),*+-/%.=").find(c) != std::string::npos) {
                op = std::string(1, c);
            } else {
                op = "BAD";
            }
            out.push_back({T_OP, op});
            i += (op == "BAD") ? 1 : op.size();
        }
    }
    out.push_back({T_END, ""});
    return out;
}

// ============================================================ AST

enum NodeKind : unsigned char {
    K_LIT, K_COL, K_NEG, K_ADD, K_SUB, K_MUL, K_DIV, K_MOD, K_CONCAT,
    K_EQ, K_NE, K_LT, K_LE, K_GT, K_GE, K_ISNULL, K_ISNOTNULL,
    K_IN, K_BETWEEN, K_LIKE, K_NOT, K_AND, K_OR, K_CASE,
    K_COALESCE, K_LENGTH, K_UPPER, K_ABS,
    // aggregates: must stay last
    K_COUNTSTAR, K_COUNT, K_COUNTD, K_SUM, K_MIN, K_MAX
};

bool isAggKind(NodeKind k) { return k >= K_COUNTSTAR; }

bool isFuncName(const std::string& w) {
    return w == "COALESCE" || w == "LENGTH" || w == "UPPER" || w == "ABS" || w == "COUNT" ||
           w == "SUM" || w == "MIN" || w == "MAX";
}

struct Expr {
    NodeKind kind = K_LIT;
    Value lit;               // K_LIT
    std::string qual, name;  // K_COL: optional qualifier and column name
    int col = -1;            // K_COL: index in the joined row
    int aggId = -1;          // aggregates: slot in the group's aggregate values
    bool hasElse = false;    // K_CASE
    bool plainNum = false;   // the expression is a single number token
    std::string sig;         // normalized tokens, used to compare expressions
    std::vector<Expr*> kids;
};

// Signature of a bare column name, as produced for a single identifier token.
std::string sigName(const std::string& n) { return "I" + n + '\x01'; }

struct SelectItem {
    Expr* e = nullptr;
    std::string alias;  // empty when there is no AS
};

struct JoinSpec {
    std::string table, alias;
    bool left = false;
    Expr* on = nullptr;
};

struct OrderSpec {
    Expr* e = nullptr;
    bool desc = false;
};

struct SelectAst {
    bool distinct = false;
    bool star = false;
    std::vector<SelectItem> items;
    std::string baseTable, baseAlias;
    std::vector<JoinSpec> joins;
    Expr* where = nullptr;
    std::vector<Expr*> groupBy;
    Expr* having = nullptr;
    std::vector<OrderSpec> orderBy;
    bool hasLimit = false;
    long long limit = 0;
    long long offset = 0;
};

// ============================================================ parser

struct Parser {
    const std::vector<Token>& t;
    std::deque<Expr> pool;  // owns every expression node of the statement
    size_t p = 0;
    bool aggOK = false;  // aggregates allowed here (items, HAVING, ORDER BY)
    bool inAgg = false;  // inside an aggregate's argument

    explicit Parser(const std::vector<Token>& toks) : t(toks) {}

    // ---- token helpers
    const Token& cur() const { return t[p]; }

    bool kwAt(size_t k, const char* w) const {
        size_t q = p + k;
        return q < t.size() && t[q].kind == T_KW && t[q].text == w;
    }
    bool isKw(const char* w) const { return kwAt(0, w); }
    bool isOp(const char* o) const { return cur().kind == T_OP && cur().text == o; }
    bool acceptKw(const char* w) {
        if (isKw(w)) {
            p++;
            return true;
        }
        return false;
    }
    bool acceptOp(const char* o) {
        if (isOp(o)) {
            p++;
            return true;
        }
        return false;
    }
    void expectKw(const char* w) {
        if (!acceptKw(w)) fail("SYNTAX");
    }
    void expectOp(const char* o) {
        if (!acceptOp(o)) fail("SYNTAX");
    }
    std::string expectIdent() {
        if (cur().kind != T_ID) fail("SYNTAX");
        return t[p++].text;
    }

    // ---- node helpers
    Expr* node(NodeKind k) {
        pool.emplace_back();
        pool.back().kind = k;
        return &pool.back();
    }

    std::string sigOf(size_t st) const {
        std::string s;
        for (size_t i = st; i < p; i++) {
            const Token& tk = t[i];
            char kc = 'O';
            switch (tk.kind) {
                case T_KW: kc = 'K'; break;
                case T_ID: kc = 'I'; break;
                case T_NUM: kc = 'N'; break;
                case T_STR: kc = 'S'; break;
                default: kc = 'O'; break;
            }
            s += kc;
            s += tk.text;
            s += '\x01';
        }
        return s;
    }

    // Records the tokens consumed since `st` as the node's signature.
    Expr* fin(Expr* e, size_t st) {
        e->sig = sigOf(st);
        return e;
    }

    Expr* mk(NodeKind k, std::vector<Expr*> kids, size_t st) {
        Expr* n = node(k);
        n->kids = std::move(kids);
        return fin(n, st);
    }

    // ---- expressions, from loosest to tightest
    Expr* parseExpr() {
        size_t st = p;
        Expr* e = parseAnd();
        while (acceptKw("OR")) e = mk(K_OR, {e, parseAnd()}, st);
        return e;
    }

    Expr* parseAnd() {
        size_t st = p;
        Expr* e = parseNot();
        while (acceptKw("AND")) e = mk(K_AND, {e, parseNot()}, st);
        return e;
    }

    Expr* parseNot() {
        size_t st = p;
        if (acceptKw("NOT")) {
            Expr* a = parseNot();
            return mk(K_NOT, {a}, st);
        }
        return parseCmp();
    }

    Expr* parseCmp() {
        size_t st = p;
        Expr* l = parseAdd();
        NodeKind ck = K_EQ;
        bool isCmp = true;
        if (isOp("=")) ck = K_EQ;
        else if (isOp("<>")) ck = K_NE;
        else if (isOp("<")) ck = K_LT;
        else if (isOp("<=")) ck = K_LE;
        else if (isOp(">")) ck = K_GT;
        else if (isOp(">=")) ck = K_GE;
        else isCmp = false;
        if (isCmp) {
            p++;
            Expr* r = parseAdd();
            return mk(ck, {l, r}, st);
        }
        if (acceptKw("IS")) {
            bool neg = acceptKw("NOT");
            expectKw("NULL");
            return mk(neg ? K_ISNOTNULL : K_ISNULL, {l}, st);
        }
        bool neg = false;
        if (isKw("NOT") && (kwAt(1, "IN") || kwAt(1, "BETWEEN") || kwAt(1, "LIKE"))) {
            p++;
            neg = true;
        }
        if (acceptKw("IN")) {
            expectOp("(");
            std::vector<Expr*> kids{l};
            do {
                kids.push_back(parseExpr());
            } while (acceptOp(","));
            expectOp(")");
            Expr* n = mk(K_IN, kids, st);
            return neg ? mk(K_NOT, {n}, st) : n;
        }
        if (acceptKw("BETWEEN")) {
            Expr* lo = parseAdd();
            expectKw("AND");
            Expr* hi = parseAdd();
            Expr* n = mk(K_BETWEEN, {l, lo, hi}, st);
            return neg ? mk(K_NOT, {n}, st) : n;
        }
        if (acceptKw("LIKE")) {
            Expr* pat = parseAdd();
            Expr* n = mk(K_LIKE, {l, pat}, st);
            return neg ? mk(K_NOT, {n}, st) : n;
        }
        if (neg) fail("SYNTAX");
        return l;
    }

    Expr* parseAdd() {
        size_t st = p;
        Expr* e = parseMul();
        for (;;) {
            NodeKind k = K_ADD;
            if (isOp("+")) k = K_ADD;
            else if (isOp("-")) k = K_SUB;
            else if (isOp("||")) k = K_CONCAT;
            else break;
            p++;
            Expr* r = parseMul();
            e = mk(k, {e, r}, st);
        }
        return e;
    }

    Expr* parseMul() {
        size_t st = p;
        Expr* e = parseUnary();
        for (;;) {
            NodeKind k = K_MUL;
            if (isOp("*")) k = K_MUL;
            else if (isOp("/")) k = K_DIV;
            else if (isOp("%")) k = K_MOD;
            else break;
            p++;
            Expr* r = parseUnary();
            e = mk(k, {e, r}, st);
        }
        return e;
    }

    Expr* parseUnary() {
        size_t st = p;
        if (acceptOp("-")) {
            // -9223372036854775808 is a valid literal
            if (cur().kind == T_NUM && digitsValue(cur().text) == kTwo63) {
                p++;
                Expr* n = node(K_LIT);
                n->lit = makeInt(LLONG_MIN);
                return fin(n, st);
            }
            Expr* a = parseUnary();
            return mk(K_NEG, {a}, st);
        }
        return parsePrimary();
    }

    Expr* parsePrimary() {
        size_t st = p;
        const Token& tk = cur();
        if (tk.kind == T_NUM) {
            unsigned long long v = digitsValue(tk.text);
            if (v > static_cast<unsigned long long>(LLONG_MAX)) fail("SYNTAX");
            p++;
            Expr* n = node(K_LIT);
            n->lit = makeInt(static_cast<long long>(v));
            n->plainNum = true;
            return fin(n, st);
        }
        if (tk.kind == T_STR) {
            p++;
            Expr* n = node(K_LIT);
            n->lit = makeTxt(tk.text);
            return fin(n, st);
        }
        if (isKw("NULL")) {
            p++;
            return fin(node(K_LIT), st);
        }
        if (isOp("(")) {
            p++;
            Expr* e = parseExpr();
            expectOp(")");
            e->plainNum = false;
            return fin(e, st);
        }
        if (isKw("CASE")) return parseCase();
        if (tk.kind == T_KW && isFuncName(tk.text)) return parseFunc();
        if (tk.kind == T_ID) {
            std::string first = tk.text;
            p++;
            Expr* n = node(K_COL);
            if (acceptOp(".")) {
                n->qual = first;
                n->name = expectIdent();
            } else {
                n->name = first;
            }
            return fin(n, st);
        }
        fail("SYNTAX");
    }

    Expr* parseCase() {
        size_t st = p;
        expectKw("CASE");
        Expr* n = node(K_CASE);
        if (!isKw("WHEN")) fail("SYNTAX");
        while (acceptKw("WHEN")) {
            n->kids.push_back(parseExpr());
            expectKw("THEN");
            n->kids.push_back(parseExpr());
        }
        if (acceptKw("ELSE")) {
            n->kids.push_back(parseExpr());
            n->hasElse = true;
        }
        expectKw("END");
        return fin(n, st);
    }

    Expr* parseFunc() {
        size_t st = p;
        std::string name = cur().text;
        p++;
        expectOp("(");
        if (name == "COUNT" || name == "SUM" || name == "MIN" || name == "MAX") {
            if (!aggOK || inAgg) fail("SYNTAX");
            inAgg = true;
            Expr* n = nullptr;
            if (name == "COUNT" && acceptOp("*")) {
                n = node(K_COUNTSTAR);
            } else if (name == "COUNT") {
                bool dist = acceptKw("DISTINCT");
                n = node(dist ? K_COUNTD : K_COUNT);
                n->kids.push_back(parseExpr());
            } else {
                n = node(name == "SUM" ? K_SUM : (name == "MIN" ? K_MIN : K_MAX));
                n->kids.push_back(parseExpr());
            }
            expectOp(")");
            inAgg = false;
            return fin(n, st);
        }
        NodeKind k = K_ABS;
        std::size_t lo = 1;
        std::size_t hi = 1;
        if (name == "COALESCE") {
            k = K_COALESCE;
            hi = static_cast<std::size_t>(-1);
        } else if (name == "LENGTH") {
            k = K_LENGTH;
        } else if (name == "UPPER") {
            k = K_UPPER;
        }
        Expr* n = node(k);
        do {
            n->kids.push_back(parseExpr());
        } while (acceptOp(","));
        expectOp(")");
        if (n->kids.size() < lo || n->kids.size() > hi) fail("SYNTAX");
        return fin(n, st);
    }

    // ---- statements
    Value parseLiteral() {
        if (acceptKw("NULL")) return makeNull();
        if (cur().kind == T_STR) return makeTxt(t[p++].text);
        bool neg = acceptOp("-");
        if (cur().kind != T_NUM) fail("SYNTAX");
        unsigned long long v = digitsValue(t[p++].text);
        if (neg) {
            if (v == kTwo63) return makeInt(LLONG_MIN);
            if (v > kTwo63) fail("SYNTAX");
            return makeInt(-static_cast<long long>(v));
        }
        if (v >= kTwo63) fail("SYNTAX");
        return makeInt(static_cast<long long>(v));
    }

    long long numberLiteral() {
        if (cur().kind != T_NUM) fail("SYNTAX");
        unsigned long long v = digitsValue(t[p++].text);
        if (v > static_cast<unsigned long long>(LLONG_MAX)) fail("SYNTAX");
        return static_cast<long long>(v);
    }

    SelectAst parseSelect() {
        SelectAst s;
        expectKw("SELECT");
        s.distinct = acceptKw("DISTINCT");
        aggOK = true;
        if (acceptOp("*")) {
            s.star = true;
        } else {
            do {
                SelectItem it;
                it.e = parseExpr();
                if (acceptKw("AS")) it.alias = expectIdent();
                s.items.push_back(it);
            } while (acceptOp(","));
        }
        expectKw("FROM");
        aggOK = false;
        s.baseTable = expectIdent();
        s.baseAlias = s.baseTable;
        if (acceptKw("AS")) s.baseAlias = expectIdent();
        for (;;) {
            bool left = false;
            if (isKw("LEFT")) {
                p++;
                left = true;
                expectKw("JOIN");
            } else if (!acceptKw("JOIN")) {
                break;
            }
            JoinSpec j;
            j.left = left;
            j.table = expectIdent();
            j.alias = j.table;
            if (acceptKw("AS")) j.alias = expectIdent();
            expectKw("ON");
            j.on = parseExpr();
            s.joins.push_back(j);
        }
        if (acceptKw("WHERE")) s.where = parseExpr();
        if (acceptKw("GROUP")) {
            expectKw("BY");
            do {
                s.groupBy.push_back(parseExpr());
            } while (acceptOp(","));
        }
        if (acceptKw("HAVING")) {
            aggOK = true;
            s.having = parseExpr();
            aggOK = false;
        }
        if (acceptKw("ORDER")) {
            expectKw("BY");
            aggOK = true;
            do {
                OrderSpec o;
                o.e = parseExpr();
                if (acceptKw("DESC")) {
                    o.desc = true;
                } else {
                    acceptKw("ASC");
                }
                s.orderBy.push_back(o);
            } while (acceptOp(","));
            aggOK = false;
        }
        if (acceptKw("LIMIT")) {
            s.hasLimit = true;
            s.limit = numberLiteral();
            if (acceptKw("OFFSET")) s.offset = numberLiteral();
        }
        if (cur().kind != T_END) fail("SYNTAX");
        return s;
    }
};

// ============================================================ evaluation

using Row = std::vector<Value>;

// Where column values and aggregate results come from.
struct Ctx {
    const Row* row = nullptr;
    const std::vector<Value>* aggs = nullptr;
};

Value arith(NodeKind k, const Value& a, const Value& b) {
    if (a.k == V_NULL || b.k == V_NULL) return makeNull();
    if (a.k == V_TXT || b.k == V_TXT) fail("VALUE");
    long long r = 0;
    switch (k) {
        case K_ADD:
            if (__builtin_add_overflow(a.i, b.i, &r)) fail("VALUE");
            return makeInt(r);
        case K_SUB:
            if (__builtin_sub_overflow(a.i, b.i, &r)) fail("VALUE");
            return makeInt(r);
        case K_MUL:
            if (__builtin_mul_overflow(a.i, b.i, &r)) fail("VALUE");
            return makeInt(r);
        case K_DIV:
            if (b.i == 0) return makeNull();
            if (a.i == LLONG_MIN && b.i == -1) fail("VALUE");
            return makeInt(a.i / b.i);
        case K_MOD:
            if (b.i == 0) return makeNull();
            if (b.i == -1) return makeInt(0);
            return makeInt(a.i % b.i);
        default:
            break;
    }
    fail("SYNTAX");
}

Value compareOp(NodeKind k, const Value& a, const Value& b) {
    if (a.k == V_NULL || b.k == V_NULL) return makeNull();
    int c = cmpTotal(a, b);
    bool r = false;
    switch (k) {
        case K_EQ: r = c == 0; break;
        case K_NE: r = c != 0; break;
        case K_LT: r = c < 0; break;
        case K_LE: r = c <= 0; break;
        case K_GT: r = c > 0; break;
        case K_GE: r = c >= 0; break;
        default: break;
    }
    return makeInt(r ? 1 : 0);
}

// LIKE: '%' any sequence, '_' one code point, everything else itself.
bool likeMatch(const std::u32string& s, const std::u32string& p) {
    const size_t none = std::u32string::npos;
    size_t i = 0, j = 0, star = none, mark = 0;
    while (i < s.size()) {
        if (j < p.size() && p[j] == U'%') {
            star = j++;
            mark = i;
        } else if (j < p.size() && (p[j] == U'_' || p[j] == s[i])) {
            i++;
            j++;
        } else if (star != none) {
            j = star + 1;
            i = ++mark;
        } else {
            return false;
        }
    }
    while (j < p.size() && p[j] == U'%') j++;
    return j == p.size();
}

Value eval(const Expr* e, const Ctx& c) {
    switch (e->kind) {
        case K_LIT:
            return e->lit;
        case K_COL:
            return c.row ? (*c.row)[e->col] : makeNull();
        case K_COUNTSTAR:
        case K_COUNT:
        case K_COUNTD:
        case K_SUM:
        case K_MIN:
        case K_MAX:
            return (*c.aggs)[e->aggId];
        case K_NEG: {
            Value v = eval(e->kids[0], c);
            if (v.k == V_NULL) return v;
            if (v.k == V_TXT || v.i == LLONG_MIN) fail("VALUE");
            return makeInt(-v.i);
        }
        case K_ADD:
        case K_SUB:
        case K_MUL:
        case K_DIV:
        case K_MOD: {
            Value a = eval(e->kids[0], c);
            Value b = eval(e->kids[1], c);
            return arith(e->kind, a, b);
        }
        case K_CONCAT: {
            Value a = eval(e->kids[0], c);
            Value b = eval(e->kids[1], c);
            if (a.k == V_NULL || b.k == V_NULL) return makeNull();
            return makeTxt(textOf(a) + textOf(b));
        }
        case K_EQ:
        case K_NE:
        case K_LT:
        case K_LE:
        case K_GT:
        case K_GE: {
            Value a = eval(e->kids[0], c);
            Value b = eval(e->kids[1], c);
            return compareOp(e->kind, a, b);
        }
        case K_ISNULL:
            return makeInt(eval(e->kids[0], c).k == V_NULL ? 1 : 0);
        case K_ISNOTNULL:
            return makeInt(eval(e->kids[0], c).k != V_NULL ? 1 : 0);
        case K_IN: {
            Value x = eval(e->kids[0], c);
            std::vector<Value> list;
            for (size_t i = 1; i < e->kids.size(); i++) list.push_back(eval(e->kids[i], c));
            if (x.k == V_NULL) return makeNull();
            bool anyNull = false;
            for (const Value& v : list) {
                if (v.k == V_NULL) {
                    anyNull = true;
                } else if (cmpTotal(x, v) == 0) {
                    return makeInt(1);
                }
            }
            return anyNull ? makeNull() : makeInt(0);
        }
        case K_BETWEEN: {
            Value x = eval(e->kids[0], c);
            Value lo = eval(e->kids[1], c);
            Value hi = eval(e->kids[2], c);
            int t1 = truth(compareOp(K_GE, x, lo));
            int t2 = truth(compareOp(K_LE, x, hi));
            return fromTruth(and3(t1, t2));
        }
        case K_LIKE: {
            Value x = eval(e->kids[0], c);
            Value pat = eval(e->kids[1], c);
            if (x.k == V_NULL || pat.k == V_NULL) return makeNull();
            bool ok = likeMatch(decodeUtf8(textOf(x)), decodeUtf8(textOf(pat)));
            return makeInt(ok ? 1 : 0);
        }
        case K_NOT: {
            int t = truth(eval(e->kids[0], c));
            return fromTruth(t == 2 ? 2 : 1 - t);
        }
        case K_AND: {
            int a = truth(eval(e->kids[0], c));
            int b = truth(eval(e->kids[1], c));
            return fromTruth(and3(a, b));
        }
        case K_OR: {
            int a = truth(eval(e->kids[0], c));
            int b = truth(eval(e->kids[1], c));
            return fromTruth(or3(a, b));
        }
        case K_CASE: {
            size_t n = e->kids.size();
            size_t pairs = (e->hasElse ? n - 1 : n) / 2;
            for (size_t i = 0; i < pairs; i++) {
                if (truth(eval(e->kids[2 * i], c)) == 1) return eval(e->kids[2 * i + 1], c);
            }
            if (e->hasElse) return eval(e->kids.back(), c);
            return makeNull();
        }
        case K_COALESCE: {
            for (const Expr* k : e->kids) {
                Value v = eval(k, c);
                if (v.k != V_NULL) return v;
            }
            return makeNull();
        }
        case K_LENGTH: {
            Value v = eval(e->kids[0], c);
            if (v.k == V_NULL) return v;
            return makeInt(static_cast<long long>(decodeUtf8(textOf(v)).size()));
        }
        case K_UPPER: {
            Value v = eval(e->kids[0], c);
            if (v.k == V_NULL) return v;
            std::string s = textOf(v);
            for (char& ch : s) {
                if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
            }
            return makeTxt(s);
        }
        case K_ABS: {
            Value v = eval(e->kids[0], c);
            if (v.k == V_NULL) return v;
            if (v.k == V_TXT || v.i == LLONG_MIN) fail("VALUE");
            return makeInt(v.i < 0 ? -v.i : v.i);
        }
        default:
            break;
    }
    fail("SYNTAX");
}

// Aggregate values of one group. `rows` may be empty (no GROUP BY, no rows).
std::vector<Value> computeAggs(const std::vector<Expr*>& aggs, const std::vector<const Row*>& rows) {
    std::vector<Value> res;
    res.reserve(aggs.size());
    for (const Expr* a : aggs) {
        switch (a->kind) {
            case K_COUNTSTAR:
                res.push_back(makeInt(static_cast<long long>(rows.size())));
                break;
            case K_COUNT: {
                long long n = 0;
                for (const Row* r : rows) {
                    Ctx c;
                    c.row = r;
                    if (eval(a->kids[0], c).k != V_NULL) n++;
                }
                res.push_back(makeInt(n));
                break;
            }
            case K_COUNTD: {
                std::set<Value, ValLess> seen;
                for (const Row* r : rows) {
                    Ctx c;
                    c.row = r;
                    Value v = eval(a->kids[0], c);
                    if (v.k != V_NULL) seen.insert(v);
                }
                res.push_back(makeInt(static_cast<long long>(seen.size())));
                break;
            }
            case K_SUM: {
                __int128 acc = 0;
                bool any = false;
                for (const Row* r : rows) {
                    Ctx c;
                    c.row = r;
                    Value v = eval(a->kids[0], c);
                    if (v.k == V_NULL) continue;
                    if (v.k == V_TXT) fail("VALUE");
                    acc += v.i;
                    any = true;
                }
                if (!any) {
                    res.push_back(makeNull());
                } else {
                    if (acc > static_cast<__int128>(LLONG_MAX) || acc < static_cast<__int128>(LLONG_MIN)) {
                        fail("VALUE");
                    }
                    res.push_back(makeInt(static_cast<long long>(acc)));
                }
                break;
            }
            case K_MIN:
            case K_MAX: {
                bool has = false;
                Value best;
                for (const Row* r : rows) {
                    Ctx c;
                    c.row = r;
                    Value v = eval(a->kids[0], c);
                    if (v.k == V_NULL) continue;
                    if (!has) {
                        best = v;
                        has = true;
                    } else {
                        int cmp = cmpTotal(v, best);
                        if ((a->kind == K_MIN && cmp < 0) || (a->kind == K_MAX && cmp > 0)) best = v;
                    }
                }
                res.push_back(has ? best : makeNull());
                break;
            }
            default:
                res.push_back(makeNull());
                break;
        }
    }
    return res;
}

// ============================================================ tables and binding

struct Table {
    std::vector<std::string> cols;
    std::vector<Row> rows;
};

std::map<std::string, Table> g_tables;

struct Source {
    const Table* tab = nullptr;
    std::string alias;
    int offset = 0;  // index of the source's first column in the joined row
};

// Resolves a column among the first `nvis` sources.
int resolveCol(const std::vector<Source>& srcs, int nvis, const std::string& qual, const std::string& name) {
    if (!qual.empty()) {
        for (int s = 0; s < nvis; s++) {
            if (srcs[s].alias != qual) continue;
            const std::vector<std::string>& cols = srcs[s].tab->cols;
            for (size_t j = 0; j < cols.size(); j++) {
                if (cols[j] == name) return srcs[s].offset + static_cast<int>(j);
            }
            fail("NAME");
        }
        fail("NAME");
    }
    int found = -1;
    int cnt = 0;
    for (int s = 0; s < nvis; s++) {
        const std::vector<std::string>& cols = srcs[s].tab->cols;
        for (size_t j = 0; j < cols.size(); j++) {
            if (cols[j] == name) {
                cnt++;
                found = srcs[s].offset + static_cast<int>(j);
            }
        }
    }
    if (cnt != 1) fail("NAME");
    return found;
}

void bindExpr(Expr* e, const std::vector<Source>& srcs, int nvis, std::vector<Expr*>& aggs) {
    if (e->kind == K_COL && e->col < 0) e->col = resolveCol(srcs, nvis, e->qual, e->name);
    if (isAggKind(e->kind)) {
        e->aggId = static_cast<int>(aggs.size());
        aggs.push_back(e);
    }
    for (Expr* k : e->kids) bindExpr(k, srcs, nvis, aggs);
}

// In a query with groups, columns outside aggregates must sit inside an
// expression that has the same tokens as a GROUP BY expression.
void checkGrouped(const Expr* e, const std::vector<Expr*>& groupBy) {
    if (!e->sig.empty()) {
        for (const Expr* g : groupBy) {
            if (g->sig == e->sig) return;
        }
    }
    if (isAggKind(e->kind)) return;
    if (e->kind == K_COL) fail("NAME");
    for (const Expr* k : e->kids) checkGrouped(k, groupBy);
}

// ============================================================ statements

std::string execSelect(const std::vector<Token>& toks) {
    Parser ps(toks);
    SelectAst ast = ps.parseSelect();

    // FROM and JOIN sources
    std::vector<Source> srcs;
    auto addSource = [&](const std::string& tname, const std::string& alias) {
        auto it = g_tables.find(tname);
        if (it == g_tables.end()) fail("NAME");
        for (const Source& s : srcs) {
            if (s.alias == alias) fail("NAME");
        }
        int off = 0;
        if (!srcs.empty()) off = srcs.back().offset + static_cast<int>(srcs.back().tab->cols.size());
        srcs.push_back(Source{&it->second, alias, off});
    };
    addSource(ast.baseTable, ast.baseAlias);
    for (const JoinSpec& j : ast.joins) addSource(j.table, j.alias);
    const int nAll = static_cast<int>(srcs.size());

    // bind names (NAME errors are found even without rows)
    std::vector<Expr*> aggs;
    for (size_t k = 0; k < ast.joins.size(); k++) {
        bindExpr(ast.joins[k].on, srcs, static_cast<int>(k) + 2, aggs);
    }
    if (ast.where) bindExpr(ast.where, srcs, nAll, aggs);
    for (Expr* g : ast.groupBy) bindExpr(g, srcs, nAll, aggs);

    struct Item {
        Expr* e;
        std::string name;
        bool hasName;
    };
    std::vector<Item> items;
    if (ast.star) {
        for (int s = 0; s < nAll; s++) {
            const Table& tb = *srcs[s].tab;
            for (size_t j = 0; j < tb.cols.size(); j++) {
                ps.pool.emplace_back();
                Expr* c = &ps.pool.back();
                c->kind = K_COL;
                c->name = tb.cols[j];
                c->col = srcs[s].offset + static_cast<int>(j);
                c->sig = sigName(c->name);
                items.push_back(Item{c, c->name, true});
            }
        }
    } else {
        for (const SelectItem& it : ast.items) {
            bindExpr(it.e, srcs, nAll, aggs);
            Item x{it.e, it.alias, !it.alias.empty()};
            if (!x.hasName && it.e->kind == K_COL) {
                x.name = it.e->name;
                x.hasName = true;
            }
            items.push_back(x);
        }
    }
    if (ast.having) bindExpr(ast.having, srcs, nAll, aggs);

    // ORDER BY keys: item number, item name, identical item, or an expression
    struct Key {
        int mapIdx;  // index of the item used as key, or -1
        Expr* e;     // expression to evaluate when mapIdx < 0
        bool desc;
    };
    std::vector<Key> keys;
    for (const OrderSpec& os : ast.orderBy) {
        Key key{-1, nullptr, os.desc};
        Expr* e = os.e;
        if (e->plainNum) {
            if (e->lit.i < 1 || e->lit.i > static_cast<long long>(items.size())) fail("NAME");
            key.mapIdx = static_cast<int>(e->lit.i) - 1;
        } else {
            if (e->kind == K_COL && e->qual.empty() && e->sig == sigName(e->name)) {
                for (size_t i = 0; i < items.size() && key.mapIdx < 0; i++) {
                    if (items[i].hasName && items[i].name == e->name) key.mapIdx = static_cast<int>(i);
                }
            }
            if (key.mapIdx < 0 && !e->sig.empty()) {
                for (size_t i = 0; i < items.size() && key.mapIdx < 0; i++) {
                    if (items[i].e->sig == e->sig) key.mapIdx = static_cast<int>(i);
                }
            }
            if (key.mapIdx < 0) {
                if (ast.distinct) fail("NAME");
                bindExpr(e, srcs, nAll, aggs);
                key.e = e;
            }
        }
        keys.push_back(key);
    }

    const bool grouped = !ast.groupBy.empty() || !aggs.empty();
    if (grouped) {
        for (const Item& it : items) checkGrouped(it.e, ast.groupBy);
        if (ast.having) checkGrouped(ast.having, ast.groupBy);
        for (const Key& k : keys) {
            if (k.e) checkGrouped(k.e, ast.groupBy);
        }
    }

    // FROM and JOIN: build the joined rows
    std::vector<Row> cur = srcs[0].tab->rows;
    for (size_t k = 0; k < ast.joins.size(); k++) {
        const Table& rt = *srcs[k + 1].tab;
        const JoinSpec& js = ast.joins[k];
        std::vector<Row> next;
        for (const Row& l : cur) {
            bool matched = false;
            for (const Row& r : rt.rows) {
                Row comb;
                comb.reserve(l.size() + r.size());
                comb.insert(comb.end(), l.begin(), l.end());
                comb.insert(comb.end(), r.begin(), r.end());
                Ctx c;
                c.row = &comb;
                if (truth(eval(js.on, c)) == 1) {
                    matched = true;
                    next.push_back(std::move(comb));
                }
            }
            if (!matched && js.left) {
                Row comb = l;
                comb.resize(l.size() + rt.cols.size(), makeNull());
                next.push_back(std::move(comb));
            }
        }
        cur = std::move(next);
    }

    // WHERE
    if (ast.where) {
        std::vector<Row> kept;
        for (Row& r : cur) {
            Ctx c;
            c.row = &r;
            if (truth(eval(ast.where, c)) == 1) kept.push_back(std::move(r));
        }
        cur = std::move(kept);
    }

    // items and keys of every output row
    struct Out {
        Row vals;
        Row keys;
    };
    std::vector<Out> outs;
    auto emit = [&](const Ctx& c) {
        Out o;
        for (const Item& it : items) o.vals.push_back(eval(it.e, c));
        for (const Key& k : keys) {
            o.keys.push_back(k.mapIdx >= 0 ? o.vals[k.mapIdx] : eval(k.e, c));
        }
        outs.push_back(std::move(o));
    };

    if (!grouped) {
        for (const Row& r : cur) {
            Ctx c;
            c.row = &r;
            if (ast.having && truth(eval(ast.having, c)) != 1) continue;
            emit(c);
        }
    } else {
        std::vector<std::vector<const Row*>> groups;
        if (!ast.groupBy.empty()) {
            std::map<std::vector<Value>, size_t, KeyLess> index;
            for (const Row& r : cur) {
                Ctx c;
                c.row = &r;
                std::vector<Value> gk;
                for (Expr* g : ast.groupBy) gk.push_back(eval(g, c));
                auto it = index.find(gk);
                if (it == index.end()) {
                    index.emplace(gk, groups.size());
                    groups.push_back(std::vector<const Row*>{&r});
                } else {
                    groups[it->second].push_back(&r);
                }
            }
        } else {
            groups.emplace_back();
            for (const Row& r : cur) groups[0].push_back(&r);
        }
        for (const auto& g : groups) {
            std::vector<Value> aggVals = computeAggs(aggs, g);
            Ctx c;
            c.row = g.empty() ? nullptr : g[0];
            c.aggs = &aggVals;
            if (ast.having && truth(eval(ast.having, c)) != 1) continue;
            emit(c);
        }
    }

    // DISTINCT (keeps the first of equal rows)
    if (ast.distinct) {
        std::set<Row, KeyLess> seen;
        std::vector<Out> kept;
        kept.reserve(outs.size());
        for (Out& o : outs) {
            if (seen.insert(o.vals).second) kept.push_back(std::move(o));
        }
        outs = std::move(kept);
    }

    // ORDER BY (stable; NULL first in ASC, last in DESC)
    if (!keys.empty()) {
        std::stable_sort(outs.begin(), outs.end(), [&keys](const Out& a, const Out& b) {
            for (size_t i = 0; i < keys.size(); i++) {
                int c = cmpTotal(a.keys[i], b.keys[i]);
                if (keys[i].desc) c = -c;
                if (c != 0) return c < 0;
            }
            return false;
        });
    }

    // LIMIT and OFFSET
    const size_t total = outs.size();
    const size_t start = std::min(total, static_cast<size_t>(ast.offset));
    size_t end = total;
    if (ast.hasLimit) {
        size_t avail = total - start;
        size_t lim = std::min(avail, static_cast<size_t>(ast.limit));
        end = start + lim;
    }

    std::string res;
    for (size_t r = start; r < end; r++) {
        const Row& vals = outs[r].vals;
        for (size_t j = 0; j < vals.size(); j++) {
            if (j > 0) res += '|';
            const Value& v = vals[j];
            if (v.k == V_NULL) {
                res += "NULL";
            } else {
                res += textOf(v);
            }
        }
        res += '\n';
    }
    res += "(" + std::to_string(end - start) + " rows)\n";
    return res;
}

void runCreate(const std::vector<Token>& toks) {
    Parser ps(toks);
    ps.expectKw("TABLE");
    std::string name = ps.expectIdent();
    ps.expectOp("(");
    Table tb;
    do {
        tb.cols.push_back(ps.expectIdent());
    } while (ps.acceptOp(","));
    ps.expectOp(")");
    g_tables[name] = std::move(tb);
}

void runInsert(const std::vector<Token>& toks) {
    Parser ps(toks);
    ps.expectKw("INSERT");
    std::string name = ps.expectIdent();
    ps.expectKw("VALUES");
    std::vector<Row> rows;
    do {
        ps.expectOp("(");
        Row row;
        do {
            row.push_back(ps.parseLiteral());
        } while (ps.acceptOp(","));
        ps.expectOp(")");
        rows.push_back(std::move(row));
    } while (ps.acceptOp(","));
    auto it = g_tables.find(name);
    if (it == g_tables.end()) return;
    for (Row& r : rows) {
        r.resize(it->second.cols.size(), makeNull());
        it->second.rows.push_back(std::move(r));
    }
}

}  // namespace

int main() {
    std::ios::sync_with_stdio(false);
    std::string out;
    std::string line;
    while (std::getline(std::cin, line)) {
        std::vector<Token> toks = lex(line);
        if (toks.size() == 1) continue;  // empty line
        const Token& first = toks[0];
        if (first.kind == T_KW && first.text == "TABLE") {
            try {
                runCreate(toks);
            } catch (const QueryError&) {
            }
        } else if (first.kind == T_KW && first.text == "INSERT") {
            try {
                runInsert(toks);
            } catch (const QueryError&) {
            }
        } else if (first.kind == T_KW && first.text == "SELECT") {
            try {
                out += execSelect(toks);
            } catch (const QueryError& e) {
                out += "ERROR " + e.kind + "\n";
            }
        } else {
            out += "ERROR SYNTAX\n";
        }
    }
    std::cout << out;
    return 0;
}
