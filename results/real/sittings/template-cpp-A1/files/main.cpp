// Template filler: data section + partials + main template, Mustache-like syntax.
// Build: clang++ -std=c++23 -O2 -o main main.cpp
#include <cstdio>
#include <deque>
#include <iostream>
#include <iterator>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {

constexpr int kMaxPartialDepth = 200;
constexpr size_t kNpos = std::string::npos;

struct TemplateError {};

[[noreturn]] void fail() { throw TemplateError{}; }

bool isBlank(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

std::string trimmed(std::string_view s) {
    size_t a = 0, b = s.size();
    while (a < b && isBlank(s[a])) ++a;
    while (b > a && isBlank(s[b - 1])) --b;
    return std::string(s.substr(a, b - a));
}

// ============================================================================
// Data model
// ============================================================================

enum class Kind : unsigned char { Missing, Str, Num, Bool, List, Obj };

struct Node {
    Kind kind = Kind::Missing;
    std::string s;                                  // Str, Num (number as written)
    bool b = false;                                 // Bool
    std::vector<Node> items;                        // List
    std::vector<std::string> keys;                  // Obj: keys in order of first appearance
    std::vector<Node> vals;                         // Obj: values, parallel to keys
    std::unordered_map<std::string, size_t> index;  // Obj: key -> position
};

// A canonical whole number name: "0", or digits without leading zeros.
bool isCanonicalIndex(const std::string& n) {
    if (n.empty() || n.size() > 9) return false;
    for (char ch : n) {
        if (ch < '0' || ch > '9') return false;
    }
    return n == "0" || n[0] != '0';
}

// The child called `name` under `p`, created if missing. A new container becomes
// a list when its first name is "0", otherwise an object. nullptr if inconsistent.
Node* childSlot(Node* p, const std::string& name) {
    if (p->kind == Kind::Missing) p->kind = (name == "0") ? Kind::List : Kind::Obj;
    if (p->kind == Kind::List) {
        if (!isCanonicalIndex(name)) return nullptr;
        const size_t k = std::stoul(name);
        if (k >= p->items.size()) p->items.resize(k + 1);
        return &p->items[k];
    }
    if (p->kind == Kind::Obj) {
        const auto it = p->index.find(name);
        if (it != p->index.end()) return &p->vals[it->second];
        p->index.emplace(name, p->keys.size());
        p->keys.push_back(name);
        p->vals.emplace_back();
        return &p->vals.back();
    }
    return nullptr;
}

bool parseValue(std::string_view v, Node& out) {
    if (!v.empty() && v[0] == '"') {
        std::string s;
        for (size_t i = 1; i < v.size(); ++i) {
            const char ch = v[i];
            if (ch == '"') break;
            if (ch == '\\' && i + 1 < v.size()) {
                const char e = v[i + 1];
                if (e == 'n') { s += '\n'; ++i; continue; }
                if (e == '"' || e == '\\') { s += e; ++i; continue; }
            }
            s += ch;
        }
        out.kind = Kind::Str;
        out.s = std::move(s);
        return true;
    }
    while (!v.empty() && (v.back() == ' ' || v.back() == '\t' || v.back() == '\r')) v.remove_suffix(1);
    if (v == "true" || v == "false") {
        out.kind = Kind::Bool;
        out.b = (v == "true");
        return true;
    }
    if (v == "[]") { out.kind = Kind::List; return true; }
    if (v == "{}") { out.kind = Kind::Obj; return true; }
    if (v.empty()) return false;
    out.kind = Kind::Num;
    out.s = std::string(v);
    return true;
}

void addDataLine(Node& root, std::string_view line) {
    const size_t sp = line.find(' ');
    if (sp == kNpos || sp == 0) return;
    if (line.substr(sp, 3) != " = ") return;
    Node value;
    if (!parseValue(line.substr(sp + 3), value)) return;

    const std::string path(line.substr(0, sp));
    std::vector<std::string> comps;
    size_t st = 0;
    while (true) {
        const size_t d = path.find('.', st);
        comps.push_back(path.substr(st, d == kNpos ? kNpos : d - st));
        if (d == kNpos) break;
        st = d + 1;
    }
    for (const auto& c : comps) {
        if (c.empty()) return;
    }
    Node* cur = &root;
    for (size_t i = 0; i + 1 < comps.size(); ++i) {
        cur = childSlot(cur, comps[i]);
        if (cur == nullptr) return;
    }
    Node* target = childSlot(cur, comps.back());
    if (target == nullptr) return;
    *target = std::move(value);
}

// ============================================================================
// Template parsing
// ============================================================================

struct PathRef {
    int up = 0;         // number of leading "../"
    std::string path;   // rest: "." or "@name" or dotted names
};

PathRef makeRef(std::string name) {
    PathRef r;
    while (name.size() >= 3 && name.compare(0, 3, "../") == 0) {
        ++r.up;
        name.erase(0, 3);
    }
    r.path = std::move(name);
    return r;
}

enum class NT : unsigned char { Root, Text, Var, Sec, Partial };
enum class SK : unsigned char { Hash, Inv, Each, If };

struct TNode {
    NT t = NT::Text;
    SK sk = SK::Hash;
    bool escape = true;
    std::string text;     // Text: literal; Partial: name; Sec: closing name
    PathRef ref;          // Var, Sec
    std::string indent;   // Partial: indentation of a standalone tag
    std::vector<int> kids;
    std::vector<int> elseKids;
};

struct Tpl {
    std::vector<TNode> nodes;  // nodes[0] is the root
};

bool startsWithKeyword(const std::string& s, std::string_view kw) {
    return s.size() > kw.size() && std::string_view(s).substr(0, kw.size()) == kw &&
           isBlank(s[kw.size()]);
}

std::string restOf(const std::string& c) {
    return trimmed(std::string_view(c).substr(1));
}

Tpl parseTemplate(const std::string& src) {
    Tpl T;
    T.nodes.emplace_back();
    T.nodes[0].t = NT::Root;

    std::vector<std::pair<int, bool>> stack;  // (section node, currently in else part)
    stack.emplace_back(0, false);

    std::string od = "{{";
    std::string cd = "}}";
    const size_t n = src.size();
    size_t pos = 0;

    auto newNode = [&](NT t) {
        T.nodes.emplace_back();
        T.nodes.back().t = t;
        return static_cast<int>(T.nodes.size()) - 1;
    };
    auto addChild = [&](int idx) {
        const std::pair<int, bool> top = stack.back();
        if (top.second) T.nodes[top.first].elseKids.push_back(idx);
        else T.nodes[top.first].kids.push_back(idx);
    };
    auto addText = [&](size_t a, size_t b) {
        if (b > a) {
            const int i = newNode(NT::Text);
            T.nodes[i].text = src.substr(a, b - a);
            addChild(i);
        }
    };

    while (true) {
        const size_t op = src.find(od, pos);
        if (op == kNpos) break;

        const bool triple = od == "{{" && cd == "}}" && src.compare(op, 3, "{{{") == 0;
        size_t cstart = 0, cend = 0, after = 0;
        if (triple) {
            cstart = op + 3;
            cend = src.find("}}}", cstart);
            if (cend == kNpos) fail();
            after = cend + 3;
        } else {
            cstart = op + od.size();
            cend = src.find(cd, cstart);
            if (cend == kNpos) fail();
            after = cend + cd.size();
        }
        const std::string c = trimmed(std::string_view(src).substr(cstart, cend - cstart));
        if (c.empty()) fail();  // empty tag name

        char kind = 'V';
        if (triple) {
            kind = 'T';
        } else {
            switch (c[0]) {
                case '#': kind = 'H'; break;
                case '^': kind = 'I'; break;
                case '/': kind = 'C'; break;
                case '!': kind = 'M'; break;
                case '>': kind = 'P'; break;
                case '=': kind = 'D'; break;
                case '&': kind = 'U'; break;
                default: kind = (c == "else") ? 'E' : 'V'; break;
            }
        }

        const bool eligible = kind == 'H' || kind == 'I' || kind == 'C' || kind == 'M' ||
                              kind == 'P' || kind == 'D' || kind == 'E';
        size_t ls = op;
        while (ls > pos && (src[ls - 1] == ' ' || src[ls - 1] == '\t')) --ls;
        const bool atLineStart = (ls == 0) || src[ls - 1] == '\n';
        size_t le = after;
        while (le < n && (src[le] == ' ' || src[le] == '\t')) ++le;
        const bool atLineEnd = (le >= n) || src[le] == '\n';
        const bool standalone = eligible && atLineStart && atLineEnd;

        std::string indent;
        if (standalone) {
            addText(pos, ls);
            indent = src.substr(ls, op - ls);
            pos = (le < n) ? le + 1 : n;
        } else {
            addText(pos, op);
            pos = after;
        }

        switch (kind) {
            case 'T':
            case 'U':
            case 'V': {
                const std::string name = (kind == 'U') ? restOf(c) : c;
                if (name.empty()) fail();
                const int i = newNode(NT::Var);
                T.nodes[i].escape = (kind == 'V');
                T.nodes[i].ref = makeRef(name);
                addChild(i);
                break;
            }
            case 'H': {
                const std::string name = restOf(c);
                if (name.empty()) fail();
                SK sk = SK::Hash;
                std::string nm = name;
                std::string key = name;
                if (startsWithKeyword(name, "each")) {
                    sk = SK::Each;
                    nm = trimmed(std::string_view(name).substr(4));
                    key = "each";
                } else if (startsWithKeyword(name, "if")) {
                    sk = SK::If;
                    nm = trimmed(std::string_view(name).substr(2));
                    key = "if";
                }
                const int i = newNode(NT::Sec);
                T.nodes[i].sk = sk;
                T.nodes[i].ref = makeRef(nm);
                T.nodes[i].text = key;
                addChild(i);
                stack.emplace_back(i, false);
                break;
            }
            case 'I': {
                const std::string name = restOf(c);
                if (name.empty()) fail();
                const int i = newNode(NT::Sec);
                T.nodes[i].sk = SK::Inv;
                T.nodes[i].ref = makeRef(name);
                T.nodes[i].text = name;
                addChild(i);
                stack.emplace_back(i, false);
                break;
            }
            case 'C': {
                const std::string name = restOf(c);
                if (name.empty()) fail();
                if (stack.size() < 2) fail();
                if (T.nodes[stack.back().first].text != name) fail();
                stack.pop_back();
                break;
            }
            case 'E': {
                if (stack.size() < 2) fail();
                auto& top = stack.back();
                if (top.second) fail();  // second else
                const SK sk = T.nodes[top.first].sk;
                if (sk != SK::If && sk != SK::Each) fail();
                top.second = true;
                break;
            }
            case 'M':
                break;  // comment
            case 'P': {
                const std::string name = restOf(c);
                if (name.empty()) fail();
                const int i = newNode(NT::Partial);
                T.nodes[i].text = name;
                T.nodes[i].indent = standalone ? indent : std::string();
                addChild(i);
                break;
            }
            case 'D': {
                // c is "=<open> <close>="
                if (c.size() < 2 || c.back() != '=') fail();
                const std::string inner = trimmed(std::string_view(c).substr(1, c.size() - 2));
                std::vector<std::string> toks;
                std::string word;
                for (char ch : inner) {
                    if (isBlank(ch)) {
                        if (!word.empty()) {
                            toks.push_back(word);
                            word.clear();
                        }
                    } else {
                        word += ch;
                    }
                }
                if (!word.empty()) toks.push_back(word);
                if (toks.size() != 2) fail();
                for (const auto& t : toks) {
                    if (t.size() > 3 || t.find('=') != kNpos) fail();
                }
                od = toks[0];
                cd = toks[1];
                break;
            }
            default:
                break;
        }
    }

    addText(pos, n);
    if (stack.size() != 1) fail();  // unclosed section
    return T;
}

// Indents every line of `s` that has characters in it.
std::string applyIndent(const std::string& s, const std::string& ind) {
    std::string r;
    r.reserve(s.size() + ind.size() * 4);
    bool lineStart = true;
    for (char ch : s) {
        if (lineStart && ch != '\n') r += ind;
        r += ch;
        lineStart = (ch == '\n');
    }
    return r;
}

// ============================================================================
// Rendering
// ============================================================================

// A value during rendering: either a data node or a synthetic scalar
// (@index, @key) whose text lives in a frame.
struct Val {
    Kind k = Kind::Missing;
    const Node* n = nullptr;   // node for List / Obj / scalars from data
    std::string_view text;     // Str / Num text
    bool b = false;            // Bool
};

Val fromNode(const Node* n) {
    Val v;
    if (n == nullptr) return v;
    v.k = n->kind;
    v.n = n;
    v.text = n->s;
    v.b = n->b;
    return v;
}

bool isZeroNumber(std::string_view t) {
    size_t i = 0;
    if (i < t.size() && (t[i] == '-' || t[i] == '+')) ++i;
    for (; i < t.size(); ++i) {
        if (t[i] != '0') return false;
    }
    return true;
}

bool isEmpty(const Val& v) {
    switch (v.k) {
        case Kind::Missing: return true;
        case Kind::Bool: return !v.b;
        case Kind::Str: return v.text.empty();
        case Kind::Num: return isZeroNumber(v.text);
        case Kind::List: return v.n->items.empty();
        case Kind::Obj: return false;
    }
    return true;
}

void printVal(const Val& v, std::string& o) {
    switch (v.k) {
        case Kind::Missing:
            break;
        case Kind::Str:
        case Kind::Num:
            o.append(v.text.data(), v.text.size());
            break;
        case Kind::Bool:
            o += v.b ? "true" : "false";
            break;
        case Kind::List: {
            bool first = true;
            for (const Node& e : v.n->items) {
                if (!first) o += ',';
                first = false;
                printVal(fromNode(&e), o);
            }
            break;
        }
        case Kind::Obj:
            o += "[object]";
            break;
    }
}

void appendEscaped(const std::string& s, std::string& o) {
    for (char ch : s) {
        switch (ch) {
            case '&': o += "&amp;"; break;
            case '<': o += "&lt;"; break;
            case '>': o += "&gt;"; break;
            case '"': o += "&quot;"; break;
            case '\'': o += "&#39;"; break;
            default: o += ch; break;
        }
    }
}

// One context on the stack.
struct Frame {
    Val val;
    bool listTurn = false;  // turn of a list section or of each over a list
    bool eachTurn = false;  // turn of each (over a list or an object)
    bool first = false;
    bool last = false;
    std::string key;        // list turns: index as text; each over object: member name
};

class Engine {
public:
    Node root;
    std::map<std::string, std::string> partials;
    std::string out;

    Engine() { root.kind = Kind::Obj; }

    void run(const Tpl& mainTpl) {
        Frame rootFrame;
        rootFrame.val = fromNode(&root);
        ctx.push_back(std::move(rootFrame));
        renderNodes(mainTpl, mainTpl.nodes[0].kids, 0);
    }

private:
    std::deque<Frame> ctx;
    std::unordered_map<std::string, std::unique_ptr<Tpl>> cache;

    const Frame& frameAt(long i) const { return ctx[static_cast<size_t>(i)]; }

    Val lookup(const PathRef& r) const;
    void pushListTurn(const Node* list, size_t i, bool each);
    void renderNodes(const Tpl& t, const std::vector<int>& ids, int depth);
    void renderNode(const Tpl& t, const TNode& nd, int depth);
    void renderSection(const Tpl& t, const TNode& nd, int depth);
    void renderPartial(const TNode& nd, int depth);
};

Val Engine::lookup(const PathRef& r) const {
    const long top = static_cast<long>(ctx.size()) - 1;
    const long base = top - r.up;
    if (base < 0) return Val{};

    const std::string& p = r.path;
    if (p == ".") return frameAt(base).val;

    if (!p.empty() && p[0] == '@') {
        const std::string_view nm = std::string_view(p).substr(1);
        Val v;
        if (nm == "index" || nm == "first" || nm == "last") {
            for (long i = base; i >= 0; --i) {
                const Frame& f = frameAt(i);
                if (!f.listTurn) continue;
                if (nm == "index") {
                    v.k = Kind::Num;
                    v.text = f.key;
                } else {
                    v.k = Kind::Bool;
                    v.b = (nm == "first") ? f.first : f.last;
                }
                return v;
            }
            return Val{};
        }
        if (nm == "key") {
            for (long i = base; i >= 0; --i) {
                const Frame& f = frameAt(i);
                if (!f.eachTurn) continue;
                v.k = Kind::Str;
                v.text = f.key;
                return v;
            }
        }
        return Val{};
    }

    // Plain dotted name: the first name is searched in objects from the
    // current context outwards; the rest is followed inside that object.
    const size_t dot = p.find('.');
    const std::string head = p.substr(0, dot);
    const Node* cur = nullptr;
    for (long i = base; i >= 0 && cur == nullptr; --i) {
        const Val& cv = frameAt(i).val;
        if (cv.k != Kind::Obj) continue;
        const auto it = cv.n->index.find(head);
        if (it != cv.n->index.end()) cur = &cv.n->vals[it->second];
    }
    if (cur == nullptr) return Val{};

    size_t pos = dot;
    while (pos != kNpos) {
        const size_t nxt = p.find('.', pos + 1);
        const std::string comp = p.substr(pos + 1, nxt == kNpos ? kNpos : nxt - pos - 1);
        if (cur->kind != Kind::Obj) return Val{};
        const auto it = cur->index.find(comp);
        if (it == cur->index.end()) return Val{};
        cur = &cur->vals[it->second];
        pos = nxt;
    }
    return fromNode(cur);
}

void Engine::pushListTurn(const Node* list, size_t i, bool each) {
    Frame f;
    f.val = fromNode(&list->items[i]);
    f.listTurn = true;
    f.eachTurn = each;
    f.first = (i == 0);
    f.last = (i + 1 == list->items.size());
    f.key = std::to_string(i);
    ctx.push_back(std::move(f));
}

void Engine::renderNodes(const Tpl& t, const std::vector<int>& ids, int depth) {
    for (int id : ids) renderNode(t, t.nodes[static_cast<size_t>(id)], depth);
}

void Engine::renderNode(const Tpl& t, const TNode& nd, int depth) {
    switch (nd.t) {
        case NT::Text:
            out += nd.text;
            break;
        case NT::Var: {
            const Val v = lookup(nd.ref);
            if (nd.escape) {
                std::string tmp;
                printVal(v, tmp);
                appendEscaped(tmp, out);
            } else {
                printVal(v, out);
            }
            break;
        }
        case NT::Sec:
            renderSection(t, nd, depth);
            break;
        case NT::Partial:
            renderPartial(nd, depth);
            break;
        case NT::Root:
            break;
    }
}

void Engine::renderSection(const Tpl& t, const TNode& nd, int depth) {
    const Val v = lookup(nd.ref);
    switch (nd.sk) {
        case SK::Hash: {
            if (isEmpty(v)) return;
            if (v.k == Kind::List) {
                const Node* list = v.n;
                for (size_t i = 0; i < list->items.size(); ++i) {
                    pushListTurn(list, i, false);
                    renderNodes(t, nd.kids, depth);
                    ctx.pop_back();
                }
            } else {
                Frame f;
                f.val = v;
                ctx.push_back(std::move(f));
                renderNodes(t, nd.kids, depth);
                ctx.pop_back();
            }
            return;
        }
        case SK::Inv:
            if (isEmpty(v)) renderNodes(t, nd.kids, depth);
            return;
        case SK::Each: {
            if (v.k == Kind::List && !v.n->items.empty()) {
                for (size_t i = 0; i < v.n->items.size(); ++i) {
                    pushListTurn(v.n, i, true);
                    renderNodes(t, nd.kids, depth);
                    ctx.pop_back();
                }
                return;
            }
            if (v.k == Kind::Obj && !v.n->keys.empty()) {
                for (size_t j = 0; j < v.n->keys.size(); ++j) {
                    Frame f;
                    f.val = fromNode(&v.n->vals[j]);
                    f.eachTurn = true;
                    f.key = v.n->keys[j];
                    ctx.push_back(std::move(f));
                    renderNodes(t, nd.kids, depth);
                    ctx.pop_back();
                }
                return;
            }
            renderNodes(t, nd.elseKids, depth);
            return;
        }
        case SK::If:
            if (!isEmpty(v)) renderNodes(t, nd.kids, depth);
            else renderNodes(t, nd.elseKids, depth);
            return;
    }
}

void Engine::renderPartial(const TNode& nd, int depth) {
    const auto it = partials.find(nd.text);
    if (it == partials.end()) return;  // missing partial is empty
    if (depth + 1 > kMaxPartialDepth) fail();

    const std::string key = nd.text + '\x01' + nd.indent;
    auto found = cache.find(key);
    if (found == cache.end()) {
        const std::string body = nd.indent.empty() ? it->second : applyIndent(it->second, nd.indent);
        found = cache.emplace(key, std::make_unique<Tpl>(parseTemplate(body))).first;
    }
    const Tpl& sub = *found->second;
    renderNodes(sub, sub.nodes[0].kids, depth + 1);
}

}  // namespace

