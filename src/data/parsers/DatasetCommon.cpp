// DatasetCommon.cpp -- shared dataset-bake helpers (see DatasetParser.h),
// used by every format parser. Also built into the WebAssembly viewer, so
// nothing here may reach the engine or the host camera math.

#include "core/ColorSpace.h"
#include "core/HardwareThreads.h"
#include "data/DatasetParser.h"
#include "data/ImageDiscovery.h"
#include "data/SourceCamera.h"
#include "data/parsers/DatasetPaths.h"
#include "i18n/catalog/Data.h"
#include "sfm/core/Exif.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <sstream>
#include <stdexcept>

namespace fs = std::filesystem;

namespace dsparse {

ColmapPoints3D read_seed_pointcloud(const std::string& dataset_dir,
                                   const std::string& path) {
    const auto* input = spirula::stream_input::active();
    const auto seed = paths::candidate(dataset_dir, path);
    const std::string resolved = seed.string();
    // A model folder seeds with its own points: an edited copy of the
    // reconstruction saved beside the original in sparse/.
    std::error_code ec;
    ColmapPoints3D points;
    if (!spirula::stream_input::is_directory(seed, ec)) {
        points = read_ply_points(input ? input->reference(dataset_dir, path).string() : resolved);
    } else {
        const bool binary = spirula::stream_input::is_regular_file(seed / "points3D.bin", ec);
        if (input) input->reference(seed, binary ? "points3D.bin" : "points3D.txt");
        points = binary ? read_points3D_binary(resolved) : read_points3D_text(resolved);
    }
    if (points.num() == 0)
        throw std::runtime_error(spirula::i18n::format(
            spirula::i18n::msg::data::seed_cloud_empty, {resolved}));
    for (double v : points.xyz)
        if (!std::isfinite(v))
            throw std::runtime_error(spirula::i18n::format(
                spirula::i18n::msg::data::seed_cloud_nonfinite, {resolved}));
    return points;
}

// Each image's EXIF Orientation, or an empty vector when nothing asks for a
// turn. Only JPEG carries the tag, so anything else is skipped without opening
// it -- a dataset of PNGs costs nothing.
std::vector<uint8_t> read_exif_orientations(const std::string& mode,
                                            const std::vector<std::string>& paths) {
    std::vector<uint8_t> out;
    if (mode.empty() || mode == "none") return out;
    out.assign(paths.size(), 1);
    const int64_t n = (int64_t)paths.size();
#pragma omp parallel for schedule(dynamic, 16) num_threads(spirula::omp_threads())
    for (int64_t i = 0; i < n; i++) {
        std::string ext = fs::path(paths[i]).extension().string();
        for (char& c : ext) c = (char)std::tolower((unsigned char)c);
        if (ext != ".jpg" && ext != ".jpeg") continue;
        if (const auto* facts = spirula::stream_input::image(paths[i]))
            out[i] = (uint8_t)facts->orientation;
        else
            out[i] = (uint8_t)sfm::exifOrientation(paths[i]);
    }
    if (std::all_of(out.begin(), out.end(), [](uint8_t o) { return o == 1; })) out.clear();
    return out;
}

// The up each image is levelled by, in the c2w (OpenGL) convention: x right,
// y UP, so the CV vector sfm::exifUpInCamera gives has its y negated.
static void exif_up_gl(uint8_t orientation, double up[3]) {
    sfm::exifUpInCamera(orientation, up);
    up[1] = -up[1];
}

namespace {

void eigen_symmetric_3x3(const double A_in[3][3], double w[3], double V[3][3]) {
    double A[3][3];
    for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 3; c++) {
            A[r][c] = A_in[r][c];
            V[r][c] = (r == c ? 1.0 : 0.0);
        }
    }
    for (int sweep = 0; sweep < 30; sweep++) {
        const double off = A[0][1] * A[0][1] + A[0][2] * A[0][2] + A[1][2] * A[1][2];
        if (off < 1e-30) break;
        for (int p = 0; p < 2; p++) {
            for (int q = p + 1; q < 3; q++) {
                if (std::abs(A[p][q]) < 1e-300) continue;
                const double th = 0.5 * (A[q][q] - A[p][p]) / A[p][q];
                const double t = (th >= 0.0 ? 1.0 : -1.0) / (std::abs(th) + std::sqrt(th * th + 1.0));
                const double c = 1.0 / std::sqrt(t * t + 1.0);
                const double s = t * c;
                for (int k = 0; k < 3; k++) {
                    const double akp = A[k][p], akq = A[k][q];
                    A[k][p] = c * akp - s * akq;
                    A[k][q] = s * akp + c * akq;
                }
                for (int k = 0; k < 3; k++) {
                    const double apk = A[p][k], aqk = A[q][k];
                    A[p][k] = c * apk - s * aqk;
                    A[q][k] = s * apk + c * aqk;
                }
                for (int k = 0; k < 3; k++) {
                    const double vkp = V[k][p], vkq = V[k][q];
                    V[k][p] = c * vkp - s * vkq;
                    V[k][q] = s * vkp + c * vkq;
                }
            }
        }
    }
    int order[3] = {0, 1, 2};
    std::sort(order, order + 3, [&](int i, int j) { return A[i][i] < A[j][j]; });
    double V_sorted[3][3];
    for (int k = 0; k < 3; k++) {
        w[k] = A[order[k]][order[k]];
        for (int r = 0; r < 3; r++) V_sorted[r][k] = V[r][order[k]];
    }
    std::copy(&V_sorted[0][0], &V_sorted[0][0] + 9, &V[0][0]);
}

inline double det3x3(const double M[3][3]) {
    return M[0][0] * (M[1][1] * M[2][2] - M[1][2] * M[2][1]) -
           M[0][1] * (M[1][0] * M[2][2] - M[1][2] * M[2][0]) +
           M[0][2] * (M[1][0] * M[2][1] - M[1][1] * M[2][0]);
}

void align_up_to_z(const double up[3], double R[3][3]) {
    double axis[3] = {up[1], -up[0], 0.0};  // up x +z
    double s = std::sqrt(axis[0]*axis[0] + axis[1]*axis[1]);
    double c = up[2];
    std::fill(&R[0][0], &R[0][0] + 9, 0.0);
    R[0][0] = R[1][1] = R[2][2] = 1.0;
    if (s > 1e-12) {
        for (auto& a : axis) a /= s;
        double C = 1.0 - c;
        double Rr[3][3] = {
            {c + axis[0]*axis[0]*C,         axis[0]*axis[1]*C - axis[2]*s, axis[1]*s},
            {axis[0]*axis[1]*C + axis[2]*s, c + axis[1]*axis[1]*C,        -axis[0]*s},
            {-axis[1]*s,                    axis[0]*s,                     c},
        };
        std::copy(&Rr[0][0], &Rr[0][0] + 9, &R[0][0]);
    } else if (c < 0.0) {
        R[1][1] = -1.0; R[2][2] = -1.0;  // up == -z: 180 deg flip
    }
}

using Vec3 = std::array<double, 3>;
using Mat3 = std::array<std::array<double, 3>, 3>;

Vec3 mat_vec(const Mat3& M, const Vec3& v) {
    Vec3 o{};
    for (int r = 0; r < 3; r++) o[r] = M[r][0]*v[0] + M[r][1]*v[1] + M[r][2]*v[2];
    return o;
}

