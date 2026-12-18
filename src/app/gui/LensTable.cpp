#include "app/gui/LensTable.h"

#include "app/gui/SfmRunner.h"
#include "data/ImageDiscovery.h"
#include "data/rosbag/BagScan.h"
#include "i18n/catalog/Dataset.h"

#ifdef SS_TOOL_SFM
#include "data/DistortionFit.h"
#include "sfm/core/CameraSetup.h"
#include "sfm/core/Exif.h"
#include "sfm/core/Image.h"
#include "sfm/core/LensCalibration.h"
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <tuple>

namespace dmsg = spirula::i18n::msg::dataset;
namespace fs = std::filesystem;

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

// The coefficients are in COLMAP's order, after its focal(s) and centre.
struct ModelCoeffs {
    const char* model;
    int count;
    const char* names;
    int colmap_id;
    int focals;
};
constexpr ModelCoeffs kCoeffs[] = {
    {"opencv", 4, "k1, k2, p1, p2", 4, 2},
    {"pinhole", 0, "", 1, 2},
    {"simple-pinhole", 0, "", 0, 1},
    {"radial", 2, "k1, k2", 3, 1},
    {"full-opencv", 8, "k1, k2, p1, p2, k3, k4, k5, k6", 6, 2},
    {"opencv-fisheye", 4, "k1, k2, k3, k4", 5, 2},
    {"thin-prism-fisheye", 8, "k1, k2, p1, p2, k3, k4, sx1, sy1", 10, 2},
    {"equirectangular", 0, "", -1, 0},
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

bool lens_colmap_camera(const std::string& model, double focal, double cx, double cy,
                        const std::vector<double>& coeffs, int& id, std::vector<double>& params) {
    const ModelCoeffs* c = coeffs_of(model);
    if (!c || c->colmap_id < 0) return false;
    id = c->colmap_id;
    params.assign((size_t)c->focals, focal);
    params.push_back(cx);
    params.push_back(cy);
    for (int i = 0; i < c->count; i++)
        params.push_back(i < (int)coeffs.size() ? coeffs[(size_t)i] : 0.0);
    return true;
}

std::string PhotoGroup::key() const {
    return dir + "|" + std::to_string(width) + "x" + std::to_string(height) + "|" + exif_camera + "|" +
           std::to_string(rank);
}

PhotoScan scan_photo_groups(const std::string& dir, bool turn) {
    PhotoScan out;
#ifdef SS_TOOL_SFM
    std::vector<fs::path> files;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(dir, fs::directory_options::follow_directory_symlink, ec), end;
         !ec && it != end; it.increment(ec)) {
        if (image_discovery::skip_ignored(it)) continue;
        if (it->is_directory(ec) && it->path().filename() == "masks") {
            it.disable_recursion_pending();
            continue;
        }
        if (it->is_regular_file(ec) && is_image_file(it->path())) files.push_back(it->path());
    }
    std::sort(files.begin(), files.end());
    // What the run's features will say of each, so sfm's own grouping applies.
    std::vector<sfm::ImageEntry> images;
    std::vector<sfm::FeatureSet> feats;
    std::vector<size_t> file_of;
    std::vector<double> mm;
    for (size_t k = 0; k < files.size(); k++) {
        const fs::path& f = files[k];
        sfm::ExifData e = sfm::readExif(f.string());
        int w = e.pixel_width, h = e.pixel_height;
        if (!sfm::imageSize(f.string(), w, h) || w <= 0 || h <= 0) continue;
        // A re-encode turns the pixels and rewrites the size EXIF states.
        if (turn && e.orientation >= 5 && e.orientation <= 8) std::swap(w, h);
        if (turn && e.orientation != 1) e.pixel_width = w, e.pixel_height = h;
        fs::path rel = f.lexically_relative(dir);
        sfm::FeatureSet fs_;
        fs_.width = w;
        fs_.height = h;
        fs_.exif_focal = sfm::exifFocalPx(e, w, h);
        fs_.exif_camera = sfm::exifCameraKey(e, w, h);
        images.push_back({rel.replace_extension().generic_string(), 0});
        feats.push_back(std::move(fs_));
        file_of.push_back(k);
        mm.push_back(e.focal_mm);
    }
    if (images.empty()) return out;
    sfm::CameraSetupOptions opt;
    opt.mode = sfm::CameraMode::Folder;
    const sfm::CameraSetup cs = sfm::buildCameras(images, feats, opt);
    out.collection = cs.mode_switched;
    std::map<uint32_t, PhotoGroup> by_id;
    std::map<uint32_t, std::vector<double>> focals;
    std::map<uint32_t, std::vector<std::string>> paths;
    for (size_t i = 0; i < images.size(); i++) {
        PhotoGroup& g = by_id[cs.ids[i]];
        paths[cs.ids[i]].push_back(files[file_of[i]].lexically_normal().generic_string());
        if (g.images++ == 0) {
            g.dir = sfm::detail::parentPath(images[i].name);
            g.width = feats[i].width;
            g.height = feats[i].height;
            g.exif_camera = feats[i].exif_camera;
            const size_t dash = g.exif_camera.rfind('-');
            if (dash != std::string::npos) g.exif_camera.resize(dash);   // the size, said apart
            g.first = files[file_of[i]].string();
        }
        if (feats[i].exif_focal > 0) focals[cs.ids[i]].push_back(feats[i].exif_focal);
        if (mm[i] > 0) {
            g.mm_lo = g.mm_lo > 0 ? std::min(g.mm_lo, mm[i]) : mm[i];
            g.mm_hi = std::max(g.mm_hi, mm[i]);
        }
    }
    for (auto& [id, g] : by_id) {
        auto& members = paths[id];
        std::sort(members.begin(), members.end());
        g.members = std::make_shared<const std::vector<std::string>>(std::move(members));
        std::vector<double>& f = focals[id];
        if (!f.empty()) {
            std::sort(f.begin(), f.end());
            g.focal = f[f.size() / 2];
            g.focal_lo = f.front();
            g.focal_hi = f.back();
        }
        out.groups.push_back(g);
    }
    // In folder order, then by size, camera and focal: what the rows are shown in.
    std::sort(out.groups.begin(), out.groups.end(), [](const PhotoGroup& a, const PhotoGroup& b) {
        return std::tie(a.dir, b.images, a.width, a.exif_camera, a.focal) <
               std::tie(b.dir, a.images, b.width, b.exif_camera, b.focal);
    });
    for (size_t i = 0; i < out.groups.size(); i++)
        for (size_t j = 0; j < i; j++) {
            const PhotoGroup &a = out.groups[i], &b = out.groups[j];
            if (a.dir == b.dir && a.width == b.width && a.height == b.height &&
                a.exif_camera == b.exif_camera && b.focal < a.focal)
                out.groups[i].rank++;
        }
#else
    (void)dir;
    (void)turn;
#endif
    return out;
}

