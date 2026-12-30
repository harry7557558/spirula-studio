// CloudRegistration.cpp -- see CloudRegistration.h.

#include "data/CloudRegistration.h"

#include "core/HardwareThreads.h"
#include "core/SceneAlign.h"
#include "data/Knn.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <unordered_map>
#include <vector>

namespace spirula {

namespace {

constexpr double kPi = 3.14159265358979323846;

// Lengths below are in units of a cloud's own radius: the median distance of
// its points from their middle. Both kinds of model spend points on what the
// photos were taken of, so that follows the subject and not the background.
constexpr int kFinePoints = 16000;
constexpr int kCoarsePoints = 2500;
// Unrelated scenes reach an overlap of 0.19 and right answers start at 0.25;
// a runner-up elsewhere that is nearly as good means the shape fits both ways.
constexpr double kMinOverlap = 0.23, kMinMargin = 1.1;
constexpr float kReach = 12.0f;       // points past this many radii are dropped

// ---------------------------------------------------------------------------
// Clouds
// ---------------------------------------------------------------------------

using Points = std::vector<float>;    // [n, 3]

int64_t size_of(const Points& p) { return (int64_t)p.size() / 3; }

float median_of(std::vector<float>& v) {
    const auto mid = v.begin() + (ptrdiff_t)(v.size() / 2);
    std::nth_element(v.begin(), mid, v.end());
    return *mid;
}

// Size of the details worth telling apart at `p`: past the subject it grows
// with distance, as the precision of a reconstruction does.
float coarseness(const float p[3]) {
    return std::max(1.0f, std::sqrt(p[0]*p[0] + p[1]*p[1] + p[2]*p[2]));
}

// One centroid per occupied voxel, in order of first appearance: equal weight
// to equal area, whatever a kind of model spends its points on.
Points thin(const Points& p, float voxel, bool graded = true) {
    struct Cell { float x = 0, y = 0, z = 0; int n = 0; };
    std::unordered_map<uint64_t, uint32_t> index;
    std::vector<Cell> cells;
    index.reserve((size_t)size_of(p));
    for (size_t i = 0; i + 2 < p.size(); i += 3) {
        const int level = graded ? (int)std::log2(coarseness(&p[i])) : 0;
        const float inv = 1.0f / (voxel * (float)(1 << level));
        uint64_t key = (uint64_t)level;
        for (int k = 0; k < 3; k++) {
            const float c = std::clamp(std::floor(p[i + (size_t)k] * inv), -524287.0f, 524287.0f);
            key = key << 20 | (uint64_t)((int64_t)c + 524288);
        }
        const auto [it, fresh] = index.try_emplace(key, (uint32_t)cells.size());
        if (fresh) cells.emplace_back();
        Cell& c = cells[it->second];
        c.x += p[i]; c.y += p[i+1]; c.z += p[i+2]; c.n++;
    }
    Points out;
    out.reserve(cells.size() * 3);
    for (const Cell& c : cells)
        for (float v : {c.x, c.y, c.z}) out.push_back(v / (float)c.n);
    return out;
}

// The finest thinning that leaves at most `target` points.
Points thin_to(const Points& p, int64_t target, float voxel) {
    Points out = thin(p, voxel);
    while (size_of(out) > target) {
        voxel *= (float)std::clamp(std::sqrt((double)size_of(out) / (double)target), 1.05, 2.0);
        out = thin(p, voxel);
    }
    return out;
}

struct Level {
    Points xyz;
    std::vector<float> cov;           // per point: xx xy xz yy yz zz
    std::unique_ptr<knn::KdTree3> tree;
};

struct Cloud {
    Level fine, coarse;               // normalized: (p - centre) / radius
    std::vector<align::Plane> planes;
    std::vector<Points> levels;       // evenly thinned, for the search
    Sim3 to_norm;
    double radius = 0;
};

bool centre_and_radius(const Points& p, double c[3], double& r) {
    const int64_t n = size_of(p);
    if (n < 32) return false;
    std::vector<float> v((size_t)n);
    for (int k = 0; k < 3; k++) {
        for (int64_t i = 0; i < n; i++) v[(size_t)i] = p[(size_t)(i*3 + k)];
        c[k] = median_of(v);
    }
    for (int64_t i = 0; i < n; i++) {
        double d2 = 0;
        for (int k = 0; k < 3; k++) {
            const double d = p[(size_t)(i*3 + k)] - c[k];
            d2 += d * d;
        }
        v[(size_t)i] = (float)std::sqrt(d2);
    }
    r = median_of(v);
    return r > 1e-20;
}

// Covariance of each point's neighbourhood, scaled to a largest eigenvalue of
// one: thin across a surface, round in foliage.
void index_level(Level& c) {
    constexpr int kNeighbours = 12;
    const int64_t n = size_of(c.xyz);
    c.tree = std::make_unique<knn::KdTree3>(c.xyz.data(), n);
    c.cov.assign((size_t)n * 6, 0.0f);
    const int threads = omp_threads();
#pragma omp parallel for schedule(static, 256) num_threads(threads)
    for (int64_t i = 0; i < n; i++) {
        float d2[kNeighbours];
        int32_t idx[kNeighbours];
        const float* q = &c.xyz[(size_t)i * 3];
        const int m = c.tree->query(q, -1, kNeighbours, d2, idx);
        double mean[3] = {0, 0, 0}, A[6] = {0, 0, 0, 0, 0, 0};
        for (int j = 0; j < m; j++)
            for (int k = 0; k < 3; k++) mean[k] += c.xyz[(size_t)idx[j]*3 + k] / (double)m;
        for (int j = 0; j < m; j++) {
            double d[3];
            for (int k = 0; k < 3; k++) d[k] = c.xyz[(size_t)idx[j]*3 + k] - mean[k];
            A[0] += d[0]*d[0]; A[1] += d[0]*d[1]; A[2] += d[0]*d[2];
            A[3] += d[1]*d[1]; A[4] += d[1]*d[2]; A[5] += d[2]*d[2];
        }
        const double tr = std::max(A[0] + A[3] + A[5], 1e-20);
        // The floor is what a flat patch's noise is taken to be.
        for (int k = 0; k < 6; k++)
            c.cov[(size_t)i*6 + k] = (float)(2.0 * A[k] / tr + (k == 0 || k == 3 || k == 5 ? 0.02 : 0.0));
    }
}

// The cloud evenly thinned to a run of doubling voxel sizes, each sorted from
// the middle outwards so that a window takes a prefix of it.
constexpr int kLevels = 7;
constexpr float kLevelVoxel = 0.05f;

std::vector<Points> thinned_levels(const Points& p) {
    std::vector<Points> out;
    for (int l = 0; l < kLevels; l++) {
        Points t = thin(l ? out.back() : p, kLevelVoxel * (float)(1 << l), false);
        std::vector<std::array<float, 4>> v;
        for (size_t i = 0; i < t.size(); i += 3)
            v.push_back({t[i]*t[i] + t[i+1]*t[i+1] + t[i+2]*t[i+2], t[i], t[i+1], t[i+2]});
        std::sort(v.begin(), v.end());
        for (size_t i = 0; i < v.size(); i++) std::copy(&v[i][1], &v[i][1] + 3, &t[i * 3]);
        out.push_back(std::move(t));
    }
    return out;
}

// Up to four surfaces, largest first. A thick or uneven ground is found again
// a little above or below itself; those are one.
std::vector<align::Plane> distinct_planes(const Points& p) {
    const std::vector<double> d(p.begin(), p.end());
    std::vector<align::Plane> out;
    for (const align::Plane& f : align::find_planes(d.data(), size_of(p), 0.05, 8, 0.02)) {
        const bool seen = std::any_of(out.begin(), out.end(), [&f](const align::Plane& o) {
            const double c = f.n[0]*o.n[0] + f.n[1]*o.n[1] + f.n[2]*o.n[2];
            return std::fabs(c) > 0.94 && std::fabs(f.d - (c > 0 ? o.d : -o.d)) < 0.3;
        });
        if (!seen) out.push_back(f);
        if (out.size() >= 4) break;
    }
    return out;
}

bool prepare(const float* xyz, int64_t n, Cloud& out) {
    constexpr int64_t kMaxRead = 100000;
    const int64_t step = std::max<int64_t>(1, n / kMaxRead);
    double origin[3] = {0, 0, 0};
    Points raw;
    raw.reserve((size_t)(n / step + 1) * 3);
    for (int64_t i = 0; i < n; i += step) {
        const float* p = xyz + i*3;
        if (!std::isfinite(p[0]) || !std::isfinite(p[1]) || !std::isfinite(p[2])) continue;
        if (raw.empty()) for (int k = 0; k < 3; k++) origin[k] = p[k];
        for (int k = 0; k < 3; k++) raw.push_back((float)(p[k] - origin[k]));
    }
    double c[3], r;
    if (!centre_and_radius(raw, c, r)) return false;
    Points norm;
    norm.reserve(raw.size());
    for (size_t i = 0; i < raw.size(); i += 3) {
        float q[3];
        for (int k = 0; k < 3; k++) q[k] = (float)((raw[i + (size_t)k] - c[k]) / r);
        if (coarseness(q) < kReach) norm.insert(norm.end(), q, q + 3);
    }
    out.radius = r;
    out.to_norm.s = 1.0 / r;
    for (int k = 0; k < 3; k++) out.to_norm.t[k] = -(origin[k] + c[k]) / r;
    out.fine.xyz = thin_to(norm, kFinePoints, 0.01f);
    out.coarse.xyz = thin_to(out.fine.xyz, kCoarsePoints, 0.05f);
    if (size_of(out.coarse.xyz) < 32) return false;
    index_level(out.fine);
    index_level(out.coarse);
    out.planes = distinct_planes(out.fine.xyz);
    out.levels = thinned_levels(out.fine.xyz);
    return true;
}

// ---------------------------------------------------------------------------
// Global search: a top-down correlation per (plane pair, scale, yaw)
// ---------------------------------------------------------------------------

template <int N>
using Image = std::array<float, (size_t)N * N>;

template <int N>
struct Twiddles {
    float re[N], im[N];               // stage of half-length h at [h, 2h)
    Twiddles() {
        re[0] = 1; im[0] = 0;
        for (int h = 1; h < N; h *= 2)
            for (int j = 0; j < h; j++) {
                re[h + j] = (float)std::cos(-kPi * j / h);
                im[h + j] = (float)std::sin(-kPi * j / h);
            }
    }
};

// Transforms down the columns, all of them at once so the inner loop is a
// vector one. Forward leaves bit-reversed order and backward takes it, so
// neither has to permute.
template <int N>
void fft_columns(Image<N>& re, Image<N>& im, bool backward) {
    static const Twiddles<N> tw;
    for (int h = backward ? 1 : N / 2; h >= 1 && h < N; h = backward ? h * 2 : h / 2)
        for (int base = 0; base < N; base += 2 * h)
            for (int j = 0; j < h; j++) {
                const float wr = tw.re[h + j], wi = backward ? -tw.im[h + j] : tw.im[h + j];
                float* ar = &re[(size_t)(base + j) * N];
                float* ai = &im[(size_t)(base + j) * N];
                float* br = ar + (size_t)h * N;
                float* bi = ai + (size_t)h * N;
                if (backward) {
                    for (int c = 0; c < N; c++) {
                        const float tr = br[c]*wr - bi[c]*wi, ti = br[c]*wi + bi[c]*wr;
                        br[c] = ar[c] - tr; bi[c] = ai[c] - ti;
                        ar[c] += tr;        ai[c] += ti;
                    }
                } else {
                    for (int c = 0; c < N; c++) {
                        const float dr = ar[c] - br[c], di = ai[c] - bi[c];
                        ar[c] += br[c]; ai[c] += bi[c];
                        br[c] = dr*wr - di*wi; bi[c] = dr*wi + di*wr;
                    }
                }
            }
}

template <int N>
void transpose(Image<N>& m) {
    for (size_t r = 0; r < N; r++)
        for (size_t c = r + 1; c < N; c++) std::swap(m[r*N + c], m[c*N + r]);
}

template <int N>
void fft2(Image<N>& re, Image<N>& im, bool backward) {
    fft_columns<N>(re, im, backward);
    transpose<N>(re); transpose<N>(im);
    fft_columns<N>(re, im, backward);
}

// A cloud stood on a plane: its thinned levels, z up.
struct Upright {
    int level_for(float voxel) const {
        return std::clamp((int)std::lround(std::log2(voxel / kLevelVoxel)), finest, kLevels - 1);
    }
    int finest = 0;                   // the levels below are empty
    Sim3 to_plane;                    // normalized cloud -> plane frame
    struct { std::vector<float> x, y, z, r; } level[kLevels];
};

Upright stand_on(const std::vector<Points>& levels, const double normal[3], double d, int finest = 0) {
    Upright u;
    u.finest = finest;
    const double up[3] = {0, 0, 1};
    align::rotation_between(normal, up, u.to_plane.R);
    u.to_plane.t[2] = d;
    for (int l = finest; l < kLevels; l++) {
        auto& o = u.level[l];
        const Points& p = levels[(size_t)l];
        for (size_t i = 0; i < p.size(); i += 3) {
            const double q[3] = {p[i], p[i+1], p[i+2]};
            double v[3];
            u.to_plane.apply(q, v);
            o.x.push_back((float)v[0]); o.y.push_back((float)v[1]); o.z.push_back((float)v[2]);
            o.r.push_back(std::sqrt(p[i]*p[i] + p[i+1]*p[i+1] + p[i+2]*p[i+2]));
        }
    }
    return u;
}

// What the plan needs of a cloud at one scale and window: grid coordinates
// before the yaw, and each point's value. Height is the phase, so equal
// heights add up in the correlation and unequal ones cancel.
struct Plan {
    std::vector<float> x, y, re, im;
};

template <int N>
Plan make_plan(const Upright& u, float scale, float window) {
    const float cell = 2.0f * window / N;
    const auto& l = u.level[u.level_for(cell / scale)];
    const size_t n = (size_t)(std::upper_bound(l.r.begin(), l.r.end(), 1.5f * window / scale) - l.r.begin());
    Plan p;
    p.x.resize(n); p.y.resize(n); p.re.resize(n); p.im.resize(n);
    for (size_t i = 0; i < n; i++) {
        p.x[i] = l.x[i] * scale / cell;
        p.y[i] = l.y[i] * scale / cell;
        const float h = l.z[i] * scale / window;
        // The plane itself is a disc that looks the same from every yaw.
        const float w = 1.0f - 0.85f * std::exp(-h * h / (2.0f * 0.02f * 0.02f));
        const float a = (float)kPi * 0.8f * std::tanh(3.0f * h);
        p.re[i] = w * std::cos(a);
        p.im[i] = w * std::sin(a);
    }
    return p;
}

template <int N>
void draw(const Plan& p, float yaw, Image<N>& re, Image<N>& im) {
    re.fill(0.0f);
    im.fill(0.0f);
    std::array<uint16_t, (size_t)N * N> count{};
    const float c = std::cos(yaw), s = std::sin(yaw);
    for (size_t i = 0; i < p.x.size(); i++) {
        const float gx = c * p.x[i] - s * p.y[i] + N / 2;
        const float gy = s * p.x[i] + c * p.y[i] + N / 2;
        if (!(gx >= 0 && gy >= 0 && gx < N && gy < N)) continue;
        const size_t at = (size_t)gy * N + (size_t)gx;
        re[at] += p.re[i];
        im[at] += p.im[i];
        count[at]++;
    }
    for (size_t i = 0; i < re.size(); i++) {
        if (count[i] < 2) continue;
        const float w = 1.0f / std::sqrt((float)count[i]);
        re[i] *= w;
        im[i] *= w;
    }
}

struct Candidate {
    double score = -1.0;
    Sim3 T;                           // normalized src -> normalized dst
    int stance = 0, window = 0;
    float yaw = 0, log_scale = 0;
};

// Which way up each cloud is taken to be: indices into `src` and `dst`.
struct Stances {
    std::vector<Upright> src, dst;
    std::vector<std::array<int, 2>> pairs;
};

constexpr float kWindows[] = {2.5f, 5.0f, 10.0f};
constexpr int kNumWindows = 3;

constexpr float kPass = 2.0f;         // cycles across the window

template <int N>
struct Correlator {
    const Stances& st;
    std::vector<Image<N>> re, im;     // spectrum per dst stance and window
    Image<N> pass;

