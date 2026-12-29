#pragma once

#include "cluster/Controller.h"
#include "cluster/jobs/Jobs.h"
#include "cluster/net/Net.h"

#include <map>

namespace spirula::cluster {

using BlobFiles = std::map<std::string, std::filesystem::path>;  // SHA-256 to local source
using Progress = std::function<void(std::string)>;

struct Produced {
    TaskResult result;
    BlobFiles files;
    std::shared_ptr<const void> hold;  // Keeps outputs and reservations until the receipt.
};

struct Activity {
    Attempt attempt;
    std::string progress;
};

struct Inventory {
    NodeResources resources;
    std::vector<std::string> gpu_names;
    CacheUsage cache;
    bool paused = false;
    std::vector<Activity> active;
    std::string cpu_name;
    unsigned total_cores = 0;
    std::uint64_t total_ram = 0, total_disk = 0;  // Physical RAM and cluster storage volume capacity.
    // When supplied, these arrays share the backend ordinals of resources.gpu_vram.
    std::vector<std::string> gpu_uuids, gpu_drivers;
    std::vector<std::uint64_t> gpu_totals;
    std::vector<std::uint64_t> cached;  // Complete blob fingerprints, for transfer estimates only.
};

struct Commands {
    std::vector<Assignment> offers;
    std::vector<Attempt> stop;
    Limits limits;
    bool paused = false;
    std::uint64_t clear_cache = 0;  // Monotonic request ID, zero means no command.
};

struct HostHooks {
    std::function<Commands(const Inventory&)> update;
    std::function<Fetch(const Attempt&)> source;
    std::function<Receipt(const TaskResult&, const Fetch&)> publish;
};

struct WorkerHooks {
    std::function<Inventory()> inventory;
    std::function<void(const Limits&, bool paused, std::uint64_t clear_cache)> control;
    std::function<Produced(const Assignment&, const Fetch&, const std::atomic_bool&, const Progress&)> run;
};

Fetch file_fetch(const BlobFiles& files);  // Caller owns files until the final read.
void serve_peer(net::Channel& channel, const HostHooks& host, const std::atomic_bool& quit);

// Lives across transport reconnects; one connection owner at a time.
class Worker {
public:
    explicit Worker(WorkerHooks hooks, std::filesystem::path profile = {});
    ~Worker();
    // Call before pairing, while the worker is not bound to a coordinator.
    void keep_paired_clear_receipts(const std::vector<std::string>& peers);
    void connect(net::Channel& channel, const std::atomic_bool& quit);
    void local(const HostHooks& host, const std::atomic_bool& quit);
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace spirula::cluster
