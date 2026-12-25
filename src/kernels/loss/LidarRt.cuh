#pragma once

#include "backend/api/BackendTypes.h"
#include <cstddef>
#include <cstdint>

#include "shaders/lidar_params.h"
static_assert(sizeof(LidarParams) == 128, "LiDAR push constant layout");


/* == AUTO HEADER GENERATOR - DO NOT EDIT THIS LINE OR ANYTHING BELOW THIS LINE == */



size_t lidar_rt_accel_bytes(uint32_t n, uint32_t count);


bool lidar_rt_tensor(LidarParams p, void* accel, uint64_t epoch);
