/*
 * OccupancyEvaluator.cpp
 *
 * Host orchestration behind Meshing.h's OccupancyEvaluator: uploads and
 * activates the Gaussians, builds the LBVH over their support, picks the
 * camera subset, and drives the occupancy / bisection / color / visibility
 * queries.
 *
 * PORTABLE. Every device call goes through mesh/MeshingDevice.h (kernels) and
 * backend/api/BackendRuntime.h (allocation, copies, sort), so this file is the
 * ONE copy of the orchestration and both backends run it. The kernels
 * themselves are mesh/Meshing.cu (CUDA) and backend/vulkan/kernels/Meshing.cpp
 * (Vulkan).
 */

#include "mesh/Meshing.h"
#include "mesh/Delaunay3D.h"
#include "mesh/MeshLog.h"
#include "mesh/MeshStages.h"
#include "mesh/MeshingDevice.h"
#include "mesh/MeshingRaster.h"

#include "core/CameraModel.h"     // kCameraDistortionParams (portable spelling)
#include "core/Env.h"
#include "core/HardwareThreads.h"
#include "core/HostMemory.h"
#include "core/SubmitBudget.h"

#include "backend/api/BackendRuntime.h"
#include "backend/common/SortScan.h"

#include <algorithm>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace meshing {

namespace mmsg = spirula::i18n::msg::mesh;

std::string camera_models_summary(const int* models, int C) {
    std::string out;
    for (int m : std::set<int>(models, models + C))
        out += (out.empty() ? "" : "/") +
               std::string(camera_model_to_string((CameraModelType)m));
    return out;
}

void sync_checked(const char* stage) {
    backend::device_synchronize();
    if (const char* err = backend::last_error())
        throw std::runtime_error(std::string("meshing: GPU error during ") +
                                 stage + ": " + err);
}

namespace {

// Largest point range one occupancy / bisection / color launch covers. Windows
// resets the GPU when one runs past TdrDelay (2 s by default); the static field
// measured ~37 ns/point on an RTX 5070, and 9M splats make 63M points.
constexpr int kPointsPerLaunch = 1 << 19;

// fn(first, count) over [0, n) in ranges of at most `chunk`, checking each.
// Ranges start at 1/16 of it and grow as the budget learns the device: a
// chunk is 19 ms on an RTX 5070 and can be seconds on an iGPU.
template <typename Fn>
void for_ranges(int n, int chunk, const char* stage, Fn&& fn) {
    chunk = std::max(chunk, 1);
    spirula::SubmitBudget budget;
    for (int i = 0; i < n;) {
        const int m = (int)std::min<int64_t>(n - i, budget.chunk(chunk / 16, chunk));
        const auto t0 = std::chrono::steady_clock::now();
        fn(i, m);
        sync_checked(stage);
        budget.record(m, std::chrono::duration<double>(
                             std::chrono::steady_clock::now() - t0).count());
        i += m;
    }
}

// Owning device allocation. The meshing pipeline's buffers are one-shot
// (allocated at construction, freed with the evaluator), so they go straight
// to the backend allocator rather than through DevicePool -- which exists to
// recycle per-iteration training scratch, a pattern nothing here has.
template <typename T>
struct DBuf {
    T* p = nullptr;
    DBuf() = default;
    explicit DBuf(size_t n) { alloc(n); }
    DBuf(const DBuf&) = delete;
    DBuf& operator=(const DBuf&) = delete;
    ~DBuf() { reset(); }

