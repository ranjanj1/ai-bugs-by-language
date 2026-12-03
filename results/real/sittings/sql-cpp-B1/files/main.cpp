// Interpreter for a small SQL-like language: TABLE, INSERT and SELECT.
// Reads statements line by line from standard input, writes results to standard output.
#include <algorithm>
#include <cstdint>
#include <iostream>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace {

struct SqlError {
    std::string kind;  // "SYNTAX", "NAME" or "VALUE"
};

[[noreturn]] void fail(const char* kind) { throw SqlError{kind}; }

// ============================================================== values

enum VT : uint8_t { V_NULL = 0, V_INT = 1, V_TXT = 2 };

struct Value {
    VT t = V_NULL;
    int64_t i = 0;
    std::string s;
};

Value mkNum(int64_t x) {
    Value v;
    v.t = V_INT;
    v.i = x;
    return v;
}

Value mkTxt(std::string x) {
    Value v;
    v.t = V_TXT;
    v.s = std::move(x);
    return v;
}

// Three-valued truth (0, 1, or 2 = unknown) as a SQL value.
Value tri(int t) { return t == 2 ? Value() : mkNum(t); }

const Value kNullValue{};

// Total order: NULL < numbers < texts; numbers by value, texts by code point
// (UTF-8 byte order). Used for comparisons, sorting, grouping and DISTINCT.
int cmpAny(const Value& a, const Value& b) {
    if (a.t != b.t) return a.t < b.t ? -1 : 1;
    if (a.t == V_INT) return a.i < b.i ? -1 : (a.i > b.i ? 1 : 0);
    if (a.t == V_TXT) {
        int c = a.s.compare(b.s);
        return c < 0 ? -1 : (c > 0 ? 1 : 0);
    }
    return 0;
}

struct RowLess {
    bool operator()(const std::vector<Value>& a, const std::vector<Value>& b) const {
        size_t n = std::min(a.size(), b.size());
        for (size_t k = 0; k < n; ++k) {
            int c = cmpAny(a[k], b[k]);
            if (c != 0) return c < 0;
        }
        return a.size() < b.size();
    }
};

std::string toText(const Value& v) {
    if (v.t == V_INT) return std::to_string(v.i);
    return v.s;
}

std::string valueOut(const Value& v) {
    if (v.t == V_NULL) return "NULL";
    return toText(v);
}

// Lenient UTF-8 decoding into code points.
std::vector<uint32_t> decodeUtf8(const std::string& s) {
    std::vector<uint32_t> out;
    size_t i = 0, n = s.size();
    while (i < n) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        size_t len = 1;
        if (c >= 0xF0 && c < 0xF8) len = 4;
        else if (c >= 0xE0 && c < 0xF0) len = 3;
        else if (c >= 0xC0 && c < 0xE0) len = 2;
        if (i + len > n) len = 1;
        uint32_t cp = c;
        if (len > 1) {
            cp = c & (0xFFu >> (len + 1));
            for (size_t k = 1; k < len; ++k)
                cp = (cp << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3Fu);
        }
        out.push_back(cp);
        i += len;
    }
    return out;
}

// Parses decimal digits into a 64-bit value; `neg` allows down to INT64_MIN.
// Anything outside the range is a SYNTAX error.
int64_t digitsToInt(const std::string& d, bool neg) {
    const uint64_t lim = 1ULL << 63;
    uint64_t v = 0;
    for (char c : d) {
        uint64_t dg = static_cast<uint64_t>(c - '0');
        if (v > (lim - dg) / 10) fail("SYNTAX");
        v = v * 10 + dg;
    }
    if (neg) {
        if (v == lim) return INT64_MIN;
        return -static_cast<int64_t>(v);
    }
    if (v > static_cast<uint64_t>(INT64_MAX)) fail("SYNTAX");
    return static_cast<int64_t>(v);
}

// ============================================================== tokens

enum TokType { T_WORD, T_NUM, T_STR, T_PUNCT };

struct Token {
    TokType type = T_WORD;
    std::string text;  // word: as written; number: digits; string: decoded; punct: symbol
    std::string up;    // word: upper-case form
    bool kw = false;   // word is one of the language's words
    std::string key;   // identity used to compare token sequences ("same tokens")
};

std::vector<Token> g_toks;  // tokens of the statement being processed

const std::set<std::string> kKeywords = {
    "TABLE", "INSERT", "VALUES", "SELECT", "DISTINCT", "FROM", "WHERE", "GROUP", "BY",
    "HAVING", "ORDER", "LIMIT", "OFFSET", "AS", "JOIN", "LEFT", "ON", "AND", "OR", "NOT",
    "IS", "NULL", "IN", "BETWEEN", "LIKE", "CASE", "WHEN", "THEN", "ELSE", "END", "ASC",
    "DESC", "COUNT", "SUM", "MIN", "MAX", "COALESCE", "LENGTH", "UPPER", "ABS"};

bool isAlphaC(char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); }
bool isDigitC(char c) { return c >= '0' && c <= '9'; }

