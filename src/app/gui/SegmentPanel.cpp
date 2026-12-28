// SegmentPanel.cpp -- see SegmentPanel.h.

#include "app/gui/SegmentPanel.h"
#include "i18n/catalog/Log.h"

#include "app/FfmpegVideo.h"
#include "app/gui/CommandPalette.h"
#include "app/gui/Layout.h"
#include "app/gui/MaskPrompt.h"
#include "app/gui/MaskTint.h"
#include "app/gui/StencilRows.h"
#include "app/gui/Ui.h"
#include "core/PolygonFill.h"

#include "i18n/catalog/Dataset.h"
#include "i18n/catalog/Gui.h"
#include "i18n/catalog/MaskEdit.h"
#include "app/gui/mask/PathOverlay.h"

#include "imgui.h"
#include "imgui_stdlib.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <set>

#ifdef SS_BUILD_SAM
#include "nn/io/Image.h"
#include "sam/Masking.h"
#endif

namespace fs = std::filesystem;

namespace dmsg = spirula::i18n::msg::dataset;
namespace mmsg = spirula::i18n::msg::maskedit;
namespace gmsg = spirula::i18n::msg::gui;

namespace gui {

// One frame in the panel's own hands. Not nn::Image: the shape editor works
// with no inference layer built, and this is the only picture it needs.
struct SegmentPanel::Rgb {
    int w = 0, h = 0;
    std::vector<uint8_t> px;        // w*h*3, interleaved
    bool empty() const { return px.empty(); }
};

// State kept alive across runs so a prompt edit costs one forward pass rather
// than a 3-second weight upload.
struct SegmentPanel::Job {
    std::string frame_key;          // which frame `frame` holds
    Rgb         frame;
#ifdef SS_BUILD_SAM
    sam::Masker masker;
    std::string loaded_model;       // what masker was initialized with
    std::string loaded_signature;   // and with which prompt settings
#endif
};

#ifdef SS_BUILD_SAM
// What the model made of a frame, for the line under the picture.
struct FrameOutcome {
    bool target = false;    // something was named or clicked, to remove or to keep
    bool clicked = false, subject = false, keep = false;
    bool matched = false;   // ... and found
    bool removed = false;   // it took pixels off the frame
    bool hidden = false;    // features-only areas were found
    bool fixed = false;     // drawn areas or a border cut the frame
};

// Null when there is nothing to say. A frame without the thing named is common
// and no error, so each case says what is masked all the same.
static const spirula::i18n::Msg* outcome_notice(const FrameOutcome& o) {
    namespace lmsg = spirula::i18n::msg::log;
    const spirula::i18n::Msg& unmatched =
        o.clicked ? lmsg::err_clicks_matched_nothing : lmsg::err_prompt_matched_nothing;
    if (o.matched) return !o.keep && !o.removed ? &mmsg::sam_vetoed_all : nullptr;
    if (!o.target) return o.hidden ? nullptr : &unmatched;
    // The whole frame is masked then, which has a warning of its own.
    if (o.keep) return o.subject ? nullptr : &unmatched;
    if (o.hidden) return &dmsg::preview_only_features_found;
    if (o.fixed) return &dmsg::preview_only_fixed_areas;
    return o.clicked ? &unmatched : &dmsg::preview_nothing_to_remove;
}
#endif

SegmentPanel::SegmentPanel() = default;

SegmentPanel::~SegmentPanel() {
    _cancel = true;
    if (_worker.joinable()) _worker.join();
}

void SegmentPanel::open(const PreviewSource& src, const MaskModelFiles& model,
                        std::optional<PreviewFrame> initial) {
    _cancel = true;
    if (_worker.joinable()) _worker.join();
    _cancel = false;
    if (_job) {
        _job->frame_key.clear();
        _job->frame = Rgb{};
    }
    _src = src;
    if (_src.ffmpeg_exe.empty()) _src.ffmpeg_exe = "ffmpeg";
    _model = model;
    // A file cut to one lens shows that one: its frames are all the run writes.
    _folder_idx = std::max(_src.lens, 0);
    _frame_idx = 0;
    _target_frame = std::move(initial);
    _camera_request.reset();
    _frame_dirty = true;
    _needs_run = true;
    _border = app::BorderDetect{};
    _border_camera.clear();
    _detect_asked = false;
    _shape_sel.clear();
    _click_sel.clear();
    _marquee = false;
    _click_drag = false;
    _drag_handle = -1;
    _stencil_key.clear();
    _draw = default_tool();
    _tool.cancel();
    _history.clear();
    _saved_msg.clear();
    _edit_request.reset();
    _editing.reset();
    _path.cancel();
    _pen.cancel();
    _pt_part = PenPart::None;
    _pt_anchor = -1;
    _path.set_livewire(nullptr);
    _livewire.reset();
    _livewire_key.clear();
    {
        std::lock_guard<std::mutex> lk(_mu);
        _kept_fraction = -1.0f;
        _feature_fraction = -1.0f;
        _frames.clear();
        _all_files.clear();
        _folders.clear();
        _cameras.clear();
        _frames_pending.clear();
        _all_files_pending.clear();
        _folders_pending.clear();
        _frames_ready = false;
        _listed_src = PreviewSource{};
        _border_ready = false;
        _border_pending = app::BorderDetect{};
        _preview.clear();
        _preview_w = _preview_h = 0;
        _preview_dirty = false;
        _status = dmsg::preview_working.get();
        _error.clear();
        _notice.clear();
        _model_missing = false;
        _livewire_pending.reset();
        _livewire_pending_key.clear();
        _livewire_ready = false;
    }
    _tex_w = _tex_h = 0;
    _view_w = _view_h = 0;
    _panning = false;
    _listing = true;
    _open = true;
    const PreviewSource requested = _src;
    _worker = std::thread([this, requested] {
        // A listing handed over stays "listing" until draw() takes it, or a
        // job could start in between on no frames.
        struct ListingGuard {
            std::atomic<bool>& flag;
            bool handed = false;
            ~ListingGuard() { if (!handed) flag = false; }
        } listing_guard{_listing};
        try {
            PreviewSource listed = requested;
            std::vector<PreviewFrame> frames;
            std::vector<std::string> all_files;
            collect_preview_frames(listed, 0, frames,
                                   all_files, _cancel);
            if (_cancel.load()) return;
            std::vector<std::string> folders = preview_folders(listed);
            std::lock_guard<std::mutex> lk(_mu);
            _listed_src = std::move(listed);
            _frames_pending = std::move(frames);
            _all_files_pending = std::move(all_files);
            _folders_pending = std::move(folders);
            _frames_ready = true;
            listing_guard.handed = true;
            _status.clear();
        } catch (const std::exception& e) {
            if (!_cancel.load()) {
                std::lock_guard<std::mutex> lk(_mu);
                _error = e.what();
                _status.clear();
            }
        }
    });
}

void SegmentPanel::show_frame(const PreviewFrame& frame) {
    if (_frames.empty()) {
        _target_frame = frame;
        return;
    }
    const auto named = std::find_if(
        _src.cameras.begin(), _src.cameras.end(),
        [&](const PreviewCamera& c) { return !frame.camera.empty() && c.folder == frame.camera; });
    if (named != _src.cameras.end() &&
        named->reader != _src.cameras[(size_t)_folder_idx].reader)
        select_folder((int)(named - _src.cameras.begin()));
    const int at = frame_position(frame);
    if (at < 0 || at == _frame_idx) return;
    _frame_idx = at;
    _frame_dirty = true;
    _needs_run = true;
}

void SegmentPanel::select_folder(int k) {
    if (k < 0 || k >= (int)_folders.size() || k == _folder_idx) return;
    const bool relist = !_src.cameras.empty() &&
                        _src.cameras[(size_t)k].reader != _src.cameras[(size_t)_folder_idx].reader;
    const float at = _frames.empty() ? 0.0f : _frames[(size_t)_frame_idx].position;
    _folder_idx = k;
    if (relist) {
        list_camera_frames(_src, k, 0, _frames);
        _frame_idx = (int)std::lround(at * (float)std::max(0, (int)_frames.size() - 1));
    }
    _frame_dirty = true;
    _needs_run = true;
}

int SegmentPanel::frame_position(const PreviewFrame& frame) const {
    if (_frames.empty()) return -1;
    if (_src.is_video) {
        const auto it = std::lower_bound(
            _frames.begin(), _frames.end(), frame.index,
            [](const PreviewFrame& f, long long index) { return f.index < index; });
        if (it == _frames.end()) return (int)_frames.size() - 1;
        const int at = (int)(it - _frames.begin());
        if (at > 0 && frame.index - _frames[(size_t)at - 1].index < it->index - frame.index)
            return at - 1;
        return at;
    }
    if (frame.path.empty()) return -1;
    // By path, not position: the source grid leaves out a masks/ inside the folder.
    const fs::path want(frame.path);
    for (size_t i = 0; i < _frames.size(); i++)
        if (fs::path(_frames[i].path) == want) return (int)i;
    return -1;
}

void SegmentPanel::close() {
    _cancel = true;
    if (_worker.joinable()) _worker.join();
    _cancel = false;
    _listing = false;
    _livewiring = false;
    _draw = DrawTool::Points;
    _tool.cancel();
    _path.cancel();
    _pen.cancel();
    _pt_part = PenPart::None;
    _path.set_livewire(nullptr);
    _livewire.reset();
    _livewire_key.clear();
    {
        std::lock_guard<std::mutex> lk(_mu);
        _frames.clear();
        _all_files.clear();
        _folders.clear();
        _cameras.clear();
        _frames_pending.clear();
        _all_files_pending.clear();
        _folders_pending.clear();
        _frames_ready = false;
        _listed_src = PreviewSource{};
        _border_ready = false;
        _border_pending = app::BorderDetect{};
        _preview.clear();
        _preview_w = _preview_h = 0;
        _preview_dirty = false;
        _livewire_pending.reset();
        _livewire_pending_key.clear();
        _livewire_ready = false;
    }
    _tex_w = _tex_h = 0;
    // Drop the model: the reconstruction that usually follows wants the VRAM,
    // and ~Masker -> Session::unload() hands the weights back for real rather
    // than leaving them in the inference layer's process-wide pool. The device
    // itself stays up -- reopening the panel is common, and rebuilding it
    // would cost a pipeline rebuild for the ~50 MB it holds. A dataset run
    // takes the device down at the end (DatasetPrep::run).
    _job.reset();
    _open = false;
}

void SegmentPanel::destroy_gl() {
    if (_tex) {
        glDeleteTextures(1, &_tex);
        _tex = 0;
    }
    if (_stencil_tex) {
        glDeleteTextures(1, &_stencil_tex);
        _stencil_tex = 0;
        _stencil_key.clear();
    }
}

// ---------------------------------------------------------------------------
// Finding the border
// ---------------------------------------------------------------------------

app::FrameMask SegmentPanel::resolved(const app::FrameStencil& s) const {
    const app::CameraStencil& cs = s.for_camera(shown_camera());
    app::FrameMask fm = cs.mask;
    if (_known_border) fm.border = *_known_border;
    else if (cs.detect_border && _border.found) fm.border = app::shrink_border(_border.shape, cs.shrink);
    return fm;
}

std::string SegmentPanel::camera_of(const std::string& file) const {
    if (file.empty()) return std::string();
    return fs::path(file).lexically_relative(_src.input)
        .parent_path().generic_string();
}

std::string SegmentPanel::file_camera(const std::string& file) const {
    const std::string sub = camera_of(file);
    if (_src.is_video || _src.look.packed_lenses < 2 || _folder_idx < 0 ||
        _folder_idx >= (int)_folders.size())
        return sub;
    const std::string& lens = _folders[(size_t)_folder_idx];
    return sub.empty() ? lens : lens + "/" + sub;
}

std::string SegmentPanel::shown_camera() const {
    if (_src.is_video)
        return _folder_idx >= 0 && _folder_idx < (int)_folders.size()
                   ? _folders[(size_t)_folder_idx]
                   : std::string();
    return _frames.empty() ? std::string()
                           : file_camera(_frames[(size_t)_frame_idx].path);
}

std::vector<std::string> SegmentPanel::camera_names() const {
    std::set<std::string> out;
    std::vector<std::string> lenses = _folders;
    if (_src.lens >= 0 && _src.lens < (int)_folders.size())
        lenses = {_folders[(size_t)_src.lens]};
    if (_src.is_video) {
        out.insert(lenses.begin(), lenses.end());
    } else {
        for (const std::string& f : _all_files) {
            const std::string sub = camera_of(f);
            if (_src.look.packed_lenses < 2) out.insert(sub);
            else
                for (const std::string& lens : lenses)
                    out.insert(sub.empty() ? lens : lens + "/" + sub);
        }
    }
    return {out.begin(), out.end()};
}

app::CameraStencil& SegmentPanel::scope(app::FrameStencil& s) {
    if (!s.per_camera()) return s;
    const std::string cam = shown_camera();
    auto it = s.cameras.find(cam);
    if (it != s.cameras.end()) return it->second;
    // Nothing is shown until the listing lands, and "" is then no camera the
    // run writes; the fixed-areas table would list it as one.
    if (cam.empty() && _cameras.empty()) return s;
    return s.cameras.emplace(cam, static_cast<const app::CameraStencil&>(s)).first->second;
}

// On: every camera starts as a copy of the input's, so nothing changes until
// one is drawn on. Off: the shown camera's becomes the input's.
void SegmentPanel::set_per_camera(app::FrameStencil& s, bool on) {
    if (on) {
        for (const std::string& cam : _cameras)
            s.cameras.emplace(cam, static_cast<const app::CameraStencil&>(s));
    } else if (s.per_camera()) {
        const app::CameraStencil shown = s.for_camera(shown_camera());
        s.cameras.clear();
        static_cast<app::CameraStencil&>(s) = shown;
    }
    _shape_sel.clear();
    _drag_handle = -1;
    _pt_part = PenPart::None;
    _stencil_key.clear();
}

void SegmentPanel::start_detect() {
    if (_busy.load() || _detecting.load() || _listing.load() || _livewiring.load()) return;
    if (_worker.joinable()) _worker.join();
    _detect_asked = true;
    _detecting = true;

    // One camera folder, not the flattened tree. A PortalCam capture is four
    // of them, two not even fisheye: their union leaves no pixel dark in every
    // frame and no ellipse to fit, so a fit the run makes per folder fails here.
    _border_camera = shown_camera();
    std::vector<std::string> files;
    for (const std::string& f : _all_files)
        if (file_camera(f) == _border_camera) files.push_back(f);
    // The shrink is applied when the shape is used, so the slider costs no
    // second fit.
    app::BorderDetectOptions o;
    o.shrink = 0.0f;
    const std::vector<PreviewFrame> frames =
        spread_preview_frames(_src, _frames, files, o.samples);
    const PreviewSource src = _src;
    const int folder = _folder_idx;

    _worker = std::thread([this, frames, src, folder, o] {
        struct Guard {
            std::atomic<bool>& flag;
            ~Guard() { flag = false; }
        } guard{_detecting};

        // The same pixels the panel draws the ellipse over, and the same ones
        // the run fits on: a turned or unwrapped frame has its border
        // somewhere else than the file it came out of.
        app::BorderAccumulator acc;
        scan_preview_frames(src, frames, folder,
                            [&](const uint8_t* rgb, int w, int h) {
                                acc.add(rgb, w, h, 3);
                            },
                            _cancel);
        if (_cancel.load()) return;
        const app::BorderDetect found = acc.frames() >= 2 ? acc.finish(o)
                                                          : app::BorderDetect{};
        std::lock_guard<std::mutex> lk(_mu);
        _border_pending = found;
        _border_ready = true;
    });
}

// The edge map for the shown frame, built on the worker because the decoded
// frame lives in the Job, which only the worker touches. One build per frame
// shown; the panel asks for it when the pen tool is armed.
void SegmentPanel::start_livewire() {
    if (_busy.load() || _detecting.load() || _listing.load() || _livewiring.load()) return;
    if (_worker.joinable()) _worker.join();
    if (!_job || _job->frame.empty()) return;
    _livewiring = true;
    {
        std::lock_guard<std::mutex> lk(_mu);
        _status = mmsg::path_building.get();
    }
    _worker = std::thread([this] {
        struct Guard {
            std::atomic<bool>& flag;
            ~Guard() { flag = false; }
        } guard{_livewiring};
        const auto t0 = std::chrono::steady_clock::now();
        auto lw = std::make_unique<mask::Livewire>();
        lw->build(_job->frame.px.data(), _job->frame.w, _job->frame.h,
                  mask::kLivewireMaxEdge, mask::LivewireWeights{}, &_cancel);
        if (_cancel.load() || !lw->ready()) return;
        std::lock_guard<std::mutex> lk(_mu);
        _livewire_ms = std::chrono::duration<double, std::milli>(
                           std::chrono::steady_clock::now() - t0).count();
        _livewire_pending = std::move(lw);
        _livewire_pending_key = _job->frame_key;
        _livewire_ready = true;
        _status.clear();
    });
}

std::string SegmentPanel::shown_frame_key() const {
    if (_src.is_video)
        return "#" + std::to_string(_folder_idx) + ":" + std::to_string(_frame_idx);
    return _frames.empty() ? std::string() : _frames[(size_t)_frame_idx].path;
}

// ---------------------------------------------------------------------------
// The worker
// ---------------------------------------------------------------------------

void SegmentPanel::start_job(const MaskSettings& s,
                             const app::FrameMask& stencil) {
    if (_busy.load() || _detecting.load() || _listing.load() || _livewiring.load()) return;
    if (_worker.joinable()) _worker.join();

    const int idx = _frame_idx;
    const PreviewFrame frame =
        (idx >= 0 && idx < (int)_frames.size()) ? _frames[idx] : PreviewFrame{};
    const PreviewSource src = _src;
    const int folder = _folder_idx;
    const std::string camera = shown_camera();
    const MaskModelFiles model = _model;
    // Only what was drawn on THIS frame: the preview segments one still, with
    // no memory bank, so a click made on another frame has nothing to say
    // about this one. The run is where they all come together.
    std::vector<MaskClick> clicks;
    for (const MaskClick& c : s.clicks)
        if (mine(c) && c.frame == frame.index && c.camera == camera)
            clicks.push_back(c);
    const MaskSettings settings = model.kind == MaskModelKind::Classes ? s.as_classes() : s;
    const bool frame_dirty = _frame_dirty;
    _frame_dirty = false;

    _busy = true;
    {
        std::lock_guard<std::mutex> lk(_mu);
        _error.clear();
        _notice.clear();
        _status = dmsg::preview_working.get();
    }

    _worker = std::thread([this, settings, model, frame, src, idx, folder,
                           clicks, frame_dirty, stencil] {
        // Every failure below leaves through `return set_error(...)`, so the
        // flag cannot be cleared at the end of the function: one early exit
        // would strand it at true, and start_job() refuses to run while it is
        // -- a panel that never shows anything again, whatever you type.
        struct BusyGuard {
            std::atomic<bool>& flag;
            ~BusyGuard() { flag = false; }
        } busy_guard{_busy};

        auto set_error = [&](const std::string& e) {
            std::lock_guard<std::mutex> lk(_mu);
            _error = e;
            _status.clear();
        };
        auto set_status = [&](const spirula::i18n::Msg& m) {
            std::lock_guard<std::mutex> lk(_mu);
            _status = m.get();
        };
        // The frame on its own, before any mask exists. Called as soon as it is
        // decoded so the panel shows a picture while the checkpoint uploads --
        // and so that a user whose only prompt is a click, or who is dragging a
        // shape and has no model at all, has something to work on.
        auto show_frame = [&](const Rgb& img) {
            std::lock_guard<std::mutex> lk(_mu);
            _preview = img.px;
            _preview_w = img.w;
            _preview_h = img.h;
            _preview_dirty = true;
            _kept_fraction = -1.0f;
            _feature_fraction = -1.0f;
        };
        try {
            if (!_job) _job = std::make_unique<Job>();
            Job& j = *_job;

            // ---- the frame ----
            const std::string key = src.is_video
                                        ? ("#" + std::to_string(folder) + ":" +
                                           std::to_string(idx))
                                        : frame.path;
            if (frame_dirty || j.frame_key != key || j.frame.empty()) {
                set_status(dmsg::preview_loading_frame);
                Rgb img;
                std::string err;
                if (!load_preview_frame(src, frame, folder, img.w, img.h,
                                        img.px, err, _cancel)) {
                    if (_cancel.load()) return;
                    return set_error(err);
                }
                j.frame = std::move(img);
                j.frame_key = key;
                show_frame(j.frame);
            }
            if (_cancel.load()) return;

            // ---- the stencil ----
            // Geometry, so it is known here with no model and no forward pass.
            // It is drawn OVER the picture rather than into it (the panel keeps
            // a live overlay while a shape is dragged), so it is counted below
            // and tinted nowhere.
            std::vector<uint8_t> stencil_px;
            if (!stencil.empty()) {
                std::string err;
                app::rasterize_frame_mask(stencil, j.frame.w, j.frame.h,
                                          stencil_px, err);
            }
            auto stencil_keeps = [&](size_t i) {
                return stencil_px.empty() || stencil_px[i] > 127;
            };
            auto stencil_only = [&]() {
                show_frame(j.frame);
                std::lock_guard<std::mutex> lk(_mu);
                if (stencil_px.empty()) {
                    _status = dmsg::preview_say_or_click.get();
                } else {
                    size_t kept = 0;
                    for (uint8_t v : stencil_px) kept += v > 127 ? 1 : 0;
                    _kept_fraction = (float)((double)kept / (double)stencil_px.size());
                    _status.clear();
                }
            };

            const bool subject = model.kind == MaskModelKind::Subject;
            const std::string prompt = model.text ? settings.prompt : "";
            const std::string negative = model.text ? settings.negative_prompt : "";
            const std::string feature = model.text ? settings.feature_prompt : "";
            const bool clicked = !clicks.empty() && model.kind != MaskModelKind::Classes;
            const bool wants_model =
                subject || !prompt.empty() || clicked || !feature.empty();
#ifndef SS_BUILD_SAM
            (void)stencil_keeps;
            stencil_only();
            if (wants_model)
                set_error(spirula::i18n::msg::log::err_no_builtin_segmentation.get());
#else
            {
                std::lock_guard<std::mutex> lk(_mu);
                _model_missing = wants_model && model.empty();
            }
            if (!wants_model || model.empty()) {
                stencil_only();
                return;
            }

            // ---- the model ----
            // Every field below changes what the masker computes, so the
            // signature is what decides whether it can be reused. The weights
            // are the expensive part and only the model path moves them.
            std::string sig = prompt + "|" + negative + "|" + feature + "|" +
                              std::to_string((int)settings.keep_subject) + "|" +
                              std::to_string(settings.max_image_size) + "|" +
                              std::to_string(settings.threshold) + "|" +
                              std::to_string(settings.nms) + "|" +
                              std::to_string(settings.box_threshold) + "|" +
                              std::to_string(settings.boundary_ratio());
            const std::string model_key = model.model + "|" + model.detector;
            for (const MaskClick& c : clicks)
                sig += "|" + std::to_string(c.object) + ":" + std::to_string(c.x) +
                       "," + std::to_string(c.y) + (c.positive ? "+" : "-");
            if (j.loaded_model != model_key || j.loaded_signature != sig) {
                set_status(j.loaded_model == model_key ? dmsg::preview_preparing
                                                       : dmsg::preview_loading_model);
                sam::MaskOptions mo;
                mo.model = model.model;
                mo.detector = model.detector;
                mo.detector_threshold = settings.box_threshold;
                mo.device = src.device;
                mo.text = prompt;
                mo.neg_text = negative;
                mo.feature_text = feature;
                mo.keep_prompted = settings.keep_subject;
                mo.max_size = settings.max_image_size;
                mo.threshold = settings.threshold;
                mo.nms = settings.nms;
                mo.dilate_ratio = settings.boundary_ratio();
                mo.video = false;      // one still frame, no memory bank
                for (const MaskClick& c : clicks) {
                    sam::SeedPrompt seed;
                    seed.object = c.object;
                    seed.frame = frame.index;
                    if (c.positive) seed.prompt.pos_points.push_back({c.x, c.y});
                    else            seed.prompt.neg_points.push_back({c.x, c.y});
                    mo.seeds.push_back(seed);
                }
                std::string err;
                // Re-initializing is cheap when only the prompt moved: the
                // session keeps the weights it already uploaded.
                if (!j.masker.init(mo, err)) {
                    j.loaded_model.clear();
                    return set_error(err);
                }
                j.loaded_model = model_key;
                j.loaded_signature = sig;
            }
            if (_cancel.load()) return;

            // ---- run ----
            set_status(dmsg::preview_segmenting);
            nn::Image img;
            img.width = j.frame.w;
            img.height = j.frame.h;
            img.channels = 3;
            img.data = j.frame.px;
            sam::Mask mask, fmask;
            sam::Result detections;
            if (!j.masker.run(img, mask, &detections, frame.index, &fmask))
                return set_error(j.masker.lastError());

            // ---- composite ----
            // Tinted over the photo, which reads as "ignored" far better than a
            // mask beside it: red is dropped, amber hatching features-only.
            std::vector<uint8_t> rgb = j.frame.px;
            size_t kept = 0, for_features = 0, removed = 0, hidden = 0;
            const size_t n = (size_t)j.frame.w * j.frame.h;
            const bool features = fmask.data.size() == n;
            const int period = hatch_period(j.frame.w, j.frame.h);
            for (size_t i = 0; i < n && i * 3 + 2 < rgb.size(); i++) {
                if (i >= mask.data.size() || mask.data[i] <= 127) {
                    removed++;
                    tint_removed(&rgb[i * 3]);
                } else if (features && fmask.data[i] <= 127) {
                    hidden++;
                    tint_features_only(&rgb[i * 3], (int)(i % j.frame.w),
                                       (int)(i / j.frame.w), period);
                    kept += stencil_keeps(i) ? 1 : 0;
                } else if (stencil_keeps(i)) {
                    kept++;
                    for_features++;
                }
            }
            {
                std::lock_guard<std::mutex> lk(_mu);
                _preview.swap(rgb);
                _preview_w = j.frame.w;
                _preview_h = j.frame.h;
                _preview_dirty = true;
                _kept_fraction = n ? (float)((double)kept / (double)n) : -1.0f;
                _feature_fraction =
                    n && features ? (float)((double)for_features / (double)n) : -1.0f;
                _status.clear();
                FrameOutcome o;
                o.target = subject || !prompt.empty() || clicked;
                o.clicked = clicked;
                o.subject = subject;
                o.keep = settings.keep_subject;
                o.matched = !detections.detections.empty();
                o.removed = removed > 0;
                o.hidden = hidden > 0;
                o.fixed = std::any_of(stencil_px.begin(), stencil_px.end(),
                                      [](uint8_t v) { return v <= 127; });
                if (const spirula::i18n::Msg* m = outcome_notice(o))
                    _notice = m->get();
            }
#endif
        } catch (const std::exception& e) {
            set_error(e.what());
        }
    });
}

// ---------------------------------------------------------------------------
// Drawing
// ---------------------------------------------------------------------------

void SegmentPanel::upload_preview() {
    std::vector<uint8_t> pixels;
    int w = 0, h = 0;
    {
        std::lock_guard<std::mutex> lk(_mu);
        if (!_preview_dirty) return;
        _preview_dirty = false;
        pixels = _preview;
        w = _preview_w;
        h = _preview_h;
    }
    if (pixels.empty() || w <= 0 || h <= 0) return;
    if (!_tex) glGenTextures(1, &_tex);
    glBindTexture(GL_TEXTURE_2D, _tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, w, h, 0, GL_RGB, GL_UNSIGNED_BYTE,
                 pixels.data());
    _tex_w = w;
    _tex_h = h;
}

// The stencil as a translucent red layer over the frame's on-screen part. A
// raster, not draw calls: keep and remove shapes compose into regions no path
// describes, and this rasterizer is the one that writes the masks.
void SegmentPanel::upload_stencil(const app::FrameMask& stencil, const float win[4], int w,
                                  int h) {
    char view[96];
    std::snprintf(view, sizeof view, "|%g,%g,%g,%g|%dx%d", win[0], win[1], win[2], win[3], w, h);
    std::string key = app::format_mask_shapes(stencil.shapes) + view;
    if (stencil.border) key += app::format_mask_shapes({*stencil.border});
    if (key == _stencil_key) return;
    _stencil_key = key;
    // The GUI never sets FrameMask::image, so shapes and border are the overlay.
    if (stencil.empty()) {
        if (_stencil_tex) {
            glDeleteTextures(1, &_stencil_tex);
            _stencil_tex = 0;
        }
        return;
    }
    app::FrameMask part;
    for (const app::MaskShape& s : stencil.shapes)
        part.shapes.push_back(stencil_crop(s, win[0], win[1], win[2], win[3]));
    if (stencil.border) part.border = stencil_crop(*stencil.border, win[0], win[1], win[2], win[3]);
    std::vector<uint8_t> px;
    std::string err;
    if (!app::rasterize_frame_mask(part, w, h, px, err)) return;
    std::vector<uint8_t> rgba((size_t)w * h * 4, 0);
    for (size_t i = 0; i < px.size(); i++) {
        if (px[i] > 127) continue;
        rgba[i * 4 + 0] = 235;
        rgba[i * 4 + 1] = 45;
        rgba[i * 4 + 2] = 45;
        rgba[i * 4 + 3] = 150;
    }
    if (!_stencil_tex) glGenTextures(1, &_stencil_tex);
    glBindTexture(GL_TEXTURE_2D, _stencil_tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                 rgba.data());
    std::copy(win, win + 4, _stencil_win);
}

void SegmentPanel::draw_image(MaskSettings& settings, app::FrameStencil& stencil,
                              bool& edited) {
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const ImVec2 pane(std::max(avail.x, 64.0f), std::max(avail.y - 8.0f, 120.0f));
    if (!_tex || _tex_w <= 0) {
        ImGui::Dummy(pane);
        return;
    }
    // An InvisibleButton rather than an Image: a plain Image is not an item the
    // mouse can hold, so a drag across it moves the WINDOW, which is exactly
    // what happens while pulling a shape's handle around.
    const ImVec2 corner = ImGui::GetCursorScreenPos();
    ui::InvisibleButtonRaw("##canvas", pane,
                           ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight |
                               ImGuiButtonFlags_MouseButtonMiddle);
    const bool hovered = ImGui::IsItemHovered();
    ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);   // the wheel zooms; nothing scrolls under it
    const ImVec2 pane_end(corner.x + pane.x, corner.y + pane.y);
    const ImGuiIO& io = ImGui::GetIO();
    const bool space = ImGui::IsKeyDown(ImGuiKey_Space);

