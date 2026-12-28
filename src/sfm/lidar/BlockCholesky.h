// Sparse Cholesky of a symmetric positive definite matrix in K x K blocks,
// for the graphs of the LiDAR code: a path with a few ties across it, whose
// factor stays nearly as sparse as the path. Blocks are eliminated in
// minimum-degree order. Row-major blocks, one thread.
#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <set>
#include <utility>
#include <vector>

namespace sfm::lidar {

template <int K>
class BlockCholesky {
public:
    // `n` blocks a side; `pairs` are the ones off the diagonal that hold anything.
    BlockCholesky(int n, const std::vector<std::pair<int, int>>& pairs) : n_(n) {
        std::vector<std::set<int>> beside((size_t)n);
        for (const auto& p : pairs) {
            if (p.first == p.second) continue;
            beside[(size_t)p.first].insert(p.second);
            beside[(size_t)p.second].insert(p.first);
        }
        std::set<std::pair<int, int>> next;
        for (int i = 0; i < n; i++) next.insert({(int)beside[(size_t)i].size(), i});
        at_.assign((size_t)n, 0);
        std::vector<std::vector<int>> below((size_t)n);
        for (int j = 0; j < n; j++) {
            const int v = next.begin()->second;
            next.erase(next.begin());
            at_[(size_t)v] = j;
            const std::vector<int> met(beside[(size_t)v].begin(), beside[(size_t)v].end());
            for (int a : met) {
                next.erase({(int)beside[(size_t)a].size(), a});
                beside[(size_t)a].erase(v);
                for (int b : met)
                    if (b != a) beside[(size_t)a].insert(b);
                next.insert({(int)beside[(size_t)a].size(), a});
            }
            below[(size_t)j] = met;
        }
        begin_.assign((size_t)n + 1, 0);
        for (int j = 0; j < n; j++) begin_[(size_t)j + 1] = begin_[(size_t)j] + below[(size_t)j].size();
        row_.reserve(begin_.back());
        for (std::vector<int>& rows : below) {
            for (int& r : rows) r = at_[(size_t)r];
            std::sort(rows.begin(), rows.end());
            row_.insert(row_.end(), rows.begin(), rows.end());
        }
        zero();
    }

    void zero() {
        diag_.assign((size_t)n_ * K * K, 0.0);
        off_.assign(row_.size() * K * K, 0.0);
    }
    // M onto block (a, b), and its transpose onto (b, a) where they differ.
    void add(int a, int b, const double* M) {
        const int i = at_[(size_t)a], j = at_[(size_t)b];
        double* to = i == j ? &diag_[(size_t)j * K * K] : find(std::max(i, j), std::min(i, j));
        for (int r = 0; r < K; r++)
            for (int c = 0; c < K; c++) to[r * K + c] += i >= j ? M[r * K + c] : M[c * K + r];
    }
    size_t blocks() const { return (size_t)n_ + row_.size(); }

    // In place; false when it is not positive definite, or cancelled.
    bool factor(const std::atomic<bool>* cancel = nullptr) {
        inverse_.assign((size_t)n_ * K * K, 0.0);
        for (int j = 0; j < n_; j++) {
            if (cancel && cancel->load()) return false;
            double* D = &diag_[(size_t)j * K * K];
            for (int c = 0; c < K; c++) {
                for (int r = c; r < K; r++) {
                    double s = D[r * K + c];
                    for (int k = 0; k < c; k++) s -= D[r * K + k] * D[c * K + k];
                    if (r > c) {
                        D[r * K + c] = s / D[c * K + c];
                    } else {
                        if (!(s > 0)) return false;
                        D[c * K + c] = std::sqrt(s);
                    }
                }
                for (int r = 0; r < c; r++) D[r * K + c] = 0;
            }
            // The diagonal block's inverse: lower triangular too.
            double* I = &inverse_[(size_t)j * K * K];
            for (int c = 0; c < K; c++)
                for (int r = c; r < K; r++) {
                    double s = r == c ? 1.0 : 0.0;
                    for (int k = c; k < r; k++) s -= D[r * K + k] * I[k * K + c];
                    I[r * K + c] = s / D[r * K + r];
                }
            for (size_t p = begin_[(size_t)j]; p < begin_[(size_t)j + 1]; p++) {
                double* A = &off_[p * K * K];
                for (int r = 0; r < K; r++)
                    for (int c = K - 1; c >= 0; c--) {
                        double s = 0;
                        for (int k = 0; k <= c; k++) s += A[r * K + k] * I[c * K + k];
                        A[r * K + c] = s;
                    }
            }
            for (size_t q = begin_[(size_t)j]; q < begin_[(size_t)j + 1]; q++)
                for (size_t p = q; p < begin_[(size_t)j + 1]; p++) {
                    double* to = p == q ? &diag_[(size_t)row_[q] * K * K] : find(row_[p], row_[q]);
                    subtract(&off_[p * K * K], &off_[q * K * K], to);
                }
        }
        return true;
    }

