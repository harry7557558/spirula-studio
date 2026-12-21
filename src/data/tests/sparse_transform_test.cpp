// sparse_transform_test -- moving a reconstruction (data/SparseEdit.h) and
// reading it back. For each format the re-parsed cameras and points must be
// the originals under the same similarity, in the frame the PARSER hands
// out -- which for a transforms.json is not the frame the file is written in
// (applied_transform) -- and every point must still project to the pixel it
// did before, which is the one thing a placement may never change.

#include "data/DatasetParser.h"
#include "data/Json.h"
#include "data/SparseEdit.h"
#include "data/SeedPointCount.h"
#include "core/FileLock.h"
#include "core/LongPath.h"
#include "dense/Clouds.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using spirula::Sim3;

namespace {

int g_failures = 0;

void check(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) g_failures++;
}

std::string bytes_of(const fs::path& path) {
    std::ifstream f(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(f), {});
}

template <typename T>
void put(std::string& o, T v) {
    o.append(reinterpret_cast<const char*>(&v), sizeof v);
}

constexpr int64_t kFirstPointId = 10'000'000'001;

struct Cam { double q[4], t[3]; std::string name; };

void quat_to_R(const double q[4], double R[9]) {
    const double w = q[0], x = q[1], y = q[2], z = q[3];
    const double M[9] = {1-2*(y*y+z*z), 2*(x*y-z*w), 2*(x*z+y*w),
                         2*(x*y+z*w), 1-2*(x*x+z*z), 2*(y*z-x*w),
                         2*(x*z-y*w), 2*(y*z+x*w), 1-2*(x*x+y*y)};
    for (int i = 0; i < 9; i++) R[i] = M[i];
}

void write_colmap(const fs::path& model, const std::vector<Cam>& cams,
                  const std::vector<double>& pts, bool text) {
    fs::create_directories(model);
    const size_t n = pts.size() / 3;
    if (text) {
        std::ofstream c(model / "cameras.txt");
        c << "# cameras\n1 PINHOLE 640 480 500 500 320 240\n";
        std::ofstream im(model / "images.txt");
        im << "# images\n";
        for (size_t i = 0; i < cams.size(); i++) {
            char buf[512];
            std::snprintf(buf, sizeof buf, "%zu %.17g %.17g %.17g %.17g %.17g %.17g %.17g 1 %s\n",
                          i + 1, cams[i].q[0], cams[i].q[1], cams[i].q[2],
                          cams[i].q[3], cams[i].t[0], cams[i].t[1], cams[i].t[2],
                          cams[i].name.c_str());
            im << buf;
            if (i < 2) {
                for (size_t j = 0; j < n; j++)
                    im << 10.5 + j << ' ' << 20.5 - j << ' ' << kFirstPointId + (int64_t)j << ' ';
                im << "1.25 2.5 -1";
            }
            im << '\n';
        }
        std::ofstream p(model / "points3D.txt");
        p << "# points\n";
        for (size_t i = 0; i < n; i++) {
            char buf[256];
            std::snprintf(buf, sizeof buf, "%lld %.17g %.17g %.17g 10 20 30 0.5 1 %zu 2 %zu\n",
                          (long long)(kFirstPointId + (int64_t)i), pts[i*3], pts[i*3+1],
                          pts[i*3+2], i, i);
            p << buf;
        }
        return;
    }
    std::string c;
    put<uint64_t>(c, 1);
    put<int32_t>(c, 1); put<int32_t>(c, 1);          // id, PINHOLE
    put<uint64_t>(c, 640); put<uint64_t>(c, 480);
    for (double v : {500.0, 500.0, 320.0, 240.0}) put<double>(c, v);
    std::ofstream(model / "cameras.bin", std::ios::binary) << c;

    std::string im;
    put<uint64_t>(im, cams.size());
    for (size_t i = 0; i < cams.size(); i++) {
        put<int32_t>(im, (int32_t)i + 1);
        for (double v : cams[i].q) put<double>(im, v);
        for (double v : cams[i].t) put<double>(im, v);
        put<int32_t>(im, 1);
        im += cams[i].name;
        im.push_back('\0');
        put<uint64_t>(im, i < 2 ? n + 1 : 0);
        if (i < 2) {
            for (size_t j = 0; j < n; j++) {
                put<double>(im, 10.5 + j); put<double>(im, 20.5 - j);
                put<int64_t>(im, kFirstPointId + (int64_t)j);
            }
            put<double>(im, 1.25); put<double>(im, 2.5); put<int64_t>(im, -1);
        }
    }
    std::ofstream(model / "images.bin", std::ios::binary) << im;

    std::string p;
    put<uint64_t>(p, n);
    for (size_t i = 0; i < n; i++) {
        put<int64_t>(p, kFirstPointId + (int64_t)i);
        for (int k = 0; k < 3; k++) put<double>(p, pts[i*3+k]);
        p.push_back(10); p.push_back(20); p.push_back(30);
        put<double>(p, 0.5);
        put<uint64_t>(p, 2);
        put<int32_t>(p, 1); put<int32_t>(p, (int32_t)i);
        put<int32_t>(p, 2); put<int32_t>(p, (int32_t)i);
    }
    std::ofstream(model / "points3D.bin", std::ios::binary) << p;
}

void write_nerfstudio(const fs::path& dir, const std::vector<Cam>& cams,
                      const std::vector<double>& pts, const double A[12],
                      const std::string& cloud = "cloud.ply", bool explicit_cloud = true,
                      const uint8_t* rgb = nullptr) {
    fs::create_directories(dir);
    // json = A * raw, for the poses and for the cloud.
    std::ofstream j(dir / "transforms.json");
    j.precision(17);
    j << "{\n \"camera_model\": \"PINHOLE\", \"w\": 640, \"h\": 480,\n"
         " \"fl_x\": 500, \"fl_y\": 500, \"cx\": 320, \"cy\": 240,\n"
         " \"applied_transform\": [";
    for (int r = 0; r < 3; r++) {
        j << (r ? ", [" : "[");
        for (int c = 0; c < 4; c++) j << (c ? ", " : "") << A[r*4+c];
        j << "]";
    }
    j << "],\n";
    if (explicit_cloud && !cloud.empty()) j << " \"ply_file_path\": \"" << cloud << "\",\n";
    j << " \"frames\": [\n";
    for (size_t i = 0; i < cams.size(); i++) {
        // COLMAP w2c -> OpenGL c2w in the raw frame, then into the json one.
        double R[9];
        quat_to_R(cams[i].q, R);
        double c2w[12];
        for (int r = 0; r < 3; r++) {
            c2w[r*4+0] = R[0*3+r];
            c2w[r*4+1] = -R[1*3+r];
            c2w[r*4+2] = -R[2*3+r];
            c2w[r*4+3] = -(R[0*3+r]*cams[i].t[0] + R[1*3+r]*cams[i].t[1] +
                           R[2*3+r]*cams[i].t[2]);
        }
        double m[12];
        for (int r = 0; r < 3; r++)
            for (int c = 0; c < 4; c++)
                m[r*4+c] = A[r*4+0]*c2w[0*4+c] + A[r*4+1]*c2w[1*4+c] +
                           A[r*4+2]*c2w[2*4+c] + (c == 3 ? A[r*4+3] : 0.0);
        j << "  {\"file_path\": \"images/" << cams[i].name
          << "\", \"transform_matrix\": [";
        for (int r = 0; r < 3; r++) {
            j << "[" << m[r*4] << ", " << m[r*4+1] << ", " << m[r*4+2] << ", "
              << m[r*4+3] << "], ";
        }
        j << "[0, 0, 0, 1]]}" << (i + 1 < cams.size() ? ",\n" : "\n");
    }
    j << " ]\n}\n";
    if (cloud.empty()) return;
    std::vector<double> q(pts.size());
    for (size_t i = 0; i < pts.size() / 3; i++)
        for (int r = 0; r < 3; r++)
            q[i*3+r] = A[r*4+0]*pts[i*3] + A[r*4+1]*pts[i*3+1] +
                       A[r*4+2]*pts[i*3+2] + A[r*4+3];
    const auto coordinates = explicit_cloud ? spirula::PlyCoordinates::Float32
                                            : spirula::PlyCoordinates::Float64;
    spirula::write_ply_points((dir / cloud).string(), q.data(), rgb,
                              (int64_t)q.size() / 3, nullptr, nullptr, coordinates);
}

