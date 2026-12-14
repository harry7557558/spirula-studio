#pragma once
// Spirula's own networks, read from Spirula weight packs (.sswp): a ViT
// encoder with axial RoPE, a DPT decoder and a full-resolution image branch.
// Geometry predicts unit rays, unit normals and metric distance, and reads
// pinhole, distorted and fisheye frames as they are (not panoramas); masks
// predict one probability per class. src/ssnet/README.md.

#include "nn/io/OwnWeights.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace ssnet {

enum class Task { Geometry, Masks };

bool is_model_id(const std::string& id);
// Comma-separated known ids, for a usage message.
std::string model_id_list();
// "Spirula geometry (Base)", for messages.
const char* model_name(const std::string& id);

// Published files, for nn::check_own_weights. None yet.
const nn::KnownWeights* known_weights(size_t& n);

// Which id the pack holds, read off its metadata. Never throws.
nn::WeightsIdentity identify(const std::string& path);

// An id resolves to the file chosen for it, checked; anything else must be a
// file that exists. Throws nn::Error naming what to do.
std::string resolve_model(const std::string& id_or_path);

// Whether `id_or_path` is a Spirula pack for `task`: an id of that task, or a
// pack whose metadata says so. Reads the table of contents only; never throws
// and never asks for a chosen file.
bool is_task(const std::string& id_or_path, Task task);

// One named output of the head: `channels` consecutive channels from `first`.
struct Output {
    std::string name;
    int first = 0, channels = 1;
};

struct Options {
    // Longest side the network runs at; a frame is never enlarged. Trained on
    // sides from 504 to 1008.
    int max_side = 1008;
    // Caps the encoder's patch grid when positive, by shrinking the frame.
    int max_tokens = 0;
};

struct GeometryOptions : Options {
    bool want_depth = true, want_normal = true;
    // Depth as the distance along each pixel's ray; otherwise z, through the
    // pinhole below (output pixels; cx/cy default to centre) or, with fx at 0,
    // the predicted rays.
    bool distance = false;
    double fx = 0.0, fy = 0.0, cx = -1.0, cy = -1.0;
};

struct Geometry {
    int width = 0, height = 0;
    // [H*W] metres and [H*W*3] unit normals in the camera frame (x right, y
    // down, z forward), both 0 where `mask` is under 0.5.
    std::vector<float> depth;
    std::vector<float> normal;
    // [H*W] min(P(valid), 1 - P(sky)): where the frame holds a surface.
    std::vector<float> mask;
    // The scale head's log distance and the median it replaced.
    float log_scale = 0.0f, median = 0.0f;
};

// Owns one pack's weights and working memory. Not thread-safe; shares the
// process-wide inference device.
class Predictor {
public:
    Predictor();
    ~Predictor();
    Predictor(const Predictor&) = delete;
    Predictor& operator=(const Predictor&) = delete;

    // An id or a .sswp path. Throws nn::Error.
    void load(const std::string& id_or_path);
    bool loaded() const;
    void unload();
    uint64_t deviceBytes() const;

    Task task() const;
    const std::vector<Output>& outputs() const;
    // The output named `name`, or null.
    const Output* output(const std::string& name) const;
    int channels() const;

    // `rgb` is width*height*3 floats in 0..1 (sRGB). The head's raw channels
    // (logits; rays and normals before their offsets) bilinearly resized to
    // out_w x out_h, [H, W, channels()].
    std::vector<float> forward(const float* rgb, int width, int height, int out_w, int out_h,
                               const Options& opts = {});

    // The geometry pack's maps at out_w x out_h.
    Geometry geometry(const float* rgb, int width, int height, int out_w, int out_h,
                      const GeometryOptions& opts = {});

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace ssnet
