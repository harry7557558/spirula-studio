#include "app/gui/SourceProbe.h"

#ifdef SS_HAVE_VIDEO
#include "app/FrameExtract.h"
#endif
#include "app/LogLuts.h"
#include "app/gui/DatasetPrep.h"

namespace gui {

namespace {

std::string probe_key(const std::string& path, const std::string& ffmpeg_exe,
                      const SubfolderFilter& filter) {
    const std::string fk = filter.key();
    return fk.empty() ? path + '\n' + ffmpeg_exe : path + '\n' + ffmpeg_exe + '\n' + fk;
}

SourceProbeInfo probe(const std::string& path, const std::string& ffmpeg_exe,
                      bool video, const SubfolderFilter& filter,
                      const std::shared_ptr<DecodeGate>& gate,
                      const std::atomic<bool>& cancel) {
    SourceProbeInfo out;
    if (!video) {
        out.color = probe_photo_color(path, cancel, filter);
        out.done = true;
        return out;
    }
    bool have_native_metadata = false;
#ifdef SS_HAVE_VIDEO
    std::string native_error;
    const std::vector<std::pair<int, int>> native_sizes =
        app::video_track_sizes(path, native_error);
    if (!native_sizes.empty() && !cancel.load()) {
        have_native_metadata = true;
        out.video_tracks = (int)native_sizes.size();
        out.width = native_sizes[0].first;
        out.height = native_sizes[0].second;
    }
#endif
    if (!cancel.load() && !have_native_metadata) {
        VideoFacts facts;
        if (ffmpeg_probe_video(ffmpeg_exe, path, facts, cancel)) {
            out.width = facts.width;
            out.height = facts.height;
            out.video_tracks = (int)facts.tracks.size();
        }
    }
    if (!cancel.load() && out.video_tracks > 0 && may_be_360(path)) {
        const Pano360Probe p = probe_pano360(ffmpeg_exe, path, cancel, decode_gate_hook(gate));
        out.pano360_fit = p.fit;
        out.pano360_unsupported = p.unsupported;
        out.pano360_undecided = p.undecided;
        out.pano360_frames = (int)p.evidence.size();
    }
    if (!cancel.load() && out.video_tracks == 1)
        out.unstitched = app::kandao_unstitched(path, out.width, out.height);
    if (!cancel.load() &&
        (is_dual_fisheye_path(path) || is_packed_lens_path(path) || out.unstitched))
        out.lens = lens_camera(path);
    if (!cancel.load()) out.lut = app::detect_log_lut(path);
    out.done = true;
    return out;
}

}  // namespace

SourceProbe::~SourceProbe() { stop(); }

SourceProbeInfo SourceProbe::get(const std::string& path,
                                 const std::string& ffmpeg_exe, bool video,
                                 const SubfolderFilter& filter) {
    if (path.empty()) return {};
    const std::string key = probe_key(path, ffmpeg_exe, filter);
    std::unique_lock<std::mutex> lk(_mu);
    auto it = _known.find(key);
    SourceProbeInfo answer;
    if (it != _known.end()) {
        // The old answer stands until the new one is in. The gate also closes
        // for a frame when a preview is reset, so one refusal is not final.
        const SourceProbeInfo& k = it->second;
        if (!k.done || !k.pano360_undecided || k.pano360_frames > 0 || !_gate ||
            !_gate->allowed.load())
            return k;
        const auto now = std::chrono::steady_clock::now();
        auto asked = _asked_at.find(key);
        if (asked != _asked_at.end() && now - asked->second < std::chrono::seconds(2)) return k;
        _asked_at[key] = now;
        answer = k;
    } else {
        _known[key] = answer;
    }
    auto cancel = std::make_shared<std::atomic<bool>>(false);
    _queue.push_back({_generation, key, path, ffmpeg_exe, video, filter, cancel});
    if (!_worker.joinable()) _worker = std::thread([this] { run(); });
    lk.unlock();
    _cv.notify_one();
    return answer;
}

void SourceProbe::invalidate() {
    std::lock_guard<std::mutex> lk(_mu);
    ++_generation;
    _known.clear();
    _asked_at.clear();
    _queue.clear();
    if (_active_cancel) *_active_cancel = true;
}

void SourceProbe::stop() {
    {
        std::lock_guard<std::mutex> lk(_mu);
        _quit = true;
        if (_active_cancel) *_active_cancel = true;
    }
    _cv.notify_all();
    if (_worker.joinable()) _worker.join();
}

void SourceProbe::run() {
    for (;;) {
        Request request;
        {
            std::unique_lock<std::mutex> lk(_mu);
            _cv.wait(lk, [this] { return _quit || !_queue.empty(); });
            if (_quit) return;
            request = std::move(_queue.front());
            _queue.pop_front();
            _active_cancel = request.cancel;
        }
        SourceProbeInfo info = probe(request.path, request.ffmpeg_exe, request.video,
                                     request.filter, _gate, *request.cancel);
        std::lock_guard<std::mutex> lk(_mu);
        if (_active_cancel == request.cancel) _active_cancel.reset();
        if (request.generation == _generation) _known[request.key] = info;
    }
}

}  // namespace gui
