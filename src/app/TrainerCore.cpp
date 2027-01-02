// TrainerCore.cpp -- see TrainerCore.h.

#include "app/TrainerCore.h"
#include "app/EarlyStopping.h"
#include "app/RunName.h"
#include "checkpoint/RegionCameras.h"
#include "app/ForecastTrace.h"
#include "backend/api/BackendRuntime.h"
#include "core/Camera.h"
#include "core/Env.h"
#include "core/HardwareThreads.h"
#include "core/Parallel.h"
#include "core/SphericalBeta.h"
#include "core/SphericalVoronoi.h"
#include "core/Tensor.h"
#include "data/SceneTransform.h"
#include "data/GridBubble.h"
#include "app/EvalMetrics.h"
#include "checkpoint/Adapt.h"
#include "checkpoint/Resume.h"
#include "data/ResolutionSchedule.h"
#include "core/HostMemory.h"
#include "checkpoint/SplatPly.h"
#include "core/AtomicFile.h"
#include "core/Similarity.h"
#include "config/TrainConfigJson.h"
#include "core/ColorSpace.h"
#include "core/ImageFile.h"
#include "i18n/catalog/Log.h"
#include "data/CameraMath.h"
#include "data/ImageProbe.h"
#include "data/RandomPoints.h"
#include "data/StereoSeeds.h"
#include "data/ScenePartition.h"
#include "data/Json.h"
#include "data/JsonWrite.h"
#include "data/RegionProgram.h"
#include "data/RoiDocument.h"
#include "data/LabelField.h"
#include "dense/Artifact.h"
#include "data/Knn.h"
#include "kernels/loss/PcaReg.cuh"
#include "primitives/Primitive2DGS.cuh"
#include "sfm/core/Exif.h"

#ifndef _WIN32
#include <ftw.h>
#endif

#include "external/stb_image_write.h"

#include <algorithm>
#include <climits>
#include <array>
#include <cmath>
#include <map>
#include <condition_variable>
#include <cstdio>
#include <fstream>
#include <cstring>
#include <ctime>
#include <deque>
#include <numeric>
#include <random>
#include <stdexcept>
#include <thread>
#include <tuple>

#ifdef _OPENMP
#include <omp.h>
#endif

#ifndef SS_BACKEND_VULKAN
#include <cuda_runtime.h>  // check_cuda_runtime() driver/runtime preflight
#endif

namespace fs = std::filesystem;
namespace lmsg = spirula::i18n::msg::log;

// Progress lines carrying a path or a count. See i18n/Message.h: whole
// sentences with {0} placeholders, never concatenated fragments.
static std::string lfmt(const spirula::i18n::Msg& m,
                        std::initializer_list<spirula::i18n::Arg> a) {
    return spirula::i18n::format(m, a);
}

namespace spirula {

int progressive_short_side(const PostSplitCameras& post, const std::vector<int32_t>& train_indices) {
    std::vector<int> sides;
    for (const int32_t i : train_indices)
        for (int k = 0; k < post.K_per_camera[(size_t)i]; ++k) {
            const size_t j = (size_t)post.post_offsets[(size_t)i] + (size_t)k;
            sides.push_back(std::min(post.post_widths[j], post.post_heights[j]));
        }
    if (sides.empty()) return 0;
    std::nth_element(sides.begin(), sides.begin() + sides.size() / 2, sides.end());
    return sides[sides.size() / 2];
}

progressive::Setpoints resolution_setpoints(const TrainConfig& c, int short_side) {
    const bool unset = !c.progressive_resolution.has_value();
    if (!unset && !*c.progressive_resolution) return {};
    if (!c.progressive_resolution_schedule.empty())
        return progressive::parse_setpoints(c.progressive_resolution_schedule);
    const int start = unset
        ? progressive::automatic_start_divisor(short_side, c.progressive_resolution_min_pixels)
        : c.progressive_resolution_start;
    if (unset && start < 2) return {};
    return progressive::automatic_setpoints(start, c.progressive_resolution_full_at, c.num_iterations);
}

// Recursive delete. Was nftw rather than std::filesystem::remove_all because
// libtorch interposed its own std::filesystem symbols; torch is gone, so this
// can become remove_all whenever someone wants to.
static void remove_tree(const std::filesystem::path& p) {
#ifndef _WIN32
    nftw(p.string().c_str(),
         [](const char* f, const struct stat*, int, struct FTW*) {
             return ::remove(f);
         }, 16, FTW_DEPTH | FTW_PHYS);
#else
    std::filesystem::remove_all(p);
#endif
}

static LpipsHooks& lpips_hooks() {
    static LpipsHooks hooks;
    return hooks;
}

void set_lpips_hooks(LpipsHooks hooks) { lpips_hooks() = std::move(hooks); }

bool lpips_wanted(const TrainConfig& cfg) {
    return cfg.eval_lpips && cfg.eval_mode != "all";
}

// ===========================================================================
// Color-space handling
// ===========================================================================

Mat3f gamut_to_rec709(const std::string& name) {
    return colorspace::gamut_to_rec709(name);
}

Mat3f invert3x3(const Mat3f& m) { return colorspace::invert3x3(m); }

// "none" is how both front ends spell unset for a string field, and the GUI
// writes it literally when a preset gave the field a value.
static bool unset(const std::string& v) { return v.empty() || v == "none"; }

// "Rec.709" is the config saying "sRGB, and do not take the file's word for
// it"; resolved it is the identity, same as unset.
static std::string resolved_gamut(const std::string& name) {
    return name == "Rec.709" ? std::string() : name;
}

ColorResolution resolve_color(const TrainConfig& c) {
    ColorResolution r;
    r.image_gamut    = unset(c.image_color_gamut)
                           ? std::string() : resolved_gamut(c.image_color_gamut);
    r.image_linear   = c.image_color_is_linear.value_or(false);
    r.image_transfer = colorspace::transfer_or(c.image_color_transfer,
                                               colorspace::Transfer::Srgb);

    // Every half not declared falls back to the images: the splats so the
    // render lands back in the input's space, the points because SfM samples
    // them from those images.
    r.splat_gamut = unset(c.splat_color_gamut) ? r.image_gamut
                                               : resolved_gamut(c.splat_color_gamut);
    r.splat_linear = c.splat_color_is_linear.value_or(r.image_linear);
    r.splat_transfer = colorspace::transfer_or(c.splat_color_transfer, r.image_transfer);

    r.point_gamut = unset(c.point_color_gamut) ? r.image_gamut
                                               : resolved_gamut(c.point_color_gamut);
    r.point_linear = c.point_color_is_linear.value_or(r.image_linear);
    r.point_transfer = colorspace::transfer_or(c.point_color_transfer, r.image_transfer);
    return r;
}

static WarpFaceFit resolve_face_fit(const TrainConfig& c) {
    if (c.warp_face_fit == "uniform")  return WarpFaceFit::Uniform;
    if (c.warp_face_fit == "per-face") return WarpFaceFit::PerFace;
    throw std::runtime_error("unknown warp_face_fit: " + c.warp_face_fit);
}

// What `depths/` measures when the flag does not say. `spirula geometry`
// writes ray depth exactly when it had to split the frame, so this asks the
// same question of the same lens. Wrong is silent: the loss still trains, on
// a depth field bent by a secant.
bool resolve_ray_depth(const TrainConfig& c, const ParsedDataset& ds) {
    if (c.input_depth_is_ray_depth.has_value()) return *c.input_depth_is_ray_depth;
    int64_t wide = 0, voters = 0;
    for (int64_t i = 0; i < ds.num_cameras; i++) {
        // A frame with no depth map has no opinion on what the depth maps are.
        if (!ds.depth_filenames.empty() && ds.depth_filenames[(size_t)i].empty())
            continue;
        voters++;
        if (camhost::splits_to_pinhole_faces(ds.camera_models[(size_t)i],
                                             ds.widths[(size_t)i],
                                             ds.heights[(size_t)i],
                                             ds.intrins[(size_t)i * 4 + 0],
                                             ds.intrins[(size_t)i * 4 + 1]))
            wide++;
    }
    // A dataset that mixes the two has no right answer; the majority is the
    // one that leaves fewer frames misread.
    return wide * 2 > voters;
}


// ===========================================================================
// LR schedule. std::nullopt for `lr_final` means "constant at `lr`".
// ===========================================================================

float scheduled_lr(int step, int max_steps, float lr,
                   std::optional<float> lr_final,
                   std::optional<int> warmup) {
    float s = lr;
    if (lr_final.has_value() && lr != 0.0f && *lr_final != 0.0f)
        s = lr * std::pow(*lr_final / lr,
                          std::min((float)step / (float)std::max(max_steps, 1), 1.0f));
    if (warmup.has_value())
        s = std::min(s, lr * std::min((float)step / (float)std::max(*warmup, 1), 1.0f));
    return s;
}

// Rates without a final value stay put until late_lr_start, then fall to
// late_lr_scale: the noise of one image per step settles, detail still forms.
float late_lr_factor(int step, int max_steps, float scale, float start) {
    const float t = std::min((float)step / (float)std::max(max_steps, 1), 1.0f);
    if (!(t > start) || !(start < 1.0f)) return 1.0f;
    return std::pow(scale, (t - start) / (1.0f - start));
}


// ===========================================================================
// Splat seeding (3dgs branch)
// ===========================================================================

// Seed colour, point space -> splat space, meeting at the display value both
// map to. The tone round trip only runs when the curves differ: the clipped
// ones do not invert.
class PointToSplat {
public:
    explicit PointToSplat(const ColorResolution& c)
        : c_(c), identity_(c.point_is_splat()),
          to_709_(gamut_to_rec709(c.point_gamut)),
          from_709_(invert3x3(gamut_to_rec709(c.splat_gamut))) {}