std::vector<Token> tokenize(const std::string& line) {
    std::vector<Token> out;
    size_t i = 0, n = line.size();
    while (i < n) {
        char c = line[i];
        if (c == ' ' || c == '\t' || c == '\r') {
            ++i;
            continue;
        }
        Token tk;
        if (isAlphaC(c)) {
            size_t j = i;
            while (j < n && (isAlphaC(line[j]) || isDigitC(line[j]) || line[j] == '_')) ++j;
            tk.type = T_WORD;
            tk.text = line.substr(i, j - i);
            tk.up = tk.text;
            for (char& ch : tk.up)
                if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 32);
            tk.kw = kKeywords.count(tk.up) > 0;
            tk.key = tk.kw ? tk.up : tk.text;
            i = j;
        } else if (isDigitC(c)) {
            size_t j = i;
            while (j < n && isDigitC(line[j])) ++j;
            tk.type = T_NUM;
            tk.text = line.substr(i, j - i);
            tk.key = tk.text;
            i = j;
        } else if (c == '\'') {
            size_t j = i + 1;
            std::string val;
            bool closed = false;
            while (j < n) {
                if (line[j] == '\'') {
                    if (j + 1 < n && line[j + 1] == '\'') {
                        val += '\'';
                        j += 2;
                    } else {
                        ++j;
                        closed = true;
                        break;
                    }
                } else {
                    val += line[j];
                    ++j;
                }
            }
            if (!closed) fail("SYNTAX");
            tk.type = T_STR;
            tk.text = val;
            tk.key = std::string("\x02") + val;
            i = j;
        } else {
            static const char* const two[] = {"<>", "<=", ">=", "||"};
            bool done = false;
            if (i + 1 < n) {
                for (const char* op : two) {
                    if (line[i] == op[0] && line[i + 1] == op[1]) {
                        tk.type = T_PUNCT;
                        tk.text = op;
                        i += 2;
                        done = true;
                        break;
                    }
                }
            }
            if (!done) {
                if (std::string("(),*+-/%=<>.").find(c) == std::string::npos) fail("SYNTAX");
                tk.type = T_PUNCT;
                tk.text = std::string(1, c);
                ++i;
            }
            tk.key = tk.text;
        }
        out.push_back(std::move(tk));
    }
    return out;
}

// ============================================================== syntax tree

enum NK {
    N_LIT, N_COL, N_NEG, N_NOT, N_AND, N_OR, N_BIN, N_CMP, N_ISNULL,
    N_IN, N_BETWEEN, N_LIKE, N_CASE, N_FUNC, N_AGG
};
enum BinOp { B_ADD, B_SUB, B_MUL, B_DIV, B_MOD, B_CAT };
enum CmpOp { C_EQ, C_NE, C_LT, C_LE, C_GT, C_GE };
enum FnOp { F_COALESCE, F_LENGTH, F_UPPER, F_ABS };
enum AggOp { A_COUNT, A_SUM, A_MIN, A_MAX };

struct Node {
    NK k = N_LIT;
    int op = 0;
    bool neg = false;        // NOT IN / NOT BETWEEN / NOT LIKE; IS NOT NULL
    bool distinct = false;   // COUNT(DISTINCT x)
    bool star = false;       // COUNT(*)
    bool hasElse = false;    // CASE ... ELSE
    bool groupMatch = false; // subtree is written like a GROUP BY expression
    Value lit;
    std::string qual, name;  // column reference
    std::string syn;         // signature for nodes without tokens (star expansion)
    int col = -1;            // resolved index in the joined row
    int tb = -1, te = -1;    // token span [tb, te)
    std::vector<Node> kids;
};

Node mkNode(NK k, size_t s, size_t e, std::vector<Node> kids = {}) {
    Node n;
    n.k = k;
    n.tb = static_cast<int>(s);
    n.te = static_cast<int>(e);
    n.kids = std::move(kids);
    return n;
}

// Token-sequence signature of a node, used to match GROUP BY expressions.
std::string sigOf(const Node& n) {
    if (n.tb < 0) return n.syn;
    std::string s;
    for (int k = n.tb; k < n.te; ++k) {
        if (k > n.tb) s += '\x01';
        s += g_toks[static_cast<size_t>(k)].key;
    }
    return s;
}

struct Table;

struct SelectItem {
    Node expr;
    bool hasAs = false;
    std::string asName;
};

struct Source {
    std::string tname, alias;
    bool left = false;
    bool hasOn = false;
    Node on;
    Table* tab = nullptr;  // filled in during name resolution
    int off = 0;           // first column in the joined row
};

struct OrderKey {
    Node expr;
    bool desc = false;
    bool isNum = false;  // expression is just a number literal
    int64_t num = 0;
    bool isName = false;  // expression is just a bare name
    std::string name;
};

struct SelectStmt {
    bool distinct = false;
    bool star = false;
    std::vector<SelectItem> items;
    std::vector<Source> sources;
    bool hasWhere = false;
    Node where;
    std::vector<Node> groupBy;
    bool hasHaving = false;
    Node having;
    std::vector<OrderKey> order;
    bool hasLimit = false;
    int64_t limit = 0;
    int64_t offset = 0;
    bool sawAgg = false;
};

// ============================================================== parser

struct Parser {
    const std::vector<Token>& t;
    size_t p = 0;
    bool sawAgg = false;

    explicit Parser(const std::vector<Token>& toks) : t(toks) {}

    bool atEnd() const { return p >= t.size(); }

    bool isKw(const char* k, size_t off = 0) const {
        return p + off < t.size() && t[p + off].type == T_WORD && t[p + off].kw && t[p + off].up == k;
    }
    bool isP(const char* s, size_t off = 0) const {
        return p + off < t.size() && t[p + off].type == T_PUNCT && t[p + off].text == s;
    }
    void expectKw(const char* k) {
        if (!isKw(k)) fail("SYNTAX");
        ++p;
    }
    void expectP(const char* s) {
        if (!isP(s)) fail("SYNTAX");
        ++p;
    }
    std::string identName() {
        if (atEnd() || t[p].type != T_WORD || t[p].kw) fail("SYNTAX");
        return t[p++].text;
    }
    int64_t countTok() {
        if (atEnd() || t[p].type != T_NUM) fail("SYNTAX");
        return digitsToInt(t[p++].text, false);
    }

