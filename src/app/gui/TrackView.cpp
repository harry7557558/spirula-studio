// TrackView.cpp -- see TrackView.h.

#include "app/gui/TrackView.h"

#include "app/gui/Layout.h"
#include "app/gui/Ui.h"
#include "i18n/TimeFormat.h"
#include "i18n/catalog/Dataset.h"
#include "i18n/catalog/Gui.h"

#include "external/stb_image.h"

#include <algorithm>
#include <array>
#include <climits>
#include <cmath>
#include <cstdio>
#include <iterator>

namespace gui {

namespace dmsg = spirula::i18n::msg::dataset;
namespace gmsg = spirula::i18n::msg::gui;

namespace {

// The view's colours on black, and on the light theme's white. One colour a
// chunk, so a break in the path is seen as one.
struct Inks {
    ImU32 bg, chunk[6], kept, kept_guess, at, rig, axis[3];
};
const Inks kInks[2] = {
    {IM_COL32(22, 24, 28, 255),
     {IM_COL32(96, 196, 255, 255), IM_COL32(255, 176, 84, 255), IM_COL32(140, 226, 130, 255),
      IM_COL32(240, 130, 190, 255), IM_COL32(190, 160, 255, 255), IM_COL32(240, 220, 110, 255)},
     IM_COL32(255, 255, 255, 230), IM_COL32(200, 200, 200, 140), IM_COL32(40, 255, 255, 255),
     IM_COL32(255, 255, 255, 255),
     {IM_COL32(255, 96, 96, 255), IM_COL32(96, 255, 96, 255), IM_COL32(110, 150, 255, 255)}},
    {IM_COL32(255, 255, 255, 255),
     {IM_COL32(20, 130, 210, 255), IM_COL32(220, 115, 20, 255), IM_COL32(45, 150, 50, 255),
      IM_COL32(200, 60, 140, 255), IM_COL32(120, 80, 220, 255), IM_COL32(175, 145, 0, 255)},
     IM_COL32(24, 26, 32, 230), IM_COL32(90, 96, 110, 140), IM_COL32(0, 150, 170, 255),
     IM_COL32(24, 26, 32, 255),
     {IM_COL32(210, 40, 40, 255), IM_COL32(30, 150, 30, 255), IM_COL32(40, 80, 220, 255)}},
};
// What is being solved for now: a colour no scene has much of.
const ImU32 kActive = IM_COL32(255, 40, 220, 255);
const size_t kDrawnPoints = 80000;
// Before px(): a line's width, the camera's dot, a kept frame's mark, the
// margin of what sits over the view, the least the view is tall.
constexpr float kStroke = 2.0f, kRigDot = 4.0f, kMark = 3.0f, kMargin = 8.0f, kLeastH = 80.0f;
constexpr float kOptionsW = 230.0f;

int64_t at_or_before(const std::vector<int64_t>& v, int64_t x) {
    auto it = std::upper_bound(v.begin(), v.end(), x);
    return it == v.begin() ? -1 : (int64_t)(it - v.begin()) - 1;
}

}  // namespace

void TrackViews::clear() {
    _set.clear();
    _shown.clear();
    _picked = nullptr;
    _follow = true;
    _zoomed = false;
    _live = true;
    _frame = -1;
    _tex_frame = -1;
    _tex_pass = nullptr;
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

bool TrackViews::running() {
    sync();
    for (const Shown& s : _shown)
        if (!s.view.status.done) return true;
    return false;
}

// The pass asked for, else the first running one that shows anything, else
// the first running one, else the last.
int TrackViews::pick() {
    for (int i = 0; i < (int)_shown.size(); i++)
        if (_shown[(size_t)i].pass.get() == _picked) return i;
    _picked = nullptr;
    int running = -1;
    for (int i = 0; i < (int)_shown.size(); i++) {
        const Shown& s = _shown[(size_t)i];
        if (s.view.status.done) continue;
        if (running < 0) running = i;
        bool content = !s.view.pictures.empty();
        for (const app::TrackLiveChunk& c : s.view.chunks) content = content || !c.path.empty();
        if (content) return i;
    }
    return running >= 0 ? running : (int)_shown.size() - 1;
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
                _zoomed = false;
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
    }
    const double rate = s.seconds > 0.2 ? (double)(s.frame + 1) / s.seconds : 0.0;
    if (s.done) {
        size_t chunks = 0;
        for (const app::TrackLiveChunk& c : p.view.chunks) chunks += c.path.empty() ? 0 : 1;
        ui::Text(dmsg::track_live_done,
                 {p.pass->name, (long long)s.posed, (long long)(s.frame + 1), (long long)chunks});
    } else {
        ui::Text(dmsg::track_live_line,
                 {p.pass->name, (long long)(s.frame + 1), (long long)s.frames, (long long)std::lround(rate),
                  (long long)s.keyframes, (long long)(s.open + 1)});
    }
    // Which unit the picture is in, and why.
    const app::TrackLiveChunk* open = nullptr;
    for (const app::TrackLiveChunk& c : p.view.chunks)
        if (!c.path.empty()) open = &c;
    if (!s.done && s.searching)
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
    paint(p, at, size, _live ? -1 : _frame);
    if (_show_picture && !frames.empty()) draw_picture(p, at, size);
    ImGui::SetCursorScreenPos(at);
    draw_options();
    ImGui::SetCursorScreenPos(ImVec2(at.x, at.y + size.y + ImGui::GetStyle().ItemSpacing.y));
    if (frames.empty()) {
        ImGui::Dummy(ImVec2(0.0f, 0.0f));   // a moved cursor needs an item after it
        return;
    }
    if (ui::Checkbox(dmsg::track_latest, &_live) && _live) _follow = true;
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
    }
    ui::help_on_hover(dmsg::track_frame_help);
}