ParsedDataset parse(const fs::path& dir) {
    DatasetParserConfig cfg;
    cfg.require_image_files = false;
    return parse_dataset(dir.string(), cfg, "");
}

// Pixel of point `p` in camera `i` (OpenGL c2w: the camera looks down -z).
bool pixel(const ParsedDataset& ds, int64_t i, const double p[3], double uv[2]) {
    const float* m = &ds.c2w[(size_t)i * 12];
    double d[3], c[3];
    for (int r = 0; r < 3; r++) d[r] = p[r] - m[r*4+3];
    for (int k = 0; k < 3; k++)
        c[k] = m[0*4+k]*d[0] + m[1*4+k]*d[1] + m[2*4+k]*d[2];
    if (c[2] > -1e-9) return false;
    uv[0] = 500.0 * c[0] / -c[2];
    uv[1] = 500.0 * -c[1] / -c[2];
    return true;
}

// Compare `after` with `before` moved by T. Returns the worst errors.
void compare(const ParsedDataset& before, const ParsedDataset& after,
             const Sim3& T, const std::vector<int64_t>& cam_of,
             const std::vector<int64_t>& pt_of, const std::string& tag) {
    double worst_p = 0, worst_c = 0, worst_r = 0, worst_uv = 0;
    bool counts = after.num_cameras == (int64_t)cam_of.size() &&
                  after.points.num() == (int64_t)pt_of.size();
    check(counts, tag + ": the right cameras and points came back");
    if (!counts) return;
    for (size_t k = 0; k < pt_of.size(); k++) {
        double want[3];
        T.apply(&before.points.xyz[(size_t)pt_of[k] * 3], want);
        for (int r = 0; r < 3; r++)
            worst_p = std::max(worst_p,
                               std::fabs(after.points.xyz[k*3+r] - want[r]));
    }
    for (size_t k = 0; k < cam_of.size(); k++) {
        const float* a = &before.c2w[(size_t)cam_of[k] * 12];
        const float* b = &after.c2w[k * 12];
        const double pos[3] = {a[3], a[7], a[11]};
        double want[3];
        T.apply(pos, want);
        for (int r = 0; r < 3; r++)
            worst_c = std::max(worst_c, std::fabs(b[r*4+3] - want[r]));
        for (int c = 0; c < 3; c++) {
            const double v[3] = {a[0*4+c], a[1*4+c], a[2*4+c]};
            double w[3];
            T.rotate(v, w);
            for (int r = 0; r < 3; r++)
                worst_r = std::max(worst_r, std::fabs(b[r*4+c] - w[r]));
        }
        for (size_t j = 0; j < pt_of.size(); j++) {
            double u0[2], u1[2];
            const bool v0 = pixel(before, cam_of[k],
                                  &before.points.xyz[(size_t)pt_of[j] * 3], u0);
            const bool v1 = pixel(after, (int64_t)k, &after.points.xyz[j * 3], u1);
            if (v0 != v1) { worst_uv = 1e9; continue; }
            if (!v0) continue;
            worst_uv = std::max({worst_uv, std::fabs(u0[0] - u1[0]),
                                 std::fabs(u0[1] - u1[1])});
        }
    }
    std::printf("     %s: point %.2e  camera %.2e  axes %.2e  pixel %.2e\n",
                tag.c_str(), worst_p, worst_c, worst_r, worst_uv);
    check(worst_p < 2e-5, tag + ": points moved by T");
    check(worst_c < 2e-5, tag + ": camera centres moved by T");
    check(worst_r < 2e-6, tag + ": camera axes turned, not scaled");
    check(worst_uv < 5e-3, tag + ": every point still lands on its pixel");
}

bool observations_match(const fs::path& model, bool text,
                        size_t image_count, int64_t first_id) {
    const double xs[] = {10.5, 11.5, 1.25}, ys[] = {20.5, 19.5, 2.5};
    const int64_t ids[] = {first_id, kFirstPointId + 1, -1};
    if (text) {
        std::ifstream f(model / "images.txt");
        std::string line;
        size_t images = 0;
        while (std::getline(f, line)) {
            if (line.empty() || line[0] == '#') continue;
            if (!std::getline(f, line)) return false;
            std::istringstream obs(line);
            for (size_t i = 0; i < 3; i++) {
                double x, y;
                int64_t id;
                if (!(obs >> x >> y >> id) || x != xs[i] || y != ys[i] || id != ids[i])
                    return false;
            }
            if (!(obs >> std::ws).eof()) return false;
            images++;
        }
        return images == image_count;
    }

    const std::string bytes = bytes_of(model / "images.bin");
    std::string count, obs;
    put<uint64_t>(count, image_count);
    put<uint64_t>(obs, 3);
    for (size_t i = 0; i < 3; i++) {
        put<double>(obs, xs[i]); put<double>(obs, ys[i]); put<int64_t>(obs, ids[i]);
    }
    if (bytes.compare(0, count.size(), count) != 0) return false;
    size_t at = count.size();
    for (size_t i = 0; i < image_count; i++) {
        at = bytes.find('\0', at + 4 + 7 * 8 + 4);
        if (at == std::string::npos || bytes.compare(++at, obs.size(), obs) != 0)
            return false;
        at += obs.size();
    }
    return at == bytes.size();
}

