#include "cluster/training/Models.h"

#include "app/OwnWeights.h"
#include "cluster/store/PathSafety.h"
#include "core/HashLedger.h"

#ifdef SS_OWN_WEIGHTS
#include "nn/io/Fetch.h"
#include "nn/io/Onnx.h"
#include "nn/io/OwnWeights.h"
#endif
#ifdef SS_TOOL_SAM
#include "birefnet/BiRefNet.h"
#include "gdino/GroundingDino.h"
#include "sam/model/Variants.h"
#endif
#if defined(SS_TOOL_SAM) || defined(SS_TOOL_GEOMETRY)
#include "ssnet/Ssnet.h"
#endif
#ifdef SS_TOOL_GEOMETRY
#include "marigold/model/Fetch.h"
#include "marigold/model/Install.h"
#include <cstdlib>
#endif
#ifdef SS_OWN_WEIGHTS_SFM
#include "aliked/model/Fetch.h"
#endif

#include <iterator>
#include <stdexcept>

namespace fs = std::filesystem;

namespace spirula::cluster {
namespace {

constexpr std::string_view model_prefix = "models/";

void require_model_relative(std::string_view relative) {
    if (relative.size() <= model_prefix.size() || relative.substr(0, model_prefix.size()) != model_prefix)
        throw std::invalid_argument("model input must be under models/");
}

bool available(const fs::path& path, std::uint64_t bytes = 0) {
    std::error_code ec;
    if (!fs::is_regular_file(path, ec)) return false;
    const auto size = fs::file_size(path, ec);
    return !ec && size > bytes / 2;
}

fs::path local_file(const fs::path& path, std::uint64_t bytes = 0) {
    if (!available(path, bytes)) throw std::runtime_error("missing or incomplete file " + path.u8string());
    return fs::absolute(path).lexically_normal();
}

#ifdef SS_OWN_WEIGHTS
#ifdef SS_TOOL_SAM
nn::FetchFile sam_checkpoint(const nn::KnownWeights* known, std::size_t count, const std::string& id) {
    for (std::size_t i = 0; i < count; ++i) {
        if (id != known[i].id || !known[i].source) continue;
        // The native SAM table describes its conversions as "sam3.cpp <basename>".
        const std::string_view source = known[i].source;
        const auto start = source.find_last_of(' ') + 1;
        return {known[i].source + start, nullptr, known[i].sha256};
    }
    return {};
}
#endif

nn::FetchFile catalog_file(const std::string& id) {
#if defined(SS_TOOL_SAM) || defined(SS_TOOL_GEOMETRY)
    if (const auto* file = ssnet::download(id)) return *file;
#endif
#ifdef SS_TOOL_SAM
    if (const auto* source = gdino::find_model_source(id)) return source->weights;
    if (const auto* source = birefnet::find_model_source(id)) return source->file;
    std::size_t size = 0;
    const auto* sam2 = sam::sam2_known_weights(size);
    if (const auto file = sam_checkpoint(sam2, size, id); file.file) return file;
#endif
#ifdef SS_OWN_WEIGHTS_SFM
    if (const auto* source = aliked::find_model_source(id)) return source->onnx;
#endif
    return {};
}

std::vector<std::string> onnx_dependencies(const fs::path& model) {
    if (nn::weight_format(model.string()) != nn::WeightFormat::Onnx) return {};
    const auto graph = nn::read_onnx_structure(model.u8string());
    std::vector<std::string> dependencies;
    dependencies.reserve(graph.external_files.size());
    for (const auto& file : graph.external_files)
        dependencies.push_back(fs::u8path(file).lexically_relative(model.parent_path()).generic_u8string());
    return dependencies;
}
#endif

void add(std::vector<ModelFile>& files, const std::string& id, const fs::path& path,
         std::string relative, bool chosen, std::uint64_t bytes = 0) {
    files.push_back({id, local_file(path, bytes), std::move(relative), chosen});
}

#ifdef SS_TOOL_GEOMETRY
constexpr const char* marigold_anchor = "moge2-vitb";  // GeometryModel's metric anchor.

std::vector<ModelFile> repository_files(const std::string& id, const fs::path& root) {
    std::vector<ModelFile> files;
    const auto append = [&](const marigold::RemoteFile& file) {
        const auto source = resolve_path(root, file.name);
        if (fs::file_size(source) != file.bytes)
            throw std::runtime_error("wrong size for " + source.u8string());
        add(files, id, source, "models/" + id + "/" + file.name, true);
    };
    if (id == marigold::kBaseRepo) {
        for (const auto& file : marigold::transformer_shards()) append(file);
        append(marigold::vae_file());
    } else {
        for (const auto task : {marigold::Task::Depth, marigold::Task::Normals}) {
            const auto& trainables = marigold::trainables(task);
            const auto& embeds = marigold::prompt_embeds(task);
            const auto& mask = marigold::prompt_mask(task);
            if (!available(resolve_path(root, trainables.name)) || !available(resolve_path(root, embeds.name)) ||
                !available(resolve_path(root, mask.name))) continue;
            append(trainables);
            append(embeds);
            append(mask);
        }
    }
    if (files.empty()) throw std::runtime_error("no complete Marigold source in " + root.u8string());
    return files;
}

std::string marigold_relative(const std::string& file) {
    return std::string(model_prefix) + marigold::kModelId + "/" + fs::path(file).filename().u8string();
}
#endif

std::vector<ModelFile> resolve_models(const std::string& id, const app::OwnModel* known, fs::path local) {
    if (local.empty() && known) local = fs::path(app::own_weights_path(id));
    const bool chosen = !local.empty();
#ifdef SS_TOOL_GEOMETRY
    if (known && known->folder) {
        if (!chosen) throw std::runtime_error("choose the local model repository first");
        return repository_files(id, local);
    }
#endif
    std::string basename;
#ifdef SS_OWN_WEIGHTS
    const auto catalog = catalog_file(id);
    if (catalog.file) {
        basename = catalog.file;
        if (!chosen) local = fs::path(nn::cached_path(catalog));
    }
#ifdef SS_TOOL_SAM
    if (basename.empty() && sam::is_model_id(id)) {
        std::size_t count = 0;
        const auto* sam3 = sam::known_weights(count);
        if (const auto file = sam_checkpoint(sam3, count, id); file.file) basename = file.file;
    }
#endif
#endif
    if (local.empty()) throw std::runtime_error("no local checkpoint selected or installed");
#ifdef SS_OWN_WEIGHTS
    const auto path = local_file(local, chosen ? 0 : catalog.bytes);
    const auto dependencies = onnx_dependencies(path);
#else
    const auto path = local_file(local);
#endif
    if (basename.empty()) basename = known ? id + path.extension().u8string() : path.filename().u8string();
    std::string folder(model_prefix);
#ifdef SS_TOOL_SAM
    const auto* detector = gdino::find_model_source(id);
    if (!detector && !known && gdino::is_checkpoint(path.string()))
        detector = gdino::find_model_source(gdino::identify(path.string()).serves("gdino-base") ?
                                          "gdino-base" : "gdino-tiny");
    // Chosen detectors can use different vocabularies and must not alias one another.
    if (detector && chosen) folder += known ? id + "/" : basename + "-detector/";
#endif
#ifdef SS_OWN_WEIGHTS
    if (!dependencies.empty()) folder += basename + "-files/";
#endif
    std::vector<ModelFile> files{{id, path, folder + basename, chosen}};
#ifdef SS_OWN_WEIGHTS
    for (const auto& dependency : dependencies)
        add(files, id, resolve_path(path.parent_path(), dependency), folder + dependency, chosen);
#endif
#ifdef SS_TOOL_SAM
    if (detector) {
        const bool local_vocab = chosen && !gdino::vocab_beside(path.string()).empty();
        const auto vocab = local_vocab ? resolve_path(path.parent_path(), "vocab.txt") :
                                        fs::path(nn::cached_path(detector->vocab));
        add(files, detector->id, vocab, folder + "vocab.txt", local_vocab,
            local_vocab ? 0 : detector->vocab.bytes);
        if (!chosen) add(files, id, vocab, folder + detector->vocab.file, false, detector->vocab.bytes);
    }
#endif
    return files;
}

const char* published_checksum(const ModelFile& file) {
#ifdef SS_OWN_WEIGHTS
    if (!file.chosen) {
        const auto basename = fs::u8path(file.relative).filename().u8string();
        const auto catalog = catalog_file(file.id);
        if (catalog.file && basename == catalog.file) return catalog.sha256;
#ifdef SS_TOOL_SAM
        if (const auto* detector = gdino::find_model_source(file.id);
            detector && (basename == "vocab.txt" || basename == detector->vocab.file))
            return detector->vocab.sha256;
#endif
    }
#else
    (void)file;
#endif
    return nullptr;
}

fs::path staged_file(const fs::path& inputs, const ManifestPaths& manifest, std::string_view relative) {
    const auto* entry = manifest.file(relative);
    if (!entry || entry->role != FileRole::Model)
        throw std::invalid_argument("not a manifested model file: " + std::string(relative));
    const auto path = resolve_path(inputs, relative);
    if (!fs::is_regular_file(detail::plain_status(path)) || fs::file_size(path) != entry->blob.size)
        throw std::runtime_error("model file is not materialized: " + std::string(relative));
    return path;
}

}  // namespace

std::vector<ModelFile> model_files(const std::string& id, const fs::path& local) {
    try {
#ifdef SS_TOOL_GEOMETRY
        if (id == marigold::kModelId && local.empty()) return marigold_model_files(true, true);
#endif
        return resolve_models(id, app::find_own_model(id), local);
    } catch (const std::exception& e) {
        throw std::runtime_error("model '" + id + "': " + e.what() +
            ". Install the model on this machine, choose its weights with `spirula weights set`, "
            "or supply a local checkpoint path.");
    }
}

std::vector<ModelFile> model_files(const std::string& id) {
    const auto path = fs::u8path(id);
    std::error_code ec;
    if (!app::find_own_model(id) && fs::is_regular_file(path, ec))
        return model_files(path.filename().u8string(), path);
    return model_files(id, {});
}

std::vector<ModelFile> installed_models() {
    std::vector<ModelFile> files;
    const auto append = [&](std::vector<ModelFile> found) {
        files.insert(files.end(), std::make_move_iterator(found.begin()), std::make_move_iterator(found.end()));
    };
    for (const auto& model : app::own_models()) {
        try { append(resolve_models(model.id, &model, {})); }
        catch (const std::runtime_error&) { /* An incomplete source is not installed. */ }
        catch (const std::invalid_argument&) { /* Unsafe dependency paths are not installed. */ }
    }
#ifdef SS_TOOL_GEOMETRY
    try { append(marigold_model_files(true, true)); }
    catch (const std::runtime_error&) { /* Marigold or its anchor is not installed. */ }
#endif
    return files;
}

std::string model_input_relative(const std::vector<ModelFile>& files) {
    if (files.empty()) throw std::invalid_argument("no model files to bind");
    const auto& first = files.front();
    const auto* model = app::find_own_model(first.id);
    if (model && model->folder) return std::string(model_prefix) + first.id;
#ifdef SS_TOOL_GEOMETRY
    if (first.id == marigold::kModelId) return std::string(model_prefix) + first.id;
#endif
    return first.relative;
}

void append_models(const std::vector<ModelFile>& models, Manifest& manifest, BlobFiles& blobs, HashLedger& hashes) {
    if (models.empty()) return;
    const auto original_size = manifest.size();
    std::map<std::string_view, std::size_t> paths;
    // Views into manifest paths must not be invalidated by appending entries.
    manifest.reserve(original_size + models.size());
    for (std::size_t i = 0; i < original_size; ++i) paths.emplace(manifest[i].path, i);
    BlobFiles sources;
    try {
        for (const auto& model : models) {
            require_model_relative(model.relative);
            const auto source = local_file(model.path);
            const auto size = fs::file_size(source);
            const auto time = fs::last_write_time(source);
            auto sha = hashes.get(source);
            if (sha.empty() || size != fs::file_size(source) || time != fs::last_write_time(source))
                throw std::runtime_error("cannot hash stable model file: " + source.u8string());
            if (const char* expected = published_checksum(model); expected && sha != expected)
                throw std::runtime_error("checksum mismatch for cached model " + source.u8string() +
                                         "; reinstall it or choose a local checkpoint");
            const auto existing = paths.find(model.relative);
            if (existing != paths.end()) {
                const auto& old = manifest[existing->second];
                if (old.role != FileRole::Model || old.blob.sha256 != sha || old.blob.size != size)
                    throw std::invalid_argument("conflicting model input: " + model.relative);
            } else {
                // The immutable model bytes carry no source mtime dependency.
                manifest.push_back({model.relative, {sha, size}, 0, FileRole::Model});
                paths.emplace(manifest.back().path, manifest.size() - 1);
            }
            sources.try_emplace(std::move(sha), source);
        }
        validate_manifest(manifest);
    } catch (...) {
        manifest.resize(original_size);
        throw;
    }
    blobs.merge(sources);
    hashes.save();
}

fs::path task_model_path(const fs::path& inputs, const ManifestPaths& manifest, std::string_view relative) {
    require_model_relative(relative);
    if (manifest.is_directory(relative)) {
        const auto root = resolve_path(inputs, relative);
        if (!fs::is_directory(detail::plain_status(root))) throw std::runtime_error("model directory is not materialized");
        for (const auto& file : manifest.list(relative, true))
            if (!file.directory) staged_file(inputs, manifest, file.path);
        for (const auto& entry : fs::recursive_directory_iterator(root)) {
            const auto name = std::string(relative) + "/" + entry.path().lexically_relative(root).generic_u8string();
            if (fs::is_directory(detail::plain_status(entry.path()))) {
                if (!manifest.is_directory(name)) throw std::invalid_argument("unmanifested model directory: " + name);
            } else if (!manifest.file(name)) throw std::invalid_argument("unmanifested model file: " + name);
        }
        return root;
    }
    const auto path = staged_file(inputs, manifest, relative);
#ifdef SS_OWN_WEIGHTS
    const auto parent = fs::u8path(relative).parent_path().generic_u8string();
    for (const auto& dependency : onnx_dependencies(path))
        staged_file(inputs, manifest, parent + "/" + dependency);
#endif
    return path;
}

fs::path task_detector_path(const fs::path& inputs, const ManifestPaths& manifest, std::string_view relative) {
    require_model_relative(relative);
    const auto weights = staged_file(inputs, manifest, relative);
    const auto parent = fs::u8path(relative).parent_path().generic_u8string();
    staged_file(inputs, manifest, parent + "/vocab.txt");
    return weights;
}

#ifdef SS_TOOL_GEOMETRY
std::vector<ModelFile> marigold_model_files(bool depth, bool normals) {
    if ((!depth && !normals) || !marigold::base_installed() ||
        (depth && !marigold::task_installed(marigold::Task::Depth)) ||
        (normals && !marigold::task_installed(marigold::Task::Normals)))
        throw std::runtime_error("install the requested Marigold outputs with `spirula geometry --install`");
    std::vector<ModelFile> files;
    const auto append = [&](const std::string& path) {
        add(files, marigold::kModelId, fs::path(path), marigold_relative(path), false);
    };
    append(marigold::base_path());
    if (depth) append(marigold::task_path(marigold::Task::Depth));
    if (normals) append(marigold::task_path(marigold::Task::Normals));
    auto anchor = model_files(marigold_anchor);
    files.insert(files.end(), std::make_move_iterator(anchor.begin()), std::make_move_iterator(anchor.end()));
    return files;
}

void bind_task_marigold_cache(const fs::path& inputs, const ManifestPaths& manifest,
                              std::string_view anchor, bool depth, bool normals) {
    if (!depth && !normals) throw std::invalid_argument("Marigold task needs depth or normals");
    const auto anchor_file = task_model_path(inputs, manifest, anchor);
    if (!fs::is_regular_file(anchor_file)) throw std::invalid_argument("Marigold anchor must be a file");
    std::vector<fs::path> packs;
    const auto add_pack = [&](const std::string& path) {
        packs.push_back(staged_file(inputs, manifest, marigold_relative(path)));
    };
    add_pack(marigold::base_path());
    if (depth) add_pack(marigold::task_path(marigold::Task::Depth));
    if (normals) add_pack(marigold::task_path(marigold::Task::Normals));

    const auto home = reserve_file_directory(inputs.parent_path() / "model-cache");
#ifdef _WIN32
    if (_putenv_s("LOCALAPPDATA", home.string().c_str()) || _putenv_s("SS_NO_AUTO_FETCH", "1"))
#else
    if (setenv("XDG_CACHE_HOME", home.string().c_str(), 1) || setenv("SS_NO_AUTO_FETCH", "1", 1))
#endif
        throw std::runtime_error("cannot configure task model cache");
    const fs::path dest = marigold::install_dir();
    fs::create_directories(dest);
    for (const auto& pack : packs) fs::rename(pack, dest / pack.filename());
    nn::set_weights_lookup([path = anchor_file.u8string()](const std::string& id, bool required) {
        if (id == marigold_anchor) return path;
        if (required) throw std::runtime_error("model not staged for this task: " + id);
        return std::string{};
    });
}
#endif

}  // namespace spirula::cluster
