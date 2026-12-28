// lidar_align_test -- app/LidarAlign.h and data/PointCloudFile.h against a
// synthetic room whose similarity to the "reconstruction" is known: the anchor
// fit recovers it exactly (also from anchors on one line, where centres alone
// cannot), scans in frames of their own are told apart and placed through
// their images, ICP recovers it from a few degrees and percent off, the steps
// it took read back as they were recorded, and LAS / PLY files written here
// read back with their colours and scanner stations.

#include "app/AlignRecorder.h"
#include "app/LidarAlign.h"
#include "app/ScanDepth.h"
#include "data/PointCloudFile.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <optional>
#include <random>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using sfm::Mat3;
using sfm::Vec3;

namespace {

int g_failures = 0;

void check(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) g_failures++;
}

Mat3 axis_angle(Vec3 a, double deg) {
    a = a.normalized();
    const double t = deg * 3.14159265358979323846 / 180.0;
    const Mat3 K = sfm::crossMatrix(a), K2 = sfm::mul(K, K);
    Mat3 R = sfm::mat3Identity();
    for (int i = 0; i < 9; i++) R[i] += std::sin(t) * K[i] + (1 - std::cos(t)) * K2[i];
    return R;
}

double rot_deg(const Mat3& A, const Mat3& B) {
    const Mat3 D = sfm::mul(sfm::transpose(A), B);
    return std::acos(std::fmax(-1.0, std::fmin(1.0, (D[0] + D[4] + D[8] - 1) / 2))) * 180.0 /
           3.14159265358979323846;
}

// A 10 x 8 x 3 m room with two boxes on the floor, 4 cm between points.
std::vector<Vec3> room() {
    std::vector<Vec3> p;
    const double s = 0.04;
    for (double x = 0; x <= 10; x += s)
        for (double y = 0; y <= 8; y += s) { p.push_back({x, y, 0}); p.push_back({x, y, 3}); }
    for (double z = 0; z <= 3; z += s) {
        for (double x = 0; x <= 10; x += s) { p.push_back({x, 0, z}); p.push_back({x, 8, z}); }
        for (double y = 0; y <= 8; y += s) { p.push_back({0, y, z}); p.push_back({10, y, z}); }
    }
    for (double u = 0; u <= 1; u += s)
        for (double v = 0; v <= 1; v += s) {
            p.push_back({2 + u, 2 + v, 1}); p.push_back({2 + u, 2, v}); p.push_back({2, 2 + u, v});
            p.push_back({7 + u * 0.5, 5 + v, 1.5}); p.push_back({7 + u * 0.5, 5, v * 1.5});
        }
    return p;
}

template <class T> void put(std::ofstream& f, T v) { f.write((const char*)&v, sizeof v); }

}  // namespace

