// A viewer's equirectangular picture behind the splats (Vulkan backend),
// mirroring kernels/background/BackgroundImage.cu: each pixel's world ray is
// turned into the picture's frame and sampled bilinearly, texels RGBA8 code
// values through a 256-entry table. `kDistortion` (declared last) is the
// specialization constant.

#define CudaDeviceExport ForceInline
#include "int64_compat.slang"
#include "shaders/projection_utils.slang"
#undef CudaDeviceExport
#include "dist_spec.slang"

struct BackgroundImageFwdParams {  // 112 bytes: pushed directly
    float* viewmats;     // [B,16] row-major world->camera
    float4* intrins;     // [B] fx, fy, cx, cy
    float* dist_coeffs;  // [B,8] or null
    uint* image;         // [img_h * img_w] RGBA8, row 0 the zenith
    float* lut;          // [256] code value -> working value
    float* out_img;      // [B,H,W,3]
    uint32_t width;
    uint32_t height;
    uint32_t B;
    int camera_model;
    uint32_t img_w;
    uint32_t img_h;
    // World -> the picture's frame, row-major; scalars, not an array, so the
    // push-constant layout cannot pad them.
    float r0, r1, r2, r3, r4, r5, r6, r7, r8;
};

// One texel through the table; longitude wraps, latitude clamps at the poles.
// x is in [-1, iw]. Not `%`: at x = -1 it read the wrong texel unless iw is a
// power of 2, as if taken unsigned.
static float3 image_texel(uint* px, float* lut, uint iw, uint ih, int x, int y) {
    int xi = x < 0 ? x + int(iw) : (x >= int(iw) ? x - int(iw) : x);
    xi = clamp(xi, 0, int(iw) - 1);
    int yi = clamp(y, 0, int(ih) - 1);
    uint t = px[uint(yi) * iw + uint(xi)];
    return float3(lut[t & 255u], lut[(t >> 8) & 255u], lut[(t >> 16) & 255u]);
}

// Workgroups are a flat 128x1 pixel-row segment, like background_sh.slang.
#define _bg_image_ray(D) \
    ray_ok = pixel_ray<D>(p.dist_coeffs, bi, p.camera_model, uv, raydir)

[shader("compute")]
[numthreads(128, 1, 1)]
void background_image_fwd(uint3 gtid: SV_DispatchThreadID,
                          uniform BackgroundImageFwdParams p) {
    uint px = gtid.x, py = gtid.y, bi = gtid.z;
    if (px >= p.width || py >= p.height || bi >= p.B) return;
    uint pix_id = (bi * p.height + py) * p.width + px;

    float* vm = p.viewmats + bi * 16;
    float3x3 R;
    [ForceUnroll]
    for (int r = 0; r < 3; r++)
        R[r] = float3(vm[4 * r + 0], vm[4 * r + 1], vm[4 * r + 2]);
    float4 intrin = p.intrins[bi];

    float2 uv = float2((float(px) + 0.5f - intrin.z) / intrin.x,
                       (float(py) + 0.5f - intrin.w) / intrin.y);

    float3 color = float3(0.0f);
    float3 raydir = float3(0.0f);
    bool ray_ok = false;
    SS_DISPATCH_DIST(_bg_image_ray)
    if (ray_ok) {
        float3 d = transform_ray_d(R, raydir);
        float3 q = float3(p.r0 * d.x + p.r1 * d.y + p.r2 * d.z,
                          p.r3 * d.x + p.r4 * d.y + p.r5 * d.z,
                          p.r6 * d.x + p.r7 * d.y + p.r8 * d.z);
        float len = length(q);
        if (len > 1e-12f) {
            const float kInvPi = 0.3183098861837907f;
            float lat = asin(clamp(q.z / len, -1.0f, 1.0f));
            float lon = atan2(-q.y, q.x);
            float fx = (lon * (0.5f * kInvPi) + 0.5f) * float(p.img_w) - 0.5f;
            float fy = (0.5f - lat * kInvPi) * float(p.img_h) - 0.5f;
            int x0 = int(floor(fx)), y0 = int(floor(fy));
            float ax = fx - float(x0), ay = fy - float(y0);
            float3 c00 = image_texel(p.image, p.lut, p.img_w, p.img_h, x0, y0);
            float3 c10 = image_texel(p.image, p.lut, p.img_w, p.img_h, x0 + 1, y0);
            float3 c01 = image_texel(p.image, p.lut, p.img_w, p.img_h, x0, y0 + 1);
            float3 c11 = image_texel(p.image, p.lut, p.img_w, p.img_h, x0 + 1, y0 + 1);
            color = lerp(lerp(c00, c10, ax), lerp(c01, c11, ax), ay);
        }
    }

    p.out_img[3 * pix_id + 0] = color.x;
    p.out_img[3 * pix_id + 1] = color.y;
    p.out_img[3 * pix_id + 2] = color.z;
}

// Last: specialization-constant IDs follow declaration order, so a constant
// declared mid-module renumbers everything after it.
[SpecializationConstant]
const int kDistortion = 0;
