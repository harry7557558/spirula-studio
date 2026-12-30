/*
 * MeshingRasterHost.cpp  -- see MeshingRaster.h.
 *
 * Per-camera render driver: marshals the raw splat params into the
 * projection's in_splats layout and runs
 *     projection_3dgut_forward -> do_intersect_tile_generic
 *     -> rasterize_moments_3dgut_fwd
 * for one camera, reusing the engine's optimized 3DGUT projection + tiling --
 * all three of which exist on both backends, so this driver is portable. The
 * per-point sampling and the visibility cull's triangle LBVH are the only
 * meshing-specific device work here; those go through mesh/MeshingDevice.h.
 */

#include "mesh/MeshingRaster.h"
#include "mesh/MeshLog.h"
#include "mesh/MeshingDevice.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <core/Tensor.h>
#include <core/Common.cuh>
#include "core/Camera.h"   // camera_{model,distortion}_to_string
#include "core/SubmitBudget.h"

#include "backend/api/BackendRuntime.h"
#include "backend/common/SortScan.h"
#include "backend/api/Projection.h"      // projection_3dgut_forward
#include "backend/api/TileIntersect.h"   // do_intersect_tile_generic
#include "backend/api/Rasterization.h"   // rasterize_moments_3dgut_fwd

namespace meshing {

namespace {

// Owning device allocation (see the identical helper in
// OccupancyEvaluator.cpp -- these buffers are one-shot, not pooled scratch).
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
        p = (T*)backend::device_malloc_checked(n * sizeof(T), "meshing render");
    }
    void alloc_copy(const T* host, size_t n) {
        alloc(n);
        if (n == 0) return;
        if (host)
            backend::memcpy_sync(p, host, n * sizeof(T),
                                 backend::MemcpyKind::HostToDevice);
        else
            backend::memset_sync(p, 0, n * sizeof(T));
    }
    void reset() {
        if (p) backend::device_free(p);
        p = nullptr;
    }
    T* get() const { return p; }
    operator T*() const { return p; }
};

// Bounds on one cull launch; below the pair cap, SubmitBudget sizes it from the
// launches before. RTX 5070: 2.7M vertices x 530 cameras in one launch took
// 3.8 s, past the 2 s TDR; 262K vertices x 16 cameras at most 0.11 s.
constexpr int kCullCamerasPerLaunch = 16;
constexpr int64_t kCullPairsPerLaunch = 1 << 22;   // vertex x camera tests

}  // namespace


struct RenderContext {
    int N = 0;
    int C = 0;
    std::vector<int> Ws, Hs;     // per-camera image size
    int Wmax = 0, Hmax = 0;      // max over cameras (scratch-buffer sizing)
    std::vector<int> models;     // per-camera CameraModelType
    std::vector<int> dists;      // per-camera CameraDistortionType

    // host copies of the camera rows, gathered per camera group by the cull
    std::vector<float> h_viewmats, h_intrins, h_dist;

    // raw (un-activated) splat params on device
    DBuf<float> d_means;
    DBuf<float> d_quats;
    DBuf<float> d_logsc;
    DBuf<float> d_logit;   // [N] -> viewed as [N,1]
    DBuf<float> d_fdc;

    // camera intrinsics on device (all cameras)
    DBuf<float> d_viewmats;  // [C*16]
    DBuf<float> d_intrins;   // [C*4]
    DBuf<float> d_dist;      // [C*8]

    DeviceVector<float> radii;   // pool-backed scratch, size N

    OccFusion fusion;
    bool verbose = false;
    std::function<void(double, int)> on_progress;

    // in_splats in the projection's WorldBuffer layout (6 entries). f_sh is a
    // dummy [N,3] view (never read: we project with sh_degree=0 -> DC only).
    std::vector<DeviceTensorFloat2D> in_splats() const {
        auto nd = [](const float* p, int64_t rows, int64_t cols) {
            return DeviceTensorFloat2D(DeviceTensor2D<float>(const_cast<float*>(p), rows, cols));
        };
        return {
            nd(d_means.get(), N, 3),
            nd(d_quats.get(), N, 4),
            nd(d_logsc.get(), N, 3),
            nd(d_logit.get(), N, 1),
            nd(d_fdc.get(),   N, 3),
            nd(d_fdc.get(),   N, 3),  // dummy f_sh (unused at sh_degree=0)
        };
    }
};