int main() {
    const std::vector<Vec3> scan = room();
    // model -> scan: x_s = s R x_m + t
    sfm::Sim3 T;
    T.scale = 3.7;
    T.R = axis_angle({0.3, -0.5, 0.8}, 40);
    T.t = {5, -2, 1};
    const sfm::Sim3 inv = sfm::invertSim3(T);

    // ---- the anchor fit ----
    auto views_on = [&](const std::vector<Vec3>& where, app::lidar::ModelGeometry& g,
                        std::vector<app::lidar::Anchor>& anchors) {
        for (size_t i = 0; i < where.size(); i++) {
            app::lidar::Anchor a;
            a.name = "scan/" + std::to_string(i) + ".jpg";
            a.R = axis_angle({0.1 * i, 1, 0.2}, 25.0 * i);
            a.centre = where[i];
            anchors.push_back(a);
            app::lidar::ModelGeometry::View v;
            v.name = "scan/" + std::to_string(i) + ".png";   // the extension may differ
            v.R = sfm::mul(inv.R, a.R);
            v.centre = sfm::transformPoint(inv, a.centre);
            g.views.push_back(v);
        }
    };
    {
        app::lidar::ModelGeometry g;
        std::vector<app::lidar::Anchor> anchors;
        views_on({{2, 3, 1.5}, {5, 6, 1.4}, {8, 2, 1.6}, {4, 1, 1.5}, {6, 4, 1.5}}, g, anchors);
        // One anchor whose recorded pose is wrong by 20 degrees.
        anchors[3].R = sfm::mul(axis_angle({0, 0, 1}, 20), anchors[3].R);
        const app::lidar::AnchorFit f = app::lidar::fit_anchors(g, anchors);
        check(f.ok && f.registered == 5 && f.inliers == 4, "anchor fit: the wrong anchor is left out");
        check(std::fabs(f.T.scale / T.scale - 1) < 1e-9 && rot_deg(f.T.R, T.R) < 1e-6 &&
                  (f.T.t - T.t).norm() < 1e-6,
              "anchor fit: the similarity recovered exactly");
    }
    {
        app::lidar::ModelGeometry g;
        std::vector<app::lidar::Anchor> anchors;
        views_on({{1, 4, 1.5}, {3, 4, 1.5}, {5, 4, 1.5}, {7, 4, 1.5}}, g, anchors);
        const app::lidar::AnchorFit f = app::lidar::fit_anchors(g, anchors);
        check(f.scale_known && rot_deg(f.T.R, T.R) < 1e-6 && (f.T.t - T.t).norm() < 1e-6,
              "anchor fit: anchors on one line still fix the rotation about it");
    }
    {
        app::lidar::ModelGeometry g;
        std::vector<app::lidar::Anchor> anchors;
        views_on({{4, 4, 1.5}, {4, 4, 1.5}}, g, anchors);
        const app::lidar::AnchorFit f = app::lidar::fit_anchors(g, anchors);
        check(f.ok && !f.scale_known && rot_deg(f.T.R, T.R) < 1e-6,
              "anchor fit: one station gives the turn, not the scale");
    }
    // One station's views, which the reconstruction placed a little apart:
    // pairs of them must not make a scale of their 0 m over a few mm.
    {
        app::lidar::ModelGeometry g;
        std::vector<app::lidar::Anchor> anchors;
        views_on({{4, 4, 1.5}, {4, 4, 1.5}, {4, 4, 1.5}, {4, 4, 1.5}}, g, anchors);
        for (size_t i = 0; i < g.views.size(); i++)
            g.views[i].centre = g.views[i].centre + Vec3{0.001 * (double)i, -0.002 * (double)i, 0};
        const app::lidar::AnchorFit f = app::lidar::fit_anchors(g, anchors);
        check(f.ok && !f.scale_known && f.T.scale == 1.0,
              "anchor fit: one station with jitter leaves the scale open, not 0");

        // The scan's depth then gives it: the room seen from the station.
        std::vector<double> xyz;
        std::vector<uint8_t> rgb;
        for (const Vec3& p : scan) {
            xyz.insert(xyz.end(), {p.x, p.y, p.z});
            rgb.insert(rgb.end(), {128, 128, 128});
        }
        const app::ScanCloud sc = app::build_scan_cloud(xyz, rgb, 2.0);
        for (size_t i = 0; i < scan.size(); i += 5) {
            if (scan[i].z > 0.01 && scan[i].z < 2.99 && scan[i].x > 0.01 && scan[i].x < 9.99 &&
                scan[i].y > 0.01 && scan[i].y < 7.99)
                continue;   // the boxes: some of them are hidden from the station
            g.views[0].seen.push_back((int)g.points.size());
            g.points.push_back(sfm::transformPoint(inv, scan[i]));
            g.track.push_back(3);
        }
        int64_t n = 0;
        const double s = app::lidar::scale_from_depth(g, anchors, f, sc, &n);
        std::printf("     depth scale %.5f (true %.5f) from %lld points\n", s, T.scale, (long long)n);
        check(std::fabs(s / T.scale - 1) < 0.01, "depth scale: the size the station alone cannot give");
    }

    {
        app::lidar::ModelGeometry g;
        std::vector<app::lidar::Anchor> anchors;
        views_on({{2, 3, 1.5}, {5, 6, 1.4}, {8, 2, 1.6}}, g, anchors);
        const app::lidar::AnchorFit f = app::lidar::fit_anchors(g, anchors, T.scale);
        check(f.ok && f.scale_known && f.T.scale == T.scale && rot_deg(f.T.R, T.R) < 1e-6 &&
                  (f.T.t - T.t).norm() < 1e-6 && f.used.size() == 3,
              "anchor fit: the scale held, rotation and translation recovered");
    }

    // ---- scans in frames of their own ----
    // Scans 0 and 1 in the frame the model is fitted to; scan 2 in its own,
    // which G2 takes there; scan 3 has no image in the model.
    sfm::Sim3 G2;
    G2.R = axis_angle({0, 0, 1}, 30);
    G2.t = {12, -5, 0.3};
    auto scans_model = [&](bool own, app::lidar::ModelGeometry& g,
                           std::vector<app::lidar::Anchor>& anchors, std::vector<int>& scan_of) {
        const sfm::Sim3 G2inv = sfm::invertSim3(G2);
        const std::vector<std::pair<Vec3, int>> where = {
            {{1, 1, 1.5}, 0}, {{3, 2, 1.5}, 0}, {{5, 1, 1.6}, 1}, {{6, 3, 1.5}, 1},
            {{8, 6, 1.5}, 2}, {{9, 7, 1.4}, 2}, {{7, 7, 1.5}, 2}};
        for (const auto& [c, scan] : where) {
            app::lidar::Anchor a;
            a.name = "s" + std::to_string(anchors.size()) + ".jpg";
            a.R = axis_angle({0.2, 1, 0.1}, 17.0 * (double)anchors.size());
            a.centre = c;
            app::lidar::ModelGeometry::View v;
            v.name = a.name;
            v.R = sfm::mul(inv.R, a.R);
            v.centre = sfm::transformPoint(inv, a.centre);
            g.views.push_back(v);
            if (own && scan == 2) {
                a.R = sfm::mul(G2inv.R, a.R);
                a.centre = sfm::transformPoint(G2inv, a.centre);
            }
            anchors.push_back(a);
            scan_of.push_back(scan);
        }
    };
    {
        app::lidar::ModelGeometry g;
        std::vector<app::lidar::Anchor> anchors;
        std::vector<int> scan_of;
        scans_model(true, g, anchors, scan_of);
        const app::lidar::ScanFrames fr = app::lidar::group_scan_frames({g}, anchors, scan_of, 4);
        check(fr.count == 2 && fr.frame == std::vector<int>({0, 0, 1, -1}),
              "frames: the scan of its own told apart; the unseen one in neither");
        const std::vector<std::optional<sfm::Sim3>> fits = {T};
        const std::vector<app::lidar::FramePlacement> placed =
            app::lidar::place_frames({g}, fits, anchors, scan_of, fr);
        check(placed.size() == 2 && placed[0].placed && placed[1].placed &&
                  placed[1].anchors == 3 && placed[1].T.scale == 1.0 &&
                  rot_deg(placed[1].T.R, G2.R) < 1e-6 && (placed[1].T.t - G2.t).norm() < 1e-6,
              "frames: placed rigidly through its images, at the model's scale");
        const std::vector<std::optional<sfm::Sim3>> none = {std::nullopt};
        check(!app::lidar::place_frames({g}, none, anchors, scan_of, fr)[1].placed,
              "frames: not placed without a model fitted to the first");
    }
    {
        app::lidar::ModelGeometry g;
        std::vector<app::lidar::Anchor> anchors;
        std::vector<int> scan_of;
        scans_model(false, g, anchors, scan_of);
        const app::lidar::ScanFrames fr = app::lidar::group_scan_frames({g}, anchors, scan_of, 4);
        check(fr.count == 1 && fr.frame == std::vector<int>({0, 0, 0, 0}),
              "frames: scans whose images agree share one, and the unseen one joins it");
    }
    {
        auto at = [](double x, double y, double z) {
            spirula::cloud::Station s;
            s.origin[0] = x; s.origin[1] = y; s.origin[2] = z;
            return std::vector<spirula::cloud::Station>{s};
        };
        const std::vector<spirula::cloud::Station> bare;
        check(app::lidar::scans_share_frame({bare}) &&
                  app::lidar::scans_share_frame({at(1, 2, 0), at(10, 2, 0), bare}) &&
                  !app::lidar::scans_share_frame({bare, bare}) &&
                  !app::lidar::scans_share_frame({at(4, 4, 0), at(4, 4, 0.005)}) &&
                  !app::lidar::scans_share_frame({bare, at(0, 0, 0)}),
              "frames: files share one when their stations stand apart, and one at most "
              "has none");
    }

    // ---- ICP ----
    {
        std::vector<double> xyz;
        std::vector<uint8_t> rgb;
        for (const Vec3& p : scan) {
            xyz.insert(xyz.end(), {p.x + 1000.0, p.y + 2000.0, p.z});
            rgb.insert(rgb.end(), {128, 128, 128});
        }
        app::lidar::AlignCloud cloud = app::lidar::make_align_cloud(xyz, rgb, 100000);
        sfm::Sim3 Tw = T;
        Tw.t = Tw.t + Vec3{1000, 2000, 0};
        const sfm::Sim3 invw = sfm::invertSim3(Tw);
        // Model points: a sample of the room, 5 mm of noise in metres.
        app::lidar::ModelGeometry g;
        std::mt19937 rng(7);
        std::normal_distribution<double> noise(0, 0.005);
        for (size_t i = 0; i < scan.size(); i += 7) {
            const Vec3 p = scan[i] + Vec3{1000 + noise(rng), 2000 + noise(rng), noise(rng)};
            g.points.push_back(sfm::transformPoint(invw, p));
            g.track.push_back(5);
        }
        sfm::Sim3 start = Tw;
        start.scale *= 1.03;
        start.R = sfm::mul(axis_angle({1, 1, 0}, 3), start.R);
        start.t = start.t + Vec3{0.1, -0.08, 0.05};
        app::lidar::IcpStats st;
        app::AlignLive live;
        app::lidar::AlignRecorder rec(live, 1, 1);
        rec.add_scan("room.las", xyz, rgb);
        const int model = rec.add_model(0, g);
        const auto told = [&](app::AlignStage stage, int iteration, const sfm::Sim3& at) {
            app::lidar::AlignMove m;
            m.stage = stage;
            m.T = at;
            m.iteration = iteration;
            rec.step(model, m, cloud);
        };
        told(app::AlignStage::Anchors, 0, start);
        int steps = 0;
        const sfm::Sim3 got = app::lidar::refine_icp(g, cloud, start, &st, [&](int i, const sfm::Sim3& at) {
            steps++;
            told(app::AlignStage::Surface, i, at);
        });
        live.finish();
        check(steps == st.iterations, "ICP: every iteration is told");
        // Where a model point at the room's far corner lands, against the truth.
        const Vec3 corner = sfm::transformPoint(invw, {1010, 2008, 3});
        const double err = (sfm::transformPoint(got, corner) - sfm::transformPoint(Tw, corner)).norm();
        std::printf("     icp: %d iterations, scale %.5f (true %.5f), %.4f deg, corner %.4f m\n",
                    st.iterations, got.scale, Tw.scale, rot_deg(got.R, Tw.R), err);
        check(err < 0.01 && rot_deg(got.R, Tw.R) < 0.05, "ICP: recovered from 3 deg, 3%, 13 cm off");
        const sfm::Sim3 alone = app::lidar::refine_icp(g, cloud, start);
        check(alone.R == got.R && alone.scale == got.scale && (alone.t - got.t).norm() == 0,
              "ICP: the same whether it is watched or not");

        app::AlignLive::View v;
        check(live.read(v) && !live.read(v), "steps: read once, then nothing new");
        check(v.done && v.bodies.size() == 2 && v.bodies[0]->scan && !v.bodies[1]->scan &&
                  (int)v.steps.size() == steps + 1,
              "steps: the scan, the model, the anchors' placement and each iteration");
        const app::AlignStep &first = *v.steps.front(), &last = *v.steps.back();
        std::printf("     steps: median %.4f m at the start, %.4f m at the end\n", first.median, last.median);
        check(first.median > 0.02 && last.median < 0.01 && last.gap.size() == v.bodies[1]->xyz.size() / 3,
              "steps: the distances to the scan close");
        check(last.pose.R == got.R && last.pose.scale == got.scale && (last.pose.t - got.t).norm() == 0,
              "steps: the last placement is the result");

        const std::string file = (fs::temp_directory_path() / "lidar_align_test" / "a.steps").string();
        app::AlignLive back;
        check(app::write_align_steps(file, "this one", live) && !app::read_align_steps(file, "another", back),
              "steps: another alignment's are refused");
        app::AlignLive::View r;
        bool same = app::read_align_steps(file, "this one", back) && back.read(r) && r.done &&
                    r.bodies.size() == v.bodies.size() && r.steps.size() == v.steps.size();
        for (size_t i = 0; same && i < r.bodies.size(); i++)
            same = r.bodies[i]->xyz == v.bodies[i]->xyz && r.bodies[i]->rgb == v.bodies[i]->rgb &&
                   r.bodies[i]->name == v.bodies[i]->name && r.bodies[i]->origin[1] == v.bodies[i]->origin[1];
        for (size_t i = 0; same && i < r.steps.size(); i++)
            same = r.steps[i]->gap == v.steps[i]->gap && r.steps[i]->stage == v.steps[i]->stage &&
                   r.steps[i]->iteration == v.steps[i]->iteration && r.steps[i]->pose.R == v.steps[i]->pose.R;
        check(same, "steps: written and read back the same");
        fs::resize_file(file, fs::file_size(file) - 5);
        check(!app::read_align_steps(file, "this one", back), "steps: a file cut short is refused");
    }
    {
        const app::lidar::AlignCloud cloud = [&] {
            std::vector<double> xyz;
            for (const Vec3& p : scan) xyz.insert(xyz.end(), {p.x, p.y, p.z});
            std::vector<uint8_t> rgb(xyz.size(), 128);
            return app::lidar::make_align_cloud(xyz, rgb, 100000);
        }();
        // Over the open floor: on it, 1 cm and 20 cm above it.
        const double origin[3] = {5, 1, 0};
        const std::vector<double> gaps =
            app::lidar::surface_gaps({0, 0, 0, 0, 0, 0.01f, 0, 0, 0.2f}, origin, cloud, sfm::Sim3{});
        check(gaps.size() == 3 && gaps[0] < 1e-3 && std::fabs(gaps[1] - 0.01) < 1e-3 && std::fabs(gaps[2] - 0.2) < 0.01,
              "gaps: the height over a floor");
        bool even = app::align_gap_code(0) == 0 && app::align_gap_code(1e9) == 255 && app::align_gap_code(INFINITY) == 255;
        for (double m = 0.002; m < 9; m *= 1.3)
            even = even && std::fabs(app::align_gap_metres(app::align_gap_code(m)) / m - 1) < 0.03;
        check(even, "gaps: a byte holds a distance to 3%");
    }

    // ---- LAS and PLY ----
    const fs::path dir = fs::temp_directory_path() / "lidar_align_test";
    fs::create_directories(dir);
    {
        // Format 2 (RGB), colours written as 8-bit values in 16-bit fields.
        const fs::path p = dir / "a.las";
        std::ofstream f(p, std::ios::binary);
        char h[227] = {};
        std::memcpy(h, "LASF", 4);
        h[24] = 1; h[25] = 2;
        const uint16_t hs = 227; std::memcpy(h + 94, &hs, 2);
        const uint32_t off = 227; std::memcpy(h + 96, &off, 4);
        h[104] = 2;
        const uint16_t rl = 26; std::memcpy(h + 105, &rl, 2);
        const uint32_t n = 3; std::memcpy(h + 107, &n, 4);
        const double sc[3] = {0.001, 0.001, 0.001}, of[3] = {500000, 4000000, 0};
        std::memcpy(h + 131, sc, 24);
        std::memcpy(h + 155, of, 24);
        f.write(h, sizeof h);
        for (int i = 0; i < 3; i++) {
            put<int32_t>(f, 1000 * i); put<int32_t>(f, -2000 * i); put<int32_t>(f, 500);
            put<uint16_t>(f, 7);
            for (int k = 0; k < 6; k++) put<uint8_t>(f, 0);
            put<uint16_t>(f, (uint16_t)(10 * i)); put<uint16_t>(f, 200); put<uint16_t>(f, 255);
        }
        f.close();
        spirula::cloud::Reader r(p.string());
        std::vector<spirula::e57::Point> pts;
        r.read([&](const spirula::e57::Point* q, size_t k) { pts.insert(pts.end(), q, q + k); });
        check(r.info().has_color && pts.size() == 3 &&
                  std::fabs(pts[2].xyz[0] - 500002.0) < 1e-9 &&
                  std::fabs(pts[2].xyz[1] - 3999996.0) < 1e-9 && pts[2].rgb[0] == 20 &&
                  pts[2].rgb[2] == 255,
              "LAS: offsets, scales and 8-bit colours in 16-bit fields");
    }
    {
        const fs::path p = dir / "b.ply";
        std::ofstream f(p, std::ios::binary);
        f << "ply\nformat binary_little_endian 1.0\nelement vertex 2\nproperty double x\n"
             "property double y\nproperty double z\nproperty uchar red\nproperty uchar green\n"
             "property uchar blue\nelement camera 2\n";
        const char* names[12] = {"view_px", "view_py", "view_pz", "x_axisx", "x_axisy", "x_axisz",
                                 "y_axisx", "y_axisy", "y_axisz", "z_axisx", "z_axisy", "z_axisz"};
        for (const char* nm : names) f << "property float " << nm << "\n";
        f << "end_header\n";
        for (int i = 0; i < 2; i++) {
            put<double>(f, 1.5 + i); put<double>(f, 2.5); put<double>(f, 3.5);
            put<uint8_t>(f, 1); put<uint8_t>(f, 2); put<uint8_t>(f, 3);
        }
        for (int c = 0; c < 2; c++) {
            const float v[12] = {(float)(4 + c), 5, 6, 1, 0, 0, 0, 1, 0, 0, 0, 1};
            f.write((const char*)v, sizeof v);
        }
        f.close();
        spirula::cloud::Reader r(p.string());
        std::vector<spirula::e57::Point> pts;
        r.read([&](const spirula::e57::Point* q, size_t k) { pts.insert(pts.end(), q, q + k); });
        check(pts.size() == 2 && pts[1].xyz[0] == 2.5 && pts[1].rgb[2] == 3 &&
                  r.info().stations.size() == 2 && r.info().stations[1].origin[0] == 5,
              "PLY: points, colours and both scanner stations");
    }
    fs::remove_all(dir);
    std::printf("%s\n", g_failures ? "FAILED" : "all passed");
    return g_failures ? 1 : 0;
}
