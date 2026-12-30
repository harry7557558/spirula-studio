#pragma once

// ffmpeg as a video decoder, for every tool whose build or device has no
// in-process one: what `ffmpeg -i` says a file holds, and its frames as
// pictures over a pipe. Only `ffmpeg_exe` is needed -- ffprobe is not assumed
// to be installed beside it.

#include "core/HardwareThreads.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace gui { class ProcessReader; }

namespace app {

// -threads under a CPU thread limit, where ffmpeg would take every core: before
// -i for the decoder, before the output for the encoder. Nothing without one.
inline std::vector<std::string> ffmpeg_thread_args() {
    const unsigned n = spirula::cpu_thread_limit();
    if (!n || n >= spirula::logical_processors()) return {};
    return {"-threads", std::to_string(n)};
}

// What an external ffmpeg says about a video. A zero means it did not say.
struct VideoFacts {
    double duration = 0.0;    // seconds
    double fps = 0.0;
    long long frames = 0;     // duration * fps; the container's own count is
                              // not printed by `ffmpeg -i`
    int width = 0, height = 0;   // one frame, before any scaling
    // Video streams but attached pictures, in ffmpeg's order (the built-in
    // demuxer's too). `streams` is each one's index in the file, for
    // `-map 0:N`: `0:v:N` would count a cover picture.
    std::vector<std::pair<int, int>> tracks;
    std::vector<int> streams;
    // Per track, the clockwise turn in degrees its display matrix asks for:
    // what ffmpeg applies by itself unless told -noautorotate.
    std::vector<int> turns;
    std::string error;   // what ffmpeg said first, when it could not read the file
};
bool ffmpeg_probe_video(const std::string& ffmpeg_exe, const std::string& path,
                        VideoFacts& out, const std::atomic<bool>& cancel);

// Where a message says to name an ffmpeg that is installed but not found: the
// GUI's Tool locations, or the --ffmpeg flag.
enum class FfmpegPathAt { Settings, Flag };

// No ffmpeg at `exe`: what it is for, how to install it here, and where to name
// one. `why`, when known, is what kept the built-in decoder from the file.
std::string ffmpeg_missing_text(const std::string& exe, FfmpegPathAt at,
                                const std::string& why = "");

// Whether `text` is ffmpeg_missing_text(), in whatever language it was made: a
// panel shows it as something to do rather than as an error.
bool is_ffmpeg_missing_text(const std::string& text);

// Why `exe` could not read a file: missing, not starting, or `said`, its own
// words. Empty when it runs and said nothing. Starts ffmpeg to find out.
std::string ffmpeg_failure_text(const std::string& exe, const std::string& said,
                                FfmpegPathAt at, const std::atomic<bool>& cancel,
                                const std::string& why = "");

// A line ffmpeg logged, without the "[mov @ 0x5581...]" in front of it.
std::string ffmpeg_message(const std::string& line);

enum class FfmpegFrameFormat { Gray8, Rgb8, Rgb48Be };

// One ffmpeg decoding to a pipe as PPM (RGB) or PGM (grey) pictures. Each
// carries its own size, so an autorotated or scaled stream needs no guess at
// what ffmpeg made of it.
class FfmpegFrames {
public:
    FfmpegFrames();
    ~FfmpegFrames();
    FfmpegFrames(const FfmpegFrames&) = delete;
    FfmpegFrames& operator=(const FfmpegFrames&) = delete;
    // `argv` is the command up to the output, which this appends.
    bool open(std::vector<std::string> argv, FfmpegFrameFormat format,
              std::string& error);
    // The next picture; false at the end of the stream with `error` empty, or
    // on a failure with it set. RGB48 samples are big-endian byte pairs.
    bool next(std::vector<uint8_t>& px, int& width, int& height,
              std::string& error);
    int sample_bytes() const { return _format == FfmpegFrameFormat::Rgb48Be ? 2 : 1; }
    // Stops the child if it is still running.
    void close();

private:
    int get();
    bool read_exact(uint8_t* dst, size_t n);
    bool read_int(int& v);
    bool finish(std::string& error);

    std::unique_ptr<gui::ProcessReader> _proc;
    std::vector<uint8_t> _buf;
    size_t _at = 0, _end = 0;
    FfmpegFrameFormat _format = FfmpegFrameFormat::Rgb8;
    std::string _last_line;   // of its stderr: what a failure says
};

}  // namespace app
