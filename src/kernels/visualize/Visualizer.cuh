#include "backend/api/BackendTypes.h"
#include <cstdint>


#include <core/Common.cuh>


/* == AUTO HEADER GENERATOR - DO NOT EDIT THIS LINE OR ANYTHING BELOW THIS LINE == */



void engine_blit_view(
    std::string     buffer_key,
    const DeviceTensor3D<float>&   render_buffer,
    const DeviceTensor3D<float>&   render_depth,
    const DeviceTensor3D<float>&   render_alpha,
    bool            alpha_is_transmittance,
    int             view_camera_model,
    std::string     distortion,
    const DeviceVector<float4>&    view_intrins,
    const DeviceTensor2D<float>&   view_viewmat,
    const DeviceTensor2D<float>&   view_dist_coeffs,
    bool            show_training_cameras,
    bool            show_overlay,
    float           grid_dist,
    float           grid_target_x,
    float           grid_target_y,
    float           grid_target_z,
    const DeviceTensor3D<uint8_t>& out_rgb);
