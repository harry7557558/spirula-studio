#include "checkpoint/SplatTransform.h"
#include "checkpoint/SplatYUp.h"
#include "core/ColorBasis.h"
#include "core/Similarity.h"
#include "core/SphericalBeta.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace {

int g_failed = 0;

void check(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++g_failed;
    }
}

bool close_enough(double a, double b, double eps = 1e-6) {
    return std::fabs(a - b) <= eps;
}

void mul3(const double A[9], const double B[9], double out[9]) {
    double r[9]{};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            for (int k = 0; k < 3; ++k)
                r[i * 3 + j] += A[i * 3 + k] * B[k * 3 + j];
    std::copy(r, r + 9, out);
}

void mul3v(const double A[9], const double v[3], double out[3]) {
    for (int i = 0; i < 3; ++i)
        out[i] = A[i * 3] * v[0] + A[i * 3 + 1] * v[1] + A[i * 3 + 2] * v[2];
}

void test_matrices_and_ry180_alignment() {
    using spirula::SplatYUp;
    const double Rz180[9] = {-1, 0, 0, 0, -1, 0, 0, 0, 1};
    const double Ry180[9] = {-1, 0, 0, 0, 1, 0, 0, 0, -1};
    const double RxNeg90[9] = {1, 0, 0, 0, 0, 1, 0, -1, 0};

    double id[9], viewer_from_ply[9], viewer_from_ry[9];
    mul3(SplatYUp::kRotation, SplatYUp::kRotationInv, id);
    mul3(Rz180, SplatYUp::kRotation, viewer_from_ply);
    mul3(Ry180, RxNeg90, viewer_from_ry);

    bool id_ok = true, viewer_ok = true, ry_ok = true;
    for (int i = 0; i < 9; ++i) {
        id_ok &= close_enough(id[i], (i / 3 == i % 3) ? 1.0 : 0.0, 1e-12);
        viewer_ok &= close_enough(viewer_from_ply[i], SplatYUp::kViewerRotation[i], 1e-12);
        ry_ok &= close_enough(viewer_from_ry[i], SplatYUp::kViewerRotation[i], 1e-12);
    }
    check(id_ok, "kRotation * kRotationInv == I");
    check(viewer_ok, "Rz(180) * kRotation == kViewerRotation");
    check(ry_ok, "Ry(180) * Rx(-90) == kViewerRotation");

    // Position mapping: (cx, cy, cz) -> stored (cx, -cz, cy) -> viewer (-cx, cz, cy).
    const float src[3] = {1.25f, -2.5f, 3.75f};
    float p[3] = {src[0], src[1], src[2]};
    SplatYUp::apply_position(p, false);
    check(close_enough(p[0], src[0]) && close_enough(p[1], -src[2]) && close_enough(p[2], src[1]),
          "stored Y-up position is (cx, -cz, cy)");

    const float viewer[3] = {-p[0], -p[1], p[2]};
    check(close_enough(viewer[0], -src[0]) && close_enough(viewer[1], src[2]) && close_enough(viewer[2], src[1]),
          "viewer Y-up position after Rz(180) is (-cx, cz, cy)");

    SplatYUp::apply_position(p, true);
    check(close_enough(p[0], src[0]) && close_enough(p[1], src[1]) && close_enough(p[2], src[2]),
          "position round-trip restores (cx, cy, cz)");
}

