#include <algorithm>
#include <cstdint>
#include <iostream>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

using std::string;
using std::string_view;
using std::vector;
typedef long long i64;
typedef __int128 i128;

// ---------------------------------------------------------------- values

enum Kind : uint8_t { EMPTY, NUM, TEXT, BOOL, ERR };
enum ErrCode { E_NUM, E_VALUE, E_DIV, E_SYNTAX, E_CYCLE };

struct Value {
    Kind kind = EMPTY;
    i64 num = 0; // number, bool (0/1) or error code
    std::shared_ptr<const string> str;
};

static Value mkNum(i64 n) { Value v; v.kind = NUM; v.num = n; return v; }
static Value mkBool(bool b) { Value v; v.kind = BOOL; v.num = b ? 1 : 0; return v; }
static Value mkErr(int e) { Value v; v.kind = ERR; v.num = e; return v; }
static Value mkText(string s) {
    Value v;
    v.kind = TEXT;
    v.str = std::make_shared<const string>(std::move(s));
    return v;
}

// 0 = ok, 1 = not in whole-number form, 2 = out of range
static int parseWhole(string_view s, i64& out) {
    size_t i = 0;
    bool neg = false;
    if (i < s.size() && s[i] == '-') { neg = true; i++; }
    if (i >= s.size()) return 1;
    const i128 limit = neg ? (i128)INT64_MAX + 1 : (i128)INT64_MAX;
    i128 m = 0;
    bool over = false;
    for (; i < s.size(); i++) {
        char c = s[i];
        if (c < '0' || c > '9') return 1;
        if (!over) {
            m = m * 10 + (c - '0');
            if (m > limit) over = true;
        }
    }
    if (over) return 2;
    out = (i64)(neg ? -m : m);
    return 0;
}

// returns -1 on success, otherwise an error code
static int toNumber(const Value& v, i64& out) {
    switch (v.kind) {
        case EMPTY: out = 0; return -1;
        case NUM:
        case BOOL: out = v.num; return -1;
        case TEXT: {
            int r = parseWhole(*v.str, out);
            if (r == 0) return -1;
            return r == 1 ? E_VALUE : E_NUM;
        }
        default: return (int)v.num;
    }
}

// returns -1 on success, otherwise an error code
static int toTruth(const Value& v, bool& out) {
    switch (v.kind) {
        case EMPTY: out = false; return -1;
        case NUM:
        case BOOL: out = v.num != 0; return -1;
        case TEXT: return E_VALUE;
        default: return (int)v.num;
    }
}

static const char* errName(i64 e) {
    switch (e) {
        case E_NUM: return "#NUM!";
        case E_VALUE: return "#VALUE!";
        case E_DIV: return "#DIV/0!";
        case E_SYNTAX: return "#SYNTAX!";
        default: return "#CYCLE!";
    }
}

static void appendText(string& out, const Value& v) {
    switch (v.kind) {
        case EMPTY: break;
        case NUM: out += std::to_string(v.num); break;
        case TEXT: out += *v.str; break;
        case BOOL: out += v.num ? "TRUE" : "FALSE"; break;
        default: out += errName(v.num); break;
    }
}

// ---------------------------------------------------------------- formulas

enum Op : uint8_t {
    O_CONST, O_REF, O_NEG, O_POS,
    O_ADD, O_SUB, O_MUL, O_DIV, O_MOD, O_POW, O_CONCAT,
    O_EQ, O_NE, O_LT, O_LE, O_GT, O_GE,
    O_IF, O_JMP, O_IFERR, O_AND, O_OR,
    O_NOT, O_ABS, O_LEN, O_UPPER, O_MID,
    O_AGG_BEGIN, O_AGG_SEP, O_AGG_EXPR, O_AGG_REF, O_AGG_RANGE, O_AGG_END,
    O_END
};

enum AggType { A_SUM, A_MIN, A_MAX, A_COUNT, A_JOIN };

struct Instr { Op op; int a; int b; };
struct Range { int r1, c1, r2, c2; };

struct Formula {
    vector<Instr> code;
    vector<Value> consts;
    vector<Range> ranges;
};

const int COLS = 703;
const int ROWS = 1000;

