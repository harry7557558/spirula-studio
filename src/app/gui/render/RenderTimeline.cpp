// RenderTimeline.cpp -- the strip under the panes (transport, ruler, keys,
// shots) and the camera's own picture, for the session in RenderSession.h.

#include "app/gui/render/RenderSession.h"

#include "i18n/catalog/RenderSources.h"
#include "app/gui/CommandPalette.h"
#include "app/gui/Layout.h"
#include "app/gui/NavCamera.h"
#include "app/gui/Ui.h"
#include "app/gui/ViewportPanel.h"
#include "data/JsonWrite.h"
#include "i18n/catalog/Gui.h"
#include "i18n/catalog/KeyClipboard.h"
#include "i18n/catalog/Render.h"
#include "i18n/catalog/Timeline.h"

#include "imgui.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace msg = spirula::i18n::msg::render;
namespace gmsg = spirula::i18n::msg::gui;
using spirula::i18n::Msg;
using spirula::i18n::format;

namespace gui::render {

namespace {

// Unscaled: the navigation popup's fields, as wide as the viewport's own.
constexpr float kNavFieldW = 170.0f;
constexpr ImU32 kShotCols[4] = {IM_COL32(70, 110, 160, 255), IM_COL32(120, 90, 160, 255),
                                IM_COL32(80, 140, 100, 255), IM_COL32(160, 110, 70, 255)};

// A step on the ruler that leaves about `px_per` pixels between labels.
double nice_step(double seconds_per_px, double px_per) {
    const double raw = seconds_per_px * px_per;
    const double steps[] = {0.1, 0.2, 0.5, 1, 2, 5, 10, 15, 30, 60, 120, 300, 600, 900, 1800};
    for (double s : steps)
        if (s >= raw) return s;
    return 3600.0 * std::ceil(raw / 3600.0);
}

// out = A B, row-major 3x3.
void mat3_mul(const double A[9], const double B[9], double out[9]) {
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 3; c++)
            out[r*3+c] = A[r*3]*B[c] + A[r*3+1]*B[3+c] + A[r*3+2]*B[6+c];
}

}  // namespace

float RenderSession::timeline_height() const {
    return ImGui::GetFrameHeightWithSpacing() + px(66.0f) + ImGui::GetStyle().ItemSpacing.y;
}

void RenderSession::copy_keys(bool cut) {
    if (!_clipboard.copy(_project, _sel) || !cut) return;
    if (_project.motion.constant_speed) {
        const auto& visits = trajectory().key_times();
        for (size_t i = 0; i < visits.size() && i < _project.keys.size(); ++i)
            _project.keys[i].time = visits[i];
        _project.motion.constant_speed = false;
        note(msg::keys_speed_off.get());
    }
    delete_selected(false, true);
}

void RenderSession::paste_keys(KeyClipboard::Action mode) {
    const bool constant = _project.motion.constant_speed;
    const auto result = (_duplicating ? _duplicate : _clipboard).paste(_project, _paste_at, _sel, mode);
    _paste_conflict = result == KeyClipboard::Result::Conflict;
    if (_paste_conflict) return;
    _duplicating = false;
    if (result == KeyClipboard::Result::MissingSource) {
        _status = msg::keys_mismatch.get();
        _status_err = true;
    }
    if (result != KeyClipboard::Result::Applied) return;
    _playing = false;
    if (constant) note(msg::keys_speed_off.get());
    _time = _paste_at;
    _sel_anchor = (int)(std::find(_sel.begin(), _sel.end(), 1) - _sel.begin());
    project_changed();
}