    // Literal of an INSERT: optional '-' before a number, a text, or NULL.
    Value insertLit() {
        bool neg = false;
        if (isP("-")) {
            neg = true;
            ++p;
        }
        if (atEnd()) fail("SYNTAX");
        const Token& x = t[p];
        if (x.type == T_NUM) {
            ++p;
            return mkNum(digitsToInt(x.text, neg));
        }
        if (x.type == T_STR && !neg) {
            ++p;
            return mkTxt(x.text);
        }
        if (x.type == T_WORD && x.kw && x.up == "NULL" && !neg) {
            ++p;
            return Value();
        }
        fail("SYNTAX");
    }

    // ---- expressions, loosest to tightest
    Node parseExpr(bool a) { return parseOr(a); }

    Node parseOr(bool a) {
        size_t s = p;
        Node l = parseAnd(a);
        while (isKw("OR")) {
            ++p;
            Node r = parseAnd(a);
            l = mkNode(N_OR, s, p, {std::move(l), std::move(r)});
        }
        return l;
    }

    Node parseAnd(bool a) {
        size_t s = p;
        Node l = parseNot(a);
        while (isKw("AND")) {
            ++p;
            Node r = parseNot(a);
            l = mkNode(N_AND, s, p, {std::move(l), std::move(r)});
        }
        return l;
    }

    Node parseNot(bool a) {
        size_t s = p;
        if (isKw("NOT")) {
            ++p;
            Node c = parseNot(a);
            return mkNode(N_NOT, s, p, {std::move(c)});
        }
        return parseCmp(a);
    }

    Node parseCmp(bool a) {
        size_t s = p;
        Node l = parseAdd(a);
        if (p < t.size() && t[p].type == T_PUNCT) {
            const std::string& sym = t[p].text;
            int op = -1;
            if (sym == "=") op = C_EQ;
            else if (sym == "<>") op = C_NE;
            else if (sym == "<") op = C_LT;
            else if (sym == "<=") op = C_LE;
            else if (sym == ">") op = C_GT;
            else if (sym == ">=") op = C_GE;
            if (op >= 0) {
                ++p;
                Node r = parseAdd(a);
                Node n = mkNode(N_CMP, s, p, {std::move(l), std::move(r)});
                n.op = op;
                return n;
            }
        }
        if (isKw("IS")) {
            ++p;
            bool neg = false;
            if (isKw("NOT")) {
                ++p;
                neg = true;
            }
            expectKw("NULL");
            Node n = mkNode(N_ISNULL, s, p, {std::move(l)});
            n.neg = neg;
            return n;
        }
        bool neg = false;
        if (isKw("NOT") && (isKw("IN", 1) || isKw("BETWEEN", 1) || isKw("LIKE", 1))) {
            ++p;
            neg = true;
        }
        if (isKw("IN")) {
            ++p;
            expectP("(");
            std::vector<Node> kids;
            kids.push_back(std::move(l));
            kids.push_back(parseExpr(a));
            while (isP(",")) {
                ++p;
                kids.push_back(parseExpr(a));
            }
            expectP(")");
            Node n = mkNode(N_IN, s, p, std::move(kids));
            n.neg = neg;
            return n;
        }
        if (isKw("BETWEEN")) {
            ++p;
            Node y = parseAdd(a);
            expectKw("AND");
            Node z = parseAdd(a);
            Node n = mkNode(N_BETWEEN, s, p, {std::move(l), std::move(y), std::move(z)});
            n.neg = neg;
            return n;
        }
        if (isKw("LIKE")) {
            ++p;
            Node pat = parseAdd(a);
            Node n = mkNode(N_LIKE, s, p, {std::move(l), std::move(pat)});
            n.neg = neg;
            return n;
        }
        return l;
    }

    Node parseAdd(bool a) {
        size_t s = p;
        Node l = parseMul(a);
        for (;;) {
            int op = -1;
            if (isP("+")) op = B_ADD;
            else if (isP("-")) op = B_SUB;
            else if (isP("||")) op = B_CAT;
            if (op < 0) break;
            ++p;
            Node r = parseMul(a);
            Node n = mkNode(N_BIN, s, p, {std::move(l), std::move(r)});
            n.op = op;
            l = std::move(n);
        }
        return l;
    }

    Node parseMul(bool a) {
        size_t s = p;
        Node l = parseUnary(a);
        for (;;) {
            int op = -1;
            if (isP("*")) op = B_MUL;
            else if (isP("/")) op = B_DIV;
            else if (isP("%")) op = B_MOD;
            if (op < 0) break;
            ++p;
            Node r = parseUnary(a);
            Node n = mkNode(N_BIN, s, p, {std::move(l), std::move(r)});
            n.op = op;
            l = std::move(n);
        }
        return l;
    }

    Node parseUnary(bool a) {
        size_t s = p;
        if (isP("-")) {
            ++p;
            Node c = parseUnary(a);
            return mkNode(N_NEG, s, p, {std::move(c)});
        }
        return parsePrimary(a);
    }

