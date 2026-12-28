// AlignView.cpp -- see AlignView.h.

#include "app/gui/AlignView.h"

#include "app/gui/Layout.h"
#include "app/gui/SceneFrame.h"
#include "app/gui/Ui.h"
#include "app/gui/edit/SelectShape.h"
#include "i18n/catalog/Dataset.h"
#include "i18n/catalog/Lidar.h"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <string>

namespace gui {

namespace dmsg = spirula::i18n::msg::dataset;
namespace lmsg = spirula::i18n::msg::lidar;
using app::AlignBody;
using app::AlignStage;
using app::AlignStep;

namespace {

// Playing: steps a second, and the longest the whole of it may take.
constexpr double kStepsPerSecond = 8.0, kMostSeconds = 12.0;
// The share of points this near is told beside the median, metres.
constexpr double kNear = 0.02, kFar = 0.10;
// As TrackView: of the distance looked from, what one unit of a normalised scene is.
constexpr float kNavShare = 0.45f;
constexpr size_t kMostCameras = 3000, kCrowd = 300;
constexpr float kBold = 1.8f;   // the points being placed, against the scan's
// Before px(): the least the view is tall, the margin of what sits over it, a
// camera's mark, the curve, and the legend with its bars.
constexpr float kLeastH = 80.0f, kMargin = 8.0f, kMark = 1.5f, kMarkCrowd = 0.75f, kCurveH = 34.0f;
constexpr float kLegendW = 230.0f, kBarsH = 34.0f, kRampH = 6.0f;
constexpr float kLayersW = 230.0f;
constexpr int kLegendBins = 48;

struct Rgb {
    float r, g, b;
};
// Near to far in even ratios, 1 mm to 10 m, on black and on the light theme's white.
constexpr Rgb kRamp[2][5] = {
    {{70, 150, 255}, {50, 215, 165}, {250, 208, 70}, {255, 120, 50}, {225, 45, 85}},
    {{25, 100, 220}, {10, 150, 105}, {205, 150, 0}, {225, 85, 20}, {170, 15, 50}},
};
// A model with its distances switched off: one no scan has much of.
constexpr Rgb kPlain[2] = {{255, 120, 235}, {200, 20, 170}};
// Scans past the first are tinted, to tell one from another.
constexpr Rgb kScanTint[] = {{255, 255, 255}, {130, 180, 255}, {255, 190, 120}, {160, 235, 150}, {225, 160, 255}};

Rgb ramp(double t, bool light) {
    const double f = std::clamp(t, 0.0, 1.0) * 4.0;
    const int i = std::min(3, (int)f);
    const float u = (float)(f - i);
    const Rgb &a = kRamp[light][i], &b = kRamp[light][i + 1];
    return {a.r + (b.r - a.r) * u, a.g + (b.g - a.g) * u, a.b + (b.b - a.b) * u};
}

ImU32 ink(const Rgb& c, int alpha = 255) { return IM_COL32((int)c.r, (int)c.g, (int)c.b, alpha); }

// Symbols, not words: they read the same in every language.
std::string length_text(double m) {
    char b[32];
    if (m >= app::kAlignGapHi) std::snprintf(b, sizeof b, "> %g m", app::kAlignGapHi);
    else if (m >= 1.0) std::snprintf(b, sizeof b, "%.2f m", m);
    else if (m >= 0.01) std::snprintf(b, sizeof b, "%.1f cm", m * 100.0);
    else std::snprintf(b, sizeof b, "%.1f mm", m * 1000.0);
    return b;
}

std::string body_name(const AlignBody& b) {
    return b.scan ? b.name : spirula::i18n::format(lmsg::align_model, {(long long)b.index});
}

// A point of a body's own frame in the frame drawn in.
struct Mapped {
    double m[12];
    Mapped(const sfm::Sim3& T, const double from[3], const double to[3]) {
        const double t[3] = {T.t.x, T.t.y, T.t.z};
        for (int r = 0; r < 3; r++) {
            m[r * 4 + 3] = t[r] - to[r];
            for (int c = 0; c < 3; c++) {
                m[r * 4 + c] = T.scale * T.R[(size_t)(r * 3 + c)];
                m[r * 4 + 3] += m[r * 4 + c] * from[c];
            }
        }
    }
    void operator()(const float* p, double out[3]) const {
        for (int r = 0; r < 3; r++) out[r] = m[r * 4] * p[0] + m[r * 4 + 1] * p[1] + m[r * 4 + 2] * p[2] + m[r * 4 + 3];
    }
};

}  // namespace

void AlignView::clear() {
    _live.reset();
    _v = app::AlignLive::View();
    _extent.clear();
    _at = 0.0;
    _latest = _follow = true;
    _playing = false;
    _view.detach();
    _built_step = _framed = -1;
}

void AlignView::destroy_gl() {
    _view.detach();
    _view.destroy_gl();
    _built_step = -1;
}

void AlignView::sync() {
    const uint64_t was = _v.generation;
    if (!_live.read(_v)) return;
    if (_v.generation != was) {
        // One read back whole opens on its result; one going on plays from its start.
        _at = _v.done && !_v.steps.empty() ? (double)last() : 0.0;
        _latest = _follow = true;
        _extent.clear();
        _built_step = _framed = -1;
    }
    for (size_t i = _extent.size(); i < _v.bodies.size(); i++) {
        const AlignBody& b = *_v.bodies[i];
        float centre[3], radius;
        scene_extent(b.xyz, (int64_t)b.xyz.size() / 3, centre, radius);
        Extent e;
        for (int a = 0; a < 3; a++) e.centre[a] = centre[a];
        e.radius = radius;
        _extent.push_back(e);
        if (i == 0) std::copy(b.origin, b.origin + 3, _origin);
    }
}

bool AlignView::any() {
    sync();
    return !_v.steps.empty();
}

bool AlignView::placing() {
    return any() && (!_v.done || (_latest && _at < (double)last()));
}

size_t AlignView::shown() const { return std::min(last(), (size_t)std::max(0.0, _at)); }

void AlignView::play() {
    const double now = ImGui::GetTime();
    // Away for a while, it goes on from where it was.
    const double dt = _ticked < 0.0 ? 0.0 : std::min(now - _ticked, 0.1);
    _ticked = now;
    const double end = (double)last();
    if (_latest) _at = std::min(end, _at + dt * std::max(kStepsPerSecond, end / kMostSeconds));
    _playing = _latest && _at < end;
}

std::vector<AlignView::Place> AlignView::places(size_t step) const {
    std::vector<Place> out(_v.bodies.size());
    // Everything is placed in the first scan's frame, so it is there from the start.
    if (!out.empty() && _v.bodies[0]->scan) out[0].shown = true;
    for (size_t i = 0; i <= step; i++) {
        const AlignStep& s = *_v.steps[i];
        Place& p = out[(size_t)s.moved];
        p.shown = s.stage != AlignStage::Dropped || i == step;
        p.pose = s.pose;
        out[(size_t)s.measured].measured = (int)i;
    }
    return out;
}

// The points at one step as a dataset with no cameras, about the first scan's
// middle: a survey's coordinates do not fit the renderer's floats.
void AlignView::rebuild(size_t step) {
    _places = places(step);
    const bool light = light_theme();
    const AlignStep& now = *_v.steps[step];
    _ds = ParsedDataset();
    size_t total = 0;
    for (const auto& b : _v.bodies) total += b->xyz.size();
    _ds.points.xyz.reserve(total);
    _ds.points.rgb.reserve(total);
    uint8_t table[256][3];
    for (int c = 0; c < 256; c++) {
        const Rgb v = ramp(c / 255.0, light);
        table[c][0] = (uint8_t)v.r;
        table[c][1] = (uint8_t)v.g;
        table[c][2] = (uint8_t)v.b;
    }
    // What the step placed last, to be drawn larger than the rest.
    std::vector<size_t> order;
    for (const bool placed : {false, true})
        for (size_t k = 0; k < _v.bodies.size(); k++)
            if ((!_v.bodies[k]->scan || now.measured == (int)k) == placed) order.push_back(k);
    int64_t bold = -1;
    for (const size_t k : order) {
        const AlignBody& b = *_v.bodies[k];
        const Place& at = _places[k];
        if (!at.shown || !(b.scan ? _show_scan : _show_points)) continue;
        if (bold < 0 && (!b.scan || now.measured == (int)k)) bold = (int64_t)_ds.points.rgb.size() / 3;
        // A model keeps the distances last taken; a scan has them while it is placed.
        const std::vector<uint8_t>* gap = nullptr;
        if (_by_distance && at.measured >= 0 && (!b.scan || now.measured == (int)k))
            gap = &_v.steps[(size_t)at.measured]->gap;
        const Mapped map(at.pose, b.origin, _origin);
        const Rgb tint = kScanTint[(size_t)b.index % std::size(kScanTint)];
        for (size_t i = 0; i * 3 + 2 < b.xyz.size(); i++) {
            double q[3];
            map(&b.xyz[i * 3], q);
            _ds.points.xyz.insert(_ds.points.xyz.end(), q, q + 3);
            uint8_t c[3];
            if (gap && i < gap->size()) {
                std::copy(table[(*gap)[i]], table[(*gap)[i]] + 3, c);
            } else if (!b.scan) {
                const Rgb& p = kPlain[light];
                c[0] = (uint8_t)p.r, c[1] = (uint8_t)p.g, c[2] = (uint8_t)p.b;
            } else {
                const uint8_t* own = &b.rgb[i * 3];
                const float lum = (0.3f * own[0] + 0.59f * own[1] + 0.11f * own[2]) / 255.0f;
                const float v = light ? 0.55f + 0.30f * lum : 0.14f + 0.36f * lum;
                c[0] = (uint8_t)(v * tint.r), c[1] = (uint8_t)(v * tint.g), c[2] = (uint8_t)(v * tint.b);
            }
            _ds.points.rgb.insert(_ds.points.rgb.end(), c, c + 3);
        }
    }
    _ds.train_frame_scale = 1.0f;
    _ds.train_to_normalized = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    _ds.gauge_oriented = true;
    _ds.gauge_metric = true;
    _post = PostSplitCameras();
    const std::string key = "align:" + std::to_string(_v.generation);
    _view.attach_preview_data(_ds, _post, key, _extent.empty() ? 1.0f : (float)_extent[0].radius, false);
    _view.set_bold_points(bold, kBold);
    _view.show_counts(false);
    _view.set_interactor(this);
}

// The view on what is being placed, and on the whole scan while placements are
// tried: held still, one can be told from the next.
void AlignView::follow(size_t step) {
    const AlignStep& s = *_v.steps[step];
    const bool searching = s.stage == AlignStage::Search || s.stage == AlignStage::Settle;
    const int64_t what = (int64_t)s.moved * 2 + (searching ? 1 : 0);
    if (what == _framed) return;
    _framed = what;
    const size_t body = searching ? 0 : (size_t)s.moved;
    const Extent& e = _extent[body];
    const AlignBody& b = *_v.bodies[body];
    const Mapped map(_places[body].pose, b.origin, _origin);
    const float c[3] = {(float)e.centre[0], (float)e.centre[1], (float)e.centre[2]};
    double at[3];
    map(c, at);
    float m[12], shared[3];
    _view.model_to_shared(m);
    for (int a = 0; a < 3; a++)
        shared[a] = (float)(m[a * 4] * at[0] + m[a * 4 + 1] * at[1] + m[a * 4 + 2] * at[2] + m[a * 4 + 3]);
    _view.frame_view(shared, (float)(e.radius * _places[body].pose.scale) * _view.shared_scale());
}

void AlignView::draw_status(size_t step) {
    const AlignStep& s = *_v.steps[step];
    const std::string name = body_name(*_v.bodies[(size_t)s.moved]);
    switch (s.stage) {
        case AlignStage::Search:   ui::TextWrapped(lmsg::align_search, {name}); break;
        case AlignStage::Settle:
            ui::TextWrapped(lmsg::align_settle, {name, (long long)s.attempt, (long long)s.attempts, (long long)s.iteration});
            break;
        case AlignStage::Anchors:  ui::TextWrapped(lmsg::align_anchors, {name}); break;
        case AlignStage::Surface:  ui::TextWrapped(lmsg::align_surface, {name, (long long)s.iteration}); break;
        case AlignStage::Reverted: ui::TextWrapped(lmsg::align_reverted, {name}); break;
        case AlignStage::Kept:     ui::TextWrapped(lmsg::align_kept, {name}); break;
        case AlignStage::Dropped:  ui::TextColoredWrapped(kWarn, lmsg::align_dropped, {name}); break;
    }
    if (s.gap.empty()) return;
    size_t near_n = 0, far_n = 0;
    const uint8_t near_code = app::align_gap_code(kNear), far_code = app::align_gap_code(kFar);
    for (uint8_t g : s.gap) {
        near_n += g <= near_code;
        far_n += g <= far_code;
    }
    const auto share = [&](size_t n) { return (long long)std::lround(100.0 * (double)n / (double)s.gap.size()); };
    ui::TextDisabledWrapped(lmsg::align_distances, {length_text(s.median), share(near_n), share(far_n)});
    ui::help_on_hover(lmsg::align_distances_help);
}

void AlignView::draw(float height) {
    if (!any()) return;
    play();
    const size_t step = shown();
    draw_status(step);

    const ImGuiStyle& style = ImGui::GetStyle();
    const float rows = px(kCurveH) + ImGui::GetFrameHeight() + 2.0f * style.ItemSpacing.y;
    const float h = std::max(px(kLeastH), height - (ImGui::GetCursorPosY() - ImGui::GetCursorStartPos().y) - rows);
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const int look = (_show_scan ? 1 : 0) | (_show_points ? 2 : 0) | (_by_distance ? 4 : 0) | (light_theme() ? 8 : 0);
    if (_built_step != (int64_t)step || _built_look != look) {
        rebuild(step);
        _built_step = (int64_t)step;
        _built_look = look;
    }
    if (_follow) follow(step);
    if (!_extent.empty())
        _view.set_nav_unit(std::max(kNavShare * _view.view_distance(),
                                    1e-4f * (float)_extent[0].radius * _view.shared_scale()));
    _over = step;
    ImGui::BeginChild("##alignscene", ImVec2(ImGui::GetContentRegionAvail().x, h));
    _view.draw(/*training=*/false);
    // Steering the view is taking it over; "Latest" hands it back.
    if (ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) &&
        (ImGui::GetIO().MouseWheel != 0.0f || ImGui::IsMouseDragging(ImGuiMouseButton_Left, 2.0f) ||
         ImGui::IsMouseDragging(ImGuiMouseButton_Right, 2.0f) || ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 2.0f)))
        _follow = false;
    ImGui::EndChild();
    ImGui::SetCursorScreenPos(ImVec2(at.x, at.y + h + style.ItemSpacing.y));
    draw_timeline(step);
}

