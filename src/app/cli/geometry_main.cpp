// `spirula geometry` -- depth and surface normals for a dataset. One
// monocular network per image; all the work around it is cameras, and that
// part is app/GeometryWarp.h.
//
// The output goes to `normals/` and `depths/` beside the images, which both
// dataset readers already probe by name. transforms.json is NOT rewritten: a
// tool that edits a user's dataset description can corrupt it.

#include "app/Tools.h"
#include "app/cli/UsageError.h"

#include "app/AppPaths.h"
#include "app/InferenceWorker.h"
#include "app/InferenceWorkerDevices.h"
#include "app/DepthPng.h"
#include "app/FrameLook.h"
#include "app/GeometryDataset.h"
#include "app/GeometryModel.h"
#include "app/GeometryWarp.h"
#include "app/WriterPool.h"
#include "app/gui/Subprocess.h"
#include "data/CameraMath.h"
#include "data/ImageColors.h"
#include "data/ImageProbe.h"
#include "data/JsonWrite.h"
#include "core/Env.h"
#include "core/HashLedger.h"
#include "core/HostMemory.h"
#include "core/VulkanDeviceSelection.h"
#include "i18n/Locale.h"
#include "i18n/TimeFormat.h"
#include "i18n/catalog/Geometry.h"
#include "nn/Device.h"
#include "nn/core/Error.h"
#include "nn/core/Log.h"
#include "nn/core/Parallel.h"
#include "nn/io/Image.h"
#include "nn/io/OwnWeights.h"
#include "ssnet/Ssnet.h"

#include <algorithm>
#include <atomic>
#include <limits>
#include <set>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <future>
#include <map>
#include <optional>
#include <string>
#include <vector>

#ifdef _WIN32
#include <io.h>
#define SS_ISATTY(fd) _isatty(fd)
#else
#include <unistd.h>
#define SS_ISATTY(fd) isatty(fd)
#endif

namespace fs = std::filesystem;
namespace G = spirula::i18n::msg::geometry;

using spirula::i18n::format;
using spirula::i18n::format_duration;