Mat3 mat_mul(const Mat3& A, const Mat3& B) {
    Mat3 C{};
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 3; c++)
            C[r][c] = A[r][0]*B[0][c] + A[r][1]*B[1][c] + A[r][2]*B[2][c];
    return C;
}

Vec3 cross3(const Vec3& a, const Vec3& b) {
    return {a[1]*b[2] - a[2]*b[1], a[2]*b[0] - a[0]*b[2], a[0]*b[1] - a[1]*b[0]};
}

double dot3(const Vec3& a, const Vec3& b) { return a[0]*b[0] + a[1]*b[1] + a[2]*b[2]; }

bool normalize3(Vec3& v) {
    const double l = std::sqrt(dot3(v, v));
    if (!(l > 1e-12) || !std::isfinite(l)) return false;
    for (double& x : v) x /= l;
    return true;
}

// Median of `v`, which it reorders.
double median_reordering(std::vector<double>& v) {
    if (v.empty()) return 0.0;
    const size_t mid = v.size() / 2;
    std::nth_element(v.begin(), v.begin() + mid, v.end());
    const double hi = v[mid];
    if (v.size() % 2 == 1) return hi;
    return 0.5 * (*std::max_element(v.begin(), v.begin() + mid) + hi);
}

Vec3 median_per_axis(const std::vector<Vec3>& pts) {
    Vec3 m{};
    std::vector<double> col(pts.size());
    for (int d = 0; d < 3; d++) {
        for (size_t i = 0; i < pts.size(); i++) col[i] = pts[i][d];
        m[d] = median_reordering(col);
    }
    return m;
}

// Proper rotation taking unit `a` onto unit `b` by the shortest arc; nearly
// opposite vectors turn half a revolution about an orthogonal axis (det +1).
Mat3 rotation_between(const Vec3& a, const Vec3& b) {
    Mat3 R{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
    const double c = dot3(a, b);
    if (1.0 + c > 1e-8) {
        const Vec3 v = cross3(a, b);
        const Mat3 K{{{0, -v[2], v[1]}, {v[2], 0, -v[0]}, {-v[1], v[0], 0}}};
        const Mat3 K2 = mat_mul(K, K);
        for (int r = 0; r < 3; r++)
            for (int k = 0; k < 3; k++)
                R[r][k] += K[r][k] + K2[r][k] / (1.0 + c);
        return R;
    }
    Vec3 axis = std::abs(a[0]) < 0.9 ? Vec3{1, 0, 0} : Vec3{0, 1, 0};
    const double along = dot3(axis, a);
    for (int k = 0; k < 3; k++) axis[k] -= along * a[k];
    normalize3(axis);
    for (int r = 0; r < 3; r++)
        for (int k = 0; k < 3; k++)
            R[r][k] = 2.0 * axis[r] * axis[k] - (r == k ? 1.0 : 0.0);
    return R;
}

// gsplat rigid map p' = R p + t and scene scale (camera up -> -y, point PCA on
// axes, floor test; details and differences in docs/notes/pose-normalization.md).
// Returns false on failure (<4 points, degenerate spread, or no valid cameras).
bool gsplat_rigid_transform(const double* c2w, int64_t n,
                            const std::vector<char>& inlier,
                            const uint8_t* exif_orientation,
                            const double* points_xyz, int64_t n_points,
                            Mat3& R_out, Vec3& t_out, double& scene_scale_out) {
    if (!points_xyz || n_points <= 0 || n <= 0) return false;

    // A point cloud of tens of millions costs a per-axis nth_element per pass;
    // every statistic below is a median or a covariance, and a strided sample of
    // four million of them is not distinguishable from the whole.
    constexpr int64_t kMaxSamples = int64_t(1) << 22;
    const int64_t step = n_points > kMaxSamples ? (n_points + kMaxSamples - 1) / kMaxSamples : 1;
    std::vector<Vec3> pts;
    pts.reserve((size_t)(n_points / step + 1));
    for (int64_t i = 0; i < n_points; i += step) {
        const double* p = points_xyz + i * 3;
        if (std::isfinite(p[0]) && std::isfinite(p[1]) && std::isfinite(p[2]))
            pts.push_back({p[0], p[1], p[2]});
    }
    if (pts.size() < 4) return false;

    struct Cam { Vec3 pos, fwd; };
    std::vector<Cam> cams;
    Vec3 up{0, 0, 0};
    for (int64_t i = 0; i < n; i++) {
        if (!inlier[i]) continue;
        const double* m = c2w + i * 12;
        Cam c;
        c.pos = {m[3], m[7], m[11]};
        c.fwd = {-m[2], -m[6], -m[10]};      // OpenGL: the optical axis is -z
        if (!std::isfinite(c.pos[0] + c.pos[1] + c.pos[2])) continue;
        double u[3] = {0, 1, 0};
        if (exif_orientation) exif_up_gl(exif_orientation[i], u);
        for (int r = 0; r < 3; r++)
            up[r] += m[r*4 + 0] * u[0] + m[r*4 + 1] * u[1] + m[r*4 + 2] * u[2];
        cams.push_back(c);
    }
    if (cams.empty() || !normalize3(up)) return false;

    // 1. Level: the mean camera up goes to -y, the way gsplat's frame is built.
    const Mat3 R_level = rotation_between(up, Vec3{0, -1, 0});
    std::vector<Vec3> nearest;
    nearest.reserve(cams.size());
    for (Cam& c : cams) {
        c.pos = mat_vec(R_level, c.pos);
        c.fwd = mat_vec(R_level, c.fwd);
        if (!normalize3(c.fwd)) continue;
        // The point of the optical axis closest to the origin.
        const double s = -dot3(c.fwd, c.pos);
        nearest.push_back({c.pos[0] + s * c.fwd[0], c.pos[1] + s * c.fwd[1],
                           c.pos[2] + s * c.fwd[2]});
    }
    if (nearest.empty()) return false;
    const Vec3 med = median_per_axis(nearest);
    const Vec3 t_level = {-med[0], -med[1], -med[2]};
    for (Vec3& p : pts) {
        p = mat_vec(R_level, p);
        for (int k = 0; k < 3; k++) p[k] += t_level[k];
    }

    // 2. Principal axes of the points about their per-axis median.
    const Vec3 centroid = median_per_axis(pts);
    double C[3][3] = {};
    for (const Vec3& p : pts) {
        const double d[3] = {p[0] - centroid[0], p[1] - centroid[1], p[2] - centroid[2]};
        for (int r = 0; r < 3; r++)
            for (int c = 0; c < 3; c++) C[r][c] += d[r] * d[c];
    }
    // The solver stops on an absolute tolerance, so hand it a unit-trace matrix:
    // a scene a millimetre across must resolve its axes as well as a city.
    const double trace = C[0][0] + C[1][1] + C[2][2];
    if (!(trace > 0.0) || !std::isfinite(trace)) return false;
    for (auto& row : C)
        for (double& x : row) x /= trace;
    double w[3], V[3][3];
    eigen_symmetric_3x3(C, w, V);          // ascending: V's column 2 is the largest
    if (!(w[2] > 0.0) || !std::isfinite(w[2])) return false;
    auto axis_of = [&](int col) {
        Vec3 v = {V[0][col], V[1][col], V[2][col]};
        int big = 0;
        for (int k = 1; k < 3; k++)
            if (std::abs(v[k]) > std::abs(v[big])) big = k;
        if (v[big] < 0.0) for (double& x : v) x = -x;
        return v;
    };
    const Vec3 ax = axis_of(2), ay = axis_of(1);
    Vec3 az = cross3(ax, ay);              // right-handed, so det(R_pca) = +1
    if (!normalize3(az)) return false;
    const Mat3 R_pca{{{ax[0], ax[1], ax[2]}, {ay[0], ay[1], ay[2]}, {az[0], az[1], az[2]}}};

    // 3. Which way is up: the heavy side of the height distribution is the floor.
    std::vector<double> height(pts.size());
    double mean_height = 0.0;
    for (size_t i = 0; i < pts.size(); i++) {
        const Vec3 d = {pts[i][0] - centroid[0], pts[i][1] - centroid[1],
                        pts[i][2] - centroid[2]};
        height[i] = dot3(az, d);
        mean_height += height[i];
    }
    mean_height /= (double)pts.size();
    const bool flip = median_reordering(height) > mean_height;
    const Mat3 R_flip{{{1, 0, 0}, {0, flip ? -1.0 : 1.0, 0}, {0, 0, flip ? -1.0 : 1.0}}};

    // p' = R_flip R_pca (R_level p + t_level - centroid)
    const Mat3 R_all = mat_mul(R_flip, mat_mul(R_pca, R_level));
    const Vec3 shift = {t_level[0] - centroid[0], t_level[1] - centroid[1],
                        t_level[2] - centroid[2]};
    R_out = R_all;
    t_out = mat_vec(mat_mul(R_flip, R_pca), shift);

    // Scene scale: 1.1 x the farthest camera from the cameras' mean, in the
    // final frame (gsplat's `scene_scale`).
    std::vector<Vec3> final_pos;
    final_pos.reserve(cams.size());
    Vec3 mean_pos{0, 0, 0};
    for (int64_t i = 0; i < n; i++) {
        if (!inlier[i]) continue;
        const double* m = c2w + i * 12;
        Vec3 p = mat_vec(R_all, Vec3{m[3], m[7], m[11]});
        if (!std::isfinite(p[0] + p[1] + p[2])) continue;
        for (int k = 0; k < 3; k++) p[k] += t_out[k];
        final_pos.push_back(p);
        for (int k = 0; k < 3; k++) mean_pos[k] += p[k];
    }
    if (final_pos.empty()) return false;
    for (double& x : mean_pos) x /= (double)final_pos.size();
    double max_dist = 0.0;
    for (const Vec3& p : final_pos) {
        const Vec3 d = {p[0] - mean_pos[0], p[1] - mean_pos[1], p[2] - mean_pos[2]};
        max_dist = std::max(max_dist, std::sqrt(dot3(d, d)));
    }
    scene_scale_out = 1.1 * max_dist;
    return true;
}

}  // namespace

