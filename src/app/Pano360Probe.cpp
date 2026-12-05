// Pano360Probe.cpp -- see app/Pano360Probe.h.

#include "app/Pano360Probe.h"

#include "app/FfmpegVideo.h"
#ifdef SS_HAVE_VIDEO
#include "app/FrameExtract.h"
#endif
#ifdef SS_TOOL_SFM
#include "sfm/core/Telemetry.h"
#endif

#include <cctype>
#include <cstdint>
#include <filesystem>
#include <iterator>
#include <utility>

namespace app {

namespace {

// About 0.5, 1.5 and 3 s in, at half size: what the verdict's thresholds were
// measured on. Early, since the in-process decoder reads from the start.
constexpr int64_t kFrames[] = {15, 45, 90};
#ifdef SS_HAVE_VIDEO
constexpr float kScale = 0.5f;   // the half size those frames are decoded at
#endif

std::string lower_ext(const std::string& path) {
    std::string e = std::filesystem::path(path).extension().string();
    for (char& c : e) c = (char)std::tolower((unsigned char)c);
    return e;
}

void add_evidence(const Pano360Layout& eac, const Pano360Layout& sphere,
                  const std::vector<uint8_t>& grey, int w, int h,
                  std::vector<Pano360Evidence>& out) {
    Pano360Evidence e;
    if (pano360_evidence(eac, sphere, grey.data(), w, h, e)) out.push_back(e);
}

#ifdef SS_HAVE_VIDEO
std::vector<Pano360Evidence> builtin_evidence(const std::string& path,
                                              const Pano360Layout& eac,
                                              const Pano360Layout& sphere,
                                              const Pano360BuiltinGate& builtin,
                                              const std::atomic<bool>& cancel) {
    std::vector<Pano360Evidence> out;
    if (!builtin) return out;
    builtin([&] {
        FrameLook look;   // no 360 plan: the first track as recorded
        look.scale = kScale;
        std::string error;
        std::vector<uint8_t> grey;
        extract_frames_at(
            path, look, std::vector<int64_t>(std::begin(kFrames), std::end(kFrames)), 0,
            [&](nn::Image& img, int64_t) {
                grey.resize((size_t)img.width * img.height);
                for (size_t i = 0; i < grey.size(); i++) {
                    const uint8_t* p = img.data.data() + i * img.channels;
                    grey[i] = (uint8_t)((77 * p[0] + 150 * p[1] + 29 * p[2]) >> 8);
                }
                add_evidence(eac, sphere, grey, img.width, img.height, out);
            },
            &cancel, error);
    });
    return out;
}
#endif

std::vector<Pano360Evidence> ffmpeg_evidence(const std::string& path,
                                             const std::string& ffmpeg_exe,
                                             const Pano360Layout& eac,
                                             const Pano360Layout& sphere,
                                             const std::atomic<bool>& cancel) {
    std::vector<Pano360Evidence> out;
    if (ffmpeg_exe.empty()) return out;
    FfmpegFrames frames;
    std::string error;
    // One frame a second from half a second in: about the same three instants.
    if (!frames.open({ffmpeg_exe, "-nostdin", "-hide_banner", "-loglevel", "error", "-ss",
                      "0.5", "-i", path, "-map", "0:v:0", "-vf",
                      "fps=1,scale=trunc(iw/2):trunc(ih/2):flags=area", "-frames:v",
                      std::to_string(std::size(kFrames))},
                     FfmpegFrameFormat::Gray8, error))
        return out;
    std::vector<uint8_t> grey;
    int w = 0, h = 0;
    while (!cancel.load() && frames.next(grey, w, h, error))
        add_evidence(eac, sphere, grey, w, h, out);
    frames.close();
    return out;
}

}  // namespace

Pano360Probe pano360_probe(const std::string& path, const std::string& ffmpeg_exe,
                           const Pano360BuiltinGate& builtin,
                           const std::atomic<bool>& cancel) {
    Pano360Probe out;
    std::vector<std::pair<int, int>> tracks;
#ifdef SS_HAVE_VIDEO
    {
        std::string err;
        tracks = video_track_sizes(path, err);
    }
#endif
    if (tracks.empty() && !cancel.load()) {
        VideoFacts facts;
        if (ffmpeg_probe_video(ffmpeg_exe, path, facts, cancel)) tracks = facts.tracks;
    }
    if (tracks.size() != 2 || tracks[0] != tracks[1]) return out;
    Pano360Meta meta;
#ifdef SS_TOOL_SFM
    const sfm::VideoProjection pr = sfm::video_projection(path);
    meta = Pano360Meta{pr.name, pr.mode};
#endif
    const int w = tracks[0].first, h = tracks[0].second;
    Pano360Fit& f = out.fit;
    const bool detected = pano360_detect(2, w, h, meta, f.found);
    if (detected || !meta.projection.empty() || lower_ext(path) == ".360") {
        pano360_place(Pano360Packing::Eac, w, h, meta, f.eac);
        pano360_place(Pano360Packing::Sphere, w, h, meta, f.sphere);
    }
    if (f.eac.valid() && f.sphere.valid()) {
#ifdef SS_HAVE_VIDEO
        out.evidence = builtin_evidence(path, f.eac, f.sphere, builtin, cancel);
#else
        (void)builtin;
#endif
        if (out.evidence.empty() && !cancel.load())
            out.evidence = ffmpeg_evidence(path, ffmpeg_exe, f.eac, f.sphere, cancel);
        switch (pano360_verdict(out.evidence)) {
            case Pano360Verdict::Sphere: f.found = f.sphere; break;
            case Pano360Verdict::Eac: f.found = f.eac; break;
            case Pano360Verdict::Undecided: out.undecided = true; break;
        }
    }
    out.unsupported = !f.found.valid() && !meta.projection.empty();
    return out;
}

}  // namespace app
