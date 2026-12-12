#include "yolo/Yolo.h"

#include "nn/Ops.h"
#include "nn/core/Error.h"
#include "nn/core/Log.h"
#include "nn/core/Parallel.h"
#include "nn/vk/Stream.h"
#include "yolo/Classes.h"
#include "yolo/model/Model.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>

namespace yolo {
namespace {

using nn::DType;
using nn::Tensor;
namespace vk = nn::vk;

// The image resized and padded the way the network reads it.
struct Canvas {
    int   H = 0, W = 0;          // padded to multiples of 32
    int   h_fit = 0, w_fit = 0;  // the image inside it, top-left
    float r = 1.0f;              // image pixels -> canvas pixels
    std::vector<float> hwc;      // [H, W, 3] in 0..1, grey 114 past the image
};

// Ultralytics' LetterBox with the padding on the right and bottom only, and
// no upscaling: the network is fully convolutional, so the canvas only has to
// be a multiple of 32, not square.
Canvas letterbox(const nn::Image& img, int img_size) {
    Canvas c;
    const int longest = std::max(img.width, img.height);
    c.r = (img_size > 0 && longest > img_size) ? (float)img_size / (float)longest : 1.0f;
    c.w_fit = std::max(1, (int)std::lround(img.width * c.r));
    c.h_fit = std::max(1, (int)std::lround(img.height * c.r));
    c.W = (c.w_fit + 31) / 32 * 32;
    c.H = (c.h_fit + 31) / 32 * 32;
    const nn::Image src = (c.w_fit == img.width && c.h_fit == img.height)
                              ? img
                              : nn::resize_image(img, c.w_fit, c.h_fit);
    c.hwc.assign((size_t)c.H * c.W * 3, 114.0f / 255.0f);
    nn::parallel_for(c.h_fit, [&](int64_t lo, int64_t hi) {
        for (int64_t y = lo; y < hi; ++y) {
            const uint8_t* s = &src.data[(size_t)y * src.width * 3];
            float* d = &c.hwc[(size_t)y * c.W * 3];
            for (int i = 0; i < c.w_fit * 3; ++i) d[i] = s[i] * (1.0f / 255.0f);
        }
    }, /*min_chunk=*/16);
    return c;
}

struct Cand {
    int   anchor = 0, cls = -1;
    float score = 0.0f;
    Box   box;
};

// The one-to-one head needs no NMS: every anchor is its own candidate, kept
// when its best requested class clears the threshold, best scores first.
// `scores` holds the logits of `cls` only, in that order, per anchor.
std::vector<Cand> decode(const HeadOutputs& ho, const std::vector<float>& boxes,
                         const std::vector<float>& scores, const std::vector<int>& cls,
                         const Canvas& cv, const nn::Image& img, const DetectOptions& o) {
    const float p = std::min(0.999f, std::max(0.001f, o.conf));
    const float thr = std::log(p / (1.0f - p));
    const size_t nk = cls.size();
    const float inv = 1.0f / cv.r;
    std::vector<Cand> out;
    int64_t off = 0;
    for (int lvl = 0; lvl < 3; ++lvl) {
        const int h = ho.level_h[lvl], w = ho.level_w[lvl];
        const float s = (float)kStrides[lvl];
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const int64_t a = off + (int64_t)y * w + x;
                const float* sc = &scores[(size_t)a * nk];
                float best = -INFINITY;
                int   bc = -1;
                for (size_t j = 0; j < nk; ++j)
                    if (sc[j] > best) { best = sc[j]; bc = cls[j]; }
                if (best < thr) continue;
                const float* d = &boxes[(size_t)a * 4];
                Cand k;
                k.anchor = (int)a;
                k.cls = bc;
                k.score = 1.0f / (1.0f + std::exp(-best));
                k.box.x0 = std::min((float)img.width, std::max(0.0f, (x + 0.5f - d[0]) * s * inv));
                k.box.y0 = std::min((float)img.height, std::max(0.0f, (y + 0.5f - d[1]) * s * inv));
                k.box.x1 = std::min((float)img.width, std::max(0.0f, (x + 0.5f + d[2]) * s * inv));
                k.box.y1 = std::min((float)img.height, std::max(0.0f, (y + 0.5f + d[3]) * s * inv));
                out.push_back(k);
            }
        off += (int64_t)h * w;
    }
    std::stable_sort(out.begin(), out.end(),
                     [](const Cand& a, const Cand& b) { return a.score > b.score; });
    if ((int)out.size() > o.max_det) out.resize((size_t)o.max_det);
    return out;
}

// One device map -> the image: resized to the canvas at image scale,
// thresholded and packed on the device, then cropped on the host to the image
// rectangle and the box. Only the box's rows come down.
struct MaskFetch {
    Tensor bytes;
    std::vector<uint8_t> tmp;
    int Ho = 0, Wo = 0;

