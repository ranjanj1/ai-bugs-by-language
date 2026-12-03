// Version selection: parsing, ordering, ranges, and dependency solving.
#include <algorithm>
#include <array>
#include <cstddef>
#include <iostream>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace {

using std::string;
using std::vector;

constexpr size_t npos = string::npos;

// ---------- small string helpers ----------

bool isSpaceCh(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f';
}

string trimStr(const string& s) {
    size_t a = 0, b = s.size();
    while (a < b && isSpaceCh(s[a])) ++a;
    while (b > a && isSpaceCh(s[b - 1])) --b;
    return s.substr(a, b - a);
}

vector<string> splitWS(const string& s) {
    vector<string> out;
    size_t i = 0;
    while (true) {
        while (i < s.size() && isSpaceCh(s[i])) ++i;
        if (i >= s.size()) break;
        size_t st = i;
        while (i < s.size() && !isSpaceCh(s[i])) ++i;
        out.push_back(s.substr(st, i - st));
    }
    return out;
}

// Reads the next whitespace-delimited token starting at pos.
bool takeTok(const string& s, size_t& pos, string& tok) {
    while (pos < s.size() && isSpaceCh(s[pos])) ++pos;
    if (pos >= s.size()) return false;
    size_t st = pos;
    while (pos < s.size() && !isSpaceCh(s[pos])) ++pos;
    tok = s.substr(st, pos - st);
    return true;
}

bool isDigitsOnly(const string& s) {
    if (s.empty()) return false;
    for (char c : s)
        if (c < '0' || c > '9') return false;
    return true;
}