    void alloc(size_t n) {
        reset();
        if (n == 0) return;
        p = (T*)backend::device_malloc_checked(n * sizeof(T), "meshing");
    }
    void reset() {
        if (p) backend::device_free(p);
        p = nullptr;
    }
    T* get() const { return p; }
    operator T*() const { return p; }
};

template <typename T>
void upload(T* dst, const T* src, size_t n) {
    if (n == 0) return;
    backend::memcpy_sync(dst, src, n * sizeof(T),
                         backend::MemcpyKind::HostToDevice);
}
template <typename T>
void download(T* dst, const T* src, size_t n) {
    if (n == 0) return;
    backend::memcpy_sync(dst, src, n * sizeof(T),
                         backend::MemcpyKind::DeviceToHost);
}

// ---------------------------------------------------------------------------
// Pick k representative cameras out of C.
//
// For small k, uniform-interval (file-order) sampling clusters poorly and is
// order-dependent. Instead run k-means (farthest-point seeding + Lloyd) on the
// camera centers and return the MEDOID of each cluster -- the real camera
// nearest the centroid. Medoids (not centroids) matter: averaging cameras that
// surround an object lands near the object center, a useless ray origin.
// Returns the selected positions interleaved (xyz), up to k of them.
// ---------------------------------------------------------------------------
std::vector<float> select_cameras_kmeans(
    const float* cam, int C, int k, int iters = 25,
    std::vector<int>* out_idx = nullptr
) {
    auto d2 = [&](int a, const float* c) {
        float dx = cam[3*a]-c[0], dy = cam[3*a+1]-c[1], dz = cam[3*a+2]-c[2];
        return dx*dx + dy*dy + dz*dz;
    };
    std::vector<float> cen(3 * k);
    // farthest-point (k-center greedy) seeding -- deterministic, good spread
    std::vector<float> mind(C, 1e30f);
    int pick = 0;
    for (int j = 0; j < k; ++j) {
        cen[3*j] = cam[3*pick]; cen[3*j+1] = cam[3*pick+1]; cen[3*j+2] = cam[3*pick+2];
        float best = -1.0f; int bi = 0;
        for (int c = 0; c < C; ++c) {
            float dd = d2(c, &cen[3*j]);
            if (dd < mind[c]) mind[c] = dd;
            if (mind[c] > best) { best = mind[c]; bi = c; }
        }
        pick = bi;
    }
    // Lloyd iterations
    std::vector<int> assign(C, 0);
    for (int it = 0; it < iters; ++it) {
        bool changed = false;
        for (int c = 0; c < C; ++c) {
            int best = 0; float bd = 1e30f;
            for (int j = 0; j < k; ++j) {
                float dd = d2(c, &cen[3*j]);
                if (dd < bd) { bd = dd; best = j; }
            }
            if (assign[c] != best) { assign[c] = best; changed = true; }
        }
        std::vector<double> sum(3 * k, 0.0);
        std::vector<int> cnt(k, 0);
        for (int c = 0; c < C; ++c) {
            int j = assign[c];
            sum[3*j] += cam[3*c]; sum[3*j+1] += cam[3*c+1]; sum[3*j+2] += cam[3*c+2];
            ++cnt[j];
        }
        for (int j = 0; j < k; ++j)
            if (cnt[j] > 0)
                for (int a = 0; a < 3; ++a) cen[3*j+a] = (float)(sum[3*j+a] / cnt[j]);
        if (!changed) break;
    }
    // medoid per non-empty cluster
    std::vector<int> medoid(k, -1);
    std::vector<float> mbest(k, 1e30f);
    for (int c = 0; c < C; ++c) {
        int j = assign[c];
        float dd = d2(c, &cen[3*j]);
        if (dd < mbest[j]) { mbest[j] = dd; medoid[j] = c; }
    }
    std::vector<float> out;
    for (int j = 0; j < k; ++j)
        if (medoid[j] >= 0) {
            int c = medoid[j];
            out.push_back(cam[3*c]); out.push_back(cam[3*c+1]); out.push_back(cam[3*c+2]);
            if (out_idx) out_idx->push_back(c);
        }
    return out;
}

}  // namespace

int64_t camera_loop_points(size_t bytes, size_t fixed, int64_t least) {
    const char* forced = spirula::env("MESH_LOOP_MB");
    if (forced && std::atof(forced) > 0)
        return std::max<int64_t>((int64_t)(std::atof(forced) * 1048576.0 / (double)bytes),
                                 kPointsPerLaunch);
    const backend::MemoryUsage m = backend::memory_usage();
    if (!m.has_total || !m.has_used) return least;
    uint64_t free = m.total_bytes > m.used_bytes ? m.total_bytes - m.used_bytes : 0;
    if (m.has_commit) free = std::min(free, m.commit_free_bytes);
    // Any other kind of device holds its buffers in the host's memory: what is
    // free of that, or a quarter of it all where the host does not say (macOS).
    const char* type = backend::device_info(backend::device_current()).type;
    if (!type || std::strcmp(type, "discrete") != 0) {
        const uint64_t host = spirula::availableRamBytes();
        free = std::min<uint64_t>(free, host > 0 ? host : spirula::totalRamBytes() / 4);
    }
    const uint64_t room = free > fixed ? (free - fixed) / 2 : 0;
    // the CUDA samplers index xyz as 3 * i in an int
    return std::max(least, std::min<int64_t>((int64_t)(room / bytes), INT_MAX / 3));
}

// Points a host buffer stages between the device and a per-edge walk: 12 MiB of xyz.
constexpr size_t kStagePoints = (size_t)1 << 20;

void bisection_points(const float* lo, const float* hi, int step, float* out) {
    float L[1 << (kBisectionStepsPerLoop - 1)][3], H[1 << (kBisectionStepsPerLoop - 1)][3];
    for (int a = 0; a < 3; ++a) { L[0][a] = lo[a]; H[0][a] = hi[a]; }
    int count = 1;
    for (int t = 0; t < step; ++t, count *= 2)
        for (int j = count - 1; j >= 0; --j)
            for (int a = 0; a < 3; ++a) {
                const float m = 0.5f * (L[j][a] + H[j][a]);
                L[2*j+1][a] = m; H[2*j+1][a] = H[j][a];
                L[2*j][a] = L[j][a]; H[2*j][a] = m;
            }
    for (int j = 0; j < count; ++j)
        for (int a = 0; a < 3; ++a) out[3*j+a] = 0.5f * (L[j][a] + H[j][a]);
}

// The density term joins the cameras' field only for Gaussians with volume: a
// disc's density is solid at its centre sample alone, an island on the mesh
// (docs/notes/mesh-field.md). Thinnest over widest sigma; full weight from here.
constexpr float kSolidThickness = 0.05f;

