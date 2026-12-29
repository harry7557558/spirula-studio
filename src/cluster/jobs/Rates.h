#pragma once

#include "cluster/Exchange.h"

namespace spirula::cluster {

struct Rate {
    std::string capability;
    std::optional<unsigned> gpu;
    std::string device, driver, revision;
    double per_second = 0;

    bool stale(const Inventory& inventory, const std::string& version) const;
};

class Rates {
public:
    Rates(std::filesystem::path file, std::string revision);
    void record(const Inventory&, const std::string& capability, std::optional<unsigned> gpu, double rate);
    void forget(const std::string& node);
    double speed(const Inventory&, std::string_view capability, std::optional<unsigned> gpu) const;
    const std::vector<Rate>& results(const std::string& node) const;

private:
    void save() const;
    std::filesystem::path file_;
    std::string revision_;
    std::map<std::string, std::vector<Rate>> rates_;
};

}  // namespace spirula::cluster
