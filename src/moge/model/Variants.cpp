#include "moge/model/Variants.h"

#include "nn/core/Error.h"
#include "nn/io/Onnx.h"
#include "nn/io/TorchCheckpoint.h"

#include <exception>
#include <filesystem>

namespace fs = std::filesystem;

namespace moge {
namespace {

struct Variant {
    const char* id;
    const char* name;
    int width;       // the DINOv2 encoder's
    bool refiner;    // MoGe-3
};
const Variant kVariants[] = {
    {"moge2-vits", "MoGe-2 ViT-S", 384, false},
    {"moge2-vitb", "MoGe-2 ViT-B", 768, false},
    {"moge2-vitl", "MoGe-2 ViT-L", 1024, false},
    {"moge3-vitl", "MoGe-3 ViT-L", 1024, true},
};

// SHA-256 as each file is published (the LFS object id).
const nn::KnownWeights kKnown[] = {
    {"moge2-vits", "24eacb5dc7a2c54c7bc98f7de085ffbed79ad006ea5b664c2c2cdc02ff3a52f0",
     "Ruicheng/moge-2-vits-normal-onnx"},
    {"moge2-vitb", "bbf14e07a30f11e69d36ab861590123f5598ababcbc8946a063eb4a966f35a21",
     "Ruicheng/moge-2-vitb-normal-onnx"},
    {"moge2-vitl", "afbc4ccc3450298f3afb35b90f015f4c4f552dea21dc6470d5f7b78b77e2d751",
     "Ruicheng/moge-2-vitl-normal-onnx"},
    {"moge2-vits", "79a16621928c2bf0ed04659218c55c01075e950507f40bb3332fb4c873d3e1dc",
     "microsoft/moge-2-vits-normal"},
    {"moge2-vitb", "16b8110e86d5dc5a849db120ca96ef3a223fd30b0c9146d1d81db504073da5f6",
     "microsoft/moge-2-vitb-normal"},
    {"moge2-vitl", "280741fd09bc3f403ccff9967784c2a391b52d2c0742ae3efdb21d9f90cc1a01",
     "microsoft/moge-2-vitl-normal"},
    {"moge3-vitl", "9b41b7b9f65ad80aab7ad686f5e9cc0d1fd33f1964022618dfbcd52fc1fb7925",
     "microsoft/moge-3-vitl"},
    {"moge2-vitl", "cb1a692d03235671e959e81360d7b4d9f44aefadb1f852d6ca6aa17799d5e31f",
     "Comfy-Org/MoGe moge_2_vitl_normal_fp16.safetensors"},
    {"moge3-vitl", "52ad9a13037a28fd65003cae7df056c8f903f5aed2c3a5c802be0f5c74a6a7b8",
     "Comfy-Org/MoGe moge_3_vitl_fp16.safetensors"},
};

const Variant* find(const std::string& id) {
    for (const Variant& v : kVariants)
        if (id == v.id) return &v;
    return nullptr;
}

nn::WeightsIdentity by_shape(int width, bool refiner) {
    nn::WeightsIdentity out;
    out.family = true;
    for (const Variant& v : kVariants)
        if (v.width == width && v.refiner == refiner) out.ids = {v.id};
    if (out.ids.empty())
        out.what = std::string(refiner ? "MoGe-3" : "MoGe-2") + " at width " +
                   std::to_string(width) + ", which is not one of the variants this port runs";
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
    return v ? v->name : "MoGe";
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
            const char* pe = "encoder.backbone.patch_embed.proj.weight";
            if (!f.has(pe) || !f.has("points_head.output_blocks.4.weight")) {
                out.what = "not a MoGe-2 or MoGe-3 checkpoint";
                return out;
            }
            return by_shape((int)f.entry(pe).shape.at(0), f.has("refiner.input_proj.weight"));
        }
        if (format == nn::WeightFormat::Onnx) {
            const nn::OnnxFile g = nn::read_onnx_structure(path);
            bool points = false;
            for (const nn::OnnxNode& node : g.nodes)
                if (node.name.find("/points_head/") != std::string::npos) points = true;
            const nn::OnnxTensor* pe = g.find("encoder.backbone.patch_embed.proj.weight");
            if (!points || !pe || pe->shape.empty()) {
                out.what = "not a MoGe-2 ONNX export";
                return out;
            }
            return by_shape((int)pe->shape[0], false);
        }
        out.what = nn::wrong_format(format, "MoGe is read from .pt, .safetensors or .onnx");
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
        nn::check_own_weights(id_or_path, path, identify(path), known, n, "moge");
        return path;
    }
    std::error_code ec;
    NN_CHECK(fs::exists(id_or_path, ec),
             "'%s' is neither a known model id (%s) nor a file that exists",
             id_or_path.c_str(), model_id_list().c_str());
    return id_or_path;
}

}  // namespace moge
