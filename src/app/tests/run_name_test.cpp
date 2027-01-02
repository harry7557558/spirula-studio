// run_name -- "Run name" wildcards (app/RunName.h) expand to the folder the
// trainer creates, and an empty field still gives <dataset>_<time>.

#include "app/RunName.h"

#include <cstdio>
#include <string>

namespace {

int g_failures = 0;

void expect(const std::string& got, const std::string& want, const char* what) {
    const bool ok = got == want;
    std::printf("%s  %s: \"%s\"\n", ok ? "ok  " : "BAD ", what, got.c_str());
    if (!ok) { std::printf("      want \"%s\"\n", want.c_str()); g_failures++; }
}

std::string name(TrainConfig cfg, const std::string& pattern, const std::string& seed = "sparse") {
    cfg.output_dir_name = pattern;
    return spirula::expand_run_name(cfg, {"20260101-120000", seed});
}

}  // namespace

int main() {
    using spirula::compact_count;
    expect(compact_count(10000000), "10M", "10M");
    expect(compact_count(1500000), "1.5M", "1.5M");
    expect(compact_count(250000), "250K", "250K");
    expect(compact_count(999), "999", "below a thousand");
    expect(compact_count(30000), "30K", "steps");
    expect(compact_count(100000), "100K", "100K");
    expect(compact_count(1504000), "1.504M", "not rounded to 1.5M");
    expect(compact_count(1234567), "1.234567M", "every digit kept");
    expect(compact_count(999999), "999.999K", "never rounds up to 1000K");
    expect(compact_count(2000000000), "2B", "billions");

    TrainConfig cfg;
    cfg.data = "/scans/city";
    cfg.cap_max = 10000000;
    cfg.num_iterations = 30000;

    expect(name(cfg, ""), "city_20260101-120000", "empty is the old default");
    expect(name(cfg, "<dataset>_<seed>_<max>", "dense"), "city_dense_10M", "dense run");
    expect(name(cfg, "<dataset>_<seed>_<max>"), "city_sparse_10M", "sparse run");
    expect(name(cfg, "plain"), "plain", "no wildcards");
    expect(name(cfg, "<dataset>_<steps>_<primitive>"), "city_30K_3dgs", "config field");
    expect(name(cfg, "<cap-max>"), "10000000", "CLI spelling");
    expect(name(cfg, "<dataset>_<nope>"), "city_<nope>", "unknown token stays as typed");
    expect(name(cfg, "capture<draft>"), "capture<draft>", "an older literal name is unchanged");
    TrainConfig named = cfg;
    named.output_dir_name = "<dataset>_<max>";
    expect(spirula::unknown_run_wildcard(named), "", "all wildcards known");
    named.output_dir_name = "capture<draft>_<max>";
    expect(spirula::unknown_run_wildcard(named), "<draft>", "unknown word found");
    named.output_dir_name = "a>b";
    expect(spirula::unknown_run_wildcard(named), ">", "stray bracket found");
    expect(name(cfg, "<dataset>_<resume>_x"), "city_x", "empty value drops a separator");
    expect(name(cfg, "<resume>"), "city_20260101-120000", "all empty falls back");
    expect(name(cfg, "run_<apply-loss-for-mask>"), "run", "unset setting is empty, as set");
    TrainConfig masked = cfg;
    masked.apply_loss_for_mask = true;
    expect(name(masked, "run_<apply-loss-for-mask>"), "run_true", "a setting as set");
    expect(name(cfg, "<dataset>_<seed>", "my:cloud"), "city_my_cloud", "unsafe characters");

    TrainConfig custom = cfg;
    custom.seed_pointcloud = "edits/cleaned.ply";
    expect(spirula::run_seed_label(custom, false, false), "cleaned", "custom seed file");
    expect(spirula::run_seed_label(cfg, true, false), "dense", "automatic dense seed");
    expect(spirula::run_seed_label(cfg, false, true), "random", "no points: random fallback");
    custom.seed_pointcloud = "sparse";
    expect(spirula::run_seed_label(custom, false, false), "sparse", "sparse keyword");
    TrainConfig warm = cfg;
    warm.init_ply = "earlier/splat.ply";
    expect(spirula::run_seed_label(warm, false, false), "ply", "PLY warm start");
    warm.init_ply_add_points = true;
    expect(spirula::run_seed_label(warm, false, false), "sparse", "PLY plus the dataset points");
    warm.init_ply_add_points = false;
    warm.resume = "earlier";
    expect(spirula::run_seed_label(warm, false, false), "sparse", "resume ignores init_ply");

    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / "spirula_run_name_test";
    fs::remove_all(root);
    fs::create_directories(root / "city_dense_10M");
    expect(spirula::next_free_run_dir(root / "city_dense_10M").filename().string(),
           "city_dense_10M_2", "first free folder");
    fs::create_directories(root / "city_dense_10M_2");
    expect(spirula::next_free_run_dir(root / "city_dense_10M").filename().string(),
           "city_dense_10M_3", "skips one that is taken");
    fs::create_directories(root / "other");
    auto reusable = [&](const char* run) {
        return std::string(spirula::may_reuse_run_dir(root / "city_dense_10M", root / run) ? "yes"
                                                                                           : "no");
    };
    expect(reusable("city_dense_10M"), "yes", "a resume goes back to its own folder");
    expect(reusable("city_dense_10M/."), "yes", "however it is spelled");
    expect(reusable("other"), "no", "never into another run's folder");
    fs::remove_all(root);

    std::printf("%s\n", g_failures ? "FAILED" : "all passed");
    return g_failures ? 1 : 0;
}
