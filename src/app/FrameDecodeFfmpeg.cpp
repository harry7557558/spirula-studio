// FrameDecodeFfmpeg.cpp -- app/FrameDecode.h's ffmpeg decoder: one child per
// track, each writing pictures to a pipe, read in lockstep.

#include "app/FrameDecode.h"
#include "app/CubeLut.h"

#include "app/FrameSharpness.h"
#include "app/gui/Subprocess.h"
#include "i18n/catalog/Log.h"
#include "nn/core/Log.h"
#include "nn/core/Parallel.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <future>
#include <memory>
#include <random>
#include <thread>

namespace fs = std::filesystem;

namespace app {

namespace lmsg = spirula::i18n::msg::log;

namespace {

// -fps_mode came in ffmpeg 5.1 for -vsync, deprecated from then on, and
// -/filter in 7.0 for -filter_script, since removed. A version this cannot
// read is taken to be a recent build.
struct FfmpegSpelling {
    bool fps_mode = true, slash_file = true;
};

FfmpegSpelling ffmpeg_spelling(const std::string& exe) {
    int major = -1, minor = 0;
    std::atomic<bool> never{false};
    gui::run_process({exe, "-hide_banner", "-version"}, "",
                     [&](const std::string& line) {
                         // release builds of some packagers read "n6.1.1"
                         if (major < 0 && std::sscanf(line.c_str(), "ffmpeg version %d.%d",
                                                      &major, &minor) < 1)
                             std::sscanf(line.c_str(), "ffmpeg version n%d.%d", &major, &minor);
                     },
                     never);
    FfmpegSpelling s;
    s.fps_mode = major < 0 || major > 5 || (major == 5 && minor >= 1);
    s.slash_file = major < 0 || major >= 7;
    return s;
}

double span_fps(const VideoFacts& f) { return f.fps > 1.0 ? f.fps : 30.0; }

// Everything before the output. Every decoded frame comes out exactly once, in
// presentation order: a frame's place in this stream, plus the clip's first
// frame, is the index it is named by, as it is for the built-in decoder.
std::vector<std::string> decode_args(const FrameExtractJob& o, const VideoFacts& f,
                                     int track, bool auto_rotate,
                                     const std::string& filters, const FrameSpan& span,
                                     const std::string& script = "") {
    static const FfmpegSpelling spelling = ffmpeg_spelling(o.ffmpeg_exe);
    const int stream = track < (int)f.streams.size() ? f.streams[track] : -1;
    std::vector<std::string> a{o.ffmpeg_exe, "-nostdin", "-hide_banner",
                               "-loglevel", "error", "-hwaccel", "none"};
    if (!auto_rotate) a.push_back("-noautorotate");
    if (span.first > 0) {
        // Half a frame early, so rounding cannot skip the first one. Exact on
        // a constant-rate file; a variable-rate one is off by what it varies.
        char at[32];
        std::snprintf(at, sizeof at, "%.6f", ((double)span.first - 0.5) / span_fps(f));
        a.insert(a.end(), {"-ss", at});
    }
    const std::vector<std::string> threads = ffmpeg_thread_args();
    a.insert(a.end(), threads.begin(), threads.end());
    a.insert(a.end(), {"-i", o.input, "-map",
                       stream >= 0 ? "0:" + std::to_string(stream)
                                   : "0:v:" + std::to_string(track)});
    if (!script.empty())   // a file holding the filters, read in their place
        a.insert(a.end(),
                 {spelling.slash_file ? "-/filter:v" : "-filter_script:v", script});
    else if (!filters.empty())
        a.insert(a.end(), {"-vf", filters});
    a.insert(a.end(), {spelling.fps_mode ? "-fps_mode" : "-vsync", "passthrough"});
    return a;
}

// What video::ConvertOpts does, as filters: the built-in decoder's size
// rounding, then the extra turn clockwise.
std::string convert_filters(const FrameExtractJob& o) {
    std::string f;
    if (o.scale != 1.0f) {
        char b[128];
        std::snprintf(b, sizeof b,
                      "scale='max(1,trunc(iw*%.9g+0.5))':'max(1,trunc(ih*%.9g+0.5))'"
                      ":flags=area",
                      o.scale, o.scale);
        f = b;
    }
    const int r = ((o.rotate % 360) + 360) % 360;
    const char* turn = r == 90 ? "transpose=clock" : r == 180 ? "hflip,vflip"
                                   : r == 270 ? "transpose=cclock" : "";
    if (*turn) f += (f.empty() ? "" : ",") + std::string(turn);
    return f;
}

std::string join_filters(std::initializer_list<std::string> parts) {
    std::string out;
    for (const std::string& p : parts)
        if (!p.empty()) out += (out.empty() ? "" : ",") + p;
    return out;
}

// One decode's filters in a temporary file, for a chain no command line
// holds: Windows stops at 32,767 characters. Removed when the decode ends.
struct FilterScript {
    std::string path;

