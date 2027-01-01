// Projection backward (Vulkan backend), mirroring
// kernels/projection/ProjectionBwd_kernel.cuh: one thread per (camera,
// gaussian) intersection, the VJP machinery in proj_bwd_common.slang, and
// gradients scattered with CAS float atomics (several cameras hit a splat).
// kViewmatGrad accumulates v_R / v_t per thread -- CUDA's labeled-partition
// warp reduce is a perf shortcut with the same order-nondeterministic sums.

#define CudaDeviceExport ForceInline
#include "aabb16.slang"
#include "int64_compat.slang"
#include "screen.slang"
#include "shaders/primitive_3dgs.slang"
#include "shaders/harmonics.slang"
#undef CudaDeviceExport
#include "sh_quant.slang"
#include "sh_vjp.slang"
#include "view_color.slang"
#include "atomic_float.slang"
#include "proj_bwd_common.slang"

[SpecializationConstant]
const int kViewmatGrad = 0;

// ---- CAS scatter helpers (mirror atomicAddFVec / the atomic SH writes) ----

[ForceInline]
void pb_add1(float* dst, float v) {
    atomic_add_f32(dst, isfinite(v) ? v : 0.0f);
}
[ForceInline]
void pb_add3(float* dst, float3 v) {
    pb_add1(dst, v.x);
    pb_add1(dst + 1, v.y);
    pb_add1(dst + 2, v.z);
}
[ForceInline]
void pb_add4(float* dst, float4 v) {
    pb_add1(dst, v.x);
    pb_add1(dst + 1, v.y);
    pb_add1(dst + 2, v.z);
    pb_add1(dst + 3, v.w);
}

// CUDA's per-coefficient predicate (isfinite(dot) && dot != 0) from
// _sh_coeffs_to_color_vjp<2>, then one CAS add per channel.
[ForceInline]
void pb_scatter_coeff(float* dst, float3 v) {
    float d = dot(v, v);
    if (isfinite(d) && d != 0.0f) {
        atomic_add_f32(dst, v.x);
        atomic_add_f32(dst + 1, v.y);
        atomic_add_f32(dst + 2, v.z);
    }
}

// The colour gradients into the splat's features_sh gradient row `v_row`.
[ForceInline]
void pb_scatter_color(float* v_row, PbGrads g, int sb_base) {
    const int K = kShDegree * (kShDegree + 2);
    for (int j = 0; j < K; j++)
        pb_scatter_coeff(v_row + 3 * j, g.v_sh[j]);
    for (int j = 0; j < 2 * kSbLobes; j++)
        pb_scatter_coeff(v_row + 3 * (sb_base + j), g.v_sb[j]);
}

// v_R / v_t -> v_viewmats[cid] (row-major [4,4]; only the 3x4 block).
[ForceInline]
void pb_scatter_viewmat(float* v_viewmats, uint cid, float3x3 v_R,
                        float3 v_t) {
    float* dst = v_viewmats + cid * 16;
    [ForceUnroll]
    for (int i = 0; i < 3; i++) {
        atomic_add_f32(dst + i * 4 + 0, v_R[i].x);
        atomic_add_f32(dst + i * 4 + 1, v_R[i].y);
        atomic_add_f32(dst + i * 4 + 2, v_R[i].z);
    }
    atomic_add_f32(dst + 0 * 4 + 3, v_t.x);
    atomic_add_f32(dst + 1 * 4 + 3, v_t.y);
    atomic_add_f32(dst + 2 * 4 + 3, v_t.z);
}

// ---------------------------------------------------------------------------
// 3DGS / MipSplatting: ScreenBuffer grads {xy, depth, conic, opac, rgb}.
// ---------------------------------------------------------------------------

