#include "app/BagRig.h"

#include "core/Env.h"
#include "external/stb_image_write.h"
#include "nn/core/Log.h"
#include "sfm/core/Pose.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <mutex>
#include <thread>

namespace app {

namespace {

using sfm::Mat3;
using sfm::Vec3;

// Frames a second the cameras are looked at while they ride, and the most
// of the start, or of the whole pass in six stretches, kept to place one by.
constexpr double kRideRate = 10.0;
constexpr size_t kStartFrames = 600, kPassFrames = 1200, kStretches = 6;

void append_jpeg(void* ctx, void* data, int n) {
    auto* out = static_cast<std::vector<uint8_t>*>(ctx);
    out->insert(out->end(), (const uint8_t*)data, (const uint8_t*)data + n);
}

// SS_LIDAR_RIG_LOG=1: what a camera's fit to the LiDAR's surfaces found, on stderr.
void say_eye_fit(const char* what, const std::string& name, const sfm::lidar::EyeFit& fit, int src_w, int src_h) {
    if (!spirula::env("LIDAR_RIG_LOG")) return;
    const sfm::lidar::Eye& e = fit.eye;
    const sfm::Camera& c = e.lens.cam;
    std::fprintf(stderr, "eye %s (%s): ok %d sightings %d held %d error %.3f px; sigmas %.4f rad %.4f m %.4f s; "
                 "halves apart %.4f rad %.4f m focal %.4f lag %+.4f s; open %.2f %.2f %.2f\n", what, name.c_str(),
                 fit.ok ? 1 : 0, fit.sightings, fit.held, fit.error_px, fit.turn_sigma, fit.arm_sigma, fit.lag_sigma,
                 fit.halves_turn, fit.halves_arm, fit.halves_focal, fit.halves_lag, fit.open.x, fit.open.y, fit.open.z);
    std::fprintf(stderr, "  R %.5f %.5f %.5f / %.5f %.5f %.5f / %.5f %.5f %.5f  t %.4f %.4f %.4f  lag %.4f\n", e.lens.R[0],
                 e.lens.R[1], e.lens.R[2], e.lens.R[3], e.lens.R[4], e.lens.R[5], e.lens.R[6], e.lens.R[7], e.lens.R[8],
                 e.lens.t.x, e.lens.t.y, e.lens.t.z, e.lag);
    std::fprintf(stderr, "  lens model %d %dx%d f %.3f %.3f c %.2f %.2f k %.5f %.5f %.5f %.5f (source %dx%d)\n", (int)c.model,
                 c.width, c.height, c.fx, c.fy, c.cx, c.cy, c.k1, c.k2, c.k3, c.k4, src_w, src_h);
}

sfm::lidar::RigFit rig_of(const sfm::lidar::Eye& eye) {
    sfm::lidar::RigFit f;
    f.ok = f.turns_agree = true;
    f.R = eye.lens.R;
    f.t = eye.lens.t;
    f.lag = eye.lag;
    f.arm_axes = 3;
    return f;
}

}  // namespace

namespace {

// What a camera is placed against: a stretch the LiDAR followed and the map
// of it. `whole` is the pass from end to end, with the camera's own track kept.
struct Ground {
    const sfm::lidar::Track& track;
    const sfm::lidar::OdometryMap& map;
    const sfm::lidar::Spacing& spacing;
    bool whole = false;
    TrackLive* live = nullptr;
    TrackScan* scan = nullptr;
    bool* tracked = nullptr;
};

// One try: the camera on its own through the stretch for its lens and how it
// turns, then on the surfaces the LiDAR mapped for all of its place.
bool place_once(const Ground& by, const FrameExtractJob& job, const FrameExtractSinks& sinks,
                const BagTracks& g, const std::string& telemetry, const sfm::Camera* lens, BagRigCamera& out,
                std::string& error) {
    const sfm::lidar::Track& lt = by.track;
    const int k = out.track;
    FrameExtractSinks quiet;
    quiet.cancel = sinks.cancel;
    std::vector<sfm::lidar::EyeFrame> frames;
    const GreyDecode decode = [&](const std::vector<int>&, const GreyPlan& plan, const GreySink& on_frame,
                                  int64_t& last, std::string& err) {
        // Every `every`-th frame; of a long pass, the first `stretch` of each `lap`.
        size_t every = 1, seen = 0, stretch = 0, lap = 0;
        const GreyPlan asked = [&](const GreySource& src) {
            const GreyFormat fmt = plan(src);
            out.gw = fmt.sizes[0].first;
            out.gh = fmt.sizes[0].second;
            const double rate = src.fps / std::max(1, fmt.stride), span = lt.end() - lt.begin();
            every = (size_t)std::max(1.0, std::round(rate / kRideRate));
            if (!by.whole) every = std::max(every, (size_t)std::ceil(rate * span / (double)kStartFrames));
            const size_t count = (size_t)(rate * span / (double)every);
            if (by.whole && count > kPassFrames) {
                stretch = kPassFrames / kStretches;
                lap = count / kStretches;
            }
            return fmt;
        };
        return decode_grey_bag(job, by.whole ? sinks : quiet, g, {k}, asked, [&](GreyInstant& at) {
            if (at.index < 0 || (size_t)at.index >= out.times.size()) return true;
            const double t = out.times[(size_t)at.index];
            if (!by.whole && t > lt.end()) return false;
            if (t >= lt.begin() && t <= lt.end() && seen++ % every == 0) {
                const size_t c = (seen - 1) / every;
                const bool taken = lap ? c % lap < stretch : frames.size() < (by.whole ? kPassFrames : kStartFrames);
                if (taken) frames.push_back({at.index, t, at.grey[0], lap && c % lap == 0});
            }
            return on_frame(at);
        }, last, err);
    };
    FrameLook look = job;
    look.packed_lenses = 0;
    TrackScan own;
    TrackScan& scan = by.scan ? *by.scan : own;
    std::string why;
    const bool tracked = track_camera(telemetry, {g.sizes[(size_t)k]}, 0, look, job.slam_lens, decode, scan, why, by.live);
    if (sinks.cancel && sinks.cancel->load()) {
        error = "cancelled";
        return false;
    }
    if (by.tracked) *by.tracked = tracked;
    if (!tracked || scan.rig.lens.empty() || scan.rig.full_sphere || frames.size() < 40) return true;
    out.rig = fit_camera_rig(scan.trajectory, lt, out.times);
    if (!out.rig.turns_agree) return true;

    sfm::lidar::Eye start;
    start.lens = scan.rig.lens[0];
    if (lens && lens->width == start.lens.cam.width && lens->height == start.lens.cam.height) {
        start.lens.cam = *lens;
        sfm::slam::buildLensMask(start.lens);
    }
    start.lens.R = out.rig.R;
    start.lens.t = out.rig.t;
    start.lag = out.rig.lag;
    sfm::lidar::EyeFitOptions eo;
    out.lens_given = scan.calibrated || scan.exact;
    eo.lens = !out.lens_given;
    out.fit = sfm::lidar::fitEye(lt, by.map, by.spacing, start, frames, eo);
    say_eye_fit(by.whole ? "fit, whole" : "fit", out.folder, out.fit, g.sizes[(size_t)k].first, g.sizes[(size_t)k].second);
    if (!out.fit.ok) return true;
    out.eye = out.fit.eye;
    out.rig = rig_of(out.eye);
    out.rides = true;
    return true;
}

// The rig's cameras are often one make: another's lens, stated, where this one's own search placed nothing.
bool place_by(const Ground& by, const FrameExtractJob& job, const FrameExtractSinks& sinks, const BagTracks& g,
              const std::string& telemetry, const BagRigCamera* like, BagRigCamera& out, std::string& error) {
    const double t_begin = nn::now_ms();
    out.rides = false;
    bool ok = place_once(by, job, sinks, g, telemetry, nullptr, out, error);
    if (ok && !out.rides && like && like->rides && !like->lens_given && like->gw > 0 && !job.slam_lens.said()) {
        FrameExtractJob as = job;
        const sfm::Camera& cam = like->eye.lens.cam;
        as.slam_lens.fisheye = cam.wideFov();
        as.slam_lens.focal_px = cam.focal() * g.sizes[(size_t)like->track].first / like->gw * std::max(1e-6f, job.scale);
        // Its own track over the whole bag is kept as it came the first time.
        Ground again = by;
        again.scan = nullptr;
        again.tracked = nullptr;
        again.live = nullptr;
        ok = place_once(again, as, sinks, g, telemetry, &cam, out, error);
    }
    out.seconds += (nn::now_ms() - t_begin) / 1000.0;
    return ok;
}

}  // namespace

bool place_bag_camera(const BagLidarRun& run, const FrameExtractJob& job, const FrameExtractSinks& sinks,
                      const BagTracks& g, const std::string& telemetry, const BagRigCamera* like,
                      BagRigCamera& out, std::string& error) {
    out.rides = false;
    if (!run.started || !run.start.stretch || run.start.stretch->track().sweeps.size() < 30) return true;
    const Ground by{run.start.stretch->track(), run.start.stretch->map(), run.start.odometry.map};
    return place_by(by, job, sinks, g, telemetry, like, out, error);
}

bool place_bag_camera_late(const BagLidarRun& run, const sfm::lidar::Odometry& pass, const FrameExtractJob& job,
                           const FrameExtractSinks& sinks, const BagTracks& g, const std::string& telemetry,
                           const BagRigCamera* like, TrackLive* live, BagRigCamera& out, TrackScan& scan,
                           bool& tracked, std::string& error) {
    out.rides = false;
    tracked = false;
    if (pass.track().sweeps.size() < 30) return true;
    Ground by{pass.track(), pass.map(), run.started ? run.start.odometry.map : run.pass.options.odometry.map};
    by.whole = true;
    by.live = live;
    by.scan = &scan;
    by.tracked = &tracked;
    return place_by(by, job, sinks, g, telemetry, like, out, error);
}

// ---------------------------------------------------------------------------
// The pass
// ---------------------------------------------------------------------------

struct BagRigRide::Impl {
    struct Item {
        int64_t index = 0;
        double t = 0;
        std::vector<uint8_t> grey;
        nn::Image rgb;
    };
    // One riding camera's frames, decoded on a thread of its own.
    struct Feed {
        int camera = 0;
        std::thread thread;
        std::mutex mu;
        std::condition_variable room, work;
        std::deque<Item> queue;
        bool ended = false;
        // The last picture in colour, and when.
        nn::Image rgb;
        int64_t rgb_index = -1;
        double rgb_t = -1e30;
        bool rgb_fresh = false;
    };

