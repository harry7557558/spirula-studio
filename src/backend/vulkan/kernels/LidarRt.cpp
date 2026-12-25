#include "kernels/loss/LidarRt.cuh"
#include "backend/vulkan/kernels/KernelCommon.h"

size_t lidar_rt_accel_bytes(uint32_t, uint32_t) { return 0; }

bool lidar_rt_tensor(LidarParams p, void*, uint64_t) {
    const uint rays = p.count;
    for (uint level = p.leaves; level; level >>= 1) {
        p.count = level;
        vkk::dispatch_flat("lidar_rt.lidar_boxes", {}, level, 128, &p, sizeof(p), &p.groups);
    }
    p.count = rays;
    vkk::dispatch_flat("lidar_rt.lidar_trace", {}, rays, 64, &p, sizeof(p), &p.groups);
    return true;
}
