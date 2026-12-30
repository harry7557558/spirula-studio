// How each video's frames are chosen: a row per video in Settings.

#include "app/gui/GuiApp.h"

#include "app/gui/DatasetPrep.h"
#include "app/gui/Ui.h"
#include "i18n/catalog/Dataset.h"

#include "imgui.h"

#include <algorithm>
#include <cfloat>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace fs = std::filesystem;
namespace i18n = spirula::i18n;
namespace dmsg = spirula::i18n::msg::dataset;
using spirula::i18n::Msg;

namespace gui {
namespace {

constexpr float kNameMaxW = 220.0f, kNumberW = 64.0f;
// Past this many videos the table scrolls, so what is under it stays in reach.
constexpr size_t kRowsShown = 12;

std::string number(float v) {
    char b[32];
    std::snprintf(b, sizeof b, "%g", (double)v);
    return b;
}

// The number a box holds, its unit typed or not; nullopt for "^" or nothing.
std::optional<float> typed(const std::string& text) {
    char* end = nullptr;
    const double v = std::strtod(text.c_str(), &end);
    if (end == text.c_str() || !(v >= 0.0)) return std::nullopt;
    return (float)v;
}

// A share of the view, or a percentage of it.
float typed_overlap(float v) {
    return std::clamp(v > 1.0f ? v / 100.0f : v, kTrackOverlapLow, kTrackOverlapHigh);
}

// A bag spaces each of its rigs by its own motion, whatever letter it follows.
int shown_motion(const PrepInput& in, int motion) {
    return in.is_bag && motion >= kMotionFirstShared ? kMotionOwn : motion;
}

void not_used(const Msg& why) {
    ImGui::AlignTextToFramePadding();
    ui::TextDisabledRaw("-");
    ui::help_on_hover(why);
}

// The control's help, and under it what a row that follows gets.
void cell_help(const Msg& help, bool follows, const std::string& value) {
    std::string t = help.get();
    if (follows) t += "\n\n" + i18n::format(dmsg::frames_follows, {value});
    ui::help_on_hover_raw(t.c_str());
}

// A number that may follow the row above. True while it is edited.
bool number_box(const char* id, bool follows, float value, std::string& text) {
    text = follows ? "^" : number(value);
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (follows) ImGui::PushStyleColor(ImGuiCol_Text, kDim);
    const bool edited = ui::InputTextRaw(id, &text);
    if (follows) ImGui::PopStyleColor();
    return edited;
}

// A combo that may follow the row above, dimmed then as number_box() is.
bool follow_combo(const char* id, bool follows, const std::string& value) {
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (follows) ImGui::PushStyleColor(ImGuiCol_Text, kDim);
    const bool open = ui::BeginComboRaw(id, (follows ? "^ " + value : value).c_str());
    if (follows) ImGui::PopStyleColor();
    return open;
}

}  // namespace

// The first video's row is the job's, which a preset saves; the others keep
// theirs on the input. A box shows "^" only below one that states a value.
void GuiApp::draw_frame_table() {
    PrepJob& job = _sfm_job.prep;
    std::vector<size_t> rows;
    for (size_t i = 0; i < _sources.size(); i++)
        if (_sources[i].is_video) rows.push_back(i);
    if (rows.empty()) return;

    std::vector<VideoSampling> now;
    std::vector<std::string> names;
    float name_w = 0.0f;
    size_t paced = 0, tracked = 0;
    int letters = 1;
    bool own_choices = false;
    for (size_t i : rows) {
        const PrepInput& in = _sources[i];
        now.push_back(video_sampling(_sources, job, i));
        names.push_back(fs::path(in.path).filename().string());
        name_w = std::max(name_w, ImGui::CalcTextSize(names.back().c_str()).x);
        paced += now.back().at_rate();
        tracked += now.back().track;
        if (now.back().adaptive()) letters = std::max(letters, now.back().motion - kMotionFirstShared + 1);
        own_choices = own_choices || in.track != 0 || in.fps != 0.0f || in.track_overlap > 0.0f ||
                      in.motion != kMotionAbove;
    }
    name_w = std::min(name_w, px(kNameMaxW));
    letters = std::min(std::max(letters, (int)paced / 2), kRigShared);
    const bool rate_cols = tracked < rows.size(), overlap_col = tracked > 0;

    ui::Text(dmsg::frames_table);
    ui::help_on_hover(dmsg::frames_table_help);

    const ImGuiStyle& style = ImGui::GetStyle();
    ImGuiTableFlags flags = ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoSavedSettings;
    ImVec2 size(0.0f, 0.0f);
    if (rows.size() > kRowsShown) {
        flags |= ImGuiTableFlags_ScrollY;
        size.y = (float)(kRowsShown + 1) * (ImGui::GetFrameHeight() + 2.0f * style.CellPadding.y);
    }
    // False with the table scrolled out of view: what is under it is still drawn.
    const bool visible =
        ImGui::BeginTable("##frame_table", 2 + (rate_cols ? 2 : 0) + (overlap_col ? 1 : 0), flags, size);
    if (visible) ImGui::TableSetupScrollFreeze(0, 1);
    std::vector<const Msg*> heads = {&dmsg::frames_col_video, &dmsg::frames_by};
    std::vector<const Msg*> helps = {&dmsg::frames_table_help, &dmsg::frames_by_help};
    if (rate_cols) {
        heads.insert(heads.end(), {&dmsg::frames_col_fps, &dmsg::adaptive_fps});
        helps.insert(helps.end(), {&dmsg::frames_per_second_help, &dmsg::adaptive_fps_help});
    }
    if (overlap_col) {
        heads.push_back(&dmsg::frames_col_overlap);
        helps.push_back(&dmsg::track_overlap_help);
    }
    for (size_t c = 0; c < heads.size() && visible; c++) {
        const Msg* m = heads[c];
        const float label_w = ImGui::CalcTextSize(m->get()).x;
        if (m == &dmsg::frames_by || m == &dmsg::adaptive_fps)
            ui::TableSetupColumn(*m, ImGuiTableColumnFlags_WidthStretch);
        else
            ui::TableSetupColumn(*m, ImGuiTableColumnFlags_WidthFixed,
                                 c == 0 ? std::max(name_w, label_w) : std::max(px(kNumberW), label_w));
    }
    if (visible) ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
    for (int c = 0; c < (int)heads.size() && visible; c++) {
        if (!ImGui::TableSetColumnIndex(c)) continue;
        ImGui::TableHeader(ImGui::TableGetColumnName(c));
        ui::help_on_hover(*helps[(size_t)c]);
    }

    const auto motion_name = [&](int motion) -> std::string {
        if (motion == kMotionOff) return dmsg::adaptive_off.get();
        if (paced < 2) return dmsg::adaptive_on.get();
        if (motion == kMotionOwn) return dmsg::adaptive_own.get();
        return i18n::format(dmsg::adaptive_group, {rig_letter(motion - kMotionFirstShared)});
    };
    // Whether a row above has the column in use, which is what "^" points at.
    bool rate_above = false, paced_above = false, overlap_above = false;
    for (size_t k = 0; k < rows.size() && visible; k++) {
        PrepInput& in = _sources[rows[k]];
        const VideoSampling& v = now[k];
        const bool first = k == 0;
        ImGui::TableNextRow();
        ImGui::PushID((int)rows[k]);

        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        ui::TextRaw(ImGui::CalcTextSize(names[k].c_str()).x > name_w ? elide_middle(names[k], name_w)
                                                                     : names[k]);
        if (ImGui::IsItemHovered()) ui::SetTooltipRaw(in.path);

        ImGui::TableNextColumn();
        {
            const bool follows = !first && in.track == 0;
            const Msg& mode = v.track ? dmsg::frames_by_slam : dmsg::frames_by_rate;
            const auto choose = [&](int track) {
                if (first) job.track_camera = track > 0;
                else in.track = track;
            };
            if (follow_combo("##by", follows, mode.get())) {
                if (!first) {
                    if (ui::Selectable(dmsg::lens_same_as_above, follows)) choose(0);
                    ui::help_on_hover(dmsg::frames_table_help);
                }
                if (ui::Selectable(dmsg::frames_by_rate, !follows && !v.track)) choose(-1);
                ui::help_on_hover(dmsg::frames_by_rate_help);
                ImGui::BeginDisabled(!backends().builtin_tracking);
                if (ui::Selectable(dmsg::frames_by_slam, !follows && v.track)) choose(1);
                ImGui::EndDisabled();
                if (backends().builtin_tracking) ui::help_on_hover(dmsg::track_camera_help);
                else ui::help_on_hover_raw(backends().tracking_reason.c_str(), ImGuiHoveredFlags_AllowWhenDisabled);
                ImGui::EndCombo();
            }
            cell_help(dmsg::frames_by_help, follows, mode.get());
        }

        if (rate_cols) {
            ImGui::TableNextColumn();
            if (v.track) {
                not_used(dmsg::frames_na_slam_help);
            } else {
                const bool follows = rate_above && in.fps == 0.0f;
                std::string text;
                if (number_box("##fps", follows, v.fps, text)) {
                    const std::optional<float> fps = typed(text);
                    if (!first) in.fps = !fps ? 0.0f : *fps > 0.0f ? *fps : kFpsEveryFrame;
                    else if (fps) job.video_fps = *fps;
                }
                cell_help(dmsg::frames_per_second_help, follows, number(v.fps));
            }

            ImGui::TableNextColumn();
            if (v.track) {
                not_used(dmsg::frames_na_slam_help);
            } else if (v.every_frame()) {
                not_used(dmsg::frames_na_every_help);
            } else {
                const bool follows = paced_above && in.motion == kMotionAbove;
                const int motion = shown_motion(in, v.motion);
                const auto choose = [&](int m) {
                    if (!first) {
                        in.motion = m;
                        return;
                    }
                    job.adaptive_fps = m != kMotionOff;
                    if (job.adaptive_fps) job.adaptive_group = m;
                };
                const std::string shown = motion_name(motion);
                if (follow_combo("##motion", follows, shown)) {
                    if (paced_above) {
                        if (ui::Selectable(dmsg::lens_same_as_above, follows)) choose(kMotionAbove);
                        ui::help_on_hover(dmsg::frames_table_help);
                    }
                    if (ui::Selectable(dmsg::adaptive_off, !follows && motion == kMotionOff)) choose(kMotionOff);
                    ui::help_on_hover(dmsg::adaptive_off_help);
                    if (paced < 2) {
                        // Alone, a letter and "on its own" are one thing; the
                        // letter is what a video added later joins.
                        if (ui::Selectable(dmsg::adaptive_on, !follows && motion != kMotionOff))
                            choose(in.is_bag ? kMotionOwn : kMotionFirstShared);
                        ui::help_on_hover(dmsg::adaptive_fps_help);
                    } else {
                        if (ui::Selectable(dmsg::adaptive_own, !follows && motion == kMotionOwn))
                            choose(kMotionOwn);
                        ui::help_on_hover(dmsg::adaptive_own_help);
                    }
                    for (int l = 0; l < letters && paced >= 2 && !in.is_bag; l++) {
                        const int m = kMotionFirstShared + l;
                        if (ui::SelectableRaw(motion_name(m), !follows && motion == m)) choose(m);
                        ui::help_on_hover(dmsg::adaptive_group_help);
                    }
                    ImGui::EndCombo();
                }
                std::string help = dmsg::adaptive_fps_help.get();
                if (follows) help += "\n\n" + i18n::format(dmsg::frames_follows, {shown});
                if (motion >= kMotionFirstShared && paced >= 2) {
                    constexpr size_t kNamed = 8;
                    const size_t lead = motion_group(_sources, job, rows[k]);
                    std::string members;
                    size_t n = 0;
                    for (size_t j = 0; j < rows.size(); j++)
                        if (now[j].adaptive() && motion_group(_sources, job, rows[j]) == lead && n++ < kNamed)
                            members += (members.empty() ? "" : ", ") + names[j];
                    if (n > kNamed) members += ", ... +" + std::to_string(n - kNamed);
                    help += "\n\n" + i18n::format(dmsg::adaptive_group_members,
                                                  {rig_letter(motion - kMotionFirstShared), members});
                }
                ui::help_on_hover_raw(help.c_str());
            }
        }

        if (overlap_col) {
            ImGui::TableNextColumn();
            if (!v.track) {
                not_used(dmsg::frames_na_rate_help);
            } else {
                const bool follows = overlap_above && in.track_overlap == 0.0f;
                std::string text;
                if (number_box("##overlap", follows, v.overlap, text)) {
                    const std::optional<float> share = typed(text);
                    if (!first) in.track_overlap = share ? typed_overlap(*share) : 0.0f;
                    else if (share) job.track_overlap = typed_overlap(*share);
                }
                cell_help(dmsg::track_overlap_help, follows, number(v.overlap));
            }
        }
        rate_above = rate_above || !v.track;
        paced_above = paced_above || v.at_rate();
        overlap_above = overlap_above || v.track;
        ImGui::PopID();
    }
    if (visible) ImGui::EndTable();

    if (own_choices) {
        if (ui::SmallButton(dmsg::frames_reset))
            for (size_t i : rows) {
                _sources[i].track = 0;
                _sources[i].fps = _sources[i].track_overlap = 0.0f;
                _sources[i].motion = kMotionAbove;
            }
        ui::help_on_hover(dmsg::frames_reset_help);
    }
    const bool adapts = std::any_of(now.begin(), now.end(), [](const VideoSampling& v) { return v.adaptive(); });
    if (adapts) {
        ImGui::SetNextItemWidth(px(kFieldW));
        ui::SliderFloat(dmsg::adaptive_range, &job.adaptive_range, 1.0f, 16.0f, "%.1f");
        ui::help_on_hover(dmsg::adaptive_range_help);
    }
}

}  // namespace gui
