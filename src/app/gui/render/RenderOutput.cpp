#include "app/gui/render/RenderOutput.h"

#include "app/AppPaths.h"
#include "app/gui/Subprocess.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <filesystem>

namespace fs = std::filesystem;

namespace gui::render {

int frame_count(const RenderProject& p) {
    if (p.output.kind == OutputKind::Photo || p.keys.empty()) return 1;
    const double span = std::max(0.0, p.range_end(false) - p.range_start(false));
    const long n = std::lround(span * std::max(p.output.fps, 1.0));
    // A loop's last frame would be its first again.
    const bool full_loop = p.looped() && p.range_end(false) == p.motion_end() &&
                           p.range_start(false) == p.keys.front().time;
    return (int)std::max(1L, full_loop ? n : n + 1);
}

bool output_is_mp4(const Output& o) { return o.kind == OutputKind::Video && o.codec != Codec::Gif; }

void output_size(const Output& o, int& W, int& H) {
    W = std::max(16, o.width);
    H = std::max(16, o.height);
    if (output_is_mp4(o)) { W += W & 1; H += H & 1; }
}

int existing_output(const Output& o) {
    std::error_code ec;
    const fs::path out = fs::u8path(o.path);
    if (o.kind != OutputKind::Frames) return fs::exists(out, ec) ? 1 : 0;
    int n = 0;
    if (fs::is_directory(out, ec))
        for (const auto& e : fs::directory_iterator(out, ec)) {
            const std::string name = e.path().filename().string();
            const std::string ext = e.path().extension().string();
            if (name.rfind("frame_", 0) == 0 && (ext == ".png" || ext == ".jpg")) n++;
        }
    return n;
}

// It encodes two frames with each codec, since a device can list a codec and
// still refuse a session.
int probe_builtin_encoder(int max[3][2], const std::atomic<bool>& cancel) {
#ifdef SS_TOOL_ENCODE
    int codecs = 0;
    const int code = run_process({app::exe_path(), "encode", "--probe"}, "",
                                 [&](const std::string& line) {
        // "h264 4096 4096": a codec and the largest frame it takes.
        char name[16] = {};
        int w = 0, h = 0;
        if (std::sscanf(line.c_str(), "%15s %d %d", name, &w, &h) < 1) return;
        const int c = std::string(name) == "h264" ? 0 : std::string(name) == "h265" ? 1
                    : std::string(name) == "av1" ? 2 : -1;
        if (c < 0) return;
        codecs |= 1 << c;
        max[c][0] = w > 0 ? w : 4096;
        max[c][1] = h > 0 ? h : 4096;
    }, cancel);
    return code == 0 ? codecs : 0;
#else
    (void)max;
    (void)cancel;
    return 0;
#endif
}

std::vector<std::string> probe_ffmpeg_encoders(const std::string& ffmpeg,
                                               const std::atomic<bool>& cancel) {
    std::vector<std::string> lines;
    if (command_exists(ffmpeg))
        run_process({ffmpeg, "-hide_banner", "-encoders"}, "",
                    [&](const std::string& line) { lines.push_back(line); }, cancel);
    return parse_ffmpeg_encoders(lines);
}

bool builtin_encodes(int codecs, const int max[3][2], Codec codec, int width, int height) {
    // WebM is ffmpeg's; the GPU encoder writes MP4 only.
    if (codec == Codec::Gif || codec == Codec::Av1Webm) return false;
    const int c = (int)codec;
    return (codecs & (1 << c)) && width <= max[c][0] && height <= max[c][1];
}

Encoder pick_encoder(const Output& o, bool gpu, const std::string& ffmpeg,
                     const std::vector<std::string>* ffmpeg_encoders) {
    Encoder e;
    Encoder ff;
    if (command_exists(ffmpeg)) {
        const std::vector<std::string>& want = ffmpeg_encoders_for(o.codec);
        if (!ffmpeg_encoders) {
            if (!want.empty()) ff = {Encoder::Ffmpeg, ffmpeg, want[0]};
        } else {
            for (const std::string& name : want)
                if (std::find(ffmpeg_encoders->begin(), ffmpeg_encoders->end(), name) !=
                    ffmpeg_encoders->end()) {
                    ff = {Encoder::Ffmpeg, ffmpeg, name};
                    break;
                }
        }
    }
    // The GPU for H.264 and H.265. Its AV1 predicts only from key frames
    // (src/video/README.md), so an AV1 encoder in ffmpeg makes the smaller file.
    const bool gpu_first = o.codec != Codec::Av1 || ff.kind == Encoder::None;
    if (gpu && gpu_first) {
        e.kind = Encoder::BuiltIn;
        e.exe = app::exe_path();
        return e;
    }
    if (ff.kind != Encoder::None) return ff;
    if (gpu) {
        e.kind = Encoder::BuiltIn;
        e.exe = app::exe_path();
    }
    return e;
}

std::unique_ptr<FrameSink> open_output_sink(const RenderProject& p, const Encoder& e, int frames) {
    const Output& o = p.output;
    int W = 0, H = 0;
    output_size(o, W, H);
    if (output_is_mp4(o)) {
        std::error_code ec;
        const fs::path parent = fs::u8path(o.path).parent_path();
        if (!parent.empty()) fs::create_directories(parent, ec);
        const bool sphere = !p.keys.empty() && p.lens_at(0).projection == Projection::Equirect;
        return open_pipe_sink(encoder_argv(e, W, H, o.fps, o.codec, o.quality, sphere, o.path));
    }
    if (o.kind == OutputKind::Video) return open_gif_sink(o.path, W, H, o.fps, frames, o.quality);
    std::string path = o.path;
    if (o.kind == OutputKind::Frames) {
        // A folder: the frames are numbered inside it.
        path = (fs::u8path(o.path) /
                (o.format == ImageFormat::Jpeg ? "frame_%05d.jpg" : "frame_%05d.png")).string();
    }
    return open_image_sink(path, W, H, o.format, o.jpeg_quality);
}

}  // namespace gui::render
