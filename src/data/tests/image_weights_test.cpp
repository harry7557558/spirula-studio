// image_weights_test -- draw weights per image source (data/ImageWeights.h) and
// the share of steps DataManager gives each source from them. Host only.

#include "data/DataManager.h"
#include "data/ImageWeights.h"

#include "external/stb_image_write.h"

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

int g_failures = 0;

void check(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) g_failures++;
}

bool throws(const std::function<void()>& f) {
    try { f(); } catch (const std::exception&) { return true; }
    return false;
}

void patterns() {
    using namespace image_weights;
    check(matches("photos/*", "photos/day1/a.jpg") && !matches("photos/*", "video/a.jpg"), "a star crosses folders");
    check(matches("*_l?_*.png", "cam_l0_0001.png") && !matches("*_l?_*.png", "cam_l0_0001.jpg"), "star and question mark");
    check(matches("*a*b", "xaab") && !matches("a", "ab") && matches("*", ""), "a star gives characters back");

    auto rules = parse(" photos/* = 2, *=0.5 ,");
    check(rules.size() == 2 && rules[0].pattern == "photos/*" && rules[0].weight == 2.0f && rules[1].weight == 0.5f,
          "pairs, spaces around them ignored");
    check(resolve(rules, {"photos/a", "video/b", "photos/c"}) == std::vector<float>{2.0f, 0.5f, 2.0f} &&
              rules[0].images == 2 && rules[1].images == 1,
          "the first matching rule counts");
    auto one = parse("photos/*=3");
    check(resolve(one, {"photos/a", "video/b"}) == std::vector<float>{3.0f, 1.0f}, "an image no rule names weighs 1");
    auto none = parse("");
    check(resolve(none, {"a"}).empty(), "no rules, no weights");
    auto typo = parse("fotos/*=2");
    check(throws([&] { resolve(typo, {"photos/a"}); }), "a pattern that matches nothing");
    for (const char* bad : {"a", "a=", "=2", "a=0", "a=-1", "a=2x", "a=nan"})
        check(throws([&] { parse(bad); }), std::string("rejects '") + bad + "'");

    check(name_under("/data/images/photos/a.jpg", "/data/images") == "photos/a.jpg" &&
              name_under("/data/images/a.jpg", "/data/./images/") == "a.jpg" &&
              name_under("/elsewhere/a.jpg", "/data/images") == "a.jpg",
          "names are relative to the image folder");
    check(revisit_passes({2.0f, 2.0f, 0.5f, 1.5f}, {0, 1, 2, 3}) == 3.0f && revisit_passes({}, {0}) == 1.0f &&
              revisit_passes({4.0f, 4.0f}, {0, 1}) == 1.0f,
          "passes until the least drawn image returns");
}

// Four small and four large images, so the two sources are two resolution groups.
constexpr int kEach = 4, SMALL = 8, LARGE = 16;

int small_draws(const fs::path& dir, std::vector<float> weights, bool deficit, int steps) {
    std::vector<std::string> files;
    std::vector<int32_t> sizes, train;
    std::vector<float> viewmats, intrins;
    for (int i = 0; i < 2 * kEach; ++i) {
        const int s = i < kEach ? SMALL : LARGE;
        const auto path = (dir / (std::to_string(i) + ".png")).string();
        const std::vector<uint8_t> px((size_t)s * s * 3, 100);
        stbi_write_png(path.c_str(), s, s, 3, px.data(), s * 3);
        files.push_back(path);
        sizes.push_back(s);
        train.push_back(i);
        for (int k = 0; k < 16; ++k) viewmats.push_back(k % 5 == 0 ? 1.0f : 0.0f);
        for (float v : {10.0f, 10.0f, s / 2.0f, s / 2.0f}) intrins.push_back(v);
    }
    DataManagerConfig cfg;
    cfg.cache_mode = CacheMode::CPU;
    cfg.seed = 7;
    cfg.load_masks = cfg.load_depths = cfg.load_normals = false;
    cfg.image_weights = std::move(weights);
    cfg.deficit_sampling = deficit;
    const int N = 2 * kEach;
    DataManager dm(cfg, std::vector<int32_t>(N, 0), std::vector<int32_t>(N, 0), files, {}, {}, {}, sizes, sizes, {}, {},
                   viewmats, intrins, std::vector<float>(8 * N, 0.0f), {}, {}, {}, {}, {}, {}, {}, train, {});
    if (deficit) {
        std::vector<float> renders(N);
        for (int i = 0; i < N; ++i) renders[(size_t)i] = (float)(i * i);
        dm.set_view_stats(renders, std::vector<uint32_t>(N, 1));
        dm.next_train_step();
    }
    int lows = 0;
    for (int k = 0; k < steps; ++k) lows += dm.next_train_step().subs[0]->width == SMALL;
    return lows;
}

void shares(const fs::path& dir) {
    constexpr int kSteps = 4000;
    auto share = [&](float lows, float highs, bool deficit = false) {
        std::vector<float> w(2 * kEach, lows);
        std::fill(w.begin() + kEach, w.end(), highs);
        return small_draws(dir, std::move(w), deficit, kSteps) / (double)kSteps;
    };
    check(small_draws(dir, {}, false, 8) == kEach, "without weights every image is drawn once a pass");
    check(small_draws(dir, std::vector<float>(2 * kEach, 3.0f), false, 8) == kEach, "equal weights change nothing");
    check(std::abs(share(1.0f, 3.0f) - 0.25) < 0.02, "1 to 3 across two image sizes gives a quarter of the steps");
    check(std::abs(share(0.02f, 1.0f) - 0.02 / 1.02) < 0.01, "a small weight is not rounded up to a pass of its own");
    check(std::abs(share(1.0f, 3.0f, true) - 0.25) < 0.02, "the weight holds under deficit sampling");
    check(throws([&] { small_draws(dir, {1.0f}, false, 1); }), "one weight per image is required");
}

}  // namespace

int main() {
    patterns();
    const fs::path dir = fs::temp_directory_path() / "spirula-image-weights-test";
    fs::remove_all(dir);
    fs::create_directories(dir);
    shares(dir);
    fs::remove_all(dir);
    std::printf(g_failures ? "FAIL %d\n" : "PASS image weights\n", g_failures);
    return g_failures ? 1 : 0;
}
