#include "data/rosbag/BagScan.h"

#include "data/rosbag/RosImage.h"
#include "data/rosbag/RosLidar.h"
#include "external/stb_image.h"
#include "i18n/catalog/Rosbag.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <set>
#include <unordered_set>

namespace spirula::rosbag {

namespace rmsg = spirula::i18n::msg::rosbag;
using spirula::i18n::format;

namespace {

constexpr int64_t kSec = 1000000000LL;
// 2000-01-01: a stamp before it is a device's own clock, not UTC.
constexpr int64_t kUtcFloor = 946684800LL * kSec;
// Clocks whose record-time offsets differ by less than this (or than a few
// times their spread, for a recorder that writes in batches) are taken as one:
// the rest is transport delay, which SfM's 0.2 s search covers.
constexpr double kSameClockS = 1.0;

struct Raw {
    int64_t stamp, rec;
};

int64_t median_i64(std::vector<int64_t> v) {
    if (v.empty()) return 0;
    std::nth_element(v.begin(), v.begin() + v.size() / 2, v.end());
    return v[v.size() / 2];
}

double median_d(std::vector<double> v) {
    if (v.empty()) return 0;
    std::nth_element(v.begin(), v.begin() + v.size() / 2, v.end());
    return v[v.size() / 2];
}

std::string num(double v, int digits) {
    char b[64];
    std::snprintf(b, sizeof b, "%.*f", digits, v);
    return b;
}

// Stamps as the topic's messages came, corrected: `keep[i]` false for a
// message dropped as a repeat. Fills `t` and the kept stamps.
void settle(const std::vector<Raw>& raw, TopicTiming& t, std::vector<int64_t>& stamps,
            std::vector<uint8_t>* keep) {
    t = TopicTiming();
    stamps.clear();
    if (keep) keep->assign(raw.size(), 0);
    if (raw.empty()) return;
    std::vector<int64_t> d;
    d.reserve(raw.size());
    for (const Raw& r : raw)
        if (r.stamp != 0) d.push_back(r.stamp - r.rec);
        else t.unset++;
    t.record_time = d.size() * 2 < raw.size();
    t.offset_ns = t.record_time ? 0 : median_i64(d);
    std::vector<int64_t> dev;
    dev.reserve(d.size());
    for (int64_t x : d) dev.push_back(std::llabs(x - t.offset_ns));
    t.jitter_s = (double)median_i64(dev) * 1e-9;
    // A stray is a stamp its neighbours disagree with: a spike, not a backlog
    // the recorder caught up on (smooth stamps, crowded record times).
    std::vector<int64_t> step;
    for (size_t i = 1; i < raw.size(); i++)
        if (raw[i].stamp && raw[i - 1].stamp) step.push_back(std::llabs(raw[i].stamp - raw[i - 1].stamp));
    const int64_t stray = std::max<int64_t>(kSec, 20 * median_i64(step));
    std::vector<uint8_t> spike(raw.size(), 0);
    if (!t.record_time) {
        constexpr size_t kHalf = 8;
        std::vector<int64_t> win;
        for (size_t i = 0; i < raw.size(); i++) {
            if (raw[i].stamp == 0) continue;
            win.clear();
            for (size_t j = i >= kHalf ? i - kHalf : 0; j < std::min(raw.size(), i + kHalf + 1); j++)
                if (j != i && raw[j].stamp != 0) win.push_back(raw[j].stamp);
            if (win.size() >= 4 && std::llabs(raw[i].stamp - median_i64(win)) > stray) spike[i] = 1;
        }
    }
    if (!t.record_time && d.size() >= 20) {
        const size_t tenth = d.size() / 10;
        const std::vector<int64_t> a(d.begin(), d.begin() + tenth), b(d.end() - tenth, d.end());
        t.drift_s = (double)(median_i64(b) - median_i64(a)) * 1e-9;
    }
    std::unordered_set<int64_t> seen;
    seen.reserve(raw.size() * 2);
    int64_t prev = INT64_MIN;
    for (size_t i = 0; i < raw.size(); i++) {
        int64_t s = raw[i].stamp;
        if (t.record_time || s == 0) {
            s = raw[i].rec + t.offset_ns;
        } else if (spike[i]) {
            s = raw[i].rec + t.offset_ns;
            t.strays++;
        }
        if (!seen.insert(s).second) {
            t.duplicates++;
            continue;
        }
        if (s < prev) t.reordered++;
        prev = s;
        stamps.push_back(s);
        if (keep) (*keep)[i] = 1;
    }
    t.kept = stamps.size();
    std::vector<int64_t> sorted = stamps;
    std::sort(sorted.begin(), sorted.end());
    std::vector<int64_t> gaps;
    for (size_t i = 1; i < sorted.size(); i++) gaps.push_back(sorted[i] - sorted[i - 1]);
    if (!gaps.empty()) {
        const int64_t med = median_i64(gaps);
        if (med > 0) t.rate_hz = 1e9 / (double)med;
        t.max_gap_s = (double)*std::max_element(gaps.begin(), gaps.end()) * 1e-9;
    }
}

void quat_to_R(const double q[4], double R[9]) {   // x y z w
    const double x = q[0], y = q[1], z = q[2], w = q[3];
    const double n = std::sqrt(x * x + y * y + z * z + w * w);
    const double a = n > 0 ? x / n : 0, b = n > 0 ? y / n : 0, c = n > 0 ? z / n : 0, d = n > 0 ? w / n : 1;
    R[0] = 1 - 2 * (b * b + c * c), R[1] = 2 * (a * b - c * d), R[2] = 2 * (a * c + b * d);
    R[3] = 2 * (a * b + c * d), R[4] = 1 - 2 * (a * a + c * c), R[5] = 2 * (b * c - a * d);
    R[6] = 2 * (a * c - b * d), R[7] = 2 * (b * c + a * d), R[8] = 1 - 2 * (a * a + b * b);
}

Transform compose(const Transform& a, const Transform& b) {   // a * b
    Transform o;
    for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 3; c++)
            o.R[3 * r + c] = a.R[3 * r] * b.R[c] + a.R[3 * r + 1] * b.R[3 + c] + a.R[3 * r + 2] * b.R[6 + c];
        o.t[r] = a.R[3 * r] * b.t[0] + a.R[3 * r + 1] * b.t[1] + a.R[3 * r + 2] * b.t[2] + a.t[r];
    }
    return o;
}

Transform inverse(const Transform& a) {
    Transform o;
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 3; c++) o.R[3 * r + c] = a.R[3 * c + r];
    for (int r = 0; r < 3; r++) o.t[r] = -(o.R[3 * r] * a.t[0] + o.R[3 * r + 1] * a.t[1] + o.R[3 * r + 2] * a.t[2]);
    return o;
}