static bool parseCellName(string_view s, int& row, int& col) {
    size_t i = 0;
    col = 0;
    while (i < s.size() && s[i] >= 'A' && s[i] <= 'Z') {
        if (i >= 2) return false;
        col = col * 26 + (s[i] - 'A' + 1);
        i++;
    }
    if (i == 0) return false;
    if (i >= s.size() || s[i] < '1' || s[i] > '9') return false;
    row = 0;
    size_t digits = 0;
    while (i < s.size() && s[i] >= '0' && s[i] <= '9') {
        if (++digits > 3) return false;
        row = row * 10 + (s[i] - '0');
        i++;
    }
    return i == s.size();
}

enum TokType { T_NUM, T_STR, T_WORD, T_SYM, T_END };
struct Token { TokType type; string text; };

struct SyntaxError {};

struct Compiler {
    vector<Token> toks;
    size_t pos = 0;
    Formula f;
    int depth = 0;

    static bool isDigit(char c) { return c >= '0' && c <= '9'; }
    static bool isAlpha(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

    void lex(string_view s) {
        size_t i = 0, n = s.size();
        while (i < n) {
            char c = s[i];
            if (c == ' ') { i++; continue; }
            if (isDigit(c)) {
                size_t j = i;
                while (j < n && isDigit(s[j])) j++;
                toks.push_back({T_NUM, string(s.substr(i, j - i))});
                i = j;
            } else if (isAlpha(c)) {
                size_t j = i;
                while (j < n && (isDigit(s[j]) || isAlpha(s[j]))) j++;
                toks.push_back({T_WORD, string(s.substr(i, j - i))});
                i = j;
            } else if (c == '"') {
                string t;
                size_t j = i + 1;
                bool closed = false;
                while (j < n) {
                    if (s[j] == '"') {
                        if (j + 1 < n && s[j + 1] == '"') { t += '"'; j += 2; continue; }
                        closed = true;
                        j++;
                        break;
                    }
                    t += s[j++];
                }
                if (!closed) throw SyntaxError{};
                toks.push_back({T_STR, t});
                i = j;
            } else if (c == '<') {
                if (i + 1 < n && (s[i + 1] == '>' || s[i + 1] == '=')) {
                    toks.push_back({T_SYM, string(s.substr(i, 2))});
                    i += 2;
                } else {
                    toks.push_back({T_SYM, "<"});
                    i++;
                }
            } else if (c == '>') {
                if (i + 1 < n && s[i + 1] == '=') {
                    toks.push_back({T_SYM, ">="});
                    i += 2;
                } else {
                    toks.push_back({T_SYM, ">"});
                    i++;
                }
            } else if (string_view("+-*/%^&=(),:").find(c) != string_view::npos) {
                toks.push_back({T_SYM, string(1, c)});
                i++;
            } else {
                throw SyntaxError{};
            }
        }
        toks.push_back({T_END, ""});
    }

    bool isSym(const char* s, size_t ahead = 0) const {
        size_t p = pos + ahead;
        return p < toks.size() && toks[p].type == T_SYM && toks[p].text == s;
    }
    void expect(const char* s) {
        if (!isSym(s)) throw SyntaxError{};
        pos++;
    }
    int emit(Op op, int a = 0, int b = 0) {
        f.code.push_back({op, a, b});
        return (int)f.code.size() - 1;
    }
    void emitConst(Value v) {
        f.consts.push_back(std::move(v));
        emit(O_CONST, (int)f.consts.size() - 1);
    }
    int here() const { return (int)f.code.size(); }

    void expr() {
        concat();
        while (true) {
            Op op;
            if (isSym("=")) op = O_EQ;
            else if (isSym("<>")) op = O_NE;
            else if (isSym("<")) op = O_LT;
            else if (isSym("<=")) op = O_LE;
            else if (isSym(">")) op = O_GT;
            else if (isSym(">=")) op = O_GE;
            else break;
            pos++;
            concat();
            emit(op);
        }
    }
    void concat() {
        sum();
        while (isSym("&")) {
            pos++;
            sum();
            emit(O_CONCAT);
        }
    }
    void sum() {
        product();
        while (isSym("+") || isSym("-")) {
            Op op = isSym("+") ? O_ADD : O_SUB;
            pos++;
            product();
            emit(op);
        }
    }
    void product() {
        unary();
        while (isSym("*") || isSym("/") || isSym("%")) {
            Op op = isSym("*") ? O_MUL : (isSym("/") ? O_DIV : O_MOD);
            pos++;
            unary();
            emit(op);
        }
    }
    void unary() {
        if (++depth > 5000) throw SyntaxError{};
        if (isSym("-") || isSym("+")) {
            Op op = isSym("-") ? O_NEG : O_POS;
            pos++;
            unary();
            emit(op);
        } else {
            primary();
            if (isSym("^")) {
                pos++;
                unary();
                emit(O_POW);
            }
        }
        depth--;
    }
    void primary() {
        const Token& t = toks[pos];
        if (t.type == T_NUM) {
            i64 v = 0;
            if (parseWhole(t.text, v) == 0) emitConst(mkNum(v));
            else emitConst(mkErr(E_NUM));
            pos++;
        } else if (t.type == T_STR) {
            emitConst(mkText(t.text));
            pos++;
        } else if (t.type == T_WORD) {
            string up = t.text;
            for (char& c : up)
                if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
            if (isSym("(", 1)) {
                pos += 2;
                call(up);
            } else if (up == "TRUE" || up == "FALSE") {
                emitConst(mkBool(up == "TRUE"));
                pos++;
            } else {
                int r, c;
                if (!parseCellName(t.text, r, c)) throw SyntaxError{};
                emit(O_REF, r * COLS + c);
                pos++;
            }
        } else if (isSym("(")) {
            pos++;
            expr();
            expect(")");
        } else {
            throw SyntaxError{};
        }
    }

    // parses a comma-separated list of plain expressions up to ')'
    int plainArgs() {
        int n = 0;
        if (isSym(")")) { pos++; return 0; }
        while (true) {
            expr();
            n++;
            if (isSym(",")) { pos++; continue; }
            expect(")");
            return n;
        }
    }

    // current position is just after '('
    void call(const string& name) {
        if (name == "SUM") aggregate(A_SUM);
        else if (name == "MIN") aggregate(A_MIN);
        else if (name == "MAX") aggregate(A_MAX);
        else if (name == "COUNT") aggregate(A_COUNT);
        else if (name == "TEXTJOIN") aggregate(A_JOIN);
        else if (name == "IF") {
            expr();
            expect(",");
            int branch = emit(O_IF);
            expr();
            int jump = emit(O_JMP);
            f.code[branch].a = here();
            if (isSym(",")) {
                pos++;
                expr();
            } else {
                emitConst(mkBool(false));
            }
            expect(")");
            f.code[branch].b = here();
            f.code[jump].a = here();
        } else if (name == "IFERROR") {
            expr();
            expect(",");
            int chk = emit(O_IFERR);
            expr();
            expect(")");
            f.code[chk].a = here();
        } else if (name == "AND" || name == "OR") {
            bool isAnd = name == "AND";
            vector<int> steps;
            while (true) {
                expr();
                steps.push_back(emit(isAnd ? O_AND : O_OR));
                if (isSym(",")) { pos++; continue; }
                expect(")");
                break;
            }
            emitConst(mkBool(isAnd));
            for (int s : steps) f.code[s].a = here();
        } else if (name == "NOT" || name == "ABS" || name == "LEN" || name == "UPPER") {
            if (plainArgs() != 1) throw SyntaxError{};
            emit(name == "NOT" ? O_NOT : name == "ABS" ? O_ABS : name == "LEN" ? O_LEN : O_UPPER);
        } else if (name == "MID") {
            if (plainArgs() != 3) throw SyntaxError{};
            emit(O_MID);
        } else {
            throw SyntaxError{};
        }
    }

    void aggregate(AggType type) {
        emit(O_AGG_BEGIN, type);
        if (type == A_JOIN) {
            expr();
            emit(O_AGG_SEP);
            expect(",");
        }
        while (true) {
            int r1, c1, r2, c2;
            bool isCell = toks[pos].type == T_WORD && parseCellName(toks[pos].text, r1, c1);
            if (isCell && isSym(":", 1)) {
                pos += 2;
                if (toks[pos].type != T_WORD || !parseCellName(toks[pos].text, r2, c2))
                    throw SyntaxError{};
                pos++;
                f.ranges.push_back({std::min(r1, r2), std::min(c1, c2),
                                    std::max(r1, r2), std::max(c1, c2)});
                emit(O_AGG_RANGE, (int)f.ranges.size() - 1);
            } else if (isCell && (isSym(",", 1) || isSym(")", 1))) {
                emit(O_REF, r1 * COLS + c1);
                pos++;
                emit(type == A_JOIN ? O_AGG_EXPR : O_AGG_REF);
            } else {
                expr();
                emit(O_AGG_EXPR);
            }
            if (isSym(",")) { pos++; continue; }
            expect(")");
            break;
        }
        emit(O_AGG_END);
    }

    static std::unique_ptr<Formula> compile(string_view src) {
        try {
            Compiler c;
            c.lex(src);
            c.expr();
            if (c.toks[c.pos].type != T_END) throw SyntaxError{};
            c.emit(O_END);
            return std::make_unique<Formula>(std::move(c.f));
        } catch (const SyntaxError&) {
            return nullptr;
        }
    }
};

// ---------------------------------------------------------------- sheet

enum State : uint8_t { S_NEW, S_OPEN, S_DONE };

struct Cell {
    std::unique_ptr<Formula> formula; // null for constants
    Value value;
    State state = S_DONE;
    bool selfLoop = false;
    int index = 0;
    int low = 0;
};

struct Summary {
    bool hasErr = false;
    int err = 0;
    i128 sum = 0;
    i64 mn = 0, mx = 0;
    i64 count = 0;