    explicit Correlator(const Stances& s) : st(s) {
        // What is large on the scale of the window is mostly where the cloud
        // ends, which two partial captures do not share.
        for (int r = 0; r < N; r++)
            for (int c = 0; c < N; c++) {
                const float fr = frequency(r), fc = frequency(c);
                pass[(size_t)(r * N + c)] = 1.0f - std::exp(-(fr*fr + fc*fc) / (2.0f * kPass * kPass));
            }
        for (const Upright& u : s.dst)
            for (float w : kWindows) {
                re.emplace_back();
                im.emplace_back();
                draw<N>(make_plan<N>(u, 1.0f, w), 0.0f, re.back(), im.back());
                fft2<N>(re.back(), im.back(), false);
                normalize(re.back(), im.back());
            }
    }

    // Of a row or column in the order the forward transform leaves them.
    static float frequency(int at) {
        int f = 0;
        for (int bit = 1, from = N / 2; from; bit <<= 1, from >>= 1)
            if (at & bit) f += from;
        return (float)std::min(f, N - f);
    }

    // Filtered, and to unit norm; the transform is N times one that keeps it.
    void normalize(Image<N>& r, Image<N>& i) const {
        constexpr size_t kLanes = 16;     // a sum compilers may vectorize
        float part[kLanes] = {}, sum = 0.0f;
        for (size_t k = 0; k < (size_t)N * N; k += kLanes)
            for (size_t j = 0; j < kLanes; j++) {
                const float a = r[k + j] * pass[k + j], b = i[k + j] * pass[k + j];
                r[k + j] = a;
                i[k + j] = b;
                part[j] += a*a + b*b;
            }
        for (float v : part) sum += v;
        const float inv = sum > 0 ? (float)N / std::sqrt(sum) : 0.0f;
        for (size_t k = 0; k < (size_t)N * N; k++) { r[k] *= inv; i[k] *= inv; }
    }

