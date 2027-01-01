#pragma once

#include "core/Common.cuh"
#include "core/PixelFormat.h"

struct PlanarCamera {
    float4 intrinsics;
    float4 rows[3];
    int width, height;
    CameraModelType model;
    CameraDistortionType distortion;
    float dist[kCameraDistortionParams];
};

// Both views share a camera model and distortion tier.
struct PlanarLoss {
    PlanarCamera reference, neighbor;
    float4 relative[3];
    float3 weights;
    float tau;
    float2* image;
    float2* other;
    float2* rays;   // [reference pixels] undistorted rays; null without distortion
    float4* plane;
    float* totals;
};


/* == AUTO HEADER GENERATOR - DO NOT EDIT THIS LINE OR ANYTHING BELOW THIS LINE == */



void planar_prepare(PlanarCamera camera, BufferView<4> rgb, DeviceTensor3D<uint8_t> mask,
                    const float4* plane, const float* transmittance, float2* image, float2* rays);


void planar_evaluate(PlanarLoss loss);
