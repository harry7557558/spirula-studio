#pragma once

#include "core/PixelFormat.h"

struct PlanarCamera {
    float4 intrinsics;
    float4 rows[3];
    int width, height;
};

struct PlanarLoss {
    PlanarCamera reference, neighbor;
    float4 relative[3];
    float3 weights;
    float tau;
    float2* image;
    float2* other;
    float4* plane;
    float* totals;
};


/* == AUTO HEADER GENERATOR - DO NOT EDIT THIS LINE OR ANYTHING BELOW THIS LINE == */



void planar_prepare(PlanarCamera camera, BufferView<4> rgb, DeviceTensor3D<uint8_t> mask,
                    const float4* plane, const float* transmittance, float2* image);


void planar_evaluate(PlanarLoss loss);
