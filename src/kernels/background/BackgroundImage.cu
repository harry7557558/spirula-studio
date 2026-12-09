// A viewer's equirectangular picture behind the splats: each pixel's world ray
// (generate_ray + transform_ray_d, as BackgroundSphericalHarmonics.cu) turned
// into the picture's frame and sampled bilinearly. Texels are RGBA8 code
// values taken into the working space through a 256-entry table, so the
// picture costs 4 bytes a texel. Vulkan: shaders/background_image.slang.

#include "kernels/background/BackgroundImage.cuh"

#include "core/Common.cuh"

#include "generated/slang.cuh"
namespace SlangProjectionUtils {
#include "generated/set_namespace.cuh"
#include "generated/projection_utils.cuh"
}

#include "core/CameraDistortion.cuh"

#include <stdexcept>

namespace {

// One texel through the table; longitude wraps (x is in [-1, iw]), latitude
// clamps at the poles. The clamps keep a NaN ray in bounds.
__device__ __forceinline__ float3 _bg_texel(const uint32_t* __restrict__ img,
                                            const float* __restrict__ lut, int iw, int ih,
                                            int x, int y) {
    x = x < 0 ? x + iw : (x >= iw ? x - iw : x);
    x = min(max(x, 0), iw - 1);
    y = min(max(y, 0), ih - 1);
    const uint32_t t = __ldg(img + (int64_t)y * iw + x);
    return {__ldg(lut + (t & 255u)), __ldg(lut + ((t >> 8) & 255u)),
            __ldg(lut + ((t >> 16) & 255u))};
}

template<CameraDistortionType distortion>
__global__ void render_background_image_forward_kernel(
    const dim3 img_size,
    int camera_model,
    const float*  __restrict__ viewmats,    // [B, 16]
    const float4* __restrict__ intrins,     // [B]
    const CameraDistortionCoeffsBuffer dist_coeffs,
    const uint32_t* __restrict__ image,
    int iw, int ih,
    const float* __restrict__ lut,
    const BackgroundImageFrame frame,
    float3* __restrict__ out_img            // [B, H, W]
) {
    const unsigned bi = blockIdx.z * blockDim.z + threadIdx.z;
    const unsigned py = blockIdx.y * blockDim.y + threadIdx.y;
    const unsigned px = blockIdx.x * blockDim.x + threadIdx.x;
    if (py >= img_size.y || px >= img_size.x || bi >= img_size.z) return;
    const int64_t pix_id = ((int64_t)bi * img_size.y + py) * img_size.x + px;

    // Per batch image, not a global camera id (see the SH kernel).
    const float* vm = viewmats + (int64_t)bi * 16;
    const float3x3 R = {vm[0], vm[1], vm[2], vm[4], vm[5], vm[6], vm[8], vm[9], vm[10]};
    const float4 in = intrins[bi];
    const float2 uv = {((float)px + 0.5f - in.z) / in.x, ((float)py + 0.5f - in.w) / in.y};
    float3 raydir;
    float3 color = {0.0f, 0.0f, 0.0f};
    if (SlangDistortion<distortion>::generate_ray(uv, camera_model,
                                                 dist_coeffs.load<distortion>((int)bi),
                                                 &raydir)) {
        const float3 d = SlangProjectionUtils::transform_ray_d(R, raydir);
        const float* m = frame.rot;
        const float x = m[0] * d.x + m[1] * d.y + m[2] * d.z;
        const float y = m[3] * d.x + m[4] * d.y + m[5] * d.z;
        const float z = m[6] * d.x + m[7] * d.y + m[8] * d.z;
        const float len = sqrtf(x * x + y * y + z * z);
        if (len > 1e-12f) {
            constexpr float kInvPi = 0.3183098861837907f;
            const float lat = asinf(fminf(fmaxf(z / len, -1.0f), 1.0f));
            const float lon = atan2f(-y, x);
            const float fx = (lon * (0.5f * kInvPi) + 0.5f) * (float)iw - 0.5f;
            const float fy = (0.5f - lat * kInvPi) * (float)ih - 0.5f;
            const int x0 = (int)floorf(fx), y0 = (int)floorf(fy);
            const float ax = fx - (float)x0, ay = fy - (float)y0;
            const float3 c00 = _bg_texel(image, lut, iw, ih, x0, y0);
            const float3 c10 = _bg_texel(image, lut, iw, ih, x0 + 1, y0);
            const float3 c01 = _bg_texel(image, lut, iw, ih, x0, y0 + 1);
            const float3 c11 = _bg_texel(image, lut, iw, ih, x0 + 1, y0 + 1);
            auto lerp2 = [&](float a, float b, float c, float e) {
                const float top = a + (b - a) * ax, bot = c + (e - c) * ax;
                return top + (bot - top) * ay;
            };
            color = {lerp2(c00.x, c10.x, c01.x, c11.x), lerp2(c00.y, c10.y, c01.y, c11.y),
                     lerp2(c00.z, c10.z, c01.z, c11.z)};
        }
    }
    out_img[pix_id] = color;
}

#define _SS_DISPATCH_DISTORTION(name, BODY)                                     \
    do { switch (cdt(name)) {                                                      \
        case CameraDistortionType::None:      BODY(CameraDistortionType::None);      break; \
        case CameraDistortionType::OpenCV:    BODY(CameraDistortionType::OpenCV);    break; \
        case CameraDistortionType::ThinPrism: BODY(CameraDistortionType::ThinPrism); break; \
        default: throw std::runtime_error(                                         \
            "Unknown camera distortion: " + std::string(name));                    \
    } } while (0)

int64_t _batch_count(const TorchTensorView& t, int64_t per_item) {
    int64_t n = 1;
    for (auto s : std::get<2>(t)) n *= s;
    return n / per_item;
}

}  // namespace


