#pragma once

#include "cluster/jobs/Jobs.h"
#include "data/Json.h"
#include "i18n/catalog/ClusterCli.h"

#include <utility>

namespace spirula::cluster {

inline std::string localized_refusal(const JsonValue& refusal) {
    namespace msg = i18n::msg::cluster_cli;
    const auto* node = refusal.find("node");
    const auto* reason = refusal.find("reason");
    if (!node || !reason) return {};
    const i18n::Msg* message = nullptr;
    switch (static_cast<PlacementReason>(reason->as_int(-1))) {
        case PlacementReason::Unsupported: message = &msg::placement_unsupported; break;
        case PlacementReason::Disk: message = &msg::placement_disk; break;
        case PlacementReason::Ram: message = &msg::placement_ram; break;
        case PlacementReason::Cores: message = &msg::placement_cores; break;
        case PlacementReason::NotSelected: message = &msg::placement_not_selected; break;
        case PlacementReason::Excluded: message = &msg::placement_excluded; break;
        case PlacementReason::CpuPolicy: message = &msg::placement_cpu_policy; break;
        case PlacementReason::Vram: message = &msg::placement_vram; break;
        case PlacementReason::GpuPolicy: message = &msg::placement_gpu_policy; break;
        case PlacementReason::Paused: message = &msg::placement_paused; break;
        case PlacementReason::Offline: message = &msg::placement_offline; break;
    }
    return message ? i18n::format(*message, {node->str}) : std::string{};
}

// Preview refusals are warnings, not a failure of the assigned task.
template<class Show>
void preview_refusals(const JsonValue& task, Show show) {
    const auto* placement = task.find("placement");
    const auto* reasons = placement ? placement->find("reasons") : nullptr;
    const auto* raw = task.find("refusals");
    if (!reasons && !raw) return;
    const auto& entries = reasons ? reasons->arr : raw->arr;
    for (std::size_t i = 0; i < entries.size(); ++i) {
        auto line = localized_refusal(entries[i]);
        if (line.empty() && raw && i < raw->arr.size()) show(raw->arr[i].str);
        else show(std::move(line));
    }
}

inline std::string placement_failure(const JsonValue& row, const std::string& fallback) {
    namespace msg = i18n::msg::cluster_cli;
    const auto* placement = row.find("placement");
    if (!placement) return fallback;
    const auto* task = placement->find("task");
    const auto* reasons = placement->find("reasons");
    if (!task || task->str.empty() || !reasons) return fallback;
    std::string line;
    if (const auto* mixed = placement->find("mixed"); mixed && mixed->b) {
        line = msg::placement_mixed.get();
        line += ' ';
    }
    line += i18n::format(msg::placement_failed, {task->str});
    if (reasons->arr.empty()) {
        line += ": ";
        line += msg::placement_unavailable.get();
    }
    for (const auto& refusal : reasons->arr) {
        const auto reason = localized_refusal(refusal);
        if (reason.empty()) return fallback;
        line += "; ";
        line += reason;
    }
    return line;
}

}  // namespace spirula::cluster
