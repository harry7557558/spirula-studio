#include "cluster/training/Capture.h"

#include "app/cluster/Streaming.h"
#include "app/GeometryOutput.h"
#include "checkpoint/SplatPly.h"
#include "cluster/jobs/JobFiles.h"
#include "cluster/jobs/TaskFields.h"
#include "cluster/store/ManifestPaths.h"
#include "cluster/store/PathSafety.h"
#include "cluster/training/CaptureStages.h"
#include "cluster/training/Models.h"
#include "core/Ascii.h"
#include "core/AtomicFile.h"
#include "core/PortablePath.h"
#include "core/HashLedger.h"
#include "data/ImageColors.h"
#include "data/ImageDiscovery.h"
#include "data/JsonWrite.h"
#include "sfm/core/FeatureFiles.h"
#include "sfm/feature/MatchPartition.h"
#include "sfm/feature/PairSelection.h"
#ifdef SS_TOOL_SFM
#include "sfm/core/Manifest.h"
#include "sfm/core/Model.h"
#endif

#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>
#include <set>

namespace spirula::cluster {
namespace {
namespace fs = std::filesystem;
using namespace jobs_detail;
using Type = JsonValue::Type;
using Names = std::vector<std::string>;
constexpr std::size_t table_limit = 64u << 20;
constexpr std::uint64_t MiB = 1ULL << 20;
constexpr int max_pieces = 64;

int match_shard(const TaskSpec& task) {
    if (task.kind != TaskKind::Match) return -1;
    constexpr std::string_view prefix = "match-";
    std::string_view id = task.attempt.task;
    if (id.substr(0, prefix.size()) != prefix) return -1;
    id.remove_prefix(prefix.size());
    if (id.size() > 1 && id.front() == '0') return -1;
    const char* end = id.data() + id.size();
    unsigned index;
    const auto parsed = std::from_chars(id.data(), end, index);
    return parsed.ec == std::errc{} && parsed.ptr == end && index < max_pieces ? int(index) : -1;
}

double shard_work(std::size_t pairs, unsigned parts, unsigned index) {
    return double(sfm::match_parts::boundary(pairs, parts, index + 1) -
                  sfm::match_parts::boundary(pairs, parts, index));
}

std::size_t preview_pairs(std::size_t photos, std::size_t clips, std::string_view mode) {
    // Clip frame counts are not known until extraction. Use one photo per
    // clip as a baseline; plan-pairs has no measured rate, so preview is estimated.
    const auto n = std::max<std::size_t>(2, photos + clips);
    const auto exhaustive = n * (n - 1) / 2;
    if (mode == "exhaustive") return exhaustive;
    // Approximate reciprocal shortlists, plus the default sequential window.
    const auto k = std::min<std::size_t>(n - 1, sfm::PairSelectionOptions{}.num_neighbors);
    const auto window = mode == "sequential" ? std::min<std::size_t>(n - 1, 10) : 0;
    return std::min(exhaustive, n * k / 2 + n * window - window * (window + 1) / 2);
}

void fields(const JsonValue& obj, std::initializer_list<std::string_view> keys) {
    if (!obj.is_object()) throw std::invalid_argument("expected dataset stage settings");
    std::set<std::string_view> seen;
    for (const auto& [key, value] : obj.obj) {
        if (std::find(keys.begin(), keys.end(), key) == keys.end() || !seen.insert(key).second)
            throw std::invalid_argument("unknown or duplicate dataset setting: " + key);
    }
}

int number(const JsonValue& obj, const char* key, int fallback, int low, int high) {
    const int n = obj.has(key) ? int(count(field(obj, key, Type::Number), high)) : fallback;
    if (n < low) throw std::invalid_argument(std::string("invalid dataset setting: ") + key);
    return n;
}

bool boolean(const JsonValue& obj, const char* key, bool fallback) {
    return obj.has(key) ? field(obj, key, Type::Bool).b : fallback;
}

std::string text(const JsonValue& obj, const char* key, const char* fallback) {
    return obj.has(key) ? field(obj, key, Type::String).str : fallback;
}

std::string encoded(const JsonValue& obj, const char* key, Type type, const char* fallback) {
    if (!obj.has(key)) return fallback;
    JsonWriter w(false);
    json_write(w, field(obj, key, type));
    return w.str();
}

bool photo(std::string_view path) { return path.substr(0, 7) == "images/"; }

bool image_extension(const fs::path& path) {
    const auto ext = ascii_lower(path.extension().u8string());
    return ext == ".jpg" || ext == ".jpeg" || ext == ".png" || ext == ".bmp" || ext == ".tga" ||
           ext == ".ppm" || ext == ".pgm" || ext == ".exr" || ext == ".tif" || ext == ".tiff";
}

void by_name(Manifest& files) {
    std::sort(files.begin(), files.end(), [](const auto& a, const auto& b) { return a.path < b.path; });
}

std::string extraction(const Manifest& images, unsigned piece, unsigned pieces, int limit,
                       const std::string& colors, Manifest& selected, bool mask_features) {
    std::vector<fs::path> names;
    JsonWriter w(false);
    w.object().field("max_features", limit).field_raw("image_colors", colors).key("capture").array();
    for (const auto& f : images) if (photo(f.path)) {
        const auto name = f.path.substr(7);
        const bool take = names.size() % pieces == piece;
        names.emplace_back(fs::u8path(name));
        w.object().field("name", name).field("take", take).end();
        if (take) {
            selected.push_back(f);
            selected.back().role = FileRole::Startup;
            if (mask_features) {
                const auto stem = fs::u8path(name).replace_extension(".png").generic_u8string();
                for (const auto& path : {"masks/" + name + ".png", "masks/" + stem}) {
                    const auto it = std::lower_bound(images.begin(), images.end(), path,
                        [](const auto& entry, const auto& key) { return entry.path < key; });
                    if (it != images.end() && it->path == path) {
                        selected.push_back(*it);
                        selected.back().role = FileRole::Startup;
                    }
                }
            }
        }
    }
    if (names.size() < 2 || names.size() < pieces) throw std::invalid_argument("too few input photos for reconstruction");
    const auto outputs = sfm::featureFileNames(names);
    w.end().key("expected").array();
    for (std::size_t i = piece; i < names.size(); i += pieces)
        w.value("features/" + outputs[i].generic_u8string());
    return w.end().end().str();
}

struct Stages {
    PreparedJob& job;
    const std::string& id;
    const fs::path& work;

