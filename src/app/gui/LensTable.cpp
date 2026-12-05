#include "app/gui/LensTable.h"

#include "app/gui/SfmRunner.h"
#include "i18n/catalog/Dataset.h"

#ifdef SS_TOOL_SFM
#include "data/DistortionFit.h"
#include "sfm/core/LensCalibration.h"
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <tuple>

namespace dmsg = spirula::i18n::msg::dataset;

namespace gui {

namespace {

std::string join(const std::string& a, const std::string& b) {
    return a.empty() ? b : b.empty() ? a : a + "/" + b;
}

// "cam3" -> 3, anything else -> -1.
int cam_track(const std::string& dir) {
    if (dir.size() < 4 || dir.compare(0, 3, "cam") != 0) return -1;
    char* end = nullptr;
    const long t = std::strtol(dir.c_str() + 3, &end, 10);
    return end && *end == '\0' && t >= 0 ? (int)t : -1;
}

struct ModelCoeffs {
    const char* model;
    int count;
    const char* names;
};
constexpr ModelCoeffs kCoeffs[] = {
    {"opencv", 4, "k1, k2, p1, p2"},
    {"pinhole", 0, ""},
    {"simple-pinhole", 0, ""},
    {"radial", 2, "k1, k2"},
    {"full-opencv", 8, "k1, k2, p1, p2, k3, k4, k5, k6"},
    {"opencv-fisheye", 4, "k1, k2, k3, k4"},
    {"thin-prism-fisheye", 8, "k1, k2, p1, p2, k3, k4, sx1, sy1"},
    {"equirectangular", 0, ""},
};

const ModelCoeffs* coeffs_of(const std::string& model) {
    for (const ModelCoeffs& c : kCoeffs)
        if (model == c.model) return &c;
    return nullptr;
}

const char* model_label(const std::string& model) {
    const auto labels = sfm_camera_model_labels();
    for (int i = 0; i < kNumSfmCameraModels; i++)
        if (model == kSfmCameraModels[i]) return labels[(size_t)i]->get();
    return model.c_str();
}

// Comma-separated numbers; false on an empty list or any token that is not one.
bool parse_list(const std::string& text, std::vector<double>& out) {
    out.clear();
    size_t at = 0;
    while (true) {
        size_t comma = text.find(',', at);
        if (comma == std::string::npos) comma = text.size();
        std::string tok = text.substr(at, comma - at);
        tok.erase(0, tok.find_first_not_of(" \t"));
        tok.erase(tok.find_last_not_of(" \t") + 1);
        if (tok.empty()) return false;
        char* end = nullptr;
        const double v = std::strtod(tok.c_str(), &end);
        if (!end || *end != '\0' || !std::isfinite(v)) return false;
        out.push_back(v);
        if (comma == text.size()) return true;
        at = comma + 1;
    }
}

bool all_zero(const std::vector<double>& v) {
    return std::all_of(v.begin(), v.end(), [](double x) { return x == 0.0; });
}

std::string list_text(const std::vector<double>& v) {
    if (all_zero(v)) return "0";
    std::string s;
    for (size_t i = 0; i < v.size(); i++) s += (i ? "," : "") + lens_number(v[i]);
    return s;
}

// Factory values match the row above's to well under what any solve resolves.
bool same_values(const std::vector<double>& a, const std::vector<double>& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); i++)
        if (std::fabs(a[i] - b[i]) > 1e-9 * std::max(1.0, std::fabs(a[i]))) return false;
    return true;
}

}  // namespace

std::string lens_number(double v) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.6g", v);
    return buf;
}

int lens_coefficient_count(const std::string& model) {
    const ModelCoeffs* c = coeffs_of(model);
    return c ? c->count : -1;
}

const char* lens_coefficient_names(const std::string& model) {
    const ModelCoeffs* c = coeffs_of(model);
    return c ? c->names : "";
}

