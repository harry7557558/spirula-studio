#pragma once

#ifdef __CUDACC__
#include "generated/slang.cuh"
namespace SlangProjectionUtils {
#include "generated/set_namespace.cuh"
#include "generated/projection_utils.cuh"
}
namespace SlangHarmonics {
#include "generated/set_namespace.cuh"
#include "generated/harmonics.cuh"
}
#endif

#include "core/ColorBasis.h"
#include "primitives/Primitive.cuh"
#include "shaders/screen_layout.h"


// The basis a kDynamicColor splat and its buffer carry, which the template
// does not say; empty for a fixed SH degree.
template<bool dynamic> struct _DynamicColorSpec {};
template<> struct _DynamicColorSpec<true> { ColorSpec color; };

#ifdef __CUDACC__
// Returns SlangHarmonics::sh<degree>_to_color<suffix>(args), e.g.
// _SS_SH_EXPORT(3, _q8_vjp_atomic, args) is sh3_to_color_q8_vjp_atomic(args).
#define _SS_SH_EXPORT(degree, suffix, ...)                                         \
    if constexpr ((degree) == 0) return SlangHarmonics::sh0_to_color##suffix(__VA_ARGS__); \
    else if constexpr ((degree) == 1) return SlangHarmonics::sh1_to_color##suffix(__VA_ARGS__); \
    else if constexpr ((degree) == 2) return SlangHarmonics::sh2_to_color##suffix(__VA_ARGS__); \
    else if constexpr ((degree) == 3) return SlangHarmonics::sh3_to_color##suffix(__VA_ARGS__); \
    else return SlangHarmonics::sh4_to_color##suffix(__VA_ARGS__);
#endif

// _sh_degree == kDynamicColor reads the SH degree and the lobes from a
// ColorSpec at run time (row_to_color_* exports); docs/notes/spherical-beta.md.
template<int _sh_degree>
struct _BasePrimitive3DGS {
    class WorldBuffer;
    class ScreenBuffer;

    static constexpr bool dynamic_color = _sh_degree == kDynamicColor;
    static_assert(dynamic_color ||
                  (_sh_degree >= 0 && _sh_degree <= ColorBasis::kMaxShDegree));

    #ifdef __CUDACC__
    struct World : _DynamicColorSpec<dynamic_color> {
        World& operator=(const World&) = default;

        float3 mean;
        float4 quat;
        float3 scale;  // log
        float opacity;  // logit
        float3 features_dc;
        float* __restrict__ features_sh;  // don't load everything into register

        static constexpr int num_sh() {
            static_assert(!dynamic_color, "a kDynamicColor row's width is run-time");
            return max_sh_coeffs();
        }

        // float3 capacity of a kernel's register rows: a fixed degree's
        // bands, or the most a kDynamicColor row can hold, then its lobes.
        static constexpr int max_sh_coeffs() {
            return ColorBasis::sh_coeffs_of(dynamic_color ? ColorBasis::kMaxShDegree
                                                          : _sh_degree);
        }
        static constexpr int max_sb_coeffs() {
            return dynamic_color
                ? ColorBasis::kSbCoeffsPerLobe * ColorBasis::kMaxSbLobes : 0;
        }
        static constexpr int grad_row_coeffs() { return max_sh_coeffs() + max_sb_coeffs(); }

        static __device__ __forceinline__ World zero() {
            World w;
            w.mean = make_float3(0.f);
            w.quat = make_float4(0.f);
            w.scale = make_float3(0.f);
            w.opacity = 0.f;
            w.features_dc = make_float3(0.f);
            w.features_sh = nullptr;
            return w;
        }

        static __device__ __forceinline__ World zero(WorldBuffer &buffer, int64_t i) {
            World w;
            w.mean = make_float3(0.f);
            w.quat = make_float4(0.f);
            w.scale = make_float3(0.f);
            w.opacity = 0.f;
            w.features_dc = make_float3(0.f);
            w.features_sh = buffer.features_sh(i);
            return w;
        }

        __device__ __forceinline__ void load_geom(const WorldBuffer &buffer, int64_t i) {
            mean = buffer.means(i);
            quat = buffer.quats(i);
            scale = buffer.scales(i);
            opacity = buffer.opacities(i);
        }

        __device__ __forceinline__ void load(WorldBuffer &buffer, int64_t i) {
            load_geom(buffer, i);
            features_dc = buffer.features_dc(i);
            features_sh = buffer.features_sh(i);
            if constexpr (dynamic_color) this->color = buffer.color;
        }