// T_n_from_camera = scale * [R_align | -R_align @ center]. Supports orientation
// {up, pca, vertical, none} and center {poses, focus, none}, or `gsplat` for both.
// With unusable seed points gsplat falls back to up/poses (*gsplat_fell_back = true).
double compute_normalized_transform(const double* c2w, int64_t n,
                                    double T_out[16], double R_out[9],
                                    const uint8_t* exif_orientation,
                                    const std::string& orientation_method,
                                    const std::string& center_method,
                                    bool auto_scale_poses,
                                    const double* points_xyz,
                                    int64_t n_points,
                                    bool* gsplat_fell_back) {
    std::fill(T_out, T_out + 16, 0.0);
    T_out[0] = T_out[5] = T_out[10] = T_out[15] = 1.0;
    if (R_out) {
        std::fill(R_out, R_out + 9, 0.0);
        R_out[0] = R_out[4] = R_out[8] = 1.0;
    }
    if (gsplat_fell_back) *gsplat_fell_back = false;
    if (n <= 0) return 1.0;
    std::vector<double> pos(n * 3);
    for (int64_t i = 0; i < n; i++)
        for (int r = 0; r < 3; r++) pos[i*3 + r] = c2w[i*12 + r*4 + 3];
    const std::vector<char> inlier = outlier_keep_mask(pos, n, kStrayCameraThreshold);

    if (orientation_method == "gsplat" || center_method == "gsplat") {
        Mat3 Rg;
        Vec3 tg;
        double scene_scale = 0.0;
        if (gsplat_rigid_transform(c2w, n, inlier, exif_orientation, points_xyz,
                                   n_points, Rg, tg, scene_scale)) {
            const double scale_factor =
                (auto_scale_poses && scene_scale > 1e-9) ? 1.0 / scene_scale : 1.0;
            for (int r = 0; r < 3; r++) {
                for (int c = 0; c < 3; c++) {
                    T_out[r*4 + c] = Rg[r][c] * scale_factor;
                    if (R_out) R_out[r*3 + c] = Rg[r][c];
                }
                T_out[r*4 + 3] = tg[r] * scale_factor;
            }
            return scale_factor;
        }
        if (gsplat_fell_back) *gsplat_fell_back = true;
        // Falls through: neither name below is a method it knows, which is
        // `up` for the orientation and `poses` for the centre.
    }
    double up[3] = {0, 0, 0}, mean_origin[3] = {0, 0, 0};
    int64_t n_inlier = 0;
    for (int64_t i = 0; i < n; i++) {
        double u[3] = {0, 1, 0};
        if (exif_orientation) exif_up_gl(exif_orientation[i], u);
        for (int r = 0; r < 3; r++)
            for (int k = 0; k < 3; k++) up[r] += c2w[i*12 + r*4 + k] * u[k];
        if (!inlier[i]) continue;
        n_inlier++;
        for (int r = 0; r < 3; r++) mean_origin[r] += pos[i*3 + r];
    }
    double un = std::sqrt(up[0]*up[0] + up[1]*up[1] + up[2]*up[2]);
    for (auto& u : up) u /= std::max(un, 1e-12);
    if (n_inlier > 0) {
        for (auto& c : mean_origin) c /= (double)n_inlier;
    }

    double center[3] = {mean_origin[0], mean_origin[1], mean_origin[2]};
    if (center_method == "focus") {
        if (n_inlier > 0 && n_inlier < n) {
            std::vector<double> inlier_c2w(n_inlier * 12);
            int64_t idx = 0;
            for (int64_t i = 0; i < n; i++) {
                if (!inlier[i]) continue;
                std::copy(c2w + i * 12, c2w + (i + 1) * 12, inlier_c2w.data() + idx * 12);
                idx++;
            }
            std::array<double, 3> foc = focus_of_attention(inlier_c2w.data(), n_inlier, mean_origin);
            center[0] = foc[0]; center[1] = foc[1]; center[2] = foc[2];
        } else {
            std::array<double, 3> foc = focus_of_attention(c2w, n, mean_origin);
            center[0] = foc[0]; center[1] = foc[1]; center[2] = foc[2];
        }
    } else if (center_method == "none") {
        center[0] = center[1] = center[2] = 0.0;
    }

    double R[3][3] = {{1,0,0},{0,1,0},{0,0,1}};
    if (orientation_method == "pca") {
        double C[3][3] = {};
        for (int64_t i = 0; i < n; i++) {
            if (!inlier[i]) continue;
            double d[3];
            for (int r = 0; r < 3; r++) d[r] = pos[i*3 + r] - mean_origin[r];
            for (int r = 0; r < 3; r++)
                for (int c = 0; c < 3; c++) C[r][c] += d[r] * d[c];
        }
        double w[3], V[3][3];
        eigen_symmetric_3x3(C, w, V);
        double V_flipped[3][3];
        for (int r = 0; r < 3; r++) {
            V_flipped[r][0] = V[r][2];
            V_flipped[r][1] = V[r][1];
            V_flipped[r][2] = V[r][0];
        }
        if (det3x3(V_flipped) < 0.0) {
            for (int r = 0; r < 3; r++) V_flipped[r][2] = -V_flipped[r][2];
        }
        if (V_flipped[2][0] * up[0] + V_flipped[2][1] * up[1] + V_flipped[2][2] * up[2] < 0.0) {
            for (int c = 0; c < 3; c++) {
                V_flipped[1][c] = -V_flipped[1][c];
                V_flipped[2][c] = -V_flipped[2][c];
            }
        }
        std::copy(&V_flipped[0][0], &V_flipped[0][0] + 9, &R[0][0]);
    } else if (orientation_method == "vertical") {
        double M[3][3] = {};
        for (int64_t i = 0; i < n; i++) {
            double u_cam[3] = {0, 1, 0};
            if (exif_orientation) exif_up_gl(exif_orientation[i], u_cam);
            double x_cam[3] = {u_cam[1], -u_cam[0], 0.0};
            double x_world[3] = {0, 0, 0};
            for (int r = 0; r < 3; r++)
                for (int k = 0; k < 3; k++) x_world[r] += c2w[i*12 + r*4 + k] * x_cam[k];
            for (int r = 0; r < 3; r++)
                for (int c = 0; c < 3; c++) M[r][c] += x_world[r] * x_world[c];
        }
        double w[3], V[3][3];
        eigen_symmetric_3x3(M, w, V);
        const double S1 = std::sqrt(std::max(0.0, w[1]));
        double up_vert[3] = {up[0], up[1], up[2]};
        if (S1 > 0.17 * std::sqrt((double)n)) {
            double v2[3] = {V[0][0], V[1][0], V[2][0]};
            const double dot = v2[0]*up[0] + v2[1]*up[1] + v2[2]*up[2];
            for (int k = 0; k < 3; k++) up_vert[k] = (dot > 0.0 ? v2[k] : -v2[k]);
        } else {
            double v0[3] = {V[0][2], V[1][2], V[2][2]};
            const double dot = v0[0]*up[0] + v0[1]*up[1] + v0[2]*up[2];
            for (int k = 0; k < 3; k++) up_vert[k] -= dot * v0[k];
            double l = std::sqrt(up_vert[0]*up_vert[0] + up_vert[1]*up_vert[1] + up_vert[2]*up_vert[2]);
            for (int k = 0; k < 3; k++) up_vert[k] /= std::max(l, 1e-12);
        }
        align_up_to_z(up_vert, R);
    } else if (orientation_method == "none") {
        // R stays identity
    } else {
        align_up_to_z(up, R);
    }

    if (R_out) std::copy(&R[0][0], &R[0][0] + 9, R_out);

    double max_abs = 0.0;
    for (int64_t i = 0; i < n; i++) {
        if (!inlier[i]) continue;
        double d[3];
        for (int r = 0; r < 3; r++) d[r] = c2w[i*12 + r*4 + 3] - center[r];
        for (int r = 0; r < 3; r++)
            max_abs = std::max(max_abs,
                std::abs(R[r][0]*d[0] + R[r][1]*d[1] + R[r][2]*d[2]));
    }
    const double scale_factor = (auto_scale_poses && max_abs > 1e-9) ? 1.0 / max_abs : 1.0;

    // T_n_from_camera = scale * [R_align | -R_align @ center]
    for (int r = 0; r < 3; r++) {
        double t = 0.0;
        for (int col = 0; col < 3; col++) {
            T_out[r*4 + col] = R[r][col] * scale_factor;
            t -= R[r][col] * center[col];
        }
        T_out[r*4 + 3] = t * scale_factor;
    }
    return scale_factor;
}

