#include "app/BagLidar.h"

#include "app/LidarDataset.h"
#include "app/TrackFile.h"

#include "core/BufferedFile.h"
#include "core/Env.h"
#include "core/FileLock.h"
#include "core/FileStamp.h"
#include "data/rosbag/RosLidar.h"
#include "i18n/Message.h"
#include "i18n/catalog/Lidar.h"
#include "sfm/core/Pose.h"
#include "sfm/slam/Trajectory.h"

#include <algorithm>
#include <chrono>
#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <numeric>
#include <optional>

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
        imu = rb::default_lidar_imu(scan, lidar);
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

bool open_bag_lidar(rb::Bag& bag, const rb::BagScan& scan, const BagLidarOptions& opt, const BagLidarSinks& sinks,
                    BagLidarRun& run, std::string& error) {
    run = BagLidarRun();
    run.bag = &bag;
    run.scan = &scan;
    BagLidarPass& out = run.pass;
    auto log = [&](const std::string& s) {
        if (sinks.log) sinks.log(s);
    };
    if (!bag_lidar_topics(scan, opt, out.lidar, out.imu, error)) return false;
    const rb::TopicScan& lt = scan.topics[(size_t)out.lidar];
    out.t0_ns = *std::min_element(lt.stamps.begin(), lt.stamps.end());
    const double length = (double)(*std::max_element(lt.stamps.begin(), lt.stamps.end()) - out.t0_ns) * 1e-9;
    run.period = lt.timing.rate_hz > 0 ? 1.0 / lt.timing.rate_hz : 0.1;
    run.from = std::max(0.0, opt.begin_s);
    run.to = opt.end_s > run.from ? std::min(opt.end_s, length + run.period) : length + run.period;
    const double from = run.from, to = run.to;

    std::vector<sfm::ImuSample>& imu = run.imu;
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
    // SS_LIDAR_NO_LEVEL: submaps keep the tilt the filter left them.
    if (spirula::env("LIDAR_NO_LEVEL")) so.level = false;
    // SS_LIDAR_NO_TF: the bag's transforms are not read, to see the mount found without them.
    if (out.imu >= 0 && !spirula::env("LIDAR_NO_TF")) {
        rb::Transform T;
        const std::string& a = scan.topics[(size_t)out.imu].frame_id;
        // tf's x_lidar = T x_imu is the IMU in the LiDAR's frame.
        if (!a.empty() && !lt.frame_id.empty() && a != lt.frame_id && rb::tf_between(scan, lt.frame_id, a, T)) {
            for (int i = 0; i < 9; i++) so.odometry.R_imu[(size_t)i] = T.R[i];
            so.odometry.p_imu = {T.t[0], T.t[1], T.t[2]};
            so.odometry.turn_sigma = 0.005;
            so.odometry.arm_sigma = 0.01;
            so.mount_given = true;
        }
    }
    log(format(L::slam_reading, {lt.topic, out.imu >= 0 ? scan.topics[(size_t)out.imu].topic
                                                        : std::string(L::slam_no_imu.get())}));

    // Sweeps in stamp order, each fetched by where the scan found it.
    run.order.resize(std::min(lt.stamps.size(), lt.refs.size()));
    std::iota(run.order.begin(), run.order.end(), 0u);
    std::stable_sort(run.order.begin(), run.order.end(),
                     [&](uint32_t x, uint32_t y) { return lt.stamps[x] < lt.stamps[y]; });
    return true;
}