int main() {
    const std::string input((std::istreambuf_iterator<char>(std::cin)), std::istreambuf_iterator<char>());

    Engine eng;
    enum class Sec { None, Data, Main, Part };
    Sec cur = Sec::None;
    std::string curPart;
    std::string mainText;

    const std::string_view all(input);
    size_t start = 0;
    while (start < all.size()) {
        const size_t e = all.find('\n', start);
        const bool isLast = (e == kNpos);
        const std::string_view line = isLast ? all.substr(start) : all.substr(start, e - start);
        start = isLast ? all.size() : e + 1;

        if (line.substr(0, 4) == "=== ") {
            const std::string h = trimmed(line.substr(4));
            if (h == "data") {
                cur = Sec::Data;
            } else if (h == "main") {
                cur = Sec::Main;
                mainText.clear();
            } else if (h.compare(0, 5, "part ") == 0) {
                cur = Sec::Part;
                curPart = trimmed(std::string_view(h).substr(5));
                eng.partials[curPart].clear();
            } else {
                cur = Sec::None;
            }
            continue;
        }

        switch (cur) {
            case Sec::Data:
                addDataLine(eng.root, line);
                break;
            case Sec::Main:
                mainText.append(line.data(), line.size());
                mainText += '\n';
                break;
            case Sec::Part: {
                std::string& body = eng.partials[curPart];
                body.append(line.data(), line.size());
                body += '\n';
                break;
            }
            case Sec::None:
                break;
        }
    }

    try {
        const Tpl mainTpl = parseTemplate(mainText);
        eng.run(mainTpl);
        std::fwrite(eng.out.data(), 1, eng.out.size(), stdout);
    } catch (const TemplateError&) {
        std::fputs("ERROR\n", stdout);
    }
    return 0;
}