    const BagLidarRun& run;
    const BagLayout& layout;
    std::vector<BagRigCamera> cameras;
    std::vector<FrameExtractJob> jobs;
    FrameExtractSinks quiet;
    std::vector<std::unique_ptr<Feed>> feeds;      // one per eye
    std::unique_ptr<sfm::lidar::Sight> sight;
    std::unique_ptr<LidarLive> live;
    TrackLive* panel = nullptr;
    std::atomic<bool> quit{false};
    bool holds = true;
    size_t next_stem = 0;
    double next_picture = -1e30;
    // The lead camera's frames as posed so far, for the frames a run would
    // keep of them (the squares a panel draws on the path as it grows).
    sfm::slam::Trajectory sofar;
    sfm::slam::PathMeter sofar_path;
    TrackLivePlanRule rule;
    std::vector<int32_t> glance_of;   // per lead frame, into the sight's glances; -1 not looked at
    size_t glances_read = 0;
    int64_t sofar_seen = -1;
    double next_plan = 0;

    Impl(const BagLidarRun& r, const BagLayout& l) : run(r), layout(l) {}

    const BagRigCamera& of(const Feed& f) const { return cameras[(size_t)f.camera]; }

    void decode(Feed& f) {
        const BagRigCamera& cam = of(f);
        const BagTracks& g = layout.groups[(size_t)cam.group];
        const bool colour = panel && &f == feeds[0].get();
        const GreyPlan plan = [&](const GreySource& src) {
            GreyFormat fmt;
            fmt.sizes = {{cam.gw, cam.gh}};
            fmt.stride = std::max(1, (int)std::lround(src.fps / kRideRate));
            if (colour) {
                fmt.rgb_every = std::max(1, (int)std::lround(0.2 * src.fps / fmt.stride));
                fmt.rgb_side = 480;
            }
            return fmt;
        };
        int64_t last = -1;
        std::string err;
        decode_grey_bag(jobs[(size_t)f.camera], quiet, g, {cam.track}, plan, [&](GreyInstant& at) {
            if (at.index < 0 || (size_t)at.index >= cam.times.size() || at.grey.empty()) return true;
            Item it;
            it.index = at.index;
            it.t = cam.times[(size_t)at.index];
            it.grey = std::move(at.grey[0]);
            if (!at.rgb.empty()) it.rgb = std::move(at.rgb[0]);
            std::unique_lock<std::mutex> lk(f.mu);
            f.room.wait(lk, [&] { return f.queue.size() < 12 || quit.load(); });
            if (quit.load()) return false;
            f.queue.push_back(std::move(it));
            lk.unlock();
            f.work.notify_one();
            return true;
        }, last, err);
        {
            std::lock_guard<std::mutex> lk(f.mu);
            f.ended = true;
        }
        f.work.notify_all();
    }

