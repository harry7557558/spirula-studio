// Small dense symmetric solves for the LiDAR code: row-major, n by n.
#pragma once

#include <atomic>
#include <cmath>
#include <vector>

namespace sfm::lidar {

// Lower Cholesky factor in place; false when A is not positive definite.
inline bool cholesky(int n, double* A, const std::atomic<bool>* cancel = nullptr) {
    for (int j = 0; j < n; j++) {
        if (cancel && cancel->load()) return false;
        double d = A[j * n + j];
        for (int k = 0; k < j; k++) d -= A[j * n + k] * A[j * n + k];
        if (!(d > 0)) return false;
        d = std::sqrt(d);
        A[j * n + j] = d;
        for (int i = j + 1; i < n; i++) {
            double s = A[i * n + j];
            for (int k = 0; k < j; k++) s -= A[i * n + k] * A[j * n + k];
            A[i * n + j] = s / d;
        }
    }
    return true;
}

inline void cholSolve(int n, const double* L, double* b) {
    for (int i = 0; i < n; i++) {
        double s = b[i];
        for (int k = 0; k < i; k++) s -= L[i * n + k] * b[k];
        b[i] = s / L[i * n + i];
    }
    for (int i = n - 1; i >= 0; i--) {
        double s = b[i];
        for (int k = i + 1; k < n; k++) s -= L[k * n + i] * b[k];
        b[i] = s / L[i * n + i];
    }
}

inline bool spdInverse(int n, const double* A, double* inv) {
    std::vector<double> L(A, A + (size_t)n * n);
    if (!cholesky(n, L.data())) return false;
    std::vector<double> e((size_t)n);
    for (int c = 0; c < n; c++) {
        std::fill(e.begin(), e.end(), 0.0);
        e[(size_t)c] = 1.0;
        cholSolve(n, L.data(), e.data());
        for (int r = 0; r < n; r++) inv[r * n + c] = e[(size_t)r];
    }
    return true;
}

}  // namespace sfm::lidar