    Node parsePrimary(bool a) {
        size_t s = p;
        if (atEnd()) fail("SYNTAX");
        const Token& x = t[p];
        if (x.type == T_NUM) {
            ++p;
            Node n = mkNode(N_LIT, s, p);
            n.lit = mkNum(digitsToInt(x.text, false));
            return n;
        }
        if (x.type == T_STR) {
            ++p;
            Node n = mkNode(N_LIT, s, p);
            n.lit = mkTxt(x.text);
            return n;
        }
        if (x.type == T_PUNCT) {
            if (x.text != "(") fail("SYNTAX");
            ++p;
            Node inner = parseExpr(a);
            expectP(")");
            return inner;
        }
        if (x.kw) {
            if (x.up == "NULL") {
                ++p;
                return mkNode(N_LIT, s, p);
            }
            if (x.up == "CASE") return parseCase(a);
            if (x.up == "COALESCE" || x.up == "LENGTH" || x.up == "UPPER" || x.up == "ABS")
                return parseFunc(a);
            if (x.up == "COUNT" || x.up == "SUM" || x.up == "MIN" || x.up == "MAX")
                return parseAgg(a);
            fail("SYNTAX");
        }
        // Column reference: name or alias.name
        ++p;
        if (isP(".")) {
            ++p;
            std::string col = identName();
            Node n = mkNode(N_COL, s, p);
            n.qual = x.text;
            n.name = col;
            return n;
        }
        if (isP("(")) fail("SYNTAX");  // unknown function
        Node n = mkNode(N_COL, s, p);
        n.name = x.text;
        return n;
    }

    Node parseFunc(bool a) {
        size_t s = p;
        std::string up = t[p].up;
        ++p;
        expectP("(");
        std::vector<Node> args;
        args.push_back(parseExpr(a));
        while (isP(",")) {
            ++p;
            args.push_back(parseExpr(a));
        }
        expectP(")");
        int op = F_COALESCE;
        if (up != "COALESCE") {
            if (args.size() != 1) fail("SYNTAX");
            op = up == "LENGTH" ? F_LENGTH : (up == "UPPER" ? F_UPPER : F_ABS);
        }
        Node n = mkNode(N_FUNC, s, p, std::move(args));
        n.op = op;
        return n;
    }

    Node parseAgg(bool a) {
        size_t s = p;
        std::string up = t[p].up;
        ++p;
        if (!a) fail("SYNTAX");  // aggregate where it is not allowed
        sawAgg = true;
        int op = up == "COUNT" ? A_COUNT : (up == "SUM" ? A_SUM : (up == "MIN" ? A_MIN : A_MAX));
        expectP("(");
        Node n = mkNode(N_AGG, s, s);
        n.op = op;
        if (op == A_COUNT && isP("*")) {
            ++p;
            n.star = true;
        } else {
            if (op == A_COUNT && isKw("DISTINCT")) {
                ++p;
                n.distinct = true;
            }
            n.kids.push_back(parseExpr(false));  // aggregates are not nested
        }
        expectP(")");
        n.te = static_cast<int>(p);
        return n;
    }

    Node parseCase(bool a) {
        size_t s = p;
        ++p;  // CASE
        std::vector<Node> kids;
        while (isKw("WHEN")) {
            ++p;
            kids.push_back(parseExpr(a));
            expectKw("THEN");
            kids.push_back(parseExpr(a));
        }
        if (kids.empty()) fail("SYNTAX");
        bool hasElse = false;
        if (isKw("ELSE")) {
            ++p;
            kids.push_back(parseExpr(a));
            hasElse = true;
        }
        expectKw("END");
        Node n = mkNode(N_CASE, s, p, std::move(kids));
        n.hasElse = hasElse;
        return n;
    }

    // ---- statements
    Source parseSource() {
        Source s;
        s.tname = identName();
        s.alias = s.tname;
        if (isKw("AS")) {
            ++p;
            s.alias = identName();
        }
        return s;
    }

    SelectStmt parseSelect() {
        SelectStmt st;
        expectKw("SELECT");
        if (isKw("DISTINCT")) {
            ++p;
            st.distinct = true;
        }
        if (isP("*")) {
            ++p;
            st.star = true;
        } else {
            for (;;) {
                SelectItem it;
                it.expr = parseExpr(true);
                if (isKw("AS")) {
                    ++p;
                    it.hasAs = true;
                    it.asName = identName();
                }
                st.items.push_back(std::move(it));
                if (!isP(",")) break;
                ++p;
            }
        }
        expectKw("FROM");
        st.sources.push_back(parseSource());
        while (isKw("JOIN") || isKw("LEFT")) {
            bool left = false;
            if (isKw("LEFT")) {
                ++p;
                left = true;
            }
            expectKw("JOIN");
            Source src = parseSource();
            src.left = left;
            expectKw("ON");
            src.on = parseExpr(false);
            src.hasOn = true;
            st.sources.push_back(std::move(src));
        }
        if (isKw("WHERE")) {
            ++p;
            st.hasWhere = true;
            st.where = parseExpr(false);
        }
        if (isKw("GROUP")) {
            ++p;
            expectKw("BY");
            for (;;) {
                st.groupBy.push_back(parseExpr(false));
                if (!isP(",")) break;
                ++p;
            }
        }
        if (isKw("HAVING")) {
            ++p;
            st.hasHaving = true;
            st.having = parseExpr(true);
        }
        if (isKw("ORDER")) {
            ++p;
            expectKw("BY");
            for (;;) {
                OrderKey k;
                size_t ks = p;
                k.expr = parseExpr(true);
                if (p - ks == 1) {
                    const Token& tk = t[ks];
                    if (tk.type == T_NUM) {
                        k.isNum = true;
                        k.num = digitsToInt(tk.text, false);
                    } else if (tk.type == T_WORD && !tk.kw) {
                        k.isName = true;
                        k.name = tk.text;
                    }
                }
                if (isKw("DESC")) {
                    ++p;
                    k.desc = true;
                } else if (isKw("ASC")) {
                    ++p;
                }
                st.order.push_back(std::move(k));
                if (!isP(",")) break;
                ++p;
            }
        }
        if (isKw("LIMIT")) {
            ++p;
            st.hasLimit = true;
            st.limit = countTok();
            if (isKw("OFFSET")) {
                ++p;
                st.offset = countTok();
            }
        }
        if (!atEnd()) fail("SYNTAX");
        st.sawAgg = sawAgg;
        return st;
    }
};

