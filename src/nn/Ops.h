#pragma once
// The op surface every model calls. Knows nothing about SAM: this is a
// general-purpose inference layer, and a feature detector / matcher / depth
// model added later builds on it unchanged.
//
// There is no computation graph. An op runs when you call it, writing into a
// caller-provided output tensor -- usually one taken from an Arena inside an
// ArenaScope. That keeps a module's forward pass readable next to its PyTorch
// reference, and keeps peak VRAM equal to the deepest stage's live set.
//
// Every op is a thin launcher over one Slang entry point. Where two logical
// operations always appear together (bias + activation + residual after a
// matmul; the residual add before a post-norm LayerNorm) they are fused,
// because at these shapes the extra pass costs more than the arithmetic.

#include "nn/Tensor.h"
#include "nn/vk/Memory.h"

#include <cstdint>
#include <string>

namespace nn {

enum class Act : uint32_t {
    None = 0,
    Relu = 1,
    GeluErf = 2,   // nn.GELU() -- SAM 3's ViT/neck/decoder use this exact form
    GeluTanh = 3,
    Sigmoid = 4,
    Selu = 5,      // nn.SELU() -- ALIKED's gate, in every block and both heads
    LogSigmoid = 6,// F.logsigmoid -- LightGlue's matchability term
    Tanh = 7,      // torch.tanh -- Metric3D's ConvGRU candidate and hidden init
    Elu = 8,       // F.elu(alpha=1) -- its normal head's concentration channel
    Silu = 9,      // F.silu -- the SwiGLU FFN in DINOv2 giant2
    Exp = 10,      // torch.exp -- MoGe's `remap_output='exp'` on the point map
};

enum class AttnBias : uint32_t {
    None = 0,
    PerKey = 1,   // bias[nk], broadcast over queries and heads (token padding)
    Full = 2,     // bias[n_heads][nq][nk]                      (DETR box RPB)
    Causal = 3,   // key j visible to query i iff j <= i        (text encoder)
    Window = 4,   // bias[n_heads][nq][nk] + -100 where AttnOpts::labels differ
                  // between query and key (Swin's shifted-window mask)
};

// ================
// Matmul / Linear
// ================

struct LinearOpts {
    Tensor  bias;       // [N]; empty -> none
    Tensor  residual;   // [M, N]; empty -> none. Added AFTER bias, before act.
    Act     act = Act::None;
    float   alpha = 1.0f;       // scales the matmul before bias/residual
    int64_t x_row_stride = 0;   // 0 -> x.cols(); set when x is a wide-buffer slice
    // Tensor cores round x to fp16, whose range ends at 65504; x is scaled by
    // this before the rounding and the product by its inverse after. A power
    // of two changes nothing else. The fp32 kernels never round x and ignore it.
    float   x_scale = 1.0f;
};

// out[M, N] = act(alpha * x[M, K] @ w[N, K]^T + bias + residual)
//
// `w`, `x`, and `out` may be F16 or F32 (F16 `out` requires the FP16 tier).
// The weight layout is PyTorch's [out_features, in_features] verbatim.
void linear(const Tensor& out, const Tensor& x, const Tensor& w,
            const LinearOpts& opts = {});

// out[M, N] = alpha * a[M, K] @ b[N, K]^T. Same kernel, spelled for the places
// that multiply two activations (mask embedding x pixel embedding, the
// hypernetwork mask heads).
void matmul_nt(const Tensor& out, const Tensor& a, const Tensor& b, float alpha = 1.0f,
               Act act = Act::None);

// Tensor cores (VK_KHR_cooperative_matrix), used by the fp16-weight GEMM and
// by attention's Q @ K^T. On wherever the device supports them;
// $SS_NN_COOPMAT=0 turns them off for the process. This pair does the same
// at runtime, so a test can measure both paths without starting a second
// process -- the operands become fp16 there, so the two do not agree to fp32
// precision and a numerical difference is worth being able to bisect.
bool coop_matrix_enabled();
void set_coop_matrix_enabled(bool on);

// Model opt-in. SS_NN_FP16=0 also disables the tier when the runtime switch is on.
bool fp16_activations_enabled();
void set_fp16_activations_enabled(bool on);

// The Tiered Fast Path needs 32 KiB of shared memory. SS_NN_GEMM_FAST=0
// disables it for the process; the runtime switch also allows in-process A/B.
bool coop_gemm_fast_enabled();
void set_coop_gemm_fast_enabled(bool on);

// Which tiled fp32 kernel the big shapes use; OpGemm.cpp measures it per
// device. This forces it, so one process can check both -- they accumulate over
// K in the same order, so a disagreement is a tiling bug, not precision.
enum class GemmTile { Measured, Wide, Narrow };
void set_gemm_tile(GemmTile t);

// ================
// Quantized weights
// ================

// bitsandbytes' NF4, blocksize 64, bit for bit as dequantize_4bit returns it:
// out[n, k] f16 = row_scale[n] * (bf16(level[code] * absmax) + residual[n, k]).
// Codes are quantize_4bit's bytes; absmax is one bf16 per block, which is exact.
struct Nf4Opts {
    Tensor residual;    // [N, K] f32; a merged LoRA product
    Tensor row_scale;   // [N] f32; folds a per-output gate into the matrix
};
void dequant_nf4(const Tensor& out, const Tensor& codes, const Tensor& absmax,
                 const Nf4Opts& opts = {});

// ================
// Metal (macOS)
// ================

// MPSGraph runs attention (no bias, packed rows) and GEMMs of at least 128x128
// output where MoltenVK shares memory with Metal; the rest stays on Vulkan.
// On by default; $SS_NN_METAL=0|1 sets it, and this pair overrides it at runtime.
bool metal_enabled();
void set_metal_enabled(bool on);
// What was asked for and what runs, e.g. "on (SS_NN_METAL=1)", "off: <why>".
std::string metal_status();
struct MetalCounts {
    uint64_t attention = 0, gemm = 0;   // ops MPSGraph ran
    uint64_t compiles = 0;              // MPSGraph executables built
    uint64_t evictions = 0;             // and dropped from the LRU
    uint64_t sections = 0;              // Vulkan -> Metal -> Vulkan hand-offs
    uint64_t rotations = 0;             // must stay 0, see nn/vk/MetalInterop.h
};
MetalCounts metal_counts();

// While one is alive the Metal path runs attention and GEMM operands in fp16,
// which the M5's GPU neural accelerators execute. It is its own parity tier: a
// model opts in with its own flag and its own bars, and nothing in nn sets it.
class Fp16Scope {
public:
    explicit Fp16Scope(bool on);
    ~Fp16Scope();
    Fp16Scope(const Fp16Scope&) = delete;
    Fp16Scope& operator=(const Fp16Scope&) = delete;

private:
    bool prev_;
};
bool fp16_active();

// ================
// Normalization
// ================

// LayerNorm over the last dimension. A residual uses the output dtype and is added before normalization.
void layer_norm(const Tensor& out, const Tensor& x, const Tensor& w, const Tensor& b,
                float eps = 1e-5f, const Tensor& residual = {});

// In-place RMSNorm (weight [head_dim]) of each head of q or k where a fused qkv
// projection left it: head h of token i starts at i * row_stride + h * head_dim.
void rms_norm_heads(const Tensor& x, const Tensor& w, int64_t n, int n_heads,
                    int head_dim, int64_t row_stride, float eps = 1e-6f);

// GroupNorm over the channel (last) dimension of a channel-last map.
// Needs an arena for the [groups, 2] statistics.
void group_norm(vk::Arena& arena, const Tensor& out, const Tensor& x, const Tensor& w,
                const Tensor& b, int groups, float eps = 1e-5f, Act act = Act::None);
// The arena bytes group_norm takes for [n, channels] in `groups`, its statistics
// and the partial sums of a large map's split reduction.
uint64_t group_norm_scratch_bytes(int64_t n, int64_t channels, int groups);

// ================
// Attention
// ================

// NV attention tier. SS_NN_COOPMAT2=0 disables it at device creation.
bool coop_matrix2_enabled();
void set_coop_matrix2_enabled(bool on);

struct AttnOpts {
    bool allow_coop = true;
    bool allow_fp16_pv = false;  // Opt in to FP16 softmax probabilities and values for P @ V.
    int   n_heads = 1;
    int   head_dim = 0;
    float scale = 0.0f;          // 0 -> 1/sqrt(head_dim)
    int   batch = 1;             // independent problems (ViT windows)
    AttnBias bias_mode = AttnBias::None;
    Tensor   bias;
    // Row strides in elements; 0 -> n_heads * head_dim. Non-default values let
    // q/k/v point straight into a fused [N, 3*E] projection with no copy.
    int64_t q_stride = 0, k_stride = 0, v_stride = 0, out_stride = 0;
    // For AttnBias::Full: element strides of the [n_heads][nq][nk] bias.
    int64_t bias_stride_h = 0, bias_stride_q = 0;
    int64_t bias_stride_b = 0;  // PerKey, Full or Window; 0 broadcasts
    // Scratch for flash-decoding. When a problem has too few (queries x heads)
    // to fill the device -- one head over a few thousand queries, which is what
    // memory attention is -- the key range is split across extra workgroups and
    // the partial softmaxes are merged in a second pass. Leaving this null just
    // runs the single-pass kernel.
    vk::Arena* arena = nullptr;
    // AttnBias::Window: [batch, nq] region ids (i32), nq == nk. Swin's shifted
    // windows mask a pair whose tokens came from different regions of the
    // un-rolled map; nothing else is masked.
    Tensor labels;
};

// out[batch, nq, n_heads*head_dim] = softmax(scale * q k^T + bias) v
//
// Fused: the score matrix is never written to memory. See attention.slang for
// the tiling and why it has to be this way.
void attention(const Tensor& out, const Tensor& q, const Tensor& k, const Tensor& v,
               int64_t nq, int64_t nk, const AttnOpts& opts);

// Aligned arena workspace for flash-decoding, when selected.
uint64_t attention_scratch_bytes(int64_t nq, int64_t nk, const AttnOpts& opts);

// In-place axial RoPE; freqs[n, head_dim/2, 2] holds (cos, sin).
// split_half pairs dimensions i and i+head_dim/2 instead of 2i and 2i+1.
void rope(const Tensor& x, const Tensor& freqs, int n_heads, int head_dim,
          int64_t n, int batch = 1, int64_t row_stride = 0, bool split_half = false);

// ================
// Elementwise
// ================

void fill(const Tensor& t, float value);
void copy(const Tensor& dst, const Tensor& src);  // dtype conversion allowed

// out = act(alpha*a + beta*b), b broadcast per-column ([C]) or scalar as needed.
void add(const Tensor& out, const Tensor& a, const Tensor& b, float alpha = 1.0f,
         float beta = 1.0f, Act act = Act::None);
void mul(const Tensor& out, const Tensor& a, const Tensor& b, Act act = Act::None);
void div(const Tensor& out, const Tensor& a, const Tensor& b);
// out[r, c] = act(a[r, c] * b[r]): one scalar per row, e.g. a [H*W, 1] gate
// over a channel-last map.
void mul_rows(const Tensor& out, const Tensor& a, const Tensor& b, Act act = Act::None);

// out = act(x * pre_scale + pre_bias) * post_scale + post_bias
void unary(const Tensor& out, const Tensor& x, Act act = Act::None, float pre_scale = 1.0f,
           float pre_bias = 0.0f, float post_scale = 1.0f, float post_bias = 0.0f);

// ================
// Spatial
// ================

struct ConvOpts {
    int stride_y = 1, stride_x = 1;
    int pad_y = 0, pad_x = 0;
    Act act = Act::None;
    Tensor bias;
    // nn.Conv2d(padding_mode='replicate'), which every 3x3 in MoGe's head uses.
    // Only conv2d honours it; the depthwise and deformable kernels zero-pad.
    bool pad_replicate = false;
    // [Ho, Wo, Co], added after the bias and before `act`. conv2d only.
    Tensor residual;
    // A 3x3, stride-1, zero-padded conv2d to fewer than 128 channels runs as one
    // kernel with no column buffer: 2-3x sooner, summed in another order.
    bool direct = false;
};

// out[Ho, Wo, Co] = conv2d(in[Hi, Wi, Ci], w[Co, Ci, kh, kw]), sized by `out`;
// taps past the edge read zero, so ZeroPad2d((0, 1, 0, 1)) + stride 2 is pad 0.
// Runs as chunked im2col + GEMM; `arena` supplies the column workspace.
void conv2d(vk::Arena& arena, const Tensor& out, const Tensor& in, const Tensor& w,
            int kh, int kw, const ConvOpts& opts = {});
uint64_t conv2d_im2col_bytes(int64_t positions, int64_t row_elements);

// Depthwise (groups == channels); w is [C, kh, kw].
void conv2d_depthwise(const Tensor& out, const Tensor& in, const Tensor& w, int kh,
                      int kw, const ConvOpts& opts = {});

// torchvision's deform_conv2d with mask = None, groups = 1.
//
// `offset` is [Ho, Wo, 2*kh*kw] -- channel-last, (dy, dx) per tap in kernel
// order, which is what a plain conv2d producing 2*kh*kw channels lands in with
// no permute. `max_offset > 0` clamps each component to +-max_offset before
// sampling (ALIKED clamps to max(H, W) / 4); pass 0 for no clamp.
//
// Runs as chunked deform-im2col + the same GEMM and the same weight layout as
// conv2d, so a deformable conv costs one address computation more per tap than
// a normal one.
void deform_conv2d(vk::Arena& arena, const Tensor& out, const Tensor& in,
                   const Tensor& offset, const Tensor& w, int kh, int kw,
                   float max_offset = 0.0f, const ConvOpts& opts = {});

// The same with torchvision's `mask` (DCNv2): `mask` is [Ho, Wo, kh*kw] and
// scales each tap's sample before the GEMM.
void modulated_deform_conv2d(vk::Arena& arena, const Tensor& out, const Tensor& in,
                             const Tensor& offset, const Tensor& mask, const Tensor& w,
                             int kh, int kw, const ConvOpts& opts = {});

// out[N, C*k*k] = the k x k patch of `in` centred on each of N integer
// (x, y) centres, in the column order conv2d's weight expects. Out-of-range
// taps read zero. `centers` is an I32 [N, 2] tensor.
void patch_gather(const Tensor& out, const Tensor& in, const Tensor& centers, int k);

// ConvTranspose2d(kernel=2, stride=2). `w_packed` is the checkpoint weight
// repacked to [Cout*4, Cin] at load time (see model/Weights.cpp); the four
// kernel taps become four output-channel groups, so the tuned GEMM does the
// work and a scatter reorders it.
void conv_transpose2x2(vk::Arena& arena, const Tensor& out, const Tensor& in,
                       const Tensor& w_packed, const Tensor& bias, Act act = Act::None);

// Non-overlapping ConvTranspose2d(kernel=stride=patch), packed [Cout*patch², Cin].
// `tap_bias` [Cout*patch²] is one per packed row: a 1x1 conv, then PixelShuffle.
void conv_transpose_patch(vk::Arena& arena, const Tensor& out, const Tensor& in,
                          const Tensor& w_packed, const Tensor& bias, int patch,
                          Act act = Act::None, const Tensor& tap_bias = {});

// Non-overlapping patch extraction for a ViT stem:
// out[(H/p)*(W/p), p*p*C] with column order c*p*p + ky*p + kx.
void patchify(const Tensor& out, const Tensor& in, int patch);

// `align_corners` picks between torch's two mappings and is NOT cosmetic:
// false (the default here, and what mask upsampling depends on) maps
// src = (dst + 0.5) * scale - 0.5; true maps src = dst * (Hi-1)/(Ho-1).
void resize_bilinear(const Tensor& out, const Tensor& in, bool align_corners = false);

// F.interpolate(mode='bicubic', align_corners=False), torch's a = -0.75. Only
// that mapping: the cubic kernel is where DaD's score pyramid is summed, and
// align_corners=True has no caller here.
void resize_bicubic(const Tensor& out, const Tensor& in);

void upsample_nearest2x(const Tensor& out, const Tensor& in);
void maxpool2x2(const Tensor& out, const Tensor& in);
// nn.MaxPool2d(kernel, stride) with no padding and ceil_mode=False -- AlexNet's
// 3x3 stride-2 pool. `out` must be [(Hi - kernel)/stride + 1, ...].
void maxpool(const Tensor& out, const Tensor& in, int kernel, int stride);

// F.interpolate(scale_factor=(sy, sx), mode='nearest'). Pass the SCALE the
// reference asked for, not out/in: torch sizes the output floor(in * s) and
// still maps with the original s, and at 7/2 the two disagree.
void resize_nearest(const Tensor& out, const Tensor& in, float scale_y, float scale_x);

// nn.AvgPool2d(kernel, stride, padding), ceil_mode = False, and torch's
// count_include_pad = True (the divisor is always kernel^2). `out` must be
// sized [(Hi + 2*pad - kernel)/stride + 1, ...]; stride 0 means "same as
// kernel".
void avgpool(const Tensor& out, const Tensor& in, int kernel, int stride = 0, int pad = 0);

// torch's grid_sample padding_mode: 'zeros' reads zero outside, 'border'
// clamps the source coordinate to the edge pixels first.
enum class GridPad : uint32_t { Zeros = 0, Border = 1 };

// out[N, C] = bilinear sample of in[H, W, C] at `pos`, an f32 [N, 2] tensor of
// normalized (x, y) in [-1, 1]. See the shader for why align_corners matters.
void grid_sample_points(const Tensor& out, const Tensor& in, const Tensor& pos,
                        bool align_corners = true, GridPad pad = GridPad::Zeros);

// Warp-centered bilinear correlation, zero padding, channel dot scaled by 1/sqrt(C).
// out[H,W,(2r+1)^2], window order (dy,dx); warp[H,W,2] uses align_corners=false.
void local_correlation(const Tensor& out, const Tensor& a, const Tensor& b,
                       const Tensor& warp, int radius);

// F.normalize(x, p=2, dim=-1). `out` may alias `x`.
void l2_normalize_rows(const Tensor& out, const Tensor& x, float eps = 1e-12f);

// softmax over the last dimension. On a channel-last [H, W, C] map that is
// torch's softmax(dim=1) over channels. `out` may alias `x`.
void softmax_rows(const Tensor& out, const Tensor& x);

// Resize a single-channel logit map to [Ho, Wo], threshold, and write packed
// 0/255 bytes. `out` is a U8 tensor; the buffer must be 4-byte rounded (every
// allocation is).
void resize_binarize(const Tensor& out_u8, const Tensor& logits, int64_t Ho, int64_t Wo,
                     float threshold = 0.0f);

// ================
// Gather / shuffle
// ================

void gather_rows(const Tensor& out, const Tensor& table, const Tensor& ids);

// out = act(cols @ w[N, taps*Ci]^T + bias + residual), never materializing
// cols[m, t*Ci + c] = x[nbr[m, t], c] (0 where the I32 [M, taps] table is -1).
// Ci must be a multiple of 16; `residual` may alias `out`.
void sparse_conv(const Tensor& out, const Tensor& x, const Tensor& nbr, const Tensor& w,
                 const LinearOpts& opts = {});

// out[s, :] = mean of x[ids[k], :] for k in [offsets[s], offsets[s+1]); an
// empty segment writes 0. `offsets` and `ids` are I32.
void segment_mean(const Tensor& out, const Tensor& x, const Tensor& offsets,
                  const Tensor& ids);

// Copy `rows` x `cols` between buffers with independent row strides. The
// building block for concat, slice and token-sequence assembly.
void strided_copy(const Tensor& out, const Tensor& in, int64_t rows, int64_t cols,
                  int64_t in_stride, int64_t out_stride);

// `shift` is Swin's cyclic shift: the map is zero-padded to whole windows and
// rolled by -shift before partitioning, and by +shift on the way back.
// `accumulate` adds into `out` instead of overwriting it (the residual).
void window_partition(const Tensor& out, const Tensor& in, int H, int W, int C, int ws,
                      int shift = 0);
void window_unpartition(const Tensor& out, const Tensor& in, int H, int W, int C, int ws,
                        int shift = 0, bool accumulate = false);

// Swin's PatchMerging gather: [H, W, C] -> [ceil(H/2) * ceil(W/2), 4*C] in the
// order x[0::2,0::2], x[1::2,0::2], x[0::2,1::2], x[1::2,1::2]; odd edges pad 0.
void patch_merge(const Tensor& out, const Tensor& in, int H, int W, int C);

// [H, W, C] cut into a gh x gw grid of blocks, stacked as channels:
// out[h][w][k] = in[gy*H/gh + h][gx*W/gw + w][c], where k is
enum class BlockOrder {
    ChannelMajor,      // (c*gh + gy)*gw + gx: einops '(c gh gw)'
    ColumnsThenRows,   // (gx*gh + gy)*C + c: torch.split over columns, then rows
};
void blocks_to_channels(const Tensor& out, const Tensor& in, int H, int W, int C, int gh,
                        int gw, BlockOrder order = BlockOrder::ChannelMajor);

// The level table of a multi-scale deformable attention: `value` stacks the
// levels' [h, w] maps row-major, level 0 first.
struct MsDeformLevels {
    int n = 0;
    int h[4] = {}, w[4] = {};
};

// Deformable DETR's MultiScaleDeformableAttention, softmax included. offsets
// are [nq, heads, levels, points, 2], logits [nq, heads, levels * points], and
// `refs` normalized [nq, 2] points or [nq, 4] cx,cy,w,h boxes.
void ms_deform_attn(const Tensor& out, const Tensor& value, const Tensor& offsets,
                    const Tensor& attn, const Tensor& refs, const MsDeformLevels& levels,
                    int n_heads, int n_points);

// out[y][x][c] = in[y][x][c] + tile[y % th][x % tw][c]
void add_tiled(const Tensor& out, const Tensor& in, const Tensor& tile, int H, int W,
               int C, int th, int tw);

// torchvision roi_align(sampling_ratio=0). `boxes` is [n, 4] xyxy in
// feature-grid coordinates; `out` is [n, S, S, C].
void roi_align(const Tensor& out, const Tensor& feat, const Tensor& boxes, int H, int W,
               int C, int S);

}  // namespace nn
