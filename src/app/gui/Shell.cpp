// The frame around every screen: the workspace rail down the left edge, the
// settings it opens, and the status bar along the bottom.

#include "app/gui/GuiApp.h"

#include "app/gui/GlLoader.h"
#include "app/gui/GuiAppShared.h"
#include "app/gui/Icons.h"
#include "app/gui/Ui.h"
#include "app_generated/app_icon.h"
#include "external/stb_image.h"
#include "i18n/Locale.h"
#include "i18n/catalog/Brand.h"
#include "i18n/catalog/Dataset.h"
#include "i18n/catalog/Gui.h"

#include "imgui.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <utility>

namespace i18n = spirula::i18n;
namespace msg = spirula::i18n::msg::gui;
namespace dmsg = spirula::i18n::msg::dataset;

namespace gui {

// One window and an image that never changes: the driver frees it with the context.
unsigned app_icon_texture() {
    static const unsigned tex = [] {
        int w = 0, h = 0, comp = 0;
        unsigned char* px = stbi_load_from_memory(kAppIcon, (int)kAppIconSize, &w, &h, &comp, 4);
        if (!px) return 0u;
        unsigned id = 0;
        glGenTextures(1, &id);
        glBindTexture(GL_TEXTURE_2D, id);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
        stbi_image_free(px);
        return id;
    }();
    return tex;
}

bool GuiApp::workspace_working(Screen s) const {
    switch (s) {
        case Screen::NewDataset: return dataset_busy();
        case Screen::Train:      return training_busy();
        case Screen::Viewer:     return _compare.render().exporting();
        case Screen::Mesh:       return _mesh.busy();
        case Screen::Batch:      return _batch_active;
        case Screen::Home:       break;
    }
    return false;
}

void GuiApp::open_workspace(Screen s) {
    if (s == _screen) return;
    switch (s) {
        case Screen::Home:
            request_go_home();
            return;
        case Screen::Viewer:
            // What was on it when it was left comes back; with nothing to
            // bring back, the screen says how to fill it.
            if (_compare.count() == 0 && (!_viewer_reopen.paths.empty() || _viewer_reopen.mesh)) {
                request_leave(Screen::Viewer, [this] {
                    go_to(Screen::Viewer);
                    reopen_viewer();
                });
                return;
            }
            break;
        default:
            break;
    }
    request_screen(s);
}

const std::vector<GuiApp::WorkspaceDef>& GuiApp::workspaces() {
    static const std::vector<WorkspaceDef> w = {
        {Screen::Home, &msg::screen_home, Icon::Home},
        {Screen::NewDataset, &msg::link_dataset, Icon::Dataset},
        {Screen::Train, &msg::screen_training, Icon::Train},
        {Screen::Viewer, &msg::screen_viewer, Icon::Viewer},
        {Screen::Mesh, &msg::screen_meshing, Icon::Mesh},
        {Screen::Batch, &msg::screen_batch, Icon::Batch},
    };
    return w;
}

bool GuiApp::workspace_blocked(Screen s) const {
    if (s == _screen) return false;
    // As the Train header: a run being prepared has no clean point to leave at.
    if (_screen == Screen::Train && _runner.phase() == TrainRunner::Phase::Preparing) return true;
    return s == Screen::NewDataset && native_work_busy() && !dataset_busy();
}

void GuiApp::draw_rail(float height) {
    const std::vector<WorkspaceDef>& items = workspaces();

    // As wide as the longest name needs, within limits: a long word wraps.
    const bool compact = appearance().compact;
    const float pad_x = px(compact ? 5.0f : 7.0f);
    float inner = 0.0f;
    for (const WorkspaceDef& w : items) inner = std::max(inner, ui::RailItemWidth(*w.name));
    inner = std::max(inner, ui::RailItemWidth(dmsg::section_settings));
    inner = std::clamp(inner + px(12.0f), px(58.0f), px(104.0f));
    const float width = inner + 2.0f * pad_x;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(pad_x, px(compact ? 6.0f : 10.0f)));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, px(3.0f)));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, kFrameBg);
    ImGui::BeginChild("##rail", ImVec2(width, height), ImGuiChildFlags_AlwaysUseWindowPadding,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleColor();
    {
        const ImVec2 wp = ImGui::GetWindowPos();
        const float x = wp.x + ImGui::GetWindowWidth() - 1.0f;
        ImGui::GetWindowDrawList()->AddLine(ImVec2(x, wp.y), ImVec2(x, wp.y + height),
                                            ImGui::GetColorU32(kLine));
    }
    // The highlight goes under the items and slides from the last screen's.
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->ChannelsSplit(2);
    dl->ChannelsSetCurrent(1);
    const float top = ImGui::GetWindowPos().y;
    float mark_y = -1.0f, mark_h = 0.0f;
    for (const WorkspaceDef& item : items) {
        const Screen s = item.screen;
        const bool active = s == _screen;
        ImGui::BeginDisabled(workspace_blocked(s));
        if (ui::RailItem(*item.name, item.icon, active, workspace_working(s), inner, false))
            open_workspace(s);
        if (active) {
            mark_y = ImGui::GetItemRectMin().y - top;
            mark_h = ImGui::GetItemRectSize().y;
        }
        ImGui::EndDisabled();
    }
    if (mark_y >= 0.0f) {
        if (_rail_mark_y < 0.0f) _rail_mark_y = mark_y, _rail_mark_h = mark_h;
        ui::Approach(_rail_mark_y, mark_y, 20.0f);
        ui::Approach(_rail_mark_h, mark_h, 20.0f);
        dl->ChannelsSetCurrent(0);
        ui::RailHighlight(ImVec2(ImGui::GetWindowPos().x + pad_x, top + _rail_mark_y),
                          ImVec2(inner, _rail_mark_h));
    }
    dl->ChannelsMerge();

    const float settings_h = ui::RailItemHeight(dmsg::section_settings, inner);
    const float bottom = ImGui::GetWindowHeight() - ImGui::GetStyle().WindowPadding.y - settings_h;
    if (bottom > ImGui::GetCursorPosY()) ImGui::SetCursorPosY(bottom);
    if (ui::RailItem(dmsg::section_settings, Icon::Settings, _settings_shown, false, inner))
        _open_settings = true;
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
}