    if (_view_w != _tex_w || _view_h != _tex_h) {
        _view = mask::View{1.0f, 0.5f * (float)_tex_w, 0.5f * (float)_tex_h};
        _view_w = _tex_w;
        _view_h = _tex_h;
    }
    const bool brush = _draw == DrawTool::Eraser ||
                       (_draw == DrawTool::Shape && _tool.id() == ToolId::Brush);
    // Not mid-stroke or mid-drag: those hold canvas pixels, which a new view would move.
    if (!_tool.in_progress() && _drag_handle == -1 && _pt_part == PenPart::None &&
        !_click_drag) {
        const mask::Mapping m0 = mask::mapping(_view, _tex_w, _tex_h, pane.x, pane.y);
        if (hovered && io.MouseWheel != 0.0f) {
            if (!io.KeyAlt)
                mask::zoom_about(_view, std::pow(1.2f, io.MouseWheel), io.MousePos.x - corner.x,
                                 io.MousePos.y - corner.y, _tex_w, _tex_h, pane.x, pane.y);
            else if (brush)
                _brush_pct = std::clamp(_brush_pct * std::pow(1.25f, io.MouseWheel), 0.2f, 25.0f);
        }
        const bool pan_down = ImGui::IsMouseDown(ImGuiMouseButton_Middle) ||
                              (space && ImGui::IsMouseDown(ImGuiMouseButton_Left));
        if (hovered && (ImGui::IsMouseClicked(ImGuiMouseButton_Middle) ||
                        (space && ImGui::IsMouseClicked(ImGuiMouseButton_Left))))
            _panning = true;
        if (_panning) {
            if (!pan_down) _panning = false;
            else mask::pan(_view, io.MouseDelta.x, io.MouseDelta.y, m0, _tex_w, _tex_h);
        }
    }
    // From here on `origin` and `size` are the picture's rectangle on screen,
    // which may overhang the pane or sit inside it with room around.
    const mask::Mapping m = mask::mapping(_view, _tex_w, _tex_h, pane.x, pane.y);
    const ImVec2 origin(corner.x + m.to_screen_x(0.0f), corner.y + m.to_screen_y(0.0f));
    const ImVec2 size((float)_tex_w * m.scale, (float)_tex_h * m.scale);
    const ImVec2 far_corner(origin.x + size.x, origin.y + size.y);
    // The tools take the pointer off the picture too, anywhere on the pane.
    const bool pointer = hovered && !space && !_panning;

    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->PushClipRect(corner, pane_end, true);
    dl->AddRectFilled(corner, pane_end, IM_COL32(24, 24, 24, 255));
    dl->AddImage((ImTextureID)(intptr_t)_tex, origin, far_corner);
    const app::FrameMask shown = resolved(stencil);
    const float win[4] = {std::max(0.0f, (corner.x - origin.x) / size.x),
                          std::max(0.0f, (corner.y - origin.y) / size.y),
                          std::min(1.0f, (pane_end.x - origin.x) / size.x),
                          std::min(1.0f, (pane_end.y - origin.y) / size.y)};
    if (win[2] > win[0] && win[3] > win[1]) {
        const float vw = (win[2] - win[0]) * size.x, vh = (win[3] - win[1]) * size.y;
        // 1024 bounds the re-raster a pan or a handle drag does every frame.
        const float k = std::min(1.0f, 1024.0f / std::max(vw, vh));
        upload_stencil(shown, win, std::max(8, (int)std::ceil(vw * k)),
                       std::max(8, (int)std::ceil(vh * k)));
    }
    auto to_screen = [&](float u, float v) {
        return ImVec2(origin.x + u * size.x, origin.y + v * size.y);
    };
    if (_stencil_tex)
        dl->AddImage((ImTextureID)(intptr_t)_stencil_tex,
                     to_screen(_stencil_win[0], _stencil_win[1]),
                     to_screen(_stencil_win[2], _stencil_win[3]));