    // Every frame taken up to `t_end`, to the filter before the sweep that ends there.
    void before(double t_end) {
        for (size_t e = 0; e < feeds.size(); e++) {
            Feed& f = *feeds[e];
            const double lag = of(f).eye.lag;
            for (;;) {
                Item it;
                {
                    std::unique_lock<std::mutex> lk(f.mu);
                    f.work.wait(lk, [&] { return !f.queue.empty() || f.ended; });
                    if (f.queue.empty() || f.queue.front().t + lag > t_end) break;
                    it = std::move(f.queue.front());
                    f.queue.pop_front();
                }
                f.room.notify_one();
                sight->push((int)e, it.index, it.t, it.grey.data());
                if (!it.rgb.empty()) {
                    f.rgb = std::move(it.rgb);
                    f.rgb_index = it.index;
                    f.rgb_t = it.t + lag;
                    f.rgb_fresh = true;
                }
            }
        }
    }

    bool cameraAt(const sfm::lidar::Track& tr, const sfm::lidar::Eye& eye, double t, Mat3& R, Vec3& c) const {
        Mat3 Rl;
        Vec3 pl;
        if (!tr.poseAt(t, Rl, pl)) return false;
        R = sfm::mul(Rl, eye.lens.R);
        c = pl + sfm::mul(Rl, eye.lens.t);
        return true;
    }

