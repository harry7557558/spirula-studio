// TrackView.cpp -- see TrackView.h.

#include "app/gui/TrackView.h"

#include "app/gui/Layout.h"
#include "app/gui/Picture.h"
#include "app/gui/Ui.h"
#include "i18n/TimeFormat.h"
#include "i18n/catalog/Dataset.h"
#include "i18n/catalog/Gui.h"

#include "app/gui/edit/SelectShape.h"
#include "external/stb_image.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdio>
#include <iterator>

namespace gui {

namespace dmsg = spirula::i18n::msg::dataset;
namespace gmsg = spirula::i18n::msg::gui;

namespace {

// The overlay's colours on black, and on the light theme's white. One colour
// a chunk, so a break in the path is seen as one.
struct Inks {
    ImU32 chunk[6], kept, kept_guess, at, rig, axis[3];
    ImU32 under;   // behind a kept frame's mark, so it reads over a dense map
};
const Inks kInks[2] = {
    {{IM_COL32(96, 196, 255, 255), IM_COL32(255, 176, 84, 255), IM_COL32(140, 226, 130, 255),
      IM_COL32(240, 130, 190, 255), IM_COL32(190, 160, 255, 255), IM_COL32(240, 220, 110, 255)},
     IM_COL32(255, 255, 255, 230), IM_COL32(220, 220, 220, 190), IM_COL32(40, 255, 255, 255),
     IM_COL32(255, 255, 255, 255),
     {IM_COL32(255, 96, 96, 255), IM_COL32(96, 255, 96, 255), IM_COL32(110, 150, 255, 255)},
     IM_COL32(0, 0, 0, 170)},
    {{IM_COL32(20, 130, 210, 255), IM_COL32(220, 115, 20, 255), IM_COL32(45, 150, 50, 255),
      IM_COL32(200, 60, 140, 255), IM_COL32(120, 80, 220, 255), IM_COL32(175, 145, 0, 255)},
     IM_COL32(24, 26, 32, 230), IM_COL32(70, 76, 90, 190), IM_COL32(0, 150, 170, 255),
     IM_COL32(24, 26, 32, 255),
     {IM_COL32(210, 40, 40, 255), IM_COL32(30, 150, 30, 255), IM_COL32(40, 80, 220, 255)},
     IM_COL32(255, 255, 255, 190)},
};
// What is being solved for now: a colour no scene has much of.
const ImU32 kActive = IM_COL32(255, 40, 220, 255);
// Before px(): a line's width, the camera's dot, a kept frame's mark, the
// margin of what sits over the view, the least the view is tall, a dot.
constexpr float kStroke = 2.0f, kRigDot = 4.0f, kMark = 3.0f, kMargin = 8.0f, kLeastH = 80.0f, kDot = 2.0f;
constexpr float kLayersW = 230.0f;
// Of the distance the view looks from, what a normalised scene's one unit is:
// a view framed on a sphere stands 2.2 radii off at 60 degrees across.
constexpr float kNavShare = 0.45f;
// Seconds between two rebuilds of the map while the pass runs.
constexpr double kRebuildEvery = 0.25;
// The long edge a kept frame is read at, its lenses together.
constexpr int kFilePicture = 960;

int64_t at_or_before(const std::vector<int64_t>& v, int64_t x) {
    auto it = std::upper_bound(v.begin(), v.end(), x);
    return it == v.begin() ? -1 : (int64_t)(it - v.begin()) - 1;
}

bool has_content(const app::TrackLive::View& v) {
    if (!v.pictures.empty()) return true;
    for (const app::TrackLiveChunk& c : v.chunks)
        if (!c.path.empty()) return true;
    return false;
}

}  // namespace

void TrackViews::clear() {
    _set.clear();
    _shown.clear();
    _picked = nullptr;
    _follow = true;
    _live = true;
    _frame = -1;
    _tex_frame = -1;
    _tex_pass = _file_pass = nullptr;
    _view.detach();
    _built_pass = nullptr;
    _built_serial = 0;
    _built_at = -1.0;
}

void TrackViews::destroy_gl() {
    _tex.reset();
    _view.detach();
    _view.destroy_gl();
    _built_pass = nullptr;
}

void TrackViews::sync() {
    const std::vector<std::shared_ptr<app::TrackLiveSet::Pass>> passes = _set.passes();
    std::vector<Shown> next;
    for (const auto& p : passes) {
        Shown s;
        s.pass = p;
        for (Shown& old : _shown)
            if (old.pass == p) s.view = std::move(old.view);
        p->live.read(s.view);
        next.push_back(std::move(s));
    }
    _shown.swap(next);
}

// A pass is listed from the moment its video is queued, and two videos take
// turns at the decoder: the one waiting has read no frame and shows nothing.
bool TrackViews::running() {
    sync();
    for (const Shown& s : _shown)
        if (!s.view.status.done && s.view.status.frame >= 0) return true;
    return false;
}

bool TrackViews::lidar_alone() {
    sync();
    for (const Shown& s : _shown)
        if (s.view.status.lidar != 1) return false;
    return !_shown.empty();
}

// The pass asked for, else the running one that shows anything, else the
// last that does, else the last.
int TrackViews::pick() {
    for (int i = 0; i < (int)_shown.size(); i++)
        if (_shown[(size_t)i].pass.get() == _picked) return i;
    _picked = nullptr;
    int shown = -1;
    for (int i = 0; i < (int)_shown.size(); i++) {
        const Shown& s = _shown[(size_t)i];
        if (!has_content(s.view)) continue;
        if (!s.view.status.done) return i;
        shown = i;
    }
    return shown >= 0 ? shown : (int)_shown.size() - 1;
}

TrackViews::Layout TrackViews::lay_out(const Shown& p) const {
    const std::vector<app::TrackLiveChunk>& chunks = p.view.chunks;
    Layout l;
    l.origin.resize(chunks.size());
    l.reach.assign(chunks.size(), 0.0f);
    l.last = chunks.size();
    // Images alone, the tracker sets each chunk down where the last left the
    // camera, at one scale: drawn as they are. Else in a row.
    const bool in_place = !p.view.status.imu;
    float along = 0;
    V3 all_lo{1e30f, 1e30f, 1e30f}, all_hi{-1e30f, -1e30f, -1e30f};
    for (size_t k = 0; k < chunks.size(); k++) {
        const app::TrackLiveChunk& c = chunks[k];
        if (c.path.size() < 3) continue;
        l.last = k;
        V3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
        for (size_t i = 0; i + 2 < c.path.size(); i += 3) {
            const V3 q = c.upright ? V3{c.path[i], c.path[i + 1], c.path[i + 2]}
                                   : V3{c.path[i], c.path[i + 2], -c.path[i + 1]};
            lo = {std::min(lo.x, q.x), std::min(lo.y, q.y), std::min(lo.z, q.z)};
            hi = {std::max(hi.x, q.x), std::max(hi.y, q.y), std::max(hi.z, q.z)};
        }
        l.reach[k] = 0.5f * std::max({hi.x - lo.x, hi.y - lo.y, hi.z - lo.z, 1e-3f});
        if (!in_place) {
            l.origin[k] = {along + l.reach[k] - 0.5f * (lo.x + hi.x), -0.5f * (lo.y + hi.y), -lo.z};
            along += 2.6f * l.reach[k];
        }
        const V3& o = l.origin[k];
        all_lo = {std::min(all_lo.x, lo.x + o.x), std::min(all_lo.y, lo.y + o.y), std::min(all_lo.z, lo.z + o.z)};
        all_hi = {std::max(all_hi.x, hi.x + o.x), std::max(all_hi.y, hi.y + o.y), std::max(all_hi.z, hi.z + o.z)};
    }
    if (all_lo.x <= all_hi.x)
        l.extent = 0.5f * std::max({all_hi.x - all_lo.x, all_hi.y - all_lo.y, all_hi.z - all_lo.z});
    return l;
}

// A chunk that is upright has +Z up; one that is not has its first camera's
// axes, y down.
TrackViews::V3 TrackViews::world(const Shown& p, const Layout& l, size_t k, const float* q) const {
    const V3 v = p.view.chunks[k].upright ? V3{q[0], q[1], q[2]} : V3{q[0], q[2], -q[1]};
    return {v.x + l.origin[k].x, v.y + l.origin[k].y, v.z + l.origin[k].z};
}

// The map as a dataset of points and no cameras, in the frame the path is
// drawn in: the panel's own frame is left the identity, so that what is
// already on screen does not move when the map grows.
void TrackViews::rebuild(const Shown& p, const Layout& l) {
    const std::vector<app::TrackLiveChunk>& chunks = p.view.chunks;
    _ds = ParsedDataset();
    size_t total = 0;
    for (const app::TrackLiveChunk& c : chunks) total += c.cloud.size() / 3;
    _ds.points.xyz.reserve(total * 3);
    _ds.points.rgb.reserve(total * 3);
    for (size_t k = 0; k < chunks.size(); k++) {
        const std::vector<float>& cl = chunks[k].cloud;
        const std::vector<uint8_t>& rgb = chunks[k].rgb;
        for (size_t i = 0; i + 2 < cl.size(); i += 3) {
            const V3 q = world(p, l, k, &cl[i]);
            _ds.points.xyz.insert(_ds.points.xyz.end(), {(double)q.x, (double)q.y, (double)q.z});
            for (int j = 0; j < 3; j++) _ds.points.rgb.push_back(i + 2 < rgb.size() ? rgb[i + j] : (uint8_t)160);
        }
    }
    _ds.train_frame_scale = 1.0f;
    _ds.train_to_normalized = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    _ds.gauge_oriented = true;
    _ds.gauge_metric = l.last < chunks.size() && chunks[l.last].metric;
    _post = PostSplitCameras();
    char key[48];
    std::snprintf(key, sizeof key, "track:%p", (const void*)p.pass.get());
    _view.attach_preview_data(_ds, _post, key, 4.0f, false);
    _view.show_counts(false);
    _view.set_interactor(this);
}

// The view on the slider's place when it stands somewhere, else on the
// camera now: the last twenty seconds of path while it grows, since a walk
// seen whole from its first minute is a dot by its tenth.
void TrackViews::follow(const Shown& p, const Layout& l, int64_t frame) {
    const std::vector<app::TrackLiveChunk>& chunks = p.view.chunks;
    if (l.last >= chunks.size()) return;
    size_t k = l.last, end = chunks[k].path.size() / 3;
    bool whole = chunks[k].closed || p.view.status.done;
    for (size_t c = 0; frame >= 0 && c < chunks.size(); c++) {
        const std::vector<int64_t>& f = chunks[c].frame;
        if (f.empty() || frame < f.front() || frame > f.back()) continue;
        const int64_t i = at_or_before(f, frame);
        if (i < 0 || (size_t)i * 3 + 2 >= chunks[c].path.size()) continue;
        k = c;
        end = (size_t)i + 1;
        whole = false;
    }
    const app::TrackLiveChunk& c = chunks[k];
    // The whole of a finished track, every chunk of it.
    V3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
    auto take = [&](size_t chunk, size_t from, size_t to) {
        const std::vector<float>& path = chunks[chunk].path;
        for (size_t i = from; i < to; i += std::max<size_t>(1, (to - from) / 400)) {
            const V3 q = world(p, l, chunk, &path[3 * i]);
            lo = {std::min(lo.x, q.x), std::min(lo.y, q.y), std::min(lo.z, q.z)};
            hi = {std::max(hi.x, q.x), std::max(hi.y, q.y), std::max(hi.z, q.z)};
        }
    };
    if (whole && p.view.status.done)
        for (size_t j = 0; j < chunks.size(); j++) take(j, 0, chunks[j].path.size() / 3);
    else
        take(k, whole ? 0 : end > 600 ? end - 600 : 0, end);
    if (lo.x > hi.x) return;
    const float mid[3] = {0.5f * (lo.x + hi.x), 0.5f * (lo.y + hi.y), 0.5f * (lo.z + hi.z)};
    const float r = std::max(0.6f * std::max({hi.x - lo.x, hi.y - lo.y, hi.z - lo.z}), 0.2f * l.reach[k]) + 1e-3f;
    (void)c;
    float m[12], shared[3];
    _view.model_to_shared(m);
    for (int a = 0; a < 3; a++) shared[a] = m[a * 4] * mid[0] + m[a * 4 + 1] * mid[1] + m[a * 4 + 2] * mid[2] + m[a * 4 + 3];
    const float scale = std::sqrt(m[0] * m[0] + m[4] * m[4] + m[8] * m[8]);
    _view.frame_view(shared, r * scale);
}

void TrackViews::draw(float height) {
    sync();
    if (_shown.empty()) return;
    const int shown = pick();
    if (_shown.size() > 1) {
        if (ui::RadioButton(dmsg::track_auto, _picked == nullptr)) _picked = nullptr;
        ui::help_on_hover(dmsg::track_auto_help);
        for (int i = 0; i < (int)_shown.size(); i++) {
            ImGui::SameLine();
            const std::string id = _shown[(size_t)i].pass->name + "##trackpass" + std::to_string(i);
            if (ui::RadioButtonRaw(id.c_str(), _picked == _shown[(size_t)i].pass.get())) {
                _picked = _shown[(size_t)i].pass.get();
                _follow = true;
                _live = true;
            }
        }
    }
    Shown& p = _shown[(size_t)shown];
    const app::TrackLiveStatus& s = p.view.status;
    if (_tex_pass != p.pass.get()) {
        _tex_pass = p.pass.get();
        _tex_frame = -1;
        _live = true;
        _follow = true;
    }
    const double rate = s.seconds > 0.2 ? (double)(s.frame + 1) / s.seconds : 0.0;
    if (s.done) {
        size_t chunks = 0;
        for (const app::TrackLiveChunk& c : p.view.chunks) chunks += c.path.empty() ? 0 : 1;
        if (s.lidar)
            ui::Text(s.lidar == 1 ? dmsg::track_lidar_done : dmsg::track_rig_done,
                     {p.pass->name, (long long)s.posed, (long long)std::max(s.frames, s.frame + 1)});
        else
            ui::Text(dmsg::track_live_done,
                     {p.pass->name, (long long)s.posed, (long long)(s.frame + 1), (long long)chunks});
    } else if (s.laid >= 0) {
        ui::Text(dmsg::track_cloud_line, {p.pass->name, (long long)s.laid, (long long)s.sweeps});
    } else if (s.lidar) {
        ui::Text(s.lidar == 1 ? dmsg::track_lidar_line : dmsg::track_rig_line,
                 {p.pass->name, (long long)(s.frame + 1), (long long)s.frames, (long long)std::lround(rate)});
    } else {
        ui::Text(dmsg::track_live_line,
                 {p.pass->name, (long long)(s.frame + 1), (long long)s.frames, (long long)std::lround(rate),
                  (long long)s.keyframes, (long long)(s.open + 1)});
    }
    // Which unit the picture is in, and why.
    const Layout l = lay_out(p);
    const app::TrackLiveChunk* open = l.last < p.view.chunks.size() ? &p.view.chunks[l.last] : nullptr;
    if (s.lidar)
        ui::TextDisabledWrapped(s.imu ? dmsg::track_lidar_metric : dmsg::track_lidar_no_imu);
    else if (!s.done && s.searching)
        ui::TextDisabledWrapped(dmsg::track_live_searching);
    else if (!s.done && !s.following && s.frame > 0)
        ui::TextColoredWrapped(kWarn, dmsg::track_live_lost);
    else if (!s.imu)
        ui::TextDisabledWrapped(dmsg::track_live_no_imu);
    else if (open && open->metric)
        ui::TextDisabledWrapped(dmsg::track_live_metric);
    else
        ui::TextDisabledWrapped(dmsg::track_live_raw);

    // The slider walks the frames the pictures were taken at.
    const std::vector<int64_t>& frames = p.view.pictures;
    if (_live && !frames.empty()) _frame = frames.back();
    const float row = ImGui::GetFrameHeightWithSpacing();
    const float h = std::max(px(kLeastH), height - (ImGui::GetCursorPosY() - ImGui::GetCursorStartPos().y) - row);
    const ImVec2 size(ImGui::GetContentRegionAvail().x, h);
    const ImVec2 at = ImGui::GetCursorScreenPos();
    if (!open && frames.empty()) {
        ui::TextDisabledWrapped(dmsg::track_live_wait);
        return;
    }
    // The map again when the pass has added to it, a few times a second.
    const double now = ImGui::GetTime();
    const bool stale = _built_pass != p.pass.get() || _built_serial != p.view.serial;
    if (stale && (_built_pass != p.pass.get() || s.done || now - _built_at >= kRebuildEvery)) {
        rebuild(p, l);
        _built_pass = p.pass.get();
        _built_serial = p.view.serial;
        _built_at = now;
        if (_follow) follow(p, l, _live ? -1 : _frame);
    }
    // A track is in metres or in its own unit, a tabletop or a flight, and
    // the view is on its last seconds or on all of it: it moves by how far
    // off it looks from, which is what a model's normalised frame comes to.
    if (l.extent > 0.0f)
        _view.set_nav_unit(std::max(kNavShare * _view.view_distance(), 1e-4f * l.extent * _view.shared_scale()));
    _over = &p;
    _over_frame = _live ? -1 : _frame;
    _over_picture = _show_picture && !frames.empty();
    ImGui::BeginChild("##trackscene", size);
    _view.draw(/*training=*/false);
    // Steering the view is taking it over; "Latest" hands it back.
    const ImGuiIO& io = ImGui::GetIO();
    if (ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) &&
        (io.MouseWheel != 0.0f || ImGui::IsMouseDragging(ImGuiMouseButton_Left, 2.0f) ||
         ImGui::IsMouseDragging(ImGuiMouseButton_Right, 2.0f) || ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 2.0f)))
        _follow = false;
    ImGui::EndChild();
    _over = nullptr;
    ImGui::SetCursorScreenPos(ImVec2(at.x, at.y + size.y + ImGui::GetStyle().ItemSpacing.y));
    if (frames.empty()) {
        ImGui::Dummy(ImVec2(0.0f, 0.0f));   // a moved cursor needs an item after it
        return;
    }
    draw_layers();
    ImGui::SameLine();
    if (ui::Checkbox(dmsg::track_latest, &_live) && _live) {
        _follow = true;
        follow(p, l, -1);
    }
    ui::help_on_hover(dmsg::track_latest_help);
    ImGui::SameLine();
    int idx = (int)std::max<int64_t>(0, at_or_before(frames, _frame));
    const double fps = s.fps > 0 ? s.fps : 30.0;
    const std::string label = spirula::i18n::format(
        dmsg::track_frame_at,
        {spirula::i18n::format_duration_coarse(frames[(size_t)idx] / fps), (long long)frames[(size_t)idx]});
    // The label is the value: a printf pattern with no conversion in it.
    std::string pattern;
    for (char c : label) {
        pattern += c;
        if (c == '%') pattern += '%';
    }
    ImGui::SetNextItemWidth(-1.0f);
    if (ui::SliderIntRaw("##trackframe", &idx, 0, (int)frames.size() - 1, pattern.c_str())) {
        _live = false;
        _follow = true;
        _frame = frames[(size_t)idx];
        follow(p, l, _frame);
    }
    ui::help_on_hover(dmsg::track_frame_help);
}

