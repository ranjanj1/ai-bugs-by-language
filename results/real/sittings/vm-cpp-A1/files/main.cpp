// Assembler and emulator for the small 32-bit machine described in the task.
// Build: clang++ -std=c++23 -O2 -o main main.cpp
// Run:   ./main < program.txt

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <map>
#include <string>
#include <vector>

using namespace std;

typedef uint8_t u8;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int32_t i32;
typedef int64_t i64;

static const i64 MEM_SIZE = 4096;
static const i64 STEP_LIMIT = 200000;

// Results of executing one instruction: 0 = normal, -1 = halt, >0 = fault code.
static const int ER_OK = 0;
static const int ER_HALT = -1;

// ============================================================== lexing

static bool isAlphaC(unsigned char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}
static bool isDigitC(unsigned char c) { return c >= '0' && c <= '9'; }
static bool isAlnumC(unsigned char c) { return isAlphaC(c) || isDigitC(c); }

static int hexValC(unsigned char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static string lowerStr(string s) {
    for (char &c : s)
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return s;
}

enum TokType { T_IDENT, T_NUM, T_STR, T_PUNCT };

struct Token {
    TokType type = T_PUNCT;
    string s;     // identifier (directives keep their dot), punctuation, or decoded string bytes
    u64 num = 0;  // number value
};

static bool isP(const Token &t, const char *p) {
    return t.type == T_PUNCT && t.s == p;
}

// Cuts the line at the first ';' that is outside a text literal.
// Character literals such as ';' or '"' are skipped as a whole.
static string stripComment(const string &s) {
    size_t n = s.size(), i = 0;
    bool inStr = false;
    while (i < n) {
        char c = s[i];
        if (inStr) {
            if (c == '\\' && i + 1 < n) { i += 2; continue; }
            if (c == '"') inStr = false;
            ++i;
            continue;
        }
        if (c == '"') { inStr = true; ++i; continue; }
        if (c == '\'') {
            if (i + 3 < n && s[i + 1] == '\\' && s[i + 3] == '\'') { i += 4; continue; }
            if (i + 2 < n && s[i + 2] == '\'') { i += 3; continue; }
            ++i;
            continue;
        }
        if (c == ';') return s.substr(0, i);
        ++i;
    }
    return s;
}

static u64 charEscape(char c) {
    switch (c) {
        case 'n': return 10;
        case 't': return 9;
        case 'r': return 13;
        case '0': return 0;
        default: return (unsigned char)c;
    }
}

static vector<Token> tokenize(const string &s) {
    vector<Token> out;
    size_t n = s.size(), i = 0;
    while (i < n) {
        unsigned char c = (unsigned char)s[i];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\f' || c == '\v') { ++i; continue; }

        // identifiers, including directives that start with '.'
        if (isAlphaC(c) || (c == '.' && i + 1 < n && isAlphaC((unsigned char)s[i + 1]))) {
            size_t j = i + 1;
            while (j < n && isAlnumC((unsigned char)s[j])) ++j;
            Token t;
            t.type = T_IDENT;
            t.s = s.substr(i, j - i);
            out.push_back(t);
            i = j;
            continue;
        }

        // numbers: decimal or 0x hex
        if (isDigitC(c)) {
            size_t j = i;
            u64 v = 0;
            if (c == '0' && i + 1 < n && (s[i + 1] == 'x' || s[i + 1] == 'X')) {
                j = i + 2;
                while (j < n && hexValC((unsigned char)s[j]) >= 0) {
                    v = v * 16 + (u64)hexValC((unsigned char)s[j]);
                    ++j;
                }
            } else {
                while (j < n && isDigitC((unsigned char)s[j])) {
                    v = v * 10 + (u64)(s[j] - '0');
                    ++j;
                }
            }
            Token t;
            t.type = T_NUM;
            t.num = v;
            out.push_back(t);
            i = j;
            continue;
        }

        // character literals
        if (c == '\'') {
            if (i + 3 < n && s[i + 1] == '\\' && s[i + 3] == '\'') {
                Token t;
                t.type = T_NUM;
                t.num = charEscape(s[i + 2]);
                out.push_back(t);
                i += 4;
                continue;
            }
            if (i + 2 < n && s[i + 2] == '\'') {
                Token t;
                t.type = T_NUM;
                t.num = (unsigned char)s[i + 1];
                out.push_back(t);
                i += 3;
                continue;
            }
            ++i;
            continue;
        }

        // text literals
        if (c == '"') {
            string str;
            size_t j = i + 1;
            while (j < n && s[j] != '"') {
                if (s[j] == '\\' && j + 1 < n) {
                    char e = s[j + 1];
                    if (e == 'n') str += '\n';
                    else if (e == '"') str += '"';
                    else if (e == '\\') str += '\\';
                    else { str += '\\'; str += e; }
                    j += 2;
                } else {
                    str += s[j];
                    ++j;
                }
            }
            Token t;
            t.type = T_STR;
            t.s = str;
            out.push_back(t);
            i = j + 1;
            continue;
        }

        // two-character operators
        if ((c == '<' || c == '>') && i + 1 < n && s[i + 1] == s[i]) {
            Token t;
            t.type = T_PUNCT;
            t.s = string(2, s[i]);
            out.push_back(t);
            i += 2;
            continue;
        }

        // single-character punctuation
        if (string("+-*/%&|^~()[],:#").find((char)c) != string::npos) {
            Token t;
            t.type = T_PUNCT;
            t.s = string(1, (char)c);
            out.push_back(t);
            ++i;
            continue;
        }

        ++i;  // unknown character: ignored
    }
    return out;
}

// ============================================================== expressions

struct ConstDef {
    vector<Token> toks;
    int state = 0;  // 0 = not evaluated, 1 = being evaluated, 2 = done
    i64 val = 0;
};

static map<string, i64> labelVal;
static map<string, ConstDef> constDefs;

static i64 evalTokens(const vector<Token> &v, size_t b, size_t e);

static i64 lookupName(const string &name) {
    auto li = labelVal.find(name);
    if (li != labelVal.end()) return li->second;
    auto ci = constDefs.find(name);
    if (ci == constDefs.end()) return 0;
    ConstDef &cd = ci->second;
    if (cd.state == 2) return cd.val;
    if (cd.state == 1) return 0;  // cyclic definition: not expected
    cd.state = 1;
    i64 v = evalTokens(cd.toks, 0, cd.toks.size());
    cd.val = v;
    cd.state = 2;
    return v;
}

// Precedence, loosest first: | ^ & (<< >>) (+ -) (* / %) unary
struct ExprParser {
    const vector<Token> &v;
    size_t p, e;

    ExprParser(const vector<Token> &vv, size_t b, size_t ee) : v(vv), p(b), e(ee) {}

    bool at(const char *s) const { return p < e && isP(v[p], s); }

    i64 parseOr() {
        i64 a = parseXor();
        while (at("|")) { ++p; i64 b = parseXor(); a = (i64)((u64)a | (u64)b); }
        return a;
    }
    i64 parseXor() {
        i64 a = parseAnd();
        while (at("^")) { ++p; i64 b = parseAnd(); a = (i64)((u64)a ^ (u64)b); }
        return a;
    }
    i64 parseAnd() {
        i64 a = parseShift();
        while (at("&")) { ++p; i64 b = parseShift(); a = (i64)((u64)a & (u64)b); }
        return a;
    }
    i64 parseShift() {
        i64 a = parseAdd();
        while (at("<<") || at(">>")) {
            bool left = at("<<");
            ++p;
            i64 b = parseAdd();
            unsigned k = (unsigned)((u64)b & 63u);
            if (left) a = (i64)((u64)a << k);
            else a = a >> k;
        }
        return a;
    }
    i64 parseAdd() {
        i64 a = parseMul();
        while (at("+") || at("-")) {
            bool plus = at("+");
            ++p;
            i64 b = parseMul();
            a = plus ? (i64)((u64)a + (u64)b) : (i64)((u64)a - (u64)b);
        }
        return a;
    }
    i64 parseMul() {
        i64 a = parseUnary();
        while (at("*") || at("/") || at("%")) {
            char op = v[p].s[0];
            ++p;
            i64 b = parseUnary();
            if (op == '*') a = (i64)((u64)a * (u64)b);
            else if (b == 0) a = 0;
            else if (b == -1) a = (op == '/') ? (i64)(0 - (u64)a) : 0;
            else a = (op == '/') ? a / b : a % b;
        }
        return a;
    }
    i64 parseUnary() {
        if (at("-")) { ++p; return (i64)(0 - (u64)parseUnary()); }
        if (at("~")) { ++p; return ~parseUnary(); }
        if (at("+")) { ++p; return parseUnary(); }
        return parsePrimary();
    }
    i64 parsePrimary() {
        if (p >= e) return 0;
        const Token &t = v[p];
        if (t.type == T_NUM) { ++p; return (i64)t.num; }
        if (t.type == T_IDENT) { ++p; return lookupName(t.s); }
        if (at("(")) {
            ++p;
            i64 x = parseOr();
            if (at(")")) ++p;
            return x;
        }
        ++p;
        return 0;
    }
};

static i64 evalTokens(const vector<Token> &v, size_t b, size_t e) {
    if (b >= e) return 0;
    ExprParser ep(v, b, e);
    return ep.parseOr();
}

// Value of an operand that may start with '#'.
static i64 evalValue(const vector<Token> &v, size_t b, size_t e) {
    if (b < e && isP(v[b], "#")) ++b;
    return evalTokens(v, b, e);
}

// ============================================================== operands and program structures

struct Group {
    size_t b, e;
};

// Splits a token list at top-level commas.
static vector<Group> splitGroups(const vector<Token> &v) {
    vector<Group> res;
    if (v.empty()) return res;
    size_t start = 0;
    for (size_t i = 0; i <= v.size(); ++i) {
        if (i == v.size() || isP(v[i], ",")) {
            res.push_back(Group{start, i});
            start = i + 1;
        }
    }
    return res;
}

static Group groupAt(const vector<Group> &g, size_t k) {
    if (k < g.size()) return g[k];
    return Group{0, 0};
}

// Register index for a single-token range r0..r7 or sp; -1 otherwise.
static int regOf(const vector<Token> &v, size_t b, size_t e) {
    if (e != b + 1 || v[b].type != T_IDENT) return -1;
    string s = lowerStr(v[b].s);
    if (s == "sp") return 7;
    if (s.size() == 2 && s[0] == 'r' && s[1] >= '0' && s[1] <= '7') return s[1] - '0';
    return -1;
}

// Source operand: register, or immediate (with optional '#').
static void parseSrcOp(const vector<Token> &v, size_t b, size_t e, int &sreg, u32 &imm) {
    sreg = -1;
    imm = 0;
    if (b >= e) return;
    int r = regOf(v, b, e);
    if (r >= 0) { sreg = r; return; }
    imm = (u32)evalValue(v, b, e);
}

// Memory operand: [r], [r + e], [r - e] or [e].
static void parseMemOp(const vector<Token> &v, size_t b, size_t e, int &base, u32 &off) {
    base = -1;
    off = 0;
    if (b >= e) return;
    if (isP(v[b], "[")) {
        ++b;
        if (e > b && isP(v[e - 1], "]")) --e;
    }
    if (b >= e) return;
    if (v[b].type == T_IDENT) {
        int r = regOf(v, b, b + 1);
        if (r >= 0) {
            base = r;
            size_t q = b + 1;
            if (q >= e) return;
            if (isP(v[q], "+")) off = (u32)evalTokens(v, q + 1, e);
            else if (isP(v[q], "-")) off = 0u - (u32)evalTokens(v, q + 1, e);
            return;
        }
    }
    off = (u32)evalTokens(v, b, e);
}

enum Op {
    OP_MOV, OP_ADD, OP_SUB, OP_ADC, OP_SBC, OP_MUL, OP_MULH, OP_DIV, OP_REM,
    OP_UDIV, OP_UREM, OP_AND, OP_OR, OP_XOR, OP_NOT, OP_NEG,
    OP_SHL, OP_SHR, OP_SAR, OP_ROR, OP_CMP, OP_TST,
    OP_LD, OP_LDB, OP_LDBS, OP_ST, OP_STB, OP_LEA, OP_PUSH, OP_POP,
    OP_JMP, OP_JZ, OP_JNZ, OP_JC, OP_JNC, OP_JN, OP_JNN, OP_JV, OP_JNV,
    OP_JLT, OP_JGE, OP_JGT, OP_JLE, OP_JB, OP_JAE, OP_JA, OP_JBE,
    OP_CALL, OP_RET, OP_CALLR, OP_JMPR, OP_TRAP,
    OP_OUT, OP_OUTU, OP_OUTX, OP_OUTC, OP_IN, OP_NOP, OP_HALT
};

static Op opFromName(const string &nm) {
    static const map<string, Op> table = {
        {"mov", OP_MOV}, {"add", OP_ADD}, {"sub", OP_SUB}, {"adc", OP_ADC},
        {"sbc", OP_SBC}, {"mul", OP_MUL}, {"mulh", OP_MULH}, {"div", OP_DIV},
        {"rem", OP_REM}, {"udiv", OP_UDIV}, {"urem", OP_UREM}, {"and", OP_AND},
        {"or", OP_OR}, {"xor", OP_XOR}, {"not", OP_NOT}, {"neg", OP_NEG},
        {"shl", OP_SHL}, {"shr", OP_SHR}, {"sar", OP_SAR}, {"ror", OP_ROR},
        {"cmp", OP_CMP}, {"tst", OP_TST}, {"ld", OP_LD}, {"ldb", OP_LDB},
        {"ldbs", OP_LDBS}, {"st", OP_ST}, {"stb", OP_STB}, {"lea", OP_LEA},
        {"push", OP_PUSH}, {"pop", OP_POP}, {"jmp", OP_JMP}, {"jz", OP_JZ},
        {"jnz", OP_JNZ}, {"jc", OP_JC}, {"jnc", OP_JNC}, {"jn", OP_JN},
        {"jnn", OP_JNN}, {"jv", OP_JV}, {"jnv", OP_JNV}, {"jlt", OP_JLT},
        {"jge", OP_JGE}, {"jgt", OP_JGT}, {"jle", OP_JLE}, {"jb", OP_JB},
        {"jae", OP_JAE}, {"ja", OP_JA}, {"jbe", OP_JBE}, {"call", OP_CALL},
        {"ret", OP_RET}, {"callr", OP_CALLR}, {"jmpr", OP_JMPR}, {"trap", OP_TRAP},
        {"out", OP_OUT}, {"outu", OP_OUTU}, {"outx", OP_OUTX}, {"outc", OP_OUTC},
        {"in", OP_IN}, {"nop", OP_NOP}, {"halt", OP_HALT},
    };
    auto it = table.find(nm);
    return it == table.end() ? OP_NOP : it->second;
}

enum DataKind { D_WORD, D_BYTE, D_TEXT, D_ZERO, D_INPUT };

struct DataItem {
    DataKind kind;
    i64 addr;
    i64 count;
    vector<Token> toks;
};

struct InstrSrc {
    Op op;
    vector<Token> toks;  // operand tokens (after the mnemonic)
};

struct Instr {
    Op op = OP_NOP;
    int d = 0;          // destination / data register
    int s = -1;         // source register, or -1 for the immediate
    u32 imm = 0;        // immediate value of s
    int mb = -1;        // memory base register, or -1 for absolute
    u32 moff = 0;       // memory offset or absolute address
    u32 target = 0;     // jump / call / trap target
};

// ============================================================== assembler

static void assemble(const vector<string> &lines, vector<DataItem> &data, vector<InstrSrc> &prog) {
    vector<string> pending;
    i64 addr = 0;
    auto assignPending = [&](i64 val) {
        for (const string &nm : pending) labelVal[nm] = val;
        pending.clear();
    };

    for (const string &raw : lines) {
        vector<Token> toks = tokenize(stripComment(raw));
        size_t k = 0;
        while (k + 1 < toks.size() && toks[k].type == T_IDENT && isP(toks[k + 1], ":")) {
            pending.push_back(toks[k].s);
            k += 2;
        }
        if (k >= toks.size()) continue;
        if (toks[k].type != T_IDENT) continue;

        const string head = toks[k].s;
        vector<Token> body(toks.begin() + k + 1, toks.end());

        if (head[0] == '.') {
            string dir = lowerStr(head.substr(1));
            if (dir == "word") {
                i64 cnt = (i64)splitGroups(body).size();
                assignPending(addr);
                data.push_back(DataItem{D_WORD, addr, cnt, body});
                addr += 4 * cnt;
            } else if (dir == "byte") {
                i64 cnt = (i64)splitGroups(body).size();
                assignPending(addr);
                data.push_back(DataItem{D_BYTE, addr, cnt, body});
                addr += cnt;
            } else if (dir == "text") {
                i64 len = 0;
                for (const Token &t : body)
                    if (t.type == T_STR) len += (i64)t.s.size();
                assignPending(addr);
                data.push_back(DataItem{D_TEXT, addr, len, body});
                addr += len;
            } else if (dir == "space") {
                i64 cnt = evalValue(body, 0, body.size());
                if (cnt < 0) cnt = 0;
                assignPending(addr);
                data.push_back(DataItem{D_ZERO, addr, cnt, vector<Token>()});
                addr += cnt;
            } else if (dir == "org") {
                assignPending(addr);
                addr = evalTokens(body, 0, body.size());
            } else if (dir == "const") {
                assignPending(addr);
                if (!body.empty() && body[0].type == T_IDENT) {
                    ConstDef cd;
                    cd.toks.assign(body.begin() + 1, body.end());
                    constDefs[body[0].s] = cd;
                }
            } else if (dir == "input") {
                assignPending(addr);
                data.push_back(DataItem{D_INPUT, addr, 0, body});
            } else {
                assignPending(addr);
            }
        } else {
            assignPending((i64)prog.size());
            InstrSrc src;
            src.op = opFromName(lowerStr(head));
            src.toks = body;
            prog.push_back(src);
        }
    }
    // labels at the end of the program name the number of instructions
    assignPending((i64)prog.size());
}

static void putByte(vector<u8> &mem, i64 addr, u32 v) {
    if (addr >= 0 && addr < MEM_SIZE) mem[(size_t)addr] = (u8)(v & 0xFFu);
}

static void putWord(vector<u8> &mem, i64 addr, u32 v) {
    for (int i = 0; i < 4; ++i) putByte(mem, addr + i, v >> (8 * i));
}

// Pass 2 over the data directives, in file order.
static void writeData(const vector<DataItem> &data, vector<u8> &mem, vector<u32> &inputs) {
    for (const DataItem &d : data) {
        switch (d.kind) {
            case D_WORD: {
                vector<Group> g = splitGroups(d.toks);
                for (size_t k = 0; k < g.size(); ++k) {
                    u32 v = (u32)evalTokens(d.toks, g[k].b, g[k].e);
                    putWord(mem, d.addr + 4 * (i64)k, v);
                }
                break;
            }
            case D_BYTE: {
                vector<Group> g = splitGroups(d.toks);
                for (size_t k = 0; k < g.size(); ++k) {
                    u32 v = (u32)evalTokens(d.toks, g[k].b, g[k].e);
                    putByte(mem, d.addr + (i64)k, v);
                }
                break;
            }
            case D_TEXT: {
                i64 pos = d.addr;
                for (const Token &t : d.toks) {
                    if (t.type != T_STR) continue;
                    for (char ch : t.s) {
                        putByte(mem, pos, (u32)(unsigned char)ch);
                        ++pos;
                    }
                }
                break;
            }
            case D_ZERO: {
                i64 lo = max<i64>(d.addr, 0);
                i64 hi = min<i64>(d.addr + d.count, MEM_SIZE);
                for (i64 a = lo; a < hi; ++a) mem[(size_t)a] = 0;
                break;
            }
            case D_INPUT: {
                vector<Group> g = splitGroups(d.toks);
                for (const Group &x : g) inputs.push_back((u32)evalTokens(d.toks, x.b, x.e));
                break;
            }
        }
    }
}

static Instr buildInstr(const InstrSrc &src) {
    Instr I;
    I.op = src.op;
    const vector<Token> &v = src.toks;
    vector<Group> g = splitGroups(v);
    Group g0 = groupAt(g, 0);
    Group g1 = groupAt(g, 1);

    switch (I.op) {
        // d, s
        case OP_MOV: case OP_ADD: case OP_SUB: case OP_ADC: case OP_SBC:
        case OP_MUL: case OP_MULH: case OP_DIV: case OP_REM: case OP_UDIV: case OP_UREM:
        case OP_AND: case OP_OR: case OP_XOR: case OP_SHL: case OP_SHR: case OP_SAR:
        case OP_ROR: case OP_CMP: case OP_TST:
            I.d = regOf(v, g0.b, g0.e);
            parseSrcOp(v, g1.b, g1.e, I.s, I.imm);
            break;
        // d
        case OP_NOT: case OP_NEG: case OP_POP: case OP_CALLR: case OP_JMPR:
        case OP_OUT: case OP_OUTU: case OP_OUTX: case OP_OUTC: case OP_IN:
            I.d = regOf(v, g0.b, g0.e);
            break;
        // s
        case OP_PUSH:
            parseSrcOp(v, g0.b, g0.e, I.s, I.imm);
            break;
        // d, m
        case OP_LD: case OP_LDB: case OP_LDBS: case OP_ST: case OP_STB: case OP_LEA:
            I.d = regOf(v, g0.b, g0.e);
            parseMemOp(v, g1.b, g1.e, I.mb, I.moff);
            break;
        // t
        case OP_JMP: case OP_JZ: case OP_JNZ: case OP_JC: case OP_JNC: case OP_JN:
        case OP_JNN: case OP_JV: case OP_JNV: case OP_JLT: case OP_JGE: case OP_JGT:
        case OP_JLE: case OP_JB: case OP_JAE: case OP_JA: case OP_JBE: case OP_CALL:
        case OP_TRAP:
            I.target = (u32)evalValue(v, g0.b, g0.e);
            break;
        default:
            break;
    }
    if (I.d < 0) I.d = 0;
    return I;
}

// ============================================================== machine

static void appendUtf8(string &s, u32 cp) {
    if (cp < 0x80) {
        s += (char)cp;
    } else if (cp < 0x800) {
        s += (char)(0xC0 | (cp >> 6));
        s += (char)(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        s += (char)(0xE0 | (cp >> 12));
        s += (char)(0x80 | ((cp >> 6) & 0x3F));
        s += (char)(0x80 | (cp & 0x3F));
    } else {
        s += (char)(0xF0 | (cp >> 18));
        s += (char)(0x80 | ((cp >> 12) & 0x3F));
        s += (char)(0x80 | ((cp >> 6) & 0x3F));
        s += (char)(0x80 | (cp & 0x3F));
    }
}

enum Outcome { OUT_HALT, OUT_FAULT, OUT_LIMIT };

struct Machine {
    vector<Instr> code;
    u32 R[8] = {0, 0, 0, 0, 0, 0, 0, (u32)MEM_SIZE};  // r7 is sp
    bool fZ = false, fN = false, fC = false, fV = false;
    vector<u8> mem;
    bool hasHandler = false;
    u32 handler = 0;
    i64 pc = 0;
    i64 nextPc = 0;
    i64 steps = 0;
    i64 lastIdx = -1;  // last instruction executed
    vector<u32> inputs;
    size_t inPos = 0;
    string outBuf;
    bool pendingNL = false;  // last output was outc of a character other than newline
    Outcome outcome = OUT_LIMIT;
    int faultCode = 0;
    i64 faultAt = 0;

    void setZN(u32 r) {
        fZ = (r == 0);
        fN = (r >> 31) != 0;
    }

    u32 addF(u32 a, u32 b, u32 cin) {
        u64 full = (u64)a + (u64)b + (u64)cin;
        u32 r = (u32)full;
        fC = (full >> 32) != 0;
        i64 sr = (i64)(i32)a + (i64)(i32)b + (i64)cin;
        fV = sr < -2147483648LL || sr > 2147483647LL;
        setZN(r);
        return r;
    }

    u32 subF(u32 a, u32 b, u32 bin) {
        u32 r = a - b - bin;
        fC = (u64)a < (u64)b + (u64)bin;
        i64 sr = (i64)(i32)a - (i64)(i32)b - (i64)bin;
        fV = sr < -2147483648LL || sr > 2147483647LL;
        setZN(r);
        return r;
    }

    u32 shiftOp(Op op, u32 a, u32 amt) {
        u32 k = amt & 31u;
        if (k == 0) {
            setZN(a);
            return a;
        }
        u32 r = 0;
        bool c = false;
        switch (op) {
            case OP_SHL:
                r = a << k;
                c = ((a >> (32 - k)) & 1u) != 0;
                break;
            case OP_SHR:
                r = a >> k;
                c = ((a >> (k - 1)) & 1u) != 0;
                break;
            case OP_SAR:
                r = (u32)((i32)a >> k);
                c = ((a >> (k - 1)) & 1u) != 0;
                break;
            default:  // ROR
                r = (a >> k) | (a << (32 - k));
                c = ((a >> (k - 1)) & 1u) != 0;
                break;
        }
        fC = c;
        setZN(r);
        return r;
    }

    bool readMem(u64 addr, int n, u32 &val) const {
        if (addr + (u64)n > (u64)MEM_SIZE) return false;
        val = 0;
        for (int i = 0; i < n; ++i) val |= (u32)mem[(size_t)(addr + (u64)i)] << (8 * i);
        return true;
    }

    bool writeMem(u64 addr, int n, u32 val) {
        if (addr + (u64)n > (u64)MEM_SIZE) return false;
        for (int i = 0; i < n; ++i) mem[(size_t)(addr + (u64)i)] = (u8)((val >> (8 * i)) & 0xFFu);
        return true;
    }

    void emitLine(const string &s) {
        outBuf += s;
        outBuf += '\n';
        pendingNL = false;
    }

    int jumpTo(u32 t) {
        if (t >= code.size()) return 4;
        nextPc = (i64)t;
        return ER_OK;
    }

    int condJump(bool c, u32 t) {
        if (!c) return ER_OK;
        return jumpTo(t);
    }

    int callTo(u32 t) {
        if (t >= code.size()) return 4;
        u32 nsp = R[7] - 4u;
        if (!writeMem(nsp, 4, (u32)(pc + 1))) return 3;
        R[7] = nsp;
        nextPc = (i64)t;
        return ER_OK;
    }

    // Executes one instruction at pc. Faulting instructions change nothing.
    int exec(const Instr &I) {
        nextPc = pc + 1;
        const u32 sv = (I.s >= 0) ? R[I.s] : I.imm;
        const u32 ea = ((I.mb >= 0) ? R[I.mb] : 0u) + I.moff;
        const int d = I.d;
        switch (I.op) {
            case OP_MOV: R[d] = sv; setZN(sv); return ER_OK;
            case OP_ADD: R[d] = addF(R[d], sv, 0u); return ER_OK;
            case OP_ADC: R[d] = addF(R[d], sv, fC ? 1u : 0u); return ER_OK;
            case OP_SUB: R[d] = subF(R[d], sv, 0u); return ER_OK;
            case OP_SBC: R[d] = subF(R[d], sv, fC ? 1u : 0u); return ER_OK;
            case OP_CMP: subF(R[d], sv, 0u); return ER_OK;
            case OP_MUL: {
                u32 r = R[d] * sv;
                setZN(r);
                R[d] = r;
                return ER_OK;
            }
            case OP_MULH: {
                i64 p = (i64)(i32)R[d] * (i64)(i32)sv;
                u32 r = (u32)((u64)p >> 32);
                setZN(r);
                R[d] = r;
                return ER_OK;
            }
            case OP_DIV:
            case OP_REM: {
                i32 a = (i32)R[d];
                i32 b = (i32)sv;
                if (b == 0) return 1;
                if (a == INT32_MIN && b == -1) return 2;
                u32 r = (I.op == OP_DIV) ? (u32)(a / b) : (u32)(a % b);
                setZN(r);
                R[d] = r;
                return ER_OK;
            }
            case OP_UDIV:
            case OP_UREM: {
                if (sv == 0) return 1;
                u32 r = (I.op == OP_UDIV) ? (R[d] / sv) : (R[d] % sv);
                setZN(r);
                R[d] = r;
                return ER_OK;
            }
            case OP_AND: {
                u32 r = R[d] & sv;
                setZN(r);
                R[d] = r;
                return ER_OK;
            }
            case OP_OR: {
                u32 r = R[d] | sv;
                setZN(r);
                R[d] = r;
                return ER_OK;
            }
            case OP_XOR: {
                u32 r = R[d] ^ sv;
                setZN(r);
                R[d] = r;
                return ER_OK;
            }
            case OP_NOT: {
                u32 r = ~R[d];
                setZN(r);
                R[d] = r;
                return ER_OK;
            }
            case OP_NEG: R[d] = subF(0u, R[d], 0u); return ER_OK;
            case OP_SHL:
            case OP_SHR:
            case OP_SAR:
            case OP_ROR:
                R[d] = shiftOp(I.op, R[d], sv);
                return ER_OK;
            case OP_TST: {
                u32 r = R[d] & sv;
                setZN(r);
                return ER_OK;
            }
            case OP_LD: {
                u32 v = 0;
                if (!readMem(ea, 4, v)) return 3;
                R[d] = v;
                return ER_OK;
            }
            case OP_LDB: {
                u32 v = 0;
                if (!readMem(ea, 1, v)) return 3;
                R[d] = v;
                return ER_OK;
            }
            case OP_LDBS: {
                u32 v = 0;
                if (!readMem(ea, 1, v)) return 3;
                R[d] = (v & 0x80u) ? (v | 0xFFFFFF00u) : v;
                return ER_OK;
            }
            case OP_ST:
                if (!writeMem(ea, 4, R[d])) return 3;
                return ER_OK;
            case OP_STB:
                if (!writeMem(ea, 1, R[d] & 0xFFu)) return 3;
                return ER_OK;
            case OP_LEA: R[d] = ea; return ER_OK;
            case OP_PUSH: {
                u32 nsp = R[7] - 4u;
                if (!writeMem(nsp, 4, sv)) return 3;
                R[7] = nsp;
                return ER_OK;
            }
            case OP_POP: {
                u32 v = 0;
                if (!readMem(R[7], 4, v)) return 3;
                R[7] = R[7] + 4u;
                R[d] = v;
                return ER_OK;
            }
            case OP_JMP: return jumpTo(I.target);
            case OP_JZ: return condJump(fZ, I.target);
            case OP_JNZ: return condJump(!fZ, I.target);
            case OP_JC: return condJump(fC, I.target);
            case OP_JNC: return condJump(!fC, I.target);
            case OP_JN: return condJump(fN, I.target);
            case OP_JNN: return condJump(!fN, I.target);
            case OP_JV: return condJump(fV, I.target);
            case OP_JNV: return condJump(!fV, I.target);
            case OP_JLT: return condJump(fN != fV, I.target);
            case OP_JGE: return condJump(fN == fV, I.target);
            case OP_JGT: return condJump(!fZ && fN == fV, I.target);
            case OP_JLE: return condJump(fZ || fN != fV, I.target);
            case OP_JB: return condJump(fC, I.target);
            case OP_JAE: return condJump(!fC, I.target);
            case OP_JA: return condJump(!fC && !fZ, I.target);
            case OP_JBE: return condJump(fC || fZ, I.target);
            case OP_CALL: return callTo(I.target);
            case OP_CALLR: return callTo(R[d]);
            case OP_RET: {
                u32 v = 0;
                if (!readMem(R[7], 4, v)) return 3;
                if (v >= code.size()) return 4;
                R[7] = R[7] + 4u;
                nextPc = (i64)v;
                return ER_OK;
            }
            case OP_JMPR: return jumpTo(R[d]);
            case OP_TRAP:
                if (I.target == 0xFFFFFFFFu) {
                    hasHandler = false;
                } else {
                    hasHandler = true;
                    handler = I.target;
                }
                return ER_OK;
            case OP_OUT:
                emitLine(to_string((i32)R[d]));
                return ER_OK;
            case OP_OUTU:
                emitLine(to_string(R[d]));
                return ER_OK;
            case OP_OUTX: {
                char buf[16];
                snprintf(buf, sizeof buf, "%08x", (unsigned)R[d]);
                emitLine(buf);
                return ER_OK;
            }
            case OP_OUTC: {
                u32 c = R[d];
                if (c > 0x10FFFFu || (c >= 0xD800u && c <= 0xDFFFu)) return 5;
                appendUtf8(outBuf, c);
                pendingNL = (c != 10u);
                return ER_OK;
            }
            case OP_IN:
                if (inPos < inputs.size()) {
                    R[d] = inputs[inPos++];
                    fC = false;
                } else {
                    R[d] = 0;
                    fC = true;
                }
                return ER_OK;
            case OP_NOP: return ER_OK;
            case OP_HALT: return ER_HALT;
            default: return ER_OK;
        }
    }

    // Handles a fault at instruction index `at`. Returns true if execution
    // continues at the handler; false if the program stops (outcome is set).
    bool raise(int f, i64 at) {
        if (!hasHandler) {
            outcome = OUT_FAULT;
            faultCode = f;
            faultAt = at;
            return false;
        }
        hasHandler = false;
        if ((u64)handler >= (u64)code.size()) {
            outcome = OUT_FAULT;
            faultCode = 4;
            faultAt = at;
            return false;
        }
        R[0] = (u32)f;
        R[1] = (u32)at;
        pc = (i64)handler;
        return true;
    }

    void run() {
        const i64 n = (i64)code.size();
        while (true) {
            if (steps >= STEP_LIMIT) {
                outcome = OUT_LIMIT;
                return;
            }
            if (pc < 0 || pc >= n) {
                // ran past the last instruction: fault 4 at the last executed one
                if (!raise(4, lastIdx)) return;
                continue;
            }
            ++steps;
            lastIdx = pc;
            int r = exec(code[(size_t)pc]);
            if (r == ER_HALT) {
                outcome = OUT_HALT;
                return;
            }
            if (r == ER_OK) {
                pc = nextPc;
                continue;
            }
            if (!raise(r, pc)) return;
        }
    }

    string finish() const {
        string s = outBuf;
        if (pendingNL) s += '\n';
        if (outcome == OUT_HALT) {
            s += "HALT\n";
        } else if (outcome == OUT_FAULT) {
            s += "FAULT " + to_string(faultCode) + " at " + to_string(faultAt) + "\n";
        } else {
            s += "LIMIT\n";
        }
        for (int i = 0; i < 8; ++i) {
            if (i) s += ' ';
            s += "r" + to_string(i) + "=" + to_string((i32)R[i]);
        }
        s += '\n';
        s += "flags=";
        s += fZ ? 'Z' : '-';
        s += fN ? 'N' : '-';
        s += fC ? 'C' : '-';
        s += fV ? 'V' : '-';
        s += '\n';
        return s;
    }
};

// ============================================================== main

int main() {
    ios::sync_with_stdio(false);
    cin.tie(nullptr);

    vector<string> lines;
    string line;
    while (getline(cin, line)) lines.push_back(line);

    vector<DataItem> data;
    vector<InstrSrc> prog;
    assemble(lines, data, prog);

    Machine m;
    m.mem.assign((size_t)MEM_SIZE, 0);
    writeData(data, m.mem, m.inputs);

    m.code.reserve(prog.size());
    for (const InstrSrc &p : prog) m.code.push_back(buildInstr(p));

    m.run();

    string s = m.finish();
    fwrite(s.data(), 1, s.size(), stdout);
    return 0;
}
