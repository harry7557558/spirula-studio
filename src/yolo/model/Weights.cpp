#include "yolo/model/Weights.h"

#include "core/Env.h"
#include "nn/core/Error.h"
#include "nn/core/Log.h"
#include "nn/io/Onnx.h"
#include "nn/vk/Stream.h"
#include "yolo/Classes.h"

#include <algorithm>
#include <cstdio>

namespace yolo {
namespace {

using nn::OnnxFile;
using nn::OnnxTensor;

// Matrices go to the device as f16 unless SS_YOLO_F32_WEIGHTS=1, which is
// for tools/yolo/compare_ort.py and nothing else.
bool f32_weights() {
    static const bool on = spirula::env_on("YOLO_F32_WEIGHTS");
    return on;
}

std::string fmt(const char* f, int a, int b = 0, int c = 0) {
    char buf[160];
    std::snprintf(buf, sizeof buf, f, a, b, c);
    return buf;
}

struct Loader {
    const OnnxFile&  f;
    const char*      path;
    nn::WeightStore& store;

    bool has(const std::string& n) const { return f.find(n) != nullptr; }
    const OnnxTensor& need(const std::string& n) const {
        const OnnxTensor* t = f.find(n);
        if (!t) nn::fail("'%s' has no initializer '%s'; is this a YOLO26 instance "
                         "segmentation export?", path, n.c_str());
        return *t;
    }
    int rows(const std::string& n) const { return (int)need(n).shape[0]; }
    int cols(const std::string& n) const { return (int)need(n).shape[1]; }

    void matrix(const std::string& dst, std::vector<int64_t> shape, std::vector<float> data) {
        store.stage(dst, std::move(shape), std::move(data), !f32_weights());
    }
    void vec(const std::string& dst, std::vector<float> data) {
        const int64_t n = (int64_t)data.size();
        store.stage(dst, {n}, std::move(data), false);
    }

    // A k x k conv (any k, any stride): weight verbatim, bias beside it.
    void conv(const std::string& src, const std::string& dst) {
        const OnnxTensor& w = need(src + ".weight");
        NN_CHECK(w.shape.size() == 4, "'%s': %s is %s, not a conv kernel", path, src.c_str(),
                 w.shapeString().c_str());
        matrix(dst + ".w", w.shape, w.data);
        vec(dst + ".b", need(src + ".bias").data);
    }

    // A depthwise conv. The kernel reads its taps as f32.
    void dwconv(const std::string& src, const std::string& dst) {
        const OnnxTensor& w = need(src + ".weight");
        NN_CHECK(w.shape.size() == 4 && w.shape[1] == 1, "'%s': %s is %s, not depthwise", path,
                 src.c_str(), w.shapeString().c_str());
        store.stage(dst + ".w", w.shape, w.data, false);
        vec(dst + ".b", need(src + ".bias").data);
    }

    // Rows [r0, r0 + nr) of a 1x1 conv with its input columns cut into `blocks`,
    // one [nr, block] matrix per block as dst.w<k>: a conv over a concat never
    // sees the concat, and a conv whose output is split writes each half alone.
    void linear_blocks(const std::string& src, const std::string& dst, int r0, int nr,
                       const std::vector<int>& blocks) {
        const OnnxTensor& w = need(src + ".weight");
        NN_CHECK(w.shape.size() == 4 && w.shape[2] == 1 && w.shape[3] == 1,
                 "'%s': %s is %s, not a 1x1 conv", path, src.c_str(), w.shapeString().c_str());
        const int64_t co = w.shape[0], ci = w.shape[1];
        int64_t sum = 0;
        for (int b : blocks) sum += b;
        NN_CHECK(sum == ci && r0 >= 0 && r0 + nr <= co,
                 "'%s': %s is [%lld, %lld]; asked for rows %d+%d over %lld input channels", path,
                 src.c_str(), (long long)co, (long long)ci, r0, nr, (long long)sum);
        int64_t c0 = 0;
        for (size_t k = 0; k < blocks.size(); ++k) {
            const int64_t cb = blocks[k];
            std::vector<float> m((size_t)(nr * cb));
            for (int64_t r = 0; r < nr; ++r)
                std::copy_n(w.data.begin() + (r0 + r) * ci + c0, cb, m.begin() + r * cb);
            matrix(dst + fmt(".w%d", (int)k), {nr, cb}, std::move(m));
            c0 += cb;
        }
        const std::vector<float>& b = need(src + ".bias").data;
        vec(dst + ".b", std::vector<float>(b.begin() + r0, b.begin() + r0 + nr));
    }
    void linear(const std::string& src, const std::string& dst, const std::vector<int>& blocks) {
        linear_blocks(src, dst, 0, rows(src + ".weight"), blocks);
    }

