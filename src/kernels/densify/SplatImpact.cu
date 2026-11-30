// SplatImpact.cu -- how much each 2D splat changes the training renders, and
// the retirement of the splats that change them least, so the next MCMC
// relocation moves them where detail is missing.
//
// Part of the Densify family -- see DensifyCommon.cuh.

#include "kernels/densify/DensifyCommon.cuh"

#include "shaders/screen_layout.h"

// FragmentFwd::evaluate_alpha of a 2D screen row, with the forward's cull.
__device__ __forceinline__ float splat_impact_alpha(
    const float* __restrict__ r, float px, float py, float kernel_cut
) {
    const float opac = r[SCR2_OPAC];
    if (!(opac > ALPHA_THRESHOLD))
        return 0.f;
    const float dx = r[SCR2_XY] - px, dy = r[SCR2_XY + 1] - py;
    const float sigma = 0.5f * (r[SCR2_CONIC] * dx * dx + r[SCR2_CONIC + 2] * dy * dy) +
                        r[SCR2_CONIC + 1] * dx * dy;
    if (sigma < 0.f)
        return 0.f;
    float vis = __expf(-sigma);
    if (kernel_cut > 0.f)
        vis = sigma < kernel_cut
            ? (vis - __expf(-kernel_cut)) / (1.f - __expf(-kernel_cut)) : 0.f;
    return fminf(0.999f, opac * vis);
}

// One thread per 4x4 pixel block, at the pixel `phase` selects. It replays
// rasterize_to_pixels_3dgs_fwd's blend, so the alpha tests and the last
// contributor must match it. Derivation: docs/notes/relocate-low-impact.md.
__global__ void splat_impact_kernel(
    uint32_t I, uint32_t N, uint32_t width, uint32_t height,
    uint32_t tile_width, uint32_t tile_height, int macro_log2,
    uint32_t phase, float kernel_cut,
    const float* __restrict__ screen,
    const int32_t* __restrict__ gaussian_ids,
    const int32_t* __restrict__ tile_offsets,
    const int32_t* __restrict__ flatten_ids,
    const float* __restrict__ render_Ts,
    const int32_t* __restrict__ last_ids,
    float* __restrict__ impact
) {
    const uint32_t image_id = blockIdx.z;
    const uint32_t px = (blockIdx.x * blockDim.x + threadIdx.x) * 4 + (phase & 3u);
    const uint32_t py = (blockIdx.y * blockDim.y + threadIdx.y) * 4 + (phase >> 2);
    if (image_id >= I || px >= width || py >= height)
        return;
    const size_t pix = ((size_t)image_id * height + py) * width + px;
    if (!(render_Ts[pix] < 1.f))
        return;

    const uint32_t tile_id = ((py / TILE_SIZE_Y) >> macro_log2) * tile_width +
                             ((px / TILE_SIZE_X) >> macro_log2);
    const int range_start = tile_offsets[image_id * tile_height * tile_width + tile_id];
    const int last = last_ids[pix];
    const float cx = (float)px + 0.5f, cy = (float)py + 0.5f;

    // First pass: the pixel colour, which the second pass peels splat by splat.
    float3 rest = {0.f, 0.f, 0.f};
    float T = 1.f;
    for (int gi = range_start; gi <= last; gi++) {
        const float* r = screen + (size_t)SCR2_STRIDE * flatten_ids[gi];
        const float alpha = splat_impact_alpha(r, cx, cy, kernel_cut);
        if (alpha <= ALPHA_THRESHOLD)
            continue;
        const float w = alpha * T;
        rest.x += r[SCR2_RGB] * w;
        rest.y += r[SCR2_RGB + 1] * w;
        rest.z += r[SCR2_RGB + 2] * w;
        T *= 1.f - alpha;
    }

    T = 1.f;
    for (int gi = range_start; gi <= last; gi++) {
        const int g = flatten_ids[gi];
        const float* r = screen + (size_t)SCR2_STRIDE * g;
        const float alpha = splat_impact_alpha(r, cx, cy, kernel_cut);
        if (alpha <= ALPHA_THRESHOLD)
            continue;
        const float3 src = {r[SCR2_RGB] * T, r[SCR2_RGB + 1] * T, r[SCR2_RGB + 2] * T};
        const float k = gi == last ? alpha : alpha / (1.f - alpha);
        const float3 d = gi == last
            ? float3{k * src.x, k * src.y, k * src.z}
            : float3{k * (src.x - rest.x), k * (src.y - rest.y), k * (src.z - rest.z)};
        const uint32_t wid = N == 0 ? (uint32_t)gaussian_ids[g] : (uint32_t)g % N;
        // The floor tells a sampled splat that changes nothing from one no
        // sample reached; only the former is ever retired.
        atomicAdd(impact + wid, fmaxf(d.x * d.x + d.y * d.y + d.z * d.z, 1e-30f));
        rest.x -= alpha * src.x;
        rest.y -= alpha * src.y;
        rest.z -= alpha * src.z;
        T *= 1.f - alpha;
    }
}