        // The rgb this splat shows camera (R, t). VALUE_BITS 32 reads the row
        // from features_sh, 8 / 16 through the value codec (the q_* args,
        // docs/notes/sh-quant-layout.md).
        template<int VALUE_BITS>
        __device__ __forceinline__ float3 view_color(
            const float3x3& R, const float3& t, uint8_t* q_packed,
            float2* q_bounds, int64_t q_base, int64_t q_stride, int64_t q_pitch
        ) const {
            static_assert(VALUE_BITS == 32 || VALUE_BITS == 8 || VALUE_BITS == 16);
            [[maybe_unused]] float3* f = (float3*)features_sh;
            [[maybe_unused]] uint16_t* q16 = (uint16_t*)q_packed;
            if constexpr (dynamic_color) {
                const int d = this->color.sh_degree, l = this->color.sb_lobes,
                          b = this->color.sb_base;
                if constexpr (VALUE_BITS == 32)
                    return SlangHarmonics::row_to_color(d, l, b, mean, R, t, features_dc, f);
                else if constexpr (VALUE_BITS == 8)
                    return SlangHarmonics::row_to_color_q8(d, l, b, mean, R, t, features_dc,
                        q_packed, q_bounds, q_base, q_stride, q_pitch);
                else
                    return SlangHarmonics::row_to_color_q16(d, l, b, mean, R, t, features_dc,
                        q16, q_bounds, q_base, q_stride, q_pitch);
            } else if constexpr (VALUE_BITS == 32) {
                _SS_SH_EXPORT(_sh_degree, , mean, R, t, features_dc, f)
            } else if constexpr (VALUE_BITS == 8) {
                _SS_SH_EXPORT(_sh_degree, _q8, mean, R, t, features_dc,
                              q_packed, q_bounds, q_base, q_stride, q_pitch)
            } else {
                _SS_SH_EXPORT(_sh_degree, _q16, mean, R, t, features_dc,
                              q16, q_bounds, q_base, q_stride, q_pitch)
            }
        }

