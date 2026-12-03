// Poker hands with jokers: best hand per player, then pot construction and splitting.
#include <algorithm>
#include <array>
#include <bit>
#include <cctype>
#include <cstdint>
#include <iostream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace {

using i64 = long long;
using u32 = std::uint32_t;

constexpr int kCodes = 13 * 13 * 13 * 13 * 13;  // base-13 codes of 5 ranks

// Hand priorities (higher is better), following the task's order.
constexpr u32 P_HIGH = 0;
constexpr u32 P_PAIR = 1;
constexpr u32 P_TWOPAIR = 2;
constexpr u32 P_THREE = 3;
constexpr u32 P_STRAIGHT = 4;
constexpr u32 P_FLUSH = 5;
constexpr u32 P_FULL = 6;
constexpr u32 P_FOUR = 7;
constexpr u32 P_SF = 8;
constexpr u32 P_FIVE = 9;

const char* const kKindNames[10] = {"HIGH",  "PAIR",  "TWOPAIR", "THREE",         "STRAIGHT",
                                    "FLUSH", "FULL",  "FOUR",    "STRAIGHTFLUSH", "FIVE"};
const char kRankChars[] = "23456789TJQKA";  // rank value 0 = '2' ... 12 = 'A'

// Key layout: prio << 20 | e0 << 16 | e1 << 12 | e2 << 8 | e3 << 4 | e4.
// e0..e4 are the printed ranks in comparison order. Larger key = better hand.
u32 pack(u32 prio, const int* e) {
    return (prio << 20) | (static_cast<u32>(e[0]) << 16) | (static_cast<u32>(e[1]) << 12) |
           (static_cast<u32>(e[2]) << 8) | (static_cast<u32>(e[3]) << 4) | static_cast<u32>(e[4]);
}

// r: five distinct ranks sorted ascending. Writes printed order (high to low, wheel as 5432A).
bool straightOrder(const int* r, int* s) {
    if (r[4] - r[0] == 4) {
        for (int i = 0; i < 5; ++i) s[i] = r[4 - i];
        return true;
    }
    if (r[0] == 0 && r[1] == 1 && r[2] == 2 && r[3] == 3 && r[4] == 12) {
        s[0] = 3;
        s[1] = 2;
        s[2] = 1;
        s[3] = 0;
        s[4] = 12;  // 5 4 3 2 A
        return true;
    }
    return false;
}

// r: five ranks sorted ascending. flush: all five cards share one suit.
u32 computeKey(const int* r, bool flush) {
    int cnt[13] = {0};
    for (int i = 0; i < 5; ++i) ++cnt[r[i]];

    // Groups ordered by (count desc, rank desc).
    int gc[5], gv[5], d = 0;
    for (int v = 12; v >= 0; --v) {
        if (cnt[v]) {
            gc[d] = cnt[v];
            gv[d] = v;
            ++d;
        }
    }
    for (int i = 1; i < d; ++i) {
        const int c = gc[i], v = gv[i];
        int k = i - 1;
        while (k >= 0 && gc[k] < c) {
            gc[k + 1] = gc[k];
            gv[k + 1] = gv[k];
            --k;
        }
        gc[k + 1] = c;
        gv[k + 1] = v;
    }
    const int maxc = gc[0];
    int e[5];
    int p = 0;
    for (int i = 0; i < d; ++i)
        for (int c = 0; c < gc[i]; ++c) e[p++] = gv[i];

    if (maxc == 5) return pack(P_FIVE, e);
    if (maxc == 4) return pack(P_FOUR, e);
    if (maxc == 3 && d == 2) return pack(P_FULL, e);

    if (flush) {
        int s[5];
        if (d == 5 && straightOrder(r, s)) return pack(P_SF, s);
        for (int i = 0; i < 5; ++i) s[i] = r[4 - i];
        return pack(P_FLUSH, s);
    }
    if (d == 5) {
        int s[5];
        if (straightOrder(r, s)) return pack(P_STRAIGHT, s);
        for (int i = 0; i < 5; ++i) s[i] = r[4 - i];
        return pack(P_HIGH, s);
    }
    if (maxc == 3) return pack(P_THREE, e);  // d == 3
    if (d == 3) return pack(P_TWOPAIR, e);   // counts 2,2,1
    return pack(P_PAIR, e);                  // d == 4
}

int codeOf(const int* r) {
    return ((((r[0] * 13 + r[1]) * 13 + r[2]) * 13 + r[3]) * 13 + r[4]);
}