/*[AutoHeaderGeneratorExport]*/
void render_background_image_forward(
    int w,
    int h,
    std::string camera_model,
    std::string distortion,
    int img_w,
    int img_h,
    TorchTensorView viewmats,            // [B, 4, 4] row-major world->camera (per-batch)
    TorchTensorView intrins,             // [B, 4]
    TorchTensorView dist_coeffs,         // [B, 8]; null/empty -> zeros
    TorchTensorView image,               // [img_h * img_w] uint32 RGBA8 code values
    TorchTensorView lut,                 // [256] code value -> working value
    const BackgroundImageFrame& frame,
    TorchTensorView out_color            // [B, H, W, 3]  pre-allocated
) {
    if (img_w < 1 || img_h < 1)
        throw std::runtime_error("render_background_image_forward: empty image");
    const int64_t b = _batch_count(out_color, (int64_t)h * w * 3);
    if (b * h * w == 0) return;
    if (_batch_count(viewmats, 16) != b || _batch_count(intrins, 4) != b)
        throw std::runtime_error("viewmats/intrins must have batch dim matching out_color");
    if (_batch_count(image, 1) < (int64_t)img_w * img_h || _batch_count(lut, 1) < 256)
        throw std::runtime_error("render_background_image_forward: image or table too small");
    const auto cm = cmt(camera_model);
    if (cm == (CameraModelType)-1)
        throw std::runtime_error("Camera model " + camera_model + " is not supported for skybox");

    const dim3 img_size = {(uint32_t)w, (uint32_t)h, (uint32_t)b};
    const CameraDistortionCoeffsBuffer p_dist((float*)std::get<0>(dist_coeffs));
    #define LAUNCH(D)                                                                  \
        render_background_image_forward_kernel<D><<<_LAUNCH_ARGS_3D(w, h, b, 16, 16, 1)>>>( \
            img_size, (int)cm, (const float*)std::get<0>(viewmats),                    \
            (const float4*)std::get<0>(intrins), p_dist,                               \
            (const uint32_t*)std::get<0>(image), img_w, img_h,                         \
            (const float*)std::get<0>(lut), frame, (float3*)std::get<0>(out_color))
    _SS_DISPATCH_DISTORTION(distortion, LAUNCH);
    #undef LAUNCH
    CHECK_DEVICE_ERROR(cudaGetLastError());
}
