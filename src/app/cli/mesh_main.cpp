// mesh_main.cpp -- standalone mesh-extraction CLI.
//
//     spirula-mesh <checkpoint> [--data <dir>] [--format ply,glb]
//                 [--color none,vertex,texture] [--flag value ...]
//
// <checkpoint> is a run directory (containing config.json and a step-*.ckpt/
// folder), a *.ckpt directory, or a splat.ply file directly. The dataset
// (for camera-based occupancy + colors) defaults to config.json's `data`;
// pass --no-data to mesh from Gaussian densities only.
//
// It loads the un-activated Gaussians from the checkpoint PLY, parses the
// dataset with the same C++ parsers the CLI trainer uses, and calls
// meshing::generate_mesh (Meshing.h) for the heavy lifting.

#include "app/RunReport.h"
#include "app/Tools.h"

#include "backend/api/BackendRuntime.h"
#include "checkpoint/SplatPly.h"
#include "mesh/GroundSplit.h"
#include "mesh/Meshing.h"
#include "app/MeshPreviewFile.h"
#include "mesh/MeshCheck.h"
#include "mesh/MeshImport.h"
#include "core/Camera.h"
#include "core/HostMemory.h"
#include "data/DatasetParser.h"
#include "data/ImageProbe.h"
#include "data/Json.h"
#include "data/SceneTransform.h"
#include "external/stb_image.h"
#include "i18n/catalog/Cli.h"
#include "mesh/MeshLog.h"
#ifdef SS_TOOL_SAM
#include "app/FrameLook.h"
#include "app/cli/ModelLicense.h"
#include "sam/Masking.h"
#endif

#include <algorithm>
#include <chrono>
#include <cmath>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace cmsg = spirula::i18n::msg::cli;
namespace mmsg = spirula::i18n::msg::mesh;
namespace mlog = meshing::mlog;
using spirula::i18n::format;

