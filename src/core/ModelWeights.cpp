#include "core/ModelWeights.h"

#include "core/LicenseConsent.h"

#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;

namespace spirula::weights {
namespace {

constexpr const char* kKey = kKeyPrefix;

std::vector<std::string> read_lines(const std::string& path) {
    std::vector<std::string> lines;
    std::ifstream in(path, std::ios::binary);
    for (std::string s; std::getline(in, s);) {
        while (!s.empty() && s.back() == '\r') s.pop_back();
        lines.push_back(s);
    }
    return lines;
}

// "model_weights.<id>=<path>": the id and path, or false for any other line.
bool parse(const std::string& line, std::string& id, std::string& path) {
    const size_t k = std::char_traits<char>::length(kKey);
    if (line.compare(0, k, kKey) != 0) return false;
    const size_t eq = line.find('=', k);
    if (eq == std::string::npos || eq == k) return false;
    id = line.substr(k, eq - k);
    path = line.substr(eq + 1);
    return true;
}

bool rewrite(const std::string& id, const std::string* path) {
    const std::string conf = license::settings_path();
    if (conf.empty() || id.empty() || id.find_first_of("=\n\r") != std::string::npos) return false;
    if (path && (path->empty() || path->find_first_of("\n\r") != std::string::npos)) return false;
    std::error_code ec;
    fs::create_directories(fs::path(conf).parent_path(), ec);
    std::vector<std::string> out;
    for (const std::string& l : read_lines(conf)) {
        std::string i, p;
        if (parse(l, i, p) && i == id) continue;
        out.push_back(l);
    }
    if (path) out.push_back(kKey + id + "=" + *path);
    // Written beside and renamed over, like license::record().
    const fs::path tmp = license::scratch_path_for(conf);
    bool written = false;
    {
        std::ofstream o(tmp, std::ios::binary | std::ios::trunc);
        for (const std::string& l : out) o << l << '\n';
        o.flush();
        written = o.good();
    }
    if (written) fs::rename(tmp, conf, ec);
    if (!written || ec) {
        fs::remove(tmp, ec);
        return false;
    }
    return true;
}

}  // namespace

std::vector<std::pair<std::string, std::string>> remembered_all() {
    std::vector<std::pair<std::string, std::string>> out;
    const std::string conf = license::settings_path();
    if (conf.empty()) return out;
    for (const std::string& l : read_lines(conf)) {
        std::string id, path;
        if (!parse(l, id, path)) continue;
        bool seen = false;
        for (auto& e : out)
            if (e.first == id) {
                e.second = path;
                seen = true;
            }
        if (!seen) out.emplace_back(id, path);
    }
    return out;
}

std::string remembered(const std::string& id) {
    for (const auto& [i, path] : remembered_all())
        if (i == id) return path;
    return {};
}

bool remember(const std::string& id, const std::string& path) {
    return rewrite(id, &path) && remembered(id) == path;
}

bool forget(const std::string& id) { return rewrite(id, nullptr); }

}  // namespace spirula::weights
