#pragma once

#include "kernels/loss/LidarRt.cuh"

namespace spirula::lidar {
size_t optix_bytes(uint32_t n, uint32_t count);
bool optix_trace(LidarParams p, void* scratch, uint64_t epoch);
}