    // Frame `i` of `cam` as `lt` has it and as it was seen; false where the track has none.
    bool posed(const BagRigCamera& cam, const sfm::lidar::Track& lt, size_t i, const sfm::lidar::Glance* gl,
               int64_t& last_seen, sfm::slam::TrackedFrame& f) const {
        const double t = cam.times[i] + cam.eye.lag;
        const int k = lt.sweepAt(t);
        Mat3 Rc;
        Vec3 cc;
        if (k < 0 || !cameraAt(lt, cam.eye, t, Rc, cc)) return false;
        f.R = sfm::transpose(Rc);
        f.c = cc;
        f.chunk = 0;
        f.status = sfm::slam::FrameStatus::Tracked;
        const sfm::lidar::SweepState& s = lt.sweeps[(size_t)k];
        f.depth = s.depth;
        f.near_depth = s.near_depth;
        f.tracked = s.matched;
        if (gl) {
            if (gl->placed >= 12) {
                f.depth = gl->depth;
                f.near_depth = gl->near_depth;
            }
            f.tracked += gl->placed;
            // Per source frame: the camera is looked at every few.
            if (gl->flow >= 0 && last_seen >= 0) f.flow = gl->flow / (float)std::max<int64_t>(1, (int64_t)i - last_seen);
            last_seen = (int64_t)i;
        }
        return true;
    }

