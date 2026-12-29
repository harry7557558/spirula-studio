#include "cluster/training/CaptureStages.h"

#include "app/GeometryOutput.h"
#include "cluster/jobs/JobFiles.h"
#include "cluster/jobs/TaskFields.h"
#include "cluster/training/Models.h"
#include "core/ColorSpace.h"
#include "core/Sha256.h"
#include "data/ImageColors.h"
#include "data/SelectedImages.h"

#include <algorithm>
#include <limits>
#include <optional>
#include <set>

namespace spirula::cluster {
namespace {
namespace fs = std::filesystem;
using namespace jobs_detail;
using Type = JsonValue::Type;

void canonical_name(std::string_view name) {
    portable_path::scan(name, true, [](std::string_view) {});
}

bool digits(std::string_view s) {
    return !s.empty() && std::all_of(s.begin(), s.end(), [](char c) { return c >= '0' && c <= '9'; });
}

std::string extension(std::string_view name) {
    return ascii_lower(fs::u8path(name).extension().u8string());
}

unsigned integer(const JsonValue& options, const char* key, unsigned minimum = 1) {
    const auto n = count(field(options, key, Type::Number), std::numeric_limits<int>::max());
    if (n < minimum) throw std::invalid_argument("invalid image stage number");
    return n;
}

// Use the native color vocabulary and JSON shape, but don't silently ignore
// unknown keys or allow normalized aliases to override another folder.
void validate_colors(const JsonValue& colors) {
    std::set<std::string_view> folders;
    for (const auto& [folder, color] : colors.obj) {
        if (folder != ".") canonical_name(folder);
        if (!folders.insert(folder).second || !color.is_object())
            throw std::invalid_argument("invalid image color folder");
        bool gamut_seen = false, linear_seen = false;
        for (const auto& [key, value] : color.obj) {
            if (key == "gamut" && !gamut_seen && value.type == Type::String) {
                const auto& gamut = value.str;
                if (!gamut.empty() && gamut != "none" &&
                    std::find(std::begin(colorspace::kGamuts), std::end(colorspace::kGamuts), gamut) ==
                        std::end(colorspace::kGamuts))
                    throw std::invalid_argument("unknown image gamut");
                gamut_seen = true;
            } else if (key == "linear" && !linear_seen && value.type == Type::Bool) {
                linear_seen = true;
            } else {
                throw std::invalid_argument("invalid image color field");
            }
        }
    }
}

struct ImageStage {
    explicit ImageStage(TaskKind kind, const JsonValue& options) {
        if (kind == TaskKind::Geometry) {
            check_fields(options, {"model", "image_colors", "photos", "depth", "normal", "max_size", "num_tokens"});
            depth = field(options, "depth", Type::Bool).b;
            normal = field(options, "normal", Type::Bool).b;
            if (!depth && !normal) throw std::invalid_argument("geometry requests no maps");
            max_size = integer(options, "max_size", 0);
            num_tokens = integer(options, "num_tokens");
        } else if (kind == TaskKind::Mask) {
            const auto& mode = field(options, "mode", Type::String).str;
            if (mode == "clip") {
                const bool has_keep = options.find("keep") != nullptr;
                if (has_keep)
                    check_fields(options, {"mode", "clip", "index", "skip", "keep", "model", "text"});
                else
                    check_fields(options, {"mode", "clip", "index", "skip", "model", "text"});
                clip = field(options, "clip", Type::String).str;
                canonical_name(clip);
                constexpr std::string_view containers[] = {
                    ".mp4", ".mov", ".mkv", ".webm", ".m4v", ".insv", ".osv", ".avi",
                    ".mts", ".m2ts", ".360", ".ts", ".wmv", ".lrv", ".prx", ".xtv", ".lrf", ".xrf",
                };
                const auto ext = extension(clip);
                if (clip.substr(0, 6) != "clips/" ||
                    std::find(std::begin(containers), std::end(containers), ext) == std::end(containers))
                    throw std::invalid_argument("invalid clip path");
                clip_folder = "clip" + std::to_string(integer(options, "index", 0));
                skip = integer(options, "skip");
                if (has_keep) keep = count(field(options, "keep", Type::Number), skip);
            } else if (mode == "photos") {
                check_fields(options, {"mode", "model", "text", "image_colors", "photos"});
            } else {
                throw std::invalid_argument("unknown mask mode");
            }
            text = field(options, "text", Type::String).str;
            if (text.size() > 4096 || text.find_first_not_of(" ;") == std::string_view::npos || !valid_utf8(text) ||
                std::any_of(text.begin(), text.end(), [](unsigned char c) { return c < 32 || c == 127; }))
                throw std::invalid_argument("invalid mask text");
        } else {
            throw std::invalid_argument("invalid image stage kind");
        }
        model = field(options, "model", Type::String).str;
        canonical_name(model);
        if (model.substr(0, 7) != "models/") throw std::invalid_argument("invalid image model path");
        if (!clip.empty()) return;

        colors = &field(options, "image_colors", Type::Object);
        validate_colors(*colors);
        photos = &field(options, "photos", Type::Array);
        if (photos->arr.empty()) throw std::invalid_argument("image stage has no photos");
        ImageSelection names, outputs;
        const auto expect = [&](std::string path) {
            outputs.add({}, path, false);
            expected.insert(std::move(path));
        };
        const auto map = [&](std::string path) {
            expect(app::geometry_completion_path(fs::u8path(path)).generic_u8string());
            expect(std::move(path));
        };
        for (const auto& photo : photos->arr) {
            if (photo.type != Type::String) throw std::invalid_argument("invalid photo name");
            names.add({}, photo.str, false);
            auto png = fs::u8path(photo.str).replace_extension(".png").generic_u8string();
            if (kind == TaskKind::Mask) {
                const auto ext = extension(photo.str);
                if (ext != ".png" && ext != ".jpg" && ext != ".jpeg" && ext != ".bmp" &&
                    ext != ".exr" && ext != ".tif" && ext != ".tiff")
                    throw std::invalid_argument("invalid mask photo extension");
                expect("masks/" + png);
            } else {
                if (depth) map("depths/" + png);
                if (normal) map("normals/" + png);
            }
        }
    }

