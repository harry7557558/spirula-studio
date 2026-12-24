#include "atomic_float.slang"
#include "shaders/lidar_rt.h"

[shader("compute")]
[numthreads(128,1,1)]
void lidar_boxes(uint3 wg: SV_GroupID, uint tid: SV_GroupThreadID, uniform LidarParams p) {
    uint i = (wg.y * p.groups + wg.x) * 128 + tid;
    if (i < p.count) lidar_box(p,p.count + i);
}

[shader("compute")]
[numthreads(64,1,1)]
void lidar_trace(uint3 wg: SV_GroupID, uint tid: SV_GroupThreadID, uniform LidarParams p) {
    uint i = (wg.y * p.groups + wg.x) * 64 + tid;
    if (i < p.count) lidar_ray(p,i);
}
