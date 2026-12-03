#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

namespace {

struct Fail {
    const char* name;
};

// Reads bits from a byte vector, most significant bit first.
struct BitReader {
    const std::vector<uint8_t>& data;
    size_t pos = 0;
    size_t total;

    explicit BitReader(const std::vector<uint8_t>& d) : data(d), total(d.size() * 8) {}

    uint32_t bit() {
        if (pos >= total) throw Fail{"END"};
        uint32_t v = (data[pos >> 3] >> (7 - (pos & 7))) & 1u;
        ++pos;
        return v;
    }

    uint32_t get(int k) {
        if (total - pos < static_cast<size_t>(k)) throw Fail{"END"};
        uint32_t v = 0;
        for (int i = 0; i < k; ++i) v = (v << 1) | bit();
        return v;
    }

    void align() { pos = (pos + 7) & ~static_cast<size_t>(7); }
    size_t remaining() const { return total - pos; }
};

// Canonical Huffman table with code lengths 0..12.
struct Huff {
    int cnt[13] = {};
    std::vector<int> sym;  // symbols sorted by (length, symbol)
    int kind = 0;          // 0 complete code, 1 single symbol with length 1 (distance only), 2 no symbols
    int single = -1;
};

void buildHuff(const std::vector<int>& lens, Huff& h, bool isDist) {
    int used = 0;
    int lastSym = -1;
    long long sum = 0;  // sum of 2^(12-len); a complete code gives 4096
    const int n = static_cast<int>(lens.size());
    for (int s = 0; s < n; ++s) {
        int l = lens[s];
        if (l > 0) {
            h.cnt[l]++;
            used++;
            lastSym = s;
            sum += 1LL << (12 - l);
        }
    }
    for (int l = 1; l <= 12; ++l)
        for (int s = 0; s < n; ++s)
            if (lens[s] == l) h.sym.push_back(s);

    if (isDist) {
        if (used == 0) {
            h.kind = 2;
            return;
        }
        if (used == 1 && lens[lastSym] == 1) {
            h.kind = 1;
            h.single = lastSym;
            return;
        }
    }
    if (sum != 4096) throw Fail{"TABLE"};
    h.kind = 0;
}

int decodeSym(BitReader& br, const Huff& h, bool isDist) {
    if (isDist) {
        if (h.kind == 2) throw Fail{"CODE"};
        if (h.kind == 1) {
            if (br.bit() != 0) throw Fail{"CODE"};
            return h.single;
        }
    }
    int code = 0, first = 0, index = 0;
    for (int len = 1; len <= 12; ++len) {
        code |= static_cast<int>(br.bit());
        int count = h.cnt[len];
        if (code - first < count) return h.sym[index + (code - first)];
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
    }
    throw Fail{"CODE"};
}

struct State {
    int version = 1;
    std::vector<uint8_t> out;
    bool haveLast = false;
    long long lastDist = 0;
};

void inflateData(BitReader& br, State& st, const Huff& lit, const Huff& dst, bool fixedDist) {
    for (;;) {
        int s = decodeSym(br, lit, false);
        if (s < 256) {
            st.out.push_back(static_cast<uint8_t>(s));
            continue;
        }
        if (s == 256) return;

        long long len;
        if (s <= 264) {
            len = s - 254;
        } else {
            int t = s - 265;
            int q = t / 4;
            int r = t % 4;
            if (q > 15) throw Fail{"CODE"};
            long long extra = static_cast<long long>(br.get(q + 1));
            len = 11 + 8LL * ((1LL << q) - 1) + static_cast<long long>(r) * (1LL << (q + 1)) + extra;
        }

        int d = fixedDist ? static_cast<int>(br.get(5)) : decodeSym(br, dst, true);
        long long dist;
        if (d < 4) {
            if (st.version == 2 && d == 0) {
                if (!st.haveLast) throw Fail{"DISTANCE"};
                dist = st.lastDist;
            } else {
                dist = d + 1;
            }
        } else {
            int q = (d - 4) / 2;
            int r = (d - 4) % 2;
            long long extra = static_cast<long long>(br.get(q + 1));
            dist = 5 + 4LL * ((1LL << q) - 1) + static_cast<long long>(r) * (1LL << (q + 1)) + extra;
        }
        if (dist > static_cast<long long>(st.out.size())) throw Fail{"DISTANCE"};
        st.lastDist = dist;
        st.haveLast = true;

        size_t start = st.out.size() - static_cast<size_t>(dist);
        for (long long i = 0; i < len; ++i) {
            uint8_t c = st.out[start + static_cast<size_t>(i)];
            st.out.push_back(c);
        }
    }
}

void parseStream(const std::vector<uint8_t>& data, State& st) {
    BitReader br(data);
    if (br.get(16) != 0x5A4Bu) throw Fail{"MAGIC"};
    uint32_t version = br.get(8);
    if (version != 1 && version != 2) throw Fail{"VERSION"};
    st.version = static_cast<int>(version);

    for (;;) {
        uint32_t last = br.get(1);
        uint32_t type = br.get(2);
        if (type == 0) {
            br.align();
            uint32_t n = br.get(16);
            uint32_t m = br.get(16);
            if ((n ^ 0xFFFFu) != m) throw Fail{"LENGTH"};
            for (uint32_t i = 0; i < n; ++i) st.out.push_back(static_cast<uint8_t>(br.get(8)));
        } else if (type == 1) {
            std::vector<int> fl(384);
            for (int i = 0; i < 384; ++i) fl[i] = (i < 256) ? 9 : 8;
            Huff lit, dummy;
            buildHuff(fl, lit, false);
            inflateData(br, st, lit, dummy, true);
        } else if (type == 2) {
            uint32_t hlit = br.get(9);
            if (hlit > 255) throw Fail{"TABLE"};
            int A = static_cast<int>(hlit) + 257;
            int B = static_cast<int>(br.get(5)) + 1;
            int total = A + B;

            std::vector<int> lens;
            lens.reserve(total);
            int prev = -1;
            while (static_cast<int>(lens.size()) < total) {
                uint32_t c = br.get(4);
                if (c <= 12) {
                    lens.push_back(static_cast<int>(c));
                    prev = static_cast<int>(c);
                    continue;
                }
                int r, val;
                if (c == 13) {
                    r = 3 + static_cast<int>(br.get(2));
                    if (prev < 0) throw Fail{"TABLE"};
                    val = prev;
                } else if (c == 14) {
                    r = 3 + static_cast<int>(br.get(4));
                    val = 0;
                } else {
                    r = 19 + static_cast<int>(br.get(7));
                    val = 0;
                }
                if (static_cast<int>(lens.size()) + r > total) throw Fail{"TABLE"};
                for (int i = 0; i < r; ++i) lens.push_back(val);
                prev = val;
            }

            std::vector<int> llens(lens.begin(), lens.begin() + A);
            std::vector<int> dlens(lens.begin() + A, lens.end());
            Huff lit, dst;
            buildHuff(llens, lit, false);
            if (llens[256] == 0) throw Fail{"TABLE"};
            buildHuff(dlens, dst, true);
            inflateData(br, st, lit, dst, false);
        } else {
            throw Fail{"TYPE"};
        }
        if (last) break;
    }

    br.align();
    uint32_t a = 1, b = 0;
    for (uint8_t x : st.out) {
        a = (a + x) % 65521u;
        b = (b + a * 3u) % 65521u;
    }
    uint32_t sum = b * 65536u + a;
    if (st.version == 2) sum = ~sum;
    uint32_t got = br.get(32);
    if (got != sum) throw Fail{"SUM"};
    uint32_t size = br.get(32);
    if (size != static_cast<uint32_t>(st.out.size())) throw Fail{"SIZE"};
    if (br.remaining() > 0) throw Fail{"EXTRA"};
}

}  // namespace

