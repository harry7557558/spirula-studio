#include "cluster/training/CaptureStages.h"

#ifdef SS_TOOL_SFM
#include "core/AtomicFile.h"
#include "data/ImageColors.h"
#include "data/ImageDiscovery.h"
#include "data/SelectedImages.h"
#include "data/Yaml.h"
#include "sfm/Pipeline.h"
#include "sfm/core/FeatureFiles.h"
#include "sfm/core/Manifest.h"
#include "sfm/core/Matches.h"
#include "sfm/core/Rig.h"
#include "sfm/core/Sequence.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <initializer_list>
#include <limits>
#include <map>
#include <set>
#endif

namespace spirula::cluster {
#ifdef SS_TOOL_SFM
namespace {

namespace fs = std::filesystem;
using Type = JsonValue::Type;

[[noreturn]] void invalid(const char* reason) { throw std::invalid_argument(reason); }

void object(const JsonValue& value, std::size_t size) {
    if (!value.is_object() || value.obj.size() != size) invalid("invalid SfM settings fields");
}

const JsonValue& field(const JsonValue& value, const char* key, Type type) {
    const auto* item = value.find(key);
    if (!item || item->type != type) invalid("invalid SfM settings field");
    return *item;
}

bool one_of(std::string_view value, std::initializer_list<std::string_view> choices) {
    return std::find(choices.begin(), choices.end(), value) != choices.end();
}

int integer(const JsonValue& value, const char* key, int low, int high) {
    const double n = field(value, key, Type::Number).num;
    if (!(n >= low && n <= high && n == std::trunc(n))) invalid("invalid SfM integer");
    return static_cast<int>(n);
}

void path_name(std::string_view name) {
    portable_path::scan(name, true, [](std::string_view) {});
}

bool visible(const fs::path& name) {
    return std::none_of(name.begin(), name.end(), image_discovery::is_hidden);
}

bool photo_name(const fs::path& name) {
    return visible(name) && !image_discovery::ignored_relative(name) &&
        one_of(ascii_lower(name.extension().u8string()),
            {".jpg", ".jpeg", ".png", ".bmp", ".tga", ".ppm", ".pgm", ".exr", ".tif", ".tiff"});
}

ImageColors colors(const JsonValue& value) {
    if (!value.is_object()) invalid("invalid SfM image colors");
    std::set<std::string> folders;
    ImageColors result;
    for (const auto& [folder, color] : value.obj) {
        if (folder != ".") path_name(folder);
        if (!folders.insert(ascii_lower(folder)).second || !color.is_object())
            invalid("invalid SfM image colors");
        const auto* gamut = color.find("gamut");
        const auto* linear = color.find("linear");
        if (color.obj.size() != std::size_t(gamut != nullptr) + std::size_t(linear != nullptr) ||
            (gamut && (gamut->type != Type::String || !one_of(gamut->str,
                {"", "Rec.709", "ACES2065-1", "ACEScg", "Rec.2020", "AdobeRGB", "ProPhotoRGB", "DCI-P3"}))) ||
            (linear && linear->type != Type::Bool))
            invalid("invalid SfM image color");
        result.emplace(folder, read_image_color(color));
    }
    return result;
}

struct Extract {
    int max_features;
    ImageColors image_colors;
    const JsonValue& capture;
    std::set<std::string> expected;
    std::size_t selected = 0;
};

Extract extract_options(const JsonValue& value) {
    object(value, 4);
    Extract out{integer(value, "max_features", 128, 1000000),
        colors(field(value, "image_colors", Type::Object)), field(value, "capture", Type::Array), {}};
    const auto& expected = field(value, "expected", Type::Array);
    std::vector<fs::path> photos;
    photos.reserve(out.capture.arr.size());
    ImageSelection names;
    std::string_view previous;
    for (const auto& row : out.capture.arr) {
        object(row, 2);
        const auto& name = field(row, "name", Type::String).str;
        if (name <= previous) invalid("SfM capture names must be sorted");
        previous = name;
        names.add({}, name, false);
        auto path = fs::u8path(name);
        if (!photo_name(path)) invalid("invalid SfM photo name");
        photos.push_back(std::move(path));
    }
    const auto features = sfm::featureFileNames(photos);
    ImageSelection destinations;
    for (std::size_t i = 0; i < features.size(); ++i) {
        auto name = "features/" + features[i].generic_u8string();
        destinations.add({}, name, false);
        if (field(out.capture.arr[i], "take", Type::Bool).b) {
            ++out.selected;
            out.expected.insert(std::move(name));
        }
    }
    if (!out.selected || expected.arr.size() != out.selected) invalid("invalid SfM extraction outputs");
    std::set<std::string_view> supplied;
    for (const auto& item : expected.arr)
        if (item.type != Type::String || !out.expected.count(item.str) || !supplied.insert(item.str).second)
            invalid("invalid SfM extraction output name");
    return out;
}

struct Match {
    const std::string &mode, &pairs;
    int parts, index;