    void addNum(i64 n) {
        if (count == 0) { mn = mx = n; }
        else {
            if (n < mn) mn = n;
            if (n > mx) mx = n;
        }
        sum += n;
        count++;
    }
    void addErr(int e) {
        if (!hasErr) { hasErr = true; err = e; }
    }
    void merge(const Summary& o) {
        if (o.hasErr) addErr(o.err);
        if (o.count) {
            if (count == 0) { mn = o.mn; mx = o.mx; }
            else {
                mn = std::min(mn, o.mn);
                mx = std::max(mx, o.mx);
            }
            sum += o.sum;
            count += o.count;
        }
    }
};

struct Acc {
    AggType type = A_SUM;
    Summary total;
    int convErr = -1;
    // TEXTJOIN
    string sep;
    string joined;
    bool anyJoined = false;
    // range iteration
    bool inRange = false;
    bool allDone = true;
    int rowPos = 0;
    int colPos = -1;
    int visited = 0;
    Summary part;

    void join(const Value& v) {
        if (v.kind == ERR) { total.addErr((int)v.num); return; }
        if (v.kind == EMPTY || total.hasErr) return;
        if (anyJoined) joined += sep;
        appendText(joined, v);
        anyJoined = true;
    }
};

struct Frame { int cell; int pc; };

struct Entry { int col; int id; };

struct Sheet {
    vector<int> grid = vector<int>(ROWS * COLS, -1);
    vector<Cell> cells;
    vector<int> freeIds;
    vector<Entry> rowCells[ROWS];
    vector<int> rows; // non-empty rows, sorted

