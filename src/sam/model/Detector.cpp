// The PCS (promptable concept segmentation) path: exemplar encoder, fusion
// encoder, DETR decoder and the MaskFormer-style segmentation head.
//
// Everything stays on device. The ggml original moves each stage's output to
// host vectors between sub-graphs -- for the fusion encoder alone that is
// 5184 x 256 floats out and back on every prompt.

#include "sam/Common.h"
#include "nn/core/Error.h"
#include "nn/core/Log.h"
#include "sam/model/Modules.h"
#include "nn/vk/Stream.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace sam {
namespace model {

using nn::Act;
using nn::AttnBias;
using nn::Tensor;

namespace {

struct SineEmbedParams {
    uint64_t out, boxes, dim_t;
    uint32_t nq, groups_per_row;
};
struct RpbAxisWeights {
    uint64_t w0, b0, w1, b1;
};
struct RpbParams {
    uint64_t out, boxes, coords;
    RpbAxisWeights x, y;
    uint32_t nq, grid, hidden, heads, half_weights, batch, groups_per_row;
};
static_assert(sizeof(RpbParams) == 120);

// Match the workgroup and tile sizes in detr.slang.
constexpr uint32_t kRpbWorkgroup = 256;
constexpr uint32_t kRpbAxisTile = kRpbWorkgroup / 2;
constexpr uint32_t kRpbHeadTile = 8;

struct PoolParams {
    uint64_t out, x, weights;
    uint32_t T, C, batch, groups_per_row;
};
struct ScoreParams {
    uint64_t out, queries, prompt;
    uint32_t nq, C, rows, groups_per_row;
    float scale;
};
struct BoxRefineParams {
    uint64_t boxes, delta;
    uint32_t n, groups_per_row;
};

}  // namespace

// ---------------------------------------------------------------------------
// Geometry (exemplar) encoder
// ---------------------------------------------------------------------------

void encode_geometry(const SamModel& m, vk::Arena& arena,
                     const std::vector<Exemplar>& boxes, const Tensor& img_feats,
                     const Tensor& img_pe, const Tensor& out) {
    const Hparams& h = m.hp();
    const WeightStore& W = m.w();
    const int64_t D = h.neck_dim;
    const int64_t G = m.grid();
    const int64_t nb = (int64_t)boxes.size();
    const int64_t N = nb + 1;  // + CLS
    const int n_heads = 8;
    const int roi = 7;
    NN_CHECK(out.rows() == N && out.cols() == D,
               "encode_geometry: output must be [%lld, %lld]", (long long)N,
               (long long)D);

    vk::ArenaScope scope(arena);

    // The visual term stays on device. The other exemplar terms use cached host weights.
    Tensor tokens = nn::arena_tensor(arena, nn::DType::F32, N, D);
    const auto& weights = m.geometryTokenWeights();
    if (nb == 0) {
        nn::tensor_from_host(tokens, weights.cls_embed.data(), D);
    } else {
        std::vector<float> host((size_t)N * D, 0.0f);

        const int num_pos_feats = (int)(D / 2);
        const int pos_len = 2 * num_pos_feats + 2;
        std::vector<float> pe((size_t)pos_len);
        for (int64_t b = 0; b < nb; ++b) {
            const Exemplar& e = boxes[(size_t)b];
            float* dst = host.data() + (size_t)b * D;
            const float coords[4] = {e.cx, e.cy, e.w, e.h};
            for (int64_t d = 0; d < D; ++d) {
                float s = weights.box_proj_b[(size_t)d];
                for (int j = 0; j < 4; ++j)
                    s += coords[j] * weights.box_proj_w[(size_t)(d * 4 + j)];
                dst[d] = s;
            }
            sine_encode_box(pe.data(), e.cx, e.cy, e.w, e.h, num_pos_feats);
            for (int64_t d = 0; d < D; ++d) {
                float s = weights.pos_proj_b[(size_t)d];
                for (int j = 0; j < pos_len; ++j)
                    s += pe[(size_t)j] * weights.pos_proj_w[(size_t)(d * pos_len + j)];
                dst[d] += s;
            }
            const int label = (e.label != 0) ? 1 : 0;
            for (int64_t d = 0; d < D; ++d)
                dst[d] += weights.label_embed[(size_t)(label * D + d)];
        }
        std::copy(weights.cls_embed.begin(), weights.cls_embed.end(), host.begin() + (size_t)nb * D);
        nn::tensor_from_host(tokens, host.data(), (int64_t)host.size());

        vk::ArenaScope pool(arena);
        // The reference LayerNorms the feature map before pooling.
        Tensor normed = nn::arena_tensor(arena, nn::DType::F32, G * G, D);
        nn::layer_norm(normed, img_feats.view(G * G, D), W.get("geom.img_pre_norm.weight"),
                       W.get("geom.img_pre_norm.bias"));

        std::vector<float> xyxy((size_t)nb * 4);
        for (int64_t b = 0; b < nb; ++b) {
            const Exemplar& e = boxes[(size_t)b];
            xyxy[(size_t)(b * 4 + 0)] = (e.cx - e.w * 0.5f) * (float)G;
            xyxy[(size_t)(b * 4 + 1)] = (e.cy - e.h * 0.5f) * (float)G;
            xyxy[(size_t)(b * 4 + 2)] = (e.cx + e.w * 0.5f) * (float)G;
            xyxy[(size_t)(b * 4 + 3)] = (e.cy + e.h * 0.5f) * (float)G;
        }
        Tensor tbox = nn::arena_tensor(arena, nn::DType::F32, nb, 4);
        nn::tensor_from_host(tbox, xyxy.data(), (int64_t)xyxy.size());

        Tensor pooled = nn::arena_tensor(arena, nn::DType::F32, nb, (int64_t)roi * roi * D);
        nn::roi_align(pooled.view(nb, (int64_t)roi * roi, D), normed.view(G, G, D), tbox,
                      (int)G, (int)G, (int)D, roi);

        // Conv2d(D, D, 7) on a 7x7 patch is one matmul once the kernel is
        // reordered to (ky, kx, ci) -- see repack_conv_to_hwc.
        nn::LinearOpts lo;
        lo.bias = W.get("geom.boxes_pool_project.bias");
        lo.residual = tokens.slice0(0, nb);
        nn::linear(tokens.slice0(0, nb), pooled, m.geomBoxPoolWeight(), lo);
    }

    // ---- final projection + norm, then the transformer ----
    {
        Tensor projected = nn::arena_tensor(arena, nn::DType::F32, N, D);
        nn::LinearOpts lo;
        lo.bias = W.get("geom.final_proj.bias");
        nn::linear(projected, tokens, W.get("geom.final_proj.weight"), lo);
        nn::layer_norm(out, projected, W.get("geom.norm.weight"), W.get("geom.norm.bias"));
    }

    for (int i = 0; i < h.geom_layers; ++i) {
        vk::ArenaScope blk(arena);
        char p[48];
        std::snprintf(p, sizeof p, "geom.layers.%d", i);
        auto wt = [&](const char* s) { return W.getf("%s.%s", p, s); };

        Tensor xn = nn::arena_tensor(arena, nn::DType::F32, N, D);
        // Self-attention: pos_enc_at_attn is False here, so Q/K/V all read the
        // normalized tokens with no positional term.
        nn::layer_norm(xn, out, wt("norm1.weight"), wt("norm1.bias"));
        mha_fused(arena, out, xn, xn, xn, N, N, wt("sa.in_proj_weight"),
                  wt("sa.in_proj_bias"), wt("sa.out_proj.weight"), wt("sa.out_proj.bias"),
                  n_heads, AttnBias::None, {}, out);

        // Cross-attention to the image: keys carry the positional encoding,
        // values do not.
        nn::layer_norm(xn, out, wt("norm2.weight"), wt("norm2.bias"));
        Tensor kin = nn::arena_tensor(arena, nn::DType::F32, G * G, D);
        nn::add(kin, img_feats.view(G * G, D), img_pe.view(G * G, D));
        mha_fused(arena, out, xn, kin, img_feats.view(G * G, D), N, G * G,
                  wt("ca.in_proj_weight"), wt("ca.in_proj_bias"), wt("ca.out_proj.weight"),
                  wt("ca.out_proj.bias"), n_heads, AttnBias::None, {}, out);

        nn::layer_norm(xn, out, wt("norm3.weight"), wt("norm3.bias"));
        Tensor hid = nn::arena_tensor(arena, nn::DType::F32, N,
                                      wt("linear1.weight").rows());
        nn::LinearOpts l1;
        l1.bias = wt("linear1.bias");
        l1.act = Act::Relu;
        nn::linear(hid, xn, wt("linear1.weight"), l1);
        nn::LinearOpts l2;
        l2.bias = wt("linear2.bias");
        l2.residual = out;
        nn::linear(out, hid, wt("linear2.weight"), l2);
    }

    nn::layer_norm(out, out, W.get("geom.encode_norm.weight"),
                   W.get("geom.encode_norm.bias"));
}

// ---------------------------------------------------------------------------
// Fusion encoder
// ---------------------------------------------------------------------------

void fusion_encoder_prefix(const SamModel& m, vk::Arena& arena,
                           const Tensor& feats, const Tensor& pos) {
    if (m.hp().fenc_layers == 0) return;
    vk::ArenaScope scope(arena);
    const int64_t N = feats.rows(), D = m.hp().neck_dim;
    const auto& W = m.w();
    Tensor xn = nn::arena_tensor(arena, feats.dtype, N, D);
    Tensor xnp = nn::arena_tensor(arena, feats.dtype, N, D);
    nn::layer_norm(xn, feats, W.get("fenc.layers.0.norm1.weight"),
                   W.get("fenc.layers.0.norm1.bias"));
    nn::add(xnp, xn, pos);
    mha_fused(arena, feats, xnp, xnp, xn, N, N,
              W.get("fenc.layers.0.sa.in_proj_weight"),
              W.get("fenc.layers.0.sa.in_proj_bias"),
              W.get("fenc.layers.0.sa.out_proj.weight"),
              W.get("fenc.layers.0.sa.out_proj.bias"), m.hp().fenc_heads,
              AttnBias::None, {}, feats);
}

void fusion_encoder(const SamModel& m, vk::Arena& arena, const Tensor& feats,
                    const Tensor& pos, const Tensor& prompt, int64_t n_prompt,
                    const Tensor& prompt_bias, bool prefix_done, int batch) {
    NN_SCOPED_TIMER("fusion_encoder");
    const Hparams& h = m.hp();
    const WeightStore& W = m.w();
    const int64_t D = h.neck_dim;
    const int64_t N = pos.rows(), rows = batch * N;

    for (int i = 0; i < h.fenc_layers; ++i) {
        vk::ArenaScope blk(arena);
        char p[48];
        std::snprintf(p, sizeof p, "fenc.layers.%d", i);
        auto wt = [&](const char* s) { return W.getf("%s.%s", p, s); };

        Tensor xn = nn::arena_tensor(arena, feats.dtype, rows, D);
        if (i != 0 || !prefix_done) {
            vk::ArenaScope sa(arena);
            Tensor xnp = nn::arena_tensor(arena, feats.dtype, rows, D);
            nn::layer_norm(xn, feats, wt("norm1.weight"), wt("norm1.bias"));
            nn::add_tiled(xnp, xn, pos, batch, (int)N, (int)D, 1, (int)N);
            mha_fused(arena, feats, xnp, xnp, xn, N, N, wt("sa.in_proj_weight"),
                      wt("sa.in_proj_bias"), wt("sa.out_proj.weight"), wt("sa.out_proj.bias"),
                      h.fenc_heads, AttnBias::None, {}, feats, batch);
        }

        // Cross-attention from image tokens to the prompt (text + exemplars).
        nn::layer_norm(xn, feats, wt("norm2.weight"), wt("norm2.bias"));
        mha_fused(arena, feats, xn, prompt, prompt, N, n_prompt, wt("ca.in_proj_weight"),
                  wt("ca.in_proj_bias"), wt("ca.out_proj.weight"), wt("ca.out_proj.bias"),
                  h.fenc_heads, AttnBias::PerKey, prompt_bias, feats, batch);

        nn::layer_norm(xn, feats, wt("norm3.weight"), wt("norm3.bias"));
        Tensor hid = nn::arena_tensor(arena, feats.dtype, rows,
                                      wt("linear1.weight").rows());
        nn::LinearOpts l1;
        l1.bias = wt("linear1.bias");
        l1.act = Act::Relu;
        nn::linear(hid, xn, wt("linear1.weight"), l1);
        nn::LinearOpts l2;
        l2.bias = wt("linear2.bias");
        l2.residual = feats;
        nn::linear(feats, hid, wt("linear2.weight"), l2);
    }
}

// ---------------------------------------------------------------------------
// DETR decoder
// ---------------------------------------------------------------------------

namespace {

// query_pos = ref_point_head(gen_sineembed_for_position(boxes)), with a zero
// row prepended per phrase for the presence token.
void build_query_pos(const SamModel& m, vk::Arena& arena, const Tensor& boxes,
                     int64_t nq, int batch, const Tensor& out) {
    const WeightStore& W = m.w();
    const int64_t D = m.hp().neck_dim;
    vk::ArenaScope scope(arena);

    const int64_t rows = batch * nq;
    Tensor sine = nn::arena_tensor(arena, nn::DType::F32, rows, 512);
    SineEmbedParams sp{};
    sp.out = sine.ptr;
    sp.boxes = boxes.ptr;
    sp.dim_t = m.sineDimT().ptr;
    sp.nq = (uint32_t)rows;
    vk::Stream::get().dispatchFlat("detr.sine_embed_boxes", {0u}, rows * 512, 256, &sp,
                                   sizeof(sp), &sp.groups_per_row);

    Tensor hid = nn::arena_tensor(arena, nn::DType::F32, rows, D);
    nn::LinearOpts l0;
    l0.bias = W.get("ddec.ref_point_head.layers.0.bias");
    l0.act = Act::Relu;
    nn::linear(hid, sine, W.get("ddec.ref_point_head.layers.0.weight"), l0);

    Tensor content = nn::arena_tensor(arena, nn::DType::F32, rows, D);
    nn::LinearOpts l1;
    l1.bias = W.get("ddec.ref_point_head.layers.1.bias");
    nn::linear(content, hid, W.get("ddec.ref_point_head.layers.1.weight"), l1);
    nn::fill(out, 0.0f);
    nn::strided_copy(out.offsetElems(D), content, batch, nq * D, nq * D, (nq + 1) * D);
}

}  // namespace

void build_box_rpb(const SamModel& m, const Tensor& boxes, const Tensor& out, int batch) {
    const int64_t nq = boxes.rows() / batch;
    const WeightStore& W = m.w();
    RpbParams p{};
    p.out = out.ptr;
    p.boxes = boxes.ptr;
    p.coords = m.rpbCoords().ptr;
    p.nq = (uint32_t)nq;
    p.grid = (uint32_t)m.grid();
    p.hidden = (uint32_t)m.hp().neck_dim;
    p.heads = (uint32_t)m.hp().ddec_heads;
    p.batch = (uint32_t)batch;

    auto axis_weights = [&](char axis, uint32_t shift) {
        const auto w0 = W.getf("ddec.boxRPB_embed_%c.layers.0.weight", axis);
        const auto b0 = W.getf("ddec.boxRPB_embed_%c.layers.0.bias", axis);
        const auto w1 = W.getf("ddec.boxRPB_embed_%c.layers.1.weight", axis);
        const auto b1 = W.getf("ddec.boxRPB_embed_%c.layers.1.bias", axis);
        NN_CHECK(w0.rows() == p.hidden && w0.cols() == 2 && b0.numel() == p.hidden &&
                     w1.rows() == p.heads && w1.cols() == p.hidden && b1.numel() == p.heads,
                 "invalid DETR box relative-position bias weights for axis %c", axis);
        p.half_weights |= (uint32_t)(w0.dtype == nn::DType::F16) << shift;
        p.half_weights |= (uint32_t)(w1.dtype == nn::DType::F16) << (shift + 1);
        return RpbAxisWeights{w0.ptr, b0.ptr, w1.ptr, b1.ptr};
    };
    p.x = axis_weights('x', 0);
    p.y = axis_weights('y', 2);

    const int64_t axis_tiles = (p.grid + kRpbAxisTile - 1) / kRpbAxisTile;
    const int64_t head_tiles = (p.heads + kRpbHeadTile - 1) / kRpbHeadTile;
    const int64_t groups = batch * (nq + 1) * axis_tiles * axis_tiles * head_tiles;
    const double work = 4.0 * batch * nq * p.grid * axis_tiles * p.hidden *
                            (2 * head_tiles + p.heads) +
                        (double)out.numel() * vk::Stream::kElemWork;
    vk::Stream::get().dispatchFlat("detr.rpb_fused", {0u}, groups * kRpbWorkgroup,
                                   kRpbWorkgroup, &p, sizeof(p), &p.groups_per_row, work);
}

namespace {

// DotProductScoring: a residual MLP over the prompt, a masked mean, two
// projections and a scaled dot product.
void dot_product_scoring(const SamModel& m, vk::Arena& arena, const Tensor& queries,
                         int64_t nq, const Tensor& prompt, int64_t n_prompt,
                         const Tensor& prompt_valid, const Tensor& out_scores, int batch) {
    const WeightStore& W = m.w();
    const int64_t D = m.hp().neck_dim;
    vk::ArenaScope scope(arena);

    const int64_t prompt_rows = batch * n_prompt, query_rows = batch * nq;
    Tensor mlp = nn::arena_tensor(arena, nn::DType::F32, prompt_rows, D);
    {
        Tensor hid = nn::arena_tensor(arena, nn::DType::F32, prompt_rows,
                                      W.get("scoring.prompt_mlp.layers.0.weight").rows());
        nn::LinearOpts l0;
        l0.bias = W.get("scoring.prompt_mlp.layers.0.bias");
        l0.act = Act::Relu;
        nn::linear(hid, prompt, W.get("scoring.prompt_mlp.layers.0.weight"), l0);
        nn::LinearOpts l1;
        l1.bias = W.get("scoring.prompt_mlp.layers.1.bias");
        l1.residual = prompt;  // the MLP is residual around the prompt features
        nn::linear(mlp, hid, W.get("scoring.prompt_mlp.layers.1.weight"), l1);
        nn::layer_norm(mlp, mlp, W.get("scoring.prompt_mlp.out_norm.weight"),
                       W.get("scoring.prompt_mlp.out_norm.bias"));
    }

    Tensor pooled = nn::arena_tensor(arena, nn::DType::F32, batch, D);
    PoolParams pp{};
    pp.out = pooled.ptr;
    pp.x = mlp.ptr;
    pp.weights = prompt_valid.ptr;
    pp.T = (uint32_t)n_prompt;
    pp.C = (uint32_t)D;
    pp.batch = (uint32_t)batch;
    vk::Stream::get().dispatchFlat("detr.pool_weighted", {0u}, batch * D, 256, &pp, sizeof(pp),
                                   &pp.groups_per_row);

    Tensor proj_pooled = nn::arena_tensor(arena, nn::DType::F32, batch, D);
    nn::LinearOpts lp;
    lp.bias = W.get("scoring.prompt_proj.bias");
    nn::linear(proj_pooled, pooled, W.get("scoring.prompt_proj.weight"), lp);

    Tensor proj_hs = nn::arena_tensor(arena, nn::DType::F32, query_rows, D);
    nn::LinearOpts lh;
    lh.bias = W.get("scoring.hs_proj.bias");
    nn::linear(proj_hs, queries, W.get("scoring.hs_proj.weight"), lh);

    // The clamp to [-12, 12] the reference applies is monotone and the scores
    // are read back for thresholding anyway, so it is done on the host.
    ScoreParams sp{};
    sp.out = out_scores.ptr;
    sp.queries = proj_hs.ptr;
    sp.prompt = proj_pooled.ptr;
    sp.nq = (uint32_t)nq;
    sp.C = (uint32_t)D;
    sp.rows = (uint32_t)query_rows;
    sp.scale = 1.0f / std::sqrt((float)D);
    vk::Stream::get().dispatchFlat("detr.score_queries", {0u}, query_rows, 256, &sp,
                                   sizeof(sp), &sp.groups_per_row, 2.0 * query_rows * D);
}

}  // namespace

void detr_decoder(const SamModel& m, vk::Arena& arena, const Tensor& enc_feats,
                  const Tensor& enc_pos, const Tensor& prompt, int64_t n_prompt,
                  const Tensor& prompt_bias, const Tensor& prompt_valid,
                  DetrOutputs& out, int batch) {
    NN_SCOPED_TIMER("detr_decoder");
    const Hparams& h = m.hp();
    const WeightStore& W = m.w();
    const int64_t D = h.neck_dim;
    const int64_t NQ = h.ddec_num_queries;
    const int64_t S = m.grid();
    const int64_t NKV = S * S;
    const int NH = h.ddec_heads;
    const nn::DType act_dt = enc_feats.dtype;
    const int64_t rows = batch * NQ, q_rows = batch * (NQ + 1);

    out.boxes = nn::arena_tensor(arena, nn::DType::F32, rows, 4);
    out.queries = nn::arena_tensor(arena, nn::DType::F32, rows, D);
    out.class_scores = nn::arena_tensor(arena, nn::DType::F32, rows);
    out.presence = nn::arena_tensor(arena, nn::DType::F32, batch);
    const Tensor& boxes = out.boxes;

    vk::ArenaScope scope(arena);
    Tensor queries = nn::arena_tensor(arena, act_dt, q_rows, D);
    const int64_t query_stride = (NQ + 1) * D, content_stride = NQ * D;
    nn::strided_copy(queries, W.get("ddec.presence_token.weight"), batch, D, 0, query_stride);
    nn::strided_copy(queries.offsetElems(D), W.get("ddec.query_embed.weight"),
                     batch, content_stride, 0, query_stride);
    nn::strided_copy(boxes, W.get("ddec.reference_points.weight"), batch, NQ * 4, 0, NQ * 4);
    nn::unary(boxes, boxes, Act::Sigmoid);

    Tensor query_pos = nn::arena_tensor(arena, nn::DType::F32, q_rows, D);
    Tensor qin = nn::arena_tensor(arena, act_dt, q_rows, D);
    Tensor kin = nn::arena_tensor(arena, act_dt, batch * NKV, D);
    nn::add_tiled(kin, enc_feats, enc_pos, batch, (int)NKV, (int)D, 1, (int)NKV);

    for (int i = 0; i < h.ddec_layers; ++i) {
        vk::ArenaScope blk(arena);
        char p[48];
        std::snprintf(p, sizeof p, "ddec.layers.%d", i);
        auto wt = [&](const char* s) { return W.getf("%s.%s", p, s); };

        build_query_pos(m, arena, boxes, NQ, batch, query_pos);

        // Post-norm order is self-attention, text attention, image attention, FFN.
        nn::add(qin, queries, query_pos);
        mha_fused(arena, queries, qin, qin, queries, NQ + 1, NQ + 1,
                  wt("sa.in_proj_weight"), wt("sa.in_proj_bias"), wt("sa.out_proj.weight"),
                  wt("sa.out_proj.bias"), NH, AttnBias::None, {}, queries, batch);
        nn::layer_norm(queries, queries, wt("norm2.weight"), wt("norm2.bias"));

        nn::add(qin, queries, query_pos);
        mha_fused(arena, queries, qin, prompt, prompt, NQ + 1, n_prompt,
                  wt("ca_text.in_proj_weight"), wt("ca_text.in_proj_bias"),
                  wt("ca_text.out_proj.weight"), wt("ca_text.out_proj.bias"), NH,
                  AttnBias::PerKey, prompt_bias, queries, batch);
        nn::layer_norm(queries, queries, wt("norm_ca_text.weight"),
                       wt("norm_ca_text.bias"));

        {
            vk::ArenaScope image_attention(arena);
            Tensor rpb = nn::arena_tensor(arena, nn::DType::F32, batch * NH * (NQ + 1) * NKV);
            build_box_rpb(m, boxes, rpb, batch);
            nn::add(qin, queries, query_pos);
            mha_fused(arena, queries, qin, kin, enc_feats, NQ + 1, NKV,
                      wt("ca.in_proj_weight"), wt("ca.in_proj_bias"), wt("ca.out_proj.weight"),
                      wt("ca.out_proj.bias"), NH, AttnBias::Full, rpb, queries, batch);
        }
        nn::layer_norm(queries, queries, wt("norm1.weight"), wt("norm1.bias"));

        {
            vk::ArenaScope ffn(arena);
            Tensor hid = nn::arena_tensor(arena, act_dt, q_rows,
                                          wt("linear1.weight").rows());
            nn::LinearOpts l1;
            l1.bias = wt("linear1.bias");
            l1.act = Act::Relu;
            nn::linear(hid, queries, wt("linear1.weight"), l1);
            nn::LinearOpts l2;
            l2.bias = wt("linear2.bias");
            l2.residual = queries;
            nn::linear(queries, hid, wt("linear2.weight"), l2);
            nn::layer_norm(queries, queries, wt("norm3.weight"), wt("norm3.bias"));
        }

        // Box refinement uses the final norm and skips each presence row.
        {
            vk::ArenaScope refine(arena);
            Tensor normed = nn::arena_tensor(arena, nn::DType::F32, rows, D);
            nn::strided_copy(normed, queries.offsetElems(D), batch, content_stride,
                             query_stride, content_stride);
            nn::layer_norm(normed, normed, W.get("ddec.norm.weight"),
                           W.get("ddec.norm.bias"));
            Tensor delta = nn::arena_tensor(arena, nn::DType::F32, rows, 4);
            mlp_relu(arena, delta, normed, m, "ddec.bbox_embed.layers", 3);

            BoxRefineParams bp{};
            bp.boxes = boxes.ptr;
            bp.delta = delta.ptr;
            bp.n = (uint32_t)(rows * 4);
            vk::Stream::get().dispatchFlat("detr.box_refine", {0u}, rows * 4, 256, &bp,
                                           sizeof(bp), &bp.groups_per_row);
        }
    }

    nn::strided_copy(out.queries, queries.offsetElems(D), batch, content_stride,
                     query_stride, content_stride);
    nn::layer_norm(out.queries, out.queries, W.get("ddec.norm.weight"),
                   W.get("ddec.norm.bias"));

    dot_product_scoring(m, arena, out.queries, NQ, prompt, n_prompt, prompt_valid,
                        out.class_scores, batch);

    // Presence head: LayerNorm then a 3-layer MLP down to a single logit.
    {
        vk::ArenaScope head(arena);
        Tensor pres = nn::arena_tensor(arena, nn::DType::F32, batch, D);
        nn::strided_copy(pres, queries, batch, D, query_stride, D);
        nn::layer_norm(pres, pres,
                       W.get("ddec.presence_token_out_norm.weight"),
                       W.get("ddec.presence_token_out_norm.bias"));
        mlp_relu(arena, out.presence.view(batch, 1), pres, m,
                 "ddec.presence_token_head.layers", 3);
    }
}

// ---------------------------------------------------------------------------
// Segmentation head
// ---------------------------------------------------------------------------

void segmentation_head(const SamModel& m, vk::Arena& arena, const Tensor& enc_feats,
                       const ImageFeatures& feats, const Tensor& queries,
                       int64_t n_queries, const Tensor& prompt, int64_t n_prompt,
                       const Tensor& prompt_bias, const Tensor& out_masks) {
    NN_SCOPED_TIMER("segmentation_head");
    const WeightStore& W = m.w();
    const int64_t D = m.hp().neck_dim;
    const int64_t G = m.grid();
    const int64_t S = G * 4;
    const nn::DType act_dt = enc_feats.dtype;
    if (n_queries == 0) return;

    vk::ArenaScope scope(arena);

    // Cross-attend the fusion output to the prompt once more, then use it in
    // place of the lowest-resolution FPN level (_embed_pixels in the reference).
    Tensor enc = nn::arena_tensor(arena, act_dt, G * G, D);
    nn::strided_copy(enc, enc_feats, G * G, D, D, D);
    {
        Tensor xn = nn::arena_tensor(arena, act_dt, G * G, D);
        nn::layer_norm(xn, enc, W.get("seg.cross_attn_norm.weight"),
                       W.get("seg.cross_attn_norm.bias"));
        mha_fused(arena, enc, xn, prompt, prompt, G * G, n_prompt,
                  W.get("seg.cross_attend_prompt.in_proj_weight"),
                  W.get("seg.cross_attend_prompt.in_proj_bias"),
                  W.get("seg.cross_attend_prompt.out_proj.weight"),
                  W.get("seg.cross_attend_prompt.out_proj.bias"), 8, AttnBias::PerKey,
                  prompt_bias, enc);
    }

    // Pixel decoder: two rounds of (nearest upsample, add the finer FPN level,
    // 3x3 conv, GroupNorm(8), ReLU). The convolution runs on the MERGED map,
    // not on the FPN level alone.
    Tensor prev = nn::arena_tensor(arena, nn::DType::F32, G * 2, G * 2, D);
    {
        vk::ArenaScope inner(arena);
        Tensor up = nn::arena_tensor(arena, nn::DType::F32, G * 2, G * 2, D);
        nn::upsample_nearest2x(up, enc.view(G, G, D));
        nn::add(up, up, feats.det[1].view(G * 2 * G * 2, D));
        Tensor conv = nn::arena_tensor(arena, nn::DType::F32, G * 2, G * 2, D);
        nn::ConvOpts co;
        co.pad_y = co.pad_x = 1;
        co.bias = W.get("seg.pixel_decoder.conv_layers.0.bias");
        nn::conv2d(arena, conv, up, W.get("seg.pixel_decoder.conv_layers.0.weight"), 3, 3,
                   co);
        nn::group_norm(arena, prev.view(G * 2 * G * 2, D), conv.view(G * 2 * G * 2, D),
                       W.get("seg.pixel_decoder.norms.0.weight"),
                       W.get("seg.pixel_decoder.norms.0.bias"), 8, 1e-5f, Act::Relu);
    }
    Tensor pixels = nn::arena_tensor(arena, nn::DType::F32, S, S, D);
    {
        vk::ArenaScope inner(arena);
        Tensor up = nn::arena_tensor(arena, nn::DType::F32, S, S, D);
        nn::upsample_nearest2x(up, prev);
        nn::add(up, up, feats.det[0].view(S * S, D));
        Tensor conv = nn::arena_tensor(arena, nn::DType::F32, S, S, D);
        nn::ConvOpts co;
        co.pad_y = co.pad_x = 1;
        co.bias = W.get("seg.pixel_decoder.conv_layers.1.bias");
        nn::conv2d(arena, conv, up, W.get("seg.pixel_decoder.conv_layers.1.weight"), 3, 3,
                   co);
        nn::group_norm(arena, pixels.view(S * S, D), conv.view(S * S, D),
                       W.get("seg.pixel_decoder.norms.1.weight"),
                       W.get("seg.pixel_decoder.norms.1.bias"), 8, 1e-5f, Act::Relu);
    }
    // (The reference allocates a third conv layer here and never uses it.)

    Tensor pixel_embed = nn::arena_tensor(arena, act_dt, S * S, D);
    {
        nn::LinearOpts lo;
        lo.bias = W.get("seg.instance_seg_head.bias");
        nn::linear(pixel_embed, pixels.view(S * S, D),
                   W.get("seg.instance_seg_head.weight"), lo);
    }

    Tensor mask_embed = nn::arena_tensor(arena, act_dt, n_queries, D);
    mlp_relu(arena, mask_embed, queries, m, "seg.mask_predictor.mask_embed.layers", 3);

    // masks[q][p] = <mask_embed[q], pixel_embed[p]> -- einsum('qc,pc->qp').
    nn::matmul_nt(out_masks.view(n_queries, S * S), mask_embed, pixel_embed);
}

namespace {

uint64_t float_bytes(int64_t elements, nn::DType dtype = nn::DType::F32) {
    return vk::Arena::alignedBytes(elements * nn::dtype_size(dtype));
}

uint64_t mha_bytes(vk::Arena& arena, int batch, int64_t nq, int64_t nk, int64_t dim,
                   int heads, nn::DType dtype = nn::DType::F32) {
    nn::AttnOpts opts;
    opts.arena = &arena;
    opts.batch = batch;
    opts.n_heads = heads;
    opts.head_dim = (int)(dim / heads);
    return 2 * (float_bytes(batch * nq * dim, dtype) + float_bytes(batch * nk * dim, dtype)) +
           nn::attention_scratch_bytes(nq, nk, opts);
}

uint64_t mlp_bytes(const WeightStore& w, const char* prefix, int64_t rows,
                   nn::DType dtype = nn::DType::F32) {
    return float_bytes(rows * w.getf("%s.0.weight", prefix).rows(), dtype) +
           float_bytes(rows * w.getf("%s.1.weight", prefix).rows(), dtype);
}

int64_t ffn_width(const WeightStore& w, const char* prefix, int layers) {
    int64_t width = 0;
    for (int i = 0; i < layers; ++i)
        width = std::max(width, w.getf("%s.layers.%d.linear1.weight", prefix, i).rows());
    return width;
}

}  // namespace

uint64_t concept_mask_scratch_bytes(const SamModel& m, vk::Arena& arena, int64_t tokens,
                                    int64_t masks, uint64_t stride, nn::DType act_dt) {
    if (masks == 0) return 0;
    const int64_t d = m.hp().neck_dim, n = (int64_t)m.grid() * m.grid();
    const auto image = float_bytes(n * d, act_dt);
    const auto mid = float_bytes(4 * n * d), fine = float_bytes(16 * n * d);
    const auto pixel_embed = float_bytes(16 * n * d, act_dt);
    const auto conv_scratch = [d](int64_t positions) {
        return std::max(float_bytes(8 * 2),
                        vk::Arena::alignedBytes(nn::conv2d_im2col_bytes(positions, 9 * d)));
    };
    const auto decode = image + std::max({
        image + mha_bytes(arena, 1, n, tokens, d, 8, act_dt),
        3 * mid + conv_scratch(4 * n),
        mid + 3 * fine + conv_scratch(16 * n),
        mid + fine + pixel_embed + float_bytes(masks * d, act_dt) +
            mlp_bytes(m.w(), "seg.mask_predictor.mask_embed.layers", masks, act_dt)});
    return float_bytes(masks) + float_bytes(masks * d) + float_bytes(masks * 16 * n) +
           std::max(decode, vk::Arena::alignedBytes(stride));
}

uint64_t concept_prompt_scratch_bytes(const SamModel& m, vk::Arena& arena, int64_t tokens) {
    const auto& h = m.hp();
    const int64_t l = h.text_ctx_len, width = h.text_width;
    const auto text_rows = float_bytes(l * width);
    const uint64_t text = float_bytes(l) + text_rows +
        (h.text_layers == 0 ? 0 : text_rows + std::max(
            mha_bytes(arena, 1, l, l, width, h.text_heads), float_bytes(l * width * 4)));

    const int64_t geo = tokens - l, boxes = geo - 1;
    if (boxes == 0) return text;  // The shared geometry row is built before the batch.
    const int64_t d = h.neck_dim, n = (int64_t)m.grid() * m.grid();
    const auto image = float_bytes(n * d), geo_rows = float_bytes(geo * d);
    const auto roi = image + float_bytes(boxes * 4) + float_bytes(boxes * 49 * d);
    const uint64_t layers = h.geom_layers == 0 ? 0 : geo_rows + std::max({
        mha_bytes(arena, 1, geo, geo, d, 8),
        image + mha_bytes(arena, 1, geo, n, d, 8),
        image + float_bytes(geo * ffn_width(m.w(), "geom", h.geom_layers))});
    return std::max(text, geo_rows + std::max({roi, geo_rows, layers}));
}

uint64_t concept_batch_bytes(const SamModel& m, vk::Arena& arena, int batch, int64_t tokens,
                             uint64_t prompt_scratch, uint64_t mask_scratch, nn::DType act_dt) {
    const auto& h = m.hp();
    const auto& w = m.w();
    const int64_t d = h.neck_dim, n = (int64_t)m.grid() * m.grid(), nq = h.ddec_num_queries;
    const int64_t q = nq + 1, br = batch * nq, pr = batch * tokens;
    const auto image = float_bytes(batch * n * d, act_dt);
    const auto query = float_bytes(batch * q * d), content = float_bytes(br * d);
    const auto prompt = float_bytes(pr * d), boxes = float_bytes(br * 4);
    const auto inputs = image + prompt + 2 * float_bytes(pr);
    const auto outputs = content + boxes + float_bytes(br) + float_bytes(batch);

    // Fusion keeps one normalized image tensor live across its three sublayers.
    uint64_t fusion = 0;
    if (h.fenc_layers > 0) {
        fusion = image + std::max(
            mha_bytes(arena, batch, n, tokens, d, h.fenc_heads, act_dt),
            float_bytes(batch * n * ffn_width(w, "fenc", h.fenc_layers), act_dt));
        if (h.fenc_layers > 1)
            fusion = std::max(fusion,
                2 * image + mha_bytes(arena, batch, n, n, d, h.fenc_heads, act_dt));
    }

    uint64_t decoder_layer = 0;
    if (h.ddec_layers > 0) {
        const int heads = h.ddec_heads;
        decoder_layer = std::max({
            float_bytes(br * 512) + 2 * content,
            mha_bytes(arena, batch, q, q, d, heads, act_dt),
            mha_bytes(arena, batch, q, tokens, d, heads, act_dt),
            float_bytes(batch * heads * q * n) + mha_bytes(arena, batch, q, n, d, heads, act_dt),
            float_bytes(batch * q * ffn_width(w, "ddec", h.ddec_layers), act_dt),
            content + boxes + mlp_bytes(w, "ddec.bbox_embed.layers", br)});
    }
    const auto scoring = prompt + std::max(
        float_bytes(pr * w.get("scoring.prompt_mlp.layers.0.weight").rows()),
        content + 2 * float_bytes(batch * d));
    const auto presence = float_bytes(batch * d) +
                          mlp_bytes(w, "ddec.presence_token_head.layers", batch);
    const auto decoder = 2 * float_bytes(batch * q * d, act_dt) + query + image +
                         std::max({decoder_layer, scoring, presence});
    return inputs + std::max({prompt_scratch, fusion, outputs + std::max(decoder, mask_scratch)});
}

}  // namespace model
}  // namespace sam
