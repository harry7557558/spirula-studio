#include "app/BagLidar.h"

#include "app/LidarDataset.h"

#include "core/BufferedFile.h"
#include "core/Env.h"
#include "data/rosbag/RosLidar.h"
#include "i18n/Message.h"
#include "i18n/catalog/Lidar.h"
#include "sfm/core/Pose.h"
#include "sfm/slam/Trajectory.h"

#include <algorithm>
#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <numeric>

namespace fs = std::filesystem;
namespace rb = spirula::rosbag;
namespace L = spirula::i18n::msg::lidar;
using spirula::i18n::format;

namespace app {

namespace {

std::string num(double v, int digits) {
    char b[64];
    std::snprintf(b, sizeof b, "%.*f", digits, v);
    return b;
}

}  // namespace

bool bag_lidar_topics(const rb::BagScan& scan, const BagLidarOptions& opt, int& lidar, int& imu,
                      std::string& error) {
    lidar = imu = -1;
    const std::vector<int> lidars = scan.lidars();
    if (opt.lidar_topic.empty()) {
        lidar = rb::default_lidar(scan);
    } else {
        const int i = scan.topic(opt.lidar_topic);
        if (std::find(lidars.begin(), lidars.end(), i) != lidars.end()) lidar = i;
    }
    if (lidar < 0) {
        error = opt.lidar_topic.empty() ? L::slam_no_lidar.get()
                                        : format(L::slam_no_topic, {opt.lidar_topic});
        return false;
    }
    if (opt.imu_topic == "none") return true;
    const std::vector<int> imus = scan.imus();
    if (opt.imu_topic.empty()) {
        // The LiDAR's own IMU where the names say so, else the fastest.
        const std::string& lt = scan.topics[(size_t)lidar].topic;
        const std::string stem = lt.substr(0, lt.rfind('/') + 1);
        for (int i : imus)
            if (stem.size() > 1 && scan.topics[(size_t)i].topic.compare(0, stem.size(), stem) == 0 &&
                (imu < 0 || scan.topics[(size_t)i].timing.rate_hz > scan.topics[(size_t)imu].timing.rate_hz))
                imu = i;
        if (imu < 0) {
            const int d = rb::default_imu(scan);
            if (std::find(imus.begin(), imus.end(), d) != imus.end()) imu = d;
        }
    } else {
        const int i = scan.topic(opt.imu_topic);
        if (std::find(imus.begin(), imus.end(), i) == imus.end()) {
            error = format(L::slam_no_topic, {opt.imu_topic});
            return false;
        }
        imu = i;
    }
    return true;
}

bool follow_bag_lidar(rb::Bag& bag, const rb::BagScan& scan, const BagLidarOptions& opt,
                      const BagLidarSinks& sinks, BagLidarPass& out, std::string& error) {
    out = BagLidarPass();
    auto log = [&](const std::string& s) {
        if (sinks.log) sinks.log(s);
    };
    if (!bag_lidar_topics(scan, opt, out.lidar, out.imu, error)) return false;
    const rb::TopicScan& lt = scan.topics[(size_t)out.lidar];
    const rb::Connection& conn = bag.connections()[lt.conn];
    out.t0_ns = *std::min_element(lt.stamps.begin(), lt.stamps.end());
    const double length = (double)(*std::max_element(lt.stamps.begin(), lt.stamps.end()) - out.t0_ns) * 1e-9;
    const double period = lt.timing.rate_hz > 0 ? 1.0 / lt.timing.rate_hz : 0.1;
    const double from = std::max(0.0, opt.begin_s);
    const double to = opt.end_s > from ? std::min(opt.end_s, length + period) : length + period;

    std::vector<sfm::ImuSample> imu;
    if (out.imu >= 0) {
        const rb::TopicScan& it = scan.topics[(size_t)out.imu];
        out.imu_shift_s = rb::clock_shift_s(scan, out.lidar, out.imu);
        if (const char* ms = spirula::env("LIDAR_IMU_SHIFT_MS")) out.imu_shift_s += std::atof(ms) * 1e-3;
        const int64_t shift = (int64_t)std::llround(out.imu_shift_s * 1e9);
        // SS_LIDAR_IMU_DRIFT_PPM: the IMU's clock run fast by so much, to try the filter against it.
        const char* ppm = spirula::env("LIDAR_IMU_DRIFT_PPM");
        const double skew = ppm ? std::atof(ppm) * 1e-6 : 0.0;
        imu.reserve(it.imu.size());
        for (const rb::ImuSample& s : it.imu) {
            double t = (double)(s.ns + shift - out.t0_ns) * 1e-9;
            t += skew * t;
            if (t < from - 2.0 || t > to + 2.0) continue;
            imu.push_back({t, {s.gyro[0], s.gyro[1], s.gyro[2]}, {s.accel[0], s.accel[1], s.accel[2]}});
        }
        std::stable_sort(imu.begin(), imu.end(),
                         [](const sfm::ImuSample& a, const sfm::ImuSample& b) { return a.t < b.t; });
        size_t w = 0;
        for (size_t i = 0; i < imu.size(); i++)
            if (w == 0 || imu[i].t > imu[w - 1].t) imu[w++] = imu[i];
        imu.resize(w);
        // An IMU that covers under half the sweeps is not the one that moved with them.
        if (imu.size() < 16 || imu.back().t - imu.front().t < 0.5 * (to - from)) {
            log(format(L::slam_imu_short, {it.topic}));
            imu.clear();
            out.imu = -1;
        }
    }

    sfm::lidar::SlamOptions& so = out.options;
    so.loops = opt.loops;
    so.dense = opt.cloud;
    // SS_LIDAR_WINDOW=<metres>: fit only to what was mapped that far back (Odometry.h).
    if (const char* w = spirula::env("LIDAR_WINDOW")) so.odometry.window = std::atof(w);
    if (spirula::env("LIDAR_NO_LOOPS")) so.loops = false;
    if (out.imu >= 0) {
        rb::Transform T;
        const std::string& a = scan.topics[(size_t)out.imu].frame_id;
        // tf's x_lidar = T x_imu is the IMU in the LiDAR's frame.
        if (!a.empty() && !lt.frame_id.empty() && a != lt.frame_id && rb::tf_between(scan, lt.frame_id, a, T)) {
            for (int i = 0; i < 9; i++) so.odometry.R_imu[(size_t)i] = T.R[i];
            so.odometry.p_imu = {T.t[0], T.t[1], T.t[2]};
            so.odometry.turn_sigma = 0.005;
            so.odometry.arm_sigma = 0.01;
        } else {
            so.find_mount = true;
        }
    }
    log(format(L::slam_reading, {lt.topic, out.imu >= 0 ? scan.topics[(size_t)out.imu].topic
                                                        : std::string(L::slam_no_imu.get())}));

    // Sweeps in stamp order, each fetched by where the scan found it.
    std::vector<uint32_t> order(std::min(lt.stamps.size(), lt.refs.size()));
    std::iota(order.begin(), order.end(), 0u);
    std::stable_sort(order.begin(), order.end(),
                     [&](uint32_t x, uint32_t y) { return lt.stamps[x] < lt.stamps[y]; });
    const sfm::lidar::SweepSource source = [&](const sfm::lidar::SweepSink& sink, std::string& err) {
        rb::FetchCache cache(256u << 20);
        rb::LidarLayout layout;
        rb::LidarSweep sw;
        std::vector<uint8_t> bytes;
        sfm::lidar::Sweep s;
        for (uint32_t k : order) {
            const double t = (double)(lt.stamps[k] - out.t0_ns) * 1e-9;
            if (t < from || t > to) continue;
            if (!bag.fetch(lt.refs[k], bytes, err, &cache)) return false;
            if (!rb::decode_lidar(conn, bytes.data(), bytes.size(), period, layout, sw)) continue;
            if (sw.points.empty()) continue;
            s.t0 = t + sw.lead;
            s.span = sw.span;
            s.points.resize(sw.points.size());
            for (size_t i = 0; i < sw.points.size(); i++) {
                const rb::LidarPoint& q = sw.points[i];
                s.points[i] = {q.x, q.y, q.z, q.intensity, q.t};
            }
            if (!sink(s)) {
                err.clear();
                return false;
            }
        }
        return true;
    };

    sfm::lidar::SlamSinks ss;
    ss.cancel = sinks.cancel;
    ss.progress = [&](int pass, double at, double all) {
        if (sinks.progress) sinks.progress(pass, all > 0 ? std::min(1.0, std::max(0.0, at / all)) : 0.0);
    };
    if (!sfm::lidar::runLidarSlam(source, imu, to - from, so, ss, out.slam, error)) return false;
    const sfm::lidar::SlamStats& st = out.slam.stats;
    log(format(L::slam_followed, {(long long)st.tracked, (long long)st.sweeps, num(st.path, 1),
                                  num(st.duration, 1), num(st.rms * 100.0, 1)}));
    if (!out.slam.track.closed_p.empty())
        log(format(L::slam_loops, {(long long)st.loops, num(st.loop_moved, 2)}));
    if (opt.cloud) log(format(L::slam_cloud, {(long long)st.cloud_points}));
    return true;
}

std::string lidar_poses_path(const std::string& cloud_path) {
    fs::path p = fs::path(cloud_path);
    p.replace_extension(".poses.txt");
    return p.string();
}

namespace {

const std::string kSourceTag = "comment source ";

// What a cloud was made from: the bag's size and time, and the choices.
std::string bag_source(const std::string& bag_path, const BagLidarOptions& opt) {
    std::error_code ec;
    uintmax_t size = 0;
    int64_t stamp = 0;
    auto take = [&](const fs::path& p) {
        size += fs::file_size(p, ec);
        stamp = std::max<int64_t>(stamp, (int64_t)fs::last_write_time(p, ec).time_since_epoch().count());
    };
    if (fs::is_directory(bag_path, ec)) {
        for (fs::directory_iterator it(bag_path, ec), end; !ec && it != end; it.increment(ec))
            if (it->is_regular_file(ec)) take(it->path());
    } else {
        take(bag_path);
    }
    char tail[160];
    std::snprintf(tail, sizeof tail, " %.3f %.3f %d", opt.begin_s, opt.end_s, (int)opt.loops);
    return "2 " + std::to_string(size) + " " + std::to_string(stamp) + " [" + opt.lidar_topic + "] [" +
           opt.imu_topic + "]" + tail;
}

std::string cloud_source(const std::string& cloud_path) {
    spirula::BufferedInputFile f(cloud_path, std::ios::binary);
    std::string line;
    for (int i = 0; i < 8 && f && std::getline(f, line); i++)
        if (line.compare(0, kSourceTag.size(), kSourceTag) == 0) return line.substr(kSourceTag.size());
    return "";
}

}  // namespace

std::string bag_cloud_path(const std::string& bag_path, const std::string& dir) {
    std::string name = fs::path(bag_path).stem().string();
    if (name.empty() || name == ".") name = fs::path(bag_path).parent_path().stem().string();
    if (name.empty() || name == ".") name = "lidar";
    return (fs::path(dir) / (name + ".ply")).string();
}

bool follow_bag_cloud(const std::string& bag_path, const std::string& dir, const BagLidarOptions& opt,
                      const BagLidarSinks& sinks, bool overwrite, std::string& cloud_path, bool& reused,
                      std::string& error) {
    namespace rb = spirula::rosbag;
    cloud_path = bag_cloud_path(bag_path, dir);
    reused = false;
    const std::string source = bag_source(bag_path, opt);
    std::error_code ec;
    if (!overwrite && fs::exists(cloud_path, ec) && fs::exists(lidar_poses_path(cloud_path), ec) &&
        cloud_source(cloud_path) == source) {
        reused = true;
        return true;
    }
    rb::Bag bag;
    rb::BagScan scan;
    rb::ScanOptions so;
    so.cancel = sinks.cancel;
    if (!bag.open(bag_path, error) || !rb::scan_bag(bag, scan, error, so)) return false;
    BagLidarPass pass;
    return follow_bag_lidar(bag, scan, opt, sinks, pass, error) &&
           write_lidar_pass(pass, dir, fs::path(cloud_path).stem().string(), cloud_path, error, source);
}

bool write_lidar_pass(const BagLidarPass& pass, const std::string& dir, const std::string& name,
                      std::string& cloud_path, std::string& error, const std::string& source) {
    std::error_code ec;
    fs::create_directories(dir, ec);
    const fs::path ply = fs::path(dir) / (name + ".ply");
    cloud_path = ply.string();
    const size_t n = pass.slam.intensity.size();
    {
        spirula::BufferedOutputFile f(ply, std::ios::binary | std::ios::trunc);
        if (!f) {
            error = format(L::slam_cannot_write, {ply.string()});
            return false;
        }
        std::string head = "ply\nformat binary_little_endian 1.0\ncomment spirula lidar track\n";
        if (!source.empty()) head += kSourceTag + source + "\n";
        head += "element vertex " + std::to_string(n) +
                "\nproperty float x\nproperty float y\nproperty float z\nproperty float intensity\nend_header\n";
        f.write(head.data(), (std::streamsize)head.size());
        for (size_t i = 0; i < n; i++) {
            float row[4] = {pass.slam.xyz[i * 3], pass.slam.xyz[i * 3 + 1], pass.slam.xyz[i * 3 + 2],
                            pass.slam.intensity[i]};
            f.write((const char*)row, sizeof row);
        }
        if (!f) {
            error = format(L::slam_cannot_write, {ply.string()});
            return false;
        }
    }
    // SS_LIDAR_SWEEP_LOG=<file>: what the filter did sweep by sweep.
    if (const char* log = spirula::env("LIDAR_SWEEP_LOG")) {
        spirula::BufferedOutputFile f(std::string(log), std::ios::trunc);
        const sfm::lidar::Track& tr = pass.slam.track;
        char row[512];
        const sfm::lidar::SlamStats& st = pass.slam.stats;
        std::fprintf(stderr, "lidar pass: mount %.1f s, follow %.1f s, loops %.1f s, cloud %.1f s; mount %.2f deg, lag %.4f s, drift %.0f ppm\n",
                     st.mount_seconds, st.follow_seconds, st.loop_seconds, st.cloud_seconds, st.mount_deg, st.lag, st.drift * 1e6);
        std::fprintf(stderr, "loops: submaps %d, tried %d, closed %d; worst %.3f m %.3f deg; moved %.3f m\n",
                     st.submaps, st.loops_tried, st.loops, st.loop_shift, st.loop_turn * 57.29578, st.loop_moved);
        for (const sfm::lidar::SweepState& s : tr.sweeps) {
            const sfm::lidar::MotionSample& m0 = tr.motion[s.motion];
            const sfm::lidar::MotionSample& m1 = tr.motion[s.motion + s.motions - 1];
            const double turned = sfm::so3Log(sfm::mul(sfm::transpose(m0.R), m1.R)).norm();
            const int len = std::snprintf(
                row, sizeof row, "%.4f %.4f %d %d %d %.4f %.5f %.5f %.4f %.4f %.4f %.5f %.5f %.5f %.4f %.4f %.4f %.4f %d %.3f %.4f %.4f %.4f %u %.5f %.4f %.4f %.4f %.5f\n",
                s.t0, s.t1, s.tracked ? 1 : 0, s.points, s.matched, s.rms, s.fix_r.norm(), s.fix_p.norm(),
                s.p.x, s.p.y, s.p.z, s.bg.x, s.bg.y, s.bg.z, s.ba.x, s.ba.y, s.ba.z, s.g.norm(), s.submap, s.path,
                turned, s.v.norm(), m1.t - m0.t, s.motions, s.lag, s.p_imu.x, s.p_imu.y, s.p_imu.z,
                sfm::so3Log(s.R_imu).norm());
            f.write(row, len);
        }
    }
    const std::string poses = lidar_poses_path(cloud_path);
    spirula::BufferedOutputFile f(poses, std::ios::trunc);
    if (!f) {
        error = format(L::slam_cannot_write, {poses});
        return false;
    }
    const sfm::lidar::Track& tr = pass.slam.track;
    char line[256];
    int len = std::snprintf(line, sizeof line,
                            "# spirula-lidar-poses 1\n# upright %d imu %d\n# epoch %" PRId64 "\n"
                            "# ns qw qx qy qz x y z: the LiDAR in the cloud's frame\n",
                            tr.upright ? 1 : 0, tr.imu ? 1 : 0, pass.t0_ns);
    f.write(line, len);
    const double step = 0.02;
    const long steps = (long)std::floor((tr.end() - tr.begin()) / step);
    for (long i = 0; i <= steps; i++) {
        const double t = tr.begin() + i * step;
        sfm::Mat3 R;
        sfm::Vec3 p;
        if (!tr.poseAt(t, R, p)) continue;
        const sfm::Quat q = sfm::rotationToQuaternion(R);
        len = std::snprintf(line, sizeof line, "%" PRId64 " %.9f %.9f %.9f %.9f %.5f %.5f %.5f\n",
                            pass.t0_ns + (int64_t)std::llround(t * 1e9), q[0], q[1], q[2], q[3], p.x, p.y, p.z);
        f.write(line, len);
    }
    if (!f) {
        error = format(L::slam_cannot_write, {poses});
        return false;
    }
    return true;
}

bool read_lidar_poses(const std::string& path, LidarPoses& out, std::string& error) {
    out = LidarPoses();
    spirula::BufferedInputFile f(path);
    if (!f) {
        error = format(L::slam_cannot_read, {path});
        return false;
    }
    std::string line;
    bool epoch = false;
    while (std::getline(f, line)) {
        if (line.empty()) continue;
        if (line[0] == '#') {
            int u = 0;
            int64_t e = 0;
            if (std::sscanf(line.c_str(), "# upright %d", &u) == 1) out.upright = u != 0;
            if (std::sscanf(line.c_str(), "# epoch %" SCNd64, &e) == 1) out.epoch_ns = e, epoch = true;
            continue;
        }
        int64_t ns = 0;
        double q[4], p[3];
        if (std::sscanf(line.c_str(), "%" SCNd64 " %lf %lf %lf %lf %lf %lf %lf", &ns, &q[0], &q[1], &q[2],
                        &q[3], &p[0], &p[1], &p[2]) != 8)
            continue;
        if (!epoch) out.epoch_ns = ns, epoch = true;
        out.t.push_back((double)(ns - out.epoch_ns) * 1e-9);
        out.R.push_back(sfm::quaternionToRotation(sfm::Quat{q[0], q[1], q[2], q[3]}));
        out.p.push_back({p[0], p[1], p[2]});
    }
    if (out.t.empty()) {
        error = format(L::slam_cannot_read, {path});
        return false;
    }
    return true;
}

bool LidarPoses::at(double time, sfm::Mat3& R_out, sfm::Vec3& p_out) const {
    if (t.empty() || time < t.front() - 1e-6 || time > t.back() + 1e-6) return false;
    const size_t hi = std::min(t.size() - 1, (size_t)(std::upper_bound(t.begin(), t.end(), time) - t.begin()));
    const size_t lo = hi > 0 ? hi - 1 : 0;
    const double span = t[hi] - t[lo];
    const double f = span > 0 ? std::min(1.0, std::max(0.0, (time - t[lo]) / span)) : 0.0;
    R_out = sfm::mul(R[lo], sfm::so3Exp(sfm::so3Log(sfm::mul(sfm::transpose(R[lo]), R[hi])) * f));
    p_out = p[lo] + (p[hi] - p[lo]) * f;
    return true;
}

// ---------------------------------------------------------------------------
// The camera that rode along
// ---------------------------------------------------------------------------

// SS_LIDAR_RIG_LOG=1: what a rig fit found, on stderr.
void say_rig_fit(const char* what, const sfm::lidar::RigFit& f, size_t given) {
    if (!spirula::env("LIDAR_RIG_LOG")) return;
    std::fprintf(stderr, "rig fit (%s): ok %d turns %d views %d of %zu inliers %d lag %.4f turn %.3f deg (all %.3f, %d turned, turns shared %d of %d) place %.4f m extent %.2f arm axes %d\n",
                 what, f.ok ? 1 : 0, f.turns_agree ? 1 : 0, f.views, given, f.inliers, f.lag, f.turn_err_deg,
                 f.turn_all_deg, f.turned, f.turns_shared, f.turns, f.place_err_m, f.extent_m, f.arm_axes);
    std::fprintf(stderr, "  R %.5f %.5f %.5f / %.5f %.5f %.5f / %.5f %.5f %.5f  t %.4f %.4f %.4f\n", f.R[0], f.R[1],
                 f.R[2], f.R[3], f.R[4], f.R[5], f.R[6], f.R[7], f.R[8], f.t.x, f.t.y, f.t.z);
    for (size_t g = 0; g < f.groups.size(); g++)
        std::fprintf(stderr, "  group %zu placed %d views %d inliers %d scale %.4f\n", g, f.groups[g].placed ? 1 : 0,
                     f.groups[g].views, f.groups[g].inliers, f.groups[g].s);
}

namespace {

// A followed camera's views, for the rig fit: the first lens through each
// stretch the tracker held without a break.
std::vector<sfm::lidar::RigView> track_views(const sfm::slam::Trajectory& tr, const std::vector<double>& frame_s) {
    namespace slam = sfm::slam;
    std::vector<sfm::lidar::RigView> views;
    const slam::TrackedLens lens = tr.lenses.empty() ? slam::TrackedLens{} : tr.lenses[0];
    std::vector<std::pair<int, int>> group_of;   // (chunk, piece) per group
    int64_t tracked = 0;
    for (const slam::TrackedFrame& f : tr.frames) tracked += f.chunk >= 0 && f.status == slam::FrameStatus::Tracked;
    const int64_t stride = std::max<int64_t>(1, tracked / 2000);
    int64_t seen = 0;
    for (const slam::TrackedFrame& f : tr.frames) {
        if (f.chunk < 0 || f.status != slam::FrameStatus::Tracked) continue;
        if (f.index < 0 || (size_t)f.index >= frame_s.size() || seen++ % stride) continue;
        const std::pair<int, int> key{f.chunk, f.piece};
        int g = -1;
        for (size_t k = 0; k < group_of.size() && g < 0; k++)
            if (group_of[k] == key) g = (int)k;
        if (g < 0) {
            g = (int)group_of.size();
            group_of.push_back(key);
        }
        sfm::lidar::RigView v;
        v.t = frame_s[(size_t)f.index];
        const sfm::Mat3 Rr = sfm::transpose(f.R);   // rig-to-world
        v.R = sfm::mul(Rr, lens.R);
        v.c = f.c + (tr.chunks[(size_t)f.chunk].metric ? sfm::mul(Rr, lens.t) : sfm::Vec3{0, 0, 0});
        v.group = g;
        views.push_back(v);
    }
    return views;
}

}  // namespace

sfm::lidar::RigFit fit_camera_rig(const sfm::slam::Trajectory& tr, const BagLidarPass& pass,
                                  const std::vector<double>& frame_s) {
    const sfm::lidar::Track& lt = pass.slam.track;
    const sfm::lidar::PoseAt lidar = [&](double t, sfm::Mat3& R, sfm::Vec3& p) { return lt.poseAt(t, R, p); };
    std::vector<sfm::lidar::RigView> views = track_views(tr, frame_s);
    // SS_LIDAR_RIG_SHIFT_S: the camera's clock put seconds off, to see a pair that is not one rig refused.
    if (const char* shift = spirula::env("LIDAR_RIG_SHIFT_S"))
        for (sfm::lidar::RigView& v : views) v.t += std::atof(shift);
    const sfm::lidar::RigFit fit = sfm::lidar::fitRig(lidar, views);
    say_rig_fit("track", fit, views.size());
    return fit;
}

TrackFusion fuse_camera_track(sfm::slam::Trajectory& tr, const BagLidarPass& pass,
                              const std::vector<double>& frame_s) {
    namespace slam = sfm::slam;
    TrackFusion out;
    if (tr.frames.empty()) return out;
    const sfm::lidar::Track& lt = pass.slam.track;
    const sfm::lidar::PoseAt lidar = [&](double t, sfm::Mat3& R, sfm::Vec3& p) { return lt.poseAt(t, R, p); };
    const slam::TrackedLens lens = tr.lenses.empty() ? slam::TrackedLens{} : tr.lenses[0];
    out.fit = fit_camera_rig(tr, pass, frame_s);
    out.frames = (int64_t)tr.frames.size();
    if (!out.fit.turns_agree) return out;

    // Every frame the LiDAR covers, posed by it.
    const sfm::Mat3 lens_back = sfm::transpose(lens.R);
    slam::PathMeter meter;
    slam::TrackedChunk chunk;
    chunk.metric = true;
    chunk.upright = lt.upright;
    chunk.scale_sigma = 0.005;
    chunk.scale_lo = chunk.scale_hi = 1.0;
    chunk.gravity = pass.slam.stats.gravity;
    bool any = false;
    for (size_t i = 0; i < tr.frames.size(); i++) {
        slam::TrackedFrame& f = tr.frames[i];
        sfm::Mat3 Rc;
        sfm::Vec3 cc;
        const bool timed = f.index >= 0 && (size_t)f.index < frame_s.size();
        const double t = timed ? frame_s[(size_t)f.index] : 0;
        const int k = timed ? lt.sweepAt(t + out.fit.lag) : -1;
        if (k < 0 || !sfm::lidar::rigCameraAt(lidar, out.fit, t, Rc, cc)) {
            f.chunk = -1;
            f.status = slam::FrameStatus::Untracked;
            continue;
        }
        const sfm::Mat3 Rr = sfm::mul(Rc, lens_back);   // rig-to-world
        f.R = sfm::transpose(Rr);
        f.c = cc - sfm::mul(Rr, lens.t);
        f.chunk = 0;
        f.status = slam::FrameStatus::Tracked;
        f.piece = 0;
        f.depth = lt.sweeps[(size_t)k].depth;
        f.near_depth = lt.sweeps[(size_t)k].near_depth;
        f.tracked = std::max(f.tracked, lt.sweeps[(size_t)k].matched);
        f.path = meter.at(f.c, std::max(0.5f, f.depth));
        chunk.keyframes += f.keyframe ? 1 : 0;
        if (!any) chunk.first = i;
        chunk.last = i;
        any = true;
        out.posed++;
    }
    if (!any) return out;
    tr.chunks.assign(1, chunk);
    tr.pieced = true;
    tr.ranged = true;
    out.ok = true;
    return out;
}

void add_rig_lens(sfm::slam::Trajectory& fused, const sfm::lidar::RigFit& lead, const std::string& lead_folder,
                  const sfm::slam::Trajectory& other, const sfm::lidar::RigFit& fit, const std::string& folder) {
    namespace slam = sfm::slam;
    if (fused.lenses.empty()) fused.lenses.emplace_back();
    if (fused.lens_folders.empty()) fused.lens_folders.assign(fused.lenses.size(), lead_folder);
    // The rig is the lead's: the LiDAR, seen from it, then this camera on the LiDAR.
    const slam::TrackedLens first = fused.lenses[0];
    const sfm::Mat3 rig_from_lidar = sfm::mul(first.R, sfm::transpose(lead.R));
    slam::TrackedLens l;
    l.R = sfm::mul(rig_from_lidar, fit.R);
    l.t = sfm::mul(rig_from_lidar, fit.t - lead.t) + first.t;
    fused.lenses.push_back(l);
    fused.lens_folders.push_back(folder);
    if (!other.lens_cameras.empty()) {
        fused.lens_cameras.resize(fused.lenses.size());
        fused.lens_cameras.back() = other.lens_cameras[0];
    }
}

bool write_rig_anchors(const std::string& anchors_path, const std::string& cloud_path,
                       const std::string& rig, const std::vector<RigPicture>& pictures,
                       const BagLidarPass& pass, const sfm::lidar::RigFit* fit, std::string& error) {
    std::vector<lidar::Anchor> anchors;
    std::error_code ec;
    try {
        if (fs::exists(anchors_path, ec)) anchors = lidar::read_anchors(anchors_path);
        anchors.erase(std::remove_if(anchors.begin(), anchors.end(),
                                     [&](const lidar::Anchor& a) { return a.rig == rig; }),
                      anchors.end());
        const sfm::lidar::Track& lt = pass.slam.track;
        const sfm::lidar::PoseAt at = [&](double t, sfm::Mat3& R, sfm::Vec3& p) { return lt.poseAt(t, R, p); };
        for (const RigPicture& pic : pictures) {
            lidar::Anchor a;
            a.name = pic.name;
            a.scan = cloud_path;
            a.rig = rig;
            a.time = pic.time;
            if (fit && fit->turns_agree) {
                if (!sfm::lidar::rigCameraAt(at, *fit, pic.time, a.R, a.centre)) continue;
                a.posed = true;
            } else if (!lt.poseAt(pic.time, a.R, a.centre)) {
                continue;
            }
            anchors.push_back(a);
        }
        lidar::write_anchors(anchors_path, anchors);
    } catch (const std::exception& e) {
        error = e.what();
        return false;
    }
    return true;
}

}  // namespace app