    void score(const Plan& plan, Candidate& c) const {
        const std::array<int, 2>& pair = st.pairs[(size_t)c.stance];
        const size_t at_dst = (size_t)(pair[1] * kNumWindows + c.window);
        const Image<N> &Dr = re[at_dst], &Di = im[at_dst];
        Image<N> r, i;
        draw<N>(plan, c.yaw, r, i);
        fft2<N>(r, i, false);
        normalize(r, i);
        for (size_t k = 0; k < (size_t)N * N; k++) {
            const float a = r[k], b = i[k];
            r[k] = a * Dr[k] + b * Di[k];
            i[k] = a * Di[k] - b * Dr[k];
        }
        fft2<N>(r, i, true);
        const size_t at = (size_t)(std::max_element(r.begin(), r.end()) - r.begin());
        int sx = (int)(at % N), sy = (int)(at / N);
        if (sx >= N / 2) sx -= N;
        if (sy >= N / 2) sy -= N;
        c.score = r[at] / (N * N);
        const double cell = 2.0 * kWindows[c.window] / N;
        Sim3 flat;
        flat.s = std::exp(c.log_scale);
        flat.R[0] = flat.R[4] = std::cos(c.yaw);
        flat.R[3] = std::sin(c.yaw);
        flat.R[1] = -flat.R[3];
        flat.t[0] = sx * cell;
        flat.t[1] = sy * cell;
        c.T = st.dst[(size_t)pair[1]].to_plane.inverse() * flat * st.src[(size_t)pair[0]].to_plane;
    }
};

void best_first(std::vector<Candidate>& c) {
    std::stable_sort(c.begin(), c.end(),
                     [](const Candidate& a, const Candidate& b) { return a.score > b.score; });
}

// How far apart two placements put the same cloud, in radii of
// that cloud as the first one leaves it.
double apart(const Sim3& a, const Sim3& b) {
    double worst = 0;
    for (int i = 0; i < 6; i++) {
        double p[3] = {0, 0, 0}, x[3], y[3], d2 = 0;
        p[i / 2] = i % 2 ? 1.0 : -1.0;
        a.apply(p, x);
        b.apply(p, y);
        for (int k = 0; k < 3; k++) d2 += (x[k] - y[k]) * (x[k] - y[k]);
        worst = std::max(worst, std::sqrt(d2));
    }
    return worst / a.s;
}

// The `keep` best of each window: scores of different windows do not compare.
std::vector<Candidate> peaks(std::vector<Candidate>& hits, size_t keep, double gap) {
    best_first(hits);
    std::vector<Candidate> out;
    size_t kept[kNumWindows] = {};
    int looked_at[kNumWindows] = {};
    for (const Candidate& h : hits) {
        if (kept[h.window] >= keep || looked_at[h.window]++ > 3000) continue;
        const bool seen = std::any_of(out.begin(), out.end(), [&](const Candidate& o) {
            return o.window == h.window && apart(o.T, h.T) < gap;
        });
        if (seen) continue;
        out.push_back(h);
        kept[h.window]++;
    }
    return out;
}

struct ScaleRange {
    float mid = 0.0f, half = 0.0f;    // of log(scale)
};

std::vector<Candidate> search(const Stances& st, ScaleRange range, const std::atomic<bool>* cancel) {
    constexpr int kYaws = 36;
    constexpr float kYawStep = (float)(2.0 * kPi / kYaws), kScaleStep = 0.12f;
    const int side = (int)std::ceil(range.half / kScaleStep), n_scales = 2 * side + 1;
    const int threads = omp_threads();

    const Correlator<32> rough(st);
    const int n_jobs = (int)st.pairs.size() * n_scales * kNumWindows;
    std::vector<Candidate> hits((size_t)n_jobs * kYaws);
#pragma omp parallel for schedule(dynamic, 4) num_threads(threads)
    for (int job = 0; job < n_jobs; job++) {
        if (cancel && cancel->load()) continue;
        Candidate c;
        c.window = job % kNumWindows;
        c.log_scale = range.mid + kScaleStep * (float)(job / kNumWindows % n_scales - side);
        c.stance = job / kNumWindows / n_scales;
        const Plan plan = make_plan<32>(st.src[(size_t)st.pairs[(size_t)c.stance][0]],
                                        std::exp(c.log_scale), kWindows[c.window]);
        for (int y = 0; y < kYaws; y++) {
            c.yaw = kYawStep * (float)y;
            rough.score(plan, c);
            hits[(size_t)job * kYaws + (size_t)y] = c;
        }
    }
    std::vector<Candidate> top = peaks(hits, 80, 0.25);

    const Correlator<64> sharp(st);
    const int n_top = (int)top.size();
#pragma omp parallel for schedule(dynamic) num_threads(threads)
    for (int i = 0; i < n_top; i++) {
        if (cancel && cancel->load()) continue;
        const Candidate from = top[(size_t)i];
        Candidate best;
        for (int s = range.half > 0 ? -1 : 0; s <= (range.half > 0 ? 1 : 0); s++) {
            Candidate c = from;
            c.log_scale += (float)s * kScaleStep / 2;
            const Plan plan = make_plan<64>(st.src[(size_t)st.pairs[(size_t)c.stance][0]],
                                            std::exp(c.log_scale), kWindows[c.window]);
            for (int y = -1; y <= 1; y++) {
                c.yaw = from.yaw + kYawStep / 2 * (float)y;
                sharp.score(plan, c);
                if (c.score > best.score) best = c;
            }
        }
        top[(size_t)i] = best;
    }
    return peaks(top, 20, 0.15);
}

// Each large surface of one on each of the other, either side up.
Stances stances_on_planes(const Cloud& src, const Cloud& dst) {
    Stances st;
    for (const align::Plane& p : src.planes)
        for (double sign : {1.0, -1.0}) {
            const double n[3] = {sign * p.n[0], sign * p.n[1], sign * p.n[2]};
            st.src.push_back(stand_on(src.levels, n, sign * p.d));
        }
    for (size_t j = 0; j < dst.planes.size() && j < 2; j++)
        st.dst.push_back(stand_on(dst.levels, dst.planes[j].n, dst.planes[j].d));
    for (int i = 0; i < (int)st.src.size(); i++)
        for (int j = 0; j < (int)st.dst.size(); j++) st.pairs.push_back({i, j});
    return st;
}

// Every way up, about 15 degrees apart, for models that share no surface.
// Heights are then from the middle of each.
Stances stances_all_round(const Cloud& src, const Cloud& dst) {
    constexpr int kDirections = 200, kFinest = 1;
    Stances st;
    const double up[3] = {0, 0, 1};
    st.dst.push_back(stand_on(dst.levels, up, 0.0, kFinest));
    for (int i = 0; i < kDirections; i++) {
        const double z = 1.0 - (2.0 * i + 1.0) / kDirections, r = std::sqrt(1.0 - z * z);
        const double a = kPi * (3.0 - std::sqrt(5.0)) * i;
        const double n[3] = {r * std::cos(a), r * std::sin(a), z};
        st.src.push_back(stand_on(src.levels, n, 0.0, kFinest));
        st.pairs.push_back({i, 0});
    }
    return st;
}

// ---------------------------------------------------------------------------
// Refinement
// ---------------------------------------------------------------------------

struct Match {
    float p[3], q[3];                 // src point under T, and its dst point
    float M[6];                       // inverse of the two covariances' sum
    float w;
};

// 1 where two neighbourhoods have the same shape and lie the same way, down to
// 0 for surfaces that cross at right angles.
double alike(const Sim3& T, const float s[6], const float d[6]) {
    const double S[9] = {s[0], s[1], s[2], s[1], s[3], s[4], s[2], s[4], s[5]};
    const double D[9] = {d[0], d[1], d[2], d[1], d[3], d[4], d[2], d[4], d[5]};
    double dot = 0, ss = 0, dd = 0;
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 3; c++) {
            double v = 0;
            for (int a = 0; a < 3; a++)
                for (int b = 0; b < 3; b++) v += T.R[r*3+a] * S[a*3+b] * T.R[c*3+b];
            dot += v * D[r*3+c];
            ss += S[r*3+c] * S[r*3+c];
            dd += D[r*3+c] * D[r*3+c];
        }
    return std::clamp(2.0 * dot / std::sqrt(ss * dd) - 1.0, 0.0, 1.0);
}

bool invert_sym3(const double a[6], float out[6]) {
    const double c0 = a[3]*a[5] - a[4]*a[4], c1 = a[2]*a[4] - a[1]*a[5],
                 c2 = a[1]*a[4] - a[2]*a[3];
    const double det = a[0]*c0 + a[1]*c1 + a[2]*c2;
    if (!(det > 1e-12)) return false;
    out[0] = (float)(c0 / det); out[1] = (float)(c1 / det); out[2] = (float)(c2 / det);
    out[3] = (float)((a[0]*a[5] - a[2]*a[2]) / det);
    out[4] = (float)((a[1]*a[2] - a[0]*a[4]) / det);
    out[5] = (float)((a[0]*a[3] - a[1]*a[1]) / det);
    return true;
}

// How much a distance at this pair of places may be off, relative to one at the
// subject: the stricter of the two clouds' opinions, in dst's units.
double tolerance(const Sim3& T, const float in_src[3], const float in_dst[3]) {
    return std::min((double)coarseness(in_dst), T.s * coarseness(in_src));
}

// `from` query points against the other cloud's tree. `forward`: from src.
void match(const Level& src, const Level& dst, const Sim3& T, bool forward,
           const Points& from, const std::vector<int32_t>& from_fine, double sigma,
           bool focus, std::vector<Match>& out, int threads) {
    const Sim3 M = forward ? T : T.inverse();
    const Level& to = forward ? dst : src;
    const int64_t n = size_of(from);
    const size_t at = out.size();
    out.resize(at + (size_t)n);
#pragma omp parallel for schedule(static, 256) num_threads(threads) if (threads > 1)
    for (int64_t i = 0; i < n; i++) {
        Match& m = out[at + (size_t)i];
        m.w = 0.0f;
        const float* f = &from[(size_t)i * 3];
        const double fd[3] = {f[0], f[1], f[2]};
        double moved[3];
        M.apply(fd, moved);
        const float q[3] = {(float)moved[0], (float)moved[1], (float)moved[2]};
        // Both in dst's units, like everything compared here.
        const double far_off = tolerance(T, forward ? f : q, forward ? q : f);
        const double sg = sigma * far_off, unit = forward ? 1.0 : T.s;
        float d2;
        const int32_t j = to.tree->nearest_within(q, (float)(9.0 * sg * sg / (unit * unit)), &d2);
        if (j < 0) continue;
        const double e2 = d2 * unit * unit;
        const float* t = &to.xyz[(size_t)j * 3];
        const int32_t si = forward ? from_fine[(size_t)i] : j;
        const int32_t di = forward ? j : from_fine[(size_t)i];
        const double sp[3] = {forward ? f[0] : t[0], forward ? f[1] : t[1], forward ? f[2] : t[2]};
        double p[3];
        T.apply(sp, p);
        for (int k = 0; k < 3; k++) {
            m.p[k] = (float)p[k];
            m.q[k] = forward ? t[k] : f[k];
        }
        const float *cs = &src.cov[(size_t)si * 6], *cd = &dst.cov[(size_t)di * 6];
        const double S[9] = {cs[0], cs[1], cs[2], cs[1], cs[3], cs[4], cs[2], cs[4], cs[5]};
        double RS[9], A[6];
        for (int r = 0; r < 3; r++)
            for (int c = 0; c < 3; c++)
                RS[r*3+c] = T.R[r*3]*S[c] + T.R[r*3+1]*S[3+c] + T.R[r*3+2]*S[6+c];
        for (int r = 0, k = 0; r < 3; r++)
            for (int c = r; c < 3; c++, k++)
                A[k] = RS[r*3]*T.R[c*3] + RS[r*3+1]*T.R[c*3+1] + RS[r*3+2]*T.R[c*3+2] + cd[k];
        if (!invert_sym3(A, m.M)) continue;
        const double g = sg * sg / (sg * sg + e2);
        m.w = (float)(g * g / (far_off * far_off * (focus ? far_off * far_off : 1.0)));
    }
}

bool solve(double H[7][7], double b[7], int n, double x[7]) {
    for (int i = 0; i < n; i++) H[i][i] *= 1.0 + 1e-6;
    double L[7][7] = {};
    for (int i = 0; i < n; i++)
        for (int j = 0; j <= i; j++) {
            double v = H[i][j];
            for (int k = 0; k < j; k++) v -= L[i][k] * L[j][k];
            if (i == j) {
                if (!(v > 1e-12)) return false;
                L[i][i] = std::sqrt(v);
            } else {
                L[i][j] = v / L[j][j];
            }
        }
    for (int i = 0; i < n; i++) {
        x[i] = b[i];
        for (int k = 0; k < i; k++) x[i] -= L[i][k] * x[k];
        x[i] /= L[i][i];
    }
    for (int i = n - 1; i >= 0; i--) {
        for (int k = i + 1; k < n; k++) x[i] -= L[k][i] * x[k];
        x[i] /= L[i][i];
    }
    return true;
}

// Plane-to-plane ICP: a match may slide along its surface, so points sampled
// at different places on one surface do not pull the scale.
struct Refiner {
    const Level &src, &dst;
    bool scale;
    Points from_src, from_dst;
    std::vector<int32_t> src_idx, dst_idx;