namespace {

// ---------------------------------------------------------------------------
// Options
// ---------------------------------------------------------------------------

enum class Tri { Auto, Yes, No };

struct Options {
    std::string dataset;
    std::string install;   // --install <id>: fetch and stop
    // Relative to the dataset, or absolute: a capture reconstructed from
    // photos read where they are keeps its images outside the dataset folder.
    std::string image_dir = "images";
    std::string model = "spirula-geometry-base";
    // The written maps' longest side, and Metric3D's inference size on top of
    // that (metric3d/README.md). A ceiling on one face, not on the frame.
    // Unset (-1): app::default_geometry_size() of the model.
    int  max_size = -1;
    // MoGe's ViT budget, which is what sets ITS cost -- the top of the range
    // its own inference offers (moge/README.md). Metric3D ignores it.
    int  num_tokens = 3600;
    int  refine_steps = 3;
    bool want_depth = false;
    bool want_normal = true;
    std::string normal_format = "png";
    int  jpeg_quality = 95;
    bool depth_mm = false;
    Tri  ray_depth = Tri::Auto;
    Tri  split = Tri::Auto;
    app::FaceRes face_res = app::FaceRes::Output;
    bool overwrite = false;
    bool worker = false;
    std::string worker_devices;
    uint64_t worker_memory = app::default_worker_memory_bytes();
    unsigned worker_threads = 1;
    // The dataset's colour space; frames convert to sRGB before inference.
    spirula::ImageColors image_colors;
    std::string image_gamut;
    std::optional<bool> image_is_linear;   // unset: the file's own declaration
    colorspace::Exposure image_exposure;
};

std::string geometry_input_key(const Options& o, const std::string& model_key,
                               const std::string& source, const std::string& camera,
                               int out_w, int out_h, int faces, const spirula::ImageColor* color) {
    const auto linear = color ? color->linear : o.image_is_linear;
    return source + "|" + camera + "|" +
        model_key + "|" + std::to_string(out_w) + "," +
        std::to_string(out_h) + "," + std::to_string(faces) + "|" +
        std::to_string(o.max_size) + "," + std::to_string(o.num_tokens) + "," +
        std::to_string(o.refine_steps) + "," + std::to_string((int)o.split) + "," +
        std::to_string((int)o.face_res) + "," + std::to_string((int)o.ray_depth) + "," +
        std::to_string(o.depth_mm) + "|" + (color ? color->gamut : o.image_gamut) + "|" +
        (linear ? (*linear ? "linear" : "srgb") : "auto") + "|" +
        std::to_string(o.image_exposure.automatic) + "," +
        std::to_string(o.image_exposure.stops);
}

void help_row(const char* flags, const spirula::i18n::Msg& m, int col = 26) {
    std::string left = std::string("    ") + flags;
    if (spirula::i18n::display_width(left) >= col + 4) {
        std::fprintf(stderr, "%s\n", left.c_str());
        left.clear();
    }
    left = spirula::i18n::pad_to(left, col + 4);
    for (const std::string& line : spirula::i18n::wrap(m.get(), 86 - col - 4)) {
        std::fprintf(stderr, "%s%s\n", left.c_str(), line.c_str());
        left.assign((size_t)col + 4, ' ');
    }
}

void usage() {
    const std::string prog = app::program_name();
    std::fprintf(stderr, "%s -- %s\n\n", prog.c_str(), G::tagline.get());
    std::fprintf(stderr, "    %s <dataset> [options]\n\n", prog.c_str());
    for (const std::string& l : spirula::i18n::wrap(G::usage_target.get(), 80))
        std::fprintf(stderr, "    %s\n", l.c_str());
    std::fprintf(stderr, "\n%s\n", G::head_options.get());
    help_row("--image-dir <dir>", G::opt_image_dir);
    help_row("--model <id|file>", G::opt_model);
    help_row("--install <id>", G::opt_install);
    help_row("--max-size <n>", G::opt_max_size);
    help_row("--num-tokens <n>", G::opt_num_tokens);
    help_row("--refine-steps <n>", G::opt_refine_steps);
    help_row("--depth", G::opt_depth);
    help_row("--normal-format png|jpg", G::opt_normal_format);
    help_row("--jpeg-quality <n>", G::opt_jpeg_quality);
    help_row("--depth-units relative|mm", G::opt_depth_units);
    help_row("--ray-depth auto|yes|no", G::opt_ray_depth);
    help_row("--split auto|yes|no", G::opt_split);
    help_row("--face-res output|source", G::opt_face_res);
    help_row("--overwrite", G::opt_overwrite);
    help_row("--image-gamut <name>", G::opt_image_gamut);
    help_row("--image-linear / --no-image-linear", G::opt_image_linear);
    help_row("--image-exposure auto|<stops>", G::opt_image_exposure);
    // English, like the other deep diagnostics in this repository: what it
    // prints is a table of numerical errors, read by whoever changed the warp.
    std::fprintf(stderr, "    --check                   "
                         "run the camera round-trip self-test and exit\n");
    help_row("--worker-devices <uuid,...>", G::opt_worker_devices);
    help_row("--worker-memory-mb <n>", G::opt_worker_memory);
    std::fprintf(stderr, "\n%s --device <index|name|uuid>  --lang <code>\n",
                 G::label_common.get());
    std::fprintf(stderr, "%s SS_NN_LOG=0..3  SS_VK_DEVICE  SS_PROFILE=1\n",
                 G::label_environment.get());
    std::fprintf(stderr, "\n    %s\n", app::geometry_model_ids().c_str());
}

bool tri(const char* v, Tri& out) {
    if (!std::strcmp(v, "auto")) out = Tri::Auto;
    else if (!std::strcmp(v, "yes") || !std::strcmp(v, "1")) out = Tri::Yes;
    else if (!std::strcmp(v, "no") || !std::strcmp(v, "0")) out = Tri::No;
    else return false;
    return true;
}

// ---------------------------------------------------------------------------
// Host image handling
// ---------------------------------------------------------------------------

// The scale a depth map is stored against. Not the maximum: a handful of
// horizon pixels a hundred times further than anything else would leave a
// whole room inside 1% of the 16-bit range.
float depth_scale(const std::vector<float>& depth) {
    std::vector<float> v;
    v.reserve(depth.size());
    for (float d : depth)
        if (d > 0.0f) v.push_back(d);
    if (v.empty()) return 1.0f;
    const size_t at = (size_t)((double)(v.size() - 1) * 0.999);
    std::nth_element(v.begin(), v.begin() + (long)at, v.end());
    return std::fmax(v[at], 1e-6f);
}

// ---------------------------------------------------------------------------
// --check: the camera round trip, with no network in it
//
// English, like the other deep diagnostics in this repository. It is the only
// thing that tests the face rotation and the depth conversion: put an analytic
// PLANE in front of the camera, hand each face the depth and normal that plane
// would produce in ITS frame, and check what comes back in the source camera's
// frame is the plane again. A wrong rotation, a wrong z-vs-ray scale or a
// transposed map all fail here, and none of them is visible in a normal map
// that merely looks plausible.
// ---------------------------------------------------------------------------

bool pair_fits(uint64_t first, uint64_t second, uint64_t task_budget, size_t children) {
    const uint64_t share = task_budget / children;
    return first <= share && second <= share - first;
}
std::optional<uint64_t> geometry_task_budget(uint64_t model, uint64_t warp,
                                            uint64_t largest_task, uint64_t memory,
                                            size_t children) {
    if (!children || warp > memory / children) return std::nullopt;
    memory -= warp * children;
    if (model > memory / children) return std::nullopt;
    memory -= model * children;
    if (largest_task > memory) return std::nullopt;
    return memory;
}
bool request_flags_match(bool normal, bool depth, bool want_normal, bool want_depth) {
    return (normal || depth) && (!normal || want_normal) && (!depth || want_depth);
}

bool geometry_map_complete(bool worker, bool requested, bool enabled,
                           const fs::path& path, const std::string& key) {
    return !(worker ? requested : enabled) || app::geometry_output_complete(path, key);
}

int complete_output_self_check(const fs::path& root);
int output_self_check() {
    const fs::path root = fs::temp_directory_path() / ("spirula-geometry-check-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(root);
    struct Cleanup {
        fs::path root;
        ~Cleanup() { std::error_code ec; fs::remove_all(root, ec); }
    } cleanup{root};
    int failures = 0;
    auto check = [&](bool good, const char* what) {
        std::printf("  %s geometry resume: %s\n", good ? "ok  " : "FAIL", what);
        if (!good) ++failures;
    };
    check(!pair_fits(6, 6, 20, 2), "pairing leaves a fair share for another worker");
    check(pair_fits(5, 5, 20, 2) && !pair_fits(11, 0, 20, 2),
          "pairing accepts the share boundary without unsigned underflow");
    check(!pair_fits(UINT64_MAX, 1, UINT64_MAX, 1),
          "pairing rejects an overflowing sum");
    check(!geometry_task_budget(11, 0, 0, 20, 2) &&
          geometry_task_budget(10, 0, 0, 20, 2) == 0,
          "worker models fit exactly at the shared budget boundary");
    check(!geometry_task_budget(8, 3, 0, 20, 2) &&
          !geometry_task_budget(8, 1, 3, 20, 2) &&
          geometry_task_budget(8, 1, 2, 20, 2) == 2,
          "worker admission reserves warp plans and the largest task as well as models");
    check(geometry_task_budget(8, 1, 3, 20, 1) == 11,
          "one remaining image needs only one resident worker");
    check(!geometry_task_budget(0, 0, 0, 20, 0) &&
          !geometry_task_budget(UINT64_MAX, 0, 1, UINT64_MAX, 2) &&
          !geometry_task_budget(0, UINT64_MAX, 1, UINT64_MAX, 2),
          "worker admission rejects empty and overflowing reservations");
    check(request_flags_match(true, false, true, true) &&
          request_flags_match(false, true, true, true) &&
          request_flags_match(true, true, true, true),
          "workers accept missing siblings from a partially completed family");
    check(!request_flags_match(false, false, true, true) &&
          !request_flags_match(true, false, false, true) &&
          !request_flags_match(false, true, true, false),
          "workers reject empty work and maps disabled by the CLI flags");
    const std::string normal_key = "synthetic-source|six-faces|normal|png";
    const std::string depth_key = "synthetic-source|six-faces|depth";
    const auto normal = root / "normal.png";
    const auto depth = root / "depth.png";
    { std::ofstream placeholder(normal, std::ios::binary); }
    check(!app::geometry_output_complete(normal, normal_key),
          "zero-byte sharding placeholder is not completed work");
    nn::Image image;
    image.width = 4; image.height = 3; image.channels = 3;
    image.data.assign(36, 127);
    fs::create_directories(root / "images/directory.png");
    const auto source = root / "images/source.png";
    check(nn::save_image(image, source.string(), -1), "create geometry source photo");
    {
        std::ofstream out(root / "transforms.json");
        const char* pose = R"("transform_matrix":[[1,0,0,0],[0,1,0,0],[0,0,1,0],[0,0,0,1]]})";
        out << R"({"camera_model":"PINHOLE","w":4,"h":3,"fl_x":4,"fl_y":4,)"
               R"("cx":2,"cy":1.5,"ply_file_path":"missing.ply","frames":[)"
               R"({"file_path":"images/absent.png","fl_x":9,)" << pose << ','
            << R"({"file_path":"images/directory.png","fl_x":8,)" << pose << ','
            << R"({"file_path":"images/source.png",)" << pose << "]}";
    }
    const auto ds = app::parse_geometry_dataset(root.string(), "images");
    check(ds.num_cameras == 1 && ds.image_filenames.size() == 1 &&
          fs::path(ds.image_filenames[0]) == source && ds.intrins[0] == 4,
          "only the available photo and its camera are used");
    check(nn::save_image(image, normal.string(), -1), "create legacy fixture");
    const auto legacy_hash = spirula::sha256_file(normal.string());
    check(!app::geometry_output_complete(normal, normal_key),
          "decodable unmarked legacy map cannot prove all faces completed");
    check(!app::publish_geometry_output(normal, normal_key, [](const std::string& part) {
              std::ofstream out(part, std::ios::binary); out << "partial";
              return false;
          }) && spirula::sha256_file(normal.string()) == legacy_hash,
          "interrupted encoder preserves the old map and does not publish success");
    bool refused_legacy = false;
    try {
        app::publish_geometry_output(normal, normal_key, [&](const std::string& part) {
            return nn::save_image(image, part, -1);
        });
    } catch (const std::exception&) { refused_legacy = true; }
    check(refused_legacy && spirula::sha256_file(normal.string()) == legacy_hash,
          "unmarked nonempty output requires explicit overwrite and stays unchanged");
    {
        app::WriterPool writers(1);
        for (const char* format : {"png", "jpg"}) {
            app::WriteJob job;
            job.image = image;
            job.path = (root / (std::string("normal.") + format)).string();
            job.quality = std::string(format) == "jpg" ? 95 : -1;
            job.geometry_key = std::string(format) == "png" ? normal_key : normal_key + "|jpg";
            job.geometry_overwrite = true;
            writers.submit(std::move(job));
        }
        app::WriteJob job;
        job.path = depth.string();
        job.depth_w = 4; job.depth_h = 3;
        job.depth.assign(12, 1234);
        job.geometry_key = depth_key;
        writers.submit(std::move(job));
        writers.finish();
        check(writers.failures() == 0, "checked writers finish all requested formats");
    }
    check(app::geometry_output_complete(normal, normal_key) &&
          app::geometry_output_complete(root / "normal.jpg", normal_key + "|jpg") &&
          app::geometry_output_complete(depth, depth_key),
          "PNG/JPEG normals and 16-bit depth resume only after publication");
    check(geometry_map_complete(true, true, true, normal, normal_key) &&
          geometry_map_complete(true, false, true, {}, depth_key),
          "normal-only worker completion ignores an unstaged depth sibling");
    check(geometry_map_complete(true, false, true, {}, normal_key) &&
          geometry_map_complete(true, true, true, depth, depth_key),
          "depth-only worker completion ignores an unstaged normal sibling");
    check(!geometry_map_complete(false, false, true, {}, depth_key) &&
          !geometry_map_complete(false, false, true, {}, normal_key),
          "parent and serial completion still require enabled siblings");
    check(!geometry_map_complete(true, true, true, {}, normal_key) &&
          !geometry_map_complete(true, true, true, {}, depth_key),
          "worker completion rejects a missing requested map");
    check(!app::geometry_output_complete(normal, normal_key + "|different-faces") &&
          !app::geometry_output_complete(normal, depth_key),
          "completion is bound to the requested faces and output family");
    const fs::path staged_normal = root / "staged-normal.png";
    const fs::path staged_depth = root / "staged-depth.png";
    const fs::path family_normal = root / "family-normal.png";
    const fs::path family_depth = root / "family-depth.png";
    auto stage_copy = [&](const fs::path& source, const fs::path& target) {
        fs::copy_file(source, target, fs::copy_options::overwrite_existing);
        fs::copy_file(app::geometry_completion_path(source),
                      app::geometry_completion_path(target), fs::copy_options::overwrite_existing);
    };
    stage_copy(normal, staged_normal);
    check(nn::save_image(image, family_normal.string(), -1), "create legacy family fixture");
    const auto family_hash = spirula::sha256_file(family_normal.string());
    const std::vector<app::GeometryStagedOutput> family = {
        {staged_normal, family_normal, normal_key}, {staged_depth, family_depth, depth_key}};
    bool refused_family = false;
    try { app::publish_geometry_family(family, true); }
    catch (const std::exception&) { refused_family = true; }
    check(refused_family && spirula::sha256_file(family_normal.string()) == family_hash &&
          !fs::exists(family_depth) && fs::exists(staged_normal),
          "missing worker sibling cannot mutate or complete the final family");
    stage_copy(depth, staged_depth);
    refused_family = false;
    try { app::publish_geometry_family(family, false); }
    catch (const std::exception&) { refused_family = true; }
    check(refused_family && spirula::sha256_file(family_normal.string()) == family_hash &&
          fs::exists(staged_normal) && fs::exists(staged_depth),
          "worker publication preserves legacy overwrite policy for the entire family");
    app::publish_geometry_family(family, true);
    check(app::geometry_output_complete(family_normal, normal_key) &&
          app::geometry_output_complete(family_depth, depth_key) &&
          !fs::exists(staged_normal) && !fs::exists(staged_depth),
          "worker family completes only after every staged map has moved");
    stage_copy(normal, staged_normal);
    stage_copy(depth, staged_depth);
    const auto blocker = root / "blocked";
    { std::ofstream out(blocker); out << "not a directory"; }
    refused_family = false;
    try {
        app::publish_geometry_family({{staged_normal, family_normal, normal_key},
                                     {staged_depth, blocker / "depth.png", depth_key}}, true);
    } catch (const std::exception&) { refused_family = true; }
    check(refused_family && !app::geometry_output_complete(family_normal, normal_key) &&
          !app::geometry_output_requires_overwrite(family_normal) &&
          !fs::exists(app::geometry_completion_path(blocker / "depth.png")),
          "interrupted multi-map publication leaves no new family completion");
    fs::remove(app::geometry_completion_path(depth));
    check(app::geometry_output_complete(normal, normal_key) &&
          !app::geometry_output_complete(depth, depth_key),
          "missing sibling publication cannot skip the incomplete map");
    fs::create_directory(root / "directory.png");
    check(!app::geometry_output_complete(root / "directory.png", normal_key),
          "a directory at an output path is not completed work");
    {
        std::fstream output(normal, std::ios::binary | std::ios::in | std::ios::out);
        output.put('x');
    }
    check(!app::geometry_output_complete(normal, normal_key),
          "same-size output damage invalidates the completion checksum");
    {
        app::WriterPool writers(1);
        app::WriteJob job;
        job.image = image;
        job.path = (root / "missing" / "normal.png").string();
        job.geometry_key = normal_key;
        const std::string path = job.path;
        writers.submit(std::move(job));
        writers.finish();
        check(writers.failures() == 1 && !app::geometry_output_complete(path, normal_key),
              "failed asynchronous writes report failure without completion");
    }
    failures += complete_output_self_check(root / "complete");
    return failures;
}

int self_check() {
    const int output_failures = output_self_check();
    struct Case {
        const char* name;
        int model, tier;
        int w, h;
        float fx, fy, cx, cy;
        float dist[kCameraDistortionParams];
        bool split;
    };
    const Case cases[] = {
        {"pinhole + opencv", (int)CameraModelType::PINHOLE,
         (int)CameraDistortionType::OpenCV, 1600, 1200, 1500, 1500, 800, 600,
         {-0.03f, 0.01f, 0.001f, -0.002f}, false},
        {"fisheye + prism, one face", (int)CameraModelType::FISHEYE,
         (int)CameraDistortionType::ThinPrism, 1000, 1500, 530, 530, 500, 750,
         {0.009f, 0.002f, -0.0006f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f}, false},
        {"fisheye + prism, split", (int)CameraModelType::FISHEYE,
         (int)CameraDistortionType::ThinPrism, 1000, 1500, 530, 530, 500, 750,
         {0.009f, 0.002f, -0.0006f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f}, true},
        {"equisolid, split", (int)CameraModelType::EQUISOLID,
         (int)CameraDistortionType::None, 1400, 1400, 420, 420, 700, 700, {}, true},
        {"equirectangular, cube map", (int)CameraModelType::EQUIRECTANGULAR,
         (int)CameraDistortionType::None, 1024, 512,
         1024.0f / 6.28318530718f, 1024.0f / 6.28318530718f, 512, 256, {}, true},
    };
    // Three planes, none of them axis-aligned, so a swapped axis cannot pass.
    const double planes[3][3] = {{0.0, 0.0, 1.0}, {0.35, -0.25, 0.90},
                                 {-0.5, 0.4, 0.77}};
    const double dist_to_plane = 4.0;

    int failures = 0;
    for (const Case& c : cases) {
        app::GeometryCamera cam;
        cam.model = c.model;
        cam.distortion = c.tier;
        cam.width = c.w;
        cam.height = c.h;
        cam.fx = c.fx; cam.fy = c.fy; cam.cx = c.cx; cam.cy = c.cy;
        std::copy(std::begin(c.dist), std::end(c.dist), std::begin(cam.dist));

        app::GeometryWarp warp;
        // The coarsest granularity either model asks for. The check is about
        // cameras; this only decides the sizes it runs them at.
        const int patch = 28;
        // Uncapped faces on purpose: what is left after a correct rotation is
        // bilinear interpolation of a curve, and that error falls with the
        // square of the face's pixels.
        warp.plan(cam, c.w / patch * patch, c.h / patch * patch, c.split, patch, 0,
                  app::FaceRes::Source, 0, true);

        const double* axes = warp.faceAxes();
        int64_t map_failures = 0, mapped = 0;
        for (int k = 0; k < warp.faces(); ++k) {
            const int fw = warp.faceWidth(k), fh = warp.faceHeight(k);
            const auto& mapping = warp.faceSourcePixels(k);
            const auto& validity = warp.faceValidity(k);
            for (int y = 0; y < fh; y += std::max(1, fh / 17))
                for (int x = 0; x < fw; x += std::max(1, fw / 19)) {
                    const size_t i = (size_t)y * fw + x;
                    double source[2];
                    const bool valid = warp.faceToSource(k, x + 0.5, y + 0.5, source);
                    const bool in_bounds = valid && source[0] < c.w && source[1] < c.h;
                    const int64_t index = in_bounds ? (int64_t)source[1] * c.w + (int64_t)source[0] : -1;
                    if (warp.faceSourceIndices(k)[i] != index) ++map_failures;
                    if (valid != (validity[i] > 0)) { ++map_failures; continue; }
                    if (!valid) continue;
                    ++mapped;
                    const double dx = source[0] - mapping[2 * i] * (double)c.w / warp.sampleWidth();
                    const double dy = source[1] - mapping[2 * i + 1] * (double)c.h / warp.sampleHeight();
                    double unit[3];
                    const auto ray = warp.faceRay(k, x + 0.5, y + 0.5);
                    const double length = std::sqrt(ray[0] * ray[0] + ray[1] * ray[1] + ray[2] * ray[2]);
                    if (std::hypot(dx, dy) > 1e-3 ||
                        !camhost::generate_ray((source[0] - cam.cx) / cam.fx, (source[1] - cam.cy) / cam.fy,
                                                cam.model, cam.distortion, cam.dist, unit)) { ++map_failures; continue; }
                    for (int m = 0; m < 3; ++m)
                        if (std::fabs(unit[m] - ray[m] / length) > 1e-6) ++map_failures;
                }
        }
        if (map_failures || mapped == 0) ++failures;
        std::printf("  %s %-30s source mapping: %lld valid, %lld failures\n",
                    map_failures == 0 && mapped > 0 ? "ok  " : "FAIL", c.name,
                    (long long)mapped, (long long)map_failures);
        // The plane as each face would see it: `fd` its own z-depth, `fn` its
        // own frame's normal.
        auto face_gt = [&](const double nn3[3], std::vector<std::vector<float>>& fd,
                           std::vector<std::vector<float>>& fn) {
            fd.assign((size_t)warp.faces(), {});
            fn.assign((size_t)warp.faces(), {});
            for (int k = 0; k < warp.faces(); ++k) {
                const int fw = warp.faceWidth(k), fh = warp.faceHeight(k);
                fd[k].assign((size_t)fw * fh, 0.0f);
                fn[k].assign(fd[k].size() * 3, 0.0f);
                for (int y = 0; y < fh; ++y)
                    for (int x = 0; x < fw; ++x) {
                        const double tx = -1.0 + 2.0 * (x + 0.5) / fw;
                        const double ty = -1.0 + 2.0 * (y + 0.5) / fh;
                        double r[3], ax[3], ay[3], az[3];
                        if (axes) {
                            const double* a = axes + (size_t)k * 9;
                            for (int m = 0; m < 3; ++m) {
                                ax[m] = a[m]; ay[m] = a[3+m]; az[m] = a[6+m];
                                r[m] = az[m] + tx * ax[m] + ty * ay[m];
                            }
                            // The extent lives in the axis lengths; the frame
                            // a normal is written in does not.
                            const double lx = std::sqrt(ax[0]*ax[0]+ax[1]*ax[1]+ax[2]*ax[2]);
                            const double ly = std::sqrt(ay[0]*ay[0]+ay[1]*ay[1]+ay[2]*ay[2]);
                            for (int m = 0; m < 3; ++m) { ax[m] /= lx; ay[m] /= ly; }
                        } else {
                            // One face: its frame is the camera's, and tx, ty
                            // are not what indexes it -- the face pixel is the
                            // camera's own normalized coordinate.
                            const double fx = cam.fx * (double)warp.outWidth() / c.w;
                            const double fy = cam.fy * (double)warp.outHeight() / c.h;
                            const double cx = cam.cx * (double)warp.outWidth() / c.w;
                            const double cy = cam.cy * (double)warp.outHeight() / c.h;
                            r[0] = (x + 0.5 - cx) / fx;
                            r[1] = (y + 0.5 - cy) / fy;
                            r[2] = 1.0;
                            ax[0]=1; ax[1]=0; ax[2]=0;
                            ay[0]=0; ay[1]=1; ay[2]=0;
                            az[0]=0; az[1]=0; az[2]=1;
                        }
                        const double dot = nn3[0]*r[0] + nn3[1]*r[1] + nn3[2]*r[2];
                        const size_t i = (size_t)y * fw + x;
                        // The plane at face z-depth t, where the face's own z
                        // is r . az and r was built with r . az == 1; a ray
                        // that grazes or misses it has no depth, as a mask says.
                        fd[k][i] = dot > 0.05 ? (float)(dist_to_plane / dot) : 0.0f;
                        fn[k][i * 3 + 0] =
                            (float)(nn3[0]*ax[0] + nn3[1]*ax[1] + nn3[2]*ax[2]);
                        fn[k][i * 3 + 1] =
                            (float)(nn3[0]*ay[0] + nn3[1]*ay[1] + nn3[2]*ay[2]);
                        fn[k][i * 3 + 2] =
                            (float)(nn3[0]*az[0] + nn3[1]*az[1] + nn3[2]*az[2]);
                    }
            }
        };

        double worst_n = 0, worst_z = 0, worst_r = 0, worst_align = 0;
        int64_t sky_reach = 0, sky_leak = 0, sky_lost = 0;
        for (const double(&n)[3] : planes) {
            const double len = std::sqrt(n[0]*n[0] + n[1]*n[1] + n[2]*n[2]);
            const double nn3[3] = {n[0]/len, n[1]/len, n[2]/len};

            std::vector<std::vector<float>> fd, fn;
            face_gt(nn3, fd, fn);

            std::vector<float> dz, dr, nrm;
            warp.gather(fd, fn, {}, false, &dz, &nrm);
            warp.gather(fd, fn, {}, true, &dr, nullptr);

            const double sx = (double)warp.outWidth() / c.w;
            const double sy = (double)warp.outHeight() / c.h;
            const double fx = cam.fx * sx, fy = cam.fy * sy;
            const double cx = cam.cx * sx, cy = cam.cy * sy;
            for (int y = 0; y < warp.outHeight(); ++y)
                for (int x = 0; x < warp.outWidth(); ++x) {
                    const size_t i = (size_t)y * warp.outWidth() + x;
                    if (dz[i] == 0.0f) continue;
                    double r[3];
                    if (!camhost::generate_ray((x + 0.5 - cx) / fx, (y + 0.5 - cy) / fy,
                                               cam.model, cam.distortion, cam.dist, r))
                        continue;
                    const double dot = nn3[0]*r[0] + nn3[1]*r[1] + nn3[2]*r[2];
                    if (dot < 0.25) continue;   // grazing: the plane is edge-on
                    const double want_ray = dist_to_plane / dot;
                    const double want_z = want_ray * r[2];
                    worst_r = std::fmax(worst_r, std::fabs(dr[i] - want_ray) / want_ray);
                    worst_z = std::fmax(worst_z, std::fabs(dz[i] - want_z) /
                                                     std::fmax(std::fabs(want_z), 1e-6));
                    const double c_ang = nrm[i*3+0]*nn3[0] + nrm[i*3+1]*nn3[1] +
                                         nrm[i*3+2]*nn3[2];
                    worst_n = std::fmax(worst_n,
                                        std::acos(std::fmin(1.0, std::fmax(-1.0, c_ang))));
                }

            if (!warp.split()) continue;

            // Face 0 calls everything sky: wherever it saw the frame the output
            // must be empty, and nowhere else may change.
            {
                const size_t K = (size_t)warp.faces();
                std::vector<std::vector<float>> ones(K), sky(K);
                ones[0].assign(fd[0].size(), 1.0f);
                sky[0].assign(fd[0].size(), 0.0f);
                std::vector<float> reach, dm, nm;
                warp.gather(ones, {}, {}, true, &reach, nullptr);
                warp.gather(fd, fn, sky, true, &dm, &nm);
                for (size_t i = 0; i < dr.size(); ++i) {
                    const bool kept = dm[i] > 0.0f || nm[i * 3] != 0.0f ||
                                      nm[i * 3 + 1] != 0.0f || nm[i * 3 + 2] != 0.0f;
                    if (reach[i] > 0.0f) {
                        ++sky_reach;
                        if (kept) ++sky_leak;
                    } else if ((dr[i] > 0.0f) != (dm[i] > 0.0f)) {
                        ++sky_lost;
                    }
                }
            }

            // Hand the faces that same plane at deliberately different
            // scales and the blend should put them back on one. The gauge is
            // free, so this measures the ratio's SPREAD, not the ratio.
            for (int k = 0; k < warp.faces(); ++k) {
                const float s = (float)std::exp(0.5 * ((k % 4) - 1.5));
                for (float& v : fd[(size_t)k]) v *= s;
            }
            std::vector<float> misfit;
            warp.gather(fd, {}, {}, true, &dr, nullptr);
            for (int y = 0; y < warp.outHeight(); ++y)
                for (int x = 0; x < warp.outWidth(); ++x) {
                    const size_t i = (size_t)y * warp.outWidth() + x;
                    if (dr[i] == 0.0f) continue;
                    double r[3];
                    if (!camhost::generate_ray((x + 0.5 - cx) / fx, (y + 0.5 - cy) / fy,
                                               cam.model, cam.distortion, cam.dist, r))
                        continue;
                    const double dot = nn3[0]*r[0] + nn3[1]*r[1] + nn3[2]*r[2];
                    if (dot < 0.25) continue;
                    misfit.push_back((float)std::log(dr[i] * dot / dist_to_plane));
                }
            if (misfit.size() > 100) {
                std::sort(misfit.begin(), misfit.end());
                worst_align = std::fmax(
                    worst_align,
                    misfit[misfit.size() * 99 / 100] - misfit[misfit.size() / 100]);
            }
        }
        // Bilinear resampling of a smooth but curved field is what is left; a
        // rotation or a scale error is orders of magnitude above these. A face
        // reaching the rim only half in frame does not vote, hence the slack.
        const bool ok = worst_n < 0.02 && worst_z < 0.02 && worst_r < 0.02 &&
                        worst_align < 0.05 && sky_leak <= sky_reach / 200 && sky_lost == 0;
        if (!ok) ++failures;
        std::printf("  %s %-30s faces %d  normal %.4f deg  z %.2e  ray %.2e"
                    "  realign %.3f  sky leak %lld / %lld lost %lld\n",
                    ok ? "ok  " : "FAIL", c.name, warp.faces(),
                    worst_n * 57.2957795, worst_z, worst_r, worst_align,
                    (long long)sky_leak, (long long)sky_reach, (long long)sky_lost);
    }

    // A native frame hands back distance and camera-frame normals per pixel;
    // the gather must give them back unchanged, and z as distance times ray z.
    std::printf("\n  native frames (a model that reads the lens)\n");
    for (const Case& c : cases) {
        app::GeometryCamera cam;
        cam.model = c.model;
        cam.distortion = c.tier;
        cam.width = c.w;
        cam.height = c.h;
        cam.fx = c.fx; cam.fy = c.fy; cam.cx = c.cx; cam.cy = c.cy;
        std::copy(std::begin(c.dist), std::end(c.dist), std::begin(cam.dist));
        app::GeometryWarp warp;
        if (c.model == (int)CameraModelType::EQUIRECTANGULAR) {
            // Two fisheye faces: a sphere round the camera comes back whole, and
            // a scale error on one face is taken out across the seam.
            const int ow = c.w / 2, oh = c.h / 2;
            warp.planNative(cam, ow, oh, 16);
            const double R = 4.0;
            std::vector<std::vector<float>> fd(2), fn(2);
            for (int k = 0; k < warp.faces() && k < 2; ++k) {
                const int fw = warp.faceWidth(k), fh = warp.faceHeight(k);
                const double* a = warp.faceAxes() + 9 * k;
                fd[k].assign((size_t)fw * fh, 0.0f);
                fn[k].assign((size_t)fw * fh * 3, 0.0f);
                for (int y = 0; y < fh; ++y)
                    for (int x = 0; x < fw; ++x) {
                        const size_t i = (size_t)y * fw + x;
                        if (warp.faceValidity(k)[i] == 0.0f) continue;
                        const auto r = warp.faceRay(k, x + 0.5, y + 0.5);
                        const double l = std::sqrt(r[0]*r[0] + r[1]*r[1] + r[2]*r[2]);
                        fd[k][i] = (float)R;
                        for (int m = 0; m < 3; ++m)
                            fn[k][i * 3 + m] = (float)(-(r[0]*a[3*m] + r[1]*a[3*m+1] + r[2]*a[3*m+2]) / l);
                    }
            }
            std::vector<float> dr, nrm, dr2;
            warp.gather(fd, fn, {}, true, &dr, &nrm);
            for (float& d : fd[1]) d *= 1.5f;
            warp.gather(fd, fn, {}, true, &dr2, nullptr);
            const size_t n = (size_t)ow * oh;
            const double fx = cam.fx * 0.5, fy = cam.fy * 0.5, cx = cam.cx * 0.5, cy = cam.cy * 0.5;
            double worst_r = 0, worst_n = 0, lo = 1e30, hi = 0;
            int64_t holes = 0;
            for (size_t i = 0; i < n; ++i) {
                if (!(dr[i] > 0.0f) || !(dr2[i] > 0.0f)) { ++holes; continue; }
                worst_r = std::fmax(worst_r, std::fabs(dr[i] - R) / R);
                lo = std::fmin(lo, dr2[i]);
                hi = std::fmax(hi, dr2[i]);
                double r[3];
                camhost::generate_ray((i % ow + 0.5 - cx) / fx, (i / ow + 0.5 - cy) / fy, cam.model,
                                      cam.distortion, cam.dist, r);
                const double l = std::sqrt(r[0]*r[0] + r[1]*r[1] + r[2]*r[2]);
                for (int m = 0; m < 3; ++m)
                    worst_n = std::fmax(worst_n, std::fabs(nrm[i * 3 + m] + r[m] / l));
            }
            const double seam = hi / lo - 1.0;
            const bool ok = warp.native() && warp.faces() == 2 && holes == 0 && worst_r < 1e-5 &&
                            worst_n < 1e-4 && seam < 1e-3 && warp.defaultRayDepth();
            if (!ok) ++failures;
            std::printf("  %s %-30s 2 fisheyes at %d  ray %.1e  normal %.1e  holes %lld"
                        "  1.5x face realigned to %.1e\n",
                        ok ? "ok  " : "FAIL", c.name, warp.faceWidth(0), worst_r, worst_n,
                        (long long)holes, seam);
            continue;
        }
        const int ow = c.w / 2, oh = c.h / 2;
        warp.planNative(cam, ow, oh);
        const double fx = cam.fx * 0.5, fy = cam.fy * 0.5, cx = cam.cx * 0.5, cy = cam.cy * 0.5;
        const size_t n = (size_t)ow * oh;
        std::vector<std::vector<float>> fd(1, std::vector<float>(n, 0.0f)), fn(1);
        std::vector<double> rz(n, 0.0);
        fn[0].assign(n * 3, 0.0f);
        const double* nn3 = planes[1];
        const double len = std::sqrt(nn3[0]*nn3[0] + nn3[1]*nn3[1] + nn3[2]*nn3[2]);
        for (size_t i = 0; i < n; ++i) {
            const int x = (int)(i % ow), y = (int)(i / ow);
            double r[3];
            if (!camhost::generate_ray((x + 0.5 - cx) / fx, (y + 0.5 - cy) / fy, cam.model,
                                       cam.distortion, cam.dist, r))
                continue;
            const double l = std::sqrt(r[0]*r[0] + r[1]*r[1] + r[2]*r[2]);
            const double dot = (nn3[0]*r[0] + nn3[1]*r[1] + nn3[2]*r[2]) / (l * len);
            if (dot < 0.05) continue;
            fd[0][i] = (float)(dist_to_plane / dot);
            rz[i] = r[2] / l;
            for (int m = 0; m < 3; ++m) fn[0][i * 3 + m] = (float)(nn3[m] / len);
        }
        std::vector<float> dz, dr, nrm;
        warp.gather(fd, fn, {}, false, &dz, &nrm);
        warp.gather(fd, fn, {}, true, &dr, nullptr);
        double worst_r = 0, worst_z = 0, worst_n = 0;
        int64_t behind = 0;
        for (size_t i = 0; i < n; ++i) {
            if (fd[0][i] <= 0.0f) continue;
            worst_r = std::fmax(worst_r, std::fabs(dr[i] - fd[0][i]) / fd[0][i]);
            if (rz[i] <= 1e-6) {
                behind += dz[i] != 0.0f;
                continue;
            }
            const double want_z = fd[0][i] * rz[i];
            worst_z = std::fmax(worst_z, std::fabs(dz[i] - want_z) / want_z);
            for (int m = 0; m < 3; ++m)
                worst_n = std::fmax(worst_n, std::fabs(nrm[i * 3 + m] - fn[0][i * 3 + m]));
        }
        const bool ray_ok = warp.defaultRayDepth() ==
            camhost::splits_to_pinhole_faces(cam.model, cam.width, cam.height, cam.fx, cam.fy);
        const bool ok = warp.native() && warp.faces() == 1 && worst_r < 1e-5 &&
                        worst_z < 1e-5 && worst_n < 1e-5 && behind == 0 && ray_ok;
        if (!ok) ++failures;
        std::printf("  %s %-30s ray %.1e  z %.1e  normal %.1e  ray depth by default: %s\n",
                    ok ? "ok  " : "FAIL", c.name, worst_r, worst_z, worst_n,
                    warp.defaultRayDepth() ? "yes" : "no");
    }

    // --face-res on a frame four times the map: output must cost less than
    // source, and no face may fall under the floor the frame could have met.
    std::printf("\n  --face-res output against source, maps at 1064\n");
    for (const Case& c : cases) {
        if (!c.split) continue;
        app::GeometryCamera cam;
        cam.model = c.model;
        cam.distortion = c.tier;
        cam.width = c.w * 4;
        cam.height = c.h * 4;
        cam.fx = c.fx * 4; cam.fy = c.fy * 4; cam.cx = c.cx * 4; cam.cy = c.cy * 4;
        std::copy(std::begin(c.dist), std::end(c.dist), std::begin(cam.dist));
        const double s = 1064.0 / std::max(cam.width, cam.height);
        const int ow = (int)(cam.width * s), oh = (int)(cam.height * s);
        const int64_t floor_px = app::GeometryModel::minFacePixels();
        app::GeometryWarp out, src;
        out.plan(cam, ow, oh, true, 1, 1064, app::FaceRes::Output, floor_px);
        src.plan(cam, ow, oh, true, 1, 1064, app::FaceRes::Source, floor_px);
        int64_t px_out = 0, px_src = 0;
        bool floor_ok = out.faces() == src.faces();
        for (int k = 0; k < out.faces() && floor_ok; ++k) {
            const int64_t po = (int64_t)out.faceWidth(k) * out.faceHeight(k);
            const int64_t ps = (int64_t)src.faceWidth(k) * src.faceHeight(k);
            px_out += po;
            px_src += ps;
            // 2% for sides snapped to whole pixels.
            floor_ok = po * 1.02 >= (double)std::min(floor_px, ps);
        }
        const bool ok = floor_ok && px_out < px_src;
        if (!ok) ++failures;
        std::printf("  %s %-30s %.2f Mpx against %.2f Mpx\n", ok ? "ok  " : "FAIL",
                    c.name, px_out / 1e6, px_src / 1e6);
    }

    // The closed form that decided how many faces there were, against
    // counting the pixels it integrates -- of the ideal lens, which is what it
    // claims to measure (data/CameraMath.h).
    std::printf("\n  --split auto / --input-depth-is-ray-depth threshold at 0.75\n");
    for (const Case& c : cases) {
        const float zero[kCameraDistortionParams] = {};
        const int tier = (int)CameraDistortionType::None;
        const double got = camhost::pinhole_coverage(c.model, c.w, c.h, c.fx, c.fy);
        const char* verdict = camhost::splits_to_pinhole_faces(
            c.model, c.w, c.h, c.fx, c.fy) ? "split" : "undistort";
        // Only the two angular models integrate anything; a perspective lens
        // is 1 by definition and a panorama is 0 by fiat.
        if (c.model != (int)CameraModelType::FISHEYE &&
            c.model != (int)CameraModelType::EQUISOLID) {
            std::printf("  ok   %-30s coverage %.4f  (by definition)   %s\n", c.name,
                        got, verdict);
            continue;
        }
        int64_t inside = 0, total = 0;
        for (int y = 0; y < 512; ++y)
            for (int x = 0; x < 512; ++x) {
                const double u = ((x + 0.5) / 512 * c.w - c.w * 0.5) / c.fx;
                const double v = ((y + 0.5) / 512 * c.h - c.h * 0.5) / c.fy;
                double r[3];
                ++total;
                if (!camhost::generate_ray(u, v, c.model, tier, zero, r)) continue;
                if (r[2] <= 0) continue;
                if (std::fabs(r[0] / r[2]) * c.fx <= c.w * 0.5 &&
                    std::fabs(r[1] / r[2]) * c.fy <= c.h * 0.5)
                    ++inside;
            }
        const double want = (double)inside / (double)total;
        const bool ok = std::fabs(got - want) < 0.01;
        if (!ok) ++failures;
        std::printf("  %s %-30s coverage %.4f  (counted %.4f)  %s\n",
                    ok ? "ok  " : "FAIL", c.name, got, want, verdict);
    }

    // The trainer's split: every ray the lens holds must land in a face, and
    // the faces should hold fewer pixels than the uncropped split they replace.
    std::printf("\n  trainer split (camhost::plan_split_faces)\n");
    for (const Case& c : cases) {
        if (c.model == (int)CameraModelType::PINHOLE) continue;
        camhost::Camera hc;
        hc.model = c.model; hc.tier = c.tier;
        hc.width = c.w; hc.height = c.h;
        hc.fx = c.fx; hc.fy = c.fy; hc.cx = c.cx; hc.cy = c.cy;
        std::copy(std::begin(c.dist), std::end(c.dist), std::begin(hc.dist));
        // With the back frame, so a lens seen past 135 degrees is checked for
        // the coverage the whole cube owes it, not the trainer's default five.
        const std::vector<camhost::SplitFace> faces =
            camhost::plan_split_faces(hc, camhost::FaceFit::Uniform, true);
        const bool equi = c.model == (int)CameraModelType::EQUIRECTANGULAR;
        const double* table = equi ? camhost::equirect_face_axes()
                                   : camhost::fisheye_face_axes();
        const int K = equi ? 6 : 5;
        const int S = 2 * (((int)std::ceil(std::sqrt((double)c.w * c.h / K)) + 1) / 2);
        int64_t seen = 0, missed = 0;
        for (int y = 0; y < 256; ++y)
            for (int x = 0; x < 256; ++x) {
                const double px = (x + 0.5) / 256 * c.w, py = (y + 0.5) / 256 * c.h;
                double r[3], back[2];
                const double fx = equi ? c.w / 6.28318530718 : hc.fx;
                const double fy = equi ? fx : hc.fy;
                const double cx = equi ? c.w * 0.5 : hc.cx;
                const double cy = equi ? c.h * 0.5 : hc.cy;
                if (!camhost::generate_ray((px - cx) / fx, (py - cy) / fy,
                                           c.model, c.tier, c.dist, r))
                    continue;
                if (!camhost::ray_in_frame(hc, r, back)) continue;
                ++seen;
                bool hit = false;
                for (const camhost::SplitFace& f : faces) {
                    const double* a = table + 9 * f.face;
                    const double z = a[6]*r[0] + a[7]*r[1] + a[8]*r[2];
                    if (z <= 1e-12) continue;
                    const double u = (a[0]*r[0] + a[1]*r[1] + a[2]*r[2]) / z;
                    const double v = (a[3]*r[0] + a[4]*r[1] + a[5]*r[2]) / z;
                    const double fpx = u * f.fx + f.cx, fpy = v * f.fy + f.cy;
                    if (fpx >= 0 && fpx <= f.width && fpy >= 0 && fpy <= f.height) {
                        hit = true;
                        break;
                    }
                }
                if (!hit) ++missed;
            }
        double px = 0;
        for (const camhost::SplitFace& f : faces) px += (double)f.width * f.height;
        const double uncropped = (double)K * S * S;
        // Rays at the very rim round either way; anything more is a hole. A
        // lens seen past 135 degrees earns a back face, never more than a cube.
        const bool ok = seen > 0 && missed <= seen / 500 + 1 && px <= 6.0 * S * S + 1;
        if (!ok) ++failures;
        std::printf("  %s %-30s faces %d of %dx%d  pixels %.0f%% of uncropped"
                    "  uncovered %lld / %lld\n",
                    ok ? "ok  " : "FAIL", c.name, (int)faces.size(),
                    faces.empty() ? 0 : faces[0].width,
                    faces.empty() ? 0 : faces[0].height,
                    100.0 * px / uncropped, (long long)missed, (long long)seen);
    }

    std::printf("\n%s\n", failures ? "FAILURES" : "camera round trip is exact");
    return failures || output_failures ? 1 : 0;
}

std::string camera_key(const ParsedDataset& ds, int64_t i) {
    std::string k;
    k.reserve(96);
    auto num = [&](double v) { k += std::to_string(v) + ","; };
    num(ds.camera_models[(size_t)i]);
    num(ds.camera_distortions[(size_t)i]);
    num(ds.widths[(size_t)i]);
    num(ds.heights[(size_t)i]);
    for (int j = 0; j < 4; ++j) num(ds.intrins[(size_t)i * 4 + j]);
    for (int j = 0; j < kCameraDistortionParams; ++j)
        num(ds.dist_coeffs[(size_t)i * kCameraDistortionParams + j]);
    if (!ds.redistort.empty()) {
        num(ds.redistort[(size_t)i].source_model);
        for (int j = 0; j < 16; ++j) num(ds.redistort[(size_t)i].params[j]);
    }
    return k;
}

int complete_output_self_check(const fs::path& root) {
    fs::create_directories(root / "images");
    fs::create_directories(root / "normals");
    fs::create_directories(root / "depths");
    // Enough metadata to plan native frames, but no tensors a predictor could load.
    const auto model = root / "empty.sswp";
    {
        constexpr char toc[] = "@task geometry\n";
        constexpr char header[16] = {'S', 'S', 'W', 'P', 1, 0, 0, 0, sizeof(toc) - 1};
        std::ofstream out(model, std::ios::binary);
        out.write(header, sizeof header).write(toc, sizeof(toc) - 1);
        out.close();
        NN_CHECK(out, "cannot write geometry pack fixture");
    }
    {
        std::ofstream out(root / "transforms.json");
        out << R"({"camera_model":"PINHOLE","w":4,"h":3,"fl_x":4,"fl_y":4,)"
               R"("cx":2,"cy":1.5,"frames":[{"file_path":"images/source.png",)"
               R"("transform_matrix":[[1,0,0,0],[0,1,0,0],[0,0,1,0],[0,0,0,1]]}]})";
    }
    nn::Image image;
    image.width = 4; image.height = 3; image.channels = 3;
    image.data.assign(36, 127);
    NN_CHECK(nn::save_image(image, (root / "images/source.png").string(), -1),
             "cannot write complete-output source fixture");
    DatasetParserConfig cfg;
    cfg.require_image_files = false;
    cfg.probe_image_size = probe_image_size;
    const auto ds = parse_dataset(root.string(), cfg, "");
    Options o;
    o.model = model.string();
    o.max_size = 0;
    o.split = Tri::No;
    const std::string model_key = o.model + "|" + spirula::sha256_file(o.model);
    const auto key = geometry_input_key(o, model_key,
        spirula::sha256_file(ds.image_filenames[0]), camera_key(ds, 0), 4, 3, 1, nullptr);
    const auto normal = root / "normals/source.png";
    const auto depth = root / "depths/source.png";
    NN_CHECK(app::publish_geometry_output(normal, key + "|normal|png|95",
        [&](const std::string& part) { return nn::save_image(image, part, -1); }),
        "cannot publish complete-output normal fixture");
    NN_CHECK(app::publish_geometry_output(depth, key + "|depth",
        [&](const std::string& part) {
            const std::vector<uint16_t> values(12, 1234);
            return app::save_depth_png16(part, values.data(), 4, 3);
        }), "cannot publish complete-output depth fixture");
    int failures = 0;
    const std::vector<std::string> base_args = {"geometry", root.string(), "--model",
        model.string(), "--max-size", "0", "--split", "no"};
    auto check = [&](bool good, const char* what) {
        std::printf("  %s geometry resume: %s\n", good ? "ok  " : "FAIL", what);
        if (!good) ++failures;
    };
    auto run = [&](std::vector<std::string> flags, const char* what) {
        auto args = base_args;
        args.insert(args.end(), flags.begin(), flags.end());
        std::vector<char*> argv;
        for (auto& arg : args) argv.push_back(arg.data());
        check(spirula_geometry_main((int)argv.size(), argv.data()) == 0, what);
    };
    run({}, "complete normals return before the invalid predictor loads");
    run({"--depth", "--no-normal"},
        "complete depth returns before the invalid predictor loads");
    run({"--depth"}, "complete output families return before the invalid predictor loads");
    const auto devices = nn::list_devices();
    const auto device = std::find_if(devices.begin(), devices.end(), app::worker_device_supported);
    if (device != devices.end())
        run({"--depth", "--device", device->uuid, "--worker-devices", device->uuid,
             "--worker-memory-mb", "1"},
            "complete output families return without a worker budget");
    const spirula::ImageColor color{"srgb", true};
    const auto color_key = geometry_input_key(o, model_key,
        spirula::sha256_file(ds.image_filenames[0]), camera_key(ds, 0), 4, 3, 1, &color);
    NN_CHECK(color_key != key, "per-source color must change the completion key");
    NN_CHECK(app::publish_geometry_output(normal, color_key + "|normal|png|95",
        [&](const std::string& part) { return nn::save_image(image, part, -1); }),
        "cannot publish complete-output color fixture");
    const std::string colors = spirula::write_image_colors({{".", color}});
    run({"--image-colors", colors},
        "per-source color matches the completion key before the predictor loads");

    if (device == devices.end()) {
        std::puts("  skip geometry resume: worker admission requires a Vulkan GPU");
        return failures;
    }
    fs::copy_file(root / "images/source.png", root / "images/pending.png");
    {
        constexpr const char* pose =
            R"("transform_matrix":[[1,0,0,0],[0,1,0,0],[0,0,1,0],[0,0,0,1]]})";
        std::ofstream out(root / "transforms.json");
        out << R"({"camera_model":"PINHOLE","w":4,"h":3,"fl_x":4,"fl_y":4,)"
               R"("cx":2,"cy":1.5,"frames":[{"file_path":"images/source.png",)" << pose
            << R"(,{"file_path":"images/pending.png",)" << pose << "]}";
    }

    const char* current = spirula::env("WORKERS_PER_GPU");
    const std::optional<std::string> previous = current ? std::optional<std::string>(current) : std::nullopt;
    auto set_copies = [](const std::optional<std::string>& value) {
#ifdef _WIN32
        return _putenv_s("SS_WORKERS_PER_GPU", value ? value->c_str() : "");
#else
        return value ? setenv("SS_WORKERS_PER_GPU", value->c_str(), 1) : unsetenv("SS_WORKERS_PER_GPU");
#endif
    };
    NN_CHECK(set_copies(std::string("2")) == 0, "cannot set geometry test worker count");
    auto run_pool = [&](const char* mb, bool overwrite, const char* expected, const char* what) {
        std::vector<std::string> args = {app::exe_path()};
        args.insert(args.end(), base_args.begin(), base_args.end());
        args.insert(args.end(), {"--device", device->uuid, "--worker-devices", device->uuid,
            "--worker-memory-mb", mb, "--image-colors", colors});
        if (overwrite) args.push_back("--overwrite");
        bool matched = false;
        const std::atomic<bool> cancel{false};
        const int rc = gui::run_process(args, {}, [&](const std::string& line) {
            matched |= line.find(expected) != std::string::npos;
        }, cancel);
        check(rc == 1 && matched && app::geometry_output_complete(normal, color_key + "|normal|png|95"),
              what);
    };
    constexpr const char* budget_error =
        "geometry models, warp plans and tasks exceed the shared worker memory budget";
    run_pool("17", false, "this build reads version",
             "partial resume admits one worker even when two were requested");
    run_pool("17", true, budget_error, "the same budget rejects two pending images");
    run_pool("16", false, budget_error, "explicit memory below one worker's reserve is rejected");
    NN_CHECK(set_copies(previous) == 0, "cannot restore geometry test worker count");
    return failures;
}

std::string gb(uint64_t b) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.1f GB", b / 1e9);
    return buf;
}

// Checks the disk before anything streams: a 45 GB install that fails at 80%
// for want of space is the failure this exists to prevent.
int install_model(const std::string& id, bool depth, bool normal) {
    const app::GeometryInstall need = app::geometry_install_needs(id, depth, normal);
    if (!need.needed()) return 0;
    std::printf("%s\n", format(G::log_install_plan, {id, gb(need.download), gb(need.disk),
                                                     need.where, gb(need.free)})
                            .c_str());
    if (!need.fits()) {
        std::fprintf(stderr, "%s\n", format(G::err_install_disk,
                                            {id, gb(need.disk), need.where, gb(need.free),
                                             gb(need.spare)})
                                         .c_str());
        return 1;
    }
    const double t0 = nn::now_ms();
    double last = 0;
    app::geometry_install(id, depth, normal, [&](uint64_t done, uint64_t total) {
        const double now = nn::now_ms();
        if (now - last < 1000 && done < total) return;
        last = now;
        char d[16], t[16], r[16];
        std::snprintf(d, sizeof d, "%.1f", done / 1e9);
        std::snprintf(t, sizeof t, "%.1f", total / 1e9);
        std::snprintf(r, sizeof r, "%.0f", done / 1e3 / std::max(now - t0, 1.0));
        std::printf("\r%s   ", format(G::log_install_progress, {id, d, t, r}).c_str());
        std::fflush(stdout);
    }, nullptr);
    std::printf("\n%s\n", format(G::log_install_done,
                                  {id, format_duration((nn::now_ms() - t0) / 1000.0)})
                               .c_str());
    return 0;
}

}  // namespace