void test_splat_attributes_and_round_trip() {
    using spirula::SplatYUp;
    const SplatYUp turn;
    spirula::Sim3 fwd, inv;
    std::copy(std::begin(SplatYUp::kRotation), std::end(SplatYUp::kRotation), fwd.R);
    std::copy(std::begin(SplatYUp::kRotationInv), std::end(SplatYUp::kRotationInv), inv.R);

    for (int degree = 0; degree <= ColorBasis::kMaxShDegree; ++degree) {
        const ColorBasis basis{degree, 3};
        const spirula::SplatTransform ref_fwd(fwd, basis);
        const spirula::SplatTransform ref_inv(inv, basis);

        for (int sample = 0; sample < 20; ++sample) {
            float p[3] = {0.3f + 0.1f * sample, -0.5f, 1.2f - 0.05f * sample};
            float q[4] = {0.7f, 0.2f, -0.4f, 0.1f + 0.02f * sample};
            float p0[3] = {p[0], p[1], p[2]};
            float q0[4] = {q[0], q[1], q[2], q[3]};
            float pr[3] = {p[0], p[1], p[2]};
            float qr[4] = {q[0], q[1], q[2], q[3]};
            float scales[3] = {-2.f, -1.f, -3.f};

            std::vector<float> rest(size_t(3 * basis.coeffs()));
            for (size_t i = 0; i < rest.size(); ++i)
                rest[i] = std::sin(float(i + sample * 7));
            auto orig = rest, exp_fwd = rest;

            ref_fwd.apply(pr, qr, scales, exp_fwd.data());
            turn.apply(p, q, rest.data(), basis, false);

            for (int a = 0; a < 3; ++a) check(close_enough(p[a], pr[a], 1e-6), "forward mean matches Sim3");
            const float sign = q[0] * qr[0] + q[1] * qr[1] + q[2] * qr[2] + q[3] * qr[3] < 0 ? -1.f : 1.f;
            for (int a = 0; a < 4; ++a) check(close_enough(q[a], sign * qr[a], 2e-6), "forward quat matches Sim3");
            for (size_t a = 0; a < rest.size(); ++a)
                check(close_enough(rest[a], exp_fwd[a], 2e-6), "forward SH/lobe matches Sim3");

            // Check inverse against Sim3 reference directly from the turned state.
            float pi[3] = {p[0], p[1], p[2]}, qi[4] = {q[0], q[1], q[2], q[3]};
            auto exp_inv = rest;
            ref_inv.apply(pi, qi, scales, exp_inv.data());
            turn.apply(p, q, rest.data(), basis, true);

            for (int a = 0; a < 3; ++a) check(close_enough(p[a], p0[a], 1e-6), "round-trip mean");
            for (int a = 0; a < 4; ++a) check(close_enough(q[a], q0[a], 2e-6), "round-trip quat exact");
            for (int a = 0; a < 3 * basis.sh_coeffs(); ++a)
                check(close_enough(rest[size_t(a)], orig[size_t(a)], 2e-6), "round-trip SH");
            for (int l = 0; l < basis.sb_lobes; ++l) {
                const size_t at = size_t(3 * basis.sh_coeffs() + spirula::sb::kLobeFloats * l);
                double a[3], b[3];
                spirula::sb::axis(rest[at + 3], rest[at + 4], a);
                spirula::sb::axis(orig[at + 3], orig[at + 4], b);
                for (int k = 0; k < 3; ++k) check(close_enough(a[k], b[k], 2e-6), "round-trip lobe axis");
            }
        }
    }
}