bool same_transform(const Transform& a, const Transform& b) {
    for (int i = 0; i < 9; i++)
        if (std::fabs(a.R[i] - b.R[i]) > 1e-6) return false;
    for (int i = 0; i < 3; i++)
        if (std::fabs(a.t[i] - b.t[i]) > 1e-6) return false;
    return true;
}

std::string strip_slash(std::string f) {
    while (!f.empty() && f[0] == '/') f.erase(0, 1);
    return f;
}

// The CameraInfo of a camera topic: `<prefix>/camera_info` for the topic or a
// parent of it, else one with the same frame_id.
int find_info(const BagScan& s, const TopicScan& cam) {
    std::string prefix = cam.topic;
    while (!prefix.empty()) {
        const size_t slash = prefix.rfind('/');
        if (slash == std::string::npos) break;
        prefix = prefix.substr(0, slash);
        for (size_t i = 0; i < s.topics.size(); i++)
            if (s.topics[i].role == Role::CameraInfo && s.topics[i].topic == prefix + "/camera_info")
                return (int)i;
    }
    if (!cam.frame_id.empty())
        for (size_t i = 0; i < s.topics.size(); i++)
            if (s.topics[i].role == Role::CameraInfo && s.topics[i].frame_id == cam.frame_id) return (int)i;
    return -1;
}

void calibrate(TopicScan& cam, const CameraInfoMsg& ci) {
    Calibration& c = cam.calib;
    c = Calibration();
    c.ros_model = ci.model;
    const bool rect = cam.topic.find("rect") != std::string::npos;
    double fx = rect ? ci.p[0] : ci.k[0], fy = rect ? ci.p[5] : ci.k[4];
    double cx = rect ? ci.p[2] : ci.k[2], cy = rect ? ci.p[6] : ci.k[5];
    if (!(fx > 0) || !(fy > 0)) {
        if (rect) fx = ci.k[0], fy = ci.k[4], cx = ci.k[2], cy = ci.k[5];
        if (!(fx > 0) || !(fy > 0)) {
            c.problem = rmsg::calib_zero.get();
            return;
        }
    }
    // ROS puts pixel centres on integers, COLMAP on halves; corners scale and crop exactly.
    cx += 0.5;
    cy += 0.5;
    // A region of interest, then binning, as image_geometry applies them.
    const int bx = std::max<int>(1, (int)ci.binning_x), by = std::max<int>(1, (int)ci.binning_y);
    int w = (int)ci.width, h = (int)ci.height;
    if (ci.roi_w > 0 && ci.roi_h > 0 && (ci.roi_w != ci.width || ci.roi_h != ci.height)) {
        cx -= ci.roi_x;
        cy -= ci.roi_y;
        w = (int)ci.roi_w;
        h = (int)ci.roi_h;
    }
    fx /= bx, cx /= bx, fy /= by, cy /= by;
    w /= bx, h /= by;
    if (cam.width > 0 && cam.height > 0 && (w != cam.width || h != cam.height)) {
        // The same frame resized keeps its shape: scale; anything else is another camera.
        const double sx = (double)cam.width / std::max(1, w), sy = (double)cam.height / std::max(1, h);
        if (w <= 0 || h <= 0 || std::fabs(sx - sy) > 0.01 * sx) {
            c.problem = format(rmsg::calib_size, {(long long)w, (long long)h, (long long)cam.width,
                                                   (long long)cam.height});
            return;
        }
        fx *= sx, cx *= sx, fy *= sy, cy *= sy;
        w = cam.width, h = cam.height;
    }
    c.width = w;
    c.height = h;
    std::string m = ci.model;
    for (char& ch : m) ch = (char)std::tolower((unsigned char)ch);
    const std::vector<double>& d = ci.d;
    auto at = [&](size_t i) { return i < d.size() ? d[i] : 0.0; };
    const bool zero = std::all_of(d.begin(), d.end(), [](double v) { return v == 0.0; });
    if (rect || zero) {
        c.model = "PINHOLE";
        c.params = {fx, fy, cx, cy};
        c.rectified = rect;
    } else if (m == "plumb_bob" || m == "rational_polynomial" || m.empty()) {
        const bool rational = at(5) != 0 || at(6) != 0 || at(7) != 0;
        if (!rational && at(4) == 0) {
            c.model = "OPENCV";
            c.params = {fx, fy, cx, cy, at(0), at(1), at(2), at(3)};
        } else {
            c.model = "FULL_OPENCV";
            c.params = {fx, fy, cx, cy, at(0), at(1), at(2), at(3), at(4), at(5), at(6), at(7)};
        }
    } else if (m == "equidistant" || m == "fisheye" || m == "kannala_brandt") {
        c.model = "OPENCV_FISHEYE";
        c.params = {fx, fy, cx, cy, at(0), at(1), at(2), at(3)};
    } else {
        c.problem = format(rmsg::calib_model, {ci.model});
        return;
    }
    c.valid = true;
}

}  // namespace

std::vector<int> BagScan::cameras() const {
    std::vector<int> out;
    for (size_t i = 0; i < topics.size(); i++)
        if (topics[i].role == Role::Camera && topics[i].unreadable.empty() && !topics[i].stamps.empty())
            out.push_back((int)i);
    std::sort(out.begin(), out.end(), [&](int a, int b) { return topics[(size_t)a].topic < topics[(size_t)b].topic; });
    return out;
}

std::vector<int> BagScan::imus() const {
    std::vector<int> out;
    for (size_t i = 0; i < topics.size(); i++)
        if (topics[i].role == Role::Imu && topics[i].has_gyro && topics[i].has_accel) out.push_back((int)i);
    return out;
}

std::vector<int> BagScan::attitudes() const {
    std::vector<int> out;
    for (size_t i = 0; i < topics.size(); i++) {
        const TopicScan& t = topics[i];
        if ((t.role != Role::Odometry && t.role != Role::Pose) || t.poses.size() < 2) continue;
        // A position source that leaves the orientation at identity is no attitude.
        const double* q0 = t.poses.front().q;
        double least = 1;
        for (const PoseSample& p : t.poses)
            least = std::min(least, std::fabs(q0[0] * p.q[0] + q0[1] * p.q[1] + q0[2] * p.q[2] + q0[3] * p.q[3]));
        if (least < 0.99985) out.push_back((int)i);   // cos(1 deg): turned 2 degrees
    }
    return out;
}