// What is shown and the replay on the left; the curve and the slider under it
// on the right, one step in the same place on both.
void AlignView::draw_timeline(size_t step) {
    ImGui::BeginGroup();
    if (ui::Button(dmsg::track_layers)) ImGui::OpenPopup("##alignlayers");
    ui::help_on_hover(lmsg::align_show_help);
    ImGui::SetNextWindowSize(ImVec2(px(kLayersW), 0.0f));
    if (ImGui::BeginPopup("##alignlayers")) {
        ui::Checkbox(lmsg::align_show_scan, &_show_scan);
        ui::Checkbox(lmsg::align_show_points, &_show_points);
        ui::Checkbox(lmsg::align_show_cameras, &_show_cameras);
        ui::Checkbox(lmsg::align_by_distance, &_by_distance);
        ui::help_on_hover(lmsg::align_by_distance_help);
        ImGui::EndPopup();
    }
    ImGui::SameLine();
    if (ui::Button(lmsg::align_replay)) {
        _at = 0.0;
        _latest = _follow = true;
        _framed = -1;
    }
    ui::help_on_hover(lmsg::align_replay_help);
    if (ui::Checkbox(dmsg::track_latest, &_latest) && _latest) {
        _at = (double)last();
        _follow = true;
        _framed = -1;
    }
    ui::help_on_hover(lmsg::align_latest_help);
    ImGui::EndGroup();
    ImGui::SameLine();

    ImGui::BeginGroup();
    const int n = (int)_v.steps.size();
    int pick = (int)step;
    std::vector<float> xs((size_t)n), ys((size_t)n);
    for (int i = 0; i < n; i++) {
        xs[(size_t)i] = (float)(i + 1);
        ys[(size_t)i] = std::max((float)app::kAlignGapLo, _v.steps[(size_t)i]->median);
    }
    ui::PlotOverlay here;
    here.xs = &xs[step];
    here.ys = &ys[step];
    here.count = 1;
    here.col = ImGui::GetColorU32(kAccentText);
    const ImVec2 lo = ImGui::GetCursorScreenPos();
    const float w = ImGui::GetContentRegionAvail().x;
    ui::PlotLinesRaw(xs.data(), ys.data(), n, ImVec2(w, px(kCurveH)), /*log_y=*/true, here);
    if (ImGui::IsItemHovered() && ImGui::IsMouseDown(ImGuiMouseButton_Left) && n > 1) {
        const float pad = ImGui::GetStyle().FramePadding.x;
        const float t = (ImGui::GetIO().MousePos.x - lo.x - pad) / std::max(1.0f, w - 2.0f * pad);
        pick = std::clamp((int)std::lround(t * (float)(n - 1)), 0, n - 1);
    }
    const std::string label =
        spirula::i18n::format(lmsg::align_step_at, {(long long)step + 1, (long long)n});
    // The label is the value: a printf pattern with no conversion in it.
    std::string pattern;
    for (char c : label) {
        pattern += c;
        if (c == '%') pattern += '%';
    }
    ImGui::SetNextItemWidth(-1.0f);
    ui::SliderIntRaw("##alignstep", &pick, 0, n - 1, pattern.c_str());
    ui::help_on_hover(lmsg::align_step_help);
    if (pick != (int)step) {
        _at = (double)pick;
        _latest = _playing = false;
    }
    ImGui::EndGroup();
}