    vector<Frame> frames;
    vector<Value> vals;
    vector<Acc> accs;
    vector<int> sccStack;
    int counter = 0;
    std::unordered_map<uint64_t, Summary> rangeCache;
    const Value cycleValue = mkErr(E_CYCLE);

    void invalidate() {
        for (Cell& c : cells) {
            if (c.formula) {
                c.state = S_NEW;
                c.value = Value();
                c.selfLoop = false;
            }
        }
        rangeCache.clear();
        counter = 0;
    }

    void set(int row, int col, string_view content) {
        int addr = row * COLS + col;
        int id = grid[addr];
        auto& line = rowCells[row];
        auto it = std::lower_bound(line.begin(), line.end(), col,
                                   [](const Entry& e, int c) { return e.col < c; });
        if (content.empty()) {
            if (id >= 0) {
                cells[id] = Cell();
                freeIds.push_back(id);
                grid[addr] = -1;
                line.erase(it);
                if (line.empty())
                    rows.erase(std::lower_bound(rows.begin(), rows.end(), row));
            }
        } else {
            if (id < 0) {
                if (!freeIds.empty()) {
                    id = freeIds.back();
                    freeIds.pop_back();
                } else {
                    id = (int)cells.size();
                    cells.emplace_back();
                }
                grid[addr] = id;
                if (line.empty())
                    rows.insert(std::lower_bound(rows.begin(), rows.end(), row), row);
                line.insert(it, Entry{col, id});
            }
            Cell& c = cells[id];
            c = Cell();
            if (content[0] == '=') {
                c.formula = Compiler::compile(content.substr(1));
                if (!c.formula) c.value = mkErr(E_SYNTAX);
            } else {
                i64 n = 0;
                int r = parseWhole(content, n);
                if (r == 0) c.value = mkNum(n);
                else if (r == 2) c.value = mkErr(E_NUM);
                else c.value = mkText(string(content));
            }
        }
        invalidate();
    }