RenderContext* render_context_create(
    const float* means, const float* quats, const float* log_scales,
    const float* logit_opac, const float* features_dc, int num_splats,
    const float* viewmats, const float* intrins, const float* dist,
    int num_cameras, const int* widths, const int* heights,
    const int* camera_models, const int* distortions,
    const OccFusion& fusion, bool verbose
) {
    RenderContext* ctx = new RenderContext();
    ctx->verbose = verbose;
    ctx->N = num_splats;
    ctx->C = num_cameras;
    ctx->Ws.assign(widths, widths + num_cameras);
    ctx->Hs.assign(heights, heights + num_cameras);
    for (int c = 0; c < num_cameras; ++c) {
        ctx->Wmax = std::max(ctx->Wmax, ctx->Ws[c]);
        ctx->Hmax = std::max(ctx->Hmax, ctx->Hs[c]);
    }
    ctx->models.assign(camera_models, camera_models + num_cameras);
    ctx->dists.assign(num_cameras, (int)CameraDistortionType::None);
    if (distortions) ctx->dists.assign(distortions, distortions + num_cameras);
    ctx->fusion = fusion;

    const size_t N = (size_t)num_splats;
    ctx->d_means.alloc_copy(means, N * 3);
    ctx->d_quats.alloc_copy(quats, N * 4);
    ctx->d_logsc.alloc_copy(log_scales, N * 3);
    ctx->d_logit.alloc_copy(logit_opac, N);
    ctx->d_fdc.alloc_copy(features_dc, N * 3);

    const size_t ndist = (size_t)num_cameras * kCameraDistortionParams;
    ctx->h_viewmats.assign(viewmats, viewmats + (size_t)num_cameras * 16);
    ctx->h_intrins.assign(intrins, intrins + (size_t)num_cameras * 4);
    ctx->h_dist.assign(ndist, 0.0f);
    if (dist) ctx->h_dist.assign(dist, dist + ndist);
    ctx->d_viewmats.alloc_copy(ctx->h_viewmats.data(), ctx->h_viewmats.size());
    ctx->d_intrins.alloc_copy(ctx->h_intrins.data(), ctx->h_intrins.size());
    ctx->d_dist.alloc_copy(ctx->h_dist.data(), ndist);

    ctx->radii.resize(PoolSlot::MeshingRenderRadii, N);
    return ctx;
}

// One camera of a loop is rendered. The log gets ~50 lines a loop, the last
// camera's always among them; the progress callback gets every camera.
static void report_cameras(const RenderContext* ctx, const CameraLoop& loop, int done, int total) {
    namespace mmsg = spirula::i18n::msg::mesh;
    if (total <= 0) return;
    if (ctx->on_progress) 
        ctx->on_progress((loop.index + (double)done / total) / loop.count, loop.count);
    const int step = total <= 50 ? 1 : total / 50;
    if (!ctx->verbose || (done != total && done % step != 0)) return;
    if (loop.count > 1)
        mlog::out(loop.stage, mmsg::cameras_rendered_pass,
                  {loop.index + 1, loop.count, done, total});
    else
        mlog::out(loop.stage, mmsg::cameras_rendered, {done, total});
}