const PreviewLens& preview_lens_for_frame(const std::vector<PreviewLens>& lenses,
                                          const std::string& folder, const std::string& path) {
    const std::string photo = fs::path(path).lexically_normal().generic_string();
    const PreviewLens* best = &lenses.front();
    long best_score = -1;
    for (const PreviewLens& lens : lenses) {
        if (lens.photos) {
            if (std::binary_search(lens.photos->begin(), lens.photos->end(), photo))
                return lens;
            continue;
        }
        const size_t n = lens.folder.size();
        const bool holds = n == 0 || folder == lens.folder ||
                           (folder.size() > n && folder.compare(0, n, lens.folder) == 0 &&
                            folder[n] == '/');
        const long score = (long)n * 2 + (lens.has_start ? 1 : 0);
        if (holds && score > best_score) {
            best = &lens;
            best_score = score;
        }
    }
    return *best;
}

std::vector<LensRow> lens_rows(const std::vector<PrepInput>& inputs,
                               const app::Pano360Options& pano,
                               const std::string& camera_model, const PhotoGroupLookup& photos,
                               bool per_image) {
    std::vector<LensRow> out;
    const std::vector<CameraGroup> groups = camera_groups(inputs);
    const std::vector<std::string> models = camera_group_models(inputs, groups, camera_model);
    for (size_t i = 0; i < groups.size(); i++) {
        const CameraGroup& g = groups[i];
        const PrepInput& in = inputs[g.input];
        if (in.pano360.valid() && input_pano(pano, in).mode != app::Pano360Mode::Off) continue;
        // A panorama has no intrinsics to start; a bag's cameras each have their own model.
        auto fitted = [](const std::string& m) { return lens_coefficient_count(m) >= 0 && m != "equirectangular"; };
        if (!fitted(models[i]) && !(in.is_bag && !lens_dirs(pano, in).empty())) continue;
        LensRow r;
        r.input = g.input;
        r.sub = g.sub;
        r.model = models[i];
        r.prefix = g.rel;
        // A packed photo's EXIF focal is the whole frame's, and its lenses are folders.
        const PhotoScan* scan =
            !in.is_video && in.packed_lenses < 2 && photos ? photos(in, g.sub, g.rel) : nullptr;
        if (scan && scan->groups.size() == 1) r.group = scan->groups[0];
        const std::vector<std::string> dirs = g.sub >= 0 ? std::vector<std::string>() : lens_dirs(pano, in);
        if (dirs.empty() && scan && scan->groups.size() > 1 && !per_image && !scan->collection) {
            // A row per group, its boxes on the input under the group's key.
            for (const PhotoGroup& pg : scan->groups) {
                r.group = pg;
                r.split = std::count_if(scan->groups.begin(), scan->groups.end(),
                                        [&](const PhotoGroup& o) { return o.dir == pg.dir; }) > 1;
                r.prefix = join(g.rel, pg.dir);
                r.lens = "@" + (g.sub >= 0 ? g.rel + "/" : std::string()) + pg.key();
                out.push_back(r);
            }
            continue;
        }
        if (g.sub >= 0) {
            out.push_back(r);
            continue;
        }
        if (dirs.empty()) {
            // One lens: a single-track video's is track 0.
            r.track = in.is_video ? 0 : -1;
            out.push_back(r);
            continue;
        }
        for (const std::string& d : dirs) {
            r.lens = d;
            r.prefix = join(g.rel, d);
            r.track = !in.is_bag && (in.is_video || in.packed_lenses >= 2) ? cam_track(d) : -1;
            if (in.is_bag) r.model = bag_folder_lens(in, d, models[i]);
            if (fitted(r.model)) out.push_back(r);
        }
    }
    return out;
}