void invert_affine4x4(const double in[16], double out[16]) {
    double a = in[0], b = in[1], c = in[2],
           d = in[4], e = in[5], g = in[6],
           h = in[8], i = in[9], j = in[10];
    double det = a*(e*j - g*i) - b*(d*j - g*h) + c*(d*i - e*h);
    if (std::abs(det) < 1e-30)
        throw std::runtime_error("invert_affine4x4: singular matrix");
    double inv = 1.0 / det;
    double Ai[3][3] = {
        {(e*j - g*i)*inv, (c*i - b*j)*inv, (b*g - c*e)*inv},
        {(g*h - d*j)*inv, (a*j - c*h)*inv, (c*d - a*g)*inv},
        {(d*i - e*h)*inv, (b*h - a*i)*inv, (a*e - b*d)*inv},
    };
    for (int r = 0; r < 3; r++) {
        for (int col = 0; col < 3; col++) out[r*4 + col] = Ai[r][col];
        out[r*4 + 3] = -(Ai[r][0]*in[3] + Ai[r][1]*in[7] + Ai[r][2]*in[11]);
    }
    out[12] = out[13] = out[14] = 0.0;
    out[15] = 1.0;
}

void train_to_normalized_inverse(const ParsedDataset& ds, double out[16]) {
    double T[16];
    for (int i = 0; i < 16; i++) T[i] = ds.train_to_normalized[i];
    invert_affine4x4(T, out);
}


// ---------------------------------------------------------------------------
// eval_mode train subset
// ---------------------------------------------------------------------------
// numpy's `np.linspace(0, n-1, count, dtype=int)`, the index picker both the
// eval-mode fraction split and the validation split use: compute
// (k * (n-1)) / (count-1) in that order, TRUNCATE toward zero (not round),
// and pin the last sample to n-1 exactly. Rounding instead selects different
// frames for most (n, count) pairs -- a different train/val split.
static std::vector<int64_t> linspace_indices(int64_t n, int64_t count) {
    std::vector<int64_t> out;
    if (count <= 0 || n <= 0) return out;
    out.reserve(count);
    for (int64_t k = 0; k < count; k++) {
        if (count == 1) { out.push_back(0); continue; }
        if (k == count - 1) { out.push_back(n - 1); continue; }
        out.push_back((int64_t)(((double)k * (double)(n - 1))
                                / (double)(count - 1)));
    }
    return out;
}