    // The frames a run would keep of the lead camera's so far, twice a second.
    void plan(const BagRigCamera& cam, double fps, bool last = false) {
        const double now = nn::now_ms();
        if ((now < next_plan && !last) || !(fps > 0) || sofar.frames.empty() || !panel) return;
        next_plan = now + 500.0;
        const sfm::Camera& c = cam.eye.lens.cam;
        const double fov = 2.0 * std::atan(0.5 * std::max(c.width, c.height) / c.focal());
        const int64_t min_gap = std::max<int64_t>(std::max(rule.keep, 1), (int64_t)std::ceil(fps / 10.0));
        const int64_t fallback =
            std::max<int64_t>(min_gap, rule.fallback > 0 ? rule.fallback : (int64_t)std::lround(0.5 * fps));
        panel->setPlan(sfm::slam::planByOverlap(sofar, rule.overlap, fov, min_gap, fallback), false);
    }

    void picture(Feed& f) {
        const nn::Image& im = f.rgb;
        if (im.empty() || im.channels != 3) return;
        const double s = std::min(1.0, 240.0 / std::max(im.width, im.height));
        const int w = std::max(1, (int)(im.width * s)), h = std::max(1, (int)(im.height * s));
        std::vector<uint8_t> px((size_t)w * h * 3);
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                const int sx = std::min(im.width - 1, (int)((x + 0.5) * im.width / w));
                const int sy = std::min(im.height - 1, (int)((y + 0.5) * im.height / h));
                std::copy_n(&im.data[((size_t)sy * im.width + sx) * 3], 3, &px[((size_t)y * w + x) * 3]);
            }
        TrackLivePicture p;
        p.frame = f.rgb_index;
        p.w = w;
        p.h = h;
        stbi_write_jpg_to_func(append_jpeg, &p.jpeg, w, h, 3, px.data(), 75);
        panel->addPicture(std::move(p));
    }

    // The map's new points, in the colours the first camera just saw them
    // in, and the camera's place at each of its frames the track now covers.
    void after(const sfm::lidar::Odometry& odo) {
        if (!live) return;
        const sfm::lidar::Track& tr = odo.track();
        if (tr.sweeps.empty()) return;
        const sfm::lidar::SweepState& s = tr.sweeps.back();
        Feed& f = *feeds[0];
        const BagRigCamera& cam = of(f);
        const sfm::slam::TrackLens& L = cam.eye.lens;
        Mat3 Rl;
        Vec3 pl;
        // A picture over half a second old shows another view than the sweep's.
        const bool seen = !f.rgb.empty() && std::fabs(s.t1 - f.rgb_t) < 0.6 && tr.poseAt(f.rgb_t, Rl, pl);
        const Mat3 Rlt = sfm::transpose(Rl);
        live->map(odo.map(), s.p, [&](const Vec3& X, uint8_t rgb[3]) {
            if (!seen) return false;
            sfm::slam::Pt q;
            if (!L.project(sfm::mul(Rlt, X - pl) - L.t, q)) return false;
            const int gx = (int)std::lround(q.x), gy = (int)std::lround(q.y);
            if (gx < 0 || gy < 0 || gx >= cam.gw || gy >= cam.gh) return false;
            if (!L.mask.empty() && !L.mask[(size_t)gy * cam.gw + gx]) return false;
            const int x = std::min(f.rgb.width - 1, (int)((q.x + 0.5) * f.rgb.width / cam.gw));
            const int y = std::min(f.rgb.height - 1, (int)((q.y + 0.5) * f.rgb.height / cam.gh));
            std::copy_n(&f.rgb.data[((size_t)y * f.rgb.width + x) * 3], 3, rgb);
            return true;
        });
        const std::vector<sfm::lidar::Glance>& glances = sight->glances();
        for (; glances_read < glances.size(); glances_read++) {
            const sfm::lidar::Glance& gl = glances[glances_read];
            if (gl.eye == 0 && gl.index >= 0 && (size_t)gl.index < glance_of.size())
                glance_of[(size_t)gl.index] = (int32_t)glances_read;
        }
        const double fps = layout.groups[(size_t)cam.group].fps;
        for (; next_stem < cam.times.size(); next_stem++) {
            const double t = cam.times[next_stem] + cam.eye.lag;
            if (t > s.t1) break;
            Mat3 R;
            Vec3 c;
            if (cameraAt(tr, cam.eye, t, R, c)) live->pose((int64_t)next_stem, R, c);
            sfm::slam::TrackedFrame fr;
            fr.index = (int64_t)next_stem;
            fr.t = fps > 0 ? (double)next_stem / fps : 0.0;
            const int32_t g = glance_of[next_stem];
            if (posed(cam, tr, next_stem, g >= 0 ? &glances[(size_t)g] : nullptr, sofar_seen, fr))
                fr.path = sofar_path.at(fr.c, std::max(0.5f, fr.depth));
            sofar.frames.push_back(fr);
        }
        plan(cam, fps);
        if (f.rgb_fresh && f.rgb_t >= next_picture) {
            // A picture a fifth of a second, fewer on a long recording: about 3000 in all.
            next_picture = f.rgb_t + std::max(0.2, (run.to - run.from) / 3000.0);
            picture(f);
        }
        f.rgb_fresh = false;
    }