std::vector<LensRow> lens_rows(const PrepJob& job, const std::string& camera_model) {
    return lens_rows(job.inputs, job.pano, camera_model);
}

LensPrior& lens_prior(std::vector<PrepInput>& inputs, const LensRow& row) {
    PrepInput& in = inputs[row.input];
    const bool group = !row.lens.empty() && row.lens[0] == '@';
    return row.sub >= 0 && !group ? in.subcameras[(size_t)row.sub].lens_prior : in.lens_priors[row.lens];
}

const LensPrior& lens_prior(const std::vector<PrepInput>& inputs, const LensRow& row) {
    static const LensPrior kNone;
    const PrepInput& in = inputs[row.input];
    const bool group = !row.lens.empty() && row.lens[0] == '@';
    if (row.sub >= 0 && !group) return in.subcameras[(size_t)row.sub].lens_prior;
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
        out[k].has_factory = fac || misfit > 0;
        out[k].factory_off = out[k].has_factory && p.factory == 0;
        if (out[k].factory_off) fac = nullptr, misfit = 0;
        out[k].factory_used = fac != nullptr;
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
                r.focal.exif = above->focal.exif;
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
            // The factory focal of the row above reads "^", not the next source down.
            const bool fac_above = fac && same_model && above->focal.factory &&
                                   above->focal_px == f && above->focal_ref_w == fac->width;
            if (fac && !fac_above) {
                r.focal_px = f;
                r.focal.factory = true;
                r.focal_ref_w = fac->width;
                r.focal_ref_h = fac->height;
            } else if (!fac_above && factor > 0 && frame_size && frame_size(row, w, h)) {
                // The input's own, as a scan's photographs bring it (LidarStep.h).
                r.focal_px = (double)factor * w;
                focal_legacy = true;
            } else if (!fac_above && row.group.focal > 0 &&
                       !(same_model && above->focal.exif && above->focal_px == row.group.focal &&
                         above->focal_ref_w == row.group.width)) {
                r.focal_px = row.group.focal;
                r.focal.exif = true;
                r.focal_ref_w = row.group.width;
                r.focal_ref_h = row.group.height;
            } else if (same_model) {
                r.focal_px = above->focal_px;
                r.focal_ref_w = above->focal_ref_w;
                r.focal_ref_h = above->focal_ref_h;
                r.focal.factory = above->focal.factory;
                r.focal.exif = above->focal.exif;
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
        if (focal_inherited) r.auto_exact = above->exact;
        else if (r.focal.factory) r.auto_exact = true;
        else if (focal_legacy) r.auto_exact = in.lens_exact;
        r.exact = p.exact >= 0 ? p.exact != 0 : r.auto_exact;
        if (!(r.focal_px > 0)) r.exact = r.auto_exact = false;
    }
    return out;
}

