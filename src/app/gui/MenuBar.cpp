// The main menu bar and its language menu.

#include "app/gui/GuiApp.h"

#include "app/Version.h"
#include "app/gui/GuiAppShared.h"
#include "app/gui/ProgressView.h"
#include "app/gui/Ui.h"
#include "i18n/Locale.h"
#include "i18n/catalog/Brand.h"
#include "i18n/catalog/Gui.h"
#include "i18n/catalog/ModelExport.h"
#include "i18n/catalog/VolumeFit.h"

#include "imgui.h"

#include <cmath>
#include <cstdint>
#include <cstdio>

namespace i18n = spirula::i18n;
namespace msg = spirula::i18n::msg::gui;
namespace xmsg = spirula::i18n::msg::model_export;
namespace vmsg = spirula::i18n::msg::volume_fit;

namespace gui {

void GuiApp::draw_menu_bar() {
    if (!ImGui::BeginMenuBar()) return;
    // No mark or name here: the window's own title bar already carries both.
    if (ui::BeginMenu(msg::menu_file)) {
        if (ui::MenuItem(msg::menu_open_dataset, chord_label(ImGuiMod_Ctrl | ImGuiKey_O).c_str())) {
            open_pick(PickAction::OpenDataset, msg::menu_open_dataset.get(),
                      FileDialog::Mode::Folder);
        }
        if (ui::MenuItem(msg::resume_training, nullptr, false, !native_work_busy() && !training_busy()))
            open_pick(PickAction::ResumeRun, msg::resume_training.get(),
                      FileDialog::Mode::FileOrFolder, {".tar", ".ply"});
        ui::help_on_hover_disabled(msg::resume_training_help);
        if (ui::MenuItem(msg::menu_new_dataset, chord_label(ImGuiMod_Ctrl | ImGuiKey_N).c_str()))
            request_screen(Screen::NewDataset);
        if (ui::MenuItem(msg::menu_open_splat,
                         chord_label(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_O).c_str())) {
            open_pick(PickAction::SplatFile, msg::viewer_pick_file.get(),
                      FileDialog::Mode::File, kSplatExtensions);
        }
        if (ui::BeginMenu(msg::menu_open_recent, !_recent.items().empty())) {
            probe_recent();
            RecentItem go;
            bool picked = false;
            int shown = 0;
            for (const RecentItem& it : _recent.items()) {
                if (++shown > 15) break;
                ImGui::PushID(shown);
                const bool blocked = recent_blocked(it);
                if (ui::MenuItemRaw(recent_name(it).c_str(), recent_badge(it).get(), false,
                                    !blocked)) {
                    go = it;
                    picked = true;
                }
                if (blocked) ui::help_on_hover_disabled(msg::home_recon_busy);
                else ui::help_on_hover_raw(it.path.c_str());
                ImGui::PopID();
            }
            ImGui::EndMenu();
            if (picked) open_recent(go);
        }
        ImGui::Separator();
        const bool can_export = !export_source().empty();
        if (ui::MenuItem(xmsg::menu_export, nullptr, false, can_export)) open_export();
        if (can_export) ui::help_on_hover(xmsg::menu_export_help);
        else if (_screen == Screen::Viewer && _compare.edit_dirty()) ui::help_on_hover_disabled(xmsg::export_save_first);
        else ui::help_on_hover_disabled(xmsg::menu_export_none);
        const bool can_fit = !volume_fit_source().empty();
        if (ui::MenuItem(vmsg::menu, nullptr, false, can_fit && !_volume_fit.busy())) refit_volume();
        if (can_fit) ui::help_on_hover_disabled(vmsg::menu_help);
        else if (_screen == Screen::Viewer && _compare.edit_dirty()) ui::help_on_hover_disabled(xmsg::export_save_first);
        else ui::help_on_hover_disabled(vmsg::menu_none);
        ImGui::Separator();
        if (ui::MenuItem(msg::menu_batch)) request_screen(Screen::Batch);
        ImGui::Separator();
        if (ui::MenuItem(msg::menu_quit)) request_close();
        ImGui::EndMenu();
    }
    if (ui::BeginMenu(msg::menu_view)) {
        if (ui::MenuItem(msg::menu_show_log, chord_label(ImGuiMod_Ctrl | ImGuiKey_L).c_str(), &_show_log))
            _layout_dirty = true;
        if (ui::MenuItem(msg::menu_show_settings, nullptr, &_show_settings))
            _layout_dirty = true;
        if (ui::MenuItem(msg::menu_reset_layout)) reset_panel_sizes();
        ImGui::Separator();
        if (ui::BeginMenu(msg::menu_ui_size)) {
            const float cur = _scale.user();
            if (ui::MenuItem(msg::ui_size_auto, nullptr, cur <= 0.0f)) {
                _scale.set_user(0.0f);
                _layout_dirty = true;
            }
            ImGui::Separator();
            // Percentages, which are the same in every language.
            for (float f : {0.75f, 0.9f, 1.0f, 1.15f, 1.35f, 1.6f, 2.0f}) {
                char label[16];
                std::snprintf(label, sizeof label, "%d%%", (int)(f * 100.0f + 0.5f));
                if (ui::MenuItemRaw(label, std::fabs(cur - f) < 1e-3f)) {
                    _scale.set_user(f);
                    _layout_dirty = true;
                }
            }
            ImGui::EndMenu();
        }
        ImGui::Separator();
        {
            bool native = _dialog.native_enabled();
            ImGui::BeginDisabled(!_dialog.native_available());
            if (ui::MenuItem(msg::menu_native_dialogs, nullptr, &native)) {
                _dialog.use_native(native);
                _layout_dirty = true;
            }
            ImGui::EndDisabled();
            ui::help_on_hover_disabled(msg::native_dialogs_help);
        }
        ImGui::EndMenu();
    }
    draw_language_menu();
#if defined(SS_BUILD_SAM) || defined(SS_TOOL_SFM) || defined(SS_BACKEND_VULKAN)
    {
        // Native choice is reachable before previews and engine work.
        if (ui::BeginMenu(msg::primary_gpu)) {
            draw_device_picker(/*as_menu=*/true);
            ImGui::EndMenu();
        }
    }
#endif
    if (ui::BeginMenu(msg::menu_help)) {
        if (ui::MenuItem(msg::palette_title, chord_label(ImGuiMod_Ctrl | ImGuiKey_K).c_str()))
            _palette.open();
        if (ui::MenuItem(msg::shortcuts_title, "?")) _shortcuts_open = true;
        ImGui::Separator();
        if (ui::BeginMenu(msg::menu_about)) {
            ui::Text(spirula::i18n::msg::brand::product);
            ui::Text(msg::about_version, {spirula::kVersion});
            ui::TextDisabled(spirula::i18n::msg::brand::about_line);
            ui::TextDisabledRaw("github.com/harry7557558/spirulae-splat");
            ui::TextDisabled(msg::about_licenses);
            ImGui::EndMenu();
        }
        ImGui::EndMenu();
    }
    ImGui::EndMenuBar();
}

// Made for a user who cannot read the language on screen: an icon (文A) and
// native names, all renderable from the embedded subsets (Fonts.h). Below the
// list, an offer of the full face for text this program did not write.
void GuiApp::draw_language_menu() {
    const i18n::Lang before = i18n::current();
    const std::string title =
        std::string(SS_LANG_MENU_ICON " ") + i18n::native_name(before);
    if (!ui::BeginMenuRaw(ui::detail::label(title, msg::menu_language))) return;

    for (unsigned i = 0; i < i18n::kLangCount; i++) {
        const i18n::Lang l = i18n::Lang(i);
        if (ui::SelectableRaw(i18n::native_name(l), l == before) && l != before) {
            i18n::set_current(l);
            save_settings();
        }
    }

    if (_fonts.optional_face()) {
        ImGui::Separator();
        draw_font_offer(px(360.0f));
    }
    ImGui::EndMenu();
}

void GuiApp::draw_font_offer(float wrap) {
    const CjkFace* f = _fonts.optional_face();
    if (!f) return;
    ImGui::PushTextWrapPos(wrap);
    // The language's own name, not CjkFace::label -- that one is English
    // ("Korean"), which is the one word in this sentence a reader of a
    // Korean UI did not ask for.
    ui::TextDisabled(msg::font_needed,
                     {i18n::native_name(i18n::current()), human_bytes(f->bytes)});
    ImGui::PopTextWrapPos();
    if (!FontSet::fetch_enabled()) {
        ui::TextDisabled(msg::font_no_fetch);
    } else if (_font_download.state() == FileDownload::State::Running) {
        download_bar(_font_download, msg::font_downloading.get());
    } else {
        if (ui::Button(msg::font_download, ImVec2(px(340.0f), 0))) {
            _font_fetching = f;
            _font_download.start(PendingDownload{f->url, cjk_face_download_path(*f), f->bytes});
        }
        if (_font_download.state() == FileDownload::State::Failed)
            ui::TextColoredWrapped(kErr, msg::font_failed,
                                   {_font_download.status()});
    }
}

}  // namespace gui
