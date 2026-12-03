#include <algorithm>
#include <cstdio>
#include <deque>
#include <iostream>
#include <iterator>
#include <map>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {

constexpr std::size_t NPOS = std::string::npos;
constexpr int MAX_PARTIAL_DEPTH = 200;

struct TemplateError {};

[[noreturn]] void fail() { throw TemplateError{}; }

bool isWs(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

std::string trimStr(const std::string& s) {
    std::size_t b = 0, e = s.size();
    while (b < e && isWs(s[b])) ++b;
    while (e > b && isWs(s[e - 1])) --e;
    return s.substr(b, e - b);
}

std::vector<std::string> splitBy(const std::string& s, char sep) {
    std::vector<std::string> r;
    std::size_t st = 0;
    while (true) {
        std::size_t d = s.find(sep, st);
        if (d == NPOS) {
            r.push_back(s.substr(st));
            break;
        }
        r.push_back(s.substr(st, d - st));
        st = d + 1;
    }
    return r;
}

std::vector<std::string> splitWs(const std::string& s) {
    std::vector<std::string> r;
    std::string cur;
    for (char c : s) {
        if (isWs(c)) {
            if (!cur.empty()) {
                r.push_back(cur);
                cur.clear();
            }
        } else {
            cur += c;
        }
    }
    if (!cur.empty()) r.push_back(cur);
    return r;
}

bool startsKw(const std::string& rest, const std::string& kw) {
    return rest.size() > kw.size() && rest.compare(0, kw.size(), kw) == 0 &&
           isWs(rest[kw.size()]);
}

// ---------------------------------------------------------------- data model

enum class Kind { Str, Num, Bool, List, Obj };

struct DNode {
    Kind kind = Kind::Str;
    std::string text;                                    // Str / Num
    bool flag = false;                                   // Bool
    std::vector<DNode*> items;                           // List
    std::vector<std::pair<std::string, DNode*>> members; // Obj, insertion order
    std::unordered_map<std::string, DNode*> byKey;       // Obj lookup
};

std::deque<DNode> arena;  // stable addresses
DNode* rootNode = nullptr;
DNode* trueNode = nullptr;
DNode* falseNode = nullptr;
std::vector<DNode*> numCache;

DNode* makeNode(Kind k) {
    arena.emplace_back();
    arena.back().kind = k;
    return &arena.back();
}

DNode* numNode(std::size_t i) {
    if (i >= numCache.size()) numCache.resize(i + 1, nullptr);
    if (!numCache[i]) {
        DNode* d = makeNode(Kind::Num);
        d->text = std::to_string(i);
        numCache[i] = d;
    }
    return numCache[i];
}

DNode* strNode(const std::string& s) {
    DNode* d = makeNode(Kind::Str);
    d->text = s;
    return d;
}

bool isCanonicalIndex(const std::string& s) {
    if (s.empty() || s.size() > 18) return false;
    if (s == "0") return true;
    if (s[0] < '1' || s[0] > '9') return false;
    for (char c : s)
        if (c < '0' || c > '9') return false;
    return true;
}

std::size_t indexOf(const std::string& s) {
    std::size_t v = 0;
    for (char c : s) v = v * 10 + static_cast<std::size_t>(c - '0');
    return v;
}

DNode* childOf(DNode* p, const std::string& seg) {
    if (p->kind == Kind::Obj) {
        auto it = p->byKey.find(seg);
        return it == p->byKey.end() ? nullptr : it->second;
    }
    if (p->kind == Kind::List) {
        if (!isCanonicalIndex(seg)) return nullptr;
        std::size_t i = indexOf(seg);
        return i < p->items.size() ? p->items[i] : nullptr;
    }
    return nullptr;
}

void setChild(DNode* p, const std::string& seg, DNode* child) {
    if (p->kind == Kind::Obj) {
        auto it = p->byKey.find(seg);
        if (it != p->byKey.end()) {
            it->second = child;
            for (auto& m : p->members)
                if (m.first == seg) m.second = child;
        } else {
            p->byKey[seg] = child;
            p->members.emplace_back(seg, child);
        }
    } else if (p->kind == Kind::List) {
        if (isCanonicalIndex(seg) && indexOf(seg) < p->items.size())
            p->items[indexOf(seg)] = child;
        else
            p->items.push_back(child);
    }
}

DNode* parseValue(const std::string& v) {
    if (!v.empty() && v[0] == '"') {
        std::string t;
        for (std::size_t i = 1; i < v.size(); ++i) {
            char c = v[i];
            if (c == '"') break;
            if (c == '\\' && i + 1 < v.size()) {
                char d = v[++i];
                t += (d == 'n') ? '\n' : d;
            } else {
                t += c;
            }
        }
        DNode* d = makeNode(Kind::Str);
        d->text = t;
        return d;
    }
    if (v == "true" || v == "false") {
        DNode* d = makeNode(Kind::Bool);
        d->flag = (v == "true");
        return d;
    }
    if (v == "[]") return makeNode(Kind::List);
    if (v == "{}") return makeNode(Kind::Obj);
    DNode* d = makeNode(Kind::Num);
    d->text = v;
    return d;
}

void parseDataLine(std::string line) {
    while (!line.empty() && line.back() == '\r') line.pop_back();
    std::size_t sep = line.find(" = ");
    if (sep == NPOS || sep == 0) return;
    std::vector<std::string> segs = splitBy(line.substr(0, sep), '.');
    std::string value = line.substr(sep + 3);
    DNode* cur = rootNode;
    for (std::size_t i = 0; i + 1 < segs.size(); ++i) {
        DNode* child = childOf(cur, segs[i]);
        if (!child) {
            child = makeNode(isCanonicalIndex(segs[i + 1]) ? Kind::List : Kind::Obj);
            setChild(cur, segs[i], child);
        }
        cur = child;
    }
    setChild(cur, segs.back(), parseValue(value));
}

// ---------------------------------------------------------------- templates

enum class TokT { Text, Var, Open, Close, Else, Partial };
enum SecKind { SK_NORMAL = 0, SK_INV = 1, SK_EACH = 2, SK_IF = 3 };

struct Tok {
    TokT type = TokT::Text;
    std::string s;
    std::string indent;
    bool escape = true;
    int sk = SK_NORMAL;
};

struct Node {
    enum class T { Text, Var, Sec, Partial };
    T type = T::Text;
    std::string s;
    std::string indent;
    bool escape = true;
    int sk = SK_NORMAL;
    bool hasElse = false;
    std::vector<Node> body;
    std::vector<Node> elseBody;
};

void dropTrailing(std::string& buf, std::size_t len) {
    buf.resize(buf.size() - std::min(len, buf.size()));
}

// Splits a template into tokens. Comments and delimiter changes produce no
// token; standalone-line rules are applied here.
std::vector<Tok> tokenize(const std::string& src) {
    std::vector<Tok> toks;
    std::string open = "{{";
    std::string close = "}}";
    std::string buf;  // literal text since the last emitted token
    const std::size_t n = src.size();
    std::size_t pos = 0;

    auto flush = [&]() {
        if (!buf.empty()) {
            Tok t;
            t.type = TokT::Text;
            t.s = buf;
            toks.push_back(std::move(t));
            buf.clear();
        }
    };
    auto skipBlanks = [&](std::size_t q) {
        while (q < n && (src[q] == ' ' || src[q] == '\t')) ++q;
        return q;
    };

    while (true) {
        std::size_t s = src.find(open, pos);
        if (s == NPOS) {
            buf.append(src, pos, NPOS);
            break;
        }
        buf.append(src, pos, s - pos);

        std::size_t ls = s;  // start of the line holding the tag
        while (ls > 0 && src[ls - 1] != '\n') --ls;
        bool wsBefore = true;
        for (std::size_t k = ls; k < s; ++k) {
            if (src[k] != ' ' && src[k] != '\t') {
                wsBefore = false;
                break;
            }
        }
        std::size_t p = s + open.size();

        // Delimiter change: {{=<% %>=}}
        if (p < n && src[p] == '=') {
            std::size_t term = src.find("=" + close, p + 1);
            if (term == NPOS) fail();
            std::vector<std::string> parts = splitWs(src.substr(p + 1, term - (p + 1)));
            if (parts.size() != 2) fail();
            std::size_t tagEnd = term + 1 + close.size();
            std::size_t q = skipBlanks(tagEnd);
            if (wsBefore && (q == n || src[q] == '\n')) {
                dropTrailing(buf, s - ls);
                pos = (q == n) ? n : q + 1;
            } else {
                pos = tagEnd;
            }
            open = parts[0];
            close = parts[1];
            continue;
        }

        bool triple = open == "{{" && close == "}}" && p < n && src[p] == '{';
        std::string closeStr = triple ? std::string("}}}") : close;
        std::size_t cs = triple ? p + 1 : p;
        std::size_t e = src.find(closeStr, cs);
        if (e == NPOS) fail();
        std::size_t tagEnd = e + closeStr.size();
        std::string t = trimStr(src.substr(cs, e - cs));

        Tok tok;
        TokT kind = TokT::Text;
        bool comment = false;
        if (triple) {
            if (t.empty()) fail();
            kind = TokT::Var;
            tok.s = t;
            tok.escape = false;
        } else {
            if (t.empty()) fail();
            char c = t[0];
            std::string rest = trimStr(t.substr(1));
            switch (c) {
                case '#':
                case '^': {
                    kind = TokT::Open;
                    tok.sk = (c == '^') ? SK_INV : SK_NORMAL;
                    if (c == '#') {
                        if (startsKw(rest, "each")) {
                            tok.sk = SK_EACH;
                            rest = trimStr(rest.substr(4));
                        } else if (startsKw(rest, "if")) {
                            tok.sk = SK_IF;
                            rest = trimStr(rest.substr(2));
                        }
                    }
                    if (rest.empty()) fail();
                    tok.s = rest;
                    break;
                }
                case '/':
                    if (rest.empty()) fail();
                    kind = TokT::Close;
                    tok.s = rest;
                    break;
                case '!':
                    comment = true;
                    break;
                case '>':
                    if (rest.empty()) fail();
                    kind = TokT::Partial;
                    tok.s = rest;
                    break;
                case '&':
                    if (rest.empty()) fail();
                    kind = TokT::Var;
                    tok.escape = false;
                    tok.s = rest;
                    break;
                case '=':
                    fail();
                default:
                    if (t == "else") {
                        kind = TokT::Else;
                    } else {
                        kind = TokT::Var;
                        tok.s = t;
                    }
                    break;
            }
        }

        bool eligible = comment || kind != TokT::Var;
        if (eligible) {
            std::size_t q = skipBlanks(tagEnd);
            if (wsBefore && (q == n || src[q] == '\n')) {
                dropTrailing(buf, s - ls);
                if (!comment) {
                    flush();
                    tok.type = kind;
                    if (kind == TokT::Partial) tok.indent = src.substr(ls, s - ls);
                    toks.push_back(tok);
                }
                pos = (q == n) ? n : q + 1;
                continue;
            }
        }
        if (!comment) {
            flush();
            tok.type = kind;
            toks.push_back(tok);
        }
        pos = tagEnd;
    }
    flush();
    return toks;
}

std::string closeNameOf(const Node& sec) {
    if (sec.sk == SK_EACH) return "each";
    if (sec.sk == SK_IF) return "if";
    return sec.s;
}

// Builds a tree from tokens. Stops at a Close or Else token (returned in stop)
// or at the end of the token list (stop == nullptr).
std::vector<Node> buildSeq(const std::vector<Tok>& toks, std::size_t& i, const Tok*& stop) {
    std::vector<Node> out;
    stop = nullptr;
    while (i < toks.size()) {
        const Tok& t = toks[i];
        if (t.type == TokT::Close || t.type == TokT::Else) {
            stop = &t;
            return out;
        }
        Node nd;
        if (t.type == TokT::Text) {
            nd.type = Node::T::Text;
            nd.s = t.s;
            ++i;
        } else if (t.type == TokT::Var) {
            nd.type = Node::T::Var;
            nd.s = t.s;
            nd.escape = t.escape;
            ++i;
        } else if (t.type == TokT::Partial) {
            nd.type = Node::T::Partial;
            nd.s = t.s;
            nd.indent = t.indent;
            ++i;
        } else {  // Open
            nd.type = Node::T::Sec;
            nd.s = t.s;
            nd.sk = t.sk;
            ++i;
            const Tok* st = nullptr;
            nd.body = buildSeq(toks, i, st);
            if (!st) fail();
            if (st->type == TokT::Else) {
                if (nd.sk != SK_EACH && nd.sk != SK_IF) fail();
                nd.hasElse = true;
                ++i;
                const Tok* st2 = nullptr;
                nd.elseBody = buildSeq(toks, i, st2);
                if (!st2 || st2->type != TokT::Close || st2->s != closeNameOf(nd)) fail();
                ++i;
            } else {
                if (st->s != closeNameOf(nd)) fail();
                ++i;
            }
        }
        out.push_back(std::move(nd));
    }
    return out;
}

std::vector<Node> compileTemplate(const std::string& src) {
    std::vector<Tok> toks = tokenize(src);
    std::size_t i = 0;
    const Tok* stop = nullptr;
    std::vector<Node> nodes = buildSeq(toks, i, stop);
    if (stop) fail();
    return nodes;
}

// ---------------------------------------------------------------- rendering

struct Frame {
    DNode* node;
    bool turn;       // list section turn or each turn: @index, @first, @last
    bool eachTurn;   // each turn: @key
    std::size_t index;
    std::size_t count;
    DNode* key;
};

std::vector<Frame> stk;  // stk[0] is the whole data
std::map<std::string, std::string> partials;
std::map<std::pair<std::string, std::string>, std::vector<Node>> partialCache;

// Returns the node a (possibly ../-prefixed) name refers to, or nullptr.
DNode* resolve(const std::string& raw) {
    std::string name = raw;
    std::size_t up = 0;
    while (name.size() >= 3 && name.compare(0, 3, "../") == 0) {
        ++up;
        name.erase(0, 3);
    }
    if (up + 1 > stk.size()) return nullptr;
    std::size_t c = stk.size() - 1 - up;

    if (name == ".") return stk[c].node;

    if (!name.empty() && name[0] == '@') {
        if (name == "@key") {
            for (std::size_t f = c + 1; f-- > 0;)
                if (stk[f].eachTurn) return stk[f].key;
            return nullptr;
        }
        bool isIdx = name == "@index";
        bool isFirst = name == "@first";
        bool isLast = name == "@last";
        if (!isIdx && !isFirst && !isLast) return nullptr;
        for (std::size_t f = c + 1; f-- > 0;) {
            const Frame& fr = stk[f];
            if (fr.turn) {
                if (isIdx) return numNode(fr.index);
                if (isFirst) return fr.index == 0 ? trueNode : falseNode;
                return fr.index + 1 == fr.count ? trueNode : falseNode;
            }
        }
        return nullptr;
    }

    std::vector<std::string> segs = splitBy(name, '.');
    DNode* cur = nullptr;
    for (std::size_t f = c + 1; f-- > 0;) {
        DNode* ctx = stk[f].node;
        if (ctx->kind == Kind::Obj) {
            auto it = ctx->byKey.find(segs[0]);
            if (it != ctx->byKey.end()) {
                cur = it->second;
                break;
            }
        }
    }
    if (!cur) return nullptr;
    for (std::size_t k = 1; k < segs.size() && cur; ++k) cur = childOf(cur, segs[k]);
    return cur;
}

bool isZeroText(const std::string& t) {
    std::size_t i = 0;
    if (i < t.size() && (t[i] == '-' || t[i] == '+')) ++i;
    if (i >= t.size()) return false;
    for (; i < t.size(); ++i)
        if (t[i] != '0') return false;
    return true;
}

bool isEmpty(const DNode* v) {
    if (!v) return true;
    switch (v->kind) {
        case Kind::Str: return v->text.empty();
        case Kind::Num: return isZeroText(v->text);
        case Kind::Bool: return !v->flag;
        case Kind::List: return v->items.empty();
        case Kind::Obj: return false;
    }
    return false;
}

void printVal(const DNode* v, std::string& out) {
    if (!v) return;
    switch (v->kind) {
        case Kind::Str:
        case Kind::Num: out += v->text; break;
        case Kind::Bool: out += v->flag ? "true" : "false"; break;
        case Kind::List:
            for (std::size_t i = 0; i < v->items.size(); ++i) {
                if (i) out += ',';
                printVal(v->items[i], out);
            }
            break;
        case Kind::Obj: out += "[object]"; break;
    }
}

void appendEscaped(std::string& out, const std::string& s) {
    for (char c : s) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            case '\'': out += "&#39;"; break;
            default: out += c; break;
        }
    }
}