    std::string output() const {
        return mode == "plan" ? "pairs.plan" : mode == "shard" ? part(index) : "matches.bin";
    }
    static std::string part(int i) { return "parts/" + std::to_string(i) + ".part"; }
};

Match match_options(const JsonValue& value) {
    object(value, 8);
    const auto& mode = field(value, "mode", Type::String).str;
    const auto& pairs = field(value, "pairs", Type::String).str;
    if (!one_of(mode, {"plan", "shard", "join"}) || !one_of(pairs, {"auto", "exhaustive", "sequential"}))
        invalid("invalid SfM match mode");
    const int parts = integer(value, "parts", 1, (std::numeric_limits<int>::max)());
    return {mode, pairs, parts, integer(value, "index", 0, mode == "shard" ? parts - 1 : 0)};
}

void camera_options(const JsonValue& value, std::vector<std::string>* args = nullptr,
                    bool emit_intrinsics = true) {
    const auto& model = field(value, "camera_model", Type::String).str;
    sfm::CamModel camera;
    if (!sfm::parseCamModelName(model, camera)) invalid("invalid SfM camera model");
    const double focal = field(value, "focal", Type::Number).num;
    if (!(focal >= 0 && focal <= 10000000)) invalid("invalid SfM focal length");
    if (args && emit_intrinsics) {
        args->insert(args->end(), {"--camera-model", model});
        if (focal > 0) args->insert(args->end(), {"--focal", json_number_exact(focal)});
    }
    auto definitions = [&](const char* key, const char* flag, auto validate) {
        std::set<std::string_view> seen;
        for (const auto& item : field(value, key, Type::Array).arr) {
            if (item.type != Type::String || item.str.empty() || !seen.insert(item.str).second ||
                std::any_of(item.str.begin(), item.str.end(), [](unsigned char c) { return c < 32 || c == 127; }))
                invalid("invalid SfM rig or sequence definition");
            validate(item.str);
            if (args) args->insert(args->end(), {flag, item.str});
        }
    };
    definitions("rigs", "--rig", [](const std::string& text) {
        sfm::RigDef rig;
        if (!sfm::parseRigArg(text, rig).empty()) invalid("invalid SfM rig");
        for (const auto& p : rig.captures) if (p != "*") path_name(p);
        for (const auto& m : rig.members) path_name(m.prefix);
    });
    definitions("sequences", "--sequence", [](const std::string& text) {
        sfm::SequenceDef sequence;
        if (text.front() == ',' || text.back() == ',' || text.find(",,") != std::string::npos ||
            !sfm::parseSequenceArg(text, sequence).empty())
            invalid("invalid SfM sequence");
        for (const auto& p : sequence.members) if (!p.empty()) path_name(p);
    });
}

fs::path require_input(const ChildPaths& child, std::string_view name) {
    const auto path = child.input({}, name);
    if (!fs::is_regular_file(detail::plain_status(path))) invalid("missing SfM input");
    return path;
}

// Native directory inputs must contain exactly the staged manifest files, not
// unlisted disk entries or links that a recursive native scan could follow.
template<class Check>
std::size_t check_tree(const ChildPaths& child, const ManifestPaths& files, const char* directory, Check check) {
    const auto root = resolve_path(child.inputs, directory);
    if (!files.is_directory(directory) || !fs::is_directory(detail::plain_status(root)))
        invalid("missing SfM input directory");
    std::size_t count = 0;
    for (const auto& entry : fs::recursive_directory_iterator(root)) {
        const auto& path = entry.path();
        const auto relative = path.lexically_relative(child.inputs).generic_u8string();
        path_name(relative);
        const auto status = detail::named_status(path);
        if (fs::is_directory(status)) {
            if (!files.is_directory(relative)) invalid("unlisted SfM input directory");
        } else {
            if (!fs::is_regular_file(status) || !files.file(relative)) invalid("unlisted SfM input file");
            check(path);
            ++count;
        }
    }
    const auto prefix = std::string(directory) + '/';
    const auto listed = std::count_if(files.files().begin(), files.files().end(),
        [&](const ManifestEntry& entry) { return entry.path.compare(0, prefix.size(), prefix) == 0; });
    if (count != static_cast<std::size_t>(listed))
        invalid("missing SfM input files");
    return count;
}

bool capture_manifest(const ChildPaths& child, const ManifestPaths& files, TaskKind kind,
                      std::vector<std::string>& args) {
    if (!files.file("capture.json")) return false;
    const auto path = require_input(child, "capture.json").u8string();
    const auto prefix = [](std::string_view value) {
        if (!value.empty() && value != ".") path_name(value);
    };

    sfm::Manifest capture;
    try {
        capture = sfm::manifest_read(path);
        // Native parsing normalizes color folders and strips suffix separators
        // from sequence and EXIF prefixes. Validate their original spellings.
        const auto raw = yaml_parse_file(path);
        if (const auto* colors = raw.find("image_colors"))
            for (const auto& entry : colors->obj) prefix(entry.first);
        if (const auto* sequences = raw.find("sequences"))
            for (const auto& sequence : sequences->arr)
                if (const auto* members = sequence.find("members"))
                    for (const auto& member : members->arr) prefix(member.str);
        if (const auto* exif = raw.find("exif"))
            for (const auto& entry : exif->arr)
                if (const auto* value = entry.find("prefix")) prefix(value->str);
    } catch (const std::runtime_error&) {
        invalid("invalid capture manifest");
    }
    if ((!capture.image_dir.empty() && capture.image_dir != "images") || !capture.mask_dir.empty())
        invalid("unsafe capture manifest directories");
    if (kind == TaskKind::Match && !capture.image_dir.empty()) {
        // A manifest may say 'images' without giving Match any raw photos.
        if (files.is_directory("images")) {
            check_tree(child, files, "images", [&](const fs::path& photo) {
                if (!photo_name(photo.lexically_relative(child.inputs / "images")))
                    invalid("invalid SfM match photo");
            });
        } else if (fs::exists(detail::plain_status(resolve_path(child.inputs, "images")))) {
            invalid("unlisted SfM match images");
        }
    }
    for (const auto& camera : capture.cameras) prefix(camera.prefix);
    for (const auto& source : capture.captures) {
        prefix(source.prefix);
        for (const auto* reference : {&source.telemetry, &source.track}) {
            if (reference->empty()) continue;
            path_name(*reference);
            if (reference->compare(0, 8, "sensors/") != 0) invalid("unsafe capture sensor path");
            (void)require_input(child, *reference);
        }
    }
    for (const auto& rig : capture.rigs) {
        for (const auto& value : rig.captures) if (value != "*") prefix(value);
        for (const auto& member : rig.members) path_name(member.prefix);
    }
    args.insert(args.end(), {"--manifest", path});
    return std::any_of(capture.cameras.begin(), capture.cameras.end(), [](const auto& camera) {
        return camera.prefix.empty() && !camera.selects() &&
            (!camera.model.empty() || camera.focal > 0 || !camera.params.empty() ||
             !camera.distortion.empty() || !camera.principal_point.empty() || camera.exact);
    });
}

fs::path extract_masks(const ChildPaths& child, const ManifestPaths& files, const JsonValue& capture) {
    if (!files.is_directory("masks")) return {};
    const auto root = resolve_path(child.inputs, "masks");
    const auto count = check_tree(child, files, "masks", [&](const fs::path& path) {
        if (path.extension() != ".png" || !visible(path.lexically_relative(root)))
            invalid("invalid SfM extraction mask");
    });
    std::set<std::string> claimed;
    for (const auto& row : capture.arr) {
        if (!row.find("take")->b) continue;
        const auto& name = row.find("name")->str;
        const auto full = name + ".png";
        auto stem = fs::u8path(name);
        stem.replace_extension(".png");
        const auto shorter = stem.generic_u8string();
        const bool has_full = files.file("masks/" + full) != nullptr;
        const bool has_shorter = files.file("masks/" + shorter) != nullptr;
        if (!has_full && !has_shorter) continue;
        if ((has_full && has_shorter) || !claimed.insert(has_full ? full : shorter).second)
            invalid("ambiguous SfM extraction mask");
    }
    if (claimed.size() != count) invalid("orphaned SfM extraction mask");
    return root;
}

std::size_t check_features(const ChildPaths& child, const ManifestPaths& files) {
    const auto root = child.inputs / "features";
    const auto count = check_tree(child, files, "features", [&](const fs::path& path) {
        if (path.extension() != ".bin" || !visible(path.lexically_relative(root)) || !sfm::hasFeatureMagic(path))
            invalid("invalid SfM feature file");
    });
    if (count < 2) invalid("too few SfM feature files");
    return count;
}

void check_map_inputs(const ChildPaths& child, const ManifestPaths& files, const fs::path& matches) {
    const auto feature_count = check_features(child, files);
    const auto images = child.inputs / "images";
    const auto photo_count = check_tree(child, files, "images", [&](const fs::path& path) {
        if (!photo_name(path.lexically_relative(images))) invalid("invalid SfM map photo");
    });
    const auto capture = sfm::extractionImages(images, {});
    if (capture.size() != photo_count || photo_count != feature_count) invalid("incomplete SfM map capture");
    std::set<std::string> expected;
    for (const auto& photo : capture) expected.insert(photo.feature.generic_u8string());

    // The native index reader skips match arrays; only the child needs their data.
    sfm::MatchesIndex index;
    if (!sfm::indexMatches(matches.u8string(), index) || index.images.size() != feature_count)
        invalid("invalid SfM match database");
    for (const auto& item : index.images) {
        path_name(item.name);
        const auto name = item.name + ".bin";
        if (!expected.erase(name) || !files.file("features/" + name)) invalid("invalid SfM match feature reference");
    }
    for (const auto& pair : index.pairs)
        if (pair.image1 >= index.images.size() || pair.image2 >= index.images.size() || pair.image1 == pair.image2)
            invalid("invalid SfM match image index");
}

void check_models(const Manifest& result) {
    std::map<std::size_t, unsigned> models, pre_weld;
    for (const auto& file : result) {
        std::string_view path = file.path;
        if (path.substr(0, 7) != "sparse/") invalid("unexpected SfM map output");
        path.remove_prefix(7);
        const bool pre = path.substr(0, 9) == "pre_weld/";
        if (pre) path.remove_prefix(9);
        const auto slash = path.find('/');
        if (slash == std::string_view::npos || slash == 0 || (slash > 1 && path.front() == '0'))
            invalid("invalid SfM model directory");
        std::size_t number = 0;
        const auto parsed = std::from_chars(path.data(), path.data() + slash, number);
        if (parsed.ec != std::errc{} || parsed.ptr != path.data() + slash) invalid("invalid SfM model directory");
        const auto name = path.substr(slash + 1);
        auto& files = (pre ? pre_weld : models)[number];
        if (name == "cameras.bin" && file.blob.size > 8) files |= 1;
        else if (name == "images.bin" && file.blob.size > 8) files |= 2;
        else if (name == "points3D.bin" && file.blob.size >= 8) files |= 4;
        else if (name != "gauge.txt" && name != "rigs.txt") invalid("unexpected SfM model file");
    }
    if (models.empty()) invalid("missing SfM model");
    for (const auto* group : {&models, &pre_weld}) {
        std::size_t next = 0;
        for (const auto& [number, mask] : *group)
            if (number != next++ || mask != 7) invalid("incomplete SfM model");
    }
}

}  // namespace
#endif

std::vector<std::string> sfm_stage_args(const std::filesystem::path& executable, const TaskSpec& task,
    const ChildPaths& child, const ManifestPaths& files, const std::string& device, const JsonValue& options) try {
#ifdef SS_TOOL_SFM
    object(task.settings, 1);
    if (field(task.settings, "stage_config", Type::String).str != "stage.json") invalid("invalid SfM stage config");
    (void)require_input(child, "stage.json");
    const auto output = detail::unlinked_root(child.outputs);
    if (!fs::is_empty(output)) invalid("SfM output directory is not empty");
    std::vector<std::string> argv{executable.u8string(), "sfm"};
    switch (task.kind) {
    case TaskKind::Extract: {
        const auto opts = extract_options(options);
        const auto images = child.inputs / "images";
        const auto count = check_tree(child, files, "images", [](const fs::path&) {});
        if (count != opts.selected) invalid("unexpected SfM extraction inputs");
        JsonWriter list(false);
        list.array();
        for (const auto& row : opts.capture.arr) {
            const auto& name = row.find("name")->str;
            const bool take = row.find("take")->b;
            if (take && !files.file("images/" + name)) invalid("unlisted SfM extraction photo");
            list.object().field("name", name).field("take", take).end();
        }
        list.end();
        const auto masks = extract_masks(child, files, opts.capture);
        if (device.empty()) invalid("missing SfM device");
        const auto selection = resolve_path(output.parent_path(), "sfm-file-list.json");
        if (fs::exists(detail::plain_status(selection))) invalid("SfM file list already exists");
        const auto text = list.str();
        if (!write_file_atomic(selection, text.data(), text.size(), {}, FileSync::BeforePublish))
            invalid("cannot write SfM file list");
        argv.insert(argv.end(), {"extract", images.u8string(), "-o", (output / "features").u8string(),
            "--file-list", selection.u8string(), "--features", "sift", "--decode-threads", "1",
            "--max-features", std::to_string(opts.max_features), "--device", device});
        if (!opts.image_colors.empty()) argv.insert(argv.end(), {"--image-colors", write_image_colors(opts.image_colors)});
        if (!masks.empty()) argv.insert(argv.end(), {"--masks", masks.u8string()});
        break;
    }
    case TaskKind::Match: {
        const auto opts = match_options(options);
        if (device.empty()) invalid("missing SfM device");
        argv.insert(argv.end(), {"match", (child.inputs / "features").u8string(), "--threads", "1",
            "--matcher", "bruteforce", "--device", device, "-o", (output / opts.output()).u8string()});
        if (opts.pairs != "auto") argv.insert(argv.end(), {"--pairs", opts.pairs});
        const bool manifest_camera = capture_manifest(child, files, task.kind, argv);
        camera_options(options, &argv, !manifest_camera);
        (void)check_features(child, files);
        if (opts.mode == "plan") {
            argv.insert(argv.end(), {"--plan-pairs", std::to_string(opts.parts)});
        } else {
            const auto plan = require_input(child, "pairs.plan");
            argv.insert(argv.end(), {"--pair-plan", plan.u8string()});
            if (opts.mode == "shard") {
                argv.insert(argv.end(), {"--shard", std::to_string(opts.index)});
            } else {
                const auto count = check_tree(child, files, "parts", [](const fs::path&) {});
                if (count != static_cast<std::size_t>(opts.parts)) invalid("incorrect SfM shard count");
                for (int i = 0; i < opts.parts; ++i)
                    if (!files.file(Match::part(i))) invalid("unlisted SfM shard");
                argv.insert(argv.end(), {"--join-shards", (child.inputs / "parts").u8string()});
            }
        }
        break;
    }
    case TaskKind::Map: {
        object(options, 4);
        const auto matches = require_input(child, "matches.bin");
        argv.insert(argv.end(), {"map", matches.u8string(), (child.inputs / "features").u8string(),
            "--images", (child.inputs / "images").u8string(), "-o", (output / "sparse").u8string(),
            "--ba-real", "cpu", "--ba-real-coarse", "cpu"});
        (void)capture_manifest(child, files, task.kind, argv);
        // Use the intrinsics verification recorded in matches.bin.
        camera_options(options, &argv, /*emit_intrinsics=*/false);
        check_map_inputs(child, files, matches);
        break;
    }
    default: invalid("not an SfM stage");
    }
    return argv;
#else
    (void)executable; (void)task; (void)child; (void)files; (void)device; (void)options;
    throw std::invalid_argument("SfM is unavailable");
#endif
} catch (const std::filesystem::filesystem_error& error) {
    if (error.code() == std::errc::invalid_argument) throw std::invalid_argument("unsafe SfM path");
    throw;
}

void check_sfm_stage(const TaskSpec& task, const JsonValue& options, const Manifest& result) {
#ifdef SS_TOOL_SFM
    validate_manifest(result);
    for (const auto& file : result)
        if (file.role != FileRole::Result || !file.blob.size) invalid("invalid SfM result file");
    switch (task.kind) {
    case TaskKind::Extract: {
        const auto opts = extract_options(options);
        if (result.size() != opts.expected.size()) invalid("incomplete SfM extraction");
        for (const auto& file : result)
            if (!opts.expected.count(file.path)) invalid("unexpected SfM feature output");
        break;
    }
    case TaskKind::Match: {
        const auto opts = match_options(options);
        camera_options(options);
        if (result.size() != 1 || result.front().path != opts.output()) invalid("invalid SfM match result");
        break;
    }
    case TaskKind::Map:
        object(options, 4);
        camera_options(options);
        check_models(result);
        break;
    default: invalid("not an SfM stage");
    }
#else
    (void)task; (void)options; (void)result;
    throw std::invalid_argument("SfM is unavailable");
#endif
}

}  // namespace spirula::cluster
