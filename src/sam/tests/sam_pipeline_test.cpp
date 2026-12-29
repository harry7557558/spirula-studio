// Synthetic SAM checkpoints exercise weight integrity, concept and visual
// segmentation, and video tracking. Operator parity lives in nn/tests/nn_ops_test.cpp.

#include "nn/core/Half.h"
#include "nn/core/Log.h"
#include "nn/core/Parallel.h"
#include "nn/Device.h"
#include "nn/vk/EmbeddedSpirv.h"
#include "nn/vk/Stream.h"
#include "sam/Masking.h"
#include "sam/Sam.h"
#include "sam/model/Modules.h"
#include "sam/model/Weights.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <exception>
#include <fstream>
#include <functional>
#include <iterator>
#include <numeric>
#include <random>
#include <string>
#include <vector>

NN_DECLARE_EMBEDDED_MODULES(sam)

namespace {

int g_failures = 0;

void check(bool ok, const char* what) {
    std::printf("  %-4s %s\n", ok ? "ok" : "FAIL", what);
    if (!ok) ++g_failures;
}

// ---------------------------------------------------------------------------
// Synthetic checkpoint writer
// ---------------------------------------------------------------------------

// A miniature of the real configuration. Every ratio that the code depends on
// is preserved: head dims stay in the set the attention kernel supports, the
// SAM decoder's cross-attention still halves the model dim, the mask
// downsampler still divides by 16 down to the token grid.
struct Config {
    int img_size = 112;
    int patch = 14;          // -> 8x8 tokens, 32x32 masks
    int embed = 256;
    int depth = 2;
    int heads = 4;           // head_dim 64
    int mlp = 512;
    int window = 4;          // 4 windows of 16 tokens
    int global_idx = 1;
    int text_width = 256;
    int text_heads = 4;
    int text_layers = 2;
    int ctx_len = 8;
    int vocab = 64;
    int text_out = 256;
    int neck = 256;
    int fenc_layers = 1;
    int fenc_heads = 8;      // head_dim 32
    int ffn = 256;
    int ddec_layers = 1;
    int ddec_heads = 8;
    int queries = 8;
    int geom_layers = 1;
    int sam_dim = 256;
    int sam_depth = 1;
    int multimask = 3;
    int mem_dim = 64;
    int mem_layers = 1;
    int maskmem = 3;
    int max_ptrs = 4;
    bool occluded = false;
    bool whole_frame = false;      // every detection's box is the whole frame

    // ---- SAM 2 (Hiera) variant ----
    // `patch` doubles as the stride of the backbone's primary feature level, so
    // a SAM 2 config sets it to 16 and the grid arithmetic is unchanged.
    bool sam2 = false;
    int hiera_embed = 24;          // -> head dim 24, which divides neither 16 nor 32
    int hiera_stages[4] = {2, 1, 1, 1};
    int hiera_window[4] = {8, 4, 4, 2};
    int hiera_global = 1;          // block 1 attends globally
    int hiera_bkg = 7;             // pos_embed grid before interpolation

    int grid() const { return img_size / patch; }
    int hiera_depth() const {
        return hiera_stages[0] + hiera_stages[1] + hiera_stages[2] + hiera_stages[3];
    }
};

// A SAM 2 miniature: 128x128 in, patch_embed to 32x32, four stages down to
// 4x4, and a stride-16 grid of 8x8 so the tracker head below sees exactly the
// shapes the SAM 3 config gives it.
Config sam2_config() {
    Config c;
    c.sam2 = true;
    c.img_size = 128;
    c.patch = 16;                  // stride of the stride-16 stage -> grid 8
    c.neck = 256;
    c.sam_dim = 256;
    return c;
}

class ModelWriter {
public:
    ModelWriter(const std::string& path, const Config& c) : cfg(c), out(path, std::ios::binary) {}
    bool ok() const { return (bool)out; }

    void writeHeader(int n_tensors) {
        const uint32_t magic = 0x73616D33u;
        wr32((int32_t)magic);
        wr32(3);                     // version
        wr32(1);                     // ftype: f16
        wr32(n_tensors);
        // Hyperparameters, in the exact order the loader reads them.
        wr32(cfg.img_size); wr32(cfg.patch); wr32(cfg.embed); wr32(cfg.depth);
        wr32(cfg.heads);
        wr32((int32_t)((double)cfg.mlp / cfg.embed * 1000.0));  // mlp_ratio x1000
        wr32(cfg.window);
        wr32(1); wr32(cfg.global_idx);
        wr32(cfg.text_width); wr32(cfg.text_heads); wr32(cfg.text_layers);
        wr32(cfg.ctx_len); wr32(cfg.vocab); wr32(cfg.text_out);
        wr32(cfg.neck);
        wr32(cfg.fenc_layers); wr32(cfg.fenc_heads); wr32(cfg.ffn);
        wr32(cfg.ddec_layers); wr32(cfg.ddec_heads); wr32(cfg.ffn); wr32(cfg.queries);
        wr32(cfg.geom_layers); wr32(1); wr32(4);
        wr32(cfg.sam_dim); wr32(cfg.sam_depth); wr32(cfg.multimask); wr32(3);
        wr32(cfg.mem_dim); wr32(cfg.mem_layers); wr32(cfg.maskmem); wr32(cfg.max_ptrs);
        wr32(2);   // n_amb_experts
        wr32(0);   // visual_only
    }

    // The "sam2" header: a different magic and 57 fields, in the order
    // convert_sam2_to_ggml.py writes them. No trailing tokenizer.
    void writeHeaderSam2(int n_tensors) {
        wr32((int32_t)0x73616D32u);
        wr32(1);                     // version
        wr32(0);                     // ftype: f32
        wr32(n_tensors);
        wr32(cfg.img_size);
        wr32(1);                     // backbone_type: hiera
        wr32(cfg.hiera_embed);
        wr32(1);                     // num_heads
        wr32(4);                     // num_stages
        for (int i = 0; i < 4; ++i) wr32(cfg.hiera_stages[i]);
        wr32(1);                     // one global-attention block
        wr32(cfg.hiera_global);
        for (int i = 1; i < 8; ++i) wr32(0);
        wr32(3);                     // q_pool
        for (int i = 0; i < 4; ++i) wr32(cfg.hiera_window[i]);
        wr32(cfg.hiera_bkg); wr32(cfg.hiera_bkg);
        wr32(1);                     // scalp
        wr32(cfg.neck);
        wr32(2); wr32(2); wr32(3); wr32(0); wr32(0);   // fpn_top_down_levels
        wr32(cfg.sam_dim); wr32(cfg.sam_depth); wr32(cfg.multimask); wr32(3);
        wr32(cfg.mem_dim); wr32(cfg.mem_layers); wr32(cfg.maskmem); wr32(cfg.max_ptrs);
        wr32(2000); wr32(-1000);     // sigmoid scale / bias, x100
        const int32_t flags[15] = {1, 1, 1, 1, 1, 1, 0, /*multimask_for_tracking=*/1,
                                   0, 1, 1, 1, 1, /*multimask_in_sam=*/1,
                                   /*is_sam2_1=*/1};
        for (int32_t f : flags) wr32(f);
    }

    void tensor(const std::string& name, std::vector<int32_t> shape) {
        int64_t n = 1;
        for (int32_t d : shape) n *= d;
        if (cfg.sam2) {
            buf.resize((size_t)n);
            for (float& v : buf) v = dist(rng);
            tensor(name, shape, sam::FileDType::F32, buf.data(), buf.size() * sizeof(float));
        } else {
            half_buf.resize((size_t)n);
            for (uint16_t& v : half_buf) v = nn::float_to_half(dist(rng));
            tensor(name, shape, sam::FileDType::F16, half_buf.data(),
                   half_buf.size() * sizeof(uint16_t));
        }
    }

    // The file stores the shape in ggml's fastest-dimension-first order.
    void tensor(const std::string& name, const std::vector<int32_t>& shape,
                sam::FileDType dtype, const void* data, size_t bytes) {
        wr32((int32_t)shape.size());
        wr32((int32_t)name.size());
        wr32((int32_t)dtype);
        for (size_t i = shape.size(); i-- > 0;) wr32(shape[i]);
        out.write(name.data(), (std::streamsize)name.size());
        const size_t pos = (size_t)out.tellp();
        const size_t pad = (32 - pos % 32) % 32;
        static const char zeros[32] = {};
        if (pad) out.write(zeros, (std::streamsize)pad);
        out.write(static_cast<const char*>(data), (std::streamsize)bytes);
        ++count;
    }

    // A tiny but valid CLIP vocabulary: every single character plus the two
    // sentinels, and no merges. Enough for the tokenizer to produce ids.
    void writeTokenizer() {
        wr32((int32_t)0x746F6B00);
        std::vector<std::string> vocab;
        for (int c = 'a'; c <= 'z'; ++c) vocab.push_back(std::string(1, (char)c) + "</w>");
        for (int c = 'a'; c <= 'z'; ++c) vocab.push_back(std::string(1, (char)c));
        vocab.push_back("<|startoftext|>");
        vocab.push_back("<|endoftext|>");
        wr32((int32_t)vocab.size());
        for (size_t i = 0; i < vocab.size(); ++i) {
            wr32((int32_t)vocab[i].size());
            out.write(vocab[i].data(), (std::streamsize)vocab[i].size());
            // Reserve the last two ids for the sentinels, as CLIP does.
            const int id = (i + 2 >= vocab.size())
                               ? (int)(49406 + (vocab.size() - i - 1 == 1 ? 0 : 1))
                               : (int)i;
            wr32(id);
        }
        wr32(0);  // no merges
    }