namespace {

// ===========================================================================
// Camera loading via the CLI trainer's dataset parsers
// ===========================================================================

struct MeshCameras {
    std::vector<float>   positions;    // [C*3] camera centers, splat frame
    std::vector<float>   viewmats;     // [C*16] world->cam, engine convention
    std::vector<float>   intrins;      // [C*4]
    std::vector<float>   dist_coeffs;  // [C*8]
    std::vector<int32_t> widths, heights;
    std::vector<int32_t> models;       // [C] CameraModelType
    std::vector<int32_t> distortions;  // [C] CameraDistortionType
    std::string          model;        // the distinct models, for the log
    std::vector<std::string> images, image_rel;   // [C], filled when ground is asked for
    std::vector<char> resampled;             // [C] ParsedDataset::redistort applied
    std::vector<std::string> ground_masks;   // [C], "" for none
    std::vector<std::string> train_masks;    // [C], "" for none: where they ignore, no vote
    bool flip_train_masks = false;
    int64_t num() const { return (int64_t)widths.size(); }
};

MeshCameras load_cameras(const JsonValue& run_cfg, const fs::path& run_dir,
                         const std::string& data_dir,
                         const std::string& data_format_override, bool ground) {
    DatasetParserConfig pcfg;
    std::string data_format = data_format_override;
    // config.json is flat: one key per training flag, spelled as the flag is.
    auto dp_str = [&](const char* key, const std::string& def) {
        const JsonValue* v = run_cfg.find(key);
        return (v && !v->is_null()) ? v->as_string() : def;
    };
    pcfg.recon_dir  = dp_str("colmap_recon_dir", "");
    pcfg.image_dir  = dp_str("image_dir", "images");
    pcfg.mask_dir   = dp_str("mask_dir", "masks");
    pcfg.metashape_xml = dp_str("metashape_xml", "");
    pcfg.metashape_ply = dp_str("metashape_ply", "");
    pcfg.metashape_psx = dp_str("metashape_psx", "");
    pcfg.downscale_rounding_mode = dp_str("downscale_rounding_mode", "floor");
    // The run's own centre: measuring again would see neither its seed cloud
    // nor its outlier-free cameras, and lands elsewhere.
    std::array<double, 3> center;
    std::string center_mode;
    if (!run_dir.empty() &&
        spirula::read_scene_centering_json((run_dir / "scene_transform.json").string(),
                                           center_mode, center.data())) {
        pcfg.center_mode = center_mode;
        pcfg.center = center;
    } else {
        pcfg.center_mode = dp_str("scene_center", "none");
    }
    pcfg.probe_image_size = probe_image_size;
    {
        const JsonValue* v = run_cfg.find("train_resolution_divisor");
        if (v && v->type == JsonValue::Type::Number)
            pcfg.train_resolution_divisor = (float)v->as_double(0.0);
        const JsonValue* cap = run_cfg.find("max_resolution");
        if (cap && cap->type == JsonValue::Type::Number)
            pcfg.max_resolution = (int)cap->as_double(0.0);
        const JsonValue* t = run_cfg.find("scene_center_threshold");
        if (t && t->type == JsonValue::Type::Number)
            pcfg.center_auto_threshold = (float)t->as_double(20.0);
        const JsonValue* fmt = run_cfg.find("data_format");
        if (data_format.empty() && fmt && !fmt->is_null()) data_format = fmt->as_string();
    }
    // Use every parsed frame (train + would-be eval): more cameras only make
    // the visual-hull occupancy and the bake better.
    pcfg.eval_mode = "all";
    pcfg.validation_fraction = 0.0f;

    ParsedDataset ds = parse_dataset(data_dir, pcfg, data_format);
    const int64_t C = ds.num_cameras;
    if (C == 0) throw std::runtime_error("dataset has no cameras: " + data_dir);

    // relative_scale: splats live in a frame scaled by this;
    // scale the c2w translations to match before inverting.
    float rel = 1.0f;
    if (const JsonValue* rs = run_cfg.find("relative_scale"))
        if (rs->type == JsonValue::Type::Number) rel = (float)rs->as_double(1.0);
    if (rel != 1.0f)
        for (int64_t i = 0; i < C; ++i)
            for (int r = 0; r < 3; ++r)
                ds.c2w[i*12 + r*4 + 3] *= rel;

    // Engine-convention world->cam (Y/Z flip + inverse) via the identity
    // (no-warp) post-split bake -- the same algebra the trainer uses.
    PostSplitCameras post = bake_post_split(ds, false, false);
    if (post.n_post != C)
        throw std::runtime_error("unexpected camera split in mesh CLI");

    MeshCameras out;
    out.viewmats = std::move(post.viewmats);
    out.intrins = std::move(post.intrins);
    out.dist_coeffs = std::move(post.dist_coeffs);
    out.widths = std::move(post.post_widths);
    out.heights = std::move(post.post_heights);
    out.models = std::move(post.post_models);
    out.distortions = std::move(post.post_distortions);
    out.positions.resize(C * 3);
    for (int64_t i = 0; i < C; ++i)
        for (int r = 0; r < 3; ++r)
            out.positions[i*3 + r] = ds.c2w[i*12 + r*4 + 3];

    out.model = meshing::camera_models_summary(out.models.data(), (int)C);
    if (ground) {
        const std::string image_root = (fs::path(data_dir) / pcfg.image_dir).string();
        out.images = ds.image_filenames;
        out.images.resize((size_t)C);
        out.image_rel.resize((size_t)C);
        for (int64_t i = 0; i < C; ++i) {
            const std::string& img = out.images[(size_t)i];
            out.image_rel[(size_t)i] = dsparse::relative_under(img, image_root);
            if (out.image_rel[(size_t)i].empty())
                out.image_rel[(size_t)i] = fs::path(img).filename().string();
        }
        out.train_masks = ds.mask_filenames;
        out.train_masks.resize((size_t)C);
        const JsonValue* flip = run_cfg.find("flip_mask");
        out.flip_train_masks = flip && flip->type == JsonValue::Type::Bool && flip->as_bool();
        out.resampled.assign((size_t)C, 0);
        for (size_t i = 0; i < ds.redistort.size() && i < (size_t)C; ++i)
            out.resampled[i] = ds.redistort[i].source_model >= 0;
    }
    return out;
}

// Each camera's mask in `dir`; none for a resampled image, which no longer lines up.
void find_ground_masks(MeshCameras& cams, const std::string& dir) {
    cams.ground_masks = dsparse::find_aux_files(dir, cams.image_rel, "mask");
    for (size_t i = 0; i < cams.resampled.size(); ++i)
        if (cams.resampled[i]) cams.ground_masks[i].clear();
}

#ifdef SS_TOOL_SAM
// SAM's mask of `prompt` for each camera's image, written to `dir` the way
// --ground-masks finds it: prompted pixels black, the rest white.
void write_ground_masks(const MeshCameras& cams, const std::string& prompt,
                        const std::string& model, const std::string& detector,
                        const fs::path& dir) {
    if (!app::require_model_license(model)) throw std::runtime_error("--ground-model: no licence");
    sam::MaskOptions mo;
    mo.model = model;
    mo.detector = detector;
    mo.text = prompt;
    mo.video = false;          // dataset images are not a sequence
    mo.dilate_ratio = 0.0f;    // the default margin would grow the ground up every object
    sam::Masker masker;
    std::string error;
    if (!masker.init(mo, error)) throw std::runtime_error(error);
    mlog::out(mlog::Stage::Ground, mmsg::ground_masking,
              {(long long)cams.images.size(), prompt, dir.string()});
    const auto t0 = std::chrono::steady_clock::now();
    for (size_t i = 0; i < cams.images.size(); ++i) {
        if (cams.resampled[i]) continue;
        sfm::ExifTransform turn;
        nn::Image img = app::load_upright(cams.images[i], "", std::nullopt, {}, turn);
        if (img.empty()) continue;
        sam::Mask mask;
        if (!masker.run(img, mask, nullptr)) throw std::runtime_error(masker.lastError());
        app::turn_pixels(app::inverse_turn(turn), 1, mask.data, mask.width, mask.height);
        const fs::path rel = fs::path(cams.image_rel[i]);
        const fs::path path = dir / rel.parent_path() / (rel.stem().string() + ".png");
        std::error_code ec;
        fs::create_directories(path.parent_path(), ec);
        if (!sam::save_mask_png(mask, path.string()))
            throw std::runtime_error("cannot write " + path.string());
    }
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    mlog::out(mlog::Stage::Ground, mmsg::ground_masked,
              {(long long)cams.images.size(), std::lround(secs)});
}
#endif

// `path` as one byte per pixel at w x h, nearest sample; empty when unreadable.
std::vector<uint8_t> read_gray_at(const std::string& path, int w, int h) {
    int mw = 0, mh = 0, ch = 0;
    stbi_uc* img = path.empty() ? nullptr : stbi_load(path.c_str(), &mw, &mh, &ch, 1);
    if (!img) return {};
    std::vector<uint8_t> out((size_t)w * h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const int sx = std::min(mw - 1, (int)((int64_t)x * mw / w));
            const int sy = std::min(mh - 1, (int)((int64_t)y * mh / h));
            out[(size_t)y * w + x] = img[(size_t)sy * mw + sx];
        }
    stbi_image_free(img);
    return out;
}

// Camera `c`'s ground labels at w x h: black in its ground mask is ground, and
// what its training mask ignores (the operator, say) casts no vote.
bool read_ground_labels(const MeshCameras& cams, int c, int w, int h,
                        std::vector<uint8_t>& out) {
    if (c < 0 || (size_t)c >= cams.ground_masks.size()) return false;
    out = read_gray_at(cams.ground_masks[(size_t)c], w, h);
    if (out.empty()) return false;
    for (uint8_t& v : out) v = v < 128 ? meshing::kGroundYes : meshing::kGroundNo;
    // Training masks: 0 ignore, 128 segment, 255 keep; flipped, nonzero removes.
    const std::vector<uint8_t> train = read_gray_at(cams.train_masks[(size_t)c], w, h);
    for (size_t i = 0; i < train.size(); ++i)
        if (cams.flip_train_masks ? train[i] != 0 : train[i] < 64) out[i] = meshing::kGroundUnknown;
    return true;
}

// ===========================================================================
// Flags
// ===========================================================================

struct Options {
    std::string checkpoint;
    std::string data;
    bool no_data = false;
    std::string output;                 // base path (extension optional)
    std::string format = "ply";
    std::string color = "vertex";       // a list of none/vertex/texture
    std::string data_format;            // "" = config/auto
    std::string ground_masks;
    std::string ground_prompt, ground_model, ground_detector;
    // Canonical selector passed by GUI children; empty uses shared precedence.
    std::string device;
    std::optional<float> iso;           // default depends on cameras
    std::string progress_dir;           // app/RunReport.h, for the GUI
    meshing::MeshingConfig m;           // remaining knobs live here
};

// One row of `--help`: the flag with its value syntax on the left, the
// sentence for it on the right. The flag is an identifier and stays as it is;
// only the sentence is translated -- and a translated sentence runs longer
// than the English one more often than not, so each of its lines is laid out
// at the same column rather than assumed to fit beside the flag.
void help_row(const char* flags, const std::string& text) {
    constexpr int kCol = 26;
    std::string left = std::string("  ") + flags;
    if ((int)left.size() >= kCol) {
        std::printf("%s\n", left.c_str());
        left.clear();
    }
    left.resize(kCol, ' ');
    size_t at = 0;
    while (at <= text.size()) {
        const size_t nl = text.find('\n', at);
        const std::string line =
            text.substr(at, nl == std::string::npos ? nl : nl - at);
        std::printf("%s%s\n", left.c_str(), line.c_str());
        left.assign(kCol, ' ');
        if (nl == std::string::npos) break;
        at = nl + 1;
    }
}

void help_row(const char* flags, const spirula::i18n::Msg& m) {
    help_row(flags, std::string(m.get()));
}
void help_row(const char* flags, const spirula::i18n::Msg& m,
              std::initializer_list<spirula::i18n::Arg> args) {
    help_row(flags, spirula::i18n::format(m, args));
}

void print_help(const char* argv0) {
    Options d;
    std::printf("%s\n\n", format(mmsg::help_usage, {argv0}).c_str());
    std::printf("%s\n\n", mmsg::help_intro.get());
    help_row("--data <dir>", mmsg::help_data);
    help_row("--no-data", mmsg::help_no_data);
    help_row("--data-format <fmt>", mmsg::help_data_format);
    help_row("--output <path>", mmsg::help_output);

#ifdef SS_BACKEND_VULKAN
    help_row("--device <sel>", mmsg::help_device);
#else
    help_row("--device <index>", mmsg::help_device_cuda);
#endif
    help_row("--format <list>", mmsg::help_format, {d.format});
    help_row("--color <list>", mmsg::help_color, {d.color});
    help_row("--texture-size <n>", mmsg::help_texture_size, {d.m.texture_size});
    help_row("--tex-gutter-px <n>", mmsg::help_tex_gutter, {d.m.tex_gutter_px});
    help_row("--chart-angle-deg <a>", mmsg::help_chart_angle,
             {(double)d.m.chart_angle_deg});
    std::printf("\n");
    help_row("--ground-masks <dir>", mmsg::help_ground_masks);
#ifdef SS_TOOL_SAM
    help_row("--ground-prompt <text>", mmsg::help_ground_prompt);
    help_row("--ground-model <file>", mmsg::help_ground_model);
    help_row("--ground-detector <id>", mmsg::help_ground_detector);
#endif
    std::printf("\n");
    help_row("--method <m>", mmsg::help_method, {"opacity"});
    help_row("--tsdf-voxel <v>", mmsg::help_tsdf_voxel, {(double)d.m.tsdf_voxel});
    help_row("--tsdf-trunc <v>", mmsg::help_tsdf_trunc, {(double)d.m.tsdf_trunc});
    help_row("--tsdf-max-depth <v>", mmsg::help_tsdf_max_depth, {(double)d.m.tsdf_max_depth});
    help_row("--iso <v>", mmsg::help_iso);
    help_row("--merge-factor <v>", mmsg::help_merge_factor,
             {(double)d.m.merge_factor});
    help_row("--merge-flat-px <v>", mmsg::help_merge_flat_px,
             {(double)d.m.merge_flat_px});
    help_row("--merge-thin <v>", mmsg::help_merge_thin, {(double)d.m.merge_thin});
    help_row("--merge-max-edge-px <v>", mmsg::help_merge_max_edge_px,
             {(double)d.m.merge_max_edge_px});
    help_row("--merge-color <v>", mmsg::help_merge_color, {(double)d.m.merge_color});
    help_row("--bisection-iters <n>", mmsg::help_bisection_iters,
             {d.m.bisection_iters});
    help_row("--samples-per-gaussian <1|7>", mmsg::help_samples_per_gaussian,
             {d.m.samples_per_gaussian});
    help_row("--max-cameras <n>", mmsg::help_max_cameras, {d.m.max_cameras});
    help_row("--max-grid-res <n>", mmsg::help_max_grid_res, {d.m.max_grid_res});
    help_row("--grid-cell-factor <v>", mmsg::help_grid_cell_factor,
             {(double)d.m.grid_cell_factor});
    help_row("--num-threads <n>", mmsg::help_num_threads, {d.m.num_threads});
    help_row("--cull-unseen <0|1>", mmsg::help_cull_unseen,
             {(int)d.m.cull_unseen});
    help_row("--merge-max-flip-deg <a>", mmsg::help_merge_max_flip,
             {(double)d.m.merge_max_flip_deg});
    help_row("--floater-min-faces <n>", mmsg::help_floater_min_faces,
             {d.m.floater_min_faces});
    help_row("--fill-hole-ratio <v>", mmsg::help_fill_hole_ratio,
             {(double)d.m.fill_hole_ratio});
    help_row("--fill-hole-max-edges <n>", mmsg::help_fill_hole_max_edges,
             {d.m.fill_hole_max_edges});
    help_row("--degenerate-angle-deg <a>", mmsg::help_degenerate_angle,
             {(double)d.m.degenerate_angle_deg});
    help_row("--quality-iters <n>", mmsg::help_quality_iters,
             {d.m.quality_iters});
    help_row("--check <0|1|2>", mmsg::help_check, {d.m.check});
    help_row("--progress-dir <dir>", mmsg::help_progress_dir);
    help_row("--quiet", mmsg::help_quiet);
}

float parse_f(const std::string& key, const char* v) {
    try { size_t p; float x = std::stof(v, &p); if (p == std::strlen(v)) return x; }
    catch (...) {}
    throw std::runtime_error("--" + key + ": expected a number, got '" + v + "'");
}
int parse_i(const std::string& key, const char* v) {
    try { size_t p; int x = std::stoi(v, &p); if (p == std::strlen(v)) return x; }
    catch (...) {}
    throw std::runtime_error("--" + key + ": expected an integer, got '" + v + "'");
}

Options parse_args(int argc, char** argv) {
    Options o;
    // meshing preset defaults
    o.m.floater_min_faces = 10;
    o.m.fill_hole_max_edges = 20;
    o.m.degenerate_angle_deg = 15.0f;
    o.m.max_cameras = -1;

    int i = 1;
    if (i < argc && argv[i][0] != '-') o.checkpoint = argv[i++];
    for (; i < argc; ++i) {
        std::string key = argv[i];
        if (key == "--help" || key == "-h") { print_help(argv[0]); std::exit(0); }
        while (!key.empty() && key[0] == '-') key.erase(key.begin());
        for (auto& c : key) if (c == '-') c = '_';
        auto next = [&]() -> const char* {
            if (i + 1 >= argc)
                throw std::runtime_error("--" + key + ": missing value");
            return argv[++i];
        };
        if      (key == "data")            o.data = next();
        else if (key == "no_data")         o.no_data = true;
        else if (key == "data_format")     o.data_format = next();
        else if (key == "ground_masks")    o.ground_masks = next();
        else if (key == "ground_prompt")   o.ground_prompt = next();
        else if (key == "ground_model")    o.ground_model = next();
        else if (key == "ground_detector") o.ground_detector = next();
        else if (key == "device")          o.device = next();
        else if (key == "output")          o.output = next();
        else if (key == "format")          o.format = next();
        else if (key == "color")           o.color = next();
        else if (key == "texture_size")    o.m.texture_size = parse_i(key, next());
        else if (key == "tex_gutter_px")   o.m.tex_gutter_px = parse_i(key, next());
        else if (key == "chart_angle_deg") o.m.chart_angle_deg = parse_f(key, next());
        else if (key == "method") {
            const std::string v = next();
            if (v == "opacity") o.m.method = meshing::MeshMethod::Opacity;
            else if (v == "tsdf") o.m.method = meshing::MeshMethod::Tsdf;
            else throw std::runtime_error("--method: expected opacity or tsdf, got '" + v + "'");
        }
        else if (key == "tsdf_voxel")      o.m.tsdf_voxel = parse_f(key, next());
        else if (key == "tsdf_trunc")      o.m.tsdf_trunc = parse_f(key, next());
        else if (key == "tsdf_max_depth")  o.m.tsdf_max_depth = parse_f(key, next());
        else if (key == "iso")             o.iso = parse_f(key, next());
        else if (key == "merge_factor")    o.m.merge_factor = parse_f(key, next());
        else if (key == "merge_flat_px")   o.m.merge_flat_px = parse_f(key, next());
        else if (key == "merge_thin")      o.m.merge_thin = parse_f(key, next());
        else if (key == "merge_max_edge_px") o.m.merge_max_edge_px = parse_f(key, next());
        else if (key == "merge_color")     o.m.merge_color = parse_f(key, next());
        else if (key == "bisection_iters") o.m.bisection_iters = parse_i(key, next());
        else if (key == "samples_per_gaussian") {
            o.m.samples_per_gaussian = parse_i(key, next());
            if (o.m.samples_per_gaussian != 1 && o.m.samples_per_gaussian != 7)
                throw std::runtime_error("--samples-per-gaussian: expected 1 or 7");
        }
        else if (key == "max_cameras")     o.m.max_cameras = parse_i(key, next());
        else if (key == "max_grid_res")    o.m.max_grid_res = parse_i(key, next());
        else if (key == "grid_cell_factor") o.m.grid_cell_factor = parse_f(key, next());
        else if (key == "num_threads")     o.m.num_threads = parse_i(key, next());
        else if (key == "cull_unseen")     o.m.cull_unseen = parse_i(key, next()) != 0;
        else if (key == "no_cull_unseen")  o.m.cull_unseen = false;
        else if (key == "merge_max_flip_deg") o.m.merge_max_flip_deg = parse_f(key, next());
        else if (key == "floater_min_faces")  o.m.floater_min_faces = parse_i(key, next());
        else if (key == "fill_hole_ratio")    o.m.fill_hole_ratio = parse_f(key, next());
        else if (key == "fill_hole_max_edges") o.m.fill_hole_max_edges = parse_i(key, next());
        else if (key == "degenerate_angle_deg") o.m.degenerate_angle_deg = parse_f(key, next());
        else if (key == "quality_iters")   o.m.quality_iters = parse_i(key, next());
        else if (key == "check")           o.m.check = parse_i(key, next());
        else if (key == "progress_dir")    o.progress_dir = next();
        else if (key == "quiet")           o.m.verbose = false;
        else throw std::runtime_error("unknown flag: --" + key + " (see --help)");
    }
    if (o.checkpoint.empty())
        throw std::runtime_error("missing <checkpoint> argument (see --help)");
    if (!o.ground_prompt.empty()) {
#ifndef SS_TOOL_SAM
        throw std::runtime_error("--ground-prompt: this build has no SAM (-DSS_BUILD_SAM=ON)");
#endif
        if (!o.ground_masks.empty())
            throw std::runtime_error("--ground-prompt and --ground-masks: give one");
        if (o.ground_model.empty())
            throw std::runtime_error("--ground-prompt needs --ground-model");
    }
    return o;
}

}  // namespace