// ---------------------------------------------------------------------------
// Impl
// ---------------------------------------------------------------------------
struct OccupancyEvaluator::Impl {
    MeshingConfig cfg;
    int N = 0;

    DBuf<float3> mean, ax0, ax1, ax2, invs2, gcol;
    DBuf<float> opac, radius, k2;
    DBuf<float> opac_solid;   // opacity scaled down for flat Gaussians (kSolidThickness)
    DBuf<int> valid;

    DBuf<int> kept;
    int num_kept = 0;

    // LBVH
    DBuf<float3> leafMin, leafMax, nodeAABB;
    DBuf<int2> internal;

    DBuf<float3> campos;
    int num_cameras = 0;

    // Camera intrinsics for the rasterize-and-sample path. Host-side copies
    // kept for the lifetime of the evaluator (the caller's tensors may be
    // freed after construction). Empty when the static (LBVH) occupancy path
    // is in use.
    std::vector<float> cam_viewmats;  // [C*16] row-major world->cam
    std::vector<float> cam_intrins;   // [C*4]  fx, fy, cx, cy
    std::vector<float> cam_dist;      // [C*8] distortion coefficients
    std::vector<int> cam_widths;      // [C] per-camera image width
    std::vector<int> cam_heights;     // [C] per-camera image height
    size_t image_bytes = 0;           // one render target of the largest camera, on the device
    bool use_render = false;          // cams.valid() && cameras present
    bool fuse_tsdf = false;           // the render path's field is a signed distance
    RenderContext* rctx = nullptr;    // built when use_render
    std::vector<int> render_cam_indices;  // camera subset rendered per batch

    ~Impl() {
        if (rctx) render_context_destroy(rctx);
    }

    bool render_path() const {
        return use_render && rctx && !render_cam_indices.empty();
    }

    GpuScene make_scene() const {
        GpuScene s{};
        s.mean = mean; s.ax0 = ax0; s.ax1 = ax1; s.ax2 = ax2; s.invs2 = invs2;
        s.opac = opac; s.k2 = k2; s.gcol = gcol;
        s.kept = kept; s.leafMin = leafMin; s.leafMax = leafMax;
        s.internal = internal; s.nodeAABB = nodeAABB; s.num_kept = num_kept;
        s.campos = campos; s.num_cameras = num_cameras;
        s.iso = cfg.iso;
        return s;
    }

    // The field the render path is not in use for: camera-segment when
    // cameras are present, else the static density aggregation.
    void occupancy_ranges(const float* d_xyz, int n, float* d_occ) const {
        const GpuScene s = make_scene();
        const int dynamic = num_cameras > 0 ? 1 : 0;
        for_ranges(n, kPointsPerLaunch, "occupancy", [&](int i, int m) {
            launch_occ(s, d_xyz + 3 * (size_t)i, m, d_occ + i, dynamic);
        });
    }

    // d_occ = combine(d_occ, static density term) over [0, n).
    void combine_static_occupancy(const float* d_xyz, int n, float* d_occ) const {
        if (fuse_tsdf) return;   // a distance, not an occupancy
        GpuScene s = make_scene();
        s.opac = opac_solid;
        DBuf<float> d_s((size_t)std::min(n, kPointsPerLaunch));
        for_ranges(n, kPointsPerLaunch, "occupancy", [&](int i, int m) {
            launch_occ(s, d_xyz + 3 * (size_t)i, m, d_s, 0);
            launch_occ_combine(m, d_occ + i, d_s);
        });
    }
};

