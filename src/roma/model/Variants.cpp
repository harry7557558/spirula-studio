#include "roma/model/Variants.h"

#include "nn/core/Error.h"
#include "nn/io/TorchCheckpoint.h"
#include "roma/model/Weights.h"

#include <exception>
#include <filesystem>

namespace spirula::roma {
namespace {

// Parskatt/RoMaV2's v2.0.1 release, by GitHub's asset digest.
const nn::KnownWeights kKnown[] = {
    {kModelId, "1557dec0d21b62366465f7ff4d5fdf228cc695d0582e196ad2b80e05230828b7",
     "Parskatt/RoMaV2 romav2.0.1.pt"},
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
            out.what = nn::wrong_format(format, "RoMa v2 is read from its .pt or a safetensors copy");
            return out;
        }
        const nn::TorchCheckpoint f(path);
        if (!f.has("f.patch_embed.proj.weight") || !f.has("matcher.mv_vit.projector.weight")) {
            out.what = "not a RoMa v2 checkpoint";
            return out;
        }
        out.family = true;
        Weights::validate(f);
        out.ids = {kModelId};
    } catch (const std::exception& e) {
        out.what = e.what();
    }
    return out;
}

std::string resolve_checkpoint(const std::string& id_or_path) {
    if (id_or_path == kModelId) {
        const std::string path = nn::own_weights(kModelId);
        size_t n = 0;
        const nn::KnownWeights* known = known_weights(n);
        nn::check_own_weights(kModelId, path, identify(path), known, n, "roma");
        return path;
    }
    std::error_code ec;
    NN_CHECK(std::filesystem::is_regular_file(id_or_path, ec),
             "RoMa checkpoint '%s' is neither \"%s\" nor a file that exists",
             id_or_path.c_str(), kModelId);
    return id_or_path;
}

}  // namespace spirula::roma
