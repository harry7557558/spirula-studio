#pragma once

#include "config/TrainConfig.h"

#include <stdexcept>

namespace spirula::train_cli {

[[noreturn]] inline void bad_value(const std::string& key, const std::string& val,
                                   const std::string& why) {
    throw std::runtime_error("--" + key + ": invalid value '" + val + "' (" + why + ")");
}

inline void parse_token(bool& out, const std::string& key, const std::string& v) {
    if (v == "1" || v == "true" || v == "True")  { out = true;  return; }
    if (v == "0" || v == "false" || v == "False") { out = false; return; }
    bad_value(key, v, "expected 0/1/true/false");
}
inline void parse_token(int& out, const std::string& key, const std::string& v) {
    try { size_t p; out = std::stoi(v, &p); if (p == v.size()) return; } catch (...) {}
    bad_value(key, v, "expected an integer");
}
inline void parse_token(float& out, const std::string& key, const std::string& v) {
    if (v == "inf" || v == "Infinity") { out = std::numeric_limits<float>::infinity(); return; }
    try { size_t p; out = std::stof(v, &p); if (p == v.size()) return; } catch (...) {}
    bad_value(key, v, "expected a number");
}
inline void parse_token(std::string& out, const std::string& key, const std::string& v) {
    if (v == "none" && (key == "orientation_method" || key == "center_method" ||
                        key == "densify_loss_map_mode" ||
                        key == "background_transparency_suppression")) {
        out = v;
        return;
    }
    out = (v == "none" || v == "None" || v == "null") ? "" : v;
}
template <typename T>
void parse_token(std::optional<T>& out, const std::string& key, const std::string& v) {
    if (v == "none" || v == "None" || v == "null") { out = std::nullopt; return; }
    T t{}; parse_token(t, key, v); out = t;
}

template <typename T>
void consume(T& out, const std::string& key, int argc, const char* const* argv, int& i) {
    if (i + 1 >= argc) throw std::runtime_error("--" + key + ": missing value");
    parse_token(out, key, argv[++i]);
}
template <typename T, size_t N>
void consume(std::array<T, N>& out, const std::string& key, int argc, const char* const* argv, int& i) {
    for (size_t k = 0; k < N; k++) {
        if (i + 1 >= argc)
            throw std::runtime_error("--" + key + ": expected " + std::to_string(N) + " values");
        parse_token(out[k], key, argv[++i]);
    }
}

inline void check_choices(const std::string& value, const std::string& key, const char* choices) {
    if (!train_choice_valid(value, choices))
        bad_value(key, value, std::string("expected one of: ") + choices);
}
template <typename T>
void check_choices(const T&, const std::string&, const char*) {}

// Explicit flags override a resumed config even when equal to their defaults.
inline bool set_config_field(TrainConfig& c, std::string key, int argc,
                             const char* const* argv, int& i, std::set<std::string>& seen) {
    while (!key.empty() && key[0] == '-') key.erase(key.begin());
    for (auto& ch : key) if (ch == '-') ch = '_';
#define SS_TRY_SET(type, member, default_, section, tier, choices)            \
    if (key == #member) {                                                      \
        consume(c.member, key, argc, argv, i);                                 \
        train_upgrade_background_mode(c);                                      \
        check_choices(c.member, key, choices);                                 \
        seen.insert(#member);                                                  \
        return true;                                                           \
    }
    SS_CONFIG_FIELDS(SS_TRY_SET)
#undef SS_TRY_SET
    return false;
}

}  // namespace spirula::train_cli
