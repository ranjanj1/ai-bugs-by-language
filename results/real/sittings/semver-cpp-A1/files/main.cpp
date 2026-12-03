// Choose versions of software packages.
// Standard C++ only. Build: clang++ -std=c++23 -O2 -o main main.cpp

#include <algorithm>
#include <iostream>
#include <map>
#include <string>
#include <utility>
#include <vector>

using namespace std;

namespace {

// ---------------------------------------------------------------- text helpers

bool isSpace(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f';
}

string trim(const string& s) {
    size_t b = 0, e = s.size();
    while (b < e && isSpace(s[b])) ++b;
    while (e > b && isSpace(s[e - 1])) --e;
    return s.substr(b, e - b);
}

vector<string> tokenize(const string& s) {
    vector<string> out;
    size_t i = 0;
    while (i < s.size()) {
        if (isSpace(s[i])) {
            ++i;
            continue;
        }
        size_t j = i;
        while (j < s.size() && !isSpace(s[j])) ++j;
        out.push_back(s.substr(i, j - i));
        i = j;
    }
    return out;
}

// First whitespace-separated token of s; rest is the trimmed remainder.
void splitFirst(const string& s, string& first, string& rest) {
    string t = trim(s);
    size_t j = 0;
    while (j < t.size() && !isSpace(t[j])) ++j;
    first = t.substr(0, j);
    rest = trim(t.substr(j));
}

vector<string> splitChar(const string& s, char c) {
    vector<string> out;
    size_t st = 0;
    for (;;) {
        size_t p = s.find(c, st);
        if (p == string::npos) {
            out.push_back(s.substr(st));
            break;
        }
        out.push_back(s.substr(st, p - st));
        st = p + 1;
    }
    return out;
}

bool isDigitsOnly(const string& s) {
    if (s.empty()) return false;
    for (char c : s)
        if (c < '0' || c > '9') return false;
    return true;
}

bool isIdChar(char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
           (c >= 'A' && c <= 'Z') || c == '-';
}

// Dot-separated identifiers. strictNumbers: digit-only parts have no leading zero.
bool validIdents(const string& s, bool strictNumbers) {
    for (const string& part : splitChar(s, '.')) {
        if (part.empty()) return false;
        for (char c : part)
            if (!isIdChar(c)) return false;
        if (strictNumbers && isDigitsOnly(part) && part.size() > 1 && part[0] == '0')
            return false;
    }
    return true;
}

// ---------------------------------------------------------------- versions

// Numbers are kept as canonical decimal strings (no leading zeros, "0" allowed),
// so arbitrary length up to 30 digits works without big-integer arithmetic.
struct Ver {
    string n[3];
    vector<string> pre;  // empty = no pre-release
};

bool isNumStr(const string& s) {
    if (!isDigitsOnly(s) || s.size() > 30) return false;
    return s.size() == 1 || s[0] != '0';
}

string incNum(const string& s) {
    string r = s;
    int i = (int)r.size() - 1;
    while (i >= 0 && r[i] == '9') {
        r[i] = '0';
        --i;
    }
    if (i < 0)
        r.insert(r.begin(), '1');
    else
        ++r[i];
    return r;
}

int cmpNum(const string& a, const string& b) {
    if (a.size() != b.size()) return a.size() < b.size() ? -1 : 1;
    int c = a.compare(b);
    return c < 0 ? -1 : (c > 0 ? 1 : 0);
}

int cmpPre(const vector<string>& a, const vector<string>& b) {
    if (a.empty() || b.empty()) {
        if (a.empty() && b.empty()) return 0;
        return a.empty() ? 1 : -1;  // no pre-release is higher
    }
    size_t k = min(a.size(), b.size());
    for (size_t i = 0; i < k; ++i) {
        const string& x = a[i];
        const string& y = b[i];
        if (x == y) continue;
        bool dx = isDigitsOnly(x), dy = isDigitsOnly(y);
        if (dx && dy) return cmpNum(x, y);
        if (dx) return -1;  // numeric parts are lower than other parts
        if (dy) return 1;
        return x < y ? -1 : 1;
    }
    if (a.size() == b.size()) return 0;
    return a.size() < b.size() ? -1 : 1;
}

int cmpVer(const Ver& a, const Ver& b) {
    for (int i = 0; i < 3; ++i) {
        int c = cmpNum(a.n[i], b.n[i]);
        if (c != 0) return c;
    }
    return cmpPre(a.pre, b.pre);
}

// ---------------------------------------------------------------- partial versions

struct Partial {
    int np = 0;          // number of dot-separated parts
    int d = 0;           // leading numeric parts (stops at first wildcard / missing)
    bool anyWild = false;
    bool hasV = false;
    bool hasPre = false;
    string n[3];        // valid for indices < d
    vector<string> pre;  // valid when hasPre (only with d == 3)
};

// Parses [v]core[-pre][+build]. Accepts missing parts and x/X/* wildcards.
bool parsePartial(string s, Partial& P) {
    P = Partial();
    if (!s.empty() && s[0] == 'v') {
        P.hasV = true;
        s = s.substr(1);
    }
    bool hasBuild = false;
    size_t plus = s.find('+');
    if (plus != string::npos) {
        hasBuild = true;
        if (!validIdents(s.substr(plus + 1), false)) return false;
        s = s.substr(0, plus);
    }
    bool hasPre = false;
    string preStr;
    size_t dash = s.find('-');
    if (dash != string::npos) {
        hasPre = true;
        preStr = s.substr(dash + 1);
        if (!validIdents(preStr, true)) return false;
        s = s.substr(0, dash);
    }
    if (s.empty()) return false;
    vector<string> parts = splitChar(s, '.');
    if (parts.size() > 3) return false;
    P.np = (int)parts.size();
    P.d = P.np;
    bool numeric = true;
    for (int i = 0; i < P.np; ++i) {
        const string& t = parts[i];
        if (t == "x" || t == "X" || t == "*") {
            P.anyWild = true;
            if (numeric) {
                numeric = false;
                P.d = i;
            }
        } else {
            if (!isNumStr(t)) return false;
            if (numeric) P.n[i] = t;
        }
    }
    if ((hasPre || hasBuild) && P.d != 3) return false;
    if (hasPre) {
        P.hasPre = true;
        P.pre = splitChar(preStr, '.');
    }
    return true;
}

// A full version: exactly three numeric parts, no v prefix. Build is ignored.
bool parseVersion(const string& s, Ver& v) {
    Partial P;
    if (!parsePartial(s, P) || P.hasV || P.d != 3) return false;
    for (int i = 0; i < 3; ++i) v.n[i] = P.n[i];
    v.pre = P.pre;
    return true;
}

Ver mkV(const string& a, const string& b, const string& c, const vector<string>& pre) {
    Ver v;
    v.n[0] = a;
    v.n[1] = b;
    v.n[2] = c;
    v.pre = pre;
    return v;
}

// Missing parts are 0; pre-release only when all three numbers are written.
Ver fullOf(const Partial& P) {
    Ver v;
    for (int i = 0; i < 3; ++i) v.n[i] = i < P.d ? P.n[i] : string("0");
    if (P.d == 3) v.pre = P.pre;
    return v;
}

// For d = 1 or 2: the first version after every version with this prefix.
Ver nextVer(const Partial& P) {
    if (P.d == 1) return mkV(incNum(P.n[0]), "0", "0", {});
    return mkV(P.n[0], incNum(P.n[1]), "0", {});
}

Ver withPre0(Ver v) {
    v.pre = {"0"};
    return v;
}

// ---------------------------------------------------------------- ranges

enum class Op { Eq, Lt, Le, Gt, Ge };

struct Prim {
    Op op;
    Ver v;
};

struct Alt {
    bool never = false;
    vector<Prim> prims;   // conjunction
    vector<Ver> anchors;  // written versions that have a pre-release
};

struct Range {
    vector<Alt> alts;  // disjunction
};

void add(Alt& A, Op op, Ver v) { A.prims.push_back(Prim{op, std::move(v)}); }

void addCond(Alt& A, const string& op, const Partial& P) {
    if (P.d == 3 && P.hasPre) A.anchors.push_back(fullOf(P));
    if (P.d == 0) {
        // missing major: '>' and '<' hold for nothing, everything else for everything
        if (op == ">" || op == "<") A.never = true;
        return;
    }
    const int d = P.d;
    const Ver full = fullOf(P);
    if (op.empty() || op == "=") {
        if (d == 3) {
            add(A, Op::Eq, full);
        } else {
            add(A, Op::Ge, full);
            add(A, Op::Lt, withPre0(nextVer(P)));
        }
    } else if (op == "<") {
        if (d == 3) add(A, Op::Lt, full);
        else add(A, Op::Lt, withPre0(full));
    } else if (op == "<=") {
        if (d == 3) add(A, Op::Le, full);
        else add(A, Op::Lt, withPre0(nextVer(P)));
    } else if (op == ">") {
        if (d == 3) add(A, Op::Gt, full);
        else add(A, Op::Ge, nextVer(P));
    } else if (op == ">=") {
        add(A, Op::Ge, full);
    } else if (op == "~") {
        add(A, Op::Ge, full);
        if (d == 3) add(A, Op::Lt, mkV(P.n[0], incNum(P.n[1]), "0", {"0"}));
        else add(A, Op::Lt, withPre0(nextVer(P)));
    } else if (op == "^") {
        add(A, Op::Ge, full);
        Ver u;
        if (d == 3) {
            if (P.n[0] != "0") u = mkV(incNum(P.n[0]), "0", "0", {"0"});
            else if (P.n[1] != "0") u = mkV("0", incNum(P.n[1]), "0", {"0"});
            else u = mkV("0", "0", incNum(P.n[2]), {"0"});
        } else if (d == 1 || P.n[0] != "0") {
            u = mkV(incNum(P.n[0]), "0", "0", {"0"});
        } else {
            u = mkV("0", incNum(P.n[1]), "0", {"0"});
        }
        add(A, Op::Lt, u);
    }
}

// a - b
void addHyphen(Alt& A, const Partial& a, const Partial& b) {
    if (a.d >= 1) add(A, Op::Ge, fullOf(a));
    if (a.d == 3 && a.hasPre) A.anchors.push_back(fullOf(a));
    if (b.d == 3) {
        add(A, Op::Le, fullOf(b));
        if (b.hasPre) A.anchors.push_back(fullOf(b));
    } else if (b.d >= 1) {
        add(A, Op::Lt, withPre0(nextVer(b)));
    }
}

bool isOpChar(char c) { return c == '<' || c == '>' || c == '=' || c == '~' || c == '^'; }

bool parseAlt(const vector<string>& t, Alt& A) {
    size_t i = 0;
    while (i < t.size()) {
        string tok = t[i++];
        if (tok == "-") return false;
        size_t k = 0;
        while (k < tok.size() && isOpChar(tok[k])) ++k;
        string op = tok.substr(0, k);
        string rest = tok.substr(k);
        if (op != "" && op != "=" && op != "<" && op != "<=" && op != ">" && op != ">=" &&
            op != "~" && op != "^")
            return false;
        if (rest.empty()) {
            if (i >= t.size()) return false;
            rest = t[i++];
        }
        Partial P;
        if (!parsePartial(rest, P)) return false;
        if (op.empty() && i < t.size() && t[i] == "-") {
            ++i;
            if (i >= t.size()) return false;
            Partial Q;
            if (!parsePartial(t[i++], Q)) return false;
            addHyphen(A, P, Q);
        } else {
            addCond(A, op, P);
        }
    }
    return true;
}

bool parseRange(const string& s, Range& R) {
    R.alts.clear();
    size_t st = 0;
    for (;;) {
        size_t p = s.find("||", st);
        string piece = s.substr(st, p == string::npos ? string::npos : p - st);
        Alt A;
        if (!parseAlt(tokenize(piece), A)) return false;
        R.alts.push_back(std::move(A));
        if (p == string::npos) break;
        st = p + 2;
    }
    return true;
}

bool satisfies(const Ver& v, const Prim& p) {
    int c = cmpVer(v, p.v);
    switch (p.op) {
        case Op::Eq: return c == 0;
        case Op::Lt: return c < 0;
        case Op::Le: return c <= 0;
        case Op::Gt: return c > 0;
        case Op::Ge: return c >= 0;
    }
    return false;
}

bool fits(const Ver& v, const Range& r) {
    for (const Alt& A : r.alts) {
        if (A.never) continue;
        bool ok = true;
        for (const Prim& p : A.prims)
            if (!satisfies(v, p)) {
                ok = false;
                break;
            }
        if (!ok) continue;
        if (v.pre.empty()) return true;
        for (const Ver& an : A.anchors)
            if (an.n[0] == v.n[0] && an.n[1] == v.n[1] && an.n[2] == v.n[2]) return true;
    }
    return false;
}

// ---------------------------------------------------------------- package store

struct Entry {
    string text;  // version as written
    Ver ver;
    vector<pair<int, Range>> deps;  // (package id, range)
};

struct Pkg {
    string name;
    vector<int> entries;  // indices into g_entries, in addition order
};

vector<Entry> g_entries;
vector<Pkg> g_pkgs;
map<string, int> g_pkgId;

int findPkg(const string& name) {
    auto it = g_pkgId.find(name);
    return it == g_pkgId.end() ? -1 : it->second;
}

int getPkg(const string& name) {
    int id = findPkg(name);
    if (id >= 0) return id;
    g_pkgs.push_back(Pkg{name, {}});
    id = (int)g_pkgs.size() - 1;
    g_pkgId[name] = id;
    return id;
}

// ---------------------------------------------------------------- SOLVE

// Depth-first search. Packages are decided smallest-name first among the needed
// ones; versions are tried best first. The first complete assignment found is
// exactly the greedy result described in the task, because a subtree is only
// abandoned when it contains no solution.
struct Solver {
    int P = 0;
    vector<vector<int>> sorted;         // per package: entries, best first
    vector<vector<const Range*>> qreq;  // ranges asked by the question
    vector<char> qneed;                 // needed by the question
    vector<int> byName;                 // package ids sorted by name
    vector<int> chosen;                 // entry index per package, -1 = undecided