OccupancyEvaluator::OccupancyEvaluator(
    const float* means, const float* quats,
    const float* log_scales, const float* logit_opac, const float* features_dc,
    int num_splats,
    const float* cam_pos, int num_cameras,
    const CameraParams& cams,
    const MeshingConfig& cfg
) {
    impl_ = new Impl();
    impl_->cfg = cfg;
    impl_->N = num_splats;
    const int N = num_splats;

    // ---- upload + activate ----
    {
        DBuf<float> d_means((size_t)N*3), d_quats((size_t)N*4);
        DBuf<float> d_logsc((size_t)N*3), d_logit((size_t)N);
        DBuf<float> d_fdc((size_t)N*3);
        upload(d_means.get(), means, (size_t)N*3);
        upload(d_quats.get(), quats, (size_t)N*4);
        upload(d_logsc.get(), log_scales, (size_t)N*3);
        upload(d_logit.get(), logit_opac, (size_t)N);
        upload(d_fdc.get(), features_dc, (size_t)N*3);

        impl_->mean.alloc(N);  impl_->ax0.alloc(N);
        impl_->ax1.alloc(N);   impl_->ax2.alloc(N);
        impl_->invs2.alloc(N); impl_->opac.alloc(N);
        impl_->radius.alloc(N); impl_->k2.alloc(N);
        impl_->gcol.alloc(N);  impl_->valid.alloc(N);

        launch_activate(
            N, d_means, d_quats, d_logsc, d_logit, d_fdc,
            impl_->mean, impl_->ax0, impl_->ax1, impl_->ax2, impl_->invs2,
            impl_->opac, impl_->radius, impl_->k2, impl_->valid, impl_->gcol);
        sync_checked("activation");

        if (cams.valid() && num_cameras > 0) {
            std::vector<float> solid((size_t)N);
            #pragma omp parallel for schedule(static) num_threads(spirula::omp_threads())
            for (int i = 0; i < N; ++i) {
                const float* ls = log_scales + 3 * (size_t)i;
                const float thick = std::exp(std::min({ls[0], ls[1], ls[2]}) -
                                             std::max({ls[0], ls[1], ls[2]}));
                solid[i] = std::min(thick / kSolidThickness, 1.0f) /
                           (1.0f + std::exp(-logit_opac[i]));
            }
            impl_->opac_solid.alloc(N);
            upload(impl_->opac_solid.get(), solid.data(), (size_t)N);
        }
    }

    // ---- kept list + scene bbox (host) ----
    std::vector<float> h_mean((size_t)N*3);
    std::vector<int> h_valid(N);
    download(h_mean.data(), (const float*)impl_->mean.get(), (size_t)N*3);
    download(h_valid.data(), impl_->valid.get(), (size_t)N);

    std::vector<int> kept; kept.reserve(N);
    float bmin[3]={1e30f,1e30f,1e30f}, bmax[3]={-1e30f,-1e30f,-1e30f};
    double csum[3]={0,0,0};
    for (int i = 0; i < N; ++i) {
        if (!h_valid[i]) continue;
        kept.push_back(i);
        for (int a = 0; a < 3; ++a) {
            float m = h_mean[3*i+a];
            bmin[a] = std::min(bmin[a], m); bmax[a] = std::max(bmax[a], m);
            csum[a] += m;
        }
    }
    const int spg = cfg.samples_per_gaussian <= 1 ? 1 : 7;
    impl_->num_kept = (int)kept.size();
    num_kept_ = impl_->num_kept;
    num_points_ = (int64_t)impl_->num_kept * spg;
    if (impl_->num_kept == 0)
        throw std::runtime_error("meshing: no Gaussians above the opacity threshold");

    // 85% of free commit (RAM plus swap on Linux), up to the 32-bit tet-ID cap.
    {
        size_t budget = spirula::availableCommitBytes();
        if (budget == 0) budget = spirula::totalRamBytes();
        budget += spirula::availableSwapBytes();
        if (budget == 0) {
            max_points_ = 150000000;
        } else {
            const int64_t by_ram =
                (int64_t)(0.85 * (double)budget / delaunay3d::kHostBytesPerPoint);
            max_points_ = std::clamp<int64_t>(by_ram, 4, delaunay3d::kMaxPoints);
        }
    }

    // rel_scale ~ RMS spread of centroids (core scene scale for the remap)
    double cmean[3] = {csum[0]/impl_->num_kept, csum[1]/impl_->num_kept, csum[2]/impl_->num_kept};
    double var = 0.0;
    for (int kp = 0; kp < impl_->num_kept; ++kp) {
        int i = kept[kp];
        for (int a = 0; a < 3; ++a) { double d = h_mean[3*i+a] - cmean[a]; var += d*d; }
    }
    float rel_scale = (float)std::max(1e-6, std::sqrt(var / (3.0 * impl_->num_kept)));

    if (cfg.verbose)
        mlog::out(mlog::Stage::Loading, mmsg::gaussians_kept,
                  {impl_->num_kept, N, (long long)num_points_, (double)rel_scale});

    const bool grid = cfg.method == MeshMethod::Tsdf && cfg.tsdf_voxel > 0.0f;
    const int cloud_cams = cam_pos ? num_cameras : 0;
    if (!grid && !spirula::env("MESH_DEBUG_RENDER") &&
        num_points_ + cloud_cams > max_points_) {
        return;
    }

    impl_->kept.alloc(impl_->num_kept);
    upload(impl_->kept.get(), kept.data(), (size_t)impl_->num_kept);

    // ---- LBVH build ----
    const int n = impl_->num_kept;
    impl_->leafMin.alloc(n);
    impl_->leafMax.alloc(n);
    {
        DBuf<uint64_t> d_morton((size_t)n);
        DBuf<int> d_iota((size_t)n);

        // remapped root bounds (remap is monotone per-axis, so remap of the
        // real bbox bounds the remapped centroids)
        float3 remap_min = make_float3(0,0,0), remap_inv_ext = make_float3(1,1,1);
        {
            float rmin[3], rext[3];
            for (int a = 0; a < 3; ++a) {
                float lo = remap_coord(bmin[a], rel_scale);
                float hi = remap_coord(bmax[a], rel_scale);
                rmin[a] = lo;
                rext[a] = std::max(hi - lo, 1e-12f);
            }
            remap_min = make_float3(rmin[0], rmin[1], rmin[2]);
            remap_inv_ext = make_float3(1.0f/rext[0], 1.0f/rext[1], 1.0f/rext[2]);
        }

        launch_bvh_prep(
            n, impl_->kept, impl_->mean, impl_->ax0, impl_->ax1, impl_->ax2,
            impl_->invs2, impl_->k2, remap_min, remap_inv_ext, rel_scale,
            impl_->leafMin, impl_->leafMax, d_morton, d_iota);

        if (n >= 2) {
            // sort (morton, iota) -> argsort. Morton codes are 63-bit, so the
            // signed key the shared sort takes orders them identically.
            DBuf<uint64_t> d_morton_s((size_t)n);
            DBuf<int> d_argsort((size_t)n);
            backend::DoubleBuffer<int64_t> keys((int64_t*)d_morton.get(),
                                                (int64_t*)d_morton_s.get());
            backend::DoubleBuffer<int32_t> vals(d_iota.get(), d_argsort.get());
            backend::sort_pairs(keys, vals, n, 0, 63);

            impl_->internal.alloc(n - 1);
            DBuf<int> d_parent((size_t)(n - 1));
            backend::memset_sync(d_parent.get(), 0xff, sizeof(int)*(size_t)(n - 1));
            launch_lbvh_internal(n, (const uint64_t*)keys.current(),
                                 vals.current(), impl_->internal, d_parent);

            impl_->nodeAABB.alloc((size_t)2*(n - 1));
            launch_lbvh_init_aabb(n - 1, impl_->nodeAABB);
            launch_lbvh_aabb(n, impl_->internal, d_parent,
                             impl_->leafMin, impl_->leafMax, impl_->nodeAABB);
            sync_checked("LBVH build");
        }
    }

    // ---- cameras: keep all, else select max_cameras representatives ----
    if (cam_pos != nullptr && num_cameras > 0) {
        std::vector<float> sel_pos;
        std::vector<int>& sel = impl_->render_cam_indices;
        auto max_cameras = cfg.max_cameras;
        if (max_cameras <= 0)
            max_cameras = num_cameras;
        if (num_cameras <= max_cameras) {
            sel_pos.assign(cam_pos, cam_pos + 3 * num_cameras);
            sel.resize(num_cameras);
            for (int c = 0; c < num_cameras; ++c) sel[c] = c;
        } else {
            sel_pos = select_cameras_kmeans(cam_pos, num_cameras, max_cameras, 25, &sel);
        }
        impl_->num_cameras = (int)(sel_pos.size()/3);
        impl_->campos.alloc(impl_->num_cameras);
        upload((float*)impl_->campos.get(), sel_pos.data(), sel_pos.size());
        if (cfg.verbose)
            mlog::out(mlog::Stage::Loading, mmsg::cameras_selected,
                      {impl_->num_cameras, num_cameras});
    }

    // ---- camera intrinsics (rasterize-and-sample path) ----
    if (cams.valid() && num_cameras > 0) {
        impl_->cam_viewmats.assign(cams.viewmats, cams.viewmats + (size_t)num_cameras * 16);
        impl_->cam_intrins.assign(cams.intrins, cams.intrins + (size_t)num_cameras * 4);
        const size_t ndist = (size_t)num_cameras * kCameraDistortionParams;
        impl_->cam_dist.assign(ndist, 0.0f);
        if (cams.dist_coeffs)
            impl_->cam_dist.assign(cams.dist_coeffs, cams.dist_coeffs + ndist);
        impl_->cam_widths.assign(cams.widths, cams.widths + num_cameras);
        impl_->cam_heights.assign(cams.heights, cams.heights + num_cameras);
        const size_t wmax = (size_t)*std::max_element(cams.widths, cams.widths + num_cameras);
        const size_t hmax = (size_t)*std::max_element(cams.heights, cams.heights + num_cameras);
        impl_->image_bytes = wmax * hmax * sizeof(float3);
        impl_->use_render = true;
        OccFusion fusion;
        fusion.tsdf = cfg.method == MeshMethod::Tsdf && cfg.tsdf_voxel <= 0.0f;
        fusion.iso = cfg.iso;
        fusion.band_px = fusion.tsdf ? std::max(cfg.tsdf_trunc, 1.0f) : cfg.occ_band_px;
        fusion.deep_weight = cfg.occ_deep_weight;
        fusion.clean = cfg.occ_clean;
        impl_->fuse_tsdf = fusion.tsdf != 0;
        impl_->rctx = render_context_create(
            means, quats, log_scales, logit_opac, features_dc, N,
            impl_->cam_viewmats.data(), impl_->cam_intrins.data(),
            impl_->cam_dist.empty() ? nullptr : impl_->cam_dist.data(),
            num_cameras, impl_->cam_widths.data(), impl_->cam_heights.data(),
            cams.camera_models, cams.distortions, fusion, cfg.verbose);
        if (cfg.verbose) {
            int w0 = impl_->cam_widths[0], h0 = impl_->cam_heights[0];
            bool uniform = true;
            for (int c = 1; c < num_cameras; ++c)
                if (impl_->cam_widths[c] != w0 || impl_->cam_heights[c] != h0) { uniform = false; break; }
            const std::string models =
                camera_models_summary(cams.camera_models, num_cameras);
            if (uniform)
                mlog::out(mlog::Stage::Loading, mmsg::intrinsics_uniform,
                          {w0, h0, models});
            else
                mlog::out(mlog::Stage::Loading, mmsg::intrinsics_varied,
                          {models});
        }
    }
}