void GuiApp::draw_empty_workspace(Icon icon, const i18n::Msg& title, const i18n::Msg& body,
                                  const std::vector<EmptyWay>& ways,
                                  std::initializer_list<RecentKind> kinds) {
    probe_recent();
    std::vector<RecentItem> rows;
    for (const RecentItem& it : _recent.items()) {
        if (std::find(kinds.begin(), kinds.end(), it.kind) == kinds.end()) continue;
        rows.push_back(it);
        if (rows.size() == 5) break;
    }
    const ImGuiStyle& st = ImGui::GetStyle();
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const float x0 = ImGui::GetCursorPosX();
    const float col_w = std::min(avail.x - px(kSpaceXl), px(560.0f));
    // Roughly how tall it all is, to sit a little above the middle.
    const float row_h = 2.0f * ImGui::GetTextLineHeight() + px(17.0f) + st.ItemSpacing.y;
    const float est = px(190.0f) + 2.0f * ImGui::GetFrameHeight() +
                      (rows.empty() ? 0.0f : px(70.0f) + (float)rows.size() * row_h);
    ImGui::Dummy(ImVec2(0.0f, std::max(px(kSpaceL), 0.4f * (avail.y - est))));
    ui::EmptyState(icon, title, &body, 1.0f);

    float row_w = ways.empty() ? 0.0f : st.ItemSpacing.x * (float)(ways.size() - 1);
    for (const EmptyWay& w : ways) row_w += ui::IconTextButtonWidth(*w.label);
    ImGui::SetCursorPosX(x0 + std::max(0.0f, 0.5f * (avail.x - row_w)));
    for (size_t i = 0; i < ways.size(); i++) {
        if (i) ImGui::SameLine();
        ImGui::BeginDisabled(ways[i].disabled);
        if (ui::IconTextButton(*ways[i].label, ways[i].icon, i == 0 ? ui::Tone::Primary : ui::Tone::Normal))
            ways[i].go();
        ImGui::EndDisabled();
    }
    const float hint_w = ImGui::CalcTextSize(msg::empty_drop_hint.get()).x;
    ImGui::SetCursorPosX(x0 + std::max(0.0f, 0.5f * (avail.x - hint_w)));
    ui::TextDisabled(msg::empty_drop_hint);
    if (rows.empty()) return;

    ImGui::Dummy(ImVec2(0.0f, px(kSpaceL)));
    ImGui::SetCursorPosX(x0 + 0.5f * (avail.x - col_w));
    bool picked = false;
    RecentItem go;
    ui::BeginCard("##emptyrecent", col_w);
    ui::CardTitle(msg::home_recent);
    for (const RecentItem& it : rows) {
        ImGui::PushID((int)it.kind);
        ImGui::PushID(it.path.c_str());
        if (draw_recent_row(it, true)) {
            go = it;
            picked = true;
        }
        ImGui::PopID();
        ImGui::PopID();
    }
    ui::EndCard();
    if (picked) open_recent(go);
}

