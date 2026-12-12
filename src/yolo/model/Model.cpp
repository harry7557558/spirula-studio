#include "yolo/model/Model.h"

#include "nn/Ops.h"
#include "nn/core/Error.h"
#include "nn/io/StageDump.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace yolo {
namespace {

using nn::Act;
using nn::DType;
using nn::Tensor;
namespace vk = nn::vk;

std::string layer(int i) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "model.%d", i);
    return buf;
}
std::string fmt(const char* f, int a) {
    char buf[96];
    std::snprintf(buf, sizeof buf, f, a);
    return buf;
}

struct Pass {
    const Weights&      w;
    const Hparams&      hp;
    vk::Arena&          arena;
    const nn::StageDump& dump;

    Tensor get(const std::string& n) const { return w.get(n); }
    int    width(const std::string& bias) const { return (int)get(bias).numel(); }
    Tensor map(int H, int W, int C) { return nn::arena_tensor(arena, DType::F32, H, W, C, 1, 3); }
    Tensor mat(int64_t n, int64_t c) { return nn::arena_tensor(arena, DType::F32, n, c, 1, 1, 2); }

    // out = act(sum_k W_k x_k + b [+ residual]) over the blocks `name` was cut
    // into at load: the first GEMM carries the bias and any outside residual,
    // the rest accumulate, and the activation rides on the last.
    void linear(const Tensor& out, const std::vector<Tensor>& xs, const std::string& name,
                Act act, const Tensor& residual = {}) {
        const int64_t n = out.rows();
        const Tensor o = out.view(n, out.cols());
        size_t k = 0;
        for (const Tensor& x : xs) {
            nn::LinearOpts lo;
            if (k == 0) {
                lo.bias = get(name + ".b");
                if (residual.valid()) lo.residual = residual.view(n, residual.cols());
            } else {
                lo.residual = o;
            }
            if (k + 1 == xs.size()) lo.act = act;
            nn::linear(o, x.view(n, x.cols()), get(name + fmt(".w%d", (int)k)), lo);
            ++k;
        }
    }

    void conv(const Tensor& out, const Tensor& in, const std::string& name, int k, int stride,
              Act act) {
        nn::ConvOpts o;
        o.stride_y = o.stride_x = stride;
        o.pad_y = o.pad_x = k / 2;
        o.bias = get(name + ".b");
        o.act = act;
        nn::conv2d(arena, out, in, get(name + ".w"), k, k, o);
    }

    void dwconv(const Tensor& out, const Tensor& in, const std::string& name, Act act) {
        nn::ConvOpts o;
        o.pad_y = o.pad_x = 1;
        o.bias = get(name + ".b");
        o.act = act;
        nn::conv2d_depthwise(out, in, get(name + ".w"), 3, 3, o);
    }

    // x + cv2(cv1(x)): the residual lands after cv2's activation, so it is a
    // separate add rather than the conv epilogue's.
    void bottleneck(const Tensor& out, const Tensor& x, const std::string& name) {
        vk::ArenaScope scope(arena);
        const int H = (int)x.shape[0], W = (int)x.shape[1];
        Tensor t = map(H, W, width(name + ".cv1.b"));
        conv(t, x, name + ".cv1", 3, 1, Act::Silu);
        conv(out, t, name + ".cv2", 3, 1, Act::Silu);
        nn::add(out, out, x);
    }

    // Ultralytics' PSABlock: x += attn(x); x += ffn(x).
    void psa(const Tensor& out, const Tensor& x, const std::string& d, const PsaSpec& s) {
        vk::ArenaScope scope(arena);
        const int H = (int)x.shape[0], W = (int)x.shape[1], C = (int)x.shape[2];
        const int64_t N = (int64_t)H * W;
        const int dim = s.heads * s.head_dim;
        NN_CHECK(dim == C, "yolo: attention over %d channels with %d heads of %d", C, s.heads,
                 s.head_dim);
        Tensor qkv = mat(N, 3 * dim);
        linear(qkv, {x}, d + ".attn.qkv", Act::None);
        Tensor ao = mat(N, dim);
        nn::AttnOpts o;
        o.n_heads = s.heads;
        o.head_dim = s.head_dim;
        o.scale = 1.0f / std::sqrt((float)s.key_dim);
        o.q_stride = o.k_stride = o.v_stride = 3 * dim;
        o.arena = &arena;
        nn::attention(ao, qkv, qkv.offsetElems(dim), qkv.offsetElems(2 * dim), N, N, o);
        Tensor v = map(H, W, C);
        nn::strided_copy(v, qkv.offsetElems(2 * dim), N, C, 3 * dim, C);
        Tensor pe = map(H, W, C);
        dwconv(pe, v, d + ".attn.pe", Act::None);
        nn::add(ao, ao, pe.view(N, C));
        Tensor x1 = mat(N, C);
        linear(x1, {ao}, d + ".attn.proj", Act::None, x);
        Tensor h = mat(N, width(d + ".ffn0.b"));
        linear(h, {x1}, d + ".ffn0", Act::Silu);
        linear(out, {h}, d + ".ffn1", Act::None, x1);
    }

