// Spirula geometry / masks packs on the inference layer: identification, the
// arena plan against what a pass really uses, and sane maps at several sizes.
// The network's numbers are checked against the training code elsewhere; the
// weights are not in the tree.
//
//   ./build_vulkan/ssnet_test                    # SKIP: no pack given
//   ./build_vulkan/ssnet_test --model FILE.sswp [--image IMG] [--repeat N]
//   ./build_vulkan/ssnet_test --model BASE.sswp --refiner HEAD.sswp   # fast mode
//   SS_SSNET_DUMP=/tmp/ours ./build_vulkan/ssnet_test --model F --image IMG
//   ./build_vulkan/ssnet_test --model F --dump DIR IMG...   # DIR/<image>.npy, the raw head

#include "ssnet/Ssnet.h"

#include "nn/core/Error.h"
#include "nn/core/Log.h"
#include "nn/io/Fetch.h"
#include "nn/io/Image.h"
#include "nn/io/Resize.h"
#include "nn/vk/Stream.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#include "nn/io/StageDump.h"

namespace {

int g_failures = 0;

void check(bool ok, const char* what) {
    std::printf("  %s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_failures;
}

// A smooth gradient with a few edges: enough structure for finite, varied maps.
std::vector<float> synthetic(int w, int h) {
    std::vector<float> rgb((size_t)w * h * 3);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            float* p = &rgb[((size_t)y * w + x) * 3];
            const float u = (x + 0.5f) / w, v = (y + 0.5f) / h;
            p[0] = u;
            p[1] = v;
            p[2] = ((x / 37 + y / 29) & 1) ? 0.8f : 0.2f;
        }
    return rgb;
}

// PIL's bilinear filter at a 2x shrink is the tent [1, 3, 3, 1] / 8 on each
// axis, which is what torch's antialias=True computes too.
void test_resize() {
    std::printf("resize_rgb_bilinear\n");
    const int w = 64, h = 48;
    const std::vector<float> rgb = synthetic(w, h);
    const std::vector<float> half = nn::resize_rgb_bilinear(rgb.data(), w, h, w / 2, h / 2);
    const float tent[4] = {0.125f, 0.375f, 0.375f, 0.125f};
    double worst = 0;
    for (int y = 1; y < h / 2 - 1; ++y)
        for (int x = 1; x < w / 2 - 1; ++x)
            for (int c = 0; c < 3; ++c) {
                double want = 0;
                for (int dy = 0; dy < 4; ++dy)
                    for (int dx = 0; dx < 4; ++dx)
                        want += tent[dy] * tent[dx] *
                                rgb[((size_t)(2 * y - 1 + dy) * w + 2 * x - 1 + dx) * 3 + c];
                worst = std::fmax(worst, std::fabs(want - half[((size_t)y * (w / 2) + x) * 3 + c]));
            }
    check(worst < 1e-5, "a 2x shrink is the [1,3,3,1]/8 tent");
    const std::vector<float> same = nn::resize_rgb_bilinear(rgb.data(), w, h, w, h);
    check(same == rgb, "the same size is a copy");
}

// Each image's raw head at the working size (longest side 1008), [h, w, C].
void dump_heads(const std::string& path, const std::string& refiner, const std::string& dir,
                const std::vector<std::string>& images) {
    ssnet::Predictor p;
    p.load(path, refiner);
    std::filesystem::create_directories(dir);
    double total = 0;
    for (const std::string& image : images) {
        const nn::Image img = nn::load_image(image);
        NN_CHECK(!img.empty(), "cannot read '%s'", image.c_str());
        std::vector<float> rgb(img.data.size());
        for (size_t i = 0; i < rgb.size(); ++i) rgb[i] = img.data[i] / 255.0f;
        const double s = std::fmin(1.0, 1008.0 / std::max(img.width, img.height));
        const int w = std::max(1, (int)std::lround(img.width * s));
        const int h = std::max(1, (int)std::lround(img.height * s));
        const double t0 = nn::now_ms();
        const std::vector<float> raw = p.forward(rgb.data(), img.width, img.height, w, h);
        total += nn::now_ms() - t0;
        const std::string stem = std::filesystem::path(image).stem().string();
        nn::write_npy_f32(dir + "/" + stem + ".npy", raw.data(), {h, w, p.channels()});
    }
    std::printf("%s%s: %zu heads in %s, %.1f ms each\n", path.c_str(), p.fast() ? " (fast)" : "",
                images.size(), dir.c_str(), total / std::max<size_t>(1, images.size()));
}

// submitMasks against forward()'s maps thresholded here: they may differ only
// within rounding of a threshold. Picks out of channel order, one channel twice.
bool masks_match(ssnet::Predictor& p, const ssnet::Input& in, const std::vector<float>& raw) {
    const int C = p.channels();
    const std::vector<ssnet::MaskPick> picks = {
        {C - 1, 0.5f, true}, {0, 0.0f, false}, {0, 1.0f, false}};
    const std::vector<std::vector<uint8_t>> m = p.masks(p.submitMasks(in, picks));
    const size_t n = raw.size() / (size_t)C;
    if (m.size() != picks.size()) return false;
    for (size_t j = 0; j < picks.size(); ++j) {
        if (m[j].size() != n) return false;
        for (size_t i = 0; i < n; ++i) {
            const float v = raw[i * (size_t)C + (size_t)picks[j].channel];
            const bool on = picks[j].below ? v < picks[j].logit : v > picks[j].logit;
            if (m[j][i] != (on ? 255 : 0) && std::fabs(v - picks[j].logit) > 1e-4f) return false;
        }
    }
    return true;
}

// GeometryOptions::normal_bytes against geometry()'s float normals encoded as
// the geometry writer does: a level apart at most, on few values, unless the
// mask sits on its threshold.
bool normal_bytes_match(ssnet::Predictor& p, const std::vector<float>& rgb, int w, int h, int ow,
                        int oh, ssnet::GeometryOptions o, const ssnet::Geometry& g, size_t& off) {
    o.want_depth = false;
    o.normal_bytes = true;
    const ssnet::Geometry b = p.geometry(rgb.data(), w, h, ow, oh, o);
    off = 0;
    if (b.normal_bytes.size() != g.normal.size() || !b.normal.empty() || !b.mask.empty())
        return false;
    for (size_t i = 0; i < g.mask.size(); ++i)
        for (int c = 0; c < 3; ++c) {
            const float v = g.normal[i * 3 + c];
            const long want = g.mask[i] < 0.5f
                ? 0 : std::lround(std::fmin(255.0f, std::fmax(0.0f, 127.5f + 127.5f * v)));
            const long d = std::labs((long)b.normal_bytes[i * 3 + c] - want);
            if (d > 1 && std::fabs(g.mask[i] - 0.5f) > 1e-3f) return false;
            off += d != 0;
        }
    return off * 1000 <= g.normal.size();
}

void test_model(const std::string& path, const std::string& refiner, const std::string& image,
                int repeat) {
    const std::string named = refiner.empty() ? path : refiner;
    const nn::WeightsIdentity who = ssnet::identify(named);
    std::printf("%s: %s\n", named.c_str(),
                who.ids.empty() ? who.what.c_str() : ssnet::model_name(who.ids[0]));
    check(who.family, "identified as a Spirula pack");
    size_t n = 0;
    const nn::KnownWeights* known = ssnet::known_weights(n);
    const auto published = nn::find_known(known, n, nn::sha256_file(named));
    if (!published.empty())
        check(who.serves(published[0]->id), "its published hash names the id its metadata does");
    const bool geometry = ssnet::is_task(path, ssnet::Task::Geometry);
    check(geometry != ssnet::is_task(path, ssnet::Task::Masks), "one task");

    ssnet::Predictor p;
    p.load(path, refiner);
    check(p.loaded() && p.channels() > 0 && p.fast() == !refiner.empty(), "loads");

    struct Case { int w, h, ow, oh, tokens; };
    const Case cases[] = {
        {640, 480, 640, 480, 0},    {1920, 1080, 960, 540, 0}, {1008, 1008, 512, 512, 0},
        {333, 1001, 333, 1001, 0},  {97, 61, 97, 61, 0},       {1600, 1200, 1600, 1200, 1200},
    };
    for (const Case& c : cases) {
        char what[160];
        const std::vector<float> rgb = synthetic(c.w, c.h);
        ssnet::GeometryOptions o;
        o.max_tokens = c.tokens;
        const double t0 = nn::now_ms();
        if (geometry) {
            o.fx = o.fy = 0.8 * c.ow;
            const ssnet::Geometry g = p.geometry(rgb.data(), c.w, c.h, c.ow, c.oh, o);
            size_t kept = 0, finite = 0, unit = 0;
            for (size_t i = 0; i < g.mask.size(); ++i) {
                if (g.mask[i] < 0.5f) continue;
                ++kept;
                const float* n = &g.normal[i * 3];
                if (std::isfinite(g.depth[i]) && g.depth[i] > 0) ++finite;
                if (std::fabs(n[0] * n[0] + n[1] * n[1] + n[2] * n[2] - 1.0f) < 1e-3f) ++unit;
            }
            std::snprintf(what, sizeof what,
                          "%dx%d -> %dx%d: %zu of %zu kept, scale %.2f, median %.2f, %.0f ms",
                          c.w, c.h, c.ow, c.oh, kept, g.mask.size(), g.log_scale, g.median,
                          nn::now_ms() - t0);
            check(g.width == c.ow && g.height == c.oh && finite == kept && unit == kept &&
                      std::isfinite(g.log_scale),
                  what);
            size_t off = 0;
            const bool same = normal_bytes_match(p, rgb, c.w, c.h, c.ow, c.oh, o, g, off);
            std::snprintf(what, sizeof what,
                          "  encoded on the device, %zu of %zu values a level off", off,
                          g.normal.size());
            check(same, what);
        } else {
            const std::vector<float> raw = p.forward(rgb.data(), c.w, c.h, c.ow, c.oh, o);
            size_t finite = 0;
            for (float v : raw) finite += std::isfinite(v);
            std::snprintf(what, sizeof what, "%dx%d -> %dx%d: %d channels, %.0f ms", c.w, c.h,
                          c.ow, c.oh, p.channels(), nn::now_ms() - t0);
            check(raw.size() == (size_t)c.ow * c.oh * p.channels() && finite == raw.size(), what);
            check(masks_match(p, p.prepare(rgb.data(), c.w, c.h, c.ow, c.oh, o), raw),
                  "  thresholded on the device, the same masks");
        }
    }

    if (image.empty()) return;
    const nn::Image img = nn::load_image(image);
    NN_CHECK(!img.empty(), "cannot read '%s'", image.c_str());
    std::vector<float> rgb(img.data.size());
    for (size_t i = 0; i < rgb.size(); ++i) rgb[i] = img.data[i] / 255.0f;
    for (int r = 0; r < std::max(1, repeat); ++r) {
        const double t0 = nn::now_ms();
        if (geometry) {
            const ssnet::Geometry g = p.geometry(rgb.data(), img.width, img.height, img.width,
                                                 img.height, ssnet::GeometryOptions{});
            size_t kept = 0;
            for (float m : g.mask) kept += m >= 0.5f;
            std::printf("  %s: scale %.3f median %.3f, %.1f%% kept, %.0f ms\n", image.c_str(),
                        g.log_scale, g.median, 100.0 * kept / g.mask.size(), nn::now_ms() - t0);
        } else {
            const std::vector<float> raw =
                p.forward(rgb.data(), img.width, img.height, img.width, img.height);
            std::printf("  %s:", image.c_str());
            for (const ssnet::Output& o : p.outputs()) {
                size_t on = 0;
                for (size_t i = (size_t)o.first; i < raw.size(); i += (size_t)p.channels())
                    on += raw[i] > 0.0f;
                std::printf(" %s %.1f%%", o.name.c_str(),
                            100.0 * on / ((double)raw.size() / p.channels()));
            }
            std::printf(", %.0f ms\n", nn::now_ms() - t0);
        }
    }
}

}  // namespace