    const PreviewFrame frame =
        _frames.empty() ? PreviewFrame{} : _frames[(size_t)_frame_idx];
    std::vector<app::MaskShape>& shapes = scope(stencil).mask.shapes;
    const std::string sel_camera = stencil.per_camera() ? shown_camera() : std::string();
    if (sel_camera != _sel_camera) {
        _shape_sel.clear();
        _sel_camera = sel_camera;
    }
    _shape_sel.clamp((int)shapes.size());
    if (_draw == DrawTool::Points && !clicks_ok()) _draw = DrawTool::Select;
    // What Delete acts on: clicks under Points, shapes under the drawing
    // tools, both under Select.
    if (_draw == DrawTool::Points) _shape_sel.clear();
    else if (_draw != DrawTool::Select) _click_sel.clear();
    if (!_click_drag) {
        // A picked click on another frame would be deleted unseen.
        ListSelection shown_clicks;
        const std::vector<int> here = clicks_here(settings);
        for (int k : _click_sel.items())
            if (std::binary_search(here.begin(), here.end(), k)) shown_clicks.add(k);
        _click_sel = shown_clicks;
    }

    // The edge map belongs to one frame; a frame change drops it, and the
    // armed livewire path asks for this frame's.
    const std::string frame_key = shown_frame_key();
    if (_livewire && _livewire_key != frame_key) {
        _livewire.reset();
        _livewire_key.clear();
        _path.set_livewire(nullptr);
        _path.cancel();
    }
    const bool path_mode = _draw == DrawTool::Path;
    const bool pen_mode = _draw == DrawTool::Pen;
    if (path_mode && !_livewire && !_livewiring.load()) start_livewire();

    // Who gets a press: under Select a click, though a shape covers it, then a
    // lone shape's controls (under the drawing tools too, so a new shape is
    // adjustable at once), then any shape's body. Points: clicks only.
    const ImVec2 mouse = ImGui::GetMousePos();
    const float mu = (mouse.x - origin.x) / size.x;
    const float mv = (mouse.y - origin.y) / size.y;
    const bool select_mode = _draw == DrawTool::Select;
    app::MaskShape* sel = _shape_sel.single() >= 0 ? &shapes[(size_t)_shape_sel.single()] : nullptr;
    bool pen_sel = sel && sel->kind == app::MaskShape::Kind::Bezier;
    // Whatever changed the list under a point drag (undo, the list) ended it.
    if (!pen_sel || _pt_anchor >= (int)(sel->pts.size() / 6)) {
        _pt_part = PenPart::None;
        _pt_pull = false;
        _pt_anchor = -1;
    }
    const bool shape_tool = _draw != DrawTool::Points;
    const bool drawing = _tool.in_progress() || _path.in_progress() || _pen.in_progress();
    const bool dragging = _drag_handle != -1 || _marquee || _pt_part != PenPart::None;
    const int click_hit =
        select_mode && pointer && !dragging ? click_at(settings, mu, mv, size.x, size.y) : -1;
    // The pen deletes an anchor it clicks, so it leaves those to Ctrl, but
    // the handles it shows drag as they are.
    bool pen_handle = false;
    if (pen_mode && pen_sel && pointer && !drawing) {
        const PenPart part = pen_hit(*sel, mu, mv, size.x, size.y, 6.0f, true).part;
        pen_handle = part == PenPart::In || part == PenPart::Out;
    }
    const bool points_now =
        pen_sel && shape_tool && !drawing && click_hit < 0 && _drag_handle == -1 && !_marquee &&
        (!pen_mode || io.KeyCtrl || pen_handle || _pt_part != PenPart::None);
    bool on_shape = false;
    if (points_now) on_shape = edit_points(stencil, *sel, mu, mv, size.x, size.y, pointer, edited);
    else if (pen_mode && pen_sel && !_pen.in_progress())
        on_shape = pen_on_shape(stencil, *sel, mu, mv, size.x, size.y, pointer, edited);
    if (shape_tool && !drawing && _pt_part == PenPart::None)
        on_shape = select_on_canvas(settings, stencil, mu, mv, size.x, size.y, pointer && !on_shape,
                                    select_mode, edited) ||
                   on_shape;
    sel = _shape_sel.single() >= 0 ? &shapes[(size_t)_shape_sel.single()] : nullptr;
    if (shape_tool && sel && _pt_part == PenPart::None) {
        float hu[3], hv[3];
        const int n = stencil_handles(*sel, hu, hv);
        for (int i = 0; i < n; i++) {
            const ImVec2 p = to_screen(hu[i], hv[i]);
            dl->AddCircleFilled(p, 6.0f, IM_COL32(255, 255, 255, 230));
            dl->AddCircle(p, 6.0f, IM_COL32(30, 30, 30, 220), 0, 1.5f);
        }
    }
    if (_marquee) {
        const ImVec2 a = to_screen(_marquee_from[0], _marquee_from[1]);
        const ImVec2 lo(std::min(a.x, mouse.x), std::min(a.y, mouse.y));
        const ImVec2 hi(std::max(a.x, mouse.x), std::max(a.y, mouse.y));
        dl->AddRectFilled(lo, hi, IM_COL32(120, 170, 255, 40));
        dl->AddRect(lo, hi, IM_COL32(150, 190, 255, 220), 0.0f, 0, 1.0f);
    }
    const bool on_click = (_draw == DrawTool::Points && clicks_ok() &&
                           drag_clicks(settings, stencil, mu, mv, size.x, size.y, pointer, edited)) ||
                          click_hit >= 0;