std::vector<int64_t> train_subset(int64_t n, const std::vector<std::string>& names,
                                  const DatasetParserConfig& cfg) {
    std::vector<int64_t> keep;
    if (cfg.eval_mode == "all") {
        keep.resize(n);
        for (int64_t i = 0; i < n; i++) keep[i] = i;
    } else if (cfg.eval_mode == "fraction") {
        int64_t num_train = (int64_t)std::ceil((double)n * cfg.train_split_fraction);
        std::vector<char> flag(n, 0);
        for (int64_t idx : linspace_indices(n, num_train)) flag[idx] = 1;
        for (int64_t i = 0; i < n; i++) if (flag[i]) keep.push_back(i);
    } else if (cfg.eval_mode == "interval") {
        for (int64_t i = 0; i < n; i++)
            if (cfg.eval_interval <= 0 || i % cfg.eval_interval != 0)
                keep.push_back(i);
    } else if (cfg.eval_mode == "filename") {
        for (int64_t i = 0; i < n; i++) {
            std::string base = fs::path(names[i]).filename().string();
            if (base.find("train") != std::string::npos) keep.push_back(i);
            else if (base.find("eval") == std::string::npos)
                throw std::runtime_error(
                    "eval_mode=filename requires 'train'/'eval' in every image "
                    "name; got " + names[i]);
        }
    } else {
        throw std::runtime_error("unknown eval_mode " + cfg.eval_mode);
    }
    if (keep.empty())
        throw std::runtime_error("eval_mode split left no training images");

    if (cfg.split == "eval") {
        // eval_mode="all" means "all images for any split", so the eval side
        // is the full set, not the empty complement.
        if (cfg.eval_mode == "all") return keep;
        std::vector<char> is_train(n, 0);
        for (int64_t i : keep) is_train[i] = 1;
        std::vector<int64_t> other;
        for (int64_t i = 0; i < n; i++) if (!is_train[i]) other.push_back(i);
        // Legal to be empty (e.g. train_split_fraction=1.0); the caller's cue
        // to skip eval entirely.
        return other;
    }
    if (cfg.split != "train")
        throw std::runtime_error("unknown split '" + cfg.split +
                                 "' (expected 'train' or 'eval')");
    return keep;
}


void assign_val_split(ParsedDataset& ds, float validation_fraction) {
    const int64_t n = ds.num_cameras;
    std::vector<char> is_val(n, 0);
    if (validation_fraction > 0.0f && n > 1) {
        int64_t num_train = (int64_t)std::ceil((double)n * (1.0 - validation_fraction));
        std::vector<char> is_train(n, 0);
        for (int64_t idx : linspace_indices(n, num_train)) is_train[idx] = 1;
        for (int64_t i = 0; i < n; i++) is_val[i] = !is_train[i];
    }
    ds.train_indices.clear();
    ds.val_indices.clear();
    for (int64_t i = 0; i < n; i++)
        (is_val[i] ? ds.val_indices : ds.train_indices).push_back((int32_t)i);
}


// ---------------------------------------------------------------------------
// Auxiliary buffer discovery
// ---------------------------------------------------------------------------
namespace {
// Read once per folder, not once per image without a direct match, which made
// discovery quadratic in the image count. A changed folder changes its mtime.
std::shared_ptr<const std::vector<std::string>> listed_files(const fs::path& dir) {
    if (const auto* input = spirula::stream_input::active()) return input->files(dir);
    static std::mutex mu;
    static std::map<std::string, std::pair<fs::file_time_type,
                                           std::shared_ptr<const std::vector<std::string>>>> cache;
    std::error_code ec;
    const fs::file_time_type stamp = fs::last_write_time(dir, ec);
    if (ec) return std::make_shared<const std::vector<std::string>>();
    std::lock_guard<std::mutex> lk(mu);
    if (const auto it = cache.find(dir.string()); it != cache.end() && it->second.first == stamp)
        return it->second.second;
    auto names = std::make_shared<std::vector<std::string>>();
    for (auto it = fs::directory_iterator(dir, ec); !ec && it != fs::directory_iterator();
         it.increment(ec))
        if (it->is_regular_file(ec) && !image_discovery::is_hidden(it->path()))
            names->push_back(it->path().filename().string());
    if (cache.size() >= 16) cache.clear();
    cache[dir.string()] = {stamp, names};
    return names;
}
}  // namespace

std::vector<std::string> find_aux_files(const std::string& aux_dir,
                                        const std::vector<std::string>& rel_names,
                                        const char* suffix_tag) {
    std::vector<std::string> out(rel_names.size());
    std::error_code ec;
    if (const auto* input = spirula::stream_input::active()) {
        if (input->type(aux_dir) != fs::file_type::directory) return out;
        // A failed reference must reach the caller, not escape an OpenMP region.
        for (size_t i = 0; i < rel_names.size(); ++i)
            if (!rel_names[i].empty()) out[i] = find_aux_file(aux_dir, rel_names[i], suffix_tag);
        return out;
    }
    if (!fs::is_directory(aux_dir, ec)) return out;
    const int64_t n = (int64_t)rel_names.size();
#pragma omp parallel for schedule(dynamic, 16) num_threads(spirula::omp_threads())
    for (int64_t i = 0; i < n; i++)
        if (!rel_names[i].empty()) out[i] = find_aux_file(aux_dir, rel_names[i], suffix_tag);
    return out;
}

std::string find_aux_file(const std::string& aux_dir_s, const std::string& rel_name,
                          const char* suffix_tag) {
    fs::path aux_dir(aux_dir_s);
    const auto* input = spirula::stream_input::active();
    const fs::path rel = input ? paths::candidate({}, fs::path(rel_name).generic_u8string())
                               : fs::path(rel_name).lexically_normal();
    if (rel.empty() || rel.is_absolute() || *rel.begin() == "..") return "";
    std::error_code ec;
    if (input ? input->type(aux_dir) != fs::file_type::directory : !fs::is_directory(aux_dir, ec))
        return "";
    const std::string stem_rel = (rel.parent_path() / rel.stem()).string();
    const std::string exts[] = {".png", ".PNG", ".jpg", ".JPG", ".jpeg", ".JPEG"};
    std::vector<std::string> candidates;
    for (const auto& e : exts) {
        candidates.push_back(rel.string() + e);   // image.jpg.png
        candidates.push_back(stem_rel + e);       // image.png
    }
    if (suffix_tag && *suffix_tag) {
        const std::string tag = suffix_tag;
        for (const auto& e : exts) {
            candidates.push_back(rel.string() + "." + tag + e);     // image.jpg.mask.png
            candidates.push_back(stem_rel + "." + tag + e);         // image.mask.png
            candidates.push_back(rel.string() + "_" + tag + e);     // image.jpg_mask.png
            candidates.push_back(stem_rel + "_" + tag + e);         // image_mask.png
            candidates.push_back(rel.string() + "-" + tag + e);     // image.jpg-mask.png
            candidates.push_back(stem_rel + "-" + tag + e);         // image-mask.png
        }
    }
    if (rel.has_parent_path()) {
        const std::string fname = rel.filename().string();
        const std::string fstem = rel.stem().string();
        for (const auto& e : exts) {
            candidates.push_back(fname + e);
            candidates.push_back(fstem + e);
        }
        if (suffix_tag && *suffix_tag) {
            const std::string tag = suffix_tag;
            for (const auto& e : exts) {
                candidates.push_back(fname + "." + tag + e);
                candidates.push_back(fstem + "." + tag + e);
                candidates.push_back(fname + "_" + tag + e);
                candidates.push_back(fstem + "_" + tag + e);
            }
        }
    }
    for (const auto& cand : candidates) {
        fs::path p = aux_dir / cand;
        if (input) {
            if (input->type(p) == fs::file_type::regular)
                return input->reference(aux_dir, fs::path(cand).generic_u8string()).string();
        } else if (fs::exists(p, ec)) return p.string();
    }
    if (suffix_tag && *suffix_tag) {
        const std::string fname = rel.filename().string();
        const std::string tag = suffix_tag;
        // RealityScan's indexed export: "<image file>_<digits>.<tag>.png".
        auto indexed = [&](const std::string& name) {
            if (name.size() <= fname.size() + 1 || name.compare(0, fname.size(), fname) != 0 ||
                name[fname.size()] != '_')
                return false;
            size_t d = fname.size() + 1;
            const size_t digits = d;
            while (d < name.size() && std::isdigit((unsigned char)name[d])) d++;
            if (d == digits || d == name.size() || std::strchr("._-", name[d]) == nullptr)
                return false;
            for (const auto& e : exts)
                if (name.compare(d + 1, std::string::npos, tag + e) == 0) return true;
            return false;
        };
        for (const fs::path& sdir : {aux_dir / rel.parent_path(), aux_dir}) {
            const auto files = listed_files(sdir);
            if (files)
                for (const auto& name : *files)
                    if (indexed(name))
                        return input ? input->reference(sdir, fs::path(name).generic_u8string()).string()
                                     : (sdir / name).string();
            if (!rel.has_parent_path()) break;
        }
    }
    return "";
}


