#include "ssnet/model/Network.h"

#include "nn/Ops.h"
#include "nn/core/Error.h"
#include "nn/core/Log.h"
#include "nn/core/Parallel.h"
#include "nn/io/WeightPack.h"

#include <algorithm>
#include <cmath>
#include <regex>
#include <sstream>

namespace ssnet {
namespace {

using nn::DType;
using nn::Tensor;
namespace vk = nn::vk;

constexpr int kGroups = 8;   // every GroupNorm: 8 per conv group, and no conv is grouped
constexpr float kEps = 1e-5f;

Tensor take(vk::Arena& a, int64_t rows, int64_t cols) {
    return nn::arena_tensor(a, DType::F32, rows, cols);
}
Tensor map(vk::Arena& a, int64_t h, int64_t w, int64_t c) {
    return nn::arena_tensor(a, DType::F32, h, w, c, 1, 3);
}

// A pack tensor on its way to the device, f16 halves or f32 values.
struct Host {
    std::vector<int64_t> shape;
    bool f16 = false;
    std::vector<uint16_t> h;
    std::vector<float> f;
};

// ConvTranspose2d's [Cin, Cout, p, p] as conv_transpose_patch's [Cout*p*p, Cin].
template <class T>
std::vector<T> transpose_patch(const std::vector<T>& in, int64_t ci, int64_t co, int64_t taps) {
    std::vector<T> out(in.size());
    for (int64_t i = 0; i < ci; ++i)
        for (int64_t o = 0; o < co; ++o)
            for (int64_t k = 0; k < taps; ++k)
                out[(size_t)((o * taps + k) * ci + i)] = in[(size_t)((i * co + o) * taps + k)];
    return out;
}

// Input channels [c0, c0 + n) of a [co, ci, taps] conv weight.
template <class T>
std::vector<T> in_channels(const std::vector<T>& in, int64_t co, int64_t ci, int64_t taps,
                           int64_t c0, int64_t n) {
    std::vector<T> out((size_t)(co * n * taps));
    for (int64_t o = 0; o < co; ++o)
        std::copy(in.begin() + (o * ci + c0) * taps, in.begin() + (o * ci + c0 + n) * taps,
                  out.begin() + o * n * taps);
    return out;
}

// Each axis's angles over the patch grid's centres in [-1, 1], y first, then
// repeated for the second half of the head (rotate-half pairing).
Tensor frequencies(vk::Arena& arena, int gh, int gw, const std::vector<float>& periods) {
    const int quarter = (int)periods.size(), half = 2 * quarter;
    std::vector<float> host((size_t)gh * gw * half * 2);
    for (int y = 0; y < gh; ++y)
        for (int x = 0; x < gw; ++x)
            for (int i = 0; i < half; ++i) {
                const float c = i < quarter ? 2.0f * (y + 0.5f) / gh - 1.0f
                                            : 2.0f * (x + 0.5f) / gw - 1.0f;
                const float a = 6.283185307179586f * c / periods[(size_t)(i % quarter)];
                const size_t at = (((size_t)y * gw + x) * half + i) * 2;
                host[at] = std::cos(a);
                host[at + 1] = std::sin(a);
            }
    Tensor t = take(arena, (int64_t)gh * gw, half * 2);
    nn::tensor_from_host(t, host.data(), (int64_t)host.size());
    return t;
}

// The arena as forward() walks it: a bump pointer with rewinds. `scratch` is
// an op's own workspace, gone when it returns.
struct Tally {
    uint64_t head = 0, peak = 0;
    void floats(int64_t n) {
        head += vk::Arena::alignedBytes((uint64_t)n * 4);
        peak = std::max(peak, head);
    }
    void scratch(uint64_t bytes) { peak = std::max(peak, head + vk::Arena::alignedBytes(bytes)); }
    void conv(int64_t positions, int64_t ci, int k) {
        if (k > 1) scratch(nn::conv2d_im2col_bytes(positions, ci * k * k));
    }
    void gn(int64_t positions, int64_t c) {
        scratch(nn::group_norm_scratch_bytes(positions, c, kGroups));
    }
};

}  // namespace

void Network::load(const std::string& path) {
    release();
    const nn::WeightPack pack(path);
    const std::string t = pack.meta("task");
    NN_CHECK(t == "geometry" || t == "masks",
             "'%s' is a Spirula weight pack of task '%s', not geometry or masks", path.c_str(),
             t.c_str());
    NN_CHECK(pack.meta("format") == "3",
             "'%s' is a version-%s Spirula model; this build reads version 3", path.c_str(),
             pack.meta("format").c_str());
    NN_CHECK(pack.meta("refiner").empty(),
             "'%s' is a fast-mode refiner pack; load it as the model, not as its base",
             path.c_str());
    task = t == "geometry" ? Task::Geometry : Task::Masks;
    size = pack.meta("size");

    auto shape = [&](const std::string& n) -> const std::vector<int64_t>& {
        NN_CHECK(pack.has(n), "'%s' has no tensor %s", path.c_str(), n.c_str());
        return pack.entry(n).shape;
    };
    outputs.clear();
    channels = 0;
    std::istringstream list(pack.meta("outputs"));
    for (std::string item; list >> item;) {
        const size_t colon = item.find(':');
        Output o;
        o.name = item.substr(0, colon);
        o.channels = colon == std::string::npos ? 1 : std::atoi(item.c_str() + colon + 1);
        o.first = channels;
        NN_CHECK(!o.name.empty() && o.channels > 0, "'%s' lists a bad output '%s'",
                 path.c_str(), item.c_str());
        channels += o.channels;
        outputs.push_back(o);
    }
    NN_CHECK(!outputs.empty() && shape("head.weight")[0] == channels,
             "'%s' lists %d output channels but its head has %lld", path.c_str(), channels,
             (long long)shape("head.weight")[0]);

    dim = (int)shape("vit.cls_token").back();
    prefix = 1 + (int)shape("vit.storage_tokens")[1];
    patch = (int)shape("vit.patch_embed.proj.weight")[2];
    periods = pack.read("vit.rope_embed.periods").data;
    head_dim = 4 * (int)periods.size();
    heads = head_dim > 0 ? dim / head_dim : 0;
    depth = 0;
    while (pack.has("vit.blocks." + std::to_string(depth) + ".norm1.weight")) ++depth;
    for (int i = 0; i < 4; ++i) out_ch[i] = (int)shape("proj." + std::to_string(i) + ".weight")[0];
    features = (int)shape("rn.0.weight")[0];
    neck = (int)shape("neck.0.weight")[0];
    fine = (int)shape("d_full.0.weight")[0];
    scale_head = pack.has("scale_head.0.weight");
    NN_CHECK(patch == 16 && heads > 0 && heads * head_dim == dim && depth >= 4 &&
                 depth % 4 == 0 && shape("d_full.0.weight")[1] == 5 &&
                 shape("resize.0.weight")[2] == 4 && shape("resize.1.weight")[2] == 2 &&
                 shape("up_half.0.weight")[1] == neck + 2 * fine &&
                 shape("fine.0.weight")[1] == 3 * fine &&
                 scale_head == (task == Task::Geometry),
             "'%s' is not laid out as a Spirula model (dim %d, depth %d, patch %d)",
             path.c_str(), dim, depth, patch);

    // Decoded on every core, staged in order.
    std::vector<std::string> names;
    for (const std::string& n : pack.names())
        if (n != "vit.mask_token" && n != "vit.rope_embed.periods") names.push_back(n);
    std::vector<Host> got(names.size());
    nn::parallel_for((int64_t)names.size(), [&](int64_t lo, int64_t hi) {
        for (int64_t i = lo; i < hi; ++i) {
            const nn::WeightPack::Entry& e = pack.entry(names[(size_t)i]);
            Host& h = got[(size_t)i];
            h.shape = e.shape;
            h.f16 = e.f16;
            if (e.f16) h.h = pack.read_f16(names[(size_t)i]);
            else h.f = pack.read(names[(size_t)i]).data;
        }
    });
    auto stage = [&](const std::string& n, std::vector<int64_t> s, Host& h) {
        if (h.f16) w.stage_f16(n, std::move(s), std::move(h.h));
        else w.stage(n, std::move(s), std::move(h.f), false);
    };
    for (size_t i = 0; i < names.size(); ++i) {
        const std::string& n = names[i];
        Host& h = got[i];
        const std::vector<int64_t> s = h.shape;
        if (n == "resize.0.weight" || n == "resize.1.weight") {
            const int64_t taps = s[2] * s[3];
            if (h.f16) h.h = transpose_patch(h.h, s[0], s[1], taps);
            else h.f = transpose_patch(h.f, s[0], s[1], taps);
            stage(n, {s[1] * taps, s[0]}, h);
        } else if (n == "up_half.0.weight" || n == "fine.0.weight") {
            // The concat [upsampled, skip] is two convs summed in place.
            const std::string p = n.substr(0, n.size() - 7);
            const int64_t first = n[0] == 'u' ? neck : 2 * fine, taps = s[2] * s[3];
            Host a, b;
            a.f16 = b.f16 = h.f16;
            if (h.f16) {
                a.h = in_channels(h.h, s[0], s[1], taps, 0, first);
                b.h = in_channels(h.h, s[0], s[1], taps, first, s[1] - first);
            } else {
                a.f = in_channels(h.f, s[0], s[1], taps, 0, first);
                b.f = in_channels(h.f, s[0], s[1], taps, first, s[1] - first);
            }
            stage(p + ".y.weight", {s[0], first, s[2], s[3]}, a);
            stage(p + ".f.weight", {s[0], s[1] - first, s[2], s[3]}, b);
        } else if (n == "up_half.0.bias" || n == "fine.0.bias") {
            stage(n.substr(0, n.size() - 5) + ".y.bias", s, h);
        } else {
            stage(n, s, h);
        }
    }
    w.upload("ssnet-weights");
    loaded = true;
    NN_LOG_INFO("[ssnet] %s: %s, ViT dim %d depth %d, %d outputs, %.1f MB on device\n",
                path.c_str(), t.c_str(), dim, depth, channels, (double)w.deviceBytes() / 1e6);
}

void Network::loadRefiner(const std::string& path) {
    NN_CHECK(loaded, "ssnet: load the model before its refiner");
    refiner.w.release();
    refiner.loaded = false;
    const nn::WeightPack pack(path);
    const std::string variant = pack.meta("refiner"), t = pack.meta("task");
    NN_CHECK(!variant.empty(), "'%s' is not a Spirula refiner pack", path.c_str());
    const char* own = task == Task::Geometry ? "geometry" : "masks";
    NN_CHECK(t == own && pack.meta("size") == size && pack.meta("format") == "3",
             "'%s' refines a %s %s model, not this %s %s one", path.c_str(), t.c_str(),
             pack.meta("size").c_str(), own, size.c_str());
    // Other heads read probabilities, unit normals or rays: same shapes, other inputs.
    NN_CHECK(std::regex_match(variant, std::regex("half_[0-9]+x[0-9]+(_dpt[0-9]+)?")),
             "'%s' is a '%s' refiner; this build runs half_<width>x<depth>[_dpt<n>] ones",
             path.c_str(), variant.c_str());

    Refiner& r = refiner;
    r.widths.clear();
    // Geometry corrects normals, log distance and its masks, never the rays.
    r.guide_first = 0;
    if (task == Task::Geometry) {
        NN_CHECK(outputs.size() >= 3 && outputs[0].name == "rays" && outputs[1].name == "normal" &&
                     outputs[2].name == "logd",
                 "ssnet: a geometry pack without rays, normal and logd first cannot be refined");
        r.guide_first = 3;
    }
    r.guide = channels - r.guide_first;
    r.projected = pack.has("project.weight") ? (int)pack.entry("project.weight").shape[0] : 0;
    r.inputs = 12 + r.guide + r.projected;
    int i = 0, cin = r.inputs;
    for (;; i += 2) {
        const std::string n = std::to_string(i) + ".weight";
        NN_CHECK(pack.has(n), "'%s' has no tensor %s", path.c_str(), n.c_str());
        const std::vector<int64_t>& s = pack.entry(n).shape;
        NN_CHECK(s.size() == 4 && s[1] == cin && s[2] == s[3] && (s[2] == 3 || s[2] == 1),
                 "'%s': %s is not a conv over %d channels", path.c_str(), n.c_str(), cin);
        if (s[2] == 1) break;
        r.widths.push_back((int)s[0]);
        cin = (int)s[0];
    }
    const std::string last = std::to_string(i);
    NN_CHECK(!r.widths.empty() && pack.entry(last + ".weight").shape[0] == 4 * r.guide &&
                 (!r.projected || pack.entry("project.weight").shape[1] == 2 * fine),
             "'%s' is not laid out as a refiner of this %d-channel model", path.c_str(),
             channels);

    auto f32 = [&](const std::string& n) { return pack.read(n).data; };
    for (size_t k = 0; k < r.widths.size(); ++k) {
        const std::string n = std::to_string(2 * k);
        r.w.stage(n + ".weight", pack.entry(n + ".weight").shape, f32(n + ".weight"), false);
        r.w.stage(n + ".bias", {r.widths[k]}, f32(n + ".bias"), false);
    }
    if (r.projected) {
        r.w.stage("project.weight", {r.projected, 2 * fine}, f32("project.weight"), false);
        r.w.stage("project.bias", {r.projected}, f32("project.bias"), false);
    }
    // PixelShuffle's rows are channel * 4 + tap; zero rows leave the rays alone.
    const int64_t width = r.widths.back(), first = (int64_t)r.guide_first * 4;
    const std::vector<float> ow = f32(last + ".weight"), ob = f32(last + ".bias");
    std::vector<float> wfull((size_t)channels * 4 * width, 0.0f), bfull((size_t)channels * 4, 0.0f);
    std::copy(ow.begin(), ow.end(), wfull.begin() + first * width);
    std::copy(ob.begin(), ob.end(), bfull.begin() + first);
    r.w.stage("out.weight", {(int64_t)channels * 4, width}, std::move(wfull), false);
    r.w.stage("out.bias", {(int64_t)channels * 4}, std::move(bfull), false);
    r.w.stage("out.zero", {channels}, std::vector<float>((size_t)channels, 0.0f), false);
    // Normals less the forward axis, and logits scaled by 0.1 to RGB's range.
    std::vector<float> scale((size_t)channels, 0.1f), shift((size_t)channels, 0.0f);
    if (task == Task::Geometry) {
        std::fill(scale.begin(), scale.begin() + 7, 1.0f);
        shift[5] = -1.0f;
    }
    r.w.stage("guide.scale", {channels}, std::move(scale), false);
    r.w.stage("guide.shift", {channels}, std::move(shift), false);
    r.w.upload("ssnet-refiner");
    r.loaded = true;
    NN_LOG_INFO("[ssnet] %s: %s refiner, %zu convs of %d, %d projected\n", path.c_str(),
                variant.c_str(), r.widths.size(), r.widths[0], r.projected);
}

void Network::release() {
    w.release();
    refiner.w.release();
    refiner.loaded = false;
    arena.release();
    loaded = false;
}

void Network::conv(const Tensor& out, const Tensor& in, const std::string& name, int k,
                   int stride, const Tensor& residual, bool bias, bool relu) {
    nn::ConvOpts o;
    o.stride_y = o.stride_x = stride;
    o.pad_y = o.pad_x = k / 2;
    if (bias) o.bias = get(name + ".bias");
    o.residual = residual;
    o.act = relu ? nn::Act::Relu : nn::Act::None;
    o.direct = true;
    nn::conv2d(arena, out, in, get(name + ".weight"), k, k, o);
}

void Network::conv_gn(const Tensor& out, const Tensor& in, const std::string& name, int stride,
                      bool gelu) {
    conv(out, in, name, 3, stride);
    nn::group_norm(arena, out, out, get(name + ".norm.weight"), get(name + ".norm.bias"),
                   kGroups, kEps, gelu ? nn::Act::GeluErf : nn::Act::None);
}

void Network::block(int b, const Tensor& x, const Tensor& freqs) {
    vk::ArenaScope scope(arena);
    const std::string p = "vit.blocks." + std::to_string(b);
    const int64_t n = x.rows(), d = x.cols();
    nn::LinearOpts lo;
    Tensor t = take(arena, n, d);
    nn::layer_norm(t, x, get(p + ".norm1.weight"), get(p + ".norm1.bias"), kEps);
    {
        vk::ArenaScope s(arena);
        Tensor qkv = take(arena, n, 3 * d), att = take(arena, n, d);
        lo.bias = get(p + ".attn.qkv.bias");
        nn::linear(qkv, t, get(p + ".attn.qkv.weight"), lo);
        // The class and storage tokens are not rotated.
        const Tensor q = qkv.offsetElems((int64_t)prefix * 3 * d).view(n - prefix, 3 * d);
        nn::rope(q, freqs, heads, head_dim, n - prefix, 1, 3 * d, true);
        nn::rope(q.offsetElems(d), freqs, heads, head_dim, n - prefix, 1, 3 * d, true);
        nn::AttnOpts o;
        o.n_heads = heads;
        o.head_dim = head_dim;
        o.q_stride = o.k_stride = o.v_stride = 3 * d;
        o.arena = &arena;
        // Every block: against the reference, fp16 P @ V moves no output more
        // than the fp16 GEMM operands already do, and halves attention's time.
        o.allow_fp16_pv = true;
        nn::attention(att, qkv, qkv.offsetElems(d), qkv.offsetElems(2 * d), n, n, o);
        lo.bias = get(p + ".attn.proj.bias");
        nn::linear(t, att, get(p + ".attn.proj.weight"), lo);
    }
    nn::mul(t, t, get(p + ".ls1.gamma"));
    nn::add(x, x, t);
    nn::layer_norm(t, x, get(p + ".norm2.weight"), get(p + ".norm2.bias"), kEps);
    {
        vk::ArenaScope s(arena);
        const Tensor fc1 = get(p + ".mlp.fc1.weight");
        Tensor hidden = take(arena, n, fc1.shape[0]);
        lo.bias = get(p + ".mlp.fc1.bias");
        lo.act = nn::Act::GeluErf;
        nn::linear(hidden, t, fc1, lo);
        lo.bias = get(p + ".mlp.fc2.bias");
        lo.act = nn::Act::None;
        nn::linear(t, hidden, get(p + ".mlp.fc2.weight"), lo);
    }
    nn::mul(t, t, get(p + ".ls2.gamma"));
    nn::add(x, x, t);
}

void Network::encode(const Tensor& vit, const Tensor (&taps)[4], const Tensor& cls) {
    vk::ArenaScope scope(arena);
    const int gh = (int)vit.shape[0] / patch, gw = (int)vit.shape[1] / patch;
    const int64_t P = (int64_t)gh * gw, n = P + prefix;
    Tensor x = take(arena, n, dim);
    nn::copy(x.slice0(0, 1), get("vit.cls_token").view(1, dim));
    nn::copy(x.slice0(1, prefix - 1), get("vit.storage_tokens").view(prefix - 1, dim));
    {
        vk::ArenaScope s(arena);
        Tensor cols = take(arena, P, 3 * patch * patch);
        nn::patchify(cols, vit, patch);
        nn::LinearOpts lo;
        lo.bias = get("vit.patch_embed.proj.bias");
        nn::linear(x.slice0(prefix, P), cols, get("vit.patch_embed.proj.weight").asMatrix(), lo);
    }
    const Tensor freqs = frequencies(arena, gh, gw, periods);
    const Tensor nw = get("vit.norm.weight"), nb = get("vit.norm.bias");
    int tap = 0;
    for (int b = 0; b < depth; ++b) {
        block(b, x, freqs);
        // Blocks depth/4 - 1, depth/2 - 1, ..., depth - 1, patch tokens only.
        if ((b + 1) % (depth / 4) == 0)
            nn::layer_norm(taps[tap++], x.slice0(prefix, P), nw, nb, kEps);
    }
    nn::layer_norm(cls, x.slice0(0, 1), nw, nb, kEps);
}

// out = base + c2(relu(c1(relu(x)))): DPT's residual conv unit with base = x.
void Network::rcu(const Tensor& out, const Tensor& x, const Tensor& base, const std::string& p) {
    vk::ArenaScope scope(arena);
    Tensor a = map(arena, x.shape[0], x.shape[1], x.shape[2]);
    Tensor b = map(arena, x.shape[0], x.shape[1], x.shape[2]);
    nn::unary(a, x, nn::Act::Relu);
    conv(b, a, p + ".c1", 3, 1, {}, true, true);
    conv(out, b, p + ".c2", 3, 1, base);
}

// RefineNet fusion: (y + rcu1(skip)), rcu2, bilinear to `out`'s size, 1x1 + GN.
void Network::fuse(int i, const Tensor& out, const Tensor& y, const Tensor& skip) {
    vk::ArenaScope scope(arena);
    const std::string p = "fuse." + std::to_string(i);
    const int64_t C = skip.shape[2];
    Tensor x = map(arena, skip.shape[0], skip.shape[1], C);
    if (y.valid()) {
        nn::add(x, y, skip);
        rcu(x, skip, x, p + ".rcu1");
        rcu(x, x, x, p + ".rcu2");
    } else {
        rcu(x, skip, skip, p + ".rcu2");
    }
    Tensor up = map(arena, out.shape[0], out.shape[1], C);
    nn::resize_bilinear(up, x);
    conv(out, up, p + ".out", 1);
    nn::group_norm(arena, out, out, get(p + ".out.norm.weight"), get(p + ".out.norm.bias"),
                   kGroups, kEps, nn::Act::None);
}

void Network::dpt(const Tensor& vit, const Tensor& y64, const Tensor& scale) {
    vk::ArenaScope scope(arena);
    const int64_t gh = vit.shape[0] / patch, gw = vit.shape[1] / patch, P = gh * gw;
    const int64_t lh[4] = {4 * gh, 2 * gh, gh, (gh + 1) / 2};
    const int64_t lw[4] = {4 * gw, 2 * gw, gw, (gw + 1) / 2};
    Tensor ls[4];
    for (int i = 0; i < 4; ++i) ls[i] = map(arena, lh[i], lw[i], features);
    {
        vk::ArenaScope s(arena);
        Tensor taps[4];
        for (Tensor& t : taps) t = take(arena, P, dim);
        Tensor cls = take(arena, 1, dim);
        encode(vit, taps, cls);
        if (scale.valid()) {
            const Tensor w0 = get("scale_head.0.weight");
            Tensor hidden = take(arena, 1, w0.shape[0]);
            nn::LinearOpts lo;
            lo.bias = get("scale_head.0.bias");
            lo.act = nn::Act::GeluErf;
            nn::linear(hidden, cls, w0, lo);
            lo.bias = get("scale_head.2.bias");
            lo.act = nn::Act::None;
            nn::linear(scale.view(1, 1), hidden, get("scale_head.2.weight"), lo);
        }
        for (int i = 0; i < 4; ++i) {
            vk::ArenaScope si(arena);
            const std::string n = std::to_string(i);
            Tensor p = map(arena, gh, gw, out_ch[i]);
            conv(p, taps[i].view(gh, gw, dim), "proj." + n, 1);
            Tensor r = p;
            if (i != 2) r = map(arena, lh[i], lw[i], out_ch[i]);
            if (i < 2)
                nn::conv_transpose_patch(arena, r, p, get("resize." + n + ".weight"),
                                         get("resize." + n + ".bias"), i == 0 ? 4 : 2);
            else if (i == 3)
                conv(r, p, "resize.3", 3, 2);
            conv(ls[i], r, "rn." + n, 3, 1, {}, false);
        }
    }
    Tensor y2 = map(arena, lh[2], lw[2], features);
    fuse(3, y2, {}, ls[3]);
    Tensor y1 = map(arena, lh[1], lw[1], features);
    fuse(2, y1, y2, ls[2]);
    Tensor y0 = map(arena, lh[0], lw[0], features);
    fuse(1, y0, y1, ls[1]);
    Tensor yf = map(arena, 2 * lh[0], 2 * lw[0], features);
    fuse(0, yf, y0, ls[0]);
    Tensor nk = map(arena, 2 * lh[0], 2 * lw[0], neck);
    conv_gn(nk, yf, "neck.0");
    nn::resize_bilinear(y64, nk);
}

void Network::forward(const Tensor& vit, const Tensor& detail, const Tensor& raw,
                      const Tensor& scale, const Tensor& features) {
    NN_CHECK(loaded, "ssnet: no model loaded");
    vk::ArenaScope scope(arena);
    const int64_t h = detail.shape[0], wd = detail.shape[1];
    const int64_t h2 = (h + 1) / 2, w2 = (wd + 1) / 2;
    Tensor f1 = map(arena, h, wd, fine);
    {
        vk::ArenaScope s(arena);
        Tensor t = map(arena, h, wd, fine);
        conv_gn(t, detail, "d_full.0");
        conv_gn(f1, t, "d_full.2");
    }
    Tensor yh = map(arena, h2, w2, 2 * fine);
    {
        vk::ArenaScope s(arena);
        Tensor f2 = map(arena, h2, w2, 2 * fine);
        {
            vk::ArenaScope s2(arena);
            Tensor t = map(arena, h2, w2, 2 * fine);
            conv_gn(t, f1, "d_half.0", 2);
            conv_gn(f2, t, "d_half.2");
        }
        Tensor y = map(arena, h2, w2, neck);
        dpt(vit, y, scale);
        Tensor t = map(arena, h2, w2, 2 * fine);
        conv(t, y, "up_half.0.y", 3);
        conv(t, f2, "up_half.0.f", 3, 1, t, false);
        nn::group_norm(arena, t, t, get("up_half.0.norm.weight"), get("up_half.0.norm.bias"),
                       kGroups, kEps, nn::Act::GeluErf);
        conv_gn(yh, t, "up_half.2");
    }
    Tensor up = map(arena, h, wd, 2 * fine), g = map(arena, h, wd, 2 * fine);
    nn::resize_bilinear(up, yh);
    conv(g, up, "fine.0.y", 3);
    conv(g, f1, "fine.0.f", 3, 1, g, false);
    nn::group_norm(arena, g, g, get("fine.0.norm.weight"), get("fine.0.norm.bias"), kGroups,
                   kEps, nn::Act::GeluErf);
    const Tensor& f = features.valid() ? features : up;   // `up` is spent by now
    conv_gn(f, g, "fine.2");
    conv(raw, f, "head", 1);
}

void Network::forwardHalf(const Tensor& vit, const Tensor& detail, const Tensor& pixels,
                          const Tensor& raw, const Tensor& scale) {
    NN_CHECK(loaded && refiner.loaded, "ssnet: no refiner loaded");
    const Refiner& r = refiner;
    const int64_t h2 = detail.shape[0], w2 = detail.shape[1], n2 = h2 * w2, C = channels;
    const int64_t h = raw.shape[0], wd = raw.shape[1], hp = 2 * h2, wp = 2 * w2;
    NN_CHECK(h <= hp && wd <= wp && h + 1 >= hp && wd + 1 >= wp && pixels.numel() == n2 * 12,
             "ssnet: a %lldx%lld head from a %lldx%lld half-size pass", (long long)wd,
             (long long)h, (long long)w2, (long long)h2);
    vk::ArenaScope scope(arena);
    Tensor coarse = map(arena, h2, w2, C);
    Tensor x = map(arena, h2, w2, r.inputs);
    {
        vk::ArenaScope s(arena);
        Tensor feat = map(arena, h2, w2, 2 * fine);
        forward(vit, detail, coarse, scale, feat);
        Tensor g = take(arena, n2, C);
        nn::mul(g, coarse.view(n2, C), r.w.get("guide.scale"));
        nn::add(g, g, r.w.get("guide.shift"));
        nn::strided_copy(x, pixels, n2, 12, 12, r.inputs);
        nn::strided_copy(x.offsetElems(12), g.offsetElems(r.guide_first), n2, r.guide, C,
                         r.inputs);
        if (r.projected) {
            Tensor p = take(arena, n2, r.projected);
            nn::LinearOpts lo;
            lo.bias = r.w.get("project.bias");
            nn::linear(p, feat.view(n2, 2 * fine), r.w.get("project.weight"), lo);
            nn::strided_copy(x.offsetElems(12 + r.guide), p, n2, r.projected, r.projected,
                             r.inputs);
        }
    }
    const int widest = *std::max_element(r.widths.begin(), r.widths.end());
    Tensor ping = map(arena, h2, w2, widest), pong = map(arena, h2, w2, widest);
    Tensor in = x;
    for (size_t k = 0; k < r.widths.size(); ++k) {
        const std::string n = std::to_string(2 * k);
        const Tensor out = (k % 2 ? pong : ping).view(h2, w2, r.widths[k]);
        nn::ConvOpts o;
        o.pad_y = o.pad_x = 1;
        o.bias = r.w.get(n + ".bias");
        o.act = nn::Act::GeluErf;
        o.direct = true;
        nn::conv2d(arena, out, in, r.w.get(n + ".weight"), 3, 3, o);
        in = out;
    }
    // Odd sides: the far edge was replicated, and its row or column is cut here.
    const bool crop = h != hp || wd != wp;
    Tensor full = crop ? map(arena, hp, wp, C) : raw;
    Tensor delta = map(arena, hp, wp, C);
    nn::conv_transpose_patch(arena, delta, in, r.w.get("out.weight"), r.w.get("out.zero"), 2,
                             nn::Act::None, r.w.get("out.bias"));
    nn::resize_bilinear(full, coarse);
    nn::add(full, full, delta);
    if (crop) nn::strided_copy(raw, full, h, wd * C, wp * C, wd * C);
}

uint64_t Network::planArena(int he, int we, int h, int wd) const {
    const int64_t gh = he / patch, gw = we / patch, P = gh * gw, n = P + prefix;
    const int64_t HW = (int64_t)h * wd, HW2 = (int64_t)((h + 1) / 2) * ((wd + 1) / 2);
    const int64_t lp[4] = {16 * P, 4 * P, P, ((gh + 1) / 2) * ((gw + 1) / 2)};
    const int64_t F = features, f2c = 2 * fine;
    Tally t;

    t.floats(HW * fine);                                     // f1
    const uint64_t after_f1 = t.head;
    t.floats(HW * fine);                                     // d_full
    t.conv(HW, 5, 3);
    t.conv(HW, fine, 3);
    t.gn(HW, fine);
    t.head = after_f1;
    t.floats(HW2 * f2c);                                     // yh
    const uint64_t after_yh = t.head;
    t.floats(HW2 * f2c);                                     // f2
    const uint64_t after_f2 = t.head;
    t.floats(HW2 * f2c);                                     // d_half
    t.conv(HW2, fine, 3);
    t.conv(HW2, f2c, 3);
    t.gn(HW2, f2c);
    t.head = after_f2;
    t.floats(HW2 * neck);                                    // y
    const uint64_t after_y = t.head;

    for (int i = 0; i < 4; ++i) t.floats(lp[i] * F);         // dpt: the four levels
    const uint64_t after_ls = t.head;
    t.floats(4 * P * dim);                                   // taps
    t.floats(dim);                                           // cls
    const uint64_t after_cls = t.head;
    t.floats(n * dim);                                       // encode: tokens
    const uint64_t after_x = t.head;
    t.floats(P * 3 * patch * patch);                         // patchify
    t.head = after_x;
    t.floats(P * head_dim);                                  // frequencies
    t.floats(n * dim);                                       // block: t
    const uint64_t in_block = t.head;
    nn::AttnOpts o;
    o.n_heads = heads;
    o.head_dim = head_dim;
    o.q_stride = o.k_stride = o.v_stride = 3 * dim;
    t.floats(4 * n * dim);                                   // qkv, att
    t.scratch(nn::attention_scratch_bytes(n, n, o));
    t.head = in_block;
    t.floats(n * 4 * dim);                                   // the MLP's hidden
    t.head = after_cls;
    t.floats(128);                                           // scale head
    t.head = after_cls;
    for (int i = 0; i < 4; ++i) {
        const int64_t taps = i == 0 ? 16 : i == 1 ? 4 : 1;
        t.floats(P * out_ch[i]);                             // proj
        if (i != 2) t.floats(lp[i] * out_ch[i]);             // resize
        if (i < 2) t.scratch((uint64_t)P * out_ch[i] * taps * 4);
        if (i == 3) t.conv(lp[3], out_ch[3], 3);
        t.conv(lp[i], out_ch[i], 3);                         // rn
        t.head = after_cls;
    }
    t.head = after_ls;
    const int64_t outs[4] = {64 * P, 16 * P, 4 * P, P};      // fuse i's output
    for (int i = 3; i >= 0; --i) {
        t.floats(outs[i] * F);
        const uint64_t kept = t.head;
        t.floats(lp[i] * F);                                 // x
        const uint64_t after_x = t.head;
        t.floats(lp[i] * F);                                 // the unit's a and b
        t.floats(lp[i] * F);
        t.conv(lp[i], F, 3);
        t.head = after_x;
        t.floats(outs[i] * F);                               // the upsample
        t.gn(outs[i], F);
        t.head = kept;
    }
    t.floats(64 * P * neck);                                 // neck
    t.conv(64 * P, F, 3);
    t.gn(64 * P, neck);

    t.head = after_y;
    t.floats(HW2 * f2c);                                     // up_half
    t.conv(HW2, neck, 3);
    t.conv(HW2, f2c, 3);
    t.gn(HW2, f2c);
    t.head = after_yh;
    t.floats(2 * HW * f2c);                                  // up, g
    t.conv(HW, f2c, 3);
    t.conv(HW, fine, 3);
    t.gn(HW, f2c);
    return t.peak;
}

uint64_t Network::planRefine(int h2, int w2, int h, int wd) const {
    const Refiner& r = refiner;
    const int64_t n2 = (int64_t)h2 * w2, hpwp = 4 * n2, C = channels;
    Tally t;
    t.floats(n2 * C);                                        // coarse
    t.floats(n2 * r.inputs);                                 // x
    const uint64_t after_x = t.head;
    t.floats(n2 * 2 * fine);                                 // feat
    t.floats(n2 * C);                                        // g
    t.floats(n2 * r.projected);
    t.head = after_x;
    const int widest = *std::max_element(r.widths.begin(), r.widths.end());
    t.floats(n2 * widest);                                   // ping, pong
    t.floats(n2 * widest);
    int cin = r.inputs;
    for (int c : r.widths) {
        t.conv(n2, cin, 3);
        cin = c;
    }
    if (h != 2 * h2 || wd != 2 * w2) t.floats(hpwp * C);     // full
    t.floats(hpwp * C);                                      // delta
    t.scratch((uint64_t)hpwp * C * 4);                       // conv_transpose_patch's
    return t.peak;
}

uint64_t Network::planHalfArena(int he, int we, int h2, int w2, int h, int wd) const {
    // forward() runs on top of coarse, x and feat.
    const int64_t n2 = (int64_t)h2 * w2;
    Tally t;
    t.floats(n2 * channels);
    t.floats(n2 * refiner.inputs);
    t.floats(n2 * 2 * fine);
    return std::max(t.head + planArena(he, we, h2, w2), planRefine(h2, w2, h, wd));
}

}  // namespace ssnet
