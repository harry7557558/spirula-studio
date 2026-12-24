#pragma once
#include "shaders/lidar_params.h"

struct LidarLaunch {
    LidarParams p;
    OptixTraversableHandle gas;
};