    FilterScript() = default;
    FilterScript(const FilterScript&) = delete;
    FilterScript& operator=(const FilterScript&) = delete;
    ~FilterScript() {
        std::error_code ec;
        if (!path.empty()) fs::remove(path, ec);
    }

    bool write(const std::string& filters) {
        try {
            char name[96];
            std::snprintf(
                name, sizeof name, "spirula-frames-%llx-%llx-%08x.txt",
                (unsigned long long)std::chrono::steady_clock::now()
                    .time_since_epoch().count(),
                (unsigned long long)std::hash<std::thread::id>()(
                    std::this_thread::get_id()),
                (unsigned)std::random_device()());
            const fs::path file = fs::temp_directory_path() / name;
            path = file.string();
            std::ofstream out(file, std::ios::binary);
            out.write(filters.data(), (std::streamsize)filters.size());
            out.close();
            return !out.fail();
        } catch (const std::exception&) {
            return false;
        }
    }
};

struct Rgb48Frame {
    std::vector<uint8_t> data;
    int width = 0, height = 0;
};

void size_rgb8(const Rgb48Frame& src, nn::Image& dst) {
    dst.width = src.width;
    dst.height = src.height;
    dst.channels = 3;
    dst.data.resize((size_t)src.width * src.height * 3);
}

void quantize_rgb48be(const Rgb48Frame& src, nn::Image& dst) {
    size_rgb8(src, dst);
    for (size_t i = 0; i < dst.data.size(); i++) {
        const unsigned v = (unsigned)src.data[i * 2] * 256 + src.data[i * 2 + 1];
        dst.data[i] = (uint8_t)((v + 128) / 257);
    }
}

// Match the native luma thumbnail's box sampling and rounding.
void luma_box(const uint8_t* y, int sw, int sh, int ow, int oh, uint8_t* out) {
    for (int oy = 0; oy < oh; oy++) {
        const int y0 = (int)((int64_t)oy * sh / oh);
        const int y1 = std::min(sh, std::max(y0 + 1, (int)((int64_t)(oy + 1) * sh / oh)));
        for (int ox = 0; ox < ow; ox++) {
            const int x0 = (int)((int64_t)ox * sw / ow);
            const int x1 =
                std::min(sw, std::max(x0 + 1, (int)((int64_t)(ox + 1) * sw / ow)));
            float sum = 0.0f;
            for (int yy = y0; yy < y1; yy++)
                for (int xx = x0; xx < x1; xx++) sum += (float)y[(size_t)yy * sw + xx];
            const float v = sum / float((x1 - x0) * (y1 - y0));
            out[(size_t)oy * ow + ox] = (uint8_t)std::min(255.0f, std::max(0.0f, v + 0.5f));
        }
    }
}

}  // namespace

bool decode_grey_ffmpeg(const FrameExtractJob& o, const FrameExtractSinks& sinks,
                        const VideoFacts& facts, const std::vector<int>& tracks,
                        const GreyPlan& plan, const GreySink& on_frame, int64_t& last,
                        std::string& error) {
    last = -1;
    const size_t n = tracks.size();
    GreySource src;
    src.fps = span_fps(facts);
    src.frames = facts.frames;
    for (int k : tracks) {
        if (k < 0 || k >= (int)facts.tracks.size()) {
            error = "no video track " + std::to_string(k);
            return false;
        }
        src.sizes.push_back(facts.tracks[(size_t)k]);
    }
    src.span = clip_frames(o, src.fps);
    const GreyFormat fmt = plan(src);
    if (fmt.sizes.size() != n) {
        error = "grey scan: no size for a track";
        return false;
    }
    const int stride = std::max(1, fmt.stride);
    // Unturned source frames, as the built-in decoder hands them over. Where
    // colour is asked for the pipe stays one grey picture: the luma plane, and
    // under it a small picture's red, green and blue planes side by side.
    const bool colour = fmt.rgb_every > 0 && fmt.rgb_side > 0;
    std::vector<std::pair<int, int>> thumb(n, {0, 0});
    std::vector<std::unique_ptr<FfmpegFrames>> ff;
    for (size_t k = 0; k < n; k++) {
        std::string filters = "extractplanes=y,format=gray";
        const int w = src.sizes[k].first, h = src.sizes[k].second;
        const double s = std::min(1.0 / 3.0, (double)fmt.rgb_side / std::max(1, std::max(w, h)));
        const int cw = (int)(w * s), ch = (int)(h * s);
        if (colour && cw > 0 && ch > 0) {
            char b[320];
            std::snprintf(b, sizeof b,
                          "split[a][b];[a]extractplanes=y,format=gray[y];"
                          "[b]scale=%d:%d:flags=neighbor,format=gbrp,extractplanes=r+g+b[r][g][u];"
                          "[r][g][u]hstack=inputs=3,pad=%d:%d:0:0,format=gray[c];[y][c]vstack",
                          cw, ch, w, ch);
            filters = b;
            thumb[k] = {cw, ch};
        }
        ff.push_back(std::make_unique<FfmpegFrames>());
        if (!ff[k]->open(decode_args(o, facts, tracks[k], false, filters, src.span),
                         FfmpegFrameFormat::Gray8, error))
            return false;
    }
    std::vector<uint8_t> luma;
    int lw = 0, lh = 0;
    int64_t delivered = 0;
    for (int64_t index = src.span.first;; index++) {
        if (sinks.cancel && sinks.cancel->load()) {
            error = "cancelled";
            return false;
        }
        const bool take = index % stride == 0 && !src.span.past(index);
        const bool coloured = take && colour && delivered % fmt.rgb_every == 0;
        GreyInstant at;
        at.index = index;
        at.grey.resize(n);
        if (coloured) at.rgb.resize(n);
        for (size_t k = 0; k < n; k++) {
            if (!ff[k]->next(luma, lw, lh, error)) return error.empty();
            if (!take) continue;
            // A stream that changed size part-way has no small picture under it.
            const int cw = thumb[k].first, ch = lw >= 3 * thumb[k].first ? thumb[k].second : 0;
            const int yh = lh - ch;
            if (yh <= 0) continue;
            at.grey[k].resize((size_t)fmt.sizes[k].first * fmt.sizes[k].second);
            luma_box(luma.data(), lw, yh, fmt.sizes[k].first, fmt.sizes[k].second,
                     at.grey[k].data());
            if (!coloured || ch == 0) continue;
            nn::Image& im = at.rgb[k];
            im.width = cw;
            im.height = ch;
            im.channels = 3;
            im.data.resize((size_t)cw * ch * 3);
            for (int y = 0; y < ch; y++) {
                const uint8_t* row = luma.data() + (size_t)(yh + y) * lw;
                uint8_t* out = im.data.data() + (size_t)y * cw * 3;
                for (int x = 0; x < cw; x++, out += 3) {
                    out[0] = row[x];
                    out[1] = row[cw + x];
                    out[2] = row[2 * cw + x];
                }
            }
        }
        if (src.span.past(index)) return true;
        if (take) {
            delivered++;
            if (sinks.scanning)
                sinks.scanning(index + 1 - src.span.first, src.span.length(src.frames));
            if (!on_frame(at)) return true;
        }
        last = index;
    }
}

bool decode_lockstep_ffmpeg(const FrameExtractJob& o, const FrameExtractSinks& sinks,
                            const VideoFacts& facts, const std::vector<int>& tracks,
                            bool convert, const std::vector<int64_t>& plan,
                            FrameExtractStats& t, std::string& error,
                            const InstantSink& on_frame) {
    const size_t n = tracks.size();
    const int keep = o.keep;
    std::shared_ptr<const CubeLut> lut;
    if (!o.lut.empty()) {
        lut = cube_lut_cached(o.lut, error);
        if (!lut) return false;
    }
    const FrameSpan span = clip_frames(o, span_fps(facts));
    SelectClock clock{o.keep, o.skip, plan, 0};
    clock.span = span;
    // ffmpeg drops every frame but the candidates before the colour conversion,
    // so the k-th picture out is the clock's k-th candidate: a fixed rate by
    // arithmetic, a plan by its windows, thousands of them, in a script file.
    const std::vector<FrameRun> runs = plan_runs(clock);
    std::string select;
    if (plan.empty()) {
        // `n` restarts at the clip; the clock counts from the file's start.
        char b[128];
        const long long at = (long long)span.first;
        if (keep == 0)
            std::snprintf(b, sizeof b, "select='not(mod(n+%lld,%d))'", at, o.skip);
        else
            std::snprintf(b, sizeof b, "select='lt(mod(n+%lld,%d),%d)'", at + keep,
                          o.skip, keep);
        select = b;
    } else if (!runs.empty()) {
        select = "select='" + select_expr(runs, span.first) + "'";
    }
    const std::string look = join_filters({convert ? convert_filters(o) : "",
                                           lut ? "format=rgb48be" : "format=rgb24"});
    // Declared before the children, so they have stopped when it is removed.
    FilterScript script;
    bool scripted = !runs.empty() && script.write(join_filters({select, look}));
    bool filtered = plan.empty() || scripted;
    std::vector<std::unique_ptr<FfmpegFrames>> ff(n);
    auto spawn = [&] {
        const std::string filters = join_filters({plan.empty() ? select : "", look});
        for (size_t k = 0; k < n; k++) {
            ff[k] = std::make_unique<FfmpegFrames>();
            if (!ff[k]->open(decode_args(o, facts, tracks[k], convert && o.auto_rotate,
                                         filters, span, scripted ? script.path : ""),
                             lut ? FfmpegFrameFormat::Rgb48Be : FfmpegFrameFormat::Rgb8,
                             error))
                return false;
        }
        return true;
    };
    // An ffmpeg that fails before its first picture may have refused the
    // script: it is started again without one and every frame is read.
    std::string refused;
    auto read_all = [&](const std::string& why) {
        refused = why;
        error.clear();
        scripted = filtered = false;
        clock.next = 0;
        return spawn();
    };
    if (!spawn() && !(scripted && read_all(std::string(error)))) return false;
    // A plan's script passes nothing after its last window, so reading stops.
    auto past = [&](int64_t f) {
        return span.past(f) || (scripted && f > runs.back().last);
    };

    // Only the best instant of the window is held: the window's argmax, as the
    // built-in decoder takes it, without keeping `keep` pictures a track.
    PickRule rule{o.blur_reject, o.blur_neighbour, o.similar_bits};
    const bool judge = rule.on() || (bool)sinks.judged;
    std::unique_ptr<EdgeMeter> meter;
    if (rule.max_blur > 0.0f) meter = std::make_unique<EdgeMeter>();
    std::vector<nn::Image> cur(lut ? 0 : n), best(n);
    std::vector<Rgb48Frame> wide_cur(lut ? n : 0), wide_best(lut ? n : 0);
    std::vector<std::vector<float>> score_scratch(n);
    // The reader scores each candidate before it reads the next, so the score
    // takes the cores: all of them for one track, a share when tracks read at once.
    const unsigned score_threads =
        std::max(1u, nn::parallel_threads() / (unsigned)std::max<size_t>(n, 1));
    auto grade = [&](size_t k) {
        size_rgb8(wide_best[k], best[k]);
        apply_cube_lut_rgb48be(*lut, wide_best[k].data.data(), best[k].data.data(),
                              (size_t)best[k].width * best[k].height);
    };
    std::vector<double> score(n), score_ms(n);
    std::vector<std::string> errs(n);
    double best_score = -1.0;
    int64_t best_index = -1, i = span.first - 1;
    bool held = false;
    int written = 0;

    while (o.max_frames <= 0 || written < o.max_frames) {
        if (sinks.cancel && sinks.cancel->load()) {
            error = "cancelled";
            return false;
        }
        int64_t next = i + 1;
        if (filtered)
            while (!past(next) && !clock.candidate(next)) ++next;
        if (past(next)) break;
        const bool cand = filtered || clock.candidate(next);
        const bool measure = cand && keep != 0;
        auto read = [&](size_t k) {
            auto read_picture = [&](auto& im) {
                if (!ff[k]->next(im.data, im.width, im.height, errs[k])) return false;
                if (measure) {
                    const double t0 = nn::now_ms();
                    score[k] = ff[k]->sample_bytes() == 2
                                   ? sharpness_score_rgb48be(im.data.data(), im.width,
                                                            im.height, score_scratch[k],
                                                            score_threads)
                                   : sharpness_score(im.data.data(), im.width, im.height,
                                                     score_scratch[k], score_threads);
                    score_ms[k] = nn::now_ms() - t0;
                }
                return true;
            };
            if (lut) return read_picture(wide_cur[k]);
            cur[k].channels = 3;
            return read_picture(cur[k]);
        };
        const double t0 = nn::now_ms();
        bool got = true;
        if (n == 1) {
            got = read(0);
        } else {
            std::vector<std::future<bool>> pending;
            for (size_t k = 0; k < n; k++)
                pending.push_back(std::async(std::launch::async, read, k));
            for (auto& p : pending) got = p.get() && got;
        }
        const double scoring =
            measure ? *std::max_element(score_ms.begin(), score_ms.end()) : 0.0;
        t.decode += nn::now_ms() - t0 - scoring;
        t.sharpness += scoring;
        if (!got) {
            const auto failed =
                std::find_if(errs.begin(), errs.end(),
                             [](const std::string& e) { return !e.empty(); });
            if (failed == errs.end()) break;   // end of stream
            if (!scripted || i != span.first - 1) {
                error = *failed;
                return false;
            }
            if (!read_all(std::string(*failed))) return false;
            continue;
        }
        if (!refused.empty()) {
            log_line(sinks, spirula::i18n::format(lmsg::video_select_refused, {refused}));
            refused.clear();
        }
        if (sinks.progress && (t.decoded + next - i) / 32 != t.decoded / 32)
            sinks.progress(t.written, t.decoded + next - i);
        t.decoded += next - i;
        i = next;
        if (!cand) continue;
        if (measure) ++t.measured;

        double s = 0;
        for (size_t k = 0; k < n; k++) s += measure ? score[k] : 0.0;
        if (!held || s > best_score) {
            if (lut) wide_best.swap(wide_cur);
            else best.swap(cur);
            best_score = s;
            best_index = i;
            held = true;
        }
        if (!clock.step(i)) continue;
        held = false;
        bool graded_first = false;
        if (judge) {
            FramePick p;
            p.index = best_index;
            const double t1 = nn::now_ms();
            // Reuse track 0's output for ungraded judgement, then overwrite it.
            if (lut) quantize_rgb48be(wide_best[0], best[0]);
            measure_pick(p, best[0].data.data(), best[0].width, best[0].height, meter.get());
            t.sharpness += nn::now_ms() - t1;
            rule.judge(p);
            if (sinks.judged) {
                if (lut) {
                    grade(0);
                    graded_first = true;
                }
                sinks.judged(p, best[0]);
            }
            if (p.verdict != PickVerdict::Kept) {
                ++(p.verdict == PickVerdict::Blurry ? t.blurry : t.similar);
                continue;
            }
        }
        if (lut)
            for (size_t k = 0; k < n; k++)
                if (k != 0 || !graded_first) grade(k);
        std::string err;
        if (!on_frame(best, best_index, err)) {
            log_line(sinks, "frame " + std::to_string(best_index) + ": " + err);
        } else {
            ++written;
            if (sinks.progress) sinks.progress(t.written, t.decoded);
        }
        held = false;
    }
    return true;
}

}  // namespace app