    void start(int id) {
        Cell& c = cells[id];
        c.state = S_OPEN;
        c.index = c.low = ++counter;
        c.selfLoop = false;
        sccStack.push_back(id);
        frames.push_back({id, 0});
    }

    // Value of cell `id` as needed by cell `from`; nullptr if it must be evaluated first.
    const Value* fetch(int from, int id) {
        Cell& c = cells[id];
        if (c.state == S_DONE) return &c.value;
        if (c.state == S_OPEN) {
            Cell& p = cells[from];
            if (c.index < p.low) p.low = c.index;
            if (id == from) p.selfLoop = true;
            return &cycleValue;
        }
        start(id);
        return nullptr;
    }

    Value pop() {
        Value v = std::move(vals.back());
        vals.pop_back();
        return v;
    }

    void finish() {
        int id = frames.back().cell;
        frames.pop_back();
        Cell& c = cells[id];
        c.value = pop();
        if (c.value.kind == EMPTY) c.value = mkNum(0);
        if (c.low == c.index) {
            bool cyc = sccStack.back() != id || c.selfLoop;
            while (true) {
                int x = sccStack.back();
                sccStack.pop_back();
                cells[x].state = S_DONE;
                if (cyc) cells[x].value = cycleValue;
                if (x == id) break;
            }
        }
        if (!frames.empty()) {
            Cell& p = cells[frames.back().cell];
            if (c.low < p.low) p.low = c.low;
        }
    }

    static Value arithmetic(Op op, const Value& x, const Value& y) {
        i64 a = 0, b = 0;
        int e = toNumber(x, a);
        if (e >= 0) return mkErr(e);
        e = toNumber(y, b);
        if (e >= 0) return mkErr(e);
        i64 r = 0;
        switch (op) {
            case O_ADD:
                if (__builtin_add_overflow(a, b, &r)) return mkErr(E_NUM);
                return mkNum(r);
            case O_SUB:
                if (__builtin_sub_overflow(a, b, &r)) return mkErr(E_NUM);
                return mkNum(r);
            case O_MUL:
                if (__builtin_mul_overflow(a, b, &r)) return mkErr(E_NUM);
                return mkNum(r);
            case O_DIV:
            case O_MOD: {
                if (b == 0) return mkErr(E_DIV);
                i128 A = a, B = b;
                i128 q = A / B;
                if (A % B != 0 && ((A < 0) != (B < 0))) q -= 1;
                i128 res = op == O_DIV ? q : A - B * q;
                if (res > (i128)INT64_MAX || res < (i128)INT64_MIN) return mkErr(E_NUM);
                return mkNum((i64)res);
            }
            default: { // power
                if (b < 0) return mkErr(E_NUM);
                if (b == 0) return mkNum(1);
                if (a == 0) return mkNum(0);
                if (a == 1) return mkNum(1);
                if (a == -1) return mkNum((b & 1) ? -1 : 1);
                r = 1;
                for (i64 i = 0; i < b; i++)
                    if (__builtin_mul_overflow(r, a, &r)) return mkErr(E_NUM);
                return mkNum(r);
            }
        }
    }