    // Each camera's place again, by all it saw of the whole pass: a start
    // walked level leaves the offset along the turn's axis loose. False
    // when one is elsewhere by more than the start could be out.
    bool followed(const sfm::lidar::Odometry& odo) {
        const sfm::lidar::Track& tr = odo.track();
        const sfm::lidar::PoseAt at = [&](double t, Mat3& R, Vec3& p) { return tr.poseAt(t, R, p); };
        for (size_t e = 0; e < feeds.size(); e++) {
            BagRigCamera& cam = cameras[(size_t)feeds[e]->camera];
            std::vector<sfm::lidar::Sighting> seen;
            std::vector<sfm::lidar::Placement> placed;
            for (const sfm::lidar::Sighting& s : sight->sightings())
                if (s.eye == (int)e) seen.push_back(s);
            for (const sfm::lidar::Placement& p : sight->placements())
                if (p.eye == (int)e) placed.push_back(p);
            sfm::lidar::EyeFitOptions eo;
            eo.lens = !cam.lens_given;
            eo.most = 40000;
            eo.open = cam.fit.open;
            sfm::lidar::EyeFit fit = sfm::lidar::solveEye(at, cam.eye, seen, placed, eo);
            fit.open = cam.fit.open;
            const BagTracks& g = layout.groups[(size_t)cam.group];
            say_eye_fit("refit", cam.folder, fit, g.sizes[(size_t)cam.track].first, g.sizes[(size_t)cam.track].second);
            const double turned = sfm::so3Log(sfm::mul(sfm::transpose(cam.eye.lens.R), fit.eye.lens.R)).norm();
            if (!fit.ok || turned > 0.05 || (fit.eye.lens.t - cam.eye.lens.t).norm() > 0.15) {
                holds = false;
                continue;
            }
            cam.fit = fit;
            cam.eye = fit.eye;
            cam.rig = rig_of(cam.eye);
        }
        return holds;
    }

    LidarLive::FinalPose placeOn(const sfm::lidar::Track& tr) const {
        const BagRigCamera* cam = &of(*feeds[0]);
        return [this, cam, &tr](int64_t stem, Vec3& c) {
            Mat3 R;
            return stem >= 0 && (size_t)stem < cam->times.size() &&
                   cameraAt(tr, cam->eye, cam->times[(size_t)stem] + cam->eye.lag, R, c);
        };
    }

    void done(const BagLidarPass& pass) {
        if (live) live->finish(pass, placeOn(pass.slam.track));
    }
};