// Render one camera: projection -> intersect -> moment (+ optional rgb) raster.
static void render_one(RenderContext* ctx, int cam_idx,
                       float3* d_moments, float3* d_rgb) {
    if (cam_idx < 0 || cam_idx >= ctx->C)
        throw std::runtime_error("render_one: cam_idx out of range");

    const uint32_t W = (uint32_t)ctx->Ws[cam_idx], H = (uint32_t)ctx->Hs[cam_idx];
    const std::string model =
        camera_model_to_string((CameraModelType)ctx->models[cam_idx]);
    const std::string distortion =
        camera_distortion_to_string((CameraDistortionType)ctx->dists[cam_idx]);
    std::vector<DeviceTensorFloat2D> in_splats = ctx->in_splats();

    // per-camera views (single image, I=1)
    const DeviceTensor2D<float4> viewmats(
        (float4*)(ctx->d_viewmats.get() + (size_t)cam_idx * 16), 1, 4);
    const DeviceVector<float4> intrins((float4*)(ctx->d_intrins.get() + (size_t)cam_idx * 4), 1);
    const DeviceTensor2D<float> dist(ctx->d_dist.get() + (size_t)cam_idx * kCameraDistortionParams,
                                     1, kCameraDistortionParams);

    ctx->radii.zero();  // projection accumulates via atomicMax

    // --- projection (3DGUT, sh_degree = 0 -> DC color only) ---
    auto [aabb_2d, depths_2d, splats_s] = projection_3dgut_forward(
        (int64_t)ctx->N, ColorBasis{}, in_splats,
        viewmats, intrins, W, H, model, distortion, dist,
        ctx->radii,
        std::nullopt, std::nullopt, /*num_sh_buffer=*/0, /*sh_value_bits=*/32,
        /*sh_bounds_stride=*/0);

    // --- tile intersection (exact footprints) ---
    DeviceTensorFloat2D depths_nd(depths_2d);
    ProjEllipseView ellipse =
        proj_ellipse_view(splats_s[0].data_ptr(), /*eval3d=*/true);
    int macro_log2 = kMacroLog2Default;
    auto [isect_ids, flatten_ids, tile_offsets] = do_intersect_tile_generic(
        aabb_2d, depths_nd, ellipse,
        footprint_view(in_splats, nullptr, viewmats, dist, model, distortion, false),
        /*I=*/1, intrins, W, H, nullptr, /*tile_active=*/nullptr,
        macro_log2);

    // --- moment (+ rgb) rasterization ---
    rasterize_moments_3dgut_fwd(
        (int64_t)ctx->N, in_splats, splats_s, DeviceVector<int32_t>(),
        viewmats, intrins, model, distortion, dist,
        aabb_2d, W, H, tile_offsets, flatten_ids, macro_log2,
        d_moments, d_rgb);
}

void render_camera_moments(RenderContext* ctx, int cam_idx, void* d_moments) {
    render_one(ctx, cam_idx, reinterpret_cast<float3*>(d_moments), nullptr);
    backend::device_synchronize();
}

void render_context_destroy(RenderContext* ctx) { delete ctx; }
void render_context_on_progress(RenderContext* ctx, std::function<void(double, int)> fn) {
    ctx->on_progress = std::move(fn);
}
int render_context_width(const RenderContext* ctx, int cam_idx) { return ctx->Ws[cam_idx]; }
int render_context_height(const RenderContext* ctx, int cam_idx) { return ctx->Hs[cam_idx]; }
int render_context_num_cameras(const RenderContext* ctx) { return ctx->C; }


// ---------------------------------------------------------------------------
// Occupancy: every camera's view of each point, fused (launch_sample_occ)
// ---------------------------------------------------------------------------
void render_evaluate_occupancy(
    RenderContext* ctx, const int* cam_indices, int num_cams,
    const float* d_xyz, int n, float* d_occ, const CameraLoop& loop
) {
    if (n <= 0) return;
    const size_t npix = (size_t)ctx->Wmax * ctx->Hmax;
    DBuf<float3> d_moments(npix);
    DBuf<float4> d_acc((size_t)n);
    backend::memset_sync(d_acc.get(), 0, (size_t)n * sizeof(float4));

    for (int ci = 0; ci < num_cams; ++ci) {
        int cam = cam_indices[ci];
        render_one(ctx, cam, d_moments, nullptr);
        report_cameras(ctx, loop, ci + 1, num_cams);
        launch_sample_occ(
            d_xyz, n,
            ctx->d_viewmats.get() + (size_t)cam * 16,
            ctx->d_intrins.get() + (size_t)cam * 4,
            ctx->d_dist.get() + (size_t)cam * kCameraDistortionParams,
            ctx->models[cam], ctx->dists[cam],
            d_moments, ctx->Ws[cam], ctx->Hs[cam], ctx->fusion, d_acc);
    }
    launch_finalize_occ(n, d_acc, ctx->fusion, d_occ);
    sync_checked("occupancy");
}


