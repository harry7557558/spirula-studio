// Relocation.cu -- splat relocation with long-axis split, including the quantized optim-state carry-over.
//
// Part of the Densify family -- see DensifyCommon.cuh.

#include "kernels/densify/DensifyQuantCopy.cuh"
#include "kernels/densify/DensifyInternal.cuh"

#include <algorithm>

// ================
// Relocation
// ================


template<typename g_features_sh_t3>
__global__ void relocate_with_long_axis_split_kernel(
    int64_t cur_num_splats,
    int64_t num_new_splats,
    float split_opacity_k,
    bool reset_parent,
    int32_t* __restrict__ src_indices,
    int32_t* __restrict__ dst_indices,
    float3*__restrict__ means, float3*__restrict__ g1_means, float3*__restrict__ g2_means,
    float4*__restrict__ quats, float4*__restrict__ g1_quats, float4*__restrict__ g2_quats,
    float3*__restrict__ scales, float3*__restrict__ g1_scales, float3*__restrict__ g2_scales,
    float*__restrict__ opacs, float*__restrict__ g1_opacs, float*__restrict__ g2_opacs,
    float3*__restrict__ features_dc, float3*__restrict__ g1_features_dc, float3*__restrict__ g2_features_dc,
    int num_sh, float3*__restrict__ features_sh, g_features_sh_t3*__restrict__ g1_features_sh, g_features_sh_t3*__restrict__ g2_features_sh,
    const float4* __restrict__ sh_quant_bounds,  // nullptr in non-quant mode
    bool sh_bounds_per_splat,
    NonShQuantState non_sh,
    float2*__restrict__ densify_accum_buffer,
    float2*__restrict__ export_score,
    int32_t* __restrict__ bias_correction_steps,
    uint32_t* __restrict__ visit_counters,
    float* __restrict__ max_weight,
    float4* __restrict__ projective_state, float* __restrict__ projective_information
) {
    size_t idx = blockIdx.x * blockDim.x + threadIdx.x;
    if (idx >= num_new_splats)
        return;

    int64_t idx_src = src_indices[idx];
    int64_t idx_dst = dst_indices == nullptr ? cur_num_splats + idx : dst_indices[idx];

    // geometry - long axis split
    float3 mean = means[idx_src], mean_delta;
    float3 scale = scales[idx_src], new_scale;
    float4 quat = quats[idx_src];
    float opac = opacs[idx_src], new_opac;
    SlangDensify::long_axis_split_3dgs(
        split_opacity_k,
        scale, opac, quat,
        &new_scale, &new_opac, &mean_delta
    );
    means[idx_src] = mean - mean_delta;
    means[idx_dst] = mean + mean_delta;
    scales[idx_src] = new_scale;
    scales[idx_dst] = new_scale;
    opacs[idx_src] = new_opac;
    opacs[idx_dst] = new_opac;
    quats[idx_dst] = quat;
    // Both halves keep the parent's peak weight, scaled as alpha is.
    if (max_weight) {
        float w = max_weight[idx_src] * sigmoid(new_opac) / fmaxf(sigmoid(opac), 1e-12f);
        max_weight[idx_src] = w;
        max_weight[idx_dst] = w;
    }

    if (projective_state) {
        projective_state[idx_dst] = projective_state[idx_src];
        projective_information[idx_dst] = projective_information[idx_src];
    }

    // appearance - copy
    features_dc[idx_dst] = features_dc[idx_src];
    // features_sh may be nullptr when SH-value quantization is on: the canonical
    // store lives in the packed buffer (copied below via _copy_quant_sh_value),
    // and the fp32 features_sh allocation is freed. Skip the fp32 copy then.
    if (features_sh) {
        for (int i = 0; i < num_sh; ++i)  // TODO: slow; more cache friendly way to do so?
            features_sh[num_sh*idx_dst+i] = features_sh[num_sh*idx_src+i];
    }

    // optimizer state - zero
#if 1
    // Non-SH Adam state: fp32 path zeros the g1_/g2_ buffers directly;
    // 16-bit quant path encodes (g1=0, g2=0) into the packed bytes against
    // the current per-splat-block bound (which may not include 0 -- the
    // encode clamps to the nearest endpoint and the next FPBO step's reduce
    // expands the bound).
    auto zero_state = [&](int64_t at) {
        if (g1_means) {
            g1_means[at] = make_float3(0.0f);
            g2_means[at] = make_float3(0.0f);
            g1_quats[at] = make_float4(0.0f);
            g2_quats[at] = make_float4(0.0f);
            g1_scales[at] = make_float3(0.0f);
            g2_scales[at] = make_float3(0.0f);
            g1_opacs[at] = 0.0f;
            g2_opacs[at] = 0.0f;
            g1_features_dc[at] = make_float3(0.0f);
            g2_features_dc[at] = make_float3(0.0f);
        }
        _zero_quant_non_sh_all(non_sh, at);
        if constexpr (sizeof(g_features_sh_t3) == sizeof(short3)) {
            // 8-bit quant path: write encoded (u=0, log_s=0) bytes; g1 and g2
            // alias the same packed buffer, so one pass covers both.
            _zero_quant_sh_for_splat<8>(
                (uint8_t*)g1_features_sh, at, num_sh,
                sh_quant_bounds, sh_bounds_per_splat);
        } else if constexpr (sizeof(g_features_sh_t3) == sizeof(uchar3)) {
            // 4-bit quant path: joint nibbles, 1 byte/cell. Same aliasing as 8-bit.
            _zero_quant_sh_for_splat<4>(
                (uint8_t*)g1_features_sh, at, num_sh,
                sh_quant_bounds, sh_bounds_per_splat);
        } else {
            for (int i = 0; i < num_sh; ++i) {  // TODO: slow; more cache friendly way to do so?
                g1_features_sh[num_sh*at+i] = g_features_sh_t3{0,0,0};
                g2_features_sh[num_sh*at+i] = g_features_sh_t3{0,0,0};
            }
        }
        if (bias_correction_steps)
            bias_correction_steps[at] = 0;
    };
    zero_state(idx_dst);
    // The parent's moments describe the splat it was before the split.
    if (reset_parent) zero_state(idx_src);
    if (visit_counters) {
        visit_counters[idx_src] = 0u;
        visit_counters[idx_dst] = 0u;
    }
#else
    // to avoid messing up Adam bias correction
    constexpr float k = 1.0f;
    g1_means[idx_dst] = g1_means[idx_src] = k*g1_means[idx_src];
    g2_means[idx_dst] = g2_means[idx_src] = k*g2_means[idx_src];
    g1_quats[idx_dst] = g1_quats[idx_src] = k*g1_quats[idx_src];
    g2_quats[idx_dst] = g2_quats[idx_src] = k*g2_quats[idx_src];
    g1_scales[idx_dst] = g1_scales[idx_src] = k*g1_scales[idx_src];
    g2_scales[idx_dst] = g2_scales[idx_src] = k*g2_scales[idx_src];
    g1_opacs[idx_dst] = g1_opacs[idx_src] = k*g1_opacs[idx_src];
    g2_opacs[idx_dst] = g2_opacs[idx_src] = k*g2_opacs[idx_src];
    g1_features_dc[idx_dst] = g1_features_dc[idx_src] = k*g1_features_dc[idx_src];
    g2_features_dc[idx_dst] = g2_features_dc[idx_src] = k*g2_features_dc[idx_src];
    for (int i = 0; i < num_sh; ++i) {  // TODO: slow; more cache friendly way to do so?
        g1_features_sh[num_sh*idx_dst+i] = g1_features_sh[num_sh*idx_src+i] = k*g1_features_sh[num_sh*idx_src+i];
        g2_features_sh[num_sh*idx_dst+i] = g2_features_sh[num_sh*idx_src+i] = k*g2_features_sh[num_sh*idx_src+i];
    }
    if (bias_correction_steps)
        bias_correction_steps[idx_dst] = bias_correction_steps[idx_src];
#endif

    // will be cleared after densification anyway but doesn't hurt to do so
    if (densify_accum_buffer)
        densify_accum_buffer[idx_dst] = densify_accum_buffer[idx_src];
    if (export_score) export_score[idx_dst] = export_score[idx_src];
}