void render(const std::vector<Node>& nodes, std::string& out, int depth);

const std::vector<Node>& partialTree(const std::string& name, const std::string& indent) {
    auto key = std::make_pair(name, indent);
    auto it = partialCache.find(key);
    if (it != partialCache.end()) return it->second;
    const std::string& text = partials.find(name)->second;
    std::string t;
    if (indent.empty()) {
        t = text;
    } else {
        std::size_t p = 0;
        while (p < text.size()) {
            std::size_t e = text.find('\n', p);
            std::size_t lineEnd = (e == NPOS) ? text.size() : e;
            if (lineEnd > p) t += indent;
            t.append(text, p, lineEnd - p);
            if (e == NPOS) break;
            t += '\n';
            p = e + 1;
        }
    }
    return partialCache.emplace(key, compileTemplate(t)).first->second;
}

void renderSection(const Node& nd, std::string& out, int depth) {
    DNode* v = resolve(nd.s);
    switch (nd.sk) {
        case SK_NORMAL: {
            if (isEmpty(v)) return;
            if (v->kind == Kind::List) {
                std::size_t n = v->items.size();
                for (std::size_t i = 0; i < n; ++i) {
                    stk.push_back(Frame{v->items[i], true, false, i, n, nullptr});
                    render(nd.body, out, depth);
                    stk.pop_back();
                }
            } else {
                stk.push_back(Frame{v, false, false, 0, 0, nullptr});
                render(nd.body, out, depth);
                stk.pop_back();
            }
            return;
        }
        case SK_INV:
            if (isEmpty(v)) render(nd.body, out, depth);
            return;
        case SK_IF:
            if (!isEmpty(v))
                render(nd.body, out, depth);
            else if (nd.hasElse)
                render(nd.elseBody, out, depth);
            return;
        case SK_EACH: {
            if (v && v->kind == Kind::List && !v->items.empty()) {
                std::size_t n = v->items.size();
                for (std::size_t i = 0; i < n; ++i) {
                    stk.push_back(Frame{v->items[i], true, true, i, n, numNode(i)});
                    render(nd.body, out, depth);
                    stk.pop_back();
                }
            } else if (v && v->kind == Kind::Obj && !v->members.empty()) {
                std::size_t n = v->members.size();
                for (std::size_t j = 0; j < n; ++j) {
                    stk.push_back(Frame{v->members[j].second, true, true, j, n,
                                        strNode(v->members[j].first)});
                    render(nd.body, out, depth);
                    stk.pop_back();
                }
            } else if (nd.hasElse) {
                render(nd.elseBody, out, depth);
            }
            return;
        }
    }
}