std::vector<int> BagScan::lidars() const {
    // A SLAM's own output recorded beside its input is not a sweep to follow.
    static const char* kProcessed[] = {"registered", "map", "deskew", "undistort", "odom",
                                       "filtered", "radar", "aligned", "surround", "voxel"};
    auto raw_sweeps = [&](const TopicScan& t) {
        std::string low = t.topic;
        for (char& ch : low) ch = (char)std::tolower((unsigned char)ch);
        for (const char* k : kProcessed)
            if (low.find(k) != std::string::npos) return false;
        return true;
    };
    auto rate = [&](const TopicScan& t) { return (double)t.lidar_points * std::max(t.timing.rate_hz, 0.0); };
    std::vector<int> out;
    for (size_t i = 0; i < topics.size(); i++) {
        const TopicScan& t = topics[i];
        if (t.role == Role::Lidar && t.lidar_points >= 64 && t.stamps.size() >= 2) out.push_back((int)i);
    }
    std::stable_sort(out.begin(), out.end(), [&](int a, int b) {
        const TopicScan& x = topics[(size_t)a];
        const TopicScan& y = topics[(size_t)b];
        if (raw_sweeps(x) != raw_sweeps(y)) return raw_sweeps(x);
        return rate(x) > rate(y);
    });
    return out;
}

int default_lidar(const BagScan& s) {
    const std::vector<int> l = s.lidars();
    return l.empty() ? -1 : l[0];
}

int default_lidar_imu(const BagScan& s, int lidar) {
    if (lidar < 0) return -1;
    const std::string& topic = s.topics[(size_t)lidar].topic;
    const std::string stem = topic.substr(0, topic.rfind('/') + 1);
    int best = -1, local = -1;
    auto faster = [&](int a, int b) {
        return b < 0 || s.topics[(size_t)a].timing.rate_hz > s.topics[(size_t)b].timing.rate_hz;
    };
    for (int i : s.imus()) {
        if (faster(i, best)) best = i;
        if (stem.size() > 1 && s.topics[(size_t)i].topic.compare(0, stem.size(), stem) == 0 && faster(i, local))
            local = i;
    }
    return local >= 0 ? local : best;
}

int BagScan::topic(const std::string& name) const {
    for (size_t i = 0; i < topics.size(); i++)
        if (topics[i].topic == name) return (int)i;
    return -1;
}

int default_imu(const BagScan& s) {
    auto fastest = [&](const std::vector<int>& from, Role role) {
        int best = -1;
        for (int i : from)
            if (s.topics[(size_t)i].role == role &&
                (best < 0 || s.topics[(size_t)i].timing.rate_hz > s.topics[(size_t)best].timing.rate_hz))
                best = i;
        return best;
    };
    int best = fastest(s.imus(), Role::Imu);
    if (best < 0) best = fastest(s.attitudes(), Role::Odometry);
    if (best < 0) best = fastest(s.attitudes(), Role::Pose);
    return best;
}

bool imu_role(const BagScan& s, int i) {
    if (i < 0 || i >= (int)s.topics.size()) return false;
    const Role r = s.topics[(size_t)i].role;
    return r == Role::Imu || r == Role::Odometry || r == Role::Pose;
}

