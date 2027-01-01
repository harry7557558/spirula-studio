#include "kernels/loss/Planar.cuh"
#include "backend/vulkan/kernels/KernelCommon.h"

#include <algorithm>
#include <iterator>

namespace {
struct ViewLens {
    float4 intrinsics;
    float dist[kCameraDistortionParams];
};

struct InputParams {
    ViewLens lens;
    float4 rows[3];
    uint64_t plane, transmittance, rgb, mask, image, rays;
    uint32_t width, height, format, mask_width, mask_height, stride, store_rays, pad;
};
static_assert(sizeof(InputParams) == 176);

struct LossParams {
    ViewLens lens, neighbor_lens;
    float4 relative[3], reference[3];
    uint64_t image, other, rays, plane, totals;
    uint32_t stride, pad;
    float3 weights;
    float tau;
    int width, height, nw, nh;
};
static_assert(sizeof(LossParams) == 272);

ViewLens lens_of(const PlanarCamera& camera) {
    ViewLens lens;
    lens.intrinsics = camera.intrinsics;
    std::copy(std::begin(camera.dist), std::end(camera.dist), lens.dist);
    return lens;
}

backend::vk::SpecList spec_of(const PlanarCamera& camera) {
    return {(uint32_t)camera.model, (uint32_t)camera.distortion};
}
}

void planar_prepare(PlanarCamera camera, BufferView<4> rgb, DeviceTensor3D<uint8_t> mask,
                    const float4* plane, const float* transmittance, float2* image, float2* rays) {
    InputParams p{};
    p.plane = (uint64_t)plane;
    p.transmittance = (uint64_t)transmittance;
    p.rgb = (uint64_t)rgb.data;
    p.mask = vkk::or_fallback(mask.data_ptr());
    p.image = (uint64_t)image;
    p.rays = vkk::or_fallback(rays);
    p.store_rays = rays != nullptr;
    p.lens = lens_of(camera);
    for (int i = 0; i < 3; ++i) p.rows[i] = camera.rows[i];
    p.width = camera.width;
    p.height = camera.height;
    p.format = (uint32_t)pixel_format(rgb);
    p.mask_width = mask.data_ptr() ? (uint32_t)mask.size<2>() : 0;
    p.mask_height = mask.data_ptr() ? (uint32_t)mask.size<1>() : 0;
    vkk::dispatch_ring_flat("planar_loss.prepare", spec_of(camera), int64_t(p.width)*p.height, 128,
                            &p, sizeof(p), &p.stride);
}

void planar_evaluate(PlanarLoss loss) {
    LossParams p{};
    p.image = (uint64_t)loss.image;
    p.other = vkk::or_fallback(loss.other);
    p.rays = vkk::or_fallback(loss.rays);
    p.plane = (uint64_t)loss.plane;
    p.totals = (uint64_t)loss.totals;
    p.lens = lens_of(loss.reference);
    p.neighbor_lens = lens_of(loss.neighbor);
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
    vkk::dispatch_ring_flat("planar_loss.loss", spec_of(loss.reference), int64_t(p.width)*p.height,
                            128, &p, sizeof(p), &p.stride);
}