    Refiner(const Level& s, const Level& d, bool estimate_scale, int64_t points)
        : src(s), dst(d), scale(estimate_scale) {
        pick(s.xyz, points, from_src, src_idx);
        pick(d.xyz, points, from_dst, dst_idx);
    }
    static void pick(const Points& p, int64_t want, Points& out, std::vector<int32_t>& idx) {
        const int64_t n = size_of(p), m = std::min(n, want);
        for (int64_t i = 0; i < m; i++) {
            const int64_t k = i * n / m;
            idx.push_back((int32_t)k);
            out.insert(out.end(), p.begin() + k*3, p.begin() + k*3 + 3);
        }
    }

    // `focus` lets the subject decide: a background may be bent against it.
    static constexpr double kAnneal = 1.4;
    void run(Sim3& T, double sigma0, double sigma1, int iterations, bool focus,
             int threads, std::vector<Match>& scratch) const {
        for (int it = 0; it < iterations; it++) {
            const double f = iterations > 1 ? (double)it / (iterations - 1) : 1.0;
            const double sigma = sigma0 * std::pow(sigma1 / sigma0, std::min(1.0, f * kAnneal));
            scratch.clear();
            match(src, dst, T, true, from_src, src_idx, sigma, focus, scratch, threads);
            const size_t n_forward = scratch.size();
            match(src, dst, T, false, from_dst, dst_idx, sigma, focus, scratch, threads);
            double H[7][7] = {}, b[7] = {};
            // Each direction counts the same, however many points it has.
            for (int side = 0; side < 2; side++) {
                double Hs[7][7] = {}, bs[7] = {}, sum = 0;
                for (size_t i = side ? n_forward : 0; i < (side ? scratch.size() : n_forward); i++) {
                    const Match& m = scratch[i];
                    if (!(m.w > 0)) continue;
                    add(m, Hs, bs);
                    sum += m.w;
                }
                if (!(sum > 6.0)) return;
                for (int r = 0; r < 7; r++) {
                    b[r] += bs[r] / sum;
                    for (int c = 0; c < 7; c++) H[r][c] += Hs[r][c] / sum;
                }
            }
            double x[7] = {};
            if (!solve(H, b, scale ? 7 : 6, x)) return;
            const double angle = std::sqrt(x[0]*x[0] + x[1]*x[1] + x[2]*x[2]);
            const double origin[3] = {0, 0, 0};
            Sim3 step;
            if (angle > 1e-12) {
                const double axis[3] = {x[0]/angle, x[1]/angle, x[2]/angle};
                step = Sim3::rotation_about(axis, std::min(angle, 0.3), origin);
            }
            step.s = scale ? std::exp(std::clamp(x[6], -0.15, 0.15)) : 1.0;
            for (int k = 0; k < 3; k++) step.t[k] = x[3 + k];
            T = step * T;
            T.orthonormalize();
            const double moved = angle + std::fabs(x[6]) + std::fabs(x[3]) + std::fabs(x[4]) + std::fabs(x[5]);
            if (f * kAnneal >= 1.0 && moved < 0.01 * sigma1) return;
        }
    }

private:
    // Residual q - p for the update (rotation, translation, log scale).
    static void add(const Match& m, double H[7][7], double b[7]) {
        const double x = m.p[0], y = m.p[1], z = m.p[2];
        const double J[3][7] = {{0, z, -y, 1, 0, 0, x}, {-z, 0, x, 0, 1, 0, y}, {y, -x, 0, 0, 0, 1, z}};
        const double e[3] = {m.q[0] - x, m.q[1] - y, m.q[2] - z};
        const double W[3][3] = {{m.M[0], m.M[1], m.M[2]}, {m.M[1], m.M[3], m.M[4]}, {m.M[2], m.M[4], m.M[5]}};
        double WJ[3][7];
        for (int r = 0; r < 3; r++)
            for (int c = 0; c < 7; c++)
                WJ[r][c] = m.w * (W[r][0]*J[0][c] + W[r][1]*J[1][c] + W[r][2]*J[2][c]);
        for (int r = 0; r < 7; r++) {
            for (int c = 0; c < 7; c++)
                H[r][c] += J[0][r]*WJ[0][c] + J[1][r]*WJ[1][c] + J[2][r]*WJ[2][c];
            b[r] += e[0]*WJ[0][r] + e[1]*WJ[1][r] + e[2]*WJ[2][r];
        }
    }

public:
    // Fraction of each surface that has the other's within about `tau`; the
    // geometric mean, so neither can win by shrinking into a corner of the other.
    double overlap(const Sim3& T, double tau) const {
        double part[2];
        for (int side = 0; side < 2; side++) {
            const Sim3 M = side ? T.inverse() : T;
            const Points& from = side ? from_dst : from_src;
            const Level& to = side ? src : dst;
            double sum = 0;
            for (size_t i = 0; i < from.size(); i += 3) {
                const double f[3] = {from[i], from[i+1], from[i+2]};
                double m[3];
                M.apply(f, m);
                const float q[3] = {(float)m[0], (float)m[1], (float)m[2]};
                const double tol = tau * tolerance(T, side ? q : &from[i], side ? &from[i] : q) / (side ? T.s : 1.0);
                float d2;
                const int32_t j = to.tree->nearest_within(q, (float)(9.0 * tol * tol), &d2);
                if (j < 0) continue;
                const int32_t own = side ? dst_idx[i / 3] : src_idx[i / 3];
                sum += std::exp(-0.5 * d2 / (tol * tol)) *
                       alike(T, &src.cov[(size_t)(side ? j : own) * 6], &dst.cov[(size_t)(side ? own : j) * 6]);
            }
            part[side] = sum / std::max<double>(1.0, (double)size_of(from));
        }
        return std::sqrt(part[0] * part[1]);
    }
};

// Best first, one of each group that converged to the same place.
void rank(std::vector<Candidate>& c, size_t keep) {
    best_first(c);
    std::vector<Candidate> out;
    for (const Candidate& h : c) {
        if (out.size() >= keep) break;
        if (std::none_of(out.begin(), out.end(), [&h](const Candidate& o) { return apart(o.T, h.T) < 0.15; }))
            out.push_back(h);
    }
    c.swap(out);
}

// `per_window` widens the first matches with the window a candidate came from.
void refine_all(const Refiner& r, std::vector<Candidate>& c, int iterations, double per_window,
                double sigma1, double tau, const std::atomic<bool>* cancel) {
    const int threads = omp_threads(), n = (int)c.size();
#pragma omp parallel for schedule(dynamic) num_threads(threads)
    for (int i = 0; i < n; i++) {
        if (cancel && cancel->load()) continue;
        std::vector<Match> scratch;
        const double sigma0 = std::max(0.04, per_window * kWindows[c[(size_t)i].window]);
        r.run(c[(size_t)i].T, sigma0, sigma1, iterations, false, 1, scratch);
        c[(size_t)i].score = r.overlap(c[(size_t)i].T, tau);
    }
}

}  // namespace