    // A x = b for `m` right-hand sides, x as [n K, m] in the caller's order.
    void solve(std::vector<double>& x, int m) const {
        std::vector<double> y(x.size());
        const size_t w = (size_t)K * m;
        for (int i = 0; i < n_; i++) std::copy_n(&x[(size_t)i * w], w, &y[(size_t)at_[(size_t)i] * w]);
        std::vector<double> t(w);
        for (int j = 0; j < n_; j++) {
            double* yj = &y[(size_t)j * w];
            if (std::all_of(yj, yj + w, [](double v) { return v == 0; })) continue;
            times(&inverse_[(size_t)j * K * K], yj, t.data(), m, false);
            std::copy(t.begin(), t.end(), yj);
            for (size_t p = begin_[(size_t)j]; p < begin_[(size_t)j + 1]; p++) {
                times(&off_[p * K * K], yj, t.data(), m, false);
                double* yi = &y[(size_t)row_[p] * w];
                for (size_t k = 0; k < w; k++) yi[k] -= t[k];
            }
        }
        for (int j = n_ - 1; j >= 0; j--) {
            double* yj = &y[(size_t)j * w];
            for (size_t p = begin_[(size_t)j]; p < begin_[(size_t)j + 1]; p++) {
                times(&off_[p * K * K], &y[(size_t)row_[p] * w], t.data(), m, true);
                for (size_t k = 0; k < w; k++) yj[k] -= t[k];
            }
            times(&inverse_[(size_t)j * K * K], yj, t.data(), m, true);
            std::copy(t.begin(), t.end(), yj);
        }
        for (int i = 0; i < n_; i++) std::copy_n(&y[(size_t)at_[(size_t)i] * w], w, &x[(size_t)i * w]);
    }

    // The diagonal blocks of the inverse, [n, K, K]: by the recursion that
    // needs only the blocks the factor holds (Takahashi).
    std::vector<double> inverseDiagonal() const {
        std::vector<double> Zd((size_t)n_ * K * K, 0.0), Zo(off_.size(), 0.0);
        for (int j = n_ - 1; j >= 0; j--) {
            const size_t lo = begin_[(size_t)j], hi = begin_[(size_t)j + 1];
            const double* I = &inverse_[(size_t)j * K * K];
            std::vector<double> G((hi - lo) * K * K, 0.0);
            for (size_t p = lo; p < hi; p++)
                for (int r = 0; r < K; r++)
                    for (int c = 0; c < K; c++)
                        for (int k = c; k < K; k++) G[(p - lo) * K * K + r * K + c] += off_[p * K * K + r * K + k] * I[k * K + c];
            for (size_t p = lo; p < hi; p++)
                for (size_t q = lo; q < hi; q++) {
                    const int i = row_[p], k = row_[q];
                    const double* Z = i == k ? &Zd[(size_t)i * K * K]
                                             : &Zo[(size_t)(find(std::max(i, k), std::min(i, k)) - off_.data())];
                    for (int r = 0; r < K; r++)
                        for (int c = 0; c < K; c++) {
                            double s = 0;
                            for (int l = 0; l < K; l++)
                                s += (i >= k ? Z[r * K + l] : Z[l * K + r]) * G[(q - lo) * K * K + l * K + c];
                            Zo[p * K * K + r * K + c] -= s;
                        }
                }
            double* D = &Zd[(size_t)j * K * K];
            for (int r = 0; r < K; r++)
                for (int c = 0; c < K; c++) {
                    double s = 0;
                    for (int k = std::max(r, c); k < K; k++) s += I[k * K + r] * I[k * K + c];
                    for (size_t p = lo; p < hi; p++)
                        for (int k = 0; k < K; k++) s -= G[(p - lo) * K * K + k * K + r] * Zo[p * K * K + k * K + c];
                    D[r * K + c] = s;
                }
        }
        std::vector<double> out(Zd.size());
        for (int i = 0; i < n_; i++) std::copy_n(&Zd[(size_t)at_[(size_t)i] * K * K], K * K, &out[(size_t)i * K * K]);
        return out;
    }

private:
    const double* find(int i, int j) const {
        const auto lo = row_.begin() + (std::ptrdiff_t)begin_[(size_t)j];
        const auto hi = row_.begin() + (std::ptrdiff_t)begin_[(size_t)j + 1];
        return &off_[(size_t)(std::lower_bound(lo, hi, i) - row_.begin()) * K * K];
    }
    double* find(int i, int j) { return const_cast<double*>(static_cast<const BlockCholesky*>(this)->find(i, j)); }
    static void subtract(const double* A, const double* B, double* to) {
        for (int r = 0; r < K; r++)
            for (int c = 0; c < K; c++) {
                double s = 0;
                for (int k = 0; k < K; k++) s += A[r * K + k] * B[c * K + k];
                to[r * K + c] -= s;
            }
    }
    static void times(const double* A, const double* x, double* out, int m, bool turned) {
        std::fill(out, out + (size_t)K * m, 0.0);
        for (int r = 0; r < K; r++)
            for (int k = 0; k < K; k++) {
                const double a = turned ? A[k * K + r] : A[r * K + k];
                for (int c = 0; c < m; c++) out[r * m + c] += a * x[k * m + c];
            }
    }

    int n_ = 0;
    std::vector<int> at_;          // where each block of the caller's is eliminated
    std::vector<size_t> begin_;    // per column, into row_ and off_
    std::vector<int> row_;
    std::vector<double> diag_, off_, inverse_;
};

}  // namespace sfm::lidar