    void operator()(float col[3]) const {
        if (identity_) return;
        for (int d = 0; d < 3; d++)
            if (!c_.point_linear) col[d] = colorspace::srgb_to_linear(col[d]);
        colorspace::apply3x3(to_709_, col);
        if (c_.point_transfer != c_.splat_transfer)
            for (int d = 0; d < 3; d++)
                col[d] = colorspace::tone_decode(
                    colorspace::tone_encode(col[d], c_.point_transfer),
                    c_.splat_transfer);
        colorspace::apply3x3(from_709_, col);
        for (int d = 0; d < 3; d++)
            if (!c_.splat_linear) col[d] = colorspace::linear_to_srgb(col[d]);
    }

private:
    const ColorResolution& c_;
    bool identity_;
    Mat3f to_709_, from_709_;
};

// Suppress initial scales in sparse areas by capping against projected footprint.
static void suppress_initial_scales(SeedSplats& s, int64_t n_distinct,
                                    const PostSplitCameras& post) {
    if (post.n_post <= 0 || n_distinct <= 0 || s.num <= 0) return;
    const int64_t num = s.num;
    constexpr double kPi = 3.14159265358979323846;
    const int EQUIRECT_V = (int)CameraModelType::EQUIRECTANGULAR;
    std::vector<float> log_scales((size_t)n_distinct, -1e30f);
    std::vector<bool> has_camera((size_t)n_distinct, false);

    #pragma omp parallel for schedule(dynamic, 256) num_threads(spirula::omp_threads())
    for (int64_t i = 0; i < n_distinct; i++) {
        const float x = s.means[(size_t)i * 3 + 0];
        const float y = s.means[(size_t)i * 3 + 1];
        const float z = s.means[(size_t)i * 3 + 2];
        float max_sc = -1e30f;
        bool visible = false;
        for (int64_t c = 0; c < post.n_post; c++) {
            const float* vm = &post.viewmats[(size_t)c * 16];
            const float* intr = &post.intrins[(size_t)c * 4];
            const int W = post.post_widths[(size_t)c];
            const int H = post.post_heights[(size_t)c];
            if (W <= 0 || H <= 0) continue;

            const float px = vm[0]*x + vm[1]*y + vm[2]*z + vm[3];
            const float py = vm[4]*x + vm[5]*y + vm[6]*z + vm[7];
            const float pz = vm[8]*x + vm[9]*y + vm[10]*z + vm[11];

            if (post.post_models[(size_t)c] == EQUIRECT_V) {
                const float D2 = px*px + py*py + pz*pz;
                if (D2 <= 1e-8f) continue;
                const float det = ((float)W * (float)H) / (4.0f * (float)kPi * D2);
                if (det <= 1e-12f) continue;
                const float sc = 0.5f * std::log(((float)W * (float)H) / (det * det));
                if (sc > max_sc) { max_sc = sc; visible = true; }
                continue;
            }

            if (pz <= 1e-4f) continue;
            const float rz = 1.0f / pz;
            const float u = px * rz;
            const float v = py * rz;
            const float fx = intr[0], fy = intr[1], cx = intr[2], cy = intr[3];
            if (fx <= 0.0f || fy <= 0.0f) continue;
            const float x_px = fx * u + cx;
            const float y_px = fy * v + cy;
            const float margin_x = 0.15f * (float)W;
            const float margin_y = 0.15f * (float)H;
            if (x_px < -margin_x || x_px > (float)W + margin_x ||
                y_px < -margin_y || y_px > (float)H + margin_y)
                continue;

            const float det = (fx * fy * rz * rz) * (fx * fy * rz * rz) * (1.0f + u * u + v * v);
            if (det <= 1e-12f) continue;
            const float sc = 0.5f * std::log(((float)W * (float)H) / det);
            if (sc > max_sc) { max_sc = sc; visible = true; }
        }
        if (visible) {
            log_scales[(size_t)i] = -max_sc;
            has_camera[(size_t)i] = true;
        }
    }

    double sum_orig = 0.0;
    for (int64_t i = 0; i < num; i++) sum_orig += s.scales[(size_t)i * 3];
    const double original_mean = sum_orig / (double)num;

    double sum_ls = 0.0;
    int64_t count_ls = 0;
    for (int64_t i = 0; i < n_distinct; i++) {
        if (has_camera[(size_t)i]) {
            sum_ls += log_scales[(size_t)i];
            count_ls++;
        }
    }
    if (count_ls == 0) return;

    const float offset = (float)(original_mean - (sum_ls / (double)count_ls));
    for (int64_t i = 0; i < n_distinct; i++)
        if (has_camera[(size_t)i]) log_scales[(size_t)i] += offset;

    for (int64_t i = 0; i < num; i++) {
        const int64_t src = i % n_distinct;
        if (has_camera[(size_t)src])
            for (int d = 0; d < 3; d++)
                s.scales[(size_t)i * 3 + d] =
                    std::min(s.scales[(size_t)i * 3 + d], log_scales[(size_t)src]);
    }

    double sum_new = 0.0;
    for (int64_t i = 0; i < num; i++) sum_new += s.scales[(size_t)i * 3];
    const float re_offset = (float)(original_mean - (sum_new / (double)num));
    for (int64_t i = 0; i < num * 3; i++) s.scales[(size_t)i] += re_offset;
}

SeedSplats seed_splats(const ColmapPoints3D& pts, const TrainConfig& cfg,
                       const ColorResolution& color,
                       const PostSplitCameras* post) {
    std::mt19937 rng(42);
    std::normal_distribution<float> gauss(0.f, 1.f);
    std::uniform_real_distribution<float> uni(0.f, 1.f);

    float scale_init   = cfg.scale_init.value_or(0.5f);
    float opacity_init = cfg.opacity_init.value_or(0.1f);

    // Resolve seed count into [min_init, cap_max].
    int64_t n_src = pts.num();
    if (n_src == 0) throw std::runtime_error("seed_splats: empty point cloud");
    int64_t min_init = std::max<int64_t>(
        (int64_t)(std::min(cfg.min_init_fraction, 1.0f) * cfg.cap_max), 1);
    min_init = std::min<int64_t>(min_init, cfg.cap_max);

    std::vector<int64_t> pick;
    if (n_src > cfg.cap_max) {
        pick.resize(n_src);
        std::iota(pick.begin(), pick.end(), 0);
        std::shuffle(pick.begin(), pick.end(), rng);
        pick.resize(cfg.cap_max);
    } else {
        // Repeat modulo when under min_init; the repeats are jittered apart
        // below, and pick[0 .. n_src) stay one per source point.
        int64_t n = std::max(n_src, min_init);
        pick.resize(n);
        for (int64_t i = 0; i < n; i++) pick[i] = i % n_src;
    }
    const int64_t n_distinct = std::min<int64_t>((int64_t)pick.size(), n_src);
    const int64_t num = (int64_t)pick.size();
    const int64_t cap = cfg.preallocate_splat_tensors
        ? std::max<int64_t>(num, cfg.cap_max) : num;
    const ColorBasis basis{cfg.sh_degree, cfg.sb_lobes};
    const int64_t K = basis.coeffs();

    SeedSplats s;
    s.num = num;
    s.means.assign(cap * 3, 0.f);
    s.quats.assign(cap * 4, 0.f);
    s.scales.assign(cap * 3, 0.f);
    s.opacities.assign(cap * 1, 0.f);
    s.features_dc.assign(cap * 3, 0.f);
    s.features_sh.assign(cap * K * 3, 0.f);

    // `pts` is in the training frame already: load_dataset() applied
    // relative_scale to it along with the cameras.
    for (int64_t i = 0; i < num; i++)
        for (int d = 0; d < 3; d++)
            s.means[i*3 + d] = (float)pts.xyz[pick[i]*3 + d];

    // log(scale_init * sqrt(mean d^2 of 4-NN)) over xyz, over the DISTINCT
    // points: a repeat is its own zero-distance neighbor, and would seed
    // every splat at log(1e-8).
    std::vector<float> nn = knn::mean_knn_dist(s.means, n_distinct, 4);
    for (int64_t i = 0; i < num; i++) {
        float d = nn[i % n_distinct];
        // Scatter the repeats through the neighborhood they copy.
        if (i >= n_distinct)
            for (int k = 0; k < 3; k++)
                s.means[i*3 + k] += 0.25f * d * gauss(rng);
        float v = std::log(scale_init * d + 1e-8f);
        s.scales[i*3+0] = s.scales[i*3+1] = s.scales[i*3+2] = v;
    }
    if (cfg.suppress_initial_scales && post && post->n_post > 0)
        suppress_initial_scales(s, n_distinct, *post);

    for (int64_t i = 0; i < num; i++) {
        float q[4] = {gauss(rng), gauss(rng), gauss(rng), gauss(rng)};
        float qn = std::sqrt(q[0]*q[0] + q[1]*q[1] + q[2]*q[2] + q[3]*q[3]);
        for (int d = 0; d < 4; d++) s.quats[i*4 + d] = q[d] / std::max(qn, 1e-12f);
        s.opacities[i] = std::log(opacity_init / (1.f - opacity_init));
    }

    // Seed colors. Uniform-color clouds are randomized.
    bool all_same = true;
    for (int64_t i = 0; i < num && all_same; i++)
        for (int d = 0; d < 3; d++)
            if (pts.rgb[pick[i]*3 + d] != pts.rgb[pick[0]*3]) { all_same = false; break; }
    const PointToSplat to_splat(color);
    for (int64_t i = 0; i < num; i++) {
        float col[3];
        for (int d = 0; d < 3; d++)
            col[d] = all_same ? uni(rng) : pts.rgb[pick[i]*3 + d] / 255.f;
        to_splat(col);
        for (int d = 0; d < 3; d++)
            s.features_dc[i*3 + d] = (col[d] - 0.5f) / 0.28209479177387814f;
    }
    for (int64_t i = 0; i < num; i++)
        for (int l = 0; l < basis.sb_lobes; l++)
            sb::init_lobe(uni(rng), uni(rng),
                          &s.features_sh[(size_t)((i * K + basis.sh_coeffs()) * 3 +
                                                  sb::kLobeFloats * l)]);
    return s;
}

SeedSplats seed_splats_from_ply(const std::string& path, const TrainConfig& cfg,
                                const ColorResolution& color) {
    constexpr float kSHC0 = 0.28209479177387814f;  // band-0 SH, colour <-> DC
    if (!is_splat_ply(path))
        throw std::runtime_error(
            path + ": not a 3D Gaussian Splatting PLY (no opacity / scale / rot "
            "properties). A plain point cloud is a dataset's seed cloud, not an "
            "--init-ply.");
    SplatCloud src = read_splat_ply(path, cfg.sh_degree > 0 || cfg.sb_lobes > 0);
    if (src.num == 0) throw std::runtime_error(path + ": no splats in file");

    std::vector<int64_t> pick((size_t)src.num);
    std::iota(pick.begin(), pick.end(), (int64_t)0);
    if (src.num > cfg.cap_max) {
        // Faintest out first, as checkpoint adaptation does (checkpoint/Adapt.h).
        std::partial_sort(pick.begin(), pick.begin() + cfg.cap_max, pick.end(),
                          [&](int64_t a, int64_t b) {
                              return src.opacities[(size_t)a] >
                                     src.opacities[(size_t)b];
                          });
        pick.resize((size_t)cfg.cap_max);
    }

    const int64_t num = (int64_t)pick.size();
    const int64_t cap = cfg.preallocate_splat_tensors
        ? std::max<int64_t>(num, cfg.cap_max) : num;
    const ColorBasis basis{cfg.sh_degree, cfg.sb_lobes};
    const int64_t K = basis.coeffs();
    const int64_t K_src = src.coeffs();
    const int64_t K_copy = std::min<int64_t>(basis.sh_coeffs(), src.basis().sh_coeffs());
    std::mt19937 rng(42);
    std::uniform_real_distribution<float> uni(0.f, 1.f);

    SeedSplats s;
    s.num = num;
    s.means.assign((size_t)cap * 3, 0.f);
    s.quats.assign((size_t)cap * 4, 0.f);
    s.scales.assign((size_t)cap * 3, 0.f);
    s.opacities.assign((size_t)cap, 0.f);
    s.features_dc.assign((size_t)cap * 3, 0.f);
    s.features_sh.assign((size_t)cap * K * 3, 0.f);

    const float rescale = cfg.relative_scale.value_or(1.0f);
    const float log_rescale = std::log(std::max(rescale, 1e-12f));
    const PointToSplat to_splat(color);

    for (int64_t i = 0; i < num; i++) {
        const int64_t j = pick[(size_t)i];
        for (int d = 0; d < 3; d++) {
            s.means[i*3 + d]  = src.means[j*3 + d] * rescale;
            s.scales[i*3 + d] = src.scales[j*3 + d] + log_rescale;
        }
        float qn = 0.f;
        for (int d = 0; d < 4; d++) qn += src.quats[j*4 + d] * src.quats[j*4 + d];
        qn = std::sqrt(qn);
        for (int d = 0; d < 4; d++)
            s.quats[i*4 + d] = src.quats[j*4 + d] / std::max(qn, 1e-12f);
        s.opacities[i] = src.opacities[j];

        float col[3];
        for (int d = 0; d < 3; d++)
            col[d] = src.features_dc[j*3 + d] * kSHC0 + 0.5f;
        to_splat(col);
        for (int d = 0; d < 3; d++)
            s.features_dc[i*3 + d] = (col[d] - 0.5f) / kSHC0;

        // A gamut change is linear and the DC carries it; the view-dependent
        // terms ride an encoded curve, so they come across as they are and the
        // first refinements re-fit them. Lobes the file lacks start fresh.
        for (int64_t k = 0; k < K_copy; k++)
            for (int d = 0; d < 3; d++)
                s.features_sh[(i*K + k)*3 + d] =
                    src.features_sh[(j*K_src + k)*3 + d];
        float* lobes =
            s.features_sh.data() + (i * K + basis.sh_coeffs()) * 3;
        const float* src_lobes =
            src.features_sh.data() + (j * K_src + src.basis().sh_coeffs()) * 3;
        for (int l = 0; l < basis.sb_lobes; l++) {
            if (l < src.sb_lobes)
                std::copy(src_lobes + sb::kLobeFloats * l,
                          src_lobes + sb::kLobeFloats * (l + 1),
                          lobes + sb::kLobeFloats * l);
            else
                sb::init_lobe(uni(rng), uni(rng), lobes + sb::kLobeFloats * l);
        }
    }
    return s;
}

void append_point_seeds(SeedSplats& s, const ColmapPoints3D& pts,
                        const TrainConfig& cfg, const ColorResolution& color,
                        const PostSplitCameras* post) {
    const int64_t room = (int64_t)cfg.cap_max - s.num;
    if (room <= 0 || pts.num() == 0) return;

    // seed_splats() budgets against cap_max, so the room left over IS the cap
    // for this half; compact, because it is copied into `s` row by row.
    TrainConfig sub = cfg;
    sub.cap_max = (int)room;
    sub.preallocate_splat_tensors = false;
    SeedSplats p = seed_splats(pts, sub, color, post);

    const int64_t K = ColorBasis{cfg.sh_degree, cfg.sb_lobes}.coeffs();
    const int64_t at = s.num, total = s.num + p.num;
    if ((int64_t)s.opacities.size() < total) {
        s.means.resize((size_t)total * 3, 0.f);
        s.quats.resize((size_t)total * 4, 0.f);
        s.scales.resize((size_t)total * 3, 0.f);
        s.opacities.resize((size_t)total, 0.f);
        s.features_dc.resize((size_t)total * 3, 0.f);
        s.features_sh.resize((size_t)total * K * 3, 0.f);
    }
    for (int64_t i = 0; i < p.num; i++) {
        for (int d = 0; d < 3; d++) {
            s.means[(at + i)*3 + d]        = p.means[i*3 + d];
            s.scales[(at + i)*3 + d]       = p.scales[i*3 + d];
            s.features_dc[(at + i)*3 + d]  = p.features_dc[i*3 + d];
        }
        for (int d = 0; d < 4; d++)
            s.quats[(at + i)*4 + d] = p.quats[i*4 + d];
        s.opacities[at + i] = p.opacities[i];
        for (int64_t k = 0; k < K; k++)
            for (int d = 0; d < 3; d++)
                s.features_sh[((at + i)*K + k)*3 + d] = p.features_sh[(i*K + k)*3 + d];
    }
    s.num = total;
}


// ===========================================================================
// Per-step EngineStepConfig
// ===========================================================================

namespace {

int perceptual_loss_int(const std::string& loss) {
    if (loss == "ssim")     return (int)PerceptualLoss::Ssim;
    if (loss == "ssim_blur_tolerant") return (int)PerceptualLoss::SsimBlurTolerant;
    if (loss == "s_cielab") return (int)PerceptualLoss::SCielab;
    if (loss == "flip")     return (int)PerceptualLoss::Flip;
    throw std::runtime_error("unknown perceptual_loss: " + loss);
}

// `auto` is the contrast-structure half of SSIM, S-CIELAB, or FLIP's feature
// error, whichever the loss is: the map comes from the kernel it runs anyway.
int densify_loss_map_mode_int(const std::string& mode, const std::string& loss) {
    if (mode == "auto")
        return loss == "s_cielab" ? (int)DensifyLossMapMode::SCielab
             : loss == "flip"     ? (int)DensifyLossMapMode::FlipFeature
                                  : (int)DensifyLossMapMode::SsimContrastStruct;
    if (mode == "none")              return 0;
    if (mode == "loss_full")         return 1;
    if (mode == "ssim_full")         return 2;
    if (mode == "ssim_cs")           return 3;
    if (mode == "ssim_structure")    return 4;
    if (mode == "edge_aware")        return 5;
    if (mode == "robust_edge_aware") return 6;
    if (mode == "loss_full_nms")       return 7;
    if (mode == "ssim_full_nms")       return 8;
    if (mode == "ssim_cs_nms")         return 9;
    if (mode == "ssim_structure_nms")  return 10;
    if (mode == "s_cielab")            return 11;
    if (mode == "s_cielab_nms")        return 12;
    if (mode == "flip")                return 13;
    if (mode == "flip_nms")            return 14;
    if (mode == "flip_feature")        return 15;
    if (mode == "flip_feature_nms")    return 16;
    throw std::runtime_error("unknown densify_loss_map_mode: " + mode);
}

DeadCriterion dead_criterion_enum(const std::string& c) {
    if (c == "opacity")    return DeadCriterion::Opacity;
    if (c == "max_weight") return DeadCriterion::MaxWeight;
    if (c == "either")     return DeadCriterion::Either;
    throw std::runtime_error("unknown dead_criterion: " + c);
}

// Steps between two probes of the PCA regularizer before it starts.
constexpr int kPcaRegProbeEvery = 50;

PcaRegKnn pca_reg_knn_enum(const std::string& m) {
    if (m == "exact")              return PcaRegKnn::Exact;
    if (m == "exact-cached")       return PcaRegKnn::ExactCached;
    if (m == "morton")             return PcaRegKnn::Morton;
    if (m == "morton-cached")      return PcaRegKnn::MortonCached;
    if (m == "morton-best")        return PcaRegKnn::MortonBest;
    if (m == "morton-best-cached") return PcaRegKnn::MortonBestCached;
    throw std::runtime_error("unknown pca_reg_knn: " + m);
}

int densify_accum_mode_int(const std::string& mode) {
    if (mode == "max") return (int)DensifyAccumMode::Max;
    if (mode == "sum") return (int)DensifyAccumMode::Sum;
    if (mode == "avg") return (int)DensifyAccumMode::Avg;
    throw std::runtime_error("unknown densify_accum_mode: " + mode);
}

std::string parser_seed(const std::string& seed) {
    return seed == spirula::dense::kSparseSeed ? std::string() : seed;
}

// 0 -> 1 over `steps`, full weight throughout when steps <= 0.
float warmup_ramp(int step, int steps, const std::string& schedule) {
    if (steps <= 0) return 1.0f;
    const float t = std::min((float)step / (float)steps, 1.0f);
    if (schedule == "linear")    return t;
    if (schedule == "cosine")    return 0.5f * (1.0f - std::cos(3.14159265f * t));
    if (schedule == "quadratic") return t * t;
    if (schedule == "quartic")   return (t * t) * (t * t);
    if (schedule == "step")      return t >= 1.0f ? 1.0f : 0.0f;
    throw std::runtime_error("unknown warm-up schedule: " + schedule);
}

}  // namespace

std::array<float, (int)LossWeightIndex::length>
build_loss_weights(const TrainConfig& c, int step) {
    const float dist_factor =
        warmup_ramp(step, c.distortion_reg_warmup, c.distortion_reg_warmup_schedule);
    const float median_factor =
        warmup_ramp(step, c.median_warmup, c.median_warmup_schedule);
    const float alpha_reg_factor =
        warmup_ramp(step, c.alpha_reg_warmup, c.alpha_reg_warmup_schedule);
    const float alpha_loss_factor =
        warmup_ramp(step, c.alpha_loss_warmup, c.alpha_loss_warmup_schedule);
    float mask = train_mask_applies_alpha_loss(c) ? 1.0f : 0.0f;

    float w_rgb_l1 = std::max(0.0f, c.l1_weight);
    float w_rgb_l2 = std::max(0.0f, c.l2_weight);
    float w_y_l1   = std::max(0.0f, c.l1_weight_y);
    float w_y_l2   = std::max(0.0f, c.l2_weight_y);
    float w_u_l2   = std::max(0.0f, c.l2_weight_u);
    float w_v_l2   = std::max(0.0f, c.l2_weight_v);
    float total = w_rgb_l1 + w_rgb_l2 + w_y_l1 + w_y_l2 + w_u_l2 + w_v_l2;
    float scale = total > 0.0f ? (1.0f - c.ssim_lambda) / total : 0.0f;

    std::array<float, (int)LossWeightIndex::length> w{};
    w[(int)LossWeightIndex::RgbSupL1]      = w_rgb_l1 * scale;
    w[(int)LossWeightIndex::RgbSupL2]      = w_rgb_l2 * scale;
    w[(int)LossWeightIndex::YSupL1]        = w_y_l1 * scale;
    w[(int)LossWeightIndex::YSupL2]        = w_y_l2 * scale;
    w[(int)LossWeightIndex::USupL2]        = w_u_l2 * scale;
    w[(int)LossWeightIndex::VSupL2]        = w_v_l2 * scale;
    w[(int)LossWeightIndex::DepthSup]      = c.depth_supervision_weight;
    w[(int)LossWeightIndex::NormalSup]     = c.normal_supervision_weight;
    w[(int)LossWeightIndex::AlphaSup]      = mask * c.alpha_loss_weight * alpha_loss_factor;
    w[(int)LossWeightIndex::AlphaSupUnder] = mask * c.alpha_loss_weight_under;
    w[(int)LossWeightIndex::NormalReg]     = c.normal_reg_weight * dist_factor;
    w[(int)LossWeightIndex::AlphaReg]      = c.alpha_reg_weight * alpha_reg_factor;
    w[(int)LossWeightIndex::RgbDistReg]    = c.rgb_distortion_reg * dist_factor;
    w[(int)LossWeightIndex::DepthDistReg]  = c.depth_distortion_reg * dist_factor;
    w[(int)LossWeightIndex::NormalDistReg] = c.normal_distortion_reg * dist_factor;
    w[(int)LossWeightIndex::MeanMedianDepthSup]    = median_factor * c.mean_median_depth_weight;
    w[(int)LossWeightIndex::MedianDepthNormalReg]  = median_factor * c.median_depth_normal_reg_weight;
    w[(int)LossWeightIndex::MedianNormalSup]       = median_factor * c.median_normal_supervision_weight;
    w[(int)LossWeightIndex::MedianRenderNormalReg] = median_factor * c.median_render_normal_reg_weight;
    return w;
}

EngineStepConfig build_step_config(const TrainConfig& c, const RunState& st, int step) {
    int max_steps_lr = c.max_steps.value_or(c.num_iterations);
    float alpha = st.train_frame_scale;
    EngineStepConfig cfg;

    // ---- loss ----------------------------------------------------------
    cfg.loss.weights = build_loss_weights(c, step);
    if (c.pgsr_enabled()) {
        const float ramp = warmup_ramp(step, c.pgsr_warmup, c.pgsr_warmup_schedule);
        cfg.planar.weights = {ramp*c.pgsr_smooth_weight, ramp*c.pgsr_geo_weight,
                              ramp*c.pgsr_ncc_weight};
        cfg.planar.tau = c.pgsr_reprojection_threshold;
        cfg.planar.neighbors = c.pgsr_neighbors;
    }
    cfg.loss.w_ssim = c.ssim_lambda;
    // A hash of the step picks the steps rendered with PlayCanvas's kernel: cut at sigma = 4
    // (2 sqrt(2) standard deviations), the tail renormalized to reach zero there.
    cfg.loss.raster_kernel_cut =
        (float)((uint32_t)step * 2654435761u) < c.viewer_kernel_fraction * 4294967296.0f ? 4.0f : 0.0f;
    cfg.loss.perceptual_loss = perceptual_loss_int(c.perceptual_loss);
    cfg.loss.num_loss_scales = c.num_loss_scales + 1;
    cfg.loss.loss_scale_min_pixels = c.loss_scale_min_pixels;
    int loss_map_mode =
        densify_loss_map_mode_int(c.densify_loss_map_mode, c.perceptual_loss);
    // blend >= 1: world-grad score only, loss map has no consumer.
    if (c.densify_score_blend_world_grad >= 1.0f) loss_map_mode = 0;
    // Error maps and world-grad scores are only consumed while densification can run.
    const bool densify_ongoing = densify_scoring_active(
        c.refine_every, c.refine_stop_iter, c.refine_stop_num_iter, step, c.num_iterations);
    cfg.loss.loss_map_mode = loss_map_mode;
    cfg.loss.compute_loss_map = (loss_map_mode != 0) && densify_ongoing;
    cfg.loss.robust_edge_aware_quantile = c.densify_robust_edge_aware_quantile;
    cfg.loss.nms_falloff = c.densify_nms_falloff;
    cfg.loss.loss_map_normalize = c.densify_loss_map_normalize;
    cfg.loss.loss_map_clip_quantile = c.densify_loss_map_clip_quantile;
    cfg.loss.loss_map_power = c.densify_loss_map_power;
    // The learned score's update needs the ratio map's weighted mean.
    cfg.loss.loss_map_accum_mode = c.densify_learned_score
        ? (int)DensifyAccumMode::Avg : densify_accum_mode_int(c.densify_accum_mode);
    cfg.loss.saturation_threshold = c.loss_saturation_threshold;
    cfg.loss.luminance_normalization = c.loss_luminance_normalization;
    cfg.loss.overexposure_reg_weight = c.overexposure_reg;
    if (st.bilagrid_rgb_init || st.ppisp_init) {
        cfg.loss.color_shift_reg_weight = c.color_shift_reg_weight;
        cfg.loss.color_shift_reg_beta =
            std::max(0.0f, 1.0f - 1.0f / std::max(c.color_shift_reg_ema_period, 1));
    }
    cfg.loss.input_depth_is_ray_depth = st.input_depth_is_ray_depth;
    cfg.loss.segment_and_ignore_mask = train_mask_is_segment_and_ignore(c);

    // ---- optim ---------------------------------------------------------
    float means_lr = scheduled_lr(step, max_steps_lr, c.means_lr, c.means_lr_final);
    if (!c.use_scale_agnostic_mean) means_lr *= alpha;
    cfg.optim.lr_means       = means_lr;
    cfg.optim.lr_projective_depth = scheduled_lr(step,max_steps_lr,
        c.projective_depth_lr,c.projective_depth_lr_final);
    cfg.optim.projective_photometric = true;
    for (auto loss : {LossWeightIndex::NormalReg,LossWeightIndex::DepthDistReg,
                     LossWeightIndex::NormalDistReg,LossWeightIndex::MeanMedianDepthSup,
                     LossWeightIndex::MedianDepthNormalReg,LossWeightIndex::MedianNormalSup,
                     LossWeightIndex::MedianRenderNormalReg})
        if (cfg.loss.weights[(int)loss] != 0) cfg.optim.projective_photometric = false;
    const float late = late_lr_factor(step, max_steps_lr, c.late_lr_scale, c.late_lr_start);
    // What a short run raises to keep up; opacity lags the most, and position
    // gains nothing from it. Past its steps the boost fades out over as many
    // again, so a run made longer ends at the rates of a full one.
    float boost = c.rate_boost;
    if (c.rate_boost_steps > 0) {
        const float left = 2.0f - (float)step / (float)c.rate_boost_steps;
        boost = 1.0f + (boost - 1.0f) * std::clamp(left, 0.0f, 1.0f);
    }
    const float boost_opacity = boost * boost;
    const float boost_color = std::sqrt(boost);
    cfg.optim.lr_quats       = boost * late * scheduled_lr(step, max_steps_lr, c.quats_lr);
    cfg.optim.lr_scales      = boost * scheduled_lr(step, max_steps_lr, c.scales_lr, c.scales_lr_final);
    cfg.optim.lr_opacities   = boost_opacity * late * scheduled_lr(step, max_steps_lr, c.opacities_lr);
    cfg.optim.lr_features_dc = boost_color * late * scheduled_lr(step, max_steps_lr, c.features_dc_lr);
    cfg.optim.lr_features_sh = boost_color * late * scheduled_lr(step, max_steps_lr, c.features_sh_lr);
    cfg.optim.lr_features_sb = boost_color * late * scheduled_lr(step, max_steps_lr, c.features_sb_lr);
    cfg.optim.max_gauss_ratio             = c.max_gauss_ratio;
    cfg.optim.scale_regularization_weight = c.scale_regularization_weight;
    // Front-loaded shape penalty. (p+1)(1-t)^p has unit integral over the run,
    // so p moves when the pressure is spent, not how much of it.
    float reg_t = std::min((float)step / (float)std::max(c.num_iterations, 1), 1.0f);
    auto reg_decay = [reg_t](float p) {
        p = std::max(p, 0.0f);
        return (p + 1.0f) * std::pow(1.0f - reg_t, p);
    };
    cfg.optim.mcmc_opacity_reg_weight     =
        c.opacity_reg * reg_decay(c.opacity_reg_decay_power);
    cfg.optim.mcmc_scale_reg_weight       =
        c.scale_reg * reg_decay(c.scale_reg_decay_power) / alpha;
    cfg.optim.erank_reg_weight            = c.erank_reg *
        warmup_ramp(step, c.erank_reg_warmup, c.erank_reg_warmup_schedule);
    cfg.optim.erank_reg_weight_s3         = c.erank_reg_s3 *
        warmup_ramp(step, c.erank_reg_s3_warmup, c.erank_reg_s3_warmup_schedule);
    cfg.optim.quat_norm_reg_weight        = c.quat_norm_reg;
    cfg.optim.dc_reg_weight               = c.dc_reg;
    cfg.optim.sh_reg_weight               = c.sh_reg;
    cfg.optim.sb_reg_weight               = c.sb_reg;
    cfg.optim.max_screen_size             = c.max_screen_size;
    cfg.optim.max_screen_size_penalty     = c.max_screen_size_penalty;
    cfg.optim.use_scale_agnostic_mean     = c.use_scale_agnostic_mean;
    // quantization level -> bit depths
    cfg.optim.quantization_level = c.quantization_level;
    cfg.optim.keep_fp32_geometry_grad = c.pca_reg_neighbors > 0;
    cfg.optim.sh_optim_bits      = c.quantization_level == 0 ? 32 : 8;
    cfg.optim.sh_value_bits      = c.quantization_level == 0 ? 32 : 16;
    cfg.optim.non_sh_optim_bits  = c.quantization_level == 0 ? 32 : 16;
    cfg.optim.image_bits         = c.quantization_level == 0 ? 32 : 16;
    cfg.optim.use_per_splat_bias_correction = c.use_per_splat_bias_correction;
    cfg.optim.reg_rendered_only             = c.reg_rendered_only;
    cfg.optim.use_fused_proj_bwd_optim      = c.use_fused_proj_bwd_optim;
    cfg.optim.write_densify_world_grad_score =
        c.densify_score_blend_world_grad > 0.0f && densify_ongoing;
    cfg.optim.split_batch     = c.split_batch;
    cfg.optim.color_is_linear = st.splat_linear;
    cfg.optim.use_color_trust_region = st.splat_linear;
    cfg.optim.sh_relative_step = st.splat_linear && c.sh_relative_step;
    // Wide while colours still have stops to travel (a light seeded at white),
    // down to 1e-8 by the end (docs/notes/color-transfer.md).
    cfg.optim.eps_tr = 1e-4f * std::pow(1e-4f, (float)step / std::max(max_steps_lr, 1));

    // ---- densify -------------------------------------------------------
    cfg.densify.refine_start_iter             = c.refine_start_iter;
    cfg.densify.refine_stop_num_iter          = c.refine_stop_num_iter;
    cfg.densify.refine_stop_iter              = c.refine_stop_iter;
    cfg.densify.refine_every                  = c.refine_every;
    cfg.densify.growth_factor                 = c.growth_factor;
    cfg.densify.min_opacity                   = c.min_opacity;
    cfg.densify.dead_criterion = dead_criterion_enum(c.dead_criterion);
    cfg.densify.max_weight_half_life = std::max(1.0f, c.batch_reference);
    cfg.densify.min_weight                    = c.min_weight;
    cfg.densify.max_dead_fraction             = c.max_dead_fraction;
    cfg.densify.max_screen_size               = c.max_screen_size;
    cfg.densify.max_screen_size_clip_hardness = c.max_screen_size_clip_hardness;
    cfg.densify.clip_screen_size_at_refine    = c.max_screen_size_penalty > 0.0f;
    cfg.densify.max_world_size                = c.max_world_size * alpha;
    cfg.densify.noise_lr                      = c.noise_lr;
    cfg.densify.noise_lr_final                = c.noise_lr_final;
    cfg.densify.noise_gate_peak_weight        = c.noise_gate_peak_weight;
    cfg.densify.score_mode = c.densify_score_mode == "mean" ? 0
        : c.densify_score_mode == "max" ? 1
        : c.densify_score_mode == "median" ? 2 : 3;
    cfg.densify.score_blend_world_grad = c.densify_score_blend_world_grad;
    cfg.densify.score_power = c.densify_score_power;
    cfg.densify.score_clip_quantile = c.densify_score_clip_quantile;
    cfg.densify.final_score_power = c.densify_final_score_power;
    cfg.densify.preserve_export_score = c.export_refinement_score;
    cfg.densify.learned_score = c.densify_learned_score;
    cfg.loss.learned_score = c.densify_learned_score && cfg.loss.compute_loss_map;
    cfg.densify.oversize_split_fraction = c.densify_oversize_split_fraction;
    cfg.densify.oversize_score_blend = c.densify_oversize_score_blend;
    cfg.densify.las_split_opacity_k_init   = c.long_axis_split_opacity_k[0];
    cfg.densify.las_split_opacity_k_final  = c.long_axis_split_opacity_k[1];
    cfg.densify.las_split_opacity_k_warmup = (int)c.long_axis_split_opacity_k[2];
    cfg.densify.max_split_fraction = c.max_split_fraction;
    cfg.densify.min_split_opacity = c.densify_min_split_opacity;
    cfg.densify.split_weight_by_renders = c.split_weight_by_renders;
    cfg.densify.reset_split_parent = c.reset_split_parent;
    cfg.densify.min_relocate_fraction = c.min_relocate_fraction;
    cfg.densify.dead_after_steps = c.dead_after_epochs > 0.0f
        ? (int)std::min(65535.0, std::max(1.0, std::round(
              (double)c.dead_after_epochs * (double)st.steps_per_epoch)))
        : 0;
    cfg.densify.growth_caps = st.growth_caps;

    // ---- local-PCA regularizer ------------------------------------------
    if (c.pca_reg_neighbors > 0) {
        // Before the start step the engine only reserves, and now and then
        // times a pass for the ETA; after it, the pass of one step in ten.
        cfg.pca_reg.wait = step < c.pca_reg_start_iter;
        cfg.pca_reg.probe = cfg.pca_reg.wait && step % kPcaRegProbeEvery == 10;
        cfg.pca_reg.timed = !cfg.pca_reg.wait && step % 10 == 0;
        cfg.pca_reg.neighbors = c.pca_reg_neighbors;
        cfg.pca_reg.knn = pca_reg_knn_enum(c.pca_reg_knn);
        cfg.pca_reg.window = c.pca_reg_window;
        cfg.pca_reg.refresh_every = c.pca_reg_refresh_every > 0
            ? c.pca_reg_refresh_every : std::max(c.refine_every, 1);
        const float t = std::clamp(
            (float)(step - c.pca_reg_start_iter) /
                (float)std::max(max_steps_lr - c.pca_reg_start_iter, 1), 0.0f, 1.0f);
        const float w0 = c.pca_reg_weight;
        const float w1 = c.pca_reg_weight_final.value_or(w0);
        float w = w0 + (w1 - w0) * t;
        if (c.pca_reg_schedule == "exponential" && w0 > 0.0f && w1 > 0.0f)
            w = w0 * std::pow(w1 / w0, t);
        else if (c.pca_reg_schedule == "cosine")
            w = w0 + (w1 - w0) * 0.5f * (1.0f - std::cos(3.14159265f * t));
        cfg.pca_reg.w_pca    = w;
        cfg.pca_reg.tangent  = c.pca_reg_tangent_weight;
        cfg.pca_reg.w_normal = c.pca_reg_normal_weight;
        cfg.pca_reg.w_surfel = c.pca_reg_surfel_weight;
        cfg.pca_reg.w_erank = c.pca_reg_erank_weight;
        cfg.pca_reg.w_transparency = c.pca_reg_transparency_weight;
        if (c.pca_reg_covariance == "centers")
            cfg.pca_reg.covariance = PcaRegCovariance::Centers;
        else if (c.pca_reg_covariance == "opacity-centers")
            cfg.pca_reg.covariance = PcaRegCovariance::OpacityCenters;
        else if (c.pca_reg_covariance == "gaussian-mixture")
            cfg.pca_reg.covariance = PcaRegCovariance::GaussianMixture;
        else
            throw std::runtime_error("unknown pca_reg_covariance: " + c.pca_reg_covariance);
        cfg.pca_reg.scale_agnostic = c.pca_reg_scale_agnostic;
        cfg.pca_reg.rendered_means_only = c.use_scale_agnostic_mean;
    }

    // ---- bilagrid LRs + TV ---------------------------------------------
    if (st.bilagrid_rgb_init) {
        cfg.bilagrid.lr_rgb = c.use_adagrad_bilagrid_optim
            ? c.bilagrid_adagrad_lr
            : scheduled_lr(step, max_steps_lr, c.bilagrid_lr, c.bilagrid_lr_final,
                           c.bilagrid_lr_warmup);
        cfg.bilagrid.tv_weight_rgb = c.bilagrid_tv_loss_weight;
    }
    if (st.bilagrid_depth_init) {
        cfg.bilagrid.lr_depth = c.use_adagrad_bilagrid_optim
            ? c.bilagrid_adagrad_depth_lr
            : scheduled_lr(step, max_steps_lr, c.bilagrid_depth_lr,
                           c.bilagrid_depth_lr_final, c.bilagrid_depth_lr_warmup);
        cfg.bilagrid.tv_weight_depth = c.bilagrid_tv_loss_weight_geometry;
    }
    if (st.bilagrid_normal_init) {
        cfg.bilagrid.lr_normal = c.use_adagrad_bilagrid_optim
            ? c.bilagrid_adagrad_normal_lr
            : scheduled_lr(step, max_steps_lr, c.bilagrid_normal_lr,
                           c.bilagrid_normal_lr_final, c.bilagrid_normal_lr_warmup);
        cfg.bilagrid.tv_weight_normal = c.bilagrid_tv_loss_weight_geometry;
    }

    // ---- PPISP ---------------------------------------------------------
    if (st.ppisp_init) {
        cfg.ppisp.lr = c.use_adagrad_ppisp_optim
            ? c.ppisp_adagrad_lr
            : scheduled_lr(step, max_steps_lr, c.ppisp_lr, c.ppisp_lr_final,
                           c.ppisp_lr_warmup);
        // PPISPRegLossIndex order
        cfg.ppisp.reg_weights = {
            c.ppisp_reg_exposure_mean, c.ppisp_reg_vig_center,
            c.ppisp_reg_vig_non_pos,   c.ppisp_reg_vig_channel_var,
            c.ppisp_reg_color_mean,    c.ppisp_reg_crf_channel_var,
        };
    }
    // Outside the guard: it is an ordering flag, not a rate, so it reflects
    // the config whether or not PPISP is live.
    cfg.ppisp.run_before_bilagrid = c.apply_ppisp_before_bilagrid;
    cfg.ppisp.run_before_color_space = c.apply_ppisp_before_color_space;

    // ---- background ----------------------------------------------------
    if (train_background_suppression(c) != "none") {
        float rw = std::min((float)step / std::max(c.background_noise_warmup, 1), 1.0f);
        cfg.background.randomize_weight =
            1.0f - (1.0f - c.background_noise_pre_warmup) * (1.0f - rw);
        cfg.background.match_luminance = c.background_match_luminance;
    }
    if (c.background_mode == "skybox") {
        cfg.background.lr_dc = scheduled_lr(step, max_steps_lr, c.background_dc_lr);
        cfg.background.lr_sh = scheduled_lr(step, max_steps_lr, c.background_sh_lr);
        cfg.background.lr_sv_color = c.background_sv_color_lr;
        cfg.background.lr_sv_site = c.background_sv_site_lr;
        cfg.background.lr_sv_sharpness = c.background_sv_sharpness_lr;
    }
    cfg.background.seed = (uint32_t)(step & 0x7FFFFFFF);

    return cfg;
}


// ===========================================================================
// config.json dump
// ===========================================================================

// p_train = relative_scale * (p_dataset - center): the parser's shift and the
// trainer's own rescale, which is every way the splats' frame differs from
// the dataset's. A dataset fitted to GPS adds where its own frame sits on Earth.
void save_scene_transform_json(const ParsedDataset& ds, const TrainConfig& c,
                               const fs::path& out_dir) {
    SceneTransform T;
    T.scale = (double)c.relative_scale.value_or(1.0f);
    for (int i = 0; i < 3; i++) T.t[i] = -T.scale * ds.center[i];
    const std::string text =
        scene_transform_json(T, ds.center_mode, ds.center.data(), ds.gauge_geo);
    const fs::path path = out_dir / "scene_transform.json";
    FILE* f = std::fopen(path.string().c_str(), "w");
    if (!f) throw std::runtime_error("cannot write " + path.string());
    std::fputs(text.c_str(), f);
    std::fclose(f);
}

// Flat, one key per flag: a key that followed the field table's heading
// moved whenever a flag was reshuffled, and readers fell back to the default.
// Macro flags are written beside what they resolved to; config/TrainConfigJson.h.
void save_config_json(const TrainConfig& c, const fs::path& out_dir,
                      const std::string& preset) {
    std::string text = "{\n    \"preset\": " + json_quote(preset);
    for (const auto& [key, value] : train_config_json_pairs(c))
        text += ",\n    " + json_quote(key) + ": " + value;
    text += "\n}\n";
    if (!write_file_atomic(out_dir / "config.json", text.data(), text.size()))
        throw std::runtime_error("cannot write config.json");
}


// ===========================================================================
// TrainerSession
// ===========================================================================

static std::string utc_iso8601(std::chrono::system_clock::time_point t) {
    const std::time_t tt = std::chrono::system_clock::to_time_t(t);
    std::tm tm{};
#ifdef _WIN32
    gmtime_s(&tm, &tt);
#else
    gmtime_r(&tt, &tm);
#endif
    char buf[32];
    std::strftime(buf, sizeof buf, "%Y-%m-%dT%H:%M:%SZ", &tm);
    return buf;
}

// Never throws: it runs inside the handlers that rethrow a run's own error.
void TrainerSession::write_run_record(const char* status, const std::string& error) try {
    if (_run_started == std::chrono::system_clock::time_point{}) return;
    const bool running = !std::strcmp(status, "running");
    auto str_or_null = [](const std::string& v) { return json_field::emit(v); };
    JsonWriter w;
    w.object();
    w.field("status", status);
    w.field_raw("error", str_or_null(error));
    w.field("started", utc_iso8601(_run_started));
    w.field_raw("ended", running ? std::string("null")
                                 : json_quote(utc_iso8601(std::chrono::system_clock::now())));
    w.field("training_time_s", elapsed_seconds());
    w.field("start_step", start_step);
    w.field("final_step", std::max(cur_step.load(), start_step));
    w.field("num_iterations", cfg.num_iterations);
    w.field("final_checkpoint", _final_saved);
    w.field("num_splats", (long long)_live_splats.load());
    w.field("device", _device_name);
#ifdef SS_BACKEND_VULKAN
    w.field("backend", "vulkan");
#else
    w.field("backend", "cuda");
#endif
    w.field_raw("spirula_version", str_or_null(app_version));
    w.field("preset", preset);
    w.field("data", fs::absolute(cfg.data).string());
    {
        std::error_code ec;
        fs::path dir = fs::absolute(cfg.data, ec);
        if (!fs::is_directory(dir, ec)) dir = dir.parent_path();
        if (view_grid && fs::is_regular_file(dir / dsparse::kInitGridFile, ec))
            w.field("init_bubble_grid", (dir / dsparse::kInitGridFile).string());
    }
    w.field_raw("resume", str_or_null(cfg.resume));
    w.field_raw("log", str_or_null(run_log));
    if (!_earlier_runs.empty()) {
        w.key("earlier_runs").array();
        for (const JsonValue& r : _earlier_runs) json_write(w, r);
        w.end();
    }
    if (has_val_metrics.load() || early_stopped.load()) {
        w.field("early_stopped", early_stopped.load());
        if (has_val_metrics.load()) {
            const float bpsnr = best_val_psnr.load();
            const float bssim = best_val_ssim.load();
            const float lpsnr = last_val_psnr.load();
            const float lssim = last_val_ssim.load();
            w.field("best_validation_step", best_val_step.load());
            if (std::isfinite(bpsnr)) w.field("best_validation_psnr", (double)bpsnr);
            if (std::isfinite(bssim)) w.field("best_validation_ssim", (double)bssim);
            if (std::isfinite(lpsnr)) w.field("last_validation_psnr", (double)lpsnr);
            if (std::isfinite(lssim)) w.field("last_validation_ssim", (double)lssim);
        }
    }
    w.end();
    const std::string text = w.str();
    write_file_atomic(out_dir / "run.json", text.data(), text.size());
} catch (const std::exception&) {
}

void TrainerSession::log(const std::string& msg) {
    if (log_fn) { log_fn(msg); return; }
    std::printf("%s\n", msg.c_str());
    std::fflush(stdout);
}

static std::string choice_error(const std::string& value, const char* key,
                                const char* choices) {
    if (train_choice_valid(value, choices)) return {};
    std::string flag = key;
    for (char& ch : flag) if (ch == '_') ch = '-';
    return lfmt(lmsg::err_bad_flag_value, {"--" + flag, value});
}

template <typename T>
static std::string choice_error(const T&, const char*, const char*) { return {}; }

std::string train_config_error(const TrainConfig& c) {
#define SS_CHECK_CHOICE(type, member, default_, section, tier, choices)      \
    if (std::string error = choice_error(c.member, #member, choices);          \
        !error.empty()) return error;
    SS_CONFIG_FIELDS(SS_CHECK_CHOICE)
#undef SS_CHECK_CHOICE
    if (!(c.pgsr_smooth_weight >= 0 && c.pgsr_geo_weight >= 0 && c.pgsr_ncc_weight >= 0 &&
          std::isfinite(c.pgsr_smooth_weight + c.pgsr_geo_weight + c.pgsr_ncc_weight) &&
          c.pgsr_neighbors > 0 && c.pgsr_neighbors <= 64 && c.pgsr_warmup >= 0 &&
          c.pgsr_reprojection_threshold > 0 && std::isfinite(c.pgsr_reprojection_threshold)))
        return lmsg::pgsr_invalid.get();
    if (c.pgsr_enabled() && ((c.primitive != "3dgut" && c.primitive != "2dgs") || c.train_batch_size > 1))
        return lmsg::pgsr_requirements.get();
    if (c.max_resolution < 0 || c.max_resolution > 32768)
        return lfmt(lmsg::err_bad_flag_value,
                    {"--max-resolution", std::to_string(c.max_resolution)});
    if (c.background_export_height < 1 || c.background_export_height > 8192)
        return lfmt(lmsg::err_bad_flag_value,
                    {"--background-export-height", std::to_string(c.background_export_height)});
    if (c.background_sv_cells < 1 || c.background_sv_cells > kSvMaxCells)
        return lfmt(lmsg::err_bad_flag_value,
                    {"--background-sv-cells", std::to_string(c.background_sv_cells)});
    if (c.quantization_level != 0 && c.quantization_level != 1)
        return lmsg::bad_quantization_level.get();
    if (c.sb_lobes < 0 || c.sb_lobes > ColorBasis::kMaxSbLobes)
        return lfmt(lmsg::bad_sb_lobes, {ColorBasis::kMaxSbLobes});
    if (!std::isfinite(c.validation_fraction) || c.validation_fraction < 0.0f ||
        c.validation_fraction >= 1.0f) {
        char buf[32];
        std::snprintf(buf, sizeof buf, "%g", (double)c.validation_fraction);
        return lfmt(lmsg::err_bad_flag_value, {"--validation-fraction", buf});
    }
    if (c.validation_every < 0)
        return lfmt(lmsg::err_bad_flag_value,
                    {"--validation-every", std::to_string(c.validation_every)});
    if (c.early_stop_patience < 0)
        return lfmt(lmsg::err_bad_flag_value,
                    {"--early-stop-patience", std::to_string(c.early_stop_patience)});
    for (const auto& [flag, v] : {std::pair<const char*, float>{"--early-stop-min-delta",
                                                                 c.early_stop_min_delta},
                                  {"--early-stop-min-delta-ssim", c.early_stop_min_delta_ssim}})
        if (!std::isfinite(v) || v < 0.0f) {
            char buf[32];
            std::snprintf(buf, sizeof buf, "%g", (double)v);
            return lfmt(lmsg::err_bad_flag_value, {flag, buf});
        }
    for (const auto& [flag, v, ok] : {
             std::tuple<const char*, float, bool>{"--late-lr-scale", c.late_lr_scale, c.late_lr_scale > 0.0f},
             {"--late-lr-start", c.late_lr_start, c.late_lr_start >= 0.0f && c.late_lr_start <= 1.0f}})
        if (!std::isfinite(v) || !ok) {
            char buf[32];
            std::snprintf(buf, sizeof buf, "%g", (double)v);
            return lfmt(lmsg::err_bad_flag_value, {flag, buf});
        }
    if (c.densify_learned_score &&
        (c.densify_loss_map_mode == "none" ||
         c.densify_score_blend_world_grad != 0.0f || !(c.densify_score_power > 0.0f) ||
         !(c.densify_loss_map_power > 0.0f)))
        return lmsg::learned_score_needs.get();
    return {};
}

void TrainerSession::apply_partition_config(ParsedDataset& d) {
    if (cfg.partition.empty()) return;
    const ScenePartition p = read_partition(cfg.partition);
    if (cfg.partition_part < 0 || cfg.partition_part >= p.num_parts)
        throw std::runtime_error(lfmt(lmsg::err_partition_part, {p.num_parts}));
    if (&d == &ds && (int64_t)p.point_label.size() == d.points.num()) {
        roi_cloud = d.points.xyz;
        roi_cloud_inside.resize(p.point_label.size());
        for (size_t i = 0; i < p.point_label.size(); i++)
            roi_cloud_inside[i] = p.point_label[i] == cfg.partition_part;
    }
    PartitionApplied a;
    apply_partition(d, p, cfg.partition_part, a);
    log(lfmt(lmsg::partition_applied,
             {cfg.partition_part, (long long)a.frames_after, (long long)a.core,
              (long long)a.ring, (long long)a.points_after}));
    if (a.missing > 0) log(lfmt(lmsg::partition_missing_frames, {(long long)a.missing}));
    if (&d == &ds && p.field) roi = std::make_shared<LabelRegion>(p.field, cfg.partition_part);
    // The parts cover the region the partition split; unset, the run trains in that one.
    if (&d == &ds && cfg.roi_region.empty()) cfg.roi_region = p.options.roi_region;
}

void TrainerSession::load_region() {
    const RoiChoice choice = resolve_roi_setting(cfg.roi_region, cfg.data);
    const std::shared_ptr<const Region> user = read_roi_choice(choice);
    if (!user) {
        // Spelled out, so a resume after a region is drawn does not pick it up.
        if (cfg.roi_region.empty()) cfg.roi_region = "off";
        return;
    }
    log(lfmt(choice.automatic ? lmsg::roi_file_auto : lmsg::roi_file, {choice.path}));
    if (choice.automatic) cfg.roi_region = roi_setting_of(choice, cfg.data);
    // A partitioned run keeps to its part of the region.
    if (roi) {
        auto both = std::make_shared<CsgRegion>();
        both->op = CsgOp::Intersection;
        both->children = {roi, user};
        roi = both;
        for (size_t i = 0; i < roi_cloud_inside.size(); i++) {
            const double* q = &roi_cloud[i * 3];
            if (roi_cloud_inside[i] && !user->inside(q[0] + ds.center[0], q[1] + ds.center[1],
                                                     q[2] + ds.center[2]))
                roi_cloud_inside[i] = 0;
        }
    } else {
        roi = user;
    }
}

RegionCameras TrainerSession::build_region_cameras() const {
    std::vector<int32_t> idx((size_t)ds.num_cameras, 0);
    std::vector<float> centers((size_t)ds.num_cameras * 3);
    for (int64_t i = 0; i < ds.num_cameras; i++)
        for (int r = 0; r < 3; r++) centers[(size_t)i * 3 + r] = ds.c2w[(size_t)i * 12 + r * 4 + 3];
    RegionCameras cameras;
    cameras.field = LabelField::build(centers.data(), idx.data(), nullptr, ds.num_cameras, 4);
    cameras.train_from_dataset.scale = cfg.relative_scale.value_or(1.0f);
    for (int k = 0; k < 3; k++)
        cameras.train_from_dataset.t[k] = -cameras.train_from_dataset.scale * ds.center[k];
    return cameras;
}

void TrainerSession::setup_region() {
    roi_cameras.reset();
    if (!roi) {
        engine_set_region({}, {}, {}, {}, {}, {}, 1.0f);
        return;
    }
    // The region is in the dataset's frame, the splats in the training frame.
    const double rs = cfg.relative_scale.value_or(1.0f);
    const double shift[3] = {-rs * ds.center[0], -rs * ds.center[1], -rs * ds.center[2]};
    RegionProgram prog;
    std::string err;
    if (!compile_region(*roi, prog, err, rs, shift)) throw std::runtime_error(err);
    roi_cameras = std::make_shared<RegionCameras>(build_region_cameras());
    const LabelField& cams = roi_cameras->field;
    static const std::vector<float> none;
    auto tv = [](const std::vector<float>& v) -> BufferView<2> {
        if (v.empty()) return {};
        return BufferView<2>(v.data(), 4, {(int64_t)v.size() / 4, 4});
    };
    const std::vector<float> pattern = region_sample_pattern(cfg.roi_splat_samples);
    engine_set_region(tv(prog.nodes), tv(prog.field ? prog.field->nodes : none),
                      tv(prog.field ? prog.field->seeds : none), tv(cams.nodes), tv(cams.seeds),
                      tv(pattern), cfg.roi_outside_weight, cfg.roi_outside_opacity_decay);
    log(lfmt(lmsg::region_applied, {prog.num_nodes(), cfg.roi_outside_weight}));
}

void TrainerSession::check_config() {
    if (std::string what = train_config_error(cfg); !what.empty())
        throw std::runtime_error(what);
    if (const std::string word = spirula::unknown_run_wildcard(cfg); !word.empty()) {
#ifdef _WIN32
        throw std::runtime_error(lfmt(lmsg::run_name_not_wildcard_windows, {word}));
#else
        log(lfmt(lmsg::run_name_not_wildcard, {word}));
#endif
    }
    if (!cfg.init_ply.empty() && !cfg.resume.empty())
        log(lmsg::warn_init_ply_ignored.get());
    else if (!cfg.init_ply.empty())
        find_splat_ply(cfg.init_ply);  // before the dataset is parsed, not after
    // Before the dataset: the largest size checks the most stages an unset setting can take.
    if (const progressive::Setpoints steps = resolution_setpoints(cfg, INT_MAX);
        !steps.empty() && cfg.progressive_splat_budget)
        progressive::resolve_budget(steps, cfg.progressive_splat_budget_schedule, 1, cfg.cap_max);
    const bool orient_ok = (cfg.orientation_method == "up" ||
                            cfg.orientation_method == "pca" ||
                            cfg.orientation_method == "vertical" ||
                            cfg.orientation_method == "none" ||
                            cfg.orientation_method == "gsplat");
    const bool center_ok = (cfg.center_method == "poses" ||
                            cfg.center_method == "focus" ||
                            cfg.center_method == "none" ||
                            cfg.center_method == "gsplat");
    if (!orient_ok || !center_ok)
        log(lfmt(lmsg::warn_pose_normalization_approx,
                 {cfg.orientation_method, cfg.center_method}));
}

// A cut-out image's alpha is its mask when masks are on, and against a constant
// background its colour is that background where transparent -- which is what
// eval scores a render against, and what a soft edge renders as.
void TrainerSession::set_alpha_config(DataManagerConfig& dm,
                                      const std::vector<uint8_t>& alpha) const {
    if (train_mask_enabled(cfg)) dm.alpha_masks = alpha;
    if (cfg.background_mode == "black" || cfg.background_mode == "color") {
        dm.composite_alpha = alpha;
        for (int c = 0; c < 3; c++)
            dm.composite_color[c] =
                cfg.background_mode == "color" ? cfg.background_color[c] : 0.0f;
    }
}

static BackgroundSuppression background_suppression_from_name(const std::string& name) {
    if (name == "noise") return BackgroundSuppression::Noise;
    if (name == "pseudorandom") return BackgroundSuppression::Pseudorandom;
    if (name == "random") return BackgroundSuppression::Random;
    return BackgroundSuppression::None;
}

void TrainerSession::set_mask_classes(DataManagerConfig& dm) const {
    dm.segment_and_ignore_masks = train_mask_is_segment_and_ignore(cfg);
    dm.segment_masks = train_mask_applies_alpha_loss(cfg);
    dm.segment_rgb = train_mask_preserves_background(cfg);
}

bool TrainerSession::apply_region_masks(ParsedDataset& d, bool own_masks,
                                        const fs::path& dir) {
    if (!roi || !cfg.roi_mask_pixels) return false;
    // The partition's own labels over its whole cloud when there is one;
    // otherwise the region asked about the part's seed points.
    const double rs = cfg.relative_scale.value_or(1.0f);
    std::vector<double> xyz = roi_cloud.empty() ? ds.points.xyz : roi_cloud;
    std::vector<uint8_t> inside = roi_cloud_inside;
    if (roi_cloud.empty()) {
        std::vector<double> world(xyz.size());
        for (size_t k = 0; k < world.size(); k++) world[k] = xyz[k] / rs + ds.center[k % 3];
        inside.resize(xyz.size() / 3);
        roi->contains_many(world.data(), (int64_t)inside.size(), inside.data());
    } else {
        for (double& v : xyz) v *= rs;
    }
    if (!own_masks) d.mask_filenames.clear();
    RegionMaskStats stats;
    Sim3 to_region;
    to_region.s = 1.0 / rs;
    for (int r = 0; r < 3; r++) to_region.t[r] = ds.center[(size_t)r];
    bool reused = false;
    // Rays past the region are mostly sky, the only pixels a skybox learns from.
    const Region* cut = cfg.background_mode == "skybox" ? nullptr : roi.get();
    d.mask_filenames = cached_region_masks(d, xyz.data(), (int64_t)inside.size(), inside.data(),
                                           dir.string(), cfg.flip_mask, train_mask_is_segment_and_ignore(cfg), roi_mask_cache,
                                           &stats, cut, to_region, &reused);
    char pct[16];
    std::snprintf(pct, sizeof pct, "%.0f", 100.0 * stats.masked_share);
    log(lfmt(reused ? lmsg::region_masks_reused : lmsg::region_masks, {(long long)d.num_cameras, pct}));
    if (stats.empty_frames > 0)
        log(lfmt(lmsg::warn_region_masks_empty, {(long long)stats.empty_frames, (long long)d.num_cameras}));
    return true;
}

// Fully masked training images named one by one; past this, only counted.
static constexpr int64_t kNamedEmptyMasks = 3;

void TrainerSession::report_empty_masks(const std::vector<int32_t>& found) {
    if (_region_masks) return;
    for (int32_t i : found) {
        ++_empty_masks;
        if (_empty_masks <= kNamedEmptyMasks)
            log(lfmt(lmsg::warn_mask_empty, {ds.image_filenames[(size_t)i]}));
        else if (_empty_masks == kNamedEmptyMasks + 1)
            log(lmsg::warn_masks_empty_more.get());
    }
}

DataManagerConfig TrainerSession::scoring_dm_config(bool masks,
                                                    const std::vector<uint8_t>& alpha,
                                                    const std::vector<uint8_t>& turns) const {
    DataManagerConfig dm;
    dm.cache_mode = (cfg.cache_images == "disk") ? CacheMode::DISK : CacheMode::CPU;
    dm.fetch_only = true;
    dm.load_masks = masks;
    set_mask_classes(dm);
    set_alpha_config(dm, alpha);
    dm.load_depths = false;
    dm.load_normals = false;
    dm.train_batch_size = 1;
    dm.flip_mask = cfg.flip_mask;
    dm.mask_boundary_offset = cfg.mask_boundary_offset;
    dm.exif_quarter_turns = turns;
    set_downscale_cache(dm);
    return dm;
}

void TrainerSession::setup_val_views() {
    _val_views = ds.val_indices;
    if (cfg.eval_on_faces || !post.any_warp) return;
    std::vector<uint8_t> keep((size_t)ds.num_cameras, 0);
    bool split = false;
    for (int32_t i : ds.val_indices) {
        keep[(size_t)i] = 1;
        split |= post.K_per_camera[(size_t)i] > 1;
    }
    if (!split) return;
    ParsedDataset v;
    keep_frames(ds, keep, v);
    std::vector<uint8_t> alpha;
    for (size_t i = 0; i < alpha_images.size(); i++)
        if (keep[i]) alpha.push_back(alpha_images[i]);
    const PostSplitCameras vp = bake_post_split(v, false, false, WarpFaceFit::Uniform, false);
    engine_set_val_data_manager(std::make_unique<DataManager>(
        scoring_dm_config(has_mask, alpha, v.exif_quarter_turns), v.camera_models,
        v.camera_distortions, v.image_filenames,
        has_mask ? v.mask_filenames : std::vector<std::string>{}, std::vector<std::string>{},
        std::vector<std::string>{}, v.widths, v.heights, std::vector<int32_t>{},
        std::vector<int32_t>{}, vp.viewmats, vp.intrins, vp.dist_coeffs, std::vector<int32_t>{},
        std::vector<int32_t>{}, std::vector<float>{}, vp.input_intrins, vp.input_dist_coeffs,
        vp.redistort_models, vp.redistort_params, std::vector<int32_t>{}, v.val_indices));
    _val_views = v.val_indices;
}

void TrainerSession::set_downscale_cache(DataManagerConfig& dm) const {
    dm.cache_downscaled_images = cfg.cache_downscaled_images;
    dm.image_dir = (fs::path(cfg.data) / cfg.image_dir).lexically_normal().string();
    const float d = cfg.train_resolution_divisor;
    if (!cfg.cache_downscaled_images || !(d >= 2.0f) || d != std::floor(d)) return;
    dm.downscale_cache_divisor = (int)d;
    dm.downscale_rounding_mode = cfg.downscale_rounding_mode;
}

// After relative_scale, so the cloud is sized by the cameras it will train
// with. Into ds.points itself: the GUI's preview draws the seed that is used.
void TrainerSession::seed_at_random() {
    random_seeded = false;
    const std::string& mode = cfg.random_init;
    if (mode != "never" && mode != "auto" && mode != "always")
        throw std::runtime_error("unknown random_init '" + mode + "'");
    const int64_t had = ds.points.num();
    if (had == 0 && mode == "never")
        throw std::runtime_error(lmsg::random_init_never.get());
    if (mode == "never" || (mode == "auto" && had > 0)) return;

    RandomPointsConfig rc;
    rc.count = std::max<int64_t>(
        1, (int64_t)std::llround((double)cfg.random_init_fraction * cfg.cap_max));
    rc.distribution = cfg.random_init_distribution;
    rc.center = cfg.random_init_center;
    rc.spread = cfg.random_init_spread;
    rc.std_scale = cfg.random_init_std;
    RandomPointsFit fit;
    ds.points = random_seed_points(ds.c2w.data(), ds.num_cameras, rc, &fit);
    random_seeded = true;
    if (had > 0) log(lfmt(lmsg::random_init_replaced, {(long long)had}));
    char sigma[96];
    std::snprintf(sigma, sizeof sigma, "%.4g, %.4g, %.4g",
                  fit.sigma[0], fit.sigma[1], fit.sigma[2]);
    log(lfmt(lmsg::random_init_drawn,
             {(long long)rc.count, rc.distribution, rc.center, sigma, mode}));
}

// In the dataset's frame, from the parsed cameras and points, before any
// rescale. A read-only dataset just goes without, and a partition's part,
// holding only some of it, leaves it to a whole run.
void TrainerSession::build_bubble_grid() {
    if (!cfg.view_volume || preview_only || !cfg.partition.empty()) return;
    std::error_code ec;
    fs::path dir = fs::path(cfg.data);
    if (!fs::is_directory(dir, ec)) dir = dir.parent_path();
    const fs::path path = dir / dsparse::kInitGridFile;
    auto g = std::make_shared<dsparse::GridBubble>(dsparse::read_grid_bubble(path));
    const bool old = g->ground && *g->ground;   // cut at the ground, as the fit does now
    if (old || (!fs::is_regular_file(path, ec) && ds.points.num() > 0)) {
        const double up[3] = {scene_up[0], scene_up[1], scene_up[2]};
        dsparse::write_grid_bubble(path, dsparse::build_grid_bubble(dsparse::bubble_cameras(ds), up));
        *g = dsparse::read_grid_bubble(path);
    }
    if (!g->empty()) view_grid = std::move(g);
}

void TrainerSession::refine_bubble_grid() try {
    if (!view_grid || out_dir.empty() || engine_get_cur_num_splats() <= 0) return;
    // A run stopped early on has no surfaces to fit to yet.
    if (!early_stopped.load() && std::max(cur_step.load(), start_step) < cfg.num_iterations / 2) return;
    dsparse::write_grid_bubble(out_dir / dsparse::kFittedGridFile, fit_bubble_grid());
} catch (const std::exception& e) {
    log(std::string(dsparse::kFittedGridFile) + ": " + e.what());
}

dsparse::GridBubble TrainerSession::fit_bubble_grid(double* agreement) {
    // The dataset's frame, `s` undoing --relative-scale.
    const double s = (double)cfg.relative_scale.value_or(1.0f);
    auto cams = dsparse::bubble_cameras(ds);
    for (auto& c : cams)
        for (size_t a = 0; a < 3; a++) c.c[a] = (c.c[a] - ds.center[a]) / s + ds.center[a];

    std::vector<dsparse::BubbleDepth> depths(cams.size()), fronts;
    std::vector<dsparse::BubbleSplat> splats;
    {
        std::lock_guard<std::mutex> lk(engine_mutex);
        const int64_t nmax = engine_get_max_num_splats();
        std::vector<float> trained((size_t)nmax), front((size_t)nmax), stop((size_t)nmax);
        std::vector<float> means((size_t)nmax * 3), scales((size_t)nmax * 3);
        engine_copy_splats_to_host(BufferView<2>(means.data(), 4, {nmax, 3}), {},
                                   BufferView<2>(scales.data(), 4, {nmax, 3}),
                                   BufferView<2>(trained.data(), 4, {nmax, 1}), {}, {});
        // The median depth is then the front of the first steep rise in opacity:
        // splats under 0.25 dropped, the rest strengthened to 1 - (1 - o)^3.
        for (size_t i = 0; i < front.size(); i++) {
            const double o = 1.0 / (1.0 + std::exp(-(double)trained[i]));
            const double f = o < 0.25 ? 0.0 : std::min(1.0 - std::pow(1.0 - o, 3.0), 0.9999);
            front[i] = f > 0 ? (float)std::log(f / (1.0 - f)) : -30.0f;
            // Thinned so that the median depth is where 85% of the light has stopped.
            const double thin = std::log(0.5) / std::log(1.0 - 0.85);
            const double b = 1.0 - std::pow(1.0 - std::min(o, 0.9999), thin);
            stop[i] = (float)std::log(std::max(b, 1e-9) / (1.0 - b));
        }
        splats.resize((size_t)engine_get_cur_num_splats());
        for (size_t i = 0; i < splats.size(); i++) {
            double r[3];
            for (size_t a = 0; a < 3; a++) {
                splats[i].x[a] = means[3 * i + a] / s + ds.center[a];
                r[a] = std::exp((double)scales[3 * i + a]) / s;
            }
            std::sort(r, r + 3);
            splats[i].opacity = 1.0 / (1.0 + std::exp(-(double)trained[i]));
            splats[i].area = 2 * 3.14159265358979323846 * r[1] * r[2] * splats[i].opacity;
            splats[i].size = r[2];
        }
        struct Restore {
            const std::vector<float>& t;
            ~Restore() { engine_set_opacities_from_host(BufferView<1>(t.data(), 4, {(int64_t)t.size()})); }
        } restore{trained};
        std::vector<float> med, Ts;
        auto render = [&](const std::vector<float>& opacities) {
            std::vector<dsparse::BubbleDepth> out(cams.size());
            engine_set_opacities_from_host(BufferView<1>(opacities.data(), 4, {nmax}));
            for (size_t i = 0; i < cams.size(); i++) {
                const dsparse::BubbleCamera& c = cams[i];
                const double k = 128.0 / std::max({c.width, c.height, 1});
                const int W = std::max(1, (int)std::lround(c.width * k));
                const int H = std::max(1, (int)std::lround(c.height * k));
                float vm[16] = {}, dist[8] = {};
                for (size_t r = 0; r < 3; r++) {
                    double t = 0;
                    for (size_t a = 0; a < 3; a++) {
                        vm[r * 4 + a] = (float)c.r[r * 3 + a];
                        t -= c.r[r * 3 + a] * s * (c.c[a] - ds.center[a]);
                    }
                    vm[r * 4 + 3] = (float)t;
                }
                vm[15] = 1;
                const float intr[4] = {(float)(c.fx * W / c.width), (float)(c.fy * H / c.height),
                                       (float)(c.cx * W / c.width), (float)(c.cy * H / c.height)};
                set_camera_params(W, H, camera_model_to_string((CameraModelType)c.model), "NONE",
                                  BufferView<3>(vm, 4, {1, 4, 4}), BufferView<2>(intr, 4, {1, 4}),
                                  BufferView<2>(dist, 4, {1, 8}));
                forward_3dgs(cfg.primitive, cfg.sh_degree, cfg.packed, true, 0);
                med.assign((size_t)W * H, 0.0f), Ts.assign((size_t)W * H, 1.0f);
                engine_copy_render_to_host({}, {}, BufferView<4>(Ts.data(), 4, {1, H, W, 1}), {},
                                           BufferView<4>(med.data(), 4, {1, H, W, 1}));
                dsparse::BubbleDepth& d = out[i];
                d.w = W, d.h = H, d.range.resize((size_t)W * H);
                for (size_t p = 0; p < d.range.size(); p++)
                    d.range[p] = Ts[p] <= 0.5f && med[p] > 0 ? (float)(med[p] / s) : INFINITY;
            }
            return out;
        };
        fronts = render(front);
        depths = render(stop);
    }
    // A sightline that stops soon after its first surface ends at that surface.
    for (size_t i = 0; i < depths.size(); i++)
        for (size_t p = 0; p < depths[i].range.size(); p++) {
            const float a = fronts[i].range[p];
            float& b = depths[i].range[p];
            if (!std::isfinite(a)) b = INFINITY;
            else if (b <= a + (float)std::max(4 * view_grid->cell, 0.05 * a)) b = a;
        }
    std::vector<double> pts = dsparse::bubble_points(ds);
    for (size_t i = 0; i < pts.size(); i++) pts[i] = (pts[i] - ds.center[i % 3]) / s + ds.center[i % 3];
    if (agreement) {
        std::vector<dsparse::BubbleDepth> seen(cams.size());
        spirula::parallel_for((int64_t)cams.size(), [&](int64_t lo, int64_t hi) {
            for (int64_t i = lo; i < hi; i++) seen[(size_t)i] = dsparse::points_depth(cams[(size_t)i], pts);
        }, spirula::hardware_threads(), 1);
        *agreement = dsparse::depth_agreement(fronts, seen);
    }
    dsparse::GridRefineParams p;
    p.ground = !cfg.no_ground_plane;
    return dsparse::refine_grid_bubble(*view_grid, cams, depths, pts, splats, p);
}

void TrainerSession::load_dataset() {
    cfg_as_set = cfg;
    train_scale_schedule(cfg);
    // Written back into cfg, so config.json names the cloud this run used.
    if (cfg.seed_pointcloud.empty() && cfg.resume.empty() && cfg.random_init != "always" &&
        (cfg.init_ply.empty() || cfg.init_ply_add_points)) {
        cfg.seed_pointcloud = spirula::dense::automatic_seed(cfg.data);
        if (!cfg.seed_pointcloud.empty())
            log(lfmt(lmsg::dense_seed_automatic, {cfg.seed_pointcloud}));
    }
    cfg.seed_pointcloud = spirula::dense::resolve_seed_path(cfg.data, cfg.seed_pointcloud);
    DatasetParserConfig pcfg;
    pcfg.recon_dir            = cfg.colmap_recon_dir;
    pcfg.seed_pointcloud      = parser_seed(cfg.seed_pointcloud);
    pcfg.image_dir            = cfg.image_dir;
    pcfg.mask_dir             = cfg.mask_dir;
    pcfg.depth_dir            = cfg.depth_dir;
    pcfg.normal_dir           = cfg.normal_dir;
    pcfg.validation_fraction  = cfg.validation_fraction;
    pcfg.eval_mode            = cfg.eval_mode;
    pcfg.eval_interval        = cfg.eval_interval;
    pcfg.train_split_fraction = cfg.train_split_fraction;
    pcfg.outlier_threshold    = cfg.outlier_threshold;
    pcfg.center_mode          = cfg.scene_center;
    pcfg.center_auto_threshold = cfg.scene_center_threshold;
    pcfg.exif_orientation     = cfg.exif_orientation;
    pcfg.orientation_method   = cfg.orientation_method;
    pcfg.center_method        = cfg.center_method;
    pcfg.auto_scale_poses     = cfg.auto_scale_poses;
    pcfg.probe_image_size        = probe_image_size;
    pcfg.train_resolution_divisor = cfg.train_resolution_divisor;
    pcfg.max_resolution = cfg.max_resolution;
    pcfg.downscale_rounding_mode = cfg.downscale_rounding_mode;
    pcfg.metashape_xml           = cfg.metashape_xml;
    pcfg.metashape_ply           = cfg.metashape_ply;
    pcfg.metashape_psx           = cfg.metashape_psx;
    ds = parse_dataset(cfg.data, pcfg, cfg.data_format);
    roi.reset();
    apply_partition_config(ds);
    load_region();
    // `gsplat` needs seed points; without them `up` / `poses` were used.
    if (ds.pose_normalization_fell_back)
        log(lfmt(lmsg::warn_pose_normalization_approx,
                 {cfg.orientation_method, cfg.center_method}));
    if (ds.center_mode != "none") {
        char xyz[96];
        std::snprintf(xyz, sizeof xyz, "%.12g, %.12g, %.12g",
                      ds.center[0], ds.center[1], ds.center[2]);
        const std::string how =
            cfg.scene_center == "auto" ? "auto: " + ds.center_mode : ds.center_mode;
        log(lfmt(lmsg::scene_centered, {how, xyz}));
    }

    // An EXR's header or a TIFF's ICC profile: nothing downstream can recover
    // it, since DataManager hands the engine the raw samples. The halves are
    // adopted independently, so declaring one keeps the other.
    imagefile::DeclaredColor declared;
    if (!ds.image_filenames.empty() &&
        imagefile::declared_color_space(ds.image_filenames.front(), declared)) {
        const bool take_gamut = cfg.image_color_gamut.empty();
        const bool take_linear = !cfg.image_color_is_linear.has_value();
        if (take_gamut) cfg.image_color_gamut = declared.gamut;
        if (take_linear) cfg.image_color_is_linear = declared.is_linear;
        const std::string name =
            cfg.image_color_gamut.empty() ? "Rec.709" : cfg.image_color_gamut;
        if (take_linear)
            log(lfmt(declared.is_linear ? lmsg::file_color_linear : lmsg::file_color_display,
                     {declared.format, name}));
        else if (take_gamut)
            log(lfmt(lmsg::file_gamut_from_file, {declared.format, name}));
        if (take_gamut && !declared.gamut_known)
            log(lfmt(lmsg::file_gamut_unknown, {declared.format}));
    }

    // A sparse model can declare its own colors, independently of the images.
    std::error_code seed_error;
    if (ds.points.num() > 0 && cfg.random_init != "always" &&
        (pcfg.seed_pointcloud.empty() ||
         fs::is_directory(fs::path(cfg.data) / pcfg.seed_pointcloud, seed_error))) {
        if (cfg.point_color_gamut.empty()) cfg.point_color_gamut = ds.point_color_gamut;
        if (!cfg.point_color_is_linear) cfg.point_color_is_linear = ds.point_color_is_linear;
        if (cfg.point_color_transfer.empty() && ds.point_color_is_linear)
            cfg.point_color_transfer = "srgb";
    }

    // Taken before a fixed scale resets the levelling below.
    const auto up = dsparse::bubble_up(ds);
    for (size_t k = 0; k < 3; k++) scene_up[k] = (float)up[k];
    build_bubble_grid();

    // Scale both cloud and cameras before baking view matrices.
    if (cfg.relative_scale.has_value()) {
        float rs = *cfg.relative_scale;
        for (auto& v : ds.points.xyz) v *= rs;
        for (int64_t i = 0; i < ds.num_cameras; i++)
            for (int r = 0; r < 3; r++)
                ds.c2w[i*12 + r*4 + 3] *= rs;
    }
    if (!cfg.auto_scale_poses) {
        ds.train_frame_scale = 1.0f;
        ds.train_to_normalized = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
        ds.normalized_rotation = {1,0,0, 0,1,0, 0,0,1};
    }

    seed_at_random();
    if (cfg.stereo_init && cfg.resume.empty() && !random_seeded &&
        (cfg.init_ply.empty() || cfg.init_ply_add_points)) {
        const int64_t room = cfg.cap_max > 0
            ? std::max<int64_t>(0, (int64_t)cfg.cap_max - ds.points.num())
            : (int64_t)cfg.stereo_init_max_points;
        StereoSeedConfig sc;
        sc.max_points = (int)std::min<int64_t>(cfg.stereo_init_max_points, room);
        sc.max_anchors = cfg.stereo_init_anchors;
        sc.use_masks = train_mask_enabled(cfg);
        sc.flip_mask = cfg.flip_mask;
        StereoSeedStats ss;
        append_stereo_seeds(ds, sc, ds.points, &ss);
        char secs[32];
        std::snprintf(secs, sizeof secs, "%.2f", ss.seconds);
        log(lfmt(lmsg::stereo_init_added,
                 {(long long)ss.added, (long long)ss.anchors_used,
                  (long long)ss.eligible_views, std::string(secs)}));
    }

    // POST-split camera bake (identity when no warp flag applies).
    post = bake_post_split(
        ds, cfg.warp_to_pinhole, cfg.warp_spherical_to_pinhole,
        resolve_face_fit(cfg), cfg.warp_back_face);

    // Warp-path guards, plus: a modality no weight reads is not loaded at all.
    alpha_images = probe_alpha_masks(ds.image_filenames);
    const bool masks_on = train_mask_enabled(cfg);
    has_mask   = (!ds.mask_filenames.empty() || !alpha_images.empty()) &&
                 masks_on;
    if (!alpha_images.empty() && masks_on) {
        const long long n = std::count(alpha_images.begin(), alpha_images.end(), 1);
        log(lfmt(ds.mask_filenames.empty() ? lmsg::alpha_masks_found
                                           : lmsg::alpha_masks_with_files,
                 {n, (long long)ds.num_cameras}));
    }
    // Alpha cut-outs treat excluded pixels as empty space.
    if (cfg.mask_mode == "auto" && masks_on && !cfg.apply_loss_for_mask.has_value()) {
        cfg.apply_loss_for_mask = !alpha_images.empty() && ds.mask_filenames.empty();
        if (*cfg.apply_loss_for_mask) log(lmsg::alpha_masks_cut_out.get());
    }
    has_depth  = !ds.depth_filenames.empty()  && cfg.load_depths &&
                 cfg.depth_supervision_weight > 0.0f;
    has_normal = !ds.normal_filenames.empty() && cfg.load_normals &&
                 (cfg.normal_supervision_weight > 0.0f ||
                  cfg.median_normal_supervision_weight > 0.0f);
    if (post.direct_equirect && (has_depth || has_normal))
        throw std::runtime_error(
            "Direct equirectangular training (warp_spherical_to_pinhole=0) "
            "does not support depth/normal supervision yet.");

    char scale[32];
    std::snprintf(scale, sizeof scale, "%.4g", ds.train_frame_scale);
    log(lfmt(lmsg::parsed_dataset,
             {(long long)ds.num_cameras, (long long)post.n_post,
              (long long)ds.points.num(), scale}));
    if (cfg.validation_fraction > 0.0f && ds.val_indices.empty()) {
        log(lmsg::val_split_empty.get());
    } else if (!ds.val_indices.empty()) {
        if (cfg.validation_every > 0 && cfg.early_stop_patience > 0)
            log(lfmt(lmsg::val_schedule_early_stop,
                     {(long long)ds.val_indices.size(), (long long)cfg.validation_every,
                      (long long)cfg.early_stop_patience}));
        else if (cfg.validation_every > 0)
            log(lfmt(lmsg::val_schedule,
                     {(long long)ds.val_indices.size(), (long long)cfg.validation_every}));
        else
            log(lfmt(lmsg::val_holdout_disabled, {(long long)ds.val_indices.size()}));
        const std::string variant = validation_variant(cfg);
        if (cfg.validation_every > 0 && !variant.empty()) log(lfmt(lmsg::val_variant, {variant}));
    }
}

// Pre-flight GPU check. A binary compiled by a newer CUDA toolkit than the
// installed driver supports links and loads fine, but every kernel launch then
// fails -- and cudaGetErrorString can't name the resulting error, so it shows
// up as the cryptic "CUDA Error ...: (null)". Detect the mismatch up front and
// report it with the numbers and the fix, instead of dying deep in a kernel.
// CUDA-backend-specific diagnostics by design; the Vulkan backend replaces
// this with instance/physical-device enumeration at the same call site.
#ifndef SS_BACKEND_VULKAN
static void check_cuda_runtime() {
    auto fmt = [](int v) {
        return std::to_string(v / 1000) + "." + std::to_string((v % 1000) / 10);
    };
    // cudaRuntimeGetVersion is answered by the statically-linked runtime and
    // does not touch the driver -- it tells us which CUDA toolkit built this
    // binary even when the driver is unusable.
    int runtime_ver = 0;
    cudaRuntimeGetVersion(&runtime_ver);
    std::string built_with = runtime_ver ? " (this binary was built with CUDA "
                                           + fmt(runtime_ver) + ")" : "";

    // The first driver-backed call triggers lazy CUDA init; if the driver is
    // too old for the runtime it fails here with cudaErrorInsufficientDriver
    // instead of much later inside a kernel launch (where cudaGetErrorString
    // returns null -> the cryptic "CUDA Error ...: (null)").
    int dev_count = 0;
    cudaError_t cerr = cudaGetDeviceCount(&dev_count);
    if (cerr == cudaErrorInsufficientDriver) {
        int driver_ver = 0;
        cudaDriverGetVersion(&driver_ver);  // 0 if the driver is far too old
        std::string drv = driver_ver
            ? "The installed NVIDIA driver supports only up to CUDA "
              + fmt(driver_ver) + "."
            : "The installed NVIDIA driver is too old.";
        throw std::runtime_error(
            "NVIDIA driver too old for this build. " + drv + built_with +
            " Update the GPU driver, or rebuild against an older CUDA toolkit that matches the driver.");
    }
    if (cerr != cudaSuccess) {
        const char* s = cudaGetErrorString(cerr);
        throw std::runtime_error(
            std::string("CUDA initialization failed: ") +
            (s ? s : "unknown error") + built_with +
            ". Check the NVIDIA driver / GPU installation.");
    }
    if (dev_count == 0)
        throw std::runtime_error("No CUDA-capable GPU detected.");
}
#endif  // SS_BACKEND_VULKAN

// PPISP exposure seeds: `ev_scale` x EXIF EV per POST-split slot, centred per
// group (docs/datasets.md). The scale is 1 for a gain on linear light, 0.5 on
// the sRGB render, where a bracketed +1 EV measures x2^0.49.
static std::vector<float> exif_exposure_evs(const ParsedDataset& ds,
                                            const PostSplitCameras& post,
                                            bool arithmetic_mean, float ev_scale,
                                            int& n_found, int& n_groups) {
    const int64_t n = ds.num_cameras;
    constexpr unsigned kAll = sfm::kExifTime | sfm::kExifAperture | sfm::kExifIso;
    std::map<std::pair<std::string, unsigned>, std::vector<int64_t>> groups;
    std::vector<double> gain(n, 0.0);
    n_found = 0;
    for (int64_t i = 0; i < n; i++) {
        const sfm::ExifData e = sfm::readExif(ds.image_filenames[i]);
        const unsigned parts = sfm::exifExposureParts(e);
        double v;
        if (!sfm::exifExposureEv(e, v)) continue;
        gain[i] = ev_scale * v;
        const std::string dir =
            parts == kAll ? std::string()
                          : fs::path(ds.image_filenames[i]).parent_path().string();
        groups[{dir, parts}].push_back(i);
        n_found++;
    }
    n_groups = (int)groups.size();
    if (n_found == 0) return {};
    std::vector<float> out((size_t)post.n_post, 0.0f);
    for (const auto& [key, members] : groups) {
        double center = 0.0;
        for (int64_t i : members) center += gain[i];
        center /= (double)members.size();
        if (arithmetic_mean) {
            double sum_exp = 0.0;
            for (int64_t i : members) sum_exp += std::exp2(gain[i] - center);
            center += std::log2(sum_exp / (double)members.size());
        }
        for (int64_t i : members) {
            const float v = (float)(gain[i] - center);
            if (post.K_per_camera.empty()) {
                out[i] = v;
            } else {
                for (int k = 0; k < post.K_per_camera[i]; k++)
                    out[post.post_offsets[i] + k] = v;
            }
        }
    }
    return out;
}

// Cameras a seed point falls in the frustum of, at the given quantile over a
// sample of the points. Occlusion is ignored, so rooms behind a wall count as
// seen: the estimate errs toward the plain batch rule.
static float estimate_views_per_point(const ParsedDataset& ds, float quantile) {
    const int64_t P = ds.points.num();
    if (P <= 0 || ds.train_indices.empty()) return 0.0f;
    const int64_t stride = std::max<int64_t>(1, P / 20000);
    struct Cam { float R[9]; float t[3]; float cos_max; bool all; };
    std::vector<Cam> cams;
    cams.reserve(ds.train_indices.size());
    for (int32_t i : ds.train_indices) {
        Cam c{};
        const float* m = &ds.c2w[(size_t)i * 12];
        for (int r = 0; r < 3; ++r) {
            for (int k = 0; k < 3; ++k) c.R[r * 3 + k] = m[r * 4 + k];
            c.t[r] = m[r * 4 + 3];
        }
        const float fx = ds.intrins[(size_t)i * 4 + 0], fy = ds.intrins[(size_t)i * 4 + 1];
        const float hx = 0.5f * (float)ds.widths[(size_t)i] / std::max(fx, 1e-6f);
        const float hy = 0.5f * (float)ds.heights[(size_t)i] / std::max(fy, 1e-6f);
        const float diag = std::sqrt(hx * hx + hy * hy);
        const auto model = (CameraModelType)ds.camera_models[(size_t)i];
        float theta = 0.0f;
        c.all = model == CameraModelType::EQUIRECTANGULAR;
        if (model == CameraModelType::PINHOLE) theta = std::atan(diag);
        else theta = std::min(diag, 0.95f * 3.14159265f);
        c.cos_max = std::cos(theta);
        cams.push_back(c);
    }
    std::vector<int32_t> counts;
    counts.reserve((size_t)(P / stride + 1));
    for (int64_t p = 0; p < P; p += stride) {
        const float x = (float)ds.points.xyz[(size_t)p * 3 + 0];
        const float y = (float)ds.points.xyz[(size_t)p * 3 + 1];
        const float z = (float)ds.points.xyz[(size_t)p * 3 + 2];
        int32_t n = 0;
        for (const Cam& c : cams) {
            const float dx = x - c.t[0], dy = y - c.t[1], dz = z - c.t[2];
            // Camera-space z along the columns of R; OpenGL looks down -Z.
            const float cz = -(c.R[2] * dx + c.R[5] * dy + c.R[8] * dz);
            if (c.all) { n += cz != 0.0f || dx != 0.0f; continue; }
            if (cz <= 0.0f) continue;
            const float len = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (cz >= c.cos_max * len) ++n;
        }
        counts.push_back(n);
    }
    if (counts.empty()) return 0.0f;
    const size_t k = (size_t)std::min<double>((double)(counts.size() - 1),
        std::max(0.0, (double)quantile * (double)counts.size()));
    std::nth_element(counts.begin(), counts.begin() + k, counts.end());
    return (float)counts[k];
}

void TrainerSession::load_splats(const spirula::SplatCloud& src) {
#ifndef SS_BACKEND_VULKAN
    check_cuda_runtime();
#endif
    engine_reset();
    cfg.sh_degree = 0, cfg.sb_lobes = 0;
    const int64_t n = src.num;
    std::vector<float> means = src.means, quats = src.quats, scales = src.scales, op = src.opacities;
    std::vector<float> dc((size_t)n * 3, 0.0f), sh;
    for (size_t i = 0; i < (size_t)n; i++) {
        float* q = &quats[i * 4];
        const float len = std::max(std::sqrt(q[0]*q[0] + q[1]*q[1] + q[2]*q[2] + q[3]*q[3]), 1e-12f);
        for (int d = 0; d < 4; d++) q[d] /= len;
        if (cfg.primitive == "2dgs") scales[i * 3 + 2] = kSurfelLogScaleZ;
    }
    auto view = [n](std::vector<float>& v, int64_t width) { return BufferView<2>(v.data(), 4, {n, width}); };
    set_data_3dgs(n, view(means, 3), view(quats, 4), view(scales, 3), view(op, 1), view(dc, 3),
                  BufferView<3>(sh.data(), 4, {n, 0, 3}), 0);
    engine_set_bin_tile_size(cfg.bin_tile_size);
}

// Images per step, for the whole run (docs/notes/batch-size.md).
int TrainerSession::plan_batch_size(int64_t num_train) {
    if (cfg.pgsr_enabled()) return 1;
    if (cfg.train_batch_size > 0)
        return limit_batch_size(cfg.train_batch_size, num_train, 0);

    const BatchRule rule{cfg.batch_reference, cfg.batch_exponent};
    const double from_count = std::round(wanted_batch(rule, (double)num_train));
    const int cap = cfg.max_train_batch_size;
    const int base = limit_batch_size(from_count, num_train, cap);
    if (cfg.min_renders_per_refine > 0.0f && num_train > 0) {
        // A splat seen by V cameras is rendered B * refine_every * V / N_train
        // times between two rounds; hold that above the floor for the
        // poorly seen quantile, estimated from the seed points and frusta.
        const float v_q = estimate_views_per_point(ds, cfg.render_quantile);
        const double per_round = (double)std::max(cfg.refine_every, 1) * std::max(v_q, 1.0f);
        const double need = std::ceil((double)cfg.min_renders_per_refine * (double)num_train / per_round);
        const int images = limit_batch_size(std::max(from_count, need), num_train, cap);
        log(lfmt(lmsg::batch_from_renders, {(double)v_q, (long long)base, (long long)images}));
        return images;
    }
    log(lfmt(lmsg::batch_from_count, {base, (long long)num_train}));
    return base;
}

void TrainerSession::setup_engine() {
    try {
        setup_engine_steps();
    } catch (const std::exception& e) {
        write_run_record("failed", e.what());
        throw;
    }
}

void TrainerSession::setup_engine_steps() {
#ifndef SS_BACKEND_VULKAN
    check_cuda_runtime();
#endif
    if (lpips_wanted(cfg) && !lpips_hooks().prepare) {
        log(lmsg::eval_lpips_unavailable.get());
    } else if (lpips_wanted(cfg)) {
        try {
            lpips_hooks().prepare(cfg);
        } catch (const std::exception& e) {
            throw std::runtime_error(lfmt(lmsg::eval_lpips_missing, {std::string(e.what())}));
        }
    }

    // ---- Output dir ----------------------------------------------------
    if (!out_dir_override.empty()) {
        out_dir = fs::path(out_dir_override);
    } else {
        // Settings as set, so the name is the GUI's preview; <seed> is what was used.
        const bool dense = spirula::dense::is_dense_seed(cfg.data, cfg.seed_pointcloud);
        out_dir = fs::path(cfg.output_dir_prefix) /
                  spirula::expand_run_name(cfg_as_set, {spirula::run_time_stamp(),
                      spirula::run_seed_label(cfg, dense, random_seeded)});
        // Never into another run's folder unasked; a resume means to go back to it.
        std::error_code ec;
        if (cfg.resume.empty() && fs::exists(out_dir, ec)) {
            const fs::path taken = out_dir;
            out_dir = spirula::next_free_run_dir(taken);
            log(lfmt(lmsg::run_dir_exists_renamed, {taken.string(), out_dir.string()}));
        }
    }
    fs::create_directories(out_dir);
    if (write_config_json) {
        TrainConfig as_set = cfg;
        train_unscale_schedule(as_set, cfg_as_set);
        save_config_json(as_set, out_dir, preset);
        save_scene_transform_json(ds, cfg, out_dir);
        _run_started = std::chrono::system_clock::now();
        _device_name = backend::device_info(backend::device_current()).name;
        _final_saved = false;
        _earlier_runs.clear();
        try {
            const JsonValue prev = json_parse_file((out_dir / "run.json").string());
            if (const JsonValue* runs = prev.find("earlier_runs"); runs && runs->is_array())
                _earlier_runs = runs->arr;
            JsonValue last = prev;
            last.obj.erase(std::remove_if(last.obj.begin(), last.obj.end(),
                                          [](const auto& kv) { return kv.first == "earlier_runs"; }),
                           last.obj.end());
            if (last.is_object()) _earlier_runs.push_back(std::move(last));
        } catch (const std::exception&) {
        }
        write_run_record("running");
    }
    log(lfmt(lmsg::output_directory, {fs::absolute(out_dir).string()}));
    _perf_dir.clear();
    if (cfg.log_performance) {
        _perf_dir = fs::absolute(TrainPerfLog::new_session_dir(out_dir));
        if (_system.start(_perf_dir)) log(lfmt(lmsg::perf_log_started, {_perf_dir.string()}));
        else log(lfmt(lmsg::perf_log_failed, {_perf_dir.string()}));
    }

    // ---- Engine setup -------------------------------------------------
    engine_reset();

    ColorResolution color = resolve_color(cfg);
    SeedSplats seed = seed_world(color);
    int64_t cap = (int64_t)seed.opacities.size();
    if (cfg.primitive == "2dgs")
        for (int64_t i = 0; i < cap; i++) seed.scales[(size_t)i * 3 + 2] = kSurfelLogScaleZ;
    const int64_t K = ColorBasis{cfg.sh_degree, cfg.sb_lobes}.coeffs();
    auto tv = [cap](std::vector<float>& v, int64_t width) {
        return BufferView<2>(v.data(), 4, {cap, width});
    };
    set_data_3dgs(seed.num,
                  tv(seed.means,       3),
                  tv(seed.quats,       4),
                  tv(seed.scales,      3),
                  tv(seed.opacities,   1),
                  tv(seed.features_dc, 3),
                  BufferView<3>(seed.features_sh.data(), 4, {cap, K, 3}),
                  cfg.sb_lobes);

    // Binning granularity for the splat-tile intersection (0 = automatic).
    engine_set_bin_tile_size(cfg.bin_tile_size);
    setup_region();
    // Pixels showing only what lies outside the region train nothing the
    // merge keeps, and pull splats in front of the camera to explain them.
    _region_masks = apply_region_masks(ds, has_mask, out_dir / "roi_masks");
    if (_region_masks) has_mask = true;

    // Background blending.
    if (cfg.background_mode == "color")
        engine_init_background_color(cfg.background_color.data(),
                                     (int)color.splat_transfer,
                                     color.splat_linear);
    else if (cfg.background_mode == "skybox" && sv_version_of(cfg.background_skybox_format) >= 0)
        engine_init_background_sv(cfg.background_sv_cells,
                                  sv_version_of(cfg.background_skybox_format),
                                  (int)color.splat_transfer, color.splat_linear);
    else if (cfg.background_mode == "skybox")
        engine_init_background_sh(cfg.background_sh_degree,
                                  (int)color.splat_transfer,
                                  color.splat_linear);

    // Output transfer / wide-gamut color space.
    const bool splat_cs_on = color.splat_on();
    const bool image_cs_on = color.image_on();
    // PPISP ahead of the conversion leaves the bilagrid on the display side,
    // where it belongs, so the two order flags cannot disagree.
    if (splat_cs_on && cfg.apply_ppisp_before_color_space &&
        !cfg.apply_ppisp_before_bilagrid)
        throw std::runtime_error(lfmt(lmsg::ppisp_before_color_space_order,
                                      {"--apply-ppisp-before-color-space",
                                       "--apply-ppisp-before-bilagrid"}));
    {
        auto vec = [](const Mat3f& m) { return std::vector<float>(m.begin(), m.end()); };
        engine_init_color_space(
            splat_cs_on, (int)color.splat_transfer, color.splat_linear,
            splat_cs_on ? vec(gamut_to_rec709(color.splat_gamut)) : std::vector<float>{},
            image_cs_on, (int)color.image_transfer, color.image_linear,
            image_cs_on ? vec(gamut_to_rec709(color.image_gamut)) : std::vector<float>{});
    }

    // ---- DataManager ---------------------------------------------------
    const int64_t N = ds.num_cameras;
    const int64_t num_train = N - (int64_t)ds.val_indices.size();
    const int train_bs = plan_batch_size(num_train);
    _batch_size = train_bs;
    _batches_per_epoch = (int)std::max<int64_t>(1, (num_train + train_bs - 1) / train_bs);

    DataManagerConfig dm;
    dm.cache_mode  = (cfg.cache_images == "disk") ? CacheMode::DISK : CacheMode::CPU;
    dm.seed = (uint64_t)std::max(cfg.sampling_seed,0);
    // A split needs a mask even when none is on disk: the synthesized
    // all-white one becomes the post-split FOV mask (0 past the lens),
    // without which the unseen face regions train as black.
    dm.load_masks  = has_mask || post.any_fov_mask;
    set_mask_classes(dm);
    dm.load_depths      = has_depth;
    dm.load_normals     = has_normal;
    dm.train_batch_size = train_bs;
    if (cfg.pgsr_geo_weight > 0 || cfg.pgsr_ncc_weight > 0) dm.planar_neighbors = cfg.pgsr_neighbors;
    if (cfg.pgsr_enabled()) {
        for (int i : ds.train_indices) {
            if (!planar_supports_camera((CameraModelType)ds.camera_models[i]) ||
                (post.any_warp && (post.K_per_camera[i] != 1 ||
                                   (!post.redistort_models.empty() && post.redistort_models[i] >= 0))))
                throw std::runtime_error(lmsg::pgsr_requirements.get());
        }
    }
    dm.flip_mask = cfg.flip_mask;
    set_alpha_config(dm, alpha_images);
    dm.mask_boundary_offset = cfg.mask_boundary_offset;
    dm.exif_quarter_turns = ds.exif_quarter_turns;
    dm.deficit_sampling  = cfg.view_sampling == "deficit";
    dm.deficit_power     = cfg.view_deficit_power;
    dm.deficit_max_ratio = cfg.view_deficit_max_ratio;
    const progressive::Setpoints resolution_steps =
        resolution_setpoints(cfg, progressive_short_side(post, ds.train_indices));
    _resolution_stages.clear();
    if (!resolution_steps.empty()) {
        for (const auto& [epoch, divisor] : progressive::to_epochs(resolution_steps, _batches_per_epoch))
            dm.resolution_stages.emplace_back(epoch * _batches_per_epoch, divisor);
        for (const auto& [from, divisor] : dm.resolution_stages)
            _resolution_stages.emplace_back((int)std::min<int64_t>(from, INT_MAX), divisor);
        if (!cfg.resume.empty()) {
            try {
                const JsonValue state = ckpt::read_state_json(ckpt::resolve_checkpoint(cfg.resume).tar_path);
                if (state.has("step")) dm.first_step = ckpt::read_state_int(state, "step", INT_MAX);
            } catch (const std::exception&) {}   // restore_checkpoint reports it
        }
        for (const auto& [from, divisor] : dm.resolution_stages)
            log(divisor > 1 ? lfmt(lmsg::progressive_stage, {(long long)divisor, (long long)from})
                            : lfmt(lmsg::progressive_stage_full, {(long long)from}));
    }
    set_downscale_cache(dm);
    engine_setup_data_manager(
        dm, ds.camera_models, ds.camera_distortions,
        ds.image_filenames,
        has_mask ? ds.mask_filenames : std::vector<std::string>{},
        has_depth ? ds.depth_filenames : std::vector<std::string>{},
        has_normal ? ds.normal_filenames : std::vector<std::string>{},
        ds.widths, ds.heights,
        post.any_warp ? post.K_per_camera : std::vector<int32_t>{},
        post.any_warp ? post.post_offsets : std::vector<int32_t>{},
        post.viewmats, post.intrins, post.dist_coeffs,
        post.any_warp ? post.post_widths : std::vector<int32_t>{},
        post.any_warp ? post.post_heights : std::vector<int32_t>{},
        post.any_warp ? post.face_axes : std::vector<float>{},
        post.input_intrins, post.input_dist_coeffs,
        post.redistort_models, post.redistort_params,
        ds.train_indices, ds.val_indices);
    engine_set_view_stats(dm.deficit_sampling);
    setup_val_views();

    // ---- Bilagrid / PPISP init -----------------------------------------
    // Enablement conditions are static here (dataset modalities known up
    // front), so the init happens once at setup rather than per step.
    st = RunState{};
    st.train_frame_scale = ds.train_frame_scale;
    st.steps_per_epoch   = _batches_per_epoch;
    if (!resolution_steps.empty() && cfg.progressive_splat_budget) {
        // Per stage on the requested switches, then moved to the epoch boundaries the
        // stages really start at; stages that land together keep the later value.
        const int64_t seeded = engine_get_cur_num_splats();
        progressive::Budget budget = progressive::resolve_budget(resolution_steps,
            cfg.progressive_splat_budget_schedule, seeded, cfg.cap_max);
        if (cfg.progressive_splat_budget_schedule.find(':') == std::string::npos) {
            const int64_t per = std::max(1, _batches_per_epoch);
            for (auto& entry : budget) entry.first = (entry.first + per / 2) / per * per;
        }
        log(lfmt(lmsg::splat_budget_seed, {(long long)seeded, (long long)cfg.cap_max}));
        const int stop = std::max(cfg.refine_stop_iter, cfg.num_iterations - cfg.refine_stop_num_iter);
        int64_t before = 0;
        for (const auto& [from, splats] : budget) {
            st.growth_caps.emplace_back((int)std::min<int64_t>(from, INT_MAX), splats);
            log(lfmt(lmsg::splat_budget_stage, {(long long)splats, (long long)from}));
            if (from >= stop && splats > before)
                log(lfmt(lmsg::splat_budget_late, {(long long)splats, (long long)from, (long long)stop}));
            before = splats;
        }
    }
    st.splat_linear      = color.splat_linear;
    st.input_depth_is_ray_depth = resolve_ray_depth(cfg, ds);
    if (has_depth && !cfg.input_depth_is_ray_depth.has_value())
        log(lfmt(lmsg::ray_depth_resolved,
                 {(st.input_depth_is_ray_depth ? lmsg::ray_depth_along_ray
                                               : lmsg::ray_depth_straight_ahead)
                      .get()}));
    int optim_bits = cfg.quantization_level == 0 ? 32 : 8;
    int value_bits = cfg.quantization_level == 0 ? 32 : 16;
    // num_train_data resolves to the POST-split camera count -- the
    // bilagrid / PPISP tables have one slot per post camera and the
    // TV-loss normalization depends on it.
    int n_grids = (int)post.n_post;

    if (cfg.use_bilateral_grid &&
        (cfg.use_adagrad_bilagrid_optim ? cfg.bilagrid_adagrad_lr
                                        : cfg.bilagrid_lr) > 0.0f) {
        // bilagrid_shape is (X, Y, W) -> engine (L=W, H=Y, W=X).
        engine_init_bilagrid_rgb(n_grids, cfg.bilagrid_type,
                                 cfg.bilagrid_shape[2], cfg.bilagrid_shape[1],
                                 cfg.bilagrid_shape[0],
                                 optim_bits, value_bits,
                                 cfg.use_adagrad_bilagrid_optim);
        st.bilagrid_rgb_init = true;
    }
    if (cfg.use_bilateral_grid_for_geometry && has_depth &&
        (cfg.use_adagrad_bilagrid_optim ? cfg.bilagrid_adagrad_depth_lr
                                        : cfg.bilagrid_depth_lr) > 0.0f) {
        engine_init_bilagrid_depth(n_grids,
                                   cfg.bilagrid_shape_geometry[2],
                                   cfg.bilagrid_shape_geometry[1],
                                   cfg.bilagrid_shape_geometry[0],
                                   optim_bits, value_bits,
                                   cfg.use_adagrad_bilagrid_optim);
        st.bilagrid_depth_init = true;
    }
    if (cfg.use_bilateral_grid_for_geometry && has_normal &&
        (cfg.use_adagrad_bilagrid_optim ? cfg.bilagrid_adagrad_normal_lr
                                        : cfg.bilagrid_normal_lr) > 0.0f) {
        engine_init_bilagrid_normal(n_grids,
                                    cfg.bilagrid_shape_geometry[2],
                                    cfg.bilagrid_shape_geometry[1],
                                    cfg.bilagrid_shape_geometry[0],
                                    optim_bits, value_bits,
                                    cfg.use_adagrad_bilagrid_optim);
        st.bilagrid_normal_init = true;
    }
    if (cfg.use_ppisp &&
        (cfg.use_adagrad_ppisp_optim ? cfg.ppisp_adagrad_lr : cfg.ppisp_lr) > 0.0f) {
        std::vector<float> exif_ev;
        if (cfg.ppisp_exposure_from_exif) {
            int n_exif = 0, n_groups = 0;
            const bool linear_gain =
                cfg.apply_ppisp_before_color_space && color.splat_linear;
            exif_ev = exif_exposure_evs(ds, post,
                                        cfg.ppisp_exposure_arithmetic_mean,
                                        linear_gain ? 1.0f : 0.5f,
                                        n_exif, n_groups);
            if (n_exif > 0)
                log(lfmt(lmsg::ppisp_exif_exposure,
                         {(long long)n_exif, (long long)ds.num_cameras}));
            if (n_groups > 1)
                log(lfmt(lmsg::ppisp_exif_groups, {(long long)n_groups}));
        }
        engine_init_ppisp(n_grids, cfg.ppisp_param_type,
                          cfg.use_adagrad_ppisp_optim,
                          cfg.ppisp_exposure_arithmetic_mean, exif_ev);
        st.ppisp_init = true;
    }
    if (cfg.use_calib_warp) {
        CalibWarpConfig cw;
        cw.grid = cfg.calib_warp_grid;
        cw.parallax = cfg.calib_warp_parallax;
        cw.start_step = cfg.calib_warp_start_iter;
        cw.step = cfg.calib_warp_step;
        cw.smooth = cfg.calib_warp_smooth;
        engine_init_calib_warp(n_grids, cw);
    } else {
        engine_init_calib_warp(0, CalibWarpConfig{});
    }

    // ---- Resume --------------------------------------------------------
    // Last, because engine_load_checkpoint() overwrites the skeleton just
    // built: the world must already be allocated at max_num_splats and every
    // appearance channel the checkpoint carries must already exist as a
    // restore target, which is what everything above establishes.
    if (!cfg.resume.empty()) restore_checkpoint();

    // After the resume, which can turn background_mode into a skybox.
    const std::string suppression = train_background_suppression(cfg);
    if (suppression != cfg.background_transparency_suppression)
        log(lfmt(lmsg::warn_suppression_ignored, {cfg.background_mode}));
    engine_init_background_suppression(background_suppression_from_name(suppression),
                                       (int)color.splat_transfer, color.splat_linear);
}

// Where the run's first splats come from: the dataset's point cloud, an
// --init-ply warm start, or both. A resume overwrites them either way.
SeedSplats TrainerSession::seed_world(const ColorResolution& color) {
    if (cfg.init_ply.empty() || !cfg.resume.empty())
        return seed_splats(ds.points, cfg, color, &post);

    // A run or checkpoint directory resolves to its splat.ply, as --resume does.
    const std::string ply = find_splat_ply(cfg.init_ply).first;
    SeedSplats s = seed_splats_from_ply(ply, cfg, color);
    const int64_t from_ply = s.num;
    if (cfg.init_ply_add_points) append_point_seeds(s, ds.points, cfg, color, &post);
    log(lfmt(lmsg::seeded_from_ply,
             {ply, (long long)from_ply, (long long)(s.num - from_ply)}));
    return s;
}

// Restore engine state from cfg.resume, adapting the checkpoint's buffers on
// the host first when its layout differs from the one just built (fewer
// splats, different SH degree, bilagrid/PPISP added or dropped).
void TrainerSession::restore_checkpoint() {
    ckpt::ResolvedCheckpoint r = ckpt::resolve_checkpoint(cfg.resume);
    ckpt::check_resumable(r.tar_path);

    // The target is what the engine ACTUALLY holds, not what the config asks
    // for: a depth/normal grid also needs the dataset to carry those maps,
    // which setup_engine() resolved into `st`.
    ckpt::TargetLayout target;
    target.max_num_splats = engine_get_max_num_splats();
    target.num_sh         = engine_get_num_sh();
    target.sb_lobes       = engine_get_sb_lobes();
    target.num_images     = (int)post.n_post;
    auto lhw = [](const std::array<int, 3>& xyw) {
        return std::array<int, 3>{xyw[2], xyw[1], xyw[0]};   // (X,Y,W)->(L,H,W)
    };
    if (st.bilagrid_rgb_init)    target.bilagrid_rgb    = lhw(cfg.bilagrid_shape);
    if (st.bilagrid_depth_init)  target.bilagrid_depth  = lhw(cfg.bilagrid_shape_geometry);
    if (st.bilagrid_normal_init) target.bilagrid_normal = lhw(cfg.bilagrid_shape_geometry);
    target.ppisp = st.ppisp_init;
    if (cfg.use_calib_warp)
        target.calib_warp = std::array<int, 2>{cfg.calib_warp_grid, cfg.calib_warp_parallax ? 4 : 2};

    fs::path load_from = r.tar_path;
    fs::path tmp;
    bool adapted = false;
    {
        JsonValue state = ckpt::read_state_json(r.tar_path);
        if (ckpt::needs_adapt(state, target)) {
            tmp = out_dir / ".resume_adapt";
            log(lmsg::ckpt_adapting.get());
            adapted = ckpt::adapt_checkpoint(r.tar_path, target, tmp);
            if (adapted) load_from = tmp;
        }
    }

    try {
        start_step = engine_load_checkpoint(load_from.string(),cfg.projective_depth_lr > 0);
    } catch (const std::exception& e) {
        if (adapted) remove_tree(tmp);
        throw std::runtime_error(
            std::string("cannot resume from ") + r.tar_path.string() + ": " +
            e.what());
    }
    if (adapted) remove_tree(tmp);
    int bg_deg = 0, bg_cells = 0, bg_version = 0;
    if (engine_has_background_sh(&bg_deg)) {
        cfg.background_mode = "skybox";
        cfg.background_skybox_format = "sh";
        cfg.background_sh_degree = bg_deg;
    } else if (engine_has_background_sv(&bg_cells, &bg_version)) {
        cfg.background_mode = "skybox";
        cfg.background_skybox_format = sv_format_name(bg_version);
        cfg.background_sv_cells = bg_cells;
    }
    log(lfmt(lmsg::resumed_from, {r.tar_path.string(), (long long)start_step}));
}

static std::string checkpoint_run_name(const fs::path& out_dir) {
    fs::path run_path = fs::absolute(out_dir).lexically_normal();
    if (run_path.filename().empty()) run_path = run_path.parent_path();
    return run_path.filename().string();
}

void TrainerSession::save_checkpoint(int step, bool full) {
    write_checkpoint(step, full, false);
    prune_checkpoints();
}

std::future<void> TrainerSession::write_checkpoint(int step, bool full, bool periodic) {
    const std::string run_name = checkpoint_run_name(out_dir);
    std::string basename = run_name;
    if (!cfg.save_only_latest_checkpoint) {
        char suffix[32];
        std::snprintf(suffix, sizeof suffix, "_step-%09d", step);
        basename += suffix;
    }
    const CheckpointExport files{
        cfg.background_export_height, basename, cfg.export_y_up, cfg.background_export_y_up,
        roi_cameras ? save_region_cameras(out_dir.string(), *roi_cameras) : "",
        cfg.export_refinement_score, true, {scene_up[0], scene_up[1], scene_up[2]}};
    const std::string root = out_dir.string();
    if (periodic) {
        const auto vram = _forecast.vram(false);
        auto save = engine_try_save_checkpoint_async(engine_mutex, vram.peak_mean,
                                                     root, full, step, files);
        _perf.checkpoint(step, save.pending.valid(), save.reason);
        if (save.pending.valid()) return std::move(save.pending);
    }
    std::lock_guard<std::mutex> lk(engine_mutex);
    engine_save_checkpoint(root, full, step, files);
    return {};
}

void TrainerSession::prune_checkpoints() {
    if (!cfg.save_only_latest_checkpoint) return;
    const std::string run_name = checkpoint_run_name(out_dir);
    std::vector<fs::path> stale;
    for (const auto& e : fs::directory_iterator(out_dir)) {
        const std::string b = e.path().filename().string();
        if (e.is_directory() && b.rfind("step-", 0) == 0 && e.path().extension() == ".ckpt")
            stale.push_back(e.path());
        if (e.is_regular_file() && b.rfind(run_name + "_step-", 0) == 0 &&
            (e.path().extension() == ".ply" || e.path().extension() == ".tar"))
            stale.push_back(e.path());
    }
    for (const auto& p : stale) remove_tree(p);
}

// One step. Split out of train() so a front-end that keeps its own loop
// shares this per-step config rather than rebuilding it.
std::map<std::string, float> TrainerSession::train_step(int step) {
    int sh_degree_to_use = step / std::max(cfg.sh_degree_warmup_every, 1);
    EngineStepConfig sc = build_step_config(cfg, st, step);
    auto losses = engine_train_step_managed(
        step, cfg.num_iterations, cfg.primitive, sh_degree_to_use,
        cfg.packed, sc);
    if (!_resolution_stages.empty()) {
        // Streamed steps can cross an epoch boundary out of order; the schedule
        // only gets finer, so a switch is the first divisor below every one before.
        const int divisor = engine_train_resolution_divisor();
        if (_resolution_divisor && divisor < _resolution_divisor)
            log(divisor > 1 ? lfmt(lmsg::progressive_now, {(long long)divisor, (long long)step})
                            : lfmt(lmsg::progressive_now_full, {(long long)step}));
        if (!_resolution_divisor || divisor < _resolution_divisor) _resolution_divisor = divisor;
    }

    // Sticky and returns-and-clears, and nothing else on the training thread
    // reads it: a failed dispatch or copy would otherwise leave a buffer
    // unwritten and training would carry on over whatever was in it.
    if (const char* err = backend::last_error())
        throw std::runtime_error("GPU backend error at step " +
                                 std::to_string(step) + ": " + err);

    // Divergence never recovers, and the run otherwise continues in silence to
    // a black render and a checkpoint with zero splats. Reported values sit
    // well under 10, so 1e3 is clear of anything legitimate.
    if (!_diverged_loss_reported) {
        for (const auto& [name, value] : losses) {
            if (name == "cur_num_splats" || name == "max_num_splats" ||
                name == "num_added" || name == "num_dead" ||
                name == "num_relocated")
                continue;
            // Magnitude only for rgb_loss: the others carry scene-dependent
            // units (depth, TV) with no comparable ceiling.
            const bool huge = name == "rgb_loss" && std::fabs(value) > 1e3f;
            if (std::isfinite(value) && !huge) continue;
            _diverged_loss_reported = true;
            log(lfmt(lmsg::warn_diverged_loss,
                     {(long long)step, name, (double)value}));
            break;
        }
    }
    return losses;
}

void TrainerSession::pause_clock_start() {
    std::lock_guard<std::mutex> lk(_time_mutex);
    _pause_start = std::chrono::steady_clock::now();
}

void TrainerSession::pause_clock_stop() {
    std::lock_guard<std::mutex> lk(_time_mutex);
    if (_pause_start == std::chrono::steady_clock::time_point{}) return;
    _paused_s += std::chrono::duration<double>(
        std::chrono::steady_clock::now() - _pause_start).count();
    _pause_start = {};
}

double TrainerSession::elapsed_seconds() const {
    using Clock = std::chrono::steady_clock;
    std::lock_guard<std::mutex> lk(_time_mutex);
    if (_start_time == Clock::time_point{}) return 0.0;
    const Clock::time_point now =
        _end_time == Clock::time_point{} ? Clock::now() : _end_time;
    double s = std::chrono::duration<double>(now - _start_time).count() -
               _paused_s;
    if (_pause_start != Clock::time_point{})
        s -= std::chrono::duration<double>(now - _pause_start).count();
    return std::max(0.0, s);
}

double TrainerSession::avg_step_latency() const {
    std::lock_guard<std::mutex> lk(_progress_mutex);
    if (_step_latencies.empty()) return -1.0;
    double sum = 0.0;
    for (double v : _step_latencies) sum += v;
    return sum / (double)_step_latencies.size();
}

double TrainerSession::eta_seconds() const {
    const int step = cur_step.load();
    if (step <= 0) return -1.0;
    return _forecast.eta(step, _live_splats.load()).seconds;
}

TimeBreakdown TrainerSession::time_breakdown(bool whole_run) const {
    return whole_run ? _forecast.time_forecast(cur_step.load(), _live_splats.load())
                     : _forecast.time_measured();
}

void TrainerSession::observe_memory(int step, int64_t splats_ran) {
    MemorySample m;
    m.resolution_divisor = engine_train_resolution_divisor();
    m.step = step;
    m.splats_ran = splats_ran;
    m.splats_next = _live_splats.load();
    const DevicePool::CategoryBytes pool = DevicePool::global().category_bytes();
    for (int c = 0; c < (int)VramCategory::Count; ++c) {
        m.pool_used[c] = pool.used[c];
        m.pool_cap[c] = pool.cap[c];
        m.pool_train[c] = pool.train[c];
        m.pool_train_cap[c] = pool.train_cap[c];
    }
    m.scratch = engine_get_scratch_bytes();
    const DevicePool::ArenaPhases arena = DevicePool::global().arena_phases();
    m.arena_cap = arena.cap;
    for (int p = 0; p < (int)PoolPhase::Count; ++p) {
        m.phase_pixels[p] = arena.peak[p].pixels;
        m.phase_splats[p] = arena.peak[p].splats;
        m.phase_capped[p] = arena.peak[p].capped;
        m.train_pixels[p] = arena.train[p].pixels;
        m.train_splats[p] = arena.train[p].splats;
        m.train_capped[p] = arena.train[p].capped;
    }
    engine_get_isect_peaks(m.isect_pairs, m.isect_count, m.isect_step, /*training=*/true);
    m.isect_finer = engine_bin_finer_isects();
    const backend::MemoryUsage mu = backend::memory_usage();
    m.has_process = mu.has_process;
    m.has_used = mu.has_used;
    m.has_total = mu.has_total;
    m.process_bytes = mu.process_bytes;
    m.used_bytes = mu.used_bytes;
    m.total_bytes = mu.total_bytes;
    m.process_peak_bytes = mu.process_peak_bytes;
    m.has_commit = mu.has_commit;
    m.commit_free_bytes = mu.commit_free_bytes;
    // The SH rows and their optimizer state, quantized or not: what a lower SH
    // degree frees. Buffer names, so once a window rather than every step.
    if (step % 100 == 0 || _sh_bytes == 0) {
        size_t sh = 0;
        for (const auto& [name, used, cap] : engine_get_pool_breakdown())
            if (name.find("features_sh") != std::string::npos ||
                name.find("sh_quant") != std::string::npos ||
                name.find("world.sh_vq") != std::string::npos)
                sh += cap;
        _sh_bytes = sh;
    }
    m.sh_bytes = _sh_bytes;
    backend::memory_peak_reset();
    if (_forecast_dump) {
        forecast_trace_sample(_forecast_dump.get(), m);
        if (step % 100 == 0) std::fflush(_forecast_dump.get());
    }
    _forecast.add_memory(m);

    // Once per level, so a run that stays at risk says it once.
    const VramForecast v = _forecast.vram(false);
    if (!v.projected || (int)v.risk <= (int)_warned_risk) return;
    _warned_risk = v.risk;
    auto gib = [](double b) {
        char s[32];
        std::snprintf(s, sizeof s, "%.2f", b / (1024.0 * 1024.0 * 1024.0));
        return std::string(s);
    };
    char pct[16];
    std::snprintf(pct, sizeof pct, "%.0f", v.p_oom * 100.0);
    log(lfmt(lmsg::vram_forecast_warn,
             {gib(v.peak_mean), gib(v.peak_sigma), gib(v.limit),
              std::string(pct)}));
}

void TrainerSession::train(const TrainerCallbacks& cb) {
    // Left running, the prefetch decoders outlive main() and read destroyed statics.
    struct StopPrefetch { ~StopPrefetch() { engine_stop_train_prefetch(); } } stop_prefetch;
    try {
        train_steps(cb);
        refine_bubble_grid();
    } catch (const std::exception& e) {
        write_run_record("failed", e.what());
        throw;
    }
    write_run_record(
        !early_stopped.load() && std::max(cur_step.load(), start_step) < cfg.num_iterations
            ? "stopped" : "completed");
}

// One view to score: host copies of a render and its ground truth.
struct EvalViewJob {
    int64_t index = 0;
    int H = 0, W = 0, C = 0;
    float intrins[4] = {};            // the view's camera, for eval_align
    std::vector<float> gt, pred, al;  // pred and al (eval_align) clamped to [0, 1]
    std::vector<uint8_t> mask;        // 1 where scored; empty without a mask
    bool full_mask = false;           // a mask that keeps every pixel
    bool scored = false;              // `metrics` came from the device
    std::map<std::string, float> metrics;
};

// One view's metrics.json values: l1 / psnr / ssim and the LPIPS names, each
// behind cc_, al_, alcc_ and masked_ as they apply.
struct EvalViewScore {
    bool filled = false;
    std::map<std::string, float> metrics;
};

// What render_and_score computes.
struct ViewScoring {
    // Of "", "cc_", "al_", "alcc_" (metrics.json's prefixes), the variants
    // L1/PSNR/SSIM score, each also over the mask; al_ and alcc_ need the calibration warp.
    std::vector<std::string> variants{""};
    LpipsScorer* lpips = nullptr;    // every variant, on the 8-bit images
    bool save_images = false;        // eval-*.png in out_dir
    bool device = false;             // L1/PSNR/SSIM and the fits on the GPU (engine_score_views)
    int64_t view_pixels = 1 << 20;   // the largest view: sizes the workers against host RAM
    std::function<void()> on_view;   // once per scored view
    std::function<void(int64_t)> prefetch;   // decode this source while the current one scores

    bool wants(const char* prefix) const {
        return std::find(variants.begin(), variants.end(), prefix) != variants.end();
    }
    bool aligns() const { return wants("al_") || wants("alcc_"); }
};

struct ViewScores {
    std::vector<EvalViewScore> views;   // by render order; skipped views stay unfilled
    bool lpips_ok = false;
};

bool TrainerSession::scores_on_device(const ViewScoring& how, bool mask, bool training) const {
    // SS_EVAL_ON_HOST=1: the host path always, to compare the two.
    if (const char* v = spirula::env("EVAL_ON_HOST"); v && *v && v[0] != '0') return false;
    EngineScoreConfig sc;
    sc.variants = how.variants;
    const double extra = (double)engine_score_extra_bytes(how.view_pixels, mask, sc);
    if (extra == 0.0) return true;
    const backend::MemoryUsage mu = backend::memory_usage();
    if (!mu.has_total) return false;
    const double margin = std::max(512.0 * (1 << 20), 0.05 * (double)mu.total_bytes);
    double held = mu.has_process ? (double)mu.process_bytes : 0.0;
    const double others = mu.has_used && mu.used_bytes > mu.process_bytes
                              ? (double)(mu.used_bytes - mu.process_bytes) : 0.0;
    // Mid-run, the arena keeps what scoring grows it by.
    if (training) {
        const VramForecast f = _forecast.vram(false);
        if (f.projected) held = std::max(held, f.peak_mean + 2.0 * f.peak_sigma);
    }
    if (mu.has_commit && extra + margin > (double)mu.commit_free_bytes) return false;
    return held + others + extra + margin <= (double)mu.total_bytes;
}

// The held-out views, scored as eval() scores a view: over the mask when the
// view has one. Training's step degree, since the SH bands may still be warming up.
ValidationMetrics TrainerSession::evaluate_validation(int completed_step) {
    ValidationMetrics vm;
    vm.step = completed_step;
    const std::vector<int32_t>& idx = ds.val_indices;
    if (idx.empty()) return vm;

    const int sh_deg = cfg.sh_degree_warmup_every > 0
        ? std::min(cfg.sh_degree, std::max(0, completed_step - 1) / cfg.sh_degree_warmup_every)
        : cfg.sh_degree;
    const std::string variant = validation_variant(cfg);
    ViewScoring how;
    how.variants = {variant};
    how.view_pixels = 1;
    for (int32_t i : idx)
        how.view_pixels = std::max(how.view_pixels,
                                   (int64_t)ds.widths[(size_t)i] * ds.heights[(size_t)i]);
    how.device = scores_on_device(how, has_mask || post.any_fov_mask, true);
    how.prefetch = [&](int64_t i) { engine_prefetch_val_view(_val_views[(size_t)i]); };
    ViewScores scored;
    render_and_score((int64_t)idx.size(), [&](int64_t i, int pass, int* passes) {
        return engine_val_forward(_val_views[(size_t)i], cfg.primitive, sh_deg, cfg.packed,
                                  pass, passes);
    }, how, scored);

    double psnr = 0.0, ssim = 0.0, l1 = 0.0;
    int finite_psnr = 0, inf_psnr = 0;
    for (const EvalViewScore& v : scored.views) {
        if (!v.filled) continue;
        const std::string pre = (v.metrics.count("masked_" + variant + "psnr") ? "masked_" : "") + variant;
        const float p = v.metrics.at(pre + "psnr");
        if (std::isfinite(p)) psnr += p, ++finite_psnr;
        else if (p > 0.0f) ++inf_psnr;
        ssim += v.metrics.at(pre + "ssim");
        l1 += v.metrics.at(pre + "l1");
        ++vm.views;
    }
    if (vm.views == 0) return vm;
    vm.psnr = finite_psnr > 0 ? (float)(psnr / finite_psnr)
            : inf_psnr > 0    ? std::numeric_limits<float>::infinity()
                              : std::numeric_limits<float>::quiet_NaN();
    vm.ssim = (float)(ssim / vm.views);
    vm.l1 = (float)(l1 / vm.views);
    return vm;
}

void TrainerSession::train_steps(const TrainerCallbacks& cb) {
    {
        std::lock_guard<std::mutex> lk(_time_mutex);
        _start_time = std::chrono::steady_clock::now();
        _end_time = _pause_start = {};
        _paused_s = 0.0;
    }

    {
        ForecastSetup fs;
        fs.schedule = SplatSchedule(build_step_config(cfg, st, start_step).densify,
                                    cfg.num_iterations, engine_get_max_num_splats());
        fs.start_step = start_step;
        fs.steps_per_save = cfg.steps_per_save;
        fs.distinct_batches = _batches_per_epoch;
        fs.sh_degree = cfg.sh_degree;
        fs.sh_degree_every = cfg.sh_degree_warmup_every;
        fs.resolution_stages = _resolution_stages;
        if (cfg.pca_reg_neighbors > 0) fs.reg_start_step = cfg.pca_reg_start_iter;
        fs.validation_every = ds.val_indices.empty() ? 0 : cfg.validation_every;
        _forecast.reset(fs);
        // SS_FORECAST_DUMP=<file>: the run's memory samples, for train_forecast_replay.
        if (const char* dump = spirula::env("FORECAST_DUMP"); dump && *dump && !_forecast_dump) {
            _forecast_dump.reset(std::fopen(dump, "w"));
            if (_forecast_dump) forecast_trace_setup(_forecast_dump.get(), fs);
        }
        _live_splats = engine_get_cur_num_splats();
        _warned_risk = OomRisk::Low;
        backend::memory_peak_reset();  // setup's transients are not the run's
    }

    _perf.open(out_dir, _perf_dir);
    early_stopped = false;
    has_val_metrics = false;
    last_val_psnr = 0.0f;
    last_val_ssim = 0.0f;
    best_val_psnr = 0.0f;
    best_val_ssim = 0.0f;
    best_val_step = 0;

    ValidationTracker val_tracker(cfg.early_stop_patience, cfg.early_stop_min_delta,
                                  cfg.early_stop_min_delta_ssim,
                                  early_stop_metric_of(cfg.early_stop_metric));
    // The best model for early_stop_restore_best: host memory, or this file.
    EngineModelSnapshot best_model;
    struct SpillCleanup {
        fs::path path;
        ~SpillCleanup() {
            std::error_code ec;
            fs::remove(path, ec);
        }
    } spill{out_dir / ".best_validation.bin"};
    int last_val_step = -1;

    int step = start_step;
    std::future<void> pending;
    auto reap = [&] {
        if (!pending.valid()) return;
        pending.get();
        prune_checkpoints();
    };
    auto save_ready = [&] {
        return pending.valid() && pending.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
    };
    for (; step < cfg.num_iterations; step++) try {
        // Pause gate + render-fairness yield: give viewer render workers an
        // uncontended window to take the engine mutex.
        if (paused.load() && !stop_requested.load()) {
            pause_clock_start();
            while (paused.load() && !stop_requested.load()) {
                if (save_ready()) reap();
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
            }
            pause_clock_stop();
        }
        if (stop_requested.load()) break;
        // Clock starts before the yield: a render the trainer stood aside for
        // is time this step took. Timing only the work below reported 6 ms on
        // a step the run was actually spending 24 ms on.
        auto step_start = std::chrono::steady_clock::now();
        double save_s = 0.0;
        const bool periodic = step > start_step && cfg.steps_per_save > 0 && step % cfg.steps_per_save == 0;
        if (periodic || save_ready()) {
            StepTimingScope saving(StepPart::Saving, StepScale::Splats);
            const auto t0 = std::chrono::steady_clock::now();
            reap();
            if (stop_requested.load()) break;
            if (periodic) {
                // The one checkpoint kept is what a crash resumes from, so it carries the optimizer.
                pending = write_checkpoint(step, cfg.save_full_checkpoint || cfg.save_only_latest_checkpoint,
                                           true);
                if (!pending.valid()) prune_checkpoints();
            }
            save_s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        }
        // One step in ten: on Vulkan each bracket is a queue submission.
        const bool timed = step % 10 == 0;
        // The breakdown also times every densify step, a stratum of its own.
        // SS_STEP_TIMING=0 turns it off, the A/B lever for what it costs.
        static const bool step_timing = [] {
            const char* v = spirula::env("STEP_TIMING");
            return !(v && v[0] == '0');
        }();
        const bool densify_step = cfg.refine_every > 0 && step % cfg.refine_every == 0;
        const bool kernels_timed = step_timing && (timed || densify_step);
        // Armed before the yield, so a viewer render the step waits for is in it.
        if (kernels_timed) engine_dispatch_timing_arm();
        while (render_pending.load())
            std::this_thread::sleep_for(std::chrono::microseconds(500));

        std::map<std::string, float> losses;
        std::string data_error;
        std::vector<int32_t> empty_masks;
        double splat_gpu_s = -1.0, data_wait_s = 0.0;
        int64_t splats_ran = 0, reg_splats = 0;
        bool reg_probed = false;
        ForecastTraceStep traced;
        StepSample sample;
        {
            std::lock_guard<std::mutex> lk(engine_mutex);
            splats_ran = engine_get_cur_num_splats();
            if (timed) engine_step_timing_arm();
            try {
                losses = train_step(step);
            } catch (const DataDecodeError& e) {
                data_error = e.what();
            }
            if (timed) splat_gpu_s = engine_step_timing_read();
            if (kernels_timed) sample.timed = engine_dispatch_timing_read(sample.gpu);
            traced.reg_kind = engine_pca_reg_take_timing(traced.reg, reg_splats, reg_probed)
                                  ? (reg_probed ? 1 : 2) : 0;
            _live_splats = engine_get_cur_num_splats();
            data_wait_s = engine_take_data_wait_seconds();
            empty_masks = engine_take_empty_masks();
        }
        report_empty_masks(empty_masks);
        // Asking outside the lock: the front end may sit on this for minutes
        // while the user puts the dataset back, and the viewport still wants
        // to render.
        if (!data_error.empty()) {
            if (!cb.on_data_error) {
                engine_resolve_data_error(false);
                throw std::runtime_error(data_error);
            }
            pause_clock_start();          // waiting on a human is not run time
            const bool retry = cb.on_data_error(data_error);
            pause_clock_stop();
            engine_resolve_data_error(retry);
            if (!retry) break;
            --step;                      // this step never ran
            continue;
        }
        cur_step = step + 1;
        double latency = std::chrono::duration<double>(
            std::chrono::steady_clock::now() - step_start).count();
        {
            std::lock_guard<std::mutex> lk(_progress_mutex);
            _step_latencies.push_back(latency);
            if (_step_latencies.size() > 100) _step_latencies.pop_front();
        }

        // Before the forecast takes this step, so the check's time is its own row.
        const int completed = step + 1;
        ValidationMetrics val_m;
        bool has_val_step = false;
        double val_s = 0.0;
        const bool val_due = !ds.val_indices.empty() && cfg.validation_every > 0 &&
            !stop_requested.load() &&
            ((completed % cfg.validation_every == 0) ||
             (completed == cfg.num_iterations && last_val_step > 0 && last_val_step != completed));
        if (val_due) {
            StepTimingScope timing(StepPart::Validation, StepScale::Fixed);
            const auto t0 = std::chrono::steady_clock::now();
            val_m = evaluate_validation(completed);
            if (!stop_requested.load() && val_m.views > 0) {
                has_val_step = true;
                last_val_step = completed;
                const int div = _resolution_stages.empty()
                    ? 1 : std::max(1, engine_train_resolution_divisor());
                const ValidationUpdate vu =
                    val_tracker.observe(completed, val_m.psnr, val_m.ssim, div);
                has_val_metrics = true;
                last_val_psnr = val_m.psnr;
                last_val_ssim = val_m.ssim;
                if (val_tracker.has_best) {
                    best_val_psnr = val_tracker.best_psnr;
                    best_val_ssim = val_tracker.best_ssim;
                    best_val_step = val_tracker.best_step;
                }

                char vp[32], vs[32], bp[32];
                std::snprintf(vp, sizeof vp, "%.2f", val_m.psnr);
                std::snprintf(vs, sizeof vs, "%.4f", val_m.ssim);
                if (!vu.tracked) {
                    log(lfmt(lmsg::val_step_score_coarse,
                             {(long long)completed, vp, vs}));
                } else {
                    std::snprintf(bp, sizeof bp, "%.2f", val_tracker.best_psnr);
                    log(lfmt(lmsg::val_step_score,
                             {(long long)completed, vp, vs, bp,
                              (long long)val_tracker.best_step,
                              (long long)val_tracker.stale_checks}));
                }
                if (vu.improved && cfg.early_stop_restore_best) {
                    try {
                        const double peak = _forecast.vram(false).peak_mean;
                        std::lock_guard<std::mutex> lk(engine_mutex);
                        engine_capture_model(best_model, completed, spill.path.string(), peak,
                                             cfg.export_refinement_score);
                    } catch (const std::exception& e) {
                        best_model.step = -1;
                        log(lfmt(lmsg::val_best_save_failed, {e.what()}));
                    }
                }
                if (vu.should_stop) {
                    early_stopped = true;
                    std::snprintf(bp, sizeof bp, "%.2f", val_tracker.best_psnr);
                    log(lfmt(lmsg::val_early_stop,
                             {(long long)completed, (long long)val_tracker.stale_checks,
                              bp, (long long)val_tracker.best_step}));
                }
            }
            val_s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            _forecast.add_validation(val_s, _live_splats.load());
        }
        // The regularizer's own time, a step or more after the pass it is of.
        // A step that probed is not what a step costs: it stays out of the ETA.
        if (traced.reg_kind) _forecast.add_regularizer(traced.reg, reg_splats, reg_probed);
        const bool probe_step = cfg.pca_reg_neighbors > 0 && step < cfg.pca_reg_start_iter &&
                                step % kPcaRegProbeEvery == 10;
        if (probe_step) sample.gpu.at(StepPart::Regularizer, StepScale::Splats) = 0.0;
        sample.resolution_divisor = engine_train_resolution_divisor();
        if (!probe_step) _forecast.add_step(step, latency - save_s, splats_ran, splat_gpu_s,
                                           sample.resolution_divisor);
        sample.step = step;
        sample.wall_s = latency + val_s;
        sample.save_s = save_s;
        sample.val_s = val_s;
        sample.data_wait_s = data_wait_s;
        sample.densify = densify_step;
        _forecast.add_breakdown(sample);
        if (_forecast_dump) {
            traced.wall = probe_step ? -1.0 : latency - save_s;
            traced.gpu = splat_gpu_s;
            traced.splats = splats_ran;
            traced.reg_splats = reg_splats;
            traced.sample = sample;
            forecast_trace_step(_forecast_dump.get(), traced);
        }
        if (_perf.enabled()) {
            _perf.add_step(latency, data_wait_s, splat_gpu_s, save_s);
            _perf.tick(step + 1, engine_train_resolution_divisor(), _live_splats.load(), paused.load(), [this] {
                std::lock_guard<std::mutex> lk(engine_mutex);
                size_t bytes = engine_get_scratch_bytes();
                for (const auto& e : engine_get_pool_breakdown()) bytes += std::get<2>(e);
                return bytes;
            }, [] { return spirula::processRamBytes(); });
        }
        // A step that only collected a finished background write is not a save.
        if (periodic && save_s > 0.0) _forecast.add_save(save_s, splats_ran);
        observe_memory(step, splats_ran);
        // SS_FORECAST_LOG=1: the forecast's state every 100 steps, English,
        // for checking it against how the run actually ends.
        // SS_STEP_TIMING_LOG=1: the measured step breakdown every 100 steps.
        static const bool timing_log = spirula::env("STEP_TIMING_LOG") != nullptr;
        if (timing_log && (step + 1) % 100 == 0) {
            const TimeBreakdown b = _forecast.time_measured();
            if (b.known) {
                std::string line = "[step-timing] step " + std::to_string(step + 1);
                char buf[160];
                const DevicePool::CategoryBytes pool = DevicePool::global().category_bytes();
                std::snprintf(buf, sizeof buf, "  splats %lld  splat_x_pix %.1f MiB",
                              (long long)_live_splats.load(),
                              pool.cap[(int)VramCategory::SplatXPix] / 1048576.0);
                line += buf;
                std::snprintf(buf, sizeof buf, "  total %.2f ms  unaccounted %.2f", b.total() * 1e3,
                              b.unaccounted * 1e3);
                line += buf;
                for (int c = 0; c < kStepScales; ++c) {
                    std::snprintf(buf, sizeof buf, "  %s %.2f", step_scale_name((StepScale)c),
                                  b.cells.scale((StepScale)c) * 1e3);
                    line += buf;
                }
                line += "\n   ";
                for (int p = 0; p < kStepParts; ++p) {
                    const double t = b.cells.part((StepPart)p);
                    if (t <= 0.0) continue;
                    std::snprintf(buf, sizeof buf, " %s %.2f", step_part_name((StepPart)p), t * 1e3);
                    line += buf;
                }
                line += "\n   ";
                for (int p = 0; p < kStepParts; ++p)
                    for (int c = 0; c < kStepScales; ++c) {
                        const double t = b.cells.s[p][c];
                        if (t < 1e-5) continue;
                        std::snprintf(buf, sizeof buf, " %s/%s %.3f", step_part_name((StepPart)p),
                                      step_scale_name((StepScale)c), t * 1e3);
                        line += buf;
                    }
                std::fprintf(stderr, "%s\n", line.c_str());
            }
        }
        static const bool forecast_log = spirula::env("FORECAST_LOG") != nullptr;
        if (forecast_log && (step + 1) % 100 == 0) {
            const EtaForecast e = _forecast.eta(step + 1, _live_splats.load());
            const VramForecast v = _forecast.vram(false);
            const double gib = 1024.0 * 1024.0 * 1024.0;
            std::fprintf(stderr,
                "[forecast] step %d  eta %.1f +- %.1f s (regularizer %.1f)  ours %.3f GiB"
                "  peak %.3f +- %.3f GiB  others %.3f  total %.3f  limit %.3f%s  p_oom %.3f\n",
                step + 1, e.seconds, e.sigma, e.regularizer,
                v.ours / gib,
                v.peak_mean / gib, v.peak_sigma / gib, v.others / gib,
                v.capacity / gib, v.limit / gib,
                v.commit_limited ? " (commit)" : "", v.p_oom);
        }

        if (cb.on_step) {
            TrainerProgress p;
            p.step = step;
            p.total_steps = cfg.num_iterations;
            p.step_latency = latency;
            p.num_splats = engine_get_cur_num_splats();
            p.batch_size = _batch_size;
            p.losses = std::move(losses);
            if (has_val_step) {
                p.has_validation = true;
                p.val_psnr = val_m.psnr;
                p.val_ssim = val_m.ssim;
                p.best_val_psnr = val_tracker.has_best ? val_tracker.best_psnr : val_m.psnr;
                p.best_val_step = val_tracker.has_best ? val_tracker.best_step : completed;
                p.val_has_best = val_tracker.has_best;
                p.val_stale_checks = val_tracker.stale_checks;
                p.early_stopped = early_stopped.load();
            }
            cb.on_step(p);
        }
        if (early_stopped.load()) {
            step = completed;
            break;
        }
    } catch (...) {
        try {
            reap();
        } catch (const std::exception& e) {
            try { log(e.what()); }
            catch (...) { std::fprintf(stderr, "%s\n", e.what()); }
        } catch (...) {
            std::fputs("checkpoint writer failed with a non-standard exception\n", stderr);
        }
        throw;
    }

    {
        std::lock_guard<std::mutex> lk(_time_mutex);
        _end_time = std::chrono::steady_clock::now();
    }
    training_time_s = elapsed_seconds();
    reap();
    // Pool capacities are a monotonic high-water mark, so reading them after
    // the loop gives the training-time peak.
    {
        size_t cap = 0;
        for (const auto& e : engine_get_pool_breakdown()) cap += std::get<2>(e);
        engine_vram_mb = (double)(cap + engine_get_scratch_bytes()) / (1024.0 * 1024.0);
    }
    engine_profile_capture_vram();

    // A final model that scores at least the best is kept: best moves only on
    // a min_delta gain, so the last check can still beat it.
    int save_step = step;
    if ((early_stopped.load() || !stop_requested.load()) && last_val_step == step &&
        cfg.early_stop_restore_best && best_model.step == val_tracker.best_step &&
        val_tracker.best_step < step &&
        !val_tracker.holds_up(val_tracker.last_psnr, val_tracker.last_ssim)) {
        try {
            {
                std::lock_guard<std::mutex> lk(engine_mutex);
                engine_restore_model(best_model);
            }
            save_step = best_model.step;
            _live_splats = engine_get_cur_num_splats();
            char bp[32];
            std::snprintf(bp, sizeof bp, "%.2f", val_tracker.best_psnr);
            log(lfmt(lmsg::val_restored_best, {(long long)val_tracker.best_step, bp}));
        } catch (const std::exception& e) {
            log(lfmt(lmsg::val_restore_failed, {e.what()}));
        }
    }
    best_model = {};

    if (cfg.steps_per_save != 0 && save_on_stop.load()) {
        // A run stopped short is one to continue later, so its save must be resumable;
        // an early stop is finished, and a restored model has no optimizer state of its own.
        save_checkpoint(save_step, cfg.save_full_checkpoint ||
                                       (step < cfg.num_iterations && !early_stopped.load()));
        _final_saved = true;
        log(lfmt(lmsg::checkpoint_saved, {fs::absolute(out_dir).string()}));
    }

    if (_empty_masks > kNamedEmptyMasks)
        log(lfmt(lmsg::warn_masks_empty_total, {(long long)_empty_masks}));
    // Steps THIS run, not cur_step: a resumed run's clock starts here too, and
    // a count that included the checkpoint's steps would not match the time.
    log(lfmt(lmsg::train_finished, {cur_step.load() - start_step,
                                    format_duration(training_time_s)}));
    if (_system.running()) {
        _system.stop();
        log(lfmt(lmsg::perf_log_report, {_perf_dir.string()}));
    }
}

std::string TrainerSession::progress_json() {
    int step = cur_step.load();
    double elapsed = elapsed_seconds();
    double avg = avg_step_latency();
    double eta = eta_seconds();
    const VramForecast v = _forecast.vram(false);
    static const char* const kRisk[] = {"unknown", "low", "medium", "high"};
    std::string tail;
    tail.reserve(320);
    if (v.projected) {
        char vb[160];
        std::snprintf(vb, sizeof vb,
            ", \"vram_peak_bytes\": %.0f, \"vram_peak_sigma\": %.0f, "
            "\"oom_probability\": %.4f, \"oom_risk\": \"%s\"",
            v.peak_mean, v.peak_sigma, v.p_oom, kRisk[(int)v.risk]);
        tail += vb;
    } else {
        tail += ", \"oom_risk\": \"unknown\"";
    }
    if (has_val_metrics.load()) {
        const float vpsnr = last_val_psnr.load();
        const float vssim = last_val_ssim.load();
        const float bpsnr = best_val_psnr.load();
        char vb[128];
        std::snprintf(vb, sizeof vb, ", \"best_val_step\": %d, \"early_stopped\": %s",
                      best_val_step.load(), early_stopped.load() ? "true" : "false");
        tail += vb;
        if (std::isfinite(vpsnr)) {
            std::snprintf(vb, sizeof vb, ", \"val_psnr\": %.4f", vpsnr);
            tail += vb;
        }
        if (std::isfinite(vssim)) {
            std::snprintf(vb, sizeof vb, ", \"val_ssim\": %.4f", vssim);
            tail += vb;
        }
        if (std::isfinite(bpsnr)) {
            std::snprintf(vb, sizeof vb, ", \"best_val_psnr\": %.4f", bpsnr);
            tail += vb;
        }
    } else if (early_stopped.load()) {
        tail += ", \"early_stopped\": true";
    }
    tail += ", \"batch_size\": " + std::to_string(_batch_size.load());
    tail += '}';
    char buf[256];
    if (eta >= 0.0) {
        std::snprintf(buf, sizeof buf,
            "{\"step\": %d, \"total_steps\": %d, \"elapsed_time\": %.3f, "
            "\"eta\": %.3f, \"latency_ms\": %.3f, \"paused\": %s",
            step, cfg.num_iterations, elapsed, eta, avg * 1000.0,
            paused.load() ? "true" : "false");
    } else {
        std::snprintf(buf, sizeof buf,
            "{\"step\": %d, \"total_steps\": %d, \"elapsed_time\": %.3f, "
            "\"eta\": null, \"latency_ms\": null, \"paused\": %s",
            step, cfg.num_iterations, elapsed,
            paused.load() ? "true" : "false");
    }
    return std::string(buf) + tail;
}

ViewerRenderConfig TrainerSession::make_viewer_config() const {
    ViewerRenderConfig vc;
    vc.primitive = cfg.primitive;
    vc.packed = cfg.packed;
    vc.sh_degree_warmup_every = cfg.sh_degree_warmup_every;
    vc.sh_degree = cfg.sh_degree;
    vc.sb_lobes = cfg.sb_lobes;
    vc.refinement_score = true;
    vc.relative_scale = cfg.relative_scale;
    vc.output_median = cfg.mean_median_depth_weight > 0.0f ||
                       cfg.median_depth_normal_reg_weight > 0.0f ||
                       cfg.median_normal_supervision_weight > 0.0f ||
                       cfg.median_render_normal_reg_weight > 0.0f;
    vc.distortion_reg_on = cfg.rgb_distortion_reg != 0.0f ||
                           cfg.depth_distortion_reg != 0.0f ||
                           cfg.normal_distortion_reg != 0.0f;
    const auto color = resolve_color(cfg);
    vc.color_space_on = color.splat_on();
    vc.background_draw_on = train_background_suppression(cfg) != "none";
    // Segments are where background_mode is trained, so a view shows it there.
    vc.background_base_view = has_mask && train_mask_applies_alpha_loss(cfg);
    vc.centers = dsparse::scene_centers(ds);
    vc.center_cameras = ds.num_cameras > 0;
    const auto nav = dsparse::navigation_hint(ds.c2w.data(), ds.num_cameras);
    vc.orbit_navigation = nav.orbit;
    vc.focus_pivot = nav.pivot_focus;
    vc.train_frame_scale = ds.train_frame_scale;
    vc.train_to_normalized = ds.train_to_normalized;
    {
        // train_to_normalized maps the viewer's frame to training's, so the
        // up takes its inverse, as does a dataset point less the centre.
        double A[16];
        dsparse::train_to_normalized_inverse(ds, A);
        double u[3], n = 0.0;
        for (int r = 0; r < 3; r++) {
            u[r] = A[r*4] * scene_up[0] + A[r*4+1] * scene_up[1] + A[r*4+2] * scene_up[2];
            n += u[r] * u[r];
        }
        n = std::sqrt(n);
        if (n > 1e-12)
            for (int r = 0; r < 3; r++) vc.up[r] = (float)(u[r] / n);
        // So x = A3^-1 (p - a) + centre.
        const double* m = A;
        const double det = m[0] * (m[5] * m[10] - m[6] * m[9]) - m[1] * (m[4] * m[10] - m[6] * m[8]) +
                           m[2] * (m[4] * m[9] - m[5] * m[8]);
        if (view_grid && std::fabs(det) > 1e-300) {
            const double inv[9] = {(m[5] * m[10] - m[6] * m[9]) / det, (m[2] * m[9] - m[1] * m[10]) / det,
                                   (m[1] * m[6] - m[2] * m[5]) / det, (m[6] * m[8] - m[4] * m[10]) / det,
                                   (m[0] * m[10] - m[2] * m[8]) / det, (m[2] * m[4] - m[0] * m[6]) / det,
                                   (m[4] * m[9] - m[5] * m[8]) / det, (m[1] * m[8] - m[0] * m[9]) / det,
                                   (m[0] * m[5] - m[1] * m[4]) / det};
            for (int r = 0; r < 3; r++) {
                double t = ds.center[r];
                for (int c = 0; c < 3; c++) {
                    vc.view_grid_from[r * 4 + c] = inv[r * 3 + c];
                    t -= inv[r * 3 + c] * m[c * 4 + 3];
                }
                vc.view_grid_from[r * 4 + 3] = t;
            }
            vc.view_grid = view_grid;
        }
    }
    vc.base_camera_size = viewer_base_camera_size;
    vc.held_out_cameras = dsparse::camera_wire(ds, ds.val_indices);
    return vc;
}

ViewerHooks TrainerSession::make_viewer_hooks() {
    ViewerHooks hooks;
    hooks.engine_mutex = &engine_mutex;
    hooks.current_step = [this] { return cur_step.load(); };
    hooks.set_render_pending = [this](bool v) { render_pending = v; };
    hooks.pause_toggle = [this] {
        bool now = !paused.load();
        paused = now;
        return now;
    };
    hooks.progress_json = [this] { return progress_json(); };
    return hooks;
}



// ===========================================================================
// Eval
// ===========================================================================

namespace {

// Clip to [0,1] and quantize to 8-bit, which is what the saved PNGs hold and
// therefore what the Python LPIPS tool sees.
std::vector<uint8_t> to_png_bytes(const std::vector<float>& rgb) {
    std::vector<uint8_t> out(rgb.size());
    for (size_t i = 0; i < rgb.size(); i++) {
        float v = std::min(std::max(rgb[i], 0.0f), 1.0f);
        out[i] = (uint8_t)std::lround(v * 255.0f);
    }
    return out;
}

// In place: what to_png_bytes stores, read back as eval_lpips.py reads a PNG.
void quantize_8bit(std::vector<float>& rgb) {
    for (float& x : rgb)
        x = (float)std::lround(std::min(std::max(x, 0.0f), 1.0f) * 255.0f) / 255.0f;
}

// A scoring worker's colour-corrected and masked copies, which the metrics and
// then LPIPS reuse across its views; freed with the worker.
struct ScoreScratch {
    std::vector<float> cc, cc_m, alcc, alcc_m, valid_pred, valid_al;
};
ScoreScratch& score_scratch() {
    thread_local ScoreScratch s;
    return s;
}

}  // namespace

// One view rendered at a time. how.device scores it on the GPU too, leaving the
// workers LPIPS and PNGs; otherwise the workers fit, align (the engine taken for
// its GPU half) and score. A score lands in its view's slot, in render order.
void TrainerSession::render_and_score(int64_t sources, const ViewForward& forward,
                                      const ViewScoring& how, ViewScores& out) {
    using ViewJob = EvalViewJob;
    constexpr float kCcEps = 0.5f / 255.0f;
    std::mutex lpips_mu;
    std::atomic<bool> lpips_ok{how.lpips != nullptr};
    const std::vector<std::string> lpips_names =
        how.lpips ? how.lpips->names() : std::vector<std::string>{};
    const bool host_images = how.lpips || how.save_images;
    const bool align = how.aligns(), fit = align || how.wants("cc_");

    // A worker holds its view and up to 7 more RGB images (colour corrected,
    // aligned, and the copies LPIPS scores), beside the view waiting for it.
    const int images = 2 + (fit ? 2 : 0) + (align ? 3 : 0) + (how.lpips ? 2 : 0);
    const int64_t per_worker = how.view_pixels * (int64_t)(12 * images + 12 * 2 + 2);
    const size_t avail = spirula::availableCommitBytes();
    const int64_t budget = avail ? (int64_t)(avail / 2) : ((int64_t)4 << 30);
    int n_workers = (int)std::max(1u, spirula::hardware_threads() / 4u);
    n_workers = (int)std::min<int64_t>(n_workers, std::max<int64_t>(1, budget / per_worker));
    n_workers = std::min<int>(n_workers, 8);
    if (how.device && !host_images) n_workers = 0;

    std::deque<ViewJob> queue;
    std::vector<EvalViewScore>& scores = out.views;
    scores.clear();
    std::mutex qmu, smu;
    std::condition_variable qcv, spacecv;
    bool producing = true;
    std::atomic<bool> worker_failed = false;
    std::exception_ptr worker_error, render_error;

    auto put = [](std::map<std::string, float>& m, const std::string& key, float l1, float psnr,
                  float ssim) {
        m[key + "l1"] = l1;
        m[key + "psnr"] = psnr;
        m[key + "ssim"] = ssim;
    };
    // A mask that keeps every pixel scores as the view does.
    auto store = [&](int64_t index, EvalViewScore&& s, bool full_mask) {
        if (full_mask) {
            const std::map<std::string, float> whole = s.metrics;
            for (const auto& [k, v] : whole) s.metrics["masked_" + k] = v;
        }
        {
            std::lock_guard<std::mutex> lk(smu);
            if ((size_t)index >= scores.size()) scores.resize((size_t)index + 1);
            scores[(size_t)index] = std::move(s);
        }
        if (how.on_view) how.on_view();
    };

    // L1/PSNR/SSIM of the requested variants, on the host.
    auto score_on_host = [&](ViewJob& j, std::map<std::string, float>& metrics) {
        const int64_t px = (int64_t)j.H * j.W, n = px * j.C;
        const float* g = j.gt.data();
        const uint8_t* m = j.mask.empty() || j.full_mask ? nullptr : j.mask.data();
        const bool rgb = j.C == 3, cc_on = rgb && how.wants("cc_"), al_on = rgb && align;
        ScoreScratch& sc = score_scratch();
        std::vector<float>&cc = sc.cc, &cc_m = sc.cc_m, &alcc = sc.alcc, &alcc_m = sc.alcc_m;
        // A variant is scored over the view, and over the mask from `img_m`.
        struct Variant { const char* prefix; const float* img; const float* img_m; };
        std::vector<Variant> vars;
        if (how.wants("")) vars.push_back({"", j.pred.data(), j.pred.data()});
        // The alignment's flow is fitted on the colour-corrected render, the
        // fit that leaves the mask out when the view has one.
        if (cc_on || (al_on && !m)) color_correct_into(j.pred.data(), g, px, 3, cc);
        if (m && (cc_on || al_on)) color_correct_into(j.pred.data(), g, px, 3, cc_m, 5, kCcEps, m);
        if (cc_on) vars.push_back({"cc_", cc.data(), m ? cc_m.data() : nullptr});
        if (al_on) {
            j.al.resize((size_t)n);
#ifndef SS_BACKEND_VULKAN
            // CUDA's current device is per thread, and this is a worker's.
            if (!backend::device_bind())
                throw std::runtime_error("eval: the selected GPU is not usable on a scoring thread");
#endif
            {
                std::lock_guard<std::mutex> lk(engine_mutex);
                engine_calib_warp_align(g, (m ? cc_m : cc).data(), j.pred.data(), m, j.intrins,
                                        j.H, j.W, j.al.data());
                if (const char* err = backend::last_error())
                    throw std::runtime_error(std::string("GPU backend error: ") + err);
            }
            for (float& x : j.al) x = std::min(std::max(x, 0.0f), 1.0f);
            if (how.wants("al_")) vars.push_back({"al_", j.al.data(), j.al.data()});
            if (how.wants("alcc_")) {
                color_correct_into(j.al.data(), g, px, 3, alcc);
                if (m) color_correct_into(j.al.data(), g, px, 3, alcc_m, 5, kCcEps, m);
                vars.push_back({"alcc_", alcc.data(), m ? alcc_m.data() : nullptr});
            }
        }
        auto score_all = [&](const std::string& masked, const uint8_t* mask) {
            std::vector<const float*> imgs;
            for (const Variant& v : vars) imgs.push_back(mask ? v.img_m : v.img);
            const std::vector<float> ssim = image_ssim(g, imgs, j.H, j.W, j.C, mask);
            for (size_t k = 0; k < vars.size(); ++k)
                put(metrics, masked + vars[k].prefix, image_l1(g, imgs[k], n, mask, j.C),
                    image_psnr(g, imgs[k], n, mask, j.C), ssim[k]);
        };
        score_all("", nullptr);
        if (m) score_all("masked_", m);
    };

    // LPIPS of every variant, on the 8-bit images, as eval_lpips.py and 3DGS's
    // metrics.py score them: bonsai's float renders averaged 1.8% (alex) /
    // 0.9% (vgg) higher, the size of what LPIPS gets compared on.
    auto score_lpips = [&](ViewJob& j, std::map<std::string, float>& metrics) {
        const int64_t px = (int64_t)j.H * j.W, n = px * j.C;
        const float* g = j.gt.data();
        const uint8_t* m = j.mask.empty() || j.full_mask ? nullptr : j.mask.data();
        ScoreScratch& sc = score_scratch();
        std::vector<float>&cc = sc.cc, &cc_m = sc.cc_m, &alcc = sc.alcc, &alcc_m = sc.alcc_m,
                           &valid_pred = sc.valid_pred, &valid_al = sc.valid_al;
        quantize_8bit(j.gt);
        quantize_8bit(j.pred);
        try {
            if (j.C != 3) throw std::runtime_error("LPIPS needs RGB views");
            // Colour corrected anew from the 8-bit render, as eval_lpips.py
            // does; a masked copy takes the GT where the mask clears.
            auto masked_copy = [&](std::vector<float>& dst, const float* src) {
                if (dst.data() != src) dst.assign(src, src + n);
                for (int64_t p = 0; p < px; ++p)
                    if (!m[p]) std::copy(g + p * 3, g + p * 3 + 3, dst.data() + p * 3);
            };
            color_correct_into(j.pred.data(), g, px, 3, cc);
            std::vector<const float*> preds{j.pred.data(), cc.data()};
            std::vector<std::string> keys{"", "cc_"};
            if (m) {
                masked_copy(valid_pred, j.pred.data());
                color_correct_into(j.pred.data(), g, px, 3, cc_m, 5, kCcEps, m);
                masked_copy(cc_m, cc_m.data());
                preds.insert(preds.end(), {valid_pred.data(), cc_m.data()});
                keys.insert(keys.end(), {"masked_", "masked_cc_"});
            }
            if (!j.al.empty()) {
                quantize_8bit(j.al);
                color_correct_into(j.al.data(), g, px, 3, alcc);
                preds.insert(preds.end(), {j.al.data(), alcc.data()});
                keys.insert(keys.end(), {"al_", "alcc_"});
                if (m) {
                    masked_copy(valid_al, j.al.data());
                    color_correct_into(j.al.data(), g, px, 3, alcc_m, 5, kCcEps, m);
                    masked_copy(alcc_m, alcc_m.data());
                    preds.insert(preds.end(), {valid_al.data(), alcc_m.data()});
                    keys.insert(keys.end(), {"masked_al_", "masked_alcc_"});
                }
            }
            std::lock_guard<std::mutex> lk(lpips_mu);
            const std::vector<std::vector<float>> got = how.lpips->score(g, preds, j.W, j.H);
            for (size_t a = 0; a < got.size() && a < lpips_names.size(); ++a)
                for (size_t k = 0; k < keys.size(); ++k)
                    metrics[keys[k] + lpips_names[a]] = got[a][k];
        } catch (const std::exception& e) {
            if (lpips_ok.exchange(false))
                log(lfmt(lmsg::eval_lpips_failed, {std::string(e.what())}));
        }
    };

    auto score_view = [&](ViewJob& j) {
        EvalViewScore s;
        s.filled = true;
        if (j.scored) s.metrics = std::move(j.metrics);
        else score_on_host(j, s.metrics);
        if (lpips_ok.load()) score_lpips(j, s.metrics);
        if (how.save_images) {
            char nm[64];
            auto png = [&](const char* kind, const std::vector<float>& img) {
                std::snprintf(nm, sizeof nm, "eval-%s-%05d.png", kind,
                              (int)j.index);
                std::vector<uint8_t> bytes = to_png_bytes(img);
                const fs::path path = out_dir / nm;
                if (!stbi_write_png(path.string().c_str(), j.W, j.H, j.C,
                                    bytes.data(), j.W * j.C))
                    throw std::runtime_error("cannot write " + path.string());
            };
            // Both sides, and 8-bit: what LPIPS scores, so the pair rescores
            // from the files alone (reference/python/eval_lpips.py).
            png("gt", j.gt);
            png("render", j.pred);
            if (!j.mask.empty()) {
                std::vector<float> mask_rgb(j.mask.size() * j.C);
                for (size_t i = 0; i < mask_rgb.size(); ++i)
                    mask_rgb[i] = j.mask[i / j.C] ? 1.0f : 0.0f;
                png("mask", mask_rgb);
            }
        }
        store(j.index, std::move(s), j.full_mask);
    };

    std::vector<std::thread> workers;
    for (int t = 0; t < n_workers; t++) {
        workers.emplace_back([&] {
            // Threads inside the metrics would oversubscribe against the pool;
            // the per-view work is already the coarser and cheaper split.
#ifdef _OPENMP
            omp_set_num_threads(std::max(1, (int)spirula::hardware_threads() / n_workers));
#endif
            for (;;) {
                ViewJob job;
                {
                    std::unique_lock<std::mutex> lk(qmu);
                    qcv.wait(lk, [&] { return !queue.empty() || !producing; });
                    if (queue.empty()) return;
                    job = std::move(queue.front());
                    queue.pop_front();
                }
                spacecv.notify_one();
                try {
                    score_view(job);
                } catch (...) {
                    {
                        std::lock_guard<std::mutex> lk(smu);
                        if (!worker_error) worker_error = std::current_exception();
                    }
                    worker_failed = true;
                    spacecv.notify_all();
                    return;
                }
            }
        });
    }

    // One view waiting is enough to keep the workers fed; more would only hold
    // their images. False when scoring has to stop.
    auto enqueue = [&](ViewJob&& job) {
        {
            std::unique_lock<std::mutex> lk(qmu);
            spacecv.wait(lk, [&] {
                return queue.empty() || worker_failed.load() || stop_requested.load();
            });
            if (worker_failed.load() || stop_requested.load()) return false;
            queue.push_back(std::move(job));
        }
        qcv.notify_one();
        return true;
    };

    int64_t next_slot = 0;
    bool stopped = false;

    try {
        // A source whose faces differ in size renders one pass per size.
        int64_t i = 0;
        int pass = 0, passes = 1;
        while (i < sources && !stopped) {
            if (stop_requested.load() || worker_failed.load()) break;
            int64_t H = 0, W = 0, B = 0, Cc = 0;
            std::vector<float> gt, render, intrins;
            std::vector<uint8_t> mask;
            std::vector<EngineScoredView> scored;
            {
                std::lock_guard<std::mutex> lk(engine_mutex);
                const int n_view = forward(i, pass, &passes);
                if (const char* err = backend::last_error())
                    throw std::runtime_error(std::string("GPU backend error: ") + err);
                if (n_view == 0) break;
                if (how.prefetch && pass + 1 >= passes && i + 1 < sources) how.prefetch(i + 1);
                if (how.device) {
                    EngineScoreConfig sc;
                    sc.variants = how.variants;
                    sc.images = host_images;
                    scored = engine_score_views(sc);
                    if (const char* err = backend::last_error())
                        throw std::runtime_error(std::string("GPU backend error: ") + err);
                } else {
                    auto shape = engine_get_render_rgb_shape();
                    B = std::get<0>(shape); H = std::get<1>(shape);
                    W = std::get<2>(shape); Cc = std::get<3>(shape);
                    const int64_t npx = B * H * W * Cc;
                    render.resize((size_t)npx);
                    gt.resize((size_t)npx);
                    engine_copy_render_to_host(BufferView<4>(render.data(), 4, {B, H, W, Cc}),
                                               {}, {}, {}, {});
                    engine_copy_gt_rgb_to_host(BufferView<4>(gt.data(), 4, {B, H, W, Cc}));
                    // Bit 0 of the decoded mask: the pixels whose colour trains.
                    auto ms = engine_get_gt_alpha_shape();
                    const int64_t mh = std::get<1>(ms), mw = std::get<2>(ms);
                    if (std::get<0>(ms) == B && mh > 0 && mw > 0) {
                        std::vector<uint8_t> source((size_t)(B * mh * mw));
                        engine_copy_gt_alpha_to_host(
                            BufferView<4>(source.data(), 1, {B, mh, mw, 1}));
                        mask.resize((size_t)(B * H * W));
                        for (int64_t b = 0; b < B; ++b)
                            for (int64_t y = 0; y < H; ++y)
                                for (int64_t x = 0; x < W; ++x) {
                                    const int64_t sy = std::min((2 * y + 1) * mh / (2 * H), mh - 1);
                                    const int64_t sx = std::min((2 * x + 1) * mw / (2 * W), mw - 1);
                                    mask[(b*H+y)*W+x] = source[(b*mh+sy)*mw+sx] & 1;
                                }
                    }
                    if (align) {
                        intrins.resize((size_t)B * 4);
                        engine_copy_camera_intrins_to_host(intrins.data());
                    }
                }
            }

            for (EngineScoredView& sv : scored) {
                const int64_t slot = next_slot++;
                if (sv.skip) continue;
                ViewJob job;
                job.index = slot;
                job.H = sv.H; job.W = sv.W; job.C = 3;
                job.full_mask = sv.full_mask;
                job.scored = true;
                for (const EngineScoredView::Variant& v : sv.variants) {
                    put(job.metrics, v.prefix, v.whole.l1, v.whole.psnr, v.whole.ssim);
                    if (sv.masked)
                        put(job.metrics, "masked_" + v.prefix, v.masked.l1, v.masked.psnr,
                            v.masked.ssim);
                }
                if (!host_images) {
                    EvalViewScore s;
                    s.filled = true;
                    s.metrics = std::move(job.metrics);
                    store(slot, std::move(s), job.full_mask);
                    continue;
                }
                job.gt = std::move(sv.gt);
                job.pred = std::move(sv.pred);
                job.al = std::move(sv.al);
                job.mask = std::move(sv.mask);
                if (!enqueue(std::move(job))) {
                    stopped = true;
                    break;
                }
            }

            // Per POST-split view inside the batch (K faces of one input image).
            const int64_t view_px = H * W * Cc;
            for (int64_t v = 0; v < B && !stopped; v++) {
                ViewJob job;
                job.index = next_slot++;
                job.H = (int)H; job.W = (int)W; job.C = (int)Cc;
                if (B == 1) {
                    job.gt = std::move(gt);
                    job.pred = std::move(render);
                    job.mask = std::move(mask);
                } else {
                    job.gt.assign(gt.begin() + (size_t)(v * view_px),
                                  gt.begin() + (size_t)((v + 1) * view_px));
                    job.pred.assign(render.begin() + (size_t)(v * view_px),
                                    render.begin() + (size_t)((v + 1) * view_px));
                    if (!mask.empty())
                        job.mask.assign(mask.begin() + (size_t)(v * H * W),
                                        mask.begin() + (size_t)((v + 1) * H * W));
                }
                if (!job.mask.empty()) {
                    const int64_t kept = std::count(job.mask.begin(), job.mask.end(), (uint8_t)1);
                    if (kept == 0) continue;
                    job.full_mask = kept == H * W;
                }
                for (float& x : job.pred) x = std::min(std::max(x, 0.0f), 1.0f);
                if (!intrins.empty()) std::copy_n(&intrins[(size_t)v * 4], 4, job.intrins);
                if (!enqueue(std::move(job))) stopped = true;
            }
            if (++pass >= passes) pass = 0, passes = 1, ++i;
        }
    } catch (...) {
        render_error = std::current_exception();
    }

    {
        std::lock_guard<std::mutex> lk(qmu);
        producing = false;
    }
    qcv.notify_all();
    for (auto& t : workers) t.join();
    if (render_error) std::rethrow_exception(render_error);
    if (worker_error) std::rethrow_exception(worker_error);
    out.lpips_ok = lpips_ok.load();
}

void TrainerSession::eval(const std::function<void(const EvalProgress&)>& on_progress) {
    // eval_mode "all" trains on every frame, so nothing is held out.
    if (cfg.eval_mode == "all") return;

    // Re-parse the held-out side of the split over all frames, so its
    // normalization exactly matches the images training saw.
    DatasetParserConfig pcfg;
    pcfg.recon_dir            = cfg.colmap_recon_dir;
    pcfg.seed_pointcloud      = parser_seed(cfg.seed_pointcloud);
    pcfg.image_dir            = cfg.image_dir;
    pcfg.mask_dir             = cfg.mask_dir;
    pcfg.depth_dir            = cfg.depth_dir;
    pcfg.normal_dir           = cfg.normal_dir;
    pcfg.validation_fraction  = 0.0f;      // no early-stop holdout inside eval
    pcfg.eval_mode            = cfg.eval_mode;
    pcfg.eval_interval        = cfg.eval_interval;
    pcfg.train_split_fraction = cfg.train_split_fraction;
    pcfg.outlier_threshold    = cfg.outlier_threshold;
    // The mode `auto` resolved to for training, so eval cannot decide differently.
    pcfg.center_mode          = ds.center_mode;
    pcfg.exif_orientation     = cfg.exif_orientation;
    pcfg.orientation_method   = cfg.orientation_method;
    pcfg.center_method        = cfg.center_method;
    pcfg.auto_scale_poses     = cfg.auto_scale_poses;
    pcfg.probe_image_size        = probe_image_size;
    pcfg.train_resolution_divisor = cfg.train_resolution_divisor;
    pcfg.max_resolution = cfg.max_resolution;
    pcfg.downscale_rounding_mode = cfg.downscale_rounding_mode;
    pcfg.metashape_xml           = cfg.metashape_xml;
    pcfg.metashape_ply           = cfg.metashape_ply;
    pcfg.metashape_psx           = cfg.metashape_psx;
    pcfg.split                   = "eval";

    ParsedDataset eds = parse_dataset(cfg.data, pcfg, cfg.data_format);
    apply_partition_config(eds);
    if (eds.num_cameras == 0) {
        log(lmsg::eval_split_empty.get());
        return;
    }
    // Same world scaling training applied, so the cameras line up with the
    // trained splats.
    if (cfg.relative_scale.has_value()) {
        float rs = *cfg.relative_scale;
        for (int64_t i = 0; i < eds.num_cameras; i++)
            for (int r = 0; r < 3; r++) eds.c2w[i*12 + r*4 + 3] *= rs;
    }
    // A split view scores as its whole image unless eval_on_faces, so scores
    // compare across split settings. Faces are uniform whatever the run trains
    // with: eval renders one pass per image.
    PostSplitCameras epost = bake_post_split(
        eds, cfg.eval_on_faces && cfg.warp_to_pinhole,
        cfg.eval_on_faces && cfg.warp_spherical_to_pinhole,
        WarpFaceFit::Uniform, cfg.warp_back_face);

    const std::vector<uint8_t> eval_alpha = probe_alpha_masks(eds.image_filenames);
    bool eval_masks =
        (!eds.mask_filenames.empty() || !eval_alpha.empty()) && train_mask_enabled(cfg);
    // Outside the region nothing trained, as in training's own masks.
    if (apply_region_masks(eds, eval_masks, out_dir / "roi_masks_eval")) eval_masks = true;
    const DataManagerConfig dm = scoring_dm_config(eval_masks || epost.any_fov_mask, eval_alpha,
                                                   eds.exif_quarter_turns);
    std::vector<int32_t> all_idx((size_t)eds.num_cameras);
    std::iota(all_idx.begin(), all_idx.end(), 0);

    {
        std::lock_guard<std::mutex> lk(engine_mutex);
        engine_setup_data_manager(
            dm, eds.camera_models, eds.camera_distortions,
            eds.image_filenames,
            eval_masks ? eds.mask_filenames : std::vector<std::string>{}, {}, {},
            eds.widths, eds.heights,
            epost.any_warp ? epost.K_per_camera : std::vector<int32_t>{},
            epost.any_warp ? epost.post_offsets : std::vector<int32_t>{},
            epost.viewmats, epost.intrins, epost.dist_coeffs,
            epost.any_warp ? epost.post_widths : std::vector<int32_t>{},
            epost.any_warp ? epost.post_heights : std::vector<int32_t>{},
            epost.any_warp ? epost.face_axes : std::vector<float>{},
            epost.input_intrins, epost.input_dist_coeffs,
            epost.redistort_models, epost.redistort_params,
            all_idx, {});
    }

    log(lfmt(lmsg::eval_views, {(long long)epost.n_post}));
    if (on_progress) on_progress({0, epost.n_post});

    // On the inference layer's device, which takes one view at a time. A
    // failure drops LPIPS from metrics.json and keeps everything else.
    std::unique_ptr<LpipsScorer> lpips;
    if (lpips_wanted(cfg) && lpips_hooks().open) {
        try {
            lpips = lpips_hooks().open(cfg);
        } catch (const std::exception& e) {
            lpips.reset();
            log(lfmt(lmsg::eval_lpips_failed, {std::string(e.what())}));
        }
    }
    ViewScoring how;
    how.variants = {"", "cc_"};
    if (cfg.eval_align.value_or(cfg.use_calib_warp)) how.variants.insert(how.variants.end(), {"al_", "alcc_"});
    how.lpips = lpips.get();
    how.save_images = cfg.save_eval_images;
    how.view_pixels = 1;
    for (int64_t i = 0; i < epost.n_post; i++)
        how.view_pixels = std::max(how.view_pixels, (int64_t)epost.post_widths[(size_t)i] *
                                                        epost.post_heights[(size_t)i]);
    how.device = scores_on_device(how, eval_masks || epost.any_fov_mask, false);
    how.prefetch = [](int64_t i) { engine_prefetch_eval_view((int)i); };
    int64_t completed = 0;
    std::mutex progress_mu;
    how.on_view = [&] {
        if (!on_progress) return;
        std::lock_guard<std::mutex> lk(progress_mu);
        on_progress({++completed, epost.n_post});
    };
    ViewScores scored;
    const int sh_deg = cfg.sh_degree;
    render_and_score(eds.num_cameras, [&](int64_t i, int, int* passes) {
        *passes = 1;
        return engine_eval_forward((int)i, cfg.primitive, sh_deg, cfg.packed);
    }, how, scored);
    lpips.reset();
    // LPIPS that failed on a view is dropped from every view.
    std::map<std::string, std::vector<float>> per_image;
    for (const EvalViewScore& v : scored.views) {
        if (!v.filled) continue;
        for (const auto& [k, x] : v.metrics)
            if (scored.lpips_ok || k.find("lpips") == std::string::npos) per_image[k].push_back(x);
    }

    if (per_image.empty()) {
        log(lmsg::eval_no_views.get());
        return;
    }

    std::map<std::string, float> avg;
    for (const auto& [k, v] : per_image) {
        double s = 0.0;
        for (float x : v) s += x;
        avg[k] = (float)(s / (double)v.size());
        log("  " + k + ": " + std::to_string(avg[k]));
    }

    // metrics.json: per-image lists plus avg_* scalars, the shape
    // reference/python/benchmark.py reads back.
    std::ofstream mf((out_dir / "metrics.json").string());
    if (!mf) throw std::runtime_error("cannot write metrics.json");
    mf << "{\n";
    bool first = true;
    for (const auto& [k, v] : per_image) {
        mf << (first ? "" : ",\n") << "    \"" << k << "\": [";
        for (size_t i = 0; i < v.size(); i++)
            mf << (i ? ", " : "") << v[i];
        mf << "]";
        first = false;
    }
    for (const auto& [k, v] : avg)
        mf << ",\n    \"avg_" << k << "\": " << v;
    mf << ",\n    \"num_eval_images\": " << per_image.begin()->second.size();
    // Per-run training stats: a benchmark launches each scene as its own
    // process, so metrics.json is the only place it can read these.
    mf << ",\n    \"training_time\": " << training_time_s;
    mf << ",\n    \"engine_vram\": " << engine_vram_mb;
    mf << "\n}\n";
    log(lfmt(lmsg::eval_metrics_written, {(out_dir / "metrics.json").string()}));
    // Eval renders at full resolution and can push the pool past its
    // training-time mark, so re-capture over train()'s snapshot.
    engine_profile_capture_vram();
}

}  // namespace spirula