std::vector<LensRow> lens_rows(const std::vector<PrepInput>& inputs,
                               const app::Pano360Options& pano,
                               const std::string& camera_model) {
    std::vector<LensRow> out;
    const std::vector<CameraGroup> groups = camera_groups(inputs);
    const std::vector<std::string> models = camera_group_models(inputs, groups, camera_model);
    for (size_t i = 0; i < groups.size(); i++) {
        const CameraGroup& g = groups[i];
        const PrepInput& in = inputs[g.input];
        if (in.pano360.valid() && input_pano(pano, in).mode != app::Pano360Mode::Off) continue;
        if (lens_coefficient_count(models[i]) < 0 || models[i] == "equirectangular") continue;
        LensRow r;
        r.input = g.input;
        r.sub = g.sub;
        r.model = models[i];
        r.prefix = g.rel;
        if (g.sub >= 0) {
            out.push_back(r);
            continue;
        }
        const std::vector<std::string> dirs = lens_dirs(pano, in);
        if (dirs.empty()) {
            // One lens: a single-track video's is track 0.
            r.track = in.is_video ? 0 : -1;
            out.push_back(r);
            continue;
        }
        for (const std::string& d : dirs) {
            r.lens = d;
            r.prefix = join(g.rel, d);
            r.track = in.is_video ? cam_track(d) : -1;
            out.push_back(r);
        }
    }
    return out;
}

std::vector<LensRow> lens_rows(const PrepJob& job, const std::string& camera_model) {
    return lens_rows(job.inputs, job.pano, camera_model);
}

LensPrior& lens_prior(std::vector<PrepInput>& inputs, const LensRow& row) {
    PrepInput& in = inputs[row.input];
    return row.sub >= 0 ? in.subcameras[(size_t)row.sub].lens_prior : in.lens_priors[row.lens];
}

const LensPrior& lens_prior(const std::vector<PrepInput>& inputs, const LensRow& row) {
    static const LensPrior kNone;
    const PrepInput& in = inputs[row.input];
    if (row.sub >= 0) return in.subcameras[(size_t)row.sub].lens_prior;
    const auto it = in.lens_priors.find(row.lens);
    return it == in.lens_priors.end() ? kNone : it->second;
}