std::string relative_under(const std::string& path, const std::string& dir) {
    const fs::path rel = fs::path(path).lexically_normal().lexically_relative(
        fs::path(dir).lexically_normal());
    if (rel.empty() || *rel.begin() == "..") return "";
    return rel.generic_string();
}


// ---------------------------------------------------------------------------
// Scene centre + outlier rejection
// ---------------------------------------------------------------------------
namespace {
double median_of(std::vector<double>& v) {
    if (v.empty()) return 0.0;
    size_t mid = v.size() / 2;
    std::nth_element(v.begin(), v.begin() + mid, v.end());
    double hi = v[mid];
    if (v.size() % 2 == 1) return hi;
    double lo = *std::max_element(v.begin(), v.begin() + mid);
    return 0.5 * (lo + hi);
}

template <typename T>
std::array<double, 3> mean_of(const T* pos, int64_t n, int stride, int64_t step) {
    double sx = 0.0, sy = 0.0, sz = 0.0;
    int64_t cnt = 0;
#pragma omp parallel for reduction(+:sx,sy,sz,cnt) num_threads(spirula::omp_threads())
    for (int64_t i = 0; i < n; i += step) {
        sx += pos[i*stride]; sy += pos[i*stride+1]; sz += pos[i*stride+2];
        cnt++;
    }
    if (cnt <= 0) return {0.0, 0.0, 0.0};
    return {sx / (double)cnt, sy / (double)cnt, sz / (double)cnt};
}

// Translation columns of c2w [N,3,4], packed [N,3].
std::vector<double> camera_positions(const double* c2w, int64_t n) {
    std::vector<double> pos((size_t)std::max<int64_t>(n, 0) * 3);
    for (int64_t i = 0; i < n; i++)
        for (int r = 0; r < 3; r++) pos[i*3 + r] = c2w[i*12 + r*4 + 3];
    return pos;
}

int64_t sample_step(int64_t n, int64_t max_samples) {
    if (max_samples <= 0 || n <= max_samples) return 1;
    return (n + max_samples - 1) / max_samples;
}

template <typename T>
std::array<double, 3> geometric_median_t(const T* pos, int64_t n, int stride,
                                         int64_t max_samples) {
    std::array<double, 3> y = {0.0, 0.0, 0.0};
    if (n <= 0) return y;
    const int64_t step = sample_step(n, max_samples);
    {
        std::vector<double> col;
        col.reserve((size_t)(n / step + 1));
        for (int d = 0; d < 3; d++) {
            col.clear();
            for (int64_t i = 0; i < n; i += step) col.push_back(pos[i*stride + d]);
            y[d] = median_of(col);
        }
    }
    // Weiszfeld with the zero-distance correction (Vardi & Zhang 2000), which
    // is what lets it start ON a sample. Eight passes converge to well under
    // 1e-6 of the spread on every capture tried; 20M points cost ~0.3 s.
    for (int it = 0; it < 8; it++) {
        double Tx = 0.0, Ty = 0.0, Tz = 0.0, Dinvs = 0.0;
        int64_t num_zeros = 0, cnt = 0;
#pragma omp parallel for reduction(+:Tx,Ty,Tz,Dinvs,num_zeros,cnt) num_threads(spirula::omp_threads())
        for (int64_t i = 0; i < n; i += step) {
            const T* p = pos + i*stride;
            double dx = p[0] - y[0], dy = p[1] - y[1], dz = p[2] - y[2];
            double D = std::sqrt(dx*dx + dy*dy + dz*dz);
            cnt++;
            if (D == 0.0) { num_zeros++; continue; }
            double w = 1.0 / D;
            Dinvs += w;
            Tx += w * p[0]; Ty += w * p[1]; Tz += w * p[2];
        }
        if (num_zeros == cnt) break;
        double W[3] = {Tx, Ty, Tz};
        if (Dinvs > 0) for (int d = 0; d < 3; d++) W[d] /= Dinvs;
        double y1[3];
        if (num_zeros == 0) {
            for (int d = 0; d < 3; d++) y1[d] = W[d];
        } else {
            double R[3], r = 0.0;
            for (int d = 0; d < 3; d++) { R[d] = (W[d] - y[d]) * Dinvs; r += R[d]*R[d]; }
            r = std::sqrt(r);
            double rinv = (r == 0.0) ? 0.0 : (double)num_zeros / r;
            double a = std::max(0.0, 1.0 - rinv), b = std::min(1.0, rinv);
            for (int d = 0; d < 3; d++) y1[d] = a * W[d] + b * y[d];
        }
        double diff = 0.0;
        for (int d = 0; d < 3; d++) {
            diff += (y[d] - y1[d]) * (y[d] - y1[d]);
            y[d] = y1[d];
        }
        if (diff == 0.0) break;
    }
    return y;
}
}  // namespace

std::array<double, 3> geometric_median(const double* pos, int64_t n, int stride,
                                       int64_t max_samples) {
    return geometric_median_t(pos, n, stride, max_samples);
}
std::array<double, 3> geometric_median(const float* pos, int64_t n, int stride,
                                       int64_t max_samples) {
    return geometric_median_t(pos, n, stride, max_samples);
}

std::array<double, 3> focus_of_attention(const double* c2w, int64_t n,
                                         const double init[3]) {
    std::array<double, 3> focus = {init[0], init[1], init[2]};
    if (n <= 0) return focus;
    // Optical axis is -Z of the OpenGL camera frame.
    std::vector<double> dir(n * 3), org = camera_positions(c2w, n);
    for (int64_t i = 0; i < n; i++)
        for (int r = 0; r < 3; r++) dir[i*3 + r] = -c2w[i*12 + r*4 + 2];
    std::vector<char> active(n);
    auto in_front = [&](int64_t i) {
        double s = 0.0;
        for (int r = 0; r < 3; r++) s += dir[i*3 + r] * (focus[r] - org[i*3 + r]);
        return s > 0.0;
    };
    int64_t num_active = 0;
    for (int64_t i = 0; i < n; i++) num_active += (active[i] = in_front(i));
    // Cameras only ever leave the active set, so this terminates.
    while (num_active > 1) {
        // Least squares over (I - d d^T) p = (I - d d^T) o for the active
        // rays; (I - d d^T) is symmetric idempotent, so M^T M = M.
        double A[3][3] = {}, b[3] = {};
        for (int64_t i = 0; i < n; i++) {
            if (!active[i]) continue;
            const double* d = &dir[i*3];
            const double* o = &org[i*3];
            for (int r = 0; r < 3; r++) {
                for (int c = 0; c < 3; c++) {
                    double m = (r == c ? 1.0 : 0.0) - d[r] * d[c];
                    A[r][c] += m;
                    b[r] += m * o[c];
                }
            }
        }
        double Ain[16] = {A[0][0], A[0][1], A[0][2], 0,
                          A[1][0], A[1][1], A[1][2], 0,
                          A[2][0], A[2][1], A[2][2], 0,
                          0, 0, 0, 1};
        double Ainv[16];
        try { invert_affine4x4(Ain, Ainv); } catch (const std::exception&) { break; }
        for (int r = 0; r < 3; r++)
            focus[r] = Ainv[r*4]*b[0] + Ainv[r*4+1]*b[1] + Ainv[r*4+2]*b[2];
        int64_t still = 0;
        for (int64_t i = 0; i < n; i++) {
            if (!active[i]) continue;
            active[i] = in_front(i);
            still += active[i];
        }
        if (still == num_active) break;
        num_active = still;
    }
    return focus;
}