// ============================================================== tables

struct Table {
    std::string name;
    std::vector<std::string> cols;
    std::vector<std::vector<Value>> rows;

    int colIndex(const std::string& c) const {
        for (size_t k = 0; k < cols.size(); ++k)
            if (cols[k] == c) return static_cast<int>(k);
        return -1;
    }
};

std::map<std::string, Table> g_tables;

// ============================================================== evaluation

using RowPtr = const Value* const*;  // one joined row: pointers to its column values

struct Group {
    std::vector<RowPtr> members;
};

struct Ctx {
    RowPtr row = nullptr;       // row mode
    const Group* grp = nullptr; // group mode (aggregates allowed)
};

Value eval(const Node& n, Ctx c);

// Truth value: 0 false, 1 true, 2 unknown. Text is a value error.
int truth(const Value& v) {
    if (v.t == V_NULL) return 2;
    if (v.t == V_TXT) fail("VALUE");
    return v.i != 0 ? 1 : 0;
}

bool likeMatch(const std::vector<uint32_t>& text, const std::vector<uint32_t>& pat) {
    const size_t n = text.size(), m = pat.size();
    size_t i = 0, j = 0, star = std::string::npos, mark = 0;
    while (i < n) {
        if (j < m && pat[j] == '%') {
            star = j++;
            mark = i;
        } else if (j < m && (pat[j] == '_' || pat[j] == text[i])) {
            ++i;
            ++j;
        } else if (star != std::string::npos) {
            j = star + 1;
            i = ++mark;
        } else {
            return false;
        }
    }
    while (j < m && pat[j] == '%') ++j;
    return j == m;
}

Value evalAgg(const Node& n, const Group& g) {
    if (n.op == A_COUNT && n.star) return mkNum(static_cast<int64_t>(g.members.size()));
    std::vector<Value> vals;
    for (RowPtr m : g.members) {
        Value v = eval(n.kids[0], Ctx{m, nullptr});
        if (v.t != V_NULL) vals.push_back(std::move(v));
    }
    switch (n.op) {
        case A_COUNT: {
            if (n.distinct) {
                std::sort(vals.begin(), vals.end(),
                          [](const Value& a, const Value& b) { return cmpAny(a, b) < 0; });
                int64_t cnt = 0;
                for (size_t k = 0; k < vals.size(); ++k)
                    if (k == 0 || cmpAny(vals[k - 1], vals[k]) != 0) ++cnt;
                return mkNum(cnt);
            }
            return mkNum(static_cast<int64_t>(vals.size()));
        }
        case A_SUM: {
            if (vals.empty()) return Value();
            __int128 sum = 0;
            for (const Value& v : vals) {
                if (v.t == V_TXT) fail("VALUE");
                sum += v.i;
            }
            if (sum > static_cast<__int128>(INT64_MAX) || sum < static_cast<__int128>(INT64_MIN))
                fail("VALUE");
            return mkNum(static_cast<int64_t>(sum));
        }
        case A_MIN:
        case A_MAX: {
            if (vals.empty()) return Value();
            size_t best = 0;
            for (size_t k = 1; k < vals.size(); ++k) {
                int c = cmpAny(vals[k], vals[best]);
                if (n.op == A_MIN ? c < 0 : c > 0) best = k;
            }
            return vals[best];
        }
    }
    return Value();
}