    // What any tool finishes becomes one shape at the end of the list, picked.
    auto add_shape = [&](const app::MaskShape& n) {
        change_shapes(stencil, edited);
        shapes.push_back(n);
        _shape_sel.set((int)shapes.size() - 1);
        _pt_anchor = -1;
        _drag_handle = -1;
    };
    ViewportInput in;
    in.hovered = pointer && !on_shape && _drag_handle == -1;
    in.x = mouse.x - origin.x;
    in.y = mouse.y - origin.y;
    in.W = (int)size.x;
    in.H = (int)size.y;
    in.down = ImGui::IsMouseDown(ImGuiMouseButton_Left);
    in.clicked = in.hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
    in.released = ImGui::IsMouseReleased(ImGuiMouseButton_Left);
    in.right_clicked = pointer && ImGui::IsMouseClicked(ImGuiMouseButton_Right);
    in.double_clicked = in.hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
    in.shift = io.KeyShift;
    in.ctrl = io.KeyCtrl;
    in.alt = io.KeyAlt;
    const bool focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) &&
                         !io.WantTextInput;
    const bool enter = focused && (ImGui::IsKeyPressed(ImGuiKey_Enter, false) ||
                                   ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false));

    // Canvas pixels <-> frame pixels, for the two tools that keep frame pixels.
    mask::PathSpace sp;
    {
        const float tw = (float)_tex_w, th = (float)_tex_h;
        sp.to_frame = [size, tw, th](float x, float y, float& fx, float& fy) {
            fx = x / size.x * tw;
            fy = y / size.y * th;
        };
        sp.from_frame = [size, tw, th](float fx, float fy, float& x, float& y) {
            x = fx / tw * size.x;
            y = fy / th * size.y;
        };
    }
    bool tool_consumed = false;
    if (path_mode) {
        _path.set_space(sp);
        _path.note_modifiers(io.KeyShift, io.KeyCtrl);
        std::vector<float> poly;
        bool closed = _path.update(in, poly, tool_consumed);
        if (enter && !closed) closed = _path.commit_pending(poly);
        if (closed) {
            ShapeStroke st;
            st.kind = ShapeKind::Polygon;
            st.pts = std::move(poly);
            app::MaskShape n;
            if (stencil_shape_from_stroke(st, size.x, size.y, stroke_removes(_path.mode_ctrl()), n))
                add_shape(n);
        }
        mask::draw_path_overlay(dl, origin, _path);
    } else if (pen_mode) {
        _pen.set_space(sp);
        _pen.note_modifiers(io.KeyShift, io.KeyCtrl);
        _pen.note_space(ImGui::IsKeyDown(ImGuiKey_Space));
        std::vector<float> anchors;
        bool closed = _pen.update(in, anchors, tool_consumed);
        if (enter && !closed) closed = _pen.commit_pending(anchors);
        app::MaskShape n;
        if (closed && stencil_shape_from_pen(anchors, size.x, size.y,
                                             stroke_removes(_pen.mode_ctrl()), n))
            add_shape(n);
        mask::draw_pen_overlay(dl, origin, _pen);
    } else if (_draw == DrawTool::Shape || _draw == DrawTool::Eraser) {
        _tool.set_brush_radius(_brush_pct * 0.01f * std::min(size.x, size.y));
        ShapeStroke st;
        bool done = _tool.update(in, st, tool_consumed);
        if (enter && !done) done = _tool.commit_pending(st);
        app::MaskShape n;
        if (done && stencil_shape_from_stroke(st, size.x, size.y, stroke_removes(io.KeyCtrl), n))
            add_shape(n);
        _tool.draw_overlay(dl, origin);
    }

    // Undo replaces the stencil, and `shapes` with it: it runs after drawing.
    // A new shape may have moved the list, so the pick is looked up again.
    int undo_request = 0;   // 1 undo, 2 redo
    sel = _shape_sel.single() >= 0 ? &shapes[(size_t)_shape_sel.single()] : nullptr;
    pen_sel = sel && sel->kind == app::MaskShape::Kind::Bezier;
    if (focused) {
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            const bool picked = !_shape_sel.empty() || !_click_sel.empty();
            if (_pen.in_progress()) _pen.cancel();
            else if (_path.in_progress()) _path.cancel();
            else if (_tool.in_progress()) _tool.cancel();
            else if (_marquee) {
                _marquee = false;
                _shape_sel = _marquee_base;
                _click_sel = _marquee_click_base;
            } else if (picked && _drag_handle == -1 && !_click_drag) {
                _shape_sel.clear();
                _click_sel.clear();
                _pt_anchor = -1;
            } else if (!select_mode && _draw != DrawTool::Points) {
                _draw = default_tool();
            }
        }
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Z, false)) {
            // A half-drawn polygon or path gives back its last point first.
            if (!io.KeyShift && pen_mode && _pen.in_progress()) _pen.pop_anchor();
            else if (!io.KeyShift && path_mode && _path.in_progress()) _path.pop_anchor();
            else if (!io.KeyShift && _tool.in_progress() && _tool.id() == ToolId::Polygon)
                _tool.pop_point();
            else undo_request = io.KeyShift ? 2 : 1;
        }
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Y, false)) undo_request = 2;
        bool erase_key = ImGui::IsKeyPressed(ImGuiKey_Backspace, false) ||
                         ImGui::IsKeyPressed(ImGuiKey_Delete, false);
        if (erase_key && pen_mode && _pen.in_progress()) {
            _pen.pop_anchor();
            erase_key = false;
        } else if (erase_key && shape_tool && pen_sel && _pt_anchor >= 0 &&
                   _pt_part == PenPart::None) {
            // The anchor last clicked goes before the shape, as in a vector editor.
            const app::FrameStencil before = stencil;
            if (pen_delete(*sel, _pt_anchor)) {
                _history.push(before);
                _stencil_key.clear();
                _shapes_edited = true;
                edited = true;
            }
            _pt_anchor = -1;
            erase_key = false;
        }
        if (!_tool.in_progress() && !_path.in_progress() && !_pen.in_progress())
            selection_keys(settings, stencil, erase_key, edited);
    }

    // Clicks land in source-image pixels, which is what the model wants, so
    // only on the picture, and only under Points.
    const bool on_picture = mu >= 0.0f && mu < 1.0f && mv >= 0.0f && mv < 1.0f;
    const bool canvas_free = pointer && on_picture && !on_click && _draw == DrawTool::Points &&
                             clicks_ok();
    if (!_listing.load() && !_frames.empty() && canvas_free &&
        (ImGui::IsMouseClicked(ImGuiMouseButton_Left) ||
         ImGui::IsMouseClicked(ImGuiMouseButton_Right))) {
        MaskClick c;
        c.x = mu * (float)_tex_w;
        c.y = mv * (float)_tex_h;
        c.positive = ImGui::IsMouseClicked(ImGuiMouseButton_Left);
        c.object = settings.current_object;
        c.frame = frame.index;
        c.position = frame.position;
        c.source = _src.clicks_from();
        c.camera = shown_camera();
        change_clicks(stencil, settings, edited);
        settings.clicks.push_back(c);
        _drag_clicks.reset();
        // Picked, and held: the press that placed it can still drag it.
        _click_sel.set((int)settings.clicks.size() - 1);
        _click_drag = c.positive;
        _click_moved = false;
        _click_pick = -1;
        _click_from[0] = mu;
        _click_from[1] = mv;
        edited = true;
    }
    if (canvas_free && !_click_drag)
        ui::SetTooltip(dmsg::click_tooltip, {settings.current_object + 1});
    else if (on_click && !_click_drag)
        ui::SetTooltip(dmsg::click_drag_tooltip);

    // Outlines: the exact boundary, over an overlay that is only 512 px wide.
    std::vector<float> fed;
    for (size_t i = 0; i < shapes.size(); i++) {
        const app::MaskShape& s = shapes[i];
        const bool picked = _shape_sel.has((int)i);
        const ImU32 col = picked ? IM_COL32(255, 255, 255, 235) : IM_COL32(255, 255, 255, 120);
        const float thick = picked ? 2.5f : 1.5f;
        switch (s.kind) {
            case app::MaskShape::Kind::Path:
                for (size_t k = 0; k + 1 < s.pts.size(); k += 2)
                    dl->PathLineTo(to_screen(s.pts[k], s.pts[k + 1]));
                dl->PathStroke(col, ImDrawFlags_Closed, thick);
                break;
            case app::MaskShape::Kind::Stroke:
                // The centre line: the fill under it already shows the width.
                for (size_t k = 0; k + 1 < s.pts.size(); k += 2)
                    dl->PathLineTo(to_screen(s.pts[k], s.pts[k + 1]));
                if (s.pts.size() == 2) dl->AddCircleFilled(to_screen(s.pts[0], s.pts[1]), thick, col);
                else dl->PathStroke(col, 0, thick);
                break;
            case app::MaskShape::Kind::Ellipse:
                dl->AddEllipse(to_screen(s.cx, s.cy),
                               ImVec2(s.rx * size.x, s.ry * size.y), col, 0.0f, 64, thick);
                break;
            case app::MaskShape::Kind::Rect:
                dl->AddRect(to_screen(s.cx, s.cy), to_screen(s.rx, s.ry), col, 0.0f, 0, thick);
                break;
            case app::MaskShape::Kind::Bezier: {
                fed = s.pts;
                for (size_t k = 0; k + 1 < fed.size(); k += 2) {
                    fed[k] *= size.x;
                    fed[k + 1] *= size.y;
                }
                const size_t n = fed.size() / 6;
                mask::draw_bezier(dl, origin, fed.data(), n, /*closed=*/true, col, thick);
                // A lone pick's anchors and handles, under every shape tool.
                if ((int)i == _shape_sel.single() && shape_tool)
                    mask::draw_bezier_points(dl, origin, fed.data(), n, _pt_anchor,
                                             /*handles=*/true);
                break;
            }
        }
    }

    for (int k : clicks_here(settings)) {
        const MaskClick& c = settings.clicks[(size_t)k];
        const ImVec2 p(origin.x + c.x / (float)_tex_w * size.x,
                       origin.y + c.y / (float)_tex_h * size.y);
        const ImU32 col = c.positive ? (ImU32)mask_object_color(c.object)
                                     : IM_COL32(240, 90, 90, 255);
        if (_click_sel.has(k))
            dl->AddCircle(p, 10.0f, IM_COL32(255, 255, 255, 235), 0, 2.0f);
        dl->AddCircleFilled(p, 6.0f, col);
        dl->AddCircle(p, 6.0f, IM_COL32(20, 20, 20, 200), 0, 1.5f);
        // A negative click is a cross, so the two are told apart without
        // relying on colour alone.
        if (!c.positive) {
            dl->AddLine(ImVec2(p.x - 3, p.y - 3), ImVec2(p.x + 3, p.y + 3),
                        IM_COL32(255, 255, 255, 255), 1.5f);
            dl->AddLine(ImVec2(p.x - 3, p.y + 3), ImVec2(p.x + 3, p.y - 3),
                        IM_COL32(255, 255, 255, 255), 1.5f);
        }
    }
    dl->PopClipRect();
    if (undo_request) undo_step(settings, stencil, undo_request == 2, edited);
}

