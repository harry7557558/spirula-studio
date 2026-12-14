#include "nn/core/Error.h"
#include "nn/Ops.h"
#include "nn/vk/Stream.h"

#include <algorithm>

namespace nn {

namespace {

struct LayerNormParams {
    uint64_t out, x, weight, bias, residual;
    uint32_t rows, cols;
    float    eps;
    uint32_t x_row_stride, out_row_stride, has_affine, groups_per_row, _pad0;
};

struct RmsNormHeadsParams {
    uint64_t x, weight;
    uint32_t heads, n_heads, head_dim, row_stride;
    float    eps;
    uint32_t groups_per_row;
};

struct GroupNormStatsParams {
    uint64_t stats, x, partial;
    uint32_t n, channels, groups;
    float    eps;
    uint32_t chunks, finish;
};

// Rows per partial sum: enough work to hide a workgroup's start, and enough
// workgroups to fill the device at full resolution.
constexpr int64_t kGroupNormChunkElems = 16384;
constexpr int64_t kGroupNormMaxChunks = 256;

int64_t group_norm_chunks(int64_t n, int64_t channels, int groups) {
    const int64_t per_group = n * (channels / std::max(groups, 1));
    return std::clamp<int64_t>((per_group + kGroupNormChunkElems - 1) / kGroupNormChunkElems,
                               1, kGroupNormMaxChunks);
}

struct GroupNormApplyParams {
    uint64_t out, x, stats, weight, bias;
    uint32_t n, channels, groups, act, groups_per_row, _pad0, _pad1;
};

}  // namespace

void layer_norm(const Tensor& out, const Tensor& x, const Tensor& w, const Tensor& b,
                float eps, const Tensor& residual) {
    const int64_t rows = out.rows();
    const int64_t cols = out.cols();
    NN_CHECK(out.dtype == DType::F32 || out.dtype == DType::F16,
             "layer_norm output must be float");
    NN_CHECK(x.cols() == cols, "layer_norm: x has %lld columns, out has %lld",
               (long long)x.cols(), (long long)cols);
    if (residual.valid())
        NN_CHECK(residual.dtype == out.dtype && residual.numel() >= out.numel(),
                 "layer_norm: residual must match the output dtype and cover all elements");
    if (w.valid())
        NN_CHECK(w.numel() >= cols && b.numel() >= cols,
                   "layer_norm: affine parameters are shorter than %lld", (long long)cols);

    check_span("layer_norm", {w, b});

    const KernelName entry = activation_entry("norm.layer_norm", out.dtype);
    vk::SpecList spec{(uint32_t)residual.valid(), (uint32_t)(x.dtype == DType::F16)};
    const int64_t xe = dtype_size(x.dtype), oe = dtype_size(out.dtype);
    const int64_t per = span_rows_even("layer_norm", cols * std::max(xe, oe));
    for (int64_t r0 = 0; r0 < rows; r0 += per) {
        LayerNormParams p{};
        p.out = out.ptr + (uint64_t)(r0 * cols) * oe;
        p.x = x.ptr + (uint64_t)(r0 * cols) * xe;
        p.weight = vk::or_fallback(w.ptr);
        p.bias = vk::or_fallback(b.ptr);
        p.residual = vk::or_fallback(
            residual.valid() ? residual.ptr + (uint64_t)(r0 * cols) * oe : 0);
        p.rows = (uint32_t)std::min(per, rows - r0);
        p.cols = (uint32_t)cols;
        p.eps = eps;
        p.x_row_stride = (uint32_t)cols;
        p.out_row_stride = (uint32_t)cols;
        p.has_affine = w.valid() ? 1u : 0u;

        // One workgroup per row; rows can exceed the 65535 grid cap (a 288x288
        // map has 82944), so fold across y.
        vk::Stream::Fold f = vk::Stream::fold1D(p.rows, 1);
        p.groups_per_row = f.per_row;
        vk::Stream::get().dispatch(entry, spec, f.per_row, f.rows, 1, &p,
                                   sizeof(p), (double)p.rows * cols * vk::Stream::kElemWork);
    }
}

void rms_norm_heads(const Tensor& x, const Tensor& w, int64_t n, int n_heads, int head_dim,
                    int64_t row_stride, float eps) {
    NN_CHECK(x.dtype == DType::F32, "rms_norm_heads works in place on f32");
    NN_CHECK(head_dim > 0 && head_dim <= 256, "rms_norm_heads: head_dim %d is past 256",
             head_dim);
    NN_CHECK(w.numel() >= head_dim, "rms_norm_heads: the weight is shorter than a head");
    const KernelName entry = span_entry("norm.rms_norm_heads", {x, w});
    RmsNormHeadsParams p{};
    p.x = x.ptr;
    p.weight = w.ptr;
    p.heads = (uint32_t)(n * n_heads);
    p.n_heads = (uint32_t)n_heads;
    p.head_dim = (uint32_t)head_dim;
    p.row_stride = (uint32_t)row_stride;
    p.eps = eps;
    vk::Stream::Fold f = vk::Stream::fold1D(p.heads, 1);
    p.groups_per_row = f.per_row;
    vk::Stream::get().dispatch(entry, {0u, 0u}, f.per_row, f.rows, 1, &p, sizeof(p),
                               (double)p.heads * head_dim * vk::Stream::kElemWork);
}

uint64_t group_norm_scratch_bytes(int64_t n, int64_t channels, int groups) {
    const int64_t chunks = group_norm_chunks(n, channels, groups);
    return vk::Arena::alignedBytes((uint64_t)groups * 2 * 4) +
           (chunks > 1 ? vk::Arena::alignedBytes((uint64_t)groups * chunks * 2 * 4) : 0);
}

void group_norm(vk::Arena& arena, const Tensor& out, const Tensor& x, const Tensor& w,
                const Tensor& b, int groups, float eps, Act act) {
    const int64_t channels = out.cols();
    const int64_t n = out.rows();
    NN_CHECK(channels % groups == 0, "group_norm: %lld channels do not split into %d",
               (long long)channels, groups);

    Tensor stats = arena_tensor(arena, DType::F32, groups, 2);
    const int64_t chunks = group_norm_chunks(n, channels, groups);
    Tensor partial = chunks > 1 ? arena_tensor(arena, DType::F32, groups * chunks, 2) : Tensor();
    // Both passes index the whole map from its base, so it cannot be split.
    const KernelName stats_entry = span_entry("norm.group_norm_stats", {x});
    const KernelName apply_entry = span_entry("norm.group_norm_apply", {out, x});
    check_span("group_norm", {w, b});

    GroupNormStatsParams sp{};
    sp.stats = stats.ptr;
    sp.x = x.ptr;
    sp.partial = vk::or_fallback(partial.ptr);
    sp.n = (uint32_t)n;
    sp.channels = (uint32_t)channels;
    sp.groups = (uint32_t)groups;
    sp.eps = eps;
    sp.chunks = (uint32_t)chunks;
    vk::SpecList spec{0u, (uint32_t)(x.dtype == DType::F16)};
    vk::Stream::get().dispatch(stats_entry, spec, (uint32_t)groups, (uint32_t)chunks, 1, &sp,
                               sizeof(sp), (double)n * channels * vk::Stream::kElemWork);
    if (chunks > 1) {
        sp.finish = 1;
        vk::Stream::get().dispatch(stats_entry, spec, (uint32_t)groups, 1, 1, &sp, sizeof(sp),
                                   (double)groups * chunks * vk::Stream::kElemWork);
    }

    GroupNormApplyParams ap{};
    ap.out = out.ptr;
    ap.x = x.ptr;
    ap.stats = stats.ptr;
    ap.weight = vk::or_fallback(w.ptr);
    ap.bias = vk::or_fallback(b.ptr);
    ap.n = (uint32_t)n;
    ap.channels = (uint32_t)channels;
    ap.groups = (uint32_t)groups;
    ap.act = (uint32_t)act;
    vk::Stream::get().dispatchFlat(apply_entry, spec, n * channels, 256, &ap, sizeof(ap),
                                   &ap.groups_per_row);
}

}  // namespace nn