CenterMode center_mode_from_name(const std::string& name) {
    if (name.empty()) return CenterMode::None;   // the CLI's spelling of `none`
    for (int i = 0; i < kNumCenterModes; i++)
        if (name == kCenterModeNames[i]) return (CenterMode)i;
    throw std::runtime_error("unknown scene center mode '" + name + "'");
}

namespace {
template <typename T>
std::array<double, 3> scene_center_t(CenterMode mode, const double* c2w, int64_t n,
                                     const T* points, int64_t m, int stride,
                                     int64_t max_samples) {
    if (m <= 0) {
        if (mode == CenterMode::PointMedian) mode = CenterMode::CameraMedian;
        if (mode == CenterMode::PointMean)   mode = CenterMode::CameraMean;
    }
    if (n <= 0) {
        if (mode == CenterMode::CameraMedian) mode = CenterMode::PointMedian;
        if (mode == CenterMode::CameraMean || mode == CenterMode::CameraFocus)
            mode = CenterMode::PointMean;
        if (m <= 0) mode = CenterMode::None;
    }
    switch (mode) {
    case CenterMode::None:         return {0.0, 0.0, 0.0};
    case CenterMode::PointMedian:  return geometric_median_t(points, m, stride, max_samples);
    case CenterMode::PointMean:    return mean_of(points, m, stride, sample_step(m, max_samples));
    case CenterMode::CameraMedian: {
        std::vector<double> pos = camera_positions(c2w, n);
        return geometric_median_t(pos.data(), n, 3, 0);
    }
    case CenterMode::CameraMean: {
        std::vector<double> pos = camera_positions(c2w, n);
        return mean_of(pos.data(), n, 3, 1);
    }
    case CenterMode::CameraFocus: {
        std::vector<double> pos = camera_positions(c2w, n);
        std::array<double, 3> mean = mean_of(pos.data(), n, 3, 1);
        return focus_of_attention(c2w, n, mean.data());
    }
    }
    return {0.0, 0.0, 0.0};
}
}  // namespace

std::array<double, 3> scene_center(CenterMode mode, const double* c2w, int64_t n,
                                   const double* points, int64_t m,
                                   int stride, int64_t max_samples) {
    return scene_center_t(mode, c2w, n, points, m, stride, max_samples);
}
std::array<double, 3> scene_center(CenterMode mode, const double* c2w, int64_t n,
                                   const float* points, int64_t m,
                                   int stride, int64_t max_samples) {
    return scene_center_t(mode, c2w, n, points, m, stride, max_samples);
}

namespace {
// Whether |c| exceeds `threshold` times the median distance of `pos` to c.
bool far_from_origin(const double* pos, int64_t n, const std::array<double, 3>& c,
                     float threshold, int64_t step) {
    std::vector<double> dist;
    dist.reserve((size_t)(n / step + 1));
    for (int64_t i = 0; i < n; i += step) {
        const double dx = pos[i*3] - c[0], dy = pos[i*3+1] - c[1], dz = pos[i*3+2] - c[2];
        dist.push_back(std::sqrt(dx*dx + dy*dy + dz*dz));
    }
    const double radius = median_of(dist);
    return std::sqrt(c[0]*c[0] + c[1]*c[1] + c[2]*c[2]) > (double)threshold * radius;
}
}  // namespace

ResolvedCenter resolve_scene_center(const std::string& name, float auto_threshold,
                                    const double* c2w, int64_t n,
                                    const double* points, int64_t m) {
    if (name != "auto") {
        const CenterMode mode = center_mode_from_name(name);
        return {mode, scene_center_t(mode, c2w, n, points, m, 3, 0)};
    }
    // Cameras first: there are few of them, and most datasets stop here.
    if (n > 0) {
        const std::vector<double> cams = camera_positions(c2w, n);
        const std::array<double, 3> c = geometric_median_t(cams.data(), n, 3, 0);
        if (!far_from_origin(cams.data(), n, c, auto_threshold, 1)) return {};
        if (m <= 0) return {CenterMode::CameraMedian, c};
    }
    if (m <= 0) return {};
    // A verdict needs a radius, not every point: sampled as a viewport centre is.
    constexpr int64_t kSamples = 1 << 18;
    const std::array<double, 3> c = geometric_median_t(points, m, 3, kSamples);
    if (!far_from_origin(points, m, c, auto_threshold, sample_step(m, kSamples))) return {};
    return {CenterMode::PointMedian, m <= kSamples ? c : geometric_median_t(points, m, 3, 0)};
}

namespace {
template <typename T>
CenterTable scene_centers_t(const double* c2w, int64_t n, const T* points,
                            int64_t m, int stride, const double* A) {
    CenterTable out{};
    const auto nav = navigation_hint(c2w, n);
    for (int i = 0; i < kNumCenterModes; i++) {
        const std::array<double, 3> c = i == (int)CenterMode::CameraFocus && nav.pivot_focus
            ? nav.focus : scene_center_t(
            (CenterMode)i, c2w, n, points, m, stride, 1 << 18);
        for (int r = 0; r < 3; r++)
            out[i][r] = A ? (float)(A[r*4]*c[0] + A[r*4+1]*c[1] + A[r*4+2]*c[2] + A[r*4+3])
                          : (float)c[r];
    }
    return out;
}
}  // namespace

CenterTable scene_centers(const double* c2w, int64_t n, const float* points,
                          int64_t m, int stride, const double* to_model) {
    return scene_centers_t(c2w, n, points, m, stride, to_model);
}
CenterTable scene_centers(const double* c2w, int64_t n, const double* points,
                          int64_t m, int stride, const double* to_model) {
    return scene_centers_t(c2w, n, points, m, stride, to_model);
}

CenterTable scene_centers(const ParsedDataset& ds) {
    const int64_t n = std::min<int64_t>(ds.num_cameras, (int64_t)ds.c2w.size() / 12);
    std::vector<double> c2w(ds.c2w.begin(), ds.c2w.begin() + n * 12);
    double A[16];
    train_to_normalized_inverse(ds, A);
    return scene_centers_t(c2w.data(), n, ds.points.xyz.data(), ds.points.num(), 3, A);
}

ResolvedCenter parse_center(const DatasetParserConfig& cfg, const double* c2w,
                            int64_t n, const ColmapPoints3D& points) {
    if (cfg.center) return {center_mode_from_name(cfg.center_mode), *cfg.center};
    return resolve_scene_center(cfg.center_mode, cfg.center_auto_threshold, c2w, n,
                                points.xyz.data(), points.num());
}