    int count = 0;

private:
    void wr32(int32_t v) { out.write((const char*)&v, 4); }

    Config cfg;
    std::ofstream out;
    std::vector<float> buf;
    std::vector<uint16_t> half_buf;
    std::mt19937 rng{1234};
    std::normal_distribution<float> dist{0.0f, 0.02f};
};

// Enumerates every tensor the model needs. Called twice: once to count, once
// to write, so the header's tensor count is exact.
//
// Split at the neck: everything from the SAM prompt encoder down is shared
// between the two families, which is exactly what the two converters produce.
void emit_sam3_tensors(ModelWriter& w, const Config& c) {
    const int E = c.embed, D = c.neck, TW = c.text_width;
    const int G = c.grid();
    const int pg = c.img_size / c.patch / 3;   // pretrained pos-embed grid
    const int hd = E / c.heads;

    // ---- ViT ----
    w.tensor("vit.patch_embed.proj.weight", {E, 3, c.patch, c.patch});
    w.tensor("vit.pos_embed", {1, pg, pg, E});
    w.tensor("vit.ln_pre.weight", {E});
    w.tensor("vit.ln_pre.bias", {E});
    for (int i = 0; i < c.depth; ++i) {
        const std::string p = "vit.blocks." + std::to_string(i);
        w.tensor(p + ".norm1.weight", {E});
        w.tensor(p + ".norm1.bias", {E});
        w.tensor(p + ".attn.qkv.weight", {3 * E, E});
        w.tensor(p + ".attn.qkv.bias", {3 * E});
        w.tensor(p + ".attn.proj.weight", {E, E});
        w.tensor(p + ".attn.proj.bias", {E});
        w.tensor(p + ".norm2.weight", {E});
        w.tensor(p + ".norm2.bias", {E});
        w.tensor(p + ".mlp.lin1.weight", {c.mlp, E});
        w.tensor(p + ".mlp.lin1.bias", {c.mlp});
        w.tensor(p + ".mlp.lin2.weight", {E, c.mlp});
        w.tensor(p + ".mlp.lin2.bias", {E});
        const int rope_n = (i == c.global_idx) ? G * G : c.window * c.window;
        w.tensor(p + ".attn.freqs_cis", {rope_n, hd / 2, 2});
    }

    // ---- necks ----
    for (const char* pre : {"neck.det.", "neck.trk."}) {
        const std::string s = pre;
        w.tensor(s + "0.dconv_2x2_0.weight", {E, 512, 2, 2});
        w.tensor(s + "0.dconv_2x2_0.bias", {512});
        w.tensor(s + "0.dconv_2x2_1.weight", {512, D, 2, 2});
        w.tensor(s + "0.dconv_2x2_1.bias", {D});
        w.tensor(s + "0.conv_1x1.weight", {D, D, 1, 1});
        w.tensor(s + "0.conv_1x1.bias", {D});
        w.tensor(s + "0.conv_3x3.weight", {D, D, 3, 3});
        w.tensor(s + "0.conv_3x3.bias", {D});
        w.tensor(s + "1.dconv_2x2.weight", {E, 512, 2, 2});
        w.tensor(s + "1.dconv_2x2.bias", {512});
        w.tensor(s + "1.conv_1x1.weight", {D, 512, 1, 1});
        w.tensor(s + "1.conv_1x1.bias", {D});
        w.tensor(s + "1.conv_3x3.weight", {D, D, 3, 3});
        w.tensor(s + "1.conv_3x3.bias", {D});
        for (int level = 2; level <= 3; ++level) {
            const std::string l = s + std::to_string(level);
            w.tensor(l + ".conv_1x1.weight", {D, E, 1, 1});
            w.tensor(l + ".conv_1x1.bias", {D});
            w.tensor(l + ".conv_3x3.weight", {D, D, 3, 3});
            w.tensor(l + ".conv_3x3.bias", {D});
        }
    }

    // ---- text encoder ----
    w.tensor("text.token_embed.weight", {c.vocab, TW});
    w.tensor("text.pos_embed", {c.ctx_len, TW});
    w.tensor("text.ln_final.weight", {TW});
    w.tensor("text.ln_final.bias", {TW});
    w.tensor("text.resizer.weight", {c.text_out, TW});
    w.tensor("text.resizer.bias", {c.text_out});
    for (int i = 0; i < c.text_layers; ++i) {
        const std::string p = "text.blocks." + std::to_string(i);
        w.tensor(p + ".attn.in_proj.weight", {3 * TW, TW});
        w.tensor(p + ".attn.in_proj.bias", {3 * TW});
        w.tensor(p + ".attn.out_proj.weight", {TW, TW});
        w.tensor(p + ".attn.out_proj.bias", {TW});
        w.tensor(p + ".ln_1.weight", {TW});
        w.tensor(p + ".ln_1.bias", {TW});
        w.tensor(p + ".ln_2.weight", {TW});
        w.tensor(p + ".ln_2.bias", {TW});
        w.tensor(p + ".mlp.fc1.weight", {4 * TW, TW});
        w.tensor(p + ".mlp.fc1.bias", {4 * TW});
        w.tensor(p + ".mlp.fc2.weight", {TW, 4 * TW});
        w.tensor(p + ".mlp.fc2.bias", {TW});
    }

    // ---- fusion encoder ----
    for (int i = 0; i < c.fenc_layers; ++i) {
        const std::string p = "fenc.layers." + std::to_string(i);
        for (const char* a : {"sa", "ca"}) {
            w.tensor(p + "." + a + ".in_proj_weight", {3 * D, D});
            w.tensor(p + "." + a + ".in_proj_bias", {3 * D});
            w.tensor(p + "." + a + ".out_proj.weight", {D, D});
            w.tensor(p + "." + a + ".out_proj.bias", {D});
        }
        for (const char* n : {"norm1", "norm2", "norm3"}) {
            w.tensor(p + "." + n + ".weight", {D});
            w.tensor(p + "." + n + ".bias", {D});
        }
        w.tensor(p + ".linear1.weight", {c.ffn, D});
        w.tensor(p + ".linear1.bias", {c.ffn});
        w.tensor(p + ".linear2.weight", {D, c.ffn});
        w.tensor(p + ".linear2.bias", {D});
    }

    // ---- DETR decoder ----
    w.tensor("ddec.query_embed.weight", {c.queries, D});
    w.tensor("ddec.presence_token.weight", {1, D});
    w.tensor("ddec.reference_points.weight", {c.queries, 4});
    w.tensor("ddec.norm.weight", {D});
    w.tensor("ddec.norm.bias", {D});
    for (int j = 0; j < 3; ++j) {
        const int o = (j == 2) ? 4 : D;
        const std::string head = "ddec.bbox_embed.layers." + std::to_string(j);
        if (c.whole_frame && j == 2) {
            const std::vector<float> weights((size_t)o * D, 0.0f);
            const float bias[4] = {0.0f, 0.0f, 20.0f, 20.0f};   // cx cy w h, as logits
            w.tensor(head + ".weight", {o, D}, sam::FileDType::F32,
                     weights.data(), weights.size() * sizeof(float));
            w.tensor(head + ".bias", {o}, sam::FileDType::F32, bias, sizeof(bias));
        } else {
            w.tensor(head + ".weight", {o, D});
            w.tensor(head + ".bias", {o});
        }
    }
    w.tensor("ddec.ref_point_head.layers.0.weight", {D, 512});
    w.tensor("ddec.ref_point_head.layers.0.bias", {D});
    w.tensor("ddec.ref_point_head.layers.1.weight", {D, D});
    w.tensor("ddec.ref_point_head.layers.1.bias", {D});
    for (const char* ax : {"x", "y"}) {
        const std::string p = std::string("ddec.boxRPB_embed_") + ax;
        w.tensor(p + ".layers.0.weight", {D, 2});
        w.tensor(p + ".layers.0.bias", {D});
        w.tensor(p + ".layers.1.weight", {c.ddec_heads, D});
        w.tensor(p + ".layers.1.bias", {c.ddec_heads});
    }
    for (int j = 0; j < 3; ++j) {
        const int o = (j == 2) ? 1 : D;
        w.tensor("ddec.presence_token_head.layers." + std::to_string(j) + ".weight", {o, D});
        w.tensor("ddec.presence_token_head.layers." + std::to_string(j) + ".bias", {o});
    }
    w.tensor("ddec.presence_token_out_norm.weight", {D});
    w.tensor("ddec.presence_token_out_norm.bias", {D});
    for (int i = 0; i < c.ddec_layers; ++i) {
        const std::string p = "ddec.layers." + std::to_string(i);
        for (const char* a : {"sa", "ca", "ca_text"}) {
            w.tensor(p + "." + a + ".in_proj_weight", {3 * D, D});
            w.tensor(p + "." + a + ".in_proj_bias", {3 * D});
            w.tensor(p + "." + a + ".out_proj.weight", {D, D});
            w.tensor(p + "." + a + ".out_proj.bias", {D});
        }
        for (const char* n : {"norm1", "norm2", "norm3", "norm_ca_text"}) {
            w.tensor(p + "." + n + ".weight", {D});
            w.tensor(p + "." + n + ".bias", {D});
        }
        w.tensor(p + ".linear1.weight", {c.ffn, D});
        w.tensor(p + ".linear1.bias", {c.ffn});
        w.tensor(p + ".linear2.weight", {D, c.ffn});
        w.tensor(p + ".linear2.bias", {D});
    }

    // ---- scoring ----
    w.tensor("scoring.prompt_proj.weight", {D, D});
    w.tensor("scoring.prompt_proj.bias", {D});
    w.tensor("scoring.hs_proj.weight", {D, D});
    w.tensor("scoring.hs_proj.bias", {D});
    w.tensor("scoring.prompt_mlp.layers.0.weight", {c.ffn, D});
    w.tensor("scoring.prompt_mlp.layers.0.bias", {c.ffn});
    w.tensor("scoring.prompt_mlp.layers.1.weight", {D, c.ffn});
    w.tensor("scoring.prompt_mlp.layers.1.bias", {D});
    w.tensor("scoring.prompt_mlp.out_norm.weight", {D});
    w.tensor("scoring.prompt_mlp.out_norm.bias", {D});

    // ---- geometry encoder ----
    w.tensor("geom.points_direct_project.weight", {D, 2});
    w.tensor("geom.points_direct_project.bias", {D});
    w.tensor("geom.boxes_direct_project.weight", {D, 4});
    w.tensor("geom.boxes_direct_project.bias", {D});
    w.tensor("geom.points_pool_project.weight", {D, D});
    w.tensor("geom.points_pool_project.bias", {D});
    w.tensor("geom.boxes_pool_project.weight", {D, D, 7, 7});
    w.tensor("geom.boxes_pool_project.bias", {D});
    w.tensor("geom.points_pos_enc_project.weight", {D, D});
    w.tensor("geom.points_pos_enc_project.bias", {D});
    w.tensor("geom.boxes_pos_enc_project.weight", {D, D + 2});
    w.tensor("geom.boxes_pos_enc_project.bias", {D});
    w.tensor("geom.label_embed.weight", {2, D});
    w.tensor("geom.cls_embed.weight", {1, D});
    w.tensor("geom.final_proj.weight", {D, D});
    w.tensor("geom.final_proj.bias", {D});
    for (const char* n : {"geom.norm", "geom.encode_norm", "geom.img_pre_norm"}) {
        w.tensor(std::string(n) + ".weight", {D});
        w.tensor(std::string(n) + ".bias", {D});
    }
    for (int i = 0; i < c.geom_layers; ++i) {
        const std::string p = "geom.layers." + std::to_string(i);
        for (const char* a : {"sa", "ca"}) {
            w.tensor(p + "." + a + ".in_proj_weight", {3 * D, D});
            w.tensor(p + "." + a + ".in_proj_bias", {3 * D});
            w.tensor(p + "." + a + ".out_proj.weight", {D, D});
            w.tensor(p + "." + a + ".out_proj.bias", {D});
        }
        for (const char* n : {"norm1", "norm2", "norm3"}) {
            w.tensor(p + "." + n + ".weight", {D});
            w.tensor(p + "." + n + ".bias", {D});
        }
        w.tensor(p + ".linear1.weight", {c.ffn, D});
        w.tensor(p + ".linear1.bias", {c.ffn});
        w.tensor(p + ".linear2.weight", {D, c.ffn});
        w.tensor(p + ".linear2.bias", {D});
    }

    // ---- segmentation head ----
    for (int i = 0; i < 3; ++i) {
        w.tensor("seg.pixel_decoder.conv_layers." + std::to_string(i) + ".weight",
                 {D, D, 3, 3});
        w.tensor("seg.pixel_decoder.conv_layers." + std::to_string(i) + ".bias", {D});
        w.tensor("seg.pixel_decoder.norms." + std::to_string(i) + ".weight", {D});
        w.tensor("seg.pixel_decoder.norms." + std::to_string(i) + ".bias", {D});
    }
    for (int j = 0; j < 3; ++j) {
        w.tensor("seg.mask_predictor.mask_embed.layers." + std::to_string(j) + ".weight",
                 {D, D});
        w.tensor("seg.mask_predictor.mask_embed.layers." + std::to_string(j) + ".bias", {D});
    }
    w.tensor("seg.cross_attend_prompt.in_proj_weight", {3 * D, D});
    w.tensor("seg.cross_attend_prompt.in_proj_bias", {3 * D});
    w.tensor("seg.cross_attend_prompt.out_proj.weight", {D, D});
    w.tensor("seg.cross_attend_prompt.out_proj.bias", {D});
    w.tensor("seg.cross_attn_norm.weight", {D});
    w.tensor("seg.cross_attn_norm.bias", {D});
    w.tensor("seg.instance_seg_head.weight", {D, D, 1, 1});
    w.tensor("seg.instance_seg_head.bias", {D});
    w.tensor("seg.semantic_seg_head.weight", {1, D, 1, 1});
    w.tensor("seg.semantic_seg_head.bias", {1});

}

// Hiera trunk + FpnNeck. The per-block dims and window sizes follow the same
// rules Hparams.h derives them by, so a mismatch between the two shows up here
// as a missing weight rather than in a 400 MB checkpoint.
void emit_sam2_tensors(ModelWriter& w, const Config& c) {
    const int D = c.neck;
    w.tensor("hiera.patch_embed.weight", {c.hiera_embed, 3, 7, 7});
    w.tensor("hiera.patch_embed.bias", {c.hiera_embed});
    w.tensor("hiera.pos_embed", {1, c.hiera_embed, c.hiera_bkg, c.hiera_bkg});
    w.tensor("hiera.pos_embed_window",
             {1, c.hiera_embed, c.hiera_window[0], c.hiera_window[0]});

    int stage_end[4] = {0, 0, 0, 0};
    for (int s = 0, acc = 0; s < 4; ++s) {
        acc += c.hiera_stages[s];
        stage_end[s] = acc - 1;
    }
    int dim = c.hiera_embed;
    for (int i = 0; i < c.hiera_depth(); ++i) {
        int dim_out = dim;
        bool is_end = false;
        for (int s = 0; s < 4; ++s) is_end |= (stage_end[s] == i - 1);
        if (i > 0 && is_end) dim_out = dim * 2;
        const std::string p = "hiera.blocks." + std::to_string(i);
        w.tensor(p + ".norm1.weight", {dim});
        w.tensor(p + ".norm1.bias", {dim});
        if (dim != dim_out) {
            w.tensor(p + ".proj.weight", {dim_out, dim});
            w.tensor(p + ".proj.bias", {dim_out});
        }
        w.tensor(p + ".attn.qkv.weight", {3 * dim_out, dim});
        w.tensor(p + ".attn.qkv.bias", {3 * dim_out});
        w.tensor(p + ".attn.proj.weight", {dim_out, dim_out});
        w.tensor(p + ".attn.proj.bias", {dim_out});
        w.tensor(p + ".norm2.weight", {dim_out});
        w.tensor(p + ".norm2.bias", {dim_out});
        w.tensor(p + ".mlp.fc1.weight", {4 * dim_out, dim_out});
        w.tensor(p + ".mlp.fc1.bias", {4 * dim_out});
        w.tensor(p + ".mlp.fc2.weight", {dim_out, 4 * dim_out});
        w.tensor(p + ".mlp.fc2.bias", {dim_out});
        dim = dim_out;
    }

    // convs[] runs coarsest-first, so conv i takes stage (3 - i).
    for (int i = 0; i < 4; ++i) {
        const int cin = c.hiera_embed << (3 - i);
        w.tensor("fpn.convs." + std::to_string(i) + ".weight", {D, cin, 1, 1});
        w.tensor("fpn.convs." + std::to_string(i) + ".bias", {D});
    }
}

// The tracker head: prompt encoder, mask decoder, memory encoder and memory
// attention. SAM 3 inherited these from SAM 2 verbatim, names included.
void emit_tracker_tensors(ModelWriter& w, const Config& c) {
    const int D = c.neck, MD = c.mem_dim;
    const int G = c.grid();
    (void)G;
    // ---- SAM prompt encoder ----
    w.tensor("sam_pe.pe_gaussian", {D / 2, 2});
    for (int i = 0; i < 4; ++i)
        w.tensor("sam_pe.point_embeddings." + std::to_string(i) + ".weight", {1, D});
    w.tensor("sam_pe.not_a_point_embed.weight", {1, D});
    w.tensor("sam_pe.no_mask_embed.weight", {1, D});
    w.tensor("sam_pe.mask_ds.0.weight", {4, 1, 2, 2});
    w.tensor("sam_pe.mask_ds.0.bias", {4});
    w.tensor("sam_pe.mask_ds.1.weight", {4});
    w.tensor("sam_pe.mask_ds.1.bias", {4});
    w.tensor("sam_pe.mask_ds.3.weight", {16, 4, 2, 2});
    w.tensor("sam_pe.mask_ds.3.bias", {16});
    w.tensor("sam_pe.mask_ds.4.weight", {16});
    w.tensor("sam_pe.mask_ds.4.bias", {16});
    w.tensor("sam_pe.mask_ds.6.weight", {D, 16, 1, 1});
    w.tensor("sam_pe.mask_ds.6.bias", {D});

    // ---- SAM mask decoder ----
    const int NM = c.multimask + 1;
    w.tensor("sam_dec.iou_token.weight", {1, D});
    w.tensor("sam_dec.mask_tokens.weight", {NM, D});
    w.tensor("sam_dec.obj_score_token.weight", {1, D});
    auto attn_block = [&](const std::string& p, int internal) {
        for (const char* n : {"q_proj", "k_proj", "v_proj"}) {
            w.tensor(p + "." + n + ".weight", {internal, D});
            w.tensor(p + "." + n + ".bias", {internal});
        }
        w.tensor(p + ".out_proj.weight", {D, internal});
        w.tensor(p + ".out_proj.bias", {D});
    };
    for (int i = 0; i < c.sam_depth; ++i) {
        const std::string p = "sam_dec.twoway." + std::to_string(i);
        attn_block(p + ".sa", D);
        attn_block(p + ".cross_attn_token_to_image", D / 2);
        attn_block(p + ".cross_attn_image_to_token", D / 2);
        for (const char* n : {"norm1", "norm2", "norm3", "norm4"}) {
            w.tensor(p + "." + n + ".weight", {D});
            w.tensor(p + "." + n + ".bias", {D});
        }
        w.tensor(p + ".mlp.lin1.weight", {c.ffn, D});
        w.tensor(p + ".mlp.lin1.bias", {c.ffn});
        w.tensor(p + ".mlp.lin2.weight", {D, c.ffn});
        w.tensor(p + ".mlp.lin2.bias", {D});
    }
    attn_block("sam_dec.final_attn", D / 2);
    w.tensor("sam_dec.final_norm.weight", {D});
    w.tensor("sam_dec.final_norm.bias", {D});
    w.tensor("sam_dec.upscale.0.weight", {D, 64, 2, 2});
    w.tensor("sam_dec.upscale.0.bias", {64});
    w.tensor("sam_dec.upscale.1.weight", {64});
    w.tensor("sam_dec.upscale.1.bias", {64});
    w.tensor("sam_dec.upscale.3.weight", {64, 32, 2, 2});
    w.tensor("sam_dec.upscale.3.bias", {32});
    w.tensor("sam_dec.conv_s0.weight", {32, D, 1, 1});
    w.tensor("sam_dec.conv_s0.bias", {32});
    w.tensor("sam_dec.conv_s1.weight", {64, D, 1, 1});
    w.tensor("sam_dec.conv_s1.bias", {64});
    for (int mtok = 0; mtok < NM; ++mtok)
        for (int j = 0; j < 3; ++j) {
            const int o = (j == 2) ? 32 : D;
            const std::string p =
                "sam_dec.hyper." + std::to_string(mtok) + ".layers." + std::to_string(j);
            w.tensor(p + ".weight", {o, D});
            w.tensor(p + ".bias", {o});
        }
    for (int j = 0; j < 3; ++j) {
        const int o = (j == 2) ? NM : D;
        w.tensor("sam_dec.iou_prediction_head.layers." + std::to_string(j) + ".weight",
                 {o, D});
        w.tensor("sam_dec.iou_prediction_head.layers." + std::to_string(j) + ".bias", {o});
    }
    for (int j = 0; j < 3; ++j) {
        const int o = (j == 2) ? 1 : D;
        const std::string head = "sam_dec.pred_obj_score_head.layers." + std::to_string(j);
        if (c.occluded && j == 2) {
            const std::vector<float> weights((size_t)D, 0.0f);
            const float bias = -1.0f;
            w.tensor(head + ".weight", {o, D}, sam::FileDType::F32,
                     weights.data(), weights.size() * sizeof(float));
            w.tensor(head + ".bias", {o}, sam::FileDType::F32, &bias, sizeof(bias));
        } else {
            w.tensor(head + ".weight", {o, D});
            w.tensor(head + ".bias", {o});
        }
    }

    // ---- memory encoder ----
    const int ds_conv[4] = {0, 3, 6, 9};
    const int ds_norm[4] = {1, 4, 7, 10};
    const int ds_ch[5] = {1, 4, 16, 64, 0};
    for (int s = 0; s < 4; ++s) {
        const int in_ch = ds_ch[s];
        const int out_ch = (s == 3) ? D : ds_ch[s + 1];
        w.tensor("mem_enc.ds." + std::to_string(ds_conv[s]) + ".weight",
                 {out_ch, in_ch, 3, 3});
        w.tensor("mem_enc.ds." + std::to_string(ds_conv[s]) + ".bias", {out_ch});
        w.tensor("mem_enc.ds." + std::to_string(ds_norm[s]) + ".weight", {out_ch});
        w.tensor("mem_enc.ds." + std::to_string(ds_norm[s]) + ".bias", {out_ch});
    }
    w.tensor("mem_enc.ds.12.weight", {D, D, 1, 1});
    w.tensor("mem_enc.ds.12.bias", {D});
    w.tensor("mem_enc.pix_feat_proj.weight", {D, D, 1, 1});
    w.tensor("mem_enc.pix_feat_proj.bias", {D});
    for (int i = 0; i < 2; ++i) {
        const std::string p = "mem_enc.fuser." + std::to_string(i);
        w.tensor(p + ".dwconv.weight", {D, 1, 7, 7});
        w.tensor(p + ".dwconv.bias", {D});
        w.tensor(p + ".norm.weight", {D});
        w.tensor(p + ".norm.bias", {D});
        w.tensor(p + ".pwconv1.weight", {4 * D, D});
        w.tensor(p + ".pwconv1.bias", {4 * D});
        w.tensor(p + ".pwconv2.weight", {D, 4 * D});
        w.tensor(p + ".pwconv2.bias", {D});
        w.tensor(p + ".gamma", {D});
    }
    w.tensor("mem_enc.out_proj.weight", {MD, D, 1, 1});
    w.tensor("mem_enc.out_proj.bias", {MD});
    w.tensor("mem_enc.tpos_enc", {c.maskmem, 1, 1, MD});

    // ---- memory attention ----
    w.tensor("mem_attn.norm.weight", {D});
    w.tensor("mem_attn.norm.bias", {D});
    for (int i = 0; i < c.mem_layers; ++i) {
        const std::string p = "mem_attn.layers." + std::to_string(i);
        for (const char* n : {"q_proj", "k_proj", "v_proj", "out_proj"}) {
            w.tensor(p + ".sa." + n + ".weight", {D, D});
            w.tensor(p + ".sa." + n + ".bias", {D});
        }
        w.tensor(p + ".ca.q_proj.weight", {D, D});
        w.tensor(p + ".ca.q_proj.bias", {D});
        w.tensor(p + ".ca.k_proj.weight", {D, MD});
        w.tensor(p + ".ca.k_proj.bias", {D});
        w.tensor(p + ".ca.v_proj.weight", {D, MD});
        w.tensor(p + ".ca.v_proj.bias", {D});
        w.tensor(p + ".ca.out_proj.weight", {D, D});
        w.tensor(p + ".ca.out_proj.bias", {D});
        for (const char* n : {"norm1", "norm2", "norm3"}) {
            w.tensor(p + "." + n + ".weight", {D});
            w.tensor(p + "." + n + ".bias", {D});
        }
        w.tensor(p + ".linear1.weight", {c.ffn, D});
        w.tensor(p + ".linear1.bias", {c.ffn});
        w.tensor(p + ".linear2.weight", {D, c.ffn});
        w.tensor(p + ".linear2.bias", {D});
    }

    // ---- object pointers and top-level tensors ----
    for (int j = 0; j < 3; ++j) {
        w.tensor("obj_ptr_proj.layers." + std::to_string(j) + ".weight", {D, D});
        w.tensor("obj_ptr_proj.layers." + std::to_string(j) + ".bias", {D});
    }
    w.tensor("no_obj_ptr", {1, D});
    w.tensor("obj_ptr_tpos_proj.weight", {MD, D});
    w.tensor("obj_ptr_tpos_proj.bias", {MD});
    w.tensor("no_mem_embed", {1, 1, D});
    w.tensor("no_mem_pos_enc", {1, 1, D});
    w.tensor("no_obj_embed_spatial", {1, MD});
    w.tensor("trk_mask_ds.weight", {1, 1, 4, 4});
    w.tensor("trk_mask_ds.bias", {1});
}

void emit_tensors(ModelWriter& w, const Config& c) {
    if (c.sam2) emit_sam2_tensors(w, c);
    else        emit_sam3_tensors(w, c);
    emit_tracker_tensors(w, c);
}

// Counts without writing, by running the emitter against a writer whose output
// stream is /dev/null-equivalent.
int count_tensors(const Config& c) {
    ModelWriter counter("", c);   // failed open: writes go nowhere
    emit_tensors(counter, c);
    return counter.count;
}

bool write_model(const std::string& path, const Config& c) {
    ModelWriter w(path, c);
    if (!w.ok()) return false;
    if (c.sam2) w.writeHeaderSam2(count_tensors(c));
    else        w.writeHeader(count_tensors(c));
    emit_tensors(w, c);
    if (!c.sam2) w.writeTokenizer();   // SAM 2 has no text tower
    return true;
}

void test_checkpoint_weight_conversion() {
    constexpr int kRows = 16387;
    constexpr int kCols = 32;
    constexpr int kFormats = 5;
    constexpr float values[] = {-2.0f, -0.5f, 1.0f, 3.5f};
    constexpr uint16_t halves[] = {0xc000, 0xb800, 0x3c00, 0x4300};
    constexpr uint8_t q4[] = {4, 7, 10, 15};
    constexpr uint8_t q8[] = {252, 255, 2, 7};

    std::vector<float> f32;
    std::vector<uint16_t> f16;
    std::vector<uint8_t> q4_0, q4_1, q8_0;
    for (int row = 0; row < kRows + kFormats - 1; ++row) {
        const int lo = (row + row / 4) % 4;
        const int hi = (lo + 1) % 4;
        const uint8_t packed = q4[lo] | (q4[hi] << 4);
        q4_0.insert(q4_0.end(), {0x00, 0x38});             // scale 0.5
        q4_1.insert(q4_1.end(), {0x00, 0x38, 0x00, 0xc4}); // scale 0.5, minimum -4
        q8_0.insert(q8_0.end(), {0x00, 0x38});
        q4_0.insert(q4_0.end(), 16, packed);
        q4_1.insert(q4_1.end(), 16, packed);
        for (int i : {lo, hi}) {
            q8_0.insert(q8_0.end(), 16, q8[i]);
            f32.insert(f32.end(), 16, values[i]);
            f16.insert(f16.end(), 16, halves[i]);
        }
    }

    using sam::FileDType;
    const struct {
        const char* name;
        FileDType dtype;
        const void* data;
        size_t row_bytes;
    } formats[kFormats] = {
        {"f32", FileDType::F32, f32.data(), kCols * sizeof(float)},
        {"f16", FileDType::F16, f16.data(), kCols * sizeof(uint16_t)},
        {"q4_0", FileDType::Q4_0, q4_0.data(), 18},
        {"q4_1", FileDType::Q4_1, q4_1.data(), 20},
        {"q8_0", FileDType::Q8_0, q8_0.data(), 34},
    };
    const struct {
        const char* suffix;
        nn::DType dtype;
        const void* expected;
    } layouts[] = {
        {".freqs_cis", nn::DType::F32, f32.data()},
        {".weight", nn::DType::F16, f16.data()},
    };
    const std::string path = "synthetic_sam3_weight_conversion.ggml";
    {
        ModelWriter w(path, Config{});
        w.writeHeader((int)(std::size(formats) * std::size(layouts)));
        for (const auto& layout : layouts) {
            for (size_t i = 0; i < std::size(formats); ++i) {
                const auto& format = formats[i];
                // Adjacent tensors use different rows to expose stale scratch data.
                const auto* data = static_cast<const uint8_t*>(format.data) + i * format.row_bytes;
                w.tensor(std::string(format.name) + layout.suffix, {kRows, kCols},
                         format.dtype, data, kRows * format.row_bytes);
            }
        }
        w.writeTokenizer();
        check(w.ok(), "write checkpoint with mixed weight formats");
    }

    const unsigned saved_cap = nn::configured_parallel_threads();
    try {
        for (unsigned cap : {1u, 0u}) {
            nn::set_parallel_threads(cap);
            nn::vk::VramPool::get().releaseSlot(nn::vk::PoolSlot::Weights);
            sam::WeightStore weights;
            weights.load(path);
            for (const auto& layout : layouts) {
                const size_t row_bytes = kCols * nn::dtype_size(layout.dtype);
                std::vector<uint8_t> bytes(kRows * row_bytes);
                for (size_t i = 0; i < std::size(formats); ++i) {
                    const auto& format = formats[i];
                    const auto tensor = weights.get(std::string(format.name) + layout.suffix);
                    const bool layout_ok = tensor.valid() && tensor.dtype == layout.dtype &&
                                           tensor.ndim == 2 && tensor.rows() == kRows &&
                                           tensor.cols() == kCols;
                    if (layout_ok)
                        nn::vk::Stream::get().download(bytes.data(), tensor.ptr, bytes.size());
                    const auto* expected = static_cast<const uint8_t*>(layout.expected) + i * row_bytes;
                    const std::string label = std::string(format.name) + " -> " +
                        nn::dtype_name(layout.dtype) + " weight bits (thread cap " +
                        (cap ? "1" : "auto") + ")";
                    check(layout_ok && std::memcmp(bytes.data(), expected, bytes.size()) == 0,
                          label.c_str());
                }
            }
        }
    } catch (const std::exception& e) {
        std::printf("       %s\n", e.what());
        check(false, "load and read back mixed weight formats");
    }
    nn::set_parallel_threads(saved_cap);
    nn::vk::VramPool::get().releaseSlot(nn::vk::PoolSlot::Weights);
    std::remove(path.c_str());
}

// ---------------------------------------------------------------------------

nn::Image make_image(int w, int h) {
    nn::Image img;
    img.width = w;
    img.height = h;
    img.channels = 3;
    img.data.resize((size_t)w * h * 3);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const size_t o = ((size_t)y * w + x) * 3;
            img.data[o + 0] = (uint8_t)((x * 5 + y * 3) & 0xFF);
            img.data[o + 1] = (uint8_t)((x * 2 + y * 7) & 0xFF);
            img.data[o + 2] = (uint8_t)((x + y) & 0xFF);
        }
    return img;
}