int main() {
    std::string input((std::istreambuf_iterator<char>(std::cin)), std::istreambuf_iterator<char>());
    try {
        std::vector<uint8_t> data;
        data.reserve(input.size() / 2 + 1);
        int pending = -1;
        for (char ch : input) {
            int v;
            if (ch >= '0' && ch <= '9') {
                v = ch - '0';
            } else if (ch >= 'a' && ch <= 'f') {
                v = ch - 'a' + 10;
            } else if (ch >= 'A' && ch <= 'F') {
                v = ch - 'A' + 10;
            } else if (ch == ' ' || ch == '\n') {
                continue;
            } else {
                throw Fail{"HEX"};
            }
            if (pending < 0) {
                pending = v;
            } else {
                data.push_back(static_cast<uint8_t>(pending * 16 + v));
                pending = -1;
            }
        }
        if (pending >= 0) throw Fail{"HEX"};

        State st;
        parseStream(data, st);

        uint32_t h = 2166136261u;
        for (uint8_t c : st.out) {
            h ^= c;
            h *= 16777619u;
        }
        char hb[16];
        std::snprintf(hb, sizeof hb, "%08x", static_cast<unsigned>(h));

        std::string text;
        const char* hx = "0123456789abcdef";
        size_t n = std::min<size_t>(200, st.out.size());
        std::string line;
        for (size_t i = 0; i < n; ++i) {
            uint8_t c = st.out[i];
            std::string piece;
            if (c == '\\') {
                piece = "\\\\";
            } else if (c == '\n') {
                piece = "\\n";
            } else if (c >= 32 && c <= 126) {
                piece = std::string(1, static_cast<char>(c));
            } else {
                piece = "\\x";
                piece += hx[c >> 4];
                piece += hx[c & 15];
            }
            if (line.size() + piece.size() > 64) {
                text += line;
                text += '\n';
                line.clear();
            }
            line += piece;
        }
        if (!line.empty()) {
            text += line;
            text += '\n';
        }

        std::cout << "OK " << st.out.size() << " " << hb << "\n" << text;
    } catch (const Fail& f) {
        std::cout << "ERROR " << f.name << "\n";
    }
    return 0;
}
