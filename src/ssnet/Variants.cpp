#include "ssnet/Ssnet.h"

#include "nn/core/Error.h"
#include "nn/io/WeightPack.h"
#include "ssnet/Release.h"

#include <exception>
#include <filesystem>
#include <iterator>
#include <vector>

namespace ssnet {
namespace {

struct Variant {
    const char* id;
    const char* name;
    const char* task;   // the pack's @task and @size
    const char* size;
    const nn::FetchFile* file;    // a fast id's is its refiner pack
    const char* base = nullptr;   // a fast id's full-size id
};
const Variant kVariants[] = {
    {"spirula-geometry-base", "Spirula base", "geometry", "base", &kGeometryBaseFile},
    {"spirula-geometry-small", "Spirula small", "geometry", "small", &kGeometrySmallFile},
    {"spirula-masks-base", "Spirula mask base", "masks", "base", &kMasksBaseFile},
    {"spirula-masks-small", "Spirula mask small", "masks", "small", &kMasksSmallFile},
    {"spirula-geometry-base-fast", "Spirula base, fast", "geometry", "base",
     &kGeometryBaseRefinerFile, "spirula-geometry-base"},
    {"spirula-geometry-small-fast", "Spirula small, fast", "geometry", "small",
     &kGeometrySmallRefinerFile, "spirula-geometry-small"},
    {"spirula-masks-base-fast", "Spirula mask base, fast", "masks", "base",
     &kMasksBaseRefinerFile, "spirula-masks-base"},
    {"spirula-masks-small-fast", "Spirula mask small, fast", "masks", "small",
     &kMasksSmallRefinerFile, "spirula-masks-small"},
};

// Earlier releases, still recognized in a file chosen for their id.
const nn::KnownWeights kEarlier[] = {
    {"spirula-geometry-base", "d66faa3f1b306381265f27283eac7a00e825230570d3cdbc5ea4a3f487bc0fd8",
     "https://github.com/harry7557558/spirula-vision-models/releases/download/v2026.12.25/"
     "geometry-base.sswp"},
    {"spirula-masks-small", "ea1531ae7fdeb9a3ec994158cf9cc5216b2b4ca0c0a7740d4e43802f758d1551",
     "https://github.com/harry7557558/spirula-vision-models/releases/download/v2026.12.25/"
     "masks-small.sswp"},
    {"spirula-geometry-base", "a31e9b75d768f1090abd5570541ca3a6339dde5b7a6e9ba75f4b01a120054dd8",
     "https://github.com/harry7557558/spirula-vision-models/releases/download/v2026.12.15/"
     "geometry-base.sswp"},
    {"spirula-masks-small", "3f1e9b65abfbe493df284b7079071b42ca46851c9228e402eda47d84f874ccb1",
     "https://github.com/harry7557558/spirula-vision-models/releases/download/v2026.12.15/"
     "masks-small.sswp"},
};

const Variant* find(const std::string& id) {
    for (const Variant& v : kVariants)
        if (id == v.id) return &v;
    return nullptr;
}

const char* task_name(Task t) { return t == Task::Geometry ? "geometry" : "masks"; }

}  // namespace

bool is_model_id(const std::string& id) { return find(id) != nullptr; }

bool is_fast_id(const std::string& id) {
    const Variant* v = find(id);
    return v && v->base;
}

const char* base_id(const std::string& id) {
    const Variant* v = find(id);
    return v ? v->base : nullptr;
}

std::string model_id_list() {
    std::string s;
    for (const Variant& v : kVariants) s += (s.empty() ? "" : ", ") + std::string(v.id);
    return s;
}

std::string model_id_list(Task task) {
    std::string s;
    for (const Variant& v : kVariants)
        if (std::string(v.task) == task_name(task))
            s += (s.empty() ? "" : ", ") + std::string(v.id);
    return s;
}

const char* model_name(const std::string& id) {
    const Variant* v = find(id);
    return v ? v->name : "Spirula model";
}

const nn::FetchFile* download(const std::string& id) {
    const Variant* v = find(id);
    return v ? v->file : nullptr;
}

const nn::KnownWeights* known_weights(size_t& n) {
    static const std::vector<nn::KnownWeights> k = [] {
        std::vector<nn::KnownWeights> v;
        for (const Variant& s : kVariants) v.push_back({s.id, s.file->sha256, s.file->url});
        v.insert(v.end(), std::begin(kEarlier), std::end(kEarlier));
        return v;
    }();
    n = k.size();
    return k.data();
}

nn::WeightsIdentity identify(const std::string& path) {
    nn::WeightsIdentity out;
    try {
        const nn::WeightFormat format = nn::weight_format(path);
        if (format != nn::WeightFormat::Pack) {
            out.what = nn::wrong_format(format, "Spirula models are read from .sswp packs");
            return out;
        }
        const nn::WeightPack pack(path);
        const std::string task = pack.meta("task"), size = pack.meta("size");
        const bool refiner = !pack.meta("refiner").empty();
        out.family = true;
        for (const Variant& v : kVariants)
            if (task == v.task && size == v.size && refiner == (v.base != nullptr))
                out.ids = {v.id};
        if (out.ids.empty())
            out.what = "a Spirula " + task + " model of size '" + size +
                       "', which no model id names";
    } catch (const std::exception& e) {
        out.what = e.what();
    }
    return out;
}

std::string resolve_model(const std::string& id_or_path) {
    if (const Variant* v = find(id_or_path); v && v->base) {
        resolve_model(v->base);
        return nn::ensure_file(*v->file, "ssnet");
    }
    if (const Variant* v = find(id_or_path)) {
        size_t n = 0;
        const nn::KnownWeights* known = known_weights(n);
        const std::string own = nn::chosen_weights(v->id, identify, known, n, "ssnet");
        return own.empty() ? nn::ensure_file(*v->file, "ssnet") : own;
    }
    std::error_code ec;
    NN_CHECK(std::filesystem::exists(id_or_path, ec),
             "'%s' is neither a known model id (%s) nor a file that exists",
             id_or_path.c_str(), model_id_list().c_str());
    return id_or_path;
}

std::string resolve_base(const std::string& refiner_path) {
    if (find(refiner_path) || nn::weight_format(refiner_path) != nn::WeightFormat::Pack)
        return {};
    const nn::WeightPack pack(refiner_path);
    if (pack.meta("refiner").empty()) return {};
    const std::string task = pack.meta("task"), size = pack.meta("size");
    for (const Variant& v : kVariants)
        if (!v.base && task == v.task && size == v.size) return resolve_model(v.id);
    nn::fail("'%s' refines a %s model of size '%s', which no model id names",
             refiner_path.c_str(), task.c_str(), size.c_str());
}

bool is_task(const std::string& id_or_path, Task task) {
    if (const Variant* v = find(id_or_path)) return std::string(v->task) == task_name(task);
    try {
        std::error_code ec;
        if (id_or_path.empty() || !std::filesystem::is_regular_file(id_or_path, ec) ||
            nn::weight_format(id_or_path) != nn::WeightFormat::Pack)
            return false;
        return nn::WeightPack(id_or_path).meta("task") == task_name(task);
    } catch (const std::exception&) {
        return false;
    }
}

}  // namespace ssnet
