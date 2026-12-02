// Background spherical-harmonics skybox: an SH function of each pixel's
// world ray (harmonics.slang: sh{N}_to_color_dir, sh_dir_coeffs_grad_add),
// rays from projection_utils.slang's generate_ray + transform_ray_d as in the
// eval3d rasterizer. viewmats are the engine's row-major world->camera ones,
// one per batch image. The backward reads its image gradient where the
// appearance chain leaves it (SkyboxImageGrad.h).

#include "kernels/background/BackgroundSphericalHarmonics.cuh"

#include "core/Common.cuh"

#include "generated/slang.cuh"
namespace SlangProjectionUtils {
#include "generated/set_namespace.cuh"
#include "generated/projection_utils.cuh"
}
namespace SlangHarmonics {
#include "generated/set_namespace.cuh"
#include "generated/harmonics.cuh"
}

#include "core/CameraDistortion.cuh"

#include <algorithm>
#include <stdexcept>


// ----- Common ray-from-viewmat path used by fwd + bwd ------------------------

// Load viewmat[:3,:3] (row-major) as a slang-style float3x3, and intrinsics
// and (optional) distortion for one camera.
template<CameraDistortionType distortion>
struct BgCamera {
    float3x3 R;            // world->camera (slang convention)
    float fx, fy, cx, cy;
    typename SlangDistortion<distortion>::Coeffs dist;
};

template<CameraDistortionType distortion>
static __device__ __forceinline__ BgCamera<distortion> _load_bg_camera(
    const float*  viewmats,    // [N_cam, 16] row-major
    const float4* intrins,     // [N_cam]
    const CameraDistortionCoeffsBuffer& dist_coeffs,
    int cam
) {
    const float* vm = viewmats + (int64_t)cam * 16;
    BgCamera<distortion> c;
    c.R = float3x3{
        vm[0], vm[1], vm[2],   // row 0
        vm[4], vm[5], vm[6],   // row 1
        vm[8], vm[9], vm[10],  // row 2
    };
    float4 intr = intrins[cam];
    c.fx = intr.x; c.fy = intr.y; c.cx = intr.z; c.cy = intr.w;
    c.dist = dist_coeffs.load<distortion>(cam);
    return c;
}

// Compute world-space ray direction at pixel (px, py) for the given camera.
// Returns false if the pixel maps to an invalid ray (distortion model rejected).
template<CameraDistortionType distortion>
static __device__ __forceinline__ bool _bg_pixel_world_ray(
    const BgCamera<distortion>& c, int camera_model, int px, int py,
    float3& out_world_dir
) {
    const float2 uv = {
        ((float)px + 0.5f - c.cx) / c.fx,
        ((float)py + 0.5f - c.cy) / c.fy,
    };
    float3 raydir;
    if (!SlangDistortion<distortion>::generate_ray(uv, camera_model, c.dist, &raydir))
        return false;
    out_world_dir = SlangProjectionUtils::transform_ray_d(c.R, raydir);
    return true;
}


// ---- Forward kernel ---------------------------------------------------------