// How many points are how far off, over the colours they are drawn in.
void AlignView::draw_legend(const ViewportOverlay& v, const AlignStep& s) const {
    const bool drawn = _v.bodies[(size_t)s.measured]->scan ? _show_scan : _show_points;
    if (s.gap.empty() || !_by_distance || !drawn) return;
    int bins[kLegendBins] = {};
    for (uint8_t g : s.gap) bins[(int)g * kLegendBins / 256]++;
    const int most = std::max(1, *std::max_element(bins, bins + kLegendBins));
    const float line = ImGui::GetTextLineHeight(), pad = px(kMargin);
    const float w = std::min(px(kLegendW), v.w - 4.0f * pad), h = 2.0f * line + px(kBarsH) + px(kRampH) + 2.0f * px(2.0f);
    if (w < px(kLegendW) * 0.5f || h + 4.0f * pad > v.h) return;
    const ImVec2 lo(v.x + 2.0f * pad, v.y + v.h - 2.0f * pad - h);
    const ImU32 back = v.light ? IM_COL32(255, 255, 255, 215) : IM_COL32(10, 12, 18, 200);
    const ImU32 text = v.light ? IM_COL32(24, 26, 32, 255) : IM_COL32(235, 238, 245, 255);
    v.dl->AddRectFilled(ImVec2(lo.x - pad, lo.y - pad), ImVec2(lo.x + w + pad, lo.y + h + pad), back, corner_px(4.0f));
    v.dl->AddText(lo, text, lmsg::align_legend.get());
    const float base = lo.y + line + px(2.0f) + px(kBarsH), bin = w / kLegendBins;
    for (int i = 0; i < kLegendBins; i++) {
        const ImU32 col = ink(ramp((i + 0.5) / kLegendBins, v.light));
        const float x = lo.x + bin * (float)i;
        const float up = px(kBarsH) * (float)bins[i] / (float)most;
        if (bins[i]) v.dl->AddRectFilled(ImVec2(x, base - std::max(up, 1.0f)), ImVec2(x + bin - 1.0f, base), col);
        v.dl->AddRectFilled(ImVec2(x, base + 1.0f), ImVec2(x + bin, base + 1.0f + px(kRampH)), col);
    }
    const char* ticks[] = {"1 mm", "1 cm", "10 cm", "1 m", "10 m"};
    for (int i = 0; i < 5; i++) {
        const float tw = ImGui::CalcTextSize(ticks[i]).x;
        const float x = std::clamp(lo.x + w * (float)i / 4.0f - 0.5f * tw, lo.x, lo.x + w - tw);
        v.dl->AddText(ImVec2(x, base + px(kRampH) + px(2.0f)), text, ticks[i]);
    }
}