// What removing a splat would change the loss by, squared, to first order:
// the optimizer's second moment of the opacity gradient over (1 - o)^2.
// A splat too young or too faint to judge reads as +inf.
__global__ void relocation_cost_kernel(
    int64_t num_splats,
    const float* __restrict__ opacities,
    const float* __restrict__ g2_opacs,  // fp32 state; nullptr when quantized
    const uint8_t* __restrict__ packed, const float4* __restrict__ bounds,
    const int32_t* __restrict__ steps,
    float beta2, float min_age, float min_opacity,
    float* __restrict__ cost
) {
    size_t idx = blockIdx.x * blockDim.x + threadIdx.x;
    if (idx >= num_splats) return;
    float g2 = packed != nullptr
        ? QuantizedAdamState<16, 256>::decode_g1g2(packed, idx, bounds[idx / 256]).y
        : g2_opacs[idx];
    float age = steps != nullptr ? (float)steps[idx] : 1e9f;
    float o = sigmoid(opacities[idx]);
    float v = g2 / (1.0f - powf(beta2, fmaxf(age, 1.0f)));
    bool ok = age >= min_age && o >= min_opacity && v > 0.0f;
    float om = 1.0f - o;
    cost[idx] = ok ? v / fmaxf(om * om, 1e-6f) : INFINITY;
}