void render(const std::vector<Node>& nodes, std::string& out, int depth) {
    for (const Node& nd : nodes) {
        switch (nd.type) {
            case Node::T::Text:
                out += nd.s;
                break;
            case Node::T::Var: {
                DNode* v = resolve(nd.s);
                std::string s;
                printVal(v, s);
                if (nd.escape)
                    appendEscaped(out, s);
                else
                    out += s;
                break;
            }
            case Node::T::Sec:
                renderSection(nd, out, depth);
                break;
            case Node::T::Partial: {
                if (partials.find(nd.s) == partials.end()) break;
                if (depth + 1 > MAX_PARTIAL_DEPTH) fail();
                render(partialTree(nd.s, nd.indent), out, depth + 1);
                break;
            }
        }
    }
}

}  // namespace

int main() {
    std::ios::sync_with_stdio(false);
    std::string input((std::istreambuf_iterator<char>(std::cin)),
                      std::istreambuf_iterator<char>());
    std::string out;
    try {
        rootNode = makeNode(Kind::Obj);
        trueNode = makeNode(Kind::Bool);
        trueNode->flag = true;
        falseNode = makeNode(Kind::Bool);
        falseNode->flag = false;

        enum class Sec { None, Data, Main, Part };
        Sec cur = Sec::None;
        std::string partName;
        std::string mainText;
        const std::size_t n = input.size();
        std::size_t pos = 0;
        while (pos < n) {
            std::size_t e = input.find('\n', pos);
            std::size_t lineEnd = (e == NPOS) ? n : e;
            std::string line = input.substr(pos, lineEnd - pos);
            pos = (e == NPOS) ? n : e + 1;

            if (line.compare(0, 4, "=== ") == 0) {
                std::string rest = line.substr(4);
                while (!rest.empty() && isWs(rest.back())) rest.pop_back();
                if (rest == "data") {
                    cur = Sec::Data;
                } else if (rest == "main") {
                    cur = Sec::Main;
                    mainText.clear();
                } else if (rest.compare(0, 5, "part ") == 0) {
                    partName = trimStr(rest.substr(5));
                    cur = Sec::Part;
                    partials[partName].clear();
                } else {
                    cur = Sec::None;
                }
                continue;
            }
            switch (cur) {
                case Sec::Data:
                    parseDataLine(line);
                    break;
                case Sec::Main:
                    mainText += line;
                    mainText += '\n';
                    break;
                case Sec::Part:
                    partials[partName] += line;
                    partials[partName] += '\n';
                    break;
                case Sec::None:
                    break;
            }
        }

        std::vector<Node> mainNodes = compileTemplate(mainText);
        stk.push_back(Frame{rootNode, false, false, 0, 0, nullptr});
        render(mainNodes, out, 0);
    } catch (const TemplateError&) {
        out = "ERROR\n";
    }
    std::fwrite(out.data(), 1, out.size(), stdout);
    return 0;
}