    // C3k2 over one input or a concat of two, never built: cv1's halves and
    // cv2's blocks were cut at load.
    Tensor c3k2(int i, const std::vector<Tensor>& inputs) {
        const C3k2Spec& s = hp.c3k2[i];
        const std::string p = layer(i);
        const Tensor& x0 = inputs.front();
        const int H = (int)x0.shape[0], W = (int)x0.shape[1];
        Tensor out = map(H, W, hp.widths[i]);
        vk::ArenaScope scope(arena);
        Tensor a = map(H, W, s.c), b = map(H, W, s.c);
        linear(a, inputs, p + ".cv1a", Act::Silu);
        linear(b, inputs, p + ".cv1b", Act::Silu);
        std::vector<Tensor> ys{a, b};
        Tensor cur = b;
        for (int j = 0; j < s.n; ++j) {
            const std::string d = p + fmt(".m%d", j);
            Tensor y = map(H, W, s.c);
            switch (s.kind) {
                case BlockKind::Bottleneck: bottleneck(y, cur, d); break;
                case BlockKind::C3k: {
                    vk::ArenaScope sc(arena);
                    const int c_ = width(d + ".cv1.b");
                    Tensor t1 = map(H, W, c_), t2 = map(H, W, c_);
                    linear(t1, {cur}, d + ".cv1", Act::Silu);
                    linear(t2, {cur}, d + ".cv2", Act::Silu);
                    Tensor m = t1;
                    for (int k = 0; w.has(d + fmt(".b%d", k) + ".cv1.b"); ++k) {
                        Tensor u = map(H, W, c_);
                        bottleneck(u, m, d + fmt(".b%d", k));
                        m = u;
                    }
                    linear(y, {m, t2}, d + ".cv3", Act::Silu);
                    break;
                }
                case BlockKind::BottleneckPsa: {
                    vk::ArenaScope sc(arena);
                    Tensor u = map(H, W, s.c);
                    bottleneck(u, cur, d + ".b0");
                    psa(y, u, d + ".psa", hp.psa[i]);
                    break;
                }
            }
            ys.push_back(y);
            cur = y;
        }
        linear(out, ys, p + ".cv2", Act::Silu);
        return out;
    }

    // YOLO26's SPPF: an unactivated 1x1, three chained 5x5 max-pools, a 1x1
    // over the four, and the block input added back.
    Tensor sppf(const Tensor& x) {
        const int H = (int)x.shape[0], W = (int)x.shape[1];
        Tensor out = map(H, W, hp.widths[9]);
        vk::ArenaScope scope(arena);
        const int c = width("model.9.cv1.b");
        Tensor y0 = map(H, W, c), p1 = map(H, W, c), p2 = map(H, W, c), p3 = map(H, W, c);
        linear(y0, {x}, "model.9.cv1", Act::None);
        nn::maxpool(p1, y0, 5, 1, 2);
        nn::maxpool(p2, p1, 5, 1, 2);
        nn::maxpool(p3, p2, 5, 1, 2);
        linear(out, {y0, p1, p2, p3}, "model.9.cv2", Act::Silu);
        nn::add(out, out, x);
        return out;
    }

    Tensor c2psa(const Tensor& x) {
        const int H = (int)x.shape[0], W = (int)x.shape[1];
        Tensor out = map(H, W, hp.widths[10]);
        vk::ArenaScope scope(arena);
        const int c = hp.c3k2[10].c;
        Tensor a = map(H, W, c), b = map(H, W, c);
        linear(a, {x}, "model.10.cv1a", Act::Silu);
        linear(b, {x}, "model.10.cv1b", Act::Silu);
        for (int j = 0; j < hp.c3k2[10].n; ++j) {
            Tensor y = map(H, W, c);
            psa(y, b, fmt("model.10.m%d.psa", j), hp.psa[10]);
            b = y;
        }
        linear(out, {a, b}, "model.10.cv2", Act::Silu);
        return out;
    }