OccupancyEvaluator::~OccupancyEvaluator() { delete impl_; }

bool OccupancyEvaluator::render_moments(
    int cam_idx, std::vector<float>& out, int& width, int& height
) {
    if (!impl_->rctx) return false;
    width = render_context_width(impl_->rctx, cam_idx);
    height = render_context_height(impl_->rctx, cam_idx);
    size_t npix = (size_t)width * height;
    DBuf<float3> d_mom(npix);
    render_camera_moments(impl_->rctx, cam_idx, d_mom.get());
    out.resize(npix * 3);
    download(out.data(), (const float*)d_mom.get(), npix * 3);
    return true;
}

void OccupancyEvaluator::generate_point_cloud(std::vector<float>& xyz_out) {
    const int spg = impl_->cfg.samples_per_gaussian <= 1 ? 1 : 7;
    size_t n = (size_t)impl_->num_kept * spg;
    xyz_out.resize(n * 3);
    DBuf<float> d_out(n * 3);
    launch_pointcloud(
        impl_->num_kept, impl_->kept,
        impl_->mean, impl_->ax0, impl_->ax1, impl_->ax2, impl_->invs2,
        impl_->k2, kSampleMinAxisRatio, spg, d_out);
    sync_checked("point cloud");
    download(xyz_out.data(), d_out.get(), n * 3);
}

