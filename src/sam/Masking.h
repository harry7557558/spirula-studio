#pragma once
// Prompt-to-mask policy, shared by the CLI, the GUI's preview and its run:
// positive phrases unioned; negative ones carved back out (a region matching
// one is KEPT); the mask says what to keep, so prompted objects come out black
// unless `keep_prompted`; a longest-side cap on the working mask grid. Also the
// visual path (clicks, SeedPrompt), the non-SAM models -- BiRefNet's subject,
// Grounding DINO's boxes and Spirula's class masks (MaskOptions) -- and the
// second mask that keeps the sky out of feature extraction only.
// src/sam/README.md.

#include "sam/Sam.h"

#include <cstdint>

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace sam {

// One object's clicks, drawn on one frame.
//
// Two things follow from SAM's design and both are load-bearing here. Objects
// are SEPARATE: a model prompted with a click on the dog and a click on the
// bicycle returns one mask that fits neither, so each object gets its own id
// and its own tracked instance, and the masks are unioned afterwards. And a
// click belongs to the FRAME it was drawn on: pointing at (900, 500) says
// nothing about frame 400 of a moving capture, which is why this carries a
// frame rather than being applied to all of them.
//
// Several seeds sharing an `object` refine one instance as the capture goes
// on: the first is what starts the track, the rest are corrections at the
// frames where it drifted. That is exactly the SAM 2 conditioning-frame model.
struct SeedPrompt {
    sam::VisualPrompt prompt;
    int     object = 0;
    int64_t frame  = 0;
};

struct MaskOptions {
    // A SAM checkpoint, or a BiRefNet one (id or path): BiRefNet masks the
    // image's main subject and reads no prompt -- text and clicks are ignored.
    // A Spirula masks pack reads text as class names (mask_class_names).
    std::string model;
    // Grounding DINO (id or path). Set, it finds the text prompts' boxes and
    // `model` segments them -- lang-segment-anything, which gives a SAM 2
    // checkpoint words. Every frame is detected on its own; clicks still track.
    std::string detector;
    float detector_threshold = 0.3f;   // a box's best token probability
    // The device request, in the spelling core/VulkanDeviceSelection.h parses:
    // "auto", an ordinal, a name substring, or "uuid:<32 hex>". Empty leaves
    // SS_VK_DEVICE and then Auto in charge; a bad value fails the run.
    std::string device;
    std::string text, neg_text;
    // Phrases kept out of SfM feature extraction but not out of training --
    // the sky, whose features ride along with the clouds. Their own mask,
    // run()'s `features_out`, from the same backbone pass as `text`.
    std::string feature_text;
    // Clicks seeding tracked instances. The only way to prompt a SAM 2
    // checkpoint, and usable alongside text on a SAM 3 one.
    std::vector<SeedPrompt> seeds;

    bool  video = false;          // carry tracking state across frames
    bool  track_text = true;      // in video mode, track text prompts as well as clicks
    bool  keep_prompted = false;  // white = the prompted objects
    // Move each connected component's boundary by this share of its own bounding-box
    // mean side before the union. SIGNED: positive grows the region, covering
    // the halo a tight outline leaves; negative trims inside the outline.
    float dilate_ratio = 0.05f;
    float threshold = 0.5f, nms = 0.1f;
    int   detect_every = 1;
    int   memory_frames = 0;
    // Longest side of the mask and prompt grid; 0 = off. BiRefNet and Grounding
    // DINO also use capped RGB. Masks come back at the source resolution.
    int   max_size = 1600;
    int   img_size = 0;
    bool  validate = false;
    // Per-kernel GPU timestamps; see sam::ModelParams::profile.
    bool  profile = false;
};

// "person; car;  bicycle" -> {"person", "car", "bicycle"}. Blank entries drop.
std::vector<std::string> split_phrases(const std::string& s);

// Working dimensions for masks and prompts, with the longest side capped.
std::pair<int, int> mask_grid_size(int width, int height, int max_size);

// Longest-side cap. Returns `src` unchanged when it already fits.
nn::Image downscale_to_fit(const nn::Image& src, int max_size);

// Euclidean pixels a detection of `box` moves by at `dilate_ratio`, signed as
// the ratio is. A fraction of the object's own size, so it is the same fraction
// whatever resolution the box is measured in, and a distant object moves less.
int dilate_radius_px(const Box& box, float dilate_ratio);

// ORs one detection's mask into `hit` (1 = covered), its boundary first moved
// by `radius` Euclidean pixels: outward for a positive one, stopping at the
// frame border rather than wrapping, and inward for a negative one.
void accumulate_dilated(const Mask& mask, int radius, std::vector<uint8_t>& hit);

// The union of `positive`, each component moved by `dilate_ratio`, minus every
// pixel `negative` covers: an explicit keep must beat the margin. A component
// mostly inside `negative` is the kept object itself and never grows a margin.
void compose_hit(const Result& positive, const Result& negative,
                 float dilate_ratio, std::vector<uint8_t>& hit);

// Whether `model` (id or path) is a BiRefNet checkpoint: the mask is the
// subject, so a job needs neither prompt nor clicks.
bool is_subject_model(const std::string& model);

// Whether `model` (id or path) is a Spirula masks pack: each phrase names one
// of its classes, every frame is masked on its own and clicks are ignored.
bool is_class_model(const std::string& model);
// The class names such a pack answers to, "border" being outside the lens.
const std::vector<std::string>& mask_class_names();
// Whether a phrase names one of them, by name or synonym (people, car, window).
bool is_mask_class(const std::string& phrase);

// One frame between Masker's three steps; opaque.
class MaskStage {
public:
    MaskStage();
    ~MaskStage();
    MaskStage(MaskStage&&) noexcept;
    MaskStage& operator=(MaskStage&&) noexcept;
    // Why the last step on this frame failed.
    const std::string& error() const;

private:
    friend class Masker;
    struct Data;
    std::unique_ptr<Data> d_;
};

class Masker {
public:
    Masker();
    ~Masker();
    Masker(const Masker&) = delete;
    Masker& operator=(const Masker&) = delete;

    bool init(const MaskOptions& o, std::string& error);

    // A mask the size of `image`, 255 = KEEP; `features_out` likewise for
    // feature_text, left empty without one. `frame_id` is what SeedPrompt::frame
    // matches, -1 counting 0, 1, 2 (src/sam/README.md, "Clicked objects").
    bool run(const nn::Image& image, sam::Mask& out, sam::Result* overlay_out,
             int64_t frame_id = -1, sam::Mask* features_out = nullptr);

    // run() in three steps, so one frame's host work can overlap another's
    // model pass. prepare() and finish() touch no model and may run on any
    // thread beside infer(), which takes frames in order on one thread.
    bool prepare(const nn::Image& image, MaskStage& stage) const;
    bool infer(const nn::Image& image, MaskStage& stage, int64_t frame_id = -1,
               bool features = false);
    bool finish(MaskStage& stage, sam::Mask& out, sam::Result* overlay_out,
                sam::Mask* features_out = nullptr) const;

    const std::string& lastError() const;
    sam::Session& session();
    // Whether init() chose BiRefNet: the mask is the subject, no prompt used.
    bool subjectMode() const;
    // Whether init() chose a Spirula masks pack.
    bool classMode() const;
    // Whether `out` answers anything: false when the only prompt is
    // `feature_text`, and run() then writes a mask that keeps every pixel.
    bool hasTarget() const;
    // Whether run() fills `features_out`.
    bool hasFeatureMask() const;
    // Returns every model's weights to the device; init() loads them again.
    void unload();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace sam