Value eval(const Node& n, Ctx c) {
    // Expression equal to a GROUP BY expression: evaluate on the group's first row.
    if (c.grp && n.groupMatch) {
        if (c.grp->members.empty()) return Value();
        return eval(n, Ctx{c.grp->members[0], nullptr});
    }
    switch (n.k) {
        case N_LIT:
            return n.lit;
        case N_COL: {
            const Value* v = c.row ? c.row[n.col] : nullptr;
            return v ? *v : Value();
        }
        case N_NEG: {
            Value v = eval(n.kids[0], c);
            if (v.t == V_NULL) return v;
            if (v.t == V_TXT || v.i == INT64_MIN) fail("VALUE");
            return mkNum(-v.i);
        }
        case N_NOT: {
            int x = truth(eval(n.kids[0], c));
            return tri(x == 2 ? 2 : 1 - x);
        }
        case N_AND: {
            int x = truth(eval(n.kids[0], c));
            int y = truth(eval(n.kids[1], c));
            if (x == 0 || y == 0) return tri(0);
            if (x == 1 && y == 1) return tri(1);
            return tri(2);
        }
        case N_OR: {
            int x = truth(eval(n.kids[0], c));
            int y = truth(eval(n.kids[1], c));
            if (x == 1 || y == 1) return tri(1);
            if (x == 0 && y == 0) return tri(0);
            return tri(2);
        }
        case N_BIN: {
            Value a = eval(n.kids[0], c);
            Value b = eval(n.kids[1], c);
            if (n.op == B_CAT) {
                if (a.t == V_NULL || b.t == V_NULL) return Value();
                return mkTxt(toText(a) + toText(b));
            }
            if (a.t == V_NULL || b.t == V_NULL) return Value();
            if (a.t == V_TXT || b.t == V_TXT) fail("VALUE");
            int64_t r = 0;
            switch (n.op) {
                case B_ADD:
                    if (__builtin_add_overflow(a.i, b.i, &r)) fail("VALUE");
                    return mkNum(r);
                case B_SUB:
                    if (__builtin_sub_overflow(a.i, b.i, &r)) fail("VALUE");
                    return mkNum(r);
                case B_MUL:
                    if (__builtin_mul_overflow(a.i, b.i, &r)) fail("VALUE");
                    return mkNum(r);
                case B_DIV:
                    if (b.i == 0) return Value();
                    if (a.i == INT64_MIN && b.i == -1) fail("VALUE");
                    return mkNum(a.i / b.i);
                case B_MOD:
                    if (b.i == 0) return Value();
                    if (b.i == -1) return mkNum(0);
                    return mkNum(a.i % b.i);
            }
            return Value();
        }
        case N_CMP: {
            Value a = eval(n.kids[0], c);
            Value b = eval(n.kids[1], c);
            if (a.t == V_NULL || b.t == V_NULL) return Value();
            int r = cmpAny(a, b);
            bool res = false;
            switch (n.op) {
                case C_EQ: res = r == 0; break;
                case C_NE: res = r != 0; break;
                case C_LT: res = r < 0; break;
                case C_LE: res = r <= 0; break;
                case C_GT: res = r > 0; break;
                case C_GE: res = r >= 0; break;
            }
            return mkNum(res ? 1 : 0);
        }
        case N_ISNULL: {
            Value v = eval(n.kids[0], c);
            bool isNull = v.t == V_NULL;
            return mkNum((isNull != n.neg) ? 1 : 0);
        }
        case N_IN: {
            Value x = eval(n.kids[0], c);
            bool found = false, anyNull = false;
            for (size_t k = 1; k < n.kids.size(); ++k) {
                Value e = eval(n.kids[k], c);
                if (e.t == V_NULL) anyNull = true;
                else if (x.t != V_NULL && cmpAny(x, e) == 0) found = true;
            }
            int r;
            if (found) r = 1;
            else if (x.t == V_NULL || anyNull) r = 2;
            else r = 0;
            if (n.neg && r != 2) r = 1 - r;
            return tri(r);
        }
        case N_BETWEEN: {
            Value x = eval(n.kids[0], c);
            Value y = eval(n.kids[1], c);
            Value z = eval(n.kids[2], c);
            int ge = (x.t == V_NULL || y.t == V_NULL) ? 2 : (cmpAny(x, y) >= 0 ? 1 : 0);
            int le = (x.t == V_NULL || z.t == V_NULL) ? 2 : (cmpAny(x, z) <= 0 ? 1 : 0);
            int r;
            if (ge == 0 || le == 0) r = 0;
            else if (ge == 1 && le == 1) r = 1;
            else r = 2;
            if (n.neg && r != 2) r = 1 - r;
            return tri(r);
        }
        case N_LIKE: {
            Value x = eval(n.kids[0], c);
            Value pt = eval(n.kids[1], c);
            if (x.t == V_NULL || pt.t == V_NULL) return Value();
            bool m = likeMatch(decodeUtf8(toText(x)), decodeUtf8(toText(pt)));
            if (n.neg) m = !m;
            return mkNum(m ? 1 : 0);
        }
        case N_CASE: {
            for (size_t i = 0; i + 1 < n.kids.size(); i += 2) {
                if (truth(eval(n.kids[i], c)) == 1) return eval(n.kids[i + 1], c);
            }
            if (n.hasElse) return eval(n.kids.back(), c);
            return Value();
        }
        case N_FUNC: {
            switch (n.op) {
                case F_COALESCE:
                    for (const Node& k : n.kids) {
                        Value v = eval(k, c);
                        if (v.t != V_NULL) return v;
                    }
                    return Value();
                case F_LENGTH: {
                    Value v = eval(n.kids[0], c);
                    if (v.t == V_NULL) return v;
                    return mkNum(static_cast<int64_t>(decodeUtf8(toText(v)).size()));
                }
                case F_UPPER: {
                    Value v = eval(n.kids[0], c);
                    if (v.t == V_NULL) return v;
                    std::string s = toText(v);
                    for (char& ch : s)
                        if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 32);
                    return mkTxt(std::move(s));
                }
                case F_ABS: {
                    Value v = eval(n.kids[0], c);
                    if (v.t == V_NULL) return v;
                    if (v.t == V_TXT || v.i == INT64_MIN) fail("VALUE");
                    return mkNum(v.i < 0 ? -v.i : v.i);
                }
            }
            return Value();
        }
        case N_AGG:
            if (!c.grp) return Value();
            return evalAgg(n, *c.grp);
    }
    return Value();
}

// ============================================================== SELECT

struct OutItem {
    Node expr;
    bool hasName = false;  // has an item name (AS name, or column name of a bare column)
    std::string itemName;
};

struct KeyPlan {
    bool isItem = false;  // key refers to output item `item`
    size_t item = 0;
    bool desc = false;
    Node* expr = nullptr;  // otherwise evaluated expression
};

struct OutRow {
    std::vector<Value> vals;
    std::vector<Value> keys;
};

// Resolves column references; only sources [0, scope) are visible.
void resolveCols(Node& n, const SelectStmt& st, size_t scope) {
    if (n.k == N_COL) {
        if (!n.qual.empty()) {
            const Source* src = nullptr;
            for (size_t i = 0; i < scope; ++i) {
                if (st.sources[i].alias == n.qual) {
                    src = &st.sources[i];
                    break;
                }
            }
            if (!src) fail("NAME");
            int ci = src->tab->colIndex(n.name);
            if (ci < 0) fail("NAME");
            n.col = src->off + ci;
        } else {
            int found = 0, idx = -1;
            for (size_t i = 0; i < scope; ++i) {
                const Source& s = st.sources[i];
                int ci = s.tab->colIndex(n.name);
                if (ci >= 0) {
                    ++found;
                    idx = s.off + ci;
                }
            }
            if (found != 1) fail("NAME");
            n.col = idx;
        }
    }
    for (Node& k : n.kids) resolveCols(k, st, scope);
}

