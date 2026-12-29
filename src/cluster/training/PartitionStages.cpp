#include "cluster/training/PartitionStages.h"

#include "checkpoint/SplatPly.h"
#include "cluster/jobs/JobFiles.h"
#include "cluster/jobs/TaskFields.h"
#include "cluster/store/PathSafety.h"
#include "core/PortablePath.h"
#include "data/JsonWrite.h"
#include "data/SceneTransform.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <fstream>
#include <limits>
#include <set>

namespace spirula::cluster {
namespace {
namespace fs = std::filesystem;
using Type = JsonValue::Type;
using jobs_detail::check_fields;
using jobs_detail::count;
using jobs_detail::field;
constexpr std::size_t kJsonBytes = 64u << 20;
constexpr auto kPartitionJson = "partition.json";
constexpr auto kPartitionBin = "partition.bin";
constexpr auto kMergedPly = "merged.ply";
constexpr std::string_view kCameraPrefix = "roi-cameras-";

[[noreturn]] void invalid(const char* message) {
    throw std::invalid_argument(std::string("cluster partition: ") + message);
}

unsigned part_count(const TaskSpec& task) {
    if (task.kind != TaskKind::PartitionSplit && task.kind != TaskKind::PartitionMerge)
        invalid("invalid task kind");
    const auto parts = count(field(task.settings, "parts", Type::Number), 254);
    if (parts < 2) invalid("invalid part count");
    return parts;
}

fs::path regular(const fs::path& root, std::string_view name) {
    const auto path = resolve_path(root, name);
    if (!fs::is_regular_file(detail::plain_status(path))) invalid("missing regular partition file");
    return path;
}

void choice(const JsonValue& value, const char* key, std::initializer_list<std::string_view> allowed) {
    const auto& text = field(value, key, Type::String).str;
    if (std::find(allowed.begin(), allowed.end(), text) == allowed.end()) invalid("invalid partition option");
}

unsigned json_count(const JsonValue& object, const char* key) {
    return count(field(object, key, Type::Number), std::numeric_limits<std::int32_t>::max());
}

double finite_number(const JsonValue& object, const char* key) {
    const auto number = field(object, key, Type::Number).num;
    if (!std::isfinite(number)) invalid("nonfinite partition metadata");
    return number;
}

// Check the native table envelope before the native loader can use its sizes.
void check_table(const fs::path& path, unsigned frames, unsigned points, const JsonValue& parts) {
    std::ifstream in(path, std::ios::binary);
    auto remaining = fs::file_size(path);
    const auto take = [&](char* data, std::size_t size) {
        if (size > remaining || !in.read(data, static_cast<std::streamsize>(size))) invalid("truncated partition table");
        remaining -= size;
    };
    const auto magic = [&](std::string_view expected) {
        char bytes[4];
        take(bytes, sizeof bytes);
        if (std::string_view(bytes, sizeof bytes) != expected) invalid("invalid partition table signature");
    };
    const auto number = [&](unsigned size) {
        unsigned char bytes[8];
        take(reinterpret_cast<char*>(bytes), size);
        std::uint64_t value = 0;
        for (unsigned i = 0; i < size; ++i) value |= std::uint64_t(bytes[i]) << (i * 8);
        return value;
    };
    const auto skip = [&](std::uint64_t rows, unsigned stride) {
        if (rows > remaining / stride || rows > std::uint64_t(std::numeric_limits<std::streamoff>::max()) / stride)
            invalid("invalid partition table extent");
        const auto bytes = rows * stride;
        if (!in.seekg(static_cast<std::streamoff>(bytes), std::ios::cur)) invalid("truncated partition table");
        remaining -= bytes;
    };
    magic("SSPT");
    if (number(4) != 2) invalid("invalid partition table version");
    magic("SSLF");
    const auto version = number(4);
    if (version != 1 && version != 2) invalid("invalid label field version");
    const auto seeds = number(8), nodes = number(8);
    skip(seeds, 16);
    skip(nodes, 32);
    if (number(8) != frames) invalid("partition camera count mismatch");
    skip(frames, 12);
    if (number(8) != points) invalid("partition point count mismatch");
    skip(points, 1);
    if (number(4) != parts.arr.size()) invalid("partition table part count mismatch");
    for (const auto& part : parts.arr) {
        const auto n = number(8);
        if (n != json_count(part, "points") || n > points) invalid("partition part point count mismatch");
        skip(n, 4);
    }
    if (remaining) invalid("unexpected partition table data");
}

void check_partition(const fs::path& root, unsigned expected, bool received) {
    const auto path = regular(root, kPartitionJson);
    auto json = jobs_detail::parse_record(jobs_detail::read_small(path, kJsonBytes), kJsonBytes);
    const auto dataset = std::find_if(json.obj.begin(), json.obj.end(), [](const auto& entry) {
        return entry.first == "dataset";
    });
    const bool has_dataset = dataset != json.obj.end();
    if (has_dataset) {
        if (dataset->second.type != Type::String || (received && !dataset->second.str.empty()))
            invalid("partition contains a local dataset reference");
        json.obj.erase(dataset);
    }
    check_fields(json, {"format", "version", "source", "options", "num_parts", "num_frames", "num_points",
                        "cut_fraction", "binary", "frame_names", "frame_parts", "parts"});
    if (field(json, "format", Type::String).str != "spirula-scene-partition" || json_count(json, "version") != 1 ||
        field(json, "binary", Type::String).str != kPartitionBin || json_count(json, "num_parts") != expected)
        invalid("unexpected partition format, companion or part count");
    (void)finite_number(json, "cut_fraction");
    const auto& options = field(json, "options", Type::Object);
    check_fields(options, {"method", "parts", "max_images", "ring_fraction", "ring_min_points", "outside_seed_fraction",
                           "max_seeds", "source", "max_projected_points", "projection_depth_slack", "proximity_neighbours",
                           "roi_region"});
    if (json_count(options, "parts") != expected || field(options, "roi_region", Type::String).str != "off")
        invalid("unexpected partition options");
    choice(options, "method", {"graph", "viewgraph", "voronoi"});
    for (const auto* object : {static_cast<const JsonValue*>(&json), &options})
        choice(*object, "source", {"auto", "tracks", "projection", "proximity"});
    for (const auto* key : {"max_images", "ring_min_points", "max_seeds", "max_projected_points", "proximity_neighbours"})
        (void)json_count(options, key);
    for (const auto* key : {"ring_fraction", "outside_seed_fraction", "projection_depth_slack"})
        (void)finite_number(options, key);
    const auto frames = json_count(json, "num_frames");
    const auto& names = field(json, "frame_names", Type::Array).arr;
    const auto& labels = field(json, "frame_parts", Type::Array).arr;
    const auto& parts = field(json, "parts", Type::Array);
    if (!frames || names.size() != frames || labels.size() != frames || parts.arr.size() != expected)
        invalid("inconsistent partition metadata");
    std::set<std::string_view> frame_names;
    for (const auto& name : names) {
        if (name.type != Type::String || !frame_names.insert(name.str).second)
            invalid("invalid or ambiguous partition camera name");
        portable_path::scan(name.str, false, [](std::string_view) {});
    }
    for (const auto& label : labels) {
        if (label.type != Type::Number) invalid("invalid camera part label");
        if (label.num != -1) (void)count(label, expected - 1);
    }
    for (const auto& part : parts.arr) {
        check_fields(part, {"core", "points", "ring"});
        if (json_count(part, "core") > frames) invalid("invalid core size");
        for (const auto& camera : field(part, "ring", Type::Array).arr) {
            if (camera.type != Type::Number) invalid("invalid ring camera");
            (void)count(camera, frames - 1);
        }
    }
    check_table(regular(root, kPartitionBin), frames, json_count(json, "num_points"), parts);
    if (has_dataset && !received) {
        JsonWriter writer(false);
        json_write(writer, json);
        jobs_detail::atomic_text(path, writer.str());
    }
}

std::string check_ply(const fs::path& path) {
    auto shape = splat_ply_shape(path.string());
    if (shape.num <= 0) invalid("empty splat PLY");
    if (!shape.region_camera_hash.empty()) validate_blob({shape.region_camera_hash, 0});
    return std::move(shape.region_camera_hash);
}

void check_transform(const fs::path& path) {
    constexpr std::size_t limit = 1u << 20;
    SceneTransform transform;
    const auto finite = [](double value) { return std::isfinite(value); };
    if (fs::file_size(path) > limit || !read_scene_transform_json(path.string(), transform) ||
        !finite(transform.scale) ||
        !std::all_of(transform.R, transform.R + 9, finite) ||
        !std::all_of(transform.t, transform.t + 3, finite))
        invalid("invalid scene transform");
}

std::vector<std::string> merge_args(const fs::path& exe, const fs::path& root, const fs::path& output,
    const ManifestPaths& files, unsigned parts) {
    if (!files.file(kPartitionJson) || !files.file(kPartitionBin)) invalid("missing merge partition files");
    for (const auto& entry : files.files()) {
        if (entry.role != FileRole::Startup) invalid("merge inputs must be startup files");
        const std::string_view path = entry.path;
        if (path == kPartitionJson || path == kPartitionBin) continue;
        const auto slash = path.find('/', 6);
        if (path.substr(0, 6) != "parts/" || slash == path.npos) invalid("unexpected merge input");
        const auto index = path.substr(6, slash - 6);
        unsigned k = 0;
        const auto end = index.data() + index.size();
        const auto number = std::from_chars(index.data(), end, k);
        if (number.ec != std::errc{} || number.ptr != end || k >= parts || (index.size() > 1 && index.front() == '0'))
            invalid("invalid merge part directory");
        const auto name = path.substr(slash + 1);
        if (name == "run.ply" || name == "scene_transform.json") continue;
        if (name.size() != kCameraPrefix.size() + 64 + 4 || name.substr(0, kCameraPrefix.size()) != kCameraPrefix ||
            name.substr(name.size() - 4) != ".bin" || name.substr(kCameraPrefix.size(), 64) != entry.blob.sha256)
            invalid("unexpected merge part file or camera digest");
    }
    for (const auto& entry : fs::recursive_directory_iterator(root)) {
        const auto path = entry.path().lexically_relative(root).generic_u8string();
        const auto status = detail::named_status(entry.path());
        if (fs::is_directory(status) ? !files.is_directory(path) : !files.file(path)) invalid("unlisted staged merge input");
    }
    check_partition(root, parts, true);

    // The runner uses output as CWD. Keep one short path per part on the Windows command line.
    const auto child_input = [&](std::string_view name) {
        return resolve_path(root, name).lexically_relative(output).generic_u8string();
    };
    std::vector<std::string> args{exe.u8string(), "partition", "merge", child_input(kPartitionJson),
                                 "--runs", "./partition-runs", "-o", "./merged.ply"};
    args.reserve(args.size() + 3 * parts);
    for (unsigned k = 0; k < parts; ++k) {
        const auto index = std::to_string(k);
        const auto part = "parts/" + index;
        const auto ply = part + "/run.ply", transform = part + "/scene_transform.json";
        if (!files.file(ply) || !files.file(transform)) invalid("missing merge part file");
        const auto tag = check_ply(regular(root, ply));
        check_transform(regular(root, transform));
        if (!tag.empty()) {
            const auto name = part + "/" + std::string(kCameraPrefix) + tag + ".bin";
            if (!files.file(name)) invalid("missing partition camera companion");
            (void)regular(root, name);
        }
        args.push_back("--part");
        args.push_back(index);
        args.push_back(child_input(part));
    }
    return args;
}

}  // namespace

std::vector<std::string> partition_args(const fs::path& exe, const TaskSpec& task, const ChildPaths& child,
    const ManifestPaths& files) {
    const auto parts = part_count(task);
    const auto inputs = detail::unlinked_root(child.inputs);
    const auto outputs = detail::unlinked_root(child.outputs);
    if (inputs.parent_path() != outputs.parent_path() || fs::equivalent(inputs, outputs) || !fs::is_empty(outputs))
        invalid("invalid attempt directories");
    if (task.kind == TaskKind::PartitionMerge) return merge_args(exe, inputs, outputs, files, parts);
    const auto& config = field(task.settings, "train_config", Type::String).str;
    const auto* config_entry = files.file(config);
    if (!config_entry || config_entry->role != FileRole::Startup) invalid("missing split training config");
    bool startup = false;
    for (const auto& entry : files.files()) {
        if (entry.role == FileRole::View) continue;
        if (entry.role != FileRole::Startup) invalid("invalid split input role");
        startup |= entry.path != config;
    }
    if (!startup) invalid("missing split dataset metadata");
    return {exe.u8string(), "partition", "split", inputs.u8string(), "--parts", std::to_string(parts),
            "--roi-region", "off", "--cluster-input", config, "-o", resolve_path(outputs, kPartitionJson).u8string()};
}

Manifest partition_outputs(const TaskSpec& task, const fs::path& output, HashLedger& hashes, bool received) {
    const auto parts = part_count(task);
    const auto root = detail::unlinked_root(output);
    const bool split = task.kind == TaskKind::PartitionSplit;
    for (const auto& entry : fs::directory_iterator(root)) {
        const auto name = entry.path().filename().u8string();
        if (split ? (name != kPartitionJson && name != kPartitionBin) : name != kMergedPly)
            invalid("unexpected partition result file");
    }
    if (split) check_partition(root, parts, received);
    else if (!check_ply(regular(root, kMergedPly)).empty()) invalid("merged model contains a camera companion reference");
    auto manifest = build_manifest(root, hashes);
    for (auto& entry : manifest) entry.role = FileRole::Result;
    return manifest;
}

}  // namespace spirula::cluster