void RenderSession::draw_timeline() {
    if (!_panel || !_have_project) return;
    const ImGuiStyle& st = ImGui::GetStyle();
    const double T = std::max(_project.duration(), 1e-3);
    const double first = _project.keys.empty() ? 0.0 : _project.keys.front().time;

    // ---- transport ----
    auto jump = [&](double t) { _time = std::clamp(t, 0.0, T); _playing = false; };
    if (ui::IconButtonRaw("##start", Icon::SkipBack, ui::Tone::Normal)) jump(first);
    ui::help_on_hover(msg::tl_start);
    ImGui::SameLine();
    std::vector<double> visits = trajectory().key_times();
    if (ui::IconButtonRaw("##prevkey", Icon::ChevronLeft, ui::Tone::Normal)) {
        double best = first;
        for (double t : visits) if (t < _time - 1e-6) best = t;
        jump(best);
    }
    ui::help_on_hover(msg::tl_prev_key);
    ImGui::SameLine();
    if (ui::IconTextButton(_playing ? msg::tl_pause : msg::tl_play, _playing ? Icon::Pause : Icon::Play,
                           _playing ? ui::Tone::Primary : ui::Tone::Normal, ImVec2(px(88.0f), 0)))
        set_playing(!_playing);
    ui::help_on_hover(msg::tl_play_help);
    ImGui::SameLine();
    if (ui::IconButtonRaw("##nextkey", Icon::ChevronRight, ui::Tone::Normal)) {
        double best = T;
        for (double t : visits)
            if (t > _time + 1e-6) { best = t; break; }
        jump(best);
    }
    ui::help_on_hover(msg::tl_next_key);
    ImGui::SameLine();
    if (ui::IconButtonRaw("##end", Icon::SkipForward, ui::Tone::Normal)) jump(T);
    ui::help_on_hover(msg::tl_end);
    ImGui::SameLine();
    const double fps = std::max(_project.edit_fps(), 1.0);
    auto frame_number = [&](double t) { return std::max(1, (int)std::lround((t - first) * fps) + 1); };
    char now[64];
    std::snprintf(now, sizeof now, "%6.2f / %.2f s   #%d", _time, _project.duration(), frame_number(_time));
    auto resize = [&](RenderProject::Resize mode) {
        if (!_project.resize_timeline(_requested_end, mode)) return false;
        if (mode == RenderProject::Resize::Retime) _time *= _requested_end / T;
        _time = std::min(_time, _project.duration());
        _playing = false;
        project_changed();
        visits = trajectory().key_times();
        return true;
    };
    // The label changes during playback. Keep its ID stable.
    if (ui::ButtonRaw((std::string(now) + "###time").c_str()) || ImGui::IsItemClicked(1)) {
        _requested_end = T;
        _resize_warning = false;
        _duration_text = json_number_exact(T);
        _precision_id = 0;
        ImGui::OpenPopup("##duration");
    }
    const ImVec2 anchor = ImGui::GetItemRectMin();
    ui::help_on_hover(msg::tl_length_help);
    if (anchor.y > px(330))
        ImGui::SetNextWindowPos(ImVec2(anchor.x, anchor.y - st.ItemSpacing.y), ImGuiCond_Appearing, ImVec2(0, 1));
    if (ImGui::BeginPopup("##duration")) {
        ui::Text(msg::tl_length);
        ImGui::SameLine();
        ui::TextDisabledRaw("(s)");
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        ImGui::SetNextItemWidth(px(180));
        const bool enter = ui::InputTextRaw("##seconds", &_duration_text,
            ImGuiInputTextFlags_AutoSelectAll | ImGuiInputTextFlags_EnterReturnsTrue);
        if (ImGui::IsItemEdited()) _resize_warning = false;
        const bool valid = parse_transition_value(_duration_text, fps, 0, 86400, _requested_end)
                        && _requested_end > 0;
        ImGui::BeginDisabled(!valid);
        if (ui::Button(msg::tl_apply_length) || (enter && valid)) {
            if (resize(RenderProject::Resize::Extend)) ImGui::CloseCurrentPopup();
            else _resize_warning = true;
        }
        ui::help_on_hover_disabled(msg::tl_apply_length_help);
        ImGui::SameLine();
        if (ui::Button(msg::tl_retime)) {
            if (resize(RenderProject::Resize::Retime)) ImGui::CloseCurrentPopup();
            else _resize_warning = _requested_end < T;
        }
        ui::help_on_hover_disabled(msg::tl_retime_help);
        ImGui::EndDisabled();
        if (valid && _resize_warning) {
            ImGui::BeginDisabled(!_project.keys.empty() && _requested_end < first);
            if (ui::Button(msg::tl_trim) && resize(RenderProject::Resize::Trim)) ImGui::CloseCurrentPopup();
            ui::help_on_hover_disabled(msg::tl_trim_help);
            ImGui::EndDisabled();
            ImGui::SameLine();
            if (ui::Button(msg::render_cancel)) ImGui::CloseCurrentPopup();
        }
        auto& tl = _project.timeline;
        ImGui::BeginDisabled(tl.length == 0 || _project.motion_end() <= 0);
        if (ui::Button(msg::tl_follow) && resize(RenderProject::Resize::Follow)) ImGui::CloseCurrentPopup();
        ui::help_on_hover_disabled(msg::tl_follow_help);
        ImGui::EndDisabled();
        double rate = fps;
        ImGui::SetNextItemWidth(px(100));
        if (ui::InputDouble(msg::tl_edit_fps, &rate, "%.6g") && rate >= 1 && rate <= 240) {
            tl.fps = rate;
            project_changed();
        }
        ui::help_on_hover(msg::tl_edit_fps_help);
        auto range = [&](const Msg& name, const Msg& help, bool review) {
            auto* values = review ? tl.review : tl.output;
            ImGui::PushID(name.id);
            ui::Text(name);
            ui::help_on_hover(help);
            double current[2] = {_project.range_start(review), _project.range_end(review)};
            for (int i = 0; i < 2; ++i) {
                if (i) ImGui::SameLine();
                ImGui::SetNextItemWidth(px(96));
                if (ui::InputDoubleRaw(i ? "##to" : "##from", &current[i], 0, 0, "%.9g") &&
                    current[0] >= 0 && current[1] <= T && current[1] > current[0]) {
                    values[0] = current[0];
                    values[1] = current[1];
                    project_changed();
                }
                ui::help_on_hover(help);
            }
            ImGui::SameLine();
            if (ui::Button(msg::tl_full)) {
                values[0] = values[1] = 0;
                project_changed();
            }
            ui::help_on_hover(msg::tl_full_help);
            ImGui::PopID();
        };
        range(msg::tl_review, msg::tl_review_help, true);
        range(msg::tl_export, msg::tl_export_help, false);
        ui::TextDisabled(msg::tl_copy);
        ImGui::EndPopup();
    }
    ImGui::SameLine();
    ui::Checkbox(msg::tl_loop, &_loop);

    // Preview: where the camera's picture goes, and how sharp it is drawn.
    const Msg* modes[3] = {&msg::pv_corner, &msg::pv_beside, &msg::pv_through};
    float modes_w = 0.0f;
    for (const Msg* m : modes)
        modes_w += ImGui::CalcTextSize(m->get()).x + 2.0f * st.FramePadding.x + st.ItemSpacing.x;
    const float scale_w = px(90.0f);
    ImGui::SameLine(std::max(ImGui::GetCursorPosX(),
                             ImGui::GetContentRegionMax().x - modes_w - scale_w));
    for (int i = 0; i < 3; i++) {
        if (i) ImGui::SameLine();
        const bool on = (int)_preview_mode == i;
        if (ui::KeyButton(*modes[i], 0.0f, nullptr, on) && (!on || (_solo >= 0 && !_solo_edit))) {
            if (!_solo_edit) solo_model(-1);
            _preview_mode = (PreviewMode)i;
            _preview_key.clear();
        }
        ui::help_on_hover(msg::pv_help);
    }
    ImGui::SameLine();
    int q = _preview_scale <= 0.26f ? 0 : _preview_scale <= 0.51f ? 1 : 2;
    const char* qs[] = {"25%", "50%", "100%"};
    ImGui::SetNextItemWidth(scale_w);
    if (ui::ComboRaw("##pvscale", &q, qs, 3)) {
        _preview_scale = q == 0 ? 0.25f : q == 1 ? 0.5f : 1.0f;
        _preview_key.clear();
    }
    ui::help_on_hover(msg::pv_scale_help);

    // ---- the track ----
    const float w = ImGui::GetContentRegionAvail().x;
    const float h = px(66.0f);
    const ImVec2 a = ImGui::GetCursorScreenPos(), b(a.x + w, a.y + h);
    const unsigned editor = ImGui::GetID("##transitionTime");
    if (_precision_id == editor) ImGui::SetNextItemAllowOverlap();
    ui::InvisibleButtonRaw("##track", ImVec2(w, h),
                           ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
    const bool hovered = ImGui::IsItemHovered();
    const bool active = ImGui::IsItemActive();
    _timeline_hovered = hovered;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float pad = px(10.0f);
    const double span = _drag_key >= 0 && _key_drag_span > 0 ? _key_drag_span : T * 1.04 + 1e-6;
    auto x_of = [&](double t) { return a.x + pad + (float)(t / span) * (w - 2.0f * pad); };
    auto t_of = [&](float x) {
        const double t = (double)(x - a.x - pad) / std::max(w - 2.0f * pad, 1.0f) * span;
        // A key drag can extend the path beyond its old end.
        return _drag_key >= 0 ? t : std::clamp(t, 0.0, T);
    };
    dl->AddRectFilled(a, b, ImGui::GetColorU32(kFrameBg), px(8.0f));
    dl->AddRect(a, b, ImGui::GetColorU32(kLine), px(8.0f));

    // Ruler.
    const float ruler_y = a.y + px(14.0f);
    const double seconds_per_px = span / std::max(w - 2 * pad, 1.0f);
    const double step = nice_step(seconds_per_px, px(70.0f));
    const double end = std::min(T, span);
    // Frame marks fit below the numbers only while there is room to pick a frame.
    if (seconds_per_px * fps * px(6.0f) <= 1.0) {
        for (int i = 0; i / fps <= end; ++i) {
            const float x = x_of(i / fps);
            dl->AddLine(ImVec2(x, ruler_y + px(1)), ImVec2(x, ruler_y + px(5)), ImGui::GetColorU32(kTextHint));
        }
    }
    for (double t = 0.0; t <= end; t += step) {
        const float x = x_of(t);
        dl->AddLine(ImVec2(x, a.y + px(4.0f)), ImVec2(x, ruler_y), ImGui::GetColorU32(kLineStrong));
        char b2[16];
        std::snprintf(b2, sizeof b2, step < 1.0 ? "%.1f" : "%.0f", t);
        if (x + px(6) + ImGui::CalcTextSize(b2).x <= b.x)
            dl->AddText(ImVec2(x + px(3.0f), a.y + px(1.0f)), ImGui::GetColorU32(kTextHint), b2);
    }

    // Shots: what is on screen when, column by column as shot_mix has it --
    // the one arriving rising from the bottom, the one going from the top,
    // the background between. Each start and end of a way in or out drags.
    const float lane0 = b.y - px(20.0f), lane1 = b.y - px(3.0f);
    const std::vector<Shot>& shots = _project.shots;
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    const bool in_lane = hovered && mouse.y >= lane0 - px(3.0f) && mouse.y <= lane1 + px(3.0f);
    const bool pick_transition = hovered && mouse.y >= lane0 && mouse.y <= lane1 &&
                                 ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
    int transition_shot = -1;
    bool transition_exit = false;
    auto exit_start = [&](int i) {
        const ShotExit& e = shots[(size_t)i].exit;
        const double dur = e.transition == Transition::Cut ? 0.0 : e.duration;
        return i + 1 < (int)shots.size() ? shots[(size_t)i + 1].start + e.offset
                                         : T - dur + e.offset;
    };
    auto shot_col = [&](int i, int alpha) {
        if (i < 0) return IM_COL32(40, 40, 44, alpha);
        const int src = shots[(size_t)i].source;
        const ImU32 c = src < 0 ? IM_COL32(50, 50, 55, 255) : kShotCols[(size_t)src % 4];
        return (c & 0x00ffffffu) | ((ImU32)alpha << 24);
    };
    if (!shots.empty()) {
        dl->AddRectFilled(ImVec2(x_of(0.0), lane0), ImVec2(x_of(T), lane1), ImGui::GetColorU32(kFieldBg),
                          px(3.0f));
        const float step_px = std::max(1.0f, px(2.0f));
        const float lh = lane1 - lane0;
        for (float x = x_of(0.0); x < x_of(T); x += step_px) {
            const float x1 = std::min(x + step_px, x_of(T));
            const double at = t_of((x + x1) * 0.5f);
            const ShotMix m = shot_mix(shots, at, T);
            auto shown = [&](int i, double u, bool arriving) {
                if (i < 0) return 0.0;
                const Transition k = arriving ? shots[(size_t)i].transition
                                              : shots[(size_t)i].exit.transition;
                if (k == Transition::Cut) return arriving || u < 1.0 ? 1.0 : 0.0;
                return arriving ? u : 1.0 - u;
            };
            const double vin = shown(m.in, m.u_in, true);
            const double vout = m.own ? shown(m.out, m.u_out, false) : (m.out >= 0 ? 1.0 - vin : 0.0);
            const float out_bottom = lane0 + (float)vout * lh;
            const float in_top = lane1 - (float)vin * lh;
            if (vout > 0.0)
                dl->AddRectFilled(ImVec2(x, lane0), ImVec2(x1, out_bottom), shot_col(m.out, 255));
            if (vin > 0.0)
                dl->AddRectFilled(ImVec2(x, in_top), ImVec2(x1, lane1), shot_col(m.in, 255));
            if (pick_transition && mouse.x >= x && mouse.x < x1) {
                // With no playback time, a ramp can be thinner than a pixel.
                // Let the whole lane open it, splitting top and bottom if both apply.
                if (_project.duration() == 0.0 && shots.size() == 1) {
                    const Shot& sh = shots.front();
                    const bool enter = sh.transition != Transition::Cut;
                    const bool exit = sh.exit.own && sh.exit.transition != Transition::Cut;
                    if (enter || exit) {
                        transition_shot = 0;
                        transition_exit = exit && (!enter || mouse.y < lane0 + lh * 0.5f);
                        continue;
                    }
                }
                // Incoming paint covers outgoing paint where the two overlap.
                if (vin > 0.0 && mouse.y >= in_top) {
                    if (m.u_in < 1.0) transition_shot = m.in;
                } else if (vout > 0.0 && mouse.y < out_bottom) {
                    if (!m.own) {
                        transition_shot = m.in;
                    } else if (shots[(size_t)m.out].exit.transition != Transition::Cut &&
                               m.u_out < 1.0 && at >= exit_start(m.out)) {
                        transition_shot = m.out;
                        transition_exit = true;
                    }
                }
            }
        }
    }
    // The handles: 0 a shot's start, 1 its arrival's end, 2 and 3 its own
    // way out's start and end. In that order of reach when they meet, the
    // start before the way out that begins with it.
    int shot_hot = -1, shot_part = 0;
    const float grab = px(5.0f);
    auto handle = [&](int i, int part, double t_at, ImU32 col) {
        const float x = x_of(std::clamp(t_at, 0.0, T));
        const bool hot = (_drag_shot == i && _drag_shot_part == part) ||
                         (_drag_shot < 0 && shot_hot < 0 && in_lane && std::fabs(mouse.x - x) < grab);
        if (hot) { shot_hot = i; shot_part = part; }
        dl->AddLine(ImVec2(x, lane0 - px(2.0f)), ImVec2(x, lane1 + px(1.0f)),
                    hot ? IM_COL32(255, 235, 90, 255) : col, px(hot ? 2.0f : 1.0f));
    };
    // The last exit's end changes its offset. Like the panel, disable it
    // when even a zero offset cannot fit the exit in the shot.
    auto exit_fits = [&](size_t i) {
        return i + 1 < shots.size() || exit_start((int)i) >= shots[i].start - 1e-6;
    };
    // An end past its room has no handle: a drag would shorten it unasked.
    for (size_t i = 0; i < shots.size(); i++) {
        const Shot& sh = shots[i];
        const double next = i + 1 < shots.size() ? shots[i + 1].start : T;
        const double in_end = sh.start + sh.duration, out_end = exit_start((int)i) + sh.exit.duration;
        if (sh.transition != Transition::Cut && sh.duration > 1e-6 && in_end <= next + 1e-6)
            handle((int)i, 1, in_end, IM_COL32(230, 230, 230, 150));
        if (sh.exit.own && sh.exit.transition != Transition::Cut && exit_fits(i) && out_end <= T + 1e-6)
            handle((int)i, 3, out_end, IM_COL32(230, 230, 230, 150));
    }
    for (size_t i = 1; i < shots.size(); i++) handle((int)i, 0, shots[i].start, IM_COL32(20, 20, 24, 255));
    for (size_t i = 0; i < shots.size(); i++)
        if (shots[i].exit.own && exit_fits(i))
            handle((int)i, 2, exit_start((int)i), IM_COL32(230, 230, 230, 110));
    std::string hovered_name;
    for (size_t i = 0; i < shots.size(); i++) {
        const std::string name = source_name(shots[i].source);
        if (name.empty()) continue;
        const float x0 = x_of(std::min(shots[i].start, T));
        const float x1 = x_of(i + 1 < shots.size() ? std::min(shots[i + 1].start, T) : T);
        const float room = x1 - x0 - px(8.0f);
        const std::string label = room > 0 ? elide_middle(name, room) : std::string();
        const bool fits = !label.empty() && label != "..." && ImGui::CalcTextSize(label.c_str()).x <= room;
        if (fits)
            dl->AddText(ImVec2(x0 + px(4.0f), lane0 + px(1.0f)), IM_COL32(235, 235, 235, 230),
                        label.c_str());
        if (in_lane && mouse.x >= x0 && mouse.x < x1 && (!fits || label != name))
            hovered_name = name;
    }
    if (shot_hot >= 0) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    // Fades, as the ramps an editor draws them as.
    if (_project.fade_in.colour != FadeColour::None) {
        const float x1 = x_of(first + _project.fade_in.seconds);
        dl->AddTriangleFilled(ImVec2(x_of(first), ruler_y + px(2.0f)), ImVec2(x_of(first), lane0),
                              ImVec2(x1, lane0), ImGui::GetColorU32(fade(kText, 0.16f)));
    }
    if (_project.fade_out.colour != FadeColour::None) {
        const float x0 = x_of(T - _project.fade_out.seconds);
        dl->AddTriangleFilled(ImVec2(x_of(T), ruler_y + px(2.0f)), ImVec2(x_of(T), lane0),
                              ImVec2(x0, lane0), ImGui::GetColorU32(fade(kText, 0.16f)));
    }

    // Keys.
    const float key_y = (ruler_y + lane0) * 0.5f;
    int hot = -1;
    for (int i = 0; i < (int)_project.keys.size(); i++) {
        const float x = x_of(visits[(size_t)i]);
        if (hovered && std::fabs(mouse.x - x) < px(7.0f) && std::fabs(mouse.y - key_y) < px(9.0f))
            hot = i;
    }
    for (int i = 0; i < (int)_project.keys.size(); i++) {
        const Keyframe& k = _project.keys[(size_t)i];
        const float x = x_of(visits[(size_t)i]), r = px(6.0f);
        const ImU32 col = ImGui::GetColorU32(selected(i) ? kAccentText : i == hot ? kText : kTextSecondary);
        const ImVec2 pts[4] = {ImVec2(x, key_y - r), ImVec2(x + r, key_y),
                               ImVec2(x, key_y + r), ImVec2(x - r, key_y)};
        if (selected(i)) {
            dl->AddConvexPolyFilled(pts, 4, ImGui::GetColorU32(kAccent));
            dl->AddPolyline(pts, 4, ImGui::GetColorU32(kText), px(1.5f), ImDrawFlags_Closed);
        } else {
            dl->AddConvexPolyFilled(pts, 4, col);
        }
        if (k.hold) dl->AddRect(ImVec2(x - r, key_y - r), ImVec2(x + r, key_y + r), col, 0, 0, px(1.0f));
        if (k.own_lens && i > 0) dl->AddCircle(ImVec2(x, key_y), r + px(3.0f), col, 12, px(1.0f));
    }
    // A loop comes back to its first key: drawn there, hollow.
    if (_project.looped()) {
        const float x = x_of(_project.motion_end()), r = px(6.0f);
        const ImVec2 pts[4] = {ImVec2(x, key_y - r), ImVec2(x + r, key_y),
                               ImVec2(x, key_y + r), ImVec2(x - r, key_y)};
        dl->AddPolyline(pts, 4, ImGui::GetColorU32(kTextSecondary), px(1.5f), ImDrawFlags_Closed);
    }

    // The playhead.
    const float xh = x_of(std::min(_time, T));
    const ImU32 head = ImGui::GetColorU32(kAccentHovered);
    dl->AddLine(ImVec2(xh, a.y + px(4.0f)), ImVec2(xh, b.y - px(2.0f)), head, px(2.0f));
    dl->AddCircleFilled(ImVec2(xh, a.y + px(5.0f)), px(4.5f), head);

    if (_duplicating && !_paste_conflict) {
        const double target = std::clamp((double)(mouse.x - a.x - pad) /
                                         std::max(w - 2.0f * pad, 1.0f) * span, 0.0, span);
        _paste_at = std::round(target * fps) / fps;
        for (const auto& key : _duplicate.keys)
            dl->AddCircle(ImVec2(x_of(_paste_at + key.time), key_y), px(6), head, 12, px(2));
        if (ImGui::IsKeyPressed(ImGuiKey_Escape) || ImGui::IsMouseClicked(1)) _duplicating = false;
        else if (ImGui::IsKeyPressed(ImGuiKey_Enter) || (hovered && ImGui::IsMouseClicked(0)))
            paste_keys(KeyClipboard::Action::Ask);
        else ui::SetTooltipWrapped(msg::keys_place_help);
        return;
    }
    if (_paste_conflict) {
        ImGui::OpenPopup("##collision");
        if (ImGui::BeginPopup("##collision")) {
            if (ui::Button(msg::overwrite_replace)) paste_keys(KeyClipboard::Action::Replace);
            ui::help_on_hover(msg::keys_replace_help);
            if (ui::Button(msg::keys_insert)) paste_keys(KeyClipboard::Action::Insert);
            ui::help_on_hover(msg::keys_insert_help);
            if (ui::Button(msg::keys_append)) {
                _paste_at = T + 1.0;
                paste_keys(KeyClipboard::Action::Ask);
            }
            ui::help_on_hover(msg::keys_append_help);
            if (ui::Button(msg::render_cancel) || ImGui::IsKeyPressed(ImGuiKey_Escape))
                _paste_conflict = _duplicating = false;
            if (!_paste_conflict) ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
        return;
    }
    // Input: a key is picked and dragged in time; anywhere else scrubs.
    const double frame = 1.0 / fps;
    const bool edge = hovered && std::abs(mouse.x - x_of(T)) <= px(6) && mouse.y <= ruler_y + px(5);
    dl->AddLine(ImVec2(x_of(T), a.y), ImVec2(x_of(T), ruler_y), head, px(3));
    if (edge || _edge_from > 0) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
    if (edge && ImGui::IsItemClicked(0)) {
        _edge_from = T;
    } else if (transition_shot >= 0) {
        _precision_exit = transition_exit;
        _precision_shot = transition_shot;
        const Shot& sh = shots[(size_t)transition_shot];
        begin_precision(editor, transition_exit ? sh.exit.duration : sh.duration);
        _drag_shot = -1;
        _scrubbing = false;
    } else if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && shot_hot >= 0) {
        _drag_shot = shot_hot;
        _drag_shot_part = shot_part;
        const Shot& sh = shots[(size_t)shot_hot];
        // Where the handle was: each drag below works from times.
        _drag_shot_from = shot_part == 0 ? sh.start
                        : shot_part == 1 ? sh.start + sh.duration
                        : shot_part == 2 ? exit_start(shot_hot)
                                         : exit_start(shot_hot) + sh.exit.duration;
    } else if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
        if (hot >= 0) {
            const ImGuiIO& io = ImGui::GetIO();
            // Keep the group until release so dragging any member moves all of it.
            _click_key = !io.KeyShift && !io.KeyCtrl && selected(hot) ? hot : -1;
            _key_drag_span = span;
            if (io.KeyShift || io.KeyCtrl || !selected(hot)) click_select(hot, io.KeyCtrl, io.KeyShift);
            else _last_clicked = hot;
            // At constant speed only the ends have a time of their own.
            const bool fixed = _project.motion.constant_speed && hot > 0 &&
                               hot + 1 < (int)_project.keys.size();
            _drag_span = span;
            _drag_key = fixed ? -1 : hot;
            _drag_key_from = _project.keys[(size_t)hot].time;
            _time = visits[(size_t)hot];
        } else {
            _box_keys = std::abs(mouse.y - key_y) < px(10);
            _scrubbing = !_box_keys;
            _playing = false;
        }
    }
    if (active && _drag_key >= 0 && _drag_key < (int)_project.keys.size() &&
        ImGui::IsMouseDragging(ImGuiMouseButton_Left, 2.0f)) {
        const double dt = (mouse.x - ImGui::GetIO().MouseClickedPos[0].x) * _drag_span /
                          std::max(1.0f, w - 2 * pad);
        const double moved = std::round((_drag_key_from + dt) / frame) * frame;
        // Every selected key shifts together, so a group keeps its spacing.
        double shift = moved - _project.keys[(size_t)_drag_key].time;
        for (int i = 0; i < (int)_project.keys.size(); ++i)
            if (selected(i) || i == _drag_key) shift = std::max(shift, -_project.keys[(size_t)i].time);
        if (std::fabs(shift) > 1e-9) {
            for (int i = 0; i < (int)_project.keys.size(); i++)
                if (selected(i) || i == _drag_key)
                    _project.keys[(size_t)i].time += shift;
            const double keep = _project.keys[(size_t)_drag_key].time;
            std::vector<uint8_t> sel = _sel;
            std::vector<int> order;
            for (int i = 0; i < (int)_project.keys.size(); i++) order.push_back(i);
            const std::vector<Keyframe> was = _project.keys;
            std::stable_sort(order.begin(), order.end(), [&](int x, int y) {
                return was[(size_t)x].time < was[(size_t)y].time;
            });
            _sel.resize(order.size(), 0);
            int dragged = _drag_key;
            for (size_t i = 0; i < order.size(); i++) {
                _project.keys[i] = was[(size_t)order[i]];
                _sel[i] = (size_t)order[i] < sel.size() ? sel[(size_t)order[i]] : 0;
                if (order[i] == _drag_key) dragged = (int)i;
            }
            _last_clicked = _drag_key = dragged;
            // The first key always has a lens of its own: the one it showed.
            if (!_project.keys[0].own_lens) {
                RenderProject p = _project;
                p.keys = was;
                _project.keys[0].lens = p.lens_at(order[0]);
                _project.keys[0].own_lens = true;
            }
            _time = keep;
            project_changed();
        }
    }
    if (active && _drag_shot >= 0 && _drag_shot < (int)shots.size() &&
        ImGui::IsMouseDragging(ImGuiMouseButton_Left, 1.0f)) {
        const double dt = t_of(mouse.x) - t_of(ImGui::GetIO().MouseClickedPos[0].x);
        const double v = std::round((_drag_shot_from + dt) / frame) * frame;
        const size_t i = (size_t)_drag_shot;
        Shot& sh = _project.shots[i];
        const bool last = i + 1 >= shots.size();
        const double next = last ? T : shots[i + 1].start;
        ShotExit& e = sh.exit;
        switch (_drag_shot_part) {
            case 0: {
                const double lo = i > 0 ? shots[i - 1].start + frame : 0.0;
                sh.start = std::clamp(v, lo, std::max(lo, next - frame));
                break;
            }
            case 1:
                sh.duration = std::clamp(v - sh.start, frame, std::max(frame, next - sh.start));
                break;
            case 2:
                // It may leave before the next one comes, not before it came;
                // the last one's way out keeps its end and so its length moves.
                if (last) e.duration = std::clamp(T + e.offset - v, frame,
                                                  std::max(frame, T + e.offset - sh.start));
                else e.offset = std::clamp(v, sh.start, T) - next;
                break;
            default:
                if (last) e.offset = std::clamp(v - T, std::min(0.0, sh.start + e.duration - T), 0.0);
                else e.duration = std::clamp(v - exit_start((int)i), frame,
                                             std::max(frame, T - exit_start((int)i)));
                break;
        }
        project_changed();
    }
    if (_box_keys && active && ImGui::IsMouseDragging(0)) {
        const float start = ImGui::GetIO().MouseClickedPos[0].x;
        const float left = std::min(start, mouse.x), right = std::max(start, mouse.x);
        dl->AddRect(ImVec2(left, key_y - px(10)), ImVec2(right, key_y + px(10)), head);
        _sel.assign(_project.keys.size(), 0);
        for (size_t i = 0; i < visits.size() && i < _sel.size(); ++i)
            _sel[i] = x_of(visits[i]) >= left && x_of(visits[i]) <= right;
    }
    if (!active) {
        if (ImGui::IsMouseReleased(0) && ImGui::GetIO().MouseDragMaxDistanceSqr[0] < 4.0f) {
            if (_click_key >= 0 && _click_key < (int)_project.keys.size()) select_only(_click_key);
            if (_box_keys) _time = std::round(t_of(mouse.x) / frame) * frame;
        }
        _click_key = -1;
        _box_keys = false;
    }
    const double seek = std::round(t_of(mouse.x) / frame) * frame;
    if (_scrubbing && active) _time = seek;
    if (_edge_from > 0 && active && ImGui::IsMouseDragging(0)) {
        const double delta = ImGui::GetMouseDragDelta(0).x * _edge_from * 1.04 / std::max(1.0f, w - 2 * pad);
        _requested_end = std::round((_edge_from + delta) * fps) / fps;
        if (_requested_end > 0 && _requested_end != T) resize(RenderProject::Resize::Extend);
    }
    if (!active) {
        _edge_from = 0;
        _drag_key = -1;
        _drag_shot = -1;
        _scrubbing = false;
    }
    if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && hot < 0 && shot_hot < 0 &&
        transition_shot < 0 && !edge)
        add_key(std::round(t_of(mouse.x) / frame) * frame, true);
    if (hovered && hot >= 0 && ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
        if (!selected(hot)) select_only(hot);
        ImGui::OpenPopup("##keymenu");
    }
    if (ImGui::BeginPopup("##keymenu")) {
        const int one = single_selected();
        if (ui::MenuItem(msg::key_look_through, "0")) look_through(_time);
        if (one >= 0) {
            bool hold = _project.keys[(size_t)one].hold;
            if (ui::MenuItem(msg::key_hold, nullptr, &hold)) {
                _project.keys[(size_t)one].hold = hold;
                project_changed();
            }
            if (ui::MenuItem(msg::key_update)) update_key_from_view(one);
        }
        const std::string ctrl = std::string(ctrl_key_label()) + "+";
        if (ui::MenuItem(msg::keys_copy, (ctrl + "C").c_str())) copy_keys(false);
        ui::help_on_hover(msg::keys_copy_help);
        if (ui::MenuItem(msg::keys_cut, (ctrl + "X").c_str())) copy_keys(true);
        ui::help_on_hover(msg::keys_cut_help);
        if (ui::MenuItem(msg::keys_paste, (ctrl + "V").c_str(), false, !_clipboard.keys.empty())) {
            _paste_at = _time;
            paste_keys(KeyClipboard::Action::Ask);
        }
        ui::help_on_hover_disabled(msg::keys_paste_help);
        if (ui::MenuItem(msg::keys_duplicate, "Shift+D")) _duplicating = _duplicate.copy(_project, _sel);
        ui::help_on_hover(msg::keys_duplicate_help);
        if (ui::MenuItem(msg::key_delete, "X")) delete_selected();
        ImGui::EndPopup();
    }
    std::string help = format(msg::tl_track_help, {ctrl_key_label()});
    if (!hovered_name.empty()) help = hovered_name + "\n" + help;
    ui::help_on_hover_raw(help.c_str());
    if (_precision_id == editor && _precision_shot >= 0 && _precision_shot < (int)shots.size()) {
        const size_t i = (size_t)_precision_shot;
        Shot& sh = _project.shots[i];
        const double start = _precision_exit ? exit_start((int)i) : sh.start;
        const ImVec2 cursor = ImGui::GetCursorScreenPos();
        const float width = std::min(px(148.0f), w);
        ImGui::SetCursorScreenPos(ImVec2(std::clamp(x_of(start), a.x, std::max(a.x, b.x - width)),
                                         lane0 - ImGui::GetFrameHeight()));
        ImGui::SetNextItemWidth(width);
        ImGui::PushID("timeline");
        if (precision_field(_precision_exit ? sh.exit.duration : sh.duration, fps, 0, 3600.0))
            project_changed();
        ImGui::PopID();
        ImGui::SetCursorScreenPos(cursor);
        ImGui::Dummy(ImVec2(0, 0));
    } else if ((_scrubbing && active) || (hovered && !active && mouse.y <= ruler_y && !edge)) {
        char label[64];
        std::snprintf(label, sizeof label, "%.3f s   #%d", seek, frame_number(seek));
        const float half = ImGui::CalcTextSize(label).x * 0.5f + st.WindowPadding.x;
        const float x = std::clamp(mouse.x, a.x + half, std::max(a.x + half, b.x - half));
        ImGui::SetNextWindowPos(ImVec2(x, a.y - ImGui::GetFrameHeightWithSpacing() - px(4)), ImGuiCond_Always, ImVec2(0.5f, 1));
        ui::SetTooltipRaw(label);
    }
}