bool surviving_track_matches(const fs::path& model, bool text, size_t image_count) {
    if (text) {
        std::ifstream f(model / "points3D.txt");
        std::string line;
        while (std::getline(f, line)) {
            if (line.empty() || line[0] == '#') continue;
            std::istringstream row(line);
            int64_t id;
            if (!(row >> id) || id != kFirstPointId + 1) return false;
            for (int field = 0; field < 7; field++) {
                double ignored;
                row >> ignored;
            }
            for (size_t i = 1; i <= image_count; i++) {
                size_t image, index;
                if (!(row >> image >> index) || image != i || index != 1) return false;
            }
            return (row >> std::ws).eof();
        }
        return false;
    }

    const std::string bytes = bytes_of(model / "points3D.bin");
    std::string head, track;
    put<uint64_t>(head, 1);
    put<int64_t>(head, kFirstPointId + 1);
    put<uint64_t>(track, image_count);
    for (size_t i = 1; i <= image_count; i++) {
        put<int32_t>(track, (int32_t)i); put<int32_t>(track, 1);
    }
    const size_t at = head.size() + 3 * 8 + 3 + 8;
    return bytes.size() == at + track.size() &&
           bytes.compare(0, head.size(), head) == 0 && bytes.compare(at, track.size(), track) == 0;
}

void check_mixed_colmap_rig_move(const fs::path& dir, const ParsedDataset& before) {
    const fs::path model = dir / "sparse" / "0";
    const auto frames_at = [](double first_x, const std::vector<uint32_t>& ids = {1, 2}) {
        std::string frames;
        put<uint64_t>(frames, ids.size());
        for (uint32_t id : ids) {
            put<uint32_t>(frames, id);
            put<uint32_t>(frames, 1);  // rig ID
            for (double v : {1.0, 0.0, 0.0, 0.0, first_x + (id - 1), 0.0, 5.0})
                put<double>(frames, v);
            put<uint32_t>(frames, 1);
            put<int32_t>(frames, 0);  // CAMERA sensor
            put<uint32_t>(frames, 1);
            put<uint64_t>(frames, id);
        }
        return frames;
    };
    std::string rigs;
    put<uint64_t>(rigs, 1);
    put<uint32_t>(rigs, 1);
    put<uint32_t>(rigs, 1);
    put<int32_t>(rigs, 0);
    put<uint32_t>(rigs, 1);
    const auto original = frames_at(1);
    const auto moved = frames_at(-9);
    std::ofstream(model / "rigs.bin", std::ios::binary) << rigs;
    std::ofstream(model / "frames.bin", std::ios::binary) << original;

    Sim3 shift;
    shift.t[0] = 10;
    spirula::SparseBaseline base;
    spirula::sparse_write_filtered(dir.string(), {}, &shift, &base);
    check(bytes_of(model / "frames.bin") == moved,
          "mixed rig: in-place save moved both rig poses");
    check(bytes_of(model / "frames.bin.orig") == original && bytes_of(model / "rigs.bin") == rigs,
          "mixed rig: frame backup and untouched rig have their original bytes");

    const fs::path copy = dir / "rig_copy";
    const fs::path copied_model = copy / "sparse" / "0";
    spirula::sparse_write_copy(dir.string(), copy.string(), {}, &shift, &base);
    compare(before, parse(copy), shift, {0, 1}, {0, 1}, "mixed rig, copy");
    check(bytes_of(copied_model / "frames.bin") == moved,
          "mixed rig: reopened copy contains both moved rig poses");
    check(bytes_of(copied_model / "rigs.bin") == rigs && !fs::exists(copied_model / "frames.bin.orig") &&
              bytes_of(model / "frames.bin") == moved && bytes_of(model / "frames.bin.orig") == original,
          "mixed rig: copy preserves rig metadata and leaves source frames and backup unchanged");

    spirula::sparse_write_filtered(dir.string(), {}, nullptr, &base);
    compare(before, parse(dir), Sim3(), {0, 1}, {0, 1}, "mixed rig, undo");
    check(bytes_of(model / "frames.bin") == original && bytes_of(model / "frames.bin.orig") == original &&
              bytes_of(model / "rigs.bin") == rigs,
          "mixed rig: same-baseline undo restores exact frame bytes and retains the backup");

    spirula::SparseKeep drop_b;
    drop_b.drop_images.push_back("b.jpg");
    spirula::sparse_write_filtered(dir.string(), drop_b, nullptr, &base);
    check(parse(dir).num_cameras == 1 && bytes_of(model / "frames.bin") == frames_at(1, {1}),
          "mixed rig: a deleted image leaves the frame table with its frame");
    spirula::sparse_write_filtered(dir.string(), {}, nullptr, &base);
    check(bytes_of(model / "frames.bin") == original && parse(dir).num_cameras == 2,
          "mixed rig: undoing the deletion restores the frame table");
}

