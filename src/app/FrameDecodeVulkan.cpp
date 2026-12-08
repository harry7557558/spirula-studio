// FrameDecodeVulkan.cpp -- app/FrameDecode.h's in-process decoder, and the
// entry points of app/FrameExtract.h that exist only where it does.

#include "app/FrameDecode.h"
#include "app/CubeLut.h"

#include "nn/core/Log.h"
#include "nn/Device.h"
#include "sam/Sam.h"
#include "video/Demuxer.h"
#include "video/VideoPipeline.h"

#include <algorithm>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>

namespace app {

// ---------------------------------------------------------------------------
// Grey scans
// ---------------------------------------------------------------------------

// Tracks decoded in step and reduced on the GPU, so a frame costs a few tens
// of kilobytes over the bus. A pass of its own is cheaper than holding a
// video's worth of pictures until a plan is known.
bool decode_grey_vulkan(const FrameExtractJob& o, const FrameExtractSinks& sinks,
                        const std::vector<int>& tracks, const GreyPlan& plan,
                        const GreySink& on_frame, int64_t& last, std::string& error,
                        bool& startup_failed) {
    startup_failed = false;
    last = -1;
    auto cancelled = [&]() {
        if (!sinks.cancel || !sinks.cancel->load()) return false;
        error = "cancelled";
        return true;
    };
    if (cancelled()) return false;
    const size_t n = tracks.size();
    std::vector<std::unique_ptr<video::VideoPipeline>> pipe;
    for (size_t k = 0; k < n; k++) {
        pipe.push_back(std::make_unique<video::VideoPipeline>());
        if (!pipe[k]->open(o.input, tracks[k], 1, error)) {
            if (!cancelled()) startup_failed = true;
            return false;
        }
    }
    GreySource src;
    const video::TrackInfo& info = pipe[0]->track();
    src.fps = info.fps > 1.0 ? info.fps : 30.0;
    src.frames = info.frame_count;
    for (size_t k = 0; k < n; k++)
        src.sizes.push_back({pipe[k]->track().width, pipe[k]->track().height});
    src.span = clip_frames(o, src.fps);
    const GreyFormat fmt = plan(src);
    if (fmt.sizes.size() != n) {
        error = "grey scan: no size for a track";
        return false;
    }
    const int stride = std::max(1, fmt.stride);
    if (src.span.first > 0)
        for (size_t k = 0; k < n; k++) {
            // A container with no index stays at frame 0, which only costs time.
            int64_t landed = 0;
            std::string seek_error;
            pipe[k]->seek(src.span.first, landed, seek_error);
        }

    std::vector<video::FrameHandle> h(n);
    int64_t delivered = 0;
    auto release = [&]() {
        for (size_t k = 0; k < n; k++)
            if (h[k].valid()) pipe[k]->release(h[k]);
    };
    for (;;) {
        if (cancelled()) return false;
        // Track 0 leads; the others are brought to its frame.
        if (!pipe[0]->next(h[0], error)) return error.empty();
        const int64_t index = h[0].index;
        bool ended = false;
        for (size_t k = 1; k < n && !ended; k++)
            do {
                if (h[k].valid()) pipe[k]->release(h[k]);
                if (!pipe[k]->next(h[k], error)) ended = true;
            } while (!ended && h[k].index < index);
        if (ended) {
            release();
            return error.empty();
        }
        if (src.span.past(index)) {
            release();
            return true;
        }
        if (index >= src.span.first && index % stride == 0) {
            GreyInstant at;
            at.index = index;
            at.grey.resize(n);
            for (size_t k = 0; k < n; k++)
                if (!pipe[k]->toGray(h[k], fmt.sizes[k].first, fmt.sizes[k].second, at.grey[k],
                                     error)) {
                    release();
                    return false;
                }
            if (fmt.rgb_every > 0 && fmt.rgb_side > 0 && delivered++ % fmt.rgb_every == 0) {
                at.rgb.resize(n);
                for (size_t k = 0; k < n; k++) {
                    video::ConvertOpts co;
                    co.scale = std::min(1.0f, (float)fmt.rgb_side /
                                                  (float)std::max(src.sizes[k].first, src.sizes[k].second));
                    if (!pipe[k]->toImage(h[k], co, at.rgb[k], error)) {
                        release();
                        return false;
                    }
                }
            }
            if (sinks.scanning)
                sinks.scanning(index + 1 - src.span.first, src.span.length(src.frames));
            if (!on_frame(at)) {
                release();
                return true;
            }
        }
        last = index;
        release();
    }
}

// ---------------------------------------------------------------------------
// Extraction
// ---------------------------------------------------------------------------

namespace {

// The look's LUT on the GPU conversion, which maps it before the 8-bit
// rounding: a 10-bit log capture keeps its precision through the expansion.
// `held` keeps the table alive for as long as `conv` points into it.
bool convert_lut(const std::string& spec, video::ConvertOpts& conv,
                 std::shared_ptr<const CubeLut>& held, std::string& error) {
    if (spec.empty()) return true;
    held = cube_lut_cached(spec, error);
    if (!held) return false;
    conv.lut = held->rgb.data();
    conv.lut_size = held->size;
    conv.lut_serial = held->serial;
    for (int c = 0; c < 3; c++) {
        conv.lut_min[c] = held->domain_min[c];
        conv.lut_max[c] = held->domain_max[c];
    }
    return true;
}

// One instant's converted tracks laid out as `l`'s canvas.
bool build_canvas(const Pano360Layout& l, const std::vector<nn::Image>& img,
                  std::vector<uint8_t>& canvas, std::string& error) {
    for (size_t k = 0; k < img.size(); k++)
        if (img[k].width != l.track_w || img[k].height != l.track_h) {
            error = "track " + std::to_string(k) + " is not the size the"
                    " 360 layout was detected at";
            return false;
        }
    canvas.resize((size_t)l.canvasW() * l.canvasH() * 3);
    pano360_canvas(l, img[0].data.data(), img.size() > 1 ? img[1].data.data() : nullptr,
                   canvas.data());
    return true;
}

void resample(const Pano360Layout& l, const Pano360Remap& map,
              const std::vector<uint8_t>& canvas, nn::Image& out) {
    out.width = map.width;
    out.height = map.height;
    out.channels = 3;
    out.data.resize((size_t)map.width * map.height * 3);
    pano360_apply(map, canvas.data(), l.canvasW(), l.canvasH(), 0, out.data.data());
}

// One instant's converted tracks as `look` writes `folder` of it: the lens cut
// out of a packed frame, or the 360 canvas resampled through `map`.
bool compose_frame(const FrameLook& look, int folder, std::vector<nn::Image>& img,
                   const Pano360Remap& map, std::vector<uint8_t>& canvas,
                   nn::Image& out, std::string& error) {
    if (!look.pano()) {
        if (look.packed_lenses >= 2) {
            std::vector<uint8_t> lens;
            packed_lens_crop(img[0].data.data(), img[0].width, img[0].height,
                             img[0].channels, look.packed_lenses, folder, lens,
                             img[0].width, img[0].height);
            img[0].data.swap(lens);
        }
        out = std::move(img[0]);
        return true;
    }
    if (!build_canvas(look.eac, img, canvas, error)) return false;
    resample(look.eac, map, canvas, out);
    return true;
}

}  // namespace

// Several tracks decoded in lockstep under one sharpness window; the score is
// summed over the tracks.
bool decode_lockstep_vulkan(const FrameExtractJob& o, const FrameExtractSinks& sinks,
                            const std::vector<int>& tracks, bool convert,
                            const std::vector<int64_t>& plan, FrameExtractStats& t,
                            std::string& error, const InstantSink& on_frame,
                            bool& startup_failed) {
    startup_failed = false;
    if (sinks.cancel && sinks.cancel->load()) {
        error = "cancelled";
        return false;
    }
    const size_t n = tracks.size();
    video::ConvertOpts conv;
    if (convert) {
        conv.scale = o.scale;
        conv.rotate = o.rotate;
    }
    std::shared_ptr<const CubeLut> lut;
    if (!convert_lut(o.lut, conv, lut, error)) return false;
    std::vector<std::unique_ptr<video::VideoPipeline>> pipe;
    for (size_t k = 0; k < n; k++) {
        if (sinks.cancel && sinks.cancel->load()) {
            error = "cancelled";
            return false;
        }
        pipe.push_back(std::make_unique<video::VideoPipeline>());
        if (!pipe[k]->open(o.input, tracks[k], std::max(o.keep, 1), error)) {
            if (sinks.cancel && sinks.cancel->load()) error = "cancelled";
            else startup_failed = true;
            return false;
        }
    }

    struct Buffered {
        std::vector<video::FrameHandle> h;
        int64_t index = 0;
    };
    std::deque<Buffered> window;
    const int keep = o.keep;
    PickRule rule{o.blur_reject, o.blur_neighbour, o.similar_bits};
    const bool judge = rule.on() || (bool)sinks.judged;
    std::unique_ptr<EdgeMeter> meter;
    if (rule.max_blur > 0.0f) meter = std::make_unique<EdgeMeter>();
    SelectClock clock{o.keep, o.skip, plan, 0};
    clock.span = clip_frames(o, pipe[0]->track().fps > 1.0 ? pipe[0]->track().fps : 30.0);
    int written = 0;
    bool measured_pending = false;

    // To the keyframe before the clip, then every track brought level with
    // the one that landed latest, the frame each one stops at held for the loop.
    std::vector<video::FrameHandle> ahead(n);
    auto release_ahead = [&]() {
        for (size_t k = 0; k < n; k++)
            if (ahead[k].valid()) pipe[k]->release(ahead[k]);
    };
    if (clock.span.first > 0) {
        int64_t floor_index = 0;
        for (size_t k = 0; k < n; k++) {
            int64_t landed = 0;
            std::string seek_error;
            if (pipe[k]->seek(clock.span.first, landed, seek_error))
                floor_index = std::max(floor_index, landed);
        }
        for (size_t k = 0; k < n; k++)
            while (!ahead[k].valid() || ahead[k].index < floor_index) {
                if (ahead[k].valid()) pipe[k]->release(ahead[k]);
                if (!pipe[k]->next(ahead[k], error)) {
                    release_ahead();
                    return error.empty();
                }
            }
    }

    auto release = [&](Buffered& b) {
        for (size_t k = 0; k < n; k++) pipe[k]->release(b.h[k]);
    };
    auto drain = [&]() {
        for (auto& b : window) release(b);
        window.clear();
    };

    auto flush_window = [&](bool write) {
        if (window.empty()) return true;
        if (write) {
            if (measured_pending) {
                const double t0 = nn::now_ms();
                for (size_t k = 0; k < n; k++) pipe[k]->flushSharpness();
                t.sharpness += nn::now_ms() - t0;
                measured_pending = false;
            }
            size_t best = 0;
            if (keep != 0) {
                float best_score = -1.0f;
                for (size_t i = 0; i < window.size(); ++i) {
                    // Each track sees its share of the scene; the sum is the
                    // whole capture's.
                    float s = 0;
                    for (size_t k = 0; k < n; k++) s += pipe[k]->sharpness(window[i].h[k]);
                    if (s > best_score) {
                        best_score = s;
                        best = i;
                    }
                }
            }
            const Buffered& chosen = window[best];

            double t0 = nn::now_ms();
            std::vector<nn::Image> imgs(n);
            std::string err;
            bool ok = true;
            for (size_t k = 0; k < n && ok; k++)
                ok = pipe[k]->toImage(chosen.h[k], conv, imgs[k], err);
            t.convert += nn::now_ms() - t0;
            if (!ok) {
                error = "frame " + std::to_string(chosen.index) + ": " + err;
                drain();
                return false;
            }
            if (judge) {
                FramePick p;
                p.index = chosen.index;
                if (imgs[0].channels == 3) {
                    const double t1 = nn::now_ms();
                    // A packed rig is cut apart later: the whole picture is measured.
                    measure_pick(p, imgs[0].data.data(), imgs[0].width, imgs[0].height,
                                 meter.get(), pipe[0]->rgbDevice());
                    t.sharpness += nn::now_ms() - t1;
                }
                rule.judge(p);
                if (sinks.judged) sinks.judged(p, imgs[0]);
                if (p.verdict != PickVerdict::Kept) {
                    ++(p.verdict == PickVerdict::Blurry ? t.blurry : t.similar);
                    drain();
                    return true;
                }
            }
            ok = on_frame(imgs, chosen.index, err);
            if (!ok) {
                log_line(sinks, "frame " + std::to_string(chosen.index) + ": " + err);
            } else {
                ++written;
                if (sinks.progress) sinks.progress(t.written, t.decoded);
            }
        }
        drain();
        return true;
    };

    while (o.max_frames <= 0 || written < o.max_frames) {
        if (sinks.cancel && sinks.cancel->load()) {
            error = "cancelled";
            release_ahead();
            drain();
            return false;
        }
        Buffered b;
        b.h.resize(n);
        const double t0 = nn::now_ms();
        bool got = true;
        for (size_t k = 0; k < n && got; k++) {
            if (ahead[k].valid()) {
                b.h[k] = ahead[k];
                ahead[k] = {};
            } else {
                got = pipe[k]->next(b.h[k], error);
            }
        }
        t.decode += nn::now_ms() - t0;
        if (!got) {
            // One track ending first leaves the others' pictures held; release
            // them so a future caller can reopen without a full pool.
            for (size_t k = 0; k < n; k++)
                if (b.h[k].valid()) pipe[k]->release(b.h[k]);
            release_ahead();
            drain();
            return error.empty();   // end of stream
        }
        // Also between writes: a plan that keeps nothing for a while still reads.
        if (++t.decoded % 32 == 0 && sinks.progress) sinks.progress(t.written, t.decoded);

        b.index = b.h[0].index;
        if (clock.span.past(b.index)) {
            release(b);
            break;
        }
        if (!clock.candidate(b.index)) {
            release(b);
            continue;
        }
        if (keep != 0) {
            const double t1 = nn::now_ms();
            for (size_t k = 0; k < n; k++) pipe[k]->queueSharpness(b.h[k]);
            t.sharpness += nn::now_ms() - t1;
            measured_pending = true;
            ++t.measured;
        }
        window.push_back(std::move(b));
        if ((int)window.size() > std::max(keep, 1)) {
            release(window.front());
            window.pop_front();
        }
        if (clock.step(b.index) && !flush_window(true)) {
            release_ahead();
            return false;
        }
    }
    flush_window(false);
    return true;
}

// ---------------------------------------------------------------------------
// Entry points
// ---------------------------------------------------------------------------

std::string video_decode_availability() {
    return video::VideoPipeline::availability();
}

int video_track_count(const std::string& path, std::string& error) {
    // The demuxer alone: creating a video session per track just to count them
    // would be several hundred megabytes of DPB for nothing.
    auto demux = video::open_demuxer(path, error);
    if (!demux) return 0;
    return (int)demux->tracks().size();
}

std::vector<std::pair<int, int>> video_track_sizes(const std::string& path,
                                                   std::string& error) {
    std::vector<std::pair<int, int>> out;
    auto demux = video::open_demuxer(path, error);
    if (!demux) return out;
    for (const video::TrackInfo& t : demux->tracks())
        out.emplace_back(t.width, t.height);
    return out;
}

std::vector<sfm::ExifTransform> video_track_turns(const std::string& path,
                                                  std::string& error) {
    std::vector<sfm::ExifTransform> out;
    auto demux = video::open_demuxer(path, error);
    if (!demux) return out;
    for (const video::TrackInfo& t : demux->tracks())
        out.push_back({((t.rotate % 360) + 360) % 360 / 90, t.mirror});
    return out;
}

sfm::ExifTransform fold_auto_rotate(const std::string& path,
                                    const std::vector<int>& tracks,
                                    FrameLook& look, bool& mixed) {
    mixed = false;
    if (!look.auto_rotate || look.pano()) return {};
    std::string probe_error;
    const sfm::ExifTransform t =
        merge_turns(video_track_turns(path, probe_error), tracks, mixed);
    look.rotate = (look.rotate + 90 * t.turns_cw) % 360;
    return t;
}

bool extract_frames_at(const std::string& input, const FrameLook& look_in,
                       const std::vector<int64_t>& indices, int folder,
                       const FrameAtSink& on_frame,
                       const std::atomic<bool>* cancel, std::string& error,
                       const std::string& device) {
    // A preview decodes on the run's device, so a click drawn here names a
    // pixel the run will read.
    if (!sam::freeze_device(device, error)) return false;

    error = video_decode_availability();
    if (!error.empty()) return false;

    const int n = video_track_count(input, error);
    if (n <= 0) {
        if (error.empty()) error = "no video track in " + input;
        return false;
    }
    std::vector<int64_t> want;
    for (int64_t i : indices) want.push_back(std::max<int64_t>(i, 0));
    std::sort(want.begin(), want.end());
    want.erase(std::unique(want.begin(), want.end()), want.end());
    if (want.empty()) return true;

    std::vector<int> tracks;
    for (int i = 0; i < n; i++) tracks.push_back(i);
    FrameLook look = look_in;
    bool mixed = false;
    fold_auto_rotate(input, tracks, look, mixed);
    if (look.rotate % 90 != 0) {
        error = "rotation must be a multiple of 90 degrees";
        return false;
    }
    const bool pano = look.pano();
    if (pano && n < (pano360_needs_track1(look.eac) ? 2 : 1)) {
        error = "a 360 capture needs two video tracks";
        return false;
    }

    video::ConvertOpts conv;
    if (!pano) {
        conv.scale = look.scale;
        conv.rotate = look.rotate;
    }
    std::shared_ptr<const CubeLut> lut;
    if (!convert_lut(look.lut, conv, lut, error)) return false;
    const size_t np = pano && pano360_needs_track1(look.eac) ? 2 : 1;
    std::vector<std::unique_ptr<video::VideoPipeline>> pipe(np);
    for (size_t k = 0; k < np; k++) {
        pipe[k] = std::make_unique<video::VideoPipeline>();
        const int t = pano                    ? (int)k
                      : look.packed_lenses >= 2 ? 0
                                                : std::min(std::max(folder, 0), n - 1);
        // Two: the frame being looked at, and the one after it, so the last
        // picture decoded is still held when the stream ends.
        if (!pipe[k]->open(input, t, 2, error)) return false;
    }

    Pano360Remap map;
    std::vector<uint8_t> canvas;
    if (pano) {
        const size_t view =
            std::min((size_t)std::max(folder, 0), look.views.size() - 1);
        pano360_remap(look.eac, look.views[view], map);
        canvas.resize((size_t)look.eac.canvasW() * look.eac.canvasH() * 3);
    }

    // Straight to the keyframe that covers the first index wanted. Without it
    // the last frame of a fifteen-minute capture is a fifteen-minute decode,
    // and twice that for the two tracks of a 360 file.
    int64_t floor_index = 0;
    for (size_t k = 0; k < np; k++) {
        int64_t landed = 0;
        std::string seek_error;
        if (pipe[k]->seek(want.front(), landed, seek_error))
            floor_index = std::max(floor_index, landed);
    }

    std::vector<video::FrameHandle> held(np);
    auto release = [&](std::vector<video::FrameHandle>& h) {
        for (size_t k = 0; k < np; k++)
            if (h[k].valid()) pipe[k]->release(h[k]);
    };
    auto emit = [&](int64_t index) {
        std::vector<nn::Image> img(np);
        for (size_t k = 0; k < np; k++)
            if (!pipe[k]->toImage(held[k], conv, img[k], error)) return false;
        nn::Image out;
        if (!compose_frame(look, folder, img, map, canvas, out, error)) return false;
        on_frame(out, index);
        return true;
    };

    size_t next = 0;
    bool ended = false;
    while (next < want.size() && !ended) {
        if (cancel && cancel->load()) {
            release(held);
            error = "cancelled";
            return false;
        }
        // Every track brought up to `floor_index` -- and no further, or a
        // track that landed on a later keyframe than another could never be
        // caught up with. A frame already there is left where it is.
        for (size_t k = 0; k < np && !ended; k++) {
            while (!held[k].valid() || held[k].index < floor_index) {
                video::FrameHandle h;
                if (!pipe[k]->next(h, error)) {
                    ended = true;
                    break;
                }
                if (held[k].valid()) pipe[k]->release(held[k]);
                held[k] = h;
            }
        }
        if (ended) break;
        // Presentation order from the decoder, which is what extraction names
        // its files after -- not a count of how many have gone by.
        int64_t index = held[0].index;
        bool aligned = true;
        for (size_t k = 1; k < np; k++) {
            index = std::max(index, held[k].index);
            aligned = aligned && held[k].index == held[0].index;
        }
        floor_index = index;
        if (!aligned) continue;   // a track is behind; pull it up next round
        ++floor_index;
        while (next < want.size() && want[next] < index) ++next;
        if (next < want.size() && want[next] == index) {
            if (!emit(index)) {
                release(held);
                return false;
            }
            ++next;
        }
    }
    bool ok = error.empty();
    if (ok && next < want.size() && held[0].valid()) ok = emit(want[next]);
    release(held);
    return ok;
}

bool extract_one_frame(const std::string& input, const FrameLook& look,
                       int64_t index, int folder, nn::Image& out,
                       const std::atomic<bool>* cancel, std::string& error,
                       const std::string& device) {
    bool got = false;
    const bool ok = extract_frames_at(
        input, look, {index}, folder,
        [&](nn::Image& img, int64_t) {
            out = std::move(img);
            got = true;
        },
        cancel, error, device);
    if (ok && !got && error.empty()) error = "no frame could be decoded";
    return ok && got;
}

// ---------------------------------------------------------------------------
// FrameCursor
// ---------------------------------------------------------------------------

struct FrameCursor::Impl {
    std::vector<std::unique_ptr<video::VideoPipeline>> pipe;
    std::vector<video::FrameHandle> held;
    std::vector<sfm::ExifTransform> turns;
    std::string input;
    int64_t at = -1;
    int64_t frames = 0;
    // The 360 resampling built for each folder, kept while its view is the
    // same, and the canvas of the instant they read, so all views of one
    // instant convert its tracks once.
    struct Map {
        Pano360Layout layout;
        Pano360View view;
        Pano360Remap remap;
    };
    std::vector<Map> maps;
    std::vector<uint8_t> canvas;
    int64_t canvas_at = -1;
    Pano360Layout canvas_layout;
    std::string canvas_lut;

