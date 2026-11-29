#pragma once

// The two decoders behind app/FrameExtract.h: Vulkan Video in-process
// (FrameDecodeVulkan.cpp, SS_HAVE_VIDEO builds only) and an ffmpeg child
// (FrameDecodeFfmpeg.cpp). Both walk one SelectClock and hand the chosen
// instant to one sink, so which frames are kept, and their names, do not
// depend on which decoder ran.

#include "app/FfmpegVideo.h"
#include "app/FrameExtract.h"
#include "app/FrameMotion.h"
#include "nn/io/Image.h"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace app {

// Which decoded frames are candidates and when a window is written.
struct SelectClock {
    // A fixed rate is arithmetic on the index; `ends`, from the motion pass,
    // is the frame each window closes at. Both are walked forward only.
    int keep = 0, skip = 1;
    std::vector<int64_t> ends;
    size_t next = 0;
    FrameSpan span;

    bool candidate(int64_t i) {
        if (i < span.first || span.past(i)) return false;
        if (!ends.empty()) {
            while (next < ends.size() && ends[next] < i) ++next;
            return next < ends.size() && i > ends[next] - std::max(keep, 1) &&
                   i <= ends[next];
        }
        return keep == 0 ? (i % skip == 0) : (((i + keep) % skip) < keep);
    }
    bool step(int64_t i) {
        if (!ends.empty()) return next < ends.size() && i == ends[next];
        return keep == 0 || ((i + 1) % skip) == 0;
    }
};

// The chosen instant's pictures, one per track in the order they were asked
// for, and the source frame it is.
using InstantSink = std::function<bool(std::vector<nn::Image>& imgs, int64_t index,
                                       std::string& err)>;

void log_line(const FrameExtractSinks& sinks, const std::string& s);

// Only native open failures set startup_failed, before any frame or callback.
// `convert` false hands pictures over as decoded, unscaled and unturned: a 360
// layout is measured in source pixels.
bool decode_lockstep_vulkan(const FrameExtractJob& o, const FrameExtractSinks& sinks,
                            const std::vector<int>& tracks, bool convert,
                            const std::vector<int64_t>& plan, FrameExtractStats& t,
                            std::string& error, const InstantSink& on_frame,
                            bool& startup_failed);

// Small grey frames of several tracks at the same instants, for a pass that
// reads the whole clip and writes nothing. `plan` is told what the video is
// once it is open and says what it wants of it.
struct GreySource {
    double fps = 0;
    int64_t frames = 0;                        // the container's count; 0 unknown
    std::vector<std::pair<int, int>> sizes;    // each asked track's own
    FrameSpan span;
};
struct GreyFormat {
    std::vector<std::pair<int, int>> sizes;    // per asked track; box-filtered to
    int stride = 1;                            // every n-th source frame
    // Every `rgb_every`-th delivered instant also in colour, each track's long
    // side about `rgb_side` (nearest-sampled): for pictures of the run, not
    // for measuring. 0 = never. A decoder that cannot leaves them out.
    int rgb_every = 0, rgb_side = 0;
};
using GreyPlan = std::function<GreyFormat(const GreySource&)>;
// One instant: a grey plane per asked track, and their colour pictures when
// the format asked for them this time. Its contents may be taken.
struct GreyInstant {
    std::vector<std::vector<uint8_t>> grey;
    std::vector<nn::Image> rgb;
    int64_t index = 0;
};
// False stops the decode quietly.
using GreySink = std::function<bool(GreyInstant& instant)>;

// `last` is the last source frame read, -1 for none.
bool decode_grey_vulkan(const FrameExtractJob& o, const FrameExtractSinks& sinks,
                        const std::vector<int>& tracks, const GreyPlan& plan,
                        const GreySink& on_frame, int64_t& last, std::string& error,
                        bool& startup_failed);

// The same two over ffmpeg. `facts` is the probe the track numbers index.
bool decode_lockstep_ffmpeg(const FrameExtractJob& o, const FrameExtractSinks& sinks,
                            const VideoFacts& facts, const std::vector<int>& tracks,
                            bool convert, const std::vector<int64_t>& plan,
                            FrameExtractStats& t, std::string& error,
                            const InstantSink& on_frame);
bool decode_grey_ffmpeg(const FrameExtractJob& o, const FrameExtractSinks& sinks,
                        const VideoFacts& facts, const std::vector<int>& tracks,
                        const GreyPlan& plan, const GreySink& on_frame, int64_t& last,
                        std::string& error);

}  // namespace app
