// Assembler and emulator for the 32-bit toy machine described in the task.
// Build: clang++ -std=c++23 -O2 -o main main.cpp
// Run:   ./main < program.asm

#include <cstdint>
#include <cstdio>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

using namespace std;

namespace {

using u8 = uint8_t;
using u32 = uint32_t;
using u64 = uint64_t;
using i8 = int8_t;
using i32 = int32_t;
using i64 = int64_t;

constexpr i64 kMemSize = 4096;
constexpr u64 kStepLimit = 200000;

// ============================================================ lexer

enum class TK { Ident, Num, Str, Punct };

struct Tok {
    TK k;
    string s;  // identifier, punctuation, or string contents
    i64 v;     // number value
};

string lower(string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return s;
}

bool isAlpha(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
bool isDigit(char c) { return c >= '0' && c <= '9'; }
bool isHex(char c) { return isDigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
bool isIdStart(char c) { return isAlpha(c) || c == '_' || c == '.'; }
bool isIdChar(char c) { return isAlpha(c) || isDigit(c) || c == '_'; }

int hexVal(char c) {
    if (isDigit(c)) return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return c - 'A' + 10;
}

// Splits one source line into tokens. ';' outside a literal starts a comment.
vector<Tok> lexLine(const string& line) {
    vector<Tok> out;
    size_t i = 0, n = line.size();
    while (i < n) {
        char c = line[i];
        if (c == ' ' || c == '\t' || c == '\r') { ++i; continue; }
        if (c == ';') break;
        if (isIdStart(c)) {
            size_t j = i + 1;
            while (j < n && isIdChar(line[j])) ++j;
            out.push_back(Tok{TK::Ident, line.substr(i, j - i), 0});
            i = j;
            continue;
        }
        if (isDigit(c)) {
            u64 v = 0;
            size_t j = i;
            if (c == '0' && j + 1 < n && (line[j + 1] == 'x' || line[j + 1] == 'X')) {
                j += 2;
                while (j < n && isHex(line[j])) { v = v * 16 + (u64)hexVal(line[j]); ++j; }
            } else {
                while (j < n && isDigit(line[j])) { v = v * 10 + (u64)(line[j] - '0'); ++j; }
            }
            out.push_back(Tok{TK::Num, "", (i64)v});
            i = j;
            continue;
        }
        if (c == '\'') {
            if (i + 2 < n && line[i + 1] != '\\' && line[i + 2] == '\'') {
                out.push_back(Tok{TK::Num, "", (i64)(u8)line[i + 1]});
                i += 3;
                continue;
            }
            if (i + 3 < n && line[i + 1] == '\\' && line[i + 3] == '\'') {
                char e = line[i + 2];
                i64 v = e == 'n' ? 10 : e == 't' ? 9 : e == '0' ? 0 : (i64)(u8)e;
                out.push_back(Tok{TK::Num, "", v});
                i += 4;
                continue;
            }
            throw runtime_error("bad character literal");
        }
        if (c == '"') {
            string s;
            size_t j = i + 1;
            while (j < n && line[j] != '"') {
                if (line[j] == '\\' && j + 1 < n) {
                    char e = line[j + 1];
                    s += (e == 'n') ? '\n' : e;
                    j += 2;
                } else {
                    s += line[j++];
                }
            }
            out.push_back(Tok{TK::Str, s, 0});
            i = j + 1;
            continue;
        }
        if ((c == '<' || c == '>') && i + 1 < n && line[i + 1] == c) {
            out.push_back(Tok{TK::Punct, string(2, c), 0});
            i += 2;
            continue;
        }
        if (string_view("(),:[]#+-*/%&|^~").find(c) != string_view::npos) {
            out.push_back(Tok{TK::Punct, string(1, c), 0});
            ++i;
            continue;
        }
        ++i;  // anything else is ignored
    }
    return out;
}

// Splits tokens (from index `from`) at top-level commas.
vector<vector<Tok>> splitGroups(const vector<Tok>& toks, size_t from) {
    vector<vector<Tok>> groups;
    vector<Tok> cur;
    for (size_t i = from; i < toks.size(); ++i) {
        if (toks[i].k == TK::Punct && toks[i].s == ",") {
            groups.push_back(cur);
            cur.clear();
        } else {
            cur.push_back(toks[i]);
        }
    }
    if (!cur.empty() || !groups.empty()) groups.push_back(cur);
    return groups;
}

// ============================================================ symbols and expressions

struct Sym {
    bool isConst = false;
    int state = 0;     // constants: 0 = unevaluated, 1 = evaluating, 2 = done
    i64 val = 0;
    vector<Tok> expr;  // constants: defining expression
};

unordered_map<string, Sym> syms;

i64 lookupName(const string& name);

i64 sdiv(i64 a, i64 b) {
    if (b == 0) return 0;
    if (b == -1) return (i64)(0 - (u64)a);
    return a / b;
}

i64 srem(i64 a, i64 b) {
    if (b == 0 || b == -1) return 0;
    return a % b;
}

// Recursive-descent expression parser with C precedence.
struct Expr {
    const vector<Tok>& t;
    size_t p;

    bool op(const char* s) const {
        return p < t.size() && t[p].k == TK::Punct && t[p].s == s;
    }

    i64 prim() {
        if (p >= t.size()) throw runtime_error("unexpected end of expression");
        const Tok& k = t[p];
        if (k.k == TK::Num) { ++p; return k.v; }
        if (k.k == TK::Ident) { ++p; return lookupName(k.s); }
        if (op("(")) {
            ++p;
            i64 v = bor();
            if (op(")")) ++p;
            return v;
        }
        throw runtime_error("bad expression");
    }

    i64 un() {
        if (op("-")) { ++p; return (i64)(0 - (u64)un()); }
        if (op("~")) { ++p; return ~un(); }
        return prim();
    }

    i64 mul() {
        i64 a = un();
        for (;;) {
            if (op("*")) { ++p; i64 b = un(); a = (i64)((u64)a * (u64)b); }
            else if (op("/")) { ++p; i64 b = un(); a = sdiv(a, b); }
            else if (op("%")) { ++p; i64 b = un(); a = srem(a, b); }
            else return a;
        }
    }

    i64 add() {
        i64 a = mul();
        for (;;) {
            if (op("+")) { ++p; i64 b = mul(); a = (i64)((u64)a + (u64)b); }
            else if (op("-")) { ++p; i64 b = mul(); a = (i64)((u64)a - (u64)b); }
            else return a;
        }
    }

    i64 shift() {
        i64 a = add();
        for (;;) {
            if (op("<<")) { ++p; i64 s = add() & 63; a = (i64)((u64)a << s); }
            else if (op(">>")) { ++p; i64 s = add() & 63; a = a >> s; }
            else return a;
        }
    }

    i64 band() {
        i64 a = shift();
        while (op("&")) { ++p; i64 b = shift(); a = a & b; }
        return a;
    }

    i64 bxor() {
        i64 a = band();
        while (op("^")) { ++p; i64 b = band(); a = a ^ b; }
        return a;
    }

    i64 bor() {
        i64 a = bxor();
        while (op("|")) { ++p; i64 b = bxor(); a = a | b; }
        return a;
    }
};

i64 lookupName(const string& name) {
    auto it = syms.find(name);
    if (it == syms.end()) throw runtime_error("unknown name " + name);
    Sym& s = it->second;
    if (!s.isConst || s.state == 2) return s.val;
    if (s.state == 1) throw runtime_error("cyclic constant " + name);
    s.state = 1;
    Expr e{s.expr, 0};
    s.val = e.bor();
    s.state = 2;
    return s.val;
}

i64 evalTokens(const vector<Tok>& toks, size_t from) {
    Expr e{toks, from};
    return e.bor();
}

// ============================================================ layout (pass 1) and generation (pass 2)

enum Kind { K_INSTR, K_WORD, K_BYTE, K_TEXT, K_SPACE, K_INPUT };

struct Rec {
    Kind kind;
    vector<Tok> toks;  // starts with the mnemonic or directive
    i64 addr;          // data address (directives)
    i64 n;             // .space count
};

// Pass 1: assigns addresses to data and instruction numbers to labels.
vector<Rec> layout(const vector<string>& lines) {
    vector<Rec> recs;
    i64 addr = 0;
    i64 icount = 0;
    vector<string> pending;

    auto flushData = [&] {
        for (const string& nm : pending) {
            Sym s;
            s.val = addr;
            syms[nm] = s;
        }
        pending.clear();
    };

    for (const string& line : lines) {
        vector<Tok> toks = lexLine(line);
        size_t i = 0;
        while (i + 1 < toks.size() && toks[i].k == TK::Ident &&
               toks[i + 1].k == TK::Punct && toks[i + 1].s == ":") {
            pending.push_back(toks[i].s);
            i += 2;
        }
        if (i >= toks.size()) continue;
        vector<Tok> rest(toks.begin() + (long)i, toks.end());
        if (rest[0].k != TK::Ident) throw runtime_error("syntax error");
        string head = lower(rest[0].s);

        if (head[0] == '.') {
            if (head == ".const") {
                flushData();
                if (rest.size() < 3 || rest[1].k != TK::Ident) throw runtime_error("bad .const");
                Sym s;
                s.isConst = true;
                s.expr.assign(rest.begin() + 2, rest.end());
                syms[rest[1].s] = s;
                continue;
            }
            if (head == ".input") {
                flushData();
                recs.push_back(Rec{K_INPUT, rest, addr, 0});
                continue;
            }
            if (head == ".org") {
                flushData();
                addr = evalTokens(rest, 1);
                continue;
            }
            if (head == ".space") {
                flushData();
                i64 n = evalTokens(rest, 1);
                recs.push_back(Rec{K_SPACE, rest, addr, n});
                addr += n;
                continue;
            }
            if (head == ".word" || head == ".byte") {
                flushData();
                i64 cnt = (i64)splitGroups(rest, 1).size();
                bool word = head == ".word";
                recs.push_back(Rec{word ? K_WORD : K_BYTE, rest, addr, 0});
                addr += (word ? 4 : 1) * cnt;
                continue;
            }
            if (head == ".text") {
                flushData();
                i64 len = 0;
                for (size_t k = 1; k < rest.size(); ++k)
                    if (rest[k].k == TK::Str) len += (i64)rest[k].s.size();
                recs.push_back(Rec{K_TEXT, rest, addr, 0});
                addr += len;
                continue;
            }
            throw runtime_error("unknown directive " + head);
        }

        // Instruction: pending labels become its instruction number.
        for (const string& nm : pending) {
            Sym s;
            s.val = icount;
            syms[nm] = s;
        }
        pending.clear();
        recs.push_back(Rec{K_INSTR, rest, 0, 0});
        ++icount;
    }

    // Labels at the end of the program: number of instructions.
    for (const string& nm : pending) {
        Sym s;
        s.val = icount;
        syms[nm] = s;
    }
    pending.clear();
    return recs;
}

enum Op : u8 {
    MOV, ADD, SUB, ADC, SBC, MUL, MULH, DIV, REM, UDIV, UREM,
    AND, OR, XOR, NOT, NEG, SHL, SHR, SAR, ROR, CMP, TST,
    LD, LDB, LDBS, ST, STB, LEA, PUSH, POP,
    JMP, JZ, JNZ, JC, JNC, JN, JNN, JV, JNV,
    JLT, JGE, JGT, JLE, JB, JAE, JA, JBE,
    CALL, RET, CALLR, JMPR, TRAP,
    OUT, OUTU, OUTX, OUTC, IN, NOP, HALT
};

enum Form { F_RS, F_R, F_S, F_RM, F_T, F_N };

struct OpInfo {
    Op op;
    Form form;
};

const unordered_map<string, OpInfo>& opTable() {
    static const unordered_map<string, OpInfo> t = {
        {"mov", {MOV, F_RS}},   {"add", {ADD, F_RS}},   {"sub", {SUB, F_RS}},
        {"adc", {ADC, F_RS}},   {"sbc", {SBC, F_RS}},   {"mul", {MUL, F_RS}},
        {"mulh", {MULH, F_RS}}, {"div", {DIV, F_RS}},   {"rem", {REM, F_RS}},
        {"udiv", {UDIV, F_RS}}, {"urem", {UREM, F_RS}}, {"and", {AND, F_RS}},
        {"or", {OR, F_RS}},     {"xor", {XOR, F_RS}},   {"not", {NOT, F_R}},
        {"neg", {NEG, F_R}},    {"shl", {SHL, F_RS}},   {"shr", {SHR, F_RS}},
        {"sar", {SAR, F_RS}},   {"ror", {ROR, F_RS}},   {"cmp", {CMP, F_RS}},
        {"tst", {TST, F_RS}},   {"ld", {LD, F_RM}},     {"ldb", {LDB, F_RM}},
        {"ldbs", {LDBS, F_RM}}, {"st", {ST, F_RM}},     {"stb", {STB, F_RM}},
        {"lea", {LEA, F_RM}},   {"push", {PUSH, F_S}},  {"pop", {POP, F_R}},
        {"jmp", {JMP, F_T}},    {"jz", {JZ, F_T}},      {"jnz", {JNZ, F_T}},
        {"jc", {JC, F_T}},      {"jnc", {JNC, F_T}},    {"jn", {JN, F_T}},
        {"jnn", {JNN, F_T}},    {"jv", {JV, F_T}},      {"jnv", {JNV, F_T}},
        {"jlt", {JLT, F_T}},    {"jge", {JGE, F_T}},    {"jgt", {JGT, F_T}},
        {"jle", {JLE, F_T}},    {"jb", {JB, F_T}},      {"jae", {JAE, F_T}},
        {"ja", {JA, F_T}},      {"jbe", {JBE, F_T}},    {"call", {CALL, F_T}},
        {"ret", {RET, F_N}},    {"callr", {CALLR, F_R}}, {"jmpr", {JMPR, F_R}},
        {"trap", {TRAP, F_T}},  {"out", {OUT, F_R}},    {"outu", {OUTU, F_R}},
        {"outx", {OUTX, F_R}},  {"outc", {OUTC, F_R}},  {"in", {IN, F_R}},
        {"nop", {NOP, F_N}},    {"halt", {HALT, F_N}},
    };
    return t;
}

struct Ins {
    Op op = NOP;
    int d = -1;        // destination / first register
    int s = -1;        // source register (when !sImm)
    bool sImm = false; // source is an immediate
    u32 imm = 0;       // immediate source value
    int base = -1;     // memory base register, -1 for absolute
    u32 off = 0;       // memory offset (or absolute address)
    u32 t = 0;         // jump / call / trap target
};

int regIndex(const string& name) {
    string l = lower(name);
    if (l == "sp") return 7;
    if (l.size() == 2 && l[0] == 'r' && l[1] >= '0' && l[1] <= '7') return l[1] - '0';
    return -1;
}

bool isPunct(const vector<Tok>& g, size_t idx, const char* s) {
    return idx < g.size() && g[idx].k == TK::Punct && g[idx].s == s;
}

int regOf(const vector<Tok>& g) {
    if (g.size() == 1 && g[0].k == TK::Ident) {
        int r = regIndex(g[0].s);
        if (r >= 0) return r;
    }
    throw runtime_error("expected register");
}

// Source operand: register, or #expr (or a bare expression).
void parseSrc(const vector<Tok>& g, Ins& ins) {
    if (g.size() == 1 && g[0].k == TK::Ident && regIndex(g[0].s) >= 0) {
        ins.s = regIndex(g[0].s);
        return;
    }
    size_t p = isPunct(g, 0, "#") ? 1 : 0;
    ins.sImm = true;
    Expr e{g, p};
    ins.imm = (u32)e.bor();
}

// Memory operand: [r], [r + e], [r - e] or [e].
void parseMem(const vector<Tok>& g, Ins& ins) {
    if (!isPunct(g, 0, "[")) throw runtime_error("expected [");
    size_t p = 1;
    if (p < g.size() && g[p].k == TK::Ident && regIndex(g[p].s) >= 0) {
        ins.base = regIndex(g[p].s);
        ++p;
        if (isPunct(g, p, "+")) {
            ++p;
            Expr e{g, p};
            ins.off = (u32)e.bor();
        } else if (isPunct(g, p, "-")) {
            ++p;
            Expr e{g, p};
            ins.off = 0u - (u32)e.bor();
        } else {
            ins.off = 0;
        }
    } else {
        ins.base = -1;
        Expr e{g, p};
        ins.off = (u32)e.bor();
    }
}

Ins buildIns(const vector<Tok>& toks) {
    string mn = lower(toks[0].s);
    auto it = opTable().find(mn);
    if (it == opTable().end()) throw runtime_error("unknown instruction " + mn);
    Ins ins;
    ins.op = it->second.op;
    vector<vector<Tok>> g = splitGroups(toks, 1);
    switch (it->second.form) {
        case F_RS:
            if (g.size() != 2) throw runtime_error("operand count");
            ins.d = regOf(g[0]);
            parseSrc(g[1], ins);
            break;
        case F_R:
            if (g.size() != 1) throw runtime_error("operand count");
            ins.d = regOf(g[0]);
            break;
        case F_S:
            if (g.size() != 1) throw runtime_error("operand count");
            parseSrc(g[0], ins);
            break;
        case F_RM:
            if (g.size() != 2) throw runtime_error("operand count");
            ins.d = regOf(g[0]);
            parseMem(g[1], ins);
            break;
        case F_T: {
            if (g.size() != 1) throw runtime_error("operand count");
            Expr e{g[0], 0};
            ins.t = (u32)e.bor();
            break;
        }
        case F_N:
            break;
    }
    return ins;
}

void putBytes(vector<u8>& mem, i64 a, u64 v, int len) {
    for (int k = 0; k < len; ++k) {
        i64 idx = a + k;
        if (idx >= 0 && idx < kMemSize) mem[(size_t)idx] = (u8)(v >> (8 * k));
    }
}

// Pass 2: writes data into memory, collects instructions and input values.
void generate(const vector<Rec>& recs, vector<u8>& mem, vector<Ins>& prog, vector<i64>& inputs) {
    for (const Rec& r : recs) {
        switch (r.kind) {
            case K_INSTR:
                prog.push_back(buildIns(r.toks));
                break;
            case K_WORD: {
                i64 a = r.addr;
                for (const auto& g : splitGroups(r.toks, 1)) {
                    Expr e{g, 0};
                    putBytes(mem, a, (u64)e.bor(), 4);
                    a += 4;
                }
                break;
            }
            case K_BYTE: {
                i64 a = r.addr;
                for (const auto& g : splitGroups(r.toks, 1)) {
                    Expr e{g, 0};
                    putBytes(mem, a, (u64)e.bor(), 1);
                    a += 1;
                }
                break;
            }
            case K_TEXT: {
                i64 a = r.addr;
                for (size_t k = 1; k < r.toks.size(); ++k) {
                    if (r.toks[k].k != TK::Str) continue;
                    for (char c : r.toks[k].s) {
                        putBytes(mem, a, (u8)c, 1);
                        ++a;
                    }
                }
                break;
            }
            case K_SPACE: {
                i64 lo = max<i64>(r.addr, 0);
                i64 hi = min<i64>(r.addr + r.n, kMemSize);
                for (i64 a = lo; a < hi; ++a) mem[(size_t)a] = 0;
                break;
            }
            case K_INPUT:
                for (const auto& g : splitGroups(r.toks, 1)) {
                    Expr e{g, 0};
                    inputs.push_back(e.bor());
                }
                break;
        }
    }
}

// ============================================================ emulator

void appendUtf8(string& s, u32 cp) {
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

string execute(const vector<Ins>& prog, vector<u8> mem, const vector<i64>& inputs) {
    const i64 n = (i64)prog.size();
    u32 R[8] = {0, 0, 0, 0, 0, 0, 0, 4096};
    bool fZ = false, fN = false, fC = false, fV = false;
    u32 pc = 0;
    i64 lastExec = -1;
    bool hasHandler = false;
    u32 handler = 0;
    size_t inPos = 0;
    u64 steps = 0;
    bool pendingNL = false;
    string out;
    string finalLine;

    auto setZN = [&](u32 v) {
        fZ = v == 0;
        fN = (v >> 31) != 0;
    };

    // a + b + cin with flags
    auto addF = [&](u32 a, u32 b, u32 cin) -> u32 {
        u64 u = (u64)a + (u64)b + (u64)cin;
        u32 r = (u32)u;
        fC = (u >> 32) != 0;
        i64 st = (i64)(i32)a + (i64)(i32)b + (i64)cin;
        fV = st != (i64)(i32)r;
        setZN(r);
        return r;
    };

    // a - b - cin with flags
    auto subF = [&](u32 a, u32 b, u32 cin) -> u32 {
        u32 r = a - b - cin;
        fC = (u64)a < (u64)b + (u64)cin;
        i64 st = (i64)(i32)a - (i64)(i32)b - (i64)cin;
        fV = st != (i64)(i32)r;
        setZN(r);
        return r;
    };

    auto rd = [&](u64 a, u64 len, u32& v) -> bool {
        if (a + len > (u64)mem.size()) return false;
        v = 0;
        for (u64 k = 0; k < len; ++k) v |= (u32)mem[a + k] << (8 * k);
        return true;
    };

    auto wr = [&](u64 a, u64 len, u32 v) -> bool {
        if (a + len > (u64)mem.size()) return false;
        for (u64 k = 0; k < len; ++k) mem[a + k] = (u8)(v >> (8 * k));
        return true;
    };

    // Handles a fault at instruction `at`. Returns true if execution continues
    // at a trap handler; otherwise sets finalLine and returns false.
    auto raise = [&](u32 f, i64 at) -> bool {
        if (hasHandler) {
            hasHandler = false;
            if ((i64)handler < n) {
                R[0] = f;
                R[1] = (u32)at;
                pc = handler;
                return true;
            }
            finalLine = "FAULT 4 at " + to_string(at);
            return false;
        }
        finalLine = "FAULT " + to_string(f) + " at " + to_string(at);
        return false;
    };

    auto cond = [&](Op op) -> bool {
        switch (op) {
            case JMP: return true;
            case JZ: return fZ;
            case JNZ: return !fZ;
            case JC: return fC;
            case JNC: return !fC;
            case JN: return fN;
            case JNN: return !fN;
            case JV: return fV;
            case JNV: return !fV;
            case JLT: return fN != fV;
            case JGE: return fN == fV;
            case JGT: return !fZ && fN == fV;
            case JLE: return fZ || fN != fV;
            case JB: return fC;
            case JAE: return !fC;
            case JA: return !fC && !fZ;
            case JBE: return fC || fZ;
            default: return false;
        }
    };

    auto ea = [&](const Ins& I) -> u32 {
        return I.base >= 0 ? R[I.base] + I.off : I.off;
    };
    auto src = [&](const Ins& I) -> u32 {
        return I.sImm ? I.imm : R[I.s];
    };

    bool halted = false;
    for (;;) {
        if (steps >= kStepLimit) {
            finalLine = "LIMIT";
            break;
        }
        if ((i64)pc >= n) {
            // Ran past the last instruction: fault 4 at the last executed one.
            if (!raise(4, lastExec)) break;
            continue;
        }

        const Ins& I = prog[pc];
        lastExec = pc;
        ++steps;
        u32 next = pc + 1;
        u32 f = 0;

        switch (I.op) {
            case MOV: {
                u32 v = src(I);
                R[I.d] = v;
                setZN(v);
                break;
            }
            case ADD: R[I.d] = addF(R[I.d], src(I), 0); break;
            case ADC: R[I.d] = addF(R[I.d], src(I), fC ? 1u : 0u); break;
            case SUB: R[I.d] = subF(R[I.d], src(I), 0); break;
            case SBC: R[I.d] = subF(R[I.d], src(I), fC ? 1u : 0u); break;
            case CMP: subF(R[I.d], src(I), 0); break;
            case MUL: {
                u32 v = R[I.d] * src(I);
                R[I.d] = v;
                setZN(v);
                break;
            }
            case MULH: {
                i64 p = (i64)(i32)R[I.d] * (i64)(i32)src(I);
                u32 v = (u32)((u64)p >> 32);
                R[I.d] = v;
                setZN(v);
                break;
            }
            case DIV:
            case REM: {
                i32 a = (i32)R[I.d];
                i32 b = (i32)src(I);
                if (b == 0) { f = 1; break; }
                if (a == INT32_MIN && b == -1) { f = 2; break; }
                u32 v = I.op == DIV ? (u32)(a / b) : (u32)(a % b);
                R[I.d] = v;
                setZN(v);
                break;
            }
            case UDIV:
            case UREM: {
                u32 a = R[I.d];
                u32 b = src(I);
                if (b == 0) { f = 1; break; }
                u32 v = I.op == UDIV ? a / b : a % b;
                R[I.d] = v;
                setZN(v);
                break;
            }
            case AND: {
                u32 v = R[I.d] & src(I);
                R[I.d] = v;
                setZN(v);
                break;
            }
            case OR: {
                u32 v = R[I.d] | src(I);
                R[I.d] = v;
                setZN(v);
                break;
            }
            case XOR: {
                u32 v = R[I.d] ^ src(I);
                R[I.d] = v;
                setZN(v);
                break;
            }
            case NOT: {
                u32 v = ~R[I.d];
                R[I.d] = v;
                setZN(v);
                break;
            }
            case NEG: R[I.d] = subF(0, R[I.d], 0); break;
            case SHL:
            case SHR:
            case SAR:
            case ROR: {
                u32 a = R[I.d];
                u32 amt = src(I) & 31u;
                u32 v = a;
                if (amt != 0) {
                    switch (I.op) {
                        case SHL:
                            fC = ((a >> (32 - amt)) & 1u) != 0;
                            v = a << amt;
                            break;
                        case SHR:
                            fC = ((a >> (amt - 1)) & 1u) != 0;
                            v = a >> amt;
                            break;
                        case SAR:
                            fC = ((a >> (amt - 1)) & 1u) != 0;
                            v = (u32)((i32)a >> amt);
                            break;
                        default:  // ROR
                            fC = ((a >> (amt - 1)) & 1u) != 0;
                            v = (a >> amt) | (a << (32 - amt));
                            break;
                    }
                }
                R[I.d] = v;
                setZN(v);
                break;
            }
            case TST: {
                u32 v = R[I.d] & src(I);
                setZN(v);
                break;
            }
            case LD: {
                u32 v = 0;
                if (!rd(ea(I), 4, v)) { f = 3; break; }
                R[I.d] = v;
                break;
            }
            case LDB: {
                u32 v = 0;
                if (!rd(ea(I), 1, v)) { f = 3; break; }
                R[I.d] = v;
                break;
            }
            case LDBS: {
                u32 v = 0;
                if (!rd(ea(I), 1, v)) { f = 3; break; }
                R[I.d] = (u32)(i32)(i8)(u8)v;
                break;
            }
            case ST:
                if (!wr(ea(I), 4, R[I.d])) f = 3;
                break;
            case STB:
                if (!wr(ea(I), 1, R[I.d] & 0xFFu)) f = 3;
                break;
            case LEA:
                R[I.d] = ea(I);
                break;
            case PUSH: {
                u32 v = src(I);
                u32 ns = R[7] - 4;
                if (!wr(ns, 4, v)) { f = 3; break; }
                R[7] = ns;
                break;
            }
            case POP: {
                u32 sp = R[7];
                u32 v = 0;
                if (!rd(sp, 4, v)) { f = 3; break; }
                R[7] = sp + 4;
                R[I.d] = v;
                break;
            }
            case JMP: case JZ: case JNZ: case JC: case JNC: case JN: case JNN:
            case JV: case JNV: case JLT: case JGE: case JGT: case JLE:
            case JB: case JAE: case JA: case JBE: {
                if (cond(I.op)) {
                    if ((i64)I.t >= n) { f = 4; break; }
                    next = I.t;
                }
                break;
            }
            case CALL:
            case CALLR: {
                u32 target = I.op == CALL ? I.t : R[I.d];
                if ((i64)target >= n) { f = 4; break; }
                u32 ns = R[7] - 4;
                if (!wr(ns, 4, pc + 1)) { f = 3; break; }
                R[7] = ns;
                next = target;
                break;
            }
            case JMPR: {
                u32 target = R[I.d];
                if ((i64)target >= n) { f = 4; break; }
                next = target;
                break;
            }
            case RET: {
                u32 sp = R[7];
                u32 v = 0;
                if (!rd(sp, 4, v)) { f = 3; break; }
                if ((i64)v >= n) { f = 4; break; }
                R[7] = sp + 4;
                next = v;
                break;
            }
            case TRAP:
                if (I.t == 0xFFFFFFFFu) {
                    hasHandler = false;
                } else {
                    hasHandler = true;
                    handler = I.t;
                }
                break;
            case OUT:
                out += to_string((i32)R[I.d]);
                out += '\n';
                pendingNL = false;
                break;
            case OUTU:
                out += to_string(R[I.d]);
                out += '\n';
                pendingNL = false;
                break;
            case OUTX: {
                char buf[16];
                snprintf(buf, sizeof buf, "%08x", (unsigned)R[I.d]);
                out += buf;
                out += '\n';
                pendingNL = false;
                break;
            }
            case OUTC: {
                u32 cp = R[I.d];
                if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) { f = 5; break; }
                appendUtf8(out, cp);
                pendingNL = cp != '\n';
                break;
            }
            case IN:
                if (inPos < inputs.size()) {
                    R[I.d] = (u32)inputs[inPos++];
                    fC = false;
                } else {
                    R[I.d] = 0;
                    fC = true;
                }
                break;
            case NOP:
                break;
            case HALT:
                halted = true;
                break;
        }

        if (halted) {
            finalLine = "HALT";
            break;
        }
        if (f != 0) {
            if (!raise(f, (i64)pc)) break;
            continue;
        }
        pc = next;
    }

    string result = out;
    if (pendingNL) result += '\n';
    result += finalLine;
    result += '\n';
    for (int k = 0; k < 8; ++k) {
        if (k) result += ' ';
        result += "r" + to_string(k) + "=" + to_string((i32)R[k]);
    }
    result += '\n';
    result += "flags=";
    result += fZ ? 'Z' : '-';
    result += fN ? 'N' : '-';
    result += fC ? 'C' : '-';
    result += fV ? 'V' : '-';
    result += '\n';
    return result;
}

}  // namespace

int main() {
    ios::sync_with_stdio(false);
    string all((istreambuf_iterator<char>(cin)), istreambuf_iterator<char>());
    vector<string> lines;
    size_t start = 0;
    for (size_t i = 0; i <= all.size(); ++i) {
        if (i == all.size() || all[i] == '\n') {
            lines.push_back(all.substr(start, i - start));
            start = i + 1;
        }
    }
    try {
        vector<Rec> recs = layout(lines);
        vector<u8> mem((size_t)kMemSize, 0);
        vector<Ins> prog;
        vector<i64> inputs;
        generate(recs, mem, prog, inputs);
        string result = execute(prog, mem, inputs);
        fwrite(result.data(), 1, result.size(), stdout);
    } catch (const exception& e) {
        cerr << "error: " << e.what() << "\n";
        return 1;
    }
    return 0;
}