bool finite_result(const sam::Result& r) {
    for (const auto& d : r.detections) {
        if (!std::isfinite(d.score) || !std::isfinite(d.iou_score) ||
            !std::isfinite(d.box.x0) || !std::isfinite(d.box.y0) ||
            !std::isfinite(d.box.x1) || !std::isfinite(d.box.y1))
            return false;
        if (d.mask.data.size() != (size_t)d.mask.width * d.mask.height) return false;
        for (float value : d.sam_token)
            if (!std::isfinite(value)) return false;
    }
    return true;
}

bool load_with_weight_chunks(sam::Session& session, const sam::ModelParams& params) {
    namespace vk = nn::vk;
    auto& pool = vk::VramPool::get();
    auto& stream = vk::Stream::get();
    std::array<vk::DevicePtr, 8> chunks;
    constexpr uint32_t sentinel = 0x35553a00u;

    // The checkpoint fills chunk 0. Seed chunks 1..8 with room for repacks
    // 1..8 (up to 6.2 MiB for the HWC box projection at sub 8).
    for (uint32_t i = 0; i < chunks.size(); ++i) {
        const uint64_t capacity = (i == chunks.size() - 1 ? 8ull : 2ull) << 20;
        chunks[i] = pool.acquire(vk::PoolSlot::Weights, i + 1, capacity);
        stream.fill(chunks[i], sentinel, sizeof(sentinel));
    }
    if (!session.loadModel(params)) return false;

    for (uint32_t i = 0; i < chunks.size(); ++i) {
        const bool same_ptr = pool.lookup(vk::PoolSlot::Weights, i + 1) == chunks[i];
        uint32_t actual = 0;
        if (same_ptr) stream.download(&actual, chunks[i], sizeof(actual));
        const std::string label = "repacking preserves weight chunk " + std::to_string(i + 1);
        check(same_ptr && actual == sentinel, label.c_str());
    }
    return true;
}