// ---------------------------------------------------------------------------
// Color sampling (rendered DC color weighted by transmittance until the point)
// ---------------------------------------------------------------------------
void render_evaluate_color(
    RenderContext* ctx, const int* cam_indices, int num_cams,
    const float* d_xyz, int n, float* d_rgb, const CameraLoop& loop
) {
    if (n <= 0) return;
    const size_t npix = (size_t)ctx->Wmax * ctx->Hmax;
    DBuf<float3> d_moments(npix);
    DBuf<float3> d_rgbimg(npix);
    DBuf<float3> d_num((size_t)n);
    DBuf<float> d_den((size_t)n);
    backend::memset_sync(d_num.get(), 0, (size_t)n * sizeof(float3));
    backend::memset_sync(d_den.get(), 0, (size_t)n * sizeof(float));

    for (int ci = 0; ci < num_cams; ++ci) {
        int cam = cam_indices[ci];
        render_one(ctx, cam, d_moments, d_rgbimg);
        report_cameras(ctx, loop, ci + 1, num_cams);
        launch_sample_color(
            d_xyz, n,
            ctx->d_viewmats.get() + (size_t)cam * 16,
            ctx->d_intrins.get() + (size_t)cam * 4,
            ctx->d_dist.get() + (size_t)cam * kCameraDistortionParams,
            ctx->models[cam], ctx->dists[cam],
            d_moments, d_rgbimg, ctx->Ws[cam], ctx->Hs[cam],
            d_num, d_den);
    }
    launch_finalize_color(n, d_num, d_den, d_rgb);
    sync_checked("color");
}


// ---------------------------------------------------------------------------
// View texel density (max over the cameras that see the point of focal/z --
// the screen-space resolution, in pixels per world unit, at which the training
// views observed the surface there)
// ---------------------------------------------------------------------------
void render_evaluate_view_density(
    RenderContext* ctx, const int* cam_indices, int num_cams,
    const float* d_xyz, int n, float* d_dens, const CameraLoop& loop
) {
    if (n <= 0) return;
    const size_t npix = (size_t)ctx->Wmax * ctx->Hmax;
    DBuf<float3> d_moments(npix);
    backend::memset_sync(d_dens, 0, (size_t)n * sizeof(float));

    for (int ci = 0; ci < num_cams; ++ci) {
        int cam = cam_indices[ci];
        render_one(ctx, cam, d_moments, nullptr);
        report_cameras(ctx, loop, ci + 1, num_cams);
        launch_sample_view_density(
            d_xyz, n,
            ctx->d_viewmats.get() + (size_t)cam * 16,
            ctx->d_intrins.get() + (size_t)cam * 4,
            ctx->d_dist.get() + (size_t)cam * kCameraDistortionParams,
            ctx->models[cam], ctx->dists[cam],
            d_moments, ctx->Ws[cam], ctx->Hs[cam],
            d_dens);
    }
    sync_checked("texel density");
}


void render_evaluate_merge(
    RenderContext* ctx, const int* cam_indices, int num_cams,
    const float* d_verts, int nv, float* d_dens, float* d_rgb,
    const float* d_probes, int np, float* d_occ, const CameraLoop& loop
) {
    const size_t npix = (size_t)ctx->Wmax * ctx->Hmax;
    DBuf<float3> d_moments(npix);
    DBuf<float3> d_rgbimg(d_rgb ? npix : 0);
    DBuf<float3> d_num(d_rgb ? (size_t)nv : 0);
    DBuf<float> d_den(d_rgb ? (size_t)nv : 0);
    DBuf<float4> d_acc((size_t)np);
    if (nv > 0) backend::memset_sync(d_dens, 0, (size_t)nv * sizeof(float));
    if (d_rgb && nv > 0) {
        backend::memset_sync(d_num.get(), 0, (size_t)nv * sizeof(float3));
        backend::memset_sync(d_den.get(), 0, (size_t)nv * sizeof(float));
    }
    if (np > 0) backend::memset_sync(d_acc.get(), 0, (size_t)np * sizeof(float4));
    for (int ci = 0; ci < num_cams; ++ci) {
        const int cam = cam_indices[ci];
        render_one(ctx, cam, d_moments, d_rgb ? d_rgbimg.get() : nullptr);
        report_cameras(ctx, loop, ci + 1, num_cams);
        const float* vm = ctx->d_viewmats.get() + (size_t)cam * 16;
        const float* in = ctx->d_intrins.get() + (size_t)cam * 4;
        const float* di = ctx->d_dist.get() + (size_t)cam * kCameraDistortionParams;
        const int W = ctx->Ws[cam], H = ctx->Hs[cam];
        if (nv > 0) {
            launch_sample_view_density(d_verts, nv, vm, in, di, ctx->models[cam],
                                       ctx->dists[cam], d_moments, W, H, d_dens);
            if (d_rgb)
                launch_sample_color(d_verts, nv, vm, in, di, ctx->models[cam],
                                    ctx->dists[cam], d_moments, d_rgbimg, W, H,
                                    d_num, d_den);
        }
        if (np > 0)
            launch_sample_occ(d_probes, np, vm, in, di, ctx->models[cam], ctx->dists[cam],
                              d_moments, W, H, ctx->fusion, d_acc);
    }
    if (np > 0) launch_finalize_occ(np, d_acc, ctx->fusion, d_occ);
    if (d_rgb && nv > 0) launch_finalize_color(nv, d_num, d_den, d_rgb);
    sync_checked("merge fields");
}


