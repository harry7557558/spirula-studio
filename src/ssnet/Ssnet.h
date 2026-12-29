#pragma once
// Spirula's own networks, read from Spirula weight packs (.sswp): a ViT
// encoder with axial RoPE, a DPT decoder and a full-resolution image branch.
// Geometry predicts unit rays, unit normals and metric distance, and reads
// pinhole, distorted and fisheye frames as they are (not panoramas); masks
// predict one probability per class. A fast id runs its base at half size
// and a small refiner pack brings the head back to full. src/ssnet/README.md.

#include "nn/io/Fetch.h"
#include "nn/io/OwnWeights.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace ssnet {

enum class Task { Geometry, Masks };

bool is_model_id(const std::string& id);
// Whether `id` runs at half size with a refiner (spirula-*-fast), and its
// full-size id, else null.
bool is_fast_id(const std::string& id);
const char* base_id(const std::string& id);
// Comma-separated known ids, for a usage message; the second, of one task.
std::string model_id_list();
std::string model_id_list(Task task);
// "Spirula base", for messages.
const char* model_name(const std::string& id);

// The release an id downloads (ssnet/Release.h), else null.
const nn::FetchFile* download(const std::string& id);
// Published files, for nn::check_own_weights.
const nn::KnownWeights* known_weights(size_t& n);

// Which id the pack holds, read off its metadata. Never throws.
nn::WeightsIdentity identify(const std::string& path);

// An id resolves to the file chosen for it, checked, else to its download,
// fetched when missing (a fast id: its base, then its refiner pack); anything
// else must be a file that exists. Throws nn::Error naming what to do.
std::string resolve_model(const std::string& id_or_path);
// The base model of a refiner pack, resolved as its id would be; empty for
// any other file.
std::string resolve_base(const std::string& refiner_path);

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
    // The network at half the working size, a refiner restoring it. Must match
    // the loaded pack: Predictor::prepare sets it.
    bool half = false;
};

struct GeometryOptions : Options {
    bool want_depth = true, want_normal = true;
    // Depth as the distance along each pixel's ray; otherwise z, through the
    // pinhole below (output pixels; cx/cy default to centre) or, with fx at 0,
    // the predicted rays.
    bool distance = false;
    double fx = 0.0, fy = 0.0, cx = -1.0, cy = -1.0;
    // The normals as the trainer reads them, made on the device in place of
    // Geometry::normal; with no depth wanted, nothing else comes back.
    bool normal_bytes = false;
};

// The host half of a pass: the frame resized and normalized for the network.
// Needs no model or device, so one frame's can be made on another thread
// while the previous frame's pass runs.
struct Input {
    int width = 0, height = 0;           // the working size: the head's
    int half_width = 0, half_height = 0; // the image branch's when Options::half, else 0
    int enc_width = 0, enc_height = 0;   // the encoder's, on the patch grid
    int out_width = 0, out_height = 0;   // what the head is resized to
    std::vector<float> encoder;          // [enc_height, enc_width, 3], normalized
    std::vector<float> detail;           // [h, w, 5] of the image branch: rgb in [-1, 1], x, y
    std::vector<float> pixels;           // half: [half_h, half_w, 12], (rgb - 0.5) * 4 by 2x2 cell
    std::vector<float> rgb;              // the working-size frame, for SSNET_DUMP only
};

// `rgb` is width*height*3 floats in 0..1 (sRGB), its head wanted at out_w x out_h.
Input prepare(const float* rgb, int width, int height, int out_w, int out_h,
              const Options& opts = {});
// Of 8-bit sRGB, read as v / 255 with no float copy of the frame.
Input prepare(const uint8_t* rgb, int width, int height, int out_w, int out_h,
              const Options& opts = {});

// A head channel thresholded on the device: 255 where it is above `logit`, or
// below it with `below`.
struct MaskPick {
    int channel = 0;
    float logit = 0.0f;
    bool below = false;
};

struct Geometry {
    int width = 0, height = 0;
    // [H*W] metres and [H*W*3] unit normals in the camera frame (x right, y
    // down, z forward), both 0 where `mask` is under 0.5.
    std::vector<float> depth;
    std::vector<float> normal;
    // [H*W] min(P(valid), 1 - P(sky)): where the frame holds a surface.
    std::vector<float> mask;
    // [H*W*3] with GeometryOptions::normal_bytes: 127.5 + 127.5 n per byte,
    // black where `mask` is under 0.5.
    std::vector<uint8_t> normal_bytes;
    // The scale head's log distance and the median it replaced.
    float log_scale = 0.0f, median = 0.0f;
};

// A pass queued on the device by Predictor::submit, its head not yet read.
// Taken once by forward() or geometry(), on any thread; dropping one waits for
// the device.
class Pending {
public:
    Pending();
    ~Pending();
    Pending(Pending&&) noexcept;
    Pending& operator=(Pending&&) noexcept;
    bool valid() const { return d_ != nullptr; }

private:
    friend class Predictor;
    struct Data;
    std::unique_ptr<Data> d_;
};

// Owns one pack's weights and working memory. Not thread-safe, except that a
// Pending may be taken on another thread; shares the process-wide inference
// device. Every Pending is taken or dropped before unload().
class Predictor {
public:
    Predictor();
    ~Predictor();
    Predictor(const Predictor&) = delete;
    Predictor& operator=(const Predictor&) = delete;

    // An id or a .sswp path; a refiner pack loads its base first. `refiner`
    // pairs a base path with a refiner pack's path. Throws nn::Error.
    void load(const std::string& id_or_path, const std::string& refiner = {});
    bool loaded() const;
    // Whether a refiner is loaded: inputs come from prepare() below.
    bool fast() const;
    // ssnet::prepare with Options::half set for the loaded pack; any thread.
    Input prepare(const float* rgb, int width, int height, int out_w, int out_h,
                  Options opts = {}) const;
    Input prepare(const uint8_t* rgb, int width, int height, int out_w, int out_h,
                  Options opts = {}) const;
    void unload();
    uint64_t deviceBytes() const;

    Task task() const;
    const std::vector<Output>& outputs() const;
    // The output named `name`, or null.
    const Output* output(const std::string& name) const;
    int channels() const;

    // The head's raw channels (logits; rays and normals before their offsets)
    // bilinearly resized to out_w x out_h, [H, W, channels()]; prepare() then this.
    std::vector<float> forward(const Input& in);
    std::vector<float> forward(const float* rgb, int width, int height, int out_w, int out_h,
                               const Options& opts = {});

    // The geometry pack's maps at out_w x out_h. With an Input, the Options
    // half of `opts` was prepare()'s to apply.
    Geometry geometry(const Input& in, const GeometryOptions& opts = {});
    Geometry geometry(const float* rgb, int width, int height, int out_w, int out_h,
                      const GeometryOptions& opts = {});

    // Either of the above split at the device, so the next pass can be queued
    // while this one's head is read. `channels`, ascending, are the head
    // channels forward() returns, [H, W, channels.size()]; empty is all.
    Pending submit(const Input& in, std::vector<int> channels = {});
    Pending submitGeometry(const Input& in, const GeometryOptions& opts = {});
    std::vector<float> forward(Pending&& pass) const;
    Geometry geometry(Pending&& pass) const;

    // One out_w x out_h mask per pick, thresholded where the head is resized:
    // a quarter of forward()'s readback, and no float map on the host.
    Pending submitMasks(const Input& in, const std::vector<MaskPick>& picks);
    std::vector<std::vector<uint8_t>> masks(Pending&& pass) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace ssnet
