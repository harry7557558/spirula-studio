// bzip2 decoding: Huffman-coded MTF symbols, the inverse Burrows-Wheeler
// transform, then the run-length stage, block by block with each CRC checked.
// Written from the format as bzip2 1.0.8's decompress.c reads it.

#include "data/rosbag/Decompress.h"

#include <algorithm>
#include <array>
#include <cstring>

namespace spirula::rosbag {

namespace {

constexpr int kMaxCodeLen = 20, kMaxGroups = 6, kMaxAlpha = 258, kGroupSize = 50;
constexpr int kFastBits = 10;

const std::array<uint32_t, 256>& crc_table() {
    static const std::array<uint32_t, 256> t = [] {
        std::array<uint32_t, 256> a{};
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i << 24;
            for (int k = 0; k < 8; k++) c = (c & 0x80000000u) ? (c << 1) ^ 0x04C11DB7u : c << 1;
            a[i] = c;
        }
        return a;
    }();
    return t;
}

class Bits {
public:
    Bits(const uint8_t* p, size_t n) : p_(p), n_(n) {}

    uint32_t get(int k) {
        fill(k);
        const uint32_t v = (uint32_t)(buf_ >> (have_ - k)) & ((k == 32) ? 0xFFFFFFFFu : ((1u << k) - 1));
        have_ -= k;
        return v;
    }
    uint32_t peek(int k) {
        fill(k);
        return (uint32_t)(buf_ >> (have_ - k)) & ((1u << k) - 1);
    }
    void skip(int k) { have_ -= k; }
    void align() { have_ -= have_ % 8; }
    bool over() const { return over_; }
    // Bytes not yet taken into the bit buffer, plus whole bytes still in it.
    size_t byte_pos() const { return pos_ - (size_t)have_ / 8; }

private:
    void fill(int k) {
        while (have_ < k) {
            buf_ = (buf_ << 8) | (pos_ < n_ ? p_[pos_] : 0);
            if (pos_ >= n_) over_ = true;
            pos_++;
            have_ += 8;
        }
    }
    const uint8_t* p_;
    size_t n_, pos_ = 0;
    uint64_t buf_ = 0;
    int have_ = 0;
    bool over_ = false;
};

struct Huffman {
    int32_t limit[kMaxCodeLen + 2] = {}, base[kMaxCodeLen + 2] = {}, perm[kMaxAlpha] = {};
    int min_len = 0, max_len = 0;
    int alpha = 0;
    uint16_t fast[1 << kFastBits] = {};   // len << 9 | sym, 0 = slow path

    bool build(const uint8_t* len, int n) {
        alpha = n;
        min_len = 32;
        max_len = 0;
        for (int i = 0; i < n; i++) {
            min_len = std::min<int>(min_len, len[i]);
            max_len = std::max<int>(max_len, len[i]);
        }
        int pp = 0;
        for (int i = min_len; i <= max_len; i++)
            for (int j = 0; j < n; j++)
                if (len[j] == i) perm[pp++] = j;
        std::memset(base, 0, sizeof base);
        for (int i = 0; i < n; i++) base[len[i] + 1]++;
        for (int i = 1; i < kMaxCodeLen + 2; i++) base[i] += base[i - 1];
        std::memset(limit, 0, sizeof limit);
        int32_t vec = 0;
        for (int i = min_len; i <= max_len; i++) {
            vec += base[i + 1] - base[i];
            limit[i] = vec - 1;
            vec <<= 1;
        }
        for (int i = min_len + 1; i <= max_len; i++) base[i] = ((limit[i - 1] + 1) << 1) - base[i];
        for (uint32_t v = 0; v < (1u << kFastBits); v++) {
            fast[v] = 0;
            for (int zn = min_len; zn <= std::min(max_len, kFastBits); zn++) {
                const int32_t zvec = (int32_t)(v >> (kFastBits - zn));
                if (zvec > limit[zn]) continue;
                const int32_t at = zvec - base[zn];
                if (at >= 0 && at < n) fast[v] = (uint16_t)(zn << 9 | perm[at]);
                break;
            }
        }
        return true;
    }