bool scan_bag(Bag& bag, BagScan& out, std::string& error, const ScanOptions& opt) {
    out = BagScan();
    out.info = bag.info();
    const std::vector<Connection>& conns = bag.connections();
    out.topics.resize(conns.size());
    std::vector<bool> want(conns.size(), false);
    for (size_t i = 0; i < conns.size(); i++) {
        TopicScan& t = out.topics[i];
        t.conn = (uint32_t)i;
        t.topic = conns[i].topic;
        t.type = conns[i].type;
        t.role = classify(conns[i]);
        t.messages = conns[i].count;
        if (conns[i].serialization == Serialization::Other) continue;
        want[i] = t.role != Role::Other && t.role != Role::Depth &&
                  (t.role != Role::Lidar || lidar_type(t.type));
    }

    std::vector<std::vector<Raw>> raw(conns.size());
    std::vector<std::vector<MessageRef>> refs(conns.size());
    std::vector<bool> info_read(conns.size(), false);
    std::map<uint32_t, CameraInfoMsg> infos;
    struct ImuRaw {
        ImuMsg m;
        int64_t rec;
    };
    std::vector<std::vector<ImuRaw>> imu_raw(conns.size());
    std::vector<std::vector<GpsSample>> gps_raw(conns.size());
    std::vector<std::vector<int64_t>> gps_rec(conns.size());
    std::map<std::pair<std::string, std::string>, TfEdge> edges;
    std::vector<uint64_t> bad(conns.size(), 0);
    std::vector<LidarLayout> layouts(conns.size());
    std::vector<int> lidar_seen(conns.size(), 0);

    ReadOptions ro;
    ro.threads = opt.threads;
    ro.cancel = opt.cancel;
    ro.progress = opt.progress;
    const bool ok = bag.read(want, [&](const Message& msg) {
        const Connection& c = conns[msg.conn];
        TopicScan& t = out.topics[msg.conn];
        switch (t.role) {
            case Role::Camera:
            case Role::Video: {
                Header h;
                if (c.type == "sensor_msgs/msg/Image") {
                    ImageMsg im;
                    if (!decode_image(c, msg.data, msg.size, im)) {
                        bad[msg.conn]++;
                        return true;
                    }
                    h = im.header;
                    if (t.encoding.empty()) {
                        t.encoding = im.encoding;
                        t.width = (int)im.width;
                        t.height = (int)im.height;
                        t.frame_id = h.frame_id;
                        if (!picture_encoding(im.encoding)) t.role = Role::Depth;
                    }
                } else {
                    CompressedImageMsg cm;
                    if (!decode_compressed_image(c, msg.data, msg.size, cm)) {
                        bad[msg.conn]++;
                        return true;
                    }
                    h = cm.header;
                    if (t.encoding.empty()) {
                        t.frame_id = h.frame_id;
                        std::string f = cm.format;
                        for (char& ch : f) ch = (char)std::tolower((unsigned char)ch);
                        const std::string codec = sniff_codec(cm.data, cm.size);
                        t.encoding = codec.empty() ? cm.format : codec;
                        if (f.find("compresseddepth") != std::string::npos) {
                            t.role = Role::Depth;
                        } else if (codec == "jpeg" || codec == "png") {
                            int w = 0, hh = 0, comp = 0;
                            if (stbi_info_from_memory(cm.data, (int)cm.size, &w, &hh, &comp)) {
                                t.width = w;
                                t.height = hh;
                            }
                        } else {
                            t.role = Role::Video;
                            t.unreadable = codec.empty() ? format(rmsg::unknown_picture, {cm.format})
                                                         : format(rmsg::video_not_read, {codec});
                        }
                    }
                }
                raw[msg.conn].push_back({h.stamp_ns, msg.log_ns});
                refs[msg.conn].push_back(msg.ref);
                break;
            }
            case Role::CameraInfo: {
                CameraInfoMsg ci;
                if (!decode_camera_info(c, msg.data, msg.size, ci)) {
                    bad[msg.conn]++;
                    return true;
                }
                if (t.frame_id.empty()) t.frame_id = ci.header.frame_id;
                raw[msg.conn].push_back({ci.header.stamp_ns, msg.log_ns});
                // The first that states a focal: some drivers publish zeros until calibrated.
                if (!info_read[msg.conn] || (infos[msg.conn].k[0] <= 0 && ci.k[0] > 0)) {
                    infos[msg.conn] = ci;
                    info_read[msg.conn] = true;
                }
                break;
            }
            case Role::Imu: {
                ImuRaw r;
                if (!decode_imu(c, msg.data, msg.size, r.m)) {
                    bad[msg.conn]++;
                    return true;
                }
                if (t.frame_id.empty()) t.frame_id = r.m.header.frame_id;
                r.rec = msg.log_ns;
                raw[msg.conn].push_back({r.m.header.stamp_ns, msg.log_ns});
                imu_raw[msg.conn].push_back(r);
                break;
            }
            case Role::Gps: {
                NavSatFixMsg g;
                if (!decode_navsatfix(c, msg.data, msg.size, g)) {
                    bad[msg.conn]++;
                    return true;
                }
                if (t.frame_id.empty()) t.frame_id = g.header.frame_id;
                raw[msg.conn].push_back({g.header.stamp_ns, msg.log_ns});
                GpsSample s;
                s.lat = g.lat;
                s.lon = g.lon;
                s.alt = g.alt;
                s.has_alt = std::isfinite(g.alt);
                s.status = g.status;
                gps_raw[msg.conn].push_back(s);
                break;
            }
            case Role::Lidar: {
                Header h;
                uint32_t points = 0;
                if (!decode_lidar_head(c, msg.data, msg.size, h, points)) {
                    bad[msg.conn]++;
                    return true;
                }
                if (t.frame_id.empty()) t.frame_id = h.frame_id;
                // The first sweeps say what the points carry, but for the empty
                // ones: a drone's LiDAR sees nothing until it has left the ground.
                if (lidar_seen[msg.conn] < 5 && (!t.lidar_timed || t.lidar_points < 64)) {
                    LidarSweep sw;
                    const bool read = decode_lidar(c, msg.data, msg.size, 0.1, layouts[msg.conn], sw);
                    if (!read || sw.points.size() >= 64) lidar_seen[msg.conn]++;
                    if (read) {
                        t.lidar_points = std::max(t.lidar_points, (uint32_t)sw.points.size());
                        t.lidar_timed = t.lidar_timed || sw.timed;
                        t.lidar_fields = layouts[msg.conn].fields;
                    }
                }
                raw[msg.conn].push_back({h.stamp_ns, msg.log_ns});
                refs[msg.conn].push_back(msg.ref);
                break;
            }
            case Role::Odometry:
            case Role::Pose: {
                PoseMsg p;
                if (!decode_pose(c, msg.data, msg.size, p)) {
                    bad[msg.conn]++;
                    return true;
                }
                if (t.frame_id.empty()) t.frame_id = p.header.frame_id;
                raw[msg.conn].push_back({p.header.stamp_ns, msg.log_ns});
                PoseSample s;
                std::copy(p.p, p.p + 3, s.p);
                std::copy(p.q, p.q + 4, s.q);
                t.poses.push_back(s);
                break;
            }
            case Role::Tf:
            case Role::TfStatic: {
                std::vector<PoseMsg> tfs;
                if (!decode_tf(c, msg.data, msg.size, tfs)) {
                    bad[msg.conn]++;
                    return true;
                }
                raw[msg.conn].push_back({tfs.empty() ? 0 : tfs[0].header.stamp_ns, msg.log_ns});
                for (const PoseMsg& p : tfs) {
                    TfEdge e;
                    e.parent = strip_slash(p.header.frame_id);
                    e.child = strip_slash(p.child);
                    quat_to_R(p.q, e.transform.R);
                    std::copy(p.p, p.p + 3, e.transform.t);
                    auto key = std::make_pair(e.parent, e.child);
                    auto it = edges.find(key);
                    if (it == edges.end()) {
                        edges[key] = e;
                    } else if (t.role == Role::TfStatic) {
                        it->second.transform = e.transform;   // a later static wins
                        it->second.fixed = true;
                    } else if (!same_transform(it->second.transform, e.transform)) {
                        it->second.fixed = false;
                    }
                }
                break;
            }
            default: break;
        }
        return true;
    }, error, ro);
    if (!ok) return false;

    for (size_t i = 0; i < conns.size(); i++) {
        TopicScan& t = out.topics[i];
        if (bad[i]) out.notes.push_back(format(rmsg::note_malformed, {t.topic, (long long)bad[i]}));
        if (raw[i].empty()) continue;
        std::vector<uint8_t> keep;
        settle(raw[i], t.timing, t.stamps, &keep);
        if (t.role == Role::Camera || t.role == Role::Video || t.role == Role::Lidar) {
            t.keep = keep;
            for (size_t k = 0; k < keep.size() && k < refs[i].size(); k++)
                if (keep[k]) t.refs.push_back(refs[i][k]);
        }
        const TopicTiming& tm = t.timing;
        const bool sensor = t.role == Role::Camera || t.role == Role::Imu || t.role == Role::Gps;
        if (sensor && tm.duplicates)
            out.notes.push_back(format(rmsg::note_duplicates, {t.topic, (long long)tm.duplicates}));
        if (sensor && tm.record_time) out.notes.push_back(format(rmsg::note_unset, {t.topic}));
        if (sensor && tm.strays)
            out.notes.push_back(format(rmsg::note_strays, {t.topic, (long long)tm.strays}));
        if (sensor && tm.reordered)
            out.notes.push_back(format(rmsg::note_reordered, {t.topic, (long long)tm.reordered}));
        if (sensor && std::fabs(tm.drift_s) > 0.1)
            out.notes.push_back(format(rmsg::note_drift, {t.topic, num(tm.drift_s, 2)}));
        if (sensor && tm.rate_hz > 0 && tm.max_gap_s > std::max(1.0, 10.0 / tm.rate_hz))
            out.notes.push_back(format(rmsg::note_gap, {t.topic, num(tm.max_gap_s, 1)}));

        if (t.role == Role::Imu) {
            std::vector<ImuSample> s;
            std::vector<double> norms;
            size_t gyro = 0, accel = 0, orient = 0, n = 0;
            for (size_t k = 0; k < imu_raw[i].size(); k++) {
                if (!keep[k]) continue;
                const ImuMsg& m = imu_raw[i][k].m;
                ImuSample x;
                x.ns = t.stamps[n++];
                for (int a = 0; a < 3; a++) {
                    x.gyro[a] = (float)m.gyro[a];
                    x.accel[a] = (float)m.accel[a];
                }
                const double qn = std::sqrt(m.q[0] * m.q[0] + m.q[1] * m.q[1] + m.q[2] * m.q[2] + m.q[3] * m.q[3]);
                if (m.q_cov0 != -1 && std::fabs(qn - 1) < 0.01) {
                    orient++;
                    for (int a = 0; a < 4; a++) x.q[a] = (float)(m.q[a] / qn);
                }
                if (m.gyro_cov0 != -1 && (m.gyro[0] != 0 || m.gyro[1] != 0 || m.gyro[2] != 0)) gyro++;
                if (m.accel_cov0 != -1) {
                    const double an = std::sqrt(m.accel[0] * m.accel[0] + m.accel[1] * m.accel[1] +
                                                m.accel[2] * m.accel[2]);
                    if (an > 0) {
                        accel++;
                        if ((k & 7) == 0) norms.push_back(an);
                    }
                }
                s.push_back(x);
            }
            const double norm = median_d(norms);
            t.has_gyro = gyro * 2 > s.size();
            t.has_orientation = orient * 2 > s.size();
            // Specific force: about g at rest, several g on a racing drone. Below
            // 4.5 m/s^2 it cannot be m/s^2 for long, so it is g.
            t.has_accel = accel * 2 > s.size() && norm > 0.3;
            t.imu_in_g = t.has_accel && norm < 4.5;
            if (t.imu_in_g) {
                for (ImuSample& x : s)
                    for (float& a : x.accel) a *= 9.80665f;
                out.notes.push_back(format(rmsg::note_imu_g, {t.topic}));
            }
            if (!t.has_gyro) out.notes.push_back(format(rmsg::note_imu_no_gyro, {t.topic}));
            if (!t.has_accel)
                out.notes.push_back(format(rmsg::note_imu_no_accel, {t.topic, num(norm, 2)}));
            if (t.has_gyro && t.timing.rate_hz > 0 && t.timing.rate_hz < 100)
                out.notes.push_back(format(rmsg::note_imu_slow, {t.topic, num(t.timing.rate_hz, 0)}));
            std::stable_sort(s.begin(), s.end(), [](const ImuSample& a, const ImuSample& b) { return a.ns < b.ns; });
            t.imu = std::move(s);
        } else if (t.role == Role::Gps) {
            size_t n = 0;
            for (size_t k = 0; k < gps_raw[i].size(); k++) {
                if (!keep[k]) continue;
                GpsSample g = gps_raw[i][k];
                g.ns = t.stamps[n++];
                if (std::isfinite(g.lat) && std::isfinite(g.lon) && !(g.lat == 0 && g.lon == 0)) t.gps.push_back(g);
            }
            std::stable_sort(t.gps.begin(), t.gps.end(), [](const GpsSample& a, const GpsSample& b) { return a.ns < b.ns; });
        } else if (t.role == Role::Odometry || t.role == Role::Pose) {
            std::vector<PoseSample> kept;
            for (size_t k = 0, n = 0; k < t.poses.size(); k++)
                if (keep[k]) {
                    kept.push_back(t.poses[k]);
                    kept.back().ns = t.stamps[n++];
                }
            t.poses = std::move(kept);
        }
    }
    for (size_t i = 0; i < conns.size(); i++) {
        TopicScan& t = out.topics[i];
        if (t.role == Role::Lidar && t.lidar_points == 0)
            out.notes.push_back(format(rmsg::note_lidar_unread, {t.topic}));
        if (t.role == Role::Video && !t.unreadable.empty())
            out.notes.push_back(format(rmsg::note_unreadable, {t.topic, t.unreadable}));
    }
    for (auto& [key, e] : edges) out.tf.push_back(e);

    // Each camera's calibration, and whether it looks like a picture of the scene.
    static const char* kDrawn[] = {"viz", "debug", "overlay", "annotat", "detect", "yolo",
                                   "marker", "segment", "mask", "label", "depth", "disparity"};
    for (TopicScan& t : out.topics) {
        if (t.role != Role::Camera) continue;
        std::string low = t.topic;
        for (char& ch : low) ch = (char)std::tolower((unsigned char)ch);
        for (const char* w : kDrawn) t.suggested = t.suggested && low.find(w) == std::string::npos;
        t.info = find_info(out, t);
        if (t.info < 0) continue;
        auto it = infos.find((uint32_t)t.info);
        if (it == infos.end()) continue;
        calibrate(t, it->second);
        if (!t.calib.valid) out.notes.push_back(format(rmsg::note_calib_unused, {t.topic, t.calib.problem}));
    }

    // Cameras stamped together: one instant, a rig's frame.
    int next_group = 0;
    for (const std::vector<int>& g : rig_groups(out, out.cameras())) {
        if (g.size() < 2) continue;
        for (int c : g) out.topics[(size_t)c].sync_group = next_group;
        next_group++;
    }

    for (const std::string& n : out.info.notes) out.notes.insert(out.notes.begin(), n);
    return true;
}