// The camera's own view, where it can be adjusted directly. What
// moves is the key at the playhead, made there if there is none.
void RenderSession::draw_preview_pane() {
    if (!_panel || !_have_project) return;
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    int W, H;
    preview_size(avail.x, avail.y - ImGui::GetTextLineHeightWithSpacing(), W, H);
    _preview_w = W;
    _preview_h = H;
    const double aspect = (double)_project.output.width / std::max(_project.output.height, 1);
    float dw = avail.x, dh = (float)(avail.x / aspect);
    const float room = avail.y - ImGui::GetTextLineHeightWithSpacing();
    if (dh > room) { dh = room; dw = (float)(dh * aspect); }
    // In the middle of what there is, the caption under it.
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImGui::SetCursorScreenPos(ImVec2(at.x + (avail.x - dw) * 0.5f,
                                     at.y + std::max(0.0f, (room - dh) * 0.5f)));
    const ImVec2 a = ImGui::GetCursorScreenPos();
    // The navigation button goes over it afterwards.
    ImGui::SetNextItemAllowOverlap();
    ui::InvisibleButtonRaw("##camview", ImVec2(std::max(dw, 1.0f), std::max(dh, 1.0f)),
                           ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight |
                               ImGuiButtonFlags_MouseButtonMiddle);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 b(a.x + dw, a.y + dh);
    dl->AddRectFilled(a, b, IM_COL32(0, 0, 0, 255));
    if (_frames.texture())
        dl->AddImage((ImTextureID)(intptr_t)_frames.texture(), a, b, ImVec2(0, 1), ImVec2(1, 0));
    if (uses_model_pool() && _pool.waiting) {
        dl->AddRectFilled(a, b, IM_COL32(0, 0, 0, 155));
        const char* label = _status_err ? msg::model_unloaded.get() : gmsg::viewer_loading.get();
        const ImVec2 size = ImGui::CalcTextSize(label);
        dl->AddText(ImVec2(a.x + (dw - size.x) * 0.5f, a.y + (dh - size.y) * 0.5f),
                    IM_COL32_WHITE, label);
    }
    dl->AddRect(a, b, IM_COL32(90, 220, 255, 160));
    const bool hovered = ImGui::IsItemHovered();
    const bool active = ImGui::IsItemActive();
    // A press stops playback, as one on the view does, and steers nothing.
    if (ImGui::IsItemActivated() && _playing) {
        set_playing(false);
        _pv_hold = true;
    }
    if (ImGui::IsItemActivated() && _pick_target) {
        const ImVec2 m = ImGui::GetIO().MousePos;
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left))
            pick_in_picture((m.x - a.x) / dw, (m.y - a.y) / dh);
        else
            _pick_target = false;
        _pv_hold = true;
    }
    // Through mode's caption already is the hint.
    if (_preview_mode != PreviewMode::Through)
        ui::help_on_hover(msg::pv_through_hint,
                          {(long long)_project.output.width, (long long)_project.output.height,
                           ctrl_key_label()});
    ImGui::SetCursorScreenPos(ImVec2(a.x, b.y + ImGui::GetStyle().ItemSpacing.y));
    ui::TextDisabled(_preview_mode == PreviewMode::Through ? msg::pv_through_hint : msg::pv_caption,
                     {(long long)_project.output.width, (long long)_project.output.height,
                      ctrl_key_label()});
    const float m = px(kSpaceS);
    _pv_drawn = ImGui::GetFrameCount();
    draw_preview_nav(a.x + m, a.y + m);
    steer_preview(hovered, active);
}