template<CameraDistortionType distortion, int SH_DEGREE>
__global__ void render_background_sh_forward_kernel(
    const dim3 img_size,
    int camera_model,
    const float*  __restrict__ viewmats,    // [B, 16] (per-batch image)
    const float4* __restrict__ intrins,     // [B]
    const CameraDistortionCoeffsBuffer dist_coeffs,  // [B, 8]
    const float3* __restrict__ sh_coeffs,   // [(SH_DEGREE+1)^2]
    float3*       __restrict__ out_img      // [B, H, W]
) {
    unsigned bi = blockIdx.z * blockDim.z + threadIdx.z;
    unsigned py = blockIdx.y * blockDim.y + threadIdx.y;
    unsigned px = blockIdx.x * blockDim.x + threadIdx.x;
    if (py >= img_size.y || px >= img_size.x || bi >= img_size.z) return;
    int32_t pix_id = (bi * img_size.y + py) * img_size.x + px;

    // viewmats / intrins / dist_coeffs are sized to the current batch (the
    // caller has already gathered per-image data into a [B, ...] layout), so
    // we index directly by bi — NOT by some global camera id. Indexing by
    // `cam_indices[bi]` (the global-cam-id pattern used by bilagrid/PPISP) is
    // wrong here: that would read past the buffer's [B] worth of entries.
    auto c = _load_bg_camera<distortion>(viewmats, intrins, dist_coeffs, (int)bi);

    float3 world_dir;
    if (!_bg_pixel_world_ray<distortion>(c, camera_model, (int)px, (int)py, world_dir)) {
        out_img[pix_id] = {0.0f, 0.0f, 0.0f};
        return;
    }

    const float3 dc = sh_coeffs[0];
    float3* coeffs_l1 = (float3*)(sh_coeffs + 1);

    float3 color;
    if constexpr (SH_DEGREE == 0)
        color = SlangHarmonics::sh0_to_color_dir(world_dir, dc, coeffs_l1);
    else if constexpr (SH_DEGREE == 1)
        color = SlangHarmonics::sh1_to_color_dir(world_dir, dc, coeffs_l1);
    else if constexpr (SH_DEGREE == 2)
        color = SlangHarmonics::sh2_to_color_dir(world_dir, dc, coeffs_l1);
    else if constexpr (SH_DEGREE == 3)
        color = SlangHarmonics::sh3_to_color_dir(world_dir, dc, coeffs_l1);
    else if constexpr (SH_DEGREE == 4)
        color = SlangHarmonics::sh4_to_color_dir(world_dir, dc, coeffs_l1);

    color.x = fmaxf(color.x + 0.5f, 0.0f);
    color.y = fmaxf(color.y + 0.5f, 0.0f);
    color.z = fmaxf(color.z + 0.5f, 0.0f);
    out_img[pix_id] = color;
}


// ---- Backward kernel --------------------------------------------------------

// A thread sums its pixels' coefficient gradients in registers and a block
// adds each sum once: at most kShBwdMaxBlocks blocks a launch, so a step costs
// a few thousand atomics rather than one per coefficient per 512 pixels.
constexpr int kShBwdThreads = 256;
constexpr int kShBwdMaxBlocks = 1024;
// The fewest pixels a thread takes before more blocks start.
constexpr int kShBwdPixelsPerThread = 16;

template<CameraDistortionType distortion, int SH_DEGREE>
__global__ void __launch_bounds__(kShBwdThreads) render_background_sh_backward_kernel(
    const dim3 img_size,
    int camera_model,
    const float*  __restrict__ viewmats,    // [B, 16]
    const float4* __restrict__ intrins,     // [B]
    const CameraDistortionCoeffsBuffer dist_coeffs,  // [B, 8]
    const float3* __restrict__ out_color,   // [B, H, W] the forward's, for the clamp
    const SkyboxImageGrad grad,
    float3*       __restrict__ v_sh_coeffs
) {
    constexpr int K = (SH_DEGREE + 1) * (SH_DEGREE + 1);
    constexpr int kWarps = kShBwdThreads / 32;
    __shared__ float s_part[kWarps][3 * K];

    // One image per grid row (see the forward on why bi is not a camera id).
    const int bi = (int)blockIdx.y;
    const int W = (int)img_size.x, H = (int)img_size.y;
    const auto c = _load_bg_camera<distortion>(viewmats, intrins, dist_coeffs, bi);
    FixedArray<float3, 25> acc;
    #pragma unroll
    for (int i = 0; i < 25; i++) acc[i] = {0.0f, 0.0f, 0.0f};

    for (int rem = blockIdx.x * kShBwdThreads + threadIdx.x; rem < W * H;
         rem += gridDim.x * kShBwdThreads) {
        const int py = rem / W, px = rem - py * W;
        const int64_t pix = (int64_t)bi * W * H + rem;
        float3 v = skybox_image_grad(grad, bi, px, py, W, H, pix);
        // dL/d(post-clamp) -> dL/d(pre-clamp): zero where the clamp kicked in.
        const float3 color = out_color[pix];
        if (color.x == 0.0f || !isfinite(v.x)) v.x = 0.0f;
        if (color.y == 0.0f || !isfinite(v.y)) v.y = 0.0f;
        if (color.z == 0.0f || !isfinite(v.z)) v.z = 0.0f;
        if (v.x == 0.0f && v.y == 0.0f && v.z == 0.0f) continue;
        float3 world_dir;
        if (!_bg_pixel_world_ray<distortion>(c, camera_model, px, py, world_dir)) continue;
        // The ray's gradient is dropped: the engine holds cameras fixed.
        SlangHarmonics::sh_dir_coeffs_grad_add(SH_DEGREE, world_dir, v, &acc);
    }

    const int lane = threadIdx.x & 31, warp = threadIdx.x >> 5;
    #pragma unroll
    for (int i = 0; i < K; i++) {
        float3 a = acc[i];
        for (int o = 16; o > 0; o >>= 1) {
            a.x += __shfl_xor_sync(0xffffffffu, a.x, o);
            a.y += __shfl_xor_sync(0xffffffffu, a.y, o);
            a.z += __shfl_xor_sync(0xffffffffu, a.z, o);
        }
        if (lane == 0) {
            s_part[warp][3 * i] = a.x;
            s_part[warp][3 * i + 1] = a.y;
            s_part[warp][3 * i + 2] = a.z;
        }
    }
    __syncthreads();
    for (int j = threadIdx.x; j < 3 * K; j += kShBwdThreads) {
        float s = 0.0f;
        #pragma unroll
        for (int w = 0; w < kWarps; w++) s += s_part[w][j];
        if (s != 0.0f && isfinite(s)) atomicAdd((float*)v_sh_coeffs + j, s);
    }
}


