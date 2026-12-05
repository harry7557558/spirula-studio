#pragma once

// Pano360Probe -- which 360 packing a video holds, asked of the file: its
// track sizes and GoPro tags, then, for any file that says it is a .360 by its
// tags or its name, a few early frames of its first track read both ways --
// firmware has changed the packing without changing the tags before.
// docs/datasets.md "The MAX 2's two layouts".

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
    Pano360Fit fit;
    // Tagged as a 360 packing and read as none: the tracks are left as they are.
    bool unsupported = false;
    // No frame has told the packings apart yet, so `fit.found` is what the
    // tags and shape say, the cube map where they fit both.
    bool undecided = false;
    std::vector<Pano360Evidence> evidence;   // per frame looked at
};

// Frames come from the in-process decoder where `builtin` (null: never) lets
// them, else from `ffmpeg_exe`.
Pano360Probe pano360_probe(const std::string& path, const std::string& ffmpeg_exe,
                           const Pano360BuiltinGate& builtin,
                           const std::atomic<bool>& cancel);

}  // namespace app
