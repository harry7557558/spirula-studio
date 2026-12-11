#pragma once
// Compute-pipeline cache + dispatch helper over the embedded SPIR-V registry
// (generated from the build-tree spirv/ directory; see README "Shader
// build"). Internal to backend/vulkan.
//
// Kernel ABI (see README.md): `params` is the byte image of the entry
// point's `uniform` struct — device addresses + scalars — delivered as push
// constants. Value-parameter variants (camera model, SH degree, ...) are
// 4-byte specialization constants with IDs 0..n-1.

#include "backend/vulkan/VulkanInternal.h"

#include <cassert>
#include <initializer_list>

namespace backend {
namespace vk {

struct SpecList {
    // Sized for the widest kernel (fpbo: 11 spec axes). The assert exists
    // because overflowing this array once corrupted the adjacent `count`
    // field and crashed the NVIDIA driver at pipeline creation -- raise kMax
    // when a kernel needs more axes.
    static constexpr uint32_t kMax = 16;
    uint32_t values[kMax] = {};
    uint32_t count = 0;
    SpecList() = default;
    SpecList(std::initializer_list<uint32_t> v) {
        assert(v.size() <= kMax && "SpecList: too many spec constants");
        for (uint32_t x : v) {
            if (count >= kMax) break;
            values[count++] = x;
        }
    }
};

// Which blob a launch of an entry with a ".atomicadd" variant uses; both can
// be live at once. Auto: the per-launch choice (resolve_float_add).
enum class FloatAdd : uint8_t { Auto, Cas, Native };

// Cas or Native for one launch of `entry`; Native only where the device has
// it. Auto starts a launch of `groups` workgroups (dispatch_budgeted `work`).
FloatAdd resolve_float_add(const char* entry_name, FloatAdd fadd,
                           uint64_t groups = 0, double work = 0);

// Keys this thread's Auto float-add choices by `size` instead of the launch's
// workgroups while alive: for launchers whose grid does not follow the image.
class FloatAddSizeScope {
public:
    explicit FloatAddSizeScope(uint64_t size);
    ~FloatAddSizeScope();
    FloatAddSizeScope(const FloatAddSizeScope&) = delete;
    FloatAddSizeScope& operator=(const FloatAddSizeScope&) = delete;

private:
    uint64_t saved_;
};

// FloatAddChoice.cpp: the Auto choice from the static `prior`, and the
// timestamp pair of each dispatch recorded under the launch it starts.
FloatAdd choose_float_add(const char* entry_name, FloatAdd prior,
                          uint64_t groups, double work);
int float_add_ts_begin(VkCommandBuffer cb, const char* entry_name,
                       FloatAdd fadd);
void float_add_ts_end(VkCommandBuffer cb, int handle, StreamImpl* s,
                      const uint32_t* base, uint32_t gx, uint32_t gy,
                      uint32_t gz);
void float_add_shutdown();

// Includes the pinned subgroup limit for a one-dimensional workgroup.
bool supports_workgroup_size(const char* entry_name, uint32_t threads);

// Records into `stream`'s open batch: bind the (cached) pipeline for
// `entry_name` ("<file-stem>.<entry>") specialized with `spec`, push
// `params`, dispatch the workgroup grid, then the conservative global
// barrier (README: CUDA stream ordering). Returns false on failure with the
// sticky error set. params_size must be within the device push-constant
// limit; larger param structs go behind a pushed device address instead.
bool dispatch(Stream stream, const char* entry_name, const SpecList& spec,
              uint32_t groups_x, uint32_t groups_y, uint32_t groups_z,
              const void* params, uint32_t params_size,
              FloatAdd fadd = FloatAdd::Auto);

// Workgroups [base, base + count) of a grid, through vkCmdDispatchBase: the
// kernel sees SV_GroupID with the base added, so it needs no change.
bool dispatch_range(Stream stream, const char* entry_name,
                    const SpecList& spec, const uint32_t base[3],
                    const uint32_t count[3], const void* params,
                    uint32_t params_size, FloatAdd fadd = FloatAdd::Auto);

// dispatch() split along its longest axis into submissions of about
// core/SubmitBudget.h's target; its workgroups must be independent. `work` is
// its size in units compared only under one `key` (default: the entry).
bool dispatch_budgeted(Stream stream, const char* entry_name,
                       const SpecList& spec, uint32_t groups_x,
                       uint32_t groups_y, uint32_t groups_z,
                       const void* params, uint32_t params_size, double work,
                       const char* key = nullptr);

// Destroys cached pipelines/layouts/modules. Called by runtime_shutdown().
void pipelines_shutdown();

}  // namespace vk
}  // namespace backend