BagRigRide::BagRigRide(const BagLidarRun& run, const BagLayout& layout, std::vector<BagRigCamera> cameras,
                       std::vector<FrameExtractJob> jobs, const FrameExtractSinks& sinks, TrackLive* live)
    : impl_(std::make_unique<Impl>(run, layout)) {
    Impl& I = *impl_;
    I.cameras = std::move(cameras);
    I.jobs = std::move(jobs);
    I.quiet.cancel = sinks.cancel;
    I.panel = live;
    std::vector<sfm::lidar::Eye> eyes;
    for (size_t i = 0; i < I.cameras.size(); i++) {
        if (!I.cameras[i].rides) continue;
        auto f = std::make_unique<Impl::Feed>();
        f->camera = (int)i;
        I.feeds.push_back(std::move(f));
        eyes.push_back(I.cameras[i].eye);
    }
    if (I.feeds.empty()) return;
    // Sightings of about 2500 frames a camera are kept, to place it again by.
    sfm::lidar::SightOptions so;
    so.log = true;
    so.log_every = std::max(1, (int)std::ceil((run.to - run.from) * kRideRate / 2500.0));
    I.sight = std::make_unique<sfm::lidar::Sight>(std::move(eyes), so);
    if (live) {
        const BagRigCamera& lead = I.of(*I.feeds[0]);
        const BagTracks& g = layout.groups[(size_t)lead.group];
        // Of a part of the bag, its frames are the ones counted.
        int64_t first = -1, count = 0;
        for (size_t i = 0; i < lead.times.size(); i++) {
            if (lead.times[i] < run.from || lead.times[i] > run.to) continue;
            if (first < 0) first = (int64_t)i;
            count++;
        }
        I.live = std::make_unique<LidarLive>(*live, count > 0 ? count : g.frames, g.fps, !run.imu.empty(),
                                             (int)I.feeds.size(), std::max<int64_t>(0, first));
        I.rule = live->planRule();
        I.glance_of.assign(lead.times.size(), -1);
        I.sofar.fps = g.fps;
        I.sofar.ranged = true;
        I.sofar.lenses.resize(1);
        I.sofar.chunks.resize(1);
    }
    for (auto& f : I.feeds) f->thread = std::thread([&I, feed = f.get()] { I.decode(*feed); });
}

BagRigRide::~BagRigRide() { stop(); }

void BagRigRide::stop() {
    impl_->quit.store(true);
    for (auto& f : impl_->feeds) {
        {
            std::lock_guard<std::mutex> lk(f->mu);
        }
        f->room.notify_all();
        if (f->thread.joinable()) f->thread.join();
    }
}

bool BagRigRide::any() const { return !impl_->feeds.empty(); }

BagRide BagRigRide::ride() {
    BagRide r;
    Impl* I = impl_.get();
    r.rider = I->sight.get();
    r.before = [I](double t_end) { I->before(t_end); };
    r.after = [I](const sfm::lidar::Odometry& odo) { I->after(odo); };
    r.followed = [I](const sfm::lidar::Odometry& odo) { return I->followed(odo); };
    r.done = [I](const BagLidarPass& pass) { I->done(pass); };
    r.closed = [I](const sfm::lidar::Track& tr) {
        if (!I->live) return;
        const BagRigCamera& lead = I->cameras[(size_t)I->feeds[0]->camera];
        I->plan(lead, I->layout.groups[(size_t)lead.group].fps, true);
        I->live->settle(tr, I->placeOn(tr));
    };
    r.laid = [I](const sfm::lidar::Track& tr, size_t k, const float* xyz, const float* inten, size_t n) {
        if (I->live) I->live->lay(tr, k, xyz, inten, n);
    };
    return r;
}

bool BagRigRide::held() const { return impl_->holds; }

const std::vector<BagRigCamera>& BagRigRide::cameras() const { return impl_->cameras; }

bool BagRigRide::leads(int group) const {
    for (const BagRigCamera& c : impl_->cameras)
        if (c.group == group && c.track == 0) return c.rides;
    return false;
}