// ---- Host-side dispatchers --------------------------------------------------

// The SH degree is a second compile-time axis, so the tier dispatch wraps a
// per-tier helper rather than the launch itself.
template<CameraDistortionType D>
static void _launch_bg_sh_forward(
    int sh_degree, dim3 img_size, int cm, int w, int h, int64_t b,
    const float* p_vm, const float4* p_intrins,
    const CameraDistortionCoeffsBuffer& p_dist,
    const float3* p_sh_coeffs, float3* p_out
) {
    #define LAUNCH(DEG) \
        render_background_sh_forward_kernel<D, DEG> \
            <<<_LAUNCH_ARGS_3D(w, h, b, 16, 16, 1)>>>( \
                img_size, cm, p_vm, p_intrins, p_dist, p_sh_coeffs, p_out)
    switch (sh_degree) {
        case 0: LAUNCH(0); break;
        case 1: LAUNCH(1); break;
        case 2: LAUNCH(2); break;
        case 3: LAUNCH(3); break;
        case 4: LAUNCH(4); break;
    }
    #undef LAUNCH
}

template<CameraDistortionType D>
static void _launch_bg_sh_backward(
    int sh_degree, dim3 img_size, int cm, int64_t b, unsigned blocks,
    const float* p_vm, const float4* p_intrins,
    const CameraDistortionCoeffsBuffer& p_dist,
    const float3* p_out_color, const SkyboxImageGrad& grad, float3* p_v_sh
) {
    #define LAUNCH(DEG) \
        render_background_sh_backward_kernel<D, DEG> \
            <<<dim3(blocks, (unsigned)b), kShBwdThreads>>>( \
                img_size, cm, p_vm, p_intrins, p_dist, p_out_color, grad, p_v_sh)
    switch (sh_degree) {
        case 0: LAUNCH(0); break;
        case 1: LAUNCH(1); break;
        case 2: LAUNCH(2); break;
        case 3: LAUNCH(3); break;
        case 4: LAUNCH(4); break;
    }
    #undef LAUNCH
}

#define _SS_DISPATCH_DISTORTION(name, BODY)                                     \
    do { switch (cdt(name)) {                                                      \
        case CameraDistortionType::None:      BODY(CameraDistortionType::None);      break; \
        case CameraDistortionType::OpenCV:    BODY(CameraDistortionType::OpenCV);    break; \
        case CameraDistortionType::ThinPrism: BODY(CameraDistortionType::ThinPrism); break; \
        default: throw std::runtime_error(                                         \
            "Unknown camera distortion: " + std::string(name));                    \
    } } while (0)


static inline int64_t _batch_count(const TorchTensorView& t, int64_t per_item) {
    int64_t n = 1;
    for (auto s : std::get<2>(t)) n *= s;
    return n / per_item;
}

static inline int _camera_model_int(const std::string& camera_model) {
    auto cm = cmt(camera_model);
    if (cm == (CameraModelType)-1)
        throw std::runtime_error("Camera model " + camera_model + " is not supported for skybox");
    return (int)cm;
}


