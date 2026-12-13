#include "metric3d/model/Variants.h"

#include "nn/core/Error.h"
#include "nn/io/Onnx.h"
#include "nn/io/TorchCheckpoint.h"

#include <exception>
#include <filesystem>

namespace fs = std::filesystem;

namespace metric3d {
namespace {

struct Variant {
    const char* id;
    const char* name;
    int width;
};
const Variant kVariants[] = {
    {"metric3d-vit-small", "Metric3D v2 ViT-S", 384},
    {"metric3d-vit-large", "Metric3D v2 ViT-L", 1024},
    {"metric3d-vit-giant2", "Metric3D v2 ViT-giant2", 1536},
};

// SHA-256 as each file is published (the LFS object id). For giant2's ONNX
// exports this is the graph file the user picks, not its `.onnx_data`.
const nn::KnownWeights kKnown[] = {
    {"metric3d-vit-small", "4afcc0893dbb3c0c63e270f8bb24bfa63ccf2dc68ab9c0c3601fdae4f0aafd9b",
     "onnx-community/metric3d-vit-small model_fp16.onnx"},
    {"metric3d-vit-small", "674a665052f01bb2b64687200182f3380f0a462f4b6ef2e51fefd06c84d8ee75",
     "onnx-community/metric3d-vit-small model.onnx"},
    {"metric3d-vit-large", "bede661725a7e1808f2cd69d07f3d2a6e5b011a1bde4128e5df9d21232224d8e",
     "onnx-community/metric3d-vit-large model_fp16.onnx"},
    {"metric3d-vit-large", "ff807ca7bd2be264e2b44084987f0f4f27c0ffb3938174ba1f5558b8dbb279a6",
     "onnx-community/metric3d-vit-large model.onnx"},
    {"metric3d-vit-giant2", "8ae9cb119397b42dedede351ea648d3cfcb26b6fa7d2eb537d43508c7fe4f72e",
     "onnx-community/metric3d-vit-giant2 model_fp16.onnx"},
    {"metric3d-vit-giant2", "e988a4ab771baf6a1b604f738eda1300afb76f8cc3540109a6f605bb68b47dbe",
     "onnx-community/metric3d-vit-giant2 model.onnx"},
    {"metric3d-vit-small", "b34b2a2be9148054991cef7e417930e1320602ba7bc503b0ee4e7888543728f6",
     "JUGGHM/Metric3D metric_depth_vit_small_800k.pth"},
    {"metric3d-vit-large", "15328ffc42b528b95f188687418f6f03b3f123eb34ccdbd686c112abbea6d972",
     "JUGGHM/Metric3D metric_depth_vit_large_800k.pth"},
    {"metric3d-vit-giant2", "22d64c4dec098fa56eb17b6f22b1fb7d16b4742c66a9c8ee73e7dae61c0d2a1b",
     "JUGGHM/Metric3D metric_depth_vit_giant2_800k.pth"},
};

const Variant* find(const std::string& id) {
    for (const Variant& v : kVariants)
        if (id == v.id) return &v;
    return nullptr;
}

nn::WeightsIdentity by_width(int width) {
    nn::WeightsIdentity out;
    out.family = true;
    for (const Variant& v : kVariants)
        if (v.width == width) out.ids = {v.id};
    if (out.ids.empty())
        out.what = "Metric3D at width " + std::to_string(width) +
                   ", which is not one of the variants this port runs";
    return out;
}

}  // namespace

bool is_model_id(const std::string& id) { return find(id) != nullptr; }

std::string model_id_list() {
    std::string s;
    for (const Variant& v : kVariants) s += (s.empty() ? "" : ", ") + std::string(v.id);
    return s;
}

const char* model_name(const std::string& id) {
    const Variant* v = find(id);
    return v ? v->name : "Metric3D v2";
}

const nn::KnownWeights* known_weights(size_t& n) {
    n = sizeof kKnown / sizeof kKnown[0];
    return kKnown;
}

nn::WeightsIdentity identify(const std::string& path) {
    nn::WeightsIdentity out;
    try {
        const nn::WeightFormat format = nn::weight_format(path);
        if (format == nn::WeightFormat::Torch || format == nn::WeightFormat::Safetensors) {
            const nn::TorchCheckpoint f(path);
            const char* pe = "depth_model.encoder.patch_embed.proj.weight";
            if (!f.has(pe) || !f.has("depth_model.decoder.depth_regressor.2.weight")) {
                out.what = "not a Metric3D v2 checkpoint";
                return out;
            }
            return by_width((int)f.entry(pe).shape.at(0));
        }
        if (format == nn::WeightFormat::Onnx) {
            const nn::OnnxFile g = nn::read_onnx_structure(path);
            const nn::OnnxTensor* pe = g.find("meta_arch.depth_model.encoder.patch_embed.proj.weight");
            if (!pe || pe->shape.empty()) {
                out.what = "not a Metric3D v2 ONNX export";
                return out;
            }
            std::error_code ec;
            for (const std::string& payload : g.external_files)
                if (!fs::is_regular_file(payload, ec)) {
                    out.family = true;
                    out.what = "its weights file " + fs::path(payload).filename().string() +
                               " is not beside it";
                    return out;
                }
            return by_width((int)pe->shape[0]);
        }
        out.what = nn::wrong_format(format, "Metric3D is read from .pth, .safetensors or .onnx");
    } catch (const std::exception& e) {
        out.what = e.what();
    }
    return out;
}

std::string resolve_model(const std::string& id_or_path) {
    if (is_model_id(id_or_path)) {
        const std::string path = nn::own_weights(id_or_path);
        size_t n = 0;
        const nn::KnownWeights* known = known_weights(n);
        nn::check_own_weights(id_or_path, path, identify(path), known, n, "metric3d");
        return path;
    }
    std::error_code ec;
    NN_CHECK(fs::exists(id_or_path, ec),
             "'%s' is neither a known model id (%s) nor a file that exists",
             id_or_path.c_str(), model_id_list().c_str());
    return id_or_path;
}

}  // namespace metric3d
