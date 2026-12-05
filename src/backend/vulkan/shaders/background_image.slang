// Background equirectangular image (Vulkan backend): each pixel's world ray
// picks a texel. The image is +Z up and +X at its middle column, the same
// convention the render page uses for an imported panorama, so a lat-long
// panorama stands upright in the scene. `kDistortion` (declared last) is the
// specialization constant.

#define CudaDeviceExport ForceInline
#include "int64_compat.slang"
#include "shaders/projection_utils.slang"
#undef CudaDeviceExport
#include "dist_spec.slang"

struct BackgroundImageFwdParams {  // 64 bytes: pushed directly
    float* viewmats;     // [B,16] row-major world->camera
    float4* intrins;     // [B] fx, fy, cx, cy
    float* dist_coeffs;  // [B,8] or null
    float* image;        // [img_h, img_w, 3]
    float* out_img;      // [B,H,W,3]
    uint32_t width;
    uint32_t height;
    uint32_t B;
    int camera_model;
    uint32_t img_w;
    uint32_t img_h;
    float heading;   // radians about the pole
};

// One texel, with the longitude wrapping and the latitude clamped: the image
// is 360 degrees around and 180 up, so its top and bottom rows are the poles.
static float3 image_texel(float* px, uint iw, uint ih, int x, int y) {
    int xi = x % int(iw);
    if (xi < 0) xi += int(iw);
    int yi = clamp(y, 0, int(ih) - 1);
    uint i = (uint(yi) * iw + uint(xi)) * 3;
    return float3(px[i], px[i + 1], px[i + 2]);
}

static float3 image_bilinear(float* px, uint iw, uint ih, float u, float v) {
    float x = u * float(iw) - 0.5f;
    float y = v * float(ih) - 0.5f;
    int x0 = int(floor(x)), y0 = int(floor(y));
    float fx = x - float(x0), fy = y - float(y0);
    float3 c00 = image_texel(px, iw, ih, x0, y0);
    float3 c10 = image_texel(px, iw, ih, x0 + 1, y0);
    float3 c01 = image_texel(px, iw, ih, x0, y0 + 1);
    float3 c11 = image_texel(px, iw, ih, x0 + 1, y0 + 1);
    return lerp(lerp(c00, c10, fx), lerp(c01, c11, fx), fy);
}

// A lat-long written for a +Z-up world: its middle column is +X and the
// longitude grows to the right, which is -Y.
static float3 image_sample(float* px, uint iw, uint ih, float3 d, float heading) {
    const float kInvPi = 0.3183098861837907f;
    float c = cos(heading), s = sin(heading);
    d = float3(c * d.x - s * d.y, s * d.x + c * d.y, d.z);
    float lat = asin(clamp(d.z, -1.0f, 1.0f));
    float lon = atan2(-d.y, d.x);
    return image_bilinear(px, iw, ih, lon * (0.5f * kInvPi) + 0.5f, 0.5f - lat * kInvPi);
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
        float len = length(d);
        if (len > 1e-12f) {
            d = d / len;
            color = image_sample(p.image, p.img_w, p.img_h, d, p.heading);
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
