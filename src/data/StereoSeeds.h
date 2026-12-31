#pragma once

// Classical stereo seed initialization (zero external weights): matches
// calibrated pinhole training views with 4-path Census+AD SGM and appends
// 3-view color-verified points to the dataset seed cloud.

#include "data/DatasetParser.h"

#include <cstdint>
#include <functional>
#include <string>

struct StereoSeedConfig {
    int max_points = 256000;
    int max_anchors = 28;
    int max_width = 672;
    int max_disparity = 96;
    int sample_stride = 3;
    uint32_t seed = 0;
    bool use_masks = true;
    bool flip_mask = false;
};

struct StereoSeedStats {
    int eligible_views = 0;
    int anchors_used = 0;
    int64_t candidates = 0;
    int64_t added = 0;
    double seconds = 0.0;
};

// Appends up to cfg.max_points verified seeds from ds.train_indices only.
// Non-pinhole cameras are skipped; returns the number of points appended.
int64_t append_stereo_seeds(const ParsedDataset& ds,
                            const StereoSeedConfig& cfg,
                            ColmapPoints3D& points,
                            StereoSeedStats* stats = nullptr,
                            const std::function<void(const std::string&)>& log = {});