void TrackViews::draw_options() {
    const ImGuiStyle& st = ImGui::GetStyle();
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImGui::SetCursorScreenPos(ImVec2(at.x + px(kMargin), at.y + px(kMargin)));
    const bool was_open = _options_open;
    if (was_open) ImGui::PushStyleColor(ImGuiCol_Button, st.Colors[ImGuiCol_ButtonActive]);
    if (ui::Button(gmsg::viewport_options)) _options_open = !_options_open;
    if (was_open) ImGui::PopStyleColor();
    if (!was_open) ui::help_on_hover(dmsg::track_options_help);
    if (!_options_open) return;
    ImGui::SetCursorScreenPos(ImVec2(at.x + px(kMargin), ImGui::GetCursorScreenPos().y));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, st.Colors[ImGuiCol_PopupBg]);
    ImGui::BeginChild("##trackoptions", ImVec2(px(kOptionsW), 0),
                      ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_Borders);
    ui::Checkbox(dmsg::track_show_path, &_show_path);
    ui::Checkbox(dmsg::track_show_points, &_show_points);
    ui::Checkbox(dmsg::track_show_active, &_show_active);
    ui::help_on_hover(dmsg::track_show_active_help);
    ui::Checkbox(dmsg::track_show_kept, &_show_kept);
    ui::help_on_hover(dmsg::track_show_kept_help);
    ui::Checkbox(dmsg::track_show_camera, &_show_camera);
    ui::Checkbox(dmsg::track_show_picture, &_show_picture);
    ImGui::SetNextItemWidth(-1.0f);
    ui::SliderFloatRaw("##trackpointpx", &_point_px, 1.0f, 5.0f,
                       spirula::i18n::format(dmsg::track_point_size, {"%.1f"}).c_str());
    ImGui::SetNextItemWidth(-1.0f);
    ui::SliderFloatRaw("##trackpicture", &_picture_share, 0.15f, 0.6f,
                       spirula::i18n::format(dmsg::track_picture_size, {"%.2f"}).c_str());
    ImGui::EndChild();
    ImGui::PopStyleColor();
}