    bool dfs() {
        vector<char> need(qneed);
        vector<vector<const Range*>> reqs(qreq);
        for (int p = 0; p < P; ++p) {
            if (chosen[p] < 0) continue;
            for (auto& dep : g_entries[chosen[p]].deps) {
                need[dep.first] = 1;
                reqs[dep.first].push_back(&dep.second);
            }
        }
        vector<vector<int>> cand(P);
        int pick = -1;
        for (int p : byName) {
            if (!need[p] || chosen[p] >= 0) continue;
            for (int e : sorted[p]) {
                const Entry& E = g_entries[e];
                bool ok = true;
                for (const Range* r : reqs[p])
                    if (!fits(E.ver, *r)) {
                        ok = false;
                        break;
                    }
                if (ok) {
                    for (const auto& dep : E.deps) {
                        int q = dep.first;
                        if (q == p) {
                            if (!fits(E.ver, dep.second)) {
                                ok = false;
                                break;
                            }
                        } else if (chosen[q] >= 0) {
                            if (!fits(g_entries[chosen[q]].ver, dep.second)) {
                                ok = false;
                                break;
                            }
                        }
                    }
                }
                if (ok) cand[p].push_back(e);
            }
            if (cand[p].empty()) return false;  // forward check
            if (pick < 0) pick = p;             // smallest name
        }
        if (pick < 0) return true;  // every needed package is decided
        for (int e : cand[pick]) {
            chosen[pick] = e;
            if (dfs()) return true;
        }
        chosen[pick] = -1;
        return false;
    }
};

void runSolve(const string& rest, string& out) {
    if (trim(rest).empty()) {
        out += "\n";
        return;
    }
    vector<pair<string, Range>> qs;
    for (const string& seg : splitChar(rest, ';')) {
        string t = trim(seg);
        if (t.empty()) {
            out += "BAD\n";
            return;
        }
        string name, rng;
        splitFirst(t, name, rng);
        Range R;
        if (name.empty() || !parseRange(rng, R)) {
            out += "BAD\n";
            return;
        }
        qs.push_back({name, std::move(R)});
    }

    vector<int> qPkg;
    for (const auto& q : qs) qPkg.push_back(getPkg(q.first));

    Solver S;
    S.P = (int)g_pkgs.size();
    const int P = S.P;
    S.sorted.assign(P, {});
    for (int p = 0; p < P; ++p) {
        vector<int> es = g_pkgs[p].entries;
        sort(es.begin(), es.end(), [](int a, int b) {
            int c = cmpVer(g_entries[a].ver, g_entries[b].ver);
            if (c != 0) return c > 0;
            return a > b;  // same version: the one added last first
        });
        S.sorted[p] = es;
    }
    S.qreq.assign(P, {});
    S.qneed.assign(P, 0);
    for (size_t i = 0; i < qs.size(); ++i) {
        S.qreq[qPkg[i]].push_back(&qs[i].second);
        S.qneed[qPkg[i]] = 1;
    }
    S.byName.clear();
    for (int p = 0; p < P; ++p) S.byName.push_back(p);
    sort(S.byName.begin(), S.byName.end(),
         [](int a, int b) { return g_pkgs[a].name < g_pkgs[b].name; });
    S.chosen.assign(P, -1);

    if (S.dfs()) {
        bool first = true;
        for (int p : S.byName) {
            if (S.chosen[p] < 0) continue;
            if (!first) out += ", ";
            first = false;
            out += g_pkgs[p].name + " " + g_entries[S.chosen[p]].text;
        }
        out += "\n";
    } else {
        out += "NONE\n";
    }
}

// ---------------------------------------------------------------- commands

void cmdAdd(const string& rest, string& out) {
    string name, r1, verS, deps;
    splitFirst(rest, name, r1);
    splitFirst(r1, verS, deps);
    Ver v;
    bool ok = !name.empty() && !verS.empty() && parseVersion(verS, v);
    vector<pair<string, Range>> dl;
    if (ok && !deps.empty()) {
        for (const string& seg : splitChar(deps, ';')) {
            string t = trim(seg);
            if (t.empty()) {
                ok = false;
                break;
            }
            string dn, dr;
            splitFirst(t, dn, dr);
            Range R;
            if (dn.empty() || !parseRange(dr, R)) {
                ok = false;
                break;
            }
            dl.push_back({dn, std::move(R)});
        }
    }
    if (!ok) {
        out += "BAD\n";
        return;
    }
    Entry e;
    e.text = verS;
    e.ver = std::move(v);
    for (auto& d : dl) e.deps.push_back({getPkg(d.first), std::move(d.second)});
    int id = getPkg(name);
    g_entries.push_back(std::move(e));
    g_pkgs[id].entries.push_back((int)g_entries.size() - 1);
}

void cmdCmp(const string& rest, string& out) {
    vector<string> t = tokenize(rest);
    Ver a, b;
    if (t.size() != 2 || !parseVersion(t[0], a) || !parseVersion(t[1], b)) {
        out += "BAD\n";
        return;
    }
    int c = cmpVer(a, b);
    out += c < 0 ? "-1\n" : (c > 0 ? "1\n" : "0\n");
}

void cmdSort(const string& rest, string& out) {
    vector<string> t = tokenize(rest);
    vector<Ver> vs(t.size());
    for (size_t i = 0; i < t.size(); ++i) {
        if (!parseVersion(t[i], vs[i])) {
            out += "BAD\n";
            return;
        }
    }
    vector<size_t> idx(t.size());
    for (size_t i = 0; i < idx.size(); ++i) idx[i] = i;
    stable_sort(idx.begin(), idx.end(),
                [&](size_t x, size_t y) { return cmpVer(vs[x], vs[y]) < 0; });
    bool first = true;
    for (size_t i : idx) {
        if (!first) out += " ";
        first = false;
        out += t[i];
    }
    out += "\n";
}

void cmdFit(const string& rest, string& out) {
    size_t colon = rest.find(':');
    if (colon == string::npos) {
        out += "BAD\n";
        return;
    }
    Range R;
    if (!parseRange(rest.substr(0, colon), R)) {
        out += "BAD\n";
        return;
    }
    vector<string> t = tokenize(rest.substr(colon + 1));
    vector<Ver> vs(t.size());
    for (size_t i = 0; i < t.size(); ++i) {
        if (!parseVersion(t[i], vs[i])) {
            out += "BAD\n";
            return;
        }
    }
    string res;
    for (size_t i = 0; i < t.size(); ++i) {
        if (!fits(vs[i], R)) continue;
        if (!res.empty()) res += " ";
        res += t[i];
    }
    out += res.empty() ? string("-") : res;
    out += "\n";
}

void cmdBest(const string& rest, string& out) {
    string name, rng;
    splitFirst(rest, name, rng);
    Range R;
    if (name.empty() || !parseRange(rng, R)) {
        out += "BAD\n";
        return;
    }
    int id = findPkg(name);
    int best = -1;
    if (id >= 0) {
        for (int e : g_pkgs[id].entries) {
            if (!fits(g_entries[e].ver, R)) continue;
            // ties: later addition wins (entries are in addition order)
            if (best < 0 || cmpVer(g_entries[e].ver, g_entries[best].ver) >= 0) best = e;
        }
    }
    out += best < 0 ? string("-") : g_entries[best].text;
    out += "\n";
}

}  // namespace

int main() {
    ios::sync_with_stdio(false);
    cin.tie(nullptr);
    string out;
    string line;
    while (getline(cin, line)) {
        string t = trim(line);
        if (t.empty()) continue;
        string cmd, rest;
        splitFirst(t, cmd, rest);
        if (cmd == "ADD")
            cmdAdd(rest, out);
        else if (cmd == "CMP")
            cmdCmp(rest, out);
        else if (cmd == "SORT")
            cmdSort(rest, out);
        else if (cmd == "FIT")
            cmdFit(rest, out);
        else if (cmd == "BEST")
            cmdBest(rest, out);
        else if (cmd == "SOLVE")
            runSolve(rest, out);
        else
            out += "BAD\n";
    }
    cout << out;
    return 0;
}
