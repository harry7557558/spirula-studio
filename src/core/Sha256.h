#pragma once

// SHA-256 (FIPS 180-4), header-only.
//
// Here because the repository has no crypto dependency and should not grow one
// for this. It is used wherever bytes come off the network and go straight
// into a parser -- the ALIKED / LightGlue checkpoints (src/aliked/model/) and
// the CJK font faces (src/app/gui/Fonts.cpp) -- so it has to be reachable from
// both, and neither of those may include the other.
//
// Header-only for the same reason src/core/Env.h is: the standalone tool
// binaries link neither the engine nor each other.

#include "core/BufferedFile.h"
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#if defined(__x86_64__) || defined(_M_X64)
#define SS_SHA256_X86 1
#include <immintrin.h>
#ifdef _MSC_VER
#include <intrin.h>
#else
#include <cpuid.h>
#endif
#if defined(_MSC_VER) && !defined(__clang__)
#define SS_SHA256_NI
#define SS_SHA256_NI_INLINE __forceinline
#else
#define SS_SHA256_NI __attribute__((target("sha,ssse3,sse4.1")))
#define SS_SHA256_NI_INLINE __attribute__((always_inline, target("sha,ssse3,sse4.1"))) inline
#endif
#endif

namespace spirula {

namespace sha256_detail {

inline constexpr uint32_t kK[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u,
    0x923f82a4u, 0xab1c5ed5u, 0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
    0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u, 0xe49b69c1u, 0xefbe4786u,
    0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u,
    0x06ca6351u, 0x14292967u, 0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
    0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u, 0xa2bfe8a1u, 0xa81a664bu,
    0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au,
    0x5b9cca4fu, 0x682e6ff3u, 0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
    0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u};

inline uint32_t ror(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

inline void blocks_scalar(uint32_t* h, const uint8_t* p, size_t n) {
    for (; n; --n, p += 64) {
        uint32_t w[64];
        for (int i = 0; i < 16; ++i)
            w[i] = ((uint32_t)p[i * 4] << 24) | ((uint32_t)p[i * 4 + 1] << 16) |
                   ((uint32_t)p[i * 4 + 2] << 8) | (uint32_t)p[i * 4 + 3];
        for (int i = 16; i < 64; ++i) {
            const uint32_t s0 = ror(w[i - 15], 7) ^ ror(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const uint32_t s1 = ror(w[i - 2], 17) ^ ror(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3];
        uint32_t e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; ++i) {
            const uint32_t S1 = ror(e, 6) ^ ror(e, 11) ^ ror(e, 25);
            const uint32_t ch = (e & f) ^ (~e & g);
            const uint32_t t1 = hh + S1 + ch + kK[i] + w[i];
            const uint32_t S0 = ror(a, 2) ^ ror(a, 13) ^ ror(a, 22);
            const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const uint32_t t2 = S0 + maj;
            hh = g; g = f; f = e; e = d + t1;
            d = c; c = b; b = a; a = t1 + t2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d;
        h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
    }
}

#ifdef SS_SHA256_X86
// The x86 SHA extensions: 5-9x the scalar rate, which is slower than an SSD reads.
inline bool has_sha_ni() {
#ifdef _MSC_VER
    int r[4];
    __cpuid(r, 0);
    if (r[0] < 7) return false;
    __cpuid(r, 1);
    const bool sse = (r[2] >> 19 & 1) && (r[2] >> 9 & 1);
    __cpuidex(r, 7, 0);
    return sse && (r[1] >> 29 & 1);
#else
    unsigned a, b, c, d;
    if (!__get_cpuid(1, &a, &b, &c, &d)) return false;
    const bool sse = (c >> 19 & 1) && (c >> 9 & 1);
    if (!__get_cpuid_count(7, 0, &a, &b, &c, &d)) return false;
    return sse && (b >> 29 & 1);
#endif
}

// Four rounds on state words held as ABEF / CDGH.
SS_SHA256_NI_INLINE void ni_rounds(__m128i& abef, __m128i& cdgh, __m128i w, int group) {
    const __m128i m = _mm_add_epi32(w, _mm_loadu_si128((const __m128i*)(kK + 4 * group)));
    cdgh = _mm_sha256rnds2_epu32(cdgh, abef, m);
    abef = _mm_sha256rnds2_epu32(abef, cdgh, _mm_shuffle_epi32(m, 0x0E));
}

// The next four schedule words from the previous sixteen, oldest first.
SS_SHA256_NI_INLINE __m128i ni_schedule(__m128i w0, __m128i w1, __m128i w2, __m128i w3) {
    return _mm_sha256msg2_epu32(
        _mm_add_epi32(_mm_sha256msg1_epu32(w0, w1), _mm_alignr_epi8(w3, w2, 4)), w3);
}

SS_SHA256_NI inline void blocks_ni(uint32_t* h, const uint8_t* p, size_t n) {
    const __m128i swap = _mm_set_epi64x(0x0c0d0e0f08090a0bLL, 0x0405060700010203LL);
    __m128i t = _mm_shuffle_epi32(_mm_loadu_si128((const __m128i*)h), 0xB1);
    __m128i cdgh = _mm_shuffle_epi32(_mm_loadu_si128((const __m128i*)(h + 4)), 0x1B);
    __m128i abef = _mm_alignr_epi8(t, cdgh, 8);
    cdgh = _mm_blend_epi16(cdgh, t, 0xF0);
    for (; n; --n, p += 64) {
        const __m128i abef0 = abef, cdgh0 = cdgh;
        __m128i w0 = _mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)p), swap);
        __m128i w1 = _mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)(p + 16)), swap);
        __m128i w2 = _mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)(p + 32)), swap);
        __m128i w3 = _mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)(p + 48)), swap);
        for (int g = 0; g < 16; g += 4) {
            if (g) w0 = ni_schedule(w0, w1, w2, w3);
            ni_rounds(abef, cdgh, w0, g);
            if (g) w1 = ni_schedule(w1, w2, w3, w0);
            ni_rounds(abef, cdgh, w1, g + 1);
            if (g) w2 = ni_schedule(w2, w3, w0, w1);
            ni_rounds(abef, cdgh, w2, g + 2);
            if (g) w3 = ni_schedule(w3, w0, w1, w2);
            ni_rounds(abef, cdgh, w3, g + 3);
        }
        abef = _mm_add_epi32(abef, abef0);
        cdgh = _mm_add_epi32(cdgh, cdgh0);
    }
    t = _mm_shuffle_epi32(abef, 0x1B);
    cdgh = _mm_shuffle_epi32(cdgh, 0xB1);
    _mm_storeu_si128((__m128i*)h, _mm_blend_epi16(t, cdgh, 0xF0));
    _mm_storeu_si128((__m128i*)(h + 4), _mm_alignr_epi8(cdgh, t, 8));
}
#endif