    void add(const std::string& name, TaskKind kind, const Names& deps, Manifest files,
             const std::string& options, double work_units) {
        if (options.size() > table_limit) throw std::invalid_argument("dataset settings exceed the task limit");
        const auto config = register_bytes(job.inputs, work / (name + ".json"), options);
        files.push_back({"stage.json", config, 0, FileRole::Startup});
        const auto manifest = register_bytes(job.inputs, work / (name + ".manifest"), encode_manifest(files));
        job.graph.push_back({{{id, name, 1}, kind, manifest, {}, capture_requirements(kind, files),
                              json_parse(R"({"stage_config":"stage.json"})")}, deps,
                             kind == TaskKind::Match ? work_units : std::max(1.0, work_units)});
    }
};

std::string stage_model(const JsonValue& obj, const char* fallback, PreparedJob& job,
                        Manifest& files, HashLedger& hashes) {
    const auto id = text(obj, "model", fallback);
    const auto models = model_files(id);
    append_models(models, files, job.inputs, hashes);
    return model_input_relative(models);
}

const ManifestEntry& entry(const Manifest& files, std::string_view name) {
    const auto found = std::find_if(files.begin(), files.end(), [&](const auto& e) { return e.path == name; });
    if (found == files.end()) throw std::invalid_argument("missing dataset input: " + std::string(name));
    return *found;
}

std::set<std::string> registered_photos(const fs::path& directory) {
#ifdef SS_TOOL_SFM
    const auto dir = resolve_path(directory, "sparse/0");
    for (const auto* file : {"cameras.bin", "images.bin", "points3D.bin"}) (void)resolve_path(dir, file);
    const auto model = sfm::Reconstruction::readBinary(dir.string());
    std::set<std::string> result;
    for (const auto& [id, image] : model.images) {
        portable_path::scan(image.name, true, [](std::string_view) {});
        if (!result.insert("images/" + image.name).second) throw std::invalid_argument("duplicate registered photo");
    }
    if (result.empty()) throw std::invalid_argument("empty camera solution");
    return result;
#else
    throw std::runtime_error("camera reconstruction is unavailable");
#endif
}

}  // namespace

std::string_view rate_capability(const TaskSpec& task) {
    // The mesh probe measures synthetic runs, not work on real input splats.
    if (task.kind == TaskKind::Mesh || (task.kind == TaskKind::Match && match_shard(task) < 0)) return {};
    return task_kind_name(task.kind);
}

Requirements capture_requirements(TaskKind kind, const Manifest& files) {
    const bool split = kind == TaskKind::PartitionSplit;
    const bool cpu = kind == TaskKind::Map || split || kind == TaskKind::PartitionMerge;
    const bool image_model = kind == TaskKind::Mask || kind == TaskKind::Geometry;
    std::uint64_t disk = 256 * MiB;
    for (const auto& f : files) {
        if (split && f.role == FileRole::View) continue;
        const unsigned copies = f.role == FileRole::Model ? 2 : f.path.rfind("clips/", 0) == 0 ? 10 : 3;
        if (f.blob.size > (std::numeric_limits<std::uint64_t>::max() - disk) / copies)
            throw std::overflow_error("dataset stage size overflow");
        disk += f.blob.size * copies;
    }
    return {disk, (image_model || cpu ? 4096 : 2048) * MiB,
            (cpu ? 0 : image_model ? 4096 : 1024) * MiB, cpu ? 2u : 1u, !cpu};
}

JsonValue stage_options(const fs::path& file) {
    return parse_record(read_small(file, table_limit), table_limit);
}

Manifest capture_outputs(const TaskSpec& task, const JsonValue& options, const fs::path& output, HashLedger& hashes) {
    auto files = build_manifest(output, hashes);
    for (auto& file : files) file.role = FileRole::Result;
    if (task.kind == TaskKind::Geometry || task.kind == TaskKind::Mask) check_image_stage(task, options, files);
    else check_sfm_stage(task, options, files);
    if (task.kind == TaskKind::Geometry) {
        for (const auto& f : files) {
            if (fs::u8path(f.path).extension() != ".png") continue;
            const auto done = app::geometry_completion_path(resolve_path(output, f.path));
            const auto record = read_small(done, 4096);
            const auto first = record.find('\n');
            const auto last = record.find('\n', first + 1);
            if (record.substr(0, first) != "spirula-geometry-1" || last == record.npos || last <= first + 1 ||
                record.substr(last + 1) != f.blob.sha256 + "\n")
                throw std::invalid_argument("geometry completion file does not match its map");
        }
    }
    return files;
}

Capture prepare_capture(PreparedJob& job, const JsonValue& options, const std::string& id,
                        const fs::path& root, const fs::path& work, HashLedger& hashes) {
    fields(options, {"pieces", "max_features", "pairs", "camera_model", "focal", "image_colors",
                     "rigs", "sequences", "masks", "geometry", "clips", "skip", "photos", "mask_features"});
    const int pieces = number(options, "pieces", 8, 1, max_pieces);
    const int limit = number(options, "max_features", 4096, 128, 1000000);
    const auto pairs = text(options, "pairs", "auto");
    if (pairs != "auto" && pairs != "exhaustive" && pairs != "sequential")
        throw std::invalid_argument("invalid dataset pairing mode");
    const auto colors = encoded(options, "image_colors", Type::Object, "{}");
    const auto rigs = encoded(options, "rigs", Type::Array, "[]");
    const auto sequences = encoded(options, "sequences", Type::Array, "[]");
    const auto lens = text(options, "camera_model", "opencv");
    const double focal = options.has("focal") ? field(options, "focal", Type::Number).num : 0;
    if (!(focal >= 0 && focal <= 1000000)) throw std::invalid_argument("invalid focal length");
    const auto camera = [&](JsonWriter& w) -> JsonWriter& {
        return w.field("camera_model", lens).field("focal", focal).field_raw("rigs", rigs).field_raw("sequences", sequences);
    };

    const auto* masks = options.find("masks");
    const auto* geometry = options.find("geometry");
    const bool mask_features = boolean(options, "mask_features", false);
    std::set<std::string> metadata;
#ifdef SS_TOOL_SFM
    if (fs::is_regular_file(work / "native.json")) {
        const auto capture = sfm::manifest_read(resolve_path(root, "capture.json").u8string());
        metadata.insert("capture.json");
        for (const auto& source : capture.captures)
            for (const auto* ref : {&source.telemetry, &source.track}) {
                if (ref->empty()) continue;
                if (ref->rfind("sensors/", 0) != 0 || !fs::is_regular_file(resolve_path(root, *ref)))
                    throw std::invalid_argument("missing native sensor input");
                metadata.insert(*ref);
            }
    }
#endif
    Names clips;
    const auto skip = number(options, "skip", 1, 1, 65535);
    if (options.has("clips")) {
        for (const auto& value : field(options, "clips", Type::Array).arr) {
            if (value.is_object()) fields(value, {"path", "skip", "keep"});
            const auto& name = value.is_object() ? field(value, "path", Type::String).str : value.as_string();
            if (name.empty() || std::find(clips.begin(), clips.end(), name) != clips.end())
                throw std::invalid_argument("invalid or repeated video");
            if (!fs::is_regular_file(detail::plain_status(resolve_path(root, name))))
                throw std::invalid_argument("video is not a capture file");
            clips.push_back(name);
        }
        if (clips.empty() || !masks) throw std::invalid_argument("video capture needs clips and a mask prompt");
    }
    const bool photos = boolean(options, "photos", clips.empty());
    Capture result;
    const bool nested = photos && fs::is_directory(detail::named_status(root / "images"));
    auto files = build_manifest(root, hashes, [&](const fs::path& path, std::string_view relative, bool directory) {
        if (std::find(clips.begin(), clips.end(), relative) != clips.end()) return false;
        const auto outside_clips = [&] {
            if (!directory) return true;
            return std::none_of(clips.begin(), clips.end(), [&](const auto& name) {
                return name.size() > relative.size() && name[relative.size()] == '/' &&
                       name.compare(0, relative.size(), relative) == 0;
            });
        };
        if (!photos) return outside_clips();
        if (!metadata.empty() && (relative == "capture.json" || relative == "sensors" ||
                                 relative.substr(0, 8) == "sensors/"))
            return !directory && !metadata.count(std::string(relative));
        if (image_discovery::is_hidden(path) || (directory && image_discovery::downscale_folder(path))) return true;
        const auto top = relative.substr(0, relative.find('/'));
        if (nested) {
            if (top != "images" && (masks || top != "masks") && top != "roi") return outside_clips();
            if (top == "roi") return false;
            if (top == "images" && image_discovery::ignored_name(path.filename())) return true;
        } else if (image_discovery::ignored_name(path.filename()) || top == "depths" || top == "normals") return true;
        return !directory && !image_extension(path);
    });
    std::map<std::string, ManifestEntry> videos;
    Manifest sensors;
    for (auto& f : files) {
        job.inputs.emplace(f.blob.sha256, resolve_path(root, f.path));
        if (metadata.count(f.path)) sensors.push_back(std::move(f));
        else if (std::find(clips.begin(), clips.end(), f.path) != clips.end()) videos.emplace(f.path, std::move(f));
        else result.files.push_back(std::move(f));
    }
    if (sensors.size() != metadata.size()) throw std::invalid_argument("incomplete capture metadata");
    result.probes = probe_training_files(root, result.files);
    Manifest images;
    for (auto& f : result.files) {
        if (!nested) f.path = "images/" + f.path;
        if (!photo(f.path)) continue;
        if (f.role != FileRole::View) throw std::invalid_argument("unreadable capture image: " + f.path);
        images.push_back(f);
        images.back().role = FileRole::Startup;
    }
    if (images.size() < 2 && clips.empty()) throw std::invalid_argument("at least two photos are required");
    if (fs::exists(work / "align-workspace")) {
        std::uint64_t bytes = 256 * MiB;
        for (const auto& image : images) {
            const auto& probe = result.probes.at(image.blob.sha256);
            const std::uint64_t pixels = std::uint64_t(probe.width) * probe.height;
            if (pixels > (std::numeric_limits<std::uint64_t>::max() - bytes) / 16)
                throw DiskCapacityError("scan map size overflow");
            bytes += pixels * 16;
        }
        atomic_text(work / "align-bytes", std::to_string(bytes));
    }
    const auto media_size = result.files.size();
    result.files.insert(result.files.end(), sensors.begin(), sensors.end());
    atomic_text(work / "capture.inputs", encode_manifest(result.files));
    result.files.resize(media_size);
    const int groups = std::min<int>(pieces, int(images.size() + clips.size()));
    Stages graph{job, id, work};
    Names clip_tasks, extracts, matches;
    Manifest weights;
    std::string model, prompt;
    if (masks) {
        fields(*masks, {"model", "text"});
        prompt = field(*masks, "text", Type::String).str;
        if (prompt.empty()) throw std::invalid_argument("missing mask prompt");
        model = stage_model(*masks, "sam3-q4_0", job, weights, hashes);
        for (std::size_t i = 0; i < clips.size(); ++i) {
            auto video = videos.at(clips[i]);
            video.path = "clips/" + fs::u8path(video.path).filename().u8string();
            JsonWriter w(false);
            const auto& clip = options.find("clips")->arr[i];
            const int interval = clip.is_object() ? number(clip, "skip", skip, 1, 65535) : skip;
            w.object().field("mode", "clip").field("clip", video.path).field("index", int(i)).field("skip", interval);
            if (clip.is_object() && clip.has("keep")) w.field("keep", number(clip, "keep", 0, 0, interval));
            w.field("model", model).field("text", prompt).end();
            auto inputs = weights;
            inputs.push_back(std::move(video));
            clip_tasks.push_back("clip-" + std::to_string(i));
            graph.add(clip_tasks.back(), TaskKind::Mask, {}, std::move(inputs), w.str(), 1);
        }
    }
    Names mask_tasks;
    const auto add_masks = [&](const Names& deps) {
        if (!masks) return;
        const int count = std::min<int>(pieces, int(images.size()));
        for (int i = 0; i < count; ++i) {
            auto inputs = weights;
            JsonWriter w(false);
            w.object().field("mode", "photos").field("model", model).field("text", prompt)
                .field_raw("image_colors", colors).key("photos").array();
            for (std::size_t j = i; j < images.size(); j += count) {
                inputs.push_back(images[j]);
                w.value(images[j].path.substr(7));
            }
            mask_tasks.push_back("mask-" + std::to_string(i));
            graph.add(mask_tasks.back(), TaskKind::Mask, deps, std::move(inputs),
                      w.end().end().str(), double(images.size()) / count);
        }
    };
    if (mask_features) add_masks({});
    Names before_features = clip_tasks;
    before_features.insert(before_features.end(), mask_tasks.begin(), mask_tasks.end());
    for (int i = 0; i < groups; ++i) {
        Manifest inputs;
        std::string stage;
        if (before_features.empty()) {
            stage = extraction(result.files, i, groups, limit, colors, inputs, mask_features);
        } else {
            inputs = images;
            if (mask_features)
                for (const auto& f : result.files) if (f.path.rfind("masks/", 0) == 0) inputs.push_back(f);
            stage = JsonWriter(false).object().field("piece", i).field("pieces", groups).field("max_features", limit)
                .field("mask_features", mask_features).field_raw("image_colors", colors).end().str();
        }
        extracts.push_back("extract-" + std::to_string(i));
        graph.add(extracts.back(), TaskKind::Extract, before_features, std::move(inputs), stage, double(images.size()) / groups);
    }
    const auto match = [&](const std::string& name, const Names& deps, const char* mode, int index, double units) {
        JsonWriter w(false);
        camera(w.object()).field("mode", mode).field("pairs", pairs).field("parts", pieces).field("index", index).end();
        graph.add(name, TaskKind::Match, deps, sensors, w.str(), units);
    };
    match("plan-pairs", extracts, "plan", 0, 1);
    Names shared = extracts;
    shared.emplace_back("plan-pairs");
    const auto pair_count = preview_pairs(images.size(), clips.size(), pairs);
    for (int i = 0; i < pieces; ++i) {
        matches.push_back("match-" + std::to_string(i));
        match(matches.back(), shared, "shard", i, shard_work(pair_count, pieces, i));
    }
    shared.insert(shared.end(), matches.begin(), matches.end());
    match("join-pairs", shared, "join", 0, 1);
    Names map_inputs = extracts;
    map_inputs.emplace_back("join-pairs");
    map_inputs.insert(map_inputs.end(), clip_tasks.begin(), clip_tasks.end());
    JsonWriter map(false);
    sensors.insert(sensors.end(), images.begin(), images.end());
    graph.add("map", TaskKind::Map, map_inputs, std::move(sensors), camera(map.object()).end().str(), images.size());
    if (!mask_features) add_masks({"map"});
    result.dependencies = clip_tasks;
    result.dependencies.push_back("map");
    result.dependencies.insert(result.dependencies.end(), mask_tasks.begin(), mask_tasks.end());
    if (geometry) {
        fields(*geometry, {"model", "depth", "normal", "max_size", "num_tokens"});
        const bool depth = boolean(*geometry, "depth", true), normal = boolean(*geometry, "normal", true);
        if (!depth && !normal) throw std::invalid_argument("select depth or normals");
        const int size = number(*geometry, "max_size", 640, 0, 65535);
        const int tokens = number(*geometry, "num_tokens", 256, 1, 65535);
        const auto geometry_model = stage_model(*geometry, "moge2-vitb", job, images, hashes);
        Names deps = clip_tasks;
        deps.push_back("map");
        for (int i = 0; i < groups; ++i) {
            JsonWriter w(false);
            w.object().field("model", geometry_model).field_raw("image_colors", colors)
                .field("depth", depth).field("normal", normal).field("max_size", size).field("num_tokens", tokens)
                .field("piece", i).field("pieces", groups).end();
            result.dependencies.push_back("geometry-" + std::to_string(i));
            graph.add(result.dependencies.back(), TaskKind::Geometry, deps, images, w.str(),
                      double(images.size()) / groups);
        }
    }
    return result;
}

void publish_dataset(const PreparedJob& job, const fs::path& work, const std::vector<TaskResult>& results,
                     const JobScheduler& scheduler, Store& cache) {
    auto files = decode_manifest(read_small(work / "capture.inputs", table_limit));
    for (const auto& r : results) {
        const auto bytes = read_small(scheduler.result_blob(*r.manifest), table_limit);
        for (auto& e : decode_manifest(bytes)) {
            if (e.path.rfind("parts/", 0) == 0 || e.path == "pairs.plan") continue;
            files.push_back(std::move(e));
        }
    }
    by_name(files);
    const auto manifest = encode_manifest(files);
    const auto dir = resolve_path(job.output, results.front().attempt.job);
    const auto final = resolve_path(dir, "dataset");
    constexpr auto marker = ".spirula-capture";
    if (fs::exists(final)) {
        if (read_small(resolve_path(final, marker), table_limit) != manifest)
            throw std::runtime_error("another dataset already occupies the result folder");
        return;
    }
    std::uint64_t bytes = manifest.size();
    for (const auto& e : files) {
        if (e.blob.size > (std::numeric_limits<std::uint64_t>::max() - bytes))
            throw DiskCapacityError("dataset size overflow");
        bytes += e.blob.size;
    }
    const bool align = fs::is_regular_file(work / "align-workspace");
    if (align) {
        const auto extra = std::stoull(read_small(work / "align-bytes", 32));
        if (bytes > std::numeric_limits<std::uint64_t>::max() - extra) throw DiskCapacityError("dataset size overflow");
        bytes += extra;
    }
    const auto reservation = cache.reserve_output(dir, bytes);
    const auto staging = reserve_file_directory(dir / ".preparing");
    try {
        for (const auto& e : files) {
            const auto source = e.role == FileRole::Result ? scheduler.result_blob(e.blob) : job.inputs.at(e.blob.sha256);
            const auto path = resolve_path(staging, e.path);
            copy_verified(source, e.blob, path);
            restore_time(path, e.mtime_ns);
            cache.written(reservation, e.blob.size);
        }
        if (align) {
            const auto workspace = fs::u8path(read_small(work / "align-workspace", 64 * 1024));
            native_capture_child("--align-native", workspace, staging);
            HashLedger hashes(work / "aligned-hashes");
            const auto aligned = build_manifest(staging, hashes, [](const fs::path&, std::string_view path, bool directory) {
                if (directory)
                    return path != "sparse" && path != "sparse/0" && path != "depths" && path != "normals" &&
                           path.substr(0, 7) != "depths/" && path.substr(0, 8) != "normals/";
                return path != "sparse/0/cameras.bin" && path != "sparse/0/images.bin" && path != "sparse/0/points3D.bin" &&
                       path.substr(0, 7) != "depths/" && path.substr(0, 8) != "normals/";
            });
            (void)registered_photos(staging);
            atomic_text(work / "aligned.inputs", encode_manifest(aligned));
        }
        atomic_text(staging / marker, manifest);
        fs::rename(staging, final);
    } catch (...) {
        std::error_code ignored;
        fs::remove_all(staging, ignored);
        throw;
    }
}

Product read_product(TaskKind kind, const fs::path& directory, Manifest files) {
    Product result{kind, std::move(files)};
    for (auto& e : result.files) e.role = FileRole::Startup;
    if (kind == TaskKind::Map) result.registered = registered_photos(directory);
#ifdef SS_TOOL_SFM
    if (kind == TaskKind::Match && std::any_of(result.files.begin(), result.files.end(),
            [](const auto& e) { return e.path == "pairs.plan"; })) {
        try {
            const auto [parts, pairs] = sfm::match_parts::Input::planSize(resolve_path(directory, "pairs.plan"));
            result.match_parts = parts;
            result.match_pairs = pairs;
        } catch (const sfm::match_parts::Invalid&) {
            throw std::invalid_argument("invalid SfM pair plan");
        }
    }
#endif
    if (kind == TaskKind::PartitionMerge) {
        result.merged_splats = splat_ply_shape(resolve_path(directory, "merged.ply").string()).num;
        if (result.merged_splats <= 0) throw std::invalid_argument("empty merged model");
    }
    if (kind == TaskKind::Mask || kind == TaskKind::Geometry ||
        (kind == TaskKind::Map && std::any_of(result.files.begin(), result.files.end(), [](const auto& e) {
            return e.path.rfind("depths/", 0) == 0 || e.path.rfind("normals/", 0) == 0;
        })))
        result.probes = probe_training_files(directory, result.files);
    return result;
}

std::optional<TaskSpec> bind_capture(TaskSpec task, const BlobFiles& sources, const fs::path& work,
                                     const std::vector<std::shared_ptr<const Product>>& products,
                                     double* match_work) {
    const auto dir = work / ("ready-" + task.attempt.task);
    fs::create_directories(dir);
    auto files = decode_manifest(read_small(sources.at(task.manifest.sha256), table_limit));
    ProbeTable facts;
    const bool training = task.kind == TaskKind::Train || task.kind == TaskKind::Evaluate;
    const bool streamed = training || task.kind == TaskKind::PartitionSplit;
    if (streamed) facts = decode_probes(read_small(sources.at(task.probes->sha256), table_limit));
    std::int64_t merged_splats = 0;
    const std::set<std::string>* registered = nullptr;
    const Product* plan = nullptr;
    const int shard = match_work ? match_shard(task) : -1;
    for (const auto& product : products) {
        if (shard >= 0 && product->match_parts) plan = product.get();
        if (product->kind == TaskKind::PartitionMerge) merged_splats = product->merged_splats;
        if (product->kind == TaskKind::Map) {
            if (task.kind == TaskKind::Mask) continue;
            registered = &product->registered;
        }
        for (const auto& e : product->files) {
            if (product->kind == TaskKind::Map && e.path.rfind("sparse/0/", 0) != 0 &&
                !(streamed && (e.path.rfind("depths/", 0) == 0 || e.path.rfind("normals/", 0) == 0))) continue;
            if (!streamed && task.kind != TaskKind::Extract && product->kind == TaskKind::Mask && !photo(e.path)) continue;
            files.push_back(e);
            if (training && (product->kind == TaskKind::PartitionSplit || product->kind == TaskKind::PartitionMerge))
                files.back().path = ".spirula-cluster/" + e.path;
            if (!streamed) files.back().role = FileRole::Startup;
        }
        if (streamed) facts.insert(product->probes.begin(), product->probes.end());
    }
    by_name(files);
    if (registered) {
        std::size_t count = 0;
        for (const auto& file : files) if (registered->count(file.path)) ++count;
        if (count != registered->size()) throw std::invalid_argument("camera references an unknown photo");
    }
    BlobFiles created;
    double pairs = 0;
    if (streamed) task.probes = register_bytes(created, dir / "probes", encode_probes(facts));
    if (training) {
        const auto& config = entry(files, field(task.settings, "train_config", Type::String).str);
        task.needs = prepared_training_requirements(files, facts, sources.at(config.blob.sha256), merged_splats);
    } else if (task.kind == TaskKind::PartitionSplit || task.kind == TaskKind::PartitionMerge) {
        task.needs = capture_requirements(task.kind, files);
    } else {
        const auto options = stage_options(sources.at(entry(files, "stage.json").blob.sha256));
        if (shard >= 0) {
            const auto parts = count(field(options, "parts", Type::Number), max_pieces);
            if (!plan || plan->match_parts != parts || unsigned(shard) >= parts ||
                count(field(options, "index", Type::Number), max_pieces - 1) != unsigned(shard))
                throw std::invalid_argument("incorrect SfM pair plan partition");
            pairs = shard_work(plan->match_pairs, parts, shard);
        }
        std::string config;
        if (task.kind == TaskKind::Geometry || task.kind == TaskKind::Extract) {
            const auto piece = count(field(options, "piece", Type::Number), 63);
            const auto pieces = count(field(options, "pieces", Type::Number), 64);
            if (!pieces || piece >= pieces) throw std::invalid_argument("invalid capture piece");
            const auto colors = encoded(options, "image_colors", Type::Object, "{}");
            Manifest selected;
            if (task.kind == TaskKind::Extract) {
                config = extraction(files, piece, pieces, number(options, "max_features", 4096, 128, 1000000),
                                    colors, selected, boolean(options, "mask_features", false));
            } else {
                if (!registered || registered->empty()) throw std::invalid_argument("geometry needs registered photos");
                if (piece >= registered->size()) return std::nullopt;
                JsonWriter writer(false);
                writer.object();
                for (const auto& [name, value] : options.obj) {
                    if (name == "piece" || name == "pieces") continue;
                    json_write(writer.key(name.c_str()), value);
                }
                writer.key("photos").array();
                std::size_t i = 0;
                for (auto& e : files) {
                    if (photo(e.path)) {
                        if (!registered->count(e.path) || i++ % pieces != piece) continue;
                        writer.value(e.path.substr(7));
                    } else if (e.path == "stage.json") continue;
                    selected.push_back(std::move(e));
                }
                config = writer.end().end().str();
            }
            files = std::move(selected);
        } else {
            const auto& original = entry(files, "stage.json");
            config = read_small(sources.at(original.blob.sha256), table_limit);
            files.erase(std::remove_if(files.begin(), files.end(),
                [](const auto& e) { return e.path == "stage.json"; }), files.end());
        }
        files.push_back({"stage.json", register_bytes(created, dir / "stage.json", config), 0, FileRole::Startup});
        task.needs = capture_requirements(task.kind, files);
    }
    task.manifest = register_bytes(created, dir / "manifest", encode_manifest(files));
    if (shard >= 0) *match_work = pairs;
    return task;
}

}  // namespace spirula::cluster
