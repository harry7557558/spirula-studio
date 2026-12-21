#include "app/gui/OwnWeightsPicker.h"

#include "app/gui/Layout.h"
#include "app/gui/Ui.h"
#include "core/SettingsPath.h"
#include "core/ModelWeights.h"
#include "i18n/catalog/Dataset.h"
#include "i18n/catalog/ModelExport.h"
#include "i18n/catalog/Weights.h"

#include "imgui.h"

#include <chrono>
#include <filesystem>

namespace fs = std::filesystem;
namespace W = spirula::i18n::msg::weights;
namespace dmsg = spirula::i18n::msg::dataset;
using spirula::i18n::format;

namespace gui {

namespace {

std::string file_name(const std::string& path) { return fs::path(path).filename().string(); }

}  // namespace

void OwnWeightsPicker::choose(const std::string& id, OwnWeightsSwitch sw, std::function<void()> then) {
    if (busy() || !_open) return;
    _id = id;
    _switch = std::move(sw);
    _then = std::move(then);
    _have_result = false;
    _dialog_open = true;
    const std::string was = spirula::weights::remembered(id);
    const app::OwnModel* m = app::find_own_model(id);
    _open(format(W::dialog_title, {app::own_model_name(id)}),
          was.empty() ? std::string() : fs::path(was).parent_path().string(), m && m->folder);
}

void OwnWeightsPicker::picked(const std::string& path) {
    if (!_dialog_open) return;
    _dialog_open = false;
    if (path.empty()) {
        finish();
        return;
    }
    _path = path;
    _check = std::async(std::launch::async,
                        [id = _id, path] { return app::check_weights(id, path); });
}

std::vector<std::string> OwnWeightsPicker::drain_log() { return std::exchange(_log, {}); }

void OwnWeightsPicker::use(const std::string& id) {
    if (!app::remember_weights(id, _path, _result)) {
        _log.push_back(format(W::not_saved, {spirula::settings_path()}));
        finish();
        return;
    }
    if (_result.known.empty())
        _log.push_back(format(W::unknown_hash, {_path, app::own_model_name(id)}));
    _log.push_back(format(W::set_ok, {_path, app::own_model_name(id)}));
    if (id != _id && _switch.to) _switch.to(id);
    std::function<void()> then = std::move(_then);
    finish();
    if (then) then();
}

void OwnWeightsPicker::finish() {
    _id.clear();
    _path.clear();
    _switch = {};
    _then = nullptr;
    _have_result = false;
    _dialog_open = false;
    _check = {};
}

void OwnWeightsPicker::draw_row(const std::string& id, const OwnWeightsSwitch& sw) {
    const std::string path = app::own_weights_path(id);
    const char* name = app::own_model_name(id);
    ImGui::PushID(id.c_str());
    if (!path.empty()) {
        ui::TextColored(kOk, W::ready, {name, file_name(path)});
        if (ImGui::IsItemHovered()) ui::SetTooltipRaw(path);
        ImGui::SameLine();
        ImGui::BeginDisabled(busy());
        if (ui::SmallButton(W::change)) choose(id, sw);
        ImGui::EndDisabled();
    } else {
        ui::BeginCallout("##own_weights");
        ImGui::BeginDisabled(busy());
        if (ui::IconTextButton(W::choose, {name}, Icon::Folder, ui::Tone::Primary)) choose(id, sw);
        ImGui::EndDisabled();
        const std::string gone = spirula::weights::remembered(id);
        if (!gone.empty()) ui::TextColoredWrapped(kErr, W::file_gone, {gone});
        ui::TextDisabledWrapped(W::notice);
        ui::EndCallout();
    }
    ImGui::PopID();
}

bool OwnWeightsPicker::draw_chosen(const std::string& id, const OwnWeightsSwitch& sw) {
    const std::string path = app::own_weights_path(id);
    if (path.empty()) return false;
    ImGui::PushID(id.c_str());
    ui::TextColored(kOk, W::ready, {app::own_model_name(id), file_name(path)});
    if (ImGui::IsItemHovered()) ui::SetTooltipRaw(path);
    ImGui::SameLine();
    ImGui::BeginDisabled(busy());
    if (ui::SmallButton(W::change)) choose(id, sw);
    ImGui::SameLine();
    if (ui::SmallButton(W::use_download)) {
        if (!app::forget_weights(id)) _log.push_back(format(W::not_saved, {spirula::settings_path()}));
    }
    ui::help_on_hover(W::use_download_help);
    ImGui::EndDisabled();
    ImGui::PopID();
    return true;
}

void OwnWeightsPicker::draw_choose(const std::string& id, const OwnWeightsSwitch& sw,
                                   bool compact) {
    const app::OwnModel* m = app::find_own_model(id);
    const bool folder = m && m->folder;
    const char* name = app::own_model_name(id);
    ImGui::PushID(id.c_str());
    ImGui::BeginDisabled(busy());
    const bool clicked =
        compact ? ui::IconTextButton(folder ? W::use_folder : W::use_file, Icon::Folder)
                : ui::IconTextButton(folder ? W::choose_folder : W::choose, {name}, Icon::Folder);
    if (clicked) choose(id, sw);
    ImGui::EndDisabled();
    if (folder) ui::help_on_hover(W::choose_folder_help, {name});
    else ui::help_on_hover(W::use_file_help);
    ImGui::PopID();
    const std::string gone = spirula::weights::remembered(id);
    if (!gone.empty() && app::own_weights_path(id).empty())
        ui::TextColoredWrapped(kErr, W::file_gone, {gone});
}

void OwnWeightsPicker::draw_use_file(const std::vector<WeightsChoice>& choices) {
    if (choices.empty()) return;
    ImGui::PushID("##use_file");
    ImGui::BeginDisabled(busy());
    if (ui::SmallButton(W::use_file)) {
        if (choices.size() == 1) choose(choices[0].id, choices[0].sw);
        else ImGui::OpenPopup("##which");
    }
    ImGui::EndDisabled();
    ui::help_on_hover(W::use_file_help);
    if (ImGui::BeginPopup("##which")) {
        for (const WeightsChoice& c : choices)
            if (ui::SelectableRaw(app::own_model_name(c.id))) choose(c.id, c.sw);
        ImGui::EndPopup();
    }
    ImGui::PopID();
}

void OwnWeightsPicker::draw_modal() {
    if (_dialog_open && _is_open && !_is_open()) finish();   // cancelled
    if (!busy() || _dialog_open) return;
    if (!_have_result && _check.valid() &&
        _check.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        _result = _check.get();
        _have_result = true;
        // A published file for the model asked: nothing to ask the user.
        if (_result.fits(_id) && !_result.known.empty()) {
            use(_id);
            return;
        }
    }

    const std::string file = file_name(_path);
    const char* asked = app::own_model_name(_id);
    const std::string alt = _have_result && !_result.fits(_id) ? _result.alternative(_id) : "";
    const bool can_switch = !alt.empty() && _switch.can && _switch.can(alt) && _switch.to;
    const app::OwnModel* own = app::find_own_model(_id);
    const spirula::i18n::Msg& heading =
        !_have_result                ? W::dialog_title
        : _result.fits(_id)          ? W::unknown_title
        : can_switch                 ? W::switch_title
        : own && own->folder         ? W::bad_folder_title
                                     : W::bad_title;
    const std::string title = (_have_result ? std::string(heading.get())
                                            : format(W::dialog_title, {asked})) +
                              "###own_weights";
    ImGui::OpenPopup(title.c_str());
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(px(kModalWrapW + 2.0f * kSpaceXxl), 0), ImGuiCond_Always);
    if (!ui::BeginPopupModalRaw(title.c_str(), nullptr, ImGuiWindowFlags_AlwaysAutoResize))
        return;
    ImGui::PushTextWrapPos(ImGui::GetContentRegionAvail().x);
    const ImVec2 button(px(kModalButtonW), 0);

