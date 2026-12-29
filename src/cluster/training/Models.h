#pragma once

#include "cluster/Exchange.h"
#include "cluster/store/ManifestPaths.h"

namespace spirula::cluster {

struct ModelFile {
    std::string id;
    std::filesystem::path path;  // Coordinator-local source, never transmitted.
    std::string relative;        // Manifest path under models/.
    bool chosen = false;
};

std::vector<ModelFile> model_files(const std::string& id);
// Explicit paths are local inputs. Supply the id to retain its detector or repository dependencies.
std::vector<ModelFile> model_files(const std::string& id, const std::filesystem::path& local);
std::vector<ModelFile> installed_models();
std::string model_input_relative(const std::vector<ModelFile>& files);
void append_models(const std::vector<ModelFile>& models, Manifest&, BlobFiles&, HashLedger&);

// Bind already verified and materialized inputs. Directories must contain only
// manifested model files. The detector additionally requires a staged vocab.txt.
std::filesystem::path task_model_path(const std::filesystem::path& inputs,
    const ManifestPaths& manifest, std::string_view relative);
std::filesystem::path task_detector_path(const std::filesystem::path& inputs,
    const ManifestPaths& manifest, std::string_view relative);

#ifdef SS_TOOL_GEOMETRY
std::vector<ModelFile> marigold_model_files(bool depth, bool normals);
// Dedicated task child only. Moves verified packs to a cache inside the task
// and installs a process-local lookup for the staged MoGe anchor. Then use the
// native `marigold-v2` id for geometry; no owner's model settings are consulted.
void bind_task_marigold_cache(const std::filesystem::path& inputs,
    const ManifestPaths& manifest, std::string_view anchor, bool depth, bool normals);
#endif

}  // namespace spirula::cluster