int spirula_geometry_main(int argc, char** argv) {
    app::set_program_name(argc > 0 ? argv[0] : nullptr, "spirula geometry");
    Options o;
    std::string device;
    // An explicit --device, including an empty one: `--device ""` is the
    // caller's Auto, which must beat SS_VK_DEVICE the way a chosen index does.
    bool device_set = false;
    bool worker_memory_set = false;

    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto next = [&]() -> const char* {
            if (i + 1 >= argc) std::exit(app::missing_value(a));
            return argv[++i];
        };
        // For a value outside the flag's choices: argv[i] is that value.
        auto bad_value = [&] { return app::unexpected_argument(a + " " + argv[i]); };
        if (a == "--help" || a == "-h") { usage(); return 0; }
        else if (a == "--check") return self_check();
        else if (a == "--image-dir") o.image_dir = next();
        else if (a == "--model") o.model = next();
        else if (a == "--install") o.install = next();
        else if (a == "--max-size") o.max_size = std::atoi(next());
        else if (a == "--num-tokens") o.num_tokens = std::atoi(next());
        else if (a == "--refine-steps") o.refine_steps = std::max(0, std::atoi(next()));
        else if (a == "--depth") o.want_depth = true;
        else if (a == "--no-normal") o.want_normal = false;
        else if (a == "--normal-format") {
            o.normal_format = next();
            if (o.normal_format != "png" && o.normal_format != "jpg") return bad_value();
        }
        else if (a == "--jpeg-quality") o.jpeg_quality = std::atoi(next());
        else if (a == "--depth-units") {
            const std::string v = next();
            o.depth_mm = v == "mm";
            if (!o.depth_mm && v != "relative") return bad_value();
        }
        else if (a == "--ray-depth") { if (!tri(next(), o.ray_depth)) return bad_value(); }
        else if (a == "--split") { if (!tri(next(), o.split)) return bad_value(); }
        else if (a == "--face-res") {
            const std::string v = next();
            if (v == "output") o.face_res = app::FaceRes::Output;
            else if (v == "source") o.face_res = app::FaceRes::Source;
            else return bad_value();
        }
        else if (a == "--overwrite") o.overwrite = true;
        else if (a == "--worker") o.worker = true;
        else if (a == "--worker-threads") o.worker_threads = std::max(1, std::atoi(next()));
        else if (a == "--worker-devices") o.worker_devices = next();
        else if (a == "--worker-memory-mb") {
            const std::string value = next();
            try {
                size_t end = 0;
                const auto mb = std::stoull(value, &end);
                if (value.empty() || value[0] == '-' || end != value.size() || mb == 0 ||
                    mb > std::numeric_limits<uint64_t>::max() / (1024 * 1024))
                    throw std::invalid_argument("range");
                o.worker_memory = mb * 1024 * 1024;
                worker_memory_set = true;
            } catch (...) {
                std::fprintf(stderr, "--worker-memory-mb needs a positive integer\n");
                return 2;
            }
        }
        else if (a == "--image-colors") {
            try {
                o.image_colors = spirula::read_image_colors(json_parse(next()));
            } catch (const std::exception& e) {
                std::fprintf(stderr, "--image-colors: %s\n", e.what());
                return 2;
            }
        }
        else if (a == "--image-gamut") o.image_gamut = next();
        else if (a == "--image-linear") o.image_is_linear = true;
        else if (a == "--no-image-linear") o.image_is_linear = false;
        else if (a == "--image-exposure") {
            if (!colorspace::parse_exposure(next(), o.image_exposure)) return bad_value();
        }
        else if (a == "--device") { device = next(); device_set = true; }
        else if (!a.empty() && a[0] == '-') {
            return app::unknown_option(a);
        } else if (o.dataset.empty()) o.dataset = a;
        else return app::unexpected_argument(a);
    }
    if (o.max_size < 0) o.max_size = app::default_geometry_size(o.model);
    if (!o.install.empty()) {
        try {
            return install_model(o.install, o.want_depth, o.want_normal);
        } catch (const std::exception& e) {
            std::fprintf(stderr, "\nerror: %s\n", e.what());
            return 1;
        }
    }
    if (o.dataset.empty()) {
        std::fprintf(stderr, "%s\n",
                     format(G::err_no_dataset, {app::program_name()}).c_str());
        return 2;
    }
    if (!o.want_depth && !o.want_normal) return 0;
    if (o.worker && (!o.worker_devices.empty() || !app::worker_begin())) return 2;
    if (o.worker) nn::set_parallel_threads(o.worker_threads);
    // Resolve once before weights load; all later stages inherit the UUID.
    // Explicit --device beats SS_VK_DEVICE, then Auto.
    const spirula::vkselect::Request req =
        spirula::vkselect::requestFrom(device, device_set);

    try {
        const unsigned copies = o.worker ? 1 : app::workers_per_gpu();
        const bool want_workers = copies > 1 || !o.worker_devices.empty();
        // ---- the dataset --------------------------------------------------
        const ParsedDataset ds = app::parse_geometry_dataset(o.dataset, o.image_dir);
        const int64_t N = ds.num_cameras;
        NN_CHECK(N > 0, "'%s' holds no images", o.dataset.c_str());

        std::vector<std::string> keys(o.worker ? 0 : (size_t)N);
        std::vector<int> group(o.worker ? 0 : (size_t)N, 0);
        std::vector<int64_t> group_first(o.worker ? 2 : 0);
        if (!o.worker) {
            std::vector<std::string> seen;
            for (int64_t i = 0; i < N; ++i) {
                keys[(size_t)i] = camera_key(ds, i);
                auto it = std::find(seen.begin(), seen.end(), keys[(size_t)i]);
                if (it == seen.end()) {
                    group[(size_t)i] = (int)seen.size();
                    seen.push_back(keys[(size_t)i]);
                    group_first.push_back(i);
                } else {
                    group[(size_t)i] = (int)(it - seen.begin());
                }
            }
        }
        if (!o.worker) std::printf("%s\n", format(G::log_dataset,
                                   {fs::path(o.dataset).filename().string(),
                                    (long long)N, (long long)group_first.size()})
                                .c_str());

        // ---- the model ------------------------------------------------------
        // Before the warps: which input sizes round-trip is the network's, and
        // Metric3D's decoder crops where MoGe resamples its own output.
        const app::GeometryInstall need =
            app::geometry_install_needs(o.model, o.want_depth, o.want_normal);
        if (need.needed()) {
            std::fprintf(stderr, "%s\n",
                         format(G::err_not_installed, {o.model, app::program_name(),
                                                       gb(need.download), gb(need.disk)})
                             .c_str());
            // Asked only at a terminal the GUI did not start (it sets SS_NO_AUTO_FETCH).
            if (!SS_ISATTY(0) || !SS_ISATTY(1) || spirula::env_on("NO_AUTO_FETCH")) return 1;
            std::fprintf(stderr, "%s", G::ask_install.get());
            std::string answer;
            std::getline(std::cin, answer);
            if (answer != "y" && answer != "Y" && answer != "yes") return 1;
            if (const int rc = install_model(o.model, o.want_depth, o.want_normal)) return rc;
        }

        const bool native_frames = app::geometry_reads_distorted_frames(o.model);
        const std::string model_path = native_frames ? ssnet::resolve_model(o.model) : o.model;
        std::string model_key = o.model;
        if (native_frames) {
            const std::string sha = nn::weights_sha256(model_path);
            NN_CHECK(!sha.empty(), "cannot hash geometry weights %s", model_path.c_str());
            model_key += "|" + sha;
        }
        // Metadata determines the patch grid without loading a predictor.
        uint64_t model_host_bytes = 0;
        const int patch = app::geometry_model_preflight(
            model_path, o.want_depth, o.want_normal, model_host_bytes);

        // ---- camera plans --------------------------------------------------
        auto make_warp = [&](size_t g) {
            app::GeometryWarp warp;
            const int64_t i = group_first[g];
            app::GeometryCamera cam;
            cam.model = ds.camera_models[(size_t)i];
            cam.distortion = ds.camera_distortions[(size_t)i];
            cam.width = ds.widths[(size_t)i];
            cam.height = ds.heights[(size_t)i];
            cam.fx = ds.intrins[(size_t)i * 4 + 0];
            cam.fy = ds.intrins[(size_t)i * 4 + 1];
            cam.cx = ds.intrins[(size_t)i * 4 + 2];
            cam.cy = ds.intrins[(size_t)i * 4 + 3];
            for (int j = 0; j < kCameraDistortionParams; ++j)
                cam.dist[j] = ds.dist_coeffs[(size_t)i * kCameraDistortionParams + j];
            if (!ds.redistort.empty() && ds.redistort[(size_t)i].source_model >= 0) {
                cam.source_model = ds.redistort[(size_t)i].source_model;
                std::copy(std::begin(ds.redistort[(size_t)i].params),
                          std::end(ds.redistort[(size_t)i].params),
                          std::begin(cam.source_params));
            }

            // The output resolution: the source frame under the longest-side
            // cap, on the patch grid so the undistort path is not cropped.
            double s = 1.0;
            if (o.max_size > 0 && std::max(cam.width, cam.height) > o.max_size)
                s = (double)o.max_size / std::max(cam.width, cam.height);
            const int ow = std::max(patch, (int)(cam.width * s) / patch * patch);
            const int oh = std::max(patch, (int)(cam.height * s) / patch * patch);

            if (native_frames && o.split != Tri::Yes) {
                warp.planNative(cam, ow, oh, patch, o.max_size, o.face_res,
                                app::GeometryModel::minFacePixels());
                return warp;
            }
            const bool split =
                o.split == Tri::Auto
                    ? camhost::splits_to_pinhole_faces(cam.model, cam.width,
                                                       cam.height, cam.fx, cam.fy)
                    : o.split == Tri::Yes;
            warp.plan(cam, ow, oh, split, patch, o.max_size, o.face_res,
                      app::GeometryModel::minFacePixels());

            return warp;
        };
        struct WarpInfo {
            int out_w, out_h, sample_w, sample_h, faces;
            uint64_t pixels;
        };
        // Prefetch and resume checks need dimensions, not resident pixel maps.
        std::vector<WarpInfo> warps(group_first.size());
        auto warp_info = [](const app::GeometryWarp& warp) {
            uint64_t pixels = 0;
            for (int k = 0; k < warp.faces(); ++k)
                pixels += (uint64_t)warp.faceWidth(k) * warp.faceHeight(k);
            return WarpInfo{warp.outWidth(), warp.outHeight(), warp.sampleWidth(),
                            warp.sampleHeight(), warp.faces(), pixels};
        };
        std::vector<uint64_t> warp_bytes(group_first.size());
        std::vector<std::string> camera_logs(group_first.size());
        // Two resident planning maps at most; hashing below caps 16 MiB buffers at eight.
        if (!o.worker) nn::parallel_for(std::min<size_t>(2, group_first.size()),
            [&](int64_t lo, int64_t hi) {
                const size_t lanes = std::min<size_t>(2, group_first.size());
                for (size_t lane = (size_t)lo; lane < (size_t)hi; ++lane)
                for (size_t g = lane; g < group_first.size(); g += lanes) {
                    const auto warp = make_warp(g);
                    warps[g] = warp_info(warp);
                    warp_bytes[g] = warp.bytes();
                    const size_t i = (size_t)group_first[g];
                    const char* model_name = camera_model_to_string(
                        (CameraModelType)ds.camera_models[i]);
                    int fw = 0, fh = 0;
                    for (int k = 0; k < warp.faces(); ++k)
                        if ((int64_t)warp.faceWidth(k) * warp.faceHeight(k) >
                            (int64_t)fw * fh) {
                            fw = warp.faceWidth(k);
                            fh = warp.faceHeight(k);
                        }
                    camera_logs[g] = warp.split()
                        ? format(warp.native() ? G::log_camera_fisheyes : G::log_camera_split,
                                 {(long long)g, model_name,
                            (long long)warp.faces(), (long long)fw, (long long)fh})
                        : format(warp.native() ? G::log_camera_native : G::log_camera_single,
                                 {(long long)g, model_name, (long long)fw, (long long)fh});
                }
            });
        if (!o.worker) for (size_t g = 0; g < group_first.size(); ++g) {
            const size_t i = (size_t)group_first[g];
            if (!ds.redistort.empty() && ds.redistort[i].source_model >= 0)
                NN_LOG_WARN("%s\n", format(G::warn_fitted_camera, {(long long)g}).c_str());
            std::printf("  %s\n", camera_logs[g].c_str());
        }

        // ---- where the output goes -----------------------------------------
        const fs::path root(o.dataset);
        const fs::path image_root = root / o.image_dir;
        const fs::path normal_dir = root / "normals";
        const fs::path depth_dir = root / "depths";
        std::error_code ec;
        if (!o.worker && o.want_normal) fs::create_directories(normal_dir, ec);
        if (!o.worker && o.want_depth) fs::create_directories(depth_dir, ec);

        // The output mirrors whatever shape `images/` has, subdirectories and
        // all -- a multi-camera capture is `images/cam0/...`, and a writer
        // that only made the top folder failed every single frame of one.
        auto out_path = [&](const fs::path& dir, int64_t i, const char* ext) {
            fs::path rel = fs::relative(fs::path(ds.image_filenames[(size_t)i]),
                                        image_root, ec);
            if (ec || rel.empty() || rel.native()[0] == '.')
                rel = fs::path(ds.image_filenames[(size_t)i]).filename();
            rel.replace_extension(ext);
            const fs::path out = dir / rel;
            if (out.has_parent_path()) fs::create_directories(out.parent_path(), ec);
            return out;
        };

        const double t_start = nn::now_ms();
        int64_t written = 0, skipped = 0, modeled = 0;
        double t_model = -1;   // when the first batch was queued

        // Settled before any frame is read, so the next one can be decoded
        // while the network runs on this one.
        struct Todo {
            int64_t i = 0;
            size_t g = 0;
            fs::path np, dp;
            bool normal = false, depth = false;
            std::string key;
        };
        std::vector<Todo> todo;
        std::vector<Todo> retained;
        std::set<fs::path> owned;
        // Saved by the parent before workers start, so their checks are stats.
        spirula::HashLedger source_ledger(root / app::kGeometryHashLedger);
        std::vector<std::string> source_hashes(o.worker ? 0 : (size_t)N);
        if (!o.worker) {
            nn::parallel_for(std::min<int64_t>(8, N), [&](int64_t lo, int64_t hi) {
                const int64_t lanes = std::min<int64_t>(8, N);
                for (int64_t lane = lo; lane < hi; ++lane)
                for (int64_t i = lane; i < N; i += lanes) {
                    auto& hash = source_hashes[(size_t)i];
                    hash = source_ledger.get(ds.image_filenames[(size_t)i]);
                    NN_CHECK(!hash.empty(), "cannot hash geometry source %s",
                             ds.image_filenames[(size_t)i].c_str());
                }
            });
            source_ledger.save();
        }
        auto color_for = [&](size_t i) {
            return o.image_colors.empty() ? nullptr : spirula::image_color_for(
                o.image_colors, fs::path(ds.image_filenames[i]).lexically_relative(image_root));
        };
        auto input_key = [&](const std::string& source, const std::string& camera,
                             const WarpInfo& warp, size_t i) {
            return geometry_input_key(o, model_key, source, camera, warp.out_w, warp.out_h,
                                      warp.faces, color_for(i));
        };
        if (!o.worker) for (int64_t i = 0; i < N; ++i) {
            // out_path creates the folder it names, so a map that was not asked
            // for must not have its path built: it would leave an empty depths/
            // in the dataset for a normals-only run.
            Todo t;
            t.i = i;
            t.g = (size_t)group[(size_t)i];
            if (o.want_normal)
                t.np = out_path(normal_dir, i, o.normal_format == "jpg" ? ".jpg" : ".png");
            if (o.want_depth) t.dp = out_path(depth_dir, i, ".png");
            if (want_workers) {
                for (const auto& path : {t.np, t.dp}) {
                    if (path.empty()) continue;
                    auto canonical = fs::weakly_canonical(path).generic_string();
#ifdef _WIN32
                    std::transform(canonical.begin(), canonical.end(), canonical.begin(),
                        [](unsigned char c) { return (char)std::tolower(c); });
#endif
                    NN_CHECK(owned.insert(canonical).second,
                             "multiple images own geometry output %s", path.string().c_str());
                }
            }
            t.key = input_key(source_hashes[(size_t)i], keys[(size_t)i], warps[t.g], (size_t)i);
            const std::string normal_key = t.key + "|normal|" + o.normal_format + "|" +
                                           std::to_string(o.jpeg_quality);
            t.normal = o.want_normal && (o.overwrite ||
                !app::geometry_output_complete(t.np, normal_key));
            t.depth = o.want_depth && (o.overwrite ||
                !app::geometry_output_complete(t.dp, t.key + "|depth"));
            if (!o.overwrite) {
                for (const auto& path : {t.np, t.dp}) {
                    if (!path.empty() && app::geometry_output_requires_overwrite(path))
                        throw std::runtime_error("unmarked geometry output " + path.string() +
                            " is preserved; use --overwrite to replace it");
                }
            }
            if (!t.normal && !t.depth) {
                ++skipped;
                retained.push_back(std::move(t));
                continue;
            }
            todo.push_back(std::move(t));
        }

        auto normal_key = [&](const Todo& t) {
            return t.key + "|normal|" + o.normal_format + "|" + std::to_string(o.jpeg_quality);
        };
        auto complete = [&](const Todo& t) {
            return geometry_map_complete(o.worker, t.normal, o.want_normal, t.np, normal_key(t)) &&
                   geometry_map_complete(o.worker, t.depth, o.want_depth, t.dp, t.key + "|depth");
        };
        if (!o.worker && todo.empty()) {
            for (const auto& t : retained)
                NN_CHECK(complete(t), "retained geometry family is incomplete for image %lld",
                         (long long)t.i);
            std::printf("%s\n", format(G::log_done, {0LL, (long long)skipped,
                format_duration((nn::now_ms() - t_start) / 1000.0)}).c_str());
            return 0;
        }

        nn::configure_device(req.text);
        const std::string selector = nn::configured_device_selector();
        if (copies > 1 && o.worker_devices.empty()) o.worker_devices = selector;
        auto worker_devices = app::expand_worker_devices(
            app::parse_worker_devices(o.worker_devices), copies);
        const size_t children = std::min(worker_devices.size(), todo.size());
        std::vector<uint64_t> task_bytes;
        uint64_t task_budget = 0;
        if (!worker_devices.empty()) {
            task_bytes.reserve(todo.size());
            uint64_t largest_task = 0, max_warp_bytes = 0;
            for (const auto& t : todo) {
                max_warp_bytes = std::max(max_warp_bytes, warp_bytes[t.g]);
                const auto& warp = warps[t.g];
                int source_w = 0, source_h = 0;
                NN_CHECK(probe_image_size(ds.image_filenames[(size_t)t.i].c_str(),
                                         &source_w, &source_h),
                         "cannot read geometry source dimensions");
                uint64_t pixels = warp.pixels;
                auto add_pixels = [&](int w, int h) {
                    NN_CHECK(w > 0 && h > 0, "invalid geometry buffer dimensions");
                    const uint64_t area = (uint64_t)w * h;
                    NN_CHECK(area <= std::numeric_limits<uint64_t>::max() - pixels,
                             "geometry task memory estimate overflow");
                    pixels += area;
                };
                add_pixels(source_w, source_h);
                add_pixels(warp.sample_w, warp.sample_h);
                add_pixels(warp.out_w, warp.out_h);
                // MoGe-2 L, 5760x3240 in 6 faces: 2.87 GB peak worker commit;
                // 64 B/pixel + model reserve keeps >=1.9x.
                constexpr uint64_t bytes_per_pixel = 64;
                NN_CHECK(pixels <= std::numeric_limits<uint64_t>::max() / bytes_per_pixel,
                         "geometry task memory estimate overflow");
                task_bytes.push_back(pixels * bytes_per_pixel);
                largest_task = std::max(largest_task, task_bytes.back());
            }
            const auto admitted = geometry_task_budget(model_host_bytes, max_warp_bytes,
                largest_task, o.worker_memory, children);
            if (!admitted) {
                NN_CHECK(!worker_memory_set,
                         "geometry models, warp plans and tasks exceed the shared worker memory budget");
                NN_LOG_WARN("%s\n", format(G::warn_serial_memory,
                    {o.model, gb(model_host_bytes), gb(o.worker_memory)}).c_str());
                worker_devices.clear();
            } else {
                task_budget = *admitted;
            }
        }
        app::GeometryModel pred;
        if (worker_devices.empty())
            pred.load(model_path, selector, o.want_depth, o.want_normal);
        std::optional<app::GeometryWarp> current_warp;
        size_t current_group = group_first.size();
        // Frames decoded ahead of the network, one thread each (a 17 MP JPEG
        // takes ~150 ms, Spirula geometry's pass ~75), and how many frames a
        // quarter of free memory holds. A worker's parent budgets it two frames.
        size_t decoders = 1;
        uint64_t frames_fit = 0;
        if (!o.worker) {
            uint64_t frame_bytes = 0;
            for (size_t g = 0; g < group_first.size(); ++g) {
                const size_t i = (size_t)group_first[g];
                const WarpInfo& w = warps[g];
                frame_bytes = std::max(frame_bytes,
                    (uint64_t)ds.widths[i] * ds.heights[i] * 4 +
                    (uint64_t)w.sample_w * w.sample_h * 12 + w.pixels * 48);
            }
            frames_fit = spirula::availableRamBytes() / 4 / std::max<uint64_t>(frame_bytes, 1);
            decoders = std::clamp(spirula::hardware_threads() / 2, 1u, 4u);
        }
        auto process = [&](const std::vector<Todo>& todo) {
        app::WriterPool writers(o.worker ? (int)o.worker_threads : 0);

        // Empty when the file does not decode.
        auto read_at = [&](size_t j) {
            const int64_t i = todo[j].i;
            const size_t g = todo[j].g;
            return std::async(std::launch::async, [&, i, g] {
                const WarpInfo& warp = warps[g];
                const auto* color = color_for((size_t)i);
                const nn::Image img = nn::load_image(ds.image_filenames[(size_t)i],
                    color ? color->gamut : o.image_gamut,
                    color ? color->linear : o.image_is_linear, o.image_exposure);
                if (img.empty()) return std::vector<float>();
                return app::resize_area(img.data.data(), img.width, img.height,
                                        img.channels, warp.sample_w,
                                        warp.sample_h);
            });
        };

        // Whole frames, as many as the model takes faces of at once (one where
        // batching buys nothing), of one camera and wanting the same maps. The
        // next batches are read while this one runs.
        std::map<size_t, std::future<std::vector<float>>> ahead;
        size_t next_read = 0;
        auto read_until = [&](size_t end) {
            for (; next_read < std::min(end, todo.size()); ++next_read)
                ahead[next_read] = read_at(next_read);
        };
        // The previous batch's maps are gathered and encoded while this one runs.
        std::future<void> finishing;
        auto settle = [&] {
            if (finishing.valid()) finishing.get();
        };

        struct Frame {
            size_t j = 0;
            sfm::ExifTransform back;
            size_t first = 0;   // its first face in `reqs`
        };
        struct Batch {
            size_t j1 = 0;
            std::vector<Frame> frames;
            std::vector<std::vector<float>> face_rgb;
            std::vector<app::GeometryRequest> reqs;
            app::GeometryInputs inputs;
        };
        // The end of the batch from j0, of `per` frames at most, its reads started.
        auto batch_end = [&](size_t j0, const app::GeometryWarp& warp, size_t& per) {
            const size_t g = todo[j0].g;
            per = o.worker ? 1 : std::max<size_t>(
                1, (size_t)pred.batchCapacity(app::face_request(warp, 0, o.num_tokens)) /
                       (size_t)std::max(1, warp.faces()));
            size_t j1 = j0 + 1;
            while (j1 < todo.size() && j1 - j0 < per && todo[j1].g == g &&
                   todo[j1].normal == todo[j0].normal && todo[j1].depth == todo[j0].depth)
                ++j1;
            // Past the three batches in flight: this, the next made ready, one finishing.
            const uint64_t spare = frames_fit > 3 * per ? frames_fit - 3 * per : 1;
            read_until(j1 + (o.worker ? 1 : std::max<size_t>(
                per, (size_t)std::min<uint64_t>(decoders, spare))));
            return j1;
        };
        auto take_reads = [&](size_t j0, size_t j1) {
            std::vector<std::future<std::vector<float>>> reads;
            for (size_t j = j0; j < j1; ++j) {
                reads.push_back(std::move(ahead[j]));
                ahead.erase(j);
            }
            return reads;
        };
        // The faces cut, turned upright and made ready for the network: off
        // this thread for the next batch while one runs.
        auto make_batch = [&](size_t j0, size_t j1, const app::GeometryWarp& warp,
                              std::vector<std::future<std::vector<float>>> reads) {
            Batch b;
            b.j1 = j1;
            for (size_t j = j0; j < j1; ++j) {
                const int64_t i = todo[j].i;
                std::vector<float> src = reads[j - j0].get();
                NN_CHECK(!src.empty(), "cannot decode geometry source %s",
                         ds.image_filenames[(size_t)i].c_str());
                // The network was trained upright, and a face cut from a photo
                // stored sideways is sideways. Turned for the forward pass and
                // back before the blend, so the maps stay in the stored frame.
                const sfm::ExifTransform turn =
                    app::photo_turn(ds.image_filenames[(size_t)i]);
                b.frames.push_back({j, app::inverse_turn(turn), b.reqs.size()});
                const bool copy = warp.gathersAsCopy();
                for (int k = 0; k < warp.faces(); ++k) {
                    std::vector<float> rgb;
                    if (copy) rgb = std::move(src);
                    else warp.sampleFace(k, src.data(), rgb);
                    app::GeometryRequest rq = app::face_request(warp, k, o.num_tokens);
                    rq.refine_steps = o.refine_steps;
                    rq.want_depth = todo[j].depth;
                    rq.want_normal = todo[j].normal;
                    // Encoded where the head is: nothing between it and the file but
                    // a turn this frame does not take.
                    rq.normal_bytes = copy && turn.identity();
                    int fw = rq.width, fh = rq.height;
                    app::turn_pixels(turn, 3, rgb, fw, fh);
                    b.reqs.push_back(app::turn_request(rq, turn));
                    b.face_rgb.push_back(std::move(rgb));
                }
            }
            std::vector<const float*> faces;
            for (const std::vector<float>& f : b.face_rgb) faces.push_back(f.data());
            b.inputs = pred.prepareInputs(faces, b.reqs);
            return b;
        };
        // Always of the camera the loop is on, so its warp outlives it, and
        // `per` is still that camera's.
        std::future<Batch> next;
        size_t per = 1;

        for (size_t j0 = 0; j0 < todo.size();) {
            const size_t g = todo[j0].g;
            if (g != current_group) {
                // Release the previous maps before allocating the next camera's maps.
                settle();
                current_warp.reset();
                current_warp.emplace(make_warp(g));
                current_group = g;
            }
            const app::GeometryWarp& warp = *current_warp;
            Batch batch;
            if (next.valid()) {
                batch = next.get();
            } else {
                const size_t j1 = batch_end(j0, warp, per);
                batch = make_batch(j0, j1, warp, take_reads(j0, j1));
            }
            const size_t j1 = batch.j1;
            if (j1 < todo.size() && todo[j1].g == g && (o.worker || frames_fit >= 4 * per)) {
                const size_t k1 = batch_end(j1, warp, per);
                next = std::async(std::launch::async,
                                  [&make_batch, &warp, j1, k1, reads = take_reads(j1, k1)]() mutable {
                                      return make_batch(j1, k1, warp, std::move(reads));
                                  });
            }
            std::vector<Frame>& frames = batch.frames;
            std::vector<app::GeometryRequest>& reqs = batch.reqs;
            if (t_model < 0) t_model = nn::now_ms();
            std::vector<const float*> faces;
            for (const std::vector<float>& f : batch.face_rgb) faces.push_back(f.data());
            // Read on the finishing thread, while the next batch runs.
            app::GeometryPending queued;
            if (!faces.empty()) queued = pred.submitBatch(faces, reqs, &batch.inputs);
            batch.face_rgb.clear();

            settle();
            finishing = std::async(std::launch::async, [&, &warp = warp,
                                                        frames = std::move(frames),
                                                        queued = std::move(queued),
                                                        reqs = std::move(reqs)]() mutable {
            std::vector<app::GeometryPrediction> preds = pred.collectBatch(std::move(queued));
            NN_CHECK(preds.size() == reqs.size(), "the network returned %zu of %zu faces",
                     preds.size(), reqs.size());
            modeled += (int64_t)frames.size();
            // Wall time from the first batch: with passes overlapped, no one call is the cost.
            const double each = (nn::now_ms() - t_model) / (double)std::max<int64_t>(modeled, 1);
            for (const Frame& f : frames) {
                const size_t j = f.j;
                const fs::path& np = todo[j].np;
                const fs::path& dp = todo[j].dp;
                const bool need_normal = todo[j].normal;
                const bool need_depth = todo[j].depth;
                const sfm::ExifTransform& back = f.back;
                std::vector<std::vector<float>> face_depth, face_normal, face_mask;
                std::vector<uint8_t> normal_bytes;   // the one face's, encoded on the device
                for (int k = 0; k < warp.faces(); ++k) {
                    app::GeometryPrediction& p = preds[f.first + (size_t)k];
                    const app::GeometryRequest& rq = reqs[f.first + (size_t)k];
                    NN_CHECK(p.width == rq.width && p.height == rq.height,
                             "the network returned %dx%d for a %dx%d face", p.width,
                             p.height, rq.width, rq.height);
                    const size_t pixels = (size_t)p.width * p.height;
                    NN_CHECK((!need_depth || p.depth.size() == pixels) &&
                             (!need_normal || p.normal.size() == pixels * 3 ||
                              (p.normal_bytes.size() == pixels * 3 && warp.faces() == 1)) &&
                             (p.mask.empty() || p.mask.size() == pixels),
                             "the network returned incomplete geometry for face %d", k);
                    normal_bytes = std::move(p.normal_bytes);
                    int dw = p.width, dh = p.height;
                    app::turn_pixels(back, 1, p.depth, dw, dh);
                    dw = p.width;
                    dh = p.height;
                    app::turn_pixels(back, 1, p.mask, dw, dh);
                    dw = p.width;
                    dh = p.height;
                    app::turn_normals(back, p.normal, dw, dh);
                    p.width = warp.faceWidth(k);
                    p.height = warp.faceHeight(k);
                    // Millimetres on every face before they are blended: Metric3D's
                    // depth is canonical to the face's own focal.
                    const float mm = (float)pred.depthToMillimetres(warp.faceFocal(k));
                    for (float& d : p.depth) d *= mm;
                    face_depth.push_back(std::move(p.depth));
                    face_normal.push_back(std::move(p.normal));
                    face_mask.push_back(std::move(p.mask));
                }

                const bool ray = o.ray_depth == Tri::Auto ? warp.defaultRayDepth()
                                                          : o.ray_depth == Tri::Yes;
                std::vector<float> depth, normal;
                const bool float_normal = need_normal && normal_bytes.empty();
                if (need_depth || float_normal)
                    warp.gather(face_depth, face_normal, face_mask, ray,
                                need_depth ? &depth : nullptr, float_normal ? &normal : nullptr);
                NN_CHECK((!need_depth || depth.size() == (size_t)warp.outWidth() * warp.outHeight()) &&
                         (!float_normal || normal.size() == (size_t)warp.outWidth() * warp.outHeight() * 3),
                         "the gathered geometry is incomplete");

                if (need_normal) {
                    app::WriteJob job;
                    job.path = np.string();
                    job.geometry_key = todo[j].key + "|normal|" + o.normal_format + "|" +
                                       std::to_string(o.jpeg_quality);
                    job.geometry_overwrite = o.overwrite;
                    // A quality INSIDE 0..100 is what selects JPEG; the extension
                    // is not consulted (nn/io/Image.h). 100 wrote a JPEG called
                    // .png, which is lossy right where the mask edge is.
                    job.quality = o.normal_format == "jpg" ? o.jpeg_quality : -1;
                    job.image.width = warp.outWidth();
                    job.image.height = warp.outHeight();
                    job.image.channels = 3;
                    if (!float_normal) {
                        // As the loop below encodes, within a level on a few in a million.
                        warp.blackUnreached(normal_bytes.data());
                        job.image.data = std::move(normal_bytes);
                    } else {
                        job.image.data.resize(normal.size());
                        // BLACK is the trainer's "no normal here": it decodes
                        // byte/127.5 - 1 and masks on a sum <= -2.366 or a length
                        // under 0.25 (core/Interpolation.cuh's gt_normal_valid).
                        nn::parallel_for((int64_t)(normal.size() / 3), [&](int64_t lo, int64_t hi) {
                            for (int64_t p = lo; p < hi; ++p) {
                                const float* v = &normal[(size_t)p * 3];
                                uint8_t* out = &job.image.data[(size_t)p * 3];
                                if (v[0]*v[0] + v[1]*v[1] + v[2]*v[2] < 0.25f) {
                                    out[0] = out[1] = out[2] = 0;
                                    continue;
                                }
                                for (int c = 0; c < 3; ++c)
                                    out[c] = (uint8_t)std::lround(
                                        std::fmin(255.0f, std::fmax(0.0f, 127.5f + 127.5f * v[c])));
                            }
                        }, /*min_chunk=*/16384);
                    }
                    writers.submit(std::move(job));
                }
                if (need_depth) {
                    // 0 is the trainer's "no ground truth here", so a covered pixel
                    // never rounds into it.
                    const float inv = o.depth_mm ? 1.0f : 1.0f / depth_scale(depth);
                    app::WriteJob job;
                    job.path = dp.string();
                    job.geometry_key = todo[j].key + "|depth";
                    job.geometry_overwrite = o.overwrite;
                    job.depth_w = warp.outWidth();
                    job.depth_h = warp.outHeight();
                    job.depth.resize(depth.size());
                    for (size_t px = 0; px < depth.size(); ++px) {
                        if (depth[px] <= 0.0f) { job.depth[px] = 0; continue; }
                        const float v = depth[px] * inv * (o.depth_mm ? 1.0f : 65535.0f);
                        job.depth[px] = (uint16_t)std::lround(
                            std::fmin(65535.0f, std::fmax(1.0f, v)));
                    }
                    writers.submit(std::move(job));
                }

                ++written;
                if (!o.worker) {
                    std::printf("%s\n",
                                format(G::log_progress,
                                       {(long long)(written + skipped), (long long)N,
                                        (long long)std::lround(each),
                                        format_duration(each * (double)(todo.size() - j - 1) /
                                                        1000.0)})
                                    .c_str());
                    std::fflush(stdout);
                }
            }
            });
            j0 = j1;
        }
        settle();
        writers.finish();
        NN_CHECK(writers.failures() == 0, "geometry writers failed");
        for (const auto& t : todo)
            NN_CHECK(complete(t), "incomplete geometry for image %lld", (long long)t.i);
        };
        if (o.worker) {
            std::set<int64_t> assigned;
            std::string worker_camera;
            std::string frame;
            while (app::worker_read_frame(frame)) {
                const auto batch = json_parse(frame);
                const auto* next = batch.find("next");
                std::vector<std::string> requests{frame};
                if (next) requests.push_back(next->as_string());
                std::vector<Todo> pending;
                pending.reserve(requests.size());
                std::string cameras[2];
                size_t camera_count = 0;
                for (const auto& item : requests) {
                    const JsonValue request = json_parse(item);
                    const auto* image = request.find("i");
                    const auto* key = request.find("key");
                    const auto* stage = request.find("stage");
                    const auto* normal = request.find("normal");
                    const auto* depth = request.find("depth");
                    NN_CHECK(image && image->type == JsonValue::Type::Number &&
                             std::isfinite(image->num) && image->num >= 0 && image->num < N &&
                             std::floor(image->num) == image->num &&
                             key && key->type == JsonValue::Type::String &&
                             stage && stage->type == JsonValue::Type::String && !stage->str.empty() &&
                             normal && normal->type == JsonValue::Type::Bool &&
                             depth && depth->type == JsonValue::Type::Bool,
                             "invalid geometry worker request");
                    const int64_t i = image->as_int();
                    NN_CHECK(assigned.insert(i).second && !key->str.empty() &&
                             request_flags_match(normal->b, depth->b, o.want_normal, o.want_depth),
                             "geometry worker request does not match frozen flags");
                    const std::string camera = camera_key(ds, i);
                    const size_t g = camera_count && camera != cameras[0] ? 1 : 0;
                    if (g == camera_count) {
                        cameras[g] = camera;
                        group_first[g] = i;
                        ++camera_count;
                    }
                    Todo task;
                    task.i = i;
                    task.g = g;
                    task.key = key->str;
                    task.normal = normal->b;
                    task.depth = depth->b;
                    const fs::path folder(stage->str);
                    if (task.normal)
                        task.np = folder / (o.normal_format == "jpg" ? "normal.jpg" : "normal.png");
                    if (task.depth) task.dp = folder / "depth.png";
                    pending.push_back(std::move(task));
                }
                bool known[2] = {};
                for (size_t g = 0; g < camera_count; ++g) {
                    if (current_warp && cameras[g] == worker_camera) {
                        warps[g] = warp_info(*current_warp);
                        current_group = g;
                        known[g] = true;
                    }
                }
                // Plan the second camera first so the first map can stay resident for inference.
                for (size_t g = camera_count; g-- > 0;) {
                    if (known[g]) continue;
                    current_warp.reset();
                    current_warp.emplace(make_warp(g));
                    current_group = g;
                    warps[g] = warp_info(*current_warp);
                }
                for (const auto& task : pending) {
                    const auto hash = source_ledger.get(ds.image_filenames[(size_t)task.i]);
                    NN_CHECK(!hash.empty() &&
                             task.key == input_key(hash, cameras[task.g], warps[task.g], (size_t)task.i),
                             "geometry worker request does not match frozen inputs");
                    const fs::path folder = (task.normal ? task.np : task.dp).parent_path();
                    NN_CHECK(fs::create_directory(folder), "geometry staging directory is not private");
                }
                process(pending);
                worker_camera = cameras[pending.back().g];
                NN_CHECK(app::worker_write_frame(frame), "geometry worker acknowledgement failed");
            }
            return 0;
        }
        if (!worker_devices.empty()) {
            const fs::path scratch = root / (".geometry-workers-" + std::to_string(
                std::chrono::steady_clock::now().time_since_epoch().count()));
            NN_CHECK(fs::create_directory(scratch), "cannot create private geometry staging");
            struct Cleanup {
                fs::path root;
                ~Cleanup() { std::error_code ec; fs::remove_all(root, ec); }
            } cleanup{scratch};
            std::vector<std::vector<app::GeometryStagedOutput>> families;
            std::vector<app::WorkerTask> tasks;
            size_t task_index = 0;
            for (const auto& t : todo) {
                const fs::path folder = scratch / std::to_string(t.i);
                JsonWriter request(false);
                request.object().field("i", (long long)t.i).field("key", t.key)
                    .field("stage", fs::absolute(folder).string())
                    .field("normal", t.normal).field("depth", t.depth).end();
                tasks.push_back({request.str(), task_bytes[task_index++]});
                std::vector<app::GeometryStagedOutput> outputs;
                if (t.normal) outputs.push_back({
                    folder / (o.normal_format == "jpg" ? "normal.jpg" : "normal.png"),
                    t.np, normal_key(t)});
                if (t.depth) outputs.push_back({folder / "depth.png", t.dp, t.key + "|depth"});
                families.push_back(std::move(outputs));
            }
            std::vector<app::WorkerTask> dispatch;
            std::vector<std::vector<size_t>> batches;
            for (size_t j = 0; j < tasks.size(); ++j) {
                std::vector<size_t> batch{j};
                auto task = tasks[j];
                if (j + 1 < tasks.size() &&
                    pair_fits(task.host_bytes, tasks[j + 1].host_bytes, task_budget, children)) {
                    const auto first = task.request.substr(0, task.request.size() - 1);
                    JsonWriter extra(false);
                    task.request = first + ",\"next\":" + extra.value(tasks[j + 1].request).str() + "}";
                    task.host_bytes += tasks[j + 1].host_bytes;
                    batch.push_back(++j);
                }
                dispatch.push_back(std::move(task));
                batches.push_back(std::move(batch));
            }
            std::vector<std::vector<std::string>> commands;
            for (size_t device_index = 0; device_index < children; ++device_index) {
                const auto& uuid = worker_devices[device_index];
                std::vector<std::string> command = {app::exe_path(), "--lang",
                    spirula::i18n::code(spirula::i18n::current()), "geometry"};
                for (int i = 1; i < argc; ++i) {
                    const std::string flag = argv[i];
                    if (flag == "--worker-devices" || flag == "--worker-memory-mb" ||
                        flag == "--device") { ++i; continue; }
                    command.push_back(flag);
                }
                command.insert(command.end(), {"--worker", "--worker-threads",
                    std::to_string(std::max(1u, spirula::hardware_threads() / (unsigned)children)),
                    "--device", uuid});
                commands.push_back(std::move(command));
            }
            const std::atomic<bool> cancel{false};
            std::string error;
            const bool ok = app::run_inference_workers(commands, dispatch, task_budget, cancel,
                [&](size_t j, const std::string& response, std::string& why) {
                    try {
                        NN_CHECK(response == dispatch[j].request, "geometry task acknowledgement mismatch");
                        for (size_t index : batches[j]) {
                            const auto& t = todo[index];
                            const auto hash = source_ledger.get(ds.image_filenames[(size_t)t.i]);
                            NN_CHECK(!hash.empty() && t.key.compare(0, hash.size() + 1, hash + "|") == 0,
                                     "geometry source changed during inference");
                            const auto& warp = warps[t.g];
                            for (const auto& output : families[index]) {
                                int w = 0, h = 0;
                                NN_CHECK(probe_image_size(output.staged.string().c_str(), &w, &h) &&
                                         w == warp.out_w && h == warp.out_h,
                                         "invalid staged geometry dimensions");
                            }
                            app::publish_geometry_family(families[index], o.overwrite);
                            NN_CHECK(complete(t), "published geometry family is incomplete");
                            ++written;
                            const double each = (nn::now_ms() - t_start) / written;
                            std::printf("%s\n", format(G::log_progress,
                                {(long long)(written + skipped), (long long)N,
                                 (long long)std::lround(each),
                                 format_duration(each * (N - written - skipped) / 1000.0)}).c_str());
                            std::fflush(stdout);
                        }
                        return true;
                    } catch (const std::exception& e) { why = e.what(); return false; }
                },
                [](const std::string& line) { std::fprintf(stderr, "%s\n", line.c_str()); },
                error);
            NN_CHECK(ok, "%s", error.c_str());
        } else {
            process(todo);
        }
        for (const auto& t : retained)
            NN_CHECK(complete(t), "retained geometry family is incomplete for image %lld",
                     (long long)t.i);
        std::printf("\r%s\n",
                    format(G::log_done,
                           {(long long)written, (long long)skipped,
                            format_duration((nn::now_ms() - t_start) / 1000.0)})
                        .c_str());
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "\nerror: %s\n", e.what());
        return 1;
    }
}