    std::string_view model, text, clip;
    std::string clip_folder;
    const JsonValue* photos = nullptr;
    const JsonValue* colors = nullptr;
    std::set<std::string, std::less<>> expected;
    bool depth = false, normal = false;
    unsigned max_size = 0, num_tokens = 0, skip = 0;
    std::optional<unsigned> keep;
};

#if defined(SS_TOOL_GEOMETRY) || defined(SS_TOOL_SAM)
fs::path require_file(const ChildPaths& child, std::string_view base, std::string_view name) {
    auto path = child.input(base, name);
    if (!fs::is_regular_file(detail::plain_status(path)))
        throw std::invalid_argument("image stage input is not materialized");
    return path;
}

fs::path staged_model(const ChildPaths& child, const ManifestPaths& files, std::string_view name) {
    try {
        return task_model_path(child.inputs, files, name);
    } catch (const std::runtime_error&) {
        throw std::invalid_argument("invalid staged image model");
    }
}

std::string compact_json(const JsonValue& value) {
    JsonWriter out(false);
    json_write(out, value);
    return out.str();
}

std::string write_photo_list(const ChildPaths& child, const JsonValue& photos) {
    for (const auto& photo : photos.arr) require_file(child, "images", photo.str);
    const auto list = resolve_path(child.inputs.parent_path(), "capture-photos.json");
    if (fs::exists(detail::plain_status(list))) throw std::invalid_argument("photo list already exists");
    atomic_text(list, compact_json(photos));
    return list.u8string();
}
#endif

#ifdef SS_TOOL_GEOMETRY
std::string staged_model_key(const ManifestPaths& files) {
    std::vector<const ManifestEntry*> models;
    for (const auto& file : files.files())
        if (file.role == FileRole::Model) models.push_back(&file);
    std::sort(models.begin(), models.end(), [](const auto* a, const auto* b) {
        return a->path < b->path;
    });

    Sha256 digest;
    const auto add = [&](std::string_view field) {
        digest.update(reinterpret_cast<const std::uint8_t*>(field.data()), field.size());
    };
    // Manifest names and hex hashes cannot contain tabs or newlines.
    for (const auto* model : models) {
        add(model->path);
        add("\t");
        add(model->blob.sha256);
        add("\n");
    }
    return digest.hex();
}

bool colmap_file(std::string_view name) {
    return name == "cameras.bin" || name == "cameras.txt" ||
           name == "images.bin" || name == "images.txt" ||
           name == "points3D.bin" || name == "points3D.txt" ||
           name == "gauge.txt" || name == "rigs.txt" || name == "rigs.bin" || name == "frames.bin";
}

void check_geometry_inputs(const ChildPaths& child, const ManifestPaths& files) {
    // Auto-detection must see only this reconstruction. The native selector
    // opens a camera photo only on an exact file-list match; every such name
    // is resolved against the manifest before the list is made available.
    bool cameras = false, poses = false;
    for (const auto& file : files.files()) {
        const std::string_view path = file.path;
        if (path == "stage.json" || path.substr(0, 7) == "images/" || path.substr(0, 7) == "models/") continue;
        if (path.substr(0, 9) != "sparse/0/" || !colmap_file(path.substr(9)))
            throw std::invalid_argument("unexpected geometry input");
        require_file(child, {}, path);
        cameras |= path == "sparse/0/cameras.bin" || path == "sparse/0/cameras.txt";
        poses |= path == "sparse/0/images.bin" || path == "sparse/0/images.txt";
    }
    if (!cameras || !poses) throw std::invalid_argument("incomplete geometry reconstruction");
    for (const auto& entry : fs::directory_iterator(child.inputs)) {
        const auto name = entry.path().filename().u8string();
        const auto status = detail::plain_status(entry.path());
        if (name == "stage.json" && fs::is_regular_file(status) && files.file(name)) continue;
        if ((name == "images" || name == "models" || name == "sparse") &&
            fs::is_directory(status) && files.is_directory(name)) continue;
        throw std::invalid_argument("unexpected file in geometry dataset");
    }
    const auto reconstruction = resolve_path(child.inputs, "sparse/0");
    for (const auto& entry : fs::directory_iterator(reconstruction.parent_path()))
        if (entry.path().filename() != "0") throw std::invalid_argument("unexpected reconstruction");
    for (const auto& entry : fs::directory_iterator(reconstruction)) {
        const auto name = entry.path().filename().u8string();
        if (!colmap_file(name) || !files.file("sparse/0/" + name) ||
            !fs::is_regular_file(detail::plain_status(entry.path())))
            throw std::invalid_argument("unexpected reconstruction file");
    }
}
#endif

void check_clip(const ImageStage& stage, const Manifest& result) {
    const auto images = "images/" + stage.clip_folder + '/';
    const auto masks = "masks/" + stage.clip_folder + '/';
    std::set<std::string_view> frames, stencils;
    bool flat = false, nested = false;
    for (const auto& file : result) {
        const std::string_view path = file.path;
        const bool frame = path.substr(0, images.size()) == images;
        if (!frame && path.substr(0, masks.size()) != masks)
            throw std::invalid_argument("unexpected clip output");
        const std::size_t prefix = frame ? images.size() : masks.size();
        if (path.substr(path.size() - 4) != (frame ? ".jpg" : ".png"))
            throw std::invalid_argument("invalid clip output extension");
        const auto key = path.substr(prefix, path.size() - prefix - 4);
        auto stem = key;
        if (const auto slash = key.find('/'); slash != std::string_view::npos) {
            const auto camera = key.substr(0, slash);
            const auto number = camera.size() >= 3 ? camera.substr(3) : std::string_view{};
            if (camera.substr(0, 3) != "cam" || !digits(number) || (number.size() > 1 && number.front() == '0'))
                throw std::invalid_argument("invalid clip camera folder");
            nested = true;
            stem.remove_prefix(slash + 1);
        } else {
            flat = true;
        }
        if (stem.size() < 5 || !digits(stem) || (stem.size() > 5 && stem.front() == '0') || (flat && nested))
            throw std::invalid_argument("invalid clip frame name");
        (frame ? frames : stencils).insert(key);
    }
    if (frames.empty() || frames != stencils) throw std::invalid_argument("clip frames and masks do not match");
}
}  // namespace

std::vector<std::string> image_stage_args(const fs::path& executable, const TaskSpec& task,
    const ChildPaths& child, const ManifestPaths& files, const std::string& device, const JsonValue& options) try {
    const ImageStage stage(task.kind, options);
#if defined(SS_TOOL_GEOMETRY) || defined(SS_TOOL_SAM)
    const auto outputs = detail::unlinked_root(child.outputs);
    if (!fs::is_empty(outputs)) throw std::invalid_argument("image stage outputs already exist");
#endif
#ifdef SS_TOOL_GEOMETRY
    if (task.kind == TaskKind::Geometry) {
        check_geometry_inputs(child, files);
        const auto model = staged_model(child, files, stage.model);
        const auto list = write_photo_list(child, *stage.photos);
        std::vector<std::string> args{executable.u8string(), "geometry", detail::unlinked_root(child.inputs).u8string(),
            "--image-dir", "images", "--file-list", list, "--image-colors", compact_json(*stage.colors),
            "--model", model.u8string(), "--staged-model-key", staged_model_key(files), "--device", device,
            "--max-size", std::to_string(stage.max_size), "--num-tokens", std::to_string(stage.num_tokens),
            "--normal-format", "png"};
        if (stage.depth) args.emplace_back("--depth");
        if (!stage.normal) args.emplace_back("--no-normal");
        return args;
    }
#endif
#ifdef SS_TOOL_SAM
    if (task.kind == TaskKind::Mask) {
        const auto model = staged_model(child, files, stage.model);
        if (!stage.clip.empty()) {
            const auto clip = require_file(child, {}, stage.clip);
            std::vector<std::string> args{executable.u8string(), "sam", "extract", clip.u8string(),
                "--skip", std::to_string(stage.skip),
                "--out", (outputs / "images" / stage.clip_folder).u8string(),
                "--mask-out", (outputs / "masks" / stage.clip_folder).u8string(),
                "--model", model.u8string(), "--text", std::string(stage.text), "--mask-mode", "video",
                "--device", device};
            if (stage.keep) {
                args.emplace_back("--keep");
                args.push_back(std::to_string(*stage.keep));
            }
            return args;
        }
        const auto list = write_photo_list(child, *stage.photos);
        return {executable.u8string(), "sam", "track", "--frames", resolve_path(child.inputs, "images").u8string(),
            "--out", (outputs / "masks").u8string(), "--file-list", list,
            "--image-colors", compact_json(*stage.colors), "--model", model.u8string(),
            "--text", std::string(stage.text), "--mask-mode", "image", "--device", device};
    }
#endif
    throw std::invalid_argument("image stage tool is unavailable");
} catch (const fs::filesystem_error&) {
    throw std::invalid_argument("unsafe or missing image stage path");
}

void check_image_stage(const TaskSpec& task, const JsonValue& options, const Manifest& result) {
    const ImageStage stage(task.kind, options);
    validate_manifest(result);
    for (const auto& file : result)
        if (file.role != FileRole::Result || !file.blob.size)
            throw std::invalid_argument("invalid image stage result file");
    if (!stage.clip.empty()) {
        check_clip(stage, result);
        return;
    }
    if (result.size() != stage.expected.size()) throw std::invalid_argument("incomplete image stage result");
    for (const auto& file : result)
        if (!stage.expected.count(file.path)) throw std::invalid_argument("unexpected image stage result file");
}

}  // namespace spirula::cluster
