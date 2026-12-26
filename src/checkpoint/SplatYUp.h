#pragma once

#include "core/ColorBasis.h"
#include "core/ShRotation.h"
#include "core/SphericalBeta.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace spirula {

// SuperSplat's PLY import adds Rz(pi); matching its X+90 deg Y-up convention
// (x,y,z)->(-x,z,y) stores Rx(+pi/2): (x,y,z)->(x,-z,y), inverse Rx(-pi/2).
class SplatYUp {
public:
    // Row-major native Z-up -> file (Rx(+90 deg)) and inverse (Rx(-90 deg)).
    static constexpr double kRotation[9] = {1, 0, 0, 0, 0, -1, 0, 1, 0};
    static constexpr double kRotationInv[9] = {1, 0, 0, 0, 0, 1, 0, -1, 0};
    // Native Z-up -> SuperSplat/PlayCanvas Y-up viewer: Rz(pi) * Rx(+pi/2) = Ry(pi) * Rx(-pi/2).
    static constexpr double kViewerRotation[9] = {-1, 0, 0, 0, 0, 1, 0, 1, 0};
    static constexpr double kViewerRotationInv[9] = {-1, 0, 0, 0, 0, 1, 0, 1, 0};
    // Equirectangular sky (-X right in SuperSplat) <-> native Z-up.
    static constexpr double kSkyToNative[9] = {1, 0, 0, 0, 0, 1, 0, 1, 0};
    static constexpr double kNativeToSky[9] = {1, 0, 0, 0, 0, 1, 0, 1, 0};
    static constexpr float kHalfSqrt2 = 0.7071067811865475244f;

    SplatYUp() {
        fill_sh_rows(kRotation, _fwd_rows);
        fill_sh_rows(kRotationInv, _inv_rows);
    }

    static void apply_position(float mean[3], bool to_native = false) {
        const float y = mean[1], z = mean[2];
        mean[1] = to_native ? z : -z;
        mean[2] = to_native ? -y : y;
    }

    static void apply_quaternion(float quat[4], bool to_native = false) {
        const float w = quat[0], x = quat[1], y = quat[2], z = quat[3];
        if (to_native) {
            quat[0] = kHalfSqrt2 * (w + x);
            quat[1] = kHalfSqrt2 * (x - w);
            quat[2] = kHalfSqrt2 * (y + z);
            quat[3] = kHalfSqrt2 * (z - y);
        } else {
            quat[0] = kHalfSqrt2 * (w - x);
            quat[1] = kHalfSqrt2 * (w + x);
            quat[2] = kHalfSqrt2 * (y - z);
            quat[3] = kHalfSqrt2 * (y + z);
        }
    }

    // Left-multiplies a row-major 3x3 rotation matrix by kRotation (or kRotationInv).
    static void apply_rotation_matrix(double R[9], bool to_native = false) {
        for (int c = 0; c < 3; ++c) {
            const double r1 = R[3 + c], r2 = R[6 + c];
            R[3 + c] = to_native ? r2 : -r2;
            R[6 + c] = to_native ? -r1 : r1;
        }
    }

    // Transforms a camera-to-world pose (R, t) synchronously with splat positions.
    static void apply_pose(double R[9], double t[3], bool to_native = false) {
        apply_rotation_matrix(R, to_native);
        const double y = t[1], z = t[2];
        t[1] = to_native ? z : -z;
        t[2] = to_native ? -y : y;
    }

    // Transforms a row-major 4x4 camera-to-world matrix synchronously with splat positions.
    static void apply_pose_4x4(double M[16], bool to_native = false) {
        for (int c = 0; c < 4; ++c) {
            const double r1 = M[4 + c], r2 = M[8 + c];
            M[4 + c] = to_native ? r2 : -r2;
            M[8 + c] = to_native ? -r1 : r1;
        }
    }

    // Transforms a world-to-camera rotation (R' = R * M^T); t_w2c is invariant.
    static void apply_w2c(double R[9], bool to_native = false) {
        for (int r = 0; r < 3; ++r) {
            const double c1 = R[r * 3 + 1], c2 = R[r * 3 + 2];
            R[r * 3 + 1] = to_native ? c2 : -c2;
            R[r * 3 + 2] = to_native ? -c1 : c1;
        }
    }

    void apply(float* mean, float* quat, float* rest, ColorBasis basis,
               bool to_native = false) const {
        apply_position(mean, to_native);
        apply_quaternion(quat, to_native);
        if (!rest) return;
        const int n = basis.sh_coeffs();
        const auto& rows = to_native ? _inv_rows : _fwd_rows;
        float rotated[24 * 3]{};
        for (int a = 0; a < n; ++a)
            for (const auto& term : rows[a])
                for (int ch = 0; ch < 3; ++ch)
                    rotated[3 * a + ch] += term.value * rest[3 * term.column + ch];
        std::copy(rotated, rotated + 3 * n, rest);
        for (int l = 0; l < basis.sb_lobes; ++l) {
            float* lobe = rest + 3 * n + sb::kLobeFloats * l;
            double a[3];
            sb::axis(lobe[3], lobe[4], a);
            const double by = to_native ? a[2] : -a[2];
            const double bz = to_native ? -a[1] : a[1];
            lobe[3] = float(std::acos(std::fmin(std::fmax(bz, -1.0), 1.0)));
            lobe[4] = float(std::atan2(by, a[0]));
        }
    }

private:
    struct Term { int column; float value; };
    using RowTable = std::array<std::vector<Term>, 24>;

    static void fill_sh_rows(const double rotation[9], RowTable& rows) {
        const ShRotation sh(rotation, ShRotation::kMaxDegree);
        for (int l = 1; l <= ShRotation::kMaxDegree; ++l) {
            const int w = 2 * l + 1, at = l * l - 1;
            for (int a = 0; a < w; ++a)
                for (int b = 0; b < w; ++b) {
                    const double value = sh.band(l)[a * w + b];
                    if (std::abs(value) > 1e-12)
                        rows[at + a].push_back({at + b, float(value)});
                }
        }
    }

    RowTable _fwd_rows;
    RowTable _inv_rows;
};

} // namespace spirula