std::vector<char> outlier_keep_mask(const std::vector<double>& pos,
                                    int64_t n, float threshold) {
    std::vector<char> keep(n, 1);
    if (!(threshold < std::numeric_limits<float>::infinity()) || n == 0)
        return keep;
    std::array<double, 3> y = geometric_median(pos.data(), n, 3, 0);
    std::vector<double> dist(n);
    for (int64_t i = 0; i < n; i++) {
        double dx = pos[i*3] - y[0], dy = pos[i*3+1] - y[1], dz = pos[i*3+2] - y[2];
        dist[i] = std::sqrt(dx*dx + dy*dy + dz*dz);
    }
    std::vector<double> sorted = dist;   // median_of reorders its argument
    double mad = median_of(sorted);
    if (!(mad > 0.0)) return keep;   // most cameras at one spot: no spread to judge by
    for (int64_t i = 0; i < n; i++)
        keep[i] = dist[i] <= (double)threshold * mad;
    return keep;
}

// ---------------------------------------------------------------------------
// Fitting a camera to its image
// ---------------------------------------------------------------------------

namespace {

std::string size_str(double w, double h) {
    return std::to_string((long long)w) + "x" + std::to_string((long long)h);
}

// One line per distinct (kind, image, camera) size pair: a dataset is
// thousands of frames over a handful of cameras, and the pair is what the
// reader acts on.
bool first_time(int kind, int iw, int ih, double W, double H) {
    static std::set<std::array<int, 5>> seen;
    return seen.insert({kind, iw, ih, (int)W, (int)H}).second;
}

void warn(const spirula::i18n::Msg& m, std::initializer_list<spirula::i18n::Arg> args) {
    std::printf("%s %s\n", spirula::i18n::msg::data::word_warning.get(),
                spirula::i18n::format(m, args).c_str());
}

}  // namespace

std::vector<ImageSize> probe_image_sizes(const DatasetParserConfig& cfg,
                                         const std::vector<std::string>& paths) {
    std::vector<ImageSize> out(paths.size());
    if (!cfg.probe_image_size) return out;
    const int64_t n = (int64_t)paths.size();
#pragma omp parallel for schedule(dynamic, 16) num_threads(spirula::omp_threads())
    for (int64_t i = 0; i < n; i++) {
        int w = 0, h = 0;
        if (!paths[i].empty() && cfg.probe_image_size(paths[i].c_str(), &w, &h) && w > 0 &&
            h > 0)
            out[i] = {w, h};
    }
    return out;
}

void fit_camera_resolution(const DatasetParserConfig& cfg,
                           const std::string& image_path, ImageSize probed,
                           double& W, double& H,
                           double& fx, double& fy, double& cx, double& cy,
                           RedistortSource* src, int turns_cw)
{
    if (!(W > 0.0) || !(H > 0.0)) return;
    double tw = W, th = H;
    int iw = 0, ih = 0;
    if (probed.w > 0 && probed.h > 0) {
        iw = probed.w;
        ih = probed.h;
        // The camera describes the image as it will be LOADED, which a quarter
        // turn transposes.
        if (turns_cw & 1) std::swap(iw, ih);
        tw = std::min(tw, (double)iw);
        th = std::min(th, (double)ih);
        // The height the width ratio implies, against the height on disk: one
        // pixel of slack for the rounding an honest downscaler does.
        if (std::fabs(H * ((double)iw / W) - (double)ih) > 1.0 &&
            first_time(0, iw, ih, W, H))
            // A transposed pair is the EXIF-orientation mismatch, not a
            // stranger's images, and says so rather than sending the reader
            // looking for the wrong thing.
            warn(iw == (int)H && ih == (int)W
                     ? spirula::i18n::msg::data::camera_image_transposed
                     : spirula::i18n::msg::data::camera_image_aspect,
                 {image_path, size_str(iw, ih), size_str(W, H)});
    }

    const double s = (double)cfg.train_resolution_divisor;
    if (s > 1.0) {
        auto round_dim = [&](double v) {
            if (cfg.downscale_rounding_mode == "ceil")  return std::ceil(v / s);
            if (cfg.downscale_rounding_mode == "round") return std::round(v / s);
            return std::floor(v / s);
        };
        tw = std::max(1.0, round_dim(tw));
        th = std::max(1.0, round_dim(th));
    }
    if (cfg.max_resolution > 0 && std::max(tw, th) > cfg.max_resolution) {
        const double k = cfg.max_resolution / std::max(tw, th);
        auto capped_dim = [&](double v) {
            v *= k;
            if (cfg.downscale_rounding_mode == "ceil") return std::ceil(v);
            if (cfg.downscale_rounding_mode == "round") return std::round(v);
            return std::floor(v);
        };
        tw = std::clamp(capped_dim(tw), 1.0, (double)cfg.max_resolution);
        th = std::clamp(capped_dim(th), 1.0, (double)cfg.max_resolution);
    }
    if (tw == W && th == H) return;

    if (iw > 0 && (iw != (int)W || ih != (int)H) && first_time(1, iw, ih, W, H))
        warn(spirula::i18n::msg::data::camera_fit_to_image,
             {image_path, size_str(iw, ih), size_str(W, H), size_str(tw, th)});

    const double sx = tw / W, sy = th / H;
    fx *= sx; cx *= sx;
    fy *= sy; cy *= sy;
    if (src && src->source_model >= 0)
        srccam::rescale(src->source_model, src->params, sx, sy);
    W = tw; H = th;
}

void read_gauge(const std::string& dir, ParsedDataset& ds) {
    if (const auto* input = spirula::stream_input::active()) {
        if (input->type(fs::path(dir) / "gauge.txt") != fs::file_type::regular) return;
        input->reference(dir, "gauge.txt");
    }
    std::ifstream f(dir + "/gauge.txt");
    if (!f) return;
    auto number = [](const std::string& v, double& out) {
        char* end = nullptr;
        out = std::strtod(v.c_str(), &end);
        return end != v.c_str() && !*end;
    };
    spirula::GeoReference& geo = ds.gauge_geo;
    bool lat = false, lon = false, alt = false;
    // Line at a time, so a comment with an odd number of words cannot shift
    // every key onto the wrong value.
    std::string line;
    while (std::getline(f, line)) {
        std::istringstream in(line);
        std::string key, value;
        if (!(in >> key >> value) || key[0] == '#') continue;
        if (key == "oriented") ds.gauge_oriented = value == "1";
        else if (key == "metric") ds.gauge_metric = value == "1";
        else if (key == "point_gamut") {
            const auto& gamuts = colorspace::kGamuts;
            if (std::find(std::begin(gamuts), std::end(gamuts), value) != std::end(gamuts))
                ds.point_color_gamut = value;
        } else if (key == "point_linear" && (value == "0" || value == "1"))
            ds.point_color_is_linear = value == "1";
        else if (key == "origin_lat") lat = number(value, geo.lat_deg);
        else if (key == "origin_lon") lon = number(value, geo.lon_deg);
        else if (key == "origin_alt") alt = number(value, geo.alt_m);
        else if (key == "alt_source") geo.alt_source = value;
    }
    geo.ok = lat && lon;
    if (!alt) geo.alt_source.clear();
}

}  // namespace dsparse
