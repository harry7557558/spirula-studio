#include "flexglue/model/Variants.h"

#include "nn/core/Error.h"
#include "nn/io/TorchCheckpoint.h"

#include <exception>
#include <filesystem>

namespace flexglue {
namespace {

// The cvg/FlexGlue v0.1 release, by GitHub's asset digest.
const nn::KnownWeights kKnown[] = {
    {kModelId, "d7371f743b8cdc4adf723c2aa05b181587fe4bc177fced139697975dff790068",
     "cvg/FlexGlue flexglue.pth"},
};

}  // namespace

const nn::KnownWeights* known_weights(size_t& n) {
    n = sizeof kKnown / sizeof kKnown[0];
    return kKnown;
}

nn::WeightsIdentity identify(const std::string& path) {
    nn::WeightsIdentity out;
    try {
        const nn::WeightFormat format = nn::weight_format(path);
        if (format != nn::WeightFormat::Torch && format != nn::WeightFormat::Safetensors) {
            out.what = nn::wrong_format(format, "FlexGlue is read from its .pth or a safetensors copy");
            return out;
        }
        const nn::TorchCheckpoint f(path);
        if (f.has("extractor.backbone.downsample_layers.0.0.weight")) out.ids = {kModelId};
        else out.what = "not a FlexGlue checkpoint";
    } catch (const std::exception& e) {
        out.what = e.what();
    }
    out.family = !out.ids.empty();
    return out;
}

std::string resolve_checkpoint(const std::string& id_or_path) {
    if (id_or_path.empty() || id_or_path == kModelId) {
        const std::string path = nn::own_weights(kModelId);
        size_t n = 0;
        const nn::KnownWeights* known = known_weights(n);
        nn::check_own_weights(kModelId, path, identify(path), known, n, "flexglue");
        return path;
    }
    std::error_code ec;
    NN_CHECK(std::filesystem::is_regular_file(id_or_path, ec),
             "FlexGlue checkpoint '%s' is neither \"flexglue\" nor a file that exists",
             id_or_path.c_str());
    return id_or_path;
}

}  // namespace flexglue
