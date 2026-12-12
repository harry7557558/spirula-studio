#include "yolo/model/Variants.h"

#include "nn/core/Error.h"
#include "nn/io/Onnx.h"

#include <exception>
#include <filesystem>

namespace fs = std::filesystem;

namespace yolo {
namespace {

// The sizes differ in the stem's width, and m and l in how often each block repeats.
struct Variant {
    const char* id;
    int stem;
    bool repeated;
};
const Variant kVariants[] = {
    {"yolo26n-seg", 16, false}, {"yolo26s-seg", 32, false}, {"yolo26m-seg", 64, false},
    {"yolo26l-seg", 64, true},  {"yolo26x-seg", 96, true},
};

// SHA-256 of each file as release v8.4.0 of github.com/ultralytics/assets serves it.
const nn::KnownWeights kKnown[] = {
    {"yolo26n-seg", "711e0ef837c677ae4006f65fe503a62a6b0529979f4828ed50b674a7482b7d2e",
     "ultralytics/assets v8.4.0 yolo26n-seg.onnx"},
    {"yolo26s-seg", "d205b2c489e7cf0cdb183bb23e56dc8a32a79602e8c5b1f5ecb01af0dc6822c3",
     "ultralytics/assets v8.4.0 yolo26s-seg.onnx"},
    {"yolo26m-seg", "38a6e1140fba87287d5943170975e111872a4a1c489d6209646455ac01081dac",
     "ultralytics/assets v8.4.0 yolo26m-seg.onnx"},
    {"yolo26l-seg", "9b539ad883aba3274e3160e3a079f1bc5b8fbd2c0aec57aa9118528d270c36ba",
     "ultralytics/assets v8.4.0 yolo26l-seg.onnx"},
    {"yolo26x-seg", "f2cb1de3ae835cea37f24fcefdab652ef19ca11df908c00b1635c12897c03d27",
     "ultralytics/assets v8.4.0 yolo26x-seg.onnx"},
};

}  // namespace

bool is_model_id(const std::string& id) {
    for (const Variant& v : kVariants)
        if (id == v.id) return true;
    return false;
}

std::string model_id_list() {
    std::string s;
    for (const Variant& v : kVariants) s += (s.empty() ? "" : ", ") + std::string(v.id);
    return s;
}

const nn::KnownWeights* known_weights(size_t& n) {
    n = sizeof kKnown / sizeof kKnown[0];
    return kKnown;
}

nn::WeightsIdentity identify(const std::string& path) {
    nn::WeightsIdentity out;
    try {
        const nn::WeightFormat format = nn::weight_format(path);
        if (format != nn::WeightFormat::Onnx) {
            out.what = nn::wrong_format(format, "YOLO26 is read from its .onnx export");
            return out;
        }
        const nn::OnnxFile g = nn::read_onnx_structure(path);
        const nn::OnnxTensor* stem = g.find("model.0.conv.weight");
        const nn::OnnxTensor* box = g.find("model.23.one2one_cv2.0.2.weight");
        if (!stem || stem->shape.empty() || !box || box->shape.empty()) {
            out.what = "not a YOLO26 ONNX export";
            return out;
        }
        out.family = true;
        if (box->shape[0] != 4) {
            out.what = "an export with a DFL box head, which this port does not read";
            return out;
        }
        if (!g.find("model.23.proto.cv3.conv.weight")) {
            out.what = "a YOLO26 export without masks; choose a -seg one";
            return out;
        }
        const nn::OnnxTensor* cls = g.find("model.23.one2one_cv3.0.2.weight");
        if (!cls || cls->shape.empty() || cls->shape[0] != 80) {
            out.what = "not trained on COCO's 80 classes, which are the names --text reads";
            return out;
        }
        const bool repeated = g.find("model.2.m.1.cv1.conv.weight") != nullptr;
        for (const Variant& v : kVariants)
            if (v.stem == (int)stem->shape[0] && v.repeated == repeated) out.ids = {v.id};
        if (out.ids.empty())
            out.what = "YOLO26 at stem width " + std::to_string(stem->shape[0]) +
                       ", which is not one of the published sizes";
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
        nn::check_own_weights(id_or_path, path, identify(path), known, n, "yolo");
        return path;
    }
    std::error_code ec;
    NN_CHECK(fs::exists(id_or_path, ec),
             "'%s' is neither a known YOLO id (%s) nor a file that exists", id_or_path.c_str(),
             model_id_list().c_str());
    return id_or_path;
}

}  // namespace yolo
