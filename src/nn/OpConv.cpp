// Convolution launchers. See shaders/conv.slang for why the k x k case goes
// through im2col + GEMM and what the chunking is for.

#include "nn/core/Error.h"
#include "nn/Ops.h"
#include "nn/vk/Stream.h"

#include <algorithm>

namespace nn {

namespace {

struct Im2ColParams {
    uint64_t out, x;
    uint32_t Hi, Wi, Ci, Ho, Wo, kh, kw;
    uint32_t stride_y, stride_x, pad_y, pad_x;
    uint32_t p0, P, groups_per_row;
};

struct DeformIm2ColParams {
    uint64_t out, x, offset, mask;
    uint32_t Hi, Wi, Ci, Ho, Wo, kh, kw;
    uint32_t stride_y, stride_x, pad_y, pad_x;
    uint32_t p0, P;
    float    max_offset;
    uint32_t groups_per_row, has_mask;
};

struct PatchGatherParams {
    uint64_t out, x, centers;
    uint32_t Hi, Wi, C, N, k, groups_per_row;
};

struct DepthwiseParams {
    uint64_t out, x, w, bias;
    uint32_t Hi, Wi, Ho, Wo, C, kh, kw;
    uint32_t stride_y, stride_x, pad_y, pad_x, groups_per_row;
};

struct PatchifyParams {
    uint64_t out, x;
    uint32_t Hi, Wi, Ci, patch, groups_per_row, _pad0;
};

struct ConvTScatterParams {
    uint64_t out, packed, bias;
    uint32_t Hi, Wi, Co, groups_per_row, patch;
};

// Column-buffer budget. A full im2col of the seg head's 288x288x256 3x3 conv is
// 764 MiB; chunking the output positions bounds it here while keeping the GEMM
// tiles large enough to stay compute bound.
constexpr int64_t kMaxColBytes = 32ll << 20;

int64_t im2col_rows(int64_t positions, int64_t row_elements) {
    return std::min(positions, std::max<int64_t>(64, kMaxColBytes / (row_elements * 4)));
}

}  // namespace

uint64_t conv2d_im2col_bytes(int64_t positions, int64_t row_elements) {
    return im2col_rows(positions, row_elements) * row_elements * sizeof(float);
}

namespace {

// conv.slang's input tile and weight taps in workgroup memory.
constexpr int64_t kTileX = 32, kTileY = 16, kCo = 16, kCi = 8;
constexpr uint32_t kDirectSharedBytes = 4 * kCi * ((kTileX + 2) * (kTileY + 2) + 9 * kCo);

struct Conv3x3Params {
    uint64_t out, x, w, bias, residual;
    uint32_t H, W, Ci, Co, tile_y0;
};

void conv3x3(const Tensor& out, const Tensor& in, const Tensor& w, const ConvOpts& o) {
    const KernelName entry = span_entry("conv.conv3x3", {out, in, w, o.residual});
    const int64_t H = out.shape[0], W = out.shape[1], Ci = in.shape[2], Co = out.shape[2];
    Conv3x3Params p{};
    p.out = out.ptr;
    p.x = in.ptr;
    p.w = w.ptr;
    p.bias = vk::or_fallback(o.bias.ptr);
    p.residual = vk::or_fallback(o.residual.ptr);
    p.H = (uint32_t)H;
    p.W = (uint32_t)W;
    p.Ci = (uint32_t)Ci;
    p.Co = (uint32_t)Co;
    vk::SpecList spec{(uint32_t)(in.dtype == DType::F16), (uint32_t)o.act, 0u,
                      (uint32_t)(w.dtype == DType::F16), (uint32_t)o.bias.valid(),
                      (uint32_t)o.residual.valid()};
    vk::Stream& st = vk::Stream::get();
    const uint32_t gx = (uint32_t)((W + kTileX - 1) / kTileX);
    const uint32_t gz = (uint32_t)((Co + kCo - 1) / kCo);
    const int64_t rows = (H + kTileY - 1) / kTileY;
    // Tile rows split the work as the watchdog's budget asks.
    const double row_work = 2.0 * kTileY * W * Co * Ci * 9;
    const int64_t per = std::clamp<int64_t>(
        (int64_t)(st.workCap(entry, spec) / row_work), 1, 65535);
    for (int64_t r0 = 0; r0 < rows; r0 += per) {
        const int64_t n = std::min(per, rows - r0);
        p.tile_y0 = (uint32_t)r0;
        st.dispatch(entry, spec, gx, (uint32_t)n, gz, &p, sizeof(p), row_work * n);
    }
}

}  // namespace

void conv2d(vk::Arena& arena, const Tensor& out, const Tensor& in, const Tensor& w_in,
            int kh, int kw, const ConvOpts& o) {
    NN_CHECK(out.ndim == 3 && in.ndim == 3, "conv2d expects [H, W, C] tensors");
    const Tensor w = w_in.asMatrix();  // [Cout, Cin*kh*kw]
    const int64_t Hi = in.shape[0], Wi = in.shape[1], Ci = in.shape[2];
    const int64_t Ho = out.shape[0], Wo = out.shape[1], Co = out.shape[2];
    const int64_t K = Ci * kh * kw;
    NN_CHECK(w.rows() == Co && w.cols() == K,
               "conv2d: weight is [%lld, %lld] but %lldx%lldx%lld -> %lld needs [%lld, %lld]",
               (long long)w.rows(), (long long)w.cols(), (long long)kh, (long long)kw,
               (long long)Ci, (long long)Co, (long long)Co, (long long)K);

    // 1x1 stride-1 is a plain Linear over the flattened positions -- no
    // column buffer, no extra pass.
    if (kh == 1 && kw == 1 && o.stride_y == 1 && o.stride_x == 1 && o.pad_y == 0 &&
        o.pad_x == 0) {
        LinearOpts lo;
        lo.bias = o.bias;
        lo.act = o.act;
        lo.residual = o.residual;
        linear(out.view(Ho * Wo, Co), in.view(Hi * Wi, Ci), w, lo);
        return;
    }

    if (o.direct && kh == 3 && kw == 3 && o.stride_y == 1 && o.stride_x == 1 && o.pad_y == 1 &&
        o.pad_x == 1 && !o.pad_replicate && Ho == Hi && Wo == Wi && Co < 128 &&
        out.dtype == DType::F32 && vk::Context::get().maxComputeSharedMemory() >= kDirectSharedBytes) {
        conv3x3(out, in, w, o);
        return;
    }

    // Chunking bounds the column buffer and the output slice, but im2col reads
    // the source at arbitrary positions, so that one has to fit whole.
    const KernelName entry = span_entry("conv.im2col", {in, w});
    const int64_t positions = Ho * Wo;
    const int64_t chunk = im2col_rows(positions, K);

    vk::ArenaScope scope(arena);
    Tensor cols = arena_tensor(arena, DType::F32, chunk, K);

    for (int64_t p0 = 0; p0 < positions; p0 += chunk) {
        const int64_t P = std::min(chunk, positions - p0);

        Im2ColParams ip{};
        ip.out = cols.ptr;
        ip.x = in.ptr;
        ip.Hi = (uint32_t)Hi;
        ip.Wi = (uint32_t)Wi;
        ip.Ci = (uint32_t)Ci;
        ip.Ho = (uint32_t)Ho;
        ip.Wo = (uint32_t)Wo;
        ip.kh = (uint32_t)kh;
        ip.kw = (uint32_t)kw;
        ip.stride_y = (uint32_t)o.stride_y;
        ip.stride_x = (uint32_t)o.stride_x;
        ip.pad_y = (uint32_t)o.pad_y;
        ip.pad_x = (uint32_t)o.pad_x;
        ip.p0 = (uint32_t)p0;
        ip.P = (uint32_t)P;
        vk::SpecList spec{(uint32_t)(in.dtype == DType::F16), 0u,
                          (uint32_t)o.pad_replicate};
        vk::Stream::get().dispatchFlat(entry, spec, P * K, 256, &ip, sizeof(ip),
                                       &ip.groups_per_row);

        LinearOpts lo;
        lo.bias = o.bias;
        lo.act = o.act;
        if (o.residual.valid())
            lo.residual = Tensor(o.residual.ptr + (uint64_t)(p0 * Co) * 4, DType::F32, P, Co);
        Tensor out_chunk(out.ptr + (uint64_t)(p0 * Co) * 4, DType::F32, P, Co);
        linear(out_chunk, cols.view(P, K), w, lo);
    }
}

namespace {

void deform_conv2d_impl(vk::Arena& arena, const Tensor& out, const Tensor& in,
                        const Tensor& offset, const Tensor& mask, const Tensor& w_in,
                        int kh, int kw, float max_offset, const ConvOpts& o) {
    NN_CHECK(out.ndim == 3 && in.ndim == 3 && offset.ndim == 3,
             "deform_conv2d expects [H, W, C] tensors");
    const Tensor w = w_in.asMatrix();
    const int64_t Hi = in.shape[0], Wi = in.shape[1], Ci = in.shape[2];
    const int64_t Ho = out.shape[0], Wo = out.shape[1], Co = out.shape[2];
    const int64_t K = Ci * kh * kw;
    NN_CHECK(w.rows() == Co && w.cols() == K,
             "deform_conv2d: weight is [%lld, %lld] but %lldx%lldx%lld -> %lld needs "
             "[%lld, %lld]",
             (long long)w.rows(), (long long)w.cols(), (long long)kh, (long long)kw,
             (long long)Ci, (long long)Co, (long long)Co, (long long)K);
    NN_CHECK(offset.shape[0] == Ho && offset.shape[1] == Wo &&
                 offset.shape[2] == 2 * kh * kw,
             "deform_conv2d: offset is [%lld, %lld, %lld], expected [%lld, %lld, %lld]",
             (long long)offset.shape[0], (long long)offset.shape[1],
             (long long)offset.shape[2], (long long)Ho, (long long)Wo,
             (long long)(2 * kh * kw));
    // The offset map is read as raw f32 by the kernel; an f16 one would need a
    // second load path for two values per tap and buys nothing at this size.
    NN_CHECK(offset.dtype == DType::F32, "deform_conv2d: offset must be f32");
    if (mask.valid())
        NN_CHECK(mask.dtype == DType::F32 && mask.numel() == Ho * Wo * kh * kw,
                 "deform_conv2d: mask must be f32 [%lld, %lld, %lld]", (long long)Ho,
                 (long long)Wo, (long long)(kh * kw));
    const KernelName entry = span_entry("conv.deform_im2col", {in, offset, mask, w});

    const int64_t positions = Ho * Wo;
    int64_t chunk = std::max<int64_t>(64, kMaxColBytes / (K * 4));
    chunk = std::min(chunk, positions);

    vk::ArenaScope scope(arena);
    Tensor cols = arena_tensor(arena, DType::F32, chunk, K);

    for (int64_t p0 = 0; p0 < positions; p0 += chunk) {
        const int64_t P = std::min(chunk, positions - p0);

        DeformIm2ColParams ip{};
        ip.out = cols.ptr;
        ip.x = in.ptr;
        ip.offset = offset.ptr;
        ip.mask = vk::or_fallback(mask.ptr);
        ip.has_mask = mask.valid() ? 1u : 0u;
        ip.Hi = (uint32_t)Hi;
        ip.Wi = (uint32_t)Wi;
        ip.Ci = (uint32_t)Ci;
        ip.Ho = (uint32_t)Ho;
        ip.Wo = (uint32_t)Wo;
        ip.kh = (uint32_t)kh;
        ip.kw = (uint32_t)kw;
        ip.stride_y = (uint32_t)o.stride_y;
        ip.stride_x = (uint32_t)o.stride_x;
        ip.pad_y = (uint32_t)o.pad_y;
        ip.pad_x = (uint32_t)o.pad_x;
        ip.p0 = (uint32_t)p0;
        ip.P = (uint32_t)P;
        ip.max_offset = max_offset;
        vk::SpecList spec{(uint32_t)(in.dtype == DType::F16), 0u};
        vk::Stream::get().dispatchFlat(entry, spec, P * K, 256, &ip, sizeof(ip),
                                       &ip.groups_per_row);

        LinearOpts lo;
        lo.bias = o.bias;
        lo.act = o.act;
        Tensor out_chunk(out.ptr + (uint64_t)(p0 * Co) * 4, DType::F32, P, Co);
        linear(out_chunk, cols.view(P, K), w, lo);
    }
}

}  // namespace

void deform_conv2d(vk::Arena& arena, const Tensor& out, const Tensor& in,
                   const Tensor& offset, const Tensor& w, int kh, int kw,
                   float max_offset, const ConvOpts& o) {
    deform_conv2d_impl(arena, out, in, offset, Tensor{}, w, kh, kw, max_offset, o);
}

void modulated_deform_conv2d(vk::Arena& arena, const Tensor& out, const Tensor& in,
                             const Tensor& offset, const Tensor& mask, const Tensor& w,
                             int kh, int kw, const ConvOpts& o) {
    NN_CHECK(mask.valid(), "modulated_deform_conv2d: no mask");
    deform_conv2d_impl(arena, out, in, offset, mask, w, kh, kw, 0.0f, o);
}

void patch_gather(const Tensor& out, const Tensor& in, const Tensor& centers, int k) {
    NN_CHECK(in.ndim == 3, "patch_gather expects an [H, W, C] map");
    NN_CHECK(centers.dtype == DType::I32 && centers.cols() == 2,
             "patch_gather: centers must be an i32 [N, 2] tensor");
    const int64_t N = centers.rows();
    const int64_t C = in.shape[2];
    NN_CHECK(out.rows() == N && out.cols() == C * k * k,
             "patch_gather: out is [%lld, %lld], expected [%lld, %lld]",
             (long long)out.rows(), (long long)out.cols(), (long long)N,
             (long long)(C * k * k));
    if (N == 0) return;
    const KernelName entry = span_entry("conv.patch_gather", {out, in, centers});

    PatchGatherParams p{};
    p.out = out.ptr;
    p.x = in.ptr;
    p.centers = centers.ptr;
    p.Hi = (uint32_t)in.shape[0];
    p.Wi = (uint32_t)in.shape[1];
    p.C = (uint32_t)C;
    p.N = (uint32_t)N;
    p.k = (uint32_t)k;
    vk::SpecList spec{(uint32_t)(in.dtype == DType::F16), 0u};
    vk::Stream::get().dispatchFlat(entry, spec, N * C * k * k, 256, &p, sizeof(p),
                                   &p.groups_per_row);
}

void conv2d_depthwise(const Tensor& out, const Tensor& in, const Tensor& w_in, int kh,
                      int kw, const ConvOpts& o) {
    NN_CHECK(out.ndim == 3 && in.ndim == 3, "conv2d_depthwise expects [H, W, C]");
    const Tensor w = w_in.asMatrix();  // [C, kh*kw] from the checkpoint's [C,1,kh,kw]
    const KernelName entry = span_entry("conv.conv2d_depthwise", {out, in, w});
    DepthwiseParams p{};
    p.out = out.ptr;
    p.x = in.ptr;
    p.w = w.ptr;
    p.bias = vk::or_fallback(o.bias.ptr);
    p.Hi = (uint32_t)in.shape[0];
    p.Wi = (uint32_t)in.shape[1];
    p.Ho = (uint32_t)out.shape[0];
    p.Wo = (uint32_t)out.shape[1];
    p.C = (uint32_t)out.shape[2];
    p.kh = (uint32_t)kh;
    p.kw = (uint32_t)kw;
    p.stride_y = (uint32_t)o.stride_y;
    p.stride_x = (uint32_t)o.stride_x;
    p.pad_y = (uint32_t)o.pad_y;
    p.pad_x = (uint32_t)o.pad_x;
    vk::SpecList spec{(uint32_t)(in.dtype == DType::F16), (uint32_t)o.act};
    vk::Stream::get().dispatchFlat(entry, spec, out.numel(), 256, &p, sizeof(p),
                                   &p.groups_per_row);
}

void conv_transpose2x2(vk::Arena& arena, const Tensor& out, const Tensor& in,
                       const Tensor& w_packed, const Tensor& bias, Act act) {
    conv_transpose_patch(arena, out, in, w_packed, bias, 2, act);
}

void conv_transpose_patch(vk::Arena& arena, const Tensor& out, const Tensor& in,
                          const Tensor& w_packed, const Tensor& bias, int patch, Act act,
                          const Tensor& tap_bias) {
    NN_CHECK(out.ndim == 3 && in.ndim == 3, "conv_transpose_patch expects [H, W, C]");
    NN_CHECK(patch > 0 && patch <= 16, "conv_transpose_patch: patch must be 1..16");
    const int64_t Hi = in.shape[0], Wi = in.shape[1], Ci = in.shape[2];
    const int64_t Co = out.shape[2];
    const int64_t taps = (int64_t)patch * patch;
    NN_CHECK(out.shape[0] == Hi * patch && out.shape[1] == Wi * patch,
             "conv_transpose_patch: output shape differs from patch scaling");
    NN_CHECK(w_packed.rows() == Co * taps && w_packed.cols() == Ci,
             "conv_transpose_patch: packed weight must be [Cout*patch*patch, Cin]");

    vk::ArenaScope scope(arena);
    Tensor packed = arena_tensor(arena, DType::F32, Hi * Wi, Co * taps);
    // One bias serves every tap of a channel, so it belongs to the scatter.
    LinearOpts lo;
    lo.bias = tap_bias;
    linear(packed, in.view(Hi * Wi, Ci), w_packed, lo);

    const KernelName entry = span_entry("misc.convt_scatter", {out, packed});
    ConvTScatterParams p{};
    p.out = out.ptr;
    p.packed = packed.ptr;
    p.bias = vk::or_fallback(bias.ptr);
    p.Hi = (uint32_t)Hi;
    p.Wi = (uint32_t)Wi;
    p.Co = (uint32_t)Co;
    p.patch = (uint32_t)patch;
    vk::SpecList spec{0u, (uint32_t)act};
    vk::Stream::get().dispatchFlat(entry, spec, out.numel(), 256, &p, sizeof(p),
                                   &p.groups_per_row);
}

void patchify(const Tensor& out, const Tensor& in, int patch) {
    NN_CHECK(in.ndim == 3, "patchify expects [H, W, C]");
    const KernelName entry = span_entry("conv.patchify", {out, in});
    PatchifyParams p{};
    p.out = out.ptr;
    p.x = in.ptr;
    p.Hi = (uint32_t)in.shape[0];
    p.Wi = (uint32_t)in.shape[1];
    p.Ci = (uint32_t)in.shape[2];
    p.patch = (uint32_t)patch;
    vk::SpecList spec{(uint32_t)(in.dtype == DType::F16), 0u};
    vk::Stream::get().dispatchFlat(entry, spec, out.numel(), 256, &p, sizeof(p),
                                   &p.groups_per_row);
}

}  // namespace nn