    int decode(Bits& b) const {
        const uint16_t f = fast[b.peek(kFastBits)];
        if (f) {
            b.skip(f >> 9);
            return f & 511;
        }
        int zn = min_len;
        int32_t zvec = (int32_t)b.get(zn);
        while (zn <= kMaxCodeLen && zvec > limit[zn]) {
            zn++;
            zvec = (zvec << 1) | (int32_t)b.get(1);
        }
        const int32_t at = zvec - base[zn];
        if (zn > kMaxCodeLen || at < 0 || at >= alpha) return -1;
        return perm[at];
    }
};

bool fail(std::string& error, const char* why) {
    error = std::string("bzip2: ") + why;
    return false;
}

bool block(Bits& b, size_t block_max, std::vector<uint32_t>& tt, std::vector<uint8_t>& out,
           uint32_t& crc_out, std::string& error) {
    const uint32_t want_crc = b.get(32);
    if (b.get(1)) return fail(error, "randomised blocks are not supported");
    const uint32_t orig = b.get(24);

    int seq[256], in_use = 0;
    const uint32_t used16 = b.get(16);
    for (int i = 0; i < 16; i++)
        if (used16 & (0x8000u >> i))
            for (int j = 0; j < 16; j++)
                if (b.get(1)) seq[in_use++] = i * 16 + j;
    if (in_use == 0) return fail(error, "block uses no symbols");
    const int alpha = in_use + 2;

    const int groups = (int)b.get(3);
    if (groups < 2 || groups > kMaxGroups) return fail(error, "bad Huffman group count");
    const int selectors = (int)b.get(15);
    if (selectors < 1) return fail(error, "no selectors");
    std::vector<uint8_t> sel((size_t)selectors);
    uint8_t pos[kMaxGroups];
    for (int i = 0; i < groups; i++) pos[i] = (uint8_t)i;
    for (int i = 0; i < selectors; i++) {
        int j = 0;
        while (b.get(1)) {
            if (++j >= groups || b.over()) return fail(error, "bad selector");
        }
        const uint8_t v = pos[j];
        for (; j > 0; j--) pos[j] = pos[j - 1];
        pos[0] = v;
        sel[(size_t)i] = v;
    }

    Huffman tables[kMaxGroups];
    for (int t = 0; t < groups; t++) {
        uint8_t len[kMaxAlpha];
        int cur = (int)b.get(5);
        for (int i = 0; i < alpha; i++) {
            for (;;) {
                if (cur < 1 || cur > kMaxCodeLen || b.over()) return fail(error, "bad code length");
                if (!b.get(1)) break;
                cur += b.get(1) ? -1 : 1;
            }
            len[i] = (uint8_t)cur;
        }
        tables[t].build(len, alpha);
    }

    const int eob = in_use + 1;
    uint32_t counts[256] = {};
    uint8_t mtf[256];
    for (int i = 0; i < 256; i++) mtf[i] = (uint8_t)i;
    size_t nblock = 0;
    int group = -1, left = 0;
    auto next = [&]() -> int {
        if (left == 0) {
            if (++group >= selectors) return -1;
            left = kGroupSize;
        }
        left--;
        return tables[sel[(size_t)group]].decode(b);
    };
    int sym = next();
    for (;;) {
        if (sym < 0 || b.over()) return fail(error, "corrupt Huffman data");
        if (sym == eob) break;
        if (sym <= 1) {   // RUNA / RUNB: a run of the front symbol, bijective base 2
            size_t run = 0, weight = 1;
            do {
                run += weight << sym;
                weight <<= 1;
                if (weight > (1u << 22)) return fail(error, "run too long");
                sym = next();
            } while (sym == 0 || sym == 1);
            const uint8_t uc = (uint8_t)seq[mtf[0]];
            if (nblock + run > block_max) return fail(error, "block overflows its size");
            counts[uc] += (uint32_t)run;
            for (size_t k = 0; k < run; k++) tt[nblock++] = uc;
            continue;
        }
        const int nn = sym - 1;
        if (nn >= in_use) return fail(error, "symbol out of range");
        const uint8_t v = mtf[nn];
        std::memmove(mtf + 1, mtf, (size_t)nn);
        mtf[0] = v;
        const uint8_t uc = (uint8_t)seq[v];
        if (nblock >= block_max) return fail(error, "block overflows its size");
        counts[uc]++;
        tt[nblock++] = uc;
        sym = next();
    }
    if (orig >= nblock) return fail(error, "origin pointer outside the block");

    uint32_t cf[257];
    cf[0] = 0;
    for (int i = 0; i < 256; i++) cf[i + 1] = cf[i] + counts[i];
    for (size_t i = 0; i < nblock; i++) {
        const uint8_t uc = (uint8_t)(tt[i] & 0xff);
        tt[cf[uc]++] |= (uint32_t)i << 8;
    }

    const auto& ct = crc_table();
    uint32_t crc = 0xFFFFFFFFu;
    auto put = [&](uint8_t c) {
        out.push_back(c);
        crc = (crc << 8) ^ ct[(crc >> 24) ^ c];
    };
    uint32_t t = tt[orig] >> 8;
    int last = -1, run = 0;
    for (size_t k = 0; k < nblock; k++) {
        t = tt[t];
        const uint8_t c = (uint8_t)(t & 0xff);
        t >>= 8;
        if (run == 4) {
            for (int r = 0; r < c; r++) put((uint8_t)last);
            run = 0;
            last = -1;
            continue;
        }
        if (c == last) run++;
        else {
            run = 1;
            last = c;
        }
        put(c);
    }
    crc = ~crc;
    if (crc != want_crc) return fail(error, "block CRC mismatch");
    crc_out = crc;
    return true;
}

}  // namespace

bool bzip2_decompress(const uint8_t* src, size_t n, std::vector<uint8_t>& out, size_t expected,
                      std::string& error) {
    if (expected) out.reserve(out.size() + expected);
    size_t at = 0;
    std::vector<uint32_t> tt;
    bool any = false;
    while (at + 4 <= n && src[at] == 'B' && src[at + 1] == 'Z' && src[at + 2] == 'h' &&
           src[at + 3] >= '1' && src[at + 3] <= '9') {
        const size_t block_max = (size_t)(src[at + 3] - '0') * 100000;
        tt.resize(block_max);
        Bits b(src + at + 4, n - at - 4);
        uint32_t combined = 0;
        for (;;) {
            const uint64_t magic = (uint64_t)b.get(24) << 24 | b.get(24);
            if (b.over()) return fail(error, "stream cut short");
            if (magic == 0x177245385090ull) {
                const uint32_t want = b.get(32);
                if (want != combined) return fail(error, "stream CRC mismatch");
                b.align();
                break;
            }
            if (magic != 0x314159265359ull) return fail(error, "bad block magic");
            uint32_t crc = 0;
            if (!block(b, block_max, tt, out, crc, error)) return false;
            combined = ((combined << 1) | (combined >> 31)) ^ crc;
        }
        at += 4 + b.byte_pos();
        any = true;
    }
    if (!any) return fail(error, "not a bzip2 stream");
    return true;
}

}  // namespace spirula::rosbag