void RenderSession::draw_preview_nav(float x, float y) {
    ImGui::SetCursorScreenPos(ImVec2(x, y));
    // Over the picture, as the viewport's own controls are.
    ImGui::PushStyleColor(ImGuiCol_Button, fade(kFrameBg, 0.7f));
    if (ui::Button(gmsg::viewport_sec_navigation)) ImGui::OpenPopup("##pvnav");
    ImGui::PopStyleColor();
    ImGui::SetNextWindowPos(ImVec2(ImGui::GetItemRectMin().x, ImGui::GetItemRectMax().y + px(kSpaceXs)),
                            ImGuiCond_Appearing);
    if (!ImGui::BeginPopup("##pvnav")) return;
    const Msg* const modes[5] = {&msg::pv_nav_auto, &gmsg::nav_turntable, &gmsg::nav_trackball,
                                 &gmsg::nav_first_person, &gmsg::nav_free_fly};
    ImGui::SetNextItemWidth(px(kNavFieldW));
    ui::ComboRaw("##pvnavmode", &_pv_nav, std::vector<const Msg*>(modes, modes + 5));
    ui::help_on_hover(msg::pv_nav_help, {modes[0]->get(), modes[1]->get(), modes[2]->get(),
                                         modes[3]->get(), modes[4]->get()});
    ImGui::SameLine();
    ImGui::SetNextItemWidth(px(kNavFieldW));
    ui::SliderFloatRaw("##pvspeed", &_pv_cam.speed_exp, NavCamera::kSpeedExpMin,
                       NavCamera::kSpeedExpMax, "spd 10^%.1f");
    ui::help_on_hover(msg::pv_speed_help);
    ImGui::EndPopup();
}