void OccupancyEvaluator::evaluate(const float* xyz, int n, float* occ_out) {
    if (n <= 0) return;
    DBuf<float> d_xyz((size_t)n*3);
    DBuf<float> d_occ((size_t)n);
    upload(d_xyz.get(), xyz, (size_t)n*3);
    if (impl_->render_path()) {
        render_evaluate_occupancy(impl_->rctx, impl_->render_cam_indices.data(),
            (int)impl_->render_cam_indices.size(), d_xyz, n, d_occ, {mlog::Stage::Occupancy});
        impl_->combine_static_occupancy(d_xyz, n, d_occ);
    } else {
        impl_->occupancy_ranges(d_xyz, n, d_occ);
    }
    download(occ_out, d_occ.get(), (size_t)n);
}

void OccupancyEvaluator::bisect_edges(
    const float* cloud_xyz, int cloud_points,
    const int32_t* edge_a, const int32_t* edge_b,
    const float* occ_a, const float* occ_b,
    int n_edges, float* xyz_out
) {
    if (n_edges <= 0) return;

    // Render path: bisection on the host, so the field is the one evaluate()
    // reads. A loop over the cameras samples every point its steps can reach;
    // the density term then joins only the point each edge turns to.
    if (impl_->render_path()) {
        const float iso = impl_->cfg.iso;
        const int* idx = impl_->render_cam_indices.data();
        const int ncam = (int)impl_->render_cam_indices.size();
        const size_t n = (size_t)n_edges;
        std::vector<float> lo(n*3), hi(n*3);
        for (int e = 0; e < n_edges; ++e) {
            int a = edge_a[e], b = edge_b[e];
            for (int t = 0; t < 3; ++t) {
                lo[3*e+t] = cloud_xyz[3*a+t];
                hi[3*e+t] = cloud_xyz[3*b+t];
            }
        }
        std::vector<float> occ_lo(occ_a, occ_a + n_edges);
        std::vector<float> occ_hi(occ_b, occ_b + n_edges);
        std::vector<float> mid(n*3), occ_mid(n);
        std::vector<uint8_t> turns(n);   // within a loop, as bisection_points orders them
        std::vector<float> stage(kStagePoints * 3);
        // a step a loop, as before, is the least a loop serves
        const int64_t room = std::min<int64_t>(
            camera_loop_points(kOccPointBytes, impl_->image_bytes, n_edges), INT_MAX);
        int fit = 1;   // the steps a loop has room for
        while (fit < kBisectionStepsPerLoop && (((int64_t)2 << fit) - 1) * n_edges <= room) ++fit;
        int left = impl_->cfg.bisection_iters;
        CameraLoop loop{mlog::Stage::Bisection, 0, (left + fit - 1) / fit};
        for (; left > 0; ++loop.index) {
            const int steps = std::min(left, fit);
            left -= steps;
            const size_t total = (((size_t)1 << steps) - 1) * n;   // step k's points start at (2^k - 1) n
            DBuf<float> d_pts(total * 3), d_occ(total);
            for (size_t i = 0; i < n*3; ++i) mid[i] = 0.5f*(lo[i]+hi[i]);
            upload(d_pts.get(), mid.data(), n*3);
            for (int k = 1; k < steps; ++k) {
                const size_t per = (size_t)1 << k, first = (per - 1) * n;
                for (size_t e0 = 0; e0 < n; e0 += kStagePoints / per) {
                    const size_t m = std::min(kStagePoints / per, n - e0);
                    #pragma omp parallel for schedule(static) num_threads(spirula::omp_threads())
                    for (int64_t e = 0; e < (int64_t)m; ++e)
                        bisection_points(&lo[3*(e0+e)], &hi[3*(e0+e)], k, &stage[3*per*e]);
                    upload(d_pts + 3 * (first + per * e0), stage.data(), 3 * per * m);
                }
            }
            render_evaluate_occupancy(impl_->rctx, idx, ncam, d_pts, (int)total, d_occ, loop);
            std::fill(turns.begin(), turns.end(), (uint8_t)0);
            for (int k = 0; k < steps; ++k) {
                if (k == 0) {
                    impl_->combine_static_occupancy(d_pts, n_edges, d_occ);
                    download(occ_mid.data(), d_occ.get(), n);
                } else {
                    // the cameras' view of the point each edge turned to
                    const size_t per = (size_t)1 << k, first = (per - 1) * n;
                    for (size_t e0 = 0; e0 < n; e0 += kStagePoints / per) {
                        const size_t m = std::min(kStagePoints / per, n - e0);
                        download(stage.data(), d_occ + (first + per * e0), per * m);
                        for (size_t e = 0; e < m; ++e)
                            occ_mid[e0+e] = stage[per*e + turns[e0+e]];
                    }
                    for (size_t i = 0; i < n*3; ++i) mid[i] = 0.5f*(lo[i]+hi[i]);
                    if (!impl_->fuse_tsdf) {
                        // step 0's slots are read: its points and views make room
                        upload(d_pts.get(), mid.data(), n*3);
                        upload(d_occ.get(), occ_mid.data(), n);
                        impl_->combine_static_occupancy(d_pts, n_edges, d_occ);
                        download(occ_mid.data(), d_occ.get(), n);
                    }
                }
                for (int e = 0; e < n_edges; ++e) {
                    bool mid_neg = (occ_mid[e] - iso) < 0.0f;
                    bool lo_neg  = (occ_lo[e]  - iso) < 0.0f;
                    if (mid_neg == lo_neg) {
                        for (int t = 0; t < 3; ++t) lo[3*e+t] = mid[3*e+t];
                        occ_lo[e] = occ_mid[e];
                        turns[e] = (uint8_t)(2 * turns[e] + 1);
                    } else {
                        for (int t = 0; t < 3; ++t) hi[3*e+t] = mid[3*e+t];
                        occ_hi[e] = occ_mid[e];
                        turns[e] = (uint8_t)(2 * turns[e]);
                    }
                }
            }
        }
        for (int e = 0; e < n_edges; ++e) {
            float denom = occ_hi[e] - occ_lo[e];
            float t = (std::fabs(denom) > 1e-12f) ? (iso - occ_lo[e]) / denom : 0.5f;
            t = std::min(std::max(t, 0.0f), 1.0f);
            for (int a = 0; a < 3; ++a)
                xyz_out[3*e+a] = lo[3*e+a] + t * (hi[3*e+a] - lo[3*e+a]);
        }
        return;
    }

    size_t ncloud = (size_t)cloud_points;
    DBuf<float> d_cloud(ncloud*3);
    upload(d_cloud.get(), cloud_xyz, ncloud*3);
    DBuf<int> d_ea((size_t)n_edges), d_eb((size_t)n_edges);
    DBuf<float> d_oa((size_t)n_edges), d_ob((size_t)n_edges);
    DBuf<float> d_out((size_t)n_edges*3);
    upload(d_ea.get(), (const int*)edge_a, (size_t)n_edges);
    upload(d_eb.get(), (const int*)edge_b, (size_t)n_edges);
    upload(d_oa.get(), occ_a, (size_t)n_edges);
    upload(d_ob.get(), occ_b, (size_t)n_edges);
    GpuScene s = impl_->make_scene();
    const int dynamic = impl_->num_cameras > 0 ? 1 : 0;
    const int iters = impl_->cfg.bisection_iters;
    for_ranges(n_edges, kPointsPerLaunch / std::max(iters, 1), "bisection",
               [&](int i, int m) {
        launch_bisect(s, d_cloud, d_ea + i, d_eb + i, d_oa + i, d_ob + i, m,
                      iters, dynamic, d_out + 3 * (size_t)i);
    });
    download(xyz_out, d_out.get(), (size_t)n_edges*3);
}