__global__ void compute_relocation_mask_kernel(
    int64_t num_splats,
    float min_opacity,
    const float3* __restrict__ means,
    const float4* __restrict__ quats,
    const float3* __restrict__ scales,
    const float* __restrict__ opacities,
    const float3* __restrict__ features_dc,
    const uint32_t* __restrict__ visit_counters,
    uint32_t dead_after_steps,
    bool dead_by_opacity,
    const float* __restrict__ max_weight,
    float min_weight,
    const float* __restrict__ cost,  // live splats under cost_cut move too
    float cost_cut,
    bool* __restrict__ masks,
    int32_t* __restrict__ num_relocate,  // [2]: all, and the live ones of them
    int32_t* __restrict__ relocate_indices
) {
    size_t idx = blockIdx.x * blockDim.x + threadIdx.x;

    int num_relocate_delta = 0;

    if (idx < num_splats) {

        float3 mean = means[idx];
        float4 quat = quats[idx];
        float3 scale = scales[idx];
        float opac = opacities[idx];
        float3 feature_dc = features_dc[idx];

        bool is_low_opac = (dead_by_opacity && sigmoid(opac) <= min_opacity)
            || (max_weight != nullptr && max_weight[idx] <= min_weight);

        bool is_finite = isfinite(
            dot(mean, mean) / dot(quat, quat) + dot(scale, feature_dc) * opac
        );
        bool is_stale = visit_counters != nullptr && dead_after_steps != 0u
            && visit_unrendered_steps(visit_counters[idx]) >= dead_after_steps;
        bool relocate = is_low_opac || !is_finite || is_stale
            || SlangDensify::splat_scale_is_dead(scale);
        if (!relocate && cost != nullptr && cost[idx] < cost_cut) {
            relocate = true;
            atomicAdd(num_relocate + 1, 1);
        }

        masks[idx] = !relocate;

        num_relocate_delta = (int)relocate;
    }

    // warpAtomicAdd(num_relocate, num_relocate_delta);

    // TODO: faster way to do so
    if (num_relocate_delta)
        relocate_indices[atomicAdd(num_relocate, num_relocate_delta)] = (int32_t)idx;
}