// Anchors and handles of the selected pen shape, all in normalized
// coordinates; Shift's 45 degrees are taken in canvas pixels.
bool SegmentPanel::edit_points(app::FrameStencil& stencil, app::MaskShape& s, float mu,
                               float mv, float cw, float ch, bool hovered, bool& edited) {
    const ImGuiIO& io = ImGui::GetIO();
    if (_pt_part == PenPart::None) {
        const PenHit h = pen_hit(s, mu, mv, cw, ch, 6.0f, /*handles=*/true);
        if (!hovered || h.part == PenPart::None || h.part == PenPart::Segment) return false;
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            const float* a = &s.pts[6 * (size_t)h.index];
            const int j = h.part == PenPart::In ? 0 : h.part == PenPart::Out ? 4 : 2;
            _pt_part = h.part;
            _pt_anchor = h.index;
            _pt_from[0] = a[j];
            _pt_from[1] = a[j + 1];
            _pt_press[0] = mu;
            _pt_press[1] = mv;
            _pt_moved = false;
            _pt_pull = false;
            _drag_before = stencil;
            _drag_before_key = app::format_mask_shapes(scope(stencil).mask.shapes);
        }
        return true;
    }
    if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        const float* a = &s.pts[6 * (size_t)_pt_anchor];
        float x = (_pt_from[0] + mu - _pt_press[0]) * cw;
        float y = (_pt_from[1] + mv - _pt_press[1]) * ch;
        _pt_moved = _pt_moved || std::hypot((mu - _pt_press[0]) * cw,
                                            (mv - _pt_press[1]) * ch) >= mask::kPenDragStart;
        if (io.KeyShift) {
            const bool handle = _pt_part != PenPart::Anchor;
            mask::snap_45((handle ? a[2] : _pt_from[0]) * cw, (handle ? a[3] : _pt_from[1]) * ch,
                          x, y);
        }
        if (_pt_pull) {
            // A corner pulled open: symmetric handles, as dragging a new anchor.
            if (_pt_moved) {
                float* w = &s.pts[6 * (size_t)_pt_anchor];
                w[4] = x / cw;
                w[5] = y / ch;
                w[0] = 2.0f * w[2] - w[4];
                w[1] = 2.0f * w[3] - w[5];
            }
        } else if (_pt_moved) {
            pen_move_point(s, _pt_anchor, _pt_part, x / cw, y / ch, cw, ch, io.KeyAlt);
        }
        return true;
    }
    if (_pt_pull && !_pt_moved) pen_make_corner(s, _pt_anchor);
    _pt_part = PenPart::None;
    _pt_pull = false;
    if (_drag_before_key != app::format_mask_shapes(scope(stencil).mask.shapes)) {
        _history.push(_drag_before);
        _stencil_key.clear();
        _shapes_edited = true;
        edited = true;
    }
    return true;
}

// The pen over the picked pen shape, as vector editors have it: on its
// outline it adds an anchor, on an anchor it deletes it, and with Alt it
// turns an anchor into a corner, or pulls new handles out of it.
bool SegmentPanel::pen_on_shape(app::FrameStencil& stencil, app::MaskShape& s, float mu,
                                float mv, float cw, float ch, bool hovered, bool& edited) {
    const ImGuiIO& io = ImGui::GetIO();
    if (!hovered) return false;
    const PenHit h = pen_hit(s, mu, mv, cw, ch, 6.0f, /*handles=*/false);
    if (h.part == PenPart::None) return false;
    const bool alt = io.KeyAlt && h.part == PenPart::Anchor;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 at(ImGui::GetMousePos().x + 10.0f, ImGui::GetMousePos().y + 10.0f);
    const ImU32 badge = IM_COL32(255, 255, 255, 230);
    dl->AddLine(ImVec2(at.x - 4.0f, at.y), ImVec2(at.x + 4.0f, at.y), badge, 1.5f);
    if (h.part == PenPart::Segment)
        dl->AddLine(ImVec2(at.x, at.y - 4.0f), ImVec2(at.x, at.y + 4.0f), badge, 1.5f);
    if (alt) {
        dl->AddLine(ImVec2(at.x - 4.0f, at.y + 3.0f), ImVec2(at.x, at.y - 3.0f), badge, 1.5f);
        dl->AddLine(ImVec2(at.x, at.y - 3.0f), ImVec2(at.x + 4.0f, at.y + 3.0f), badge, 1.5f);
    }
    if (!ImGui::IsMouseClicked(ImGuiMouseButton_Left)) return true;
    if (alt) {
        // Settled on release by edit_points: a click makes a corner, a drag
        // pulls symmetric handles.
        const float* a = &s.pts[6 * (size_t)h.index];
        _pt_part = PenPart::Out;
        _pt_anchor = h.index;
        _pt_from[0] = a[2];
        _pt_from[1] = a[3];
        _pt_press[0] = mu;
        _pt_press[1] = mv;
        _pt_moved = false;
        _pt_pull = true;
        _drag_before = stencil;
        _drag_before_key = app::format_mask_shapes(scope(stencil).mask.shapes);
        return true;
    }
    const app::FrameStencil before = stencil;
    const bool changed = h.part == PenPart::Segment
                             ? (_pt_anchor = pen_insert(s, h.index, h.t)) >= 0
                             : pen_delete(s, h.index);
    if (h.part == PenPart::Anchor) _pt_anchor = -1;
    if (changed) {
        _history.push(before);
        _stencil_key.clear();
        _shapes_edited = true;
        edited = true;
    }
    return true;
}

bool SegmentPanel::select_on_canvas(MaskSettings& settings, app::FrameStencil& stencil,
                                    float mu, float mv, float cw, float ch, bool pointer,
                                    bool select, bool& edited) {
    const ImGuiIO& io = ImGui::GetIO();
    std::vector<app::MaskShape>& shapes = scope(stencil).mask.shapes;
    const int single = _shape_sel.single();
    if (_marquee) {
        // What it encloses, live; Shift adds to the earlier pick, Ctrl toggles.
        const float u0 = std::min(_marquee_from[0], mu), u1 = std::max(_marquee_from[0], mu);
        const float v0 = std::min(_marquee_from[1], mv), v1 = std::max(_marquee_from[1], mv);
        _shape_sel = _marquee_base;
        _click_sel = _marquee_click_base;
        auto take = [&](ListSelection& sel, int k) {
            if (_marquee_toggle) sel.toggle(k);
            else sel.add(k);
        };
        if (std::hypot((u1 - u0) * cw, (v1 - v0) * ch) >= io.MouseDragThreshold) {
            for (int k = 0; k < (int)shapes.size(); k++) {
                float a0, b0, a1, b1;
                stencil_bounds(shapes[(size_t)k], a0, b0, a1, b1);
                if (a0 >= u0 && a1 <= u1 && b0 >= v0 && b1 <= v1) take(_shape_sel, k);
            }
            for (int k : clicks_here(settings)) {
                const float u = settings.clicks[(size_t)k].x / (float)_tex_w;
                const float v = settings.clicks[(size_t)k].y / (float)_tex_h;
                if (u >= u0 && u <= u1 && v >= v0 && v <= v1) take(_click_sel, k);
            }
        }
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) _marquee = false;
        return true;
    }
    if (_drag_handle != -1) {
        if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            if (_drag_handle != kDragBody) {
                if (single >= 0) stencil_move_handle(shapes[(size_t)single], _drag_handle, mu, mv);
            } else if (ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
                for (int k : _shape_sel.items())
                    stencil_move(shapes[(size_t)k], mu - _drag_from_u, mv - _drag_from_v);
                if (!_click_sel.empty()) {
                    move_clicks(settings, mu - _drag_from_u, mv - _drag_from_v);
                    _click_moved = true;
                }
                _drag_from_u = mu;
                _drag_from_v = mv;
            }
            return true;
        }
        _drag_handle = -1;
        // A click that moved nothing is not a step to undo.
        const bool shapes_moved = _drag_before_key != app::format_mask_shapes(shapes);
        if (shapes_moved || _click_moved) {
            std::optional<std::vector<MaskClick>> clicks;
            if (_click_moved) clicks = std::move(_drag_clicks);
            _history.push(CanvasStep(std::move(_drag_before), std::move(clicks)));
        }
        _drag_clicks.reset();
        if (shapes_moved) _shapes_edited = true;
        if (shapes_moved || _click_moved) {
            edited = true;      // rerun once, on release
        } else if (_drag_pick >= 0) {
            _shape_sel.set(_drag_pick);
            _click_sel.clear();
        } else if (_click_pick >= 0) {
            _click_sel.set(_click_pick);
            _shape_sel.clear();
        }
        _drag_pick = _click_pick = -1;
        _click_moved = false;
        return true;
    }
    if (!pointer) return false;
    const bool press = ImGui::IsMouseClicked(ImGuiMouseButton_Left);
    const bool mod = io.KeyShift || io.KeyCtrl;
    const size_t picked = _shape_sel.size() + _click_sel.size();
    auto grab = [&](int handle) {
        _drag_handle = handle;
        _drag_from_u = mu;
        _drag_from_v = mv;
        _drag_before = stencil;
        _drag_before_key = app::format_mask_shapes(shapes);
        _drag_clicks = settings.clicks;
        _click_moved = false;
    };
    // A click is grabbed before any shape: it sits on top, and the shape it
    // marks usually covers it.
    const int click = select ? click_at(settings, mu, mv, cw, ch) : -1;
    if (click >= 0) {
        if (!press) return true;
        _pt_anchor = -1;
        if (mod && _click_sel.has(click)) {
            _click_sel.toggle(click);
            return true;
        }
        _click_pick = !mod && _click_sel.has(click) && picked > 1 ? click : -1;
        if (mod) {
            _click_sel.add(click);
        } else if (!_click_sel.has(click)) {
            _shape_sel.clear();
            _click_sel.set(click);
        }
        grab(kDragBody);
        return true;
    }
    // A lone pick's handles sit on its outline, over whatever lies there.
    if (single >= 0) {
        float hu[3], hv[3];
        const int n = stencil_handles(shapes[(size_t)single], hu, hv);
        for (int i = 0; i < n; i++)
            if (std::fabs((hu[i] - mu) * cw) < 9.0f && std::fabs((hv[i] - mv) * ch) < 9.0f) {
                if (press) grab(i);
                return true;
            }
    }
    if (!select) return false;
    const int hit = stencil_topmost(shapes, mu, mv);
    if (!press) return hit >= 0;
    _pt_anchor = -1;
    if (hit < 0) {
        if (!mod) {
            _shape_sel.clear();
            _click_sel.clear();
        }
        _marquee = true;
        _marquee_from[0] = mu;
        _marquee_from[1] = mv;
        _marquee_base = _shape_sel;
        _marquee_click_base = _click_sel;
        _marquee_toggle = io.KeyCtrl;
        return true;
    }
    if (mod && _shape_sel.has(hit)) {
        _shape_sel.toggle(hit);
        return true;
    }
    _drag_pick = !mod && _shape_sel.has(hit) && picked > 1 ? hit : -1;
    if (mod) {
        _shape_sel.add(hit);
    } else if (!_shape_sel.has(hit)) {
        _shape_sel.set(hit);
        _click_sel.clear();
    }
    grab(kDragBody);
    return true;
}

bool SegmentPanel::drag_clicks(MaskSettings& settings, const app::FrameStencil& stencil,
                               float mu, float mv, float cw, float ch, bool pointer,
                               bool& edited) {
    if (_click_drag) {
        if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            if (ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
                move_clicks(settings, mu - _click_from[0], mv - _click_from[1]);
                _click_from[0] = mu;
                _click_from[1] = mv;
                _click_moved = true;
            }
            return true;
        }
        _click_drag = false;
        if (_click_moved && _drag_clicks)
            _history.push(CanvasStep(stencil, std::move(_drag_clicks)));
        if (_click_moved) edited = true;
        else if (_click_pick >= 0) _click_sel.set(_click_pick);
        _drag_clicks.reset();
        _click_pick = -1;
        _click_moved = false;
        return true;
    }
    if (!pointer) return false;
    const int hit = click_at(settings, mu, mv, cw, ch);
    if (hit < 0) return false;
    if (!ImGui::IsMouseClicked(ImGuiMouseButton_Left)) return true;
    const ImGuiIO& io = ImGui::GetIO();
    const bool mod = io.KeyShift || io.KeyCtrl;
    if (mod && _click_sel.has(hit)) {
        _click_sel.toggle(hit);
        return true;
    }
    _click_pick = !mod && _click_sel.has(hit) && _click_sel.size() > 1 ? hit : -1;
    if (mod) _click_sel.add(hit);
    else if (!_click_sel.has(hit)) _click_sel.set(hit);
    _click_drag = true;
    _click_moved = false;
    _drag_clicks = settings.clicks;
    _click_from[0] = mu;
    _click_from[1] = mv;
    return true;
}

int SegmentPanel::click_at(const MaskSettings& settings, float mu, float mv, float cw,
                           float ch) const {
    int hit = -1;
    float best = 8.0f;      // screen pixels, a little past the dot's radius
    for (int k : clicks_here(settings)) {
        const MaskClick& c = settings.clicks[(size_t)k];
        const float d = std::hypot((c.x / (float)_tex_w - mu) * cw, (c.y / (float)_tex_h - mv) * ch);
        if (d <= best) {        // ties go to the later one, drawn on top
            best = d;
            hit = k;
        }
    }
    return hit;
}

void SegmentPanel::move_clicks(MaskSettings& settings, float du, float dv) {
    const float tw = (float)_tex_w, th = (float)_tex_h;
    for (int k : _click_sel.items()) {
        if (k >= (int)settings.clicks.size()) continue;
        MaskClick& c = settings.clicks[(size_t)k];
        // Clicks stay on the picture, where the model reads them.
        c.x = std::clamp(c.x + du * tw, 0.0f, std::nextafter(tw, 0.0f));
        c.y = std::clamp(c.y + dv * th, 0.0f, std::nextafter(th, 0.0f));
    }
}

