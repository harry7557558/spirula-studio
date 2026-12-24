#pragma once

#ifdef __cplusplus
using uint = unsigned int;
#endif
#define SS_LIDAR_LEAF 4

struct LidarParams {
    float* means;
    float* quats;
    float* scales;
    float* opacity;
    int* perm;
    float4* boxes;
    float4* rays;
    uint* radii;
    float* gm;
    float* gq;
    float* gs;
    float* go;
    float* stats;
    uint n, leaves, count, groups;
    float weight, grad_scale;
};