// In a grouped query, every column outside an aggregate must sit inside an
// expression written like a GROUP BY expression.
void groupCheck(Node& n, const std::set<std::string>& groupSigs) {
    if (groupSigs.count(sigOf(n))) {
        n.groupMatch = true;
        return;
    }
    if (n.k == N_AGG) return;
    if (n.k == N_COL) fail("NAME");
    for (Node& k : n.kids) groupCheck(k, groupSigs);
}

std::string execSelect() {
    Parser P(g_toks);
    SelectStmt st = P.parseSelect();
    const size_t nsrc = st.sources.size();

    // Sources: tables, aliases, column offsets in the joined row.
    int W = 0;
    std::set<std::string> aliases;
    for (Source& s : st.sources) {
        auto it = g_tables.find(s.tname);
        if (it == g_tables.end()) fail("NAME");
        s.tab = &it->second;
        s.off = W;
        W += static_cast<int>(s.tab->cols.size());
        if (!aliases.insert(s.alias).second) fail("NAME");
    }

    // Names in the clauses.
    for (size_t k = 0; k < nsrc; ++k)
        if (st.sources[k].hasOn) resolveCols(st.sources[k].on, st, k + 1);
    if (st.hasWhere) resolveCols(st.where, st, nsrc);
    for (Node& g : st.groupBy) resolveCols(g, st, nsrc);
    if (st.hasHaving) resolveCols(st.having, st, nsrc);

    // Output items (with * expanded).
    std::vector<OutItem> items;
    if (st.star) {
        for (const Source& s : st.sources) {
            for (size_t c = 0; c < s.tab->cols.size(); ++c) {
                OutItem it;
                const std::string& cn = s.tab->cols[c];
                it.expr.k = N_COL;
                it.expr.col = s.off + static_cast<int>(c);
                it.expr.qual = s.alias;
                it.expr.name = cn;
                it.expr.syn = s.alias + "\x01.\x01" + cn;
                it.hasName = true;
                it.itemName = cn;
                items.push_back(std::move(it));
            }
        }
    } else {
        for (SelectItem& si : st.items) {
            resolveCols(si.expr, st, nsrc);
            OutItem it;
            it.expr = std::move(si.expr);
            if (si.hasAs) {
                it.hasName = true;
                it.itemName = si.asName;
            } else if (it.expr.k == N_COL) {
                it.hasName = true;
                it.itemName = it.expr.name;
            }
            items.push_back(std::move(it));
        }
    }

    // ORDER BY keys.
    std::vector<KeyPlan> keys;
    for (OrderKey& k : st.order) {
        KeyPlan kp;
        kp.desc = k.desc;
        if (k.isNum) {
            if (k.num < 1 || k.num > static_cast<int64_t>(items.size())) fail("NAME");
            kp.isItem = true;
            kp.item = static_cast<size_t>(k.num - 1);
        } else {
            bool matched = false;
            if (k.isName) {
                for (size_t i = 0; i < items.size(); ++i) {
                    if (items[i].hasName && items[i].itemName == k.name) {
                        kp.isItem = true;
                        kp.item = i;
                        matched = true;
                        break;
                    }
                }
            }
            if (!matched) {
                if (st.distinct) fail("NAME");  // with DISTINCT, keys must be items
                resolveCols(k.expr, st, nsrc);
                kp.expr = &k.expr;
            }
        }
        keys.push_back(kp);
    }

    // Grouping.
    const bool grouped = !st.groupBy.empty() || st.sawAgg;
    if (grouped) {
        std::set<std::string> groupSigs;
        for (const Node& g : st.groupBy) groupSigs.insert(sigOf(g));
        for (OutItem& it : items) groupCheck(it.expr, groupSigs);
        if (st.hasHaving) groupCheck(st.having, groupSigs);
        for (KeyPlan& kp : keys)
            if (kp.expr) groupCheck(*kp.expr, groupSigs);
    }

    // FROM: nested-loop joins over joined rows (pointers to column values).
    std::vector<const Value*> cur;
    size_t curN = 0;
    {
        const Source& s0 = st.sources[0];
        for (const std::vector<Value>& row : s0.tab->rows) {
            size_t base = cur.size();
            cur.resize(base + static_cast<size_t>(W), nullptr);
            for (size_t j = 0; j < row.size(); ++j) cur[base + static_cast<size_t>(s0.off) + j] = &row[j];
            ++curN;
        }
    }
    for (size_t k = 1; k < nsrc; ++k) {
        const Source& s = st.sources[k];
        std::vector<const Value*> nxt;
        size_t nxtN = 0;
        std::vector<const Value*> buf(static_cast<size_t>(W), nullptr);
        const size_t ncols = s.tab->cols.size();
        for (size_t c = 0; c < curN; ++c) {
            const Value* const* crow = cur.data() + c * static_cast<size_t>(W);
            std::copy(crow, crow + W, buf.begin());
            bool matched = false;
            for (const std::vector<Value>& rr : s.tab->rows) {
                for (size_t j = 0; j < rr.size(); ++j) buf[static_cast<size_t>(s.off) + j] = &rr[j];
                if (truth(eval(s.on, Ctx{buf.data(), nullptr})) == 1) {
                    nxt.insert(nxt.end(), buf.begin(), buf.end());
                    ++nxtN;
                    matched = true;
                }
            }
            if (!matched && s.left) {
                for (size_t j = 0; j < ncols; ++j) buf[static_cast<size_t>(s.off) + j] = &kNullValue;
                nxt.insert(nxt.end(), buf.begin(), buf.end());
                ++nxtN;
            }
        }
        cur = std::move(nxt);
        curN = nxtN;
    }

    // WHERE.
    std::vector<RowPtr> sel;
    sel.reserve(curN);
    for (size_t c = 0; c < curN; ++c) {
        RowPtr rp = cur.data() + c * static_cast<size_t>(W);
        if (st.hasWhere && truth(eval(st.where, Ctx{rp, nullptr})) != 1) continue;
        sel.push_back(rp);
    }

    std::vector<OutRow> out;
    auto computeRow = [&](Ctx cx) {
        OutRow r;
        r.vals.reserve(items.size());
        for (const OutItem& it : items) r.vals.push_back(eval(it.expr, cx));
        for (const KeyPlan& kp : keys) {
            if (kp.isItem) r.keys.push_back(r.vals[kp.item]);
            else r.keys.push_back(eval(*kp.expr, cx));
        }
        out.push_back(std::move(r));
    };

    if (!grouped) {
        for (RowPtr rp : sel) {
            Ctx cx{rp, nullptr};
            if (st.hasHaving && truth(eval(st.having, cx)) != 1) continue;
            computeRow(cx);
        }
    } else {
        std::vector<Group> groups;
        if (st.groupBy.empty()) {
            groups.emplace_back();
            groups.back().members = sel;
        } else {
            std::map<std::vector<Value>, size_t, RowLess> index;
            for (RowPtr rp : sel) {
                std::vector<Value> key;
                key.reserve(st.groupBy.size());
                for (const Node& g : st.groupBy) key.push_back(eval(g, Ctx{rp, nullptr}));
                auto found = index.find(key);
                size_t gi;
                if (found == index.end()) {
                    gi = groups.size();
                    index.emplace(std::move(key), gi);
                    groups.emplace_back();
                } else {
                    gi = found->second;
                }
                groups[gi].members.push_back(rp);
            }
        }
        for (const Group& g : groups) {
            Ctx cx{nullptr, &g};
            if (st.hasHaving && truth(eval(st.having, cx)) != 1) continue;
            computeRow(cx);
        }
    }

    // DISTINCT, ORDER BY, LIMIT.
    if (st.distinct) {
        std::set<std::vector<Value>, RowLess> seen;
        std::vector<OutRow> kept;
        for (OutRow& r : out) {
            if (seen.insert(r.vals).second) kept.push_back(std::move(r));
        }
        out = std::move(kept);
    }
    if (!keys.empty()) {
        std::stable_sort(out.begin(), out.end(), [&keys](const OutRow& a, const OutRow& b) {
            for (size_t k = 0; k < keys.size(); ++k) {
                int c = cmpAny(a.keys[k], b.keys[k]);
                if (keys[k].desc) c = -c;
                if (c != 0) return c < 0;
            }
            return false;
        });
    }
    const size_t total = out.size();
    const size_t start = std::min<size_t>(total, static_cast<size_t>(st.offset));
    size_t cnt = total - start;
    if (st.hasLimit) cnt = std::min<size_t>(cnt, static_cast<size_t>(st.limit));

    std::string res;
    for (size_t r = start; r < start + cnt; ++r) {
        for (size_t c = 0; c < out[r].vals.size(); ++c) {
            if (c) res += '|';
            res += valueOut(out[r].vals[c]);
        }
        res += '\n';
    }
    res += "(" + std::to_string(cnt) + " rows)\n";
    return res;
}