    MaskFetch(vk::Arena& arena, int Ho_, int Wo_) : Ho(Ho_), Wo(Wo_) {
        bytes = nn::arena_tensor(arena, DType::U8, ((int64_t)Ho * Wo + 3) / 4 * 4);
    }
    void fetch(const Tensor& map, float threshold, const nn::Image& img, const Box& box,
               std::vector<uint8_t>& out) {
        nn::resize_binarize(bytes, map, Ho, Wo, threshold);
        const int W = img.width, H = img.height;
        const int x0 = std::max(0, (int)std::floor(box.x0));
        const int x1 = std::min(W, (int)std::ceil(box.x1));
        const int y0 = std::max(0, (int)std::floor(box.y0));
        const int y1 = std::min(H, (int)std::ceil(box.y1));
        out.assign((size_t)W * H, 0);
        if (x1 <= x0 || y1 <= y0) return;
        tmp.resize((size_t)(y1 - y0) * Wo);
        vk::Stream::get().download(tmp.data(), bytes.ptr + (uint64_t)y0 * Wo, tmp.size());
        for (int y = y0; y < y1; ++y)
            std::memcpy(&out[(size_t)y * W + x0], &tmp[(size_t)(y - y0) * Wo + x0],
                        (size_t)(x1 - x0));
    }
};

// Each survivor's mask: its coefficients against the prototypes in one GEMM,
// then each row through MaskFetch at logit 0 (probability 0.5, Ultralytics'
// gt_(0.0)).
void instance_masks(Model& m, const HeadOutputs& ho, int nm, const std::vector<Cand>& cands,
                    const nn::Image& img, MaskFetch& fetch, std::vector<Detection>& dets) {
    const int n = (int)cands.size();
    const int64_t hw = (int64_t)ho.hp * ho.wp;
    std::vector<int32_t> anchors((size_t)n);
    for (int i = 0; i < n; ++i) anchors[(size_t)i] = cands[(size_t)i].anchor;
    Tensor ids = nn::arena_tensor(m.arena, DType::I32, n);
    vk::Stream::get().upload(ids.ptr, anchors.data(), anchors.size() * sizeof(int32_t));
    Tensor cfd = nn::arena_tensor(m.arena, DType::F32, n, nm, 1, 1, 2);
    nn::gather_rows(cfd, ho.coeff, ids);
    Tensor logits = nn::arena_tensor(m.arena, DType::F32, n, hw, 1, 1, 2);
    nn::matmul_nt(logits, cfd, ho.protos.view(hw, nm));
    for (int i = 0; i < n; ++i)
        fetch.fetch(logits.offsetElems(i * hw).view(ho.hp, ho.wp, 1), 0.0f, img,
                    cands[(size_t)i].box, dets[(size_t)i].mask);
}

}  // namespace

// ---------------------------------------------------------------------------
// Public surface
// ---------------------------------------------------------------------------

int class_count() { return kCocoCount; }

const char* class_name(int id) {
    return id < 0 || id >= kCocoCount ? "?" : kCocoClasses[id];
}

int class_id(const std::string& name) { return find_class(kCocoClasses, kCocoCount, name); }

bool is_checkpoint(const std::string& path) {
    // No other model the masker loads is ONNX, and load() names what a wrong one lacks.
    // A chosen weights file may have any name, and MaskFrames hands workers its path.
    static const char kExt[] = ".onnx";
    const size_t n = sizeof(kExt) - 1;
    bool ext = path.size() >= n;
    for (size_t i = 0; ext && i < n; ++i)
        ext = std::tolower((unsigned char)path[path.size() - n + i]) == kExt[i];
    return ext || nn::weight_format(path) == nn::WeightFormat::Onnx;
}

struct Predictor::Impl {
    Model m;
};

Predictor::Predictor() : impl_(new Impl) {}
Predictor::~Predictor() { unload(); }

void Predictor::load(const std::string& id_or_path) {
    unload();
    impl_.reset(new Impl);
    impl_->m.w.load(resolve_model(id_or_path));
}

bool Predictor::loaded() const { return impl_ && impl_->m.w.loaded(); }

void Predictor::unload() {
    if (!impl_) return;
    vk::Stream::get().drain();
    impl_->m.w.release();
    impl_->m.arena.release();
}

uint64_t Predictor::deviceBytes() const { return impl_->m.w.deviceBytes(); }

