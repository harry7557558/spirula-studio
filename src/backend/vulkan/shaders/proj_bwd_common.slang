// Shared machinery for the projection-backward family (plain, grad-quant,
// fused projection-bwd-optimizer): splat/camera loaders, the per-intersection
// projection VJPs over primitive_3dgs.slang's autodiff exports, and the
// colour VJP.
//
// Declares spec constants 0..5 for the whole family: an includer lists its
// own AFTER this include and kDistortion last, matching its host SpecList.
// Include AFTER primitive_3dgs.slang / harmonics.slang / sh_quant.slang /
// sh_vjp.slang / view_color.slang.

#include "int64_compat.slang"
#include "dist_spec.slang"

[SpecializationConstant]
const int kCameraModel = 0;
[SpecializationConstant]
const int kShDegree = 0;
[SpecializationConstant]
const int kAntialiased = 0;
[SpecializationConstant]
const int kShValueBits = 0;
[SpecializationConstant]
const int kPacked = 0;
[SpecializationConstant]
const int kSbLobes = 0;

struct PbSplat {
    float3 mean;
    float4 quat;
    float3 scale;     // log
    float in_opacity; // logit
    float3 dc;
};

[ForceInline]
PbSplat pb_load_splat(float* means, float* quats, float* scales,
                      float* opacities, float* features_dc, uint gid) {
    PbSplat s;
    s.mean = float3(means[3 * gid], means[3 * gid + 1], means[3 * gid + 2]);
    s.quat = float4(quats[4 * gid], quats[4 * gid + 1], quats[4 * gid + 2],
                    quats[4 * gid + 3]);
    s.scale = float3(scales[3 * gid], scales[3 * gid + 1],
                     scales[3 * gid + 2]);
    s.in_opacity = opacities[gid];
    s.dc = float3(features_dc[3 * gid], features_dc[3 * gid + 1],
                  features_dc[3 * gid + 2]);
    return s;
}

struct PbCamera<D : ICameraDistortion> {
    float3x3 R;
    float3 t;
    float4 intrin;
    float dist[D.kNumParams];
};

[ForceInline]
PbCamera<D> pb_load_camera<D : ICameraDistortion>(
    float* viewmats, float4* intrins, float* dist_coeffs, uint cid) {
    PbCamera<D> c;
    float* vm = viewmats + cid * 16;
    [ForceUnroll]
    for (int r = 0; r < 3; r++) {
        c.R[r] = float3(vm[4 * r + 0], vm[4 * r + 1], vm[4 * r + 2]);
        c.t[r] = vm[4 * r + 3];
    }
    c.intrin = intrins[cid];
    load_dist_coeffs<D>(dist_coeffs, cid, c.dist);
    return c;
}

// Register gradient accumulator for one splat (all VJP wrappers add into it).
struct PbGrads {
    float3 v_mean;
    float4 v_quat;
    float3 v_scale;
    float v_opacity;
    float3 v_dc;
    float3 v_sh[kVcMaxShCoeffs];
    float3 v_sb[kVcMaxSbCoeffs];
    float3x3 v_R;
    float3 v_t;
};

[ForceInline]
PbGrads pb_grads_zero() {
    PbGrads g;
    g.v_mean = float3(0.0f);
    g.v_quat = float4(0.0f);
    g.v_scale = float3(0.0f);
    g.v_opacity = 0.0f;
    g.v_dc = float3(0.0f);
    for (int j = 0; j < kVcMaxShCoeffs; j++)
        g.v_sh[j] = float3(0.0f);
    for (int j = 0; j < kVcMaxSbCoeffs; j++)
        g.v_sb[j] = float3(0.0f);
    g.v_R = float3x3(0.0f);
    g.v_t = float3(0.0f);
    return g;
}

// primitive_3dgs.slang exports one VJP per (camera model, tier); this generic
// conformance is the same body, reached with both axes still symbolic so the
// callers can stay generic and fold once at the entry point.
struct PbProj<let cam : CameraModelType, D : ICameraDistortion,
              let eval3d : bool> : _DiffProjection3DGS<D.kNumParams> {
    [ForceInline]
    [Differentiable]
    static void projection(_projection_3dgs_ARGS(D.kNumParams)) {
        return projection_3dgs<cam, D, true, eval3d, false>(
            antialiased, mean, quat, scale, in_opacity, R, t,
            fx, fy, cx, cy, dist_coeffs, image_width, image_height,
            aabb_xyxy, sorting_depth, radius, mean2d, depth, conic, opacity);
    }
};

// One intersection's projection VJP, 2D (3DGS / Mip) screen layout
// {xy, depth, conic, opac}. kAntialiased selects Mip.
[ForceInline]
void pb_vjp_2d<let cam : CameraModelType, D : ICameraDistortion>(
    PbSplat s, PbCamera<D> c, uint width, uint height, float2 v_xy,
    float v_depth, float3 v_conic, float v_opac, inout PbGrads g) {
    _projection_3dgs_vjp<D.kNumParams, PbProj<cam, D, false> >(
        kAntialiased != 0, s.mean, s.quat, s.scale, s.in_opacity, c.R, c.t,
        c.intrin.x, c.intrin.y, c.intrin.z, c.intrin.w, c.dist, width, height,
        v_xy, v_depth, v_conic, v_opac, g.v_mean, g.v_quat, g.v_scale,
        g.v_opacity, g.v_R, g.v_t);
}

// One intersection's projection VJP, 3DGUT screen layout {scale, opac}: the
// screen-scale grad feeds the conic slot with v_mean2d = 0, v_depth = 0
// (mirrors Primitive3DGUT::project_vjp), antialiased always false.
[ForceInline]
void pb_vjp_3dgut<let cam : CameraModelType, D : ICameraDistortion>(
    PbSplat s, PbCamera<D> c, uint width, uint height, float3 v_sscale,
    float v_sopac, inout PbGrads g) {
    _projection_3dgs_vjp<D.kNumParams, PbProj<cam, D, true> >(
        false, s.mean, s.quat, s.scale, s.in_opacity, c.R, c.t, c.intrin.x,
        c.intrin.y, c.intrin.z, c.intrin.w, c.dist, width, height,
        float2(0.0f), 0.0f, v_sscale, v_sopac, g.v_mean, g.v_quat, g.v_scale,
        g.v_opacity, g.v_R, g.v_t);
}

// Colour VJP with the value-quant bit depth folded from kShValueBits
// (generic args must be parse-time constants; the branch folds away).
[ForceInline]
void pb_color_vjp<D : ICameraDistortion>(PbSplat s, PbCamera<D> c,
                                         ColorRow row, int sb_base,
                                         float3 v_rgb, inout PbGrads g) {
    if (kShValueBits == 8)
        color_vjp<8>(kShDegree, kSbLobes, sb_base, s.mean, c.R, c.t, s.dc,
                     row, v_rgb, g.v_dc, g.v_sh, g.v_sb, g.v_mean, g.v_R,
                     g.v_t);
    else if (kShValueBits == 16)
        color_vjp<16>(kShDegree, kSbLobes, sb_base, s.mean, c.R, c.t, s.dc,
                      row, v_rgb, g.v_dc, g.v_sh, g.v_sb, g.v_mean, g.v_R,
                      g.v_t);
    else
        color_vjp<0>(kShDegree, kSbLobes, sb_base, s.mean, c.R, c.t, s.dc,
                     row, v_rgb, g.v_dc, g.v_sh, g.v_sb, g.v_mean, g.v_R,
                     g.v_t);
}