    // The qkv conv emits key_dim of q, key_dim of k and head_dim of v per head;
    // nn::attention wants one head_dim, so q and k are zero-padded to it (a zero
    // row changes no dot product), laid out [q heads | k heads | v heads].
    PsaSpec attention(const std::string& src, const std::string& dst) {
        const OnnxTensor& w = need(src + ".qkv.conv.weight");
        const std::vector<float>& b = need(src + ".qkv.conv.bias").data;
        const int C = (int)w.shape[1];
        PsaSpec s;
        s.heads = std::max(C / 64, 1);
        s.head_dim = C / s.heads;
        s.key_dim = s.head_dim / 2;
        const int per = 2 * s.key_dim + s.head_dim;
        NN_CHECK(w.shape[0] == (int64_t)s.heads * per,
                 "'%s': %s.qkv emits %lld channels; %d heads of %d want %d", path, src.c_str(),
                 (long long)w.shape[0], s.heads, per, s.heads * per);
        const int hd = s.head_dim;
        std::vector<float> wq((size_t)3 * s.heads * hd * C, 0.0f), bq((size_t)3 * s.heads * hd, 0.0f);
        auto put = [&](int dst_row, int src_row) {
            std::copy_n(w.data.begin() + (size_t)src_row * C, C, wq.begin() + (size_t)dst_row * C);
            bq[(size_t)dst_row] = b[(size_t)src_row];
        };
        for (int h = 0; h < s.heads; ++h) {
            const int base = h * per;
            for (int d = 0; d < s.key_dim; ++d) {
                put(h * hd + d, base + d);                                   // q
                put(s.heads * hd + h * hd + d, base + s.key_dim + d);        // k
            }
            for (int d = 0; d < hd; ++d) put(2 * s.heads * hd + h * hd + d, base + 2 * s.key_dim + d);
        }
        matrix(dst + ".qkv.w0", {3 * s.heads * hd, C}, std::move(wq));
        vec(dst + ".qkv.b", std::move(bq));
        dwconv(src + ".pe.conv", dst + ".pe");
        linear(src + ".proj.conv", dst + ".proj", {C});
        return s;
    }

    void psa_block(const std::string& src, const std::string& dst, PsaSpec& spec) {
        spec = attention(src + ".attn", dst + ".attn");
        const int C = cols(src + ".ffn.0.conv.weight");
        linear(src + ".ffn.0.conv", dst + ".ffn0", {C});
        linear(src + ".ffn.1.conv", dst + ".ffn1", {rows(src + ".ffn.0.conv.weight")});
    }

    // A Bottleneck: two k x k convs, residual added by the caller.
    void bottleneck(const std::string& src, const std::string& dst) {
        conv(src + ".cv1.conv", dst + ".cv1");
        conv(src + ".cv2.conv", dst + ".cv2");
    }