RegisterResult register_clouds(const float* src_xyz, int64_t n_src,
                               const float* dst_xyz, int64_t n_dst,
                               const RegisterOptions& opt) {
    RegisterResult res;
    auto cancelled = [&opt] { return opt.cancel && opt.cancel->load(); };
    Cloud src, dst;
    if (!src_xyz || !dst_xyz || !prepare(src_xyz, n_src, src) || cancelled() ||
        !prepare(dst_xyz, n_dst, dst) || cancelled())
        return res;

    ScaleRange range;
    if (opt.estimate_scale) range.half = 2.0f;
    else range.mid = (float)std::log(src.radius / dst.radius);

    const Refiner coarse(src.coarse, dst.coarse, opt.estimate_scale, 1200);
    const Refiner medium(src.fine, dst.fine, opt.estimate_scale, 4000);
    auto place = [&](const Stances& st, ScaleRange within) {
        std::vector<Candidate> c = search(st, within, opt.cancel);
        refine_all(coarse, c, 20, 0.06, 0.04, 0.04, opt.cancel);
        rank(c, 8);
        refine_all(medium, c, 40, 0, 0.015, 0.02, opt.cancel);
        rank(c, 2);
        return c;
    };
    std::vector<Candidate> c = place(stances_on_planes(src, dst), range);
    if (cancelled()) return res;
    if (c.empty() || c[0].score < kMinOverlap) {
        range.half = std::min(range.half, 0.6f);
        for (const Candidate& h : place(stances_all_round(src, dst), range)) c.push_back(h);
        rank(c, 2);
    }
    if (c.empty() || cancelled()) return res;

    const Refiner full(src.fine, dst.fine, opt.estimate_scale, kFinePoints);
    std::vector<Match> scratch;
    full.run(c[0].T, 0.015, 0.008, 12, true, omp_threads(), scratch);
    res.overlap = c[0].score;
    res.T = dst.to_norm.inverse() * c[0].T * src.to_norm;
    if (!opt.estimate_scale) res.T.s = 1.0;
    res.ok = !cancelled() && c[0].score >= kMinOverlap &&
             (c.size() < 2 || c[0].score >= kMinMargin * c[1].score);
    return res;
}

