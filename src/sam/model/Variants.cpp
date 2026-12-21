#include "sam/model/Variants.h"

#include "nn/io/TorchCheckpoint.h"
#include "sam/model/Hparams.h"

#include <algorithm>
#include <cstdint>
#include <exception>
#include <fstream>

namespace sam {
namespace {

const char* const kIds[] = {"sam3-q4_0", "sam3-f16"};

// sam3.cpp's conversions and facebook/sam3's sam3.pt, by LFS id.
const nn::KnownWeights kKnown[] = {
    {"sam3-q4_0", "5dafc790c8493319f542f575e718084f4e0a452fd7e483c64853d33ffe3f1889",
     "sam3.cpp sam3-q4_0.ggml"},
    {"sam3-q4_0", "90bcb63909a82cbe1c694f648df97121ad2da759d311677ec0ac05f6d426eab2",
     "sam3.cpp sam3-q4_1.ggml"},
    {"sam3-q4_0", "c79474957db14899efc4fe2f20d6dc03c056e1126a39cee609bbfe14f9f69f77",
     "sam3.cpp sam3-q8_0.ggml"},
    {"sam3-f16", "1c8cef822a6f0f0908c8e7c51139c1061a842ebfbc88e8b0bb1d8e342ec50f8e",
     "sam3.cpp sam3-f16.ggml"},
    {"sam3-f16", "24ae10151d7b81b909b2eabba4f8642db5f50e8f931a3277d98a59c630879f7c",
     "sam3.cpp sam3-f32.ggml"},
    {"sam3-f16", "9999e2341ceef5e136daa386eecb55cb414446a00ac2b55eb2dfd2f7c3cf8c9e",
     "facebook/sam3 sam3.pt"},
};

// The f16 files the app downloads, by LFS id.
const nn::KnownWeights kSam2Known[] = {
    {"sam2.1-tiny", "98ea059bb39bcf42a3109ee14ab3d25650adb737e896362716e2737d7833ae95",
     "sam3.cpp sam2.1_hiera_tiny_f16.ggml"},
    {"sam2.1-small", "acae059dd766240b072d0a3a062df3df1de06ddfd9f0b904593bdfd4b2222a93",
     "sam3.cpp sam2.1_hiera_small_f16.ggml"},
    {"sam2.1-base-plus", "a54f43aaeb42bb226c7fdaef5fd36b25b8dca7b374ec3ae2e5aae2395edd94c8",
     "sam3.cpp sam2.1_hiera_base_plus_f16.ggml"},
    {"sam2.1-large", "db302b5854ca86dc1b5af4a7de55a1b5827f81ca05325805eddb545ace7db74b",
     "sam3.cpp sam2.1_hiera_large_f16.ggml"},
};

// The ggml header up to the field identify() needs: magic, version, ftype,
// tensor count, then the SAM 3 hparams, whose last is visual_only.
nn::WeightsIdentity identify_ggml(const std::string& path) {
    nn::WeightsIdentity out;
    std::ifstream in(path, std::ios::binary);
    int32_t head[4] = {};
    in.read(reinterpret_cast<char*>(head), sizeof head);
    const uint32_t magic = (uint32_t)head[0];
    if (magic == kSam2Magic) {
        out.what = "a SAM 2 checkpoint, not SAM 3";
        return out;
    }
    out.family = magic == kSam3Magic;
    if (!out.family || !in) {
        out.what = "not a SAM 3 checkpoint";
        return out;
    }
    if (head[1] != kSam3FileVersion) {
        out.what = "a sam3.cpp file of format version " + std::to_string(head[1]) +
                   ", which this build does not read";
        return out;
    }
    // 7 ViT fields, n_global_attn and its indices, 26 more, then visual_only.
    int32_t v[8] = {};
    in.read(reinterpret_cast<char*>(v), sizeof v);
    const int32_t n_global = v[7];
    if (!in || n_global < 0 || n_global > 8) {
        out.what = "a damaged SAM 3 header";
        return out;
    }
    in.seekg((std::streamoff)(4 * (n_global + 26)), std::ios::cur);
    int32_t visual_only = 0;
    in.read(reinterpret_cast<char*>(&visual_only), 4);
    if (!in) {
        out.what = "a damaged SAM 3 header";
        return out;
    }
    if (visual_only) {
        out.what = "a visual-only SAM 3, which reads no text prompts";
        return out;
    }
    const FileDType ftype = (FileDType)head[2];
    out.ids = {ftype == FileDType::F32 || ftype == FileDType::F16 ? "sam3-f16" : "sam3-q4_0"};
    return out;
}

}  // namespace

bool is_model_id(const std::string& id) {
    for (const char* k : kIds)
        if (id == k) return true;
    return false;
}

std::string model_id_list() { return "sam3-q4_0, sam3-f16"; }

const nn::KnownWeights* known_weights(size_t& n) {
    n = sizeof kKnown / sizeof kKnown[0];
    return kKnown;
}

nn::WeightsIdentity identify(const std::string& path) {
    nn::WeightsIdentity out;
    try {
        const nn::WeightFormat format = nn::weight_format(path);
        if (format == nn::WeightFormat::Ggml) return identify_ggml(path);
        if (format == nn::WeightFormat::Torch || format == nn::WeightFormat::Safetensors) {
            const nn::TorchCheckpoint f(path);
            if (f.has("detector.backbone.vision_backbone.trunk.patch_embed.proj.weight")) {
                out.family = true;
                if (f.has("detector.backbone.language_backbone.encoder.token_embedding.weight"))
                    out.ids = {"sam3-f16"};
                else
                    out.what = "a visual-only SAM 3, which reads no text prompts";
                return out;
            }
            for (const std::string& n : f.names())
                if (n.compare(0, 15, "detector_model.") == 0) {
                    out.family = true;
                    out.what = "SAM 3's Transformers export; choose the sam3.pt beside it";
                    return out;
                }
            out.what = "not a SAM 3 checkpoint";
            return out;
        }
        out.what = nn::wrong_format(format, "SAM 3 is read from sam3.pt or a sam3.cpp .ggml");
    } catch (const std::exception& e) {
        out.what = e.what();
    }
    return out;
}

std::string resolve_model(const std::string& id_or_path) {
    if (!is_model_id(id_or_path)) return id_or_path;
    const std::string path = nn::own_weights(id_or_path);
    size_t n = 0;
    const nn::KnownWeights* known = known_weights(n);
    nn::check_own_weights(id_or_path, path, identify(path), known, n, "sam");
    return path;
}

const nn::KnownWeights* sam2_known_weights(size_t& n) {
    n = sizeof kSam2Known / sizeof kSam2Known[0];
    return kSam2Known;
}

nn::WeightsIdentity identify_sam2(const std::string& path) {
    nn::WeightsIdentity out;
    const nn::WeightFormat format = nn::weight_format(path);
    if (format != nn::WeightFormat::Ggml) {
        out.what = nn::wrong_format(format, "SAM 2.1 is read from a sam3.cpp .ggml");
        return out;
    }
    // magic, version, ftype, tensors, img_size, backbone, embed dim, heads,
    // stage count, then the blocks per stage.
    int32_t h[13] = {};
    std::ifstream in(path, std::ios::binary);
    in.read(reinterpret_cast<char*>(h), sizeof h);
    if ((uint32_t)h[0] == kSam3Magic) {
        out.what = "a SAM 3 checkpoint, not SAM 2.1";
        return out;
    }
    out.family = true;
    if (!in || h[1] != kSam2FileVersion || h[5] != 1) {
        out.what = "a sam3.cpp SAM 2 file this build does not read";
        return out;
    }
    struct Trunk { int32_t dim, stages[4]; const char* id; };
    static const Trunk kTrunks[] = {
        {96, {1, 2, 7, 2}, "sam2.1-tiny"},
        {96, {1, 2, 11, 2}, "sam2.1-small"},
        {112, {2, 3, 16, 3}, "sam2.1-base-plus"},
        {144, {2, 6, 36, 4}, "sam2.1-large"},
    };
    for (const Trunk& t : kTrunks)
        if (h[6] == t.dim && h[8] == 4 && std::equal(t.stages, t.stages + 4, h + 9))
            out.ids = {t.id};
    if (out.ids.empty()) out.what = "a SAM 2 on a Hiera trunk this build does not offer";
    return out;
}

}  // namespace sam
