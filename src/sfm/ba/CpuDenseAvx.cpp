#include "sfm/ba/CpuDense.h"

#if (defined(_M_X64) || defined(__x86_64__)) && !defined(_M_ARM64EC) && !defined(__FMA__)
#include <immintrin.h>

namespace bacpu {

#if defined(__GNUC__) || defined(__clang__)
__attribute__((target("avx")))
#endif
void DenseSpd::updateFullTileAvx(const double* A, const double* Bt, double* C, uint32_t gi) {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
    static_assert(kBlock % 16 == 0);
    for (uint32_t r = 0; r < kBlock; r += 2) {
        const double* a0 = A + r * kBlock;
        const double* a1 = a0 + kBlock;
        double* c0 = C + (size_t)r * gi + rowOff(r);
        double* c1 = c0 + gi + r + 1;
        for (uint32_t c = 0; c < kBlock; c += 16) {
            __m256d s00 = _mm256_setzero_pd(), s01 = s00, s02 = s00, s03 = s00;
            __m256d s10 = s00, s11 = s00, s12 = s00, s13 = s00;
            // Each lane sums the panel in ascending order, with separate multiply and add.
            for (uint32_t k = 0; k < kBlock; k++) {
                const double* b = Bt + k * kBlock + c;
                const __m256d b0 = _mm256_loadu_pd(b), b1 = _mm256_loadu_pd(b + 4);
                const __m256d b2 = _mm256_loadu_pd(b + 8), b3 = _mm256_loadu_pd(b + 12);
                const __m256d x = _mm256_set1_pd(a0[k]), y = _mm256_set1_pd(a1[k]);
                s00 = _mm256_add_pd(s00, _mm256_mul_pd(x, b0));
                s01 = _mm256_add_pd(s01, _mm256_mul_pd(x, b1));
                s02 = _mm256_add_pd(s02, _mm256_mul_pd(x, b2));
                s03 = _mm256_add_pd(s03, _mm256_mul_pd(x, b3));
                s10 = _mm256_add_pd(s10, _mm256_mul_pd(y, b0));
                s11 = _mm256_add_pd(s11, _mm256_mul_pd(y, b1));
                s12 = _mm256_add_pd(s12, _mm256_mul_pd(y, b2));
                s13 = _mm256_add_pd(s13, _mm256_mul_pd(y, b3));
            }
            _mm256_storeu_pd(c0 + c, _mm256_sub_pd(_mm256_loadu_pd(c0 + c), s00));
            _mm256_storeu_pd(c0 + c + 4, _mm256_sub_pd(_mm256_loadu_pd(c0 + c + 4), s01));
            _mm256_storeu_pd(c0 + c + 8, _mm256_sub_pd(_mm256_loadu_pd(c0 + c + 8), s02));
            _mm256_storeu_pd(c0 + c + 12, _mm256_sub_pd(_mm256_loadu_pd(c0 + c + 12), s03));
            _mm256_storeu_pd(c1 + c, _mm256_sub_pd(_mm256_loadu_pd(c1 + c), s10));
            _mm256_storeu_pd(c1 + c + 4, _mm256_sub_pd(_mm256_loadu_pd(c1 + c + 4), s11));
            _mm256_storeu_pd(c1 + c + 8, _mm256_sub_pd(_mm256_loadu_pd(c1 + c + 8), s12));
            _mm256_storeu_pd(c1 + c + 12, _mm256_sub_pd(_mm256_loadu_pd(c1 + c + 12), s13));
        }
    }
}

}  // namespace bacpu
#endif