bool same_mask(const sam::Mask& a, const sam::Mask& b) {
    return a.width > 0 && a.height > 0 && a.width == b.width && a.height == b.height &&
           a.data.size() == (size_t)a.width * a.height && a.data == b.data &&
           std::isfinite(a.iou_score) && a.iou_score == b.iou_score;
}

void test_fp16_activations(sam::Session& session, const nn::Image& img) {
    nn::set_fp16_activations_enabled(true);
    if (!nn::fp16_activations_enabled()) {
        std::printf("  --   SAM 3 FP16 activation tier unavailable or disabled\n");
        return;
    }
    std::vector<sam::ConceptPrompt> prompts(2);
    prompts[0].text = "a cat";
    prompts[1].text = "sky";
    prompts[1].pos_exemplars.push_back({20, 20, 90, 80});
    for (auto& p : prompts) {
        p.score_threshold = 0.0f;
        p.nms_threshold = 1.0f;
    }

    auto run = [&](bool fp16) {
        nn::set_fp16_activations_enabled(fp16);
        check(nn::fp16_activations_enabled() == fp16, "SAM 3 activation switch");
        const bool encoded = session.encodeImage(img);
        check(encoded, fp16 ? "FP16 encodeImage" : "FP32 encodeImage");
        auto results = encoded ? session.segmentConcepts(prompts) : std::vector<sam::Result>{};
        check(session.lastError().empty() && results.size() == prompts.size() &&
                  std::all_of(results.begin(), results.end(), [](const auto& r) {
                      return !r.detections.empty() && finite_result(r);
                  }), fp16 ? "FP16 segmentConcepts" : "FP32 segmentConcepts");
        return results;
    };
    const auto fp16 = run(true);
    const auto fp32 = run(false);
    nn::set_fp16_activations_enabled(true);
    if (fp16.size() != prompts.size() || fp32.size() != prompts.size()) return;

    const auto matches = [](const sam::Detection& a, const sam::Detection& b) {
        if (std::abs(a.score - b.score) > 0.005f ||
            std::abs(a.box.x0 - b.box.x0) > 0.3f || std::abs(a.box.y0 - b.box.y0) > 0.3f ||
            std::abs(a.box.x1 - b.box.x1) > 0.3f || std::abs(a.box.y1 - b.box.y1) > 0.3f ||
            a.mask.width != b.mask.width || a.mask.height != b.mask.height ||
            a.mask.data.size() != b.mask.data.size()) return false;
        const auto differing = std::inner_product(
            a.mask.data.begin(), a.mask.data.end(), b.mask.data.begin(), size_t{0},
            std::plus<>{}, std::not_equal_to<>{});
        return differing <= a.mask.data.size() / 100;
    };
    for (size_t i = 0; i < prompts.size(); ++i) {
        auto remaining = fp32[i].detections;
        bool agree = !remaining.empty() && remaining.size() == fp16[i].detections.size();
        for (const auto& detection : fp16[i].detections) {
            auto match = std::find_if(remaining.begin(), remaining.end(),
                                      [&](const auto& ref) { return matches(detection, ref); });
            if (match == remaining.end()) {
                agree = false;
                break;
            }
            remaining.erase(match);
        }
        check(agree, "FP16 and FP32 concept detections agree");
    }
}

