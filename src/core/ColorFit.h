#pragma once

// The quadratic colour fit eval scores `cc_` variants with: per channel, least
// squares from the design row r = [x², xy, xz, y², yz, z², x, y, z, 1] of a
// pixel's RGB onto the reference. The host fit (app/EvalMetrics.cpp) and the
// device one (engine/EngineEvalScore.cpp) share the normal equations' pieces:
// every r_i r_j is one of 35 monomials, and the 10x10 solve runs in double.

#include <algorithm>
#include <cmath>

namespace spirula::colorfit {

constexpr int kCols = 10;
constexpr int kMonos = 35;

struct Monomials {
    int id[kCols][kCols];        // r_i r_j -> its monomial
    int a[kMonos], b[kMonos];    // one (i, j) per monomial
};

constexpr Monomials monomials() {
    constexpr int e[kCols][3] = {{2, 0, 0}, {1, 1, 0}, {1, 0, 1}, {0, 2, 0}, {0, 1, 1},
                                 {0, 0, 2}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0, 0, 0}};
    Monomials m{};
    int keys[kMonos] = {};
    int n = 0;
    for (int i = 0; i < kCols; i++)
        for (int j = 0; j <= i; j++) {
            const int key = (e[i][0] + e[j][0]) * 25 + (e[i][1] + e[j][1]) * 5 + (e[i][2] + e[j][2]);
            int k = 0;
            while (k < n && keys[k] != key) k++;
            if (k == n) {
                keys[n] = key;
                m.a[n] = i;
                m.b[n] = j;
                n++;
            }
            m.id[i][j] = m.id[j][i] = k;
        }
    return m;
}

// Channel c left as it is, for rows of the colour less `center`.
inline void identity(int c, double center, double w[kCols]) {
    for (int i = 0; i < kCols; i++) w[i] = 0.0;
    w[6 + c] = 1.0;
    w[9] = center;
}

// One channel's warp from its monomial sums and r * reference sums: `w` gets
// the 10 coefficients; false, and `w` meaningless, when the system is singular.
// `conditioning`: the least share of a column's norm the columns before it leave.
inline bool solve_channel(const double sums[kMonos], const double rhs[kCols], double w[kCols],
                          double* conditioning = nullptr) {
    constexpr Monomials mt = monomials();
    double M[kCols][kCols];
    for (int i = 0; i < kCols; i++) {
        for (int j = 0; j < kCols; j++) M[i][j] = sums[mt.id[i][j]];
        w[i] = rhs[i];
    }
    // Cholesky. The pivot test is relative to the diagonal: an absolute one
    // flips with the summation order, i.e. the thread count.
    double tol[kCols], least = 1.0;
    for (int i = 0; i < kCols; i++) tol[i] = 1e-12 * M[i][i];
    if (conditioning) *conditioning = 0.0;
    for (int i = 0; i < kCols; i++)
        for (int j = 0; j <= i; j++) {
            double s = M[i][j];
            for (int k = 0; k < j; k++) s -= M[i][k] * M[j][k];
            if (i == j) {
                if (!(s > tol[i])) return false;   // also catches NaN
                least = std::min(least, s / M[i][i]);
                M[i][j] = std::sqrt(s);
            } else {
                M[i][j] = s / M[j][j];
            }
        }
    for (int i = 0; i < kCols; i++) {                     // forward
        double s = w[i];
        for (int k = 0; k < i; k++) s -= M[i][k] * w[k];
        w[i] = s / M[i][i];
    }
    for (int i = kCols - 1; i >= 0; i--) {                // back
        double s = w[i];
        for (int k = i + 1; k < kCols; k++) s -= M[k][i] * w[k];
        w[i] = s / M[i][i];
    }
    if (conditioning) *conditioning = least;
    return true;
}

}  // namespace spirula::colorfit