// What is drawn over the map: the panel's own Options has the rest.
void TrackViews::draw_layers() {
    if (ui::Button(dmsg::track_layers)) ImGui::OpenPopup("##tracklayers");
    ui::help_on_hover(dmsg::track_options_help);
    ImGui::SetNextWindowSize(ImVec2(px(kLayersW), 0.0f));
    if (!ImGui::BeginPopup("##tracklayers")) return;
    ui::Checkbox(dmsg::track_show_path, &_show_path);
    ui::Checkbox(dmsg::track_show_active, &_show_active);
    ui::help_on_hover(dmsg::track_show_active_help);
    ui::Checkbox(dmsg::track_show_kept, &_show_kept);
    ui::help_on_hover(dmsg::track_show_kept_help);
    ui::Checkbox(dmsg::track_show_camera, &_show_camera);
    ui::Checkbox(dmsg::track_show_picture, &_show_picture);
    ImGui::SetNextItemWidth(-1.0f);
    ui::SliderFloatRaw("##trackpicture", &_picture_share, 0.15f, 0.6f,
                       spirula::i18n::format(dmsg::track_picture_size, {"%.2f"}).c_str());
    ImGui::EndPopup();
}

// Off this thread, and one at a time: a slider dragged along the track reads
// where it rests, not every frame it passed.
void TrackViews::read_files(const app::TrackLivePicture& pic) {
    if (_file_read.valid()) {
        if (_file_read.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        const Picture got = _file_read.get();
        if (_file_pass == _tex_pass) {
            _tex.upload(got);
            _tex_frame = _file_frame;
        }
        if (pic.frame == _tex_frame) return;
    }
    _file_frame = pic.frame;
    _file_pass = _tex_pass;
    _file_read = std::async(std::launch::async, [files = pic.files] {
        std::vector<PicturePanel> panels;
        for (const std::string& f : files) panels.push_back({f});
        Picture out;
        try {
            load_picture_row(panels, kFilePicture, out);
        } catch (...) {
            out = Picture();
        }
        return out;
    });
}

// In the bottom corner: the panel keeps its controls and its gizmo on top.
void TrackViews::draw_picture(const Shown& p, ImDrawList* dl, const ImVec2& at, const ImVec2& size) {
    app::TrackLivePicture pic;
    const int64_t want = _live ? INT64_MAX : _frame;
    if (!p.pass->live.picture(want, pic) || pic.frame == _tex_frame) {
        // The one on screen is the one wanted.
    } else if (!pic.files.empty()) {
        read_files(pic);
    } else {
        int w = 0, h = 0, n = 0;
        unsigned char* rgb = stbi_load_from_memory(pic.jpeg.data(), (int)pic.jpeg.size(), &w, &h, &n, 3);
        if (rgb) {
            _tex.upload(rgb, w, h);
            stbi_image_free(rgb);
            _tex_frame = pic.frame;
        }
    }
    if (!_tex.ready()) return;
    const float w = size.x * _picture_share;
    const float hh = std::min(w * (float)_tex.h / (float)_tex.w, 0.6f * size.y);
    const ImVec2 max(at.x + size.x - px(kMargin), at.y + size.y - px(kMargin));
    const ImVec2 min(max.x - hh * (float)_tex.w / (float)_tex.h, max.y - hh);
    dl->AddImage(_tex.id(), min, max);
    dl->AddRect(min, max, kInks[light_theme() ? 1 : 0].at, 0.0f, 0, px(1.0f));
}

void TrackViews::draw_viewport_overlay(const ViewportOverlay& v) {
    if (!_over || v.w < 8.0f || v.h < 8.0f) return;
    const Shown& p = *_over;
    const std::vector<app::TrackLiveChunk>& chunks = p.view.chunks;
    const Layout l = lay_out(p);
    if (_over_picture) draw_picture(p, v.dl, ImVec2(v.x, v.y), ImVec2(v.w, v.h));
    if (l.last >= chunks.size()) return;
    ViewProjection cam;
    cam.W = (int)v.w;
    cam.H = (int)v.h;
    _view.view_camera(cam.W, cam.H, cam.w2c, cam.fx, cam.fy, cam.camera_model, cam.eye);
    cam.cx = 0.5f * v.w;
    cam.cy = 0.5f * v.h;
    auto project = [&](const V3& q, ImVec2& out) {
        const float m[3] = {q.x, q.y, q.z};
        float x, y, depth;
        if (!cam.project(m, x, y, depth) || !(depth > 0.0f)) return false;
        out = ImVec2(v.x + x, v.y + y);
        return std::isfinite(out.x) && std::isfinite(out.y);
    };
    ImDrawList* dl = v.dl;
    const Inks& ink = kInks[v.light ? 1 : 0];
    const app::TrackLiveStatus& s = p.view.status;
    // Where the slider stands: a chunk and a place on its path.
    size_t at_chunk = chunks.size(), at_i = 0;
    for (size_t k = 0; _over_frame >= 0 && k < chunks.size(); k++) {
        const std::vector<int64_t>& f = chunks[k].frame;
        if (f.empty() || _over_frame < f.front() || _over_frame > f.back()) continue;
        const int64_t i = at_or_before(f, _over_frame);
        if (i >= 0 && (size_t)i * 3 + 2 < chunks[k].path.size()) {
            at_chunk = k;
            at_i = (size_t)i;
        }
    }
    ImVec2 sp;
    const float dot = px(kDot);
    if (_show_active)
        for (size_t i = 0; i + 2 < p.view.live.size(); i += 3)
            if (project(world(p, l, l.last, &p.view.live[i]), sp))
                dl->AddRectFilled(sp, ImVec2(sp.x + dot, sp.y + dot), kActive);
    // The path: a segment a posed frame, thinned on a long chunk. A segment
    // across half the view is one that wrapped round a wide lens.
    for (size_t k = 0; _show_path && k < chunks.size(); k++) {
        const std::vector<float>& path = chunks[k].path;
        const size_t n = path.size() / 3;
        if (n < 2) continue;
        const size_t every = std::max<size_t>(1, n / 20000);
        const ImU32 col = ink.chunk[k % std::size(ink.chunk)];
        ImVec2 prev;
        bool have = false;
        for (size_t i = 0; i < n; i += every) {
            ImVec2 cur;
            const bool ok = project(world(p, l, k, &path[3 * std::min(i, n - 1)]), cur);
            if (ok && have && std::fabs(cur.x - prev.x) < 0.5f * v.w && std::fabs(cur.y - prev.y) < 0.5f * v.h)
                dl->AddLine(prev, cur, col, px(kStroke));
            prev = cur;
            have = ok;
        }
    }
    // The frames the run keeps: a guess while the pass runs, then the plan.
    if (_show_kept) {
        const ImU32 col = p.view.plan_final ? ink.kept : ink.kept_guess;
        for (size_t k = 0; k < chunks.size(); k++) {
            const std::vector<int64_t>& fr = chunks[k].frame;
            if (fr.empty()) continue;
            auto lo = std::lower_bound(p.view.plan.begin(), p.view.plan.end(), fr.front());
            for (auto it = lo; it != p.view.plan.end() && *it <= fr.back(); ++it) {
                const int64_t i = at_or_before(fr, *it);
                if (i < 0 || fr[(size_t)i] != *it || (size_t)i * 3 + 2 >= chunks[k].path.size()) continue;
                if (!project(world(p, l, k, &chunks[k].path[3 * (size_t)i]), sp)) continue;
                const float m = px(kMark), rim = px(1.0f);
                dl->AddRect(ImVec2(sp.x - m - rim, sp.y - m - rim), ImVec2(sp.x + m + rim, sp.y + m + rim), ink.under);
                dl->AddRect(ImVec2(sp.x - m, sp.y - m), ImVec2(sp.x + m, sp.y + m), col);
            }
        }
    }
    // Where the slider stands, or the camera now and which way it looks.
    if (at_chunk < chunks.size()) {
        if (project(world(p, l, at_chunk, &chunks[at_chunk].path[3 * at_i]), sp)) {
            dl->AddCircle(sp, px(kRigDot) + px(kMark), ink.at, 0, px(kStroke));
            dl->AddCircleFilled(sp, px(kRigDot), ink.at);
        }
    } else if (_show_camera && !s.done && s.following && s.open == (int)l.last) {
        const app::TrackLiveChunk& c = chunks[l.last];
        const float len = 0.08f * l.reach[l.last] + 1e-4f;
        const float o[3] = {s.rig[9], s.rig[10], s.rig[11]};
        ImVec2 centre;
        const V3 base = world(p, l, l.last, o);
        if (project(base, centre)) {
            dl->AddCircleFilled(centre, px(kRigDot), ink.rig);
            // Columns of world <- rig: the rig's x, y and z axes.
            for (int a = 0; a < 3; a++) {
                const float d[3] = {s.rig[a], s.rig[3 + a], s.rig[6 + a]};
                const V3 dir = c.upright ? V3{d[0], d[1], d[2]} : V3{d[0], d[2], -d[1]};
                ImVec2 tip;
                if (project({base.x + dir.x * len, base.y + dir.y * len, base.z + dir.z * len}, tip))
                    dl->AddLine(centre, tip, ink.axis[a], px(kStroke));
            }
        }
    }
    // A bar of whole metres where the picture is in metres: as long as they
    // are at the end of the path, across the view.
    const std::vector<float>& path = chunks[l.last].path;
    ImVec2 a0, a1;
    if (chunks[l.last].metric && path.size() >= 3) {
        const V3 q = world(p, l, l.last, &path[path.size() - 3]);
        if (project(q, a0) && project({q.x + cam.w2c[0], q.y + cam.w2c[1], q.z + cam.w2c[2]}, a1)) {
            const float px_per_m = std::hypot(a1.x - a0.x, a1.y - a0.y);
            float metres = 0.5f;
            for (float m : {0.5f, 1.0f, 2.0f, 5.0f, 10.0f, 20.0f, 50.0f, 100.0f, 200.0f, 500.0f, 1000.0f})
                if (m * px_per_m <= 0.3f * v.w) metres = m;
            const ImVec2 a(v.x + px(kMargin), v.y + v.h - px(kMargin));
            dl->AddLine(a, ImVec2(a.x + metres * px_per_m, a.y), ink.rig, px(kStroke));
            char num[32];
            std::snprintf(num, sizeof num, "%g", metres);
            const std::string label = spirula::i18n::format(dmsg::track_live_bar, {num});
            dl->AddText(ImVec2(a.x, a.y - ImGui::GetTextLineHeight() - px(kStroke)), ink.rig, label.c_str());
        }
    }
}

}  // namespace gui