/*[AutoHeaderGeneratorExport]*/
void render_background_sh_forward(
    int w,
    int h,
    std::string camera_model,
    std::string distortion,
    int sh_degree,                       // actual SH degree (0..4)
    TorchTensorView viewmats,            // [B, 4, 4] row-major world->camera (per-batch)
    TorchTensorView intrins,             // [B, 4]
    TorchTensorView dist_coeffs,         // [B, 8]; null/empty -> zeros
    TorchTensorView sh_coeffs,           // [(sh_degree+1)^2, 3]
    TorchTensorView out_color            // [B, H, W, 3]  pre-allocated
) {
    if (sh_degree < 0 || sh_degree > 4)
        throw std::runtime_error("render_background_sh_forward: sh_degree must be in [0, 4]");

    // Batch count of output = product of out_color leading dims / (H*W*3).
    int64_t b = _batch_count(out_color, (int64_t)h * w * 3);
    if (b * h * w == 0) return;
    if (_batch_count(viewmats, 16) != b || _batch_count(intrins, 4) != b)
        throw std::runtime_error("viewmats/intrins must have batch dim matching out_color");

    const dim3 img_size = {(uint32_t)w, (uint32_t)h, (uint32_t)b};
    const float*  p_vm        = (const float*)std::get<0>(viewmats);
    const float4* p_intrins   = (const float4*)std::get<0>(intrins);
    const CameraDistortionCoeffsBuffer p_dist(
        (float*)std::get<0>(dist_coeffs));  // null -> zero default
    const float3* p_sh_coeffs = (const float3*)std::get<0>(sh_coeffs);
    float3*       p_out       = (float3*)std::get<0>(out_color);

    int cm = _camera_model_int(camera_model);

    #define LAUNCH(D) \
        _launch_bg_sh_forward<D>(sh_degree, img_size, cm, w, h, b, \
                                 p_vm, p_intrins, p_dist, p_sh_coeffs, p_out)
    _SS_DISPATCH_DISTORTION(distortion, LAUNCH);
    #undef LAUNCH
    CHECK_DEVICE_ERROR(cudaGetLastError());
}


/*[AutoHeaderGeneratorExport]*/
void render_background_sh_backward(
    int w,
    int h,
    std::string camera_model,
    std::string distortion,
    int sh_degree,
    TorchTensorView viewmats,
    TorchTensorView intrins,
    TorchTensorView dist_coeffs,
    TorchTensorView out_color,            // [B, H, W, 3] the forward's output
    const SkyboxImageGrad& grad,          // dL/d out_color
    TorchTensorView v_sh_coeffs           // [(sh_degree+1)^2, 3] accumulated into
) {
    if (sh_degree < 0 || sh_degree > 4)
        throw std::runtime_error("render_background_sh_backward: sh_degree must be in [0, 4]");

    const auto& oc = std::get<2>(out_color);
    if (oc.size() < 3 || oc[oc.size() - 1] != 3 ||
        oc[oc.size() - 2] != (int64_t)w || oc[oc.size() - 3] != (int64_t)h)
        throw std::runtime_error("out_color must be (..., H, W, 3)");
    if (!grad.v_render || !grad.transmittance)
        throw std::runtime_error("render_background_sh_backward: no image gradient");

    int64_t b = _batch_count(out_color, (int64_t)h * w * 3);
    if (b * h * w == 0) return;
    if (b > 65535)
        throw std::runtime_error("render_background_sh_backward: batch exceeds 65535");

    const int64_t per_image = (int64_t)w * h;
    const int64_t want = (per_image + kShBwdThreads * kShBwdPixelsPerThread - 1) /
                         (kShBwdThreads * kShBwdPixelsPerThread);
    const unsigned blocks = (unsigned)std::max<int64_t>(
        1, std::min<int64_t>(want, std::max<int64_t>(kShBwdMaxBlocks / b, 1)));

    const dim3 img_size = {(uint32_t)w, (uint32_t)h, (uint32_t)b};
    const float*  p_vm          = (const float*)std::get<0>(viewmats);
    const float4* p_intrins     = (const float4*)std::get<0>(intrins);
    const CameraDistortionCoeffsBuffer p_dist((float*)std::get<0>(dist_coeffs));
    const float3* p_out_color   = (const float3*)std::get<0>(out_color);
    float3*       p_v_sh        = (float3*)std::get<0>(v_sh_coeffs);

    int cm = _camera_model_int(camera_model);

    #define LAUNCH(D) \
        _launch_bg_sh_backward<D>(sh_degree, img_size, cm, b, blocks, \
                                  p_vm, p_intrins, p_dist, p_out_color, grad, p_v_sh)
    _SS_DISPATCH_DISTORTION(distortion, LAUNCH);
    #undef LAUNCH
    CHECK_DEVICE_ERROR(cudaGetLastError());
}