std::vector<float> surface_samples(const std::vector<std::array<float, 3>>& vertices,
                                   const std::vector<std::array<int, 3>>& faces, int64_t count) {
    std::vector<float> out;
    const int64_t n = (int64_t)faces.size();
    if (n == 0 || count <= 0) return out;
    out.reserve((size_t)count * 3);
    // Low-discrepancy: neither patterned on a regular mesh nor random.
    uint32_t drawn = 0;
    auto sample = [&](int64_t f) {
        double u = std::fmod(0.5 + 0.7548776662466927 * ++drawn, 1.0);
        double v = std::fmod(0.5 + 0.5698402909980532 * drawn, 1.0);
        if (u + v > 1.0) { u = 1.0 - u; v = 1.0 - v; }
        const auto& t = faces[(size_t)f];
        for (size_t k = 0; k < 3; k++) {
            const double a = vertices[(size_t)t[0]][k], b = vertices[(size_t)t[1]][k], c = vertices[(size_t)t[2]][k];
            out.push_back((float)(a + u * (b - a) + v * (c - a)));
        }
    };
    const int64_t by_face = count - count / 4;
    for (int64_t i = 0; i < by_face; i++) sample(i * n / by_face);

    std::vector<double> area((size_t)n);
    double total = 0.0;
    for (int64_t f = 0; f < n; f++) {
        const auto& t = faces[(size_t)f];
        double e[2][3];
        for (size_t k = 0; k < 3; k++) {
            e[0][k] = (double)vertices[(size_t)t[1]][k] - vertices[(size_t)t[0]][k];
            e[1][k] = (double)vertices[(size_t)t[2]][k] - vertices[(size_t)t[0]][k];
        }
        const double x = e[0][1]*e[1][2] - e[0][2]*e[1][1], y = e[0][2]*e[1][0] - e[0][0]*e[1][2],
                     z = e[0][0]*e[1][1] - e[0][1]*e[1][0];
        const double a = std::sqrt(x*x + y*y + z*z);
        total += std::isfinite(a) ? a : 0.0;
        area[(size_t)f] = total;
    }
    if (!(total > 0.0)) return out;
    const int64_t by_area = count / 4;
    for (int64_t i = 0, f = 0; i < by_area; i++) {
        const double at = ((double)i + 0.5) / (double)by_area * total;
        while (f + 1 < n && area[(size_t)f] < at) f++;
        sample(f);
    }
    return out;
}

}  // namespace spirula
