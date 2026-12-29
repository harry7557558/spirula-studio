#include "cluster/jobs/Rates.h"

#include "cluster/jobs/JobFiles.h"
#include "cluster/jobs/TaskFields.h"
#include "data/JsonWrite.h"

#include <algorithm>
#include <cmath>

namespace spirula::cluster {
namespace {
using namespace jobs_detail;
using Type = JsonValue::Type;

const std::string& device_at(const std::vector<std::string>& values, unsigned index) {
    static const std::string empty;
    return index < values.size() ? values[index] : empty;
}

std::string driver_key(const Inventory& info, std::optional<unsigned> gpu) {
    if (gpu) return device_at(info.gpu_drivers, *gpu);
    std::string key;
    for (const auto& driver : info.gpu_drivers) {
        if (!key.empty()) key += ", ";
        key += driver;
    }
    return key;
}

void check_rate(double rate) {
    if (!std::isfinite(rate) || rate <= 0) throw std::invalid_argument("invalid cluster performance sample");
}
}  // namespace

bool Rate::stale(const Inventory& info, const std::string& version) const {
    return revision != version || device != (gpu ? device_at(info.gpu_uuids, *gpu) : info.cpu_name) ||
           driver != driver_key(info, gpu);
}

Rates::Rates(std::filesystem::path file, std::string revision)
    : file_(std::move(file)), revision_(std::move(revision)) {
    if (!std::filesystem::exists(file_)) return;
    const auto data = parse_record(read_small(file_, kMaxPayloadBytes), kMaxPayloadBytes);
    for (const auto& sample : field(data, "rates", Type::Array).arr) {
        const auto& name = field(sample, "node", Type::String).str;
        Rate r;
        r.capability = field(sample, "capability", Type::String).str;
        if (sample.has("gpu")) r.gpu = count(field(sample, "gpu", Type::Number), 1023);
        r.device = field(sample, "device", Type::String).str;
        r.driver = field(sample, "driver", Type::String).str;
        r.revision = field(sample, "revision", Type::String).str;
        r.per_second = field(sample, "per_second", Type::Number).num;
        check_rate(r.per_second);
        rates_[name].push_back(std::move(r));
    }
}

void Rates::save() const {
    JsonWriter w(false);
    w.object().key("rates").array();
    for (const auto& [name, samples] : rates_) for (const auto& r : samples) {
        w.object().field("node", name).field("capability", r.capability).field("device", r.device)
            .field("driver", r.driver).field("revision", r.revision).field("per_second", r.per_second);
        if (r.gpu) w.field("gpu", int(*r.gpu));
        w.end();
    }
    atomic_text(file_, w.end().end().str());
}

void Rates::record(const Inventory& info, const std::string& capability, std::optional<unsigned> gpu, double rate) {
    check_rate(rate);
    auto& samples = rates_[info.resources.id];
    auto it = std::find_if(samples.begin(), samples.end(), [&](const auto& r) {
        return r.capability == capability && r.gpu == gpu;
    });
    Rate observed{capability, gpu, gpu ? device_at(info.gpu_uuids, *gpu) : info.cpu_name,
                  driver_key(info, gpu), revision_, rate};
    if (it == samples.end()) samples.push_back(std::move(observed));
    else *it = std::move(observed);
    save();
}

void Rates::forget(const std::string& name) {
    if (rates_.erase(name)) save();
}

const std::vector<Rate>& Rates::results(const std::string& name) const {
    static const std::vector<Rate> empty;
    const auto it = rates_.find(name);
    return it == rates_.end() ? empty : it->second;
}

double Rates::speed(const Inventory& info, std::string_view capability, std::optional<unsigned> gpu) const {
    for (const auto& r : results(info.resources.id))
        if (r.gpu == gpu && r.capability == capability && !r.stale(info, revision_)) return r.per_second;
    return 0;
}

}  // namespace spirula::cluster