int main(int argc, char** argv) {
    std::vector<std::string> models, images;
    std::string image, refiner, dump;
    int repeat = 1;
    bool profile = false;   // with SS_PROFILE=1: per-kernel GPU time after the runs
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--model") && i + 1 < argc) models.push_back(argv[++i]);
        else if (!std::strcmp(argv[i], "--refiner") && i + 1 < argc) refiner = argv[++i];
        else if (!std::strcmp(argv[i], "--image") && i + 1 < argc) image = argv[++i];
        else if (!std::strcmp(argv[i], "--repeat") && i + 1 < argc) repeat = std::atoi(argv[++i]);
        else if (!std::strcmp(argv[i], "--profile")) profile = true;
        else if (!std::strcmp(argv[i], "--dump") && i + 1 < argc) dump = argv[++i];
        else if (argv[i][0] != '-') images.push_back(argv[i]);
    }
    if (!dump.empty()) {
        try {
            for (const std::string& m : models) dump_heads(m, refiner, dump, images);
        } catch (const std::exception& e) {
            std::printf("FAIL %s\n", e.what());
            return 1;
        }
        return 0;
    }
    try {
        test_resize();
        check(ssnet::is_task("spirula-geometry-base", ssnet::Task::Geometry) &&
                  ssnet::is_task("spirula-geometry-small", ssnet::Task::Geometry) &&
                  ssnet::is_task("spirula-masks-base", ssnet::Task::Masks) &&
                  ssnet::is_task("spirula-masks-small", ssnet::Task::Masks) &&
                  !ssnet::is_task("spirula-masks-small", ssnet::Task::Geometry),
              "ids name their task");
        check(ssnet::model_id_list(ssnet::Task::Geometry).find("masks") == std::string::npos &&
                  ssnet::model_id_list(ssnet::Task::Masks).find("geometry") == std::string::npos,
              "a task's id list holds that task's ids alone");
        {
            size_t n = 0;
            const nn::KnownWeights* known = ssnet::known_weights(n);
            bool ok = n == 12 && !ssnet::download("moge2-vitb");
            for (const char* id :
                 {"spirula-geometry-base", "spirula-geometry-small", "spirula-masks-base",
                  "spirula-masks-small", "spirula-geometry-base-fast", "spirula-geometry-small-fast",
                  "spirula-masks-base-fast", "spirula-masks-small-fast"}) {
                const nn::FetchFile* f = ssnet::download(id);
                const auto hit = f ? nn::find_known(known, n, f->sha256)
                                   : std::vector<const nn::KnownWeights*>();
                ok = ok && f && std::strlen(f->sha256) == 64 && hit.size() == 1 &&
                     std::strcmp(hit[0]->id, id) == 0;
            }
            check(ok, "each id downloads one published pack");
            const auto old = nn::find_known(
                known, n, "a31e9b75d768f1090abd5570541ca3a6339dde5b7a6e9ba75f4b01a120054dd8");
            check(old.size() == 1 && !std::strcmp(old[0]->id, "spirula-geometry-base"),
                  "v2026.12.15's geometry pack is still its id's");
        }
        check(!ssnet::identify(argv[0]).family, "a non-pack file is not a Spirula pack");
        if (models.empty()) {
            std::printf("SKIP: no --model pack given\n");
            return g_failures ? 1 : 0;
        }
        check(ssnet::is_fast_id("spirula-masks-small-fast") &&
                  !ssnet::is_fast_id("spirula-masks-small") &&
                  std::strcmp(ssnet::base_id("spirula-geometry-base-fast"),
                              "spirula-geometry-base") == 0 &&
                  ssnet::is_task("spirula-geometry-small-fast", ssnet::Task::Geometry),
              "a fast id names its base and task");
        for (const std::string& m : models) test_model(m, refiner, image, repeat);
        if (profile) nn::vk::Stream::get().report();
    } catch (const std::exception& e) {
        std::printf("FAIL %s\n", e.what());
        return 1;
    }
    std::printf(g_failures ? "%d FAILED\n" : "all passed\n", g_failures);
    return g_failures ? 1 : 0;
}
