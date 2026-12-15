#pragma once

// EngineCommon — small inline helpers shared across the Engine*.cpp split:
//   * Host-or-device inputs as typed device tensors, and D->H readbacks.
//   * Pool-backed typed images.
//   * The GT upload + on-device dtype conversion path.
//
// All helpers are header-only (`inline` / `inline static template`) so the
// section .cpp files can each `#include "engine/EngineCommon.h"` without ODR issues.

#include "engine/EngineInternal.h"
#include "core/Tensor.h"

#include <cstdint>
#include <stdexcept>
#include <string>
#include <type_traits>


// --- DeviceTensor2D<uint2> view over the packed AABB the packed projection
//     returns, which the backward takes as a 2D tensor. ---
inline DeviceTensor2D<uint2> vec_to_2d_aabb(const DeviceVector<uint2>& vec) {
    return DeviceTensor2D<uint2>(vec.data_ptr(), vec.size(), 1);
}

// --- Source pointer location: device vs. pageable-host. ---
inline bool _is_device_ptr(const void* ptr) {
    return backend::is_device_pointer(ptr);
}

// --- Host-or-device inputs: the source itself when it is on the device, else
//     a copy of it in `key`. A null source gives an empty tensor. ---

template<int R>
inline BufferView<R> _on_device(PoolSlot key, BufferView<R> src) {
    if (src.data == nullptr || _is_device_ptr(src.data)) return src;
    uint8_t* p = DevicePool::global().acquire<uint8_t>(key, src.bytes());
    backend::memcpy_sync(p, src.data, src.bytes(), backend::MemcpyKind::HostToDevice);
    src.data = p;
    return src;
}

template<typename T, int R>
inline DeviceVector<T> _hv_to_dv(PoolSlot key, const BufferView<R>& src) {
    if (src.data == nullptr) return DeviceVector<T>();
    return DeviceVector<T>(_on_device(key, src));
}

template<typename T, int R>
inline DeviceTensor2D<T> _hv_to_dt2d(PoolSlot key, const BufferView<R>& src) {
    if (src.data == nullptr) return DeviceTensor2D<T>();
    return DeviceTensor2D<T>(_on_device(key, src));
}

template<typename T, int R>
inline DeviceTensor3D<T> _hv_to_dt3d(PoolSlot key, const BufferView<R>& src) {
    if (src.data == nullptr) return DeviceTensor3D<T>();
    return DeviceTensor3D<T>(_on_device(key, src));
}

// Rows [k, k + count) of the leading dim; a null view (an absent GT
// modality) stays null.
template<int R>
inline BufferView<R> _slice_rows(BufferView<R> v, int64_t k, int64_t count = 1) {
    if (v.data == nullptr) return v;
    int64_t inner = 1;
    for (int i = 1; i < R; ++i) inner *= v.shape[i];
    v.data = (uint8_t*)v.data + (size_t)k * (size_t)inner * v.elem_size;
    v.shape[0] = count;
    return v;
}

// --- D->H copies for the engine_copy_*_to_host APIs. ---

template<typename T, int R>
inline void _dv_to_host(const DeviceVector<T>& dv, const BufferView<R>& host) {
    if (dv.data_ptr() == nullptr || host.data == nullptr) return;
    backend::memcpy_sync(host.data, dv.data_ptr(), dv.size() * sizeof(T),
                         backend::MemcpyKind::DeviceToHost);
}

template<typename T, int R>
inline void _dt3d_to_host(const DeviceTensor3D<T>& dt, const BufferView<R>& host) {
    if (dt.data_ptr() == nullptr || host.data == nullptr) return;
    backend::memcpy_sync(host.data, dt.data_ptr(), dt.numel() * sizeof(T),
                         backend::MemcpyKind::DeviceToHost);
}


