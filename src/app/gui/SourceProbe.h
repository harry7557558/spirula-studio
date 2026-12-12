#pragma once

#include "app/Pano360.h"
#include "app/gui/DatasetPrep.h"
#include "app/gui/PreviewFrames.h"
#include "data/ImageColors.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <memory>
#include <string>
#include <thread>

namespace gui {

struct SourceProbeInfo {
    bool done = false;
    int video_tracks = 0;
    int width = 0, height = 0;
    app::Pano360Fit pano360_fit;   // app::Pano360Probe's
    bool pano360_unsupported = false;
    bool pano360_undecided = false;   // app::Pano360Probe::undecided
    int pano360_frames = 0;           // of its frames, how many were looked at
    bool unstitched = false;   // app::kandao_unstitched
    std::string lut;   // app::detect_log_lut
    LensCamera lens;   // of a file that may hold two lenses
    spirula::ImageColor color;
};

class SourceProbe {
public:
    ~SourceProbe();

    SourceProbeInfo get(const std::string& path, const std::string& ffmpeg_exe, bool video,
                        const SubfolderFilter& filter = {});
    void invalidate();
    void stop();
    // The preview's gate (app/gui/PreviewFrames.h): while it allows, a MAX 2
    // whose packing its tags leave open is decoded in process, and asked again
    // every 2 s while it allows if nothing could decode a frame before.
    void set_gate(std::shared_ptr<DecodeGate> gate) { _gate = std::move(gate); }

private:
    struct Request {
        uint64_t generation = 0;
        std::string key;
        std::string path;
        std::string ffmpeg_exe;
        bool video = false;
        SubfolderFilter filter;
        std::shared_ptr<std::atomic<bool>> cancel;
    };

    void run();

    std::mutex _mu;
    std::condition_variable _cv;
    std::map<std::string, SourceProbeInfo> _known;
    std::deque<Request> _queue;
    std::thread _worker;
    uint64_t _generation = 0;
    std::shared_ptr<std::atomic<bool>> _active_cancel;
    std::shared_ptr<DecodeGate> _gate;
    std::map<std::string, std::chrono::steady_clock::time_point> _asked_at;
    bool _quit = false;
};

}  // namespace gui