inline bool hardware() {
#ifdef SS_SHA256_X86
    static const bool has = has_sha_ni();
    return has;
#else
    return false;
#endif
}

inline void blocks(uint32_t* h, const uint8_t* p, size_t n) {
#ifdef SS_SHA256_X86
    if (hardware()) return blocks_ni(h, p, n);
#endif
    blocks_scalar(h, p, n);
}

}  // namespace sha256_detail

struct Sha256 {
    uint32_t h[8] = {0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
                     0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u};
    uint8_t  buf[64] = {};
    size_t   buf_len = 0;
    uint64_t total = 0;

    void update(const uint8_t* p, size_t n) {
        total += n;
        if (buf_len) {
            const size_t take = std::min(n, sizeof(buf) - buf_len);
            std::memcpy(buf + buf_len, p, take);
            buf_len += take;
            p += take;
            n -= take;
            if (buf_len < sizeof(buf)) return;
            sha256_detail::blocks(h, buf, 1);
            buf_len = 0;
        }
        if (const size_t whole = n / sizeof(buf)) {
            sha256_detail::blocks(h, p, whole);
            p += whole * sizeof(buf);
            n -= whole * sizeof(buf);
        }
        if (n) std::memcpy(buf, p, n);
        buf_len = n;
    }

    // Finalizes; the object must not be updated again afterwards.
    std::string hex() {
        const uint64_t bits = total * 8;
        uint8_t pad = 0x80;
        update(&pad, 1);
        pad = 0x00;
        while (buf_len != 56) update(&pad, 1);
        uint8_t len[8];
        for (int i = 0; i < 8; ++i) len[i] = (uint8_t)(bits >> (56 - 8 * i));
        // update() would count these into `total`, but the length is already
        // frozen in `bits`, so the extra count is harmless.
        update(len, 8);

        static const char* kHex = "0123456789abcdef";
        std::string out(64, '0');
        for (int i = 0; i < 8; ++i)
            for (int b = 0; b < 4; ++b) {
                const uint8_t v = (uint8_t)(h[i] >> (24 - 8 * b));
                out[(size_t)(i * 8 + b * 2)] = kHex[v >> 4];
                out[(size_t)(i * 8 + b * 2 + 1)] = kHex[v & 0xF];
            }
        return out;
    }
};

// Lowercase hex SHA-256 of a file's contents. Empty when it cannot be read.
inline std::string sha256_file(const std::string& path) {
    std::ifstream fin(path, std::ios::binary);
    if (!fin) return {};
    Sha256 sha;
    thread_local std::vector<char> chunk(kFileBufferBytes);
    while (fin) {
        fin.read(chunk.data(), (std::streamsize)chunk.size());
        const std::streamsize got = fin.gcount();
        if (got > 0)
            sha.update(reinterpret_cast<const uint8_t*>(chunk.data()), (size_t)got);
    }
    return sha.hex();
}

}  // namespace spirula

#undef SS_SHA256_X86
#undef SS_SHA256_NI
#undef SS_SHA256_NI_INLINE