std::vector<Detection> Predictor::detect(const nn::Image& image, const DetectOptions& o) {
    NN_CHECK(loaded(), "yolo: no model loaded");
    NN_CHECK(!image.empty() && image.channels == 3, "yolo: the image is empty or not RGB");
    Model& m = impl_->m;
    const Hparams& hp = m.w.hp();
    const Canvas cv = letterbox(image, o.img_size);
    const int64_t hw = (int64_t)(cv.H / 4) * (cv.W / 4);
    // The whole canvas at image scale, so every mask row maps 1:1 onto the image.
    const int Wo = std::max(image.width, (int)std::lround(cv.W / cv.r));
    const int Ho = std::max(image.height, (int)std::lround(cv.H / cv.r));
    // The requested classes' logits, gathered so only they come down.
    std::vector<int> cls = o.classes;
    if (cls.empty())
        for (int c = 0; c < hp.nc; ++c) cls.push_back(c);
    for (int c : cls) NN_CHECK(c >= 0 && c < hp.nc, "yolo: class %d is not one of the %d", c, hp.nc);
    const uint64_t picked =
        o.classes.empty() ? 0 : (uint64_t)cv.H * cv.W / 48 * cls.size() * 4;
    m.arena.reserve(m.planArena(cv.H, cv.W) + (uint64_t)o.max_det * (uint64_t)hw * 4 +
                    (uint64_t)Ho * (uint64_t)Wo + picked + (16ull << 20));
    const uint64_t cap = m.arena.capacity();

    std::vector<Detection> dets;
    {
        vk::ArenaScope scope(m.arena);
        Tensor img = nn::arena_tensor(m.arena, DType::F32, cv.H, cv.W, 3, 1, 3);
        nn::tensor_from_host(img, cv.hwc.data(), (int64_t)cv.hwc.size());
        const HeadOutputs ho = m.forward(img, cv.H, cv.W);
        const int64_t k = (int64_t)cls.size();
        Tensor picked_scores = ho.scores;
        if (!o.classes.empty()) {
            picked_scores = nn::arena_tensor(m.arena, DType::F32, ho.anchors, k, 1, 1, 2);
            for (int64_t j = 0; j < k; ++j)
                nn::strided_copy(picked_scores.offsetElems(j), ho.scores.offsetElems(cls[j]),
                                 ho.anchors, 1, hp.nc, k);
        }
        std::vector<float> boxes((size_t)ho.anchors * 4), scores((size_t)(ho.anchors * k));
        nn::tensor_to_host(ho.boxes, boxes.data(), (int64_t)boxes.size());
        nn::tensor_to_host(picked_scores, scores.data(), (int64_t)scores.size());
        const std::vector<Cand> cands = decode(ho, boxes, scores, cls, cv, image, o);
        dets.resize(cands.size());
        for (size_t i = 0; i < cands.size(); ++i) {
            dets[i].box = cands[i].box;
            dets[i].score = cands[i].score;
            dets[i].cls = cands[i].cls;
        }
        if (o.masks && !cands.empty()) {
            MaskFetch fetch(m.arena, Ho, Wo);
            instance_masks(m, ho, hp.nm, cands, image, fetch, dets);
        }
    }
    NN_CHECK(m.arena.capacity() == cap,
             "yolo: the arena grew from %.0f to %.0f MB mid-pass; planArena is wrong",
             (double)cap / 1e6, (double)m.arena.capacity() / 1e6);
    return dets;
}

RawOutputs Predictor::forwardRaw(const std::vector<float>& chw, int H, int W) {
    NN_CHECK(loaded(), "yolo: no model loaded");
    NN_CHECK((int64_t)chw.size() == (int64_t)3 * H * W, "yolo: input is not [3, %d, %d]", H, W);
    Model& m = impl_->m;
    const Hparams& hp = m.w.hp();
    std::vector<float> hwc(chw.size());
    const size_t plane = (size_t)H * W;
    for (size_t i = 0; i < plane; ++i)
        for (int c = 0; c < 3; ++c) hwc[i * 3 + c] = chw[c * plane + i];
    m.arena.reserve(m.planArena(H, W));
    const uint64_t cap = m.arena.capacity();
    RawOutputs r;
    {
        vk::ArenaScope scope(m.arena);
        Tensor img = nn::arena_tensor(m.arena, DType::F32, H, W, 3, 1, 3);
        nn::tensor_from_host(img, hwc.data(), (int64_t)hwc.size());
        const HeadOutputs ho = m.forward(img, H, W);
        r.anchors = ho.anchors;
        r.hp = ho.hp;
        r.wp = ho.wp;
        r.boxes.resize((size_t)ho.anchors * 4);
        r.scores.resize((size_t)ho.anchors * hp.nc);
        r.coeff.resize((size_t)ho.anchors * hp.nm);
        r.protos.resize((size_t)ho.hp * ho.wp * hp.nm);
        nn::tensor_to_host(ho.boxes, r.boxes.data(), (int64_t)r.boxes.size());
        nn::tensor_to_host(ho.scores, r.scores.data(), (int64_t)r.scores.size());
        nn::tensor_to_host(ho.coeff, r.coeff.data(), (int64_t)r.coeff.size());
        nn::tensor_to_host(ho.protos, r.protos.data(), (int64_t)r.protos.size());
    }
    NN_CHECK(m.arena.capacity() == cap,
             "yolo: the arena grew from %.0f to %.0f MB mid-pass; planArena is wrong",
             (double)cap / 1e6, (double)m.arena.capacity() / 1e6);
    NN_LOG_INFO("[yolo] arena peak %.0f of %.0f MB\n", (double)m.arena.highWater() / 1e6,
                (double)cap / 1e6);
    return r;
}

}  // namespace yolo