void test_phrase_decoder(const std::string& path) {
    sam::SamModel model;
    model.load(path);
    const int64_t d = model.hp().neck_dim;
    const int64_t n = (int64_t)model.grid() * model.grid();
    constexpr int B = 2, T = 5;
    nn::vk::Arena arena("phrase_decoder_test");
    arena.reserve(4 << 20);
    const auto pos = model.neckPe().view(n, d);
    const auto image = nn::arena_tensor(arena, nn::DType::F32, B * n, d);
    const auto prompt = nn::arena_tensor(arena, nn::DType::F32, B * T, d);
    const auto bias = nn::arena_tensor(arena, nn::DType::F32, B * T);
    const auto valid = nn::arena_tensor(arena, nn::DType::F32, B * T);
    std::vector<float> host(image.numel());
    for (size_t i = 0; i < host.size(); ++i) host[i] = std::sin(i * 0.037f);
    nn::tensor_from_host(image, host.data(), image.numel());
    nn::tensor_from_host(prompt, host.data(), prompt.numel());
    const float biases[B * T] = {0, 0, -1e9f, -1e9f, -1e9f, 0, -1e9f, 0, 0, 0};
    const float weights[B * T] = {0.5f, 0.5f, 0, 0, 0, 0.25f, 0, 0.25f, 0.25f, 0.25f};
    nn::tensor_from_host(bias, biases, B * T);
    nn::tensor_from_host(valid, weights, B * T);

    sam::model::DetrOutputs batch;
    sam::model::detr_decoder(model, arena, image, pos, prompt, T, bias, valid, batch, B);
    std::array<float, B> presence;
    nn::tensor_to_host(batch.presence, presence.data(), B);
    bool matches = true;
    for (int b = 0; b < B; ++b) {
        nn::vk::ArenaScope scope(arena);
        const int length = b == 0 ? 2 : T;
        sam::model::DetrOutputs single;
        sam::model::detr_decoder(model, arena, image.slice0(b * n, n), pos,
                                 prompt.slice0(b * T, length), length,
                                 bias.slice0(b * T, length), valid.slice0(b * T, length), single);
        float logit = 0.0f;
        nn::tensor_to_host(single.presence, &logit, 1);
        matches &= std::abs(presence[b] - logit) <= 2e-5f;
    }
    check(matches, "phrase batch preserves each decoder presence logit");
}