struct ProjectionBwd3dgsParams {
    // splat world source values (layouts [N,3] [N,4] [N,3] [N,1] [N,3] [N,K3])
    float* means;
    float* quats;
    float* scales;
    float* opacities;
    float* features_dc;
    float* features_sh;
    // cameras
    float* viewmats;     // [C,16] row-major
    float4* intrins;     // [C]
    float* dist_coeffs;  // [C,8] or fallback zeros
    // packed intersection ids (kPacked; fallback otherwise)
    int* camera_ids;    // [nnz]
    int* gaussian_ids;  // [nnz]
    uint2* aabb;        // [C,N] packed cull marker; unused when kPacked
    // screen-space gradients (inputs)
    float* vs_screen;  // [.., SCR2_STRIDE]
    // world-space gradients (outputs, CAS accumulate)
    float* vw_means;
    float* vw_quats;
    float* vw_scales;
    float* vw_opacities;
    float* vw_dc;
    float* vw_sh;
    float* v_viewmats;  // [C,16] (kViewmatGrad; fallback otherwise)
    // SH value-quant source (kShValueBits 8/16)
    uint* sh_packed;
    float2* sh_bounds;
    i64mem_t sh_bounds_stride;
    uint32_t sh_stride_src;  // floats per splat in features_sh
    uint32_t sh_stride_v;    // floats per splat in vw_sh
    uint32_t C;
    uint32_t N;  // num_splats, or nnz when kPacked
    uint32_t width;
    uint32_t height;
    uint32_t wgs_per_row;
    uint32_t num_sh_buffer;
    uint32_t sb_base;  // float3 coefficient of the first lobe in a row
    uint32_t _pad0;
};

void _pb_run_3dgs<let cam : CameraModelType, D : ICameraDistortion>(
    ProjectionBwd3dgsParams p, uint idx) {
    uint cid, gid;
    if (kPacked != 0) {
        cid = uint(p.camera_ids[idx]);
        gid = uint(p.gaussian_ids[idx]);
    } else {
        if (aabb16_is_empty(p.aabb[idx]))
            return;
        cid = (idx / p.N) % p.C;
        gid = idx % p.N;
    }

    PbCamera<D> c = pb_load_camera<D>(p.viewmats, p.intrins, p.dist_coeffs,
                                      cid);
    PbSplat s = pb_load_splat(p.means, p.quats, p.scales, p.opacities,
                              p.features_dc, gid);

    float* v_row = scr2_row(p.vs_screen, idx);
    float2 v_xy = scr2_xy(v_row);
    float v_depth = scr2_depth(v_row);
    float3 v_conic = scr2_conic(v_row);
    float v_opac = scr2_opac(v_row);
    float3 v_rgb = scr2_rgb(v_row);

    PbGrads g = pb_grads_zero();
    pb_vjp_2d<cam, D>(s, c, p.width, p.height, v_xy, v_depth, v_conic, v_opac,
                      g);
    ShAddrW a = sh_quant_addr_w(p.num_sh_buffer,
                                i64mem_get(p.sh_bounds_stride));
    gindex_t sh_out = (gindex_t)gid * (gindex_t)p.sh_stride_v;
    ColorRow row;
    row.fp32 =
        elem_at(p.features_sh, (gindex_t)gid * (gindex_t)p.sh_stride_src);
    row.packed = p.sh_packed;
    row.bounds = p.sh_bounds;
    row.base = sh_addr_base(a, gid);
    row.bounds_stride = a.bounds_stride;
    row.pair_pitch = a.pair_pitch;
    pb_color_vjp<D>(s, c, row, int(p.sb_base), v_rgb, g);

    pb_add3(p.vw_means + 3 * gid, g.v_mean);
    pb_add4(p.vw_quats + 4 * gid, g.v_quat);
    pb_add3(p.vw_scales + 3 * gid, g.v_scale);
    pb_add1(p.vw_opacities + gid, g.v_opacity);
    pb_add3(p.vw_dc + 3 * gid, g.v_dc);
    pb_scatter_color(elem_at(p.vw_sh, sh_out), g, int(p.sb_base));

    if (kViewmatGrad != 0)
        pb_scatter_viewmat(p.v_viewmats, cid, g.v_R, g.v_t);
}

#define _pb_call_2d(M, D) _pb_run_3dgs<M, D>(p, idx)

[shader("compute")]
[numthreads(128, 1, 1)]
void projection_bwd_3dgs(uint3 wg: SV_GroupID, uint tid: SV_GroupThreadID,
                         uniform ProjectionBwd3dgsParams* pp) {
    ProjectionBwd3dgsParams p = *pp;
    uint idx = (wg.y * p.wgs_per_row + wg.x) * 128 + tid;
    uint total = (kPacked != 0) ? p.N : p.C * p.N;
    if (idx >= total) return;
    SS_DISPATCH_CAM_DIST(_pb_call_2d)
}
#undef _pb_call_2d

// ---------------------------------------------------------------------------
// 3DGUT: ScreenBuffer grads {scale, opacity, rgb}.
// ---------------------------------------------------------------------------