// ---------------------------------------------------------------------------
// Visibility cull: drop mesh vertices seen by no camera.
//
// A vertex is "seen" by a camera when it projects inside that camera's frame
// AND the segment from the vertex to that camera's center is not blocked by a
// mesh triangle that does NOT contain the vertex. Occlusion is tested against
// an LBVH built over the mesh triangles -- the same Karras radix tree the
// Gaussian LBVH uses (launch_lbvh_*), over triangle leaves.
// ---------------------------------------------------------------------------
void render_cull_unseen_vertices(
    RenderContext* ctx, const int* cam_indices, int num_cams,
    const float* verts, int nv, const int* faces, int nf, unsigned char* visible
) {
    if (nv <= 0) return;

    DBuf<float> d_verts;    d_verts.alloc_copy(verts, (size_t)nv * 3);
    DBuf<int>   d_faces;    if (nf > 0) d_faces.alloc_copy(faces, (size_t)nf * 3);
    DBuf<uint32_t> d_vis;   d_vis.alloc_copy(nullptr, (size_t)nv);

    // ---- triangle LBVH over the mesh faces ----
    DBuf<float3> d_leafMin, d_leafMax, d_nodeAABB;
    DBuf<int2> d_internal;
    if (nf >= 1) {
        // scene bbox over the mesh vertices (host) for Morton normalization. The
        // mesh is a bounded surface, so a plain linear normalization suffices
        // (no distant outliers like the Gaussian LBVH's coordinate remap).
        float bb[6] = {1e30f,1e30f,1e30f,-1e30f,-1e30f,-1e30f};
        for (int i = 0; i < nv; ++i)
            for (int a = 0; a < 3; ++a) {
                float x = verts[3*i+a];
                bb[a] = std::min(bb[a], x); bb[3+a] = std::max(bb[3+a], x);
            }
        float3 bmin = make_float3(bb[0], bb[1], bb[2]);
        float3 inv_ext = make_float3(1.0f/std::max(bb[3]-bb[0], 1e-12f),
                                     1.0f/std::max(bb[4]-bb[1], 1e-12f),
                                     1.0f/std::max(bb[5]-bb[2], 1e-12f));
        d_leafMin.alloc((size_t)nf);
        d_leafMax.alloc((size_t)nf);
        DBuf<uint64_t> d_morton((size_t)nf);
        DBuf<int> d_iota((size_t)nf);
        launch_tri_prep(nf, d_faces, d_verts, bmin, inv_ext,
                        d_leafMin, d_leafMax, d_morton, d_iota);

        if (nf >= 2) {
            DBuf<uint64_t> d_morton_s((size_t)nf);
            DBuf<int> d_argsort((size_t)nf);
            backend::DoubleBuffer<int64_t> keys((int64_t*)d_morton.get(),
                                                (int64_t*)d_morton_s.get());
            backend::DoubleBuffer<int32_t> vals(d_iota.get(), d_argsort.get());
            backend::sort_pairs(keys, vals, nf, 0, 63);

            d_internal.alloc((size_t)(nf - 1));
            DBuf<int> d_parent((size_t)(nf - 1));
            backend::memset_sync(d_parent.get(), 0xff,
                                 (size_t)(nf - 1) * sizeof(int));
            launch_lbvh_internal(nf, (const uint64_t*)keys.current(),
                                 vals.current(), d_internal, d_parent);

            d_nodeAABB.alloc((size_t)2 * (nf - 1));
            launch_lbvh_init_aabb(nf - 1, d_nodeAABB);
            launch_lbvh_aabb(nf, d_internal, d_parent,
                             d_leafMin, d_leafMax, d_nodeAABB);
            backend::device_synchronize();
        }
    }

    // The kernel is specialized on (model, tier), so cameras go in groups.
    std::map<std::pair<int, int>, std::vector<int>> groups;
    if (cam_indices && num_cams > 0) {
        for (int ci = 0; ci < num_cams; ++ci) {
            const int c = cam_indices[ci];
            if (c < 0 || c >= ctx->C)
                throw std::runtime_error("render_cull_unseen_vertices: cam_idx out of range");
            groups[{ctx->models[c], ctx->dists[c]}].push_back(c);
        }
    } else {
        for (int c = 0; c < ctx->C; ++c)
            groups[{ctx->models[c], ctx->dists[c]}].push_back(c);
    }
    constexpr int kD = kCameraDistortionParams;
    spirula::SubmitBudget budget;
    for (const auto& [key, cams] : groups) {
        const int G = (int)cams.size();
        std::vector<float> vm((size_t)G * 16), in((size_t)G * 4), di((size_t)G * kD);
        std::vector<int> ws(G), hs(G);
        for (int g = 0; g < G; ++g) {
            const size_t c = (size_t)cams[g];
            std::copy_n(&ctx->h_viewmats[c * 16], 16, &vm[(size_t)g * 16]);
            std::copy_n(&ctx->h_intrins[c * 4], 4, &in[(size_t)g * 4]);
            std::copy_n(&ctx->h_dist[c * kD], kD, &di[(size_t)g * kD]);
            ws[g] = ctx->Ws[c];
            hs[g] = ctx->Hs[c];
        }
        DBuf<float> g_vm, g_in, g_di;
        DBuf<int> g_W, g_H;
        g_vm.alloc_copy(vm.data(), vm.size());
        g_in.alloc_copy(in.data(), in.size());
        g_di.alloc_copy(di.data(), di.size());
        g_W.alloc_copy(ws.data(), ws.size());
        g_H.alloc_copy(hs.data(), hs.size());

        for (int c0 = 0; c0 < G; c0 += kCullCamerasPerLaunch) {
            const int nc = std::min(kCullCamerasPerLaunch, G - c0);
            for (int v0 = 0; v0 < nv;) {
                const int64_t pairs =
                    budget.chunk(kCullPairsPerLaunch / 64, kCullPairsPerLaunch);
                const int n = (int)std::min<int64_t>(nv - v0, std::max<int64_t>(1, pairs / nc));
                const auto t0 = std::chrono::steady_clock::now();
                launch_cull(d_verts, v0, n, d_faces, nf,
                            g_vm.get() + (size_t)c0 * 16,
                            g_in.get() + (size_t)c0 * 4,
                            g_di.get() + (size_t)c0 * kD,
                            g_W.get() + c0, g_H.get() + c0,
                            key.first, key.second, nc,
                            d_leafMin, d_leafMax, d_internal, d_nodeAABB, d_vis);
                sync_checked("visibility cull");
                budget.record((double)n * nc, std::chrono::duration<double>(
                                                  std::chrono::steady_clock::now() - t0).count());
                v0 += n;
            }
        }
    }

    std::vector<uint32_t> h_vis((size_t)nv);
    backend::memcpy_sync(h_vis.data(), d_vis.get(),
                         (size_t)nv * sizeof(uint32_t),
                         backend::MemcpyKind::DeviceToHost);
    for (int i = 0; i < nv; ++i) visible[i] = (unsigned char)(h_vis[i] ? 1 : 0);
}

} // namespace meshing
