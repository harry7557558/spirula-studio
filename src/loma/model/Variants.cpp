#include "loma/model/Variants.h"

#include "nn/core/Error.h"
#include "nn/io/TorchCheckpoint.h"

#include <cmath>
#include <cstring>
#include <exception>
#include <filesystem>
#include <map>

namespace fs = std::filesystem;

namespace loma {
namespace {

struct Variant {
    const char* id;
    const char* name;
    Role role;
};
const Variant kVariants[] = {
    {"loma-dad", "LoMa DaD detector", Role::Detector},
    {"loma-dedode-b", "LoMa DeDoDe-B descriptor", Role::Descriptor},
    {"loma-dedode-g", "LoMa DeDoDe-G descriptor", Role::Descriptor},
    {"loma-b128", "LoMa-B128 matcher", Role::Matcher},
    {"loma-b", "LoMa-B matcher", Role::Matcher},
    {"loma-r", "LoMa-R matcher", Role::Matcher},
    {"loma-l", "LoMa-L matcher", Role::Matcher},
    {"loma-g", "LoMa-G matcher", Role::Matcher},
};

// The davnords/storage "loma" release, by GitHub's asset digest. A bundle is
// listed once under every id it serves.
#define SS_LOMA_BUNDLE(m, d, sha, file) \
    {m, sha, file}, {"loma-dad", sha, file}, {d, sha, file}
const nn::KnownWeights kKnown[] = {
    {"loma-dad", "b6af99c5e730034ac9b675d1ebe05d0679af4569a3c26f10a6a50f91e02dc512",
     "loma_detector.onnx"},
    {"loma-dedode-b", "82660a364299013618fe649092ebc4f617559f6a77e1ab5a3412be62a47ddc2d",
     "loma_descriptor_dedode_b.onnx"},
    {"loma-dedode-g", "5a7b9eaf7425d4513c5d7feae86080bae7ed3aceae7fb1b9f059d0752e2ad564",
     "loma_descriptor_dedode_g.onnx"},
    {"loma-dedode-g", "679b3ead5385b2bf0424548ed027edd48f96eb8b7cddcb42344e899cf0d97e7b",
     "loma_descriptor_dedode_g_bf16.onnx"},
    {"loma-dedode-g", "9b86cd556de13609e8cf4baf43567e5f518b2ca6e1cd8e3a99a1023410342c2d",
     "commercial_loma_descriptor_G.pt"},
    {"loma-b", "ba5a2773b29cace19f1240e14e5a080cca3eaf9f69a7adb829a1d470557001c7",
     "loma_matcher_B.onnx"},
    {"loma-b", "e61751cdbac6f305efa0d5b2ddc8f8c8e095b1b7196bfac3ed8d4e29b007f625",
     "loma_matcher_B_bf16.onnx"},
    {"loma-b128", "e71ad490d13713374433a7ef99a7b4f4877d09338e40f347b7e64cc90150ee16",
     "loma_matcher_B128.onnx"},
    {"loma-b128", "7dec0563c0955400a7bef18ba0c62a70772c9c5c3bf2734372c32de5f1876c32",
     "loma_matcher_B128_bf16.onnx"},
    {"loma-r", "6c55247068568861d983b6005d9c401a4c62b8f8ea75d1a6925f13b0211407b5",
     "loma_matcher_R.onnx"},
    {"loma-r", "172d214a91e5c12126acc7c7c66804c22ec47b9a8fc572b10ba9711714386e43",
     "loma_matcher_R_bf16.onnx"},
    {"loma-l", "918da5427f37c3d9e05264a58a4d05729f87d459c3d5d69add7ce72eeacea66d",
     "loma_matcher_L.onnx"},
    {"loma-l", "bab859300bbec88af30705021356f526a374d48ac7917b135d979686ade0ed23",
     "loma_matcher_L_bf16.onnx"},
    {"loma-g", "62134cde779ed1031982c13c2c1952ed14856d715e97072364821a91f6276cf9",
     "loma_matcher_G.onnx"},
    {"loma-g", "2d21420e1e0e3bcd085cd9a7d33be1f990e820d6b13ffbbddc73d9d04713b6c6",
     "loma_matcher_G_bf16.onnx"},
    SS_LOMA_BUNDLE("loma-b128", "loma-dedode-b",
                   "b509cb295b543e6eae37dea76185e805c4e87ff7e35e0a84cad301be1b5984fc",
                   "loma_B128.pth"),
    SS_LOMA_BUNDLE("loma-b", "loma-dedode-g",
                   "3a38824391e22b33bb3e10377c7736243fd8a2fbf1561446e7e133e497c35758",
                   "loma_B.pt"),
    SS_LOMA_BUNDLE("loma-b", "loma-dedode-g",
                   "aa7a11127734de4d52334edb3a9daf697441fcb572f83132be859f1d9cd1dc8a",
                   "commercial_loma_B.pt"),
    SS_LOMA_BUNDLE("loma-r", "loma-dedode-g",
                   "ade1379fb52143da65c36730f24b69eaa49618bb277890c6d2a0fb1630d33d67",
                   "loma_R.pth"),
    SS_LOMA_BUNDLE("loma-l", "loma-dedode-g",
                   "d0ae981176d935c5fec0dabe48334fb841c7d6348ae609560d1aae79628e12b9",
                   "loma_L.pth"),
    SS_LOMA_BUNDLE("loma-l", "loma-dedode-g",
                   "1aa406eb912ca8541c7bfdf67a8a928fd34e49d7d96d2821ac9f13f9b3312497",
                   "commercial_loma_L.pt"),
    SS_LOMA_BUNDLE("loma-g", "loma-dedode-g",
                   "9d925dc9861fb8e52489a1d2d2354780d5d38e34cbe0c6b10830d0ebe6055941",
                   "loma_G.pth"),
    SS_LOMA_BUNDLE("loma-g", "loma-dedode-g",
                   "19011672677fac782692038b8c3ef5307f38028d510537b391abdb4a3df638d7",
                   "commercial_loma_G.pt"),
};
#undef SS_LOMA_BUNDLE

const Variant* find(const std::string& id) {
    for (const Variant& v : kVariants)
        if (id == v.id) return &v;
    return nullptr;
}

const char* const kDet = "_detector.";
const char* const kDesc = "_descriptor.";

bool starts_with(const std::string& s, const std::string& p) {
    return s.compare(0, p.size(), p) == 0;
}

// The matcher ids a [3*d, d] Wqkv, `layers` of them and an input projection
// from `input` (0 for none) can be. B and R share every shape.
std::vector<std::string> matcher_ids(int64_t embed, int layers, int64_t input,
                                     std::string& what) {
    if (embed == 256 && layers == 9 && input == 128) return {"loma-b128"};
    if (embed == 256 && layers == 9 && input == 0) return {"loma-b", "loma-r"};
    if (embed == 512 && input == 0) return {"loma-l"};
    if (embed == 1024 && input == 0) return {"loma-g"};
    what = "a LoMa matcher at width " + std::to_string(embed) + " with " +
           std::to_string(layers) + " layers" +
           (input ? ", reading " + std::to_string(input) + "-D descriptors" : "") +
           ", which is not one of the variants this port runs";
    return {};
}

// Names in a bundle -> names in the matching ONNX export.
std::string onnx_name(const std::string& key, Role role) {
    if (role == Role::Detector) return "det." + key.substr(std::strlen(kDet));
    if (role == Role::Descriptor) return "desc." + key.substr(std::strlen(kDesc));
    return "model." + key;
}

bool in_role(const std::string& key, Role role) {
    if (role == Role::Detector) return starts_with(key, kDet);
    if (role == Role::Descriptor) return starts_with(key, kDesc);
    return !starts_with(key, kDet) && !starts_with(key, kDesc);
}

// Conv -> BatchNorm pairs sit at consecutive Sequential indices ("layers.4",
// "layers.5"), the way the export folded them; torch's default eps.
void fold_batchnorm(std::map<std::string, nn::OnnxTensor>& t, const char* path) {
    constexpr double kEps = 1e-5;
    std::vector<std::string> bns;
    for (const auto& kv : t) {
        const std::string& k = kv.first;
        const std::string s = ".running_mean";
        if (k.size() > s.size() && k.compare(k.size() - s.size(), s.size(), s) == 0)
            bns.push_back(k.substr(0, k.size() - s.size()));
    }
    for (const std::string& bn : bns) {
        const size_t dot = bn.rfind('.');
        const int idx = std::atoi(bn.c_str() + dot + 1);
        NN_CHECK(dot != std::string::npos && idx > 0, "'%s': BatchNorm '%s' follows no conv",
                 path, bn.c_str());
        const std::string conv = bn.substr(0, dot + 1) + std::to_string(idx - 1);
        auto w = t.find(conv + ".weight");
        NN_CHECK(w != t.end() && w->second.shape.size() == 4,
                 "'%s': BatchNorm '%s' follows no conv", path, bn.c_str());
        const nn::OnnxTensor& g = t.at(bn + ".weight");
        const nn::OnnxTensor& b = t.at(bn + ".bias");
        const nn::OnnxTensor& m = t.at(bn + ".running_mean");
        const nn::OnnxTensor& v = t.at(bn + ".running_var");
        const int64_t out = w->second.shape[0];
        NN_CHECK(out > 0 && w->second.data.size() % (size_t)out == 0,
                 "'%s': conv '%s' has no output channels", path, conv.c_str());
        for (const nn::OnnxTensor* a : {&g, &b, &m, &v})
            NN_CHECK((int64_t)a->data.size() == out,
                     "'%s': BatchNorm '%s' is %zu wide, its conv %lld", path, bn.c_str(),
                     a->data.size(), (long long)out);
        nn::OnnxTensor& bias = t[conv + ".bias"];
        if (bias.data.empty()) {
            bias.name = conv + ".bias";
            bias.shape = {out};
            bias.data.assign((size_t)out, 0.0f);
        }
        NN_CHECK((int64_t)bias.data.size() == out, "'%s': bias of '%s' is %zu wide, not %lld",
                 path, conv.c_str(), bias.data.size(), (long long)out);
        const size_t per = w->second.data.size() / (size_t)out;
        for (int64_t o = 0; o < out; ++o) {
            const double s = g.data[(size_t)o] / std::sqrt((double)v.data[(size_t)o] + kEps);
            for (size_t i = 0; i < per; ++i)
                w->second.data[(size_t)o * per + i] =
                    (float)(w->second.data[(size_t)o * per + i] * s);
            bias.data[(size_t)o] =
                (float)((bias.data[(size_t)o] - m.data[(size_t)o]) * s + b.data[(size_t)o]);
        }
        for (const char* p : {".weight", ".bias", ".running_mean", ".running_var",
                              ".num_batches_tracked"})
            t.erase(bn + p);
    }
}

nn::WeightsIdentity identify_torch(const std::string& path) {
    nn::WeightsIdentity out;
    const nn::TorchCheckpoint f(path);
    const char* wqkv = "transformers.0.self_attn.Wqkv.weight";
    const bool det = f.has(std::string(kDet) + "encoder.layers.0.weight");
    const bool desc_b = f.has(std::string(kDesc) + "encoder.layers.0.weight");
    const bool desc_g = f.has(std::string(kDesc) + "encoder.vgg.layers.0.weight");
    if (f.has(wqkv)) {
        out.family = true;
        int layers = 0;
        while (f.has("transformers." + std::to_string(layers) + ".self_attn.Wqkv.weight"))
            ++layers;
        const int64_t input =
            f.has("input_proj.weight") ? f.entry("input_proj.weight").shape.at(1) : 0;
        out.ids = matcher_ids(f.entry(wqkv).shape.at(1), layers, input, out.what);
        if (out.ids.empty()) return out;
    }
    if (det) out.ids.push_back("loma-dad");
    if (desc_b) out.ids.push_back("loma-dedode-b");
    if (desc_g) out.ids.push_back("loma-dedode-g");
    out.family |= det || desc_b || desc_g;
    if (!out.family) out.what = "not a LoMa checkpoint";
    return out;
}

nn::WeightsIdentity identify_onnx(const std::string& path) {
    nn::WeightsIdentity out;
    const nn::OnnxFile g = nn::read_onnx_structure(path);
    if (const nn::OnnxTensor* q = g.find("model.transformers.0.self_attn.Wqkv.weight")) {
        out.family = true;
        int layers = 0;
        while (g.find("model.transformers." + std::to_string(layers) + ".self_attn.Wqkv.weight"))
            ++layers;
        const nn::OnnxTensor* ip = g.find("model.input_proj.weight");
        out.ids = matcher_ids(q->shape.size() == 2 ? q->shape[1] : 0, layers,
                              ip && ip->shape.size() == 2 ? ip->shape[1] : 0, out.what);
    } else if (g.find("det.encoder.layers.0.weight")) {
        out.ids = {"loma-dad"};
    } else if (g.find("desc.encoder.layers.0.weight")) {
        out.ids = {"loma-dedode-b"};
    } else if (g.find("desc.encoder.vgg.layers.0.weight")) {
        out.ids = {"loma-dedode-g"};
    } else {
        out.what = "not a LoMa ONNX export";
    }
    out.family |= !out.ids.empty();
    return out;
}

}  // namespace

bool is_model_id(const std::string& id) { return find(id) != nullptr; }

Role role_of(const std::string& id) {
    const Variant* v = find(id);
    return v ? v->role : Role::Matcher;
}

std::string model_id_list() {
    std::string s;
    for (const Variant& v : kVariants) s += (s.empty() ? "" : ", ") + std::string(v.id);
    return s;
}

const char* model_name(const std::string& id) {
    const Variant* v = find(id);
    return v ? v->name : "LoMa";
}

const nn::KnownWeights* known_weights(size_t& n) {
    n = sizeof kKnown / sizeof kKnown[0];
    return kKnown;
}

nn::WeightsIdentity identify(const std::string& path) {
    nn::WeightsIdentity out;
    try {
        const nn::WeightFormat format = nn::weight_format(path);
        if (format == nn::WeightFormat::Torch || format == nn::WeightFormat::Safetensors)
            return identify_torch(path);
        if (format == nn::WeightFormat::Onnx) return identify_onnx(path);
        out.what = nn::wrong_format(format, "LoMa is read from .pt, .pth, .safetensors or .onnx");
    } catch (const std::exception& e) {
        out.what = e.what();
    }
    return out;
}

std::string resolve_model(const std::string& id_or_path, Role role) {
    if (is_model_id(id_or_path)) {
        NN_CHECK(role_of(id_or_path) == role, "'%s' is not a LoMa %s", id_or_path.c_str(),
                 role == Role::Detector ? "detector"
                 : role == Role::Descriptor ? "descriptor" : "matcher");
        const std::string path = nn::own_weights(id_or_path);
        size_t n = 0;
        const nn::KnownWeights* known = known_weights(n);
        nn::check_own_weights(id_or_path, path, identify(path), known, n, "loma");
        return path;
    }
    std::error_code ec;
    NN_CHECK(fs::exists(id_or_path, ec),
             "'%s' is neither a known LoMa id (%s) nor a file that exists",
             id_or_path.c_str(), model_id_list().c_str());
    return id_or_path;
}

nn::OnnxFile read_role(const std::string& path, Role role) {
    const nn::WeightFormat format = nn::weight_format(path);
    if (format != nn::WeightFormat::Torch && format != nn::WeightFormat::Safetensors)
        return nn::read_onnx(path);

    const nn::TorchCheckpoint f(path);
    std::map<std::string, nn::OnnxTensor> t;
    for (const std::string& key : f.names()) {
        if (!in_role(key, role)) continue;
        nn::OnnxTensor x = f.read(key);
        x.name = key;
        t[key] = std::move(x);
    }
    NN_CHECK(!t.empty(), "'%s' carries no LoMa %s", path.c_str(),
             role == Role::Detector ? "detector"
             : role == Role::Descriptor ? "descriptor" : "matcher");
    fold_batchnorm(t, path.c_str());

    nn::OnnxFile out;
    for (auto& kv : t) {
        nn::OnnxTensor x = std::move(kv.second);
        x.name = onnx_name(kv.first, role);
        out.initializers.push_back(std::move(x));
    }
    // What the exports carried outside the state dict: the detector's ImageNet
    // normalization and the descriptors' fixed 784 square.
    if (role == Role::Detector) {
        out.initializers.push_back({"det.normalizer.mean", {1, 3, 1, 1}, {0.485f, 0.456f, 0.406f}});
        out.initializers.push_back({"det.normalizer.std", {1, 3, 1, 1}, {0.229f, 0.224f, 0.225f}});
    } else if (role == Role::Descriptor) {
        out.inputs.push_back({"image", {1, 3, 784, 784}});
    }
    return out;
}

}  // namespace loma
