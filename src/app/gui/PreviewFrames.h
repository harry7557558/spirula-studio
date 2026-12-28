#pragma once

// A handful of frames of one input, and the pixels of any of them: what the
// panels that try a setting on a real picture (SegmentPanel, GeometryPanel)
// both need before a dataset run has extracted anything.
//
// The pixels come back processed -- turned, scaled, a 360 capture unwrapped --
// exactly as preparation will write them (app/FrameLook.h), read through the
// decoder preparation will use. What a panel shows is therefore the file the
// run produces, and a click drawn on it names a pixel the masker will read.

#include "app/FrameLook.h"
#include "app/Pano360Probe.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace gui {

// One offer on a frame slider. A click records BOTH `index` and `position`,
// because which of the two survives depends on which extraction path the run
// takes (see MaskClick).
struct PreviewFrame {
    std::string path;       // empty for a video: decoded on demand
    long long   index = 0;
    float       position = 0.0f;   // 0..1 through the capture, or its clip
    std::string camera;            // the PreviewCamera whose clock `index` counts on; "" any
};

struct PreviewPixels;

// Frames a caller reads itself instead of a video decoder (a ROS bag's
// cameras): how many, at what rate, and picture `k` of frame `index` as RGB.
struct PreviewReader {
    double seconds = 0.0, fps = 0.0;
    long long frames = 0;
    std::vector<double> frame_times;  // sorted seconds from the start, when irregular
    std::vector<std::pair<int, int>> sizes;   // one per picture shown side by side
    std::vector<std::string> labels;          // ... and its name, drawn on it
    std::function<bool(long long index, int k, PreviewPixels& out, std::string& error)> read;
};

// A camera read through a reader: the folder its frames are written to, and
// which of the reader's pictures it is. Cameras of one reader share a clock.
struct PreviewCamera {
    std::string folder;
    std::shared_ptr<const PreviewReader> reader;
    int picture = 0;
};

// How an input is read, how long it is, and what the run makes of it. One
// struct because the answers have to agree about which decoder is in use.
struct PreviewSource {
    std::string input;      // video file, or a folder of photos
    bool is_video = false;
    std::string ffmpeg_exe = "ffmpeg";
    bool builtin_decode = true;
    // Seconds, when ffmpeg had to be asked. Zero for photos, and for a video
    // the built-in decoder can seek by frame -- the ffmpeg path is the only
    // one that needs a timestamp.
    double video_seconds = 0.0;
    long long video_frames = 0;
    // The part of the video the run extracts, seconds; `clip_end` 0 is the
    // end. Offers stay inside it and `position` runs 0..1 across it.
    double clip_start = 0.0, clip_end = 0.0;
    long long clip_first = 0, clip_frames = 0;   // ... as frames, once probed
    // Filled by the caller from the dataset job, never guessed here.
    app::FrameLook look;
    // The run's device request (PrepJob::device), so the preview decodes and
    // segments on the GPU the run will use.
    std::string device;
    // Set when that request could not be honoured, or a bag has no camera to
    // read. The preview reports it instead of reading the frame some other way.
    std::string device_error;
    int tracks = 1;         // video tracks in the file
    int lens = -1;          // the one kept (PrepInput::active_lens), -1 all
    // The same input color metadata passed to dataset masking.
    std::string image_gamut;
    std::optional<bool> image_is_linear;
    std::string image_exposure;

    // Photos read as the file STORES them rather than as it asks to be shown.
    // For a panel whose frames come with a camera: the camera describes the
    // stored pixels, and turning them would leave the two disagreeing.
    bool photos_as_stored = false;

    std::shared_ptr<const PreviewReader> reader;   // set: read through it, not decoded
    // A ROS bag's (BagFrames.h), for the panels: in place of tracks to decode.
    std::vector<PreviewCamera> cameras;
    // What a click drawn here names as its source (MaskClick::source), where
    // that is not `input`: a scan's photographs are tried from a temporary folder.
    std::string click_source;
    const std::string& clicks_from() const { return click_source.empty() ? input : click_source; }
};

// Whether a preview may decode on the inference device now, and the lock a
// decode holds while it does, so whoever takes the device back can wait it out.
struct DecodeGate {
    std::atomic<bool> allowed{false};
    std::mutex busy;
};

// For app::pano360_probe: in process only while `gate` allows, under its lock.
app::Pano360BuiltinGate decode_gate_hook(const std::shared_ptr<DecodeGate>& gate);

// `src` with the in-process decoder off unless `gate` allows it; `hold` keeps
// the gate's lock while the copy is in use.
PreviewSource gated(const PreviewSource& src, DecodeGate& gate,
                    std::unique_lock<std::mutex>& hold);

// The folders this input's frames land in under images/, and so what the
// `folder` argument below selects. One empty name for a single camera.
std::vector<std::string> preview_folders(const PreviewSource& src);

// `offers` frames spread through the input (0 = all frames). `all_files`
// comes back holding every image of a photo folder, empty for a video.
void collect_preview_frames(PreviewSource& src, int offers,
                            std::vector<PreviewFrame>& frames,
                            std::vector<std::string>& all_files,
                            const std::atomic<bool>& cancel);

// `offers` frames of one of `src.cameras` (0 = all), on its own clock: the
// clip's seconds are other frames of a camera with another rate.
void list_camera_frames(PreviewSource& src, int folder, int offers,
                        std::vector<PreviewFrame>& frames);

// One frame's pixels, w*h*3 interleaved. False with `error` set (already a
// sentence for the screen) when it cannot be read.
bool load_preview_frame(const PreviewSource& src, const PreviewFrame& frame,
                        int folder, int& w, int& h, std::vector<uint8_t>& rgb,
                        std::string& error, const std::atomic<bool>& cancel);

// The colour handling load_preview_frame gives a decoded video frame.
void preview_to_srgb(const PreviewSource& src, std::vector<uint8_t>& rgb);

struct PreviewPixels {
    int w = 0, h = 0;
    std::vector<uint8_t> rgb;
};
// `folders` of a video at `seconds` from ONE ffmpeg run, as load_preview_frame
// leaves them. `keyframe` settles for the sync sample at or before; `max_side`
// > 0 scales a track down; `said` is ffmpeg's own complaint when it fails.
bool load_ffmpeg_stills(const PreviewSource& src, double seconds,
                        const std::vector<int>& folders, bool keyframe, int max_side,
                        std::vector<PreviewPixels>& out, const std::atomic<bool>& cancel,
                        std::string* said = nullptr);

// A spread for a fit that wants several frames (the fisheye border): `samples`
// of `files`, or for a video the first few hundred frames -- as far forward as
// a decoder that cannot seek can afford -- and eight of `offers` where ffmpeg seeks.
std::vector<PreviewFrame> spread_preview_frames(
    const PreviewSource& src, const std::vector<PreviewFrame>& offers,
    const std::vector<std::string>& files, int samples);

// `frames` handed over one at a time as they are read. A video is read forward
// ONCE, which is what makes this worth having over a load per frame.
void scan_preview_frames(const PreviewSource& src,
                         const std::vector<PreviewFrame>& frames, int folder,
                         const std::function<void(const uint8_t*, int, int)>& on_frame,
                         const std::atomic<bool>& cancel);

}  // namespace gui
