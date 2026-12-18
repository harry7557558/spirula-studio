// Draw weights per training image from `image_weights`: which share of the
// steps each source of a mixed capture gets (docs/notes/render-counters.md).

#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace image_weights {

struct Rule {
    std::string pattern;
    float weight = 1.0f;
    int64_t images = 0;   // how many images took this rule
};

// `*` matches any run of characters, folders included; `?` matches one.
inline bool matches(const std::string& pattern, const std::string& name) {
    size_t p = 0, n = 0, star = std::string::npos, mark = 0;
    while (n < name.size()) {
        if (p < pattern.size() && pattern[p] == '*') {
            star = p++;
            mark = n;
        } else if (p < pattern.size() && (pattern[p] == '?' || pattern[p] == name[n])) {
            ++p;
            ++n;
        } else if (star != std::string::npos) {
            p = star + 1;
            n = ++mark;
        } else {
            return false;
        }
    }
    while (p < pattern.size() && pattern[p] == '*') ++p;
    return p == pattern.size();
}

// "pattern=weight" pairs separated by commas, e.g. "photos/*=2, video/*=0.5".
inline std::vector<Rule> parse(const std::string& text) {
    std::vector<Rule> out;
    std::istringstream in(text);
    std::string item;
    while (std::getline(in, item, ',')) {
        const auto first = item.find_first_not_of(" \t"), last = item.find_last_not_of(" \t");
        if (first == std::string::npos) continue;
        item = item.substr(first, last - first + 1);
        const auto eq = item.rfind('=');
        Rule rule;
        size_t used = 0;
        try {
            if (eq == std::string::npos || eq == 0) throw std::invalid_argument(item);
            rule.weight = std::stof(item.substr(eq + 1), &used);
        } catch (const std::exception&) { used = 0; }
        if (used == 0 || used != item.size() - eq - 1 || !std::isfinite(rule.weight) || rule.weight <= 0.0f)
            throw std::runtime_error("image_weights: '" + item + "' is not pattern=weight with a weight above 0");
        rule.pattern = item.substr(0, item.find_last_not_of(" \t", eq - 1) + 1);
        out.push_back(std::move(rule));
    }
    return out;
}

// An image's path under the image folder, with forward slashes; the bare file
// name where it lies elsewhere.
inline std::string name_under(const std::string& path, const std::string& image_dir) {
    const auto rel = std::filesystem::path(path).lexically_normal().lexically_relative(
        std::filesystem::path(image_dir).lexically_normal());
    if (rel.empty() || *rel.begin() == "..") return std::filesystem::path(path).filename().generic_string();
    return rel.generic_string();
}

// One weight per name; the first matching rule counts, no match is 1. A rule
// that no image matches throws, since it is most likely a typo.
inline std::vector<float> resolve(std::vector<Rule>& rules, const std::vector<std::string>& names) {
    if (rules.empty()) return {};
    std::vector<float> out(names.size(), 1.0f);
    std::vector<uint8_t> seen(rules.size(), 0);
    for (size_t i = 0; i < names.size(); ++i) {
        bool taken = false;
        for (size_t r = 0; r < rules.size(); ++r) {
            if (!matches(rules[r].pattern, names[i])) continue;
            seen[r] = 1;
            if (taken) continue;
            out[i] = rules[r].weight;
            ++rules[r].images;
            taken = true;
        }
    }
    for (size_t r = 0; r < rules.size(); ++r)
        if (!seen[r]) throw std::runtime_error("image_weights: no image matches '" + rules[r].pattern + "'");
    return out;
}

// Passes until the least drawn of `indices` is expected again, at least 1.
inline float revisit_passes(const std::vector<float>& weights, const std::vector<int32_t>& indices) {
    if (weights.empty() || indices.empty()) return 1.0f;
    double sum = 0.0;
    float least = weights[(size_t)indices[0]];
    for (int32_t i : indices) {
        sum += weights[(size_t)i];
        least = std::min(least, weights[(size_t)i]);
    }
    return std::max(1.0f, (float)(sum / (double)indices.size() / least));
}

}  // namespace image_weights
