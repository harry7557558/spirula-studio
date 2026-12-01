// Background spherical-harmonics skybox (Vulkan backend), mirroring
// kernels/background/BackgroundSphericalHarmonics.cu. kShDegree and
// kDistortion (declared last) are specialization constants. The backward sums
// a thread's pixels in registers (sh_dir_coeffs_grad_add), writes a row of
// partials per workgroup, and a reduce pass folds the rows: no atomics.
//
// Coefficients are flat float*, not float3*: MoltenVK's SPIR-V -> MSL
// translation cannot do arithmetic on a packed_float3 physical-storage
// pointer, so the forward bypasses the float3* sh{N}_*_dir wrappers.

#define CudaDeviceExport ForceInline
#include "int64_compat.slang"
#include "shaders/projection_utils.slang"
#include "shaders/harmonics.slang"
#undef CudaDeviceExport
#include "dist_spec.slang"
#include "skybox_grad.slang"

[SpecializationConstant]
const int kShDegree = 0;

struct BackgroundShFwdParams {  // 56 bytes: pushed directly
    float* viewmats;     // [B,16] row-major world->camera
    float4* intrins;     // [B] fx, fy, cx, cy
    float* dist_coeffs;  // [B,8] or null
    float* sh_coeffs;    // [(kShDegree+1)^2, 3]
    float* out_img;      // [B,H,W,3]
    uint32_t width;
    uint32_t height;
    uint32_t B;
    int camera_model;
};

// Workgroups are a flat 128x1 pixel-row segment (not the CUDA kernel's
// 16x16): REQUIRE_FULL_SUBGROUPS demands the X dimension be a multiple of
// the pinned subgroup size (README subgroup rules). Grid (ceil(W/128), H, B).
#define _bg_ray(D) \
    ray_ok = pixel_ray<D>(p.dist_coeffs, bi, p.camera_model, uv, raydir)

[shader("compute")]
[numthreads(128, 1, 1)]
void background_sh_fwd(uint3 gtid: SV_DispatchThreadID,
                       uniform BackgroundShFwdParams p) {
    uint px = gtid.x, py = gtid.y, bi = gtid.z;
    if (px >= p.width || py >= p.height || bi >= p.B) return;
    uint pix_id = (bi * p.height + py) * p.width + px;

    // Per-batch camera (indexed directly by bi; see the CUDA kernel's note
    // on why this is NOT a global camera id).
    float* vm = p.viewmats + bi * 16;
    float3x3 R;
    [ForceUnroll]
    for (int r = 0; r < 3; r++)
        R[r] = float3(vm[4 * r + 0], vm[4 * r + 1], vm[4 * r + 2]);
    float4 intrin = p.intrins[bi];

    float2 uv = float2((float(px) + 0.5f - intrin.z) / intrin.x,
                       (float(py) + 0.5f - intrin.w) / intrin.y);

    float3 color = float3(0.0f);
    float3 raydir = float3(0.0f);
    bool ray_ok = false;
    SS_DISPATCH_DIST(_bg_ray)
    if (ray_ok) {
        float3 dir = transform_ray_d(R, raydir);
        float3 dc = float3(p.sh_coeffs[0], p.sh_coeffs[1], p.sh_coeffs[2]);
        float* coeffs_l1 = p.sh_coeffs + 3;
        switch (kShDegree) {
        case 0: color = sh_coeffs_to_color(0, dir, dc, coeffs_l1); break;
        case 1: color = sh_coeffs_to_color(1, dir, dc, coeffs_l1); break;
        case 2: color = sh_coeffs_to_color(2, dir, dc, coeffs_l1); break;
        case 3: color = sh_coeffs_to_color(3, dir, dc, coeffs_l1); break;
        case 4: color = sh_coeffs_to_color(4, dir, dc, coeffs_l1); break;
        }
        color = max(color + 0.5f, float3(0.0f));
    }
    p.out_img[3 * pix_id + 0] = color.x;
    p.out_img[3 * pix_id + 1] = color.y;
    p.out_img[3 * pix_id + 2] = color.z;
}

// ---------------------------------------------------------------------------
// Backward: grid (groups_x, B); a workgroup strides over one image.
// ---------------------------------------------------------------------------

static const uint kBgBwdMaxWaves = 32;  // subgroups of 8 lanes or more

struct BackgroundShBwdParams {  // 104 bytes: pushed directly
    float* viewmats;      // [B,16]
    float4* intrins;      // [B]
    float* dist_coeffs;   // [B,8] (fallback-backed)
    float* out_color;     // [B,H,W,3] forward output (clamp mask)
    float* v_render;      // skybox_image_grad's inputs
    float* transmittance;
    uint* draw_mask;
    float* partials;      // [groups_x * B, K * 3], every row written
    uint32_t width;
    uint32_t height;
    uint32_t B;
    int camera_model;
    uint32_t groups_x;
    uint32_t draw, masked;
    int mask_h, mask_w;
    uint32_t _pad0;
};

[ForceInline]
bool _bg_finitef(float v) {
    return (asuint(v) & 0x7f800000u) != 0x7f800000u;
}

