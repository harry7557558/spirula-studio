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
        case Screen::Train:
            // Nothing loaded: the dataset picker is the way in, as on Home.
            if (_runner.phase() == TrainRunner::Phase::Idle) {
                open_pick(PickAction::OpenDataset, msg::menu_open_dataset.get(),
                          FileDialog::Mode::Folder);
                return;
            }
            break;
        case Screen::Viewer:
            if (_compare.count() == 0) {
                if (_viewer_reopen.paths.empty() && !_viewer_reopen.mesh) {
                    open_pick(PickAction::SplatFile, msg::viewer_pick_file.get(),
                              FileDialog::Mode::FileOrFolder, kOpenableExtensions);
                    return;
                }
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
    return s != _screen && s == Screen::NewDataset && native_work_busy() && !dataset_busy();
}

void GuiApp::draw_rail(float height) {
    const std::vector<WorkspaceDef>& items = workspaces();

    // As wide as the longest name needs, within limits: a long word wraps.
    const float pad_x = px(7.0f);
    float inner = 0.0f;
    for (const WorkspaceDef& w : items) inner = std::max(inner, ui::RailItemWidth(*w.name));
    inner = std::max(inner, ui::RailItemWidth(dmsg::section_settings));
    inner = std::clamp(inner + px(12.0f), px(58.0f), px(104.0f));
    const float width = inner + 2.0f * pad_x;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(pad_x, px(10.0f)));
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
    const bool open = ImGui::IsPopupOpen("##settings");
    if (ui::RailItem(dmsg::section_settings, Icon::Settings, open, false, inner) ||
        std::exchange(_open_settings, false))
        ImGui::OpenPopup("##settings");
    const ImVec2 anchor(ImGui::GetItemRectMax().x + px(10.0f), ImGui::GetItemRectMax().y);
    ImGui::SetNextWindowPos(anchor, ImGuiCond_Appearing, ImVec2(0.0f, 1.0f));
    if (ImGui::BeginPopup("##settings")) {
        draw_settings_popup();
        ImGui::EndPopup();
    }
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
}

void GuiApp::draw_settings_popup() {
    const float field = px(kFieldW);
    const float col =
        std::max(ImGui::CalcTextSize(msg::menu_ui_size.get()).x,
                 ImGui::CalcTextSize((std::string(SS_LANG_MENU_ICON "  ") + msg::menu_language.get())
                                         .c_str())
                     .x) +
        px(20.0f);
    ImGui::PushTextWrapPos(col + field);
    ImGui::PushFont(ui::BoldFont(), ImGui::GetStyle().FontSizeBase * 1.2f);
    ui::CardTitle(dmsg::section_settings);
    ImGui::PopFont();
    ImGui::Spacing();

    // Interface size: automatic, or a fixed share of the DPI scale.
    {
        const float cur = _scale.user();
        char preview[32];
        if (cur <= 0.0f) std::snprintf(preview, sizeof preview, "%s", msg::ui_size_auto.get());
        else std::snprintf(preview, sizeof preview, "%d%%", (int)(cur * 100.0f + 0.5f));
        ImGui::AlignTextToFramePadding();
        ui::Text(msg::menu_ui_size);
        ImGui::SameLine(col);
        ImGui::SetNextItemWidth(field);
        if (ui::BeginComboRaw("##ui_size", preview)) {
            if (ui::Selectable(msg::ui_size_auto, cur <= 0.0f)) {
                _scale.set_user(0.0f);
                _layout_dirty = true;
            }
            for (float f : {0.75f, 0.9f, 1.0f, 1.15f, 1.35f, 1.6f, 2.0f}) {
                char label[16];
                std::snprintf(label, sizeof label, "%d%%", (int)(f * 100.0f + 0.5f));
                if (ui::SelectableRaw(label, std::fabs(cur - f) < 1e-3f)) {
                    _scale.set_user(f);
                    _layout_dirty = true;
                }
            }
            ImGui::EndCombo();
        }
    }
    // Language: native names, so it reads whatever the current one is.
    {
        const i18n::Lang cur = i18n::current();
        ImGui::AlignTextToFramePadding();
        // The icon first, for a reader who cannot read the current language.
        ui::TextRaw(std::string(SS_LANG_MENU_ICON "  ") + msg::menu_language.get());
        ImGui::SameLine(col);
        ImGui::SetNextItemWidth(field);
        if (ui::BeginComboRaw("##language", i18n::native_name(cur))) {
            for (unsigned i = 0; i < i18n::kLangCount; i++) {
                const i18n::Lang l = i18n::Lang(i);
                if (ui::SelectableRaw(i18n::native_name(l), l == cur) && l != cur) {
                    i18n::set_current(l);
                    save_settings();
                }
            }
            ImGui::EndCombo();
        }
    }
#if defined(SS_BUILD_SAM) || defined(SS_TOOL_SFM) || defined(SS_BACKEND_VULKAN)
    draw_device_picker();
#endif
    ImGui::Separator();
    if (ui::Checkbox(msg::menu_show_log, &_show_log)) _layout_dirty = true;
    if (ui::Checkbox(msg::menu_show_settings, &_show_settings)) _layout_dirty = true;
    {
        bool native = _dialog.native_enabled();
        ImGui::BeginDisabled(!_dialog.native_available());
        if (ui::Checkbox(msg::menu_native_dialogs, &native)) {
            _dialog.use_native(native);
            _layout_dirty = true;
        }
        ImGui::EndDisabled();
        ui::help_on_hover_disabled(msg::native_dialogs_help);
    }
    if (ui::IconTextButton(msg::menu_reset_layout, Icon::Reset)) reset_panel_sizes();
    ImGui::Separator();
    ui::Text(i18n::msg::brand::product);
    ui::TextDisabled(msg::about_version, {SS_VERSION});
    ui::TextDisabled(i18n::msg::brand::about_line);
    ImGui::PopTextWrapPos();
}

float GuiApp::status_bar_height() const {
    return std::round(ImGui::GetFrameHeight() + px(8.0f));
}

void GuiApp::draw_status_bar() {
    const float h = status_bar_height();
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(px(12.0f), px(4.0f)));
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