void SegmentPanel::selection_keys(MaskSettings& settings, app::FrameStencil& stencil, bool erase,
                                  bool& edited) {
    if (_marquee || _drag_handle != -1 || _click_drag || _pt_part != PenPart::None) return;
    const ImGuiIO& io = ImGui::GetIO();
    const bool chord = io.KeyCtrl && !io.KeyShift && !io.KeyAlt;
    const bool all = chord && ImGui::IsKeyPressed(ImGuiKey_A, false);
    const bool invert = chord && ImGui::IsKeyPressed(ImGuiKey_I, false);
    const bool none = chord && ImGui::IsKeyPressed(ImGuiKey_D, false);
    erase = erase && !io.KeyCtrl && !io.KeyAlt;
    std::vector<app::MaskShape>& shapes = scope(stencil).mask.shapes;
    if (_draw == DrawTool::Points || _draw == DrawTool::Select) {
        ListSelection next;
        for (int k : clicks_here(settings))
            if (all || (invert && !_click_sel.has(k))) next.add(k);
        if (all || invert || none) _click_sel = next;
    }
    if (_draw != DrawTool::Points) {
        if (all) _shape_sel.all((int)shapes.size());
        if (invert) _shape_sel.invert((int)shapes.size());
        if (none) _shape_sel.clear();
        if (all || invert || none) _pt_anchor = -1;
    }
    if (!erase || (_click_sel.empty() && _shape_sel.empty())) return;
    // Shapes and clicks go in one step, as they were picked together.
    if (!_click_sel.empty()) change_clicks(stencil, settings, edited);
    else change_shapes(stencil, edited);
    if (!_shape_sel.empty()) _shapes_edited = true;
    const std::vector<int>& k = _click_sel.items();
    for (auto it = k.rbegin(); it != k.rend(); ++it)
        settings.clicks.erase(settings.clicks.begin() + *it);
    _click_sel.clear();
    stencil_erase(shapes, _shape_sel);
    _pt_anchor = -1;
}

std::vector<int> SegmentPanel::clicks_here(const MaskSettings& settings) const {
    const PreviewFrame frame = _frames.empty() ? PreviewFrame{} : _frames[(size_t)_frame_idx];
    const std::string camera = shown_camera();
    std::vector<int> out;
    for (size_t i = 0; i < settings.clicks.size(); i++) {
        const MaskClick& c = settings.clicks[i];
        if (mine(c) && c.frame == frame.index && c.camera == camera) out.push_back((int)i);
    }
    return out;
}

bool SegmentPanel::clicks_ok() const {
#ifdef SS_BUILD_SAM
    return _model.kind != MaskModelKind::Subject && _model.kind != MaskModelKind::Classes;
#else
    return false;
#endif
}

SegmentPanel::DrawTool SegmentPanel::default_tool() const {
    return clicks_ok() ? DrawTool::Points : DrawTool::Select;
}

// ---------------------------------------------------------------------------
// The stencil
// ---------------------------------------------------------------------------

bool SegmentPanel::stroke_removes(bool ctrl) const {
    return !((_subtract != (_draw == DrawTool::Eraser)) != ctrl);
}

void SegmentPanel::change_shapes(app::FrameStencil& stencil, bool& edited) {
    _history.push(stencil);
    _stencil_key.clear();
    _shapes_edited = true;
    edited = true;
}

void SegmentPanel::change_clicks(const app::FrameStencil& stencil, const MaskSettings& settings,
                                 bool& edited) {
    _history.push(CanvasStep(stencil, settings.clicks));
    edited = true;
}

void SegmentPanel::undo_step(MaskSettings& settings, app::FrameStencil& stencil, bool redo,
                             bool& edited) {
    const CanvasStep* next = _history.peek(redo);
    if (!next) return;
    // The other stack gets the clicks back only where this step holds them.
    std::optional<std::vector<MaskClick>> clicks;
    if (next->clicks) clicks = settings.clicks;
    CanvasStep now(stencil, std::move(clicks));
    const size_t shapes_before = scope(stencil).mask.shapes.size();
    const size_t clicks_before = settings.clicks.size();
    if (!(redo ? _history.redo(now) : _history.undo(now))) return;
    stencil = std::move(now.stencil);
    if (now.clicks) {
        settings.clicks = std::move(*now.clicks);
        // "Clear all" put the count back to one; the clicks it took return.
        for (const MaskClick& c : settings.clicks)
            settings.object_count = std::max(settings.object_count, c.object + 1);
    }
    // A move or a flip undone keeps the pick; an added or removed item does not.
    if (scope(stencil).mask.shapes.size() != shapes_before) _shape_sel.clear();
    if (settings.clicks.size() != clicks_before) _click_sel.clear();
    _drag_handle = -1;
    _drag_clicks.reset();
    _click_drag = false;
    _marquee = false;
    _pt_part = PenPart::None;
    _pt_anchor = -1;
    _stencil_key.clear();
    _shapes_edited = true;
    edited = true;
}

// The mask editor's tool row, over the picture: the same tools, keys and
// Add / Subtract, drawing shapes instead of pixels.
void SegmentPanel::draw_tools(MaskSettings& settings, app::FrameStencil& stencil, bool& edited) {
    const float w = px(78.0f);
    auto pick = [&](DrawTool t, ToolId id) {
        if (_draw != t || _tool.id() != id) {
            _tool.cancel();
            _path.cancel();
            _pen.cancel();
        }
        _draw = t;
        if (t == DrawTool::Shape || t == DrawTool::Eraser) _tool.set_id(id);
        _drag_handle = -1;
        _marquee = false;
        _click_drag = false;
        _pt_part = PenPart::None;
    };
    if (ui::KeyButton(dmsg::stencil_tool_select, w, "V", _draw == DrawTool::Select))
        pick(DrawTool::Select, ToolId::Navigate);
    ui::help_on_hover(dmsg::stencil_tool_select_help, {ctrl_key_label()});
    ImGui::SameLine();
    // G, as the mask editor's click tool.
    ImGui::BeginDisabled(!clicks_ok());
    if (ui::KeyButton(dmsg::stencil_tool_points, w, "G", _draw == DrawTool::Points))
        pick(DrawTool::Points, ToolId::Navigate);
    ImGui::EndDisabled();
    ui::help_on_hover_disabled(dmsg::stencil_tool_points_help, {ctrl_key_label()});
    // The pen takes the polygon's place and its P: clicked, it draws one.
    for (int i = (int)ToolId::Box; i <= (int)ToolId::Brush; i++) {
        const ToolRow& row = tool_table()[i];
        ImGui::SameLine();
        if (row.id == ToolId::Polygon) {
            if (ui::KeyButton(mmsg::tool_pen, w, "P", _draw == DrawTool::Pen))
                pick(DrawTool::Pen, ToolId::Navigate);
            ui::help_on_hover(dmsg::stencil_tool_pen_help, {ctrl_key_label()});
            continue;
        }
        if (ui::KeyButton(tool_label(row.id), w, row.key,
                          _draw == DrawTool::Shape && _tool.id() == row.id))
            pick(DrawTool::Shape, row.id);
    }
    ImGui::SameLine();
    if (ui::KeyButton(mmsg::tool_eraser, w, "X", _draw == DrawTool::Eraser))
        pick(DrawTool::Eraser, ToolId::Brush);
    ImGui::SameLine();
    if (ui::KeyButton(mmsg::tool_path, w, "I", _draw == DrawTool::Path))
        pick(DrawTool::Path, ToolId::Navigate);
    ui::help_on_hover(dmsg::stencil_add_path_help, {ctrl_key_label()});

    if (ui::RadioButton(mmsg::mode_add, !_subtract)) _subtract = false;
    ui::help_on_hover(mmsg::mode_help, {ctrl_key_label()});
    ImGui::SameLine();
    if (ui::RadioButton(mmsg::mode_subtract, _subtract)) _subtract = true;
    ui::help_on_hover(mmsg::mode_help, {ctrl_key_label()});
    ImGui::SameLine();
    ImGui::BeginDisabled(!_history.can_undo());
    if (ui::Button(mmsg::undo)) undo_step(settings, stencil, false, edited);
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!_history.can_redo());
    if (ui::Button(mmsg::redo)) undo_step(settings, stencil, true, edited);
    ImGui::EndDisabled();
    const bool brush = _draw == DrawTool::Eraser ||
                       (_draw == DrawTool::Shape && _tool.id() == ToolId::Brush);
    if (brush) {
        ImGui::SameLine();
        ImGui::SetNextItemWidth(px(180.0f));
        // The message's own '%' is literal to ImGui's printf, so it is doubled.
        std::string fmt;
        for (char c : spirula::i18n::format(dmsg::stencil_brush_size, {"\x01"}))
            fmt += c == '%' ? "%%" : c == '\x01' ? "%.1f" : std::string(1, c);
        ui::SliderFloatRaw("##stencilbrush", &_brush_pct, 0.2f, 25.0f, fmt.c_str(),
                           ImGuiSliderFlags_Logarithmic | ImGuiSliderFlags_AlwaysClamp);
        ui::help_on_hover(dmsg::stencil_brush_size_help);
    }
    if (_draw == DrawTool::Pen && _pen.in_progress()) {
        ImGui::SameLine();
        ui::TextDisabled(mmsg::pen_anchors, {_pen.anchor_count()});
    }
    if (_draw == DrawTool::Path) {
        ImGui::SameLine();
        ui::TextDisabled(dmsg::stencil_path_anchors, {_path.anchor_count()});
        if (_livewiring.load()) {
            ImGui::SameLine();
            ui::TextDisabled(mmsg::path_building);
        } else if (!_path.snapping()) {
            ImGui::SameLine();
            ui::TextDisabled(mmsg::path_straight);
        }
    }
    ui::TextDisabledWrapped(mmsg::hint_view);

    // The keys, while nothing is being typed and no stroke is half drawn.
    const ImGuiIO& io = ImGui::GetIO();
    if (!ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) || io.WantTextInput ||
        io.KeyCtrl || _tool.in_progress() || _path.in_progress() || _pen.in_progress() ||
        _pt_part != PenPart::None || _drag_handle != -1 || _marquee || _click_drag)
        return;
    if (ImGui::IsKeyPressed(ImGuiKey_V, false)) pick(DrawTool::Select, ToolId::Navigate);
    if (clicks_ok() && ImGui::IsKeyPressed(ImGuiKey_G, false))
        pick(DrawTool::Points, ToolId::Navigate);
    if (ImGui::IsKeyPressed(ImGuiKey_P, false)) pick(DrawTool::Pen, ToolId::Navigate);
    for (int i = (int)ToolId::Box; i <= (int)ToolId::Brush; i++) {
        const ToolRow& row = tool_table()[i];
        if (row.id == ToolId::Polygon) continue;
        if (ImGui::IsKeyPressed((ImGuiKey)row.imgui_key, false)) pick(DrawTool::Shape, row.id);
    }
    if (ImGui::IsKeyPressed(ImGuiKey_X, false)) pick(DrawTool::Eraser, ToolId::Brush);
    if (ImGui::IsKeyPressed(ImGuiKey_I, false)) pick(DrawTool::Path, ToolId::Navigate);
    if (brush && ImGui::IsKeyPressed(ImGuiKey_LeftBracket, true))
        _brush_pct = std::max(0.2f, _brush_pct / 1.25f);
    if (brush && ImGui::IsKeyPressed(ImGuiKey_RightBracket, true))
        _brush_pct = std::min(25.0f, _brush_pct * 1.25f);
}

// One list goes where the tools draw. A per-camera set naming the shown camera
// restores the cameras it names; else the shown one gets row_list's. It refuses
// an input with none of its cameras.
bool SegmentPanel::load_file(app::FrameStencil& s, const std::string& path, bool whole) {
    app::MaskSet set;
    std::string err;
    if (!load_stencil_preset(path, set, err)) {
        _saved_msg = spirula::i18n::format(dmsg::stencil_load_failed, {err});
        _saved_msg_err = true;
        return false;
    }
    if (set.per_camera() && !_cameras.empty()) {
        std::string names;
        bool any = false;
        for (const auto& [camera, shapes] : set.cameras) {
            names += (names.empty() ? "" : ", ") + camera;
            any = any || std::find(_cameras.begin(), _cameras.end(), camera) != _cameras.end();
        }
        if (!any) {
            _saved_msg = spirula::i18n::format(dmsg::stencil_set_no_camera, {names});
            _saved_msg_err = true;
            return false;
        }
    }
    bool edited = false;
    change_shapes(s, edited);
    const std::string shown = shown_camera();
    const bool restore = set.per_camera() && (whole || set.cameras.count(shown));
    if (restore && !s.per_camera() && _cameras.size() > 1) set_per_camera(s, true);
    if (whole && restore) {
        app::apply_mask_set(s, set);
    } else {
        // Cameras the set does not name keep their own areas.
        if (restore)
            for (auto& [camera, cs] : s.cameras)
                if (const auto it = set.cameras.find(camera); it != set.cameras.end())
                    cs.mask.shapes = it->second;
        scope(s).mask.shapes = row_list(set, shown);
    }
    _shape_sel.clear();
    _drag_handle = -1;
    _saved_msg.clear();
    _editing.reset();
    _needs_run = true;
    return true;
}