    static Value compare(Op op, const Value& x, const Value& y) {
        int c = 0;
        if (!(x.kind == EMPTY && y.kind == EMPTY)) {
            Kind kx = x.kind == EMPTY ? y.kind : x.kind;
            Kind ky = y.kind == EMPTY ? x.kind : y.kind;
            if (kx != ky) {
                auto rank = [](Kind k) { return k == NUM ? 0 : k == TEXT ? 1 : 2; };
                c = rank(kx) < rank(ky) ? -1 : 1;
            } else if (kx == TEXT) {
                string_view a = x.kind == EMPTY ? string_view() : string_view(*x.str);
                string_view b = y.kind == EMPTY ? string_view() : string_view(*y.str);
                int r = a.compare(b);
                c = r < 0 ? -1 : r > 0 ? 1 : 0;
            } else {
                i64 a = x.kind == EMPTY ? 0 : x.num;
                i64 b = y.kind == EMPTY ? 0 : y.num;
                c = a < b ? -1 : a > b ? 1 : 0;
            }
        }
        bool res = false;
        switch (op) {
            case O_EQ: res = c == 0; break;
            case O_NE: res = c != 0; break;
            case O_LT: res = c < 0; break;
            case O_LE: res = c <= 0; break;
            case O_GT: res = c > 0; break;
            default: res = c >= 0; break;
        }
        return mkBool(res);
    }

    // Processes a range argument; returns false if suspended for a dependency.
    bool doRange(int self, const Range& rg) {
        Acc& a = accs.back();
        uint64_t key = ((uint64_t)rg.r1 << 30) | ((uint64_t)rg.c1 << 20) |
                       ((uint64_t)rg.r2 << 10) | (uint64_t)rg.c2;
        if (!a.inRange) {
            if (a.type != A_JOIN) {
                auto it = rangeCache.find(key);
                if (it != rangeCache.end()) {
                    a.total.merge(it->second);
                    return true;
                }
            }
            a.inRange = true;
            a.allDone = true;
            a.rowPos = (int)(std::lower_bound(rows.begin(), rows.end(), rg.r1) - rows.begin());
            a.colPos = -1;
            a.visited = 0;
            a.part = Summary();
        }
        const int nrows = (int)rows.size();
        while (a.rowPos < nrows && rows[a.rowPos] <= rg.r2) {
            const vector<Entry>& line = rowCells[rows[a.rowPos]];
            if (a.colPos < 0) {
                a.colPos = (int)(std::lower_bound(line.begin(), line.end(), rg.c1,
                                     [](const Entry& e, int c) { return e.col < c; }) -
                                 line.begin());
            }
            const int len = (int)line.size();
            while (a.colPos < len && line[a.colPos].col <= rg.c2) {
                int id = line[a.colPos].id;
                const Value* v = fetch(self, id);
                if (!v) return false;
                if (cells[id].state != S_DONE) a.allDone = false;
                if (a.type == A_JOIN) a.join(*v);
                else if (v->kind == NUM) a.part.addNum(v->num);
                else if (v->kind == ERR) a.part.addErr((int)v->num);
                a.colPos++;
                a.visited++;
            }
            a.rowPos++;
            a.colPos = -1;
        }
        a.inRange = false;
        if (a.type != A_JOIN) {
            a.total.merge(a.part);
            if (a.allDone && a.visited >= 16) rangeCache.emplace(key, a.part);
        }
        return true;
    }

