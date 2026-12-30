#include "app/SkyFinder.h"

#include "app/TrainerCore.h"
#include "backend/api/BackendRuntime.h"
#include "nn/Device.h"
#include "nn/core/Log.h"
#include "nn/io/Fetch.h"
#include "nn/io/OwnWeights.h"
#include "sam/Masking.h"
#include "ssnet/Release.h"

#include <exception>
#include <filesystem>
#include <memory>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace spirula {
namespace {

constexpr int kLongestSide = 1008;   // SAM 3's own input size

struct Model { const char *id, *file; };
// The small one first: it also finds the sky between branches, which SAM 3
// leaves out with the tree, and is faster.
constexpr Model kModels[] = {{"spirula-masks-small", ssnet::kMasksSmallFile.file},
                             {"sam3-q4_0", "sam3-q4_0.ggml"}, {"sam3-f16", "sam3-f16.ggml"}};

// The file of the first model on disk, chosen or downloaded; never fetches.
std::pair<std::string, std::string> installed_model() {
    namespace fs = std::filesystem;
    for (const Model& m : kModels) {
        std::error_code ec;
        const std::string own = nn::chosen_weights(m.id);
        if (!own.empty() && fs::is_regular_file(own, ec)) return {m.id, own};
        const fs::path cached = fs::path(nn::model_cache_dir()) / m.file;
        if (fs::is_regular_file(cached, ec)) return {m.id, cached.string()};
    }
    return {};
}

void match_engine_device() {
    if (!nn::configured_device_selector().empty()) return;
    const int cur = backend::device_current();
    if (cur < 0) return;
    const std::string uuid = backend::device_info(cur).uuid;
    if (uuid.empty()) return;
    try {
        nn::configure_device(uuid);
    } catch (const std::exception&) {
        // A CUDA device Vulkan does not list: the inference layer picks its own.
    }
}

class Finder final : public SkyFinder {
public:
    // Its per-photo timings would bury the training log.
    Finder() : _level(nn::log_level()) { if (_level == 2) nn::set_log_level(1); }
    // Hands the GPU memory back before training, and leaves nothing for static
    // destructors to free after the device is gone.
    ~Finder() override {
        if (_masker) {
            _masker.reset();
            nn::shutdown();
        }
        nn::set_log_level(_level);
    }

    bool installed(std::string& model, std::string& identity) override {
        const auto [id, file] = installed_model();
        if (id.empty()) return false;
        std::error_code ec;
        const auto size = std::filesystem::file_size(file, ec);
        const auto time = std::filesystem::last_write_time(file, ec).time_since_epoch().count();
        model = id;
        identity = id + " " + std::to_string(size) + " " + std::to_string(time);
        return true;
    }

    bool open(std::string& error) override {
        const std::string file = installed_model().second;
        match_engine_device();
        sam::MaskOptions o;
        o.model = file;
        o.text = "sky";
        o.keep_prompted = true;
        o.dilate_ratio = 0;
        o.max_size = kLongestSide;
        _masker = std::make_unique<sam::Masker>();
        return _masker->init(o, error);
    }

    bool find(const uint8_t* rgba, int w, int h, std::vector<uint8_t>& sky, std::string& error) override {
        nn::Image im;
        im.width = w;
        im.height = h;
        im.data.resize((size_t)w * h * 3);
        for (size_t i = 0; i < (size_t)w * h; ++i)
            for (int c = 0; c < 3; ++c) im.data[i * 3 + c] = rgba[i * 4 + c];
        im = sam::downscale_to_fit(im, kLongestSide);
        sam::Mask m;
        if (!_masker->run(im, m, nullptr)) { error = _masker->lastError(); return false; }
        sky.assign((size_t)w * h, 0);
        if (m.width <= 0 || m.height <= 0) return true;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                sky[(size_t)y * w + x] = m.data[(size_t)(y * (int64_t)m.height / h) * m.width +
                                                (size_t)(x * (int64_t)m.width / w)] > 127;
        return true;
    }

private:
    int _level;
    std::unique_ptr<sam::Masker> _masker;
};

}  // namespace

void install_sky_finder() {
    set_sky_finder([] { return std::unique_ptr<SkyFinder>(std::make_unique<Finder>()); });
}

}  // namespace spirula
