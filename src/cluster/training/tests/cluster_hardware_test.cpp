#include "app/cluster/Resources.h"
#include "backend/api/BackendRuntime.h"
#include "core/HardwareThreads.h"

#include <algorithm>
#include <cstdio>
#include <limits>
#include <stdexcept>

using namespace spirula::cluster;

namespace {

constexpr std::uint64_t MiB = 1ULL << 20;
constexpr std::uint64_t GiB = 1ULL << 30;

void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

template<class Exception, class Call>
void rejects(const Call& call, const char* message) {
    try { call(); } catch (const Exception&) { return; }
    throw std::runtime_error(message);
}

TrainConfig config() {
    TrainConfig cfg;
    cfg.cap_max = 100000;
    cfg.num_iterations = 100;
    cfg.steps_per_save = 100;
    cfg.save_full_checkpoint = true;
    cfg.progressive_resolution = false;
    cfg.load_masks = cfg.load_depths = cfg.load_normals = false;
    cfg.warp_to_pinhole = cfg.warp_spherical_to_pinhole = false;
    cfg.train_batch_size = 1;
    return cfg;
}

Blob blob(char key, std::uint64_t size) { return {std::string(64, key), size}; }

ProbeTable photos() {
    return {{blob('a', 0).sha256, {4000, 3000, 3, PixelDType::UINT8, dscache::Format::Jpeg,
                                  false, 1, std::nullopt, std::nullopt, "jpeg"}}};
}

void test_window() {
    auto cfg = config();
    auto probes = photos();
    Manifest files{{"cameras.json", blob('b', 1 * MiB), 0, FileRole::Startup}};
    for (int n = 0; n < 200; ++n)
        files.push_back({"images/" + std::to_string(n) + ".jpg", blob('a', 16 * MiB), 0, FileRole::View});
    auto window = training_transfer_window(cfg, files);
    require(window >= 16 * MiB && window < 200 * 16 * MiB, "transfer budget is not rolling");
    const auto needs = training_requirements(cfg, files, probes);
    require(needs.disk_bytes >= 2 * window && needs.disk_bytes < 200 * 16 * MiB,
            "disk must count verified plus task-local views, not the whole capture");

    // Increase one image without changing its probed dimensions or the view
    // count. Encoded size only affects the two overlapping on-disk copies.
    files.back().blob = blob('c', 80 * MiB);
    probes.emplace(files.back().blob.sha256, probes.begin()->second);
    const auto larger = training_requirements(cfg, files, probes);
    require(training_transfer_window(cfg, files) - window == 64 * MiB, "window lost the largest encoded view");
    require(larger.disk_bytes - needs.disk_bytes == 128 * MiB && larger.ram_bytes == needs.ram_bytes,
            "encoded view size was not charged only to both disk copies");
}

void test_levels_and_memory() {
    auto cfg = config();
    const Manifest files{{"images/one.jpg", blob('a', 4 * MiB), 0, FileRole::View},
                         {"images/two.jpg", blob('a', 4 * MiB), 0, FileRole::View}};
    auto probes = photos();
    const auto base = training_requirements(cfg, files, probes);
    cfg.train_resolution_divisor = 2;
    const auto half = training_requirements(cfg, files, probes);
    require(half.vram_bytes < base.vram_bytes && half.disk_bytes > base.disk_bytes,
            "loaded resolution and persistent derived cache were not budgeted separately");
    cfg.progressive_resolution = true;
    cfg.progressive_resolution_schedule = "0:4,20:2,40:1";
    const auto progressive = training_requirements(cfg, files, probes);
    require(progressive.disk_bytes > half.disk_bytes, "additional progressive levels consume no disk");
    cfg.cache_downscaled_images = false;
    const auto uncached = training_requirements(cfg, files, probes);
    require(uncached.disk_bytes == base.disk_bytes, "disabled cache still reserves derived copies");
    cfg.train_batch_size = 2;
    const auto batch = training_requirements(cfg, files, probes);
    require(batch.vram_bytes > uncached.vram_bytes && batch.ram_bytes > uncached.ram_bytes,
            "a larger batch did not increase memory demand");
    cfg.cap_max *= 4;
    const auto cap = training_requirements(cfg, files, probes);
    require(cap.disk_bytes > batch.disk_bytes && cap.vram_bytes > batch.vram_bytes,
            "splat growth did not increase device and save budgets");
}

void test_checkpoint() {
    auto cfg = config();
    Manifest files{{"images/one.jpg", blob('a', 4 * MiB), 0, FileRole::View}};
    const auto probes = photos();
    const auto final = training_requirements(cfg, files, probes);
    cfg.steps_per_save = 25;
    const auto latest = training_requirements(cfg, files, probes);
    cfg.save_only_latest_checkpoint = false;
    const auto retained = training_requirements(cfg, files, probes);
    require(final.disk_bytes < latest.disk_bytes && latest.disk_bytes < retained.disk_bytes,
            "periodic saves must account for replacement overlap and retention");
    files.push_back({"resume/state.tar", blob('c', 2 * GiB), 0, FileRole::Checkpoint});
    files.push_back({"resume/config.json", blob('d', 4096), 0, FileRole::Checkpoint});
    const auto resumed = training_requirements(cfg, files, probes);
    require(resumed.disk_bytes - retained.disk_bytes >= 6 * GiB + 8192 && resumed.ram_bytes > retained.ram_bytes,
            "resume archive staging or adaptation was not charged using actual bytes");
    require(resumed.vram_bytes == retained.vram_bytes, "serialized resume size does not change the target layout");
    rejects<std::invalid_argument>([&] { training_requirements(cfg, files, {}); }, "accepted a view without probes");
    files.back().blob.size = std::numeric_limits<std::uint64_t>::max();
    rejects<std::overflow_error>([&] { training_requirements(cfg, files, probes); }, "wrapped the disk budget");
}

void test_evaluation_models() {
    const auto cfg = config();
    const auto probes = photos();
    Manifest files{{"images/one.jpg", blob('a', 4 * MiB), 0, FileRole::View}};
    const auto base = training_requirements(cfg, files, probes);
    files.push_back({"models/alex/weights", blob('b', 16 * MiB), 0, FileRole::Model});
    const auto alex = training_requirements(cfg, files, probes);
    require(alex.disk_bytes - base.disk_bytes == 32 * MiB &&
            alex.ram_bytes >= base.ram_bytes + 32 * MiB &&
            alex.vram_bytes >= base.vram_bytes + 16 * MiB,
            "model download, staging, and loaded weights all need room");
    files.push_back({"models/vgg/weights", blob('c', 64 * MiB), 0, FileRole::Model});
    const auto both = training_requirements(cfg, files, probes);
    require(both.disk_bytes - alex.disk_bytes == 128 * MiB &&
            both.ram_bytes >= alex.ram_bytes + 128 * MiB &&
            both.vram_bytes >= alex.vram_bytes + 64 * MiB,
            "the second model must be budgeted while the first is loaded");
    files.back().blob.size = std::numeric_limits<std::uint64_t>::max() / 8;
    rejects<std::overflow_error>([&] { training_requirements(cfg, files, probes); },
                                 "wrapped expanded model memory after fitting it on disk");
}

#ifdef SS_BACKEND_VULKAN
void test_gpu_headroom() {
    const int count = backend::device_count();
    require(!backend::device_vram_headroom(-1) && !backend::device_vram_headroom(count),
            "an invalid GPU ordinal advertised memory");
    const auto before = backend::device_current_selector();
    const bool initialized = backend::device_identity_matches_current(before.c_str());
    const auto inventory = machine_inventory("worker-lab", std::filesystem::current_path(), {});
    const auto slots = static_cast<std::size_t>(count);
    require(inventory.resources.gpu_vram.size() == slots && inventory.gpu_names.size() == slots &&
            inventory.gpu_uuids.size() == slots && inventory.gpu_drivers.size() == slots &&
            inventory.gpu_totals.size() == slots, "inventory did not preserve GPU ordinal slots");
    for (int i = 0; i < count; ++i) {
        const auto device = backend::device_info(i);
        require(backend::device_vram_headroom(i) <= device.vram_bytes &&
                inventory.resources.gpu_vram[i] <= device.vram_bytes,
                "GPU headroom exceeded device-local capacity");
        require(inventory.gpu_names[i] == device.name && inventory.gpu_uuids[i] == device.uuid &&
                !inventory.gpu_drivers[i].empty() && inventory.gpu_drivers[i] == device.driver &&
                inventory.gpu_totals[i] == device.vram_bytes,
                "GPU metadata did not match its backend ordinal or omitted the driver");
        if (inventory.resources.gpu_vram[i])
            require(!device.uuid.empty() && cluster_device(unsigned(i)) == device.uuid,
                    "an advertised GPU cannot be selected by its reported Vulkan identity");
    }
    require(backend::device_current_selector() == before &&
            backend::device_identity_matches_current(before.c_str()) == initialized,
            "reading GPU headroom selected or initialized a device");
}
#endif

void test_owner_limits() {
    Limits limits;
    limits.disk_bytes = 0;
    limits.ram_bytes = 0;
    limits.cores = 0;
    limits.gpus.emplace();
    const auto storage = std::filesystem::current_path();
    const auto inventory = machine_inventory("worker-lab", storage, limits);
    const auto& resources = inventory.resources;
    require(resources.id == "worker-lab", "scheduler identity did not preserve the machine name");
    require(!resources.disk_bytes && !resources.ram_bytes && !resources.cores, "zero owner limits became unlimited");
    require(inventory.total_disk == std::filesystem::space(storage).capacity &&
            inventory.total_ram > 0 && inventory.total_cores == spirula::logical_processors(),
            "owner limits hid physical RAM, logical cores or storage volume capacity");
#if defined(_WIN32) || defined(__APPLE__) || (defined(__linux__) && (defined(__x86_64__) || defined(__i386__)))
    require(!inventory.cpu_name.empty(), "CPU brand missing on a platform that reports it");
#endif
    require(inventory.gpu_names.size() == resources.gpu_vram.size() &&
            std::all_of(resources.gpu_vram.begin(), resources.gpu_vram.end(), [](auto bytes) { return !bytes; }),
            "disabling GPUs removed or funded their actual ordinal slots");
#ifdef SS_BACKEND_VULKAN
    require(std::find(resources.capabilities.begin(), resources.capabilities.end(), TaskKind::Benchmark) !=
            resources.capabilities.end(), "CPU benchmarks unavailable with GPUs disabled");
#endif
    rejects<std::invalid_argument>([] { cluster_device(std::numeric_limits<unsigned>::max()); },
                                   "an invalid assigned ordinal was accepted");
}

}  // namespace

int main() try {
    test_window();
    test_levels_and_memory();
    test_checkpoint();
    test_evaluation_models();
    test_owner_limits();
#ifdef SS_BACKEND_VULKAN
    test_gpu_headroom();
#endif
    std::puts("cluster_hardware_test: passed");
    return 0;
} catch (const std::exception& error) {
    std::fprintf(stderr, "cluster_hardware_test: %s\n", error.what());
    return 1;
}
