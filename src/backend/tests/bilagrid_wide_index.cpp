// Self-checking test for bilateral-grid tables past 32-bit cell indexing:
// fp32 past 2^30 cells (4 GiB, the Vulkan indexing rule) and q16 past 2^31.
// Each family samples the table's last grid and the grid straddling the
// boundary; the outputs and gradients must match a small reference table
// holding the same grids at the same 256-cell phase. TV, the fused
// optimizers, the q16 encode and the affine init sweep the whole table.
// Needs ~7 GB of VRAM.
//
//   ./bilagrid_wide_index [fp32_cells] [q16_cells]

#include <kernels/bilagrid/BilagridBindings.h>
#include <engine/EngineInternal.h>
#include <core/Tensor.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <numeric>
#include <random>
#include <string>
#include <vector>

using backend::MemcpyKind;

namespace {

int g_failures = 0;

void check(bool ok, const std::string& what) {
    std::printf("  %s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) g_failures++;
}

template <typename T>
T* dev_alloc(int64_t n) {
    const size_t bytes = ((size_t)n * sizeof(T) + 3) / 4 * 4;
    T* d = (T*)backend::device_malloc(bytes);
    if (!d) {
        std::fprintf(stderr, "out of device memory (%zu bytes)\n", bytes);
        std::exit(2);
    }
    backend::memset_sync(d, 0, bytes);
    return d;
}

template <typename T>
void put(T* d, const std::vector<T>& h) {
    backend::memcpy_sync(d, h.data(), h.size() * sizeof(T),
                         MemcpyKind::HostToDevice);
}

template <typename T>
std::vector<T> get(const T* d, int64_t n) {
    std::vector<T> h((size_t)n);
    backend::memcpy_sync(h.data(), d, (size_t)n * sizeof(T),
                         MemcpyKind::DeviceToHost);
    return h;
}

float max_diff(const std::vector<float>& a, const std::vector<float>& b) {
    float m = 0.0f;
    for (size_t i = 0; i < a.size(); i++) {
        const float d = std::fabs(a[i] - b[i]);
        m = std::isfinite(d) ? std::max(m, d) : INFINITY;
    }
    return m;
}

float max_abs(const std::vector<float>& a) {
    float m = 0.0f;
    for (float v : a) m = std::max(m, std::fabs(v));
    return m;
}

struct Rng {
    std::mt19937 rng;
    explicit Rng(uint32_t seed) : rng(seed) {}
    float uf(float lo, float hi) {
        return lo + (hi - lo) * (float)(rng() & 0xffffff) / 16777215.0f;
    }
    std::vector<float> vec(int64_t n, float lo, float hi) {
        std::vector<float> v((size_t)n);
        for (auto& x : v) x = uf(lo, hi);
        return v;
    }
    // A pixel gradient whose first half is exactly zero, as a mask leaves it.
    std::vector<float> vgrad(int64_t n, float lo, float hi) {
        std::vector<float> v = vec(n, lo, hi);
        std::fill(v.begin(), v.begin() + n / 2, 0.0f);
        return v;
    }
};

// A [N, cells] table in fp32 or q16 over `cap` allocated cells.
struct Table {
    bool vq = false;
    int64_t cap = 0;
    float* fp32 = nullptr;
    uint16_t* q16 = nullptr;
    float2* bounds = nullptr;

    BilagridReader reader() const {
        return vq ? BilagridReader::from_q16(q16, bounds) : BilagridReader(fp32);
    }
    void alloc(bool q, int64_t cells) {
        vq = q;
        cap = cells;
        if (vq) {
            q16 = dev_alloc<uint16_t>(cap);
            bounds = dev_alloc<float2>((cap + 255) / 256);
        } else {
            fp32 = dev_alloc<float>(cap);
        }
    }
    void release() {
        backend::device_free(fp32);
        backend::device_free(q16);
        backend::device_free(bounds);
        fp32 = nullptr; q16 = nullptr; bounds = nullptr;
    }
};

// One grid's contents: fp32 values, or q16 codes for the whole 256-cell
// blocks it touches plus their bounds. A block the grid only partly covers
// gets lo = 0, so the neighbours' zero codes decode to 0.
struct GridData {
    std::vector<float> fp32;
    std::vector<uint16_t> codes;
    std::vector<float2> bounds;
};

GridData make_grid_data(Rng& r, bool vq, int64_t base, int64_t cells) {
    GridData d;
    if (!vq) {
        d.fp32 = r.vec(cells, -1.0f, 1.0f);
        return d;
    }
    const int64_t b0 = base / 256, b1 = (base + cells - 1) / 256;
    d.codes.assign((size_t)(b1 - b0 + 1) * 256, 0);
    for (int64_t c = base; c < base + cells; c++)
        d.codes[(size_t)(c - b0 * 256)] = (uint16_t)(r.rng() & 0xffff);
    for (int64_t b = b0; b <= b1; b++) {
        const bool whole = b * 256 >= base && (b + 1) * 256 <= base + cells;
        const float lo = whole ? r.uf(-1.0f, 0.0f) : 0.0f;
        d.bounds.push_back(float2{lo, lo + r.uf(0.1f, 1.0f)});
    }
    return d;
}

void write_grid(Table& t, int64_t base, const GridData& d) {
    if (!t.vq) {
        put(t.fp32 + base, d.fp32);
        return;
    }
    put(t.q16 + base / 256 * 256, d.codes);
    put(t.bounds + base / 256, d.bounds);
}

void clear_grid(Table& t, int64_t base, int64_t cells) {
    if (!t.vq) {
        backend::memset_sync(t.fp32 + base, 0, (size_t)cells * 4);
        return;
    }
    const int64_t b0 = base / 256, b1 = (base + cells - 1) / 256;
    backend::memset_sync(t.q16 + b0 * 256, 0, (size_t)(b1 - b0 + 1) * 512);
    backend::memset_sync(t.bounds + b0, 0, (size_t)(b1 - b0 + 1) * 8);
}

// The grid's decoded values.
std::vector<float> read_grid(const Table& t, int64_t base, int64_t cells,
                             float* code_step) {
    if (!t.vq) {
        *code_step = 0.0f;
        return get(t.fp32 + base, cells);
    }
    const int64_t b0 = base / 256, b1 = (base + cells - 1) / 256;
    std::vector<uint16_t> q = get(t.q16 + b0 * 256, (b1 - b0 + 1) * 256);
    std::vector<float2> mm = get(t.bounds + b0, b1 - b0 + 1);
    std::vector<float> v((size_t)cells);
    *code_step = 0.0f;
    for (const float2& m : mm)
        *code_step = std::max(*code_step, (m.y - m.x) / 65535.0f);
    for (int64_t c = 0; c < cells; c++) {
        const int64_t g = base + c;
        const float2 m = mm[(size_t)(g / 256 - b0)];
        v[(size_t)c] = m.x + (m.y - m.x) * ((float)q[(size_t)(g - b0 * 256)] *
                                            (1.0f / 65535.0f));
    }
    return v;
}

struct Family {
    const char* name;
    int C;
};
const Family kFamilies[] = {
    {"affine", 12}, {"ppisp", 9}, {"loglinear", 9}, {"depth", 2}, {"normal", 3},
};

struct Shape {
    int L, H, W;
};

// Two images of this size, and their pixel buffers.
struct Images {
    int h, w;
    float* in3 = nullptr;     // rgb or normal, [2, h, w, 3]
    float* depth = nullptr;   // [2, h, w]
    float* vout3 = nullptr;
    float* vout1 = nullptr;
    void make(Rng& r, int hh, int ww) {
        h = hh; w = ww;
        const int64_t n = 2ll * h * w;
        in3 = dev_alloc<float>(n * 3);
        put(in3, r.vec(n * 3, 0.05f, 0.95f));
        depth = dev_alloc<float>(n);
        put(depth, r.vec(n, 0.2f, 5.0f));
        vout3 = dev_alloc<float>(n * 3);
        put(vout3, r.vgrad(n * 3, -1.0f, 1.0f));
        vout1 = dev_alloc<float>(n);
        put(vout1, r.vgrad(n, -1.0f, 1.0f));
    }
    void release() {
        for (float* p : {in3, depth, vout3, vout1}) backend::device_free(p);
    }
};

// Outputs of one family's sampler calls on one table.
struct Outputs {
    std::vector<std::vector<float>> exact, atomic;
};

Outputs run_family(const Family& f, const Shape& s, const Table& t,
                   const float* scalars, const int* cams, const Images& im,
                   int tile) {
    const BilagridReader br = t.reader();
    const int L = s.L, H = s.H, W = s.W, h = im.h, w = im.w;
    const int64_t pix = 2ll * h * w;
    const int64_t gcells = (int64_t)L * H * W * f.C;
    const auto st = backend::kDefaultStream;
    const std::string n = f.name;
    Outputs o;
    float* out = dev_alloc<float>(pix * 3);
    float* vin = dev_alloc<float>(pix * 3);
    float* vgrid = dev_alloc<float>(2 * gcells);
    auto take = [&](bool fwd, bool has_vin) {
        if (fwd) o.exact.push_back(get(out, pix * (n == "depth" ? 1 : 3)));
        if (has_vin) o.exact.push_back(get(vin, pix * 3));
        if (!fwd) o.atomic.push_back(get(vgrid, 2 * gcells));
        backend::memset_sync(out, 0, (size_t)pix * 12);
        backend::memset_sync(vin, 0, (size_t)pix * 12);
        backend::memset_sync(vgrid, 0, (size_t)gcells * 8);
    };
    const PixelPtr rgb(im.in3);
    const PixelOut po(out);
    if (n == "affine") {
        bilagrid_uniform_sample_forward(br, rgb, po, 2, L, H, W, h, w, st, cams);
        take(true, false);
        bilagrid_uniform_sample_backward_v1(br, rgb, im.vout3, vgrid, vin, 2, L,
                                            H, W, h, w, tile, st, cams);
        take(false, true);
        bilagrid_uniform_sample_backward_v2(br, rgb, im.vout3, vgrid, vin, 2, L,
                                            H, W, h, w, st, cams);
        take(false, true);
    } else if (n == "ppisp") {
        bilagrid_ppisp_uniform_sample_forward(br, rgb, po, 2, L, H, W, h, w, st,
                                              cams);
        take(true, false);
        bilagrid_ppisp_uniform_sample_backward_v1(br, rgb, im.vout3, vgrid, vin,
                                                  2, L, H, W, h, w, tile, st,
                                                  cams);
        take(false, true);
        bilagrid_ppisp_uniform_sample_backward_v2(br, rgb, im.vout3, vgrid, vin,
                                                  2, L, H, W, h, w, st, cams);
        take(false, true);
    } else if (n == "loglinear") {
        bilagrid_loglinear_uniform_sample_forward(br, rgb, po, 2, L, H, W, h, w,
                                                  st, cams);
        take(true, false);
        bilagrid_loglinear_uniform_sample_backward_v1(br, rgb, im.vout3, vgrid,
                                                      vin, 2, L, H, W, h, w,
                                                      tile, st, cams);
        take(false, true);
        bilagrid_loglinear_uniform_sample_backward_v2(br, rgb, im.vout3, vgrid,
                                                      vin, 2, L, H, W, h, w, st,
                                                      cams);
        take(false, true);
    } else if (n == "depth") {
        bilagrid_depth_uniform_sample_forward(br, im.depth, scalars, out, 2, L,
                                              H, W, h, w, st, cams);
        take(true, false);
        // Without v_depth a large image takes the tile kernel.
        bilagrid_depth_uniform_sample_backward_v1(br, im.depth, scalars,
                                                  im.vout1, vgrid, nullptr, 2,
                                                  L, H, W, h, w, tile, st, cams);
        take(false, false);
        bilagrid_depth_uniform_sample_backward_v1(br, im.depth, scalars,
                                                  im.vout1, vgrid, vin, 2, L, H,
                                                  W, h, w, tile, st, cams);
        o.exact.push_back(get(vin, pix));
        take(false, false);
        bilagrid_depth_uniform_sample_backward_v2(br, im.depth, scalars,
                                                  im.vout1, vgrid, 2, L, H, W,
                                                  h, w, st, cams);
        take(false, false);
    } else {
        bilagrid_normal_uniform_sample_forward(br, im.in3, out, 2, L, H, W, h,
                                               w, st, cams);
        take(true, false);
        bilagrid_normal_uniform_sample_backward_v1(br, im.in3, im.vout3, vgrid,
                                                   nullptr, 2, L, H, W, h, w,
                                                   tile, st, cams);
        take(false, false);
        bilagrid_normal_uniform_sample_backward_v1(br, im.in3, im.vout3, vgrid,
                                                   vin, 2, L, H, W, h, w, tile,
                                                   st, cams);
        take(false, true);
        bilagrid_normal_uniform_sample_backward_v2(br, im.in3, im.vout3, vgrid,
                                                   2, L, H, W, h, w, st, cams);
        take(false, false);
    }
    backend::device_free(out);
    backend::device_free(vin);
    backend::device_free(vgrid);
    return o;
}

void compare(const Outputs& a, const Outputs& b, const std::string& what) {
    bool ok = a.exact.size() == b.exact.size() &&
              a.atomic.size() == b.atomic.size();
    float worst = 0.0f;
    for (size_t i = 0; ok && i < a.exact.size(); i++)
        worst = std::max(worst, max_diff(a.exact[i], b.exact[i]));
    ok = ok && worst == 0.0f;
    float worst_atomic = 0.0f;
    for (size_t i = 0; ok && i < a.atomic.size(); i++) {
        const float tol = 1e-5f * std::max(max_abs(b.atomic[i]), 1.0f);
        const float d = max_diff(a.atomic[i], b.atomic[i]);
        worst_atomic = std::max(worst_atomic, d);
        ok = ok && d <= tol && max_abs(b.atomic[i]) > 0.0f;
    }
    char buf[160];
    std::snprintf(buf, sizeof(buf), "%s (exact diff %g, gradient diff %g)",
                  what.c_str(), worst, worst_atomic);
    check(ok, buf);
}

// The two sampled grids of an N-grid table, and the reference table's copies.
struct Placement {
    int64_t N;
    int g[2];      // last grid, and the one straddling `boundary`
    int g_s[2];    // the reference's, at the same 256-cell phase
};

Placement place(int64_t cap, int64_t gcells, int64_t boundary) {
    const int64_t align = 256 / std::gcd<int64_t>(gcells, 256);
    Placement p;
    // A whole number of codec blocks, so the last grid's last block is whole.
    p.N = cap / gcells / align * align;
    p.g[0] = (int)(p.N - 1);
    p.g[1] = (int)std::min<int64_t>(boundary / gcells, p.N - 3);
    p.g_s[0] = 256 + p.g[0] % 256;
    p.g_s[1] = 768 + p.g[1] % 256;
    return p;
}
constexpr int kRefGrids = 1280;

void test_samplers(Table& wide, Table& ref, int64_t boundary, Rng& r) {
    const Shape shapes[] = {{8, 8, 8}, {5, 7, 9}};
    Images imgs[2];
    imgs[0].make(r, 112, 128);  // the tile kernels' image size
    imgs[1].make(r, 29, 37);
    for (const Shape& s : shapes) {
        for (const Family& f : kFamilies) {
            const int64_t gcells = (int64_t)s.L * s.H * s.W * f.C;
            const Placement p = place(wide.cap, gcells, boundary);
            GridData d[2];
            for (int k = 0; k < 2; k++) {
                d[k] = make_grid_data(r, wide.vq, p.g[k] * gcells, gcells);
                write_grid(wide, p.g[k] * gcells, d[k]);
                write_grid(ref, p.g_s[k] * gcells, d[k]);
            }
            float* sc_wide = dev_alloc<float>(p.N);
            float* sc_ref = dev_alloc<float>(kRefGrids);
            for (int k = 0; k < 2; k++) {
                const std::vector<float> v = {0.5f + 0.25f * k};
                put(sc_wide + p.g[k], v);
                put(sc_ref + p.g_s[k], v);
            }
            int* cams_wide = dev_alloc<int>(2);
            int* cams_ref = dev_alloc<int>(2);
            put(cams_wide, std::vector<int>{p.g[0], p.g[1]});
            put(cams_ref, std::vector<int>{p.g_s[0], p.g_s[1]});
            for (const Images& im : imgs) {
                for (int tile : {4, 5}) {
                    const Outputs a = run_family(f, s, wide, sc_wide, cams_wide,
                                                 im, tile);
                    const Outputs b = run_family(f, s, ref, sc_ref,
                                                 cams_ref, im, tile);
                    char what[160];
                    std::snprintf(what, sizeof(what),
                                  "%s %dx%dx%d grids %d,%d of %lld, %dx%d, tile %d",
                                  f.name, s.L, s.H, s.W, p.g[0], p.g[1],
                                  (long long)p.N, im.w, im.h, tile);
                    compare(a, b, what);
                }
            }
            for (int k = 0; k < 2; k++) {
                clear_grid(wide, p.g[k] * gcells, gcells);
                clear_grid(ref, p.g_s[k] * gcells, gcells);
            }
            for (void* q : {(void*)sc_wide, (void*)sc_ref, (void*)cams_wide,
                            (void*)cams_ref})
                backend::device_free(q);
        }
    }
    for (Images& im : imgs) im.release();
}

// TV and one optimizer step of each kind over the whole table, against the
// reference: other grids stay zero, so both sweeps see the same grids.
void test_sweeps(Table& wide, Table& ref, int64_t boundary, Rng& r) {
    const Shape s = {5, 7, 9};
    const int C = 9;
    const int64_t gcells = (int64_t)s.L * s.H * s.W * C;
    const Placement p = place(wide.cap, gcells, boundary);
    GridData d[2];
    for (int k = 0; k < 2; k++)
        d[k] = make_grid_data(r, wide.vq, p.g[k] * gcells, gcells);
    auto load = [&] {
        for (int k = 0; k < 2; k++) {
            write_grid(wide, p.g[k] * gcells, d[k]);
            write_grid(ref, p.g_s[k] * gcells, d[k]);
        }
    };
    load();
    const auto st = backend::kDefaultStream;

    float* tv = dev_alloc<float>(2);
    tv_loss_forward(wide.reader(), tv, (int)p.N, C, s.L, s.H, s.W, st);
    tv_loss_forward(ref.reader(), tv + 1, kRefGrids, C, s.L, s.H, s.W, st);
    std::vector<float> tvh = get(tv, 2);
    backend::device_free(tv);
    const double tv_wide = (double)tvh[0] * p.N, tv_ref = (double)tvh[1] * kRefGrids;
    char buf[160];
    std::snprintf(buf, sizeof(buf), "tv forward over %lld grids (%g vs %g)",
                  (long long)p.N, tv_wide, tv_ref);
    check(tv_ref > 0.0 && std::fabs(tv_wide - tv_ref) <= 1e-4 * tv_ref, buf);

    float* grad = dev_alloc<float>(2 * gcells);
    put(grad, r.vec(2 * gcells, -1.0f, 1.0f));
    int* cams_wide = dev_alloc<int>(2);
    int* cams_ref = dev_alloc<int>(2);
    put(cams_wide, std::vector<int>{p.g[0], p.g[1]});
    put(cams_ref, std::vector<int>{p.g_s[0], p.g_s[1]});
    // tv_weight / (6 N) is the same power of two on both tables.
    const float tv_scale = 1.0f / 64.0f, lr = 1e-3f;

    struct Optim {
        const char* name;
        bool adagrad;
        int bits;
    };
    std::vector<float> before[2];
    for (int k = 0; k < 2; k++) {
        float unused = 0.0f;
        before[k] = read_grid(wide, p.g[k] * gcells, gcells, &unused);
    }
    for (const Optim& o : {Optim{"adam 4-bit", false, 4},
                           Optim{"adagrad 4-bit", true, 4},
                           Optim{"adagrad 8-bit", true, 8}}) {
        std::vector<float> got[2][2];
        float step[2][2];
        for (int which = 0; which < 2; which++) {
            Table& t = which == 0 ? wide : ref;
            const int64_t n = which == 0 ? p.N : kRefGrids;
            const int64_t cells = n * gcells;
            const int64_t blocks = (cells + 255) / 256;
            const int64_t state_bytes =
                o.adagrad ? (cells * o.bits + 7) / 8 : cells * o.bits / 4;
            uint8_t* packed = dev_alloc<uint8_t>(state_bytes);
            void* qb = o.adagrad ? (void*)dev_alloc<float2>(blocks)
                                 : (void*)dev_alloc<float4>(blocks);
            const float tvw = tv_scale * 6.0f * (float)n;
            const int* cams = which == 0 ? cams_wide : cams_ref;
            if (o.adagrad)
                fused_bilagrid_tv_adagrad(
                    t.fp32, t.q16, t.bounds, nullptr, packed, (float2*)qb,
                    grad, cams, (int)n, 2, C, s.L, s.H, s.W, lr, tvw, 1.0f,
                    true, o.bits, t.vq, st);
            else
                fused_bilagrid_tv_adam(
                    t.fp32, t.q16, t.bounds, nullptr, nullptr, packed,
                    (float4*)qb, grad, cams, (int)n, 2, C, s.L, s.H, s.W, lr,
                    tvw, 1.0f, 1, true, o.bits, t.vq, st);
            const int* g = which == 0 ? p.g : p.g_s;
            for (int k = 0; k < 2; k++)
                got[which][k] = read_grid(t, g[k] * gcells, gcells, &step[which][k]);
            backend::device_free(packed);
            backend::device_free(qb);
        }
        for (int k = 0; k < 2; k++) {
            // A wrong gradient row moves cells by ~2 lr, far past this.
            const float moved = max_diff(got[0][k], before[k]);
            const float tol = 1e-6f + 2.0f * std::max(step[0][k], step[1][k]);
            const float diff = max_diff(got[0][k], got[1][k]);
            std::snprintf(buf, sizeof(buf), "%s step, grid %d (diff %g, tol %g)",
                          o.name, p.g[k], diff, tol);
            check(diff <= tol && moved >= 0.5f * lr, buf);
        }
        load();
    }
    for (int k = 0; k < 2; k++) {
        clear_grid(wide, p.g[k] * gcells, gcells);
        clear_grid(ref, p.g_s[k] * gcells, gcells);
    }
    for (void* q : {(void*)grad, (void*)cams_wide, (void*)cams_ref})
        backend::device_free(q);
}

// Affine identity init and the q16 encode over the whole fp32 table.
void test_init_encode(Table& wide) {
    const int L = 8, H = 8, W = 8;
    const int64_t cells = (int64_t)L * H * W;
    const int64_t N = wide.cap / (cells * 12);
    bilagrid_affine_identity_init(wide.fp32, (int)N, L, H, W,
                                  backend::kDefaultStream);
    bool ok = true;
    const int64_t g_mid = std::min(((int64_t)1 << 30) / (cells * 12), N - 1);
    for (int64_t g : {(int64_t)0, g_mid, N - 1}) {
        std::vector<float> v = get(wide.fp32 + (g * cells + cells - 1) * 12, 12);
        for (int ci = 0; ci < 12; ci++)
            ok = ok && v[ci] == ((ci == 0 || ci == 5 || ci == 10) ? 1.0f : 0.0f);
    }
    check(ok, "affine identity init over " + std::to_string(N) + " grids");

    const int64_t total = N * cells * 12;
    uint16_t* q16 = dev_alloc<uint16_t>(total);
    float2* bounds = dev_alloc<float2>((total + 255) / 256);
    bilagrid_encode_q16_launch(wide.fp32, q16, bounds, total,
                               backend::kDefaultStream);
    ok = true;
    const int64_t b_mid = std::min(((int64_t)1 << 30) / 256, (total - 1) / 256);
    for (int64_t b : {(int64_t)0, b_mid, (total - 1) / 256}) {
        std::vector<float2> mm = get(bounds + b, 1);
        std::vector<uint16_t> q = get(q16 + b * 256, 256);
        ok = ok && mm[0].x == 0.0f && mm[0].y == 1.0f;
        for (int64_t j = 0; j < 256; j++) {
            const int64_t ci = (b * 256 + j) % 12;
            ok = ok && q[(size_t)j] ==
                           ((ci == 0 || ci == 5 || ci == 10) ? 65535 : 0);
        }
    }
    check(ok, "q16 encode over " + std::to_string(total) + " cells");
    backend::device_free(q16);
    backend::device_free(bounds);
    backend::memset_sync(wide.fp32, 0, (size_t)wide.cap * 4);
}

}  // namespace

int main(int argc, char** argv) {
    const int64_t fp32_cells = argc > 1 ? std::atoll(argv[1])
                                        : ((int64_t)1 << 30) + ((int64_t)1 << 26);
    const int64_t q16_cells = argc > 2 ? std::atoll(argv[2])
                                       : ((int64_t)1 << 31) + ((int64_t)1 << 27);
    Rng r(1234);
    for (bool vq : {false, true}) {
        const int64_t cap = vq ? q16_cells : fp32_cells;
        // The Vulkan 4 GiB rule binds fp32 at 2^30 cells; q16 past int32.
        const int64_t boundary = vq ? ((int64_t)1 << 31) : ((int64_t)1 << 30);
        std::printf("%s table of %lld cells\n", vq ? "q16" : "fp32",
                    (long long)cap);
        Table wide, ref;
        wide.alloc(vq, cap);
        ref.alloc(vq, (int64_t)kRefGrids * 8 * 8 * 8 * 12);
        if (!vq) test_init_encode(wide);
        test_samplers(wide, ref, boundary, r);
        test_sweeps(wide, ref, boundary, r);
        // Nothing may have wrapped onto the start of the table.
        float step = 0.0f;
        std::vector<float> head = read_grid(wide, 0, 1 << 16, &step);
        check(max_abs(head) == 0.0f, "table head untouched");
        wide.release();
        ref.release();
    }
    const char* err = backend::last_error();
    if (err) {
        std::printf("backend error: %s\n", err);
        g_failures++;
    }
    std::printf("%s (%d failures)\n", g_failures ? "FAILED" : "PASSED",
                g_failures);
    return g_failures ? 1 : 0;
}