int spirula_mesh_main(int argc, char** argv) {
    try {
        Options o = parse_args(argc, argv);
        spirula::RunReporter report(o.progress_dir, [](spirula::RunReporter::Device& d) {
            const backend::MemoryUsage m = backend::memory_usage();
            if (!m.has_process || !m.has_total) return false;
            d.ours = m.process_bytes;
            d.capacity = m.total_bytes;
            d.others = m.has_used && m.used_bytes > m.process_bytes ? m.used_bytes - m.process_bytes : 0;
            return true;
        });
        meshing::MeshProgressReport forecast;
        std::chrono::steady_clock::time_point next_intermediate{};
        if (!o.progress_dir.empty()) {
            o.m.on_progress = [&](const meshing::MeshProgressReport& r) {
                forecast = r;
                report.work(r.work);
                report.host_peak({r.host_peak, r.host_sigma});
                report.device_peak({r.device_peak, r.device_sigma});
            };
            const uint64_t gl_free = spirula::load_preview_device_free(o.progress_dir);
            o.m.on_preview_mesh = [&, gl_free](const meshing::MeshData& mesh, int stage, bool cleaned) {
                const auto now = std::chrono::steady_clock::now();
                if (!cleaned && now < next_intermediate) return;
                const auto m = backend::memory_usage();
                uint64_t free = spirula::mesh_preview_device_free(m);
                if (gl_free) free = free ? std::min(gl_free, free) : gl_free;
                const auto budget = spirula::mesh_preview_budget(free,
                    forecast.host_peak + forecast.host_sigma - spirula::processRamBytes(),
                    forecast.device_peak + forecast.device_sigma - m.process_bytes);
                spirula::write_mesh_preview(o.progress_dir, mesh, stage, budget, cleaned);
                next_intermediate = now + std::chrono::seconds(2);
            };
        }

        // The identity API is Vulkan-only; a CUDA child receives its ordinal.
#ifdef SS_BACKEND_VULKAN
        const std::string resolved =
            o.device.empty() ? backend::device_current_selector() : o.device;
        if (!resolved.empty() &&
            !backend::device_select_identity(resolved.c_str())) {
            std::string detail = backend::device_selection_error();
            if (detail.empty()) detail = "device selection failed";
            throw std::runtime_error("--device " + resolved + ": " + detail);
        }
#else
        if (!o.device.empty()) {
            const int index = parse_i("device", o.device.c_str());
            if (!backend::device_select(index))
                throw std::runtime_error(
                    "--device " + o.device +
                    ": no usable CUDA device matches (see --help)");
        }
#endif

        // ---- resolve color modes + formats, and validate BEFORE any work ----
        std::vector<meshing::MeshColorMode> modes =
            meshing::parse_mesh_colors(o.color);
        if (modes.empty())
            throw std::runtime_error("--color: no color mode given");
        std::vector<meshing::MeshFormatSpec> specs =
            meshing::parse_mesh_formats(o.format);
        if (specs.empty())
            throw std::runtime_error("--format: no valid format given");
        o.m.colors = modes;
        o.m.formats.clear();
        for (const auto& spec : specs) o.m.formats.push_back(spec.token());

        // ---- --check on a mesh file: check it, write nothing ----
        if (o.m.check > 0 && fs::is_regular_file(o.checkpoint) &&
            meshing::is_mesh_path(o.checkpoint) &&
            (fs::path(o.checkpoint).extension() != ".ply" || meshing::ply_is_mesh(o.checkpoint))) {
            meshing::MeshData mesh;
            std::string err;
            if (!meshing::read_mesh(o.checkpoint, mesh, err)) throw std::runtime_error(err);
            meshing::MeshCheckLimits lim;
            lim.min_part_faces = o.m.floater_min_faces;
            lim.num_threads = o.m.num_threads;
            const meshing::MeshCheckReport r = meshing::check_mesh(mesh, lim);
            for (const std::string& line : meshing::format_mesh_check(r, lim, o.checkpoint))
                mlog::out_raw(mlog::Stage::Debug, line);
            return r.defects() == 0 ? 0 : 1;
        }

        // ---- checkpoint ----
        auto [splat_ply_s, run_dir_s] = spirula::find_splat_ply(o.checkpoint);
        const fs::path splat_ply(splat_ply_s), run_dir(run_dir_s);
        mlog::out_raw(mlog::Stage::Loading, splat_ply.string());

        // ---- output base, and the one check that must happen FIRST ----
        // The output must not be one of the inputs: meshing a `foo.ply` with
        // `--output foo` would replace the model being meshed, and that model
        // is usually the only copy of itself. Checked before a single byte is
        // read, so the refusal costs nothing and can never come after the
        // pipeline has already earned the right to destroy it.
        std::string out_base = meshing::mesh_output_strip_ext(o.output);
        if (out_base.empty())
            out_base = (splat_ply.parent_path() / "mesh").string();
        {
            std::vector<std::string> dropped;
            const std::vector<meshing::MeshOutputRequest> outputs =
                meshing::plan_mesh_outputs(specs, modes, out_base, &dropped);
            if (outputs.empty())
                throw std::runtime_error(dropped.empty()
                                             ? std::string("nothing to write")
                                             : dropped.front());
            std::vector<meshing::MeshOutputRequest> all = outputs;
            if (!o.ground_masks.empty() || !o.ground_prompt.empty())
                for (const auto& r : outputs)
                    for (const char* part : {"_ground", "_noground"}) {
                        all.push_back(r);
                        all.back().base += part;
                    }
            std::string err = meshing::check_mesh_outputs_safe(all, {splat_ply.string()});
            if (!err.empty()) throw std::runtime_error(err);
        }
        // Meshing reads geometry and DC colour only; skipping f_rest
        // skips most of the file.
        spirula::SplatCloud splats =
            spirula::read_splat_ply(splat_ply.string(), /*want_sh=*/false);
        mlog::out(mlog::Stage::Loading, mmsg::gaussians_loaded,
                  {(long long)splats.num});

        JsonValue run_cfg;
        fs::path cfg_path = run_dir / "config.json";
        if (fs::is_regular_file(cfg_path))
            run_cfg = json_parse_file(cfg_path.string());

        // ---- cameras ----
        MeshCameras cams;
        if (!o.no_data) {
            std::string data_dir = o.data;
            if (data_dir.empty()) {
                const JsonValue* d = run_cfg.find("data");
                if (d && !d->is_null()) {
                    fs::path cand = d->as_string();
                    if (cand.is_relative()) cand = run_dir / cand;
                    if (fs::exists(cand)) data_dir = cand.string();
                }
            }
            if (!data_dir.empty() && fs::exists(data_dir)) {
                mlog::out(mlog::Stage::Loading, mmsg::reading_cameras,
                          {data_dir});
                cams = load_cameras(run_cfg, run_dir, data_dir, o.data_format,
                                    !o.ground_masks.empty() || !o.ground_prompt.empty());
                mlog::out(mlog::Stage::Loading, mmsg::cameras_loaded,
                          {(long long)cams.num(), cams.widths[0],
                           cams.heights[0], cams.model});
            }
        }
        const bool using_cameras = cams.num() > 0;
        if (!using_cameras && o.m.method == meshing::MeshMethod::Tsdf) {
            mlog::fail(mlog::Stage::Tsdf, mmsg::tsdf_needs_cameras);
            return 1;
        }
        if (!using_cameras)
            mlog::warn(mlog::Stage::Loading, cmsg::mesh_no_cameras);

        o.m.iso = o.iso.value_or(using_cameras ? 0.5f : 0.2f);

#ifdef SS_TOOL_SAM
        if (!o.ground_prompt.empty() && using_cameras) {
            o.ground_masks = out_base + "_ground_masks";
            write_ground_masks(cams, o.ground_prompt, o.ground_model, o.ground_detector,
                               o.ground_masks);
        }
#endif
        if (!o.ground_masks.empty() && using_cameras)
            find_ground_masks(cams, fs::absolute(o.ground_masks).lexically_normal().string());
        if (!o.ground_masks.empty()) {
            const bool any = std::any_of(cams.ground_masks.begin(), cams.ground_masks.end(),
                                         [](const std::string& p) { return !p.empty(); });
            if (!any) {
                mlog::fail(mlog::Stage::Ground, mmsg::ground_no_masks, {o.ground_masks});
                return 1;
            }
            o.m.ground_labels = [&cams](int c, int w, int h, std::vector<uint8_t>& out) {
                return read_ground_labels(cams, c, w, h, out);
            };
        }


        meshing::CameraParams cp;
        if (using_cameras) {
            cp.viewmats = cams.viewmats.data();
            cp.intrins = cams.intrins.data();
            cp.dist_coeffs = cams.dist_coeffs.data();
            cp.widths = cams.widths.data();
            cp.heights = cams.heights.data();
            cp.camera_models = cams.models.data();
            cp.distortions = cams.distortions.data();
        }
        bool ok = meshing::generate_mesh(
            splats.means.data(), splats.quats.data(), splats.scales.data(),
            splats.opacities.data(), splats.features_dc.data(), (int)splats.num,
            using_cameras ? cams.positions.data() : nullptr, (int)cams.num(),
            cp, o.m, out_base);
        if (!ok) return 1;
    } catch (const std::exception& e) {
        mlog::fail_raw(e.what());
        return 1;
    }
    return 0;
}