sfm::lidar::SweepSource BagLidarRun::source() const {
    return [this](const sfm::lidar::SweepSink& sink, std::string& err) {
        const rb::TopicScan& lt = scan->topics[(size_t)pass.lidar];
        const rb::Connection& conn = bag->connections()[lt.conn];
        rb::FetchCache cache(256u << 20);
        rb::LidarLayout layout;
        rb::LidarSweep sw;
        std::vector<uint8_t> bytes;
        sfm::lidar::Sweep s;
        for (uint32_t k : order) {
            const double t = (double)(lt.stamps[k] - pass.t0_ns) * 1e-9;
            if (t < from || t > to) continue;
            if (!bag->fetch(lt.refs[k], bytes, err, &cache)) return false;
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
}

namespace {

sfm::lidar::SlamSinks slam_sinks(const BagLidarSinks& sinks) {
    sfm::lidar::SlamSinks ss;
    ss.cancel = sinks.cancel;
    ss.progress = [progress = sinks.progress](int pass, double at, double all) {
        if (progress) progress(pass, all > 0 ? std::min(1.0, std::max(0.0, at / all)) : 0.0);
    };
    return ss;
}

// A panel's view of the sweeps as they are followed alone: begun again
// whenever the track is, as the start is before the pass.
struct SweepView {
    TrackLive& panel;
    const BagLidarRun& run;
    std::unique_ptr<LidarLive> live;

    void operator()(const sfm::lidar::Odometry& odo) {
        const sfm::lidar::Track& tr = odo.track();
        if (tr.sweeps.empty()) return;
        if (!live || tr.sweeps.size() == 1)
            live = std::make_unique<LidarLive>(panel, (int64_t)std::llround((run.to - run.from) / run.period),
                                               1.0 / run.period, !run.imu.empty(), 0);
        const sfm::lidar::SweepState& s = tr.sweeps.back();
        live->map(odo.map(), s.p);
        live->pose((int64_t)tr.sweeps.size() - 1, s.R, s.p);
    }
};

}  // namespace

bool start_bag_lidar(BagLidarRun& run, double least_seconds, const BagLidarSinks& sinks, std::string& error) {
    run.started = false;
    sfm::lidar::SlamSinks ss = slam_sinks(sinks);
    std::unique_ptr<SweepView> view;
    if (sinks.live) {
        view.reset(new SweepView{*sinks.live, run, nullptr});
        ss.start_sweep = [&](const sfm::lidar::Odometry& odo) { (*view)(odo); };
    }
    if (!sfm::lidar::followStart(run.source(), run.imu, run.pass.options, least_seconds, ss, run.start, error))
        return false;
    run.started = true;
    if (spirula::env("LIDAR_RIG_LOG")) {
        const sfm::lidar::OdometryOptions& o = run.start.odometry;
        const sfm::Vec3 turn = sfm::so3Log(o.R_imu);
        std::fprintf(stderr, "lidar start: %.1f s in %.1f s, %zu sweeps; imu turn %.4f %.4f %.4f rad (found %d), arm %.4f %.4f %.4f m, "
                             "lag %.4f s; sigmas %.4f rad %.4f m %.4f s\n",
                     run.start.seconds, run.start.took, run.start.stretch->track().sweeps.size(), turn.x, turn.y, turn.z,
                     run.start.mount_found ? 1 : 0, o.p_imu.x, o.p_imu.y, o.p_imu.z, run.start.lag, o.turn_sigma,
                     o.arm_sigma, o.lag_sigma);
    }
    return true;
}

bool follow_bag_lidar(BagLidarRun& run, const BagRide* ride, const BagLidarSinks& sinks, BagLidarPass& out,
                      std::string& error) {
    auto log = [&](const std::string& s) {
        if (sinks.log) sinks.log(s);
    };
    out = BagLidarPass();
    out.lidar = run.pass.lidar;
    out.imu = run.pass.imu;
    out.t0_ns = run.pass.t0_ns;
    out.imu_shift_s = run.pass.imu_shift_s;
    out.options = run.pass.options;
    sfm::lidar::SlamSinks ss = slam_sinks(sinks);
    // Followed alone, the sweeps themselves are what a panel draws.
    std::unique_ptr<SweepView> view;
    if (ride) {
        ss.rider = ride->rider;
        ss.before_sweep = ride->before;
        ss.after_sweep = ride->after;
        ss.followed = ride->followed;
        ss.closed = ride->closed;
        ss.laid = ride->laid;
    }
    if (sinks.live && !ss.after_sweep) {
        view.reset(new SweepView{*sinks.live, run, nullptr});
        ss.start_sweep = ss.after_sweep = [&](const sfm::lidar::Odometry& odo) { (*view)(odo); };
        ss.closed = [&](const sfm::lidar::Track& tr) {
            if (!view->live) return;
            view->live->settle(tr, [&](int64_t k, sfm::Vec3& c) {
                if (k < 0 || (size_t)k >= tr.sweeps.size()) return false;
                c = tr.sweepP((size_t)k);
                return true;
            });
        };
        ss.laid = [&](const sfm::lidar::Track& tr, size_t k, const float* xyz, const float* inten, size_t n) {
            if (view->live) view->live->lay(tr, k, xyz, inten, n);
        };
    }
    if (!sfm::lidar::runLidarSlam(run.source(), run.imu, run.to - run.from, out.options, ss, out.slam, error,
                                  run.started ? &run.start : nullptr))
        return false;
    // The run was followed with the mount the start found.
    if (run.started) out.options.odometry = run.start.odometry;
    const sfm::lidar::SlamStats& st = out.slam.stats;
    log(format(L::slam_followed, {(long long)st.tracked, (long long)st.sweeps, num(st.path, 1),
                                  num(st.duration, 1), num(st.rms * 100.0, 1)}));
    if (out.imu >= 0) {
        const sfm::Vec3 a = st.arm;
        log(format(out.options.mount_given ? L::slam_mount_given : L::slam_mount_found,
                   {num(st.mount_deg, 1), num(a.x * 100.0, 1), num(a.y * 100.0, 1), num(a.z * 100.0, 1),
                    num(st.lag * 1000.0, 1)}));
    }
    if (st.levelled > 0) log(format(L::slam_levelled, {num(st.levelled * 57.29577951308232, 1)}));
    if (st.loop_moved > 0) log(format(L::slam_loops, {(long long)st.loops, num(st.loop_moved, 2)}));
    if (st.loops_loose > 0) log(format(L::slam_loose, {(long long)st.loops_loose, num(st.loose_by, 1)}));
    if (out.options.dense) log(format(L::slam_cloud, {(long long)st.cloud_points}));
    if (view && view->live)
        view->live->finish(out, [&](int64_t k, sfm::Vec3& c) {
            if (k < 0 || (size_t)k >= out.slam.track.sweeps.size()) return false;
            c = out.slam.track.sweepP((size_t)k);
            return true;
        });
    if (ride && ride->done) ride->done(out);
    return true;
}

bool follow_bag_lidar(rb::Bag& bag, const rb::BagScan& scan, const BagLidarOptions& opt,
                      const BagLidarSinks& sinks, BagLidarPass& out, std::string& error) {
    BagLidarRun run;
    return open_bag_lidar(bag, scan, opt, sinks, run, error) && follow_bag_lidar(run, nullptr, sinks, out, error);
}

// ---------------------------------------------------------------------------
// The pass for a panel
// ---------------------------------------------------------------------------

namespace {

constexpr size_t kLiveCloudCap = 400000;
constexpr size_t kLiveBuildCap = 700000;   // of the cloud's points, laid over the map

double wall_s() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// By how far above or below the sensor: floors dark, what is overhead light.
void shade_height(float above, uint8_t rgb[3]) {
    const float f = std::min(1.0f, std::max(0.0f, (above + 2.5f) / 9.0f));
    const float lo[3] = {70, 96, 132}, mid[3] = {168, 172, 160}, hi[3] = {236, 214, 170};
    for (int a = 0; a < 3; a++) {
        const float v = f < 0.5f ? lo[a] + (mid[a] - lo[a]) * 2.0f * f : mid[a] + (hi[a] - mid[a]) * (2.0f * f - 1.0f);
        rgb[a] = (uint8_t)std::lround(v);
    }
}

}  // namespace

LidarLive::LidarLive(TrackLive& live, int64_t frames, double fps, bool imu, int lenses, int64_t first)
    : live_(live), t_start_(wall_s()), first_(first) {
    live_.reset();
    live_.write([&](std::vector<TrackLiveChunk>& chunks, std::vector<float>&, TrackLiveStatus& s) {
        chunks.resize(1);
        chunks[0].metric = true;
        chunks[0].upright = true;
        s.frames = frames;
        s.fps = fps;
        s.imu = imu;
        s.lenses = lenses;
        s.calibrated = true;
        s.lidar = lenses > 0 ? 2 : 1;
        s.open = 0;
    });
}

void LidarLive::searching(bool on) {
    live_.write([&](std::vector<TrackLiveChunk>&, std::vector<float>&, TrackLiveStatus& s) {
        s.searching = on;
        s.seconds = wall_s() - t_start_;
    });
}

void LidarLive::map(const sfm::lidar::OdometryMap& map, const sfm::Vec3& sensor, const Colour& colour) {
    const size_t n = map.size();
    if (n < seen_) seen_ = 0;
    first_sweep_.resize(map.submaps.size());
    for (size_t i = 0; i < first_sweep_.size(); i++) first_sweep_[i] = (uint32_t)map.submaps[i].first_sweep;
    if (n == seen_) return;
    std::vector<float> xyz;
    std::vector<uint8_t> rgb;
    for (size_t i = seen_; i < n; i++) {
        if (i % stride_) continue;
        const float* q = &map.xyz[i * 3];
        uint8_t c[3];
        if (colour && colour(sfm::Vec3{q[0], q[1], q[2]}, c))
            coloured_ = true;
        else
            shade_height(q[2] - (float)sensor.z, c);
        xyz.insert(xyz.end(), q, q + 3);
        rgb.insert(rgb.end(), c, c + 3);
        local_.insert(local_.end(), &map.local[i * 3], &map.local[i * 3] + 3);
        submap_.push_back(map.submap[i]);
    }
    seen_ = n;
    const bool thin = submap_.size() > kLiveCloudCap;
    live_.write([&](std::vector<TrackLiveChunk>& chunks, std::vector<float>&, TrackLiveStatus&) {
        TrackLiveChunk& c = chunks[0];
        c.cloud.insert(c.cloud.end(), xyz.begin(), xyz.end());
        c.rgb.insert(c.rgb.end(), rgb.begin(), rgb.end());
        if (!thin) return;
        // Over the cap: every other point goes, and half as many are taken from here on.
        size_t w = 0;
        for (size_t i = 0; i < submap_.size(); i += 2, w++) {
            std::copy_n(&c.cloud[i * 3], 3, &c.cloud[w * 3]);
            std::copy_n(&c.rgb[i * 3], 3, &c.rgb[w * 3]);
            std::copy_n(&local_[i * 3], 3, &local_[w * 3]);
            submap_[w] = submap_[i];
        }
        c.cloud.resize(w * 3);
        c.rgb.resize(w * 3);
        local_.resize(w * 3);
        submap_.resize(w);
        c.epoch++;
    });
    if (thin) stride_ *= 2;
}

void LidarLive::pose(int64_t frame, const sfm::Mat3& R, const sfm::Vec3& c) {
    posed_++;
    live_.write([&](std::vector<TrackLiveChunk>& chunks, std::vector<float>&, TrackLiveStatus& s) {
        TrackLiveChunk& ch = chunks[0];
        if (ch.path.empty()) ch.first = frame;
        ch.last = frame;
        ch.path.insert(ch.path.end(), {(float)c.x, (float)c.y, (float)c.z});
        ch.frame.push_back(frame);
        s.frame = frame - first_;
        s.posed = posed_;
        s.seconds = wall_s() - t_start_;
        s.open = 0;
        s.following = true;
        s.searching = false;
        for (int k = 0; k < 9; k++) s.rig[k] = (float)R[(size_t)k];
        s.rig[9] = (float)c.x;
        s.rig[10] = (float)c.y;
        s.rig[11] = (float)c.z;
    });
}

void LidarLive::move(const sfm::lidar::Track& tr, const FinalPose& final_pose, std::vector<TrackLiveChunk>& chunks) {
    TrackLiveChunk& c = chunks[0];
    std::vector<float> path;
    std::vector<int64_t> frame;
    for (int64_t f : c.frame) {
        sfm::Vec3 at;
        if (!final_pose(f, at)) continue;
        path.insert(path.end(), {(float)at.x, (float)at.y, (float)at.z});
        frame.push_back(f);
    }
    c.path.swap(path);
    c.frame.swap(frame);
    // Each point goes where its submap's first sweep ended up.
    for (size_t i = 0; i < submap_.size() && i * 3 + 2 < c.cloud.size(); i++) {
        const size_t k = submap_[i] < first_sweep_.size() ? first_sweep_[submap_[i]] : 0;
        if (k >= tr.sweeps.size()) continue;
        const sfm::Vec3 x = sfm::mul(tr.sweepR(k), sfm::Vec3{local_[i * 3], local_[i * 3 + 1], local_[i * 3 + 2]}) +
                            tr.sweepP(k);
        c.cloud[i * 3] = (float)x.x;
        c.cloud[i * 3 + 1] = (float)x.y;
        c.cloud[i * 3 + 2] = (float)x.z;
    }
    c.epoch++;
    c.closed = true;
    c.upright = tr.upright || !tr.imu;
}

void LidarLive::settle(const sfm::lidar::Track& tr, const FinalPose& final_pose) {
    per_sweep_ = std::max<size_t>(48, kLiveBuildCap / std::max<size_t>(1, tr.sweeps.size()));
    live_.write([&](std::vector<TrackLiveChunk>& chunks, std::vector<float>& live, TrackLiveStatus& s) {
        move(tr, final_pose, chunks);
        TrackLiveChunk& c = chunks[0];
        ghosts_ = c.cloud.size() / 3;
        tint_ = c.rgb;
        for (uint8_t& v : c.rgb) v = (uint8_t)(18 + v * 3 / 10);
        live.clear();
        s.laid = 0;
        s.sweeps = (int64_t)tr.sweeps.size();
        s.searching = false;
        s.seconds = wall_s() - t_start_;
    });
    settled_ = true;
}

void LidarLive::lay(const sfm::lidar::Track& tr, size_t sweep, const float* xyz, const float* intensity, size_t n) {
    if (!settled_ || n == 0 || sweep >= tr.sweeps.size()) return;
    const size_t step = std::max<size_t>(1, n / per_sweep_), from = sweep % step;
    const sfm::Mat3 R = tr.sweepR(sweep);
    const sfm::Vec3 p = tr.sweepP(sweep);
    double sum = 0;
    size_t taken = 0;
    for (size_t i = from; i < n; i += step, taken++) sum += intensity[i];
    if (taken == 0) return;
    bright_ = bright_ > 0 ? 0.95 * bright_ + 0.05 * sum / (double)taken : sum / (double)taken;
    std::vector<float> at;
    std::vector<uint8_t> rgb;
    for (size_t i = from; i < n; i += step) {
        uint8_t c[3];
        shade_height(xyz[i * 3 + 2] - (float)p.z, c);
        // Twice the mean is white: what a return's strength adds to its height.
        const float v = bright_ > 0 ? std::min(1.0f, intensity[i] / (float)(2.0 * bright_)) : 0.5f;
        const float gain = 0.5f + 0.6f * std::sqrt(std::max(0.0f, v));
        for (uint8_t& ch : c) ch = (uint8_t)std::min(255.0f, ch * gain);
        at.insert(at.end(), &xyz[i * 3], &xyz[i * 3] + 3);
        rgb.insert(rgb.end(), c, c + 3);
    }
    live_.write([&](std::vector<TrackLiveChunk>& chunks, std::vector<float>&, TrackLiveStatus& s) {
        TrackLiveChunk& c = chunks[0];
        c.cloud.insert(c.cloud.end(), at.begin(), at.end());
        c.rgb.insert(c.rgb.end(), rgb.begin(), rgb.end());
        s.laid = (int64_t)sweep + 1;
        s.following = true;
        s.open = 0;
        s.seconds = wall_s() - t_start_;
        for (int k = 0; k < 9; k++) s.rig[k] = (float)R[(size_t)k];
        s.rig[9] = (float)p.x;
        s.rig[10] = (float)p.y;
        s.rig[11] = (float)p.z;
    });
}

void LidarLive::finish(const BagLidarPass& pass, const FinalPose& final_pose) {
    live_.write([&](std::vector<TrackLiveChunk>& chunks, std::vector<float>& live, TrackLiveStatus& s) {
        TrackLiveChunk& c = chunks[0];
        if (!settled_) {
            move(pass.slam.track, final_pose, chunks);
        } else if (coloured_ || c.cloud.size() / 3 == ghosts_) {
            c.cloud.resize(ghosts_ * 3);
            c.rgb = tint_;
            c.epoch++;
        } else {
            c.cloud.erase(c.cloud.begin(), c.cloud.begin() + (std::ptrdiff_t)(ghosts_ * 3));
            c.rgb.erase(c.rgb.begin(), c.rgb.begin() + (std::ptrdiff_t)(ghosts_ * 3));
            c.epoch++;
        }
        live.clear();
        s.posed = (int64_t)c.frame.size();
        s.open = -1;
        s.laid = -1;
        s.following = false;
        s.searching = false;
        s.seconds = wall_s() - t_start_;
        s.done = true;
    });
}

std::string lidar_view_path(const std::string& cloud_path) {
    fs::path p = fs::path(cloud_path);
    p.replace_extension(".track");
    return p.string();
}

bool write_lidar_view(const std::string& cloud_path, const BagLidarPass& pass, const TrackLive& live) {
    namespace slam = sfm::slam;
    TrackLive::View v;
    live.read(v);
    if (v.chunks.size() != 1 || v.chunks[0].path.empty()) return false;
    const TrackLiveChunk& c = v.chunks[0];
    const sfm::lidar::Track& lt = pass.slam.track;
    slam::Trajectory tr;
    tr.fps = v.status.fps;
    tr.ranged = true;
    slam::TrackedChunk chunk;
    chunk.metric = true;
    chunk.upright = c.upright;
    chunk.scale_lo = chunk.scale_hi = 1.0;
    chunk.last = c.frame.size() - 1;
    tr.chunks.push_back(chunk);
    // A frame a sweep, as the panel has them: its map file is checked against these.
    slam::PathMeter meter;
    for (size_t i = 0; i < c.frame.size(); i++) {
        slam::TrackedFrame f;
        f.index = c.frame[i];
        f.t = tr.fps > 0 ? (double)f.index / tr.fps : 0.0;
        f.chunk = 0;
        f.status = slam::FrameStatus::Tracked;
        f.c = {c.path[i * 3], c.path[i * 3 + 1], c.path[i * 3 + 2]};
        if (f.index >= 0 && (size_t)f.index < lt.sweeps.size()) {
            f.R = sfm::transpose(lt.sweepR((size_t)f.index));
            f.depth = lt.sweeps[(size_t)f.index].depth;
            f.near_depth = lt.sweeps[(size_t)f.index].near_depth;
            f.tracked = lt.sweeps[(size_t)f.index].matched;
        }
        f.path = meter.at(f.c, std::max(0.5f, f.depth));
        tr.frames.push_back(f);
    }
    const std::string file = lidar_view_path(cloud_path);
    return slam::writeTrajectory(file, tr) && write_track_map(file, live);
}

std::string lidar_poses_path(const std::string& cloud_path) {
    fs::path p = fs::path(cloud_path);
    p.replace_extension(".poses.txt");
    return p.string();
}

namespace {

const std::string kSourceTag = "comment source ";
const std::string kCloudTag = "# cloud ";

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
    std::snprintf(tail, sizeof tail, " %.17g %.17g %d", opt.begin_s, opt.end_s, (int)opt.loops);
    return "3 " + std::to_string(size) + " " + std::to_string(stamp) + " [" + opt.lidar_topic + "] [" +
           opt.imu_topic + "]" + tail;
}

std::string header_tag(const std::string& path, const std::string& tag) {
    std::ifstream f(path, std::ios::binary);
    std::string line;
    for (int i = 0; i < 8 && f && std::getline(f, line); i++)
        if (line.compare(0, tag.size(), tag) == 0) return line.substr(tag.size());
    return "";
}

}  // namespace

std::string bag_cloud_path(const std::string& bag_path, const std::string& dir, bool with_frames) {
    std::error_code ec;
    fs::path path = fs::weakly_canonical(fs::path(bag_path), ec);
    if (ec) path = fs::path(bag_path).lexically_normal();
    std::string name = path.stem().u8string();
    if (name.empty() || name == ".") name = path.parent_path().stem().u8string();
    if (name.empty() || name == ".") name = "lidar";
    if (name.size() > 200) {
        size_t end = 200;
        while ((name[end] & 0xc0) == 0x80) end--;
        name.resize(end);
    }
    uint64_t hash = UINT64_C(14695981039346656037);
    for (unsigned char c : path.generic_u8string()) hash = (hash ^ c) * UINT64_C(1099511628211);
    char suffix[24];
    std::snprintf(suffix, sizeof suffix, "-%016" PRIx64 ".ply", hash);
    if (with_frames) name += "-frames";
    return (fs::path(dir) / fs::u8path(name + suffix)).string();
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
        header_tag(cloud_path, kSourceTag) == source &&
        header_tag(lidar_poses_path(cloud_path), kCloudTag) == spirula::size_time_stamp(cloud_path)) {
        reused = true;
        return true;
    }
    rb::Bag bag;
    rb::BagScan scan;
    rb::ScanOptions so;
    so.cancel = sinks.cancel;
    if (!bag.open(bag_path, error) || !rb::scan_bag(bag, scan, error, so)) return false;
    BagLidarPass pass;
    if (!follow_bag_lidar(bag, scan, opt, sinks, pass, error) ||
        !write_lidar_pass(pass, dir, fs::path(cloud_path).stem().string(), cloud_path, error, source))
        return false;
    // Only for looking at: a run without it loses nothing.
    if (sinks.live) write_lidar_view(cloud_path, pass, *sinks.live);
    return true;
}