void OccupancyEvaluator::colorize(const float* verts, int n, float* rgb_out) {
    if (n <= 0) return;
    GpuScene s = impl_->make_scene();
    const bool render = impl_->render_path();
    const int dynamic = impl_->num_cameras > 0 ? 1 : 0;
    // what the device has no room for goes in further loops over the cameras
    const int chunk = (int)std::min<int64_t>(
        n, camera_loop_points(kColorPointBytes, 2 * impl_->image_bytes, kColorsPerLoop));
    DBuf<float> d_v((size_t)chunk*3);
    DBuf<float> d_c((size_t)chunk*3);
    CameraLoop loop{mlog::Stage::Color, 0, (int)(((int64_t)n + chunk - 1) / chunk)};
    for (int64_t first = 0; first < n; first += chunk, ++loop.index) {
        const int count = (int)std::min<int64_t>(chunk, n - first);
        upload(d_v.get(), verts + 3 * (size_t)first, (size_t)count*3);
        if (render)
            render_evaluate_color(impl_->rctx, impl_->render_cam_indices.data(),
                (int)impl_->render_cam_indices.size(), d_v, count, d_c, loop);
        for_ranges(count, kPointsPerLaunch, "color", [&](int i, int m) {
            const float* v = d_v + 3 * (size_t)i;
            float* c = d_c + 3 * (size_t)i;
            if (render) launch_colorize_fallback(s, v, m, c);
            else        launch_colorize(s, v, m, c, dynamic);
        });
        download(rgb_out + 3 * (size_t)first, d_c.get(), (size_t)count*3);
    }
}

