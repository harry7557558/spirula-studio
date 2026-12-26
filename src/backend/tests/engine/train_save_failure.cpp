// A periodic save that fails must not end training, and a diverged run must not
// write over an earlier checkpoint. Drives TrainerSession on one Gaussian.
#include "app/TrainerCore.h"
#include "checkpoint/Resume.h"
#include "engine/EngineInternal.h"
#include "engine/EngineState.h"
#include "external/stb_image_write.h"
#include "i18n/catalog/Log.h"

#include <array>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
namespace fs = std::filesystem;
namespace lmsg = spirula::i18n::msg::log;

void require(bool ok, const std::string& message) {
    if (!ok) throw std::runtime_error(message);
}

std::string read(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    require(bool(in), "missing " + path.filename().string());
    return {std::istreambuf_iterator<char>(in), {}};
}

template <size_t R>
BufferView<(int)R> view(const float* data, const int64_t (&shape)[R]) {
    return BufferView<(int)R>(const_cast<float*>(data), 4, shape);
}

void set_background(float dc) {
    const std::array<float, 3> bg{dc, dc, dc};
    backend::memcpy_sync(engine().background.sh_coeffs.data_ptr(), bg.data(), sizeof(bg),
                         backend::MemcpyKind::HostToDevice);
}

void seed(const fs::path& root) {
    engine_reset();
    const float means[3] = {0, 0, 3}, quats[4] = {1, 0, 0, 0}, scales[3] = {-2, -2, -2};
    const float opacity = 1, dc[3] = {.25f, .5f, .75f}, sh[9] = {};
    set_data_3dgs(1, view(means, {1, 3}), view(quats, {1, 4}), view(scales, {1, 3}),
        view(&opacity, {1, 1}), view(dc, {1, 3}), view(sh, {1, 3, 3}), 0);
    backend::device_synchronize();
    engine_init_background_sh(0, 2, true);
    set_background(-.25f);

    const auto image = root / "input.png";
    const std::vector<uint8_t> rgb(16 * 16 * 3, 127);
    require(stbi_write_png(image.string().c_str(), 16, 16, 3, rgb.data(), 48) != 0,
            "could not write training image");
    std::vector<float> viewmat(16, 0);
    for (int i = 0; i < 4; ++i) viewmat[5*i] = 1;
    DataManagerConfig dm;
    dm.cache_mode = CacheMode::CPU;
    dm.load_masks = dm.load_depths = dm.load_normals = false;
    engine_setup_data_manager(dm, {0}, {0}, {image.string()}, {}, {}, {}, {16}, {16}, {}, {},
        viewmat, {20,20,8,8}, std::vector<float>(8,0), {}, {}, {}, {}, {}, {}, {}, {0}, {});
}

void configure(spirula::TrainerSession& session, const fs::path& root, int steps) {
    session.out_dir = root;
    session.cfg.num_iterations = steps;
    session.cfg.steps_per_save = 4;
    session.cfg.save_only_latest_checkpoint = true;
    session.cfg.background_export_height = 16;
    session.cfg.sh_degree = 1;
    session.cfg.use_fused_proj_bwd_optim = false;
    session.cfg.background_mode = "skybox";
    session.cfg.background_sh_degree = 0;
}

int saved_step(const fs::path& tar) {
    return (int)ckpt::read_state_json(tar).find("step")->as_int();
}

// steps = 13 collects the failed step-4 save inside the loop, 5 after it.
void failed_periodic_save(const fs::path& root, int steps) {
    seed(root);
    const auto name = root.filename().string();
    const auto tar = root / (name + ".tar"), blocker = root / (name + ".tar.tmp");
    fs::create_directory(blocker);

    spirula::TrainerSession session;
    configure(session, root, steps);
    std::vector<std::string> failed_steps;
    session.log_fn = [&](const std::string& line) {
        std::vector<std::string> got;
        if (!spirula::i18n::scan(lmsg::checkpoint_save_failed, line, got)) return;
        failed_steps.push_back(got.at(0));
        fs::remove(blocker);
    };
    int later_step = -1;
    spirula::TrainerCallbacks callbacks;
    callbacks.on_step = [&](const spirula::TrainerProgress& p) {
        if (p.step == 12 && fs::exists(tar)) later_step = saved_step(tar);
    };
    session.train(callbacks);
    require(failed_steps == std::vector<std::string>{"4"}, "the step-4 failure was not reported once");
    require(steps <= 12 || later_step >= 8, "no periodic save landed after the failed one");
    require(saved_step(tar) == steps, "the final save is missing");
}

// Windows refuses to remove an open file, which is what makes the prune fail.
void failed_prune(const fs::path& root) {
    seed(root);
    const auto name = root.filename().string();
    const auto stale = root / (name + "_step-000000001.ply");
    std::ofstream(stale) << "stale";
    const std::ifstream held(stale);

    spirula::TrainerSession session;
    configure(session, root, 6);
    session.train();
    require(saved_step(root / (name + ".tar")) == 6, "the final save is missing");
#ifdef _WIN32
    require(fs::exists(stale), "the held file was removed, so nothing failed");
#endif
}

void diverged_run(const fs::path& root) {
    seed(root);
    const auto name = root.filename().string();
    const auto tar = root / (name + ".tar"), ply = root / (name + ".ply");

    spirula::TrainerSession session;
    configure(session, root, 16);
    session.save_checkpoint(0, true);
    const std::string good_tar = read(tar), good_ply = read(ply);
    set_background(1e9f);

    bool warned = false;
    session.log_fn = [&](const std::string& line) {
        std::vector<std::string> got;
        warned |= spirula::i18n::scan(lmsg::warn_diverged_loss, line, got);
    };
    std::string error;
    try {
        session.train();
    } catch (const std::runtime_error& e) {
        error = e.what();
    }
    require(warned, "the fixture did not diverge");
    const bool kept = read(tar) == good_tar && read(ply) == good_ply;
    require(!error.empty(), std::string("the diverged run returned; earlier checkpoint ") +
                            (kept ? "unchanged" : "overwritten"));
    std::vector<std::string> got;
    require(spirula::i18n::scan(lmsg::warn_diverged_loss, error, got), "unexpected error: " + error);
    require(kept, "the diverged run changed the earlier checkpoint");
}
}  // namespace

int main() {
    const auto root = fs::temp_directory_path() / ("ss-save-failure-" + std::to_string(
        static_cast<long long>(std::chrono::steady_clock::now().time_since_epoch().count())));
    if (!fs::create_directory(root)) return 1;
    int status = 0;
    const auto run = [&](const char* name, auto&& test) {
        try {
            fs::create_directory(root / name);
            test(root / name);
            std::printf("train_save_failure %s: passed\n", name);
        } catch (const std::exception& e) {
            std::printf("train_save_failure %s: FAILED: %s\n", name, e.what());
            status = 1;
        }
    };
    run("failed-save-in-loop", [](const fs::path& d) { failed_periodic_save(d, 13); });
    run("failed-save-after-loop", [](const fs::path& d) { failed_periodic_save(d, 5); });
    run("failed-prune", failed_prune);
    run("diverged", diverged_run);
    engine_reset();
    fs::remove_all(root);
    return status;
}