void AlignView::draw_viewport_overlay(const ViewportOverlay& v) {
    if (_v.steps.empty() || _over >= _v.steps.size() || v.w < 8.0f || v.h < 8.0f) return;
    if (_show_cameras) {
        ViewProjection cam;
        cam.W = (int)v.w;
        cam.H = (int)v.h;
        _view.view_camera(cam.W, cam.H, cam.w2c, cam.fx, cam.fy, cam.camera_model, cam.eye);
        cam.cx = 0.5f * v.w;
        cam.cy = 0.5f * v.h;
        const ImU32 mark = v.light ? IM_COL32(24, 26, 32, 230) : IM_COL32(255, 255, 255, 230);
        const ImU32 under = v.light ? IM_COL32(255, 255, 255, 190) : IM_COL32(0, 0, 0, 170);
        for (size_t k = 0; k < _places.size() && k < _v.bodies.size(); k++) {
            const AlignBody& b = *_v.bodies[k];
            const size_t n = b.cameras.size() / 3;
            const float r = px(n > kCrowd ? kMarkCrowd : kMark), rim = r + px(1.0f);
            if (!_places[k].shown || n == 0) continue;
            const Mapped map(_places[k].pose, b.origin, _origin);
            for (size_t i = 0; i < n; i += n / kMostCameras + 1) {
                double q[3];
                map(&b.cameras[i * 3], q);
                const float p[3] = {(float)q[0], (float)q[1], (float)q[2]};
                float x, y, depth;
                if (!cam.project(p, x, y, depth) || !(depth > 0.0f) || !std::isfinite(x) || !std::isfinite(y)) continue;
                x += v.x;
                y += v.y;
                v.dl->AddRectFilled(ImVec2(x - rim, y - rim), ImVec2(x + rim, y + rim), under);
                v.dl->AddRectFilled(ImVec2(x - r, y - r), ImVec2(x + r, y + r), mark);
            }
        }
    }
    draw_legend(v, *_v.steps[_over]);
}

}  // namespace gui