    // ConvTranspose2d(k=2, s=2): [Cin, Cout, 2, 2] packed to [Cout*4, Cin], the
    // layout conv_transpose2x2 wants (sam/model/Weights.cpp does the same).
    void conv_transpose(const std::string& src, const std::string& dst) {
        const OnnxTensor& w = need(src + ".weight");
        NN_CHECK(w.shape.size() == 4 && w.shape[2] == 2 && w.shape[3] == 2, "'%s': %s is %s, not a 2x2 transposed conv",
                 path, src.c_str(), w.shapeString().c_str());
        const int64_t cin = w.shape[0], cout = w.shape[1];
        std::vector<float> packed((size_t)w.numel());
        for (int64_t ci = 0; ci < cin; ++ci)
            for (int64_t co = 0; co < cout; ++co)
                for (int64_t i = 0; i < 2; ++i)
                    for (int64_t j = 0; j < 2; ++j)
                        packed[(size_t)((co * 4 + i * 2 + j) * cin + ci)] =
                            w.data[(size_t)(((ci * cout + co) * 2 + i) * 2 + j)];
        matrix(dst + ".w", {cout * 4, cin}, std::move(packed));
        vec(dst + ".b", need(src + ".bias").data);
    }
};

}  // namespace

Weights::~Weights() { release(); }

void Weights::release() {
    if (!loaded_) return;
    nn::vk::Stream::get().drain();
    store_.release();
    loaded_ = false;
}

void Weights::load(const std::string& path) {
    NN_CHECK(!loaded_, "yolo::Weights::load called twice");
    const OnnxFile file = nn::read_onnx(path);
    Loader L{file, path.c_str(), store_};
    Hparams& hp = hp_;
    hp = Hparams{};

    NN_CHECK(L.has("model.0.conv.weight") && L.has("model.23.proto.cv3.conv.weight") &&
                 L.has("model.23.one2one_cv2.0.2.weight"),
             "'%s' is not a YOLO26 instance segmentation export (no fused stem with a Proto "
             "head and a one-to-one box branch)", path.c_str());
    NN_CHECK(L.rows("model.23.one2one_cv2.0.2.weight") == 4,
             "'%s': the box branch emits %d channels; only the DFL-free YOLO26 head (4) is read",
             path.c_str(), L.rows("model.23.one2one_cv2.0.2.weight"));

    auto layer = [](int i) { return fmt("model.%d", i); };

    // ---- plain convs: stem, downsamples -----------------------------------
    for (int i : {0, 1, 3, 5, 7, 17, 20}) {
        L.conv(layer(i) + ".conv", layer(i));
        hp.widths[i] = L.rows(layer(i) + ".conv.weight");
    }

    // ---- C3k2 blocks ------------------------------------------------------
    // The head ones read a concat, the layer before them and a skip: two blocks.
    auto c3k2 = [&](int i, const std::vector<int>& in_blocks) {
        const std::string p = layer(i);
        C3k2Spec& s = hp.c3k2[i];
        s.c = L.rows(p + ".cv1.conv.weight") / 2;
        for (s.n = 0; L.has(p + fmt(".m.%d.cv1.conv.weight", s.n)) ||
                      L.has(p + fmt(".m.%d.0.cv1.conv.weight", s.n));
             ++s.n) {}
        NN_CHECK(s.n > 0, "'%s': %s has no inner blocks", path.c_str(), p.c_str());
        s.kind = L.has(p + ".m.0.cv3.conv.weight")         ? BlockKind::C3k
                 : L.has(p + ".m.0.1.attn.qkv.conv.weight") ? BlockKind::BottleneckPsa
                                                             : BlockKind::Bottleneck;
        L.linear_blocks(p + ".cv1.conv", p + ".cv1a", 0, s.c, in_blocks);
        L.linear_blocks(p + ".cv1.conv", p + ".cv1b", s.c, s.c, in_blocks);
        for (int j = 0; j < s.n; ++j) {
            const std::string m = p + fmt(".m.%d", j), d = p + fmt(".m%d", j);
            switch (s.kind) {
                case BlockKind::Bottleneck: L.bottleneck(m, d); break;
                case BlockKind::C3k: {
                    const int c_ = L.rows(m + ".cv1.conv.weight");
                    L.linear(m + ".cv1.conv", d + ".cv1", {s.c});
                    L.linear(m + ".cv2.conv", d + ".cv2", {s.c});
                    int k = 0;
                    for (; L.has(m + fmt(".m.%d.cv1.conv.weight", k)); ++k)
                        L.bottleneck(m + fmt(".m.%d", k), d + fmt(".b%d", k));
                    NN_CHECK(k > 0, "'%s': %s has no bottlenecks", path.c_str(), m.c_str());
                    L.linear(m + ".cv3.conv", d + ".cv3", {c_, c_});
                    break;
                }
                case BlockKind::BottleneckPsa:
                    L.bottleneck(m + ".0", d + ".b0");
                    L.psa_block(m + ".1", d + ".psa", hp.psa[i]);
                    break;
            }
        }
        std::vector<int> cat_blocks((size_t)(2 + s.n), s.c);
        L.linear(p + ".cv2.conv", p + ".cv2", cat_blocks);
        hp.widths[i] = L.rows(p + ".cv2.conv.weight");
    };
    c3k2(2, {hp.widths[1]});
    c3k2(4, {hp.widths[3]});
    c3k2(6, {hp.widths[5]});
    c3k2(8, {hp.widths[7]});

    // ---- SPPF: cv1 has no activation in YOLO26, and the output adds the input.
    L.linear("model.9.cv1.conv", "model.9.cv1", {hp.widths[8]});
    {
        const int h = L.rows("model.9.cv1.conv.weight");
        L.linear("model.9.cv2.conv", "model.9.cv2", {h, h, h, h});
        hp.widths[9] = L.rows("model.9.cv2.conv.weight");
        NN_CHECK(hp.widths[9] == hp.widths[8], "'%s': SPPF changes width %d -> %d; its residual needs them equal",
                 path.c_str(), hp.widths[8], hp.widths[9]);
    }

    // ---- C2PSA ------------------------------------------------------------
    {
        const int c = L.rows("model.10.cv1.conv.weight") / 2;
        hp.c3k2[10].c = c;
        L.linear_blocks("model.10.cv1.conv", "model.10.cv1a", 0, c, {hp.widths[9]});
        L.linear_blocks("model.10.cv1.conv", "model.10.cv1b", c, c, {hp.widths[9]});
        int n = 0;
        for (; L.has(fmt("model.10.m.%d.attn.qkv.conv.weight", n)); ++n)
            L.psa_block(fmt("model.10.m.%d", n), fmt("model.10.m%d.psa", n), hp.psa[10]);
        hp.c3k2[10].n = n;
        L.linear("model.10.cv2.conv", "model.10.cv2", {c, c});
        hp.widths[10] = L.rows("model.10.cv2.conv.weight");
    }
    hp.widths[11] = hp.widths[10];
    c3k2(13, {hp.widths[11], hp.widths[6]});
    hp.widths[14] = hp.widths[13];
    c3k2(16, {hp.widths[14], hp.widths[4]});
    hp.ch[0] = hp.widths[16];
    c3k2(19, {hp.widths[17], hp.widths[13]});
    c3k2(22, {hp.widths[20], hp.widths[10]});
    hp.ch[1] = hp.widths[19];
    hp.ch[2] = hp.widths[22];

    // ---- Segment26 head -----------------------------------------------------
    for (int i = 0; i < 3; ++i) {
        const std::string h = fmt("model.23.one2one_cv%d.%d", 2, i);
        const std::string c = fmt("model.23.one2one_cv%d.%d", 3, i);
        const std::string m = fmt("model.23.one2one_cv%d.%d", 4, i);
        L.conv(h + ".0.conv", fmt("head.box%d.0", i));
        L.conv(h + ".1.conv", fmt("head.box%d.1", i));
        L.linear(h + ".2", fmt("head.box%d.2", i), {L.cols(h + ".2.weight")});
        L.dwconv(c + ".0.0.conv", fmt("head.cls%d.0dw", i));
        L.linear(c + ".0.1.conv", fmt("head.cls%d.0pw", i), {hp.ch[i]});
        L.dwconv(c + ".1.0.conv", fmt("head.cls%d.1dw", i));
        L.linear(c + ".1.1.conv", fmt("head.cls%d.1pw", i), {L.cols(c + ".1.1.conv.weight")});
        L.linear(c + ".2", fmt("head.cls%d.2", i), {L.cols(c + ".2.weight")});
        L.conv(m + ".0.conv", fmt("head.msk%d.0", i));
        L.conv(m + ".1.conv", fmt("head.msk%d.1", i));
        L.linear(m + ".2", fmt("head.msk%d.2", i), {L.cols(m + ".2.weight")});
    }
    hp.nc = L.rows("model.23.one2one_cv3.0.2.weight");
    NN_CHECK(hp.nc == kCocoCount, "'%s' scores %d classes; --text names COCO's %d, so only a "
             "COCO-trained export is read", path.c_str(), hp.nc, kCocoCount);
    hp.nm = L.rows("model.23.one2one_cv4.0.2.weight");
    L.linear("model.23.proto.feat_refine.0.conv", "proto.refine0", {hp.ch[1]});
    L.linear("model.23.proto.feat_refine.1.conv", "proto.refine1", {hp.ch[2]});
    L.conv("model.23.proto.feat_fuse.conv", "proto.fuse");
    L.conv("model.23.proto.cv1.conv", "proto.cv1");
    L.conv_transpose("model.23.proto.upsample", "proto.up");
    L.conv("model.23.proto.cv2.conv", "proto.cv2");
    L.linear("model.23.proto.cv3.conv", "proto.cv3", {L.cols("model.23.proto.cv3.conv.weight")});
    NN_CHECK(L.rows("model.23.proto.cv3.conv.weight") == hp.nm,
             "'%s': %d prototypes but %d coefficients per instance", path.c_str(),
             L.rows("model.23.proto.cv3.conv.weight"), hp.nm);

    store_.upload("yolo-weights");
    loaded_ = true;
    NN_LOG_INFO("[yolo] %s: widths %d/%d/%d/%d/%d, head %d/%d/%d, %d classes, %d prototypes, %.1f MB on device\n",
                path.c_str(), hp.widths[0], hp.widths[1], hp.widths[2], hp.widths[4], hp.widths[8],
                hp.ch[0], hp.ch[1], hp.ch[2], hp.nc, hp.nm, (double)store_.deviceBytes() / 1e6);
}

}  // namespace yolo
