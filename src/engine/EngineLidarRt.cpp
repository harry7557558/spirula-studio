#include "engine/StepTiming.h"
#include "engine/EngineInternal.h"
#include "engine/EngineState.h"
#include "backend/api/Loss.h"

#include <algorithm>

namespace {

size_t aligned(size_t bytes) { return (bytes + 255) & ~size_t(255); }

template<class T>
float* gradient(DeviceVector<T>& v, uint8_t* base, size_t& at, int64_t n) {
    if (!v.data_ptr()) {
        v = DeviceVector<T>(reinterpret_cast<T*>(base + at), n);
        at += aligned(sizeof(T) * n);
    }
    return reinterpret_cast<float*>(v.data_ptr());
}

}  // namespace

AsyncReadout<float>* engine_lidar_rt_step(const LidarRtStep& cfg, std::map<std::string, float>& losses) {
    StepTimingScope timer(StepPart::Geometry, StepScale::Splats);
    auto& e = engine();
    const int64_t n = e.cur_num_splats;
    if (!n) return nullptr;
    if (DevicePool::global().phase() != PoolPhase::RasterBwd)
        pool_begin_phase(PoolPhase::RasterBwd);

    // The fused optimizer reads auxiliary world gradients. Share all channels
    // already written by the rasterizer or PCA, zero only missing channels.
    auto& aux = e.pca_reg;
    auto& gm = e.grad.means.data_ptr() ? e.grad.means : aux.v_means;
    auto& gq = e.grad.quats.data_ptr() ? e.grad.quats : aux.v_quats;
    auto& gs = e.grad.scales.data_ptr() ? e.grad.scales : aux.v_scales;
    auto& go = aux.v_opacities;
    if (!e.optim.use_fused_proj_bwd_optim && !gm.data_ptr())
        throw std::runtime_error("LiDAR-RT requires float geometry gradients");

    const size_t accel = lidar_rt_accel_bytes((uint32_t)n, cfg.count);
    uint leaves = 1;
    while ((int64_t)leaves * SS_LIDAR_LEAF < n) leaves <<= 1;
    const size_t boxes = aligned(n * sizeof(int32_t));
    const size_t rays = accel ? aligned(accel) : boxes + aligned(4ull * leaves * sizeof(float4));
    const size_t stats = rays + aligned((cfg.count + 1) * sizeof(float4));
    const size_t start = stats + 256;
    const size_t bytes = start + (gm.data_ptr() ? 0 : aligned(n * sizeof(float3)))
                               + (gq.data_ptr() ? 0 : aligned(n * sizeof(float4)))
                               + (gs.data_ptr() ? 0 : aligned(n * sizeof(float3)))
                               + (go.data_ptr() ? 0 : aligned(n * sizeof(float)));
    DeviceVector<uint8_t> scratch;
    scratch.resize(PoolSlot::LidarRtWork, (int64_t)(accel ? bytes : std::max(bytes, pca_reg_sort_bytes(n))));
    auto* base = scratch.data_ptr();
    auto* order = reinterpret_cast<int32_t*>(base);
    if (!accel) pca_reg_order_tensor(n, e.world.means, DeviceVector<int32_t>(order, 6*n), {}, {});
    backend::memset_async(base + stats, 0, bytes - stats, backend::kDefaultStream);
    backend::memcpy_async(base + rays, cfg.rays, (cfg.count+1)*sizeof(float4), backend::MemcpyKind::HostToDevice);
    size_t at = start;
    LidarParams p{};
    p.means = reinterpret_cast<float*>(e.world.means.data_ptr());
    p.quats = reinterpret_cast<float*>(e.world.quats.data_ptr());
    p.scales = reinterpret_cast<float*>(e.world.scales.data_ptr());
    p.opacity = e.world.opacities.data_ptr();
    p.perm = accel ? nullptr : order;
    p.boxes = accel ? nullptr : reinterpret_cast<float4*>(base + boxes);
    p.rays = reinterpret_cast<float4*>(base + rays);
    p.radii = reinterpret_cast<uint*>(e.optim.radii.data_ptr());
    p.gm = gradient(gm,base,at,n);
    p.gq = gradient(gq,base,at,n);
    p.gs = gradient(gs,base,at,n);
    p.go = gradient(go,base,at,n);
    p.stats = reinterpret_cast<float*>(base + stats);
    p.n = (uint)n;
    p.leaves = leaves;
    p.count = (uint)cfg.count;
    p.weight = cfg.log_l1 ? -cfg.weight : cfg.weight;
    p.grad_scale = e.optim.use_fused_proj_bwd_optim ? 1.f : 1.f / e.optim.grad_scale;
    losses["lidar_bvh_rebuilt"] = lidar_rt_tensor(p, accel ? base : nullptr, e.pca_reg.splat_epoch);
    losses["lidar_optix"] = accel ? 1.f : 0.f;
    static AsyncReadout<float> readout(3, 1);
    readout.issue(p.stats);
    return &readout;
}