// gTab[flush][code] for every sorted 5-tuple of ranks.
std::vector<u32> gTab[2];

void buildTables() {
    gTab[0].assign(kCodes, 0);
    gTab[1].assign(kCodes, 0);
    int r[5];
    for (r[0] = 0; r[0] < 13; ++r[0])
        for (r[1] = r[0]; r[1] < 13; ++r[1])
            for (r[2] = r[1]; r[2] < 13; ++r[2])
                for (r[3] = r[2]; r[3] < 13; ++r[3])
                    for (r[4] = r[3]; r[4] < 13; ++r[4]) {
                        const int c = codeOf(r);
                        gTab[0][c] = computeKey(r, false);
                        gTab[1][c] = computeKey(r, true);
                    }
}

// gX[j]: all sorted rank tuples of length j (values 0..12).
std::vector<std::array<int, 4>> gX[5];

void genX(int j, int pos, int lo, std::array<int, 4>& cur) {
    if (pos == j) {
        gX[j].push_back(cur);
        return;
    }
    for (int v = lo; v < 13; ++v) {
        cur[pos] = v;
        genX(j, pos + 1, v, cur);
    }
}

void buildX() {
    for (int j = 0; j <= 4; ++j) {
        gX[j].clear();
        std::array<int, 4> cur{};
        genX(j, 0, 0, cur);
    }
}

// Best hand key for a player whose 7 cards are `fixed` (rank, suit) plus `j` jokers.
//
// Reduction: a joker-using hand picks a = 5 - j of the fixed cards (using all jokers is
// never worse), and the j jokers are free. So the answer is the max over subsets A of the
// fixed cards with |A| = a, and over rank multisets X of the j jokers. If all of A share a
// suit, the jokers can all take that suit, which gives the flush version (dominates).
u32 bestKey(const std::vector<std::pair<int, int>>& fixed, int j) {
    if (j >= 5) {
        const int e[5] = {12, 12, 12, 12, 12};  // five aces is the best possible hand
        return pack(P_FIVE, e);
    }
    const int F = static_cast<int>(fixed.size());
    const int a = 5 - j;
    bool found = false;
    u32 best = 0;
    for (int mask = 0; mask < (1 << F); ++mask) {
        if (std::popcount(static_cast<unsigned>(mask)) != a) continue;
        int ar[5];
        int na = 0;
        bool mono = true;
        int s0 = -1;
        for (int i = 0; i < F; ++i) {
            if (!((mask >> i) & 1)) continue;
            ar[na++] = fixed[i].first;
            if (s0 < 0)
                s0 = fixed[i].second;
            else if (fixed[i].second != s0)
                mono = false;
        }
        const u32* tab = gTab[mono ? 1 : 0].data();
        for (const auto& x : gX[j]) {
            int r[5];
            for (int i = 0; i < na; ++i) r[i] = ar[i];
            for (int i = 0; i < j; ++i) r[na + i] = x[i];
            for (int i = 1; i < 5; ++i) {  // insertion sort
                const int v = r[i];
                int k = i - 1;
                while (k >= 0 && r[k] > v) {
                    r[k + 1] = r[k];
                    --k;
                }
                r[k + 1] = v;
            }
            const u32 key = tab[codeOf(r)];
            if (!found || key > best) {
                best = key;
                found = true;
            }
        }
    }
    return best;
}

int rankChar(char ch) {
    const char c = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    if (c >= '2' && c <= '9') return c - '2';
    switch (c) {
        case 'T': return 8;
        case 'J': return 9;
        case 'Q': return 10;
        case 'K': return 11;
        case 'A': return 12;
        default: return -1;
    }
}

int suitChar(char ch) {
    switch (std::tolower(static_cast<unsigned char>(ch))) {
        case 'c': return 0;
        case 'd': return 1;
        case 'h': return 2;
        case 's': return 3;
        default: return -1;
    }
}

// Adds a card token to `fixed`, or counts it as a joker.
void addCard(const std::string& tok, std::vector<std::pair<int, int>>& fixed, int& jokers) {
    if (tok == "*") {
        ++jokers;
        return;
    }
    if (tok.size() < 2) return;
    const int r = rankChar(tok[0]);
    const int s = suitChar(tok[1]);
    if (r < 0 || s < 0) return;
    fixed.push_back({r, s});
}

struct Player {
    std::string name;
    i64 chips = 0;
    bool in = false;
    u32 key = 0;
    i64 won = 0;
};

struct Pot {
    i64 amt;
    std::vector<int> winners;  // indices into the player list, seat order
};

