// stereo_seeds_test -- synthetic textured pinhole scene verifying classical
// stereo seed triangulation, 3rd-view occlusion rejection, val-split isolation,
// and non-pinhole skipping (zero external weights).

#include "core/CameraModel.h"
#include "data/StereoSeeds.h"
#include "external/stb_image_write.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

int g_failures = 0;

void check(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) g_failures++;
}

// Deterministic high-frequency RGB texture for unambiguous stereo matching.
std::array<uint8_t, 3> wall_color(double u, double v) {
    const double s1 = 0.5 + 0.5 * std::sin(u * 23.0 + std::cos(v * 17.0) * 1.7);
    const double s2 = 0.5 + 0.5 * std::cos(v * 29.0 - std::sin(u * 13.0) * 1.9);
    const double s3 = 0.5 + 0.5 * std::sin((u + v) * 37.0 + u * v * 5.0);
    const int ck = (((int)std::floor(u * 11.0) + (int)std::floor(v * 11.0)) & 1) ? 35 : -35;
    auto cl = [](double x) { return (uint8_t)std::clamp((int)std::lround(x), 15, 240); };
    return {cl(128 + 90 * (s1 - 0.5) + ck),
            cl(128 + 90 * (s2 - 0.5) - ck * 0.6),
            cl(128 + 90 * (s3 - 0.5) + ck * 0.4)};
}

void write_plane_view(const std::string& path, int w, int h, double fx, double fy,
                      double cx, double cy, double cam_x, double plane_z,
                      bool add_occluder) {
    std::vector<uint8_t> rgb((size_t)w * (size_t)h * 3);
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            const double nx = ((double)x + 0.5 - cx) / fx;
            const double ny = ((double)y + 0.5 - cy) / fy;
            const double wx = cam_x + nx * plane_z;
            const double wy = -ny * plane_z;
            auto col = wall_color(wx, wy);
            // Dark patch seen only by the 3rd camera rejects points behind it.
            if (add_occluder && wx > -0.45 && wx < 0.45 && wy > -0.45 && wy < 0.45)
                col = {10, 240, 10};
            uint8_t* p = &rgb[((size_t)y * w + x) * 3];
            p[0] = col[0];
            p[1] = col[1];
            p[2] = col[2];
        }
    }
    stbi_write_png(path.c_str(), w, h, 3, rgb.data(), w * 3);
}

double median(std::vector<double>& v) {
    if (v.empty()) return 0.0;
    const size_t mid = v.size() / 2;
    std::nth_element(v.begin(), v.begin() + (ptrdiff_t)mid, v.end());
    return v[mid];
}

}  // namespace