bool tf_between(const BagScan& s, const std::string& a_in, const std::string& b_in, Transform& out) {
    const std::string a = strip_slash(a_in), b = strip_slash(b_in);
    if (a.empty() || b.empty()) return false;
    // Breadth-first from b; T maps b's coordinates into each frame reached.
    std::map<std::string, Transform> reached;
    reached[b] = Transform();
    std::vector<std::string> todo{b};
    while (!todo.empty()) {
        const std::string f = todo.back();
        todo.pop_back();
        if (f == a) {
            out = reached[f];
            return true;
        }
        const Transform here = reached[f];
        for (const TfEdge& e : s.tf) {
            if (!e.fixed) continue;
            if (e.child == f && !reached.count(e.parent)) {
                reached[e.parent] = compose(e.transform, here);
                todo.insert(todo.begin(), e.parent);
            } else if (e.parent == f && !reached.count(e.child)) {
                reached[e.child] = compose(inverse(e.transform), here);
                todo.insert(todo.begin(), e.child);
            }
        }
    }
    return false;
}

double clock_shift_s(const BagScan& s, int camera, int imu) {
    if (camera < 0 || imu < 0) return 0;
    const TopicTiming& c = s.topics[(size_t)camera].timing;
    const TopicTiming& i = s.topics[(size_t)imu].timing;
    const double d = (double)(c.offset_ns - i.offset_ns) * 1e-9;
    return std::fabs(d) > std::max(kSameClockS, 4 * (c.jitter_s + i.jitter_s)) ? d : 0.0;
}