void SegmentPanel::start_editing(app::FrameStencil& s, const StencilPreset& set) {
    // As saved, so Save changes writes back the same set; shown where it draws.
    if (!load_file(s, set.path, /*whole=*/true)) return;
    if (!set.cameras.empty() &&
        std::find(set.cameras.begin(), set.cameras.end(), shown_camera()) == set.cameras.end())
        for (const std::string& camera : set.cameras)
            if (show_camera(camera)) break;
    _editing = set;
    _save_name = set.name;
}

bool SegmentPanel::show_camera(const std::string& camera) {
    if (std::find(_cameras.begin(), _cameras.end(), camera) == _cameras.end()) return false;
    if (shown_camera() == camera) return true;
    if (_src.is_video) {
        const auto it = std::find(_folders.begin(), _folders.end(), camera);
        if (it == _folders.end()) return false;
        select_folder((int)(it - _folders.begin()));
    } else {
        std::string sub = camera;
        if (_src.look.packed_lenses >= 2) {
            for (size_t i = 0; i < _folders.size(); i++) {
                const std::string& lens = _folders[i];
                if (camera == lens || camera.compare(0, lens.size() + 1, lens + "/") == 0) {
                    _folder_idx = (int)i;
                    sub = camera == lens ? std::string() : camera.substr(lens.size() + 1);
                    break;
                }
            }
        }
        const auto it = std::find_if(_frames.begin(), _frames.end(), [&](const PreviewFrame& f) {
            return camera_of(f.path) == sub;
        });
        if (it == _frames.end()) return false;
        _frame_idx = (int)(it - _frames.begin());
    }
    _frame_dirty = true;
    _needs_run = true;
    return true;
}