    void release() {
        for (size_t k = 0; k < pipe.size(); k++)
            if (held[k].valid()) pipe[k]->release(held[k]);
    }
    // Back to the frame at or before `index` -- by the container's index, or,
    // where it has none, by reopening at the start.
    bool rewind(size_t k, int64_t index, int64_t& landed, std::string& error) {
        if (pipe[k]->seek(index, landed, error)) return true;
        error.clear();
        pipe[k] = std::make_unique<video::VideoPipeline>();
        landed = 0;
        return pipe[k]->open(input, (int)k, 2, error);
    }
};

FrameCursor::FrameCursor() : _impl(std::make_unique<Impl>()) {}
FrameCursor::~FrameCursor() { close(); }

bool FrameCursor::open(const std::string& input, std::string& error,
                       const std::string& device) {
    close();
    if (!sam::freeze_device(device, error)) return false;
    error = video_decode_availability();
    if (!error.empty()) return false;
    Impl& m = *_impl;
    m.input = input;
    auto first = std::make_unique<video::VideoPipeline>();
    if (!first->open(input, 0, 2, error)) return false;
    for (const video::TrackInfo& t : first->tracks())
        m.turns.push_back({((t.rotate % 360) + 360) % 360 / 90, t.mirror});
    m.frames = first->track().frame_count;
    const size_t n = first->tracks().size();
    m.pipe.push_back(std::move(first));
    for (size_t k = 1; k < n; k++) {
        m.pipe.push_back(std::make_unique<video::VideoPipeline>());
        if (!m.pipe[k]->open(input, (int)k, 2, error)) {
            close();
            return false;
        }
    }
    m.held.assign(n, {});
    return true;
}

void FrameCursor::close() {
    Impl& m = *_impl;
    m.release();
    m.pipe.clear();
    m.held.clear();
    m.turns.clear();
    m.at = -1;
    m.maps.clear();
    m.canvas.clear();
    m.canvas.shrink_to_fit();
    m.canvas_at = -1;
}

bool FrameCursor::is_open() const { return !_impl->pipe.empty(); }
int FrameCursor::tracks() const { return (int)_impl->pipe.size(); }
int64_t FrameCursor::index() const { return _impl->at; }

bool FrameCursor::go(int64_t index, bool exact, const std::atomic<bool>* cancel,
                     std::string& error) {
    Impl& m = *_impl;
    if (m.pipe.empty()) {
        error = "no video is open";
        return false;
    }
    index = std::max<int64_t>(index, 0);
    if (m.frames > 0) index = std::min(index, m.frames - 1);
    if (exact && index == m.at) return true;
    const size_t n = m.pipe.size();
    // Forward within about a GOP decodes on; anything else starts again from
    // the sync sample before it.
    constexpr int64_t kForward = 60;
    int64_t floor_index = m.at + 1;
    int64_t target = index;
    if (!exact || m.at < 0 || index < m.at || index - m.at > kForward) {
        m.release();
        floor_index = 0;
        for (size_t k = 0; k < n; k++) {
            int64_t landed = 0;
            if (!m.rewind(k, index, landed, error)) {
                m.at = -1;
                return false;
            }
            floor_index = std::max(floor_index, landed);
        }
        if (!exact) target = floor_index;
    }
    m.at = -1;
    for (;;) {
        if (cancel && cancel->load()) {
            error = "cancelled";
            return false;
        }
        bool ended = false;
        for (size_t k = 0; k < n && !ended; k++)
            while (!m.held[k].valid() || m.held[k].index < floor_index) {
                video::FrameHandle h;
                if (!m.pipe[k]->next(h, error)) {
                    ended = true;
                    break;
                }
                if (m.held[k].valid()) m.pipe[k]->release(m.held[k]);
                m.held[k] = h;
            }
        if (ended) {
            // Past the last frame: the last one every track still holds.
            if (!error.empty()) return false;
            for (size_t k = 0; k < n; k++)
                if (!m.held[k].valid()) {
                    error = "no frame could be decoded";
                    return false;
                }
            m.at = m.held[0].index;
            return true;
        }
        int64_t cur = m.held[0].index;
        bool aligned = true;
        for (size_t k = 1; k < n; k++) {
            cur = std::max(cur, m.held[k].index);
            aligned = aligned && m.held[k].index == m.held[0].index;
        }
        floor_index = cur;
        if (!aligned) continue;
        if (cur >= target) {
            m.at = cur;
            return true;
        }
        floor_index = cur + 1;
    }
}

bool FrameCursor::image(const FrameLook& look_in, int folder, nn::Image& out,
                        std::string& error) {
    Impl& m = *_impl;
    if (m.at < 0) {
        error = "no frame is decoded";
        return false;
    }
    const int n = (int)m.pipe.size();
    FrameLook look = look_in;
    if (look.auto_rotate && !look.pano()) {
        bool mixed = false;
        look.rotate = (look.rotate + 90 * merge_turns(m.turns, {}, mixed).turns_cw) % 360;
    }
    if (look.rotate % 90 != 0) {
        error = "rotation must be a multiple of 90 degrees";
        return false;
    }
    const bool pano = look.pano();
    if (pano && n < (pano360_needs_track1(look.eac) ? 2 : 1)) {
        error = "a 360 capture needs two video tracks";
        return false;
    }
    video::ConvertOpts conv;
    if (!pano) {
        conv.scale = look.scale;
        conv.rotate = look.rotate;
    }
    std::shared_ptr<const CubeLut> lut;
    if (!convert_lut(look.lut, conv, lut, error)) return false;

    std::vector<int> reads;
    if (pano) {
        reads.push_back(0);
        if (pano360_needs_track1(look.eac)) reads.push_back(1);
    } else {
        reads.push_back(look.packed_lenses >= 2 ? 0 : std::clamp(folder, 0, n - 1));
    }
    auto convert = [&](std::vector<nn::Image>& img) {
        img.resize(reads.size());
        for (size_t i = 0; i < reads.size(); i++)
            if (!m.pipe[(size_t)reads[i]]->toImage(m.held[(size_t)reads[i]], conv, img[i], error))
                return false;
        return true;
    };
    if (!pano) {
        std::vector<nn::Image> img;
        return convert(img) && compose_frame(look, folder, img, {}, m.canvas, out, error);
    }
    const Pano360Layout& l = look.eac;
    const size_t f = std::min((size_t)std::max(folder, 0), look.views.size() - 1);
    const Pano360View& v = look.views[f];
    if (m.maps.size() <= f) m.maps.resize(f + 1);
    Impl::Map& map = m.maps[f];
    const bool same_view = map.view.width == v.width && map.view.height == v.height &&
                           map.view.fov == v.fov && std::equal(v.rot, v.rot + 9, map.view.rot);
    if (map.remap.width == 0 || map.layout != l || !same_view) {
        pano360_remap(l, v, map.remap);
        map.layout = l;
        map.view = v;
    }
    if (m.canvas_at != m.at || m.canvas_layout != l || m.canvas_lut != look.lut) {
        m.canvas_at = -1;
        std::vector<nn::Image> img;
        if (!convert(img) || !build_canvas(l, img, m.canvas, error)) return false;
        m.canvas_at = m.at;
        m.canvas_layout = l;
        m.canvas_lut = look.lut;
    }
    resample(l, map.remap, m.canvas, out);
    return true;
}

}  // namespace app