bool write_lidar_pass(const BagLidarPass& pass, const std::string& dir, const std::string& name,
                      std::string& cloud_path, std::string& error, const std::string& source) {
    std::error_code ec;
    fs::create_directories(dir, ec);
    const fs::path ply = fs::path(dir) / (name + ".ply");
    cloud_path.clear();
    std::optional<spirula::FileLock> lock;
    try {
        lock.emplace(ply.string() + ".lock");
    } catch (const std::runtime_error&) {
        error = format(L::slam_cannot_write, {ply.string()});
        return false;
    }
    const fs::path part = ply.string() + ".part";
    const size_t n = pass.slam.intensity.size();
    {
        spirula::BufferedOutputFile f(part, std::ios::binary | std::ios::trunc);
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
        f.close();
        if (!f) {
            error = format(L::slam_cannot_write, {ply.string()});
            fs::remove(part, ec);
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
        std::fprintf(stderr, "loops: submaps %d, tried %d, closed %d; worst %.3f m %.3f deg; moved %.3f m; loose %d by %.2f m; levelled %.2f deg\n",
                     st.submaps, st.loops_tried, st.loops, st.loop_shift, st.loop_turn * 57.29578, st.loop_moved,
                     st.loops_loose, st.loose_by, st.levelled * 57.29578);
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
    const std::string poses = lidar_poses_path(ply.string());
    const fs::path poses_part = poses + ".part";
    spirula::BufferedOutputFile f(poses_part, std::ios::trunc);
    if (!f) {
        error = format(L::slam_cannot_write, {poses});
        fs::remove(part, ec);
        return false;
    }
    const sfm::lidar::Track& tr = pass.slam.track;
    char line[256];
    int len = std::snprintf(line, sizeof line,
                            "# spirula-lidar-poses 1\n# upright %d imu %d\n# epoch %" PRId64 "\n"
                            "# ns qw qx qy qz x y z: the LiDAR in the cloud's frame\n",
                            tr.upright ? 1 : 0, tr.imu ? 1 : 0, pass.t0_ns);
    f.write(line, len);
    f << kCloudTag << spirula::size_time_stamp(part) << '\n';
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
    f.close();
    if (f) fs::rename(poses_part, poses, ec);
    if (f && !ec) fs::rename(part, ply, ec);
    if (!f || ec) {
        error = format(L::slam_cannot_write, {ply.string()});
        fs::remove(part, ec);
        fs::remove(poses_part, ec);
        return false;
    }
    cloud_path = ply.string();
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

sfm::lidar::RigFit fit_camera_rig(const sfm::slam::Trajectory& tr, const sfm::lidar::Track& lt,
                                  const std::vector<double>& frame_s) {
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
    out.fit = fit_camera_rig(tr, lt, frame_s);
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