    void head_level(int i, const Tensor& P, int64_t off, HeadOutputs& ho) {
        vk::ArenaScope scope(arena);
        const int H = (int)P.shape[0], W = (int)P.shape[1], C = (int)P.shape[2];
        const int64_t hw = (int64_t)H * W;
        {
            vk::ArenaScope sc(arena);
            const std::string b = fmt("head.box%d", i);
            Tensor t = map(H, W, width(b + ".0.b")), t2 = map(H, W, width(b + ".1.b"));
            conv(t, P, b + ".0", 3, 1, Act::Silu);
            conv(t2, t, b + ".1", 3, 1, Act::Silu);
            linear(ho.boxes.slice0(off, hw), {t2}, b + ".2", Act::None);
        }
        {
            vk::ArenaScope sc(arena);
            const std::string c = fmt("head.cls%d", i);
            Tensor d1 = map(H, W, C), p1 = map(H, W, width(c + ".0pw.b"));
            dwconv(d1, P, c + ".0dw", Act::Silu);
            linear(p1, {d1}, c + ".0pw", Act::Silu);
            Tensor d2 = map(H, W, (int)p1.shape[2]), p2 = map(H, W, width(c + ".1pw.b"));
            dwconv(d2, p1, c + ".1dw", Act::Silu);
            linear(p2, {d2}, c + ".1pw", Act::Silu);
            linear(ho.scores.slice0(off, hw), {p2}, c + ".2", Act::None);
        }
        {
            vk::ArenaScope sc(arena);
            const std::string m = fmt("head.msk%d", i);
            Tensor t = map(H, W, width(m + ".0.b")), t2 = map(H, W, width(m + ".1.b"));
            conv(t, P, m + ".0", 3, 1, Act::Silu);
            conv(t2, t, m + ".1", 3, 1, Act::Silu);
            linear(ho.coeff.slice0(off, hw), {t2}, m + ".2", Act::None);
        }
    }

    // Proto26: P3 plus the two coarser levels, each through a 1x1 and a
    // nearest upsample, then Proto: 3x3, a 2x2 transposed conv, 3x3, 1x1.
    void protos(const Tensor& P3, const Tensor& P4, const Tensor& P5, HeadOutputs& ho) {
        vk::ArenaScope scope(arena);
        const int H = (int)P3.shape[0], W = (int)P3.shape[1], C = (int)P3.shape[2];
        Tensor feat = map(H, W, C);
        {
            vk::ArenaScope sc(arena);
            Tensor r0 = map((int)P4.shape[0], (int)P4.shape[1], C), u0 = map(H, W, C);
            linear(r0, {P4}, "proto.refine0", Act::Silu);
            nn::resize_nearest(u0, r0, 2.0f, 2.0f);
            nn::add(feat, P3, u0);
            Tensor r1 = map((int)P5.shape[0], (int)P5.shape[1], C), u1 = map(H, W, C);
            linear(r1, {P5}, "proto.refine1", Act::Silu);
            nn::resize_nearest(u1, r1, 4.0f, 4.0f);
            nn::add(feat, feat, u1);
        }
        const int c_ = width("proto.fuse.b");
        Tensor fuse = map(H, W, c_), c1 = map(H, W, c_);
        conv(fuse, feat, "proto.fuse", 3, 1, Act::Silu);
        conv(c1, fuse, "proto.cv1", 3, 1, Act::Silu);
        Tensor up = map(2 * H, 2 * W, c_), c2 = map(2 * H, 2 * W, c_);
        nn::conv_transpose2x2(arena, up, c1, get("proto.up.w"), get("proto.up.b"), Act::None);
        conv(c2, up, "proto.cv2", 3, 1, Act::Silu);
        linear(ho.protos, {c2}, "proto.cv3", Act::Silu);
    }

    void stage(const char* name, const Tensor& t) const {
        if (dump.on()) dump.tensor(name, t, {t.shape[0], t.shape[1], t.shape[2]});
    }
};

}  // namespace

