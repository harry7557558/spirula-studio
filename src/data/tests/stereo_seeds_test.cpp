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
#include <set>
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
                      bool add_occluder, bool flat_right = false, bool alpha_top = false) {
    const int ch = alpha_top ? 4 : 3;
    std::vector<uint8_t> px((size_t)w * (size_t)h * (size_t)ch);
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
            if (flat_right && wx > 0.25)
                col = {250, 250, 250};
            uint8_t* p = &px[((size_t)y * w + x) * (size_t)ch];
            p[0] = col[0];
            p[1] = col[1];
            p[2] = col[2];
            if (alpha_top) p[3] = wy > 0.15 ? 0 : 255;
        }
    }
    stbi_write_png(path.c_str(), w, h, ch, px.data(), w * ch);
}

void write_world_mask(const std::string& path, int w, int h, double fx,
                      double cx, double cam_x, double plane_z, bool flip_case) {
    std::vector<uint8_t> mask((size_t)w * (size_t)h, 255);
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            const double nx = ((double)x + 0.5 - cx) / fx;
            const double wx = cam_x + nx * plane_z;
            uint8_t v = 255;
            if (flip_case) {
                if (wx < -0.15) v = 0;         // kept when flip_mask = true
                else if (wx < 0.15) v = 180;   // segment band: always excluded
                else v = 255;                  // ignored when flip_mask = true
            } else {
                if (wx < -0.15) v = 0;         // ignore
                else if (wx < 0.15) v = 180;   // segment band
                else v = 255;                  // keep
            }
            mask[(size_t)y * w + x] = v;
        }
    }
    stbi_write_png(path.c_str(), w, h, 1, mask.data(), w);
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
    {
        // Four evenly spaced cameras yield at most 3 unique adjacent pairs (never 4).
        check(st_a.anchors_used <= 3,
              "anchor deduplication caps unique pairs (" + std::to_string(st_a.anchors_used) + ")");
        std::set<std::array<double, 3>> uniq;
        int64_t dups = 0;
        for (int64_t i = 0; i < pts_a.num(); i++)
            if (!uniq.insert({pts_a.xyz[i * 3 + 0], pts_a.xyz[i * 3 + 1], pts_a.xyz[i * 3 + 2]}).second)
                dups++;
        std::printf("     (unique_pairs=%d, exact_xyz_collisions_across_pairs=%lld)\n",
                    st_a.anchors_used, (long long)dups);
    }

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

    // Flat/textureless region produces no false seeds.
    {
        ParsedDataset flat = ds;
        for (size_t i = 0; i < 4; i++) {
            const std::string p = (tmp / ("flat_" + std::to_string(i) + ".png")).string();
            write_plane_view(p, w, h, fx, fy, cx, cy, xs[i], plane_z, false, true, false);
            flat.image_filenames[i] = p;
        }
        ColmapPoints3D flat_pts;
        append_stereo_seeds(flat, cfg, flat_pts);
        int64_t in_flat = 0, in_tex = 0;
        double max_flat_x = -1e9;
        for (int64_t i = 0; i < flat_pts.num(); i++) {
            const double px = flat_pts.xyz[i * 3];
            if (px > 0.25) max_flat_x = std::max(max_flat_x, px);
            if (px > 0.35) in_flat++;
            else if (px < 0.20) in_tex++;
        }
        check(in_tex > 200 && in_flat == 0,
              "flat textureless region rejected (" + std::to_string(in_flat) +
              " flat interior, max x=" + std::to_string(max_flat_x) + ", " +
              std::to_string(in_tex) + " textured)");
    }

    // External training masks (0-127 ignore, 128-250 segment, 251-255 keep) and flip_mask.
    {
        ParsedDataset masked = ds;
        masked.mask_filenames.assign(xs.size(), "");
        for (size_t i = 0; i < 4; i++) {
            const std::string mp = (tmp / ("mask_" + std::to_string(i) + ".png")).string();
            write_world_mask(mp, w, h, fx, cx, xs[i], plane_z, false);
            masked.mask_filenames[i] = mp;
        }
        ColmapPoints3D mpts;
        append_stereo_seeds(masked, cfg, mpts);
        int64_t bad = 0, kept = 0;
        for (int64_t i = 0; i < mpts.num(); i++) {
            if (mpts.xyz[i * 3] < 0.15) bad++;
            else kept++;
        }
        check(kept > 100 && bad == 0,
              "training mask excludes ignore and segment bands (" +
              std::to_string(bad) + " bad, " + std::to_string(kept) + " kept)");

        StereoSeedConfig flip_cfg = cfg;
        flip_cfg.flip_mask = true;
        ColmapPoints3D fpts;
        append_stereo_seeds(masked, flip_cfg, fpts);
        int64_t fbad = 0, fkept = 0;
        for (int64_t i = 0; i < fpts.num(); i++) {
            if (fpts.xyz[i * 3] > -0.15) fbad++;
            else fkept++;
        }
        check(fkept > 100 && fbad == 0,
              "flip_mask keeps 0-127 and still excludes segment band (" +
              std::to_string(fbad) + " bad, " + std::to_string(fkept) + " kept)");
    }

    // Image alpha masks exclude transparent pixels and are never inverted by flip_mask.
    {
        ParsedDataset alpha = ds;
        for (size_t i = 0; i < 4; i++) {
            const std::string ap = (tmp / ("alpha_" + std::to_string(i) + ".png")).string();
            write_plane_view(ap, w, h, fx, fy, cx, cy, xs[i], plane_z, false, false, true);
            alpha.image_filenames[i] = ap;
        }
        StereoSeedConfig acfg = cfg;
        acfg.flip_mask = true;
        ColmapPoints3D apts;
        append_stereo_seeds(alpha, acfg, apts);
        int64_t bad = 0, kept = 0;
        for (int64_t i = 0; i < apts.num(); i++) {
            if (apts.xyz[i * 3 + 1] > 0.15) bad++;
            else kept++;
        }
        check(kept > 100 && bad == 0,
              "image alpha mask excludes transparent pixels (" +
              std::to_string(bad) + " bad, " + std::to_string(kept) + " kept)");
    }

    // Reciprocal anchors choosing each other collapse to unique pairs.
    {
        ParsedDataset rec = ds;
        rec.num_cameras = 4;
        rec.camera_models.resize(4);
        rec.camera_distortions.resize(4);
        rec.widths.resize(4);
        rec.heights.resize(4);
        rec.c2w.resize(4 * 12);
        rec.intrins.resize(4 * 4);
        rec.dist_coeffs.resize(4 * kCameraDistortionParams);
        rec.image_filenames.resize(4);
        rec.train_indices = {0, 1, 2, 3};
        rec.val_indices.clear();
        const double rxs[4] = {-0.24, -0.10, 0.10, 0.24};
        for (size_t i = 0; i < 4; i++) {
            const std::string p = (tmp / ("rec_" + std::to_string(i) + ".png")).string();
            write_plane_view(p, w, h, fx, fy, cx, cy, rxs[i], plane_z, false);
            rec.image_filenames[i] = p;
            rec.c2w[i * 12 + 3] = (float)rxs[i];
        }
        StereoSeedConfig rcfg = cfg;
        rcfg.max_anchors = 4;
        ColmapPoints3D rpts;
        StereoSeedStats rst;
        append_stereo_seeds(rec, rcfg, rpts, &rst);
        check(rst.anchors_used == 2 && rpts.num() > 500,
              "reciprocal anchors collapse from 4 to 2 unique pairs (pairs=" +
              std::to_string(rst.anchors_used) + ", pts=" + std::to_string(rpts.num()) + ")");
    }

    fs::remove_all(tmp, ec);
    return g_failures ? 1 : 0;
}
