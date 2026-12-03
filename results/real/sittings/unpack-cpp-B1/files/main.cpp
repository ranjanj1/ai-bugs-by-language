// Decoder for the hex-encoded compressed format described in the task.
// Reads hex text on stdin, prints "ERROR name" or "OK size hash" plus a preview.

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

using std::size_t;
using std::string;
using std::vector;

struct Fail {
    const char* name;
};

[[noreturn]] static void fail(const char* name) { throw Fail{name}; }

// ---------- input ----------

static string readAll() {
    string s;
    char buf[1 << 16];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, stdin)) > 0) s.append(buf, n);
    return s;
}

// Only ' ' and '\n' may separate digits; anything else that is not a hex digit,
// or an odd digit count, is an error.
static bool parseHex(const string& in, vector<uint8_t>& bytes) {
    vector<uint8_t> nib;
    nib.reserve(in.size());
    for (unsigned char c : in) {
        if (c == ' ' || c == '\n') continue;
        if (c >= '0' && c <= '9') nib.push_back(static_cast<uint8_t>(c - '0'));
        else if (c >= 'a' && c <= 'f') nib.push_back(static_cast<uint8_t>(c - 'a' + 10));
        else if (c >= 'A' && c <= 'F') nib.push_back(static_cast<uint8_t>(c - 'A' + 10));
        else return false;
    }
    if (nib.size() % 2 != 0) return false;
    bytes.resize(nib.size() / 2);
    for (size_t i = 0; i < bytes.size(); i++)
        bytes[i] = static_cast<uint8_t>(nib[2 * i] * 16 + nib[2 * i + 1]);
    return true;
}

// ---------- bit reader (MSB first) ----------

class BitReader {
public:
    explicit BitReader(const vector<uint8_t>& d) : data_(d), total_(d.size() * 8) {}

    uint32_t bit() {
        if (pos_ >= total_) fail("END");
        uint32_t b = (data_[pos_ >> 3] >> (7 - (pos_ & 7))) & 1u;
        pos_++;
        return b;
    }

    uint32_t read(unsigned k) {
        if (pos_ + k > total_) fail("END");
        uint32_t v = 0;
        for (unsigned i = 0; i < k; i++) v = (v << 1) | bit();
        return v;
    }

    void align() { pos_ = (pos_ + 7) & ~static_cast<size_t>(7); }

    size_t pos() const { return pos_; }
    size_t total() const { return total_; }

private:
    const vector<uint8_t>& data_;
    size_t pos_ = 0;
    size_t total_;
};

// ---------- canonical Huffman codes ----------

struct Huff {
    int count[13] = {};  // number of codes of each length 1..12
    vector<int> syms;    // symbols ordered by (length, symbol)
    int maxlen = 0;
};

static Huff makeHuff(const vector<int>& lens) {
    Huff h;
    for (int L : lens) {
        if (L > 0) {
            h.count[L]++;
            h.maxlen = std::max(h.maxlen, L);
        }
    }
    for (int L = 1; L <= 12; L++)
        for (size_t s = 0; s < lens.size(); s++)
            if (lens[s] == L) h.syms.push_back(static_cast<int>(s));
    return h;
}

// Kraft sum scaled by 2^12 (a complete code gives 4096).
static long long kraft(const vector<int>& lens) {
    long long sum = 0;
    for (int L : lens)
        if (L > 0) sum += 1LL << (12 - L);
    return sum;
}

// Reads bits one at a time until a code matches. Fails with CODE if no code
// matches (only possible for the incomplete distance codes; an empty code
// fails at once without reading bits).
static int decodeSym(BitReader& br, const Huff& h) {
    int code = 0, first = 0, index = 0;
    for (int len = 1; len <= h.maxlen; len++) {
        code |= static_cast<int>(br.bit());
        int cnt = h.count[len];
        if (code - first < cnt) return h.syms[static_cast<size_t>(index + (code - first))];
        index += cnt;
        first = (first + cnt) << 1;
        code <<= 1;
    }
    fail("CODE");
}

static void checkTables(const vector<int>& litLens, const vector<int>& distLens) {
    if (litLens[256] == 0 || kraft(litLens) != 4096) fail("TABLE");
    int used = 0, oneLen = 0;
    for (int L : distLens)
        if (L > 0) {
            used++;
            oneLen = L;
        }
    if (used == 0) return;
    if (used == 1 && oneLen == 1) return;
    if (kraft(distLens) != 4096) fail("TABLE");
}

static void readOwnTables(BitReader& br, Huff& lit, Huff& dist) {
    uint32_t v1 = br.read(9);
    if (v1 > 255) fail("TABLE");
    int A = static_cast<int>(v1) + 257;
    int B = static_cast<int>(br.read(5)) + 1;
    int total = A + B;

    vector<int> lens;
    lens.reserve(static_cast<size_t>(total));
    int prev = -1;
    while (static_cast<int>(lens.size()) < total) {
        uint32_t sym = br.read(4);
        int have = static_cast<int>(lens.size());
        if (sym <= 12) {
            lens.push_back(static_cast<int>(sym));
            prev = static_cast<int>(sym);
        } else if (sym == 13) {
            int cnt = 3 + static_cast<int>(br.read(2));
            if (prev < 0) fail("TABLE");
            if (have + cnt > total) fail("TABLE");
            lens.resize(lens.size() + static_cast<size_t>(cnt), prev);
        } else if (sym == 14) {
            int cnt = 3 + static_cast<int>(br.read(4));
            if (have + cnt > total) fail("TABLE");
            lens.resize(lens.size() + static_cast<size_t>(cnt), 0);
            prev = 0;
        } else {
            int cnt = 19 + static_cast<int>(br.read(7));
            if (have + cnt > total) fail("TABLE");
            lens.resize(lens.size() + static_cast<size_t>(cnt), 0);
            prev = 0;
        }
    }

    vector<int> litLens(lens.begin(), lens.begin() + A);
    vector<int> distLens(lens.begin() + A, lens.end());
    checkTables(litLens, distLens);
    lit = makeHuff(litLens);
    dist = makeHuff(distLens);
}

