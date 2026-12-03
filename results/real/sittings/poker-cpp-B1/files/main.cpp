// Poker hands with jokers: best hand per player and side-pot splitting.
#include <algorithm>
#include <climits>
#include <cstring>
#include <iostream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>
using namespace std;
typedef long long ll;

namespace {

const char* RANK_CHARS = "23456789TJQKA";
const char* SUIT_CHARS = "cdhs";
const char* KIND_NAME[11] = {"", "HIGH", "PAIR", "TWOPAIR", "THREE", "STRAIGHT",
                             "FLUSH", "FULL", "FOUR", "STRAIGHTFLUSH", "FIVE"};

ll POW15[6];

// A 5-card rank pattern: its distinct ranks with multiplicities, plus its value key.
// listR holds values for hands that are not a flush (suits ignored).
// listF holds values for hands whose five cards all share one suit.
// key = strength * 15^5 + five comparison digits (base 15), so larger key = better hand.
struct Cand {
    ll key;
    int nd;
    int r[5];
    int cnt[5];
};

vector<Cand> listR, listF;

ll encodeKey(int strength, const int* d) {
    ll v = (ll)strength * POW15[5];
    for (int i = 0; i < 5; i++) v += (ll)d[i] * POW15[4 - i];
    return v;
}

// Enumerate all multisets of five ranks (2..14), i.e. C(17,5) = 6188 patterns.
void buildLists() {
    POW15[0] = 1;
    for (int i = 1; i < 6; i++) POW15[i] = POW15[i - 1] * 15;
    listR.reserve(6188);
    listF.reserve(6188);
    for (int a = 2; a <= 14; a++)
    for (int b = a; b <= 14; b++)
    for (int c = b; c <= 14; c++)
    for (int d = c; d <= 14; d++)
    for (int e = d; e <= 14; e++) {
        int cnt[15] = {};
        cnt[a]++; cnt[b]++; cnt[c]++; cnt[d]++; cnt[e]++;
        vector<pair<int, int>> g;  // (count, rank)
        for (int r = 2; r <= 14; r++)
            if (cnt[r]) g.push_back({cnt[r], r});
        sort(g.begin(), g.end(), [](const pair<int, int>& x, const pair<int, int>& y) {
            if (x.first != y.first) return x.first > y.first;
            return x.second > y.second;
        });
        // Group tuple: ranks repeated by count, larger group first.
        int grp[5];
        int ng = 0;
        for (auto& gr : g)
            for (int t = 0; t < gr.first; t++) grp[ng++] = gr.second;
        // Straight tuple (highest card first; the wheel is 5 4 3 2 1).
        bool straight = false;
        int st[5] = {0, 0, 0, 0, 0};
        if (g.size() == 5) {
            if (e - a == 4) {
                straight = true;
                for (int t = 0; t < 5; t++) st[t] = e - t;
            } else if (a == 2 && b == 3 && c == 4 && d == 5 && e == 14) {
                straight = true;
                int w[5] = {5, 4, 3, 2, 1};
                memcpy(st, w, sizeof w);
            }
        }
        // All five cards high to low (for FLUSH and HIGH).
        int desc[5] = {e, d, c, b, a};
        int maxc = g[0].first;
        bool fullPat = (maxc == 3 && g.size() == 2);

        int sR;
        const int* tR;
        if (maxc == 5)                       { sR = 10; tR = grp; }  // FIVE
        else if (maxc == 4)                  { sR = 8;  tR = grp; }  // FOUR
        else if (fullPat)                    { sR = 7;  tR = grp; }  // FULL
        else if (straight)                   { sR = 5;  tR = st; }   // STRAIGHT
        else if (maxc == 3)                  { sR = 4;  tR = grp; }  // THREE
        else if (maxc == 2 && g.size() == 3) { sR = 3;  tR = grp; }  // TWOPAIR
        else if (maxc == 2)                  { sR = 2;  tR = grp; }  // PAIR
        else                                 { sR = 1;  tR = desc; } // HIGH

        int sF;
        const int* tF;
        if (maxc == 5)        { sF = 10; tF = grp; }   // FIVE
        else if (straight)    { sF = 9;  tF = st; }    // STRAIGHTFLUSH
        else if (maxc == 4)   { sF = 8;  tF = grp; }   // FOUR
        else if (fullPat)     { sF = 7;  tF = grp; }   // FULL
        else                  { sF = 6;  tF = desc; }  // FLUSH

        Cand cr{}, cf{};
        cr.nd = cf.nd = (int)g.size();
        for (int j = 0; j < cr.nd; j++) {
            cr.r[j] = cf.r[j] = g[j].second;
            cr.cnt[j] = cf.cnt[j] = g[j].first;
        }
        cr.key = encodeKey(sR, tR);
        cf.key = encodeKey(sF, tF);
        listR.push_back(cr);
        listF.push_back(cf);
    }
    auto byKeyDesc = [](const Cand& x, const Cand& y) { return x.key > y.key; };
    sort(listR.begin(), listR.end(), byKeyDesc);
    sort(listF.begin(), listF.end(), byKeyDesc);
}

// c[r]      : number of non-joker cards of rank r the player holds (hole + board)
// cs[s][r]  : same, restricted to suit s
// J         : number of jokers the player holds (hole + board)
// A pattern H is realisable iff the jokers cover the cards of H that the player does not hold:
// sum over ranks of max(0, H_r - c_r) <= J (and the same per suit for flushes).
ll evalBest(const int* c, const int (*cs)[15], int J) {
    ll best = -1;
    for (const Cand& h : listR) {
        if (h.key <= best) break;
        int cost = 0;
        for (int j = 0; j < h.nd; j++) {
            int d = h.cnt[j] - c[h.r[j]];
            if (d > 0) cost += d;
        }
        if (cost <= J) {
            best = h.key;
            break;
        }
    }
    for (int s = 0; s < 4; s++) {
        const int* cc = cs[s];
        for (const Cand& h : listF) {
            if (h.key <= best) break;
            int cost = 0;
            for (int j = 0; j < h.nd; j++) {
                int d = h.cnt[j] - cc[h.r[j]];
                if (d > 0) cost += d;
            }
            if (cost <= J) {
                best = h.key;
                break;
            }
        }
    }
    return best;
}

char rankOut(ll d) {
    switch (d) {
        case 1:
        case 14: return 'A';
        case 13: return 'K';
        case 12: return 'Q';
        case 11: return 'J';
        case 10: return 'T';
        default: return char('0' + d);
    }
}

struct Card {
    int rank;  // 2..14, unused for jokers
    int suit;  // 0..3, unused for jokers
    bool joker;
};

Card parseCard(const string& t) {
    Card c{0, 0, false};
    if (t[0] == '*') {
        c.joker = true;
        return c;
    }
    c.rank = (int)string(RANK_CHARS).find(t[0]) + 2;
    c.suit = (int)string(SUIT_CHARS).find(t[1]);
    return c;
}

struct Player {
    string name;
    ll chips;
    bool in;
    vector<Card> cards;
};

}  // namespace