// Returns how many dead splats were revived. `max_relocate` (<= 0 for no
// limit) is the churn budget: the rest stay dead until a later step.
/*[AutoHeaderGeneratorExport]*/
int64_t relocate_splats_with_long_axis_split_tensor(
    int64_t cur_num_splats,
    float min_opacity,
    float split_opacity_k,
    float min_split_opacity,  // splats under it are not split; 0 = off
    bool reset_parent,  // a split parent restarts its optimizer state too
    // The least share a round relocates: where the dead are fewer, the live
    // ones cheapest to remove make it up (relocation_cost_kernel). 0 = off.
    float min_relocate_fraction,
    float low_cost_min_age,  // optimizer steps before a splat is judged
    float adam_beta2,
    DeviceVector<float3> means, DeviceVector<float4> quats, DeviceVector<float3> scales, DeviceVector<float> opacs, DeviceVector<float3> features_dc, DeviceVector<float3> features_sh,
    DeviceVector<float3> g1_means, DeviceVector<float4> g1_quats, DeviceVector<float3> g1_scales, DeviceVector<float> g1_opacs, DeviceVector<float3> g1_features_dc, DeviceVector<float3> g1_features_sh,
    DeviceVector<float3> g2_means, DeviceVector<float4> g2_quats, DeviceVector<float3> g2_scales, DeviceVector<float> g2_opacs, DeviceVector<float3> g2_features_dc, DeviceVector<float3> g2_features_sh,
    DeviceVector<float2> densify_accum_buffer,
    // Sampling weights, [N, 2] with the score in lane 0; empty falls back to
    // densify_accum_buffer. Separate so a transformed score can drive the
    // draw while the kernel still propagates the raw accumulator src -> dst.
    DeviceVector<float2> sample_weights,
    DeviceVector<float2> export_score,
    DeviceVector<int32_t> bias_correction_steps,
    DeviceVector<uint32_t> visit_counters,
    uint32_t dead_after_steps,
    // Peak alpha * T per splat; when given it is a second dead test against
    // min_weight and is carried src -> dst. dead_by_opacity keeps the first.
    DeviceVector<float> max_weight,
    float min_weight,
    bool dead_by_opacity,
    int sh_optim_bits,
    int num_sh,
    // SH-quant bounds buffer + layout flag used to encode (g1=0, g2=0) into
    // the dst splats' packed bytes. Null when sh_optim_bits == 32 (no quant).
    DeviceVector<float4> sh_quant_bounds,
    bool sh_bounds_per_splat,
    // SH VALUE-quant codec copy params. When sh_value_bits != 32 we also do
    // a codec-aware src->dst copy of the SH coefficient bytes (decode src,
    // encode dst, widening dst's bound first -- _copy_quant_sh_value_for_splat).
    DeviceVector<uint8_t> sh_value_packed,
    DeviceVector<float2>  sh_value_bounds,
    int  sh_value_bits,             // 32 / 8 / 16
    bool sh_value_bounds_per_splat,
    int  num_sh_buffer,             // buffer stride for cell indexing
    // Non-SH Adam-state quant: when enabled, each relocated dst splat gets
    // its packed bytes set to codec-encoded zero against the current bound.
    NonShQuantState non_sh,
    DeviceVector<float4> projective_state, DeviceVector<float> projective_information,
    uint32_t seed,
    int64_t max_relocate,
    int64_t* num_dead_out
) {
    int32_t* bias_correction_steps_ptr = bias_correction_steps.data_ptr();
    // The mask and the dst list, then the draw's keys, indices and output.
    const size_t n4 = 4 * (size_t)cur_num_splats;
    const int64_t draw = max_relocate > 0 ? std::min(max_relocate, cur_num_splats)
                                          : cur_num_splats;
    const bool use_cost = min_relocate_fraction > 0.0f &&
        (non_sh.enabled ? non_sh.opacities_packed != nullptr : g2_opacs.data_ptr() != nullptr);
    pool_begin_phase(PoolPhase::Densify,
                     DevicePool::arena_span({(size_t)cur_num_splats, n4, n4,
                                             4 * (size_t)draw, n4, n4, n4,
                                             use_cost ? n4 : (size_t)0}));
    bool* mask = DevicePool::global().acquire<bool>(
        PoolSlot::DensifyRelocMask, cur_num_splats);
    int32_t* num_relocate_ptr = DevicePool::global().acquire<int32_t>(
        PoolSlot::DensifyRelocCount, 2);
    float* cost = nullptr;
    float* cut = nullptr;
    if (use_cost) {
        cost = DevicePool::global().acquire<float>(
            PoolSlot::DensifyScoreGather, (size_t)cur_num_splats);
        cut = DevicePool::global().acquire<float>(PoolSlot::DensifyScoreClip, 1);
    }
    int32_t* dst_indices = DevicePool::global().acquire<int32_t>(
        PoolSlot::DensifyRelocDstIndices, cur_num_splats);

    const float* mask_cost = nullptr;
    float cost_cut = 0.0f;
    int32_t num_relocate_host[2] = {0, 0};
    auto find_relocated = [&]() {
        cudaMemset(num_relocate_ptr, 0, 2 * sizeof(int32_t));
        compute_relocation_mask_kernel<<<_LAUNCH_ARGS_1D(cur_num_splats, 256)>>>(
            cur_num_splats,
            min_opacity,
            means.data_ptr(),
            quats.data_ptr(),
            scales.data_ptr(),
            opacs.data_ptr(),
            features_dc.data_ptr(),
            visit_counters.data_ptr(),
            dead_after_steps,
            dead_by_opacity,
            max_weight.data_ptr(),
            min_weight,
            mask_cost,
            cost_cut,
            mask,
            num_relocate_ptr,
            dst_indices
        );
        CHECK_DEVICE_ERROR(cudaGetLastError());
        cudaMemcpy(num_relocate_host, num_relocate_ptr, 2 * sizeof(int32_t),
                   cudaMemcpyDeviceToHost);
    };
    find_relocated();

    // The cheapest live ones only top the dead up to the round's share.
    const float top_up = min_relocate_fraction
        - (float)num_relocate_host[0] / (float)cur_num_splats;
    if (use_cost && top_up > 0.0f) {
        relocation_cost_kernel<<<_LAUNCH_ARGS_1D(cur_num_splats, 256)>>>(
            cur_num_splats, opacs.data_ptr(), g2_opacs.data_ptr(),
            non_sh.enabled ? non_sh.opacities_packed : nullptr,
            non_sh.enabled ? non_sh.opacities_bounds : nullptr,
            bias_correction_steps_ptr, adam_beta2, low_cost_min_age, kLowCostMinOpacity, cost);
        CHECK_DEVICE_ERROR(cudaGetLastError());
        quantile_of_positive_finite_elements_internal(
            cost, 1, (int)cur_num_splats, top_up, /*return_reciprocal=*/false,
            /*abs_input=*/false, cut);
        cudaMemcpy(&cost_cut, cut, sizeof(float), cudaMemcpyDeviceToHost);
        if (cost_cut > 0.0f && std::isfinite(cost_cut)) {
            mask_cost = cost;
            find_relocated();
        }
    }

    int64_t num_relocate = (int64_t)num_relocate_host[0];
    if (num_dead_out) *num_dead_out = num_relocate - num_relocate_host[1];
    if (max_relocate > 0) num_relocate = std::min(num_relocate, max_relocate);
    if (num_relocate == 0)
        return 0;

    DeviceVector<float2> weights = sample_weights.data_ptr()
        ? sample_weights : densify_accum_buffer;
    uint32_t num_eligible = 0;
    const bool floor = min_split_opacity > 0.0f;
    int32_t* src_indices = weighted_sample_without_replacement_internal(
        cur_num_splats, (float*)weights.data_ptr(),
        mask, num_relocate, seed, &num_eligible,
        floor ? opacs.data_ptr() : nullptr, floor ? split_floor_logit(min_split_opacity) : 0.0f);
    // Past the live splats of positive weight the draw returns dead ones,
    // each also some pair's dst: the two writes race and the revival is lost.
    // The rest wait for the next step.
    num_relocate = std::min<int64_t>(num_relocate, num_eligible);
    if (num_relocate == 0)
        return 0;

    #define _DENSIFY_LAS_LAUNCH(T, bnd_ptr, bps) \
            relocate_with_long_axis_split_kernel<T><<<_LAUNCH_ARGS_1D(num_relocate, 256)>>>( \
                cur_num_splats, \
                num_relocate, \
                split_opacity_k, \
                reset_parent, \
                src_indices, \
                dst_indices, \
                means.data_ptr(), g1_means.data_ptr(), g2_means.data_ptr(), \
                quats.data_ptr(), g1_quats.data_ptr(), g2_quats.data_ptr(), \
                scales.data_ptr(), g1_scales.data_ptr(), g2_scales.data_ptr(), \
                opacs.data_ptr(), g1_opacs.data_ptr(), g2_opacs.data_ptr(), \
                features_dc.data_ptr(), g1_features_dc.data_ptr(), g2_features_dc.data_ptr(), \
                num_sh, features_sh.data_ptr(), (T*)g1_features_sh.data_ptr(), (T*)g2_features_sh.data_ptr(), \
                bnd_ptr, bps, \
                non_sh, \
                densify_accum_buffer.data_ptr(), export_score.data_ptr(), \
                bias_correction_steps_ptr, visit_counters.data_ptr(), \
                max_weight.data_ptr(), projective_state.data_ptr(), projective_information.data_ptr())
        if      (sh_optim_bits == 32) _DENSIFY_LAS_LAUNCH(float3, nullptr, false);
        else if (sh_optim_bits == 8)  _DENSIFY_LAS_LAUNCH(short3, sh_quant_bounds.data_ptr(), sh_bounds_per_splat);
        else if (sh_optim_bits == 4)  _DENSIFY_LAS_LAUNCH(uchar3, sh_quant_bounds.data_ptr(), sh_bounds_per_splat);
        #undef _DENSIFY_LAS_LAUNCH
    CHECK_DEVICE_ERROR(cudaGetLastError());

    _launch_densify_copy_quant_sh_value(
        cur_num_splats, num_relocate, src_indices, dst_indices,
        sh_value_packed.data_ptr(), sh_value_bounds.data_ptr(),
        num_sh, num_sh_buffer, sh_value_bits, sh_value_bounds_per_splat);
    return num_relocate;
}