std::vector<LensResolved> resolve_lens_rows(const std::vector<LensRow>& rows,
                                            const std::vector<PrepInput>& inputs,
                                            const LensPrior& first,
                                            const FactoryLookup& factory,
                                            const LensFrameSize& frame_size) {
    std::vector<LensResolved> out(rows.size());
    for (size_t k = 0; k < rows.size(); k++) {
        const LensRow& row = rows[k];
        const PrepInput& in = inputs[row.input];
        const LensPrior& p = k == 0 ? first : lens_prior(inputs, row);
        const LensResolved* above = k > 0 ? &out[k - 1] : nullptr;
        const bool same_model = above && rows[k - 1].model == row.model;
        // A refit off by more than this is no start: the fisheye models refit a
        // 3840 px DJI lens to 1-2 px, OpenCV's pinhole misses it by 825.
        constexpr double kMisfit = 0.01;   // of the frame's longer side
        const FactoryFit* fac = factory ? factory(in, row) : nullptr;
        double misfit = 0;
        if (fac && fac->max_px > kMisfit * std::max(fac->width, fac->height)) {
            misfit = fac->max_px;
            fac = nullptr;
        }
        const int n = std::max(lens_coefficient_count(row.model), 0);
        const char* label = model_label(row.model);
        LensResolved& r = out[k];
        r.factory_misfit_px = misfit;

        // ---- focal ----
        const std::string caret_error = dmsg::lens_caret_first.get();
        bool focal_inherited = false, focal_legacy = false;
        if (p.focal == "^") {
            r.focal.shown = "^";
            if (above) {
                r.focal_px = above->focal_px;
                r.focal_ref_w = above->focal_ref_w;
                r.focal_ref_h = above->focal_ref_h;
                focal_inherited = true;
            } else {
                r.focal.error = caret_error;
            }
        } else if (!p.focal.empty()) {
            r.focal.shown = p.focal;
            std::vector<double> v;
            if (parse_list(p.focal, v) && v.size() == 1 && v[0] >= 0) r.focal_px = v[0];
            else r.focal.error = dmsg::lens_focal_bad.get();
        } else {
            r.focal.automatic = true;
            const double f = fac ? 0.5 * (fac->fx + fac->fy) : 0.0;
            int w = 0, h = 0;
            const float factor = row.sub >= 0 ? in.subcameras[(size_t)row.sub].focal_factor
                                              : in.focal_factor;
            if (fac && !(same_model && above->focal.factory && above->focal_px == f &&
                         above->focal_ref_w == fac->width)) {
                r.focal_px = f;
                r.focal.factory = true;
                r.focal_ref_w = fac->width;
                r.focal_ref_h = fac->height;
            } else if (factor > 0 && frame_size && frame_size(row, w, h)) {
                // The input's own, as a scan's photographs bring it (LidarStep.h).
                r.focal_px = (double)factor * w;
                focal_legacy = true;
            } else if (same_model) {
                r.focal_px = above->focal_px;
                r.focal_ref_w = above->focal_ref_w;
                r.focal_ref_h = above->focal_ref_h;
                r.focal.factory = above->focal.factory;
                focal_inherited = true;
            }
            r.focal.shown = focal_inherited ? "^" : lens_number(r.focal_px);
        }

        // ---- distortion ----
        auto count_error = [&] {
            return n == 0 ? spirula::i18n::format(dmsg::lens_coeff_none, {label})
                          : spirula::i18n::format(dmsg::lens_coeff_count,
                                                  {label, n, lens_coefficient_names(row.model)});
        };
        if (p.distortion == "^") {
            r.distortion.shown = "^";
            if (!above) r.distortion.error = caret_error;
            else if (above->coeffs.size() != (size_t)n) r.distortion.error = count_error();
            else r.coeffs = above->coeffs;
        } else if (!p.distortion.empty()) {
            r.distortion.shown = p.distortion;
            std::vector<double> v;
            if (!parse_list(p.distortion, v)) r.distortion.error = count_error();
            else if (v.size() == 1 && v[0] == 0.0) r.coeffs.assign((size_t)n, 0.0);
            else if (v.size() != (size_t)n) r.distortion.error = count_error();
            else r.coeffs = v;
        } else {
            r.distortion.automatic = true;
            if (fac && fac->distortion.size() == (size_t)n &&
                !(same_model && above->distortion.factory && same_values(above->coeffs, fac->distortion))) {
                r.coeffs = fac->distortion;
                r.distortion.factory = true;
                r.distortion.shown = list_text(r.coeffs);
            } else if (same_model) {
                r.coeffs = above->coeffs;
                r.distortion.factory = above->distortion.factory;
                r.distortion.shown = "^";
            } else {
                r.coeffs.assign((size_t)n, 0.0);
                r.distortion.shown = "0";
            }
        }

        // ---- principal point, as an offset from the frame's centre ----
        auto centre_of = [&](double& dx, double& dy) {
            dx = fac->cx - 0.5 * fac->width;
            dy = fac->cy - 0.5 * fac->height;
        };
        if (p.centre == "^") {
            r.centre.shown = "^";
            if (above) {
                r.dx = above->dx;
                r.dy = above->dy;
                r.centre_ref_w = above->centre_ref_w;
                r.centre_ref_h = above->centre_ref_h;
            } else {
                r.centre.error = caret_error;
            }
        } else if (!p.centre.empty()) {
            r.centre.shown = p.centre;
            std::vector<double> v;
            if (parse_list(p.centre, v) && v.size() == 1 && v[0] == 0.0) {
                r.dx = r.dy = 0.0;
            } else if (parse_list(p.centre, v) && v.size() == 2) {
                r.dx = v[0];
                r.dy = v[1];
            } else {
                r.centre.error = dmsg::lens_centre_bad.get();
            }
        } else {
            r.centre.automatic = true;
            double dx = 0, dy = 0;
            if (fac) centre_of(dx, dy);
            if (fac && !(same_model && above->centre.factory && above->dx == dx && above->dy == dy &&
                         above->centre_ref_w == fac->width)) {
                r.dx = dx;
                r.dy = dy;
                r.centre.factory = true;
                r.centre_ref_w = fac->width;
                r.centre_ref_h = fac->height;
                r.centre.shown = list_text({dx, dy});
            } else if (same_model) {
                r.dx = above->dx;
                r.dy = above->dy;
                r.centre_ref_w = above->centre_ref_w;
                r.centre_ref_h = above->centre_ref_h;
                r.centre.factory = above->centre.factory;
                r.centre.shown = "^";
            } else {
                r.centre.shown = "0";
            }
        }
        if (fac && (r.focal.factory || r.distortion.factory || r.centre.factory))
            r.factory_max_px = fac->max_px;

        // ---- exact: a held lens needs a focal to hold ----
        if (p.exact >= 0) r.exact = p.exact != 0;
        else if (focal_inherited) r.exact = above->exact;
        else if (focal_legacy) r.exact = in.lens_exact;
        if (!(r.focal_px > 0)) r.exact = false;
    }
    return out;
}