sfm::Telemetry bag_telemetry(const BagScan& s, int camera, int imu, int gps,
                             std::vector<std::string>* notes, const std::vector<int64_t>* by_stem) {
    sfm::Telemetry out;
    out.carrier = sfm::TelemetryCarrier::SensorLog;
    if (camera < 0 || camera >= (int)s.topics.size()) return out;
    const TopicScan& cam = s.topics[(size_t)camera];
    const std::vector<int64_t>& stamps = by_stem ? *by_stem : cam.stamps;
    if (stamps.empty()) return out;
    out.camera = cam.topic;
    const int64_t t0 = stamps.front();
    out.video_fps = cam.timing.rate_hz;
    out.frame_times.reserve(stamps.size());
    for (int64_t st : stamps) out.frame_times.push_back((double)(st - t0) * 1e-9);
    const double span = (double)(*std::max_element(stamps.begin(), stamps.end()) - t0) * 1e-9;
    out.video_duration = span + (out.video_fps > 0 ? 1.0 / out.video_fps : 0.0);
    // UTC: the stamp where it agrees with the record time (or that is unset),
    // else the record time, which a host keeps on its wall clock.
    const int64_t rec0 = t0 - cam.timing.offset_ns;
    const bool agree = std::llabs(cam.timing.offset_ns) < 3600 * kSec;
    out.video_unix_start = t0 >= kUtcFloor && (agree || rec0 < kUtcFloor) ? (double)t0 * 1e-9
                           : rec0 >= kUtcFloor                            ? (double)rec0 * 1e-9
                                                                          : 0.0;
    const double margin = 2.0;
    auto in_span = [&](double t) { return t >= -margin && t <= span + margin; };
    if (imu >= 0 && imu < (int)s.topics.size()) {
        const TopicScan& it = s.topics[(size_t)imu];
        const double shift = clock_shift_s(s, camera, imu);
        const int64_t shift_ns = (int64_t)std::llround(shift * 1e9);
        if (shift != 0 && notes)
            notes->push_back(format(rmsg::note_clock_shift, {it.topic, cam.topic, num(shift, 3)}));
        for (const ImuSample& x : it.imu) {
            const double t = (double)(x.ns + shift_ns - t0) * 1e-9;
            if (!in_span(t)) continue;
            if (it.has_gyro) out.gyro.push_back({t, x.gyro[0], x.gyro[1], x.gyro[2]});
            if (it.has_accel) out.accel.push_back({t, x.accel[0], x.accel[1], x.accel[2]});
            if (it.has_orientation) out.orientation.push_back({t, x.q[3], x.q[0], x.q[1], x.q[2]});
        }
        // Odometry or a pose in the IMU's place: its orientation, the child
        // frame's in a z-up (REP 103) world, as an attitude with no gyro, and
        // its position (metres, REP 103) where it moves.
        const bool attitude = it.role == Role::Odometry || it.role == Role::Pose;
        double moved = 0;
        for (const PoseSample& x : it.poses) {
            const double t = (double)(x.ns + shift_ns - t0) * 1e-9;
            if (!attitude || !in_span(t)) continue;
            out.orientation.push_back({t, x.q[3], x.q[0], x.q[1], x.q[2]});
            out.position.push_back({t, x.p[0], x.p[1], x.p[2]});
            const sfm::TelemetryVec& a = out.position.front();
            moved = std::max(moved, std::hypot(x.p[0] - a.x, x.p[1] - a.y, x.p[2] - a.z));
        }
        if (moved < 0.01) out.position.clear();
        if (attitude) {
            out.attitude_sense = 1;
            out.attitude_world_up[2] = 1;
        }
        const int64_t first_ns = attitude ? (it.poses.empty() ? 0 : it.poses.front().ns)
                                          : (it.imu.empty() ? 0 : it.imu.front().ns);
        const int64_t last_ns = attitude ? (it.poses.empty() ? 0 : it.poses.back().ns)
                                         : (it.imu.empty() ? 0 : it.imu.back().ns);
        if ((attitude ? !it.poses.empty() : !it.imu.empty()) && notes) {
            const double a = (double)(first_ns + shift_ns - t0) * 1e-9;
            const double b = (double)(last_ns + shift_ns - t0) * 1e-9;
            const double cover = span > 0 ? (std::min(b, span) - std::max(a, 0.0)) / span : 1.0;
            if (cover < 0.95)
                notes->push_back(format(rmsg::note_imu_cover,
                                        {it.topic, cam.topic, (long long)std::lround(100 * std::max(0.0, cover))}));
        }
        const char* what = !attitude ? "IMU " : out.position.empty() ? "attitude from " : "attitude and position from ";
        out.notes.push_back(what + it.topic + (it.imu_in_g ? " (g scaled to m/s^2)" : ""));
        if (shift != 0) out.notes.push_back("IMU clock moved by " + num(shift, 3) + " s via record time");
    }
    if (gps >= 0 && gps < (int)s.topics.size()) {
        const TopicScan& gt = s.topics[(size_t)gps];
        const int64_t shift_ns = (int64_t)std::llround(clock_shift_s(s, camera, gps) * 1e9);
        for (const GpsSample& g : gt.gps) {
            sfm::TelemetryGps o;
            o.t = (double)(g.ns + shift_ns - t0) * 1e-9;
            if (!in_span(o.t)) continue;
            o.unix_time = g.ns >= kUtcFloor ? (double)g.ns * 1e-9 : 0.0;
            o.lat = g.lat;
            o.lon = g.lon;
            o.alt = g.alt;
            o.has_alt = g.has_alt;
            o.fix = g.status >= 0;
            out.gps.push_back(o);
        }
        out.notes.push_back("GNSS " + gt.topic);
    }
    return out;
}

bool frame_message(const Connection& c, const uint8_t* data, size_t n) {
    if (c.type == "sensor_msgs/msg/Image") {
        ImageMsg im;
        return decode_image(c, data, n, im);
    }
    CompressedImageMsg cm;
    return decode_compressed_image(c, data, n, cm);
}

bool bag_lens(const TopicScan& t, sfm::LensCalibration& out) { return bag_lens(t.calib, out); }

bool bag_lens(const Calibration& c, sfm::LensCalibration& out) {
    out = sfm::LensCalibration();
    if (!c.valid || c.params.size() < 4) return false;
    out.track = -1;
    out.width = c.width;
    out.height = c.height;
    out.fx = c.params[0];
    out.fy = c.params[1];
    out.cx = c.params[2];
    out.cy = c.params[3];
    auto p = [&](size_t i) { return i < c.params.size() ? c.params[i] : 0.0; };
    if (c.model == "OPENCV_FISHEYE") {
        out.form = sfm::LensForm::ThetaPoly;
        for (int k = 0; k < 4; k++) out.k[k] = p(4 + (size_t)k);
    } else {
        out.form = sfm::LensForm::OpenCV;
        out.k[0] = p(4);
        out.k[1] = p(5);
        out.p1 = p(6);
        out.p2 = p(7);
        out.k[2] = p(8);
        out.den[0] = p(9);
        out.den[1] = p(10);
        out.den[2] = p(11);
    }
    out.lens = c.ros_model.empty() ? "ros" : c.ros_model;
    return true;
}