/*[AutoHeaderGeneratorExport]*/
void splat_impact_tensor(
    int64_t num_splats,
    DeviceTensorFloatND screen,  // splats_s[0] of a 2D primitive
    DeviceVector<int32_t> gaussian_ids,
    uint32_t image_width,
    uint32_t image_height,
    DeviceTensor3D<int32_t> tile_offsets,
    DeviceVector<int32_t> flatten_ids,
    int macro_log2,
    DeviceTensor3D<float> render_Ts,
    DeviceTensor3D<int32_t> last_ids,
    float kernel_cut,
    uint32_t phase,              // which pixel of each 4x4 block, mod 16
    DeviceVector<float> impact   // [N], accumulated
) {
    const uint32_t I = (uint32_t)render_Ts.size<0>();
    if (flatten_ids.size() == 0 || I == 0) return;
    const bool packed = gaussian_ids.data_ptr() != nullptr;
    dim3 block(8, 8, 1);
    dim3 grid(_CEIL_DIV(_CEIL_DIV(image_width, 4u), 8u),
              _CEIL_DIV(_CEIL_DIV(image_height, 4u), 8u), I);
    splat_impact_kernel<<<grid, block>>>(
        I, packed ? 0u : (uint32_t)num_splats, image_width, image_height,
        (uint32_t)tile_offsets.size<2>(), (uint32_t)tile_offsets.size<1>(),
        macro_log2, phase & 15u, kernel_cut,
        screen.data_ptr(), gaussian_ids.data_ptr(), tile_offsets.data_ptr(),
        flatten_ids.data_ptr(), render_Ts.data_ptr(), last_ids.data_ptr(),
        impact.data_ptr());
    CHECK_DEVICE_ERROR(cudaGetLastError());
}


// A near-zero opacity fails the opacity dead test; a zero peak weight fails
// the weight test.
__global__ void retire_low_impact_kernel(
    long num_splats, float threshold,
    const float* __restrict__ impact,
    float* __restrict__ logit_opacs,
    float* __restrict__ max_weight  // null when the weight test is off
) {
    size_t idx = blockIdx.x * blockDim.x + threadIdx.x;
    if (idx >= num_splats)
        return;
    const float s = impact[idx];
    if (s > 0.f && s <= threshold) {
        logit_opacs[idx] = -30.f;
        if (max_weight)
            max_weight[idx] = 0.f;
    }
}


/*[AutoHeaderGeneratorExport]*/
void retire_low_impact_tensor(
    int64_t num_splats,
    float threshold,
    DeviceVector<float> impact,
    DeviceVector<float> opacs,
    DeviceVector<float> max_weight
) {
    if (num_splats <= 0) return;
    retire_low_impact_kernel<<<_LAUNCH_ARGS_1D(num_splats, 256)>>>(
        num_splats, threshold, impact.data_ptr(), opacs.data_ptr(), max_weight.data_ptr());
    CHECK_DEVICE_ERROR(cudaGetLastError());
}