groupshared float3 _bgsh_part[kBgBwdMaxWaves][25];

[shader("compute")]
[numthreads(256, 1, 1)]
void background_sh_bwd(uint3 wg: SV_GroupID, uint tid: SV_GroupThreadID,
                       uniform BackgroundShBwdParams p) {
    const int K = (kShDegree + 1) * (kShDegree + 1);
    uint bi = wg.y;
    float* vm = p.viewmats + bi * 16;
    float3x3 R;
    [ForceUnroll]
    for (int r = 0; r < 3; r++)
        R[r] = float3(vm[4 * r + 0], vm[4 * r + 1], vm[4 * r + 2]);
    float4 intrin = p.intrins[bi];

    float3 acc[25];
    [ForceUnroll]
    for (int i = 0; i < 25; i++) acc[i] = float3(0.0f);
    uint hw = p.width * p.height;
    for (uint rem = wg.x * 256 + tid; rem < hw; rem += p.groups_x * 256) {
        uint py = rem / p.width, px = rem % p.width;
        uint pix = bi * hw + rem;
        float3 v_color = skybox_image_grad(p.v_render, p.transmittance, p.draw != 0,
                                           p.masked != 0, p.draw_mask, p.mask_w, p.mask_h,
                                           bi, px, py, p.width, p.height, pix);
        // dL/d(post-clamp) -> dL/d(pre-clamp): zero where the clamp kicked in.
        float3 color = float3(p.out_color[3 * pix], p.out_color[3 * pix + 1],
                              p.out_color[3 * pix + 2]);
        if (color.x == 0.0f || !_bg_finitef(v_color.x)) v_color.x = 0.0f;
        if (color.y == 0.0f || !_bg_finitef(v_color.y)) v_color.y = 0.0f;
        if (color.z == 0.0f || !_bg_finitef(v_color.z)) v_color.z = 0.0f;
        if (all(v_color == float3(0.0f))) continue;

        float2 uv = float2((float(px) + 0.5f - intrin.z) / intrin.x,
                           (float(py) + 0.5f - intrin.w) / intrin.y);
        float3 raydir = float3(0.0f);
        bool ray_ok = false;
        SS_DISPATCH_DIST(_bg_ray)
        if (!ray_ok) continue;
        // The ray's gradient is dropped: the engine holds cameras fixed.
        float3 dir = transform_ray_d(R, raydir);
        switch (kShDegree) {
        case 0: sh_dir_coeffs_grad_add(0, dir, v_color, acc); break;
        case 1: sh_dir_coeffs_grad_add(1, dir, v_color, acc); break;
        case 2: sh_dir_coeffs_grad_add(2, dir, v_color, acc); break;
        case 3: sh_dir_coeffs_grad_add(3, dir, v_color, acc); break;
        case 4: sh_dir_coeffs_grad_add(4, dir, v_color, acc); break;
        }
    }

    uint wsize = WaveGetLaneCount();
    [ForceUnroll]
    for (int i = 0; i < 25; i++) {
        if (i < K) {
            float3 s = WaveActiveSum(acc[i]);
            if (WaveIsFirstLane()) _bgsh_part[tid / wsize][i] = s;
        }
    }
    GroupMemoryBarrierWithGroupSync();
    uint row = wg.y * p.groups_x + wg.x;
    for (uint j = tid; j < uint(K) * 3; j += 256) {
        float s = 0.0f;
        for (uint w = 0; w < 256 / wsize; w++) s += _bgsh_part[w][j / 3][j % 3];
        p.partials[row * uint(K) * 3 + j] = _bg_finitef(s) ? s : 0.0f;
    }
}

struct BackgroundShBwdReduceParams {  // 24 bytes: pushed directly
    float* partials;      // [rows, K * 3]
    float* v_sh_coeffs;   // [K,3] accumulated
    uint32_t k3;          // K * 3
    uint32_t rows;
};

groupshared float _bgsh_red[256];

// One workgroup per output scalar (grid.x = k3): its threads stride over the
// rows, then a groupshared tree folds them, so the sum does not depend on the
// subgroup size.
[shader("compute")]
[numthreads(256, 1, 1)]
void background_sh_bwd_reduce(uint3 wg: SV_GroupID, uint tid: SV_GroupThreadID,
                              uniform BackgroundShBwdReduceParams p) {
    uint col = wg.x;
    if (col >= p.k3) return;  // whole workgroup shares col: uniform, no barrier split
    float s = 0.0f;
    for (uint i = tid; i < p.rows; i += 256)
        s += p.partials[i * p.k3 + col];

    GroupMemoryBarrierWithGroupSync();
    _bgsh_red[tid] = s;
    GroupMemoryBarrierWithGroupSync();
    [ForceUnroll]
    for (uint st = 128; st > 0; st >>= 1) {
        if (tid < st) _bgsh_red[tid] += _bgsh_red[tid + st];
        GroupMemoryBarrierWithGroupSync();
    }
    if (tid == 0) p.v_sh_coeffs[col] += _bgsh_red[0];
}

#undef _bg_ray

// Declared last: spec IDs follow declaration order (see dist_spec.slang).
[SpecializationConstant]
const int kDistortion = 0;