    void run() {
        while (!frames.empty()) {
            const int self = frames.back().cell;
            const int pc = frames.back().pc;
            const Formula& f = *cells[self].formula;
            const Instr in = f.code[pc];
            int next = pc + 1;
            switch (in.op) {
                case O_CONST:
                    vals.push_back(f.consts[in.a]);
                    break;
                case O_REF: {
                    int id = grid[in.a];
                    if (id < 0) {
                        vals.emplace_back();
                    } else {
                        const Value* v = fetch(self, id);
                        if (!v) continue;
                        vals.push_back(*v);
                    }
                    break;
                }
                case O_NEG:
                case O_POS:
                case O_ABS: {
                    Value& v = vals.back();
                    if (v.kind == ERR) break;
                    i64 n = 0;
                    int e = toNumber(v, n);
                    if (e >= 0) v = mkErr(e);
                    else if ((in.op == O_NEG || (in.op == O_ABS && n < 0))) {
                        if (n == INT64_MIN) v = mkErr(E_NUM);
                        else v = mkNum(-n);
                    } else v = mkNum(n);
                    break;
                }
                case O_ADD: case O_SUB: case O_MUL: case O_DIV: case O_MOD: case O_POW:
                case O_CONCAT: case O_EQ: case O_NE: case O_LT: case O_LE: case O_GT: case O_GE: {
                    Value y = pop();
                    Value& x = vals.back();
                    if (x.kind == ERR) break;
                    if (y.kind == ERR) { x = std::move(y); break; }
                    if (in.op == O_CONCAT) {
                        string s;
                        appendText(s, x);
                        appendText(s, y);
                        x = mkText(std::move(s));
                    } else if (in.op >= O_EQ) {
                        x = compare(in.op, x, y);
                    } else {
                        x = arithmetic(in.op, x, y);
                    }
                    break;
                }
                case O_IF: {
                    Value c = pop();
                    bool t = false;
                    int e = toTruth(c, t);
                    if (e >= 0) {
                        vals.push_back(mkErr(e));
                        next = in.b;
                    } else if (!t) {
                        next = in.a;
                    }
                    break;
                }
                case O_JMP:
                    next = in.a;
                    break;
                case O_IFERR:
                    if (vals.back().kind != ERR) next = in.a;
                    else vals.pop_back();
                    break;
                case O_AND:
                case O_OR: {
                    Value c = pop();
                    bool t = false;
                    int e = toTruth(c, t);
                    if (e >= 0) {
                        vals.push_back(mkErr(e));
                        next = in.a;
                    } else if (t == (in.op == O_OR)) {
                        vals.push_back(mkBool(t));
                        next = in.a;
                    }
                    break;
                }
                case O_NOT: {
                    Value& v = vals.back();
                    if (v.kind == ERR) break;
                    bool t = false;
                    int e = toTruth(v, t);
                    if (e >= 0) v = mkErr(e);
                    else v = mkBool(!t);
                    break;
                }
                case O_LEN: {
                    Value& v = vals.back();
                    if (v.kind == ERR) break;
                    string s;
                    string_view view;
                    if (v.kind == TEXT) view = *v.str;
                    else { appendText(s, v); view = s; }
                    i64 n = 0;
                    for (unsigned char ch : view)
                        if ((ch & 0xC0) != 0x80) n++;
                    v = mkNum(n);
                    break;
                }
                case O_UPPER: {
                    Value& v = vals.back();
                    if (v.kind == ERR) break;
                    string s;
                    appendText(s, v);
                    for (char& ch : s)
                        if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 'a' + 'A');
                    v = mkText(std::move(s));
                    break;
                }
                case O_MID: {
                    Value count = pop();
                    Value from = pop();
                    Value& t = vals.back();
                    if (t.kind == ERR) break;
                    if (from.kind == ERR) { t = std::move(from); break; }
                    if (count.kind == ERR) { t = std::move(count); break; }
                    i64 s = 0, n = 0;
                    int e = toNumber(from, s);
                    if (e >= 0) { t = mkErr(e); break; }
                    e = toNumber(count, n);
                    if (e >= 0) { t = mkErr(e); break; }
                    if (s < 1 || n < 0) { t = mkErr(E_VALUE); break; }
                    string src;
                    appendText(src, t);
                    size_t i = 0, len = src.size();
                    auto step = [&]() {
                        i++;
                        while (i < len && ((unsigned char)src[i] & 0xC0) == 0x80) i++;
                    };
                    for (i64 k = 1; k < s && i < len; k++) step();
                    size_t begin = i;
                    for (i64 k = 0; k < n && i < len; k++) step();
                    t = mkText(src.substr(begin, i - begin));
                    break;
                }
                case O_AGG_BEGIN:
                    accs.emplace_back();
                    accs.back().type = (AggType)in.a;
                    break;
                case O_AGG_SEP: {
                    Value v = pop();
                    Acc& a = accs.back();
                    if (v.kind == ERR) a.total.addErr((int)v.num);
                    else appendText(a.sep, v);
                    break;
                }
                case O_AGG_EXPR: {
                    Value v = pop();
                    Acc& a = accs.back();
                    if (a.type == A_JOIN) {
                        a.join(v);
                    } else if (v.kind == ERR) {
                        a.total.addErr((int)v.num);
                    } else {
                        i64 n = 0;
                        int e = toNumber(v, n);
                        if (e >= 0) {
                            if (a.convErr < 0) a.convErr = e;
                        } else {
                            a.total.addNum(n);
                        }
                    }
                    break;
                }
                case O_AGG_REF: {
                    Value v = pop();
                    Acc& a = accs.back();
                    if (v.kind == NUM) a.total.addNum(v.num);
                    else if (v.kind == ERR) a.total.addErr((int)v.num);
                    break;
                }
                case O_AGG_RANGE:
                    if (!doRange(self, f.ranges[in.a])) continue;
                    break;
                case O_AGG_END: {
                    Acc& a = accs.back();
                    Value r;
                    if (a.type == A_COUNT) {
                        r = mkNum(a.total.count);
                    } else if (a.total.hasErr) {
                        r = mkErr(a.total.err);
                    } else if (a.type == A_JOIN) {
                        r = mkText(std::move(a.joined));
                    } else if (a.convErr >= 0) {
                        r = mkErr(a.convErr);
                    } else if (a.type == A_SUM) {
                        if (a.total.sum > (i128)INT64_MAX || a.total.sum < (i128)INT64_MIN)
                            r = mkErr(E_NUM);
                        else
                            r = mkNum((i64)a.total.sum);
                    } else if (a.type == A_MIN) {
                        r = mkNum(a.total.count ? a.total.mn : 0);
                    } else {
                        r = mkNum(a.total.count ? a.total.mx : 0);
                    }
                    accs.pop_back();
                    vals.push_back(std::move(r));
                    break;
                }
                case O_END:
                    finish();
                    continue;
            }
            frames.back().pc = next;
        }
    }