std::vector<std::string> topic_folders(const BagScan& s, const std::vector<int>& topics) {
    static const std::set<std::string> kTail = {
        "image_raw", "image_rect", "image_color", "image_mono", "image_rect_color", "image_rect_mono",
        "compressed", "image", "image_compressed", "image_rect_compressed", "image_raw_compressed",
        "raw", "theora", "data"};
    std::vector<std::string> out;
    std::set<std::string> used;
    for (int i : topics) {
        std::vector<std::string> parts;
        std::string cur;
        for (char ch : s.topics[(size_t)i].topic + "/") {
            if (ch != '/') {
                cur += ch;
                continue;
            }
            if (!cur.empty()) parts.push_back(cur);
            cur.clear();
        }
        while (parts.size() > 1 && kTail.count(parts.back())) parts.pop_back();
        std::string name;
        for (const std::string& p : parts) name += (name.empty() ? "" : "_") + p;
        for (char& ch : name)
            if (!std::isalnum((unsigned char)ch) && ch != '_' && ch != '-' && ch != '.') ch = '_';
        if (name.empty() || name[0] == '.') name = "camera" + name;
        std::string unique = name;
        for (int k = 2; used.count(unique); k++) unique = name + "_" + std::to_string(k);
        used.insert(unique);
        out.push_back(unique);
    }
    return out;
}

std::vector<int64_t> match_frames(const TopicScan& ref, const TopicScan& other, int64_t tol_ns) {
    std::vector<std::pair<int64_t, int64_t>> sorted;   // stamp, index
    sorted.reserve(other.stamps.size());
    for (size_t j = 0; j < other.stamps.size(); j++) sorted.push_back({other.stamps[j], (int64_t)j});
    std::sort(sorted.begin(), sorted.end());
    std::vector<int64_t> out(ref.stamps.size(), -1);
    std::vector<bool> taken(other.stamps.size(), false);
    for (size_t i = 0; i < ref.stamps.size(); i++) {
        const int64_t s = ref.stamps[i];
        auto it = std::lower_bound(sorted.begin(), sorted.end(), std::make_pair(s, INT64_MIN));
        int64_t best = -1, best_d = tol_ns + 1;
        for (auto c : {it, it == sorted.begin() ? it : it - 1}) {
            if (c == sorted.end()) continue;
            const int64_t d = std::llabs(c->first - s);
            if (d < best_d && !taken[(size_t)c->second]) best = c->second, best_d = d;
        }
        if (best >= 0) {
            out[i] = best;
            taken[(size_t)best] = true;
        }
    }
    return out;
}

std::vector<int64_t> rig_match(const TopicScan& ref, const TopicScan& other, int64_t& offset_ns) {
    offset_ns = 0;
    const double rate = ref.timing.rate_hz > 0 ? ref.timing.rate_hz : 30.0;
    const int64_t reach = std::min<int64_t>(40000000, (int64_t)(0.5e9 / rate));
    const std::vector<int64_t> nearest = match_frames(ref, other, reach);
    std::vector<int64_t> diff;
    for (size_t i = 0; i < nearest.size(); i++)
        if (nearest[i] >= 0) diff.push_back(other.stamps[(size_t)nearest[i]] - ref.stamps[i]);
    if (diff.empty()) return std::vector<int64_t>(ref.stamps.size(), -1);
    offset_ns = median_i64(diff);
    TopicScan shifted;
    shifted.stamps = ref.stamps;
    for (int64_t& t : shifted.stamps) t += offset_ns;
    return match_frames(shifted, other, std::min<int64_t>(3000000, (int64_t)(0.25e9 / rate)));
}

std::string scan_report(const BagScan& s) {
    std::string o;
    const BagInfo& b = s.info;
    const char* fmt_name = b.format == Format::Ros1 ? "ROS 1 bag" : b.format == Format::Mcap ? "MCAP" : "rosbag2 sqlite3";
    o += format(rmsg::report_head, {std::string(fmt_name), b.compression, (long long)b.files.size(),
                                    num((double)b.bytes / 1e9, 2), num((double)(b.end_ns - b.start_ns) * 1e-9, 1),
                                    (long long)b.messages});
    o += "\n\n";
    char line[512];
    std::snprintf(line, sizeof line, "  %-44s %-11s %8s %9s  %s\n", rmsg::col_topic.get(), rmsg::col_role.get(),
                  rmsg::col_count.get(), rmsg::col_rate.get(), rmsg::col_about.get());
    o += line;
    for (const TopicScan& t : s.topics) {
        std::string about;
        if (t.role == Role::Camera || t.role == Role::Video || t.role == Role::Depth) {
            about = t.unreadable.empty() ? t.encoding : std::string();
            if (t.width > 0) about += " " + std::to_string(t.width) + "x" + std::to_string(t.height);
            if (t.calib.valid) about += ", " + t.calib.model;
            if (t.sync_group >= 0) about += ", sync " + std::to_string(t.sync_group);
            if (!t.unreadable.empty()) about += (about.empty() ? "" : ", ") + t.unreadable;
        } else if (t.role == Role::Imu) {
            about = std::string(t.has_gyro ? " gyro" : "") + (t.has_accel ? " accel" : "") +
                    (t.has_orientation ? " orientation" : "") + (t.imu_in_g ? " (g)" : "");
            if (!about.empty()) about.erase(0, 1);
        } else if (t.role == Role::Lidar) {
            about = t.lidar_points == 0 ? std::string(rmsg::lidar_unread.get())
                                        : format(t.lidar_timed ? rmsg::lidar_about_timed : rmsg::lidar_about,
                                                 {(long long)t.lidar_points});
        }
        if (!t.frame_id.empty() && t.role != Role::Other) about += (about.empty() ? "" : ", ") + std::string("frame ") + t.frame_id;
        const uint64_t n = t.timing.kept ? t.timing.kept : t.messages;
        std::snprintf(line, sizeof line, "  %-44s %-11s %8llu %9s  %s\n", t.topic.c_str(), role_name(t.role),
                      (unsigned long long)n, t.timing.rate_hz > 0 ? num(t.timing.rate_hz, 1).c_str() : "-",
                      about.c_str());
        o += line;
    }
    // What extraction takes when nobody says.
    std::string cams;
    for (int c : s.cameras())
        if (s.topics[(size_t)c].suggested) cams += (cams.empty() ? "" : ", ") + s.topics[(size_t)c].topic;
    const int imu = default_imu(s);
    o += "\n" + format(rmsg::report_default, {cams.empty() ? std::string("-") : cams,
                                              imu >= 0 ? s.topics[(size_t)imu].topic : std::string("-")}) + "\n";
    // The clocks: each sensor's stamp against the bag's record time.
    o += "\n" + std::string(rmsg::report_clocks.get()) + "\n";
    for (const TopicScan& t : s.topics) {
        if (t.role != Role::Camera && t.role != Role::Imu && t.role != Role::Gps) continue;
        if (t.stamps.empty()) continue;
        std::snprintf(line, sizeof line, "  %-44s %+.3f s  +-%.4f s%s\n", t.topic.c_str(), (double)t.timing.offset_ns * 1e-9,
                      t.timing.jitter_s, t.timing.record_time ? "  (record time)" : "");
        o += line;
    }
    if (!s.tf.empty()) {
        o += "\n" + std::string(rmsg::report_tf.get()) + "\n";
        for (const TfEdge& e : s.tf) {
            if (!e.fixed) continue;
            std::snprintf(line, sizeof line, "  %s -> %s  t %.4f %.4f %.4f\n", e.parent.c_str(), e.child.c_str(),
                          e.transform.t[0], e.transform.t[1], e.transform.t[2]);
            o += line;
        }
    }
    if (!s.notes.empty()) {
        o += "\n" + std::string(rmsg::report_notes.get()) + "\n";
        for (const std::string& n : s.notes) o += "  - " + n + "\n";
    }
    return o;
}

