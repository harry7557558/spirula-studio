#include "app/EvalMetrics.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <stdexcept>

#ifdef _OPENMP
#include <omp.h>
#endif

namespace spirula {

namespace {

int max_threads() {
#ifdef _OPENMP
    return std::max(1, omp_get_max_threads());
#else
    return 1;
#endif
}

int this_thread() {
#ifdef _OPENMP
    return omp_get_thread_num();
#else
    return 0;
#endif
}

int team_size() {
#ifdef _OPENMP
    return omp_get_num_threads();
#else
    return 1;
#endif
}

// Sum in thread order, so the result does not depend on who finished first.
double combine(const std::vector<double>& partials) {
    double s = 0.0;
    for (double v : partials) s += v;
    return s;
}

int64_t count_valid(const uint8_t* mask, int64_t pixels) {
    int64_t n = 0;
    for (int64_t i = 0; i < pixels; ++i) n += mask[i] != 0;
    return n;
}

// Sum of f(a - b) over the elements, or over the mask's pixels.
template <class F>
double sum_diff(const float* a, const float* b, int64_t n, const uint8_t* mask, int C, F f) {
    std::vector<double> part((size_t)max_threads(), 0.0);
#pragma omp parallel
    {
        double s = 0.0;
        if (!mask) {
#pragma omp for schedule(static) nowait
            for (int64_t i = 0; i < n; i++) s += f((double)a[i] - (double)b[i]);
        } else {
#pragma omp for schedule(static) nowait
            for (int64_t p = 0; p < n / C; p++) {
                if (!mask[p]) continue;
                for (int c = 0; c < C; c++)
                    s += f((double)a[p * C + c] - (double)b[p * C + c]);
            }
        }
        part[(size_t)this_thread()] = s;
    }
    return combine(part);
}

}  // namespace

float image_l1(const float* a, const float* b, int64_t n, const uint8_t* mask, int C) {
    const int64_t valid = mask ? count_valid(mask, n / C) * C : n;
    const double s = sum_diff(a, b, n, mask, C, [](double d) { return std::abs(d); });
    return (float)(s / (double)std::max<int64_t>(valid, 1));
}

float image_psnr(const float* a, const float* b, int64_t n, const uint8_t* mask, int C) {
    const int64_t valid = mask ? count_valid(mask, n / C) * C : n;
    const double mse = sum_diff(a, b, n, mask, C, [](double d) { return d * d; }) /
                       (double)std::max<int64_t>(valid, 1);
    if (mse <= 0.0) return std::numeric_limits<float>::infinity();
    return (float)(10.0 * std::log10(1.0 / mse));   // data_range = 1
}

namespace {

// torchmetrics' SSIM constants for data_range = 1.
constexpr double kK1 = 0.01, kK2 = 0.03;
constexpr int    kWin = 11, kHalf = kWin / 2;
constexpr double kSigma = 1.5;

// Separable gaussian, normalized -- torchmetrics builds the 2D window as the
// outer product of this with itself.
std::array<double, kWin> gaussian_window() {
    std::array<double, kWin> g{};
    double sum = 0.0;
    for (int i = 0; i < kWin; i++) {
        double x = (double)(i - kHalf);
        g[i] = std::exp(-(x * x) / (2.0 * kSigma * kSigma));
        sum += g[i];
    }
    for (double& v : g) v /= sum;
    return g;
}

// torch's mode="reflect": index -1 maps to 1, not to 0 (the border pixel is
// not repeated).
int reflect(int i, int n) {
    if (i < 0) return -i;
    if (i >= n) return 2 * (n - 1) - i;
    return i;
}

// One row through the horizontal taps, the border reflected.
void filter_row(const double* s, double* d, int W, const double* g) {
    const int lo = kHalf, hi = W - kHalf;
    for (int x = 0; x < lo; x++) {
        double acc = 0.0;
        for (int k = 0; k < kWin; k++) acc += s[reflect(x + k - kHalf, W)] * g[k];
        d[x] = acc;
    }
    for (int x = lo; x < hi; x++) {
        double acc = s[x] * g[kHalf];
        for (int k = 0; k < kHalf; k++) acc += (s[x + k - kHalf] + s[x + kHalf - k]) * g[k];
        d[x] = acc;
    }
    for (int x = hi; x < W; x++) {
        double acc = 0.0;
        for (int k = 0; k < kWin; k++) acc += s[reflect(x + k - kHalf, W)] * g[k];
        d[x] = acc;
    }
}

}  // namespace

std::vector<float> image_ssim(const float* ref, const std::vector<const float*>& preds,
                              int H, int W, int C, const uint8_t* mask) {
    if (H < kWin || W < kWin)
        throw std::runtime_error("image_ssim: image smaller than the 11x11 window");
    const int P = (int)preds.size();
    if (P == 0) return {};
    const std::array<double, kWin> gw = gaussian_window();
    const double* g = gw.data();
    const double C1 = kK1 * kK1, C2 = kK2 * kK2;
    // Rows per channel: x, x^2, then y, y^2, x y per prediction; the mask's
    // support after the channels.
    const int per_ch = 2 + 3 * P;
    const int Q = C * per_ch + (mask ? 1 : 0);
    const size_t QW = (size_t)Q * W;
    const int64_t valid = mask ? count_valid(mask, (int64_t)H * W) : (int64_t)H * W;
    const int T = max_threads();
    std::vector<double> part((size_t)T * P * C, 0.0);

    // Each thread takes a band of rows and keeps the last 11 filtered rows,
    // so memory is per row rather than per pixel.
#pragma omp parallel
    {
        const int t = this_thread(), nt = team_size();
        const int y0 = (int)((int64_t)H * t / nt), y1 = (int)((int64_t)H * (t + 1) / nt);
        std::vector<double> prod, ring, mean;
        if (y0 < y1) {
            prod.resize(QW);
            ring.resize((size_t)kWin * QW);
            mean.resize(QW);
        }
        double* acc = part.data() + (size_t)t * P * C;
        auto load = [&](int r) {
            const size_t row = (size_t)r * W;
            for (int c = 0; c < C; c++) {
                double* x = prod.data() + (size_t)c * per_ch * W;
                double* xx = x + W;
                for (int i = 0; i < W; i++) {
                    const size_t p = row + i;
                    const double va = (mask && !mask[p]) ? 0.0 : (double)ref[p * C + c];
                    x[i] = va;
                    xx[i] = va * va;
                }
                for (int k = 0; k < P; k++) {
                    double* y = x + (size_t)(2 + 3 * k) * W;
                    double* yy = y + W;
                    double* xy = yy + W;
                    for (int i = 0; i < W; i++) {
                        const size_t p = row + i;
                        const double vb = (mask && !mask[p]) ? 0.0 : (double)preds[k][p * C + c];
                        y[i] = vb;
                        yy[i] = vb * vb;
                        xy[i] = x[i] * vb;
                    }
                }
            }
            if (mask) {
                double* s = prod.data() + (size_t)C * per_ch * W;
                for (int i = 0; i < W; i++) s[i] = mask[row + i] ? 1.0 : 0.0;
            }
            double* dst = ring.data() + (size_t)(r % kWin) * QW;
            for (int q = 0; q < Q; q++)
                filter_row(prod.data() + (size_t)q * W, dst + (size_t)q * W, W, g);
        };

        int next = std::max(0, y0 - kHalf);
        for (int y = y0; y < y1; y++) {
            for (; next <= std::min(H - 1, y + kHalf); next++) load(next);
            const double* rows[kWin];
            for (int k = 0; k < kWin; k++)
                rows[k] = ring.data() + (size_t)(reflect(y + k - kHalf, H) % kWin) * QW;
            for (size_t i = 0; i < QW; i++) {
                double a = rows[kHalf][i] * g[kHalf];
                for (int k = 0; k < kHalf; k++) a += (rows[k][i] + rows[kWin - 1 - k][i]) * g[k];
                mean[i] = a;
            }
            const size_t row = (size_t)y * W;
            const double* support = mask ? mean.data() + (size_t)C * per_ch * W : nullptr;
            for (int c = 0; c < C; c++) {
                const double* mx = mean.data() + (size_t)c * per_ch * W;
                const double* mxx = mx + W;
                for (int k = 0; k < P; k++) {
                    const double* my = mx + (size_t)(2 + 3 * k) * W;
                    const double* myy = my + W;
                    const double* mxy = myy + W;
                    double s = 0.0;
                    for (int i = 0; i < W; i++) {
                        if (mask && !mask[row + i]) continue;
                        const double w = mask ? 1.0 / std::max(support[i], 1e-30) : 1.0;
                        const double ux = mx[i] * w, uy = my[i] * w;
                        const double sxx = std::max(mxx[i] * w - ux * ux, 0.0);
                        const double syy = std::max(myy[i] * w - uy * uy, 0.0);
                        const double sxy = mxy[i] * w - ux * uy;
                        const double num = (2.0 * ux * uy + C1) * (2.0 * sxy + C2);
                        const double den = (ux * ux + uy * uy + C1) * (sxx + syy + C2);
                        s += num / den;
                    }
                    acc[k * C + c] += s;
                }
            }
        }
    }

    std::vector<float> out((size_t)P);
    for (int k = 0; k < P; k++) {
        double total = 0.0;
        for (int c = 0; c < C; c++) {
            double s = 0.0;
            for (int t = 0; t < T; t++) s += part[(size_t)t * P * C + k * C + c];
            total += s / (double)std::max<int64_t>(valid, 1);
        }
        out[(size_t)k] = (float)(total / (double)C);
    }
    return out;
}

float image_ssim(const float* a, const float* b, int H, int W, int C, const uint8_t* mask) {
    return image_ssim(a, std::vector<const float*>{b}, H, W, C, mask)[0];
}


// --- colour correction -------------------------------------------------------

// Design row r = [x², xy, xz, y², yz, z², x, y, z, 1]; each normal-matrix entry is
// one of 35 monomials, summed once where all three channels are live (nearly
// every pixel) and per channel elsewhere.

namespace {

constexpr int kCols = 10;
constexpr int kMonos = 35;
constexpr int kBlock = 128;   // pixels gathered before their sums
constexpr int kLanes = 4;

struct MonoTable {
    int id[kCols][kCols];        // r_i r_j -> its monomial
    int a[kMonos], b[kMonos];    // one (i, j) per monomial
};

const MonoTable& mono_table() {
    static const MonoTable table = [] {
        static const int e[kCols][3] = {{2, 0, 0}, {1, 1, 0}, {1, 0, 1}, {0, 2, 0}, {0, 1, 1},
                                        {0, 0, 2}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0, 0, 0}};
        MonoTable m{};
        int keys[kMonos], n = 0;
        for (int i = 0; i < kCols; i++)
            for (int j = 0; j <= i; j++) {
                const int key = (e[i][0] + e[j][0]) * 25 + (e[i][1] + e[j][1]) * 5 +
                                (e[i][2] + e[j][2]);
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
    }();
    return table;
}

void design_row(const float* px, double* r) {
    const double x = px[0], y = px[1], z = px[2];
    r[0] = x * x; r[1] = x * y; r[2] = x * z;
    r[3] = y * y; r[4] = y * z; r[5] = z * z;
    r[6] = x;     r[7] = y;     r[8] = z;     r[9] = 1.0;
}

void dot_lanes(const double* a, const double* b, int n, double* lanes) {
    double s[kLanes] = {};
    for (int k = 0; k < n; k += kLanes)
        for (int l = 0; l < kLanes; l++) s[l] += a[k + l] * b[k + l];
    for (int l = 0; l < kLanes; l++) lanes[l] += s[l];
}

struct CcSums {
    double all[kMonos][kLanes];
    double v[3][kCols][kLanes];
    double part[3][kMonos];
};

// Solve (A^T A) w = A^T b for a symmetric positive-(semi)definite normal
// matrix; false when singular. The pivot test is relative to the diagonal:
// an absolute one flips with the summation order, i.e. the thread count.
bool solve_spd(std::vector<double>& M, std::vector<double>& v, int n) {
    std::vector<double> tol((size_t)n);
    for (int i = 0; i < n; i++) tol[(size_t)i] = 1e-12 * M[(size_t)i * n + i];

    for (int i = 0; i < n; i++) {
        for (int j = 0; j <= i; j++) {
            double s = M[(size_t)i * n + j];
            for (int k = 0; k < j; k++)
                s -= M[(size_t)i * n + k] * M[(size_t)j * n + k];
            if (i == j) {
                if (!(s > tol[(size_t)i])) return false;   // also catches NaN
                M[(size_t)i * n + j] = std::sqrt(s);
            } else {
                M[(size_t)i * n + j] = s / M[(size_t)j * n + j];
            }
        }
    }
    for (int i = 0; i < n; i++) {                     // forward
        double s = v[i];
        for (int k = 0; k < i; k++) s -= M[(size_t)i * n + k] * v[k];
        v[i] = s / M[(size_t)i * n + i];
    }
    for (int i = n - 1; i >= 0; i--) {                // back
        double s = v[i];
        for (int k = i + 1; k < n; k++) s -= M[(size_t)k * n + i] * v[k];
        v[i] = s / M[(size_t)i * n + i];
    }
    return true;
}

// One pass over `cur`: the previous iteration's `warp` applied in place, then,
// with `sums`, the new rows added up per thread.
void cc_pass(float* cur, const float* img, const float* ref, int64_t num_pixels,
             const uint8_t* valid, double lo, double hi, const double* warp,
             std::vector<CcSums>* sums) {
    const MonoTable& mt = mono_table();
    const int64_t blocks = (num_pixels + kBlock - 1) / kBlock;
    auto unclipped = [&](double z) { return z >= lo && z <= hi; };
#pragma omp parallel
    {
        CcSums* mine = sums ? &(*sums)[(size_t)this_thread()] : nullptr;
        if (mine) std::memset(mine, 0, sizeof(CcSums));
        alignas(64) double r[kCols][kBlock], rz[kCols][kBlock], wb[3][kBlock];
#pragma omp for schedule(static)
        for (int64_t blk = 0; blk < blocks; blk++) {
            const int64_t p0 = blk * kBlock;
            const int n = (int)std::min<int64_t>(kBlock, num_pixels - p0);
            for (int k = 0; k < n; k++) {
                float* px = cur + (p0 + k) * 3;
                double row[kCols];
                if (warp) {
                    design_row(px, row);
                    for (int c = 0; c < 3; c++) {
                        double s = 0.0;
                        for (int i = 0; i < kCols; i++) s += row[i] * warp[i * 3 + c];
                        px[c] = (float)std::min(std::max(s, 0.0), 1.0);
                    }
                }
                if (!mine) continue;
                design_row(px, row);
                const int64_t p = p0 + k;
                unsigned live = 0;
                if (!valid || valid[p])
                    for (int c = 0; c < 3; c++)
                        if (unclipped((double)img[p * 3 + c]) && unclipped((double)px[c]) &&
                            unclipped((double)ref[p * 3 + c]))
                            live |= 1u << c;
                for (int i = 0; i < kCols; i++) {
                    r[i][k] = row[i];
                    rz[i][k] = live == 7u ? row[i] : 0.0;
                }
                for (int c = 0; c < 3; c++)
                    wb[c][k] = (live >> c) & 1u ? (double)ref[p * 3 + c] : 0.0;
                if (live != 0u && live != 7u)
                    for (int m = 0; m < kMonos; m++) {
                        const double val = row[mt.a[m]] * row[mt.b[m]];
                        for (int c = 0; c < 3; c++)
                            if ((live >> c) & 1u) mine->part[c][m] += val;
                    }
            }
            if (!mine) continue;
            const int padded = (n + kLanes - 1) / kLanes * kLanes;
            for (int k = n; k < padded; k++) {
                for (int i = 0; i < kCols; i++) r[i][k] = rz[i][k] = 0.0;
                for (int c = 0; c < 3; c++) wb[c][k] = 0.0;
            }
            for (int m = 0; m < kMonos; m++) dot_lanes(rz[mt.a[m]], rz[mt.b[m]], padded, mine->all[m]);
            for (int c = 0; c < 3; c++)
                for (int i = 0; i < kCols; i++) dot_lanes(r[i], wb[c], padded, mine->v[c][i]);
        }
    }
}

}  // namespace

std::vector<float> color_correct(const float* img, const float* ref,
                                 int64_t num_pixels, int C,
                                 int num_iters, float eps) {
    std::vector<float> out;
    color_correct_into(img, ref, num_pixels, C, out, num_iters, eps);
    return out;
}

void color_correct_into(const float* img, const float* ref,
                        int64_t num_pixels, int C, std::vector<float>& out,
                        int num_iters, float eps, const uint8_t* valid_mask) {
    if (C != 3) throw std::invalid_argument("color_correct: RGB images only");
    const MonoTable& mt = mono_table();
    const size_t nv = (size_t)num_pixels * 3;
    out.resize(nv);
    std::memcpy(out.data(), img, nv * sizeof(float));
    const double lo = (double)eps, hi = 1.0 - (double)eps;

    std::vector<CcSums> sums((size_t)max_threads());
    std::vector<double> warp((size_t)kCols * 3), M((size_t)kCols * kCols), v((size_t)kCols);
    for (int it = 0; it < num_iters; it++) {
        cc_pass(out.data(), img, ref, num_pixels, valid_mask, lo, hi,
                it == 0 ? nullptr : warp.data(), &sums);
        for (int c = 0; c < 3; c++) {
            double all[kMonos] = {}, vc[kCols] = {};
            for (const CcSums& s : sums) {             // thread order: reproducible
                for (int m = 0; m < kMonos; m++) {
                    for (int l = 0; l < kLanes; l++) all[m] += s.all[m][l];
                    all[m] += s.part[c][m];
                }
                for (int i = 0; i < kCols; i++)
                    for (int l = 0; l < kLanes; l++) vc[i] += s.v[c][i][l];
            }
            for (int i = 0; i < kCols; i++) {
                for (int j = 0; j < kCols; j++) M[(size_t)i * kCols + j] = all[mt.id[i][j]];
                v[(size_t)i] = vc[i];
            }
            if (!solve_spd(M, v, kCols)) {
                // Degenerate channel: leave it untouched (identity warp).
                std::fill(v.begin(), v.end(), 0.0);
                v[(size_t)(6 + c)] = 1.0;
            }
            for (int i = 0; i < kCols; i++) warp[(size_t)i * 3 + c] = v[(size_t)i];
        }
    }
    if (num_iters > 0)
        cc_pass(out.data(), img, ref, num_pixels, valid_mask, lo, hi, warp.data(), nullptr);
}

}  // namespace spirula