    const Value& evaluate(int id) {
        if (cells[id].state == S_NEW) {
            start(id);
            run();
        }
        return cells[id].value;
    }
};

static string cellName(int row, int col) {
    string s;
    if (col > 26) {
        s += (char)('A' + (col - 1) / 26 - 1);
        s += (char)('A' + (col - 1) % 26);
    } else {
        s += (char)('A' + col - 1);
    }
    s += std::to_string(row);
    return s;
}

int main() {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    auto sheet = std::make_unique<Sheet>();
    string line;
    string out;
    auto flush = [&]() {
        std::cout.write(out.data(), (std::streamsize)out.size());
        out.clear();
    };
    while (std::getline(std::cin, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        string_view s = line;
        size_t sp = s.find(' ');
        string_view cmd = s.substr(0, sp);
        string_view rest = sp == string_view::npos ? string_view() : s.substr(sp + 1);
        if (cmd == "SET" || cmd == "GET") {
            size_t sp2 = rest.find(' ');
            string_view name = rest.substr(0, sp2);
            int row = 0, col = 0;
            if (!parseCellName(name, row, col)) continue;
            if (cmd == "SET") {
                string_view content =
                    sp2 == string_view::npos ? string_view() : rest.substr(sp2 + 1);
                sheet->set(row, col, content);
            } else {
                int id = sheet->grid[row * COLS + col];
                if (id >= 0) appendText(out, sheet->evaluate(id));
                out += '\n';
            }
        } else if (cmd == "DUMP") {
            for (int row : sheet->rows) {
                for (const Entry& e : sheet->rowCells[row]) {
                    const Value& v = sheet->evaluate(e.id);
                    out += cellName(row, e.col);
                    out += ": ";
                    appendText(out, v);
                    out += '\n';
                    if (out.size() > (1u << 20)) flush();
                }
            }
        }
        if (out.size() > (1u << 16)) flush();
    }
    flush();
    return 0;
}