void SegmentPanel::draw_saved_areas(app::FrameStencil& s) {
    if (ui::SmallButton(dmsg::stencil_load)) {
        _saved = list_stencil_presets();
        _in_dataset = list_dataset_stencils(_workspace);
        ImGui::OpenPopup("##stencilload");
    }
    std::optional<StencilPreset> edit;
    if (ImGui::BeginPopup("##stencilload")) {
        // With separate areas, what another camera has drawn, saved or not.
        const std::string shown = shown_camera();
        for (const std::string& camera : s.per_camera() ? _cameras : std::vector<std::string>{}) {
            const std::vector<app::MaskShape>& from = s.for_camera(camera).mask.shapes;
            if (camera == shown || from.empty()) continue;
            const std::string label = spirula::i18n::format(dmsg::stencil_same_as_camera, {camera});
            if (ui::SelectableRaw(label + "##cam" + camera, false)) {
                bool edited = false;
                change_shapes(s, edited);
                scope(s).mask.shapes = from;
                _shape_sel.clear();
                _drag_handle = -1;
                _editing.reset();
                _needs_run = true;
            }
            ui::help_on_hover(dmsg::stencil_same_as_camera_help, {camera});
        }
        auto list = [&](const std::vector<StencilPreset>& sets, const char* id) {
            for (const StencilPreset& p : sets) {
                if (ui::SelectableRaw(stencil_preset_label(p) + id + p.path, false))
                    load_file(s, p.path);
                if (_set_menu.item(p)) edit = p;
            }
        };
        ui::SeparatorText(dmsg::stencil_saved_areas);
        list(_saved, "##");
        // Kept by earlier runs into this output folder, saved or not.
        if (!_in_dataset.empty()) {
            ui::SeparatorText(dmsg::stencil_in_dataset);
            list(_in_dataset, "##ds");
        }
        ImGui::Separator();
        if (ui::Selectable(dmsg::stencil_other_file)) _browse_requested = true;
        if (edit) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    if (edit) start_editing(s, *edit);
    if (const auto change = _set_menu.draw_dialogs(_saved_msg, _saved_msg_err))
        if (_editing && _editing->path == change->was) {
            _editing = change->now;
            if (_editing) _save_name = _editing->name;
        }
    // With separate areas on, the set is the whole input's: a file per camera
    // when the cameras differ.
    const app::MaskSet to_save =
        s.per_camera() ? app::mask_set_of(s) : app::MaskSet{scope(s).mask.shapes, {}};
    ImGui::SameLine();
    ImGui::BeginDisabled(to_save.empty());
    if (ui::SmallButton(dmsg::stencil_save)) ImGui::OpenPopup("##stencilsave");
    ImGui::EndDisabled();
    ui::help_on_hover_disabled(dmsg::stencil_save_help);
    if (ImGui::BeginPopup("##stencilsave")) {
        next_label_inline();
        ImGui::SetNextItemWidth(px(kTextFieldW));
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        const bool enter = ui::InputTextWithHint(gmsg::preset_name, gmsg::preset_name_hint,
                                                 &_save_name,
                                                 ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::BeginDisabled(_save_name.empty());
        if ((ui::Button(mmsg::save) || enter) && !_save_name.empty()) {
            std::string path, err;
            if (save_stencil_preset(_save_name, to_save, path, err)) {
                _saved_msg = spirula::i18n::format(dmsg::stencil_saved_as, {path});
                _saved_msg_err = false;
            } else {
                _saved_msg = spirula::i18n::format(dmsg::stencil_save_failed, {err});
                _saved_msg_err = true;
            }
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ui::Button(dmsg::cancel)) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ui::help_on_hover(dmsg::stencil_saved_areas);
    if (_editing) {
        ui::TextDisabledWrapped(dmsg::stencil_editing, {stencil_preset_label(*_editing)});
        // A one-list set stays one, where Save... would write every camera's.
        const app::MaskSet edited = _editing->cameras.empty()
                                        ? app::MaskSet{scope(s).mask.shapes, {}}
                                        : app::mask_set_of(s);
        ImGui::BeginDisabled(edited.empty());
        if (ui::SmallButton(dmsg::stencil_save_changes)) {
            std::string err;
            _saved_msg_err = !update_stencil_preset(*_editing, edited, err);
            _saved_msg = spirula::i18n::format(
                _saved_msg_err ? dmsg::stencil_save_failed : dmsg::stencil_saved_as,
                {_saved_msg_err ? err : _editing->path});
        }
        ImGui::EndDisabled();
    }
    if (!_saved_msg.empty()) {
        if (_saved_msg_err)
            ui::TextColoredWrappedRaw(kErr, _saved_msg);
        else
            ui::TextColoredWrappedRaw(ImGui::GetStyle().Colors[ImGuiCol_TextDisabled], _saved_msg);
    }
}

void SegmentPanel::draw_stencil(app::FrameStencil& s, bool& edited) {
    ui::Text(dmsg::stencil_section);
    ui::help_on_hover(dmsg::stencil_section_help);

    // What is edited below: the input's, or the shown camera's own.
    app::CameraStencil* cs = &scope(s);
    const bool several = _cameras.size() > 1;
    if (several || s.per_camera()) {
        bool per = s.per_camera();
        if (ui::Checkbox(dmsg::stencil_per_camera, &per)) {
            // Undoable, but no drawn shape changes: a named set stays named.
            _history.push(s);
            edited = true;
            set_per_camera(s, per);
            cs = &scope(s);
        }
        ui::help_on_hover(dmsg::stencil_per_camera_help);
        if (s.per_camera()) {
            const std::string cam = shown_camera();
            ui::TextDisabled(dmsg::stencil_per_camera_editing, {cam.empty() ? std::string("/") : cam});
        }
    }

    bool detect = cs->detect_border;
    if (ui::Checkbox(dmsg::stencil_border, &detect)) {
        _history.push(s);
        _stencil_key.clear();
        edited = true;
        cs->detect_border = detect;
    }
    ui::help_on_hover(dmsg::stencil_border_help);
    if (cs->detect_border) {
        // Lazily, here rather than off the checkbox: the option is on already
        // when the panel opens on an input that was set up before.
        if (!_listing.load() && !_detect_asked) start_detect();
        // The slider walks into other camera folders, whose circle is not this
        // one's; refit rather than draw the wrong circle over the frame.
        else if (!_detecting.load() && !_frames.empty() &&
                 shown_camera() != _border_camera)
            start_detect();
        ImGui::Indent();
        // One undo step per drag, taken from the stencil as the drag found it.
        const app::FrameStencil before = s;
        float pct = cs->shrink * 100.0f;
        ImGui::SetNextItemWidth(-1);
        if (ui::SliderFloatRaw("##shrink", &pct, -10.0f, 30.0f, "%.1f%%",
                               ImGuiSliderFlags_AlwaysClamp)) {
            cs->shrink = pct / 100.0f;
            _stencil_key.clear();
            edited = true;
        }
        if (ImGui::IsItemActivated()) _history.push(before);
        ui::help_on_hover(dmsg::stencil_shrink_help, {ctrl_key_label()});
        if (_detecting.load())
            ui::TextDisabled(dmsg::stencil_looking);
        else if (_detect_asked && !_border.found)
            ui::TextColoredWrapped(kWarn,
                                   dmsg::stencil_border_none);
        if (!_detecting.load() && !_listing.load() &&
            ui::SmallButton(dmsg::stencil_look_again))
            start_detect();
        if (!_busy.load() && !_detecting.load() && !_listing.load() &&
            _border.found && shown_camera() == _border_camera) {
            ImGui::SameLine();
            if (ui::SmallButton(dmsg::stencil_edit_border)) {
                // The ellipse fits one lens: on a many-camera input it is that
                // camera's, and the others keep their own fits.
                change_shapes(s, edited);
                if (several && !s.per_camera()) set_per_camera(s, true);
                cs = &scope(s);
                if (app::edit_detected_border(*cs, _border)) {
                    _shape_sel.set(0);
                    _drag_handle = -1;
                    _draw = DrawTool::Select;
                    _tool.cancel();
                    _path.cancel();
                    _pen.cancel();
                }
            }
            ui::help_on_hover(dmsg::stencil_edit_border_help);
        }
        ImGui::Unindent();
    }

    ImGui::Spacing();
    ui::Text(dmsg::stencil_shapes);
    ui::help_on_hover(dmsg::stencil_shapes_help, {ctrl_key_label()});
    draw_saved_areas(s);

    std::vector<app::MaskShape>& shapes = scope(s).mask.shapes;
    for (size_t i = 0; i < shapes.size(); i++) {
        app::MaskShape& sh = shapes[i];
        ImGui::PushID((int)i);
        const spirula::i18n::Msg& kind_label =
            sh.kind == app::MaskShape::Kind::Rect      ? dmsg::stencil_shape_box
            : sh.kind == app::MaskShape::Kind::Path    ? dmsg::stencil_shape_path
            : sh.kind == app::MaskShape::Kind::Stroke  ? dmsg::stencil_shape_stroke
            : sh.kind == app::MaskShape::Kind::Bezier  ? dmsg::stencil_shape_curve
                                                       : dmsg::stencil_shape_circle;
        const std::string label = spirula::i18n::format(kind_label, {(int)i + 1});
        const ImGuiIO& io = ImGui::GetIO();
        if (ui::RadioButtonRaw(label.c_str(), _shape_sel.has((int)i))) {
            _shape_sel.click((int)i, io.KeyShift, io.KeyCtrl);
            if (!io.KeyShift && !io.KeyCtrl) _click_sel.clear();
            _drag_handle = -1;
            _marquee = false;
            _pt_part = PenPart::None;
            _pt_anchor = -1;
            // Moving it is the Select tool's; picking it is asking for that.
            // The pen edits a pen shape where it is.
            if (!_shape_sel.empty() && _draw != DrawTool::Pen) _draw = DrawTool::Select;
            _tool.cancel();
            _path.cancel();
            _pen.cancel();
        }
        ImGui::SameLine();
        if (ui::SmallButton(sh.remove ? dmsg::stencil_removes_inside
                                      : dmsg::stencil_keeps_inside)) {
            change_shapes(s, edited);
            shapes[i].remove = !shapes[i].remove;
        }
        ui::help_on_hover(dmsg::stencil_flip_help);
        ImGui::SameLine();
        if (ui::SmallButton(dmsg::remove)) {
            change_shapes(s, edited);
            shapes.erase(shapes.begin() + (long)i);
            _shape_sel.erase((int)i);
            _drag_handle = -1;
            _pt_part = PenPart::None;
            _pt_anchor = -1;
            ImGui::PopID();
            break;
        }
        ImGui::PopID();
    }
    _shape_sel.clamp((int)shapes.size());
    if (!_shape_sel.empty()) {
        const int one = _shape_sel.single();
        ui::TextDisabledWrapped(
            _draw != DrawTool::Select ? dmsg::stencil_selected_hint
            : one < 0                 ? dmsg::stencil_drag_hint_many
            : shapes[(size_t)one].kind == app::MaskShape::Kind::Bezier ? dmsg::stencil_points_hint
                                                                       : dmsg::stencil_drag_hint);
    }
}

// ---------------------------------------------------------------------------
// The object list
// ---------------------------------------------------------------------------

void SegmentPanel::draw_objects(MaskSettings& settings, const app::FrameStencil& stencil,
                                bool& edited) {
    const long long cur = _frames.empty() ? 0 : _frames[(size_t)_frame_idx].index;
    draw_mask_objects(settings, cur, shown_camera(), _src.clicks_from(), edited, [&] {
        change_clicks(stencil, settings, edited);
        _click_sel.clear();     // its indices are about to move
    });
}

void SegmentPanel::draw(MaskSettings& settings, app::FrameStencil& stencil) {
    if (!_open) return;

    {
        std::lock_guard<std::mutex> lk(_mu);
        if (_frames_ready) {
            _src = std::move(_listed_src);
            _frames = std::move(_frames_pending);
            _all_files = std::move(_all_files_pending);
            _folders = std::move(_folders_pending);
            _frames_ready = false;
            _listing = false;
            _cameras = camera_names();
            if (_target_frame && !_frames.empty()) show_frame(*_target_frame);
            _target_frame.reset();
        }
    }
    if (_camera_request && !_listing.load()) {
        if (show_camera(*_camera_request) && _cameras.size() > 1 && !stencil.per_camera())
            set_per_camera(stencil, true);
        _camera_request.reset();
    }
    if (_edit_request && !_listing.load()) {
        const EditRequest request = std::move(*_edit_request);
        _edit_request.reset();
        start_editing(stencil, request.set);
    }
    upload_preview();
    {
        std::lock_guard<std::mutex> lk(_mu);
        if (_border_ready) {
            _border_ready = false;
            _border = _border_pending;
            _stencil_key.clear();
            _needs_run = true;
        }
    }
    {
        std::lock_guard<std::mutex> lk(_mu);
        if (_livewire_ready) {
            _livewire_ready = false;
            _livewire = std::move(_livewire_pending);
            _livewire_key = _livewire_pending_key;
            _path.set_livewire(_livewire.get());
            char ms[32];
            std::snprintf(ms, sizeof ms, "%.0f", _livewire_ms);
            _status = spirula::i18n::format(mmsg::path_edge_map,
                                            {_livewire->width(), _livewire->height(),
                                             _livewire->step(), std::string(ms)});
        }
    }

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowSize(ImVec2(vp->WorkSize.x * 0.8f, vp->WorkSize.y * 0.8f),
                             ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(vp->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    bool open = true;
    if (!ImGui::Begin(ui::detail::label(dmsg::preview_title), &open,
                      ImGuiWindowFlags_NoCollapse)) {
        ImGui::End();
        if (!open) close();
        return;
    }

    const bool class_model = _model.kind == MaskModelKind::Classes;
    ui::TextDisabled(class_model ? dmsg::preview_legend_classes : dmsg::preview_legend);
    if (_model.text && _model.kind != MaskModelKind::Subject && !_model.empty() &&
        !(class_model ? settings.feature_classes : settings.feature_prompt).empty())
        ui::TextDisabled(dmsg::preview_legend_features);
    ImGui::Separator();

    // ---- controls ----
    const float panel_w = 360.0f;
    ImGui::BeginChild("##segctl", ImVec2(panel_w, 0), ImGuiChildFlags_Borders);

    bool edited = false;

#ifndef SS_BUILD_SAM
    // No segmentation in this build, so the half of the panel that prompts a
    // model would be a row of dead controls. The shapes below need none.
    ui::TextWrapped(dmsg::mask_objects_need_segmentation);
    ui::help_on_hover_raw(backends().masking_reason.c_str());
#else
    // Polarity first, and the two fields below it are labelled by it: the same
    // box means "take this out" or "this is the subject" depending on the
    // radio, and a label that does not follow the switch reads as a bug.
    // Stacked, not side by side: at this panel width the second label clips.
    const bool subject = _model.kind == MaskModelKind::Subject;
    if (_model.kind == MaskModelKind::Classes) {
        // Boxes to tick, all of them removed: the model reads no words and no click.
        ui::Text(dmsg::preview_what_removed);
        edited |= draw_class_picks(settings.classes, mask_class_subjects());
        ImGui::Spacing();
        edited |= draw_margin_slider(settings.dilate_ratio, settings.shrink_ratio, false, -1.0f,
                                     /*inline_label=*/false);
        ImGui::Spacing();
        ui::Text(dmsg::mask_features_only);
        ui::help_on_hover(dmsg::preview_features_only_help);
        ImGui::PushID("features");
        edited |= draw_class_picks(settings.feature_classes, mask_feature_class_subjects());
        ImGui::PopID();
    } else {
    int polarity = settings.keep_subject ? 1 : 0;
    if (subject) {
        if (ui::RadioButton(dmsg::mask_subject_keep, polarity == 1)) polarity = 1;
        if (ui::RadioButton(dmsg::mask_subject_remove, polarity == 0)) polarity = 0;
    } else {
        if (ui::RadioButton(dmsg::mask_remove_named, polarity == 0)) polarity = 0;
        if (ui::RadioButton(dmsg::mask_keep_named, polarity == 1)) polarity = 1;
    }
    if ((polarity == 1) != settings.keep_subject) {
        settings.keep_subject = polarity == 1;
        edited = true;
    }
    ui::help_on_hover(subject ? dmsg::mask_subject_polarity_help : dmsg::preview_polarity_help);
    const bool keep = settings.keep_subject;

    // BiRefNet reads no prompt and takes no click: what is left of this half
    // of the panel is the margin.
    if (subject) {
        ImGui::Spacing();
        ImGui::PushTextWrapPos(0.0f);
        ui::TextDisabled(dmsg::mask_subject_note);
        ImGui::PopTextWrapPos();
        ImGui::Spacing();
        edited |= draw_margin_slider(settings.dilate_ratio, settings.shrink_ratio, keep, -1.0f,
                                     /*inline_label=*/false);
    } else {

    // English, whatever the interface language is -- see MaskPrompt.h. A pick
    // that reads no words gets the clicks alone.
    if (!_model.text) {
        ImGui::Spacing();
        ImGui::PushTextWrapPos(0.0f);
        ui::TextDisabled(dmsg::preview_clicks_only);
        ImGui::PopTextWrapPos();
    } else {
    ImGui::Spacing();
    ui::Text(keep ? dmsg::preview_what_kept : dmsg::preview_what_removed);
    ImGui::SetNextItemWidth(-1);
    edited |= ui::InputTextEnglishRaw(
        "##prompt",
        keep ? "the statue; its pedestal" : "tourist; pedestrian; child; person; car; shadow of a person",
        &settings.prompt);
    ui::help_on_hover(keep ? dmsg::preview_prompt_help_keep
                           : dmsg::preview_prompt_help_remove);

    ImGui::Spacing();
    ui::Text(keep ? dmsg::preview_but_remove_these
                  : dmsg::preview_but_keep_these);
    ImGui::SetNextItemWidth(-1);
    edited |= ui::InputTextEnglishRaw(
        "##negprompt",
        keep ? "the hand holding it" : "person in a painting",
        &settings.negative_prompt);
    ui::help_on_hover(keep ? dmsg::preview_negative_help_keep
                           : dmsg::preview_negative_help_remove);

    // The palette matters more here than on the dataset screen: this panel is
    // where a prompt is actually iterated on, one try at a time.
    if (spirula::i18n::current() != spirula::i18n::Lang::en)
        ui::TextDisabled(dmsg::mask_english_only);
    edited |= draw_subject_palette(settings.prompt, settings.negative_prompt,
                                   keep);
    }

    // Under the prompts because it is a property of what they matched, and it
    // moves the red on the picture: the outlines come back tight against the
    // object and leave a rim of its colour that would be reconstructed.
    ImGui::Spacing();
    edited |= draw_margin_slider(settings.dilate_ratio, settings.shrink_ratio, keep, -1.0f,
                                 /*inline_label=*/false);

    // Below the margin, which does not apply to it.
    if (_model.text) {
        ImGui::Spacing();
        ui::Text(dmsg::mask_features_only);
        ImGui::SetNextItemWidth(-1);
        edited |= ui::InputTextEnglishRaw("##featprompt", "sky; cloud",
                                          &settings.feature_prompt);
        ui::help_on_hover(dmsg::preview_features_only_help);
        edited |= draw_feature_palette(settings.feature_prompt);
    }

    ImGui::Spacing();
    ImGui::Separator();
    draw_objects(settings, stencil, edited);
    }
    }
#endif

    ImGui::Spacing();
    ImGui::Separator();
    draw_stencil(stencil, edited);

    // ---- which camera, then which frame ----
    if (_folders.size() > 1 && _src.lens < 0) {
        ImGui::Spacing();
        ui::Text(dmsg::preview_camera);
        ImGui::SetNextItemWidth(-1);
        if (ui::BeginComboRaw("##camera",
                              _folders[(size_t)_folder_idx].c_str())) {
            for (size_t i = 0; i < _folders.size(); i++)
                if (ui::SelectableRaw(_folders[i], (int)i == _folder_idx))
                    select_folder((int)i);
            ImGui::EndCombo();
        }
        ui::help_on_hover(dmsg::preview_camera_help);
    }
    if (_frames.size() > 1) {
        ImGui::Spacing();
        int idx = _frame_idx;
        const int max_idx = (int)_frames.size() - 1;
        const std::string slider_fmt = spirula::i18n::format(dmsg::preview_frame, {"%d"});

        const float input_w = px(70.0f);
        const float gap = px(4.0f);
        const float slider_w = ImGui::GetContentRegionAvail().x - input_w - gap;

        ImGui::SetNextItemWidth(slider_w);
        if (ui::SliderIntRaw("##frame", &idx, 0, max_idx, slider_fmt.c_str())) {
            _frame_idx = std::clamp(idx, 0, max_idx);
            _frame_dirty = true;
            _needs_run = true;
        }
        ui::help_on_hover(dmsg::preview_frame_help);

        ImGui::SameLine(0.0f, gap);
        ImGui::SetNextItemWidth(input_w);
        int input_val = idx;
        if (ui::InputIntRaw("##frame_input", &input_val)) {
            input_val = std::clamp(input_val, 0, max_idx);
            if (input_val != _frame_idx) {
                _frame_idx = input_val;
                _frame_dirty = true;
                _needs_run = true;
            }
        }
        ui::help_on_hover(dmsg::preview_frame_help);

        if (!_src.is_video && !_frames[(size_t)_frame_idx].path.empty()) {
            const std::string name =
                fs::path(_frames[(size_t)_frame_idx].path).filename().string();
            ui::TextDisabledRaw(elide_middle(name, panel_w - px(16.0f)));
        }
    }

    ImGui::Spacing();
    ImGui::BeginDisabled(_busy.load());
    if (ui::Button(dmsg::preview_try_it, ImVec2(-1, px(30.0f)))) _needs_run = true;
    ImGui::EndDisabled();

    // Rerun once the user stops typing, so every keystroke does not queue a
    // forward pass.
    if (edited) _needs_run = true;
    if (!_listing.load() && _needs_run && !_busy.load() && !_detecting.load() &&
        _drag_handle == -1 && !ImGui::IsAnyItemActive()) {
        _needs_run = false;
        start_job(settings, resolved(stencil));
    }

    ImGui::Spacing();
    float kept_fraction = -1.0f, feature_fraction = -1.0f;
    bool model_missing = false;
    {
        std::lock_guard<std::mutex> lk(_mu);
        model_missing = _model_missing;
        // Segmentation errors and progress come from the inference layer.
        if (!_error.empty())
            ui::TextColoredWrappedRaw(app::is_ffmpeg_missing_text(_error) ? kWarn : kErr, _error);
        else if (!_notice.empty())
            ui::TextColoredWrappedRaw(kWarn, _notice);
        else if (!_status.empty() && !model_missing)
            ui::TextDisabledRaw(_status);
        kept_fraction = _kept_fraction;
        feature_fraction = _feature_fraction;
    }
    if (model_missing && !_pick_model) {
        ui::TextColoredWrapped(kErr,
                               spirula::i18n::msg::log::err_no_model_selected);
    } else if (model_missing) {
        ui::TextColoredWrapped(kWarn, dmsg::preview_needs_model,
                               {dmsg::mask_enable.get()});
        const MaskModelFiles picked = _pick_model();
        if (!picked.empty()) {
            _model = picked;
            _needs_run = true;
            std::lock_guard<std::mutex> lk(_mu);
            _model_missing = false;
        }
    }
    if (kept_fraction >= 0.0f) {
        char pct[16];
        std::snprintf(pct, sizeof pct, "%.0f", 100.0f * kept_fraction);
        ui::Text(dmsg::preview_kept_fraction, {pct});
        if (feature_fraction >= 0.0f) {
            std::snprintf(pct, sizeof pct, "%.0f", 100.0f * feature_fraction);
            ui::Text(dmsg::preview_features_kept_fraction, {pct});
        }
        if (kept_fraction < 0.05f)
            ui::TextColoredWrapped(kWarn,
                                   settings.keep_subject
                                       ? dmsg::preview_almost_nothing_kept
                                       : dmsg::preview_almost_all_masked);
    }

    ImGui::EndChild();

    ImGui::SameLine();
    ImGui::BeginChild("##segimg", ImVec2(0, 0));
    bool canvas_edited = false;
    draw_tools(settings, stencil, canvas_edited);
    draw_image(settings, stencil, canvas_edited);
    if (canvas_edited) _needs_run = true;
    ImGui::EndChild();

    ImGui::End();
    if (!open) close();
}

}  // namespace gui
