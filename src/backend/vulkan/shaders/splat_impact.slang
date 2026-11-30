// Splat impact (mirrors kernels/densify/SplatImpact.cu): how much the training
// renders' RGB would change without each 2D splat, summed over one pixel per
// 4x4 block, and the retirement of the splats that change them least. Replays
// rasterize_fwd_2d's blend, so the alpha tests and the last contributor must
// stay identical to it.

#define CudaDeviceExport ForceInline
#include "shaders/projection_utils.slang"
#undef CudaDeviceExport

#include "raster_common.slang"
#include "screen.slang"
#include "atomic_float.slang"

struct SplatImpactParams {  // via params ring
    float* s_screen;
    int* gaussian_ids;  // packed only (fallback-backed otherwise)
    int* tile_offsets;
    int* flatten_ids;
    float* render_Ts;   // [I,H,W]
    int* last_ids;      // [I,H,W]
    float* impact;      // [N] world ids
    uint32_t I;
    uint32_t N;         // 0 when packed
    uint32_t n_isects;
    uint32_t width;
    uint32_t height;
    uint32_t tile_width;
    uint32_t tile_height;
    uint32_t macro_log2;
    uint32_t phase;     // 0..15: which pixel of each 4x4 block
    float kernel_cut;
};

[ForceInline]
float _impact_alpha(float* r, float2 pix, float cut) {
    float opac = scr2_opac(r);
    if (!(opac > ALPHA_THRESHOLD)) return 0.0f;
    float2 d = scr2_xy(r) - pix;
    float3 conic = scr2_conic(r);
    float sigma = 0.5f * (conic.x * d.x * d.x + conic.z * d.y * d.y) +
                  conic.y * d.x * d.y;
    if (sigma < 0.0f) return 0.0f;
    return min(0.999f, opac * kernel_vis(sigma, cut));
}

// Derivation of the per-splat change: docs/notes/relocate-low-impact.md.
[shader("compute")]
[numthreads(8, 8, 1)]
void splat_impact_2d(uint3 wg: SV_GroupID, uint3 lt: SV_GroupThreadID,
                     uniform SplatImpactParams* pp) {
    SplatImpactParams p = *pp;
    uint image_id = wg.x;
    uint px = (wg.z * 8 + lt.x) * 4 + (p.phase & 3u);
    uint py = (wg.y * 8 + lt.y) * 4 + (p.phase >> 2);
    if (px >= p.width || py >= p.height) return;
    uint pix = image_id * p.height * p.width + py * p.width + px;
    if (!(p.render_Ts[pix] < 1.0f)) return;  // nothing blended here

    uint tile_id = macro_tile_id(py / TILE_SIZE_Y, px / TILE_SIZE_X,
                                 p.tile_width, p.macro_log2);
    int range_start = p.tile_offsets[image_id * p.tile_height * p.tile_width + tile_id];
    int last = p.last_ids[pix];
    float2 center = float2(float(px) + 0.5f, float(py) + 0.5f);

    // First pass: the pixel colour, which the second pass peels splat by splat.
    float3 rest = float3(0.0f);
    float T = 1.0f;
    for (int gi = range_start; gi <= last; gi++) {
        float* r = scr2_row(p.s_screen, p.flatten_ids[gi]);
        float alpha = _impact_alpha(r, center, p.kernel_cut);
        if (alpha <= ALPHA_THRESHOLD) continue;
        rest += scr2_rgb(r) * (alpha * T);
        T *= 1.0f - alpha;
    }

    T = 1.0f;
    for (int gi = range_start; gi <= last; gi++) {
        int g = p.flatten_ids[gi];
        float* r = scr2_row(p.s_screen, g);
        float alpha = _impact_alpha(r, center, p.kernel_cut);
        if (alpha <= ALPHA_THRESHOLD) continue;
        float3 src = scr2_rgb(r) * T;
        float3 d = gi == last ? alpha * src
                              : (alpha / (1.0f - alpha)) * (src - rest);
        uint wid = p.N == 0u ? uint(p.gaussian_ids[g]) : uint(g) % p.N;
        // The floor tells a sampled splat that changes nothing from one no
        // sample reached; only the former is ever retired.
        atomic_add_f32(p.impact + wid, max(dot(d, d), 1e-30f));
        rest -= alpha * src;
        T *= 1.0f - alpha;
    }
}

struct RetireLowImpactParams {  // 40 bytes: pushed directly
    float* impact;
    float* logit_opacs;
    float* max_weight;  // has_max_weight gates; fallback-backed
    float threshold;
    uint num_splats;
    uint wgs_per_row;
    uint has_max_weight;
};

// A near-zero opacity fails the opacity dead test; a zero peak weight fails
// the weight test.
[shader("compute")]
[numthreads(256, 1, 1)]
void retire_low_impact(uint3 wg: SV_GroupID, uint tid: SV_GroupThreadID,
                       uniform RetireLowImpactParams p) {
    uint idx = (wg.y * p.wgs_per_row + wg.x) * 256 + tid;
    if (idx >= p.num_splats) return;
    float s = p.impact[idx];
    if (s > 0.0f && s <= p.threshold) {
        p.logit_opacs[idx] = -30.0f;
        if (p.has_max_weight != 0u) p.max_weight[idx] = 0.0f;
    }
}