struct ProjectionBwd3dgutParams {
    float* means;
    float* quats;
    float* scales;
    float* opacities;
    float* features_dc;
    float* features_sh;
    float* viewmats;
    float4* intrins;
    float* dist_coeffs;
    int* camera_ids;
    int* gaussian_ids;
    uint2* aabb;        // packed, aabb16.slang
    // screen grads {scale, opac, rgb}
    float* vs_screen;  // [.., SCRG_STRIDE]
    // world grads (outputs)
    float* vw_means;
    float* vw_quats;
    float* vw_scales;
    float* vw_opacities;
    float* vw_dc;
    float* vw_sh;
    float* v_viewmats;
    uint* sh_packed;
    float2* sh_bounds;
    i64mem_t sh_bounds_stride;
    uint32_t sh_stride_src;
    uint32_t sh_stride_v;
    uint32_t C;
    uint32_t N;
    uint32_t width;
    uint32_t height;
    uint32_t wgs_per_row;
    uint32_t num_sh_buffer;
    uint32_t sb_base;  // float3 coefficient of the first lobe in a row
    uint32_t _pad0;
};

void _pb_run_3dgut<let cam : CameraModelType, D : ICameraDistortion>(
    ProjectionBwd3dgutParams p, uint idx) {
    uint cid, gid;
    if (kPacked != 0) {
        cid = uint(p.camera_ids[idx]);
        gid = uint(p.gaussian_ids[idx]);
    } else {
        if (aabb16_is_empty(p.aabb[idx]))
            return;
        cid = (idx / p.N) % p.C;
        gid = idx % p.N;
    }

    PbCamera<D> c = pb_load_camera<D>(p.viewmats, p.intrins, p.dist_coeffs,
                                      cid);
    PbSplat s = pb_load_splat(p.means, p.quats, p.scales, p.opacities,
                              p.features_dc, gid);

    float* v_row = scrg_row(p.vs_screen, idx);
    float3 v_sscale = scrg_scale(v_row);
    float v_sopac = scrg_opac(v_row);
    float3 v_rgb = scrg_rgb(v_row);

    PbGrads g = pb_grads_zero();
    pb_vjp_3dgut<cam, D>(s, c, p.width, p.height, v_sscale, v_sopac, g);
    ShAddrW a = sh_quant_addr_w(p.num_sh_buffer,
                                i64mem_get(p.sh_bounds_stride));
    gindex_t sh_out = (gindex_t)gid * (gindex_t)p.sh_stride_v;
    ColorRow row;
    row.fp32 =
        elem_at(p.features_sh, (gindex_t)gid * (gindex_t)p.sh_stride_src);
    row.packed = p.sh_packed;
    row.bounds = p.sh_bounds;
    row.base = sh_addr_base(a, gid);
    row.bounds_stride = a.bounds_stride;
    row.pair_pitch = a.pair_pitch;
    pb_color_vjp<D>(s, c, row, int(p.sb_base), v_rgb, g);

    pb_add3(p.vw_means + 3 * gid, g.v_mean);
    pb_add4(p.vw_quats + 4 * gid, g.v_quat);
    pb_add3(p.vw_scales + 3 * gid, g.v_scale);
    pb_add1(p.vw_opacities + gid, g.v_opacity);
    pb_add3(p.vw_dc + 3 * gid, g.v_dc);
    pb_scatter_color(elem_at(p.vw_sh, sh_out), g, int(p.sb_base));

    if (kViewmatGrad != 0)
        pb_scatter_viewmat(p.v_viewmats, cid, g.v_R, g.v_t);
}

#define _pb_call_3d(M, D) _pb_run_3dgut<M, D>(p, idx)

[shader("compute")]
[numthreads(128, 1, 1)]
void projection_bwd_3dgut(uint3 wg: SV_GroupID, uint tid: SV_GroupThreadID,
                          uniform ProjectionBwd3dgutParams* pp) {
    ProjectionBwd3dgutParams p = *pp;
    uint idx = (wg.y * p.wgs_per_row + wg.x) * 128 + tid;
    uint total = (kPacked != 0) ? p.N : p.C * p.N;
    if (idx >= total) return;
    SS_DISPATCH_CAM_DIST(_pb_call_3d)
}
#undef _pb_call_3d

// Declared last: spec IDs follow declaration order (see dist_spec.slang).
[SpecializationConstant]
const int kDistortion = 0;
