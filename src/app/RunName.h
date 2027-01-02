#pragma once

// A run's folder name from the "Run name" field. <tokens> expand from the
// run's settings, so "<dataset>_<seed>_<max>" becomes "city_dense_10M".
// Tokens: <dataset> <time> <seed> <max> (max splats) <steps>, and any config
// field by its flag name (<primitive>, <cap-max>). Anything else stays as typed,
// as names did before wildcards; Windows refuses < and > in a folder name.
// The trainer and the GUI preview both go through expand_run_name().

#include "config/TrainConfigJson.h"
#include "data/Json.h"

#include <algorithm>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <string>

namespace spirula {

inline constexpr const char* kDefaultRunName = "<dataset>_<time>";

// <time>: local time, 20260101-120000.
inline std::string run_time_stamp() {
    const std::time_t t = std::time(nullptr);
    char stamp[32];
    std::strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", std::localtime(&t));
    return stamp;
}

// `dir`_2, `dir`_3, ...: the first that does not exist, for a run whose folder does.
inline std::filesystem::path next_free_run_dir(const std::filesystem::path& dir) {
    std::error_code ec;
    for (int n = 2;; n++) {
        std::filesystem::path p = dir;
        p += "_" + std::to_string(n);
        if (!std::filesystem::exists(p, ec)) return p;
    }
}

// A resume writes back into its own run's folder, however that is spelled.
inline bool may_reuse_run_dir(const std::filesystem::path& out,
                              const std::filesystem::path& run_dir) {
    std::error_code ec;
    return std::filesystem::equivalent(out, run_dir, ec);
}

// 10000000 -> "10M", 1504000 -> "1.504M", 250000 -> "250K". Exact, so two
// different counts never give the same name.
inline std::string compact_count(int64_t n) {
    static constexpr struct { int64_t unit; int digits; const char* suffix; } kUnits[] = {
        {1000000000, 9, "B"}, {1000000, 6, "M"}, {1000, 3, "K"}};
    for (const auto& u : kUnits) {
        if (n < u.unit) continue;
        std::string s = std::to_string(n / u.unit);
        if (const int64_t rest = n % u.unit) {
            std::string frac = std::to_string(rest);
            frac.insert(0, u.digits - frac.size(), '0');
            frac.erase(frac.find_last_not_of('0') + 1);
            s += "." + frac;
        }
        return s + u.suffix;
    }
    return std::to_string(n);
}

// What the run starts from: "ply" (a warm start from init_ply alone), "random",
// "dense", "sparse", or a custom seed file's stem. `random_seeded` is
// TrainerSession::random_seeded: random_init=auto on a dataset with no points.
inline std::string run_seed_label(const TrainConfig& cfg, bool dense_seed, bool random_seeded) {
    if (cfg.resume.empty() && !cfg.init_ply.empty() && !cfg.init_ply_add_points) return "ply";
    if (cfg.random_init == "always" || random_seeded) return "random";
    if (dense_seed) return "dense";
    if (cfg.seed_pointcloud.empty() || cfg.seed_pointcloud == "sparse") return "sparse";
    return std::filesystem::path(cfg.seed_pointcloud).stem().string();
}

// Characters a value must not bring into a folder name on any platform.
inline std::string run_name_safe(std::string s) {
    for (char& c : s)
        if ((unsigned char)c < 32 || std::string("<>:\"/\\|?*").find(c) != std::string::npos)
            c = '_';
    return s;
}

struct RunNameVars {
    std::string time;   // inserted as is, e.g. "20260101-120000" or "<time>"
    std::string seed;   // run_seed_label()
};

inline bool run_name_token(const TrainConfig& cfg, const RunNameVars& vars,
                           const std::string& key, std::string& out) {
    if (key == "dataset") out = run_name_safe(std::filesystem::path(cfg.data).stem().string());
    else if (key == "time") out = vars.time;
    else if (key == "seed") out = run_name_safe(vars.seed);
    else if (key == "max") out = compact_count(cfg.cap_max);
    else if (key == "steps") out = compact_count(cfg.num_iterations);
    else {
        std::string flag = key;
        std::replace(flag.begin(), flag.end(), '-', '_');   // <cap-max> as on the CLI
        for (const auto& [name, text] : train_config_json_pairs(cfg)) {
            if (flag != name) continue;
            out = text;
            if (!text.empty() && text[0] == '"') out = json_parse(text).as_string();
            else if (text == "null") out.clear();
            out = run_name_safe(out);
            return true;
        }
        return false;
    }
    return true;
}

// An empty value takes one separator with it, as screenshot names do.
inline std::string expand_run_name(const TrainConfig& cfg, const RunNameVars& vars) {
    const std::string& name = cfg.output_dir_name.empty() ? std::string(kDefaultRunName)
                                                          : cfg.output_dir_name;
    auto is_sep = [](char c) { return c == '_' || c == '-' || c == ' ' || c == '.'; };
    std::string out, value;
    for (size_t i = 0; i < name.size();) {
        const size_t close = name[i] == '<' ? name.find('>', i + 1) : std::string::npos;
        if (close == std::string::npos ||
            !run_name_token(cfg, vars, name.substr(i + 1, close - i - 1), value)) {
            out += name[i++];
            continue;
        }
        i = close + 1;
        if (!value.empty()) out += value;
        else if (!out.empty() && is_sep(out.back())) out.pop_back();
        else if (out.empty() && i < name.size() && is_sep(name[i])) i++;
    }
    // Windows drops trailing dots and spaces from a folder name.
    while (!out.empty() && (out.back() == ' ' || out.back() == '.')) out.pop_back();
    if (out.empty() && !cfg.output_dir_name.empty()) {
        TrainConfig fallback = cfg;
        fallback.output_dir_name.clear();
        return expand_run_name(fallback, vars);
    }
    return out;
}

// The first <word> in the run name that is not a wildcard, or a stray < or >;
// "" when every bracket is a wildcard.
inline std::string unknown_run_wildcard(const TrainConfig& cfg) {
    const std::string& name = cfg.output_dir_name;
    std::string value;
    for (size_t i = 0; i < name.size(); i++) {
        if (name[i] == '>') return ">";
        if (name[i] != '<') continue;
        const size_t close = name.find('>', i + 1);
        if (close == std::string::npos) return "<";
        if (!run_name_token(cfg, {}, name.substr(i + 1, close - i - 1), value))
            return name.substr(i, close - i + 1);
        i = close;
    }
    return {};
}

}  // namespace spirula
