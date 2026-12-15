#include "core/Tensor.h"

#include "backend/api/BackendTypes.h"
#include "kernels/background/SkyboxImageGrad.h"
#include <cstdint>
#include <string>


/* == AUTO HEADER GENERATOR - DO NOT EDIT THIS LINE OR ANYTHING BELOW THIS LINE == */



void render_background_sh_forward(
    int w,
    int h,
    std::string camera_model,
    std::string distortion,
    int sh_degree,                       // actual SH degree (0..4)
    const DeviceTensor2D<float4>& viewmats,  // [B, 4] rows of world->camera
    const DeviceVector<float4>& intrins,     // [B]
    const DeviceTensor2D<float>& dist_coeffs,  // [B, 8]; null -> zeros
    const DeviceVector<float3>& sh_coeffs,   // [(sh_degree+1)^2]
    const DeviceTensor3D<float3>& out_color  // [B, H, W]  pre-allocated
);


void render_background_sh_backward(
    int w,
    int h,
    std::string camera_model,
    std::string distortion,
    int sh_degree,
    const DeviceTensor2D<float4>& viewmats,
    const DeviceVector<float4>& intrins,
    const DeviceTensor2D<float>& dist_coeffs,
    const DeviceTensor3D<float3>& out_color,  // [B, H, W] the forward's output
    const SkyboxImageGrad& grad,              // dL/d out_color
    const DeviceVector<float3>& v_sh_coeffs   // [(sh_degree+1)^2] accumulated into
);
