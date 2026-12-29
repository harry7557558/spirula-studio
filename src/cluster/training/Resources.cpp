#include "app/cluster/Resources.h"

#include "app/BatchSize.h"
#include "backend/api/BackendRuntime.h"
#include "checkpoint/SplatPly.h"
#include "core/BufferedFile.h"
#include "core/ColorBasis.h"
#include "core/CpuName.h"
#include "core/HardwareThreads.h"
#include "core/HostMemory.h"
#include "data/DataManager.h"
#include "data/ResolutionSchedule.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <queue>
#include <stdexcept>
#include <string_view>
#include <unordered_set>

#if defined(__APPLE__)
#include <mach/mach.h>
#include <sys/sysctl.h>
#elif defined(__linux__)
#include <sched.h>
#endif

namespace spirula::cluster {
namespace {

using Bytes = std::uint64_t;
constexpr Bytes MiB = 1ULL << 20;
constexpr Bytes GiB = 1ULL << 30;

Bytes add(Bytes a, Bytes b) {
    if (b > std::numeric_limits<Bytes>::max() - a)
        throw std::overflow_error("cluster training resource estimate overflows");
    return a + b;
}

Bytes times(Bytes a, Bytes b) {
    if (b && a > std::numeric_limits<Bytes>::max() / b)
        throw std::overflow_error("cluster training resource estimate overflows");
    return a * b;
}

Bytes positive(int n) { return static_cast<Bytes>(std::max(n, 0)); }

Bytes total_ram() {
    static const Bytes bytes = []() -> Bytes {
#if defined(__APPLE__)
        Bytes size = 0;
        size_t length = sizeof size;
        if (sysctlbyname("hw.memsize", &size, &length, nullptr, 0) == 0) return size;
#endif
        return physicalRamBytes();
    }();
    return bytes;
}

Bytes available_ram() {
#if defined(__APPLE__)
    const auto host = mach_host_self();
    vm_statistics64_data_t info{};
    mach_msg_type_number_t count = HOST_VM_INFO64_COUNT;
    vm_size_t page = 0;
    const bool ok = host_page_size(host, &page) == KERN_SUCCESS &&
        host_statistics64(host, HOST_VM_INFO64, reinterpret_cast<host_info64_t>(&info), &count) == KERN_SUCCESS;
    mach_port_deallocate(mach_task_self(), host);
    // Speculative pages are already in free_count. Do not count active, wired or compressed pages.
    return ok ? (Bytes{info.free_count} + info.inactive_count) * page : 0;
#else
    const auto host = hostMemory();
    return std::min(host.available, host.commit);
#endif
}

unsigned available_cores() {
    unsigned cores = hardware_threads();
#if defined(__linux__)
    cpu_set_t affinity;
    if (sched_getaffinity(0, sizeof affinity, &affinity) == 0)
        cores = std::min(cores, static_cast<unsigned>(CPU_COUNT(&affinity)));
#elif defined(_WIN32)
    // In a single processor group this mask describes the entire process.
    DWORD_PTR affinity = 0, system = 0;
    if (GetActiveProcessorGroupCount() == 1 && GetProcessAffinityMask(GetCurrentProcess(), &affinity, &system)) {
        unsigned allowed = 0;
        for (; affinity; affinity &= affinity - 1) ++allowed;
        cores = std::min(cores, allowed);
    }
#endif
    return cores;
}

#ifdef SS_BACKEND_VULKAN
bool can_train(int index, const backend::DeviceInfo& device) {
    // Some loaders expose duplicate UUIDs. The backend selects only the
    // first matching ordinal and cannot select a device without an identity.
    return device.usable && device.issue == backend::DeviceIssue::NoneKnown &&
        std::string_view(device.type) != "cpu" && device.vram_bytes > 0 &&
        !device.uuid.empty() && backend::device_resolve(device.uuid, true) == index;
}
#endif

bool masks_enabled(const TrainConfig& config) {
    return resolve_train_mask_mode(config) != ResolvedMaskMode::Off || !config.roi_region.empty();
}

int decoders(const TrainConfig& config) {
    const DataManagerConfig dm;
    return dm.workers_rgb + (masks_enabled(config) ? dm.workers_rgb / 2 : 0) +
        (config.load_depths ? dm.workers_depth : 0) + (config.load_normals ? dm.workers_normal : 0);
}

struct Extent {
    int w, h;
    Bytes pixels() const { return Bytes(w) * Bytes(h); }
};

Extent loaded_extent(const TrainConfig& config, const stream_input::ImageFacts& probe) {
    const double divisor = std::max(1.0, static_cast<double>(config.train_resolution_divisor));
    const auto rounded = [&](double extent) {
        const auto& mode = config.downscale_rounding_mode;
        return std::max(1, int(mode == "ceil" ? std::ceil(extent) : mode == "round" ? std::round(extent) : std::floor(extent)));
    };
    Extent size{rounded(probe.width / divisor), rounded(probe.height / divisor)};
    if (config.max_resolution > 0 && std::max(size.w, size.h) > config.max_resolution) {
        const double scale = double(config.max_resolution) / std::max(size.w, size.h);
        size = {rounded(size.w * scale), rounded(size.h * scale)};
    }
    return size;
}

int coarsest_stage(const TrainConfig& config, const ProbeTable& facts) {
    if (!config.progressive_resolution.value_or(true)) return 1;
    if (!config.progressive_resolution_schedule.empty())
        return progressive::parse_setpoints(config.progressive_resolution_schedule).front().second;
    if (config.progressive_resolution.has_value()) return config.progressive_resolution_start;
    // The actual first stage uses the median loaded short side. Use the
    // maximum upper bound here because probes do not identify training cameras.
    int short_side = 0;
    for (const auto& item : facts) {
        const auto size = loaded_extent(config, item.second);
        short_side = std::max(short_side, std::min(size.w, size.h));
    }
    return progressive::automatic_start_divisor(short_side, config.progressive_resolution_min_pixels);
}

Bytes grid_cells(const TrainVec3i& shape) {
    return times(times(positive(shape[0]), positive(shape[1])), positive(shape[2]));
}

// Apart from the main model, state.tar contains per-camera appearance tables.
Bytes camera_state(const TrainConfig& config, Bytes views) {
    Bytes row = 4096;  // PPISP, camera/validation records, optional auxiliary tables
    if (config.use_bilateral_grid)
        row = add(row, times(grid_cells(config.bilagrid_shape), 12 * sizeof(float)));
    if (config.use_bilateral_grid_for_geometry)
        row = add(row, times(grid_cells(config.bilagrid_shape_geometry),
                             ((config.load_depths ? 2 : 0) + (config.load_normals ? 3 : 0)) * sizeof(float)));
    if (config.use_calib_warp)
        row = add(row, times(times(positive(config.calib_warp_grid), positive(config.calib_warp_grid)),
                             (config.calib_warp_parallax ? 4 : 2) * sizeof(float)));
    return times(row, views);
}

}  // namespace

Inventory machine_inventory(const std::string& name, const std::filesystem::path& storage, const Limits& limits) {
    Inventory result;
    auto& capacities = result.resources;
    capacities.id = name;
    result.cpu_name = cpu_name();
    result.total_cores = logical_processors();
    result.total_ram = total_ram();
    std::error_code error;
    const auto space = std::filesystem::space(storage, error);
    constexpr auto unknown = std::numeric_limits<std::uintmax_t>::max();
    result.total_disk = !error && space.capacity != unknown ? space.capacity : 0;
    const Bytes disk = !error && space.available != unknown && space.available > kFreeDiskFloor
        ? space.available - kFreeDiskFloor : 0;
    capacities.disk_bytes = std::min(disk, limits.disk_bytes.value_or(disk));
    const Bytes ram = available_ram();
    capacities.ram_bytes = std::min(ram, limits.ram_bytes.value_or(ram));
    const unsigned cores = available_cores();
    capacities.cores = std::min(cores, limits.cores.value_or(cores));
#ifdef SS_BACKEND_VULKAN
    capacities.capabilities = {TaskKind::Train, TaskKind::Benchmark, TaskKind::Evaluate};
#ifdef SS_TOOL_PARTITION
    capacities.capabilities.push_back(TaskKind::PartitionSplit);
    capacities.capabilities.push_back(TaskKind::PartitionMerge);
#endif
#ifdef SS_TOOL_SFM
    capacities.capabilities.insert(capacities.capabilities.end(), {TaskKind::Extract, TaskKind::Match, TaskKind::Map});
#endif
#ifdef SS_TOOL_SAM
    capacities.capabilities.push_back(TaskKind::Mask);
#endif
#ifdef SS_TOOL_GEOMETRY
    capacities.capabilities.push_back(TaskKind::Geometry);
#endif
#ifdef SS_TOOL_MESH
    capacities.capabilities.push_back(TaskKind::Mesh);
#endif
    // These backend calls only enumerate physical devices; they never initialize
    // a logical device, pick the UI's device, or start the trainer.
    const int count = backend::device_count();
    result.gpu_names.reserve(count);
    result.gpu_uuids.reserve(count);
    result.gpu_drivers.reserve(count);
    result.gpu_totals.reserve(count);
    capacities.gpu_vram.reserve(count);
    for (int i = 0; i < count; ++i) {
        auto device = backend::device_info(i);
        const bool enabled = !limits.gpus ||
            std::find(limits.gpus->begin(), limits.gpus->end(), unsigned(i)) != limits.gpus->end();
        Bytes memory = enabled && can_train(i, device) ? backend::device_vram_headroom(i) : 0;
        if (std::string_view(device.type) == "integrated") memory = std::min(memory, ram);
        capacities.gpu_vram.push_back(memory);
        result.gpu_names.emplace_back(device.name);
        result.gpu_uuids.push_back(std::move(device.uuid));
        result.gpu_drivers.emplace_back(device.driver);
        result.gpu_totals.push_back(device.vram_bytes);
    }
#endif
    return result;
}

std::string cluster_device(unsigned index) {
#ifdef SS_BACKEND_VULKAN
    if (index < static_cast<unsigned>(backend::device_count())) {
        auto device = backend::device_info(int(index));
        if (can_train(int(index), device)) return std::move(device.uuid);
    }
#else
    (void)index;
#endif
    throw std::invalid_argument("assigned Vulkan device is unavailable for cluster training");
}

std::uint64_t training_transfer_window(const TrainConfig& config, const Manifest& files) {
    // At most one source is held per DataManager decoder, with headroom for
    // a fetch-only path and a source nested under another view's lifetime.
    const auto slots = static_cast<std::size_t>(decoders(config) + 2);
    std::priority_queue<Bytes, std::vector<Bytes>, std::greater<Bytes>> largest;
    for (const auto& file : files) {
        if (file.role != FileRole::View) continue;
        if (largest.size() == slots) {
            if (file.blob.size <= largest.top()) continue;
            largest.pop();
        }
        largest.push(file.blob.size);
    }
    Bytes peak = 0;
    for (; !largest.empty(); largest.pop()) peak = add(peak, largest.top());
    return peak;
}

Requirements training_requirements(const TrainConfig& config, const Manifest& files, const ProbeTable& facts) {
    if (config.cache_images != "disk" || config.cap_max <= 0 || config.num_iterations <= 0 ||
        config.sh_degree < 0 || config.sh_degree > ColorBasis::kMaxShDegree ||
        config.sb_lobes < 0 || config.sb_lobes > ColorBasis::kMaxSbLobes)
        throw std::invalid_argument("invalid cluster training resource configuration");

    Bytes resident = 0, startup = 0, model_files = 0, resume_archive = 0, views = 0, all_pixels = 0;
    Bytes peak_pixels = 0, peak_source_pixels = 0, rgb_bytes = 3, derived = 0, largest_copy = 0;
    std::unordered_set<std::string_view> sources;
    const int copy_limit = 1 << 20;  // DataManager::decode_rgb_via_copy
    const double divisor = config.train_resolution_divisor;
    const int cache_base = divisor >= 2 && divisor <= copy_limit && divisor == std::floor(divisor) ? int(divisor) : 0;
    const bool cache = config.cache_downscaled_images && !(divisor > copy_limit);
    const int coarse = cache ? coarsest_stage(config, facts) : 1;
    for (const auto& file : files) {
        if (file.role != FileRole::View) {
            resident = add(resident, file.blob.size);  // Task-local copy, even for duplicate hashes.
            if (sources.insert(file.blob.sha256).second) resident = add(resident, file.blob.size);
            if (file.role == FileRole::Startup) startup = add(startup, file.blob.size);
            if (file.role == FileRole::Model) model_files = add(model_files, file.blob.size);
            const std::string_view path = file.path;
            if (file.role == FileRole::Checkpoint && path.size() >= 4 && path.substr(path.size() - 4) == ".tar")
                resume_archive = std::max(resume_archive, file.blob.size);
            continue;
        }
        const auto found = facts.find(file.blob.sha256);
        if (found == facts.end() || found->second.width <= 0 || found->second.height <= 0 ||
            found->second.channels < 1 || found->second.channels > 4)
            throw std::invalid_argument("cluster training view is missing valid dimensions: " + file.path);
        const auto& probe = found->second;
        const Extent loaded = loaded_extent(config, probe);
        ++views;
        all_pixels = add(all_pixels, loaded.pixels());
        peak_pixels = std::max(peak_pixels, loaded.pixels());
        peak_source_pixels = std::max(peak_source_pixels, Extent{probe.width, probe.height}.pixels());
        rgb_bytes = std::max(rgb_bytes, Bytes{3} * pixel_dtype_size(probe.dtype));
        if (!cache || probe.cache_format == dscache::Format::None || probe.dtype == PixelDType::FLOAT32)
            continue;
        const Extent base = cache_base ? Extent{
            dscache::scaled_side(probe.width, cache_base, config.downscale_rounding_mode),
            dscache::scaled_side(probe.height, cache_base, config.downscale_rounding_mode)}
            : Extent{probe.width, probe.height};
        // Include the levels a configured stage can use, with room for
        // container overhead and poorly compressible PNG/JPEG copies.
        for (int factor = cache_base ? cache_base : 2; factor <= copy_limit; factor *= 2) {
            const int relative = cache_base ? factor / cache_base : factor;
            const Extent copy{progressive::scaled_extent(base.w, relative), progressive::scaled_extent(base.h, relative)};
            if (copy.w < progressive::scaled_extent(loaded.w, coarse) ||
                copy.h < progressive::scaled_extent(loaded.h, coarse)) break;
            const Bytes estimate = add(16 * 1024, times(copy.pixels(), 2 * Bytes(probe.channels) * pixel_dtype_size(probe.dtype)));
            derived = add(derived, estimate);
            largest_copy = std::max(largest_copy, estimate);
        }
    }

    // No parsed frusta at admission: the view count (including modalities)
    // bounds source cameras, and some camera models can split into cube faces.
    const Bytes camera_bytes = camera_state(config, times(views, config.warp_to_pinhole || config.warp_spherical_to_pinhole ? 6 : 1));
    const auto images = static_cast<int64_t>(std::min<Bytes>(views, std::numeric_limits<int64_t>::max()));
    double requested = config.train_batch_size;
    if (requested <= 0) {
        requested = std::round(wanted_batch({config.batch_reference, config.batch_exponent}, double(images)));
        // A splat seen in only one camera is the conservative limit for this rule.
        if (config.min_renders_per_refine > 0)
            requested = std::max(requested, std::ceil(double(config.min_renders_per_refine) * double(images)));
    }
    const Bytes batch = static_cast<Bytes>(limit_batch_size(requested, images,
        config.train_batch_size > 0 ? 0 : config.max_train_batch_size));
    const Bytes step_pixels = times(peak_pixels, batch);
    const Bytes splats = positive(config.cap_max);
    const ColorBasis basis{config.sh_degree, config.sb_lobes};
    const Bytes model = times(splats, (14 + 3 * Bytes(basis.coeffs())) * sizeof(float));
    const Bytes ply = times(splats, (splat_ply_row_floats(basis) + config.export_refinement_score) * sizeof(float));
    // Native uncompressed tar: parameters + two optimizer moments, densify /
    // per-splat counters and projective state, plus headers and appearance tables.
    const Bytes inference = add(4 * MiB, add(model, camera_bytes));
    const Bytes archive = add(times(inference, 3), times(splats, 160));
    const Bytes background_pixels = config.background_mode == "skybox" || resume_archive ?
        times(2 * positive(config.background_export_height), positive(config.background_export_height)) : 0;
    const Bytes full_save = add(add(archive, ply), times(background_pixels, 8));
    const Bytes lightweight_save = add(add(inference, ply), times(background_pixels, 8));
    const Bytes periodic = config.steps_per_save > 0 ? (config.num_iterations - 1) / config.steps_per_save : 0;
    Bytes saves = full_save;  // A clean stop always writes a resumable final checkpoint.
    if (periodic) saves = add(saves, config.save_only_latest_checkpoint ? full_save :
        times(periodic, config.save_full_checkpoint ? full_save : lightweight_save));
    if (config.validation_fraction > 0 && config.early_stop_restore_best) saves = add(saves, inference);
    const Bytes adapt = resume_archive ? std::max(resume_archive, archive) : 0;
    const Bytes eval_and_roi = times(all_pixels, (config.save_eval_images ? 16 : 0) + (!config.roi_region.empty() ? 4 : 0));
    const Bytes transfer = training_transfer_window(config, files);
    // Include source blobs (partial -> verified is an atomic rename) and their
    // separate task-local staged copies. Only rolling views, not the dataset.
    const Bytes staging = add(resident, times(transfer, 2));
    // Several workers can race to encode a derived copy before it appears.
    const DataManagerConfig dm;
    const Bytes copies = add(derived, times(largest_copy, dm.workers_rgb));
    Requirements need;
    need.gpu = true;
    need.cores = 1;  // At least one logical core; decoder workers can oversubscribe it.
    need.disk_bytes = add(256 * MiB, add(staging, add(copies, add(saves, add(adapt, eval_and_roi)))));

    // Bounded queued batches and active full-size decoders, plus native save
    // snapshot/writer, input parse, and Vulkan process/driver overhead.
    const Bytes host_batches = times(step_pixels, (dm.prefetch_batches + 3) * (rgb_bytes + 6));
    const Bytes decode = times(peak_source_pixels, times(24, std::min<Bytes>(views, decoders(config) + 2)));
    const Bytes parse = add(times(startup, 3), times(camera_bytes, 2));
    const Bytes writer = add(3 * kFileBufferBytes + 16 * MiB, times(background_pixels, 64));
    need.ram_bytes = add(GiB, add(parse, add(host_batches, add(decode,
        add(writer, std::max({times(model, 2), archive, times(adapt, 2)}))))));
    // vram-high-res.md observes ~60–141 bytes/pixel (RGB through RGB +
    // geometry); TrainForecast's first densify step adds 28 bytes per cap
    // splat. Reserve for visible pairs/gradients as well as persistent state.
    const Bytes render = times(step_pixels, 96 + (config.load_depths ? 40 : 0) + (config.load_normals ? 40 : 0));
    const Bytes pairs = times(splats, add(160, times(config.split_batch ? 1 : batch, 128)));
    need.vram_bytes = add(512 * MiB, add(archive, add(model, add(render, pairs))));

    // Evaluation can keep multiple weight sets loaded at once. Budget FP32
    // weights (up to 4x for byte storage), raw reads, and a host upload copy.
    need.ram_bytes = add(need.ram_bytes, times(model_files, 9));
    need.vram_bytes = add(need.vram_bytes, times(model_files, 4));
    return need;
}

}  // namespace spirula::cluster
