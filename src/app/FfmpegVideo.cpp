// FfmpegVideo.cpp -- see FfmpegVideo.h.

#include "app/FfmpegVideo.h"

#include "app/gui/Subprocess.h"
#include "i18n/catalog/Dataset.h"
#include "i18n/catalog/Log.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace lmsg = spirula::i18n::msg::log;

namespace app {

using gui::command_exists;
using gui::run_process;

namespace {

std::string install_ffmpeg_text() {
#if defined(_WIN32)
    return spirula::i18n::format(lmsg::ffmpeg_install_command,
                                 {"winget install -e --id Gyan.FFmpeg"});
#elif defined(__APPLE__)
    return spirula::i18n::format(command_exists("brew") ? lmsg::ffmpeg_install_command
                                                        : lmsg::ffmpeg_install_homebrew,
                                 {"brew install ffmpeg"});
#else
    if (command_exists("apt"))
        return spirula::i18n::format(lmsg::ffmpeg_install_command,
                                     {"sudo apt install ffmpeg"});
    return lmsg::ffmpeg_install_package.get();
#endif
}

// What `exe -version` printed instead of a version; empty when it starts.
std::string start_error(const std::string& exe, const std::atomic<bool>& cancel) {
    std::string first;
    const int rc = run_process({exe, "-version"}, "",
                               [&first](const std::string& line) {
                                   if (first.empty()) first = line;
                               },
                               cancel);
    if (rc == gui::kCancelled || first.rfind("ffmpeg version", 0) == 0) return "";
    return first.empty() ? exe : first;
}

// The lines after the first: where to name an ffmpeg, and `why` it was wanted.
std::string with_advice(std::string text, FfmpegPathAt at, const std::string& why) {
    text += "\n";
    text += at == FfmpegPathAt::Flag
                ? std::string(lmsg::ffmpeg_path_flag.get())
                : spirula::i18n::format(
                      lmsg::ffmpeg_path_in_settings,
                      {spirula::i18n::msg::dataset::section_tool_locations.get()});
    if (!why.empty()) text += "\n" + spirula::i18n::format(lmsg::ffmpeg_details, {why});
    return text;
}

}  // namespace

std::string ffmpeg_missing_text(const std::string& exe, FfmpegPathAt at,
                                const std::string& why) {
    return with_advice(spirula::i18n::format(lmsg::err_ffmpeg_missing, {exe}) + "\n" +
                           install_ffmpeg_text(),
                       at, why);
}

bool is_ffmpeg_missing_text(const std::string& text) {
    const std::string first = text.substr(0, text.find('\n'));
    std::vector<std::string> exe;
    for (const char* sentence : lmsg::err_ffmpeg_missing.v)
        if (spirula::i18n::scan(sentence, first, exe)) return true;
    return false;
}

std::string ffmpeg_failure_text(const std::string& exe, const std::string& said,
                                FfmpegPathAt at, const std::atomic<bool>& cancel,
                                const std::string& why) {
    if (!command_exists(exe)) return ffmpeg_missing_text(exe, at, why);
    const std::string broken = start_error(exe, cancel);
    if (!broken.empty())
        return with_advice(spirula::i18n::format(lmsg::err_ffmpeg_unrunnable, {broken}), at,
                           why);
    if (said.empty()) return "";
    return spirula::i18n::format(lmsg::err_ffmpeg_read, {said});
}

std::string ffmpeg_message(const std::string& line) {
    size_t at = 0;
    while (at < line.size() && line[at] == '[') {
        const size_t end = line.find("] ", at);
        if (end == std::string::npos) break;
        at = end + 2;
    }
    return line.substr(at);
}

bool ffmpeg_probe_video(const std::string& ffmpeg_exe, const std::string& path,
                        VideoFacts& out, const std::atomic<bool>& cancel) {
    out = VideoFacts{};
    if (!command_exists(ffmpeg_exe)) return false;
    // No output file, so ffmpeg prints the stream table and exits non-zero
    // for want of one: the lines are the answer.
    bool opened = false;
    const int rc = run_process(
        {ffmpeg_exe, "-nostdin", "-hide_banner", "-i", path}, "",
        [&](const std::string& line) {
            if (line.rfind("Input #", 0) == 0) opened = true;
            else if (!opened && out.error.empty()) out.error = ffmpeg_message(line);
            const size_t d = line.find("Duration:");
            if (d != std::string::npos) {
                int hh = 0, mm = 0;
                double ss = 0.0;
                if (std::sscanf(line.c_str() + d, "Duration: %d:%d:%lf",
                                &hh, &mm, &ss) == 3)
                    out.duration = hh * 3600.0 + mm * 60.0 + ss;
            }
            // "displaymatrix: rotation of -90.00 degrees", under its stream:
            // the picture is shown turned the other way, a quarter clockwise.
            const size_t rot = line.find("rotation of ");
            if (rot != std::string::npos && !out.turns.empty()) {
                const double deg = std::atof(line.c_str() + rot + 12);
                out.turns.back() = (((int)std::lround(-deg) % 360) + 360) % 360;
            }
            // "... 1920x1080, 19938 kb/s, 30.01 fps, 30 tbr, ..."
            // A cover picture is a video stream to ffmpeg and is not a
            // lens; counting it gives a DJI .osv three of them.
            const size_t f = line.find(" fps");
            if (f == std::string::npos ||
                line.find("Video:") == std::string::npos ||
                line.find("(attached pic)") != std::string::npos)
                return;
            // The frame size off the same line. The 16-pixel floor is
            // what rejects the fourcc ("0x31637661"), which is also
            // digits on both sides of an x.
            int lw = 0, lh = 0;
            for (size_t i = 1; i + 1 < line.size() && !lw; i++) {
                if (line[i] != 'x') continue;
                size_t b = i, e = i + 1;
                while (b > 0 && std::isdigit((unsigned char)line[b - 1])) b--;
                while (e < line.size() && std::isdigit((unsigned char)line[e])) e++;
                if (b == i || e == i + 1) continue;
                const int w = std::atoi(line.c_str() + b);
                const int h = std::atoi(line.c_str() + i + 1);
                if (w >= 16 && h >= 16) { lw = w; lh = h; }
            }
            if (lw > 0) {
                // "Stream #0:1[0x2](und): Video: ..."
                int file = 0, stream = -1;
                const size_t st = line.find("Stream #");
                if (st != std::string::npos)
                    std::sscanf(line.c_str() + st, "Stream #%d:%d", &file,
                                &stream);
                out.streams.push_back(stream);
                out.tracks.emplace_back(lw, lh);
                out.turns.push_back(0);
                if (out.width == 0) { out.width = lw; out.height = lh; }
            }
            size_t b = f;
            while (b > 0 && (std::isdigit((unsigned char)line[b - 1]) ||
                             line[b - 1] == '.'))
                b--;
            if (b < f) {
                try {
                    out.fps = std::stod(line.substr(b, f - b));
                } catch (...) {}
            }
        },
        cancel);
    if (rc == gui::kSpawnFailed && out.error.empty())
        out.error = "cannot run " + ffmpeg_exe;
    if (out.duration > 0.0 && out.fps > 0.0)
        out.frames = (long long)(out.duration * out.fps);
    if (opened) out.error.clear();   // only a warning on the way in
    return out.duration > 0.0;
}

// ---------------------------------------------------------------------------
// Frames over a pipe
// ---------------------------------------------------------------------------

FfmpegFrames::FfmpegFrames() = default;
FfmpegFrames::~FfmpegFrames() { close(); }

bool FfmpegFrames::open(std::vector<std::string> argv, FfmpegFrameFormat format,
                        std::string& error) {
    close();
    _format = format;
    _at = _end = 0;
    _buf.resize(1 << 16);
    _last_line.clear();
    const bool gray = _format == FfmpegFrameFormat::Gray8;
    const char* pixel_format = gray ? "gray" : sample_bytes() == 2 ? "rgb48be" : "rgb24";
    argv.insert(argv.end(), {"-f", "image2pipe", "-c:v", gray ? "pgm" : "ppm",
                             "-pix_fmt", pixel_format, "-"});
    _proc = std::make_unique<gui::ProcessReader>();
    if (!_proc->start(argv, [this](const std::string& l) { _last_line = l; })) {
        _proc.reset();
        error = "could not run " + argv[0];
        return false;
    }
    return true;
}

int FfmpegFrames::get() {
    if (_at == _end) {
        _at = 0;
        _end = _proc->read(_buf.data(), _buf.size());
        if (_end == 0) return -1;
    }
    return _buf[_at++];
}

bool FfmpegFrames::read_exact(uint8_t* dst, size_t n) {
    const size_t have = std::min(n, _end - _at);
    std::memcpy(dst, _buf.data() + _at, have);
    _at += have;
    for (size_t done = have; done < n;) {
        const size_t got = _proc->read(dst + done, n - done);
        if (got == 0) return false;
        done += got;
    }
    return true;
}

// A PNM header field: whitespace, then decimal digits.
bool FfmpegFrames::read_int(int& v) {
    int c = get();
    while (c >= 0 && std::isspace(c)) c = get();
    if (c < 0 || !std::isdigit(c)) return false;
    v = 0;
    while (c >= 0 && std::isdigit(c)) {
        v = v * 10 + (c - '0');
        c = get();
    }
    // The one whitespace byte after maxval is part of the header.
    return c >= 0 && std::isspace(c);
}

bool FfmpegFrames::finish(std::string& error) {
    const int rc = _proc->finish();
    _proc.reset();
    if (rc == 0) return true;
    error = rc == gui::kSpawnFailed ? "FFmpeg could not be started"
                                    : "FFmpeg failed: " + _last_line;
    return false;
}

bool FfmpegFrames::next(std::vector<uint8_t>& px, int& width, int& height,
                        std::string& error) {
    error.clear();
    if (!_proc) return false;
    const int p = get();
    if (p < 0) {
        finish(error);
        return false;
    }
    int maxval = 0;
    const bool gray = _format == FfmpegFrameFormat::Gray8;
    const int expected_maxval = sample_bytes() == 2 ? 65535 : 255;
    if (p != 'P' || get() != (gray ? '5' : '6') || !read_int(width) ||
        !read_int(height) || !read_int(maxval) || maxval != expected_maxval ||
        width <= 0 || height <= 0) {
        close();
        error = "FFmpeg wrote a picture this could not read";
        return false;
    }
    px.resize((size_t)width * height * (gray ? 1 : 3) * sample_bytes());
    if (!read_exact(px.data(), px.size())) {
        if (finish(error)) error = "FFmpeg stopped mid-picture";
        return false;
    }
    return true;
}

void FfmpegFrames::close() {
    if (!_proc) return;
    _proc->kill();
    _proc->finish();
    _proc.reset();
}

}  // namespace app