bool triggered_with(const TopicScan& ref, const TopicScan& other) {
    if (!(ref.timing.rate_hz > 0) || std::fabs(ref.timing.rate_hz - other.timing.rate_hz) > 0.05 * ref.timing.rate_hz)
        return false;
    // One camera published twice (a drawn overlay of it) is not a rig;
    // a frame_id alone proves nothing, drivers copy one into both eyes.
    if (ref.frame_id == other.frame_id && (!ref.suggested || !other.suggested)) return false;
    int64_t offset = 0;
    const std::vector<int64_t> m = rig_match(ref, other, offset);
    const size_t paired = (size_t)std::count_if(m.begin(), m.end(), [](int64_t v) { return v >= 0; });
    return std::llabs(offset) <= kRigSkewNs && paired * 4 >= 3 * std::min(ref.stamps.size(), other.stamps.size());
}

std::vector<std::vector<int>> rig_groups(const BagScan& s, std::vector<int> cams) {
    std::sort(cams.begin(), cams.end(), [&](int a, int b) { return s.topics[(size_t)a].topic < s.topics[(size_t)b].topic; });
    std::vector<std::vector<int>> out;
    std::vector<uint8_t> taken(cams.size(), 0);
    for (size_t i = 0; i < cams.size(); i++) {
        if (taken[i]) continue;
        out.push_back({cams[i]});
        for (size_t j = i + 1; j < cams.size(); j++)
            if (!taken[j] && triggered_with(s.topics[(size_t)cams[i]], s.topics[(size_t)cams[j]])) {
                out.back().push_back(cams[j]);
                taken[j] = 1;
            }
    }
    return out;
}

std::string cli_model_name(const std::string& colmap) {
    // The --camera-model spelling: OPENCV_FISHEYE is opencv-fisheye.
    std::string out;
    for (char ch : colmap) out += ch == '_' ? '-' : (char)std::tolower((unsigned char)ch);
    return out;
}

bool fisheye_by_name(const TopicScan& t) {
    std::string n = t.topic + " " + t.frame_id;
    for (char& ch : n) ch = (char)std::tolower((unsigned char)ch);
    auto has = [&](const char* w) { return n.find(w) != std::string::npos; };
    if (has("undistort") || has("rectif") || has("image_rect") || has("_rect") || has("pinhole")) return false;
    return has("fisheye") || has("fish_eye") || has("fish-eye") || has("t265") || has("kannala") ||
           has("equidistant");
}

bool equirect_by_name(const TopicScan& t) {
    if (t.width <= 0 || t.height <= 0 || std::fabs((double)t.width / t.height - 2.0) > 0.02) return false;
    std::string n = t.topic + " " + t.frame_id;
    for (char& ch : n) ch = (char)std::tolower((unsigned char)ch);
    auto has = [&](const char* w) { return n.find(w) != std::string::npos; };
    // A 360 camera's driver also publishes its two raw lenses side by side, 2:1 too.
    if (has("fisheye") || has("dual") || has("raw_lens")) return false;
    return has("equirect") || has("panoram") || has("spheric") || has("360") || has("theta");
}

std::string topic_lens_model(const TopicScan& t, bool calibration) {
    if (calibration && t.calib.valid) return cli_model_name(t.calib.model);
    if (fisheye_by_name(t)) return "opencv-fisheye";
    return equirect_by_name(t) ? "equirectangular" : std::string();
}

bool choose(const BagScan& s, const std::vector<std::string>& topics, const std::string& imu,
            const std::string& gps, bool rig, Choice& out, std::string& error) {
    out = Choice();
    std::vector<int>& chosen = out.topics;
    if (topics.empty()) {
        for (int c : s.cameras())
            if (s.topics[(size_t)c].suggested) chosen.push_back(c);
        if (chosen.empty()) chosen = s.cameras();
    } else {
        for (const std::string& name : topics) {
            const int i = s.topic(name);
            if (i < 0) {
                error = format(rmsg::err_no_topic, {name});
                return false;
            }
            const TopicScan& t = s.topics[(size_t)i];
            if (t.role != Role::Camera || !t.unreadable.empty() || t.stamps.empty()) {
                error = format(rmsg::err_not_camera, {name, t.unreadable.empty() ? std::string(role_name(t.role)) : t.unreadable});
                return false;
            }
            if (std::find(chosen.begin(), chosen.end(), i) == chosen.end()) chosen.push_back(i);
        }
        std::sort(chosen.begin(), chosen.end(),
                  [&](int a, int b) { return s.topics[(size_t)a].topic < s.topics[(size_t)b].topic; });
    }
    if (chosen.empty()) {
        error = rmsg::err_no_camera.get();
        return false;
    }
    auto pick = [&](const std::string& want, Role role, int fallback, int& to) {
        if (want == "none") to = -1;
        else if (want.empty() || want == "auto") to = fallback;
        else {
            to = s.topic(want);
            if (to < 0 || (role == Role::Imu ? !imu_role(s, to) : s.topics[(size_t)to].role != role)) {
                error = format(rmsg::err_not_sensor, {want, role_name(role)});
                return false;
            }
        }
        return true;
    };
    int first_gps = -1;
    for (size_t i = 0; i < s.topics.size() && first_gps < 0; i++)
        if (s.topics[i].role == Role::Gps && !s.topics[i].gps.empty()) first_gps = (int)i;
    if (!pick(imu, Role::Imu, default_imu(s), out.imu)) return false;
    if (!pick(gps, Role::Gps, first_gps, out.gps)) return false;
    out.folders = topic_folders(s, chosen);
    // Groups: cameras triggered together, when the rig is wanted.
    if (rig) out.groups = rig_groups(s, chosen);
    else
        for (int c : chosen) out.groups.push_back({c});
    return true;
}

}  // namespace spirula::rosbag
