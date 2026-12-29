#pragma once

#include "cluster/Exchange.h"
#include "cluster/jobs/Rates.h"

namespace spirula::cluster {

struct Machine {
    Inventory info;
    Limits limits;
    bool paused = false, online = false;
    std::vector<Rate> rates;
};

class Coordinator {
public:
    Coordinator(std::filesystem::path storage, Store& cache, std::string local, std::string revision);
    ~Coordinator();
    HostHooks hooks(const std::string& name);
    void disconnected(const std::string& name);
    void remove(const std::string& name);
    std::map<std::string, Machine> machines() const;
    void control(const std::string& name, const Request& request);
    JsonValue job(const Request& request);
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace spirula::cluster