int64_t BagRigRide::sightings() const { return impl_->sight ? impl_->sight->rowsUsed() : 0; }

bool BagRigRide::trajectory(int group, const BagLidarPass& pass, int turn, TrackScan& out) const {
    namespace slam = sfm::slam;
    const Impl& I = *impl_;
    out = TrackScan();
    const BagRigCamera* lead = nullptr;
    int lead_eye = -1;
    for (size_t e = 0; e < I.feeds.size(); e++) {
        const BagRigCamera& c = I.of(*I.feeds[e]);
        if (c.group == group && c.track == 0) {
            lead = &c;
            lead_eye = (int)e;
        }
    }
    if (!lead) return false;
    const BagTracks& g = I.layout.groups[(size_t)group];
    const sfm::lidar::Track& lt = pass.slam.track;
    slam::Trajectory& tr = out.trajectory;
    tr.fps = g.fps;
    tr.ranged = true;
    tr.pieced = true;
    tr.lens_from_file = lead->lens_given;

    // The rig is its first camera; the others sit beside it as it sits on the LiDAR.
    const Mat3 back = sfm::transpose(lead->eye.lens.R);
    bool fitted = false;
    for (const BagRigCamera& c : I.cameras) {
        if (c.group != group || !c.rides) continue;
        slam::TrackedLens l;
        l.R = sfm::mul(back, c.eye.lens.R);
        l.t = sfm::mul(back, c.eye.lens.t - lead->eye.lens.t);
        tr.lenses.push_back(l);
        tr.lens_folders.push_back(c.folder);
        tr.lens_cameras.push_back(c.eye.lens.cam);
        fitted = fitted || !c.lens_given;
    }
    if (tr.lenses.size() < 2) tr.lens_folders.clear();
    if (!fitted) tr.lens_cameras.clear();

    // What each frame was seen to hold, where the camera was looked at.
    std::vector<const sfm::lidar::Glance*> glance(lead->times.size(), nullptr);
    for (const sfm::lidar::Glance& gl : I.sight->glances())
        if (gl.eye == lead_eye && gl.index >= 0 && (size_t)gl.index < glance.size()) glance[(size_t)gl.index] = &gl;

    slam::PathMeter meter;
    slam::TrackedChunk chunk;
    chunk.metric = true;
    chunk.upright = lt.upright;
    chunk.scale_sigma = 0.005;
    chunk.scale_lo = chunk.scale_hi = 1.0;
    chunk.gravity = pass.slam.stats.gravity;
    bool any = false;
    int64_t posed = 0, last_seen = -1, covered = 0;
    tr.frames.resize(lead->times.size());
    for (size_t i = 0; i < tr.frames.size(); i++) {
        slam::TrackedFrame& f = tr.frames[i];
        f.index = (int64_t)i;
        f.t = g.fps > 0 ? (double)i / g.fps : 0.0;
        covered += lead->times[i] >= lt.begin() && lead->times[i] <= lt.end();
        if (!I.posed(*lead, lt, i, glance[i], last_seen, f)) continue;
        f.path = meter.at(f.c, std::max(0.5f, f.depth));
        if (!any) chunk.first = i;
        chunk.last = i;
        any = true;
        posed++;
    }
    if (!any) return false;
    tr.chunks.assign(1, chunk);
    if (turn % 360 != 0) {
        slam::turnPictures(tr, turn);
        tr.lens_from_file = false;
    }
    out.stats.frames = std::max(covered, posed);
    out.stats.tracked = posed;
    out.stats.chunks = 1;
    out.fps = g.fps;
    out.frames = g.frames;
    out.lenses = (int)tr.lenses.size();
    out.calibrated = lead->lens_given;
    out.imu = lt.imu;
    const sfm::Camera& cam = lead->eye.lens.cam;
    out.fov = 2.0 * std::atan(0.5 * std::max(cam.width, cam.height) / cam.focal());
    return true;
}

}  // namespace app