#ifdef SS_TOOL_SFM
// One calibration fitted to `m`, in pixels of its frame.
static bool fit_calibration(const sfm::LensCalibration& l, sfm::CamModel m, FactoryFit& out) {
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
#endif

bool fit_factory_lens(const std::string& path, int track, const std::string& model,
                      FactoryFit& out) {
    out = FactoryFit();
#ifdef SS_TOOL_SFM
    sfm::CamModel m;
    if (!sfm::parseCamModelName(model, m) || m == sfm::CamModel::Equirect) return false;
    if (track == kPhotoTrack) {
        // sfm's own reading and fit, which a run given only the photos uses.
        int w = 0, h = 0;
        sfm::LensCalibration l;
        sfm::LensFit f;
        if (!sfm::imageSize(path, w, h) || !sfm::djiPhotoLens(sfm::readXmpPacket(path), w, h, l) ||
            !sfm::lensParams(l, m, f) || f.params.size() < 3)
            return false;
        sfm::Camera c = sfm::Camera::defaultFor(0, w, h, 0, m);
        sfm::unpackColmap(c, f.params.data());
        out.width = w;
        out.height = h;
        out.fx = c.fx;
        out.fy = c.fy;
        out.cx = c.cx;
        out.cy = c.cy;
        // The table's distortion is the model's BA order, as --distortion's.
        const int n = sfm::camNumExtraParams(m);
        double d[12];
        sfm::packIntrinsics(c, d);
        const int off = sfm::camInfo(m).ba_focal;
        out.distortion.assign(d + off, d + off + std::max(n, 0));
        out.max_px = f.max_px;
        return true;
    }
    for (const sfm::LensCalibration& l : sfm::video_lenses(path))
        if (l.track == track && l.width > 0 && l.height > 0) return fit_calibration(l, m, out);
#else
    (void)path;
    (void)track;
    (void)model;
#endif
    return false;
}

// A bag topic's CameraInfo fitted to `model`; its own model as stated.
static bool fit_bag_calibration(const spirula::rosbag::Calibration& c, const std::string& model,
                                FactoryFit& out) {
    out = FactoryFit();
#ifdef SS_TOOL_SFM
    sfm::CamModel m;
    const int n = lens_coefficient_count(model);
    if (!c.valid || c.params.size() < 4 || n < 0 || !sfm::parseCamModelName(model, m) ||
        m == sfm::CamModel::Equirect)
        return false;
    if (spirula::rosbag::cli_model_name(c.model) == model) {
        out.width = c.width;
        out.height = c.height;
        out.fx = c.params[0];
        out.fy = c.params[1];
        out.cx = c.params[2];
        out.cy = c.params[3];
        out.distortion.assign(c.params.begin() + 4, c.params.end());
        out.distortion.resize((size_t)n, 0.0);
        return true;
    }
    sfm::LensCalibration l;
    return spirula::rosbag::bag_lens(c, l) && fit_calibration(l, m, out);
#else
    (void)c;
    (void)model;
    return false;
#endif
}

FactoryLookup factory_lookup_now() {
    auto fits = std::make_shared<std::map<std::string, std::optional<FactoryFit>>>();
    return [fits](const PrepInput& in, const LensRow& r) -> const FactoryFit* {
        if (in.is_bag) {
            const spirula::rosbag::TopicScan* t = bag_folder_topic(in, r.lens);
            if (!t) return nullptr;
            const std::string key = in.path + "\nbag\n" + r.lens + '\n' + r.model;
            auto it = fits->find(key);
            if (it == fits->end()) {
                FactoryFit f;
                it = fits->emplace(key, fit_bag_calibration(t->calib, r.model, f)
                                            ? std::optional<FactoryFit>(f)
                                            : std::nullopt).first;
            }
            return it->second ? &*it->second : nullptr;
        }
        const bool packed = !in.is_video && in.packed_lenses >= 2 && r.track >= 0;
        const bool photo = !packed && !in.is_video && !r.group.first.empty();
        if (!photo && !packed && (r.track < 0 || !in.is_video)) return nullptr;
        const std::string path = photo ? r.group.first : packed ? first_packed_photo(in.path) : in.path;
        if (path.empty()) return nullptr;
        const int track = photo ? kPhotoTrack : r.track;
        const std::string key = path + '\n' + std::to_string(track) + '\n' + r.model;
        auto it = fits->find(key);
        if (it == fits->end()) {
            FactoryFit f;
            it = fits->emplace(key, fit_factory_lens(path, track, r.model, f)
                                        ? std::optional<FactoryFit>(f)
                                        : std::nullopt).first;
        }
        return it->second ? &*it->second : nullptr;
    };
}

const FactoryFit* FactoryLensProbe::get(const std::string& path, int track,
                                        const std::string& model) {
    return _cache.get(path + '\n' + std::to_string(track) + '\n' + model,
                      [=](FactoryFit& out) { return fit_factory_lens(path, track, model, out); });
}

const FactoryFit* FactoryLensProbe::get_bag(const PrepInput& in, const std::string& folder,
                                            const std::string& model) {
    const spirula::rosbag::TopicScan* t = bag_folder_topic(in, folder);
    if (!t) return nullptr;
    const spirula::rosbag::Calibration c = t->calib;
    return _cache.get(in.path + "\nbag\n" + folder + '\n' + model,
                      [=](FactoryFit& out) { return fit_bag_calibration(c, model, out); });
}

const PhotoScan* PhotoGroupProbe::get(const std::string& dir, bool turn,
                                     const std::atomic<bool>* cancel) {
    return _cache.get(dir + (turn ? "\nturn" : ""), [=](PhotoScan& out) {
        out = scan_photo_groups(dir, turn);
        return true;
    }, cancel);
}

}  // namespace gui
