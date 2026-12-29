#pragma once

#include "cluster/Exchange.h"
#include "data/StreamInput.h"

namespace spirula::cluster {

std::unique_ptr<stream_input::Input> child_input(const std::filesystem::path& dataset);

class Execution {
public:
    Execution(std::string name, std::filesystem::path storage, std::filesystem::path executable,
              Limits limits, bool paused);
    WorkerHooks hooks();
    Inventory inventory() const;
    void configure(const Limits& limits, bool paused);
    Store& store();
private:
    struct Impl;
    std::shared_ptr<Impl> impl_;
};

}  // namespace spirula::cluster
