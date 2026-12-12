#pragma once
// Ultralytics YOLO26 instance segmentation on the inference layer: one box,
// score, class and mask per object, over COCO's 80 classes. Read against
// ultralytics 8.4's block.py / head.py; src/yolo/README.md.

#include "nn/io/Image.h"
#include "yolo/model/Variants.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace yolo {

// Whether `path` is for this loader: a `.onnx` name, or an ONNX file by its
// first bytes. Predictor::load refuses one that is not a YOLO26 -seg export.
bool is_checkpoint(const std::string& path);

int         class_count();
const char* class_name(int id);
// Case-insensitive with outer blanks ignored, or the id spelled as a number;
// -1 when the model knows no such class.
int class_id(const std::string& name);

struct Box {
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;   // image pixels, top-left / bottom-right
};

struct Detection {
    Box   box;
    float score = 0.0f;
    int   cls = -1;
    // The instance at the image's own size, 0 or 255; empty unless asked for.
    std::vector<uint8_t> mask;
};

struct DetectOptions {
    float conf = 0.25f;      // the class probability a detection must reach
    int   img_size = 640;    // longest side the network sees; never upscaled
    int   max_det = 300;     // most instances kept, best scores first
    // Class ids to look for; empty means every class.
    std::vector<int> classes;
    bool  masks = true;
};

// The head's output for one canvas, for a parity check: per anchor the box
// distances, class logits and mask coefficients, plus the [hp, wp, nm]
// prototypes.
struct RawOutputs {
    int anchors = 0, hp = 0, wp = 0;
    std::vector<float> boxes, scores, coeff, protos;
};

class Predictor {
public:
    Predictor();
    ~Predictor();
    Predictor(const Predictor&) = delete;
    Predictor& operator=(const Predictor&) = delete;

    // An id from model_id_list() or a path. Throws nn::Error.
    void load(const std::string& id_or_path);
    bool loaded() const;
    // Returns the weights and the workspace to the device.
    void unload();
    uint64_t deviceBytes() const;

    std::vector<Detection> detect(const nn::Image& image, const DetectOptions& opts);

    // The network on a prepared canvas: `chw` is [3, H, W] f32 in 0..1 with
    // both sides multiples of 32. Nothing is resized or decoded.
    RawOutputs forwardRaw(const std::vector<float>& chw, int H, int W);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace yolo