// Returns how many were added: under `min_split_opacity` (0 = off) that is
// at most the number of splats opaque enough to split.
/*[AutoHeaderGeneratorExport]*/
int64_t add_splats_with_long_axis_split_tensor(
    int64_t cur_num_splats,
    int64_t num_new_splats,
    float split_opacity_k,
    float min_split_opacity,
    bool reset_parent,
    DeviceVector<float3> means, DeviceVector<float4> quats, DeviceVector<float3> scales, DeviceVector<float> opacs, DeviceVector<float3> features_dc, DeviceVector<float3> features_sh,
    DeviceVector<float3> g1_means, DeviceVector<float4> g1_quats, DeviceVector<float3> g1_scales, DeviceVector<float> g1_opacs, DeviceVector<float3> g1_features_dc, DeviceVector<float3> g1_features_sh,
    DeviceVector<float3> g2_means, DeviceVector<float4> g2_quats, DeviceVector<float3> g2_scales, DeviceVector<float> g2_opacs, DeviceVector<float3> g2_features_dc, DeviceVector<float3> g2_features_sh,
    DeviceVector<float2> densify_accum_buffer,
    // Sampling weights, [N, 2] with the score in lane 0; empty falls back to
    // densify_accum_buffer. Separate so a transformed score can drive the
    // draw while the kernel still propagates the raw accumulator src -> dst.
    DeviceVector<float2> sample_weights,
    DeviceVector<float2> export_score,
    // The oversize split channel's accumulator, [N]: the draw's weight is then
    // (oversize_accum + floor) * weight^oversize_blend. Empty to skip.
    DeviceVector<float> oversize_accum,
    float oversize_blend,
    DeviceVector<int32_t> bias_correction_steps,
    DeviceVector<uint32_t> visit_counters,
    DeviceVector<float> max_weight,  // carried src -> dst; empty to skip
    int sh_optim_bits,
    int num_sh,
    DeviceVector<float4> sh_quant_bounds,
    bool sh_bounds_per_splat,
    DeviceVector<uint8_t> sh_value_packed,
    DeviceVector<float2>  sh_value_bounds,
    int  sh_value_bits,
    bool sh_value_bounds_per_splat,
    int  num_sh_buffer,
    NonShQuantState non_sh,
    DeviceVector<float4> projective_state, DeviceVector<float> projective_information,
    uint32_t seed
) {
    if (num_new_splats == 0)
        return 0;
    int32_t* bias_correction_steps_ptr = bias_correction_steps.data_ptr();
    const size_t n4 = 4 * (size_t)cur_num_splats;
    pool_begin_phase(PoolPhase::Densify,
                     DevicePool::arena_span({n4, 4 * (size_t)num_new_splats, n4, n4, n4}));

    DeviceVector<float2> weights = sample_weights.data_ptr()
        ? sample_weights : densify_accum_buffer;
    const bool floor = min_split_opacity > 0.0f;
    uint32_t num_eligible = 0;
    int32_t* split_indices = weighted_sample_without_replacement_internal(
        cur_num_splats, (float*)weights.data_ptr(),
        nullptr, num_new_splats, seed,
        floor ? &num_eligible : nullptr,
        floor ? opacs.data_ptr() : nullptr, floor ? split_floor_logit(min_split_opacity) : 0.0f,
        oversize_accum.data_ptr(), oversize_blend);
    // Past the splats over the floor the draw returns ones under it.
    if (floor) num_new_splats = std::min<int64_t>(num_new_splats, num_eligible);
    if (num_new_splats == 0)
        return 0;

    #define _DENSIFY_LAS_ADD_LAUNCH(T, bnd_ptr, bps) \
        relocate_with_long_axis_split_kernel<T><<<_LAUNCH_ARGS_1D(num_new_splats, 256)>>>( \
            cur_num_splats, \
            num_new_splats, \
            split_opacity_k, \
            reset_parent, \
            split_indices, \
            nullptr, \
            means.data_ptr(), g1_means.data_ptr(), g2_means.data_ptr(), \
            quats.data_ptr(), g1_quats.data_ptr(), g2_quats.data_ptr(), \
            scales.data_ptr(), g1_scales.data_ptr(), g2_scales.data_ptr(), \
            opacs.data_ptr(), g1_opacs.data_ptr(), g2_opacs.data_ptr(), \
            features_dc.data_ptr(), g1_features_dc.data_ptr(), g2_features_dc.data_ptr(), \
            num_sh, features_sh.data_ptr(), (T*)g1_features_sh.data_ptr(), (T*)g2_features_sh.data_ptr(), \
            bnd_ptr, bps, \
            non_sh, \
            densify_accum_buffer.data_ptr(), export_score.data_ptr(), \
            bias_correction_steps_ptr, visit_counters.data_ptr(), \
            max_weight.data_ptr(), projective_state.data_ptr(), projective_information.data_ptr())
    if      (sh_optim_bits == 32) _DENSIFY_LAS_ADD_LAUNCH(float3, nullptr, false);
    else if (sh_optim_bits == 8)  _DENSIFY_LAS_ADD_LAUNCH(short3, sh_quant_bounds.data_ptr(), sh_bounds_per_splat);
    else if (sh_optim_bits == 4)  _DENSIFY_LAS_ADD_LAUNCH(uchar3, sh_quant_bounds.data_ptr(), sh_bounds_per_splat);
    #undef _DENSIFY_LAS_ADD_LAUNCH
    CHECK_DEVICE_ERROR(cudaGetLastError());

    _launch_densify_copy_quant_sh_value(
        cur_num_splats, num_new_splats, split_indices, /*dst_indices=*/nullptr,
        sh_value_packed.data_ptr(), sh_value_bounds.data_ptr(),
        num_sh, num_sh_buffer, sh_value_bits, sh_value_bounds_per_splat);
    return num_new_splats;
}