        // view_color's vjp into v_world (v_world.features_sh is the gradient
        // row: global and added atomically, else a register row). The row
        // is read as view_color reads it; gradients stay fp32.
        template<bool atomic, int VALUE_BITS>
        __device__ __forceinline__ void view_color_vjp(
            const float3x3& R, const float3& t, float3 v_rgb, World& v_world,
            float3x3& v_R, float3& v_t, uint8_t* q_packed, float2* q_bounds,
            int64_t q_base, int64_t q_stride, int64_t q_pitch
        ) const {
            static_assert(VALUE_BITS == 32 || VALUE_BITS == 8 || VALUE_BITS == 16);
            [[maybe_unused]] float3* f = (float3*)features_sh;
            [[maybe_unused]] uint16_t* q16 = (uint16_t*)q_packed;
            float3* v_row = (float3*)v_world.features_sh;
            if constexpr (dynamic_color) {
                const int d = this->color.sh_degree, l = this->color.sb_lobes,
                          b = this->color.sb_base;
                #define _ROW_VJP(name, ...) SlangHarmonics::name(d, l, b, mean, R, t, \
                    features_dc, __VA_ARGS__, v_rgb, &v_world.features_dc, v_row, \
                    &v_world.mean, &v_R, &v_t)
                if constexpr (VALUE_BITS == 32) {
                    if constexpr (atomic) _ROW_VJP(row_to_color_vjp_atomic, f);
                    else _ROW_VJP(row_to_color_vjp_inplace, f);
                } else if constexpr (VALUE_BITS == 8) {
                    if constexpr (atomic) _ROW_VJP(row_to_color_q8_vjp_atomic,
                        q_packed, q_bounds, q_base, q_stride, q_pitch);
                    else _ROW_VJP(row_to_color_q8_vjp_inplace,
                        q_packed, q_bounds, q_base, q_stride, q_pitch);
                } else {
                    if constexpr (atomic) _ROW_VJP(row_to_color_q16_vjp_atomic,
                        q16, q_bounds, q_base, q_stride, q_pitch);
                    else _ROW_VJP(row_to_color_q16_vjp_inplace,
                        q16, q_bounds, q_base, q_stride, q_pitch);
                }
                #undef _ROW_VJP
            } else {
                #define _SH_VJP(suffix, ...) _SS_SH_EXPORT(_sh_degree, suffix, mean, R, t, \
                    features_dc, __VA_ARGS__, v_rgb, &v_world.features_dc, v_row, \
                    &v_world.mean, &v_R, &v_t)
                if constexpr (VALUE_BITS == 32) {
                    if constexpr (atomic) { _SH_VJP(_vjp_atomic, f) }
                    else { _SH_VJP(_vjp_inplace, f) }
                } else if constexpr (VALUE_BITS == 8) {
                    if constexpr (atomic) { _SH_VJP(_q8_vjp_atomic,
                        q_packed, q_bounds, q_base, q_stride, q_pitch) }
                    else { _SH_VJP(_q8_vjp_inplace,
                        q_packed, q_bounds, q_base, q_stride, q_pitch) }
                } else {
                    if constexpr (atomic) { _SH_VJP(_q16_vjp_atomic,
                        q16, q_bounds, q_base, q_stride, q_pitch) }
                    else { _SH_VJP(_q16_vjp_inplace,
                        q16, q_bounds, q_base, q_stride, q_pitch) }
                }
                #undef _SH_VJP
            }
        }

        __device__ __forceinline__ void atomicLoad(WorldBuffer &buffer, int64_t i) {
            if (&buffer.means(0)) mean += buffer.means(i);
            if (&buffer.quats(0)) quat += buffer.quats(i);
            if (&buffer.scales(0)) scale += buffer.scales(i);
            if (&buffer.opacities(0)) opacity += buffer.opacities(i);
            if (&buffer.features_dc(0)) features_dc += buffer.features_dc(i);
            // This function is used in fused projection backwards and optimizer
            // features_sh must be handled by calling code manually
        }

        __device__ __forceinline__ void atomicStore(WorldBuffer &buffer, int64_t i) const {
            if (&buffer.means(0)) atomicAddFVec(&buffer.means(i), mean);
            if (&buffer.quats(0)) atomicAddFVec(&buffer.quats(i), quat);
            if (&buffer.scales(0)) atomicAddFVec(&buffer.scales(i), scale);
            if (&buffer.opacities(0)) atomicAddFVec(&buffer.opacities(i), opacity);
            if (&buffer.features_dc(0)) atomicAddFVec(&buffer.features_dc(i), features_dc);
            // This function is used in projection backward
            // features_sh is properly handled by projection function in general
        }
    };
    #endif

    #ifdef __CUDACC__
    // A launch's rows: the SH coefficients it evaluates and its lobes from
    // float3 sb_base on. Constants for a fixed degree, whose rows hold none.
    struct RowShape {
        int sh_coeffs, sb_lobes, sb_base;
    };
    static __device__ __forceinline__ RowShape row_shape(
        const WorldBuffer& buffer, uint32_t row_coeffs
    ) {
        if constexpr (dynamic_color)
            return {ColorBasis::sh_coeffs_of((int)buffer.color.sh_degree),
                    (int)buffer.color.sb_lobes, (int)buffer.color.sb_base};
        else
            return {World::num_sh(), 0, (int)row_coeffs};
    }
    #endif

    class WorldBuffer : public TensorArray<6>, public _DynamicColorSpec<dynamic_color> {
    public:
        using TensorArray<6>::TensorArray;

        // float3 per features_sh row (SH bands, then lobes), or `fallback`
        // for a shape-less row.
        uint32_t row_coeffs(uint32_t fallback = 0) const {
            return _strides[5] > 0 ? (uint32_t)(_strides[5] / 3) : fallback;
        }

        // What the kernels evaluate; a fixed-degree template already says it.
        void set_color(const ColorBasis& basis, uint32_t num_sh_buffer) {
            if constexpr (dynamic_color)
                this->color = color_spec(basis, row_coeffs(num_sh_buffer));
        }
    #ifdef __CUDACC__
        __forceinline__ __device__ float3& means(int64_t i)
            { return *reinterpret_cast<float3*>(&_data[0][3*i]); }
        __forceinline__ __device__ float4& quats(int64_t i)
            { return *reinterpret_cast<float4*>(&_data[1][4*i]); }
        __forceinline__ __device__ float3& scales(int64_t i)
            { return *reinterpret_cast<float3*>(&_data[2][3*i]); }
        __forceinline__ __device__ float& opacities(int64_t i)
            { return *reinterpret_cast<float*>(&_data[3][i]); }
        __forceinline__ __device__ float3& features_dc(int64_t i)
            { return *reinterpret_cast<float3*>(&_data[4][3*i]); }
        __forceinline__ __device__ float* features_sh(int64_t i)
            { return &_data[5][_strides[5]*i]; }

        __forceinline__ __device__ float3 means(int64_t i) const
            { return *reinterpret_cast<float3*>(&_data[0][3*i]); }
        __forceinline__ __device__ float4 quats(int64_t i) const
            { return *reinterpret_cast<float4*>(&_data[1][4*i]); }
        __forceinline__ __device__ float3 scales(int64_t i) const
            { return *reinterpret_cast<float3*>(&_data[2][3*i]); }
        __forceinline__ __device__ float opacities(int64_t i) const
            { return *reinterpret_cast<float*>(&_data[3][i]); }
        __forceinline__ __device__ float3 features_dc(int64_t i) const
            { return *reinterpret_cast<float3*>(&_data[4][3*i]); }
        __forceinline__ __device__ const float* features_sh(int64_t i) const
            { return &_data[5][_strides[5]*i]; }

    #endif  // #ifdef __CUDACC__

        static std::vector<DeviceTensorFloatND> empty_pool(int64_t size, int num_sh, PoolSlot key_prefix) {
            return TensorArray<6>::empty_pool(size, {3, 4, 3, 1, 3, (int32_t)(3*num_sh)}, key_prefix);
        }
        static std::vector<DeviceTensorFloatND> zeros_pool(int64_t size, int num_sh, PoolSlot key_prefix) {
            return TensorArray<6>::zeros_pool(size, {3, 4, 3, 1, 3, (int32_t)(3*num_sh)}, key_prefix);
        }
        static std::vector<DeviceTensorFloatND> zeros_pool(
            const std::vector<DeviceTensorFloatND>& tmpl, PoolSlot key_prefix) {
            return TensorArray<6>::zeros_pool(tmpl, key_prefix);
        }
    };

    #ifdef __CUDACC__
    struct Screen {
        Screen& operator=(const Screen&) = default;

        float2 xy;
        float depth;
        float3 conic;
        float opac;
        float3 rgb;

        static __device__ __forceinline__ Screen zero() {
            Screen s;
            s.xy = make_float2(0.f);
            s.depth = 0.f;
            s.conic = make_float3(0.f);
            s.opac = 0.f;
            s.rgb = make_float3(0.f);
            return s;
        }

        __device__ __forceinline__ void load(const ScreenBuffer &buffer, int64_t i) {
            xy = buffer.xy(i);
            depth = buffer.depth(i);
            conic = buffer.conic(i);
            opac = buffer.opac(i);
            rgb = buffer.rgb(i);
        }

        __device__ __forceinline__ void store(ScreenBuffer &buffer, int64_t i) const {
            if (!buffer.allocated()) return;
            buffer.xy(i) = xy;
            buffer.depth(i) = depth;
            buffer.conic(i) = conic;
            buffer.opac(i) = opac;
            buffer.rgb(i) = rgb;
        }

        __device__ __forceinline__ void atomicStore(ScreenBuffer &buffer, int64_t i) const {
            if (!buffer.allocated()) return;
            atomicAddFVec(&buffer.xy(i), xy);
            atomicAddFVec(&buffer.depth(i), depth);
            atomicAddFVec(&buffer.conic(i), conic);
            atomicAddFVec(&buffer.opac(i), opac);
            atomicAddFVec(&buffer.rgb(i), rgb);
        }
    };
    #endif

    class ScreenBuffer : public PackedTensorArray<SCR2_STRIDE> {
    public:
        using PackedTensorArray<SCR2_STRIDE>::PackedTensorArray;
        static constexpr int kXy = SCR2_XY, kConic = SCR2_CONIC,
                             kOpac = SCR2_OPAC, kDepth = SCR2_DEPTH,
                             kRgb = SCR2_RGB;
    #ifdef __CUDACC__
        static_assert(SCR2_STRIDE * sizeof(float) % alignof(float2) == 0,
                      "odd rows would land misaligned for xy()");
        __forceinline__ __device__ float2& xy(int64_t i)
            { return *reinterpret_cast<float2*>(row(i) + kXy); }
        __forceinline__ __device__ float& depth(int64_t i)
            { return row(i)[kDepth]; }
        __forceinline__ __device__ float3& conic(int64_t i)
            { return *reinterpret_cast<float3*>(row(i) + kConic); }
        __forceinline__ __device__ float& opac(int64_t i)
            { return row(i)[kOpac]; }
        __forceinline__ __device__ float3& rgb(int64_t i)
            { return *reinterpret_cast<float3*>(row(i) + kRgb); }

        __forceinline__ __device__ float2 xy(int64_t i) const
            { return *reinterpret_cast<const float2*>(row(i) + kXy); }
        __forceinline__ __device__ float depth(int64_t i) const
            { return row(i)[kDepth]; }
        __forceinline__ __device__ float3 conic(int64_t i) const
            { return *reinterpret_cast<const float3*>(row(i) + kConic); }
        __forceinline__ __device__ float opac(int64_t i) const
            { return row(i)[kOpac]; }
        __forceinline__ __device__ float3 rgb(int64_t i) const
            { return *reinterpret_cast<const float3*>(row(i) + kRgb); }
    #endif  // #ifdef __CUDACC__
    };

    #ifdef __CUDACC__
    struct FragmentFwd {
        FragmentFwd& operator=(const FragmentFwd&) = default;

        float2 xy;
        float depth;
        float3 conic;
        float opac;
        float3 rgb;

        static __device__ __forceinline__ Screen zero() {
            Screen s;
            s.xy = make_float2(0.f);
            s.depth = 0.f;
            s.conic = make_float3(0.f);
            s.opac = 0.f;
            s.rgb = make_float3(0.f);
            return s;
        }
    };
    using FragmentBwd = FragmentFwd;
    #endif

};



