#include "app/cluster/Training.h"

#include "app/AppPaths.h"
#include "app/gui/Subprocess.h"
#include "app/TrainerCore.h"
#include "app/cluster/Resources.h"
#include "app/cluster/Streaming.h"
#include "checkpoint/Resume.h"
#include "checkpoint/SplatPly.h"
#include "cluster/jobs/JobFiles.h"
#include "cluster/jobs/TaskFields.h"
#include "cluster/store/ManifestPaths.h"
#include "cluster/store/PathSafety.h"
#include "cluster/training/Capture.h"
#include "cluster/training/MeshJobs.h"
#include "config/TrainConfigJson.h"
#include "core/Ascii.h"
#include "core/AtomicFile.h"
#include "core/CheckpointIO.h"
#include "core/HashLedger.h"
#include "core/Sha256.h"
#include "data/ImageDiscovery.h"
#include "data/ResolutionSchedule.h"
#include "data/RoiDocument.h"
#include "data/SceneTransform.h"
#include "dense/Artifact.h"
#ifdef SS_HAVE_LPIPS
#include "lpips/Fetch.h"
#endif

#include <algorithm>
#include <array>
#include <fstream>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <type_traits>

namespace spirula::cluster {

bool node_owned_training_setting(std::string_view name) {
    return name == "data" || name == "resume" || name == "output_dir_prefix" || name == "output_dir_name" ||
           name == "finish_command" || name == "viewer_host" || name == "viewer_port" ||
           name == "disable_viewer" || name == "keep_viewer_alive" || name == "cache_images" ||
           name == "save_full_checkpoint";
}

namespace {
namespace fs = std::filesystem;
using Type = JsonValue::Type;
constexpr std::string_view kConfigDir = ".spirula-cluster";
constexpr char kSplitFile[] = ".spirula-cluster/partition.json";
constexpr char kMergedFile[] = ".spirula-cluster/merged.ply";
constexpr std::string_view kLpipsPrefix = ".spirula-cluster/lpips-";
constexpr std::size_t kConfigBytes = 256 * 1024;
constexpr std::size_t kJobBytes = 4 * 1024 * 1024;
constexpr std::size_t kInputJsonBytes = 64 * 1024 * 1024;
constexpr int kMaxIterations = 10'000'000;

enum class ConfigKind { Submitted, Native, Portable };

[[noreturn]] void bad(const std::string& why) {
    throw std::invalid_argument("cluster training: " + why);
}

std::string read_bytes(const fs::path& file, std::size_t limit) {
    if (!fs::is_regular_file(detail::plain_status(file))) bad("not a regular file: " + file.u8string());
    const auto size = fs::file_size(file);
    if (!size || size > limit) bad("invalid settings size: " + file.u8string());
    std::string bytes(static_cast<std::size_t>(size), '\0');
    std::ifstream in(file, std::ios::binary);
    if (!in.read(bytes.data(), static_cast<std::streamsize>(bytes.size())) || in.peek() != EOF)
        bad("could not read stable settings: " + file.u8string());
    return bytes;
}

std::string json_text(const JsonValue& value) {
    JsonWriter w(false);
    json_write(w, value);
    return w.str();
}

void write_bytes(const fs::path& path, std::string_view bytes) {
    if (!write_file_atomic(path, bytes.data(), bytes.size(), {}, FileSync::BeforePublish))
        bad("cannot write " + path.u8string());
}

bool below(const fs::path& root, const fs::path& path) {
    auto at = path.begin();
    for (const auto& component : root) {
        if (at == path.end()) return false;
#ifdef _WIN32
        if (CompareStringOrdinal(component.c_str(), -1, at->c_str(), -1, TRUE) != CSTR_EQUAL) return false;
#else
        if (component != *at) return false;
#endif
        ++at;
    }
    return true;
}

fs::path local_path(const fs::path& parent, const JsonValue& field) {
    if (field.type != Type::String || field.str.empty() || field.str.find('\0') != std::string::npos)
        bad("expected a nonempty local path");
    return parent / fs::u8path(field.str);
}

JsonValue native_inputs(const JsonValue& prepare, fs::path& root, const fs::path& work,
                        const fs::path& output, HashLedger& hashes) {
    using namespace jobs_detail;
    const auto& native = field(prepare, "native", Type::Object);
    for (const auto& [key, value] : prepare.obj)
        if (key != "native" && key != "pieces" && key != "geometry")
            bad("unsupported native preparation setting: " + key);
    if (field(native, "sources", Type::Array).arr.empty()) bad("a native capture needs a camera source");
    const auto request = json_text(native);
    Sha256 identity;
    auto add = [&](std::string_view value) {
        identity.update(reinterpret_cast<const std::uint8_t*>(value.data()), value.size());
    };
    add(request);
    const auto snapshots = work.parent_path() / "prepared";
    for (const auto* key : {"sources", "scans"}) {
        if (!native.has(key)) continue;
        for (const auto& name : field(native, key, Type::Array).arr) {
            if (!fs::u8path(name.as_string()).is_absolute()) bad("native sources require absolute local paths");
            const auto source = fs::canonical(local_path(root, name));
            if (!below(root, source) || below(source, output) || below(output, source) ||
                below(source, work) || below(work, source) || below(source, snapshots) || below(snapshots, source))
                bad("native source is outside the capture or overlaps the staging or output folder");
            if (fs::is_directory(source)) add(encode_manifest(build_manifest(source, hashes)));
            else {
                const auto sha = hashes.get(source);
                if (sha.empty()) bad("cannot hash native source");
                add(sha);
            }
        }
    }
    if (const auto* preset = native.find("preset"); preset && fs::u8path(preset->as_string()).is_absolute()) {
        const auto sha = hashes.get(fs::u8path(preset->str));
        if (sha.empty()) bad("cannot hash native preset");
        add(sha);
    }
    const auto file = work / "native.json";
    atomic_text(file, request);
    root = snapshots / identity.hex();
    fs::create_directories(root);
    root = detail::unlinked_root(root);
    native_capture_child("--prepare-native", file, root);
    auto options = stage_options(resolve_path(root, "selection.json"));
    if (!options.is_object()) bad("invalid native selection");
    for (const auto& pair : prepare.obj)
        if (pair.first != "native") options.obj.push_back(pair);
    if (fs::is_regular_file(detail::plain_status(resolve_path(root, "align.json")))) {
        if (options.has("geometry")) bad("scan alignment already supplies geometry");
        atomic_text(work / "align-workspace", root.u8string());
    }
    return options;
}

bool special_path(std::string_view name, std::string_view value) {
    return (name == "seed_pointcloud" && value == dense::kSparseSeed) ||
           (name == "roi_region" && value == "off");
}

bool reserved_path(std::string_view path) {
    const auto end = path.find('/');
    auto top = std::string(path.substr(0, end));
    for (char& c : top) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + ('a' - 'A'));
    return top == kConfigDir;
}

void portable_path(const std::string& path, const char* key) {
    // Manifest naming is also the cross-platform path grammar for embedded settings.
    static const Blob dummy{std::string(64, '0'), 0};
    validate_manifest({{path, dummy}});
    if (reserved_path(path) && path != kSplitFile && path != ".spirula-cluster/partition.bin" && path != kMergedFile)
        bad(std::string(key) + " points at reserved training metadata");
}

template<class T>
bool typed(const JsonValue& v, T) {
    if constexpr (std::is_same_v<T, bool>) return v.type == Type::Bool;
    else if constexpr (std::is_same_v<T, int>)
        return v.type == Type::Number && v.num >= (std::numeric_limits<int>::min)() &&
               v.num <= (std::numeric_limits<int>::max)() && std::trunc(v.num) == v.num;
    else if constexpr (std::is_same_v<T, float>)
        return v.type == Type::Number && ((std::isfinite(v.num) && std::abs(v.num) <= (std::numeric_limits<float>::max)()) ||
               v.num == kTrainInf);
    else if constexpr (std::is_same_v<T, std::string>)
        return v.is_null() || (v.type == Type::String && v.str.size() <= 4096 &&
               v.str.find_first_of("\r\n") == std::string::npos && v.str.find('\0') == std::string::npos);
    else if constexpr (std::is_same_v<T, TrainVec3i> || std::is_same_v<T, TrainVec3f>)
        return v.is_array() && v.arr.size() == 3 && std::all_of(v.arr.begin(), v.arr.end(), [](const JsonValue& item) {
            return typed(item, typename T::value_type{}) && std::isfinite(item.num);
        });
    else return v.is_null() || (typed(v, typename T::value_type{}) &&
                (v.type != Type::Number || std::isfinite(v.num)));
}

void no_controls(TrainConfig& cfg) {
    cfg.data.clear();
    cfg.resume.clear();
    cfg.output_dir_prefix.clear();
    cfg.output_dir_name.clear();
    cfg.finish_command.clear();
    cfg.viewer_port = 0;
    cfg.disable_viewer = true;
    cfg.keep_viewer_alive = false;
    cfg.cache_images = "disk";
    cfg.save_full_checkpoint = true;
}

TrainConfig parse_config(const JsonValue& json, ConfigKind kind, std::set<std::string>& seen) {
    if (!json.is_object()) bad("config must be a flat object");
    TrainConfig cfg;
    train_apply_preset(cfg, "3dgs");
    for (const auto& [key, value] : json.obj) {
        if (!seen.insert(key).second) bad("duplicate config field " + key);
        if (kind == ConfigKind::Submitted && node_owned_training_setting(key)) bad("node-owned config field " + key);
        if (kind != ConfigKind::Submitted && key == "preset") {
            if (value.type != Type::String || value.str != "3dgs") bad("invalid native preset");
            continue;
        }
#define SS_CLUSTER_FIELD(field_type, member, default_, section, tier, choices) \
        if (key == #member) { \
            if (!typed(value, cfg.member) || (value.type == Type::Number && !std::isfinite(value.num) && \
                (kind == ConfigKind::Submitted || (key != "max_world_size" && key != "outlier_threshold")))) bad("wrong value for " + key); \
            json_field::assign(cfg.member, value); \
            continue; \
        }
        SS_CONFIG_FIELDS(SS_CLUSTER_FIELD)
#undef SS_CLUSTER_FIELD
        bad("unknown config field " + key);
    }
    if (kind != ConfigKind::Submitted) {
        if (!seen.count("preset")) bad("missing saved preset");
#define SS_CLUSTER_REQUIRED(type, member, default_, section, tier, choices) \
        if (!seen.count(#member)) bad("missing saved field " #member);
        SS_CONFIG_FIELDS(SS_CLUSTER_REQUIRED)
#undef SS_CLUSTER_REQUIRED
        if (!cfg.finish_command.empty() || cfg.cache_images != "disk" ||
            !cfg.disable_viewer || !cfg.save_full_checkpoint) bad("unsafe saved controls");
    }
    if (kind == ConfigKind::Portable && (!cfg.data.empty() || !cfg.resume.empty() ||
        !cfg.output_dir_prefix.empty() || !cfg.output_dir_name.empty() ||
        cfg.viewer_port != 0 || cfg.keep_viewer_alive)) bad("saved settings are not portable");
    train_upgrade_background_mode(cfg);
    if (kind == ConfigKind::Submitted) no_controls(cfg);
    if (cfg.num_iterations < 1 || cfg.num_iterations > kMaxIterations || cfg.steps_per_save < 1 ||
        cfg.cap_max < 1 || cfg.train_batch_size < 0 || cfg.max_train_batch_size < -1 ||
        cfg.sh_degree < 0 || cfg.sh_degree > 4 || cfg.train_resolution_divisor < 0.0f)
        bad("invalid steps, cap, batch, SH degree or resolution");
    return cfg;
}

template <typename F>
void paths_in(TrainConfig& cfg, const F& edit) {
    const auto path = [&](auto& value, const char* key, const char* choices) {
        if constexpr (std::is_same_v<std::decay_t<decltype(value)>, std::string>) {
            const auto spec = train_path_spec(choices);
            if (spec.is_path && !node_owned_training_setting(key) && std::string_view(key) != "lpips_checkpoints")
                edit(value, key, spec);
        }
    };
#define SS_CLUSTER_PATH(type, member, default_, section, tier, choices) path(cfg.member, #member, choices);
    SS_CONFIG_FIELDS(SS_CLUSTER_PATH)
#undef SS_CLUSTER_PATH
}

void validate_config(const TrainConfig& c) {
    if (auto error = train_config_error(c); !error.empty()) bad(error);
    if (!(c.schedule_scale > 0.0f)) bad("schedule scale must be positive");
#define SS_CLUSTER_STEP(member) \
    if (c.member > 0 && double(c.member) * double(c.schedule_scale) > kMaxIterations) \
        bad("scaled schedule step is out of range: " #member);
    SS_SCHEDULE_STEP_FIELDS(SS_CLUSTER_STEP)
#undef SS_CLUSTER_STEP
    const auto stages = !c.progressive_resolution_schedule.empty()
        ? progressive::parse_setpoints(c.progressive_resolution_schedule)
        : c.progressive_resolution.value_or(false)
            ? progressive::automatic_setpoints(c.progressive_resolution_start,
                                                c.progressive_resolution_full_at, c.num_iterations)
            : progressive::Setpoints{};
    if (!stages.empty() && stages.back().first > kMaxIterations) bad("resolution schedule step is out of range");
    const auto& budget = c.progressive_splat_budget_schedule;
    if (budget.empty()) return;
    if (budget.find(':') != std::string::npos) {
        if (progressive::parse_budget(budget, c.cap_max).back().first > kMaxIterations)
            bad("budget schedule step is out of range");
    } else if (!stages.empty()) {
        (void)progressive::stage_budget(stages, budget, 1, c.cap_max);
    } else {
        if (std::count(budget.begin(), budget.end(), ',') >= 7)
            bad("too many progressive budget stages");
        std::istringstream items(budget);
        for (std::string item; std::getline(items, item, ',');) {
            std::int64_t cap;
            if (item.find_first_not_of(" \t") != std::string::npos &&
                !progressive::budget_value(item, c.cap_max, cap))
                bad("invalid progressive budget stage");
        }
    }
}

fs::path startup_path(const ManifestPaths& index, const fs::path& root, const std::string& relative) {
    portable_path(relative, "training input");
    const auto* entry = index.file(relative);
    if (!entry || entry->role != FileRole::Startup) bad("unlisted startup input: " + relative);
    const auto path = resolve_path(root, relative);
    if (!fs::is_regular_file(detail::plain_status(path))) bad("missing startup input: " + relative);
    return path;
}

std::string relative_source(const fs::path& root, const fs::path& path) {
    if (!path.is_absolute()) return path.generic_u8string();
    const auto relative = path.lexically_relative(root);
    if (relative.empty()) bad("path is not in this attempt's dataset");
    const auto name = relative.generic_u8string();
    portable_path(name, "training input");
    return name;
}

void check_region_refs(const JsonValue& region, const fs::path& parent, const ManifestPaths& index, const fs::path& root) {
    if (const auto* file = region.find("file")) {
        if (file->type != Type::String) bad("invalid ROI label file");
        portable_path(file->str, "ROI label file");
        (void)startup_path(index, root, (parent / fs::u8path(file->str)).generic_u8string());
    }
    if (const auto* kids = region.find("children"); kids && kids->is_array())
        for (const auto& child : kids->arr) check_region_refs(child, parent, index, root);
}

void check_roi(const std::string& name, const ManifestPaths& index, const fs::path& root) {
    if (name == "off") return;
    // The native default discovers a region from the dataset's startup files.
    const auto roi = name.empty() ? resolve_roi_setting({}, root.string()).path : name;
    if (roi.empty()) return;
    const auto relative = relative_source(root, fs::path(roi));
    const auto path = startup_path(index, root, relative);
    check_region_refs(json_parse(read_bytes(path, kInputJsonBytes)), fs::u8path(relative).parent_path(), index, root);
}

void validate_paths(TrainConfig& cfg, const std::set<std::string>& seen,
                    const ManifestPaths& index, const fs::path& root) {
    paths_in(cfg, [&](std::string& value, const char* key, TrainPathSpec spec) {
        if (value.empty() || special_path(key, value)) return;
        portable_path(value, key);
        if (spec.folder) {
            if (seen.count(key) && !index.is_directory(value)) {
                // Native optional default mask/depth/normal folders may not exist.
                const TrainConfig defaults;
                if (!((key == std::string_view("mask_dir") && value == defaults.mask_dir) ||
                      (key == std::string_view("depth_dir") && value == defaults.depth_dir) ||
                      (key == std::string_view("normal_dir") && value == defaults.normal_dir) ||
                      (key == std::string_view("image_dir") && value == defaults.image_dir)))
                    bad("unlisted dataset directory: " + value);
            }
        } else {
            (void)startup_path(index, root, value);
            if (*spec.extension && fs::u8path(value).extension() != spec.extension)
                bad(std::string("unexpected extension for ") + key);
        }
    });
    if (!cfg.partition.empty()) {
        const auto path = startup_path(index, root, cfg.partition);
        const auto json = json_parse(read_bytes(path, kInputJsonBytes));
        const auto* binary = json.find("binary");
        if (binary && binary->type != Type::String) bad("invalid partition companion");
        const auto name = binary ? binary->str : path.stem().u8string() + ".bin";
        portable_path(name, "partition companion");
        (void)startup_path(index, root, (fs::u8path(cfg.partition).parent_path() / fs::u8path(name)).generic_u8string());
        if (const auto* options = json.find("options"); options && cfg.roi_region.empty()) {
            if (const auto* roi = options->find("roi_region")) {
                if (roi->type != Type::String) bad("invalid partition ROI");
                if (!roi->str.empty() && roi->str != "off") portable_path(roi->str, "partition ROI");
                check_roi(roi->str, index, root);
            }
        }
    }
    check_roi(cfg.roi_region, index, root);
    if (cfg.seed_pointcloud.empty() && cfg.random_init != "always" &&
        (cfg.init_ply.empty() || cfg.init_ply_add_points)) {
        const auto automatic = dense::automatic_seed(root.string());
        if (!automatic.empty()) (void)startup_path(index, root, relative_source(root, fs::path(automatic)));
    }
}

bool needs_lpips(const TrainConfig& cfg) {
#ifdef SS_HAVE_LPIPS
    return lpips_wanted(cfg);
#else
    (void)cfg;
    return false;
#endif
}

void validate_lpips_reference(const TrainConfig& cfg) {
    const std::string_view path = cfg.lpips_checkpoints;
    if (path.empty()) {
        if (needs_lpips(cfg)) bad("missing LPIPS model reference");
        return;
    }
    if (!needs_lpips(cfg) || path.substr(0, kLpipsPrefix.size()) != kLpipsPrefix)
        bad("invalid portable LPIPS model reference");
    const auto digest = path.substr(kLpipsPrefix.size());
    if (digest.size() != 64 || digest.find_first_not_of("0123456789abcdef") != digest.npos)
        bad("invalid portable LPIPS model reference");
}

#ifdef SS_HAVE_LPIPS
const std::array<const nn::FetchFile*, 4> kLpipsFiles{
    &lpips::backbone_file(lpips::Net::Alex), &lpips::linear_file(lpips::Net::Alex),
    &lpips::backbone_file(lpips::Net::Vgg), &lpips::linear_file(lpips::Net::Vgg),
};

std::string lpips_reference(const std::array<Blob, 4>& blobs) {
    Sha256 hash;
    for (const auto& blob : blobs)
        hash.update(reinterpret_cast<const std::uint8_t*>(blob.sha256.data()), blob.sha256.size());
    return std::string(kLpipsPrefix) + hash.hex();
}

// Inspect ancestors before normalizing away any "." or ".." from the local
// override. The same link policy applies to existing default-cache paths.
fs::path unlinked_model_path(const fs::path& path) {
    const auto absolute = fs::absolute(path);
    auto part = absolute.root_path();
    for (const auto& component : absolute.relative_path()) {
        part /= component;
        (void)detail::plain_status(part);
    }
    return absolute.lexically_normal();
}

struct LpipsModels {
    std::string reference;
    Manifest files;
};

LpipsModels register_lpips(const fs::path& folder, BlobFiles& inputs, HashLedger& hashes) {
    if (folder.empty()) {
        for (const auto* file : kLpipsFiles) (void)unlinked_model_path(nn::cached_path(*file));
    } else if (!fs::is_directory(detail::plain_status(folder))) {
        bad("LPIPS override is not an existing directory");
    }
    const auto alex = lpips::resolve(lpips::Net::Alex, folder.string());
    const auto vgg = lpips::resolve(lpips::Net::Vgg, folder.string());
    const std::array<fs::path, 4> paths{alex.backbone, alex.linear, vgg.backbone, vgg.linear};
    std::array<Blob, 4> blobs;
    for (std::size_t i = 0; i < paths.size(); ++i) {
        const auto source = unlinked_model_path(paths[i]);
        if (!fs::is_regular_file(detail::plain_status(source))) bad("missing LPIPS weight: " + source.u8string());
        const auto mtime = fs::last_write_time(source);
        const auto size = fs::file_size(source);
        // The default resolver already verified these pinned hashes.
        blobs[i] = {folder.empty() ? kLpipsFiles[i]->sha256 : hashes.get(source), size};
        if (!size || blobs[i].sha256.empty() || fs::file_size(source) != size || fs::last_write_time(source) != mtime)
            bad("cannot hash stable LPIPS weight: " + source.u8string());
        inputs.emplace(blobs[i].sha256, source);
    }
    LpipsModels models{lpips_reference(blobs), {}};
    for (std::size_t i = 0; i < blobs.size(); ++i)
        models.files.push_back({models.reference + '/' + kLpipsFiles[i]->file, std::move(blobs[i]), 0, FileRole::Model});
    return models;
}

void validate_lpips_manifest(const std::string& reference, const ManifestPaths& index, const fs::path& root = {}) {
    std::array<Blob, 4> blobs;
    for (std::size_t i = 0; i < blobs.size(); ++i) {
        const auto name = reference + '/' + kLpipsFiles[i]->file;
        const auto* entry = index.file(name);
        if (!entry || entry->path != name || entry->role != FileRole::Model || !entry->blob.size)
            bad("undeclared LPIPS model input: " + name);
        blobs[i] = entry->blob;
        if (!root.empty()) {
            const auto local = resolve_path(root, name);
            if (!fs::is_regular_file(detail::plain_status(local)) || fs::file_size(local) != entry->blob.size ||
                sha256_file(local) != entry->blob.sha256)
                bad("LPIPS model input does not match its manifest: " + name);
        }
    }
    if (lpips_reference(blobs) != reference) bad("LPIPS model reference does not match its manifest");
}
#endif

void rewrite_lpips(JsonValue& json, const std::string& reference) {
    for (auto& [key, value] : json.obj) {
        if (key != "lpips_checkpoints") continue;
        value.type = Type::String;
        value.str = reference;
        return;
    }
    JsonValue value;
    value.type = Type::String;
    value.str = reference;
    json.obj.emplace_back("lpips_checkpoints", std::move(value));
}

using jobs_detail::register_bytes;

bool equal_requirements(const Requirements& a, const Requirements& b) {
    return a.disk_bytes == b.disk_bytes && a.ram_bytes == b.ram_bytes && a.vram_bytes == b.vram_bytes &&
           a.cores == b.cores && a.gpu == b.gpu;
}

void emit_arg(std::vector<std::string>& args, const std::string& name, std::string value) {
    // Values are argv elements, not shell text. Free-form strings are either validated
    // schedules or validated path names, and may be empty when overriding a saved path.
    args.push_back("--" + name);
    args.push_back(std::move(value));
}

template <typename T>
void emit_value(std::vector<std::string>& args, const std::string& name, const T& value) {
    if constexpr (std::is_same_v<T, std::string>) emit_arg(args, name, value);
    else if constexpr (std::is_same_v<T, bool>) emit_arg(args, name, value ? "1" : "0");
    else if constexpr (std::is_same_v<T, int>) emit_arg(args, name, std::to_string(value));
    else if constexpr (std::is_same_v<T, float>) emit_arg(args, name, std::isinf(value) ? "inf" : json_number_exact(value));
    else if constexpr (std::is_same_v<T, TrainVec3i> || std::is_same_v<T, TrainVec3f>) {
        args.push_back("--" + name);
        for (const auto x : value) args.push_back(json_number_exact(x));
    } else if (value) emit_value(args, name, *value);
    else emit_arg(args, name, "none");
}

bool numbered(std::string_view name, std::string_view prefix, std::string_view suffix) {
    if (name.size() <= prefix.size() + suffix.size() || name.substr(0, prefix.size()) != prefix ||
        name.substr(name.size() - suffix.size()) != suffix) return false;
    auto digits = name.substr(prefix.size(), name.size() - prefix.size() - suffix.size());
    return std::all_of(digits.begin(), digits.end(), [](char c) { return c >= '0' && c <= '9'; });
}

bool checkpoint_name(std::string_view path, std::string_view extension) {
    return path == "run" + std::string(extension) || numbered(path, "run_step-", extension);
}

bool releasable(const ManifestEntry& entry) {
    const std::string_view path = entry.path;
    if (path == "config.json" || path == "scene_transform.json" || path == "run.json" || path == "metrics.json" ||
        path == "background.webp" || checkpoint_name(path, ".tar") ||
        checkpoint_name(path, ".ply")) return true;
    if (path.substr(0, 12) == "roi-cameras-" && path.size() == 80 && path.substr(76) == ".bin") {
        validate_blob({std::string(path.substr(12, 64)), 0});
        if (path.substr(12, 64) != entry.blob.sha256) bad("ROI camera metadata digest mismatch");
        return true;
    }
    if (path.substr(0, 5) == "perf/") {
        const auto slash = path.find('/', 5);
        if (slash == path.npos || path.substr(5, slash - 5).find_first_not_of("0123456789-") != path.npos)
            return false;
        const auto name = path.substr(slash + 1);
        return name == "meta.json" || name == "system.csv" || name == "gpu_engines.csv" ||
               name == "nvidia.csv" || name == "train_perf.csv" || name == "checkpoint_saves.csv";
    }
    return numbered(path, "eval-gt-", ".png") || numbered(path, "eval-render-", ".png") ||
           numbered(path, "eval-mask-", ".png");
}

int validate_checkpoint(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    const auto members = ckpt::tar_index(in);
    std::set<std::string_view> names;
    for (const auto& m : members) {
        if (!m.size || !names.insert(m.name).second || m.name.find_first_of("/\\:") != std::string::npos)
            bad("invalid or duplicate checkpoint member");
        if (m.name == "state.json" || m.name == "checksums.json") {
            if (m.size > kConfigBytes) bad("checkpoint metadata is too large");
        } else if (fs::path(m.name).extension() == ".npy") {
            if (!ckpt::npy_locate(in, m.data_offset, m.size).data_bytes) bad("empty checkpoint array");
        } else {
            bad("unexpected checkpoint member");
        }
    }
    const auto pair = [&](const char* a, const char* b) { return names.count(a) && names.count(b); };
    if (!names.count("world.means.npy") || !names.count("world.opacities.npy") ||
        !names.count("checksums.json") || !(pair("eng.g1_means.npy", "eng.g2_means.npy") ||
        pair("eng.means_qfpbo.q.npy", "eng.means_qfpbo.qb.npy"))) bad("checkpoint has no optimizer state");
    const auto state = ckpt::read_state_json(file);
    if (ckpt::read_state_int(state, "format_version", 2) != 2 || ckpt::read_state_int(state, "full_resume", 1) != 1)
        bad("not a full native checkpoint");
    ckpt::verify_checkpoint(file, true);
    return ckpt::read_state_int(state, "step", kMaxIterations, -1);
}

int checkpoint_step(const JsonValue& run, Outcome outcome) {
    const auto status = outcome == Outcome::Stopped ? "stopped" : "completed";
    if (jobs_detail::field(run, "status", Type::String).str != status ||
        !jobs_detail::field(run, "final_checkpoint", Type::Bool).b) bad("native run did not save its final checkpoint");
    const auto final_step = ckpt::read_state_int(run, "final_step", kMaxIterations, -1);
    if (final_step < 0) bad("native training step is missing");
    return final_step;
}

fs::path checked_checkpoint(const fs::path& root, const JsonValue& record, Outcome outcome) {
    const int final_step = checkpoint_step(record, outcome);
    const int saved_step = ckpt::read_state_int(record, "final_checkpoint_step", kMaxIterations, final_step);
    if (saved_step != final_step && (outcome != Outcome::Completed || saved_step > final_step ||
        saved_step != ckpt::read_state_int(record, "best_validation_step", kMaxIterations, -1)))
        bad("invalid restored checkpoint step");
    fs::path checkpoint;
    for (const auto& item : fs::directory_iterator(root)) {
        const auto name = item.path().filename().u8string();
        if (!checkpoint_name(name, ".tar")) continue;
        const auto tar = resolve_path(root, name);
        auto ply = fs::u8path(name);
        ply.replace_extension(".ply");
        const auto model = resolve_path(root, ply.generic_u8string());
        if (!fs::is_regular_file(detail::plain_status(model)) || !fs::file_size(model)) bad("missing native splat export");
        const auto step = validate_checkpoint(tar);
        if (step >= 0 && step == saved_step) checkpoint = tar;
        if (outcome == Outcome::Stopped && step > final_step) bad("checkpoint is newer than the stopped run");
    }
    if (checkpoint.empty()) bad("checkpoint does not match the final native training step");
    return checkpoint;
}

void portable_record(JsonValue& run, bool rewrite) {
    for (auto& [key, value] : run.obj) {
        if (key == "data" || key == "resume" || key == "log") {
            if (rewrite) value = JsonValue{};
            else if (!value.is_null()) bad("run record contains a machine-local path");
        } else if (key == "earlier_runs" && value.is_array()) {
            for (auto& item : value.arr) portable_record(item, rewrite);
        }
    }
}

TrainConfig load_portable_config(const fs::path& path, std::set<std::string>& seen) {
    auto cfg = parse_config(json_parse(read_bytes(path, kConfigBytes)), ConfigKind::Portable, seen);
    validate_config(cfg);
    validate_lpips_reference(cfg);
    return cfg;
}

Requirements resumed_footprint(const Requirements& fresh, Manifest inputs, const ProbeTable& facts,
                               const Manifest& previous, const TrainConfig& saved) {
    inputs.reserve(inputs.size() + previous.size());
    for (std::size_t i = 0; i < previous.size(); ++i) {
        // Resume staging has a copy of each file. Charge each file in full on
        // both peers without needing to rehash the attempt-local staged files.
        // The synthetic key cannot collide with a valid input SHA-256.
        const auto& file = previous[i];
        inputs.push_back({file.path, {"resume:" + std::to_string(i), file.blob.size}, 0, FileRole::Checkpoint});
    }
    const auto resumed = training_requirements(saved, inputs, facts);
    return {std::max(fresh.disk_bytes, resumed.disk_bytes), std::max(fresh.ram_bytes, resumed.ram_bytes),
            std::max(fresh.vram_bytes, resumed.vram_bytes), std::max(fresh.cores, resumed.cores), fresh.gpu};
}

std::string saved_config(const TrainConfig& cfg) {
    std::string text = R"({"preset":"3dgs")";
    for (const auto& [key, value] : train_config_json_pairs(cfg)) text += ',' + json_quote(key) + ':' + value;
    return text + "}\n";
}

void expand_split(PreparedJob& job, const fs::path& work, unsigned parts, Capture& capture) {
    auto run = std::move(job.graph.back());
    job.graph.pop_back();
    const auto& a = run.task.attempt;
    const auto split = a.task + "-split", merge = a.task + "-merge";
    const auto settings = json_parse("{\"parts\":" + std::to_string(parts) + "}");
    const auto& inputs = capture.files;
    auto split_settings = settings;
    split_settings.obj.emplace_back("train_config", *run.task.settings.find("train_config"));
    const auto source = jobs_detail::register_bytes(job.inputs, work / "split.manifest", encode_manifest(inputs));
    job.graph.push_back({{{a.job, split, 1}, TaskKind::PartitionSplit, source, run.task.probes,
                          capture_requirements(TaskKind::PartitionSplit, inputs), std::move(split_settings)}, run.dependencies});
    std::vector<std::string> dependencies{split};
    dependencies.reserve(parts + 1);
    for (unsigned part = 0; part < parts; ++part) {
        auto spec = run.task;
        spec.attempt.task += "-part-" + std::to_string(part);
        spec.settings.obj.emplace_back("part", json_parse(std::to_string(part)));
        dependencies.push_back(spec.attempt.task);
        auto needs = run.dependencies;
        needs.push_back(split);
        job.graph.push_back({std::move(spec), std::move(needs), run.work});
    }
    const auto empty = jobs_detail::register_bytes(job.inputs, work / "merge.manifest", encode_manifest({}));
    job.graph.push_back({{{a.job, merge, 1}, TaskKind::PartitionMerge, empty, {},
                          capture_requirements(TaskKind::PartitionMerge, {}), settings}, std::move(dependencies)});
    run.task.attempt.task += "-evaluate";
    run.task.kind = TaskKind::Evaluate;
    run.dependencies.push_back(merge);
    run.work = std::max(1.0, double(capture.probes.size()));
    job.graph.push_back(std::move(run));
}

void configure_evaluation(TrainConfig& cfg, std::set<std::string>& seen, std::int64_t splats) {
    if (splats <= 0 || splats > (std::numeric_limits<int>::max)()) bad("invalid merged splat count");
    if (!cfg.partition.empty()) bad("cannot evaluate a merged model in a single partition");
    // The merger writes dataset coordinates. Score all its splats without reseeding or recentering.
    cfg.scene_center = "none";
    cfg.init_ply = kMergedFile;
    cfg.init_ply_add_points = false;
    cfg.cap_max = static_cast<int>(splats);
    cfg.train_batch_size = 1;
    cfg.save_eval_images = false;
    cfg.log_performance = false;
    seen.insert({"scene_center", "init_ply", "init_ply_add_points", "cap_max", "train_batch_size",
                 "save_eval_images", "log_performance"});
    if (cfg.eval_mode == "all") {
        // No holdout was requested. Score a sample of the training views, not a validation set.
        cfg.eval_mode = "interval";
        cfg.eval_interval = 8;
        cfg.eval_lpips = false;
        seen.insert({"eval_mode", "eval_interval", "eval_lpips"});
    }
}

}  // namespace

void native_capture_child(const char* action, const fs::path& input, const fs::path& output) {
#if defined(SS_TOOL_GUI) && defined(SS_TOOL_SFM)
    std::string detail;
    const std::atomic<bool> cancel{false};
    const int rc = gui::run_process({app::exe_path(), "cluster", action, input.u8string(), output.u8string()},
        {}, [&](const std::string& line) { if (!line.empty()) detail = line; }, cancel);
    if (rc) throw std::runtime_error(detail.empty() ? "native capture preparation failed" : detail);
#else
    throw std::invalid_argument("native capture preparation requires a build with the desktop dataset tools");
#endif
}

Requirements resumed_requirements(const Requirements& fresh, Manifest inputs, const ProbeTable& facts,
                                  const Manifest& previous, const fs::path& portable_config) {
    std::set<std::string> seen;
    const auto saved = load_portable_config(portable_config, seen);
#ifdef SS_HAVE_LPIPS
    if (!saved.lpips_checkpoints.empty()) validate_lpips_manifest(saved.lpips_checkpoints, ManifestPaths(inputs));
#endif
    return resumed_footprint(fresh, std::move(inputs), facts, previous, saved);
}

TrainConfig split_training_config(const fs::path& config) {
    std::set<std::string> seen;
    auto cfg = parse_config(jobs_detail::parse_record(read_bytes(config, kConfigBytes), kConfigBytes),
                            ConfigKind::Submitted, seen);
    paths_in(cfg, [](std::string& value, const char* key, TrainPathSpec) {
        if (!value.empty() && !special_path(key, value)) portable_path(value, key);
    });
    train_resolve_macros(cfg, seen);
    validate_config(cfg);
    return cfg;
}

Requirements prepared_training_requirements(const Manifest& inputs, const ProbeTable& facts,
                                           const fs::path& config, std::int64_t merged_splats) {
    std::set<std::string> seen;
    auto cfg = parse_config(jobs_detail::parse_record(read_bytes(config, kConfigBytes), kConfigBytes),
                            ConfigKind::Submitted, seen);
    if (merged_splats) configure_evaluation(cfg, seen, merged_splats);
    train_resolve_macros(cfg, seen);
    validate_config(cfg);
    return training_requirements(cfg, inputs, facts);
}

PreparedJob prepare_training(const fs::path& job_file, const std::string& job_id,
                            const fs::path& work, HashLedger& hashes) {
    jobs_detail::validate_id(job_id);
    const auto job_abs = fs::absolute(job_file);
    const auto bytes = read_bytes(job_abs, kJobBytes);
    auto job = jobs_detail::parse_record(bytes.size() >= 3 && bytes.compare(0, 3, "\xef\xbb\xbf") == 0
                  ? std::string_view(bytes).substr(3) : std::string_view(bytes), kJobBytes);
    if (job.has("mesh"))
        return prepare_mesh(job, fs::canonical(job_abs.parent_path()), job_id, work, hashes);
    unsigned parts = 0;
    if (job.has("split_parts")) {
        parts = jobs_detail::count(jobs_detail::field(job, "split_parts", Type::Number), 254);
        if (parts < 2) bad("split_parts must be between 2 and 254");
        job.obj.erase(std::find_if(job.obj.begin(), job.obj.end(), [](const auto& item) {
            return item.first == "split_parts";
        }));
    }
    const auto* output = job.find("output");
    const auto* prepare = job.find("prepare");
    if (prepare) {
        if (output) jobs_detail::check_fields(job, {"dataset", "output", "prepare", "runs"});
        else jobs_detail::check_fields(job, {"dataset", "prepare", "runs"});
    } else if (output) jobs_detail::check_fields(job, {"dataset", "output", "runs"});
    else jobs_detail::check_fields(job, {"dataset", "runs"});
    const auto& runs = jobs_detail::field(job, "runs", Type::Array).arr;
    if (parts && runs.size() != 1) bad("split training requires exactly one run");
    if (runs.empty() && !prepare) bad("job must contain at least one run");
    const auto parent = fs::canonical(job_abs.parent_path());
    auto root = detail::unlinked_root(local_path(parent, jobs_detail::field(job, "dataset", Type::String)));
    const bool native = prepare && prepare->has("native");
    PreparedJob result;
    result.output = fs::weakly_canonical(output ? local_path(parent, *output) : parent / "cluster-results");
    const auto work_dir = fs::weakly_canonical(fs::absolute(work));
    if ((!native && (below(root, result.output) || below(root, work_dir))) ||
        below(result.output, root) || below(result.output, work_dir) || below(work_dir, result.output) ||
        (fs::exists(result.output) && !fs::is_directory(result.output))) bad("dataset, output and staging overlap or output is not a directory");
    fs::create_directories(work_dir);
    Capture capture;
    if (prepare) {
        if (native) {
            const auto selection = native_inputs(*prepare, root, work_dir, result.output, hashes);
            capture = prepare_capture(result, selection, job_id, root, work_dir, hashes);
        } else capture = prepare_capture(result, *prepare, job_id, root, work_dir, hashes);
        if (runs.empty()) {
            hashes.save();
            return result;
        }
    } else {
        capture.files = build_manifest(root, hashes, [](const fs::path& path, std::string_view relative, bool directory) {
            if (reserved_path(relative)) bad("dataset contains reserved training metadata directory");
            if (!directory || !image_discovery::downscale_folder(path)) return false;
            (void)detail::plain_status(path / image_discovery::kDownscaleMarker);
            return true;
        });
        capture.probes = probe_training_files(root, capture.files);
        for (const auto& entry : capture.files) result.inputs.emplace(entry.blob.sha256, root / fs::u8path(entry.path));
    }
    auto& files = capture.files;
    const auto& facts = capture.probes;
    const ManifestPaths index(files);
    const auto first_train = result.graph.size();
    const auto metadata = resolve_path(work_dir, kConfigDir);
    fs::create_directories(metadata);
    std::set<std::string> ids;
#ifdef SS_HAVE_LPIPS
    std::map<fs::path, std::string> resolved_folders;
    std::map<std::string, Manifest> model_manifests;
#endif
    std::map<std::string, std::vector<std::size_t>> runs_by_model;
    std::vector<TrainConfig> configs;
    configs.reserve(runs.size());
    result.graph.reserve(first_train + runs.size());
    for (const auto& stage : result.graph) ids.insert(stage.task.attempt.task);
    for (const auto& run : runs) {
        jobs_detail::check_fields(run, {"id", "config"});
        const auto& id = jobs_detail::field(run, "id", Type::String).str;
        jobs_detail::validate_id(id);
        portable_path(id, "run ID");
        const auto folded = ascii_lower(id);
        if (prepare && folded == "dataset") bad("reserved dataset run name");
        if (!ids.insert(folded).second) bad("duplicate run: " + id);
        const auto& json = jobs_detail::field(run, "config", Type::Object);
        std::set<std::string> seen;
        auto cfg = parse_config(json, ConfigKind::Submitted, seen);
        if (parts) {
            jobs_detail::validate_id(id + "-evaluate");
            if (!cfg.partition.empty() || cfg.partition_part != -1)
                bad("split training requires an unpartitioned run");
        }
        validate_paths(cfg, seen, index, root);
        train_resolve_macros(cfg, seen);
        validate_config(cfg);
        std::string reference;
#ifdef SS_HAVE_LPIPS
        if (needs_lpips(cfg)) {
            const auto folder = cfg.lpips_checkpoints.empty() ? fs::path{} :
                unlinked_model_path(parent / fs::u8path(cfg.lpips_checkpoints));
            auto [it, first] = resolved_folders.try_emplace(folder);
            if (first) {
                auto models = register_lpips(folder, result.inputs, hashes);
                it->second = models.reference;
                model_manifests.try_emplace(models.reference, std::move(models.files));
            }
            reference = it->second;
        }
#endif
        std::string config;
        if (!reference.empty() || seen.count("lpips_checkpoints")) {
            auto portable = json;
            rewrite_lpips(portable, reference);
            config = json_text(portable);
        } else {
            config = json_text(json);
        }
        cfg.lpips_checkpoints = std::move(reference);
        if (config.size() > kConfigBytes) bad("training settings too large");
        const auto name = "train-" + id + ".json";
        const auto relative = std::string(kConfigDir) + '/' + name;
        files.push_back({relative, register_bytes(result.inputs, resolve_path(metadata, name), config), 0, FileRole::Startup});
        runs_by_model[cfg.lpips_checkpoints].push_back(configs.size());
        configs.push_back(std::move(cfg));
        result.graph.push_back({{{job_id, id, 1}, TaskKind::Train, {}, {}, {},
                                 json_parse("{\"train_config\":" + json_quote(relative) + '}')}, capture.dependencies,
                                 static_cast<double>(configs.back().num_iterations)});
    }
    const auto probe_blob = register_bytes(result.inputs, resolve_path(work_dir, "probes.txt"), encode_probes(facts));
    const auto shared_files = files.size();
    for (const auto& [reference, runs] : runs_by_model) {
#ifdef SS_HAVE_LPIPS
        if (!reference.empty()) {
            const auto& models = model_manifests.at(reference);
            files.insert(files.end(), models.begin(), models.end());
        }
#endif
        const auto filename = reference.empty() ? "manifest.txt" : fs::u8path(reference).filename().u8string() + ".txt";
        const auto manifest = register_bytes(result.inputs, resolve_path(work_dir, filename), encode_manifest(files));
        for (const auto i : runs) {
            auto& task = result.graph[first_train + i].task;
            task.manifest = manifest;
            task.probes = probe_blob;
            task.needs = training_requirements(configs[i], files, facts);
            (void)encode_task(task);
        }
        files.resize(shared_files);
    }
    if (parts) expand_split(result, work_dir, parts, capture);
    hashes.save();
    return result;
}

std::vector<std::string> training_args(const fs::path& executable, const Assignment& assignment,
    const ChildPaths& child, const Manifest& files, const ProbeTable& facts, const fs::path& resume,
    const std::string& device, Requirements& checked_needs, std::uint64_t& transfer_window) {
    const auto& task = assignment.task;
    const bool evaluate = task.kind == TaskKind::Evaluate;
    if ((task.kind != TaskKind::Train && !evaluate) || !task.probes || !assignment.gpu_index || device.empty())
        bad("training requires verified probes and an assigned local GPU");
    jobs_detail::validate_settings(task);
    const auto root = detail::unlinked_root(child.inputs);
    const auto outputs = detail::unlinked_root(child.outputs);
    if (below(root, outputs) || below(outputs, root) || fs::exists(resolve_path(outputs, "run")))
        bad("invalid attempt output directory");
    const ManifestPaths index(files);
    const auto& relative = task.settings.find("train_config")->str;
    const auto* config = index.file(relative);
    if (!config || config->role != FileRole::Startup) bad("training config is not a declared startup file");
    const auto config_bytes = read_bytes(index.resolve_reference(root, {}, relative), kConfigBytes);
    Sha256 hash;
    hash.update(reinterpret_cast<const std::uint8_t*>(config_bytes.data()), config_bytes.size());
    if (config->blob.size != config_bytes.size() || config->blob.sha256 != hash.hex()) bad("configuration content does not match its manifest");
    std::set<std::string> seen;
    auto cfg = parse_config(jobs_detail::parse_record(config_bytes, kConfigBytes), ConfigKind::Submitted, seen);
    if (evaluate) {
        if (!resume.empty()) bad("evaluation cannot resume training");
        const auto model = startup_path(index, root, kMergedFile);
        configure_evaluation(cfg, seen, splat_ply_shape(model.string()).num);
    } else if (const auto* part = task.settings.find("part")) {
        if (!cfg.partition.empty() || cfg.partition_part != -1)
            bad("conflicting partition settings");
        cfg.partition = kSplitFile;
        cfg.partition_part = static_cast<int>(part->as_int());
        seen.insert({"partition", "partition_part"});
    }
    validate_paths(cfg, seen, index, root);
    auto effective = cfg;
    train_resolve_macros(effective, seen);
    validate_config(effective);
    validate_lpips_reference(effective);
#ifdef SS_HAVE_LPIPS
    if (!effective.lpips_checkpoints.empty()) validate_lpips_manifest(effective.lpips_checkpoints, index, root);
#endif
    const auto fresh = training_requirements(effective, files, facts);
    if (!equal_requirements(fresh, task.needs)) bad("declared resources differ from validated settings");
    checked_needs = fresh;
    transfer_window = training_transfer_window(effective, files);

    const fs::path installed(app::exe_path());
    if (!executable.is_absolute() || installed.empty() || fs::canonical(executable) != fs::canonical(installed))
        bad("trainer is not the installed Spirula executable");
    std::vector<std::string> args{installed.string(), "train"};
    if (!resume.empty()) {
        const auto previous = detail::unlinked_root(resume);
        if (below(previous, outputs) || below(outputs, previous) || below(previous, root) || below(root, previous))
            bad("staged resume overlaps inputs or outputs");
        // The native resume loader reads the saved settings first, then applies only
        // explicit flags. Do not pass profile/macro flags again or scale twice.
        std::set<std::string> saved;
        auto saved_cfg = load_portable_config(resolve_path(previous, "config.json"), saved);
        if (task.settings.has("part") && (saved_cfg.partition != cfg.partition ||
            saved_cfg.partition_part != cfg.partition_part)) bad("checkpoint belongs to another partition");
        if (saved_cfg.lpips_checkpoints != effective.lpips_checkpoints)
            bad("saved LPIPS models differ from the assigned training settings");
        validate_paths(saved_cfg, saved, index, root);
        const auto previous_files = [&] {
            Manifest entries;
            for (const auto& item : fs::recursive_directory_iterator(previous)) {
                const auto name = item.path().lexically_relative(previous).generic_u8string();
                if (fs::is_regular_file(detail::plain_status(resolve_path(previous, name))))
                    entries.push_back({name, {{}, fs::file_size(item.path())}, 0, FileRole::Checkpoint});
            }
            return entries;
        }();
        auto record = json_parse(read_bytes(resolve_path(previous, "run.json"), kConfigBytes));
        portable_record(record, false);
        const auto checkpoint = checked_checkpoint(previous, record, Outcome::Stopped);
        if (checkpoint_step(record, Outcome::Stopped) >= saved_cfg.num_iterations)
            bad("stopped checkpoint already reached its iteration limit");
        checked_needs = resumed_footprint(fresh, files, facts, previous_files, saved_cfg);
        transfer_window = training_transfer_window(saved_cfg, files);
        emit_arg(args, "resume", checkpoint.string());
        paths_in(saved_cfg, [&](std::string& value, const char* key, TrainPathSpec spec) {
            if (!value.empty() && !special_path(key, value) && !spec.in_data) value = resolve_path(root, value).string();
            emit_arg(args, key, value);
        });
    } else {
        paths_in(cfg, [&](std::string& value, const char* key, TrainPathSpec spec) {
            if (!value.empty() && !special_path(key, value) && !spec.in_data) value = resolve_path(root, value).string();
        });
#define SS_CLUSTER_ARG(type, member, default_, section, tier, choices) \
        if (seen.count(#member) && std::string_view(#member) != "lpips_checkpoints") emit_value(args, #member, cfg.member);
        SS_CONFIG_FIELDS(SS_CLUSTER_ARG)
#undef SS_CLUSTER_ARG
    }
    if (!effective.lpips_checkpoints.empty())
        emit_arg(args, "lpips_checkpoints", resolve_path(root, effective.lpips_checkpoints).string());
    emit_arg(args, "device", device);
    emit_arg(args, "data", root.string());
    emit_arg(args, "output_dir_prefix", outputs.string());
    emit_arg(args, "output_dir_name", "run");
    emit_arg(args, "disable_viewer", "1");
    emit_arg(args, "keep_viewer_alive", "0");
    emit_arg(args, "cache_images", "disk");
    emit_arg(args, "save_full_checkpoint", "1");
    return args;
}

Manifest training_outputs(const fs::path& outputs, Outcome outcome, HashLedger& hashes, bool received) {
    if (outcome != Outcome::Completed && outcome != Outcome::Stopped) bad("failed training cannot release artifacts");
    const auto root = detail::unlinked_root(outputs);
    const auto cfg_path = resolve_path(root, "config.json");
    const auto run_path = resolve_path(root, "run.json");
    auto cfg_json = json_parse(read_bytes(cfg_path, kConfigBytes));
    auto record = json_parse(read_bytes(run_path, kConfigBytes));
    const auto* data = cfg_json.find("data");
    const bool native = !received && data && !data->is_null();
    std::set<std::string> seen;
    auto cfg = parse_config(cfg_json, native ? ConfigKind::Native : ConfigKind::Portable, seen);
    const auto dataset = native ? detail::unlinked_root(root.parent_path().parent_path() / "inputs") : fs::path{};
    if (native && (!fs::path(cfg.data).is_absolute() || fs::path(cfg.data) != dataset ||
        fs::path(cfg.output_dir_prefix) != root.parent_path() || cfg.output_dir_name != "run"))
        bad("native settings refer to another attempt");
    if (native && !cfg.lpips_checkpoints.empty()) {
        const auto path = fs::u8path(cfg.lpips_checkpoints);
        if (!path.is_absolute()) bad("native LPIPS models must be in this attempt's inputs");
        cfg.lpips_checkpoints = path.lexically_relative(dataset).generic_u8string();
        validate_lpips_reference(cfg);
        if (cfg.lpips_checkpoints.empty() || resolve_path(dataset, cfg.lpips_checkpoints) != path ||
            !fs::is_directory(detail::plain_status(path))) bad("native LPIPS models must be in this attempt's inputs");
    } else {
        validate_lpips_reference(cfg);
    }
    paths_in(cfg, [&](std::string& value, const char* key, TrainPathSpec) {
        if (value.empty() || special_path(key, value)) return;
        if (native) value = relative_source(dataset, fs::path(value));
        portable_path(value, key);
    });
    validate_config(cfg);
    const auto scene = resolve_path(root, "scene_transform.json");
    SceneTransform transform;
    if (fs::file_size(scene) > kConfigBytes || !read_scene_transform_json(scene.string(), transform))
        bad("invalid scene transform");
    (void)checked_checkpoint(root, record, outcome);
    portable_record(record, native);
    if (native) {
        no_controls(cfg);
        write_bytes(cfg_path, saved_config(cfg));
        write_bytes(run_path, json_text(record));
    }
    auto manifest = build_manifest(root, hashes);
    manifest.erase(std::remove_if(manifest.begin(), manifest.end(), [received](const auto& e) {
        if (releasable(e)) return false;
        if (received) bad("received run contains an unreleasable file: " + e.path);
        return true;
    }), manifest.end());
    for (auto& entry : manifest) entry.role = checkpoint_name(entry.path, ".tar") ? FileRole::Checkpoint : FileRole::Result;
    return manifest;
}

Manifest part_model(const TaskSpec& task, const fs::path& directory, const Manifest& files) {
    const auto part = jobs_detail::count(jobs_detail::field(task.settings, "part", Type::Number), 253);
    const auto cfg = json_parse(read_bytes(resolve_path(directory, "config.json"), kConfigBytes));
    if (jobs_detail::field(cfg, "partition", Type::String).str != kSplitFile ||
        jobs_detail::field(cfg, "partition_part", Type::Number).num != part)
        bad("completed run belongs to another partition");
    const auto record = json_parse(read_bytes(resolve_path(directory, "run.json"), kConfigBytes));
    const auto step = ckpt::read_state_int(record, "final_checkpoint_step", kMaxIterations,
                                          checkpoint_step(record, Outcome::Completed));
    const auto digits = std::to_string(step);
    const auto model = jobs_detail::field(cfg, "save_only_latest_checkpoint", Type::Bool).b
        ? "run.ply" : "run_step-" + std::string(9 - digits.size(), '0') + digits + ".ply";
    const auto prefix = "parts/" + std::to_string(part) + "/";
    Manifest inputs;
    bool found = false;
    for (const auto& file : files) {
        if (file.path != model && file.path != "scene_transform.json" && file.path.rfind("roi-cameras-", 0) != 0)
            continue;
        found |= file.path == model;
        inputs.push_back(file);
        inputs.back().path = prefix + (file.path == model ? "run.ply" : file.path);
    }
    if (!found) bad("missing final partition model");
    return inputs;
}

Manifest evaluation_outputs(const fs::path& directory, HashLedger& hashes, bool received) {
    const auto path = resolve_path(directory, "metrics.json");
    const auto metrics = jobs_detail::parse_record(read_bytes(path, kInputJsonBytes), kInputJsonBytes);
    const auto views = jobs_detail::count(jobs_detail::field(metrics, "num_eval_images", Type::Number), 1u << 30);
    if (!views) bad("no scored images in merged evaluation");
    for (const auto* key : {"psnr", "ssim", "l1"}) {
        const auto& scores = jobs_detail::field(metrics, key, Type::Array).arr;
        const auto avg = "avg_" + std::string(key);
        if (scores.size() != views || !std::isfinite(jobs_detail::field(metrics, avg.c_str(), Type::Number).num) ||
            std::any_of(scores.begin(), scores.end(), [](const auto& s) {
                return s.type != Type::Number || !std::isfinite(s.num);
            })) bad("invalid merged evaluation scores");
    }
    auto manifest = build_manifest(directory, hashes, [received](const fs::path&, std::string_view name, bool) {
        if (name == "metrics.json") return false;
        if (received) bad("unexpected evaluation output");
        return true;
    });
    if (manifest.size() != 1) bad("missing evaluation metrics");
    manifest.front().role = FileRole::Result;
    return manifest;
}

}  // namespace spirula::cluster
