// Notes in the corner when work ends, and the status bar's Activity list of
// what is running and what has ended.

#include "app/gui/GuiApp.h"

#include "app/gui/Subprocess.h"
#include "app/gui/Ui.h"
#include "i18n/catalog/Dataset.h"
#include "i18n/catalog/Gui.h"
#include "i18n/catalog/ModelExport.h"
#include "i18n/catalog/VolumeFit.h"
#include "i18n/catalog/Render.h"

#include "imgui.h"

#include <algorithm>
#include <filesystem>
#include <optional>

namespace fs = std::filesystem;
namespace i18n = spirula::i18n;
namespace msg = spirula::i18n::msg::gui;
namespace dmsg = spirula::i18n::msg::dataset;
namespace rmsg = spirula::i18n::msg::render;
namespace xmsg = spirula::i18n::msg::model_export;
namespace vmsg = spirula::i18n::msg::volume_fit;

namespace gui {

namespace {

std::string leaf(const std::string& path) {
    const std::string l = fs::u8path(path).filename().u8string();
    return l.empty() ? path : l;
}

}  // namespace

bool GuiApp::toasts_quiet() const {
    return _batch_active || ImGui::GetTime() < _batch_quiet_until;
}

void GuiApp::poll_toasts() {
    // A dataset run ending: clear stale folder overrides and notify.
    const bool busy = dataset_busy();
    if (_toast_dataset_busy && !busy) {
        auto report = [&](auto& runner) {
            using State = typename std::decay_t<decltype(runner)>::State;
            if (runner.state() == State::Done) {
                const std::string dir = runner.dataset_dir();
                forget_dataset_folders(dir);
                const std::string cloud = _dataset_run_builtin ? _sfm.made_cloud() : std::string();
                const auto [placed, total] = _sfm.cloud_scans();
                if (!toasts_quiet())
                    _toasts.push(Toasts::Kind::Done,
                                 cloud.empty() ? i18n::format(dmsg::done_at, {leaf(dir)})
                                 : placed < total ? i18n::format(dmsg::cloud_partial_at, {leaf(cloud), placed, total})
                                               : i18n::format(dmsg::cloud_done_at, {leaf(cloud)}),
                                 dir, [this] { request_screen(Screen::NewDataset); }, dir);
            } else if (runner.state() == State::Failed && !toasts_quiet()) {
                _toasts.push(Toasts::Kind::Error,
                             i18n::format(dmsg::failed, {runner.error()}), {},
                             [this] { request_screen(Screen::NewDataset); });
            }
        };
        if (_dataset_run_builtin) report(_sfm);
        else report(_colmap);
    }
    _toast_dataset_busy = busy;

    const MeshRunner::State ms = _mesh.state();
    if ((ms == MeshRunner::State::Done || ms == MeshRunner::State::Failed) &&
        _mesh.run_id() != _toast_mesh_run) {
        _toast_mesh_run = _mesh.run_id();
        if (!toasts_quiet()) {
            auto open = [this] { request_screen(Screen::Mesh); };
            if (ms == MeshRunner::State::Done)
                _toasts.push(Toasts::Kind::Done,
                             i18n::format(msg::mesh_done, {(long long)_mesh.num_verts(),
                                                           (long long)_mesh.num_faces()}),
                             _mesh.output_path(), open, _mesh.output_path());
            else
                _toasts.push(Toasts::Kind::Error, msg::mesh_failed.get(), _mesh.error(), open);
        }
    }

    render::RenderSession::ExportEnd end;
    if (_compare.render().take_export_end(end)) {
        if (end.ok)
            _toasts.push(Toasts::Kind::Done, i18n::format(rmsg::render_saved, {leaf(end.text)}),
                         end.text, [p = end.text] { show_in_folder(p); }, end.text);
        else
            _toasts.push(Toasts::Kind::Error, i18n::format(rmsg::render_failed, {end.text}), {},
                         [this] { request_screen(Screen::Viewer); });
    }

    if (std::optional<ExportDialog::Finished> done = _export.take_finished()) {
        if (done->ok)
            _toasts.push(Toasts::Kind::Done, i18n::format(xmsg::toast_done, {leaf(done->output)}), done->output,
                         [p = done->output] { show_in_folder(p); }, done->output);
        else
            _toasts.push(Toasts::Kind::Error, xmsg::toast_failed.get(), done->message, [this] { _export.show(); });
    }
}

void GuiApp::draw_activity_popup() {
    const float w = px(400.0f);
    ImGui::Dummy(ImVec2(w, 0.0f));
    ui::PushBold();
    ui::Text(msg::activity_title);
    ImGui::PopFont();
    ImGui::Spacing();

    // One line: an icon, the words, on the right a time or a bar, and past
    // them a button to the folder of what it made. A click goes to its screen.
    auto row = [&](int id, Icon icon, ImVec4 tint, const std::string& title,
                   const std::string& detail, const char* right, float fraction,
                   const std::function<void()>& go, const std::string& path = {}) {
        ImGui::PushID(id);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float is = std::round(ImGui::GetFontSize() * 1.1f);
        const float lh = ImGui::GetTextLineHeight();
        const float pad = px(kSpaceS);
        const float folder = path.empty() ? 0.0f : ImGui::GetFrameHeight();
        const float rw = w - (folder > 0.0f ? folder + pad : 0.0f);
        const float right_w = right ? ImGui::CalcTextSize(right).x + px(kSpaceS) : 0.0f;
        const float text_w = rw - is - 3.0f * pad - right_w;
        const float rows = (detail.empty() ? 1.0f : 2.0f) + (fraction >= 0.0f ? 0.6f : 0.0f);
        const float h = rows * lh + 2.0f * pad;
        ui::InvisibleButtonRaw("##act", ImVec2(rw, h));
        const bool hot = go && ImGui::IsItemHovered();
        if (hot) {
            dl->AddRectFilled(p, ImVec2(p.x + rw, p.y + h), ImGui::GetColorU32(kRaisedBg), corner_px(8.0f));
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        }
        if (go && ImGui::IsItemClicked()) {
            go();
            ImGui::CloseCurrentPopup();
        }
        if (folder > 0.0f) {
            ImGui::SameLine(0.0f, pad);
            ImGui::SetCursorScreenPos(ImVec2(p.x + rw + pad, p.y + 0.5f * (h - folder)));
            if (ui::IconButton(msg::home_recent_show, Icon::Folder, ui::Tone::Ghost, folder)) {
                show_in_folder(path);
                ImGui::CloseCurrentPopup();
            }
        }
        draw_icon(dl, icon, ImVec2(p.x + pad, p.y + pad + 0.5f * (lh - is)), is, ImGui::GetColorU32(tint));
        const float x = p.x + is + 2.0f * pad;
        float y = p.y + pad;
        dl->AddText(ImVec2(x, y), ImGui::GetColorU32(kText), elide_middle(title, text_w).c_str());
        if (right)
            dl->AddText(ImVec2(p.x + rw - pad - ImGui::CalcTextSize(right).x, y),
                        ImGui::GetColorU32(kTextHint), right);
        y += lh;
        if (!detail.empty()) {
            dl->AddText(ImVec2(x, y), ImGui::GetColorU32(kTextHint),
                        elide_middle(detail, text_w + right_w).c_str());
            y += lh;
        }
        if (fraction >= 0.0f) {
            const float bw = rw - (x - p.x) - pad, bh = px(4.0f), by = y + 0.3f * lh - 0.5f * bh;
            const float r = corner_r(0.5f * bh);
            dl->AddRectFilled(ImVec2(x, by), ImVec2(x + bw, by + bh), ImGui::GetColorU32(kFieldBg), r);
            ui::detail::spectrum_fill(dl, ImVec2(x, by), ImVec2(x + bw, by + bh), x,
                                      x + bw * std::clamp(fraction, 0.0f, 1.0f), r);
        }
        ImGui::PopID();
    };

    int id = 0;
    bool any = false;
    if (training_busy()) {
        any = true;
        const spirula::TrainerProgress p = _runner.latest_progress();
        const bool stepping = _runner.phase() == TrainRunner::Phase::Training && p.total_steps > 0;
        const std::string step =
            stepping ? i18n::format(msg::status_step, {p.step + 1, p.total_steps,
                                                       (int)(_train_clock.fraction() * 100.0f)})
                     : std::string();
        row(id++, Icon::Train, kAccentText, msg::screen_training.get(), step, nullptr,
            stepping ? _train_clock.fraction() : -1.0f, [this] { request_screen(Screen::Train); });
    }
    for (const i18n::Msg* m : running_work()) {
        any = true;
        Icon icon = Icon::Clock;
        std::function<void()> go;
        float f = -1.0f;
        if (m == &msg::work_dataset) icon = Icon::Dataset, go = [this] { request_screen(Screen::NewDataset); };
        else if (m == &msg::work_meshing) {
            icon = Icon::Mesh, go = [this] { request_screen(Screen::Mesh); };
            f = _mesh.clock().fraction();
        } else if (m == &msg::work_batch || m == &msg::work_merge) {
            icon = Icon::Batch, go = [this] { request_screen(Screen::Batch); };
        } else if (m == &msg::work_render) {
            icon = Icon::Film, go = [this] { request_screen(Screen::Viewer); };
        } else if (m == &msg::work_edit) {
            icon = Icon::Pencil, go = [this] { request_screen(Screen::Viewer); };
        } else if (m == &xmsg::work_export) {
            icon = Icon::Upload, go = [this] { _export.show(); };
            f = _export.progress();
        } else if (m == &vmsg::work) {
            icon = Icon::Viewer, go = [this] { request_screen(Screen::Viewer); };
        } else if (m == &msg::work_download) {
            icon = Icon::Download;
            // A font for a language comes from Settings; any other download is
            // a model that a step of the dataset run needs.
            go = [this] {
                const bool model = _download.state() == FileDownload::State::Running ||
                                   _geom_download.running() || _feat_download.running();
                if (model) {
                    request_screen(Screen::NewDataset);
                } else {
                    _settings_section = 0;
                    _open_settings = true;
                }
            };
        }
        row(id++, icon, kAccentText, m->get(), {}, nullptr, f, go);
    }
    if (!any) ui::TextDisabled(msg::activity_idle);

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();
    ui::TextDisabled(msg::home_recent);
    const std::deque<Toasts::Note>& h = _toasts.history();
    if (h.empty()) ui::TextDisabled(msg::activity_empty);
    int shown = 0;
    for (const Toasts::Note& n : h) {
        if (++shown > 12) break;
        const bool err = n.kind == Toasts::Kind::Error;
        row(id++, err ? Icon::Error : Icon::Check, err ? kErr : kOk, n.title, n.detail,
            n.when.c_str(), -1.0f, n.open, n.path);
    }
}

}  // namespace gui
