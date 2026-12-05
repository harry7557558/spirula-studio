#pragma once

// Pano360Probe -- which 360 packing a video holds, asked of the file: its
// track sizes and GoPro tags, then, where those fit both packings (a MAX 2 at
// 8K, whose firmware decides and does not say), a few early frames of its
// first track. docs/datasets.md "The MAX 2's two layouts".

#include "app/Pano360.h"

#include <atomic>
#include <functional>
#include <string>
#include <vector>

namespace app {

// Runs `decode` on the in-process decoder if that may be used now and says
// whether it did; a caller sharing the device holds its lock around it.
using Pano360BuiltinGate = std::function<bool(const std::function<void()>& decode)>;

struct Pano360Probe {
    Pano360Layout layout;
    bool unsupported = false;   // pano360_unsupported
    // Both packings fit and no frame has told them apart yet, so `layout` is
    // the cube map: the shape's own reading, and the MAX's.
    bool undecided = false;
    std::vector<Pano360Evidence> evidence;   // per frame looked at
};

// Frames come from the in-process decoder where `builtin` (null: never) lets
// them, else from `ffmpeg_exe`.
Pano360Probe pano360_probe(const std::string& path, const std::string& ffmpeg_exe,
                           const Pano360BuiltinGate& builtin,
                           const std::atomic<bool>& cancel);

}  // namespace app
