#pragma once

// Flat named PLY/TAR checkpoints and legacy step directories share this resolver.

#include "config/TrainConfig.h"
#include "data/Json.h"

#include <filesystem>
#include <set>
#include <string>

namespace ckpt {

struct ResolvedCheckpoint {
    std::filesystem::path run_dir;    // holds config.json
    std::filesystem::path ckpt_dir;
    std::filesystem::path tar_path;
};

// Accepts a run, legacy checkpoint directory, or an explicit TAR/paired PLY.
ResolvedCheckpoint resolve_checkpoint(const std::filesystem::path& path);

// The state.json member of the resolved archive.
JsonValue read_state_json(const std::filesystem::path& ckpt_dir);

int read_state_int(const JsonValue& state, const char* key, int limit, int fallback = 0);

// Throws with an actionable message if the checkpoint holds only the Always
// (inference/appearance) buffers -- i.e. was saved without
// save_full_checkpoint -- and so cannot restore training.
void check_resumable(const std::filesystem::path& ckpt_dir);

// Verify every member of a v2 archive. Legacy archives have no checksums.
void verify_checkpoint(const std::filesystem::path& tar_path, bool require_checksums = false);

// A run's config.json -> TrainConfig. Missing keys keep the given defaults,
// except old runs without a scene_center setting load uncentred.
TrainConfig config_from_json(const std::filesystem::path& config_json, TrainConfig defaults = {});

// Saved GUI presets built on the meshing preset name it in config.json too.
inline bool trained_for_meshing(const JsonValue& run_cfg) {
    const JsonValue* preset = run_cfg.find("preset");
    return preset && preset->as_string() == "meshing";
}

// Explicit flags override the preset, which overrides the saved configuration.
TrainConfig build_resume_config(const TrainConfig& cli,
                                const std::string& preset,
                                const std::set<std::string>& explicit_flags,
                                std::string* resolved_preset = nullptr);

}  // namespace ckpt
