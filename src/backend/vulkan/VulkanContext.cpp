#include "backend/vulkan/VulkanContext.h"
#include "i18n/catalog/Data.h"

#include "backend/api/BackendRuntime.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <iterator>
#include <thread>
#include <vector>
#include "core/CrashNotes.h"
#include "core/Env.h"
#include "core/GpuStall.h"
#include "core/VulkanDeviceSelection.h"
#include "core/VulkanMemoryBudget.h"
#ifdef _WIN32
#include "core/HostMemory.h"
#endif

namespace backend {

namespace sel = spirula::vkselect;

namespace vk {

// --- sticky error (definition of backend::last_error lives in
// VulkanRuntime.cpp; it reads these) ---
std::mutex g_error_mutex;
std::string g_error;

// Live device_malloc byte total, defined in VulkanRuntime.cpp; read below by
// backend::memory_usage() for the process VRAM figure.
extern std::atomic<uint64_t> g_device_bytes;
extern std::atomic<uint64_t> g_device_peak_bytes;

void set_error(const char* what, VkResult result) {
    std::lock_guard<std::mutex> lock(g_error_mutex);
    if (!g_error.empty()) return;  // sticky: keep the FIRST error
    g_error = what;
    if (result != VK_SUCCESS) {
        g_error += " (VkResult ";
        g_error += std::to_string((int)result);
        g_error += ")";
    }
}

namespace {

using sel::deviceTypeName;

VkDeviceSize device_local_vram(VkPhysicalDevice pd) {
    VkPhysicalDeviceMemoryProperties mp;
    vkGetPhysicalDeviceMemoryProperties(pd, &mp);
    VkDeviceSize total = 0;
    for (uint32_t i = 0; i < mp.memoryHeapCount; i++)
        if (mp.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT)
            total += mp.memoryHeaps[i].size;
    return total;
}

// Compute queue family with timestamp support preferred.
uint32_t pick_compute_queue_family(VkPhysicalDevice pd) {
    uint32_t n = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(pd, &n, nullptr);
    std::vector<VkQueueFamilyProperties> qf(n);
    vkGetPhysicalDeviceQueueFamilyProperties(pd, &n, qf.data());
    uint32_t best = UINT32_MAX;
    for (uint32_t i = 0; i < n; i++) {
        if (!(qf[i].queueFlags & VK_QUEUE_COMPUTE_BIT)) continue;
        if (best == UINT32_MAX) best = i;
        if (qf[i].timestampValidBits > 0) return i;
    }
    return best;
}

bool has_extension(VkPhysicalDevice pd, const char* name);

struct DeviceProbe {
    bool required_ok = false;
    const char* unusable = nullptr;  // why required_ok is false
    bool atomic_float = false;
    bool atomic_float_xchg = false;  // shaderBufferFloat32Atomics
    bool shader_int64 = false;
    bool shader_int8 = false;
    uint32_t queue_family = UINT32_MAX;
    VkDriverId driver_id = (VkDriverId)0;  // 0 when the device predates 1.2
    VkPhysicalDeviceProperties props{};
    VkPhysicalDeviceSubgroupProperties subgroup{};
    // VK_EXT_subgroup_size_control can pin compute pipelines within [min, max].
    bool subgroup_control = false;
    uint32_t min_subgroup = 0, max_subgroup = 0;
    uint32_t max_workgroup_subgroups = 0;
};

DeviceProbe probe_device(VkPhysicalDevice pd) {
    DeviceProbe out;

    VkPhysicalDeviceVulkan12Features f12{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
    VkPhysicalDeviceShaderAtomicFloatFeaturesEXT fatomic{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_ATOMIC_FLOAT_FEATURES_EXT};
    f12.pNext = &fatomic;
    VkPhysicalDeviceFeatures2 f2{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    f2.pNext = &f12;
    vkGetPhysicalDeviceFeatures2(pd, &f2);

    out.subgroup.sType =
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES;
    VkPhysicalDeviceProperties2 p2{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
    p2.pNext = &out.subgroup;
    vkGetPhysicalDeviceProperties2(pd, &p2);
    out.props = p2.properties;
    if (out.props.apiVersion >= VK_API_VERSION_1_2) {
        VkPhysicalDeviceDriverProperties drv{
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES};
        VkPhysicalDeviceProperties2 dp2{
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
        dp2.pNext = &drv;
        vkGetPhysicalDeviceProperties2(pd, &dp2);
        out.driver_id = drv.driverID;
    }

    if (has_extension(pd, VK_EXT_SUBGROUP_SIZE_CONTROL_EXTENSION_NAME)) {
        VkPhysicalDeviceSubgroupSizeControlFeaturesEXT sgc{
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_SIZE_CONTROL_FEATURES_EXT};
        VkPhysicalDeviceFeatures2 sf2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
        sf2.pNext = &sgc;
        vkGetPhysicalDeviceFeatures2(pd, &sf2);
        VkPhysicalDeviceSubgroupSizeControlPropertiesEXT sp{
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_SIZE_CONTROL_PROPERTIES_EXT};
        VkPhysicalDeviceProperties2 sp2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
        sp2.pNext = &sp;
        vkGetPhysicalDeviceProperties2(pd, &sp2);
        out.subgroup_control = sgc.subgroupSizeControl && sgc.computeFullSubgroups &&
                               (sp.requiredSubgroupSizeStages & VK_SHADER_STAGE_COMPUTE_BIT);
        out.min_subgroup = sp.minSubgroupSize;
        out.max_subgroup = sp.maxSubgroupSize;
        out.max_workgroup_subgroups = sp.maxComputeWorkgroupSubgroups;
    }
    // 64 is the widest the kernels are tested at (AMD GCN has nothing narrower).
    const uint32_t narrowest =
        out.subgroup_control ? out.min_subgroup : out.subgroup.subgroupSize;

    out.queue_family = pick_compute_queue_family(pd);
    if (out.props.apiVersion < VK_API_VERSION_1_2 || !f12.bufferDeviceAddress ||
        !f12.timelineSemaphore || out.queue_family == UINT32_MAX)
        out.unusable = "needs Vulkan 1.2 + bufferDeviceAddress + timelineSemaphore";
    else if (narrowest > 64)
        out.unusable = "needs compute subgroups of 64 lanes or fewer";
    out.required_ok = out.unusable == nullptr;
    out.atomic_float = fatomic.shaderBufferFloat32AtomicAdd;
    out.atomic_float_xchg = fatomic.shaderBufferFloat32Atomics;
    // Optional: without shaderInt64 the pipeline layer loads the ".noint64"
    // blob variants (32-bit index emulation); with shaderInt8 (+ 8-bit
    // storage, near-universally paired) it loads the native ".int8" ones.
    out.shader_int64 = f2.features.shaderInt64;
    out.shader_int8 = f12.shaderInt8 && f12.storageBuffer8BitAccess;
    return out;
}

// Keyed on the driver ID, not the vendor: Mesa's Dozen (Vulkan over D3D12)
// reports AMD's vendor ID too. Native fp32 buffer atomics start at RDNA3, and
// RADV trains correctly on the older GPUs through the same CAS-loop shaders.
bool amd_windows_emulated_fadd(const DeviceProbe& p) {
#ifdef _WIN32
    return p.props.vendorID == 0x1002 &&
           p.driver_id == VK_DRIVER_ID_AMD_PROPRIETARY && !p.atomic_float;
#else
    (void)p;
    return false;
#endif
}

// RDNA4 by PCI id (RADV and AMD's Windows driver name these devices
// differently; both report the ids): Navi 48 0x7550/0x7551, Navi 44 0x7590,
// as in ROCm's rocm_agent_enumerator.
bool amd_rdna4(const DeviceProbe& p) {
    const bool driver = p.driver_id == VK_DRIVER_ID_MESA_RADV ||
                        p.driver_id == VK_DRIVER_ID_AMD_PROPRIETARY;
    return p.props.vendorID == 0x1002 && driver &&
           (p.props.deviceID == 0x7550 || p.props.deviceID == 0x7551 ||
            p.props.deviceID == 0x7590);
}

// What is left once Context::init has applied its workarounds.
backend::DeviceIssue device_issue(const DeviceProbe& p) {
    if (amd_windows_emulated_fadd(p) && !p.atomic_float_xchg)
        return backend::DeviceIssue::AmdWindowsFloatAtomics;
    return backend::DeviceIssue::NoneKnown;
}

bool has_extension(VkPhysicalDevice pd, const char* name) {
    uint32_t n = 0;
    vkEnumerateDeviceExtensionProperties(pd, nullptr, &n, nullptr);
    std::vector<VkExtensionProperties> exts(n);
    vkEnumerateDeviceExtensionProperties(pd, nullptr, &n, exts.data());
    for (const auto& e : exts)
        if (std::strcmp(e.extensionName, name) == 0) return true;
    return false;
}

bool has_instance_layer(const char* name) {
    uint32_t n = 0;
    vkEnumerateInstanceLayerProperties(&n, nullptr);
    std::vector<VkLayerProperties> layers(n);
    vkEnumerateInstanceLayerProperties(&n, layers.data());
    for (const auto& l : layers)
        if (std::strcmp(l.layerName, name) == 0) return true;
    return false;
}

bool has_instance_extension(const char* name) {
    static const std::vector<VkExtensionProperties> exts = [] {
        uint32_t n = 0;
        vkEnumerateInstanceExtensionProperties(nullptr, &n, nullptr);
        std::vector<VkExtensionProperties> v(n);
        vkEnumerateInstanceExtensionProperties(nullptr, &n, v.data());
        return v;
    }();
    for (const auto& e : exts)
        if (std::strcmp(e.extensionName, name) == 0) return true;
    return false;
}

// A driver that only implements a subset of Vulkan (MoltenVK, the sole
// driver on macOS) is hidden from vkEnumeratePhysicalDevices unless the
// instance opts in, and vkCreateInstance fails outright with
// VK_ERROR_INCOMPATIBLE_DRIVER when it is the only one installed. Opting in
// costs nothing where no such driver exists: the extension is simply absent.
//
// Both instances this file creates -- the throwaway one in
// enumerate_devices() and the real one in Context::init() -- go through here,
// so they see the same device list.
void enable_portability(VkInstanceCreateInfo& ici,
                        std::vector<const char*>& exts) {
    if (!has_instance_extension(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME))
        return;
    exts.push_back(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
    ici.flags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
    ici.enabledExtensionCount = (uint32_t)exts.size();
    ici.ppEnabledExtensionNames = exts.data();
}

// MoltenVK tuning, on every instance this file creates. The names reach a
// layer no other driver answers to, so this is inert everywhere else.
//
// Fast math: MoltenVK hands the Metal compiler -ffast-math for every shader
// unless told otherwise, which is a wider licence than the CUDA build takes.
// With it on, msloss_parity, optimgeo_parity and meshing_parity all exceed
// their tolerance against the CUDA reference, and all three pass with it off.
// Correctness first; SS_VK_FAST_MATH=1 puts it back for A/B timing.
//
// Log level: MoltenVK narrates instance and device lifetime at Info (2). The
// enumeration instance alone would print two lines per run, so hold it to
// errors (1) unless SS_VK_VERBOSE asks for the rest.
struct MvkSettings {
    int32_t fast_math;
    int32_t log_level;
    VkLayerSettingEXT items[2];
    VkLayerSettingsCreateInfoEXT create_info{
        VK_STRUCTURE_TYPE_LAYER_SETTINGS_CREATE_INFO_EXT};

    MvkSettings() {
        const char* fm = spirula::env("VK_FAST_MATH");
        fast_math = fm && fm[0] == '1' ? 1 : 0;
        log_level = spirula::env("VK_VERBOSE") ? 2 : 1;
        items[0] = {"MoltenVK", "MVK_CONFIG_FAST_MATH_ENABLED",
                    VK_LAYER_SETTING_TYPE_INT32_EXT, 1, &fast_math};
        items[1] = {"MoltenVK", "MVK_CONFIG_LOG_LEVEL",
                    VK_LAYER_SETTING_TYPE_INT32_EXT, 1, &log_level};
        create_info.settingCount = (uint32_t)std::size(items);
        create_info.pSettings = items;
    }
};

// `s` must outlive the vkCreateInstance call it is attached to.
void enable_mvk_settings(VkInstanceCreateInfo& ici,
                         std::vector<const char*>& exts, MvkSettings& s) {
    if (!has_instance_extension(VK_EXT_LAYER_SETTINGS_EXTENSION_NAME)) return;
    exts.push_back(VK_EXT_LAYER_SETTINGS_EXTENSION_NAME);
    ici.enabledExtensionCount = (uint32_t)exts.size();
    ici.ppEnabledExtensionNames = exts.data();
    s.create_info.pNext = ici.pNext;
    ici.pNext = &s.create_info;
}

// --- device enumeration / selection (backs the backend::device_* API) ---
// Listing uses a throwaway instance, so it never initializes the Context
// singleton; selection resolves through the shared UUID-carrying helper.

using EnumeratedDevice = sel::DeviceRecord;

// Identity from device_select/device_select_identity, so an explicit choice is
// not an ordinal that a later enumeration can reinterpret.
std::atomic<bool> g_requested_uuid_set{false};
uint8_t g_requested_uuid[VK_UUID_SIZE] = {};
std::atomic<bool> g_context_created{false};
std::atomic<bool> g_context_uuid_set{false};
uint8_t g_context_uuid[VK_UUID_SIZE] = {};
std::mutex g_selection_error_mutex;
std::string g_selection_error;
void set_selection_error(const std::string& error) {
    std::lock_guard<std::mutex> lock(g_selection_error_mutex);
    g_selection_error = error;
}
std::string selection_error() {
    std::lock_guard<std::mutex> lock(g_selection_error_mutex);
    return g_selection_error;
}

struct EnumerationInstance {
    VkInstance handle = VK_NULL_HANDLE;

    EnumerationInstance() {
        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        app.pApplicationName = "Spirula Studio";
        app.apiVersion = VK_API_VERSION_1_2;
        VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        ici.pApplicationInfo = &app;
        std::vector<const char*> inst_exts;
        enable_portability(ici, inst_exts);
        MvkSettings mvk;
        enable_mvk_settings(ici, inst_exts, mvk);
        if (vkCreateInstance(&ici, nullptr, &handle) != VK_SUCCESS) handle = VK_NULL_HANDLE;
    }

    ~EnumerationInstance() {
        if (handle) vkDestroyInstance(handle, nullptr);
    }
    EnumerationInstance(const EnumerationInstance&) = delete;
    EnumerationInstance& operator=(const EnumerationInstance&) = delete;

    std::vector<VkPhysicalDevice> devices() const {
        uint32_t n = 0;
        if (!handle || vkEnumeratePhysicalDevices(handle, &n, nullptr) != VK_SUCCESS || !n)
            return {};
        std::vector<VkPhysicalDevice> out(n);
        if (vkEnumeratePhysicalDevices(handle, &n, out.data()) != VK_SUCCESS) return {};
        out.resize(n);
        return out;
    }
};

struct Enumeration {
    std::vector<EnumeratedDevice> devices;
    std::vector<backend::DeviceIssue> issues;  // parallel to devices
};

const Enumeration& enumeration() {
    static const Enumeration list = [] {
        Enumeration out;
        const EnumerationInstance inst;
        const auto devices = inst.devices();
        const auto n = devices.size();
        for (uint32_t i = 0; i < n; i++) {
            DeviceProbe p = probe_device(devices[i]);
            EnumeratedDevice d;
            d.index = (int)i;
            sel::probeIdentity(devices[i], &d);
            if (d.driver.empty()) d.driver = std::to_string(d.props.driverVersion);
            d.vram_bytes = (uint64_t)device_local_vram(devices[i]);
            d.usable = p.required_ok;
            if (!p.required_ok) d.unusable_reason = p.unusable;
            out.devices.push_back(std::move(d));
            out.issues.push_back(device_issue(p));
        }
        return out;
    }();
    return list;
}

const std::vector<EnumeratedDevice>& enumerate_devices() {
    return enumeration().devices;
}

// Selection precedence: backend::device_select (ordinal or identity) >
// SS_VK_DEVICE > Auto. -1 if nothing usable matches.
int resolve_device_index() {
    const std::vector<EnumeratedDevice>& list = enumerate_devices();

    if (g_requested_uuid_set.load()) {
        sel::Request r = sel::parseRequest(sel::uuidSelector(g_requested_uuid));
        r.explicit_request = true;
        sel::Resolution res = sel::resolveRequest(r, list);
        return res.ok() ? res.device.index : -1;
    }

    // Auto and SS_VK_DEVICE both come from the shared resolver. An unusable
    // match is reported with the runtime's own wording before it fails.
    const char* env = spirula::env("VK_DEVICE");
    const bool from_env = env && env[0];
    sel::Resolution res = sel::resolveRequest(sel::requestFrom("", false), list);
    if (res.status == sel::ResolveStatus::Unusable && from_env) {
        std::fprintf(stderr, "[spirula-vk] %s\n",
            spirula::i18n::format(
                spirula::i18n::msg::data::vk_device_lacks_features,
                {res.device.name, res.device.unusable_reason}).c_str());
        return -1;
    }
    if (!res.ok()) {
        if (res.status != sel::ResolveStatus::NoDevice)
            std::fprintf(stderr, "[spirula-vk] %s\n", res.error.c_str());
        return -1;
    }
    return res.device.index;
}

// Public index for the live UUID; context and list enumerations may differ.
int context_device_index() {
    if (!g_context_uuid_set.load()) return -1;
    return sel::findByUuid(enumerate_devices(), g_context_uuid);
}
}  // namespace

Context& Context::get() {
    static Context ctx;
    return ctx;
}

Context::Context() { init(); }

void Context::init() {
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "Spirula Studio";
    app.apiVersion = VK_API_VERSION_1_2;

    VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ici.pApplicationInfo = &app;
    std::vector<const char*> inst_exts;
    enable_portability(ici, inst_exts);
    const char* validation = "VK_LAYER_KHRONOS_validation";
    if (const char* env = spirula::env("VK_VALIDATION");
        env && env[0] == '1') {
        if (has_instance_layer(validation)) {
            ici.enabledLayerCount = 1;
            ici.ppEnabledLayerNames = &validation;
        } else {
            std::fprintf(stderr,
                "[spirula-vk] SS_VK_VALIDATION=1 ignored: %s is not installed "
                "(it comes with the Vulkan SDK)\n", validation);
        }
    }

    MvkSettings mvk;
    enable_mvk_settings(ici, inst_exts, mvk);

    VkResult r = vkCreateInstance(&ici, nullptr, &_instance);
    if (r != VK_SUCCESS) {
        set_error("vkCreateInstance failed", r);
        return;
    }

    uint32_t n = 0;
    vkEnumeratePhysicalDevices(_instance, &n, nullptr);
    std::vector<VkPhysicalDevice> devices(n);
    vkEnumeratePhysicalDevices(_instance, &n, devices.data());
    if (n == 0) {
        set_error("no Vulkan devices found", VK_SUCCESS);
        return;
    }

    // Resolve against records built from THIS instance: an ordinal from the
    // throwaway enumeration must never index these devices, only the UUID.
    std::vector<EnumeratedDevice> here;
    here.reserve(n);
    for (uint32_t i = 0; i < n; i++) {
        DeviceProbe pr = probe_device(devices[i]);
        EnumeratedDevice d;
        d.index = (int)i;
        sel::probeIdentity(devices[i], &d);
        d.vram_bytes = (uint64_t)device_local_vram(devices[i]);
        d.usable = pr.required_ok;
        if (!pr.required_ok) d.unusable_reason = pr.unusable;
        here.push_back(std::move(d));
    }
    // Precedence: an explicit identity request, else SS_VK_DEVICE, else Auto.
    sel::Request req = g_requested_uuid_set.load()
                           ? sel::parseRequest(sel::uuidSelector(g_requested_uuid))
                           : sel::requestFrom("", false);
    req.explicit_request = req.explicit_request || g_requested_uuid_set.load();
    const sel::Resolution chosen = sel::resolveRequest(req, here);
    if (!chosen.ok()) {
        set_error(chosen.error.c_str(), VK_SUCCESS);
        return;
    }

    _physical = devices[chosen.device.index];
    spirula::set_crash_note_line("gpu (training)", sel::reportLine(here[chosen.device.index]));
    const DeviceProbe probe = probe_device(_physical);
    if (!probe.required_ok) {
        set_error("selected Vulkan device lost required features", VK_SUCCESS);
        return;
    }
    _queue_family = probe.queue_family;
    _device_name = probe.props.deviceName;
    vkGetPhysicalDeviceMemoryProperties(_physical, &_mem_props);

    // Queue family timestamp support (for event timing).
    {
        uint32_t qn = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(_physical, &qn, nullptr);
        std::vector<VkQueueFamilyProperties> qf(qn);
        vkGetPhysicalDeviceQueueFamilyProperties(_physical, &qn, qf.data());
        _caps.timestamps = qf[_queue_family].timestampValidBits > 0;
    }
    _caps.timestamp_period_ns = probe.props.limits.timestampPeriod;
    _caps.subgroup_size = probe.subgroup.subgroupSize;
    _caps.max_push_constants = probe.props.limits.maxPushConstantsSize;
    _caps.max_workgroup_invocations =
        probe.props.limits.maxComputeWorkGroupInvocations;
    _caps.max_workgroup_size_x = probe.props.limits.maxComputeWorkGroupSize[0];
    _caps.max_workgroup_subgroups = probe.max_workgroup_subgroups;
    _caps.max_shared_memory = probe.props.limits.maxComputeSharedMemorySize;
    _caps.non_coherent_atom_size = probe.props.limits.nonCoherentAtomSize;
    _caps.float32_atomic_add = probe.atomic_float;
    _caps.shader_int64 = probe.shader_int64;
    _caps.shader_int8 = probe.shader_int8;

    float prio = 1.0f;
    VkDeviceQueueCreateInfo qci{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qci.queueFamilyIndex = _queue_family;
    qci.queueCount = 1;
    qci.pQueuePriorities = &prio;

    VkPhysicalDeviceVulkan12Features f12{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
    f12.bufferDeviceAddress = VK_TRUE;
    f12.timelineSemaphore = VK_TRUE;
    // Optional: native byte access for the ".int8" blob variants (both
    // features are core-optional in 1.2, no extension needed).
    if (_caps.shader_int8) {
        f12.shaderInt8 = VK_TRUE;
        f12.storageBuffer8BitAccess = VK_TRUE;
    }

    VkPhysicalDeviceShaderAtomicFloatFeaturesEXT fatomic{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_ATOMIC_FLOAT_FEATURES_EXT};
    fatomic.shaderBufferFloat32AtomicAdd = VK_TRUE;

    // SS_VK_NATIVE_ATOMICS=0/1 force CAS / native float add in every kernel,
    // SS_VK_NATIVE_INT64=0 and SS_VK_NATIVE_INT8=0 the emulation blobs: A/B
    // timing and fallback coverage. Device features stay enabled.
    if (const char* env = spirula::env("VK_NATIVE_ATOMICS");
        env && env[0] == '0')
        _caps.float32_atomic_add = false;
    if (const char* env = spirula::env("VK_NATIVE_INT64");
        env && env[0] == '0')
        _caps.shader_int64 = false;
    if (const char* env = spirula::env("VK_NATIVE_INT8");
        env && env[0] == '0')
        _caps.shader_int8 = false;
    const bool amd_windows = amd_windows_emulated_fadd(probe);
    // 13 of its 148 ".int8" blobs crash that driver's compiler (ppl_fwd among
    // them), and their gindex_t loads index before casting, as the CAS did.
    if (amd_windows) _caps.shader_int8 = false;
#ifdef _WIN32
    // Only Windows blobs carry the path. SS_VK_XCHG_FLOAT_ADD=0/1 overrides the
    // detection; with SS_VK_NATIVE_ATOMICS=0 it runs on any device.
    _caps.xchg_float_add = amd_windows;
    if (const char* env = spirula::env("VK_XCHG_FLOAT_ADD"); env && env[0])
        _caps.xchg_float_add = env[0] != '0';
#endif

    std::vector<const char*> extensions;
    // Enabling this one is mandatory, not optional: the spec forbids creating
    // a device from a physical device that advertises it without it in the
    // list. Spelled out rather than using the header macro, which lives
    // behind VK_ENABLE_BETA_EXTENSIONS.
    if (has_extension(_physical, "VK_KHR_portability_subset"))
        extensions.push_back("VK_KHR_portability_subset");
    // Shader blobs carry NonSemantic debug info (slangc -g2, for
    // profiler source correlation); a 1.2 device must enable this extension
    // for SPV_KHR_non_semantic_info to be legal (core in 1.3). Universally
    // present on current drivers; stripped-debug fallback not needed.
    if (has_extension(_physical,
                      VK_KHR_SHADER_NON_SEMANTIC_INFO_EXTENSION_NAME))
        extensions.push_back(VK_KHR_SHADER_NON_SEMANTIC_INFO_EXTENSION_NAME);
    const bool has_fatomic =
        has_extension(_physical, VK_EXT_SHADER_ATOMIC_FLOAT_EXTENSION_NAME);
    if (_caps.float32_atomic_add && has_fatomic) {
        extensions.push_back(VK_EXT_SHADER_ATOMIC_FLOAT_EXTENSION_NAME);
        f12.pNext = &fatomic;
        _caps.xchg_float_add = false;
        // Measured on a Radeon AI PRO R9700 with RADV and AMD's Windows driver;
        // other GPUs and drivers are untested.
        const char* env = spirula::env("VK_NATIVE_ATOMICS");
        _caps.slow_float_atomic_add =
            amd_rdna4(probe) && !(env && env[0] == '1');
    } else {
        _caps.float32_atomic_add = false;
#ifdef _WIN32
        if (_caps.xchg_float_add && has_fatomic && probe.atomic_float_xchg) {
            fatomic.shaderBufferFloat32AtomicAdd = VK_FALSE;
            fatomic.shaderBufferFloat32Atomics = VK_TRUE;
            extensions.push_back(VK_EXT_SHADER_ATOMIC_FLOAT_EXTENSION_NAME);
            f12.pNext = &fatomic;
        } else {
            _caps.xchg_float_add = false;
        }
#endif
    }

    // VK_EXT_memory_budget: lets memory_usage() report system-wide usage and
    // budget (no feature struct, just enable it). Widely supported; absence
    // just leaves the "in use" figure unavailable.
    if (has_extension(_physical, VK_EXT_MEMORY_BUDGET_EXTENSION_NAME)) {
        extensions.push_back(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
        _caps.memory_budget = true;
    }

    VkPhysicalDeviceSubgroupSizeControlFeaturesEXT fsgc{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_SIZE_CONTROL_FEATURES_EXT};
    if (probe.subgroup_control) {
        _caps.subgroup_min = probe.min_subgroup;
        _caps.subgroup_max = probe.max_subgroup;
        if (const char* env = spirula::env("VK_SUBGROUP"); env && env[0]) {
            const uint32_t w = (uint32_t)std::strtoul(env, nullptr, 10);
            if (w && !(w & (w - 1)))  // a power of two
                _caps.subgroup_force =
                    std::min(std::max(w, _caps.subgroup_min), _caps.subgroup_max);
        }
        extensions.push_back(VK_EXT_SUBGROUP_SIZE_CONTROL_EXTENSION_NAME);
        fsgc.subgroupSizeControl = VK_TRUE;
        fsgc.computeFullSubgroups = VK_TRUE;
        fsgc.pNext = f12.pNext;
        f12.pNext = &fsgc;
    }

    VkPhysicalDeviceFeatures features{};
    features.shaderInt64 = probe.shader_int64 ? VK_TRUE : VK_FALSE;

    VkDeviceCreateInfo dci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    dci.pNext = &f12;
    dci.queueCreateInfoCount = 1;
    dci.pQueueCreateInfos = &qci;
    dci.pEnabledFeatures = &features;
    dci.enabledExtensionCount = (uint32_t)extensions.size();
    dci.ppEnabledExtensionNames = extensions.data();

    r = vkCreateDevice(_physical, &dci, nullptr, &_device);
    if (r != VK_SUCCESS) {
        set_error("vkCreateDevice failed", r);
        _device = VK_NULL_HANDLE;
        return;
    }
    vkGetDeviceQueue(_device, _queue_family, 0, &_queue);

    VkSemaphoreTypeCreateInfo tci{VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO};
    tci.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
    tci.initialValue = 0;
    VkSemaphoreCreateInfo sci{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    sci.pNext = &tci;
    r = vkCreateSemaphore(_device, &sci, nullptr, &_timeline);
    if (r != VK_SUCCESS) {
        set_error("vkCreateSemaphore (timeline) failed", r);
        vkDestroyDevice(_device, nullptr);
        _device = VK_NULL_HANDLE;
        return;
    }

    // Poll-based waits by default on real GPUs; SS_VK_POLL_WAIT=0/1
    // forces either mode (mainly for A/B timing).
    _cpu_device = probe.props.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU;
    _poll_waits = !_cpu_device;
    if (const char* env = spirula::env("VK_POLL_WAIT"); env && env[0])
        _poll_waits = env[0] != '0';

    for (uint32_t i = 0; i < VK_UUID_SIZE; i++)
        g_context_uuid[i] = chosen.device.uuid[i];
    g_context_uuid_set.store(true);
    g_context_created.store(true);

    if (spirula::env("VK_VERBOSE")) {
        char subgroup[64];
        if (_caps.subgroup_force)
            std::snprintf(subgroup, sizeof(subgroup), "%u (SS_VK_SUBGROUP)",
                          _caps.subgroup_force);
        else if (_caps.subgroup_min == _caps.subgroup_max && _caps.subgroup_max)
            std::snprintf(subgroup, sizeof(subgroup), "%u (pinned)",
                          _caps.subgroup_max);
        else if (_caps.subgroup_max)
            std::snprintf(subgroup, sizeof(subgroup),
                          "%u..%u (pinned per kernel, device default %u)",
                          _caps.subgroup_min, _caps.subgroup_max,
                          _caps.subgroup_size);
        else
            std::snprintf(subgroup, sizeof(subgroup), "%u (unpinned)",
                          _caps.subgroup_size);
        std::fprintf(stderr,
            "[spirula-vk] using %s (%s), subgroup %s, push %uB, "
            "float-atomic-add %s, int64 %s, int8 %s, timestamps %s\n",
            _device_name.c_str(), deviceTypeName(probe.props.deviceType),
            subgroup, _caps.max_push_constants,
            _caps.float32_atomic_add ? (_caps.slow_float_atomic_add
                                            ? "native (CAS where listed)"
                                            : "native")
            : _caps.xchg_float_add   ? "EMULATED (exchange)"
                                     : "EMULATED",
            _caps.shader_int64 ? "native" : "EMULATED",
            _caps.shader_int8 ? "native" : "emulated",
            _caps.timestamps ? "yes" : "no");
    }
}

Context::~Context() {
    if (_device != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(_device);
        // Runs at exit: a throw escaping here would abort a run that succeeded.
        try {
            if (_shutdown_hook) _shutdown_hook();
        } catch (const std::exception& e) {
            std::fprintf(stderr, "[spirula-vk] teardown: %s\n", e.what());
        }
        vkDestroySemaphore(_device, _timeline, nullptr);
        vkDestroyDevice(_device, nullptr);
    }
    if (_instance != VK_NULL_HANDLE) vkDestroyInstance(_instance, nullptr);
}

uint64_t Context::submit(VkCommandBuffer cb) {
    std::lock_guard<std::mutex> lock(_submit_mutex);
    uint64_t value = _last_value + 1;

    VkTimelineSemaphoreSubmitInfo tsi{
        VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO};
    tsi.signalSemaphoreValueCount = 1;
    tsi.pSignalSemaphoreValues = &value;

    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.pNext = &tsi;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cb;
    si.signalSemaphoreCount = 1;
    si.pSignalSemaphores = &_timeline;

    VkResult r = vkQueueSubmit(_queue, 1, &si, VK_NULL_HANDLE);
    if (r != VK_SUCCESS) {
        set_error("vkQueueSubmit failed", r);
        return 0;
    }
    _last_value = value;
    return value;
}

bool Context::reached(uint64_t value) {
    uint64_t current = 0;
    return vkGetSemaphoreCounterValue(_device, _timeline, &current) ==
               VK_SUCCESS &&
           current >= value;
}

bool Context::wait(uint64_t value) {
    if (value == 0) return true;
    // Spin on the counter before the blocking wait to save the park/wake
    // round trip. It cannot replace that wait: reading the counter is a query,
    // not the host domain operation that makes device writes visible.
    if (_poll_waits) {
        const auto deadline = std::chrono::steady_clock::now() +
                              std::chrono::milliseconds(100);
        do {
            uint64_t current = 0;
            VkResult r =
                vkGetSemaphoreCounterValue(_device, _timeline, &current);
            if (r != VK_SUCCESS) {
                set_error("vkGetSemaphoreCounterValue failed", r);
                return false;
            }
            if (current >= value) break;
            std::this_thread::yield();
        } while (std::chrono::steady_clock::now() < deadline);
    }
    VkSemaphoreWaitInfo wi{VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO};
    wi.semaphoreCount = 1;
    wi.pSemaphores = &_timeline;
    wi.pValues = &value;
    spirula::GpuStallWatch watch(_cpu_device);
    for (;;) {
        VkResult r = vkWaitSemaphores(_device, &wi, spirula::GpuStallWatch::kSliceNs);
        if (r == VK_SUCCESS) return true;
        if (r != VK_TIMEOUT) {
            set_error("vkWaitSemaphores failed", r);
            return false;
        }
        uint64_t current = 0;
        r = vkGetSemaphoreCounterValue(_device, _timeline, &current);
        if (r != VK_SUCCESS) {
            set_error("vkGetSemaphoreCounterValue failed", r);
            return false;
        }
        if (watch.stalled(current)) {
            // A timeout does not stop queued work. Driver teardown can wait on
            // it forever, so neither stack unwinding nor atexit is safe here.
            std::fprintf(stderr,
                "Vulkan backend: the GPU stopped responding: no work finished for %.3g seconds "
                "(SS_GPU_STALL_SECONDS); terminating without driver teardown\n",
                watch.limit_seconds());
            std::fflush(stderr);
            std::_Exit(EXIT_FAILURE);
        }
    }
}

uint32_t Context::find_memory_type(uint32_t type_bits,
                                   VkMemoryPropertyFlags required) const {
    for (uint32_t i = 0; i < _mem_props.memoryTypeCount; i++) {
        if (!(type_bits & (1u << i))) continue;
        if ((_mem_props.memoryTypes[i].propertyFlags & required) == required)
            return i;
    }
    return UINT32_MAX;
}

}  // namespace vk

// --- backend::device_* (BackendRuntime.h) ---

int device_count() { return (int)vk::enumerate_devices().size(); }

DeviceInfo device_info(int index) {
    DeviceInfo info{};
    info.type = "other";
    const auto& list = vk::enumerate_devices();
    if (index < 0 || index >= (int)list.size()) return info;
    const auto& d = list[index];
    std::snprintf(info.name, sizeof(info.name), "%s", d.name.c_str());
    info.type = vk::deviceTypeName(d.props.deviceType);
    info.uuid = sel::selectorFor(d);
    info.vram_bytes = d.vram_bytes;
    info.usable = d.usable;
    info.issue = vk::enumeration().issues[index];
    info.driver = d.driver.c_str();
    return info;
}

uint64_t device_vram_headroom(int index) {
    const auto& list = vk::enumerate_devices();
    if (index < 0 || index >= (int)list.size()) return 0;
    const auto& target = list[index];
    if (sel::uuidIsZero(target.uuid) || !target.vram_bytes) return 0;

    // Use the identity behind the public ordinal, not the order in which a
    // second instance happens to report physical devices.
    const vk::EnumerationInstance inst;
    for (VkPhysicalDevice pd : inst.devices()) {
        VkPhysicalDeviceIDProperties id{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES};
        VkPhysicalDeviceProperties2 props{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
        props.pNext = &id;
        vkGetPhysicalDeviceProperties2(pd, &props);
        if (!sel::uuidEquals(target.uuid, id.deviceUUID)) continue;
        if (!vk::has_extension(pd, VK_EXT_MEMORY_BUDGET_EXTENSION_NAME)) return 0;
        const auto budget = spirula::vkmemory::queryBudget(pd);
        uint64_t available = std::min(target.vram_bytes, budget.available_bytes);
#ifdef _WIN32
        // Some Windows drivers' Vulkan budgets don't reflect other processes.
        // The adapter counter measures total dedicated usage, so use a
        // separate ceiling instead of subtracting that usage twice.
        if (props.properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU && available) {
            const auto used = spirula::vkmemory::othersLocalBytes(pd, id);
            available = std::min(available, target.vram_bytes - std::min(target.vram_bytes, used));
        }
#endif
        return available;
    }
    return 0;
}

bool device_select(int index) {
    if (index < 0) {
        vk::set_selection_error("device index must be nonnegative");
        return false;
    }
    return device_select_identity(std::to_string(index).c_str());
}

bool device_select_identity(const char* selector) {
    if (!selector || !selector[0]) {
        vk::set_selection_error("device selector is empty");
        return false;
    }
    const auto& list = vk::enumerate_devices();
    const spirula::vkselect::Resolution res =
        spirula::vkselect::resolveSelector(selector, list);
    if (!res.ok()) {
        vk::set_selection_error(res.error);
        return false;
    }
    // A live context is compared by identity, never by ordinal: the whole
    // point of the selector is that enumeration order is not identity.
    if (vk::g_context_created.load()) {
        if (!vk::g_context_uuid_set.load()) {
            vk::set_selection_error("the live Vulkan context has no device identity");
            return false;
        }
        const std::string live = sel::uuidSelector(vk::g_context_uuid);
        if (res.selector != live) {
            vk::set_selection_error(
                "the Vulkan backend is already initialized on " + live +
                "; restart is required to select another device");
            return false;
        }
        vk::set_selection_error({});
        return true;
    }
    for (uint32_t i = 0; i < VK_UUID_SIZE; i++)
        vk::g_requested_uuid[i] = res.device.uuid[i];
    vk::g_requested_uuid_set.store(true);
    vk::set_selection_error({});
    return true;
}

std::string device_selection_error() {
    return vk::selection_error();
}

std::string device_selector(int index) {
    const auto& list = vk::enumerate_devices();
    if (index < 0 || index >= (int)list.size()) return std::string();
    return sel::selectorFor(list[index]);
}

std::string device_current_selector() {
    const auto& list = vk::enumerate_devices();
    if (vk::g_context_created.load()) {
        if (!vk::g_context_uuid_set.load()) return std::string();
        return sel::uuidSelector(vk::g_context_uuid);
    }
    const int idx = device_current();
    if (idx < 0 || idx >= (int)list.size()) return std::string();
    return sel::selectorFor(list[idx]);
}

bool device_identity_matches_current(const char* selector) {
    if (!selector || !selector[0]) return false;
    const auto& list = vk::enumerate_devices();
    const spirula::vkselect::Resolution res =
        spirula::vkselect::resolveSelector(selector, list);
    if (!res.ok()) return false;
    if (!vk::g_context_created.load()) return false;
    // By identity, not by ordinal: the request and the live context must be
    // the same physical device even if this enumeration ordered them
    // differently.
    return vk::g_context_uuid_set.load() &&
           res.selector == sel::uuidSelector(vk::g_context_uuid);
}

int device_current() {
    if (vk::g_context_created.load()) return vk::context_device_index();
    return vk::resolve_device_index();
}

int device_resolve(const std::string& selector, bool explicit_set) {
    const sel::Resolution res = sel::resolveRequest(
        sel::requestFrom(selector, explicit_set), vk::enumerate_devices());
    return res.ok() ? res.device.index : -1;
}

MemoryUsage memory_usage() {
    MemoryUsage m;
    const int idx = device_current();
    const auto& list = vk::enumerate_devices();
    if (idx >= 0 && idx < (int)list.size() && list[idx].vram_bytes > 0) {
        m.total_bytes = list[idx].vram_bytes;
        m.has_total = true;
    }
    m.process_bytes = vk::g_device_bytes.load(std::memory_order_relaxed);
    m.process_peak_bytes = vk::g_device_peak_bytes.load(std::memory_order_relaxed);
    m.has_process = true;
#ifdef _WIN32
    m.commit_free_bytes = (uint64_t)spirula::availableCommitBytes();
    m.has_commit = m.commit_free_bytes > 0;
#endif

    // heapBudget discounts other applications; querying must not create a device.
    if (vk::g_context_created.load() && vk::Context::get().ok() &&
        vk::Context::get().caps().memory_budget && m.has_total) {
        const uint64_t free_head = spirula::vkmemory::queryBudget(vk::Context::get().physical()).available_bytes;
        if (free_head <= m.total_bytes) {
            m.used_bytes = m.total_bytes - free_head;
            m.has_used = true;
        }
    }
    return m;
}

void memory_peak_reset() {
    vk::g_device_peak_bytes.store(vk::g_device_bytes.load(std::memory_order_relaxed),
                                  std::memory_order_relaxed);
}

}  // namespace backend