// The key moves as the viewport's camera would: it is taken into the pane's
// shared frame as a NavCamera, moved there and put back.
void RenderSession::steer_preview(bool hovered, bool active) {
    const ImGuiIO& io = ImGui::GetIO();
    if (hovered || active || _preview_mode == PreviewMode::Through) _pv_pad = true;
    if (_pv_hold && !ImGui::IsMouseDown(ImGuiMouseButton_Left) &&
        !ImGui::IsMouseDown(ImGuiMouseButton_Right) && !ImGui::IsMouseDown(ImGuiMouseButton_Middle))
        _pv_hold = false;
    if (const int m = pressed_nav_mode(hovered || active); m >= 0) _pv_nav = m + 1;
    // Playing or exporting, the picture only shows: a key steered there
    // would be a new one at every frame the playhead passes.
    if (_playing || _pv_hold || exporting() || _project.keys.empty()) return;

    const NavCamera::Keys keys = held_nav_keys(hovered || active, true);
    const bool pad = _pv_pad && gamepad_deflected();
    const bool moving = keys.any() || pad;
    int button = -1;
    for (int b : {ImGuiMouseButton_Left, ImGuiMouseButton_Right, ImGuiMouseButton_Middle})
        if (active && button < 0 && ImGui::IsMouseDown(b)) button = b;
    const bool dragged = button >= 0 && (io.MouseDelta.x != 0.0f || io.MouseDelta.y != 0.0f);
    float wheel = hovered ? io.MouseWheel : 0.0f;
    // With a movement key held the wheel is the speed, as in the viewport.
    if (wheel != 0.0f && keys.any()) {
        _pv_cam.step_speed(wheel);
        wheel = 0.0f;
    }
    // One gesture steers one key, even where constant speed moves its visit
    // away from the playhead.
    const int frame_no = ImGui::GetFrameCount();
    if (_pv_frame != frame_no - 1) _pv_key = -1;
    if (active || moving) _pv_frame = frame_no;
    if (!dragged && !moving && wheel == 0.0f) return;

    int k = _pv_key < (int)_project.keys.size() ? _pv_key : -1;
    if (k < 0) {
        const double half = 0.5 / std::max(_project.edit_fps(), 1.0);
        const std::vector<double>& visits = trajectory().key_times();
        for (int i = 0; i < (int)visits.size(); i++)
            if (std::fabs(visits[(size_t)i] - _time) < half ||
                std::fabs(_project.keys[(size_t)i].time - _time) < half)
                k = i;
    }
    // Only a drag or a key makes one: a wheel turned over the picture is too
    // easy to turn by accident.
    if (k < 0 && !dragged && !moving) return;
    if (k < 0) {
        const CameraState c = trajectory().at(_time);
        Keyframe nk;
        nk.time = _time;
        for (int d = 0; d < 3; d++) nk.pos[d] = c.pos[d];
        for (int d = 0; d < 4; d++) nk.rot[d] = c.rot[d];
        _project.keys.push_back(nk);
        _project.sort_keys();
        for (int i = 0; i < (int)_project.keys.size(); i++)
            if (_project.keys[(size_t)i].time == _time) k = i;
        _sel.insert(_sel.begin() + k, 0);
    }
    if (active || moving) _pv_key = k;
    select_only(k);
    Keyframe& key = _project.keys[(size_t)k];

    // Ctrl and the wheel zoom; an orthographic lens has no distance to move.
    const Projection proj = _project.lens_at(k).projection;
    if (wheel != 0.0f && (io.KeyCtrl || proj == Projection::Orthographic)) {
        if (!key.own_lens) { key.lens = _project.lens_at(k); key.own_lens = true; }
        if (io.KeyCtrl) {
            if (proj != Projection::Equirect)
                lens_set_fov(key.lens, std::clamp(lens_fov(key.lens) * std::exp(-wheel * 0.06), 5.0,
                                                  proj == Projection::Perspective || proj == Projection::Orthographic ? 150.0 : 360.0));
        } else {
            key.lens.ortho_distance = std::max(key.lens.ortho_distance * std::exp(-wheel * 0.08), 1e-12);
        }
        wheel = 0.0f;
    }

    if (dragged || moving || wheel != 0.0f) {
        // Automatic: an aimed camera orbits its point, a free one turns in place.
        NavCamera& cam = _pv_cam;
        cam.mode = _pv_nav > 0 ? (NavCamera::Mode)(_pv_nav - 1)
                   : key.aim   ? NavCamera::Turntable
                               : NavCamera::Fps;
        cam.unit = _panel->nav_unit();
        double up[3], R[9], Rs[9], q[4], p[3], t[3];
        _w2s.rotate(_project.up, up);
        const double up_len = std::max(std::hypot(up[0], up[1], up[2]), 1e-12);
        quat_to_matrix3(key.rot, R);
        mat3_mul(_w2s.R, R, Rs);
        quat_from_matrix3(Rs, q);
        _w2s.apply(key.pos, p);
        // A free camera turns about a point one navigation unit ahead.
        if (key.aim) _w2s.apply(key.target, t);
        else for (int d = 0; d < 3; d++) t[d] = p[d] - Rs[d*3+2] * cam.unit;
        for (int d = 0; d < 3; d++) {
            cam.world_up[d] = (float)(up[d] / up_len);
            cam.pos[d] = (float)p[d];
            cam.target[d] = (float)t[d];
        }
        for (int d = 0; d < 4; d++) cam.rot[d] = (float)q[(d + 1) % 4];

        if (dragged) {
            if (drag_pans(button, io.KeyShift, false)) cam.pan(io.MouseDelta.x, io.MouseDelta.y);
            else cam.turn(io.MouseDelta.x, io.MouseDelta.y);
        }
        if (wheel != 0.0f) cam.dolly(-wheel * 100.0f);
        const float dt = std::min(io.DeltaTime, 0.1f);
        if (keys.any()) cam.keyboard_tick(dt, keys);
        // The stick looks and rolls in every mode.
        const bool padded = pad && cam.gamepad_tick(dt);
        if (!cam.orbits() || padded) {
            // Looking about leaves the pivot behind; an aimed camera's point
            // goes where it now looks, as far off as before.
            float f[3];
            cam.axis_forward(f);
            const float r = std::sqrt((cam.target[0]-cam.pos[0])*(cam.target[0]-cam.pos[0]) +
                                      (cam.target[1]-cam.pos[1])*(cam.target[1]-cam.pos[1]) +
                                      (cam.target[2]-cam.pos[2])*(cam.target[2]-cam.pos[2]));
            for (int d = 0; d < 3; d++) cam.target[d] = cam.pos[d] + f[d] * r;
        }

        const spirula::Sim3 s2w = _w2s.inverse();
        float c2w[12];
        cam.c2w(c2w);
        for (int r = 0; r < 3; r++)
            for (int c = 0; c < 3; c++) Rs[r*3+c] = c2w[r*4+c];
        mat3_mul(s2w.R, Rs, R);
        quat_from_matrix3(R, key.rot);
        for (int d = 0; d < 3; d++) {
            p[d] = cam.pos[d];
            t[d] = cam.target[d];
        }
        s2w.apply(p, key.pos);
        if (key.aim) {
            s2w.apply(t, key.target);
            // Only these two modes and the stick roll; the rest keep it exact.
            if (cam.mode == NavCamera::Trackball || cam.mode == NavCamera::Fly || padded)
                key.roll = roll_of(key.rot, key.pos, key.target, _project.up);
        }
        update_aim(key, _project.up);
    }
    project_changed();
    // The picture follows the key it steers.
    _time = key_visit(k);
}

}  // namespace gui::render