static void fixedTables(Huff& lit, Huff& dist) {
    vector<int> l(384), d(32, 5);
    for (int i = 0; i < 384; i++) l[static_cast<size_t>(i)] = i < 256 ? 9 : 8;
    lit = makeHuff(l);
    dist = makeHuff(d);
}

// ---------- decoding ----------

struct Ctx {
    vector<uint8_t> out;
    uint32_t version = 1;
    bool hasLast = false;
    uint32_t lastDist = 0;
};

static void decodeCompressed(BitReader& br, Ctx& c, const Huff& lit, const Huff& dist) {
    for (;;) {
        int s = decodeSym(br, lit);
        if (s < 256) {
            c.out.push_back(static_cast<uint8_t>(s));
            continue;
        }
        if (s == 256) return;

        // length
        uint32_t len;
        if (s < 265) {
            len = static_cast<uint32_t>(s - 254);
        } else {
            uint32_t t = static_cast<uint32_t>(s - 265);
            uint32_t q = t / 4, r = t % 4;
            if (q > 15) fail("CODE");
            uint32_t base = 11 + 8 * ((1u << q) - 1) + r * (1u << (q + 1));
            len = base + br.read(q + 1);
        }

        // distance
        int d = decodeSym(br, dist);
        uint32_t distance;
        if (d < 4) {
            if (d == 0 && c.version == 2) {
                if (!c.hasLast) fail("DISTANCE");
                distance = c.lastDist;
            } else {
                distance = static_cast<uint32_t>(d) + 1;
            }
        } else {
            uint32_t t = static_cast<uint32_t>(d - 4);
            uint32_t q = t / 2, r = t % 2;
            uint32_t base = 5 + 4 * ((1u << q) - 1) + r * (1u << (q + 1));
            distance = base + br.read(q + 1);
        }
        if (distance > c.out.size()) fail("DISTANCE");
        c.hasLast = true;
        c.lastDist = distance;

        size_t start = c.out.size() - distance;
        for (uint32_t i = 0; i < len; i++) {
            uint8_t v = c.out[start + i];
            c.out.push_back(v);
        }
    }
}

static uint32_t checksum(const vector<uint8_t>& out) {
    uint32_t a = 1, b = 0;
    for (uint8_t x : out) {
        a = (a + x) % 65521u;
        b = (b + a * 3) % 65521u;
    }
    return b * 65536u + a;
}

static vector<uint8_t> decodeStream(const vector<uint8_t>& data) {
    BitReader br(data);
    Ctx c;

    if (br.read(16) != 0x5A4B) fail("MAGIC");
    uint32_t version = br.read(8);
    if (version != 1 && version != 2) fail("VERSION");
    c.version = version;

    bool last = false;
    while (!last) {
        last = br.read(1) != 0;
        uint32_t type = br.read(2);
        if (type == 0) {
            br.align();
            uint32_t n = br.read(16);
            uint32_t nn = br.read(16);
            if ((n ^ 0xFFFFu) != nn) fail("LENGTH");
            for (uint32_t i = 0; i < n; i++) c.out.push_back(static_cast<uint8_t>(br.read(8)));
        } else if (type == 1) {
            Huff lit, dist;
            fixedTables(lit, dist);
            decodeCompressed(br, c, lit, dist);
        } else if (type == 2) {
            Huff lit, dist;
            readOwnTables(br, lit, dist);
            decodeCompressed(br, c, lit, dist);
        } else {
            fail("TYPE");
        }
    }

    br.align();
    uint32_t sum = br.read(32);
    uint32_t expected = checksum(c.out);
    if (version == 2) expected = ~expected;
    if (sum != expected) fail("SUM");

    uint32_t size = br.read(32);
    if (size != c.out.size()) fail("SIZE");
    if (br.pos() != br.total()) fail("EXTRA");

    return c.out;
}

int main() {
    string in = readAll();

    vector<uint8_t> data;
    if (!parseHex(in, data)) {
        printf("ERROR HEX\n");
        return 0;
    }

    vector<uint8_t> out;
    try {
        out = decodeStream(data);
    } catch (const Fail& f) {
        printf("ERROR %s\n", f.name);
        return 0;
    }

    uint32_t h = 2166136261u;
    for (uint8_t x : out) {
        h ^= x;
        h *= 16777619u;
    }
    printf("OK %zu %08x\n", out.size(), h);

    size_t n = std::min<size_t>(200, out.size());
    string line;
    for (size_t i = 0; i < n; i++) {
        uint8_t x = out[i];
        string tok;
        if (x == '\\') {
            tok = "\\\\";
        } else if (x == '\n') {
            tok = "\\n";
        } else if (x >= 32 && x <= 126) {
            tok = string(1, static_cast<char>(x));
        } else {
            char t[8];
            snprintf(t, sizeof t, "\\x%02x", x);
            tok = t;
        }
        if (line.size() + tok.size() > 64) {
            printf("%s\n", line.c_str());
            line.clear();
        }
        line += tok;
    }
    if (!line.empty()) printf("%s\n", line.c_str());
    return 0;
}
