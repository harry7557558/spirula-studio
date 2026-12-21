#include "aliked/model/Fetch.h"

#include "nn/core/Error.h"
#include "nn/io/Fetch.h"
#include "nn/io/Onnx.h"

#include <exception>
#include <filesystem>
#include <vector>

namespace fs = std::filesystem;

namespace aliked {
namespace {

// The same URL / filename / SHA-256 triples COLMAP carries in
// src/colmap/feature/resources.h. Keep them identical: the point of fetching
// from COLMAP's release is that a parity run compares implementations, not
// checkpoints.
const ModelSource kSources[] = {
    {"aliked-n16rot",
     {"aliked-n16rot.onnx",
      "https://github.com/colmap/colmap/releases/download/3.13.0/aliked-n16rot.onnx",
      "39c423d0a6f03d39ec89d3d1d61853765c2fb6a8b8381376c703e5758778a547", 2997054ull}},
    {"aliked-n32",
     {"aliked-n32.onnx",
      "https://github.com/colmap/colmap/releases/download/3.13.0/aliked-n32.onnx",
      "a077728a02d2de1a775c66df6de8cfeb7c6b51ca57572c64c680131c988c8b3c", 4205634ull}},
    {"aliked-lightglue",
     {"aliked-lightglue.onnx",
      "https://github.com/colmap/colmap/releases/download/3.13.0/aliked-lightglue.onnx",
      "b9a5de7204648b18a8cf5dcac819f9d30de1a5961ef03756803c8b86c2dceb8d",
      45804950ull}},
};

}  // namespace

const ModelSource* find_model_source(const std::string& id) {
    for (const ModelSource& s : kSources)
        if (id == s.id) return &s;
    return nullptr;
}

std::string model_cache_path(const ModelSource& src) {
    return nn::cached_path(src.onnx);
}

std::string sha256_file(const std::string& path) {
    return nn::sha256_file(path);
}

const nn::KnownWeights* known_weights(size_t& n) {
    static const std::vector<nn::KnownWeights> k = [] {
        std::vector<nn::KnownWeights> v;
        for (const ModelSource& s : kSources) v.push_back({s.id, s.onnx.sha256, s.onnx.url});
        return v;
    }();
    n = k.size();
    return k.data();
}

nn::WeightsIdentity identify(const std::string& path) {
    nn::WeightsIdentity out;
    try {
        const nn::WeightFormat format = nn::weight_format(path);
        if (format != nn::WeightFormat::Onnx) {
            out.what = nn::wrong_format(format, "ALIKED and its LightGlue are read from ONNX");
            return out;
        }
        const nn::OnnxFile f = nn::read_onnx_structure(path);
        if (const nn::OnnxTensor* agg = f.find("desc_head.agg_weights")) {
            out.family = true;
            // The descriptor head's sample count: 16 or 32.
            const int64_t m = agg->shape.empty() ? 0 : agg->shape[0];
            if (m == 16) out.ids = {"aliked-n16rot"};
            else if (m == 32) out.ids = {"aliked-n32"};
            else out.what = "an ALIKED with " + std::to_string(m) + " descriptor samples";
            return out;
        }
        const auto linears = f.linearWeights();
        const auto proj = linears.find("input_proj");
        if (proj != linears.end() && f.find(proj->second)) {
            out.family = true;
            const int64_t width = f.find(proj->second)->shape.at(0);
            if (width == 128) out.ids = {"aliked-lightglue"};
            else out.what = "a LightGlue for " + std::to_string(width) +
                            "-wide descriptors; ALIKED's are 128 wide";
            return out;
        }
        out.what = "not an ALIKED or LightGlue checkpoint";
    } catch (const std::exception& e) {
        out.what = e.what();
    }
    return out;
}

std::string ensure_model(const ModelSource& src) {
    size_t n = 0;
    const nn::KnownWeights* known = known_weights(n);
    const std::string own = nn::chosen_weights(src.id, identify, known, n, "aliked");
    return own.empty() ? nn::ensure_file(src.onnx, "aliked") : own;
}

std::string resolve_model(const std::string& id_or_path) {
    if (const ModelSource* src = find_model_source(id_or_path)) return ensure_model(*src);

    std::error_code ec;
    NN_CHECK(fs::exists(id_or_path, ec),
             "'%s' is neither a known model id (aliked-n16rot, aliked-n32, "
             "aliked-lightglue) nor a file that exists",
             id_or_path.c_str());
    return id_or_path;
}

}  // namespace aliked
