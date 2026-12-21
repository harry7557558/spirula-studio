#pragma once

#include "data/ImageColors.h"
// The matcher seam: LightGlue behind IFeatureMatcher, and the factory that
// picks between it and the GPU brute-force matcher.
//
// sfm/feature/Matcher.h always said a learned matcher would implement that
// interface; this is it. What the interface does NOT carry, and what callers
// therefore have to know, is cost: brute force is ~3.5 ms for a pair, LightGlue
// is tens of milliseconds, because it runs nine transformer layers over both
// images' keypoints. It belongs behind pair selection and nowhere else --
// `--pairs exhaustive` with `--matcher lightglue` on a thousand images is half
// a million pairs and several hours.
//
// Like Extractor.h, nothing here may include an aliked/ header: src/sfm/ builds
// without the inference layer, and the factory says so at run time.

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "core/ColorSpace.h"

#include "sfm/feature/Matcher.h"

namespace sfm {

struct LightGlueOptions {
    // "aliked-lightglue" (fetched and cached on first use) or a path to an
    // .onnx file.
    std::string model = "aliked-lightglue";
    // COLMAP's LightGlueONNXMatchingOptions default.
    double min_score = 0.1;
    int    device = -1;
    // Canonical uuid:<hex>; committed to the shared NN before LightGlue's
    // weights load. "" leaves NN's own precedence in charge.
    std::string device_selector;
    bool   verbose = true;
};

// LoMa's matcher. Five released variants, all nine layers; they differ in the
// embedding width and in which descriptor they were trained against, and both
// are read off the checkpoint rather than spelled here.
struct LomaMatchOptions {
    // "loma-b", "loma-b128", "loma-r", "loma-l", "loma-g" (fetched and cached)
    // or a path to an .onnx file. Empty means "whatever --matcher named".
    std::string model;
    // COLMAP's LomaMatchingOptions default, and LoMa's own filter threshold.
    double min_score = 0.1;
    int    device = -1;
    // Canonical uuid:<hex>; see LightGlueOptions::device_selector.
    std::string device_selector;
    bool   verbose = true;
};

// FlexGlue matches any extractor's keypoints through dense features of the
// images themselves, so it reads pixels at match time and ignores descriptors.
// COLMAP's FlexGlueMatchingOptions defaults.
struct FlexGlueMatchOptions {
    // "flexglue" (the file chosen with `spirula weights`) or a path to flexglue.pth.
    std::string model = "flexglue";
    double min_score = 0.1;          // filter_threshold
    double max_distance = 3.0;       // pixels of the 512x512 input; <= 0 off
    // A pair scoring below this is rejected whole; 0 keeps every pair.
    double min_covisibility = 0.5;
    double early_stop_decay = 0.5;   // 1 never stops early
    int    cache_size = 128;         // images whose dense features stay resident
    // Where the images are (the `match` command; `auto` fills it in).
    std::string image_dir;
    // One file per feature set, in feature order; the pipeline fills it in.
    std::vector<std::string> image_paths;
    // How the extractor decoded them, so the pixels match the keypoints' frame.
    std::string gamut;
    std::optional<bool> is_linear;
    const spirula::ImageColors* image_colors = nullptr;
    colorspace::Exposure exposure;
    bool apply_exif_orientation = false;
    std::string device_selector;
    bool verbose = true;
};

bool isLearnedMatcher(const std::string& type);
// A learned matcher that reads descriptors, and so needs its own frontend's.
bool matcherReadsDescriptors(const std::string& type);

// Throws std::runtime_error naming the type when it is unknown, or when it is
// learned and this binary has no inference layer.
std::unique_ptr<IFeatureMatcher> createFeatureMatcher(const std::string& type,
                                                      const MatchOptions& match,
                                                      const LightGlueOptions& lightglue,
                                                      const LomaMatchOptions& loma,
                                                      const FlexGlueMatchOptions& flexglue = {});

}  // namespace sfm