void check_colmap_table_encodings(const fs::path& root, bool images_text, bool points_text,
                                  const Sim3& move) {
    const std::string image_encoding = images_text ? "text" : "binary";
    const std::string point_encoding = points_text ? "text" : "binary";
    const std::string tag = "COLMAP tables: " + image_encoding + " images / " + point_encoding + " points";
    const fs::path dir = root / (image_encoding + "_images_" + point_encoding + "_points");
    const fs::path model = dir / "sparse" / "0", tables = dir / "tables";
    const std::vector<Cam> cams = {
        {{1, 0, 0, 0}, {1, 0, 5}, "a.jpg"},
        {{1, 0, 0, 0}, {2, 0, 5}, "b.jpg"},
    };
    const std::vector<double> pts = {0, 0, 0, 1, 2, 3};
    write_colmap(tables, cams, pts, images_text);
    if (points_text != images_text) write_colmap(tables, cams, pts, points_text);
    const fs::path cameras = points_text ? "cameras.txt" : "cameras.bin";
    const fs::path images = images_text ? "images.txt" : "images.bin";
    const fs::path points = points_text ? "points3D.txt" : "points3D.bin";
    const auto backup = [](const fs::path& path) { return path.string() + ".orig"; };
    fs::create_directories(model);
    for (const auto& file : {cameras, images, points}) fs::copy_file(tables / file, model / file);
    const std::string original_cameras = bytes_of(model / cameras);
    const std::string original_images = bytes_of(model / images);
    const std::string original_points = bytes_of(model / points);

    fs::path duplicate;
    std::string duplicate_bytes;
    if (images_text != points_text) {
        auto stale_cams = cams;
        stale_cams[0].name = "stale.jpg";
        stale_cams[0].t[0] = 30;
        write_colmap(tables, stale_cams, {7, 0, 0, 8, 2, 3}, true);
        duplicate = images_text ? "points3D.txt" : "images.txt";
        fs::copy_file(tables / duplicate, model / duplicate);
        duplicate_bytes = bytes_of(model / duplicate);
    }
    const auto duplicate_unchanged = [&](const fs::path& m) {
        return duplicate.empty() || (bytes_of(m / duplicate) == duplicate_bytes &&
                                     !fs::exists(m / backup(duplicate)));
    };
    const auto check_stats = [&](const fs::path& d, bool edited, const std::string& stage) {
        try {
            const auto stats = spirula::read_sparse_stats(d.string());
            check(stats.image_names == (edited ? std::vector<std::string>{"a.jpg"} :
                                                 std::vector<std::string>{"a.jpg", "b.jpg"}) &&
                      stats.image_points == (edited ? std::vector<int32_t>{1} : std::vector<int32_t>{2, 2}) &&
                      stats.error == std::vector<float>(edited ? 1 : 2, 0.5f) &&
                      stats.track_beg == (edited ? std::vector<int64_t>{0, 1} : std::vector<int64_t>{0, 2, 4}) &&
                      stats.track_image == (edited ? std::vector<int32_t>{0} : std::vector<int32_t>{0, 1, 0, 1}),
                  stage + ": stats use authoritative names, observations and tracks");
        } catch (const std::exception& e) {
            check(false, stage + ": stats: " + e.what());
        }
    };
    const auto before = parse(dir);
    check(before.num_cameras == 2 && fs::path(before.image_filenames.front()).filename() == "a.jpg" &&
              before.c2w[3] == -1 && before.points.xyz == pts,
          tag + ": original parse uses authoritative tables");
    check_stats(dir, false, tag + ", original");

    const auto check_edit = [&](const fs::path& d, const std::string& stage) {
        const auto after = parse(d);
        compare(before, after, move, {0}, {1}, stage);
        check(after.image_filenames.size() == 1 &&
                  fs::path(after.image_filenames.front()).filename() == "a.jpg" &&
                  after.points.rgb == std::vector<uint8_t>{10, 20, 30},
              stage + ": only the selected image and point reopen");
        const fs::path m = d / "sparse" / "0";
        check(observations_match(m, images_text, 1, -1) && surviving_track_matches(m, points_text, 1),
              stage + ": the surviving track still references its original observation slot");
        check(bytes_of(m / cameras) == original_cameras && duplicate_unchanged(m),
              stage + ": the camera table and lower-priority tables stay byte-identical");
        check_stats(d, true, stage);
    };
    const spirula::SparseKeep keep{{0, 1}, {"b.jpg"}};
    spirula::SparseBaseline base;
    bool saved = false;
    try {
        const auto written = spirula::sparse_write_filtered(dir.string(), keep, &move, &base);
        saved = true;
        check(written.size() == 2 && fs::path(written[0]) == model / images &&
                  fs::path(written[1]) == model / points &&
                  bytes_of(model / backup(images)) == original_images &&
                  bytes_of(model / backup(points)) == original_points,
              tag + ": in-place save backs up and replaces only the authoritative files");
        check_edit(dir, tag + ", in-place");
    } catch (const std::exception& e) {
        check(false, tag + ", in-place: " + e.what());
    }

    const fs::path copy = dir / "copy";
    const auto saved_images = bytes_of(model / images), saved_points = bytes_of(model / points);
    try {
        spirula::sparse_write_copy(dir.string(), copy.string(), keep, &move, &base);
        check_edit(copy, tag + ", copy");
        const fs::path copied_model = copy / "sparse" / "0";
        check(!fs::exists(model / "frames.bin") && !fs::exists(copied_model / "frames.bin"),
              tag + ": saves do not invent a frame table");
        check(!fs::exists(copied_model / backup(images)) && !fs::exists(copied_model / backup(points)) &&
                  bytes_of(model / images) == saved_images && bytes_of(model / points) == saved_points &&
                  duplicate_unchanged(model),
              tag + ": copy leaves source tables unchanged and does not copy backups");
    } catch (const std::exception& e) {
        check(false, tag + ", copy: " + e.what());
    }
    if (!saved) return;
    spirula::sparse_write_filtered(dir.string(), {}, nullptr, &base);
    check(bytes_of(model / images) == original_images && bytes_of(model / points) == original_points &&
              bytes_of(model / backup(images)) == original_images &&
              bytes_of(model / backup(points)) == original_points && duplicate_unchanged(model),
          tag + ": same-baseline undo restores the authoritative bytes and keeps the first backups");
    compare(before, parse(dir), Sim3(), {0, 1}, {0, 1}, tag + ", undo");
    check_stats(dir, false, tag + ", undo");
    if (!images_text && points_text) check_mixed_colmap_rig_move(dir, before);
}

}  // namespace