template<int _sh_degree>
struct _BasePrimitive3DGUT : _BasePrimitive3DGS<_sh_degree> {

    using WorldBuffer = typename _BasePrimitive3DGS<_sh_degree>::WorldBuffer;

    #ifdef __CUDACC__
    struct World : public _BasePrimitive3DGS<_sh_degree>::World {
        World() = default;
        __device__ World(const typename _BasePrimitive3DGS<_sh_degree>::World& other) {
            _BasePrimitive3DGS<_sh_degree>::World::operator=(other);
        }
        __device__ World& operator=(const typename _BasePrimitive3DGS<_sh_degree>::World& other) {
            _BasePrimitive3DGS<_sh_degree>::World::operator=(other);
            return *this;
        }
    };
    #endif

    class ScreenBuffer;

    #ifdef __CUDACC__
    struct Screen {
        float3 scale;  // post exp
        float opacity;  // post sigmoid
        float3 rgb;

        static __device__ __forceinline__ Screen zero() {
            Screen s;
            s.scale = make_float3(0.f);
            s.opacity = 0.f;
            s.rgb = make_float3(0.f);
            return s;
        }

        __device__ __forceinline__ void load(const ScreenBuffer &buffer, int64_t i) {
            scale = buffer.scales(i);
            opacity = buffer.opacities(i);
            rgb = buffer.colors(i);
        }

