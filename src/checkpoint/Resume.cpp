// Resume.cpp -- see Resume.h.

#include "checkpoint/Resume.h"

#include "config/TrainConfigJson.h"
#include "core/CheckpointIO.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace fs = std::filesystem;

namespace ckpt {

namespace {

// Read state.tar once and hand back both its member index and the stream.
// Callers want either state.json or the member name list, usually both.
struct TarView {
    std::ifstream in;
    std::vector<TarMember> members;
};

TarView open_state_tar(const fs::path& ckpt_dir) {
    fs::path tarpath = resolve_checkpoint(ckpt_dir).tar_path;
    TarView v;
    v.in.open(tarpath, std::ios::binary);
    if (!v.in)
        throw std::runtime_error("cannot open " + tarpath.string() +
                                 " (not a checkpoint directory)");
    v.members = tar_index(v.in);
    return v;
}

std::string read_member(TarView& v, const std::string& name) {
    for (const auto& m : v.members)
        if (m.name == name) return tar_read_member(v.in, m);
    return {};
}

}  // namespace


ResolvedCheckpoint resolve_checkpoint(const fs::path& path) {
    if (fs::is_regular_file(path) && (path.extension() == ".tar" || path.extension() == ".ply")) {
        fs::path tar = path;
        tar.replace_extension(".tar");
        if (!fs::is_regular_file(tar) && path.extension() == ".ply")
            tar = path.parent_path() / "state.tar";
        if (!fs::is_regular_file(tar)) throw std::runtime_error("no checkpoint archive for " + path.string());
        const auto dir = tar.parent_path();
        return {dir.extension() == ".ckpt" ? dir.parent_path() : dir, dir, tar};
    }
    if (fs::is_regular_file(path / "state.tar"))
        return {path.extension() == ".ckpt" || !fs::exists(path / "config.json")
                    ? path.parent_path() : path, path, path / "state.tar"};

    std::vector<fs::path> candidates;
    if (fs::is_directory(path)) {
        for (const auto& e : fs::directory_iterator(path)) {
            const auto name = e.path().filename().string();
            if (e.is_regular_file() && e.path().extension() == ".tar")
                candidates.push_back(e.path());
            if (e.is_directory() && name.rfind("step-", 0) == 0 && e.path().extension() == ".ckpt" &&
                fs::is_regular_file(e.path() / "state.tar"))
                candidates.push_back(e.path() / "state.tar");
        }
    }
    fs::path latest;
    int64_t latest_step = -1;
    for (const auto& tar : candidates) {
        int64_t n;
        try { n = read_state_int(read_state_json(tar), "step", INT_MAX); }
        catch (const std::runtime_error&) { continue; }
        if (n > latest_step || (n == latest_step && tar > latest)) {
            latest = tar;
            latest_step = n;
        }
    }
    if (latest.empty()) throw std::runtime_error("no checkpoint archive found under " + path.string());
    return {path, latest.parent_path(), latest};
}


JsonValue read_state_json(const fs::path& ckpt_dir) {
    TarView v = open_state_tar(ckpt_dir);
    std::string sj = read_member(v, "state.json");
    if (sj.empty())
        throw std::runtime_error("state.json missing in " +
                                 ckpt_dir.string());
    return json_parse(sj);
}

int read_state_int(const JsonValue& state, const char* key, int limit, int fallback) {
    const auto* entry = state.find(key);
    if (!entry) return fallback;
    const double v = entry->num;
    if (entry->type != JsonValue::Type::Number || !(v >= 0 && v <= limit) || std::floor(v) != v)
        throw std::runtime_error(std::string("checkpoint state.json: ") + key + " is out of range or is not an integer");
    return (int)v;
}


void check_resumable(const fs::path& ckpt_dir) {
    TarView v = open_state_tar(ckpt_dir);
    std::string sj = read_member(v, "state.json");
    JsonValue state = sj.empty() ? JsonValue() : json_parse(sj);

    bool has_world = false;
    for (const auto& m : v.members)
        if (m.name == "world.means.npy" || m.name == "world.opacities.npy")
            has_world = true;

    if (state.get_double("full_resume", 1) == 0 || !has_world)
        throw std::runtime_error(
            "checkpoint '" + ckpt_dir.string() + "' is NOT resumable: it was "
            "saved without save_full_checkpoint, so it holds only the "
            "inference/appearance params -- not the world "
            "parameters and optimizer state needed to continue training. "
            "Re-run the source training with --save-full-checkpoint 1 so its "
            "checkpoints are resumable; this one is usable for inference and "
            "meshing with its PLY only.");
}


void verify_checkpoint(const fs::path& tar_path, bool require_checksums) {
    auto damaged = [&](const std::string& member) {
        return std::runtime_error("damaged checkpoint '" + tar_path.string() + "': " + member);
    };
    auto v = open_state_tar(tar_path);
    const auto metadata = [&](const char* name) -> const TarMember* {
        const auto it = std::find_if(v.members.begin(), v.members.end(),
                                     [&](const TarMember& m) { return m.name == name; });
        if (it == v.members.end()) return nullptr;
        if (it->size == 0 || it->size > 1024 * 1024) throw damaged(name);
        return &*it;
    };
    const auto* state = metadata("state.json");
    if (!state) throw damaged("state.json");
    const int version = read_state_int(json_parse(tar_read_member(v.in, *state)), "format_version", 2, 1);
    const auto* list = metadata("checksums.json");
    if (!list) {
        if (version >= 2 || require_checksums) throw damaged("checksums.json");
        return;
    }
    if (version != 2) throw damaged("state.json");
    const auto sums = json_parse(tar_read_member(v.in, *list));
    if (!sums.is_object() || sums.obj.size() != v.members.size() - 1)
        throw damaged("checksums.json");

    std::vector<char> chunk(spirula::kFileBufferBytes);
    std::set<std::string_view> verified;
    for (const auto& m : v.members) {
        if (!verified.insert(m.name).second) throw damaged(m.name);
        if (m.name == "checksums.json") continue;
        const JsonValue* want = sums.find(m.name);
        v.in.clear();
        if (!want || want->type != JsonValue::Type::String ||
            !v.in.seekg(static_cast<std::streamoff>(m.data_offset))) throw damaged(m.name);
        spirula::Sha256 sha;
        for (uint64_t left = m.size; left > 0;) {
            const auto n = std::min<uint64_t>(left, chunk.size());
            if (!v.in.read(chunk.data(), static_cast<std::streamsize>(n))) throw damaged(m.name);
            sha.update(reinterpret_cast<const uint8_t*>(chunk.data()), static_cast<size_t>(n));
            left -= n;
        }
        if (sha.hex() != want->str) throw damaged(m.name);
    }
}

static void restore_fields(const JsonValue& root, TrainConfig& c) {
    // A run from before --scene-center trained uncentred; `auto` could move it.
    if (!root.find("scene_center")) c.scene_center = "none";
    // And one from before --sh-relative-step stepped SH in coefficient units.
    if (!root.find("sh_relative_step")) c.sh_relative_step = false;
    train_config_from_json(root, c);
}

TrainConfig config_from_json(const fs::path& config_json, TrainConfig c) {
    restore_fields(json_parse_file(config_json.string()), c);
    return c;
}


TrainConfig build_resume_config(const TrainConfig& cli,
                                const std::string& preset,
                                const std::set<std::string>& explicit_flags,
                                std::string* resolved_preset) {
    ResolvedCheckpoint r = resolve_checkpoint(cli.resume);
    check_resumable(r.tar_path);

    fs::path run_dir = fs::absolute(r.run_dir);
    fs::path cfg_path = run_dir / "config.json";
    if (!fs::is_regular_file(cfg_path))
        throw std::runtime_error("no config.json in " + run_dir.string() +
                                 " (needed to reconstruct the run's config)");

    const JsonValue root = json_parse_file(cfg_path.string());
    TrainConfig base;
    restore_fields(root, base);
    base.resume = cli.resume;
    // This invocation's alone: a run folder from elsewhere must not run one.
    base.finish_command = cli.finish_command;

    // Continue writing into the checkpoint's own run folder, so new
    // checkpoints, eval images and logs land beside the old ones. An explicit
    // --output-dir-* below overrides this.
    base.output_dir_prefix = run_dir.parent_path().string();
    base.output_dir_name   = run_dir.filename().string();

    // Only an explicit preset overrides the checkpoint's saved fields.
    if (!preset.empty() && !train_apply_preset(base, preset))
        throw std::runtime_error("unknown preset: " + preset);

    // Explicit flags win over both.
#define SS_APPLY_EXPLICIT(type, member, default_, section, tier, choices)     \
    if (explicit_flags.count(#member)) base.member = cli.member;
    SS_CONFIG_FIELDS(SS_APPLY_EXPLICIT)
#undef SS_APPLY_EXPLICIT

    if (resolved_preset) {
        const auto* saved = root.find("preset");
        *resolved_preset = !preset.empty() ? preset
                         : saved && !saved->as_string().empty() ? saved->as_string() : "3dgs";
    }
    return base;
}

}  // namespace ckpt