int main() {
    std::mt19937 rng(5);
    std::normal_distribution<double> g(0.0, 1.0);
    std::vector<Cam> cams(6);
    for (size_t i = 0; i < cams.size(); i++) {
        double n = 0;
        // Near the identity, so the scene below stays in front of them.
        cams[i].q[0] = 1.0;
        for (int k = 1; k < 4; k++) cams[i].q[k] = 0.15 * g(rng);
        for (double v : cams[i].q) n += v * v;
        for (double& v : cams[i].q) v /= std::sqrt(n);
        for (int k = 0; k < 3; k++) cams[i].t[k] = 0.5 * g(rng);
        cams[i].t[2] += 6.0;
        cams[i].name = "img_" + std::to_string(i) + ".jpg";
    }
    std::vector<double> pts(40 * 3);
    for (double& v : pts) v = g(rng);

    const double axis[3] = {0.6, 0.48, -0.64}, pivot[3] = {0.5, -1.0, 2.0};
    Sim3 T = Sim3::rotation_about(axis, 0.9, pivot);
    T.s = 2.5;
    T.t[0] += 3.0; T.t[1] -= 1.5; T.t[2] += 0.75;
    const double axis2[3] = {0, 0, 1}, origin[3] = {0, 0, 0};
    Sim3 T2 = Sim3::rotation_about(axis2, -0.4, origin);
    T2.s = 0.5;

    const fs::path root = fs::temp_directory_path() / "ss_sparse_transform_test";
    std::error_code ec;
    fs::remove_all(root, ec);

    std::vector<int64_t> all_cams, all_pts;
    for (int64_t i = 0; i < (int64_t)cams.size(); i++) all_cams.push_back(i);
    for (int64_t i = 0; i < (int64_t)pts.size() / 3; i++) all_pts.push_back(i);
    spirula::SparseKeep keep_all;
    keep_all.points.assign(pts.size() / 3, 1);

    for (bool images_text : {false, true})
        for (bool points_text : {false, true})
            check_colmap_table_encodings(root, images_text, points_text, T);

    const fs::path cwd = fs::current_path();
    fs::create_directories(root / "cwd");
    for (const std::string format : {"colmap", "nerfstudio"})
        for (bool relative : {false, true}) {
            const std::string name = "duplicate_image_names_" + format + (relative ? "_relative" : "");
            const std::string tag = format + (relative ? ", opened through .." : "");
            // A relative command-line path reaches the parser as given.
            fs::current_path(relative ? root / "cwd" : cwd);
            const fs::path dir = relative ? fs::path("..") / name : root / name;
            std::vector<Cam> cameras{cams[0], cams[1]};
            cameras[0].name = "left/shared.jpg";
            cameras[1].name = "right/shared.jpg";
            const auto model = dir / "sparse" / "0";
            if (format == "colmap") write_colmap(model, cameras, pts, true);
            else {
                const double identity[12] = {1,0,0,0, 0,1,0,0, 0,0,1,0};
                write_nerfstudio(dir, cameras, pts, identity);
            }
            const auto original = parse(dir);
            check(original.image_filenames.size() == 2, tag + ": both nested paths parsed");
            if (original.image_filenames.size() != 2) continue;

            spirula::SparseKeep keep;
            keep.drop_images.push_back(original.image_filenames.front());
            spirula::sparse_write_filtered(dir.string(), keep);
            const auto edited = parse(dir);
            check(edited.image_filenames == std::vector<std::string>{original.image_filenames.back()},
                  tag + ": deleting one resolved path keeps the other camera with the same basename");
        }
    fs::current_path(cwd);

    for (bool text : {false, true}) {
        const std::string tag = text ? "COLMAP text" : "COLMAP binary";
        const fs::path dir = root / (text ? "colmap_txt" : "colmap_bin");
        write_colmap(dir / "sparse" / "0", cams, pts, text);
        const ParsedDataset before = parse(dir);
        spirula::SparseBaseline base;
        spirula::sparse_write_filtered(dir.string(), keep_all, &T, &base);
        const ParsedDataset after = parse(dir);
        compare(before, after, T, all_cams, all_pts, tag);
        check(!before.edited_in_place && after.edited_in_place,
              tag + ": a saved edit is known for one when it is next opened");

        // A second save of the same session starts from the same baseline:
        // T2 of the original, not T2 of what the first save wrote -- and the
        // keep flags still index the original rows.
        spirula::SparseKeep some = keep_all;
        some.points[3] = some.points[17] = 0;
        some.drop_images.push_back("img_2.jpg");
        spirula::sparse_write_filtered(dir.string(), some, &T2, &base);
        std::vector<int64_t> c2, p2;
        for (int64_t i : all_cams) if (i != 2) c2.push_back(i);
        for (int64_t i : all_pts) if (i != 3 && i != 17) p2.push_back(i);
        compare(before, parse(dir), T2, c2, p2, tag + ", second save");
        const auto copy = dir / "sparse/edit";
        spirula::sparse_write_model(dir.string(), copy.string(), some, &T2, &base);
        DatasetParserConfig seed_cfg;
        seed_cfg.require_image_files = false;
        seed_cfg.seed_pointcloud = "sparse/edit";
        compare(before, parse_colmap_dataset(dir.string(), seed_cfg), T2, c2, p2,
                tag + ", selected copy");
        check(spirula::seed_point_count(copy) == (int64_t)p2.size(),
              tag + ": selected copy reports its filtered point count");
    }

    for (bool text : {false, true}) {
        const std::string tag = text ? "text names" : "binary names";
        const fs::path dir = root / tag;
        const std::vector<Cam> named = {
            {{1, 0, 0, 0}, {1, 0, 5}, "room one.jpg"},
            {{1, 0, 0, 0}, {2, 0, 5}, "room_two.jpg"},
            {{1, 0, 0, 0}, {3, 0, 5}, "room view.jpg"},
        };
        const std::vector<std::string> names = {"room one.jpg", "room_two.jpg", "room view.jpg"};
        fs::create_directories(dir / "images");
        for (const auto& name : names)
            std::ofstream(dir / "images" / name) << 'x';
        write_colmap(dir / "sparse/0", named, {0, 0, 0, 1, 2, 3}, text);
        const auto stats = spirula::read_sparse_stats(dir.string());
        check(stats.image_names == names, tag + ": stats retain the full image names");
        check(stats.image_points == std::vector<int32_t>{2, 2, 0} &&
                  stats.track_image == std::vector<int32_t>{0, 1, 0, 1},
              tag + ": stats pair each image with its observations");

        DatasetParserConfig cfg;
        cfg.recon_dir = "sparse/0";
        Sim3 move;
        move.t[0] = 10;
        spirula::SparseBaseline base;
        spirula::sparse_write_filtered(dir.string(), {}, &move, &base);
        const auto reopened = parse_colmap_dataset(dir.string(), cfg);
        check(reopened.image_filenames == std::vector<std::string>{
                  (dir / "images" / names[0]).string(), (dir / "images" / names[2]).string(),
                  (dir / "images" / names[1]).string()},
              tag + ": pose-only save keeps every image path");
        check(reopened.c2w.size() == 36 &&
                  reopened.c2w[3] == 9 && reopened.c2w[15] == 7 && reopened.c2w[27] == 8,
              tag + ": reopened poses moved with their original names");
        const auto saved = spirula::read_sparse_stats(dir.string());
        check(saved.image_names == names && saved.image_points == std::vector<int32_t>{2, 2, 0} &&
                  saved.track_image == std::vector<int32_t>{0, 1, 0, 1},
              tag + ": saved names and observations retain record order");

        spirula::SparseKeep keep;
        keep.drop_images = {names[0], names[1]};
        spirula::sparse_write_filtered(dir.string(), keep, &move, &base);
        cfg.require_image_files = false;
        const auto selected = parse_colmap_dataset(dir.string(), cfg);
        check(selected.image_filenames == std::vector<std::string>{(dir / "images" / names[2]).string()} &&
                  selected.c2w.size() == 12 && selected.c2w[3] == 7,
              tag + ": retaining one image removes both spaced and conventional names");
    }

    {
        const fs::path dir = root / "mixed_ids";
        const fs::path model = dir / "sparse/0";
        const uint32_t camera_id = 3'000'000'007, first_image_id = 4'000'000'011;
        std::string nested;
        for (char c : {'u', 'v', 'w', 'x', 'y', 'z'})
            nested += std::string(90, c) + '/';
        const std::vector<std::string> names = {"room one.jpg", nested + "room view.jpg"};
        const auto image_dir = spirula::long_path(dir / "images");
        const std::vector<std::string> paths = {
            spirula::long_path(image_dir / names[0]).string(),
            spirula::long_path(image_dir / names[1]).string(),
        };
        fs::create_directories(model);
        for (const std::string& path : paths) {
            fs::create_directories(fs::path(path).parent_path());
            std::ofstream(path) << 'x';
        }
        std::string camera;
        put<uint64_t>(camera, 1);
        put<uint32_t>(camera, camera_id);
        put<int32_t>(camera, 1);
        put<uint64_t>(camera, 640); put<uint64_t>(camera, 480);
        for (double v : {500.0, 500.0, 320.0, 240.0}) put<double>(camera, v);
        std::ofstream(model / "cameras.bin", std::ios::binary) << camera;
        std::ofstream(model / "images.txt", std::ios::binary)
            << first_image_id << " 1 0 0 0 1 0 5 " << camera_id << " \t  " << names[0] << " \t\r\n420 240 -1\r\n"
            << first_image_id + 1 << " 1 0 0 0 2 0 5 " << camera_id << ' ' << names[1] << "\r\n520 240 -1\r\n";
        std::ofstream(model / "points3D.txt") << "# Number of points: 0\n";

        DatasetParserConfig cfg;
        cfg.image_dir = image_dir.string();
        const auto expect_poses = [&](float first_x, const std::string& label) {
            try {
                const auto loaded = parse_colmap_dataset(dir.string(), cfg);
                check(loaded.image_filenames == paths && loaded.c2w.size() == 24 &&
                          loaded.c2w[3] == first_x && loaded.c2w[15] == first_x - 1, label);
            } catch (const std::exception& e) {
                check(false, label + ": " + e.what());
            }
        };
        expect_poses(-1, "mixed COLMAP: high IDs, alignment whitespace and long paths import");

        Sim3 move;
        move.t[0] = 10;
        spirula::SparseBaseline base;
        spirula::sparse_write_filtered(dir.string(), {}, &move, &base);
        expect_poses(9, "mixed COLMAP: high IDs and long spaced paths survive pose-only save");
        {
            std::istringstream edited(bytes_of(model / "images.txt"));
            bool ids_match = true;
            std::string line;
            for (uint32_t expected : {first_image_id, first_image_id + 1}) {
                std::getline(edited, line);
                std::istringstream row(line);
                uint64_t image_id = 0, camera_ref = 0;
                row >> image_id;
                for (int i = 0; i < 7; i++) {
                    double field;
                    row >> field;
                }
                row >> camera_ref;
                ids_match &= image_id == expected && camera_ref == camera_id;
                std::getline(edited, line);
            }
            check(ids_match, "mixed COLMAP: saved IDs are the original unsigned numbers");
        }
        fs::remove_all(image_dir);
    }

    for (bool text : {false, true}) {
        const std::string tag = text ? "COLMAP text" : "COLMAP binary";
        const fs::path dir = root / (text ? "tracks_txt" : "tracks_bin");
        write_colmap(dir / "sparse" / "0", {cams[0], cams[1]},
                     std::vector<double>(pts.begin(), pts.begin() + 6), text);
        const auto verify = [&](const fs::path& dataset, const char* edit,
                                size_t images, bool removed) {
            const std::string label = tag + ", " + edit;
            const fs::path model = dataset / "sparse" / "0";
            const auto stats = spirula::read_sparse_stats(dataset.string());
            check(stats.image_points == std::vector<int32_t>(images, removed ? 1 : 2),
                  label + ": per-image associated point count");
            check(stats.error.size() == (removed ? 1 : 2), label + ": point row count");
            check(observations_match(model, text, images, removed ? -1 : kFirstPointId),
                  label + ": observation IDs, positions and slots");
            if (removed)
                check(surviving_track_matches(model, text, images),
                      label + ": surviving track still names observation index 1");
        };

        spirula::SparseBaseline base;
        spirula::SparseKeep keep;
        keep.points = {0, 1};
        spirula::sparse_write_filtered(dir.string(), keep, nullptr, &base);
        verify(dir, "point-only deletion", 2, true);

        const fs::path images = dir / "sparse" / "0" / (text ? "images.txt" : "images.bin");
        const fs::path saved = images.string() + ".saved";
        fs::rename(images, saved);
        fs::create_directory(images);
        bool blocked = false;
        try { spirula::sparse_write_filtered(dir.string(), {}, nullptr, &base); }
        catch (const fs::filesystem_error& e) { blocked = e.path1() == images; }
        fs::remove(images);
        fs::rename(saved, images);
        check(blocked, tag + ": undo fails when the images file cannot be replaced");

        spirula::sparse_write_filtered(dir.string(), {}, nullptr, &base);
        verify(dir, "retry undo", 2, false);

        const fs::path copy = dir / "copy";
        spirula::sparse_write_copy(dir.string(), copy.string(), keep, nullptr, &base);
        verify(copy, "point-only copy", 2, true);

        spirula::SparseKeep camera_only;
        camera_only.drop_images.push_back(cams[1].name);
        spirula::sparse_write_filtered(dir.string(), camera_only, nullptr, &base);
        verify(dir, "camera-only deletion", 1, false);
        spirula::sparse_write_filtered(dir.string(), {}, nullptr, &base);
        verify(dir, "camera-only undo", 2, false);

        keep.drop_images.push_back(cams[1].name);
        spirula::sparse_write_filtered(dir.string(), keep, &T, &base);
        verify(dir, "combined deletion and move", 1, true);
    }

    {
        // Dense seed clouds share the cameras' frame, so a saved move carries them along.
        const fs::path dir = root / "colmap_dense";
        write_colmap(dir / "sparse" / "0", cams, pts, false);
        const int64_t n = (int64_t)pts.size() / 3;
        std::vector<uint8_t> rgb(pts.size());
        for (size_t i = 0; i < rgb.size(); i++) rgb[i] = (uint8_t)(i * 7);
        const auto put_cloud = [&](const char* rel, const Sim3& at) {
            const fs::path p = dir / "dense" / rel;
            fs::create_directories(p.parent_path());
            spirula::write_ply_points(p.string(), pts.data(), rgb.data(), n, nullptr,
                                      &at, spirula::PlyCoordinates::Float64);
            return p;
        };
        const fs::path run = put_cloud("run.ply", Sim3()), older = put_cloud("older.ply", Sim3()),
                       scratch = put_cloud(".work/live.ply", Sim3());
        const fs::path ascii = dir / "dense" / "ascii.ply";
        {
            std::ofstream a(ascii);
            a << "ply\nformat ascii 1.0\nelement vertex " << n
              << "\nproperty double x\nproperty double y\nproperty double z\n"
                 "property float nx\nproperty float ny\nproperty float nz\n"
                 "property uchar red\nproperty uchar green\nproperty uchar blue\nend_header\n";
            a.precision(17);
            for (int64_t k = 0; k < n; k++)
                a << pts[(size_t)k * 3] << " " << pts[(size_t)k * 3 + 1] << " "
                  << pts[(size_t)k * 3 + 2] << " 0 0 1 10 20 30\n";
        }
        const auto stamp = fs::file_time_type::clock::now();
        fs::last_write_time(run, stamp - std::chrono::minutes(10), ec);
        fs::last_write_time(older, stamp - std::chrono::minutes(70), ec);
        fs::last_write_time(ascii, stamp - std::chrono::minutes(90), ec);
        const auto is_moved_by = [&](const fs::path& p, const Sim3& S) {
            const ColmapPoints3D got = read_ply_points(p.string());
            double worst = got.num() == n ? 0.0 : 1e9;
            for (int64_t k = 0; k < std::min<int64_t>(n, got.num()); k++) {
                double want[3];
                S.apply(&pts[(size_t)k * 3], want);
                for (int r = 0; r < 3; r++)
                    worst = std::max(worst, std::fabs(got.xyz[(size_t)k * 3 + r] - want[r]));
            }
            return worst < 1e-6 * (1.0 + S.s);
        };
        const auto no_parts = [&] {
            for (const auto& e : fs::recursive_directory_iterator(dir))
                if (e.path().string().find(".part") != std::string::npos) return false;
            return true;
        };
        const fs::path images = dir / "sparse" / "0" / "images.bin";
        const std::string images_before = bytes_of(images);
        spirula::SparseBaseline base;
        check(spirula::sparse_dense_to_move(dir.string(), &T, base).size() == 3,
              "dense: a move would carry the three clouds, not the scratch or a backup");

        // Declined: the sparse model moves, the clouds stay where they were.
        spirula::sparse_write_filtered(dir.string(), keep_all, &T, &base, false);
        check(is_moved_by(run, Sim3()) && !fs::exists(dir / "dense" / "run.original.ply"),
              "dense: a declined move leaves the clouds alone");
        // A run published after that save starts from the moved cameras.
        const fs::path fresh = put_cloud("fresh.ply", T);
        fs::last_write_time(fresh, stamp - std::chrono::minutes(30), ec);
        check(spirula::sparse_dense_to_move(dir.string(), &T, base).size() == 3,
              "dense: a cloud published after the save is already in place");

        {
            spirula::FileLock busy(spirula::dense::work_root(dir.string()) / "run.lock");
            bool refused = false;
            try { spirula::sparse_write_filtered(dir.string(), keep_all, &T2, &base, true); }
            catch (const std::runtime_error&) { refused = true; }
            check(refused && is_moved_by(run, Sim3()) && no_parts(),
                  "dense: a running dense job blocks the move and nothing changes");
        }

        spirula::sparse_write_filtered(dir.string(), keep_all, &T, &base, true);
        check(is_moved_by(run, T) && is_moved_by(older, T) && is_moved_by(ascii, T) &&
                  is_moved_by(fresh, T),
              "dense: each cloud moved from where it was");
        check(bytes_of(ascii).find("format ascii") != std::string::npos,
              "dense: an ASCII cloud stays ASCII");
        {
            std::ifstream a(ascii);
            std::string line;
            while (std::getline(a, line) && line != "end_header") {}
            std::getline(a, line);
            double v[6] = {0, 0, 0, 0, 0, 0}, want[3];
            std::istringstream(line) >> v[0] >> v[1] >> v[2] >> v[3] >> v[4] >> v[5];
            const double up[3] = {0, 0, 1};
            T.rotate(up, want);
            check(std::fabs(v[3] - want[0]) + std::fabs(v[4] - want[1]) + std::fabs(v[5] - want[2]) < 1e-6,
                  "dense: ASCII normals turned, not scaled");
        }
        check(is_moved_by(dir / "dense" / "run.original.ply", Sim3()),
              "dense: the first move keeps the cloud as <stem>.original.ply");
        check(is_moved_by(scratch, Sim3()), "dense: run scratch under a dot folder is left alone");
        check(spirula::dense::default_cloud(dir.string()).relative == "run.ply",
              "dense: the default seed is still the same cloud");
        check(no_parts(), "dense: no staged file is left behind");

        // A cloud that cannot be moved fails the save before any file changes.
        const fs::path bad = dir / "dense" / "bad.ply";
        {
            std::ofstream f(bad, std::ios::binary);
            f << "ply\nformat binary_little_endian 1.0\nelement vertex 1\n"
                 "property int x\nproperty int y\nproperty int z\nend_header\n";
            f.write("\0\0\0\0\0\0\0\0\0\0\0\0", 12);
        }
        const std::string images_moved = bytes_of(images), run_moved = bytes_of(run);
        bool failed = false;
        try { spirula::sparse_write_filtered(dir.string(), keep_all, &T2, &base, true); }
        catch (const std::runtime_error&) { failed = true; }
        check(failed && bytes_of(images) == images_moved && bytes_of(run) == run_moved && no_parts(),
              "dense: an unmovable cloud fails the save with nothing written");
        check(images_moved != images_before, "dense: the sparse model did move before that");
        fs::remove(bad);

        spirula::sparse_write_filtered(dir.string(), keep_all, &T2, &base, true);
        check(is_moved_by(run, T2) && is_moved_by(older, T2) && is_moved_by(fresh, T2),
              "dense: a second save moves the baseline, not the first result");
        check(is_moved_by(dir / "dense" / "run.original.ply", Sim3()),
              "dense: a later move keeps the original backup");
        const ColmapPoints3D got = read_ply_points(run.string());
        check(got.rgb == rgb, "dense: colors survive a move");
        spirula::sparse_write_filtered(dir.string(), keep_all, nullptr, &base, true);
        check(is_moved_by(run, Sim3()) && is_moved_by(ascii, Sim3()),
              "dense: undoing the move in the session restores the cloud");
        check(bytes_of(images) == images_before, "dense: and the sparse model with it");
    }

    {
        // Nerfstudio's own COLMAP convention plus a shift, so a transform that
        // forgot the conjugation cannot pass by luck.
        const double A[12] = {0, 1, 0, 0.7,  1, 0, 0, -1.2,  0, 0, -1, 0.4};
        const fs::path dir = root / "nerfstudio";
        write_nerfstudio(dir, cams, pts, A);
        const ParsedDataset before = parse(dir);
        spirula::SparseBaseline base;
        spirula::sparse_write_filtered(dir.string(), keep_all, &T, &base);
        const ParsedDataset after = parse(dir);
        compare(before, after, T, all_cams, all_pts, "Nerfstudio");
        check(!before.edited_in_place && after.edited_in_place,
              "Nerfstudio: a saved edit is known for one when it is next opened");
        spirula::sparse_write_filtered(dir.string(), keep_all, &T2, &base);
        compare(before, parse(dir), T2, all_cams, all_pts,
                "Nerfstudio, second save");

        // Dense clouds are written in the file's frame, so they move by T conjugated by A.
        const fs::path cloud = dir / "dense" / "run.ply";
        fs::create_directories(cloud.parent_path());
        const Sim3 A_sim = Sim3::from_3x4(A);
        spirula::write_ply_points(cloud.string(), pts.data(), nullptr, (int64_t)pts.size() / 3,
                                  nullptr, &A_sim, spirula::PlyCoordinates::Float64);
        spirula::SparseBaseline nbase;
        spirula::sparse_write_filtered(dir.string(), keep_all, &T, &nbase, true);
        const ColmapPoints3D moved = read_ply_points(cloud.string());
        double worst = moved.num() == (int64_t)pts.size() / 3 ? 0.0 : 1e9;
        for (int64_t k = 0; k < std::min<int64_t>(moved.num(), (int64_t)pts.size() / 3); k++) {
            double raw[3], want[3];
            T.apply(&pts[(size_t)k * 3], raw);
            A_sim.apply(raw, want);
            for (int r = 0; r < 3; r++)
                worst = std::max(worst, std::fabs(moved.xyz[(size_t)k * 3 + r] - want[r]));
        }
        check(worst < 1e-6, "Nerfstudio: a dense cloud moves in the file's frame");

        const std::vector<Cam> two_cams(cams.begin(), cams.begin() + 2);
        const std::vector<double> two_points{1, 2, 3, 4, 5, 6};
        const std::vector<uint8_t> colors{25, 50, 75, 100, 125, 150};
        for (const std::string name : {"sparse_pc.ply", "pointcloud.ply", "cloud.ply", ""}) {
            const std::string tag = name.empty() ? "poses only" : name;
            const fs::path edit_dir = root / ("camera_only_" + tag);
            const bool explicit_cloud = name == "cloud.ply";
            const bool implicit_cloud = !explicit_cloud && !name.empty();
            write_nerfstudio(edit_dir, two_cams, two_points, A, name, explicit_cloud, colors.data());
            if (!name.empty()) {
                const fs::path other = edit_dir / (explicit_cloud ? "sparse_pc.ply" : "points3D.ply");
                spirula::write_ply_points(other.string(), two_points.data(), nullptr, 1, nullptr);
            }
            const std::string original_ply = implicit_cloud ? bytes_of(edit_dir / name) : "";
            const std::string previous_edit = implicit_cloud ? bytes_of(edit_dir / "points3D.ply") : "";
            const auto loaded_points = parse(edit_dir).points.num();
            const int64_t expected_points = name.empty() ? 0 : 2;
            check(loaded_points == expected_points, tag + ": initial seed point count");
            spirula::SparseKeep camera_only;
            if (loaded_points) camera_only.points = {1};
            camera_only.drop_images.push_back(two_cams.front().name);
            spirula::sparse_write_filtered(edit_dir.string(), camera_only);
            if (implicit_cloud) {
                check(!original_ply.empty() && bytes_of(edit_dir / name) == original_ply,
                      tag + ": original seed PLY bytes are intact");
                check(!previous_edit.empty() && bytes_of(edit_dir / "points3D.ply.orig") == previous_edit,
                      tag + ": backup holds the previous edited PLY");
            }
            if (!name.empty()) {
                const JsonValue meta = json_parse_file((edit_dir / "transforms.json").string());
                const JsonValue* saved_path = meta.find("ply_file_path");
                check(saved_path && saved_path->as_string() == (explicit_cloud ? name : "points3D.ply"),
                      tag + ": saved metadata names the edited seed PLY");
            }
            const ParsedDataset reopened = parse(edit_dir);
            check(reopened.num_cameras == 1 && reopened.image_filenames.size() == 1 &&
                      fs::path(reopened.image_filenames.front()).filename() == two_cams.back().name,
                  tag + ": only the retained camera reopens");
            check(reopened.points.num() == expected_points, tag + ": reopened seed point count");
            if (expected_points && reopened.points.num() == expected_points) {
                check(std::equal(two_points.begin(), two_points.end(), reopened.points.xyz.begin(),
                                 [](double a, double b) { return std::fabs(a - b) < 1e-6; }),
                      tag + ": reopened seed point coordinates");
                check(reopened.points.rgb == colors, tag + ": reopened seed point colors");
            }
        }

        {
            // As `spirula e57` writes it: a double PLY millions of metres out.
            const fs::path edit_dir = root / "camera_only_double_cloud";
            const double identity[12] = {1,0,0,0, 0,1,0,0, 0,0,1,0};
            const std::vector<double> geo{4000000.123456789, -3000000.987654321, 2000000.314159265,
                                          4000001.5, -3000001.25, 2000001.125};
            write_nerfstudio(edit_dir, two_cams, geo, identity, "sparse_pc.ply");
            spirula::write_ply_points((edit_dir / "sparse_pc.ply").string(), geo.data(), colors.data(),
                                      2, nullptr, nullptr, spirula::PlyCoordinates::Float64);
            spirula::SparseKeep camera_only;
            camera_only.drop_images.push_back(two_cams.front().name);
            spirula::sparse_write_filtered(edit_dir.string(), camera_only);
            check(read_ply_points((edit_dir / "sparse_pc.ply").string()).xyz == geo,
                  "double seed PLY: a camera deletion keeps its coordinates exact");
        }
    }

    {
        // compute_normalized_transform with secondary methods
        // 4 cameras arranged around (0, 0, 5) looking at it
        std::vector<double> c2w(4 * 12, 0.0);
        const double pos[4][3] = {{-2, 0, 0}, {2, 0, 0}, {0, -2, 0}, {0, 2, 0}};
        const double target[3] = {0, 0, 5};
        for (int i = 0; i < 4; i++) {
            // Optical axis -Z points to target - pos
            double dir[3] = {target[0] - pos[i][0], target[1] - pos[i][1], target[2] - pos[i][2]};
            double len = std::sqrt(dir[0]*dir[0] + dir[1]*dir[1] + dir[2]*dir[2]);
            for (int k = 0; k < 3; k++) dir[k] /= len;
            // camera -Z = dir => camera Z = -dir
            double z[3] = {-dir[0], -dir[1], -dir[2]};
            double up_world[3] = {0, 1, 0};
            if (std::abs(z[1]) > 0.9) up_world[0] = 1, up_world[1] = 0;
            // x = up x z
            double x[3] = {up_world[1]*z[2] - up_world[2]*z[1],
                           up_world[2]*z[0] - up_world[0]*z[2],
                           up_world[0]*z[1] - up_world[1]*z[0]};
            double xl = std::sqrt(x[0]*x[0] + x[1]*x[1] + x[2]*x[2]);
            for (int k = 0; k < 3; k++) x[k] /= xl;
            // y = z x x
            double y[3] = {z[1]*x[2] - z[2]*x[1],
                           z[2]*x[0] - z[0]*x[2],
                           z[0]*x[1] - z[1]*x[0]};
            for (int r = 0; r < 3; r++) {
                c2w[i*12 + r*4 + 0] = x[r];
                c2w[i*12 + r*4 + 1] = y[r];
                c2w[i*12 + r*4 + 2] = z[r];
                c2w[i*12 + r*4 + 3] = pos[i][r];
            }
        }

        double T[16], R[9];
        // 1. None orientation, none center, no auto scale
        double s = dsparse::compute_normalized_transform(c2w.data(), 4, T, R, nullptr,
                                                        "none", "none", false);
        check(std::abs(s - 1.0) < 1e-9, "none/none: scale_factor is 1.0 when auto_scale_poses is false");
        bool r_ident = true;
        for (int r = 0; r < 3; r++)
            for (int c = 0; c < 3; c++)
                if (std::abs(R[r*3 + c] - (r == c ? 1.0 : 0.0)) > 1e-9) r_ident = false;
        check(r_ident, "none orientation produces identity rotation");
        check(std::abs(T[3]) < 1e-9 && std::abs(T[7]) < 1e-9 && std::abs(T[11]) < 1e-9,
              "none center leaves translation at zero");

        // 2. PCA orientation
        s = dsparse::compute_normalized_transform(c2w.data(), 4, T, R, nullptr,
                                                 "pca", "poses", true);
        check(s > 0.0, "pca orientation produces positive scale");
        // Verify R is orthonormal with det = 1
        double detR = R[0]*(R[4]*R[8] - R[5]*R[7]) - R[1]*(R[3]*R[8] - R[5]*R[6]) + R[2]*(R[3]*R[7] - R[4]*R[6]);
        check(std::abs(detR - 1.0) < 1e-6, "pca rotation has determinant 1");

        // 3. Vertical orientation
        s = dsparse::compute_normalized_transform(c2w.data(), 4, T, R, nullptr,
                                                 "vertical", "poses", true);
        detR = R[0]*(R[4]*R[8] - R[5]*R[7]) - R[1]*(R[3]*R[8] - R[5]*R[6]) + R[2]*(R[3]*R[7] - R[4]*R[6]);
        check(std::abs(detR - 1.0) < 1e-6, "vertical rotation has determinant 1");

        // 4. Focus centering
        s = dsparse::compute_normalized_transform(c2w.data(), 4, T, R, nullptr,
                                                 "none", "focus", true);
        // Translation in T: t_norm = s * (-R @ center) = -s * center (since R is I)
        double foc[3] = {-T[3] / s, -T[7] / s, -T[11] / s};
        check(std::abs(foc[0] - target[0]) < 1e-3 &&
              std::abs(foc[1] - target[1]) < 1e-3 &&
              std::abs(foc[2] - target[2]) < 1e-3,
              "focus centering finds camera optical intersection");
    }

    fs::remove_all(root, ec);
    std::printf("%s\n", g_failures ? "FAILED" : "all passed");
    return g_failures ? 1 : 0;
}