void TrackViews::draw_picture(Shown& p, const ImVec2& at, const ImVec2& size) {
    app::TrackLivePicture pic;
    const int64_t want = _live ? INT64_MAX : _frame;
    if (p.pass->live.picture(want, pic) && pic.frame != _tex_frame) {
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
    const float hh = std::min(w * (float)_tex.h / (float)_tex.w, size.y - 2 * px(kMargin));
    const ImVec2 min(at.x + size.x - w - px(kMargin), at.y + px(kMargin));
    const ImVec2 max(min.x + w, min.y + hh);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddImage(_tex.id(), min, max);
    dl->AddRect(min, max, kInks[light_theme() ? 1 : 0].at, 0.0f, 0, px(1.0f));
}

void TrackViews::paint(const Shown& p, const ImVec2& at, const ImVec2& size, int64_t frame) {
    // The Options button and its panel sit over the view and take the click.
    ImGui::SetNextItemAllowOverlap();
    ui::InvisibleButtonRaw("##trackview", size,
                           ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
    ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
    const bool hovered = ImGui::IsItemHovered();
    const bool active = ImGui::IsItemActive();
    ui::help_on_hover(dmsg::track_live_help);
    const ImGuiIO& io = ImGui::GetIO();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 br(at.x + size.x, at.y + size.y);
    const Inks& ink = kInks[light_theme() ? 1 : 0];
    dl->PushClipRect(at, br, true);
    dl->AddRectFilled(at, br, ink.bg);

    // Each chunk is in a frame of its own: one that is upright has +Z up, one
    // that is not has the first camera's axes, y down. Laid out in a row.
    const std::vector<app::TrackLiveChunk>& chunks = p.view.chunks;
    auto shown = [](const app::TrackLiveChunk& c, const float* q) {
        return c.upright ? V3{q[0], q[1], q[2]} : V3{q[0], q[2], -q[1]};
    };
    std::vector<V3> origin(chunks.size());
    std::vector<float> reach(chunks.size(), 0.0f);
    float along = 0;
    for (size_t k = 0; k < chunks.size(); k++) {
        const app::TrackLiveChunk& c = chunks[k];
        if (c.path.size() < 3) continue;
        V3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
        for (size_t i = 0; i + 2 < c.path.size(); i += 3) {
            const V3 q = shown(c, &c.path[i]);
            lo = {std::min(lo.x, q.x), std::min(lo.y, q.y), std::min(lo.z, q.z)};
            hi = {std::max(hi.x, q.x), std::max(hi.y, q.y), std::max(hi.z, q.z)};
        }
        reach[k] = 0.5f * std::max({hi.x - lo.x, hi.y - lo.y, hi.z - lo.z, 1e-3f});
        origin[k] = {along + reach[k] - 0.5f * (lo.x + hi.x), -0.5f * (lo.y + hi.y), -lo.z};
        along += 2.6f * reach[k];
    }
    auto world = [&](size_t k, const float* q) {
        const V3 v = shown(chunks[k], q);
        return V3{v.x + origin[k].x, v.y + origin[k].y, v.z + origin[k].z};
    };
    const app::TrackLiveStatus& s = p.view.status;
    size_t last = chunks.size();
    for (size_t k = 0; k < chunks.size(); k++)
        if (chunks[k].path.size() >= 3) last = k;
    if (last == chunks.size()) {
        dl->PopClipRect();
        return;
    }
    // Where the slider stands: a chunk and a place on its path.
    size_t at_chunk = chunks.size(), at_i = 0;
    for (size_t k = 0; frame >= 0 && k < chunks.size(); k++) {
        const std::vector<int64_t>& f = chunks[k].frame;
        if (f.empty() || frame < f.front() || frame > f.back()) continue;
        const int64_t i = at_or_before(f, frame);
        if (i >= 0 && (size_t)i * 3 + 2 < chunks[k].path.size()) {
            at_chunk = k;
            at_i = (size_t)i;
        }
    }

    const float focal = 0.5f * size.y / std::tan(0.5f * 50.0f * 3.14159265f / 180.0f);
    if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        _follow = true;
        _zoomed = false;
    }
    if (active && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 2.0f)) {
        _yaw -= io.MouseDelta.x * 0.006f;
        _pitch = std::clamp(_pitch + io.MouseDelta.y * 0.006f, 0.02f, 1.55f);
    }
    const V3 f{std::cos(_yaw) * std::cos(_pitch), std::sin(_yaw) * std::cos(_pitch), -std::sin(_pitch)};
    const V3 rt{std::sin(_yaw), -std::cos(_yaw), 0.0f};
    const V3 up{rt.y * f.z - rt.z * f.y, rt.z * f.x - rt.x * f.z, rt.x * f.y - rt.y * f.x};
    if (active && ImGui::IsMouseDragging(ImGuiMouseButton_Right, 1.0f)) {
        const float mx = io.MouseDelta.x * _dist / focal, my = io.MouseDelta.y * _dist / focal;
        _target = {_target.x - rt.x * mx + up.x * my, _target.y - rt.y * mx + up.y * my,
                   _target.z - rt.z * mx + up.z * my};
        _follow = false;
    }
    if (hovered && io.MouseWheel != 0.0f) {
        _dist *= std::pow(0.88f, io.MouseWheel);
        _zoomed = true;
    }
    if (_follow) {
        // The slider's place when it stands somewhere, else the camera now.
        const size_t k = at_chunk < chunks.size() ? at_chunk : last;
        const app::TrackLiveChunk& c = chunks[k];
        const size_t n = c.path.size() / 3;
        const size_t end = at_chunk < chunks.size() ? at_i + 1 : n;
        const bool whole = at_chunk >= chunks.size() && (c.closed || s.done);
        // The last twenty seconds of path while it grows: a walk seen whole
        // from its first minute is a dot by its tenth.
        const size_t from = whole ? 0 : end > 600 ? end - 600 : 0;
        V3 mid{0, 0, 0};
        for (size_t i = from; i < end; i++) {
            const V3 q = world(k, &c.path[3 * i]);
            mid = {mid.x + q.x, mid.y + q.y, mid.z + q.z};
        }
        const float inv = 1.0f / (float)std::max<size_t>(1, end - from);
        mid = {mid.x * inv, mid.y * inv, mid.z * inv};
        float r = 0;
        for (size_t i = from; i < end; i += std::max<size_t>(1, (end - from) / 400)) {
            const V3 q = world(k, &c.path[3 * i]);
            r = std::max(r, std::sqrt((q.x - mid.x) * (q.x - mid.x) + (q.y - mid.y) * (q.y - mid.y) +
                                      (q.z - mid.z) * (q.z - mid.z)));
        }
        // Eased, so a pose a frame does not shake the picture.
        const float ease = whole ? 1.0f : 0.15f;
        _target = {_target.x + (mid.x - _target.x) * ease, _target.y + (mid.y - _target.y) * ease,
                   _target.z + (mid.z - _target.z) * ease};
        const float want = std::max(2.4f * r, 0.4f * reach[k]) * 1.3f + 1e-3f;
        if (!_zoomed) _dist += (want - _dist) * ease;
    }
    const V3 eye{_target.x - f.x * _dist, _target.y - f.y * _dist, _target.z - f.z * _dist};
    auto project = [&](const V3& q, ImVec2& out) {
        const V3 d{q.x - eye.x, q.y - eye.y, q.z - eye.z};
        const float z = d.x * f.x + d.y * f.y + d.z * f.z;
        if (z < 1e-4f * _dist) return false;
        out = ImVec2(at.x + 0.5f * size.x + focal * (d.x * rt.x + d.y * rt.y + d.z * rt.z) / z,
                     at.y + 0.5f * size.y - focal * (d.x * up.x + d.y * up.y + d.z * up.z) / z);
        return true;
    };

    // The map in the colours it was seen in, thinned to what a draw list carries.
    const float dot = px(_point_px);
    ImVec2 sp;
    if (_show_points) {
        size_t total = 0;
        for (const app::TrackLiveChunk& c : chunks) total += c.cloud.size() / 3;
        const size_t step = std::max<size_t>(1, total / kDrawnPoints);
        for (size_t k = 0; k < chunks.size(); k++) {
            const std::vector<float>& cl = chunks[k].cloud;
            const std::vector<uint8_t>& rgb = chunks[k].rgb;
            for (size_t i = 0; i + 2 < cl.size(); i += 3 * step) {
                if (!project(world(k, &cl[i]), sp)) continue;
                const ImU32 col = i + 2 < rgb.size() ? IM_COL32(rgb[i], rgb[i + 1], rgb[i + 2], 230)
                                                     : IM_COL32(150, 158, 172, 200);
                dl->AddRectFilled(sp, ImVec2(sp.x + dot, sp.y + dot), col);
            }
        }
    }
    if (_show_active)
        for (size_t i = 0; i + 2 < p.view.live.size(); i += 3)
            if (project(world(last, &p.view.live[i]), sp))
                dl->AddRectFilled(sp, ImVec2(sp.x + dot, sp.y + dot), kActive);
    // The path: a segment a posed frame, thinned on a long chunk.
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
            const bool ok = project(world(k, &path[3 * std::min(i, n - 1)]), cur);
            if (ok && have) dl->AddLine(prev, cur, col, px(kStroke));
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
                if (project(world(k, &chunks[k].path[3 * (size_t)i]), sp))
                    dl->AddRect(ImVec2(sp.x - px(kMark), sp.y - px(kMark)),
                                ImVec2(sp.x + px(kMark), sp.y + px(kMark)), col);
            }
        }
    }
    // Where the slider stands, or the camera now and which way it looks.
    if (at_chunk < chunks.size()) {
        if (project(world(at_chunk, &chunks[at_chunk].path[3 * at_i]), sp)) {
            dl->AddCircle(sp, px(kRigDot) + px(kMark), ink.at, 0, px(kStroke));
            dl->AddCircleFilled(sp, px(kRigDot), ink.at);
        }
    } else if (_show_camera && !s.done && s.following && s.open == (int)last) {
        const app::TrackLiveChunk& c = chunks[last];
        const float len = std::max(0.02f * _dist, 1e-4f);
        const float o[3] = {s.rig[9], s.rig[10], s.rig[11]};
        ImVec2 centre;
        if (project(world(last, o), centre)) {
            dl->AddCircleFilled(centre, px(kRigDot), ink.rig);
            // Columns of world <- rig: the rig's x, y and z axes.
            const V3 base = world(last, o);
            for (int a = 0; a < 3; a++) {
                const V3 dir = shown(c, std::array<float, 3>{s.rig[a], s.rig[3 + a], s.rig[6 + a]}.data());
                ImVec2 tip;
                if (project({base.x + dir.x * len, base.y + dir.y * len, base.z + dir.z * len}, tip))
                    dl->AddLine(centre, tip, ink.axis[a], px(kStroke));
            }
        }
    }
    // A bar of whole metres where the picture is in metres.
    if (chunks[last].metric) {
        const float per_px = _dist / focal;
        float metres = 1.0f;
        for (float m : {0.5f, 1.0f, 2.0f, 5.0f, 10.0f, 20.0f, 50.0f, 100.0f, 200.0f, 500.0f, 1000.0f})
            if (m / per_px <= 0.3f * size.x) metres = m;
        const float w = metres / per_px;
        const ImVec2 a(at.x + px(kMargin), br.y - px(kMargin));
        dl->AddLine(a, ImVec2(a.x + w, a.y), ink.rig, px(kStroke));
        char num[32];
        std::snprintf(num, sizeof num, "%g", metres);
        const std::string label = spirula::i18n::format(dmsg::track_live_bar, {num});
        dl->AddText(ImVec2(a.x, a.y - ImGui::GetTextLineHeight() - px(kStroke)), ink.rig, label.c_str());
    }
    dl->PopClipRect();
}

}  // namespace gui