bool fit_factory_lens(const std::string& path, int track, const std::string& model,
                      FactoryFit& out) {
    out = FactoryFit();
#ifdef SS_TOOL_SFM
    sfm::CamModel m;
    if (!sfm::parseCamModelName(model, m) || m == sfm::CamModel::Equirect) return false;
    for (const sfm::LensCalibration& l : sfm::video_lenses(path)) {
        if (l.track != track || l.width <= 0 || l.height <= 0) continue;
        out.width = l.width;
        out.height = l.height;
        // The fisheye models take sfm's own refit, which is what a run of
        // `spirula sfm` given only the file uses (LensCalibration.h).
        if (m == sfm::CamModel::OpenCVFisheye || m == sfm::CamModel::ThinPrismFisheye) {
            sfm::LensFit f;
            if (!sfm::lensParams(l, m, f) || f.params.size() < 4) return false;
            out.fx = f.params[0];
            out.fy = f.params[1];
            out.cx = f.params[2];
            out.cy = f.params[3];
            out.distortion.assign(f.params.begin() + 4, f.params.end());
            out.max_px = f.max_px;
            return true;
        }
        // The pinhole family through DistortionFit's near-minimax fit, its
        // coefficient slots (k1 k2 k3 k4 p1 p2 sx1 sy1) masked to the model's.
        unsigned mask = 0;
        switch (m) {
            case sfm::CamModel::Radial: mask = 0x03u; break;
            case sfm::CamModel::OpenCV: mask = 0x33u; break;
            case sfm::CamModel::FullOpenCV: mask = 0x37u; break;
            default: mask = 0; break;
        }
        const dsfit::SourceProject src = [&l](double x, double y, double z, double* u, double* v) {
            sfm::Vec2 p;
            if (!sfm::lensProject(l, sfm::Vec3{x, y, z}, p)) return false;
            *u = p.x;
            *v = p.y;
            return true;
        };
        dsfit::FitOptions opt;
        opt.grid = 32;
        opt.lawson_iters = 4;
        opt.coeff_mask = mask;
        const dsfit::FitResult r =
            dsfit::fit_camera(src, l.width, l.height, CameraModelType::PINHOLE, opt);
        if (r.samples == 0 || !(r.target.fx > 0) || !(r.target.fy > 0)) return false;
        const float* c = r.target.coeffs;
        out.fx = r.target.fx;
        out.fy = r.target.fy;
        out.cx = r.target.cx;
        out.cy = r.target.cy;
        out.max_px = r.max_px;
        switch (m) {
            case sfm::CamModel::Radial: out.distortion = {c[0], c[1]}; break;
            case sfm::CamModel::OpenCV: out.distortion = {c[0], c[1], c[4], c[5]}; break;
            // The rational model's denominator stays at one: the fit is polynomial.
            case sfm::CamModel::FullOpenCV:
                out.distortion = {c[0], c[1], c[4], c[5], c[2], 0, 0, 0};
                break;
            default: break;
        }
        return true;
    }
#else
    (void)path;
    (void)track;
    (void)model;
#endif
    return false;
}

FactoryLensProbe::~FactoryLensProbe() {
    {
        std::lock_guard<std::mutex> lk(_mu);
        _quit = true;
    }
    _cv.notify_all();
    if (_worker.joinable()) _worker.join();
}

const FactoryFit* FactoryLensProbe::get(const std::string& path, int track,
                                        const std::string& model) {
    const std::string key = path + '\n' + std::to_string(track) + '\n' + model;
    std::unique_lock<std::mutex> lk(_mu);
    auto it = _known.find(key);
    if (it != _known.end()) return it->second->done && it->second->ok ? &it->second->fit : nullptr;
    _known.emplace(key, std::make_shared<Entry>());
    _queue.push_back({key, {path, track, model}});
    if (!_worker.joinable()) _worker = std::thread([this] { run(); });
    lk.unlock();
    _cv.notify_one();
    return nullptr;
}

void FactoryLensProbe::run() {
    for (;;) {
        std::string key, path, model;
        int track = -1;
        {
            std::unique_lock<std::mutex> lk(_mu);
            _cv.wait(lk, [this] { return _quit || !_queue.empty(); });
            if (_quit) return;
            key = _queue.front().first;
            std::tie(path, track, model) = _queue.front().second;
            _queue.pop_front();
        }
        FactoryFit fit;
        const bool ok = fit_factory_lens(path, track, model, fit);
        std::lock_guard<std::mutex> lk(_mu);
        const std::shared_ptr<Entry>& e = _known[key];
        e->fit = std::move(fit);
        e->ok = ok;
        e->done = true;
    }
}

}  // namespace gui
