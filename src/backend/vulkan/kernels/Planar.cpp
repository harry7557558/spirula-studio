#include "kernels/loss/Planar.cuh"
#include "backend/vulkan/kernels/KernelCommon.h"

namespace {
struct InputParams {
    float4 intrinsics, rows[3];
    uint64_t plane, transmittance, rgb, mask, image;
    uint32_t width, height, format, mask_width, mask_height, stride;
};
static_assert(sizeof(InputParams) == 128);

struct LossParams {
    float4 intrinsics, neighbor_intrinsics, relative[3], reference[3];
    uint64_t image, other, plane, totals;
    float3 weights;
    float tau;
    int width, height, nw, nh;
    uint32_t stride, pad;
};
static_assert(sizeof(LossParams) == 208);
}

void planar_prepare(PlanarCamera camera, BufferView<4> rgb, DeviceTensor3D<uint8_t> mask,
                    const float4* plane, const float* transmittance, float2* image) {
    InputParams p{};
    p.plane = (uint64_t)plane;
    p.transmittance = (uint64_t)transmittance;
    p.rgb = (uint64_t)rgb.data;
    p.mask = vkk::or_fallback(mask.data_ptr());
    p.image = (uint64_t)image;
    p.intrinsics = camera.intrinsics;
    for (int i = 0; i < 3; ++i) p.rows[i] = camera.rows[i];
    p.width = camera.width;
    p.height = camera.height;
    p.format = (uint32_t)pixel_format(rgb);
    p.mask_width = mask.data_ptr() ? (uint32_t)mask.size<2>() : 0;
    p.mask_height = mask.data_ptr() ? (uint32_t)mask.size<1>() : 0;
    vkk::dispatch_flat("planar_loss.prepare", {}, int64_t(p.width)*p.height, 128,
                       &p, sizeof(p), &p.stride);
}

void planar_evaluate(PlanarLoss loss) {
    LossParams p{};
    p.image = (uint64_t)loss.image;
    p.other = vkk::or_fallback(loss.other);
    p.plane = (uint64_t)loss.plane;
    p.totals = (uint64_t)loss.totals;
    p.intrinsics = loss.reference.intrinsics;
    p.neighbor_intrinsics = loss.neighbor.intrinsics;
    for (int i = 0; i < 3; ++i) {
        p.reference[i] = loss.reference.rows[i];
        p.relative[i] = loss.relative[i];
    }
    p.weights = loss.weights;
    p.tau = loss.tau;
    p.width = loss.reference.width;
    p.height = loss.reference.height;
    p.nw = loss.neighbor.width;
    p.nh = loss.neighbor.height;
    vkk::dispatch_ring_flat("planar_loss.loss", {}, int64_t(p.width)*p.height, 128,
                            &p, sizeof(p), &p.stride);
}