        __device__ __forceinline__ void store(ScreenBuffer &buffer, int64_t i) const {
            if (!buffer.allocated()) return;
            buffer.scales(i) = scale;
            buffer.opacities(i) = opacity;
            buffer.colors(i) = rgb;
        }

        __device__ __forceinline__ void atomicStore(ScreenBuffer &buffer, int64_t i) const {
            if (!buffer.allocated()) return;
            atomicAddFVec(&buffer.scales(i), scale);
            atomicAddFVec(&buffer.opacities(i), opacity);
            atomicAddFVec(&buffer.colors(i), rgb);
        }
    };
    #endif

    class ScreenBuffer : public PackedTensorArray<SCRG_STRIDE> {
    public:
        using PackedTensorArray<SCRG_STRIDE>::PackedTensorArray;
        static constexpr int kScales = SCRG_SCALE, kOpac = SCRG_OPAC,
                             kRgb = SCRG_RGB;
    #ifdef __CUDACC__
        __forceinline__ __device__ float3& scales(int64_t i)
            { return *reinterpret_cast<float3*>(row(i) + kScales); }
        __forceinline__ __device__ float& opacities(int64_t i)
            { return row(i)[kOpac]; }
        __forceinline__ __device__ float3& colors(int64_t i)
            { return *reinterpret_cast<float3*>(row(i) + kRgb); }

        __forceinline__ __device__ float3 scales(int64_t i) const
            { return *reinterpret_cast<const float3*>(row(i) + kScales); }
        __forceinline__ __device__ float opacities(int64_t i) const
            { return row(i)[kOpac]; }
        __forceinline__ __device__ float3 colors(int64_t i) const
            { return *reinterpret_cast<const float3*>(row(i) + kRgb); }
    #endif  // #ifdef __CUDACC__
    };

};

#ifdef __CUDACC__
#undef _SS_SH_EXPORT
#endif