// lines[0] is the BOARD line; the rest are player lines. Returns the hand's output text.
std::string solveHand(const std::vector<std::vector<std::string>>& lines) {
    std::vector<std::pair<int, int>> board;
    int boardJokers = 0;
    const auto& bl = lines[0];
    for (size_t i = 1; i < bl.size() && i <= 5; ++i) addCard(bl[i], board, boardJokers);

    std::vector<Player> ps;
    for (size_t li = 1; li < lines.size(); ++li) {
        const auto& t = lines[li];
        if (t.size() < 3) continue;
        Player p;
        p.name = t[0];
        p.chips = std::stoll(t[1]);
        p.in = (t[2] == "IN");
        if (p.in) {
            auto fixed = board;
            int jokers = boardJokers;
            for (size_t k = 3; k < t.size() && k < 5; ++k) addCard(t[k], fixed, jokers);
            p.key = bestKey(fixed, jokers);
        }
        ps.push_back(std::move(p));
    }

    const int n = static_cast<int>(ps.size());
    std::vector<i64> levels;
    for (const auto& p : ps)
        if (p.in) levels.push_back(p.chips);
    std::sort(levels.begin(), levels.end());
    levels.erase(std::unique(levels.begin(), levels.end()), levels.end());

    std::vector<Pot> pots;
    for (size_t li = 0; li < levels.size(); ++li) {
        const i64 L = levels[li];
        const i64 prev = (li == 0) ? 0 : levels[li - 1];
        const i64 band = L - prev;
        i64 amt = 0;
        for (const auto& p : ps) {
            i64 part = p.chips - prev;
            if (part < 0) part = 0;
            if (part > band) part = band;
            amt += part;
        }
        if (li + 1 == levels.size()) {
            // Folded chips above the largest IN amount go into the last pot.
            for (const auto& p : ps)
                if (!p.in && p.chips > L) amt += p.chips - L;
        }

        std::vector<int> elig;
        for (int k = 0; k < n; ++k)
            if (ps[k].in && ps[k].chips >= L) elig.push_back(k);
        if (elig.empty()) continue;

        u32 bk = ps[elig[0]].key;
        for (int k : elig) bk = std::max(bk, ps[k].key);
        std::vector<int> win;
        for (int k : elig)
            if (ps[k].key == bk) win.push_back(k);

        const i64 w = static_cast<i64>(win.size());
        const i64 share = amt / w;
        const i64 rem = amt % w;
        for (i64 q = 0; q < w; ++q) ps[win[q]].won += share + (q < rem ? 1 : 0);
        if (amt > 0) pots.push_back(Pot{amt, win});
    }

    int numIn = 0;
    for (const auto& p : ps)
        if (p.in) ++numIn;

    std::string out;
    for (const auto& p : ps) {
        if (!p.in) continue;
        if (numIn == 1) {
            out += p.name + " - - " + std::to_string(p.won) + "\n";
        } else {
            const u32 prio = p.key >> 20;
            std::string rs;
            for (int i = 0; i < 5; ++i) rs += kRankChars[(p.key >> (16 - 4 * i)) & 15];
            out += p.name + " " + kKindNames[prio] + " " + rs + " " + std::to_string(p.won) + "\n";
        }
    }
    out += "POTS";
    for (const auto& pot : pots) {
        out += " " + std::to_string(pot.amt) + ":";
        for (size_t q = 0; q < pot.winners.size(); ++q) {
            if (q) out += "+";
            out += ps[pot.winners[q]].name;
        }
    }
    out += "\n";
    return out;
}

}  // namespace

int main() {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);

    buildTables();
    buildX();

    std::string out;
    int handsDone = 0;
    std::vector<std::vector<std::string>> cur;
    auto finish = [&]() {
        if (cur.empty()) return;
        if (handsDone > 0) out += "\n";
        out += solveHand(cur);
        ++handsDone;
        cur.clear();
    };

    std::string line;
    while (std::getline(std::cin, line)) {
        std::istringstream ss(line);
        std::vector<std::string> t;
        std::string w;
        while (ss >> w) t.push_back(w);
        if (t.empty()) {
            finish();
            continue;
        }
        // A BOARD line starts a new hand (a player named BOARD has IN/FOLD as its third token).
        const bool isBoard =
            t[0] == "BOARD" && !(t.size() >= 3 && (t[2] == "IN" || t[2] == "FOLD"));
        if (isBoard) finish();
        cur.push_back(std::move(t));
    }
    finish();

    std::cout << out;
    return 0;
}