// ============================================================== TABLE / INSERT

void execTable() {
    Parser P(g_toks);
    P.expectKw("TABLE");
    Table tb;
    tb.name = P.identName();
    P.expectP("(");
    tb.cols.push_back(P.identName());
    while (P.isP(",")) {
        ++P.p;
        tb.cols.push_back(P.identName());
    }
    P.expectP(")");
    if (!P.atEnd()) fail("SYNTAX");
    std::string name = tb.name;
    g_tables[name] = std::move(tb);
}

void execInsert() {
    Parser P(g_toks);
    P.expectKw("INSERT");
    std::string name = P.identName();
    P.expectKw("VALUES");
    std::vector<std::vector<Value>> newRows;
    for (;;) {
        P.expectP("(");
        std::vector<Value> row;
        row.push_back(P.insertLit());
        while (P.isP(",")) {
            ++P.p;
            row.push_back(P.insertLit());
        }
        P.expectP(")");
        newRows.push_back(std::move(row));
        if (!P.isP(",")) break;
        ++P.p;
    }
    if (!P.atEnd()) fail("SYNTAX");
    auto it = g_tables.find(name);
    if (it == g_tables.end()) fail("NAME");
    for (std::vector<Value>& r : newRows) {
        r.resize(it->second.cols.size());
        it->second.rows.push_back(std::move(r));
    }
}

}  // namespace

int main() {
    std::ios::sync_with_stdio(false);
    std::string line;
    while (std::getline(std::cin, line)) {
        std::string result;
        try {
            g_toks = tokenize(line);
            if (g_toks.empty()) continue;
            const Token& first = g_toks[0];
            if (first.type == T_WORD && first.kw && first.up == "TABLE") {
                execTable();
            } else if (first.type == T_WORD && first.kw && first.up == "INSERT") {
                execInsert();
            } else if (first.type == T_WORD && first.kw && first.up == "SELECT") {
                result = execSelect();
            } else {
                fail("SYNTAX");
            }
        } catch (const SqlError& e) {
            result = "ERROR " + e.kind + "\n";
        }
        std::cout << result;
    }
    std::cout.flush();
    return 0;
}