float GuiApp::status_bar_height() const {
    return std::round(ImGui::GetFrameHeight() + px(appearance().compact ? 4.0f : 8.0f));
}

void GuiApp::draw_status_bar() {
    const float h = status_bar_height();
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,
                        ImVec2(px(12.0f), 0.5f * (h - ImGui::GetFrameHeight())));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, kFrameBg);
    ImGui::BeginChild("##statusbar", ImVec2(0.0f, h), ImGuiChildFlags_AlwaysUseWindowPadding,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    {
        const ImVec2 wp = ImGui::GetWindowPos();
        dl->AddLine(wp, ImVec2(wp.x + ImGui::GetWindowWidth(), wp.y), ImGui::GetColorU32(kLine));
    }

    const float top = ImGui::GetCursorPosY();
    const TrainRunner::Phase ph = _runner.phase();
    const std::vector<const i18n::Msg*> work = running_work();
    const bool training = training_busy();
    const bool running = training || !work.empty();

    // A dot that says at a glance whether anything is working.
    const float fh = ImGui::GetFrameHeight();
    {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        ImGui::Dummy(ImVec2(px(10.0f), fh));
        dl->AddCircleFilled(ImVec2(p.x + px(4.0f), p.y + 0.5f * fh), px(4.0f),
                            ImGui::GetColorU32(running ? kOk : kTextHint));
    }
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    if (training) {
        ui::Text(msg::screen_training);
        const spirula::TrainerProgress p = _runner.latest_progress();
        if (ph == TrainRunner::Phase::Training && p.total_steps > 0) {
            ImGui::SameLine(0.0f, px(14.0f));
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 0.5f * (fh - px(6.0f)));
            ui::ProgressBarRaw(_train_clock.fraction(), ImVec2(px(200.0f), px(6.0f)), "");
            ImGui::SameLine(0.0f, px(10.0f));
            ImGui::SetCursorPosY(top);
            ImGui::AlignTextToFramePadding();
            ui::TextDisabled(msg::status_step,
                             {p.step + 1, p.total_steps, (int)(_train_clock.fraction() * 100.0f)});
        }
    } else if (!work.empty()) {
        ui::Text(*work.front());
        for (size_t i = 1; i < work.size(); i++) {
            ImGui::SameLine(0.0f, px(10.0f));
            ui::Chip(*work[i]);
        }
    } else {
        ui::TextDisabled(i18n::msg::brand::product);
        ImGui::SameLine();
        ui::TextDisabledRaw(SS_VERSION);
    }

    // Activity and the log switch, at the right end.
    const float side = fh;
    const float gap = px(kSpaceXs);
    ImGui::SameLine(std::max(ImGui::GetCursorPosX(), ImGui::GetContentRegionMax().x - 2.0f * side - gap));
    ImGui::SetCursorPosY(top);
    const bool act_open = ImGui::IsPopupOpen("##activity");
    if (ui::IconButton(msg::activity_title, Icon::Bell,
                       act_open ? ui::Tone::Normal : ui::Tone::Ghost, side)) {
        ImGui::OpenPopup("##activity");
        _toasts.mark_seen();
    }
    if (_toasts.unseen() > 0) {
        const ImVec2 q = ImGui::GetItemRectMax(), lo = ImGui::GetItemRectMin();
        dl->AddCircleFilled(ImVec2(q.x - px(5.0f), lo.y + px(5.0f)), px(3.5f), ImGui::GetColorU32(kAccentText));
    }
    {
        const ImVec2 anchor(ImGui::GetItemRectMax().x + side + gap, ImGui::GetItemRectMin().y - px(kSpaceS));
        ImGui::SetNextWindowPos(anchor, ImGuiCond_Always, ImVec2(1.0f, 1.0f));
        if (ImGui::BeginPopup("##activity")) {
            draw_activity_popup();
            ImGui::EndPopup();
        }
    }
    ImGui::SameLine(0.0f, gap);
    if (ui::IconButton(msg::menu_show_log, Icon::Terminal,
                       _show_log ? ui::Tone::Normal : ui::Tone::Ghost, side)) {
        _show_log = !_show_log;
        _layout_dirty = true;
    }
    ImGui::EndChild();
}

}  // namespace gui
