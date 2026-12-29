#include "app/gui/Machines.h"

#include "app/cluster/PlacementText.h"
#include "app/gui/GuiApp.h"
#include "app/gui/Ui.h"
#include "i18n/catalog/ClusterMachines.h"
#include "i18n/catalog/Dataset.h"
#include "i18n/catalog/Edit.h"
#include "i18n/catalog/Gui.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <utility>

namespace gui {
namespace msg = spirula::i18n::msg::gui;
using spirula::i18n::Msg;
using machine_ui::byte_size;
using machine_ui::field;
using spirula::cluster::Benchmark;
using spirula::cluster::kBenchmarkNames;
using spirula::cluster::kRecommendedBenchmarks;

static constexpr double kGiB = 1073741824.0;

std::string machine_ui::byte_size(double bytes) {
    char text[40];
    if (bytes < 1024) std::snprintf(text, sizeof text, "%.0f B", bytes);
    else if (bytes < 1048576) std::snprintf(text, sizeof text, "%.1f KiB", bytes / 1024);
    else if (bytes < kGiB) std::snprintf(text, sizeof text, "%.1f MiB", bytes / 1048576);
    else std::snprintf(text, sizeof text, "%.1f GiB", bytes / kGiB);
    return text;
}

namespace dmsg = spirula::i18n::msg::dataset;
static constexpr std::array benchmark_labels{
    &msg::machine_network, &msg::machine_storage, &msg::section_training, &dmsg::plan_part_features,
    &dmsg::section_feature_matching, &msg::timing_part_geometry, &msg::timing_part_masks, &msg::batch_stage_mesh};
static_assert(benchmark_labels.size() == kBenchmarkNames.size());

const char* machine_ui::capability_name(const std::string& capability) {
    for (std::size_t i = 0; i < kBenchmarkNames.size(); ++i)
        if (capability == kBenchmarkNames[i]) return benchmark_labels[i]->get();
    return capability.c_str();
}

namespace {

const std::string& name_of(const JsonValue& node) { return field(node, "name").str; }
bool local(const JsonValue& n) { return field(n, "local").b; }
bool paused(const JsonValue& n) { return field(n, "paused").b; }
bool online(const JsonValue& n) { return field(n, "online").b; }
const auto& nodes(const JsonValue& data) { return field(data, "nodes").arr; }
const auto& devices(const JsonValue& n) { return field(n, "gpus").arr; }

// Discovery announcements and a worker's connection to its coordinator are
// informational. Only the host manages paired workers, even while offline.
bool manageable(const JsonValue& inventory, const JsonValue& node) {
    return local(node) || (field(inventory, "role").str == "host" && field(node, "paired").b);
}

bool has_target(const JsonValue& inventory, const std::string& name, bool remote_only = false) {
    const auto& list = nodes(inventory);
    return std::any_of(list.begin(), list.end(), [&](const auto& n) {
        return name_of(n) == name && manageable(inventory, n) && (!remote_only || !local(n));
    });
}

void state(const JsonValue& n) {
    if (!online(n)) ui::TextColored(kTextSecondary, msg::machine_offline);
    else if (paused(n)) ui::TextColored(kWarn, msg::machine_paused);
    else if (!field(n, "active").arr.empty()) ui::TextColored(kAccentText, msg::batch_status_running);
    else ui::TextColored(kOk, msg::status_ready);
}

void saved_rates(const JsonValue& node) {
    const auto& rates = field(node, "benchmarks").arr;
    if (rates.empty() || !ui::CollapsingHeader(msg::machine_rates, ImGuiTreeNodeFlags_DefaultOpen)) return;
    for (const auto& rate : rates) {
        const auto& capability = field(rate, "capability").str;
        const auto& gpu = field(rate, "gpu");
        const auto speed = field(rate, "per_second").num;
        std::string label = machine_ui::capability_name(capability);
        if (!gpu.is_null()) label += "   GPU " + std::to_string(gpu.as_int());
        if (capability == "network" || capability == "disk") label += "   " + byte_size(speed) + "/s";
        else {
            const auto& unit = capability == "train" ? msg::machine_steps_rate :
                               capability == "match" ? msg::machine_pairs_rate :
                               capability == "mesh" ? msg::machine_runs_rate : msg::machine_images_rate;
            label += "   " + ui::format(unit, {speed});
        }
        ui::TextWrappedRaw(label);
        if (field(rate, "stale").b) ui::TextColoredWrapped(kWarn, msg::machine_stale);
        ui::TextDisabledWrappedRaw("Spirula " + field(rate, "revision").str);
        const auto& driver = field(rate, "driver").str;
        if (!driver.empty()) ui::TextDisabledWrapped(msg::machine_driver, {driver});
    }
}

void forget(std::string& secret) {
    std::fill(secret.begin(), secret.end(), '\0');
    secret.clear();
}

double now() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

void dialog_width(float width) {
    ImGui::SetNextWindowSize(ImVec2(std::min(px(width), ImGui::GetIO().DisplaySize.x * 0.94f), 0));
}

bool member(const std::vector<std::string>& v, const std::string& s) {
    return std::find(v.begin(), v.end(), s) != v.end();
}

}  // namespace

bool Machines::sharing() const {
    const auto& role = field(inventory_, "role").str;
    return role == "host" || role == "worker";
}

bool Machines::lock_batch() const {
    return target && (running_ || busy() || !preview_.is_null());
}

void Machines::submit(Operation op, bool poll) {
    if (!poll) error_.clear();
    // A click during an automatic refresh should not disappear, nor should a
    // second operation race it. Only refreshes leave the controls enabled.
    if (flight_.valid()) {
        pending_ = std::move(op);
        return;
    }
    // A queued click or a preview can outlive the pairing it was drawn for.
    // Reject stale targets rather than dropping the last one (empty means all).
    const auto& req = op.request;
    const bool machine_action = req.action == Action::Remove || req.action == Action::Limits ||
        req.action == Action::Pause || req.action == Action::Cache || req.action == Action::Models ||
        (req.action == Action::Resume && req.job_id.empty());
    if ((machine_action && !has_target(inventory_, req.name, req.action == Action::Remove)) ||
        std::any_of(req.nodes.begin(), req.nodes.end(), [&](const auto& name) {
            return !has_target(inventory_, name);
        })) {
        error_ = msg::machine_target_changed.get();
        return;
    }
    if (req.action == Action::Limits) {
        // A queued save must include any untouched fields updated by the poll.
        saving_limits_ = req.name;
        const auto& draft = limit_drafts_.at(req.name);
        auto& caps = op.request.limits;
        if (draft.disk > 0) caps.disk_bytes = static_cast<std::uint64_t>(draft.disk * kGiB);
        if (draft.ram > 0) caps.ram_bytes = static_cast<std::uint64_t>(draft.ram * kGiB);
        if (draft.cores > 0) caps.cores = static_cast<unsigned>(draft.cores);
        if (draft.restrict_gpus) caps.gpus = draft.gpus;
    }
    action_ = op.request.action;
    job_action_ = !op.request.job_id.empty();
    polling_ = poll;
    try {
        flight_ = std::async(std::launch::async, execute, std::move(op));
    } catch (const std::exception& e) {
        error_ = e.what();
    }
}

void Machines::send(Action action, const std::string& name) {
    Operation op;
    op.request.action = action;
    op.request.name = name;
    submit(std::move(op));
}

void Machines::receive(Result result) {
    auto& reply = result.reply;
    if (!reply.ok) {
        (polling_ ? poll_error_ : error_) = spirula::cluster::placement_failure(reply.data, reply.error);
        return;
    }
    auto& data = reply.data;
    if (action_ == Action::Nodes) {
        nodes_due_ = now() + 2;
        inventory_ = std::move(data);
        if (field(inventory_, "role").str != "host") host_address_.clear();
        poll_error_.clear();
        const auto& list = nodes(inventory_);
        const auto missing = [&](const std::string& name) { return !has_target(inventory_, name); };
        if (missing(selected_)) {
            const auto first = std::find_if(list.begin(), list.end(), [&](const auto& n) {
                return manageable(inventory_, n);
            });
            selected_ = first == list.end() ? "" : name_of(*first);
        }
        for (auto it = limit_drafts_.begin(); it != limit_drafts_.end();) {
            const auto node = std::find_if(list.begin(), list.end(), [&](const auto& n) {
                return name_of(n) == it->first && manageable(inventory_, n);
            });
            if (node == list.end()) it = limit_drafts_.erase(it);
            else {
                it->second.refresh(*node);
                ++it;
            }
        }
        nodes_.erase(std::remove_if(nodes_.begin(), nodes_.end(), missing), nodes_.end());
        if (!models_.is_null() && name_of(models_) != selected_) models_ = {};
    } else if (action_ == Action::Models) {
        if (name_of(data) == selected_) models_ = std::move(data);
    } else if (action_ == Action::Find) {
        found_ = std::move(data);
    } else if (action_ == Action::Code) {
        if (showing_code_) {
            shown_code_ = field(data, "code").str;
            code_until_ = now() + 600;
        }
    } else if (action_ == Action::Preview) {
        preview_ = std::move(data);
        plan_.snapshot = std::move(result.snapshot);
        show_preview_ = true;
    } else if (action_ == Action::Status || action_ == Action::Run || action_ == Action::Benchmark ||
               action_ == Action::Cancel ||
               (action_ == Action::Resume && job_action_)) {
        if (data.has("tasks")) {
            if (action_ == Action::Run || action_ == Action::Benchmark)
                row_job_ = action_ == Action::Run && !result.snapshot.empty() ? field(data, "job").str : "";
            job_ = std::move(data);
            const auto& tasks = field(job_, "tasks").arr;
            running_ = std::any_of(tasks.begin(), tasks.end(), [](const JsonValue& task) {
                const auto& phase = field(task, "phase").str;
                return phase == "active" || phase == "pending" || phase == "stopping";
            });
        }
        else if (action_ == Action::Resume) running_ = true;
        if (!running_) nodes_due_ = 0;
        status_due_ = action_ == Action::Status ? now() + 1 : 0;
        if (action_ == Action::Status) poll_error_.clear();
    } else {
        if (action_ == Action::Host) host_address_ = field(data, "address").str;
        if (action_ == Action::Cache) models_ = {};
        if (action_ == Action::Join) joined_ = joining_;
        if (action_ == Action::StopHost || action_ == Action::Leave) {
            models_ = {};
            selected_.clear();
            nodes_.clear();
            limit_drafts_.clear();
            all_ = true;
        }
        // Limits acknowledges the write but returns no inventory. Keep the
        // submitted values visible until Nodes supplies the new snapshot.
        if (action_ == Action::Limits) limit_drafts_.at(saving_limits_).edited = {};
        nodes_due_ = 0;
    }
}

void Machines::tick(bool machines, bool batch) {
    if (!machines) {
        showing_code_ = joining_ = joined_ = false;
        if (!entered_code_.empty()) forget(entered_code_);
        if (!shown_code_.empty()) forget(shown_code_);
    }
    if (flight_.valid()) {
        if (flight_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        receive(flight_.get());
        if (pending_) {
            auto next = std::move(*pending_);
            pending_.reset();
            submit(std::move(next));
            return;
        }
    }
    Operation op;
    const auto time = now();
    if ((machines || batch) && time >= nodes_due_) {
        op.request.action = Action::Nodes;
        nodes_due_ = time + 2;
    } else if ((running_ || (job_.is_null() && (batch || (machines && field(inventory_, "role").str == "host")))) &&
               time >= status_due_) {
        op.request.action = Action::Status;
        op.request.job_id = field(job_, "job").str;
        status_due_ = time + 2;
    } else return;
    submit(std::move(op), true);
}

void Machines::shutdown() {
    // application() owns the host/worker lifetime. This panel may just be a
    // client of a CLI process; closing it must never stop somebody else's host.
    if (pending_) forget(pending_->request.code);
    pending_.reset();
    if (flight_.valid()) flight_.get();
    forget(entered_code_);
    forget(shown_code_);
}

void Machines::feedback() const {
    if (busy()) ui::TextDisabled(spirula::i18n::msg::edit::working);
    if (!error_.empty()) ui::TextColoredWrappedRaw(kErr, error_);
    else if (!poll_error_.empty()) ui::TextColoredWrappedRaw(kWarn, poll_error_);
}

void Machines::confirm(Action action, const std::string& name) {
    confirm_.emplace();
    confirm_->action = action;
    if (action == Action::Cancel) confirm_->job_id = name;
    else confirm_->name = name;
    confirm_->clear_cache = action == Action::Cache;
}

void Machines::confirmation() {
    if (!confirm_) return;
    const auto action = confirm_->action;
    const Msg& title = action == Action::StopHost ? msg::machine_stop_host
                     : action == Action::Leave ? msg::machine_leave
                     : action == Action::Cache ? msg::machine_clear_cache
                     : action == Action::Cancel ? msg::machine_stop_job : msg::machine_remove;
    ui::OpenPopup(title);
    dialog_width(440);
    if (!ui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
    if ((action == Action::Remove || action == Action::Cache) &&
        !has_target(inventory_, confirm_->name, action == Action::Remove)) {
        error_ = msg::machine_target_changed.get();
        confirm_.reset();
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }
    if (action == Action::Cancel) ui::TextWrappedRaw(confirm_->job_id);
    else if (!confirm_->name.empty()) ui::TextWrappedRaw(confirm_->name);
    ui::TextWrapped(action == Action::Remove ? msg::machine_remove_help
                   : action == Action::Cache ? msg::machine_clear_help : msg::machine_stop_help);
    ImGui::Spacing();
    if (ui::Button(msg::cancel) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        confirm_.reset();
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ui::ToneButton(title, ui::Tone::Danger) && confirm_) {
        Operation op;
        op.request = std::move(*confirm_);
        confirm_.reset();
        submit(std::move(op));
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void Machines::pairing() {
    if (!showing_code_ && !joining_) return;
    const Msg& title = joining_ ? msg::machine_join : msg::machine_add;
    ui::OpenPopup(title);
    dialog_width(570);
    if (!ui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
    if (joining_) {
        ui::TextWrapped(msg::machine_join_help);
        ImGui::BeginDisabled(busy());
        if (ui::IconTextButton(msg::machine_find, Icon::Search)) send(Action::Find);
        if (!found_.is_null() && nodes(found_).empty()) ui::TextDisabledWrapped(msg::machine_no_hosts);
        int index = 0;
        for (const auto& n : nodes(found_)) {
            ImGui::PushID(index++);
            const auto& address = field(n, "address").str;
            const auto port = static_cast<int>(field(n, "port").as_int());
            if (ui::SelectableRaw("###machine_found", address == address_ && port == port_, 0,
                                  ImVec2(0, ImGui::GetFrameHeight()))) {
                address_ = address;
                port_ = port;
            }
            const auto p = ImGui::GetItemRectMin();
            const auto label = name_of(n) + "   " + address + ":" + std::to_string(port);
            ImGui::GetWindowDrawList()->AddText(ImVec2(p.x + px(5), p.y + ImGui::GetStyle().FramePadding.y),
                                                ImGui::GetColorU32(kText), label.c_str());
            ImGui::PopID();
        }
        ImGui::SetNextItemWidth(-1);
        ui::InputText(msg::machine_address, &address_);
        ImGui::SetNextItemWidth(px(120));
        ui::InputInt(msg::machine_port, &port_);
        ImGui::SetNextItemWidth(-1);
        ui::InputText(msg::machine_name, &local_name_);
        ImGui::SetNextItemWidth(-1);
        ui::InputText(msg::machine_code, &entered_code_, ImGuiInputTextFlags_Password | ImGuiInputTextFlags_NoUndoRedo);
        ui::TextDisabledWrapped(msg::machine_reconnect);
        ImGui::BeginDisabled(address_.empty() || port_ < 1 || port_ > 65535);
        if (ui::IconTextButton(msg::machine_connect, Icon::Link, ui::Tone::Primary)) {
            Operation op;
            op.request.action = Action::Join;
            op.request.endpoint = {address_, static_cast<std::uint16_t>(port_)};
            op.request.name = local_name_;
            op.request.code = entered_code_;
            forget(entered_code_);
            submit(std::move(op));
        }
        ImGui::EndDisabled();
        ImGui::EndDisabled();
    } else {
        ui::TextWrapped(msg::machine_add_help);
        const auto& address = host_address_.empty() || host_address_ == "0.0.0.0" || host_address_ == "::"
                            ? name_of(inventory_) : host_address_;
        ui::TextColoredWrappedRaw(kTextSecondary, address + ":" + std::to_string(field(inventory_, "port").as_int()));
        ImGui::Spacing();
        if (now() >= code_until_) forget(shown_code_);
        if (!shown_code_.empty()) {
            // Draw the secret as pixels only: never a widget label, log or clipboard entry.
            const float size = ImGui::GetFontSize() * 1.7f;
            ImGui::GetWindowDrawList()->AddText(ui::MonoFont(), size, ImGui::GetCursorScreenPos(),
                                                ImGui::GetColorU32(kAccentText), shown_code_.c_str());
            ImGui::Dummy(ImVec2(0, size));
        }
        ui::TextDisabledWrapped(msg::machine_expiry);
        ImGui::Spacing();
        ImGui::BeginDisabled(busy());
        if (ui::IconTextButton(msg::machine_new_code, Icon::Reset)) {
            forget(shown_code_);
            send(Action::Code);
        }
        ImGui::EndDisabled();
    }
    ImGui::SameLine();
    const bool connecting = joining_ && ((flight_.valid() && action_ == Action::Join) ||
                                         (pending_ && pending_->request.action == Action::Join));
    ImGui::BeginDisabled(connecting);
    if (ui::Button(joining_ ? msg::cancel : msg::machine_close) || joined_ ||
        (!connecting && ImGui::IsKeyPressed(ImGuiKey_Escape))) {
        joined_ = joining_ = showing_code_ = false;
        forget(shown_code_);
        forget(entered_code_);
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndDisabled();
    feedback();
    ImGui::EndPopup();
}

void Machines::select_node(const JsonValue& node, bool label) {
    if (!manageable(inventory_, node)) return;
    const auto& name = name_of(node);
    if (label) {
        const float need = ImGui::GetFrameHeight() + ImGui::CalcTextSize(name.c_str()).x + px(24);
        ImGui::SameLine();
        if (ImGui::GetContentRegionAvail().x < need) ImGui::NewLine();
    }
    bool checked = all_ || member(nodes_, name);
    if (ui::CheckboxRaw("###machine_include", &checked)) {
        if (all_) {
            nodes_.clear();
            for (const auto& n : nodes(inventory_))
                if (manageable(inventory_, n)) nodes_.push_back(name_of(n));
            all_ = false;
        }
        if (checked) nodes_.push_back(name);
        else nodes_.erase(std::remove(nodes_.begin(), nodes_.end(), name), nodes_.end());
    }
    ui::help_on_hover(msg::machine_include);
    if (label) {
        ImGui::SameLine();
        ui::TextWrappedRaw(name);
    }
}

// Pairing can finish before the first resource report. A full disk alone
// is not evidence that inventory is missing.
static bool has_inventory(const JsonValue& node) {
    return field(node, "total_cores").num > 0 || field(node, "cores").num > 0 ||
           field(node, "ram_bytes").num > 0 || field(node, "disk_bytes").num > 0 || !devices(node).empty();
}

void Machines::draw_card(const JsonValue& node, float width) {
    const auto& name = name_of(node);
    const bool editable = manageable(inventory_, node);
    const bool selected = editable && name == selected_;
    const auto& gpus = devices(node);
    const auto h = ImGui::GetFrameHeight() + ImGui::GetTextLineHeightWithSpacing() * 3 + px(26);
    const auto p = ImGui::GetCursorScreenPos();
    const float x = ImGui::GetCursorPosX(), y = ImGui::GetCursorPosY();
    const float side = ImGui::GetFrameHeight();
    // Consume SameLine's previous row height before laying out the name and
    // status. Read-only cards need the same layout item but no hit target.
    if (!editable) ImGui::Dummy(ImVec2(width, h));
    else if (ui::SelectableRaw("###machine_inspect", false, 0, ImVec2(width - side - px(22), h)))
        selected_ = name;
    const bool hovered = editable && (ImGui::IsItemHovered() || ImGui::IsItemFocused());
    auto* dl = ImGui::GetWindowDrawList();
    const ImVec2 end(p.x + width, p.y + h);
    dl->AddRectFilled(p, end, ImGui::GetColorU32(hovered ? kRaisedBg : selected ? kPopupBg : kCardBg), corner_px(9));
    dl->AddRect(p, end, ImGui::GetColorU32(selected ? kAccentText : kLineStrong), corner_px(9));
    const auto pad = px(13);
    draw_icon(dl, local(node) ? Icon::Monitor : Icon::Server, ImVec2(p.x + pad, p.y + pad), side * 0.78f,
              ImGui::GetColorU32(kAccentText));
    if (editable) {
        ImGui::SetCursorPos(ImVec2(x + width - side - pad, y + px(9)));
        select_node(node, false);
    }
    ImGui::PushClipRect(p, ImVec2(end.x - pad, end.y), true);
    ImGui::SetCursorPos(ImVec2(x + pad + side, y + px(9)));
    ImGui::PushClipRect(p, ImVec2(end.x - (editable ? side + pad * 2 : pad), end.y), true);
    ui::PushBold();
    ui::TextRaw(name);
    ImGui::PopFont();
    ImGui::PopClipRect();
    ImGui::SetCursorPosX(x + pad + side);
    if (!editable) {
        if (!field(node, "paired").b) {
            ui::TextColored(kTextSecondary, msg::machine_discovered);
        } else {
            ui::TextDisabled(msg::machine_coordinator);
            ImGui::SetCursorPosX(x + pad);
            state(node);
        }
    } else if (!has_inventory(node)) {
        ui::TextDisabled(local(node) ? msg::machine_local : msg::machine_worker);
        ImGui::SetCursorPosX(x + pad);
        ui::TextDisabled(online(node) ? msg::batch_status_pending : msg::machine_offline);
    } else {
        ui::TextDisabled(local(node) ? msg::machine_local : msg::machine_worker);
        ImGui::SetCursorPosX(x + pad);
        if (!gpus.empty()) {
            const auto& gpu = gpus.front();
            ui::TextColoredRaw(kTextSecondary, name_of(gpu) + "   " + byte_size(field(gpu, "vram_bytes").num) + " VRAM");
        } else ui::TextDisabled(msg::machine_cores, {field(node, "cores").as_int()});
        ImGui::SetCursorPosX(x + pad);
        state(node);
        const auto free = spirula::i18n::format(msg::machine_free, {byte_size(field(node, "disk_bytes").num)});
        const auto right = x + width - pad - ImGui::CalcTextSize(free.c_str()).x;
        if (ImGui::GetItemRectMax().x + pad < p.x + right - x) {
            ImGui::SameLine(right);
            ui::TextDisabledRaw(free);
        }
    }
    ImGui::PopClipRect();
    ImGui::SetCursorPos(ImVec2(x, y));
    ImGui::Dummy(ImVec2(width, h));
}

void Machines::benchmarks(float width) {
    ImGui::Spacing();
    ui::BeginCard("##machine_bench", width);
    ui::CardTitle(msg::machine_benchmarks);
    ui::TextDisabledWrapped(msg::machine_bench_help);
    ImGui::BeginDisabled(busy() || running_);
    for (std::size_t i = 0; i < benchmark_labels.size(); ++i) {
        const auto& label = *benchmark_labels[i];
        if (i) {
            const float need = ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x +
                               ImGui::CalcTextSize(label.get()).x;
            ImGui::SameLine(0, px(16));
            if (ImGui::GetContentRegionAvail().x < need) ImGui::NewLine();
        }
        const auto capability = static_cast<Benchmark>(i);
        const auto it = std::find(benchmarks_.begin(), benchmarks_.end(), capability);
        bool checked = it != benchmarks_.end();
        if (ui::CheckboxRaw(ui::detail::label(label), &checked)) {
            if (checked) benchmarks_.push_back(capability);
            else benchmarks_.erase(it);
        }
    }
    ImGui::Spacing();
    ImGui::BeginDisabled(benchmarks_.empty() || (!all_ && nodes_.empty()));
    if (ui::IconTextButton(msg::machine_bench_run, Icon::Play, ui::Tone::Primary)) {
        Operation op;
        op.request.action = Action::Benchmark;
        op.request.all = all_;
        op.request.nodes = nodes_;
        op.request.benchmarks = benchmarks_;
        submit(std::move(op));
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::GetContentRegionAvail().x < ImGui::GetFrameHeight()) ImGui::NewLine();
    if (ui::IconButton(msg::screenshot_defaults, Icon::Reset))
        benchmarks_.assign(kRecommendedBenchmarks.begin(), kRecommendedBenchmarks.end());
    ImGui::EndDisabled();
    ui::EndCard();
}

void Machines::models(const std::string& name) {
    ImGui::Separator();
    ImGui::BeginDisabled(busy());
    if (ui::IconTextButton(msg::machine_models, Icon::Reset)) {
        models_ = {};
        send(Action::Models, name);
    }
    ImGui::EndDisabled();
    ui::TextDisabledWrapped(msg::machine_models_help);
    if (name_of(models_) != name) return;
    const auto& files = field(models_, "models").arr;
    if (files.empty()) ui::TextDisabledWrapped(msg::machine_models_empty);
    for (const auto& file : files) {
        ImGui::Separator();
        ui::TextWrappedRaw(field(file, "id").str);
        ui::TextDisabledWrappedRaw(field(file, "file").str);
        if (field(file, "chosen").b) ui::TextDisabled(msg::machine_chosen);
        const bool cached = field(file, "cached").b;
        ui::TextColoredWrapped(cached ? kOk : kTextSecondary,
                               cached ? msg::machine_cached : msg::machine_uncached,
                               {byte_size(field(file, "bytes").num)});
        ui::TextDisabledWrappedRaw("SHA-256   " + field(file, "sha256").str);
    }
}

void Machines::LimitDraft::refresh(const JsonValue& node) {
    const auto& caps = field(node, "limits");
    if (!edited.disk) disk = field(caps, "disk_bytes").num / kGiB;
    if (!edited.ram) ram = field(caps, "ram_bytes").num / kGiB;
    if (!edited.cores) cores = static_cast<int>(field(caps, "cores").as_int());
    if (!edited.gpus) {
        restrict_gpus = caps.has("gpus");
        gpus.clear();
        if (restrict_gpus) {
            for (const auto& id : devices(caps)) gpus.push_back(static_cast<unsigned>(id.as_int()));
        } else {
            for (const auto& gpu : devices(node))
                gpus.push_back(static_cast<unsigned>(field(gpu, "index").as_int()));
        }
    }
}

void Machines::limits(const JsonValue& node) {
    auto [it, inserted] = limit_drafts_.try_emplace(name_of(node));
    auto& draft = it->second;
    if (inserted) draft.refresh(node);
    ui::TextDisabledWrapped(msg::machine_limit_help);
    ImGui::SetNextItemWidth(-1);
    draft.edited.disk |= ui::InputDouble(msg::machine_disk, &draft.disk, "%.3f");
    ImGui::SetNextItemWidth(-1);
    draft.edited.ram |= ui::InputDouble(msg::machine_ram, &draft.ram, "%.3f");
    ImGui::SetNextItemWidth(-1);
    draft.edited.cores |= ui::InputInt(msg::machine_cpu, &draft.cores);
    for (const auto& gpu : devices(node)) {
        const auto index = static_cast<unsigned>(field(gpu, "index").as_int());
        ImGui::PushID(static_cast<int>(index));
        auto gpu_it = std::find(draft.gpus.begin(), draft.gpus.end(), index);
        bool use = gpu_it != draft.gpus.end();
        if (ui::CheckboxRaw("###machine_gpu", &use)) {
            if (use) draft.gpus.push_back(index);
            else draft.gpus.erase(gpu_it);
            draft.restrict_gpus = draft.gpus.size() != devices(node).size();
            draft.edited.gpus = true;
        }
        ImGui::SameLine();
        ui::TextWrappedRaw("GPU " + std::to_string(index) + "   " + name_of(gpu));
        ImGui::PopID();
    }
    const auto valid = [](double n) { return n >= 0 && n < 17179869184.0 && (!n || n * kGiB >= 1); };
    ImGui::BeginDisabled(draft.cores < 0 || !valid(draft.disk) || !valid(draft.ram));
    if (ui::IconTextButton(msg::machine_save_limits, Icon::Save, ui::Tone::Primary))
        send(Action::Limits, name_of(node));
    ImGui::EndDisabled();
}

void Machines::inspect(const JsonValue& node, float width) {
    const auto& name = name_of(node);
    ui::BeginCard("##machine_details", width);
    if (ui::IconButton(msg::machine_actions, Icon::Dots, ui::Tone::Normal)) ImGui::OpenPopup("##actions");
    if (ImGui::BeginPopup("##actions")) {
        ImGui::BeginDisabled(busy());
        if (ui::MenuItem(paused(node) ? msg::resume : msg::machine_pause))
            send(paused(node) ? Action::Resume : Action::Pause, name);
        if (!local(node) && field(inventory_, "role").str == "host" && ui::MenuItem(msg::machine_remove))
            confirm(Action::Remove, name);
        ImGui::EndDisabled();
        ImGui::EndPopup();
    }
    ImGui::SameLine();
    ui::PushBold();
    ui::TextWrappedRaw(name);
    ImGui::PopFont();
    if (!has_inventory(node)) {
        ui::TextDisabled(online(node) ? msg::batch_status_pending : msg::machine_offline);
        saved_rates(node);
        ui::EndCard();
        return;
    }
    state(node);
    ImGui::Spacing();
    if (ImGui::BeginTabBar("##machine_tabs")) {
        if (ui::BeginTabItem(msg::machine_overview)) {
            const auto capacity = [](const JsonValue& item, const char* available, const char* total) {
                auto text = byte_size(field(item, available).num);
                if (field(item, total).num > 0) text += " / " + byte_size(field(item, total).num);
                return text;
            };
            ui::TextWrappedRaw(field(node, "cpu_name").str);
            ui::TextDisabledWrapped(msg::machine_available);
            auto cores = std::to_string(field(node, "cores").as_int());
            if (field(node, "total_cores").num > 0)
                cores += " / " + std::to_string(field(node, "total_cores").as_int());
            ui::TextWrapped(msg::machine_cores, {cores});
            ui::TextWrappedRaw("RAM   " + capacity(node, "ram_bytes", "total_ram"));
            ui::TextWrappedRaw(std::string(msg::machine_storage.get()) + "   " + capacity(node, "disk_bytes", "total_disk"));
            ui::TextWrapped(msg::machine_cache_used, {byte_size(field(node, "cache_bytes").num)});
            for (const auto& gpu : devices(node)) {
                ImGui::Separator();
                ui::TextWrappedRaw("GPU " + std::to_string(field(gpu, "index").as_int()) + "   " + name_of(gpu));
                ui::TextWrappedRaw("VRAM   " + capacity(gpu, "vram_bytes", "total_vram"));
                if (!field(gpu, "driver").str.empty())
                    ui::TextDisabledWrapped(msg::machine_driver, {field(gpu, "driver").str});
                if (!field(gpu, "uuid").str.empty())
                    ui::TextDisabledWrappedRaw("UUID   " + field(gpu, "uuid").str);
            }
            for (const auto& task : field(node, "active").arr) {
                ImGui::Separator();
                ui::TextWrappedRaw(field(task, "job").str + " / " + field(task, "task").str);
                ui::TextDisabledWrappedRaw(field(task, "progress").str);
            }
            saved_rates(node);
            ImGui::EndTabItem();
        }
        if (ui::BeginTabItem(msg::machine_limits)) {
            ImGui::BeginDisabled(busy());
            limits(node);
            ImGui::EndDisabled();
            ImGui::EndTabItem();
        }
        if (ui::BeginTabItem(msg::machine_cache)) {
            ui::Text(msg::machine_cache_used, {byte_size(field(node, "cache_bytes").num)});
            ui::Text(msg::machine_partial, {byte_size(field(node, "partial_bytes").num)});
            ui::Text(msg::machine_pinned, {byte_size(field(node, "pinned_bytes").num)});
            ImGui::BeginDisabled(busy() || !online(node));
            if (ui::IconTextButton(msg::machine_clear_cache, Icon::Trash)) confirm(Action::Cache, name);
            ImGui::EndDisabled();
            if (field(inventory_, "role").str == "host") models(name);
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    ui::EndCard();
}

void GuiApp::draw_machines() {
    ImGui::BeginChild("##machines");
    draw_screen_header(&msg::screen_machines);
    _machines.draw();
    ImGui::EndChild();
}

void Machines::draw() {
    const auto& role = field(inventory_, "role").str;
    const bool worker = role == "worker";
    const bool host = role == "host";
    const auto& list = nodes(inventory_);
    const auto& first = worker ? msg::machine_leave : msg::machine_join;
    const float buttons = ui::IconTextButtonWidth(first) + ui::IconTextButtonWidth(msg::machine_add) +
                          ImGui::GetStyle().ItemSpacing.x;
    const float width = ImGui::GetContentRegionAvail().x;
    if (width > buttons + px(250)) ImGui::SameLine(ImGui::GetCursorPosX() + width - buttons);
    ImGui::BeginDisabled(busy() || role.empty());
    ImGui::BeginDisabled(host);
    if (ui::IconTextButton(first, worker ? Icon::Back : Icon::Link)) {
        if (worker) confirm(Action::Leave);
        else {
            joining_ = true;
            found_ = {};
            send(Action::Find);
        }
    }
    ImGui::EndDisabled();
    if (width >= buttons) ImGui::SameLine();
    ImGui::BeginDisabled(!host);
    if (ui::IconTextButton(msg::machine_add, Icon::Plus, ui::Tone::Primary)) {
        showing_code_ = true;
        send(Action::Code);
    }
    ImGui::EndDisabled();
    ImGui::EndDisabled();
    ui::TextDisabledWrapped(msg::machine_intro);
    ImGui::Spacing();
    ui::BeginCard("##machine_role");
    ImGui::BeginDisabled(worker || busy() || role.empty());
    bool share = host;
    if (ui::Checkbox(msg::machine_share, &share)) {
        if (host) confirm(Action::StopHost);
        else send(Action::Host, local_name_);
    }
    ImGui::EndDisabled();
    if (width > px(560)) ImGui::SameLine(0, px(24));
    if (host) ui::TextColoredWrapped(kOk, msg::machine_listening,
                                     {name_of(inventory_), field(inventory_, "port").as_int()});
    else if (worker) ui::TextColoredWrapped(kOk, msg::machine_worker_name, {name_of(inventory_)});
    else if (!role.empty()) {
        ImGui::SetNextItemWidth(std::min(px(260), ImGui::GetContentRegionAvail().x * 0.5f));
        ui::InputText(msg::machine_name, &local_name_);
    }
    ui::EndCard();
    feedback();
    ImGui::Spacing();
    const float gap = px(16);
    const bool wide = width >= px(720);
    const float panel = wide ? std::clamp(width * 0.31f, px(320), px(400)) : width;
    const float grid = wide ? width - panel - gap : width;
    const bool two = grid >= px(690);
    const JsonValue* inspected = nullptr;
    ImGui::BeginGroup();
    ui::CardTitle(msg::screen_machines);
    ImGui::SameLine();
    ui::TextDisabledRaw(std::to_string(list.size()));
    if (!selected_.empty()) {
        if (grid > px(285)) ImGui::SameLine(0, px(18));
        if (ui::Checkbox(msg::machine_all, &all_)) nodes_.clear();
    }
    int i = 0;
    for (const auto& node : list) {
        if (two && i % 2) ImGui::SameLine(0, px(10));
        ImGui::PushID(name_of(node).c_str());
        draw_card(node, two ? (grid - px(10)) / 2 : grid);
        if (name_of(node) == selected_ && manageable(inventory_, node)) inspected = &node;
        ImGui::PopID();
        ++i;
    }
    if (host) {
        benchmarks(grid);
        const auto& tasks = field(job_, "tasks").arr;
        if (!tasks.empty() && !field(tasks.front(), "capability").str.empty()) job_progress(grid);
    }
    ImGui::EndGroup();
    if (inspected) {
        if (wide) ImGui::SameLine(ImGui::GetCursorPosX() + grid + gap);
        // An open actions menu belongs to this machine, not to its replacement
        // when a refreshed inventory changes the current selection.
        ImGui::PushID(name_of(*inspected).c_str());
        inspect(*inspected, panel);
        ImGui::PopID();
    }
    pairing();
    confirmation();
}

}  // namespace gui
