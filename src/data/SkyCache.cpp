#include "data/SkyCache.h"

#include "core/AtomicFile.h"
#include "core/HardwareThreads.h"
#include "core/Parallel.h"
#include "core/Sha256.h"
#include "data/DatasetParser.h"
#include "data/Json.h"
#include "data/JsonWrite.h"

#include "external/stb_image.h"

#include <algorithm>
#include <cstdint>
#include <exception>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <system_error>
#include <utility>
#include <vector>

namespace fs = std::filesystem;

namespace skycache {
namespace {

// Part of every key: raise it when skyprior::build would make another map of
// the same inputs.
constexpr int kRevision = 1;
constexpr size_t kKept = 16;

bool hex_name(const std::string& name) {
    return name.size() == 64 && name.find_first_not_of("0123456789abcdef") == std::string::npos;
}

fs::path file(const fs::path& data, const std::string& key, const char* ext) {
    return folder(data) / (key + ext);
}

}  // namespace

fs::path folder(const fs::path& data) { return data / ".spirula-sky"; }

std::string key(const ParsedDataset& ds, const fs::path& data, const skyprior::Params& p,
                const std::string& finder) {
    spirula::Sha256 sha;
    auto bytes = [&](const void* v, size_t n) { sha.update(static_cast<const uint8_t*>(v), n); };
    auto number = [&](int64_t v) { bytes(&v, sizeof v); };
    auto real = [&](double v) { bytes(&v, sizeof v); };
    auto text = [&](const std::string& s) { number((int64_t)s.size()); bytes(s.data(), s.size()); };
    text("spirula sky");
    number(kRevision);
    for (const int v : {p.face, p.keep, p.views, p.shrink, p.width, p.black, (int)p.vignette, (int)p.y_up})
        number(v);
    for (const double v : {p.tau, p.feather, p.smooth, p.lower}) real(v);
    text(finder);
    if (!finder.empty()) number(p.sky_photos);
    number(p.mask_class != nullptr);
    if (p.mask_class)
        for (int v = 0; v < 256; ++v) number(p.mask_class((uint8_t)v));

    const size_t n = ds.train_indices.size();
    // By content: a run may write its masks anew, the same ones each time.
    std::vector<std::string> masks(n);
    if (p.mask_class)
        spirula::parallel_for((int64_t)n, [&](int64_t lo, int64_t hi) {
            for (int64_t k = lo; k < hi; ++k) {
                const size_t i = (size_t)ds.train_indices[(size_t)k];
                if (i < ds.mask_filenames.size() && !ds.mask_filenames[i].empty())
                    masks[(size_t)k] = "1" + spirula::sha256_file(ds.mask_filenames[i]);
            }
        }, (unsigned)spirula::omp_threads());
    number((int64_t)n);
    const fs::path root = data.lexically_normal();
    for (size_t k = 0; k < n; ++k) {
        const size_t i = (size_t)ds.train_indices[k];
        const fs::path image = fs::path(ds.image_filenames[i]).lexically_normal();
        const fs::path rel = image.lexically_relative(root);
        text((rel.empty() ? image : rel).generic_string());
        std::error_code ec;
        const auto size = fs::file_size(image, ec);
        number(ec ? -1 : (int64_t)size);
        const auto time = fs::last_write_time(image, ec);
        number(ec ? -1 : (int64_t)time.time_since_epoch().count());
        text(masks[k]);
        number(i < ds.exif_quarter_turns.size() ? ds.exif_quarter_turns[i] : 0);
        number(ds.camera_models[i]);
        number(ds.camera_distortions[i]);
        number(ds.widths[i]);
        number(ds.heights[i]);
        bytes(&ds.intrins[i * 4], 4 * sizeof(float));
        bytes(&ds.dist_coeffs[i * 8], 8 * sizeof(float));
        bytes(&ds.c2w[i * 12], 12 * sizeof(float));
    }
    return sha.hex();
}

bool load(const fs::path& data, const std::string& key, skyprior::Result& r) {
    const fs::path png = file(data, key, ".png"), info = file(data, key, ".json");
    std::error_code ec;
    if (!fs::is_regular_file(info, ec) || !fs::is_regular_file(png, ec)) return false;
    skyprior::Result got;
    try {
        const JsonValue j = json_parse_file(info.string());
        auto number = [&](const char* name) {
            const JsonValue* v = j.find(name);
            if (!v) throw std::runtime_error(name);
            return v->as_double(0);
        };
        const JsonValue* sum = j.find("sha256");
        if (!sum || sum->str != spirula::sha256_file(png.string())) return false;
        got.y_up = number("y_up") != 0;
        got.images = (int)number("images");
        got.left_out = (int)number("left_out");
        got.seen = number("seen");
        got.agreement = number("agreement");
        got.sky_searched = (int)number("sky_searched");
        got.sky_found = (int)number("sky_found");
        got.sky_seen = number("sky_seen");
    } catch (const std::exception&) {
        return false;
    }
    int ch = 0;
    uint8_t* px = stbi_load(png.string().c_str(), &got.width, &got.height, &ch, 3);
    if (!px) return false;
    got.rgb.assign(px, px + (size_t)got.width * got.height * 3);
    stbi_image_free(px);
    // Its time of last use, which decides what is dropped when there are many.
    fs::last_write_time(info, fs::file_time_type::clock::now(), ec);
    r = std::move(got);
    return true;
}

bool store(const fs::path& data, const std::string& key, const skyprior::Result& r, const fs::path& png) {
    try {
        std::ifstream in(png, std::ios::binary);
        const std::string px((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (!in || px.empty()) return false;
        std::error_code ec;
        fs::create_directory(folder(data), ec);
        if (!spirula::write_file_atomic(file(data, key, ".png"), px.data(), px.size())) return false;
        JsonWriter w;
        w.object().field("sha256", spirula::sha256_file(png.string())).field("y_up", (long long)r.y_up);
        w.field("images", (long long)r.images).field("left_out", (long long)r.left_out);
        w.field_raw("seen", json_number_exact(r.seen)).field_raw("agreement", json_number_exact(r.agreement));
        w.field("sky_searched", (long long)r.sky_searched).field("sky_found", (long long)r.sky_found);
        w.field_raw("sky_seen", json_number_exact(r.sky_seen)).end();
        const std::string info = w.str();
        if (!spirula::write_file_atomic(file(data, key, ".json"), info.data(), info.size())) return false;

        std::vector<std::pair<fs::file_time_type, std::string>> kept;
        for (const auto& e : fs::directory_iterator(folder(data)))
            if (e.is_regular_file() && e.path().extension() == ".json" && hex_name(e.path().stem().string()))
                kept.emplace_back(e.last_write_time(), e.path().stem().string());
        std::sort(kept.rbegin(), kept.rend());
        for (size_t k = kKept; k < kept.size(); ++k) {
            if (kept[k].second == key) continue;
            fs::remove(file(data, kept[k].second, ".json"), ec);
            fs::remove(file(data, kept[k].second, ".png"), ec);
        }
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

}  // namespace skycache
