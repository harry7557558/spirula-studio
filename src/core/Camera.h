#pragma once

// Cameras -- device-resident table of N cameras.
//
// Storage is non-owning throughout: the device members reference memory owned
// by DevicePool, or by an external owner when shallow-copied from existing
// device tensors. Copy and move are therefore shallow.
//
// Two constraints are not visible from the declarations:
//
//   - The model AND the distortion tier are ONE enum each for the whole batch,
//     not per camera, because that is how the projection / rasterization
//     kernels dispatch. Mixed cameras have to be split into separate tables.
//
//   - Width / height live host-side. Only host code reads them (launch
//     dimensions, image-size bookkeeping), so keeping them off device avoids
//     an H->D->H round trip per query. A uniform-size batch is N copies of
//     the same value.

#include "core/Common.cuh"
#include "core/Tensor.h"

#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>


// COLMAP / NerfStudio camera-model string -> CameraModelType.
// Returns CameraModelType(-1) for unknown / unsupported models; callers
// validate and raise.
inline CameraModelType camera_model_from_name(const std::string& name) {
    if (name == "PINHOLE" ||
        name == "SIMPLE_PINHOLE" ||
        name == "SIMPLE_RADIAL" ||
        name == "RADIAL" ||
        name == "OPENCV")             return CameraModelType::PINHOLE;
    if (name == "FISHEYE" ||
        name == "SIMPLE_FISHEYE" ||
        name == "SIMPLE_RADIAL_FISHEYE" ||
        name == "RADIAL_FISHEYE" ||
        name == "OPENCV_FISHEYE" ||
        name == "THIN_PRISM_FISHEYE") return CameraModelType::FISHEYE;
    if (name == "ORTHOGRAPHIC") return CameraModelType::ORTHOGRAPHIC;
    if (name == "EQUISOLID")          return CameraModelType::EQUISOLID;
    if (name == "EQUIRECTANGULAR")    return CameraModelType::EQUIRECTANGULAR;
    return (CameraModelType)-1;
}

inline const char* camera_distortion_to_string(CameraDistortionType d) {
    switch (d) {
        case CameraDistortionType::None:      return "NONE";
        case CameraDistortionType::OpenCV:    return "OPENCV";
        case CameraDistortionType::ThinPrism: return "THIN_PRISM";
        default:                              return "UNKNOWN";
    }
}

inline const char* camera_model_to_string(CameraModelType m) {
    switch (m) {
        case CameraModelType::ORTHOGRAPHIC:    return "ORTHOGRAPHIC";
        case CameraModelType::PINHOLE:         return "PINHOLE";
        case CameraModelType::FISHEYE:         return "FISHEYE";
        case CameraModelType::EQUISOLID:       return "EQUISOLID";
        case CameraModelType::EQUIRECTANGULAR: return "EQUIRECTANGULAR";
        default:                               return "UNKNOWN";
    }
}