bool isAlnumAscii(char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

// Numeric version part: digits only, at most 30 digits, no leading zeros.
bool validNum(const string& s) {
    if (s.size() > 30 || !isDigitsOnly(s)) return false;
    return s.size() == 1 || s[0] != '0';
}

vector<string> splitDots(const string& s) {
    vector<string> out;
    size_t i = 0;
    while (true) {
        size_t j = s.find('.', i);
        out.push_back(s.substr(i, (j == npos ? s.size() : j) - i));
        if (j == npos) break;
        i = j + 1;
    }
    return out;
}

// Pre-release or build identifier list: dot-separated, letters/digits/'-'.
bool validIdent(const string& s, bool isPre) {
    for (const string& part : splitDots(s)) {
        if (part.empty()) return false;
        for (char c : part)
            if (!(isAlnumAscii(c) || c == '-')) return false;
        if (isPre && isDigitsOnly(part) && part.size() > 1 && part[0] == '0') return false;
    }
    return true;
}

// Decimal string increment (no leading zeros in input, output same form).
string incr(string s) {
    for (int i = (int)s.size() - 1; i >= 0; --i) {
        if (s[i] != '9') {
            s[i]++;
            return s;
        }
        s[i] = '0';
    }
    return "1" + s;
}

int sgn(int x) { return x < 0 ? -1 : (x > 0 ? 1 : 0); }

int cmpNum(const string& a, const string& b) {
    if (a.size() != b.size()) return a.size() < b.size() ? -1 : 1;
    return sgn(a.compare(b));
}

// ---------- versions ----------

struct Ver {
    string M = "0", m = "0", p = "0";
    vector<string> pre;
    bool hasPre = false;
    string text;  // original text, used for output
};

int cmpPre(const vector<string>& a, const vector<string>& b) {
    size_t n = std::min(a.size(), b.size());
    for (size_t i = 0; i < n; ++i) {
        bool da = isDigitsOnly(a[i]), db = isDigitsOnly(b[i]);
        int c;
        if (da && db) c = cmpNum(a[i], b[i]);
        else if (da) c = -1;
        else if (db) c = 1;
        else c = sgn(a[i].compare(b[i]));
        if (c) return c;
    }
    if (a.size() == b.size()) return 0;
    return a.size() < b.size() ? -1 : 1;
}

int cmpVer(const Ver& a, const Ver& b) {
    int c = cmpNum(a.M, b.M);
    if (c) return c;
    c = cmpNum(a.m, b.m);
    if (c) return c;
    c = cmpNum(a.p, b.p);
    if (c) return c;
    if (!a.hasPre && !b.hasPre) return 0;
    if (!a.hasPre) return 1;
    if (!b.hasPre) return -1;
    return cmpPre(a.pre, b.pre);
}

// ---------- partial versions ----------

struct Partial {
    int level = 0;                      // number of present numeric parts (before any wildcard)
    string num[3] = {"0", "0", "0"};    // missing parts are "0"
    bool hasPre = false;
    vector<string> pre;
};

// Parses a partial version (or a full one when full is true: no 'v', no wildcards, level 3).
bool parsePartial(const string& s, Partial& P, bool full) {
    size_t n = s.size(), i = 0;
    if (!full && i < n && s[i] == 'v') ++i;
    int level = 0;
    bool wild = false;
    for (int k = 0;; ++k) {
        size_t j = i;
        while (j < n && s[j] != '.' && s[j] != '-' && s[j] != '+') ++j;
        string tok = s.substr(i, j - i);
        if (tok.empty()) return false;
        if (tok == "x" || tok == "X" || tok == "*") {
            if (full) return false;
            wild = true;  // later parts count as missing
        } else if (!validNum(tok)) {
            return false;
        } else if (!wild) {
            P.num[k] = tok;
            level = k + 1;
        }
        i = j;
        if (i < n && s[i] == '.') {
            if (k == 2) return false;
            ++i;
            continue;
        }
        break;
    }
    P.level = level;
    P.hasPre = false;
    P.pre.clear();
    if (i < n && s[i] == '-') {
        if (level != 3) return false;
        size_t j = s.find('+', i);
        if (j == npos) j = n;
        string pr = s.substr(i + 1, j - i - 1);
        if (!validIdent(pr, true)) return false;
        P.hasPre = true;
        P.pre = splitDots(pr);
        i = j;
    }
    if (i < n && s[i] == '+') {
        if (level != 3) return false;
        string bd = s.substr(i + 1);
        if (!validIdent(bd, false)) return false;
        i = n;
    }
    return i == n && (!full || level == 3);
}

Ver fullOf(const Partial& P) {
    Ver v;
    v.M = P.num[0];
    v.m = P.num[1];
    v.p = P.num[2];
    v.hasPre = P.hasPre;
    v.pre = P.pre;
    return v;
}

Ver mk(const string& M, const string& m, const string& p, bool zpre) {
    Ver v;
    v.M = M;
    v.m = m;
    v.p = p;
    if (zpre) {
        v.hasPre = true;
        v.pre = {"0"};
    }
    return v;
}

// Exclusive end for a partial with 1 or 2 numbers: next minor (or next major).
Ver upperOf(const Partial& P) {
    if (P.level == 2) return mk(P.num[0], incr(P.num[1]), "0", true);
    return mk(incr(P.num[0]), "0", "0", true);
}

bool parseFullVer(const string& s, Ver& v) {
    Partial P;
    if (!parsePartial(s, P, true)) return false;
    v = fullOf(P);
    v.text = s;
    return true;
}

// ---------- ranges ----------

enum BK { GE, GT, LE, LT, EQ, NEVER };
struct Bound {
    BK k;
    Ver v;
};
// A condition: bounds that must all hold, plus the (major, minor, patch) of
// each partial that was written with a pre-release (for the pre-release rule).
struct Cond {
    vector<Bound> bounds;
    vector<std::array<string, 3>> keys;
};
using Alt = vector<Cond>;    // empty alternative = `*`
using Range = vector<Alt>;   // alternatives joined by ||

enum OP { OP_NONE, OP_EQ, OP_GE, OP_GT, OP_LE, OP_LT, OP_TILDE, OP_CARET };

void buildCond(OP op, const Partial& P, Cond& c) {
    if (P.hasPre) c.keys.push_back({P.num[0], P.num[1], P.num[2]});
    const int L = P.level;
    if (L == 0) {
        if (op == OP_GT || op == OP_LT) c.bounds.push_back({NEVER, Ver()});
        return;  // everything
    }
    const string& M = P.num[0];
    const string& m = P.num[1];
    Ver full = fullOf(P);
    switch (op) {
        case OP_NONE:
        case OP_EQ:
            if (L == 3) {
                c.bounds.push_back({EQ, full});
            } else {
                c.bounds.push_back({GE, full});
                c.bounds.push_back({LT, upperOf(P)});
            }
            break;
        case OP_GE:
            c.bounds.push_back({GE, full});
            break;
        case OP_GT:
            if (L == 3) c.bounds.push_back({GT, full});
            else if (L == 2) c.bounds.push_back({GE, mk(M, incr(m), "0", false)});
            else c.bounds.push_back({GE, mk(incr(M), "0", "0", false)});
            break;
        case OP_LT:
            if (L == 3) c.bounds.push_back({LT, full});
            else if (L == 2) c.bounds.push_back({LT, mk(M, m, "0", true)});
            else c.bounds.push_back({LT, mk(M, "0", "0", true)});
            break;
        case OP_LE:
            if (L == 3) c.bounds.push_back({LE, full});
            else c.bounds.push_back({LT, upperOf(P)});
            break;
        case OP_TILDE:
            c.bounds.push_back({GE, full});
            if (L >= 2) c.bounds.push_back({LT, mk(M, incr(m), "0", true)});
            else c.bounds.push_back({LT, mk(incr(M), "0", "0", true)});
            break;
        case OP_CARET: {
            c.bounds.push_back({GE, full});
            const string& p = P.num[2];
            Ver up;
            if (L == 1 || M != "0") up = mk(incr(M), "0", "0", true);
            else if (L == 2) up = mk("0", incr(m), "0", true);
            else if (m != "0") up = mk("0", incr(m), "0", true);
            else up = mk("0", "0", incr(p), true);
            c.bounds.push_back({LT, up});
            break;
        }
    }
}

void buildHyphen(const Partial& A, const Partial& B, Cond& c) {
    if (A.level > 0) {
        c.bounds.push_back({GE, fullOf(A)});
        if (A.hasPre) c.keys.push_back({A.num[0], A.num[1], A.num[2]});
    }
    if (B.level > 0) {
        if (B.level == 3) c.bounds.push_back({LE, fullOf(B)});
        else c.bounds.push_back({LT, upperOf(B)});
        if (B.hasPre) c.keys.push_back({B.num[0], B.num[1], B.num[2]});
    }
}

bool parseAlt(const string& s, Alt& alt) {
    vector<string> toks = splitWS(s);
    size_t i = 0, n = toks.size();
    while (i < n) {
        const string& tok = toks[i];
        OP op = OP_NONE;
        string rest;
        if (tok.compare(0, 2, "<=") == 0) { op = OP_LE; rest = tok.substr(2); }
        else if (tok.compare(0, 2, ">=") == 0) { op = OP_GE; rest = tok.substr(2); }
        else if (tok[0] == '<') { op = OP_LT; rest = tok.substr(1); }
        else if (tok[0] == '>') { op = OP_GT; rest = tok.substr(1); }
        else if (tok[0] == '=') { op = OP_EQ; rest = tok.substr(1); }
        else if (tok[0] == '~') { op = OP_TILDE; rest = tok.substr(1); }
        else if (tok[0] == '^') { op = OP_CARET; rest = tok.substr(1); }
        else rest = tok;
        ++i;
        if (rest.empty()) {  // operator, then optional spaces, then the version
            if (op == OP_NONE || i >= n) return false;
            rest = toks[i++];
        }
        Partial A;
        if (!parsePartial(rest, A, false)) return false;
        Cond c;
        if (op == OP_NONE && i < n && toks[i] == "-") {
            if (i + 1 >= n) return false;
            Partial B;
            if (!parsePartial(toks[i + 1], B, false)) return false;
            i += 2;
            buildHyphen(A, B, c);
        } else {
            buildCond(op, A, c);
        }
        alt.push_back(std::move(c));
    }
    return true;
}

bool parseRange(const string& s, Range& R) {
    size_t i = 0;
    while (true) {
        size_t j = s.find("||", i);
        Alt alt;
        if (!parseAlt(s.substr(i, (j == npos ? s.size() : j) - i), alt)) return false;
        R.push_back(std::move(alt));
        if (j == npos) return true;
        i = j + 2;
    }
}

bool boundOk(const Ver& v, const Bound& b) {
    if (b.k == NEVER) return false;
    int r = cmpVer(v, b.v);
    switch (b.k) {
        case GE: return r >= 0;
        case GT: return r > 0;
        case LE: return r <= 0;
        case LT: return r < 0;
        case EQ: return r == 0;
        default: return false;
    }
}

bool fitsAlt(const Ver& v, const Alt& alt) {
    for (const Cond& c : alt)
        for (const Bound& b : c.bounds)
            if (!boundOk(v, b)) return false;
    if (v.hasPre) {
        bool ok = false;
        for (const Cond& c : alt)
            for (const auto& k : c.keys)
                if (k[0] == v.M && k[1] == v.m && k[2] == v.p) ok = true;
        if (!ok) return false;
    }
    return true;
}

bool fits(const Ver& v, const Range& R) {
    for (const Alt& a : R)
        if (fitsAlt(v, a)) return true;
    return false;
}

// Dependency list "name range; name range; ..." (empty text means no dependencies).
bool parseDeps(const string& s, vector<std::pair<string, Range>>& out) {
    string t = trimStr(s);
    if (t.empty()) return true;
    size_t i = 0;
    while (true) {
        size_t j = t.find(';', i);
        string piece = trimStr(t.substr(i, (j == npos ? t.size() : j) - i));
        size_t p = 0;
        string name;
        if (!takeTok(piece, p, name)) return false;
        string rng = trimStr(piece.substr(p));
        if (rng.empty()) return false;
        Range R;
        if (!parseRange(rng, R)) return false;
        out.emplace_back(name, std::move(R));
        if (j == npos) return true;
        i = j + 1;
    }
}

// ---------- packages ----------

struct Dep {
    int pkg;
    Range r;
};
struct Entry {
    Ver ver;
    vector<Dep> deps;
};

vector<string> pkgNames;
std::map<string, int> pkgIdx;
vector<vector<Entry>> pkgs;

int getPkg(const string& name) {
    auto it = pkgIdx.find(name);
    if (it != pkgIdx.end()) return it->second;
    int id = (int)pkgNames.size();
    pkgNames.push_back(name);
    pkgs.emplace_back();
    pkgIdx[name] = id;
    return id;
}

// ---------- solving ----------

struct Solver {
    int N = 0;
    vector<vector<const Range*>> qcons;  // ranges from the question, per package
    vector<vector<int>> order;           // candidate entries, best first
    vector<int> asg;                     // chosen entry index, or -1

    vector<char> needed() const {
        vector<char> nd(N, 0);
        for (int p = 0; p < N; ++p) nd[p] = !qcons[p].empty();
        for (int q = 0; q < N; ++q)
            if (asg[q] >= 0)
                for (const Dep& d : pkgs[q][asg[q]].deps) nd[d.pkg] = 1;
        return nd;
    }

    // Can entry e of package p be chosen, given the question and the assigned packages?
    bool consistent(int p, int e) const {
        const Ver& v = pkgs[p][e].ver;
        for (const Range* r : qcons[p])
            if (!fits(v, *r)) return false;
        for (int q = 0; q < N; ++q) {
            if (q == p || asg[q] < 0) continue;
            for (const Dep& d : pkgs[q][asg[q]].deps)
                if (d.pkg == p && !fits(v, d.r)) return false;
        }
        for (const Dep& d : pkgs[p][e].deps) {
            if (d.pkg == p) {
                if (!fits(v, d.r)) return false;
            } else if (asg[d.pkg] >= 0 && !fits(pkgs[d.pkg][asg[d.pkg]].ver, d.r)) {
                return false;
            }
        }
        return true;
    }

    // Searches for a completion of the current assignment. On success asg holds it.
    bool dfs() {
        vector<char> nd = needed();
        int best = -1;
        vector<int> bestC;
        for (int p = 0; p < N; ++p) {
            if (!nd[p] || asg[p] >= 0) continue;
            vector<int> c;
            for (int e : order[p])
                if (consistent(p, e)) c.push_back(e);
            if (c.empty()) return false;
            if (best < 0 || c.size() < bestC.size()) {
                best = p;
                bestC = std::move(c);
            }
        }
        if (best < 0) return true;
        for (int e : bestC) {
            asg[best] = e;
            if (dfs()) return true;
        }
        asg[best] = -1;
        return false;
    }

    bool feasible() {
        vector<int> saved = asg;
        bool ok = dfs();
        asg = saved;
        return ok;
    }
};

string solveQuestion(const vector<std::pair<int, Range>>& q) {
    Solver S;
    S.N = (int)pkgs.size();
    S.qcons.assign(S.N, {});
    for (const auto& [p, r] : q) S.qcons[p].push_back(&r);
    S.order.assign(S.N, {});
    for (int p = 0; p < S.N; ++p) {
        vector<int>& o = S.order[p];
        for (int e = 0; e < (int)pkgs[p].size(); ++e) o.push_back(e);
        std::sort(o.begin(), o.end(), [&](int a, int b) {
            int c = cmpVer(pkgs[p][a].ver, pkgs[p][b].ver);
            if (c != 0) return c > 0;
            return a > b;  // added later first
        });
    }
    S.asg.assign(S.N, -1);
    if (!S.feasible()) return "NONE";
    while (true) {
        vector<char> nd = S.needed();
        int pick = -1;
        for (int p = 0; p < S.N; ++p)
            if (nd[p] && S.asg[p] < 0 && (pick < 0 || pkgNames[p] < pkgNames[pick])) pick = p;
        if (pick < 0) break;
        bool ok = false;
        for (int e : S.order[pick]) {
            if (!S.consistent(pick, e)) continue;
            S.asg[pick] = e;
            if (S.feasible()) {
                ok = true;
                break;
            }
            S.asg[pick] = -1;
        }
        if (!ok) return "NONE";
    }
    vector<int> ps;
    for (int p = 0; p < S.N; ++p)
        if (S.asg[p] >= 0) ps.push_back(p);
    std::sort(ps.begin(), ps.end(), [](int a, int b) { return pkgNames[a] < pkgNames[b]; });
    string out;
    for (size_t i = 0; i < ps.size(); ++i) {
        if (i) out += ", ";
        out += pkgNames[ps[i]] + " " + pkgs[ps[i]][S.asg[ps[i]]].ver.text;
    }
    return out;
}

// ---------- commands ----------

string joinTexts(const vector<Ver>& vs) {
    string out;
    for (size_t i = 0; i < vs.size(); ++i) {
        if (i) out += ' ';
        out += vs[i].text;
    }
    return out;
}

// Returns the output line, or nullopt for commands that print nothing.
std::optional<string> process(const string& line) {
    size_t pos = 0;
    string cmd;
    if (!takeTok(line, pos, cmd)) return std::nullopt;
    const string rest = trimStr(line.substr(pos));

    if (cmd == "ADD") {
        size_t p = 0;
        string name, ver;
        if (!takeTok(rest, p, name) || !takeTok(rest, p, ver)) return string("BAD");
        Entry e;
        if (!parseFullVer(ver, e.ver)) return string("BAD");
        vector<std::pair<string, Range>> dl;
        if (!parseDeps(rest.substr(p), dl)) return string("BAD");
        for (auto& d : dl) {
            int dp = getPkg(d.first);
            e.deps.push_back(Dep{dp, std::move(d.second)});
        }
        int id = getPkg(name);
        pkgs[id].push_back(std::move(e));
        return std::nullopt;
    }

    if (cmd == "CMP") {
        vector<string> t = splitWS(rest);
        if (t.size() != 2) return string("BAD");
        Ver a, b;
        if (!parseFullVer(t[0], a) || !parseFullVer(t[1], b)) return string("BAD");
        return std::to_string(cmpVer(a, b));
    }

    if (cmd == "SORT") {
        vector<Ver> vs;
        for (const string& t : splitWS(rest)) {
            Ver v;
            if (!parseFullVer(t, v)) return string("BAD");
            vs.push_back(v);
        }
        std::stable_sort(vs.begin(), vs.end(), [](const Ver& a, const Ver& b) { return cmpVer(a, b) < 0; });
        return joinTexts(vs);
    }

    if (cmd == "FIT") {
        size_t c = rest.find(':');
        if (c == npos) return string("BAD");
        Range R;
        if (!parseRange(trimStr(rest.substr(0, c)), R)) return string("BAD");
        vector<Ver> vs;
        for (const string& t : splitWS(rest.substr(c + 1))) {
            Ver v;
            if (!parseFullVer(t, v)) return string("BAD");
            vs.push_back(v);
        }
        vector<Ver> hit;
        for (const Ver& v : vs)
            if (fits(v, R)) hit.push_back(v);
        if (hit.empty()) return string("-");
        return joinTexts(hit);
    }

    if (cmd == "BEST") {
        size_t p = 0;
        string name;
        if (!takeTok(rest, p, name)) return string("BAD");
        Range R;
        if (!parseRange(trimStr(rest.substr(p)), R)) return string("BAD");
        auto it = pkgIdx.find(name);
        if (it == pkgIdx.end()) return string("-");
        const Entry* best = nullptr;
        for (const Entry& e : pkgs[it->second]) {
            if (!fits(e.ver, R)) continue;
            if (!best || cmpVer(e.ver, best->ver) >= 0) best = &e;
        }
        return best ? best->ver.text : string("-");
    }

    if (cmd == "SOLVE") {
        vector<std::pair<string, Range>> dl;
        if (!parseDeps(rest, dl)) return string("BAD");
        vector<std::pair<int, Range>> q;
        for (auto& d : dl) q.emplace_back(getPkg(d.first), std::move(d.second));
        return solveQuestion(q);
    }

    return string("BAD");
}

}  // namespace

int main() {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    string line, out;
    while (std::getline(std::cin, line)) {
        std::optional<string> r = process(line);
        if (r) {
            out += *r;
            out += '\n';
        }
    }
    std::cout << out;
    return 0;
}