// --- Ground-truth upload + GPU-side type conversion.
//
// kind picks the per-element conversion:
//   "rgb"    : uint8 -> [0, 1] (/255); uint16 -> float (/65535)
//   "normal" : uint8 -> [-1, 1] (x/127.5 - 1)
//   "depth"  : uint16 -> float (cast only)
// For all kinds, elem_size == sizeof(float) goes through the regular zero-copy
// / H2D _hv_to_dt3d<T>() path unchanged.
template<typename T>
inline DeviceTensor3D<T> _hv_to_dt3d_gt(
    const BufferView<4>& src,
    PoolSlot key,
    const std::string& kind)
{
    if (src.data == nullptr) return DeviceTensor3D<T>();
    uint32_t elem_size = src.elem_size;
    if (elem_size == 4) return _hv_to_dt3d<T>(key, src);

    const std::string key_name = slot_name(key);
    int64_t B = src.shape[0], H = src.shape[1], W = src.shape[2], C = src.shape[3];
    int64_t numel = src.numel();
    const void* src_ptr = src.data;
    bool src_is_device = _is_device_ptr(src_ptr);

    // Float output buffer (consumed downstream by loss / bilagrid kernels).
    float* d_f = DevicePool::global().acquire<float>(key, (size_t)numel);

    // Shared H2D staging slot, reused across gt_rgb / gt_normal / gt_depth.
    if (elem_size == 1) {
        const uint8_t* d_u8;
        if (src_is_device) {
            d_u8 = (const uint8_t*)src_ptr;
        } else {
            uint8_t* staging = DevicePool::global().acquire<uint8_t>(
                PoolSlot::GtStagingU8, (size_t)numel);
            backend::memcpy_sync(staging, src_ptr, numel * sizeof(uint8_t),
                       backend::MemcpyKind::HostToDevice);
            d_u8 = staging;
        }
        if (kind == "rgb") {
            uint8_image_to_float_raw(d_u8, d_f, (int)B, (int)H, (int)W, (int)C);
        } else if (kind == "normal") {
            uint8_normal_to_float_raw(d_u8, d_f, (int)B, (int)H, (int)W, (int)C);
        } else {
            throw std::runtime_error(key_name + ": uint8 not supported for kind '" + kind + "'");
        }
    } else if (elem_size == 2) {
        const uint16_t* d_u16;
        if (src_is_device) {
            d_u16 = (const uint16_t*)src_ptr;
        } else {
            uint16_t* staging = DevicePool::global().acquire<uint16_t>(
                PoolSlot::GtStagingU16, (size_t)numel);
            backend::memcpy_sync(staging, src_ptr, numel * sizeof(uint16_t),
                       backend::MemcpyKind::HostToDevice);
            d_u16 = staging;
        }
        if (kind == "rgb") {
            uint16_image_to_float_raw(d_u16, d_f, (int)B, (int)H, (int)W, (int)C);
        } else if (kind == "depth") {
            uint16_depth_to_float_raw(d_u16, d_f, (int)B, (int)H, (int)W, (int)C);
        } else {
            throw std::runtime_error(key_name + ": uint16 not supported for kind '" + kind + "'");
        }
    } else {
        throw std::runtime_error(key_name + ": unsupported element_size (expected 1, 2, or 4)");
    }

    return DeviceTensor3D<T>(BufferView<4>(d_f, 4, {B, H, W, C}));
}


// --- Pool-backed typed images. ---

// A [B, H, W] tensor over a buffer, empty when the buffer is null.
template<typename T>
inline DeviceTensor3D<T> _img_or_empty(T* p, int64_t B, int64_t H, int64_t W) {
    return p ? DeviceTensor3D<T>(p, B, H, W) : DeviceTensor3D<T>();
}

template<typename T>
inline DeviceTensor3D<T> _pool_img(PoolSlot key, int64_t B, int64_t H, int64_t W) {
    DeviceTensor3D<T> t;
    t.resize(key, B, H, W);
    return t;
}

template<typename T>
inline DeviceTensor3D<T> _pool_img_zero(PoolSlot key, int64_t B, int64_t H, int64_t W) {
    DeviceTensor3D<T> t = _pool_img<T>(key, B, H, W);
    backend::memset_sync(t.data_ptr(), 0, t.numel() * sizeof(T));
    return t;
}