void test_box_rpb() {
    std::printf("\nBox relative-position bias\n");
    Config cfg;
    cfg.img_size = 1008;
    cfg.neck = cfg.sam_dim = 64;
    cfg.ddec_heads = 4;
    const std::string path = "synthetic_sam3_rpb.ggml";
    if (!write_model(path, cfg)) {
        check(false, "write box relative-position bias model");
        return;
    }

    NN_ENSURE_EMBEDDED_MODULES(sam);
    sam::SamModel model;
    model.load(path);
    std::remove(path.c_str());
    const int grid = model.grid();
    const int heads = model.hp().ddec_heads;
    const int hidden = model.hp().neck_dim;
    constexpr int batch = 2, queries = 3, rows = batch * queries;
    const float boxes[rows][4] = {{0.375f, 0.625f, 0.25f, 0.5f},
                                  {0.9f, 0.042f, 0.71f, 0.095f},
                                  {0.0f, 1.0f, 0.0f, 1.0f},
                                  {0.625f, 0.375f, 0.5f, 0.25f},
                                  {0.042f, 0.9f, 0.095f, 0.71f},
                                  {1.0f, 0.0f, 1.0f, 0.0f}};
    const int keys = grid * grid;
    const int count = batch * heads * (queries + 1) * keys;

    nn::vk::Arena arena("box_rpb_test");
    arena.reserve(1 << 20);
    const auto src = nn::arena_tensor(arena, nn::DType::F32, rows, 4);
    const auto out = nn::arena_tensor(arena, nn::DType::F32, count);
    nn::tensor_from_host(src, &boxes[0][0], rows * 4);
    nn::fill(out, 1.0f);
    sam::model::build_box_rpb(model, src, out, batch);
    std::vector<float> actual(count);
    nn::tensor_to_host(out, actual.data(), count);

    const auto compress = [](double d) {
        return std::copysign(std::log1p(8 * std::abs(d)) / std::log(8.0), d);
    };
    std::vector<double> axis_bias[2];
    for (int axis = 0; axis < 2; ++axis) {
        const auto read = [&](int layer, const char* name) {
            const auto t = model.w().getf("ddec.boxRPB_embed_%c.layers.%d.%s",
                                          "xy"[axis], layer, name);
            std::vector<float> data(t.numel());
            nn::tensor_to_host(t, data.data(), t.numel());
            return data;
        };
        const auto w0 = read(0, "weight"), b0 = read(0, "bias");
        const auto w1 = read(1, "weight"), b1 = read(1, "bias");
        auto& bias = axis_bias[axis];
        bias.resize(rows * grid * heads);
        std::vector<double> activation(hidden);
        for (int q = 0; q < rows; ++q) {
            for (int s = 0; s < grid; ++s) {
                const double offset = (double)s / grid - boxes[q][axis];
                const double radius = boxes[q][axis + 2] * 0.5;
                const double low = compress(offset + radius);
                const double high = compress(offset - radius);
                for (int k = 0; k < hidden; ++k)
                    activation[k] = std::max(0.0, w0[k * 2] * low + w0[k * 2 + 1] * high + b0[k]);
                for (int h = 0; h < heads; ++h) {
                    double value = b1[h];
                    for (int k = 0; k < hidden; ++k) value += w1[h * hidden + k] * activation[k];
                    bias[(q * grid + s) * heads + h] = value;
                }
            }
        }
    }

    bool presence_zero = true;
    bool matches = true;
    for (int b = 0; b < batch; ++b) {
        for (int h = 0; h < heads; ++h) {
            const float* head = actual.data() + (b * heads + h) * (queries + 1) * keys;
            presence_zero &= std::all_of(head, head + keys, [](float v) { return v == 0.0f; });
            for (int q = 0; q < queries; ++q) {
                const int row = b * queries + q;
                for (int y = 0; y < grid; ++y) {
                    for (int x = 0; x < grid; ++x) {
                        const double expected = axis_bias[0][(row * grid + x) * heads + h] +
                                                axis_bias[1][(row * grid + y) * heads + h];
                        const float value = head[(q + 1) * keys + y * grid + x];
                        matches &= std::abs(value - expected) <= 1e-6;
                    }
                }
            }
        }
    }
    check(presence_zero, "box relative-position bias is zero for the presence token");
    check(matches, "batched box relative-position bias matches the CPU formula");
}

}  // namespace

