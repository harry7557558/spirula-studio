// ExportDialog.cpp -- see ExportDialog.h.

#include "app/gui/ExportDialog.h"

#include "app/gui/Icons.h"
#include "app/gui/Layout.h"
#include "app/gui/Ui.h"
#include "i18n/catalog/Dataset.h"
#include "i18n/catalog/Gui.h"
#include "i18n/catalog/ModelExport.h"

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <utility>

namespace fs = std::filesystem;
namespace M = spirula::i18n::msg::model_export;
namespace dmsg = spirula::i18n::msg::dataset;
namespace msg = spirula::i18n::msg::gui;
using spirula::SplatFormat;

namespace gui {
namespace {

constexpr SplatFormat kFormats[] = {SplatFormat::Ply, SplatFormat::CompressedPly, SplatFormat::Spz,
                                    SplatFormat::Glb, SplatFormat::Sog, SplatFormat::Usd};
constexpr const char* kExtensions[] = {".ply", ".compressed.ply", ".spz", ".glb", ".sog", ".usdz"};
constexpr const char* kUsdExtensions[] = {".usdz", ".usdc"};

// A name without the splat extension it may carry.
std::string bare_name(const fs::path& p) {
    std::string name = p.filename().string();
    if (name == "meta.json" || name == "splat.ply") return p.parent_path().filename().string();
    for (const char* ext : {".compressed.ply", ".ply", ".spz", ".glb", ".sog", ".usdz", ".usdc", ".usd"}) {
        const std::string e = ext;
        if (name.size() > e.size() && name.compare(name.size() - e.size(), e.size(), e) == 0)
            return name.substr(0, name.size() - e.size());
    }
    return p.stem().string();
}

}  // namespace

void ExportDialog::open(const std::string& source) {
    if (_busy) {
        _want_open = true;
        return;
    }
    _source = source;
    _info.reset();
    _inspect_error.clear();
    _output.clear();
    _output_auto = true;
    {
        std::lock_guard<std::mutex> lk(_mu);
        _result.clear();
        _error.clear();
        _close = false;
    }
    _inspecting = std::async(std::launch::async, [source] { return app::inspect_export_source(source); });
    _want_open = true;
}

void ExportDialog::picked(const std::string& path) {
    if (!path.empty()) {
        _output = path;
        _output_auto = false;
        follow_name();
    }
    follow_format();
}

const char* ExportDialog::extension() const {
    return kFormats[_format] == SplatFormat::Usd ? kUsdExtensions[_usd] : kExtensions[_format];
}

// A USD name says which file type it is; a .usd is written as a .usdc is.
void ExportDialog::follow_name() {
    if (spirula::splat_format_for_name(_output) != SplatFormat::Usd) return;
    std::string ext = fs::u8path(_output).extension().u8string();
    for (char& c : ext) c = char(std::tolower((unsigned char)c));
    _usd = ext == ".usdz" ? 0 : 1;
}

// The output's extension follows the format; a SOG may also be a meta.json.
void ExportDialog::follow_format(bool rename) {
    if (!_info) return;
    {
        std::lock_guard<std::mutex> lk(_mu);
        _result.clear();
        _error.clear();
        _close = false;
    }
    const SplatFormat f = kFormats[_format];
    if (!rename && !_output_auto && spirula::splat_format_for_name(_output) == f) return;
    fs::path at = fs::u8path(_output);
    std::string name;
    if (_output_auto || _output.empty()) {
        // Beside the model: a run's file is named after the run.
        const fs::path file = fs::u8path(_info->file);
        const bool in_run = file.parent_path().extension() == ".ckpt" || file.filename() == "splat.ply";
        at = in_run ? fs::u8path(_info->run_dir) / "x" : file;
        name = in_run ? fs::u8path(_info->run_dir).filename().string() : bare_name(file);
    } else {
        name = bare_name(at);
    }
    _output = (at.parent_path() / fs::u8path(name + extension())).u8string();
    if (!app::export_output_refusal(*_info, _output).empty())
        _output = (at.parent_path() / fs::u8path(name + "_export" + extension())).u8string();
}

app::ExportOptions ExportDialog::options() const {
    app::ExportOptions o;
    o.output = _output;
    o.y_up = _frame == 0 ? -1 : _frame == 1 ? 1 : 0;
    o.sh_degree = _sh == 0 ? -1 : _sh - 1;
    o.spz_version = _spz == 0 ? 4 : 3;
    o.sog_version = _sog == 0 ? 2 : 3;
    o.disc_thickness = _disc;
    return o;
}

std::optional<ExportDialog::Finished> ExportDialog::take_finished() {
    std::lock_guard<std::mutex> lk(_mu);
    if (_finished && !_finished->ok && _shown) _finished.reset();
    return std::exchange(_finished, std::nullopt);
}

void ExportDialog::start() {
    if (_worker.joinable()) _worker.join();
    const app::ExportOptions o = options();
    {
        std::lock_guard<std::mutex> lk(_mu);
        _result.clear();
        _error.clear();
        _close = false;
    }
    _cancel = false;
    _progress = 0.0f;
    _busy = true;
    _worker = std::thread([this, source = *_info, o] {
        try {
            const app::ExportResult r = app::export_model(
                source, o, [this](double f) { _progress = float(f); }, [this] { return _cancel.load(); });
            const std::string done = spirula::i18n::format(
                M::saved, {o.output, spirula::splat_format_name(r.format), (long long)r.splats});
            std::lock_guard<std::mutex> lk(_mu);
            _result = done;
            _finished = Finished{true, o.output, done};
            _close = true;
        } catch (const std::exception& e) {
            std::lock_guard<std::mutex> lk(_mu);
            _error = e.what();
            if (!_cancel.load()) _finished = Finished{false, o.output, e.what()};
        }
        _busy = false;
    });
}

void ExportDialog::stop() {
    _cancel = true;
    if (_worker.joinable()) _worker.join();
    if (_inspecting.valid()) _inspecting.wait();
}

void ExportDialog::draw(bool picker_open, const Pick& pick) {
    if (_reopen && !picker_open) {
        _reopen = false;
        _want_open = true;
    }
    if (_want_open && !picker_open) {
        ui::OpenPopup(M::export_title);
        _want_open = false;
        _shown = true;
    }
    if (!_shown) return;
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (!ui::BeginPopupModal(M::export_title, nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
        _shown = false;
        return;
    }
    if (_inspecting.valid() && _inspecting.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        try {
            _info = _inspecting.get();
            _sh = 0;
            follow_format();
        } catch (const std::exception& e) {
            _inspect_error = e.what();
        }
    }
    const bool running = _busy.load();
    {
        std::lock_guard<std::mutex> lk(_mu);
        if (!running && std::exchange(_close, false)) {
            _shown = false;
            ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
            return;
        }
    }
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + px(kModalWrapW));
    ui::TextDisabledRaw(_info ? _info->file : _source);
    ImGui::Spacing();

    std::string refusal;
    if (!_info) {
        if (_inspect_error.empty()) ui::TextDisabled(M::inspecting);
        else ui::TextColoredRaw(kErr, _inspect_error);
    } else {
        ImGui::BeginDisabled(running);
        ImGui::SetNextItemWidth(px(kFieldW));
        if (ui::ComboWithHelp(M::format_label, &_format, M::format_help,
                              {{M::fmt_ply, M::fmt_ply_help},
                               {M::fmt_compressed, M::fmt_compressed_help},
                               {M::fmt_spz, M::fmt_spz_help},
                               {M::fmt_glb, M::fmt_glb_help},
                               {M::fmt_sog, M::fmt_sog_help},
                               {M::fmt_usd, M::fmt_usd_help}}))
            follow_format();
        ImGui::SetNextItemWidth(px(kFieldW));
        ui::ComboWithHelp(M::frame_label, &_frame, M::frame_help,
                          {{M::frame_source, M::frame_source_help},
                           {M::frame_y_up, M::frame_y_up_help},
                           {M::frame_native, M::frame_native_help}});
        const int degree = _info->info.sh_degree;
        const std::string all = spirula::i18n::format(M::sh_all, {degree});
        const std::string shown = _sh == 0 ? all : std::to_string(_sh - 1);
        ImGui::SetNextItemWidth(px(kFieldW));
        if (ui::BeginCombo(M::sh_label, shown.c_str())) {
            if (ui::SelectableRaw(all, _sh == 0)) _sh = 0;
            for (int d = 0; d < degree; ++d)
                if (ui::SelectableRaw(std::to_string(d), _sh == d + 1)) _sh = d + 1;
            ImGui::EndCombo();
        } else {
            ui::help_on_hover(M::sh_help);
        }
        // The default first.
        auto version = [](const spirula::i18n::Msg& label, const spirula::i18n::Msg& help, int* at,
                          const char* first, const char* second) {
            const char* versions[] = {first, second};
            const int before = *at;
            ImGui::SetNextItemWidth(px(kFieldW));
            if (ui::BeginCombo(label, versions[*at])) {
                for (int v = 0; v < 2; ++v)
                    if (ui::SelectableRaw(versions[v], *at == v)) *at = v;
                ImGui::EndCombo();
            } else {
                ui::help_on_hover(help);
            }
            return *at != before;
        };
        if (kFormats[_format] == SplatFormat::Spz) version(M::spz_label, M::spz_help, &_spz, "4", "3");
        if (kFormats[_format] == SplatFormat::Sog) version(M::sog_label, M::sog_help, &_sog, "2", "3");
        if (kFormats[_format] == SplatFormat::Usd &&
            version(M::usd_label, M::usd_help, &_usd, kUsdExtensions[0], kUsdExtensions[1]))
            follow_format(true);
        if (_info->primitive == "2dgs" && app::export_primitive(*_info, kFormats[_format]) != "2dgs") {
            ImGui::SetNextItemWidth(px(kFieldW));
            if (ui::InputFloat(M::disc_label, &_disc, 0.0f, 0.0f, "%.3g")) _disc = std::clamp(_disc, 0.001f, 1.0f);
            ui::help_on_hover(M::disc_help);
        }
        form_label(M::output_label.get());
        ImGui::SetNextItemWidth(px(kPathFieldW));
        if (ui::InputTextRaw("##export_output", &_output)) {
            _output_auto = false;
            follow_name();
        }
        ui::help_on_hover(M::output_help);
        ImGui::SameLine();
        ImGui::PushID("export_browse");
        const bool browse = ui::IconTextButton(dmsg::browse, Icon::Folder);
        ImGui::PopID();
        ImGui::EndDisabled();
        if (browse) {
            const fs::path at = fs::u8path(_output);
            pick(extension(), at.parent_path().u8string(), at.filename().u8string());
            _shown = false;
            _reopen = true;
            ImGui::PopTextWrapPos();
            ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
            return;
        }

        const SplatFormat f = kFormats[_format];
        const app::ExportOptions o = options();
        refusal = app::export_refusal(*_info, f, o);
        if (refusal.empty() && spirula::splat_format_for_name(_output) != f)
            refusal = spirula::i18n::format(M::err_format, {_output});
        if (refusal.empty()) refusal = app::export_output_refusal(*_info, _output);
        ImGui::Spacing();
        if (!refusal.empty()) {
            ui::TextColoredRaw(kErr, refusal);
        } else {
            for (const std::string& w : app::export_warnings(*_info, f, o)) ui::TextColoredRaw(kWarn, w);
        }
        if (running) {
            char pct[16];
            std::snprintf(pct, sizeof pct, "%d%%", int(_progress.load() * 100.0f + 0.5f));
            ui::ProgressBarRaw(_progress.load(), ImVec2(-FLT_MIN, 0), pct);
        }
        std::lock_guard<std::mutex> lk(_mu);
        if (!_error.empty()) ui::TextColoredRaw(kErr, _error);
        if (!_result.empty()) ui::TextColoredRaw(kOk, _result);
    }
    ImGui::PopTextWrapPos();
    ImGui::Spacing();

    if (running) {
        if (ui::Button(msg::cancel, ImVec2(px(kModalButtonW), 0))) _cancel = true;
    } else {
        ImGui::BeginDisabled(!_info || !refusal.empty() || _output.empty());
        if (ui::Button(M::export_button, ImVec2(px(kModalButtonW), 0))) start();
        ImGui::EndDisabled();
    }
    // Closed while running, the export carries on: Activity lists it and a note says when it ends.
    ImGui::SameLine();
    if (ui::Button(M::close, ImVec2(px(kModalButtonW), 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        _shown = false;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

}  // namespace gui