int main() {
    buildLists();

    ios::sync_with_stdio(false);
    cin.tie(nullptr);

    vector<string> lines;
    string s;
    while (getline(cin, s)) {
        if (!s.empty() && s.back() == '\r') s.pop_back();
        lines.push_back(s);
    }

    // Split into hands at blank lines.
    vector<vector<string>> groups;
    vector<string> cur;
    for (auto& ln : lines) {
        if (ln.find_first_not_of(" \t") == string::npos) {
            if (!cur.empty()) {
                groups.push_back(std::move(cur));
                cur.clear();
            }
        } else {
            cur.push_back(ln);
        }
    }
    if (!cur.empty()) groups.push_back(std::move(cur));

    string out;
    bool firstHand = true;
    for (auto& g : groups) {
        vector<Card> board;
        {
            istringstream bs(g[0]);
            string tok;
            bs >> tok;  // "BOARD"
            while (bs >> tok) board.push_back(parseCard(tok));
        }

        vector<Player> pl;
        for (size_t li = 1; li < g.size(); li++) {
            istringstream ps(g[li]);
            vector<string> t;
            string tok;
            while (ps >> tok) t.push_back(tok);
            if (t.size() < 3) continue;
            Player p;
            p.name = t[0];
            p.chips = stoll(t[1]);
            p.in = (t[2] == "IN");
            if (p.in)
                for (size_t k = 3; k < t.size() && k < 5; k++) p.cards.push_back(parseCard(t[k]));
            pl.push_back(p);
        }

        int n = (int)pl.size();
        int inCount = 0;
        for (auto& p : pl) if (p.in) inCount++;

        // Best hand key per IN player (only needed when shown and possibly contesting).
        vector<ll> key(n, -1);
        if (inCount >= 2) {
            for (int i = 0; i < n; i++) {
                if (!pl[i].in) continue;
                int c[15] = {};
                int cs[4][15] = {};
                int J = 0;
                auto add = [&](const Card& cd) {
                    if (cd.joker) J++;
                    else {
                        c[cd.rank]++;
                        cs[cd.suit][cd.rank]++;
                    }
                };
                for (auto& cd : board) add(cd);
                for (auto& cd : pl[i].cards) add(cd);
                key[i] = evalBest(c, cs, J);
            }
        }

        // Pots: one per distinct IN amount, the last one also gets folded chips above it.
        vector<ll> levels;
        for (auto& p : pl) if (p.in) levels.push_back(p.chips);
        sort(levels.begin(), levels.end());
        levels.erase(unique(levels.begin(), levels.end()), levels.end());

        vector<ll> won(n, 0);
        vector<pair<ll, vector<int>>> pots;
        ll prev = 0;
        for (size_t k = 0; k < levels.size(); k++) {
            ll lvl = levels[k];
            ll amt = 0;
            for (auto& p : pl) amt += min(p.chips, lvl) - min(p.chips, prev);
            if (k + 1 == levels.size())
                for (auto& p : pl)
                    if (!p.in && p.chips > lvl) amt += p.chips - lvl;

            vector<int> elig;
            for (int i = 0; i < n; i++)
                if (pl[i].in && pl[i].chips >= lvl) elig.push_back(i);

            vector<int> win;
            if (!elig.empty()) {
                ll bk = LLONG_MIN;
                for (int i : elig) bk = max(bk, key[i]);
                for (int i : elig)
                    if (key[i] == bk) win.push_back(i);
            }
            if (amt > 0 && !win.empty()) {
                ll w = (ll)win.size();
                ll share = amt / w;
                ll rem = amt % w;
                for (ll j = 0; j < w; j++)
                    won[win[j]] += share + (j < rem ? 1 : 0);
            }
            pots.push_back({amt, win});
            prev = lvl;
        }

        if (!firstHand) out += '\n';
        firstHand = false;
        for (int i = 0; i < n; i++) {
            if (!pl[i].in) continue;
            out += pl[i].name;
            out += ' ';
            if (inCount == 1) {
                out += "- - ";
            } else {
                ll k = key[i];
                int strength = (int)(k / POW15[5]);
                out += KIND_NAME[strength];
                out += ' ';
                for (int j = 0; j < 5; j++) out += rankOut((k / POW15[4 - j]) % 15);
                out += ' ';
            }
            out += to_string(won[i]);
            out += '\n';
        }
        out += "POTS";
        for (auto& pw : pots) {
            if (pw.first <= 0) continue;
            out += ' ';
            out += to_string(pw.first);
            out += ':';
            for (size_t j = 0; j < pw.second.size(); j++) {
                if (j) out += '+';
                out += pl[pw.second[j]].name;
            }
        }
        out += '\n';
    }
    cout << out;
    return 0;
}