void test_camera_pose_and_matrix_consistency() {
    using spirula::SplatYUp;
    // Arbitrary orthonormal camera-to-world rotation (ZYX Euler).
    const double a = 0.4, b = -0.3, c = 0.7;
    const double ca = std::cos(a), sa = std::sin(a);
    const double cb = std::cos(b), sb = std::sin(b);
    const double cc = std::cos(c), sc = std::sin(c);
    const double Rz[9] = {ca, -sa, 0, sa, ca, 0, 0, 0, 1};
    const double Ry[9] = {cb, 0, sb, 0, 1, 0, -sb, 0, cb};
    const double Rx[9] = {1, 0, 0, 0, cc, -sc, 0, sc, cc};
    double R_zy[9], R_c2w[9];
    mul3(Rz, Ry, R_zy);
    mul3(R_zy, Rx, R_c2w);
    const double t_c2w[3] = {1.5, -2.0, 0.75};

    // World point and its camera-space coordinates p_cam = R_c2w^T (p_w - t_c2w).
    const double p_w[3] = {-0.8, 3.1, 2.4};
    double R_w2c[9];
    for (int r = 0; r < 3; ++r)
        for (int col = 0; col < 3; ++col)
            R_w2c[r * 3 + col] = R_c2w[col * 3 + r];
    const double diff[3] = {p_w[0] - t_c2w[0], p_w[1] - t_c2w[1], p_w[2] - t_c2w[2]};
    double p_cam[3], t_w2c[3];
    mul3v(R_w2c, diff, p_cam);
    mul3v(R_w2c, t_c2w, t_w2c);
    for (double& v : t_w2c) v = -v;

    // Transform point, c2w pose, 4x4 matrix, and w2c rotation into Y-up space.
    float pf[3] = {float(p_w[0]), float(p_w[1]), float(p_w[2])};
    SplatYUp::apply_position(pf, false);
    const double p_yup[3] = {pf[0], pf[1], pf[2]};

    double R_c2w_yup[9], t_c2w_yup[3] = {t_c2w[0], t_c2w[1], t_c2w[2]};
    std::copy(R_c2w, R_c2w + 9, R_c2w_yup);
    SplatYUp::apply_pose(R_c2w_yup, t_c2w_yup, false);

    double M4[16] = {
        R_c2w[0], R_c2w[1], R_c2w[2], t_c2w[0],
        R_c2w[3], R_c2w[4], R_c2w[5], t_c2w[1],
        R_c2w[6], R_c2w[7], R_c2w[8], t_c2w[2],
        0, 0, 0, 1
    };
    SplatYUp::apply_pose_4x4(M4, false);
    for (int r = 0; r < 3; ++r) {
        for (int col = 0; col < 3; ++col)
            check(close_enough(M4[r * 4 + col], R_c2w_yup[r * 3 + col], 1e-12), "4x4 rotation matches apply_pose");
        check(close_enough(M4[r * 4 + 3], t_c2w_yup[r], 1e-12), "4x4 translation matches apply_pose");
    }

    double R_w2c_yup[9];
    std::copy(R_w2c, R_w2c + 9, R_w2c_yup);
    SplatYUp::apply_w2c(R_w2c_yup, false);

    // Camera-space coordinates must be identical in Y-up space.
    double p_cam_yup[3];
    mul3v(R_w2c_yup, p_yup, p_cam_yup);
    for (int i = 0; i < 3; ++i) p_cam_yup[i] += t_w2c[i];
    for (int i = 0; i < 3; ++i)
        check(close_enough(p_cam_yup[i], p_cam[i], 1e-5), "w2c projection invariant under Y-up transform");

    double diff_yup[3] = {p_yup[0] - t_c2w_yup[0], p_yup[1] - t_c2w_yup[1], p_yup[2] - t_c2w_yup[2]};
    double R_c2w_yup_T[9], p_cam_c2w[3];
    for (int r = 0; r < 3; ++r)
        for (int col = 0; col < 3; ++col)
            R_c2w_yup_T[r * 3 + col] = R_c2w_yup[col * 3 + r];
    mul3v(R_c2w_yup_T, diff_yup, p_cam_c2w);
    for (int i = 0; i < 3; ++i)
        check(close_enough(p_cam_c2w[i], p_cam[i], 1e-5), "c2w camera-space coords invariant under Y-up transform");

    // Round-trip all pose representations back to native.
    SplatYUp::apply_pose(R_c2w_yup, t_c2w_yup, true);
    SplatYUp::apply_pose_4x4(M4, true);
    SplatYUp::apply_w2c(R_w2c_yup, true);
    for (int i = 0; i < 9; ++i) {
        check(close_enough(R_c2w_yup[i], R_c2w[i], 1e-12), "c2w rotation round-trip");
        check(close_enough(R_w2c_yup[i], R_w2c[i], 1e-12), "w2c rotation round-trip");
    }
    for (int i = 0; i < 3; ++i) {
        check(close_enough(t_c2w_yup[i], t_c2w[i], 1e-12), "c2w translation round-trip");
        check(close_enough(M4[i * 4 + 3], t_c2w[i], 1e-12), "4x4 translation round-trip");
    }
}

}  // namespace

int main() {
    test_matrices_and_ry180_alignment();
    test_splat_attributes_and_round_trip();
    test_camera_pose_and_matrix_consistency();
    if (g_failed) {
        std::fprintf(stderr, "%d check(s) failed\n", g_failed);
        return 1;
    }
    std::puts("splat_y_up_test: all checks passed");
    return 0;
}