void OccupancyEvaluator::view_texel_density(const float* verts, int n, float* dens_out) {
    if (n <= 0) return;
    if (!impl_->render_path()) {
        std::fill(dens_out, dens_out + n, 0.0f);
        return;
    }
    DBuf<float> d_v((size_t)n*3);
    DBuf<float> d_d((size_t)n);
    upload(d_v.get(), verts, (size_t)n*3);
    render_evaluate_view_density(impl_->rctx, impl_->render_cam_indices.data(),
        (int)impl_->render_cam_indices.size(), d_v, n, d_d, {mlog::Stage::TexelDensity});
    download(dens_out, d_d.get(), (size_t)n);
}

void OccupancyEvaluator::merge_fields(const float* verts, int nv, float* dens_out,
                                      float* rgb_out, const float* probes, int np,
                                      float* occ_out) {
    if (!impl_->render_path()) {
        if (nv > 0) std::fill(dens_out, dens_out + nv, 0.0f);
        if (rgb_out) colorize(verts, nv, rgb_out);
        evaluate(probes, np, occ_out);
        return;
    }
    DBuf<float> d_v((size_t)std::max(nv, 1) * 3), d_d((size_t)std::max(nv, 1));
    DBuf<float> d_c(rgb_out ? (size_t)nv * 3 : 0);
    if (nv > 0) upload(d_v.get(), verts, (size_t)nv * 3);
    // beside the probes: the moments, and with colour its image and sums
    const size_t fixed = impl_->image_bytes +
                         (rgb_out ? impl_->image_bytes + (size_t)nv * 16 : 0);
    const int chunk = (int)std::min<int64_t>(
        std::max(np, 1), camera_loop_points(kOccPointBytes, fixed, kProbesPerLoop));
    DBuf<float> d_p((size_t)chunk * 3), d_o((size_t)chunk);
    CameraLoop loop{mlog::Stage::TexelDensity, 0,
                    std::max(1, (int)(((int64_t)np + chunk - 1) / chunk))};
    for (int64_t first = 0; first == 0 || first < np; first += chunk, ++loop.index) {
        const int m = (int)std::max<int64_t>(0, std::min<int64_t>(chunk, np - first));
        if (m > 0) upload(d_p.get(), probes + 3 * (size_t)first, (size_t)m * 3);
        // The vertices ride with the first loop. The others render as it does,
        // so a probe's value does not depend on the loop it lands in.
        render_evaluate_merge(impl_->rctx, impl_->render_cam_indices.data(),
                              (int)impl_->render_cam_indices.size(), d_v, first == 0 ? nv : 0,
                              d_d, rgb_out ? d_c.get() : nullptr, d_p, m, d_o, loop);
        if (m > 0) {
            impl_->combine_static_occupancy(d_p, m, d_o);
            download(occ_out + first, d_o.get(), (size_t)m);
        }
    }
    if (nv > 0) download(dens_out, d_d.get(), (size_t)nv);
    if (rgb_out && nv > 0) {
        GpuScene s = impl_->make_scene();
        for_ranges(nv, kPointsPerLaunch, "color", [&](int i, int m) {
            launch_colorize_fallback(s, d_v + 3 * (size_t)i, m, d_c + 3 * (size_t)i);
        });
        download(rgb_out, d_c.get(), (size_t)nv * 3);
    }
}

void OccupancyEvaluator::on_cameras(std::function<void(double, int)> fn) {
    if (impl_->rctx) render_context_on_progress(impl_->rctx, std::move(fn));
}

bool OccupancyEvaluator::has_render_cameras() const {
    return impl_->use_render && impl_->rctx != nullptr;
}

const std::vector<int>& OccupancyEvaluator::selected_cameras() const {
    return impl_->render_cam_indices;
}

void OccupancyEvaluator::cull_unseen_vertices(
    const float* verts, int n, const int* faces, int n_faces, unsigned char* visible_out
) {
    if (n <= 0) return;
    if (!has_render_cameras()) {
        // No camera intrinsics: visibility is undefined, keep everything.
        std::fill(visible_out, visible_out + n, (unsigned char)1);
        return;
    }
    const auto& sel = impl_->render_cam_indices;
    render_cull_unseen_vertices(
        impl_->rctx, sel.empty() ? nullptr : sel.data(), (int)sel.size(),
        verts, n, faces, n_faces, visible_out);
}

} // namespace meshing