HeadOutputs Model::forward(const Tensor& image, int H, int W) {
    NN_CHECK(H % 32 == 0 && W % 32 == 0 && H > 0 && W > 0,
             "yolo: canvas %dx%d is not a multiple of 32", W, H);
    static const nn::StageDump dump("YOLO_DUMP");
    const Hparams& hp = w.hp();
    Pass p{w, hp, arena, dump};

    const int h3 = H / 8, w3 = W / 8, h4 = H / 16, w4 = W / 16, h5 = H / 32, w5 = W / 32;
    HeadOutputs ho;
    ho.level_h[0] = h3; ho.level_w[0] = w3;
    ho.level_h[1] = h4; ho.level_w[1] = w4;
    ho.level_h[2] = h5; ho.level_w[2] = w5;
    ho.anchors = h3 * w3 + h4 * w4 + h5 * w5;
    ho.hp = 2 * h3;
    ho.wp = 2 * w3;
    ho.boxes = p.mat(ho.anchors, 4);
    ho.scores = p.mat(ho.anchors, hp.nc);
    ho.coeff = p.mat(ho.anchors, hp.nm);
    ho.protos = p.map(ho.hp, ho.wp, hp.nm);

    vk::ArenaScope scope(arena);

    // ---- backbone ----------------------------------------------------------
    Tensor m1 = p.map(H / 4, W / 4, hp.widths[1]);
    {
        vk::ArenaScope sc(arena);
        Tensor m0 = p.map(H / 2, W / 2, hp.widths[0]);
        p.conv(m0, image, "model.0", 3, 2, Act::Silu);
        p.stage("m0", m0);
        p.conv(m1, m0, "model.1", 3, 2, Act::Silu);
    }
    p.stage("m1", m1);
    Tensor m2 = p.c3k2(2, {m1});
    p.stage("m2", m2);
    Tensor m3 = p.map(h3, w3, hp.widths[3]);
    p.conv(m3, m2, "model.3", 3, 2, Act::Silu);
    Tensor m4 = p.c3k2(4, {m3});
    p.stage("m4", m4);
    Tensor m5 = p.map(h4, w4, hp.widths[5]);
    p.conv(m5, m4, "model.5", 3, 2, Act::Silu);
    Tensor m6 = p.c3k2(6, {m5});
    p.stage("m6", m6);
    Tensor m7 = p.map(h5, w5, hp.widths[7]);
    p.conv(m7, m6, "model.7", 3, 2, Act::Silu);
    Tensor m8 = p.c3k2(8, {m7});
    p.stage("m8", m8);
    Tensor m9 = p.sppf(m8);
    p.stage("m9", m9);
    Tensor m10 = p.c2psa(m9);
    p.stage("m10", m10);

    // ---- neck --------------------------------------------------------------
    Tensor up11 = p.map(h4, w4, hp.widths[10]);
    nn::upsample_nearest2x(up11, m10);
    Tensor m13 = p.c3k2(13, {up11, m6});
    p.stage("m13", m13);
    Tensor up14 = p.map(h3, w3, hp.widths[13]);
    nn::upsample_nearest2x(up14, m13);
    Tensor m16 = p.c3k2(16, {up14, m4});
    p.stage("m16", m16);
    Tensor m17 = p.map(h4, w4, hp.widths[17]);
    p.conv(m17, m16, "model.17", 3, 2, Act::Silu);
    Tensor m19 = p.c3k2(19, {m17, m13});
    p.stage("m19", m19);
    Tensor m20 = p.map(h5, w5, hp.widths[20]);
    p.conv(m20, m19, "model.20", 3, 2, Act::Silu);
    Tensor m22 = p.c3k2(22, {m20, m10});
    p.stage("m22", m22);

    // ---- head --------------------------------------------------------------
    p.head_level(0, m16, 0, ho);
    p.head_level(1, m19, (int64_t)h3 * w3, ho);
    p.head_level(2, m22, (int64_t)h3 * w3 + (int64_t)h4 * w4, ho);
    p.protos(m16, m19, m22, ho);
    if (dump.on()) {
        dump.tensor("boxes", ho.boxes, {ho.anchors, 4});
        dump.tensor("scores", ho.scores, {ho.anchors, hp.nc});
        dump.tensor("coeff", ho.coeff, {ho.anchors, hp.nm});
        dump.tensor("protos", ho.protos, {ho.hp, ho.wp, hp.nm});
    }
    return ho;
}

uint64_t Model::planArena(int H, int W) const {
    // Floats per canvas pixel at the peak: the input, the head buffers, every map
    // forward() keeps to its end and its widest scope (the protos, or the stem).
    static const int kKept[][2] = {{1, 4},  {2, 4},   {3, 8},   {4, 8},   {5, 16},  {6, 16},
                                   {7, 32}, {8, 32},  {9, 32},  {10, 32}, {10, 16}, {13, 16},
                                   {13, 8}, {16, 8},  {17, 16}, {19, 16}, {20, 32}, {22, 32}};
    const Hparams& hp = w.hp();
    double kept = 3.0, scope = hp.widths[0] / 4.0;
    for (const auto& k : kKept) kept += (double)hp.widths[k[0]] / (k[1] * k[1]);
    const double c = (double)w.get("proto.fuse.b").numel();
    kept += (4.0 + hp.nc + hp.nm) * (1.0 / 64 + 1.0 / 256 + 1.0 / 1024) + hp.nm / 16.0;
    scope = std::max(scope, (hp.ch[0] + 2.0 * c) / 64.0 + 2.0 * c / 16.0);
    // conv2d's 32 MiB column workspace and slack; detect() checks nothing grew.
    return 80ull * 1048576ull + (uint64_t)(4.0 * (kept + scope) * H * W);
}

}  // namespace yolo