int main(int argc, char** argv) {
    nn::set_log_level(2);
    if (argc == 2 && std::strcmp(argv[1], "--box-rpb") == 0) {
        test_box_rpb();
        nn::shutdown();
        return g_failures == 0 ? 0 : 1;
    }
    std::printf("Checkpoint weight conversion\n");
    test_checkpoint_weight_conversion();

    Config cfg;
    cfg.fenc_layers = cfg.ddec_layers = 2;
    const std::string path = "synthetic_sam3.ggml";

    std::printf("Synthetic checkpoint\n");
    check(write_model(path, cfg), "write synthetic model file");

    sam::Session session;
    sam::ModelParams mp;
    mp.model_path = path;
    if (!load_with_weight_chunks(session, mp)) {
        std::printf("  FAIL load: %s\n", session.lastError().c_str());
        return 1;
    }
    check(true, "load model");
    check(session.supportsTextPrompts(), "text prompts reported as supported");

    std::printf("\nSingle image\n");
    nn::Image img = make_image(160, 120);
    test_fp16_activations(session, img);
    check(session.encodeImage(img), "encode image");
    if (!session.imageEncoded()) {
        std::printf("  encode failed: %s\n", session.lastError().c_str());
        return 1;
    }

    {
        sam::ConceptPrompt cp;
        cp.text = "a cat";
        cp.score_threshold = 0.0f;   // random weights: take whatever comes out
        cp.max_detections = 4;
        sam::Result r = session.segmentConcept(cp);
        check(session.lastError().empty(), "segmentConcept ran without error");
        check(finite_result(r), "segmentConcept results are finite and well-formed");
        std::printf("       %zu detections\n", r.detections.size());
    }
    {
        // Exercise the exemplar path too: it is the only user of ROI-Align and
        // of the box pooling projection.
        sam::ConceptPrompt cp;
        cp.text = "a cat";
        cp.pos_exemplars.push_back({20.0f, 20.0f, 90.0f, 80.0f});
        cp.neg_exemplars.push_back({100.0f, 10.0f, 150.0f, 60.0f});
        cp.score_threshold = 0.0f;
        cp.max_detections = 2;
        sam::Result r = session.segmentConcept(cp);
        check(session.lastError().empty(), "segmentConcept with exemplar boxes");
        check(finite_result(r), "exemplar results are finite");
    }
    {
        const auto matches_sequential = [&session](const std::vector<sam::ConceptPrompt>& prompts) {
            const auto close = [](float a, float b, float tol) {
                return std::abs(a - b) <= tol;
            };
            const auto batched = session.segmentConcepts(prompts);
            if (batched.size() != prompts.size() || !session.lastError().empty()) return false;
            for (size_t i = 0; i < prompts.size(); ++i) {
                const auto single = session.segmentConcept(prompts[i]);
                const auto& batch = batched[i];
                if (!session.lastError().empty() ||
                    single.detections.size() != batch.detections.size() ||
                    (prompts[i].score_threshold == 0.0f && single.detections.empty()))
                    return false;
                for (size_t j = 0; j < single.detections.size(); ++j) {
                    const auto& a = single.detections[j];
                    const auto& b = batch.detections[j];
                    if (!close(a.score, b.score, 2e-4f) ||
                        !close(a.iou_score, b.iou_score, 2e-4f) ||
                        !close(a.box.x0, b.box.x0, 0.02f) || !close(a.box.y0, b.box.y0, 0.02f) ||
                        !close(a.box.x1, b.box.x1, 0.02f) || !close(a.box.y1, b.box.y1, 0.02f) ||
                        a.instance_id != b.instance_id ||
                        a.mask.data.size() != b.mask.data.size() ||
                        a.mask.width != b.mask.width || a.mask.height != b.mask.height ||
                        a.mask.instance_id != b.mask.instance_id ||
                        !close(a.mask.iou_score, b.mask.iou_score, 2e-4f)) return false;
                    const auto mismatches = std::inner_product(
                        a.mask.data.begin(), a.mask.data.end(), b.mask.data.begin(), size_t{0},
                        std::plus<>{}, std::not_equal_to<>{});
                    if (mismatches > a.mask.data.size() / 1000) return false;
                }
            }
            return true;
        };
        std::vector<sam::ConceptPrompt> prompts(11);
        for (size_t i = 0; i < prompts.size(); ++i) {
            prompts[i].text = i % 2 ? "a cat" : "sky";
            prompts[i].score_threshold = i == 3 ? 1.0f : 0.0f;
            prompts[i].nms_threshold = 0.1f;
            prompts[i].max_detections = 3;
        }
        check(matches_sequential(prompts),
              "text-only phrase batches across chunks match sequential concept segmentation");
        prompts[0].pos_exemplars.push_back({20, 20, 90, 80});
        prompts[2].neg_exemplars.push_back({100, 10, 150, 60});
        prompts[2].pos_exemplars.push_back({20, 20, 90, 80});
        check(matches_sequential(prompts),
              "bounded mixed phrase batches match sequential concept segmentation");
        check(session.segmentConcepts({}).empty() && session.lastError().empty(),
              "empty phrase batch");
    }
    {
        check(session.vramReport().find("neck.trk") == std::string::npos,
              "Concept Segmentation leaves Tracker Neck VRAM unallocated");
        sam::VisualPrompt vp;
        vp.pos_points.push_back({80.0f, 60.0f});
        vp.neg_points.push_back({10.0f, 10.0f});
        const sam::Result first = session.segmentVisual(vp);
        const bool first_ok = session.lastError().empty() && first.detections.size() == 1 &&
                              finite_result(first);
        check(first_ok && session.vramReport().find("neck.trk") != std::string::npos,
              "Visual Segmentation materializes the Tracker Neck and returns one mask");

        sam::Tracker tracker(session, {});
        sam::Mask seed;
        check(tracker.addInstance(vp, &seed) > 0 && session.lastError().empty() && first_ok &&
                  same_mask(seed, first.detections.front().mask),
              "Tracker seed matches Visual Segmentation on the same encoded frame");

        nn::Image next = img;
        for (uint8_t& value : next.data) value = 255 - value;
        check(session.encodeImage(next), "encode a different frame at the same dimensions");
        sam::ConceptPrompt cp;
        cp.text = "a cat";
        cp.score_threshold = 0.0f;
        const sam::Result concepts = session.segmentConcept(cp);
        check(session.lastError().empty() && !concepts.detections.empty() &&
                  finite_result(concepts),
              "Concept Segmentation returns valid detections on the second frame");

        sam::Mask next_seed;
        const int next_id = tracker.addInstance(vp, &next_seed);
        const sam::Result second = session.segmentVisual(vp);
        const bool second_ok = session.lastError().empty() && second.detections.size() == 1 &&
                               finite_result(second);
        check(next_id > 0 && second_ok && same_mask(next_seed, second.detections.front().mask),
              "Tracker can materialize the Tracker Neck before Visual Segmentation");
        check(first_ok && second_ok &&
                  !first.detections.front().sam_token.empty() &&
                  !second.detections.front().sam_token.empty() &&
                  first.detections.front().sam_token != second.detections.front().sam_token,
              "The second frame produces a fresh decoder token at the same prompt coordinates");
    }
    {
        check(session.encodeImage(img), "re-encode source image for mask-grid check");
        sam::VisualPrompt vp;
        vp.box = {30.0f, 20.0f, 130.0f, 100.0f};
        vp.use_box = true;
        vp.multimask = true;
        sam::Result r = session.segmentVisual(vp);
        check(r.detections.size() == 3, "segmentVisual (box, multimask) returns 3 masks");
    }
    {
        check(session.encodeImage(img), "re-encode source image for mask-grid check");
        sam::VisualPrompt vp;
        vp.box = {30.0f, 20.0f, 130.0f, 100.0f};
        vp.use_box = true;
        vp.pos_points.push_back({80.0f, 60.0f});
        const sam::Result source = session.segmentVisual(vp);
        const bool encoded = session.encodeImage(img, 80, 0);
        check(encoded, "encode source RGB with a narrower mask grid");
        if (encoded) {
            vp.box.x0 *= 0.5f;
            vp.box.x1 *= 0.5f;
            vp.pos_points.front().x *= 0.5f;
            const sam::Result capped = session.segmentVisual(vp);
            check(capped.detections.size() == 1 && capped.detections[0].mask.width == 80 &&
                      capped.detections[0].mask.height == 120 && finite_result(capped),
                  "mask export uses the specified width and the source height");
            check(source.detections.size() == 1 && capped.detections.size() == 1 &&
                      !source.detections[0].sam_token.empty() &&
                      source.detections[0].sam_token == capped.detections[0].sam_token,
                  "equivalent clicks and boxes decode identically across mask grids");
        }
    }

    std::printf("\nVideo tracking\n");
    {
        sam::VideoParams vp;
        vp.text_prompt = "a cat";
        vp.score_threshold = 0.0f;
        vp.hotstart_delay = 2;
        sam::Tracker tracker(session, vp);
        bool ok = true;
        for (int f = 0; f < 3; ++f) {
            nn::Image frame = make_image(160, 120);
            sam::Result r = tracker.trackFrame(frame);
            if (!session.lastError().empty()) {
                std::printf("       frame %d: %s\n", f, session.lastError().c_str());
                ok = false;
                break;
            }
            if (!finite_result(r)) ok = false;
            std::printf("       frame %d: %zu instances\n", f, r.detections.size());
        }
        check(ok, "text-prompted tracking over 3 frames");
        check(tracker.frameIndex() == 3, "frame index advanced");
    }
    {
        sam::VideoParams vp;  // no text: the visual-only path
        sam::Tracker tracker(session, vp);
        nn::Image frame = make_image(160, 120);
        tracker.trackFrame(frame);
        sam::VisualPrompt prompt;
        prompt.pos_points.push_back({80.0f, 60.0f});
        const int id = tracker.addInstance(prompt);
        check(id > 0, "addInstance seeds a manual track");
        bool ok = id > 0;
        for (int f = 1; f < 3 && ok; ++f) {
            sam::Result r = tracker.propagateFrame(make_image(160, 120));
            if (!session.lastError().empty()) {
                std::printf("       frame %d: %s\n", f, session.lastError().c_str());
                ok = false;
            }
            std::printf("       frame %d: %zu instances\n", f, r.detections.size());
        }
        check(ok, "visual-only propagation over 3 frames");
        check(tracker.refineInstance(id, {{70.0f, 55.0f}}, {}), "refineInstance");
    }

    {
        sam::MaskOptions options;
        options.model = path;
        options.text = "a cat";
        options.threshold = 0.0f;
        options.video = true;
        options.track_text = false;
        options.detect_every = 100;
        sam::SeedPrompt seed;
        seed.frame = 1;
        seed.prompt.pos_points.push_back({80.0f, 60.0f});
        options.seeds.push_back(seed);
        sam::Masker masker;
        std::string error;
        sam::Mask mask;
        sam::Result text_only, combined;
        const bool ok = masker.init(options, error) &&
                        masker.run(img, mask, &text_only, 0) &&
                        masker.run(img, mask, nullptr, 1) &&
                        masker.run(img, mask, &combined, 2);
        check(ok && !text_only.detections.empty() &&
                    combined.detections.size() == text_only.detections.size() + 1 &&
                    std::equal(text_only.detections.begin(), text_only.detections.end(),
                               combined.detections.begin(), [](const auto& a, const auto& b) {
                        return a.score == b.score && a.mask.data == b.mask.data;
                    }),
              "text is detected on each frame alongside a propagated click");
    }

    std::printf("\nVRAM\n%s", session.vramReport().c_str());
    session.unload();
    const auto allocations = nn::vk::VramPool::get().breakdown();
    check(std::none_of(allocations.begin(), allocations.end(), [](const auto& entry) {
              return entry.category == nn::vk::VramCategory::Weights;
          }),
          "unload releases checkpoint and repacked weights");
    const auto unloaded_vram = session.vramReport();
    check(!session.imageEncoded() && unloaded_vram.find("backbone") == std::string::npos &&
              unloaded_vram.find("neck.trk") == std::string::npos,
          "unload clears the encoded frame and releases its VRAM");

    {
        Config occluded = cfg;
        occluded.occluded = true;
        const std::string model = "synthetic_sam3_occluded.ggml";
        sam::ModelParams params = mp;
        params.model_path = model;
        if (write_model(model, occluded) && session.loadModel(params)) {
            sam::VideoParams vp;
            vp.text_prompt = "a cat";
            vp.score_threshold = 0.0f;
            vp.hotstart_delay = 0;
            vp.max_keep_alive = 1;
            vp.detect_every = 4;
            {
                sam::Tracker tracker(session, vp);
                const auto detected = tracker.trackFrame(img);
                const auto brief = tracker.trackFrame(img);
                const auto expired = tracker.trackFrame(img);
                check(session.lastError().empty() && !detected.detections.empty() &&
                          !brief.detections.empty() && expired.detections.empty(),
                      "undetected, occluded text tracks expire after the grace period");
            }
            {
                vp.text_prompt.clear();
                sam::Tracker tracker(session, vp);
                sam::VisualPrompt point;
                point.pos_points.push_back({80.0f, 60.0f});
                tracker.trackFrame(img);
                const int id = tracker.addInstance(point);
                tracker.trackFrame(img);
                tracker.trackFrame(img);
                check(id > 0 && tracker.refineInstance(id, {{70.0f, 55.0f}}, {}),
                      "an occluded clicked instance remains available for correction");
            }
            session.unload();
        } else {
            check(false, "load synthetic occluded model");
        }
        std::remove(model.c_str());
    }

    // Random weights make whether "sky" matches anything noise, so what is
    // checked is the shape of the answer, not its content.
    std::printf("\nFeature-only phrases (sam::Masker)\n");
    {
        sam::MaskOptions mo;
        mo.model = path;
        mo.video = false;
        mo.max_size = 93;
        mo.threshold = 0.0f;
        mo.keep_prompted = true;   // with nothing named, must still keep all
        mo.feature_text = "sky; cloud";
        sam::Masker masker;
        std::string err;
        const bool ok = masker.init(mo, err);
        check(ok, "a feature prompt alone is something to segment");
        if (ok) {
            check(!masker.hasTarget() && masker.hasFeatureMask(),
                  "... with nothing named for training");
            sam::Mask m, f;
            check(masker.run(make_image(160, 120), m, nullptr, -1, &f),
                  "run with a feature mask");
            const bool all_kept =
                std::all_of(m.data.begin(), m.data.end(), [](uint8_t v) { return v == 255; });
            check(m.width == 160 && m.height == 120 && all_kept,
                  "nothing named for training keeps every pixel");
            check(f.width == 160 && f.height == 120 && f.data.size() == 160u * 120u,
                  "the feature mask comes back at the source resolution");
            check(masker.run(make_image(160, 120), m, nullptr, -1, nullptr),
                  "and without one asked for");
        }
    }
    {
        Config whole = cfg;
        whole.whole_frame = true;
        sam::MaskOptions mo;
        mo.model = "synthetic_sam3_whole_frame.ggml";
        mo.threshold = 0.0f;
        mo.feature_text = "sky";
        sam::Masker masker;
        std::string err;
        sam::Mask m, f;
        if (write_model(mo.model, whole) && masker.init(mo, err) &&
            masker.run(img, m, nullptr, -1, &f)) {
            sam::ConceptPrompt cp;
            cp.text = mo.feature_text;
            cp.score_threshold = mo.threshold;
            cp.nms_threshold = mo.nms;
            const sam::Result r = masker.session().segmentConcept(cp);
            bool spans = !r.detections.empty();
            for (const auto& d : r.detections)
                spans &= d.box.x1 - d.box.x0 >= 0.95f * img.width &&
                         d.box.y1 - d.box.y0 >= 0.95f * img.height;
            check(spans, "the synthetic detections span the frame");
            std::vector<uint8_t> hit((size_t)img.width * img.height, 0);
            sam::compose_hit(r, sam::Result{}, 0.0f, hit);
            size_t matched = 0;
            bool same = f.data.size() == hit.size();
            for (size_t i = 0; same && i < hit.size(); ++i) {
                matched += hit[i] != 0;
                same = f.data[i] == (hit[i] ? 0 : 255);
            }
            check(same && matched > 0, "SAM 3 keeps a feature match as wide as the frame");
        } else {
            check(false, ("mask with the whole-frame model: " + err + masker.lastError()).c_str());
        }
        masker.unload();
        std::remove(mo.model.c_str());
    }

    // ---- the same drill against a SAM 2 checkpoint --------------------------
    // Different backbone, same tracker head. The interesting parts are that
    // every hiera.* / fpn.* name resolves, that the block table's dims, window
    // sizes and pooling match what the emitter wrote, and that the whole thing
    // reaches a mask through a text-free path.
    {
        std::printf("\nSynthetic SAM 2 checkpoint\n");
        const Config c2 = sam2_config();
        const std::string p2 = "synthetic_sam2.ggml";
        check(write_model(p2, c2), "write synthetic SAM 2 model file");

        sam::Session s2;
        sam::ModelParams mp2;
        mp2.model_path = p2;
        if (!s2.loadModel(mp2)) {
            std::printf("  FAIL load: %s\n", s2.lastError().c_str());
            ++g_failures;
        } else {
            check(true, "load SAM 2 model");
            check(!s2.supportsTextPrompts(), "SAM 2 reports no text prompts");
            nn::Image i2 = make_image(160, 120);
            check(s2.encodeImage(i2), "encode image (hiera + fpn)");

            sam::VisualPrompt vp;
            vp.pos_points.push_back({80.0f, 60.0f});
            sam::Result r = s2.segmentVisual(vp);
            check(s2.lastError().empty() && r.detections.size() == 1,
                  "segmentVisual on SAM 2 returns one mask");
            check(finite_result(r), "SAM 2 results are finite");

            sam::VideoParams tvp;   // no text: propagation only
            sam::Tracker tracker(s2, tvp);
            tracker.trackFrame(make_image(160, 120));
            const int id = tracker.addInstance(vp);
            check(id > 0, "SAM 2 addInstance seeds a track");
            bool ok = id > 0;
            for (int f = 1; f < 3 && ok; ++f) {
                sam::Result pr = tracker.propagateFrame(make_image(160, 120));
                if (!s2.lastError().empty()) {
                    std::printf("       frame %d: %s\n", f, s2.lastError().c_str());
                    ok = false;
                }
                if (!finite_result(pr)) ok = false;
            }
            check(ok, "SAM 2 propagation over 3 frames");
        }

        // ---- the masking policy's seeds ------------------------------------
        // Objects arrive on the frame they were clicked on and not before, a
        // second seed for an object refines it rather than making a third
        // track, and the seeding frame's own mask already contains the new
        // object -- the propagation pass for it ran before it existed.
        {
            std::printf("\nClicked objects (sam::Masker)\n");
            sam::MaskOptions mo;
            mo.model = p2;
            mo.video = true;
            mo.max_size = 93;
            sam::SeedPrompt a;                      // object 0, frame 0
            a.prompt.pos_points.push_back({80.0f, 60.0f});
            sam::SeedPrompt b;                      // object 1, frame 2
            b.object = 1;
            b.frame = 2;
            b.prompt.pos_points.push_back({40.0f, 30.0f});
            sam::SeedPrompt refine;                 // object 0 again, frame 3
            refine.frame = 3;
            refine.prompt.pos_points.push_back({85.0f, 65.0f});
            mo.seeds = {b, a, refine};              // deliberately out of order

            sam::Masker masker;
            std::string err;
            if (!masker.init(mo, err)) {
                std::printf("  FAIL masker init: %s\n", err.c_str());
                ++g_failures;
            } else {
                int ids[4] = {0, 0, 0, 0};
                bool ran = true;
                for (int f = 0; f < 4 && ran; ++f) {
                    sam::Mask m;
                    sam::Result r;
                    ran = masker.run(make_image(160, 120), m, &r, f);
                    if (!ran) {
                        std::printf("  FAIL frame %d: %s\n", f,
                                    masker.lastError().c_str());
                        ++g_failures;
                        break;
                    }
                    std::vector<int> seen;
                    for (const auto& d : r.detections)
                        if (std::find(seen.begin(), seen.end(), d.instance_id) ==
                            seen.end())
                            seen.push_back(d.instance_id);
                    ids[f] = (int)seen.size();
                    check(m.width == 160 && m.height == 120,
                          "mask comes back at the source resolution");
                }
                if (ran) {
                    check(ids[0] == 1, "the first object is in its own frame");
                    check(ids[1] == 1, "and only it, before the second is clicked");
                    check(ids[2] == 2, "the second object appears on frame 2");
                    check(ids[3] == 2, "refining object 0 does not make a third");
                }
            }
        }
        {
            sam::MaskOptions mo;
            mo.model = p2;
            mo.feature_text = "sky";
            sam::Masker masker;
            std::string err;
            check(!masker.init(mo, err), "a feature prompt needs a text model");
        }
        std::remove(p2.c_str());
    }

    test_phrase_decoder(path);
    test_box_rpb();
    std::remove(path.c_str());
    nn::shutdown();

    std::printf("\n%d failures\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
