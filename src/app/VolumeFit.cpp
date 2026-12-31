// VolumeFit.cpp -- see VolumeFit.h.

#include "app/VolumeFit.h"

#include "app/TrainerCore.h"
#include "checkpoint/Resume.h"
#include "checkpoint/SplatFormats.h"
#include "data/GridBubble.h"
#include "i18n/catalog/VolumeFit.h"

#include <algorithm>
#include <array>
#include <climits>
#include <cmath>
#include <filesystem>
#include <stdexcept>
#include <unordered_set>
#include <vector>

namespace fs = std::filesystem;
namespace V = spirula::i18n::msg::volume_fit;
using spirula::SplatCloud;
using spirula::TrainerSession;
using spirula::i18n::format;

namespace app {
namespace {

// Measured with aligned and with moved models; see viewer-navigation.md.
constexpr double kLeastAgreement = 0.35;

bool same_file(const std::string& a, const std::string& b) {
    std::error_code ec;
    return fs::equivalent(a, b, ec) && !ec;
}

// The run's own model, "" when it has none left.
std::string run_model(const std::string& run_dir) {
    try {
        return spirula::find_splat(run_dir).first;
    } catch (const std::exception&) {
        return {};
    }
}

// The share of `a`'s splats that are still within `tol` of one of `b`'s.
double share_unmoved(const SplatCloud& a, const SplatCloud& b, double tol) {
    auto key = [](int64_t x, int64_t y, int64_t z) {
        return (uint64_t)x * 0x9E3779B97F4A7C15ull ^ (uint64_t)y * 0xC2B2AE3D27D4EB4Full ^
               (uint64_t)z * 0x165667B19E3779F9ull;
    };
    auto cell = [&](const SplatCloud& c, int64_t i, int d) {
        return (int64_t)std::floor((double)c.means[(size_t)(i * 3 + d)] / tol);
    };
    std::unordered_set<uint64_t> at;
    at.reserve((size_t)b.num);
    for (int64_t i = 0; i < b.num; i++) at.insert(key(cell(b, i, 0), cell(b, i, 1), cell(b, i, 2)));
    const int64_t step = std::max<int64_t>(1, a.num / 50000);
    int64_t n = 0, found = 0;
    for (int64_t i = 0; i < a.num; i += step, n++) {
        bool hit = false;
        for (int k = 0; k < 27 && !hit; k++)
            hit = at.count(key(cell(a, i, 0) + k % 3 - 1, cell(a, i, 1) + k / 3 % 3 - 1,
                               cell(a, i, 2) + k / 9 - 1)) > 0;
        found += hit;
    }
    return n ? (double)found / (double)n : 0.0;
}

// The median distance from a photo to the nearest other.
double camera_spacing(const std::vector<dsparse::BubbleCamera>& cams) {
    std::vector<double> nn;
    for (const auto& a : cams) {
        double best = INFINITY;
        for (const auto& b : cams) {
            const double d = std::hypot(a.c[0] - b.c[0], a.c[1] - b.c[1], a.c[2] - b.c[2]);
            if (d > 0) best = std::min(best, d);
        }
        if (std::isfinite(best)) nn.push_back(best);
    }
    if (nn.empty()) return 0;
    std::nth_element(nn.begin(), nn.begin() + (ptrdiff_t)(nn.size() / 2), nn.end());
    return nn[nn.size() / 2];
}

int64_t cells_inside(const dsparse::GridBubble& g) {
    return std::count_if(g.sdf.begin(), g.sdf.end(), [](float d) { return d < 0; });
}

// From the dataset's frame into the one the splats are stored in.
void to_training_frame(dsparse::GridBubble& g, const std::array<double, 3>& center, double s) {
    for (int a = 0; a < 3; a++) {
        const double* r = g.axes + 3 * a;
        g.origin[a] = s * (g.origin[a] - (r[0] * center[0] + r[1] * center[1] + r[2] * center[2]));
    }
    g.cell *= s, g.step *= s;
    for (float& d : g.sdf) d = (float)(d * s);
}

}  // namespace

bool is_run_folder(const std::string& folder) {
    std::error_code ec;
    return !folder.empty() && fs::is_regular_file(fs::path(folder) / "config.json", ec);
}

std::string own_volume_path(const std::string& model_file) {
    const fs::path p(model_file);
    std::string name = p.stem().string();
    if (name == "meta") name = p.parent_path().filename().string();
    const std::string tail = ".compressed";
    if (name.size() > tail.size() && name.compare(name.size() - tail.size(), tail.size(), tail) == 0)
        name.resize(name.size() - tail.size());
    return (p.parent_path() / (name + "_" + dsparse::kFittedGridFile)).string();
}

std::string fitted_volume_path(const std::string& model_file, const std::string& run_dir) {
    const std::string own = is_run_folder(run_dir) ? run_model(run_dir) : std::string();
    if (!own.empty() && same_file(own, model_file))
        return (fs::path(run_dir) / dsparse::kFittedGridFile).string();
    return own_volume_path(model_file);
}

VolumeFitResult fit_view_volume(const VolumeFitOptions& o, const std::function<void(const std::string&)>& log) {
    std::string file, home;
    try {
        std::tie(file, home) = spirula::find_splat(o.model);
    } catch (const std::exception&) {
        throw std::runtime_error(format(V::err_no_model, {o.model}));
    }
    const std::string run = o.run.empty() ? home : o.run;
    const bool has_run = is_run_folder(run);
    if (!has_run && (!o.run.empty() || o.data.empty())) throw std::runtime_error(format(V::err_no_run, {run}));

    SplatCloud model = spirula::read_splat(file, false);
    if (model.num == 0) throw std::runtime_error(format(V::err_no_model, {o.model}));

    TrainerSession session;
    session.log_fn = log;
    TrainConfig& cfg = session.cfg;
    if (has_run) cfg = ckpt::config_from_json(fs::path(run) / "config.json", cfg);
    if (!o.data.empty()) {
        cfg.data = o.data;
        cfg.seed_pointcloud.clear();
    }
    if (cfg.primitive.empty() || !has_run) cfg.primitive = model.primitive.empty() ? "3dgs" : model.primitive;
    // The whole dataset, with its own points and no images.
    cfg.view_volume = true;
    cfg.partition.clear();
    cfg.resume.clear();
    cfg.init_ply.clear();
    cfg.random_init = "never";
    cfg.roi_region = "off";
    session.load_dataset();
    if (!session.view_grid) throw std::runtime_error(format(V::err_no_volume, {cfg.data}));

    // The volume is kept beside the dataset, which may have been aligned again since.
    const double s = (double)cfg.relative_scale.value_or(1.0f);
    auto cams = dsparse::bubble_cameras(session.ds);
    size_t inside = 0;
    for (auto& c : cams) {
        for (size_t a = 0; a < 3; a++) c.c[a] = (c.c[a] - session.ds.center[a]) / s + session.ds.center[a];
        inside += dsparse::grid_distance(*session.view_grid, c.c) <= session.view_grid->cell;
    }
    if (inside * 2 < cams.size())
        throw std::runtime_error(format(V::err_stale_volume, {std::string(dsparse::kInitGridFile), cfg.data}));

    const std::string own = has_run ? run_model(run) : std::string();
    if (own.empty()) {
        log(V::no_original.get());
    } else if (!same_file(own, file)) {
        const double tol = 0.01 * s * camera_spacing(cams);
        if (tol > 0 && share_unmoved(model, spirula::read_splat(own, false), tol) < 0.5)
            throw std::runtime_error(V::err_moved.get());
    }

    session.load_splats(model);
    double agreement = -1;
    dsparse::GridBubble fitted = session.fit_bubble_grid(&agreement);
    if (agreement >= 0) log(format(V::agreement, {(long long)std::lround(100 * agreement)}));
    if (agreement >= 0 && agreement < kLeastAgreement) throw std::runtime_error(V::err_moved.get());

    VolumeFitResult r;
    r.output = o.output.empty() ? fitted_volume_path(file, home) : o.output;
    const double finer = fitted.cell / session.view_grid->cell;
    r.size = finer * finer * finer * (double)cells_inside(fitted) /
             (double)std::max<int64_t>(1, cells_inside(*session.view_grid));
    // Viewers read a file with no run about it in the model's own frame.
    if (!is_run_folder(home)) to_training_frame(fitted, session.ds.center, s);
    if (!dsparse::write_grid_bubble(r.output, fitted))
        throw std::runtime_error(format(V::err_write, {r.output}));
    return r;
}

}  // namespace app
