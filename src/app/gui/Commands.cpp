// The command palette's entries, the window-wide keyboard shortcuts, and the
// list of them that "?" opens.

#include "app/gui/GuiApp.h"

#include "app/gui/GuiAppShared.h"
#include "app/gui/Ui.h"
#include "i18n/catalog/Dataset.h"
#include "i18n/catalog/Gui.h"
#include "i18n/catalog/ModelExport.h"
#include "i18n/catalog/VolumeFit.h"

#include "imgui.h"

#include <algorithm>
#include <utility>

namespace i18n = spirula::i18n;
namespace msg = spirula::i18n::msg::gui;
namespace xmsg = spirula::i18n::msg::model_export;
namespace vmsg = spirula::i18n::msg::volume_fit;
namespace dmsg = spirula::i18n::msg::dataset;

namespace gui {

namespace {

constexpr ImGuiKeyChord kPalette = ImGuiMod_Ctrl | ImGuiKey_K;
constexpr ImGuiKeyChord kSettings = ImGuiMod_Ctrl | ImGuiKey_Comma;
constexpr ImGuiKeyChord kNewDataset = ImGuiMod_Ctrl | ImGuiKey_N;
constexpr ImGuiKeyChord kOpenDataset = ImGuiMod_Ctrl | ImGuiKey_O;
constexpr ImGuiKeyChord kOpenModel = ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_O;
constexpr ImGuiKeyChord kLog = ImGuiMod_Ctrl | ImGuiKey_L;
constexpr ImGuiKeyChord kBack = ImGuiMod_Alt | ImGuiKey_LeftArrow;

ImGuiKeyChord workspace_chord(size_t i) { return ImGuiMod_Ctrl | ImGuiKey(ImGuiKey_1 + (int)i); }

std::string english(const i18n::Msg& m) { return m.in(i18n::Lang::en); }

}  // namespace

void GuiApp::handle_shortcuts() {
    if (ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) return;
    // A field being typed in applies its text only when it lets go, which a
    // screen change would skip; a native picker's answer is for its own pick.
    if (ImGui::GetIO().WantTextInput || ImGui::IsAnyItemActive() || _dialog.is_open()) return;
    const ImGuiInputFlags g = ImGuiInputFlags_RouteGlobal;
    if (ImGui::Shortcut(kPalette, g)) _palette.open();
    if (ImGui::Shortcut(kSettings, g)) _open_settings = true;
    const std::vector<WorkspaceDef>& ws = workspaces();
    // Over a viewport with saved views, Ctrl+1..5 are its own.
    const bool view_keys = ViewportPanel::view_keys_live();
    for (size_t i = 0; i < ws.size(); i++)
        if (!(view_keys && (int)i < kNumViews) && ImGui::Shortcut(workspace_chord(i), g) &&
            !workspace_blocked(ws[i].screen))
            open_workspace(ws[i].screen);
    if (ImGui::Shortcut(kNewDataset, g) && !workspace_blocked(Screen::NewDataset))
        request_screen(Screen::NewDataset);
    if (ImGui::Shortcut(kOpenDataset, g))
        open_pick(PickAction::OpenDataset, msg::menu_open_dataset.get(), FileDialog::Mode::Folder);
    if (ImGui::Shortcut(kOpenModel, g))
        open_pick(PickAction::SplatFile, msg::viewer_pick_file.get(), FileDialog::Mode::File, kSplatExtensions);
    if (ImGui::Shortcut(kLog, g)) {
        _show_log = !_show_log;
        _layout_dirty = true;
    }

    // Bare keys. The mask editors pan with Space held.
    const ImGuiIO& io = ImGui::GetIO();
    bool help = ImGui::Shortcut(ImGuiKey_F1, g);
    for (ImWchar c : io.InputQueueCharacters) help |= c == '?';
    if (help) _shortcuts_open = true;
    if (_runner.phase() == TrainRunner::Phase::Training && !_mask_editor.is_open() &&
        !_segment.is_open() && ImGui::Shortcut(ImGuiKey_Space, g))
        _runner.set_paused(!_runner.paused());
}

void GuiApp::reset_panel_sizes() {
    _panel_w = kDefaultPanelW;
    _edit_panel_w = kEditPanelW;
    _log_h = kDefaultLogH;
    _show_log = _show_settings = true;
    _layout_dirty = true;
}

std::vector<PaletteEntry> GuiApp::palette_entries() {
    std::vector<PaletteEntry> out;
    auto add = [&](const i18n::Msg& m, Icon icon, ImGuiKeyChord chord, std::function<void()> run,
                   bool enabled = true) -> PaletteEntry& {
        PaletteEntry e;
        e.name = m.get();
        e.also = english(m);
        e.icon = icon;
        e.chord = chord;
        e.enabled = enabled;
        e.run = std::move(run);
        out.push_back(std::move(e));
        return out.back();
    };

    const std::vector<WorkspaceDef>& ws = workspaces();
    for (size_t i = 0; i < ws.size(); i++) {
        const WorkspaceDef& w = ws[i];
        PaletteEntry e;
        e.name = i18n::format(msg::palette_go_to, {w.name->get()});
        e.also = i18n::format(english(msg::palette_go_to).c_str(), {english(*w.name)});
        e.icon = w.icon;
        e.chord = workspace_chord(i);
        e.enabled = !workspace_blocked(w.screen);
        e.run = [this, s = w.screen] { open_workspace(s); };
        out.push_back(std::move(e));
    }
    add(msg::menu_new_dataset, Icon::Plus, kNewDataset, [this] { request_screen(Screen::NewDataset); });
    add(msg::menu_open_dataset, Icon::Folder, kOpenDataset, [this] {
        open_pick(PickAction::OpenDataset, msg::menu_open_dataset.get(), FileDialog::Mode::Folder);
    });
    add(msg::menu_open_splat, Icon::Viewer, kOpenModel, [this] {
        open_pick(PickAction::SplatFile, msg::viewer_pick_file.get(), FileDialog::Mode::File, kSplatExtensions);
    });
    add(xmsg::menu_export, Icon::Upload, 0, [this] { open_export(); }, !export_source().empty());
    add(vmsg::menu, Icon::Viewer, 0, [this] { refit_volume(); }, !volume_fit_source().empty() && !_volume_fit.busy());
    add(msg::resume_training, Icon::Resume, 0, [this] {
        open_pick(PickAction::ResumeRun, msg::resume_training.get(), FileDialog::Mode::FileOrFolder,
                  {".tar", ".ply"});
    }, !native_work_busy() && !training_busy());
    add(msg::shortcut_pause, _runner.paused() ? Icon::Play : Icon::Pause, ImGuiKey_Space,
        [this] { _runner.set_paused(!_runner.paused()); },
        _runner.phase() == TrainRunner::Phase::Training);
    add(msg::menu_batch, Icon::Batch, 0, [this] { request_screen(Screen::Batch); });
    add(dmsg::section_settings, Icon::Settings, kSettings, [this] { _open_settings = true; });
    add(msg::menu_show_log, Icon::Terminal, kLog, [this] {
        _show_log = !_show_log;
        _layout_dirty = true;
    }).checked = _show_log;
    add(msg::menu_show_settings, Icon::Layers, 0, [this] {
        _show_settings = !_show_settings;
        _layout_dirty = true;
    }).checked = _show_settings;
    add(msg::menu_reset_layout, Icon::Reset, 0, [this] { reset_panel_sizes(); });
    add(msg::menu_native_dialogs, Icon::Folder, 0, [this] {
        _dialog.use_native(!_dialog.native_enabled());
        _layout_dirty = true;
    }, _dialog.native_available()).checked = _dialog.native_enabled();
    add(msg::shortcuts_title, Icon::Help, 0, [this] { _shortcuts_open = true; });
    add(msg::menu_quit, Icon::Close, 0, [this] { request_close(); });

    probe_recent();
    for (const RecentItem& it : _recent.items()) {
        PaletteEntry e;
        e.name = recent_name(it);
        e.also = it.path;
        e.note = recent_badge(it).get();
        e.icon = recent_icon(it);
        e.enabled = !recent_blocked(it);
        e.recent = true;
        e.run = [this, it] { open_recent(it); };
        out.push_back(std::move(e));
    }
    return out;
}

void GuiApp::draw_shortcuts_help() {
    if (std::exchange(_shortcuts_open, false)) ui::OpenPopup(msg::shortcuts_title);
    bool open = true;
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing,
                            ImVec2(0.5f, 0.5f));
    if (!ui::BeginPopupModal(msg::shortcuts_title, &open,
                             ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings))
        return;
    draw_shortcut_table();
    if (!open || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

void GuiApp::draw_shortcut_table() {
    struct Row {
        std::string what;
        ImGuiKeyChord chord;
        const char* raw;   // a key ImGui cannot name as a chord: "?"
    };
    std::vector<Row> rows = {
        {msg::palette_title.get(), kPalette, nullptr},
        {msg::shortcuts_title.get(), 0, "?"},
        {dmsg::section_settings.get(), kSettings, nullptr},
    };
    const std::vector<WorkspaceDef>& ws = workspaces();
    for (size_t i = 0; i < ws.size(); i++)
        rows.push_back({i18n::format(msg::palette_go_to, {ws[i].name->get()}), workspace_chord(i), nullptr});
    rows.push_back({msg::shortcut_back.get(), kBack, nullptr});
    rows.push_back({msg::menu_new_dataset.get(), kNewDataset, nullptr});
    rows.push_back({msg::menu_open_dataset.get(), kOpenDataset, nullptr});
    rows.push_back({msg::menu_open_splat.get(), kOpenModel, nullptr});
    rows.push_back({msg::menu_show_log.get(), kLog, nullptr});
    rows.push_back({msg::shortcut_pause.get(), ImGuiKey_Space, nullptr});
    static const spirula::i18n::Msg* kNavKeys[] = {
        &msg::nav_turntable, &msg::nav_trackball, &msg::nav_first_person, &msg::nav_free_fly};
    for (int i = 0; i < 4; i++)
        rows.push_back({kNavKeys[i]->get(), ImGuiMod_Alt | (ImGuiKey)(ImGuiKey_1 + i), nullptr});

    float key_w = 0.0f;
    for (const Row& r : rows)
        key_w = std::max(key_w, ui::KeyCapSize(r.raw ? r.raw : chord_label(r.chord).c_str()).x);
    if (ImGui::BeginTable("##keys", 2, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_RowBg)) {
        ui::TableSetupColumnRaw("##what", ImGuiTableColumnFlags_WidthStretch);
        ui::TableSetupColumnRaw("##key", ImGuiTableColumnFlags_WidthFixed, key_w);
        for (const Row& r : rows) {
            ImGui::TableNextRow(0, ImGui::GetFrameHeight() + px(kSpaceXs));
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ui::TextRaw(r.what.c_str());
            ImGui::TableNextColumn();
            const std::string cap = r.raw ? std::string(r.raw) : chord_label(r.chord);
            const ImVec2 cs = ui::KeyCapSize(cap.c_str());
            // Right-aligned, so the keys line up on their right edges.
            ImGui::SetCursorPos(ImVec2(ImGui::GetCursorPosX() + key_w - cs.x,
                                       ImGui::GetCursorPosY() + 0.5f * (ImGui::GetFrameHeight() - cs.y)));
            ui::KeyCapRaw(cap.c_str());
        }
        ImGui::EndTable();
    }
    ImGui::Spacing();
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + px(kModalWrapW));
    ui::TextDisabled(msg::shortcuts_tools_note);
    ImGui::PopTextWrapPos();
}

}  // namespace gui