int main() {
    const fs::path tmp = fs::temp_directory_path() / "spirula_stereo_seeds_test";
    std::error_code ec;
    fs::remove_all(tmp, ec);
    fs::create_directories(tmp, ec);

    const int w = 320, h = 240;
    const double fx = 280.0, fy = 280.0, cx = 160.0, cy = 120.0;
    const double plane_z = 3.0;
    const std::vector<double> xs = {-0.24, -0.08, 0.08, 0.24, 0.12};

    ParsedDataset ds;
    ds.num_cameras = (int64_t)xs.size();
    ds.camera_models.assign(xs.size(), (int32_t)CameraModelType::PINHOLE);
    ds.camera_distortions.assign(xs.size(), (int32_t)CameraDistortionType::None);
    ds.widths.assign(xs.size(), w);
    ds.heights.assign(xs.size(), h);
    ds.c2w.assign(xs.size() * 12, 0.0f);
    ds.intrins.assign(xs.size() * 4, 0.0f);
    ds.dist_coeffs.assign(xs.size() * kCameraDistortionParams, 0.0f);
    for (size_t i = 0; i < xs.size(); i++) {
        const std::string p = (tmp / ("view_" + std::to_string(i) + ".png")).string();
        if (i < 4) write_plane_view(p, w, h, fx, fy, cx, cy, xs[i], plane_z, false);
        ds.image_filenames.push_back(i < 4 ? p : (tmp / "missing_val.png").string());
        float* m = &ds.c2w[i * 12];
        m[0] = m[5] = m[10] = 1.0f;  // OpenGL identity: +Z points away from plane at z = -plane_z
        m[3] = (float)xs[i];
        ds.intrins[i * 4 + 0] = (float)fx;
        ds.intrins[i * 4 + 1] = (float)fy;
        ds.intrins[i * 4 + 2] = (float)cx;
        ds.intrins[i * 4 + 3] = (float)cy;
    }
    // View 4 is held out and intentionally missing on disk.
    ds.train_indices = {0, 1, 2, 3};
    ds.val_indices = {4};

    StereoSeedConfig cfg;
    cfg.max_points = 50000;
    cfg.max_anchors = 4;
    cfg.max_width = 320;
    cfg.max_disparity = 64;
    cfg.sample_stride = 2;

    ColmapPoints3D pts_a, pts_b;
    StereoSeedStats st_a, st_b;
    append_stereo_seeds(ds, cfg, pts_a, &st_a);
    append_stereo_seeds(ds, cfg, pts_b, &st_b);
    check(st_a.added > 500, "stereo seeds triangulated on textured plane (" + std::to_string(st_a.added) + ")");
    check(pts_a.xyz == pts_b.xyz && pts_a.rgb == pts_b.rgb, "deterministic output across runs");

    std::vector<double> z_err;
    double mean_rgb_err = 0.0;
    for (int64_t i = 0; i < pts_a.num(); i++) {
        const double px = pts_a.xyz[i * 3 + 0];
        const double py = pts_a.xyz[i * 3 + 1];
        const double pz = pts_a.xyz[i * 3 + 2];
        // OpenGL camera looks down -Z, so the plane sits at z = -plane_z.
        z_err.push_back(std::abs(pz + plane_z));
        const auto gt = wall_color(px, py);
        mean_rgb_err += (std::abs((int)pts_a.rgb[i * 3 + 0] - (int)gt[0]) +
                         std::abs((int)pts_a.rgb[i * 3 + 1] - (int)gt[1]) +
                         std::abs((int)pts_a.rgb[i * 3 + 2] - (int)gt[2])) / 3.0;
    }
    mean_rgb_err /= std::max<int64_t>(1, pts_a.num());
    const double med_z = median(z_err);
    check(med_z < 0.08, "median depth error < 0.08 (" + std::to_string(med_z) + ")");
    check(mean_rgb_err < 16.0, "mean RGB error < 16 (" + std::to_string(mean_rgb_err) + ")");

    // max_points cap.
    StereoSeedConfig cap_cfg = cfg;
    cap_cfg.max_points = 123;
    ColmapPoints3D capped;
    check(append_stereo_seeds(ds, cap_cfg, capped) == 123 && capped.num() == 123,
          "respects max_points cap");

    // Non-pinhole cameras are skipped cleanly.
    ParsedDataset wide = ds;
    wide.camera_models.assign(xs.size(), (int32_t)CameraModelType::FISHEYE);
    ColmapPoints3D wide_pts;
    check(append_stereo_seeds(wide, cfg, wide_pts) == 0 && wide_pts.num() == 0,
          "skips non-pinhole cameras");

    // 3rd-view color inconsistency rejects occluded center patch.
    ParsedDataset occ = ds;
    const std::string occ_path = (tmp / "view_occ.png").string();
    write_plane_view(occ_path, w, h, fx, fy, cx, cy, xs[1], plane_z, true);
    occ.image_filenames[1] = occ_path;
    ColmapPoints3D occ_pts;
    append_stereo_seeds(occ, cfg, occ_pts);
    int64_t center_clean = 0, center_occ = 0;
    for (int64_t i = 0; i < pts_a.num(); i++)
        if (std::abs(pts_a.xyz[i * 3]) < 0.3 && std::abs(pts_a.xyz[i * 3 + 1]) < 0.3) center_clean++;
    for (int64_t i = 0; i < occ_pts.num(); i++)
        if (std::abs(occ_pts.xyz[i * 3]) < 0.3 && std::abs(occ_pts.xyz[i * 3 + 1]) < 0.3) center_occ++;
    check(center_clean > 20 && center_occ * 3 < center_clean,
          "3rd-view color verification rejects occluded patch (" +
          std::to_string(center_occ) + " vs " + std::to_string(center_clean) + ")");

    fs::remove_all(tmp, ec);
    return g_failures ? 1 : 0;
}