    if (!_have_result) {
        ui::Text(W::checking, {file});
    } else if (_result.fits(_id)) {
        ui::TextColored(kWarn, W::unknown_hash, {file, asked});
        ImGui::Spacing();
        ui::TextDisabled(app::downloads(_id) ? W::notice_file : W::notice);
        ImGui::Spacing();
        if (ui::Button(W::use_anyway, button)) {
            ImGui::CloseCurrentPopup();
            use(_id);
        }
        ImGui::SameLine();
        if (ui::Button(dmsg::cancel, button)) {
            ImGui::CloseCurrentPopup();
            finish();
        }
    } else if (can_switch) {
        const char* other = app::own_model_name(alt);
        ui::Text(W::holds_other, {file, other, asked});
        if (_result.known.empty()) ui::TextColored(kWarn, W::unknown_hash, {file, other});
        ImGui::Spacing();
        ui::TextDisabled(app::downloads(alt) ? W::notice_file : W::notice);
        ImGui::Spacing();
        if (ui::Button(W::switch_to, {other})) {
            ImGui::CloseCurrentPopup();
            use(alt);
        }
        ImGui::SameLine();
        if (ui::Button(dmsg::cancel, button)) {
            ImGui::CloseCurrentPopup();
            finish();
        }
    } else {
        if (!_result.serves.empty())
            ui::Text(W::holds_other, {file, app::own_model_name(_result.serves[0]), asked});
        else
            ui::Text(W::cannot_use, {file, asked, _result.what});
        ImGui::Spacing();
        if (ui::Button(spirula::i18n::msg::model_export::close, button)) {
            ImGui::CloseCurrentPopup();
            finish();
        }
    }
    ImGui::PopTextWrapPos();
    ImGui::EndPopup();
}

}  // namespace gui
