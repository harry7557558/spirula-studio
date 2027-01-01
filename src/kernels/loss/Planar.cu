#include "kernels/loss/Planar.cuh"
#include "core/Common.cuh"

#include "generated/slang.cuh"
#include "kernels/projection/CameraVariants.cuh"
namespace SlangPlanar {
#include "generated/set_namespace.cuh"
#include "generated/planar_loss.cuh"
}

namespace {
template<CameraDistortionType D>
struct SlangPlanarTier;

#define _SS_DEF_PLANAR_TIER(TIER, SUFFIX)                                       \
template<>                                                                     \
struct SlangPlanarTier<CameraDistortionType::TIER> {                           \
    template<class... A> static __device__ __forceinline__                     \
    float2 input(A... a) { return SlangPlanar::planar_input##SUFFIX(a...); }   \
    template<class... A> static __device__ __forceinline__                     \
    float3 loss(A... a) { return SlangPlanar::planar_loss##SUFFIX(a...); }     \
};
_SS_DEF_PLANAR_TIER(None,      _none)
_SS_DEF_PLANAR_TIER(OpenCV,    _opencv)
_SS_DEF_PLANAR_TIER(ThinPrism, _prism)
#undef _SS_DEF_PLANAR_TIER

template<CameraDistortionType D>
__device__ __forceinline__ auto coefficients(const PlanarCamera& c) {
    CameraDistortionCoeffsT<D> out{};
    #pragma unroll
    for (int i = 0; i < CameraDistortionCoeffsT<D>::kNum; ++i) out.v[i] = c.dist[i];
    return out.v;
}

template<CameraModelType M, CameraDistortionType D>
__global__ void prepare(PlanarCamera c, const void* rgb, PixelFormat format,
                        const uint8_t* mask, int mw, int mh,
                        const float4* plane, const float* transmittance,
                        float2* image, float2* rays) {
    int i = blockIdx.x * blockDim.x + threadIdx.x;
    if (i >= c.width*c.height) return;
    int x = i%c.width, y = i/c.width;
    bool valid = !mask || mask[(y*mh/c.height)*mw + x*mw/c.width] == 1;
    float3 color = pixel_load3(rgb,format,i);
    float2 ray;
    image[i] = SlangPlanarTier<D>::input(
        plane[i], make_float2(x+0.5f,y+0.5f), (int)M, c.intrinsics, coefficients<D>(c),
        c.rows[0], c.rows[1], c.rows[2], 1.f-transmittance[i],
        dot(color,make_float3(0.2126f,0.7152f,0.0722f)), valid, &ray);
    if (rays) rays[i] = ray;
}

template<CameraModelType M, CameraDistortionType D>
__global__ void evaluate(PlanarLoss p) {
    __shared__ float3 sums[128];
    int i = blockIdx.x * blockDim.x + threadIdx.x;
    const PlanarCamera& c = p.reference;
    float3 value = make_float3(0.f);
    if (i < c.width*c.height) {
        float4 plane = p.plane[i];
        float3 n = SlangPlanar::planar_rotate(c.rows[0],c.rows[1],c.rows[2],
                                              make_float3(plane.x,plane.y,plane.z));
        float4 g;
        value = SlangPlanarTier<D>::loss(
            p.image, p.other, p.rays, i, c.width, c.height, p.neighbor.width, p.neighbor.height,
            (int)M, c.intrinsics, coefficients<D>(c), p.neighbor.intrinsics, coefficients<D>(p.neighbor),
            p.relative[0], p.relative[1], p.relative[2], make_float4(n.x,n.y,n.z,plane.w),
            p.weights, p.tau, &g);
        float3 world = SlangPlanar::planar_inverse(c.rows[0],c.rows[1],c.rows[2],
                                                   make_float3(g.x,g.y,g.z));
        p.plane[i] = make_float4(world.x,world.y,world.z,g.w);
    }
    sums[threadIdx.x] = value;
    for (int offset = 64; offset > 0; offset >>= 1) {
        __syncthreads();
        if (threadIdx.x < offset) sums[threadIdx.x] += sums[threadIdx.x+offset];
    }
    if (!threadIdx.x) {
        atomicAdd(p.totals, sums[0].x);
        atomicAdd(p.totals+1, sums[0].y);
        atomicAdd(p.totals+2, sums[0].z);
    }
}

template<class F>
void for_lens(const PlanarCamera& c, F&& launch) {
    #define _DISPATCH(M, D)                                                             \
        if constexpr (CameraModelType::M != CameraModelType::EQUIRECTANGULAR)           \
            if (c.model == CameraModelType::M && c.distortion == CameraDistortionType::D) \
                return launch(std::integral_constant<CameraModelType, CameraModelType::M>{}, \
                              std::integral_constant<CameraDistortionType, CameraDistortionType::D>{});
    SS_FOR_EACH_CAMERA_VARIANT(_DISPATCH)
    #undef _DISPATCH
    throw std::runtime_error("planar loss: unsupported camera model");
}
}

/*[AutoHeaderGeneratorExport]*/
void planar_prepare(PlanarCamera camera, BufferView<4> rgb, DeviceTensor3D<uint8_t> mask,
                    const float4* plane, const float* transmittance, float2* image, float2* rays) {
    for_lens(camera, [&](auto m, auto d) {
        prepare<m(), d()><<<(camera.width*camera.height+127)/128,128>>>(
            camera,rgb.data,pixel_format(rgb),
            mask.data_ptr(),(int)mask.size<2>(),(int)mask.size<1>(),plane,transmittance,image,rays);
    });
    CHECK_DEVICE_ERROR(cudaGetLastError());
}

/*[AutoHeaderGeneratorExport]*/
void planar_evaluate(PlanarLoss loss) {
    for_lens(loss.reference, [&](auto m, auto d) {
        evaluate<m(), d()><<<(loss.reference.width*loss.reference.height+127)/128,128>>>(loss);
    });
    CHECK_DEVICE_ERROR(cudaGetLastError());
}
