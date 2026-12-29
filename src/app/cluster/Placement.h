#pragma once

#include "cluster/jobs/Jobs.h"
#include "data/JsonWrite.h"

namespace spirula::cluster {

inline void write_placement(JsonWriter& w, const std::string& task,
                            const std::vector<PlacementRefusal>& refusals, bool mixed = false) {
    w.key("placement").object().field("task", task).field("mixed", mixed).key("reasons").array();
    for (const auto& refusal : refusals)
        w.object().field("node", refusal.node).field("reason", static_cast<int>(refusal.reason)).end();
    w.end().end();
}

}  // namespace spirula::cluster
