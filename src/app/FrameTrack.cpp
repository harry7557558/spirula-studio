// FrameTrack.cpp -- see app/FrameTrack.h.

#include "app/FrameTrack.h"

#include "app/GreyQueue.h"
#include "external/stb_image_write.h"
#include "nn/core/Log.h"
#include "sfm/core/SensorTimeline.h"
#include "sfm/core/Telemetry.h"
#include "sfm/slam/InertialAlign.h"
#include "sfm/slam/SiftKeys.h"

#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>

namespace app {

void track_frame_size(int src_w, int src_h, int& w, int& h) {
    w = h = 0;
    if (src_w <= 0 || src_h <= 0) return;
    // A fisheye's 190 degrees want more pixels than a phone's 70.
    const double want = src_w == src_h ? 640.0 * 640.0 : 640.0 * 400.0;
    const double s = std::min(1.0, std::sqrt(want / ((double)src_w * src_h)));
    w = std::max(64, 2 * (int)std::lround(src_w * s * 0.5));
    h = std::max(64, 2 * (int)std::lround(src_h * s * 0.5));
}

namespace {

using sfm::Mat3;
using sfm::Vec3;
using sfm::mul;
using sfm::transpose;

// ---------------------------------------------------------------------------
// The lens pictures the tracker follows, out of what the decoder hands over
// ---------------------------------------------------------------------------

struct LensPictures {
    TrackShape shape = TrackShape::Tracks;
    std::vector<std::pair<int, int>> grey;     // asked of each decoded track
    std::vector<std::pair<int, int>> lens;     // each lens picture's own size
    std::vector<std::pair<int, int>> source;   // each decoded track's own size
    Pano360Layout eac;                         // Sphere: the packing
    // Sphere: per lens, per pixel, the track it reads and the bilinear tap.
    struct Tap {
        uint32_t at = 0;
        uint8_t track = 0, ax = 0, ay = 0;
    };
    std::vector<std::vector<Tap>> taps;
    std::vector<std::vector<uint8_t>> made;

    // The pictures of one instant; `grey` may be taken apart.
    void lenses(std::vector<std::vector<uint8_t>>& in, std::vector<const uint8_t*>& out) {
        out.clear();
        if (shape == TrackShape::Tracks) {
            for (const std::vector<uint8_t>& g : in) out.push_back(g.data());
            return;
        }
        made.resize(lens.size());
        if (shape == TrackShape::Packed) {
            const int gw = grey[0].first, gh = grey[0].second;
            const bool stacked = gh > gw;
            for (size_t k = 0; k < lens.size(); k++) {
                const int w = lens[k].first, h = lens[k].second;
                made[k].resize((size_t)w * h);
                const size_t x0 = stacked ? 0 : k * (size_t)w, y0 = stacked ? k * (size_t)h : 0;
                for (int y = 0; y < h; y++)
                    std::copy_n(in[0].data() + (y0 + (size_t)y) * gw + x0, w,
                                made[k].data() + (size_t)y * w);
                out.push_back(made[k].data());
            }
            return;
        }
        for (size_t k = 0; k < lens.size(); k++) {
            made[k].resize(taps[k].size());
            uint8_t* dst = made[k].data();
            for (const Tap& t : taps[k]) {
                const int gw = grey[t.track].first;
                const uint8_t* p = in[t.track].data() + t.at;
                const int top = p[0] * (255 - t.ax) + p[1] * t.ax;
                const int bot = p[gw] * (255 - t.ax) + p[gw + 1] * t.ax;
                *dst++ = (uint8_t)((top * (255 - t.ay) + bot * t.ay + 32512) / 65025);
            }
            out.push_back(made[k].data());
        }
    }

    // Where lens `k`'s picture at (x, y) is in the decoder's colour pictures:
    // which of them, and the pixel. False where they do not show it.
    bool inColour(const sfm::slam::TrackRig& rig, size_t k, float x, float y,
                  const std::vector<nn::Image>& rgb, int& img, int& u, int& v) const {
        float sx = x, sy = y;
        int src_w = 0, src_h = 0;
        if (shape == TrackShape::Tracks) {
            img = (int)k;
            src_w = lens[k].first;
            src_h = lens[k].second;
        } else if (shape == TrackShape::Packed) {
            img = 0;
            const bool stacked = grey[0].second > grey[0].first;
            sx += stacked ? 0.0f : (float)k * lens[k].first;
            sy += stacked ? (float)k * lens[k].second : 0.0f;
            src_w = grey[0].first;
            src_h = grey[0].second;
        } else {
            const Vec3 d = rig.lens[k].bearing({x, y});
            int row = 0;
            pano360_source(eac, (float)d.x, (float)d.y, (float)d.z, row, sx, sy);
            if (sx < 0.0f) return false;
            img = row;
            src_w = eac.track_w;
            src_h = eac.track_h;
        }
        if (img < 0 || img >= (int)rgb.size() || rgb[(size_t)img].empty()) return false;
        const nn::Image& im = rgb[(size_t)img];
        u = (int)((sx + 0.5f) * (float)im.width / (float)src_w);
        v = (int)((sy + 0.5f) * (float)im.height / (float)src_h);
        return u >= 0 && v >= 0 && u < im.width && v < im.height;
    }

    // The colour seen along rig direction `d` this instant: the decoder's
    // colour where it gave one, else the lens picture's grey.
    bool colourAt(const sfm::slam::TrackRig& rig, const Vec3& d,
                  const std::vector<const uint8_t*>& grey_px, const std::vector<nn::Image>& rgb,
                  uint8_t out[3]) const {
        for (size_t k = 0; k < rig.lens.size() && k < grey_px.size(); k++) {
            const sfm::slam::TrackLens& l = rig.lens[k];
            sfm::slam::Pt p;
            if (!l.project(d, p)) continue;
            const int x = (int)p.x, y = (int)p.y;
            if (!l.mask.empty() && !l.mask[(size_t)y * l.cam.width + x]) continue;
            int img = 0, u = 0, v = 0;
            if (!rgb.empty() && inColour(rig, k, p.x, p.y, rgb, img, u, v)) {
                const nn::Image& im = rgb[(size_t)img];
                const uint8_t* px = im.data.data() + ((size_t)v * im.width + u) * 3;
                out[0] = px[0];
                out[1] = px[1];
                out[2] = px[2];
            } else {
                out[0] = out[1] = out[2] = grey_px[k][(size_t)y * l.cam.width + x];
            }
            return true;
        }
        return false;
    }
};

// A 360 packing read as two fisheyes back to back, 190 degrees each -- or the
// one its layout reads: what the tracker follows best, and exact, since the
// packing is a projection the camera itself computed.
sfm::slam::TrackRig sphereRig(const Pano360Layout& l, LensPictures& pic) {
    const int side = 640;
    const double half = 95.0 * M_PI / 180.0;
    const double s = std::min(1.0, 400.0 / l.face);
    const int tracks = pano360_needs_track1(l) ? 2 : 1;
    pic.eac = l;
    pic.grey.assign((size_t)tracks,
                    {std::max(64, 2 * (int)std::lround(l.track_w * s * 0.5)),
                     std::max(64, 2 * (int)std::lround(l.track_h * s * 0.5))});
    const int gw = pic.grey[0].first, gh = pic.grey[0].second;
    sfm::slam::TrackRig rig;
    for (int i = 0; i < 2; i++) {
        if (!l.uses(i)) continue;
        sfm::slam::TrackLens lens;
        lens.cam = sfm::Camera::defaultFor(0, side, side, 0.5 * side / half,
                                           sfm::CamModel::OpenCVFisheye);
        lens.calibrated = true;
        lens.half_fov = 93.0 * M_PI / 180.0;
        if (i == 1) lens.R = {-1, 0, 0, 0, 1, 0, 0, 0, -1};
        sfm::slam::buildLensMask(lens);
        std::vector<LensPictures::Tap> taps((size_t)side * side);
        for (int y = 0; y < side; y++)
            for (int x = 0; x < side; x++) {
                const size_t k = (size_t)y * side + x;
                const Vec3 d = lens.bearing({(float)x, (float)y});
                int row = 0;
                float tx = 0, ty = 0, back[3];
                pano360_source(l, (float)d.x, (float)d.y, (float)d.z, row, tx, ty);
                // A packing that cut rows off the poles answers with its edge.
                if (row >= tracks || !pano360_direction(l, row, tx, ty, back) ||
                    back[0] * d.x + back[1] * d.y + back[2] * d.z < 0.9994) {
                    lens.mask[k] = 0;
                    continue;
                }
                const double gx = std::clamp((tx + 0.5) * gw / l.track_w - 0.5, 0.0, gw - 1.001);
                const double gy = std::clamp((ty + 0.5) * gh / l.track_h - 0.5, 0.0, gh - 1.001);
                const int x0 = (int)gx, y0 = (int)gy;
                taps[k] = {(uint32_t)((size_t)y0 * gw + x0), (uint8_t)row,
                           (uint8_t)std::lround((gx - x0) * 255), (uint8_t)std::lround((gy - y0) * 255)};
            }
        pic.taps.push_back(std::move(taps));
        pic.lens.push_back({side, side});
        rig.lens.push_back(std::move(lens));
    }
    rig.full_sphere = l.lens_count() == 2;
    return rig;
}

// ---------------------------------------------------------------------------
// The run as it goes, for a viewer (app/TrackLive.h)
// ---------------------------------------------------------------------------

// X_shown = c + s * R * (X - o): the open chunk's own frame into the one the
// accelerometer last fitted, carried on from where that fit ended.
struct Carry {
    Mat3 R = sfm::mat3Identity();
    Vec3 o{0, 0, 0}, c{0, 0, 0};
    double s = 1;
    Vec3 operator()(const Vec3& x) const { return c + mul(R, x - o) * s; }
};

void put(std::vector<float>& to, const Vec3& p) {
    to.push_back((float)p.x);
    to.push_back((float)p.y);
    to.push_back((float)p.z);
}

void put(std::vector<uint8_t>& to, uint32_t rgb) {
    to.push_back((uint8_t)(rgb >> 16));
    to.push_back((uint8_t)(rgb >> 8));
    to.push_back((uint8_t)rgb);
}

void append_bytes(void* ctx, void* data, int n) {
    auto* out = static_cast<std::vector<uint8_t>*>(ctx);
    out->insert(out->end(), (const uint8_t*)data, (const uint8_t*)data + n);
}

// A map point before it is shown: where it is in the chunk's own frame, and
// the colour it was seen in.
struct RawPoint {
    Vec3 X;
    uint32_t rgb = 0x808080;
};

class LiveFeed {
public:
    LiveFeed(TrackLive& live, const sfm::slam::Tracker& tracker, const LensPictures& pic,
             const sfm::SensorTimeline* imu, double t_start, double fps, int stride,
             int64_t frames_total)
        : live_(live), tracker_(tracker), pic_(pic), imu_(imu), t_start_(t_start), fps_(fps),
          frames_total_(frames_total), rule_(live.planRule()) {
        // A picture a fifth of a second, fewer on a long video: about 3000 in all.
        const double seconds = fps > 0 && frames_total > 0 ? frames_total / fps : 0.0;
        picture_every_ = std::max(0.2, seconds / 3000.0);
        (void)stride;
        if (imu_) worker_ = std::thread([this] { fitLoop(); });
    }
    // Clockwise degrees the dataset's frames are turned by, a multiple of 90.
    void setTurn(int clockwise) { turn_ = ((clockwise % 360) + 360) % 360; }
    ~LiveFeed() {
        {
            std::lock_guard<std::mutex> lk(mu_);
            quit_ = true;
        }
        wake_.notify_all();
        if (worker_.joinable()) worker_.join();
    }

    // On the tracking thread, from inside Tracker::push.
    void on(sfm::slam::TrackEvent e) {
        const sfm::slam::Trajectory& tr = tracker_.trajectory();
        const int open = tr.frames.empty() ? -1 : tr.frames.back().chunk;
        if (e == sfm::slam::TrackEvent::ChunkEnd) {
            // One chunk as followed may be written as several, parted at its gaps.
            const int last = (int)tr.chunks.size() - 1;
            for (int c = open_ >= 0 ? std::min(open_, last) : last; c <= last; c++) closeChunk(c);
            return;
        }
        if (e == sfm::slam::TrackEvent::Loops) {
            const int n = (int)tr.chunks.size();
            live_.write([&](std::vector<TrackLiveChunk>& chunks, std::vector<float>&, TrackLiveStatus&) {
                chunks.resize((size_t)n);
            });
            for (int c = 0; c < n; c++) closeChunk(c);
            return;
        }
        if (e == sfm::slam::TrackEvent::Rewrite) {
            // Read again at the keyframe that follows: the path, and the map.
            synced_ = false;
            redraw_ = true;
            return;
        }
        // A chunk that never got a map is taken back whole.
        if ((int)tr.chunks.size() < shown_ || open != open_) {
            if (open_ >= 0 && open_ >= (int)tr.chunks.size()) dropOpen();
            open_ = open;
            from_ = 0;
            seen_ = 0;
            raw_cloud_.clear();
            emitted_.clear();
            coloured_ = 0;
            stride_ = 1;
            carry_ = Carry();
            fitted_ = 0;
            synced_ = false;
            shown_ = (int)tr.chunks.size();
        }
        if (e == sfm::slam::TrackEvent::Keyframe) {
            keyframe(tr);
            return;
        }
        const sfm::slam::TrackedFrame& fr = tr.frames.back();
        const bool posed = open >= 0 && fr.status != sfm::slam::FrameStatus::Untracked;
        const sfm::slam::TrackerStats& st = tracker_.stats();
        const Vec3 at = carry_(fr.c);
        const Mat3 world_from_rig = mul(carry_.R, transpose(fr.R));
        const bool searching = tracker_.searchingLens();
        live_.write([&](std::vector<TrackLiveChunk>& chunks, std::vector<float>&,
                        TrackLiveStatus& s) {
            if (open >= 0 && (int)chunks.size() <= open) chunks.resize((size_t)open + 1);
            if (posed && synced_) {
                TrackLiveChunk& c = chunks[(size_t)open];
                if (c.path.empty()) c.first = fr.index;
                c.last = fr.index;
                put(c.path, at);
                c.frame.push_back(fr.index);
            }
            s.frame = fr.index;
            s.frames = frames_total_;
            s.fps = fps_;
            s.posed = st.tracked;
            s.keyframes = st.keyframes;
            s.seconds = (nn::now_ms() - t_start_) / 1000.0;
            s.open = open;
            s.following = posed;
            s.searching = searching;
            if (posed) {
                for (int k = 0; k < 9; k++) s.rig[k] = (float)world_from_rig[(size_t)k];
                s.rig[9] = (float)at.x;
                s.rig[10] = (float)at.y;
                s.rig[11] = (float)at.z;
            }
        });
        takeFit(tr);
    }

    // On the tracking thread, after each push: colours for the points made
    // since the last colour picture, a picture of the video, and the plan.
    void after(const std::vector<const uint8_t*>& grey, const std::vector<nn::Image>& rgb,
               int64_t index) {
        const sfm::slam::Trajectory& tr = tracker_.trajectory();
        const double t = fps_ > 0 ? index / fps_ : 0.0;
        if (open_ >= 0 && !tr.frames.empty() && tr.frames.back().chunk == open_ &&
            tr.frames.back().status != sfm::slam::FrameStatus::Untracked && (!rgb.empty() || rgb_never_))
            colour(tr.frames.back(), grey, rgb);
        if (rgb.empty() && index > 0 && t > 2.0 && pictures_ == 0) rgb_never_ = true;
        if (t >= next_picture_ && (!rgb.empty() || rgb_never_)) {
            next_picture_ = t + picture_every_;
            picture(grey, rgb, index);
        }
        // Every two seconds, or less often on a track long enough that
        // planning it would take more than a twenty-fifth of the pass.
        const double now = nn::now_ms();
        if (now - last_plan_ >= std::max(2000.0, 25.0 * plan_ms_)) {
            plan(tr);
            last_plan_ = nn::now_ms();
            plan_ms_ = last_plan_ - now;
        }
    }

    void finish() {
        live_.write([&](std::vector<TrackLiveChunk>&, std::vector<float>& live, TrackLiveStatus& s) {
            live.clear();
            s.open = -1;
            s.following = false;
            s.searching = false;
            s.seconds = (nn::now_ms() - t_start_) / 1000.0;
            // As written: a chunk's end gives up what stood for under a few seconds.
            s.posed = tracker_.stats().tracked;
            s.done = true;
        });
    }

private:
    static constexpr size_t kCloudCap = 400000;
    static constexpr int kPictureSide = 240;

    // ---- colours, pictures, the plan ----

    void colour(const sfm::slam::TrackedFrame& fr, const std::vector<const uint8_t*>& grey,
                const std::vector<nn::Image>& rgb) {
        const size_t n = tracker_.mapSize(), base = tracker_.mapBase();
        if (colour_.size() < base + n) colour_.resize(base + n, 0);
        for (size_t i = coloured_; i < n; i++) {
            Vec3 X;
            if (!tracker_.mapPoint(i, X)) continue;
            uint8_t c[3];
            if (pic_.colourAt(tracker_.rig(), mul(fr.R, X - fr.c), grey, rgb, c))
                colour_[base + i] = 0xff000000u | ((uint32_t)c[0] << 16) | ((uint32_t)c[1] << 8) | c[2];
        }
        coloured_ = n;
    }

    // The lenses side by side, each about kPictureSide tall, as JPEG.
    void picture(const std::vector<const uint8_t*>& grey, const std::vector<nn::Image>& rgb,
                 int64_t index) {
        const sfm::slam::TrackRig& rig = tracker_.rig();
        const size_t n = std::min(rig.lens.size(), grey.size());
        if (n == 0) return;
        std::vector<int> pw(n), ph(n);
        int W = 0, H = 0;
        for (size_t k = 0; k < n; k++) {
            const int lw = rig.lens[k].cam.width, lh = rig.lens[k].cam.height;
            const double s = std::min(1.0, (double)kPictureSide / std::max(lw, lh));
            pw[k] = std::max(1, (int)(lw * s));
            ph[k] = std::max(1, (int)(lh * s));
            W += pw[k];
            H = std::max(H, ph[k]);
        }
        std::vector<uint8_t> px((size_t)W * H * 3, 0);
        int x0 = 0;
        for (size_t k = 0; k < n; k++) {
            const sfm::slam::TrackLens& l = rig.lens[k];
            for (int y = 0; y < ph[k]; y++)
                for (int x = 0; x < pw[k]; x++) {
                    const float gx = (x + 0.5f) * l.cam.width / pw[k] - 0.5f;
                    const float gy = (y + 0.5f) * l.cam.height / ph[k] - 0.5f;
                    const int ix = std::clamp((int)gx, 0, l.cam.width - 1);
                    const int iy = std::clamp((int)gy, 0, l.cam.height - 1);
                    if (!l.mask.empty() && !l.mask[(size_t)iy * l.cam.width + ix]) continue;
                    uint8_t* d = px.data() + ((size_t)y * W + x0 + x) * 3;
                    int img = 0, u = 0, v = 0;
                    if (!rgb.empty() && pic_.inColour(rig, k, gx, gy, rgb, img, u, v)) {
                        const nn::Image& im = rgb[(size_t)img];
                        const uint8_t* s = im.data.data() + ((size_t)v * im.width + u) * 3;
                        d[0] = s[0];
                        d[1] = s[1];
                        d[2] = s[2];
                    } else {
                        d[0] = d[1] = d[2] = grey[k][(size_t)iy * l.cam.width + ix];
                    }
                }
            x0 += pw[k];
        }
        // A phone held upright is shown upright: the picture turned as the
        // dataset's frames will be.
        if (turn_ % 360 != 0 && n == 1) {
            const int tw = turn_ == 180 ? W : H, th = turn_ == 180 ? H : W;
            std::vector<uint8_t> turned((size_t)tw * th * 3);
            for (int y = 0; y < th; y++)
                for (int x = 0; x < tw; x++) {
                    const int sx = turn_ == 90 ? y : turn_ == 180 ? W - 1 - x : W - 1 - y;
                    const int sy = turn_ == 90 ? H - 1 - x : turn_ == 180 ? H - 1 - y : x;
                    std::copy_n(px.data() + ((size_t)sy * W + sx) * 3, 3, turned.data() + ((size_t)y * tw + x) * 3);
                }
            px.swap(turned);
            W = tw;
            H = th;
        }
        TrackLivePicture p;
        p.frame = index;
        p.w = W;
        p.h = H;
        stbi_write_jpg_to_func(append_bytes, &p.jpeg, W, H, 3, px.data(), 75);
        live_.addPicture(std::move(p));
        pictures_++;
    }

    // The frames the run would keep of the track so far, as extraction plans them.
    void plan(const sfm::slam::Trajectory& tr) {
        if (tr.frames.empty() || !(fps_ > 0)) return;
        const sfm::slam::TrackRig& rig = tracker_.rig();
        double fov = 0;
        if (!rig.full_sphere && !rig.lens.empty())
            fov = 2.0 * std::atan(0.5 * std::max(rig.lens[0].cam.width, rig.lens[0].cam.height) /
                                  rig.lens[0].cam.focal());
        const int64_t min_gap = std::max<int64_t>(std::max(rule_.keep, 1), (int64_t)std::ceil(fps_ / 10.0));
        const int64_t fallback = std::max<int64_t>(
            min_gap, rule_.fallback > 0 ? rule_.fallback : (int64_t)std::lround(0.5 * fps_));
        live_.setPlan(sfm::slam::planByOverlap(tr, rule_.overlap, fov, min_gap, fallback), false);
    }

    // The open chunk's path as the trajectory has it now, from its start.
    void pathOf(const sfm::slam::Trajectory& tr, int chunk, size_t end, const Carry& carry,
                size_t fitted, const std::vector<Vec3>& fit_path, std::vector<float>& out,
                std::vector<int64_t>& frames, int64_t& first, int64_t& last) const {
        const sfm::slam::TrackedChunk& c = tr.chunks[(size_t)chunk];
        out.clear();
        frames.clear();
        size_t n = 0;
        for (size_t s = c.first; s < end && s < tr.frames.size(); s++) {
            const sfm::slam::TrackedFrame& f = tr.frames[s];
            if (f.chunk != chunk || f.status == sfm::slam::FrameStatus::Untracked) continue;
            if (out.empty()) first = f.index;
            last = f.index;
            put(out, n < fitted && n < fit_path.size() ? fit_path[n] : carry(f.c));
            frames.push_back(f.index);
            n++;
        }
    }

    void keyframe(const sfm::slam::Trajectory& tr) {
        if (open_ < 0) return;
        // What the features follow is being solved for; what they let go of
        // joins the map as it stands, in the colour it was seen in.
        const size_t size = tracker_.mapSize();
        std::vector<size_t> followed;
        tracker_.followedPoints(followed);
        if (redraw_) {
            raw_cloud_.clear();
            emitted_.clear();
            from_ = seen_ = 0;
        }
        if (emitted_.size() < size) emitted_.resize(size, 0);
        std::vector<char> now(size, 0);
        for (size_t i : followed)
            if (i < size) now[i] = 1;
        const size_t before = raw_cloud_.size(), base = tracker_.mapBase();
        for (size_t i = from_; i < size; i++) {
            if (emitted_[i] || now[i]) continue;
            Vec3 X;
            if (tracker_.mapPoint(i, X) && seen_++ % stride_ == 0)
                raw_cloud_.push_back({X, base + i < colour_.size() && colour_[base + i] ? colour_[base + i] : 0x808080u});
            emitted_[i] = 1;
        }
        while (from_ < size && emitted_[from_]) from_++;
        std::vector<Vec3> live;
        for (size_t i : followed) {
            Vec3 X;
            if (tracker_.mapPoint(i, X)) live.push_back(X);
        }
        bool thinned = redraw_;
        redraw_ = false;
        while (raw_cloud_.size() > kCloudCap) {
            // Every other point from here on, and of what is held.
            size_t k = 0;
            for (size_t i = 0; i < raw_cloud_.size(); i += 2) raw_cloud_[k++] = raw_cloud_[i];
            raw_cloud_.resize(k);
            stride_ *= 2;
            thinned = true;
        }
        // The frames between the first two keyframes are placed only now.
        const bool resync = !synced_;
        synced_ = true;
        std::vector<float> path;
        std::vector<int64_t> frames;
        int64_t first = 0, last = 0;
        if (resync) pathOf(tr, open_, tr.frames.size() - 1, carry_, 0, {}, path, frames, first, last);
        live_.write([&](std::vector<TrackLiveChunk>& chunks, std::vector<float>& lv,
                        TrackLiveStatus&) {
            if ((int)chunks.size() <= open_) chunks.resize((size_t)open_ + 1);
            TrackLiveChunk& c = chunks[(size_t)open_];
            if (thinned) {
                c.cloud.clear();
                c.rgb.clear();
                for (const RawPoint& p : raw_cloud_) {
                    put(c.cloud, carry_(p.X));
                    put(c.rgb, p.rgb);
                }
                c.epoch++;
            } else {
                for (size_t i = before; i < raw_cloud_.size(); i++) {
                    put(c.cloud, carry_(raw_cloud_[i].X));
                    put(c.rgb, raw_cloud_[i].rgb);
                }
            }
            if (resync) {
                c.path = std::move(path);
                c.frame = std::move(frames);
                c.first = first;
                c.last = last;
                c.epoch++;
            }
            lv.clear();
            for (const Vec3& p : live) put(lv, carry_(p));
        });
        askFit(tr);
    }

    // ---- the accelerometer's frame, refitted as the chunk grows ----

    struct Fit {
        int chunk = -1;
        sfm::slam::Trajectory tr;      // the chunk's frames alone
        std::vector<Vec3> cloud;
        std::vector<Vec3> raw_c;       // each frame's centre before the fit
        std::vector<Mat3> raw_R;
        Mat3 X;
        double sign = 1, dt = 0;
        double depth = 0;              // of the last frame, before the fit
        bool ok = false, metric = false, upright = false;
    };

    void askFit(const sfm::slam::Trajectory& tr) {
        if (!imu_ || open_ < 0) return;
        const double now = nn::now_ms();
        Mat3 X;
        double sign = 1, dt = 0;
        if (!tracker_.imuCalibration(X, sign, dt)) return;
        std::unique_lock<std::mutex> lk(mu_);
        // Never more than a tenth of a core, however long the chunk has grown.
        if (job_ || done_ || now - last_fit_ < std::max(1500.0, 10.0 * fit_ms_)) return;
        auto job = std::make_unique<Fit>();
        job->chunk = open_;
        const sfm::slam::TrackedChunk& c = tr.chunks[(size_t)open_];
        for (size_t s = c.first; s < tr.frames.size(); s++) {
            const sfm::slam::TrackedFrame& f = tr.frames[s];
            if (f.chunk != open_ || f.status == sfm::slam::FrameStatus::Untracked) continue;
            job->tr.frames.push_back(f);
            job->tr.frames.back().chunk = 0;
            job->raw_c.push_back(f.c);
            job->raw_R.push_back(f.R);
        }
        if (job->tr.frames.size() < 200) return;
        job->depth = job->tr.frames.back().depth;
        for (const RawPoint& p : raw_cloud_) job->cloud.push_back(p.X);
        job->X = X;
        job->sign = sign;
        job->dt = dt;
        job_ = std::move(job);
        last_fit_ = now;
        lk.unlock();
        wake_.notify_one();
    }

    void fitLoop() {
        for (;;) {
            std::unique_ptr<Fit> job;
            {
                std::unique_lock<std::mutex> lk(mu_);
                wake_.wait(lk, [&] { return quit_ || job_; });
                if (quit_) return;
                job = std::move(job_);
            }
            const double t0 = nn::now_ms();
            const sfm::slam::InertialAlignResult r = sfm::slam::inertialAlign(
                job->tr, 0, job->tr.frames.size() - 1, 0, job->cloud, *imu_, job->X, job->sign,
                job->dt);
            job->ok = r.upright || r.metric;
            job->metric = r.metric;
            job->upright = r.upright;
            std::lock_guard<std::mutex> lk(mu_);
            fit_ms_ = nn::now_ms() - t0;
            done_ = std::move(job);
        }
    }

    // A finished fit, taken up on the tracking thread: what it covered is
    // shown as fitted, and what came since is carried on from its last frame.
    void takeFit(const sfm::slam::Trajectory& tr) {
        std::unique_ptr<Fit> fit;
        {
            std::lock_guard<std::mutex> lk(mu_);
            fit = std::move(done_);
        }
        if (!fit || fit->chunk != open_ || !fit->ok || !synced_) return;
        const size_t n = fit->tr.frames.size();
        const sfm::slam::TrackedFrame& end = fit->tr.frames[n - 1];
        Carry carry;
        carry.o = fit->raw_c[n - 1];
        carry.c = end.c;
        carry.R = mul(transpose(end.R), fit->raw_R[n - 1]);
        // The unit at the fit's end: over the last stretch that moved.
        for (size_t back = 24; fit->metric && back < n; back += 24) {
            const double raw = (fit->raw_c[n - 1] - fit->raw_c[n - 1 - back]).norm();
            const double fitted = (end.c - fit->tr.frames[n - 1 - back].c).norm();
            if (!(raw > 0.05 * fit->depth) || !(raw > 1e-9)) continue;
            carry.s = fitted / raw;
            break;
        }
        carry_ = carry;
        fitted_ = n;
        std::vector<Vec3> fit_path;
        for (const sfm::slam::TrackedFrame& f : fit->tr.frames) fit_path.push_back(f.c);
        std::vector<float> path;
        std::vector<int64_t> frames;
        int64_t first = 0, last = 0;
        pathOf(tr, open_, tr.frames.size(), carry_, fitted_, fit_path, path, frames, first, last);
        live_.write([&](std::vector<TrackLiveChunk>& chunks, std::vector<float>& lv,
                        TrackLiveStatus&) {
            if ((int)chunks.size() <= open_) return;
            TrackLiveChunk& c = chunks[(size_t)open_];
            c.path = std::move(path);
            c.frame = std::move(frames);
            c.first = first;
            c.last = last;
            c.cloud.clear();
            c.rgb.clear();
            for (size_t i = 0; i < raw_cloud_.size(); i++) {
                put(c.cloud, i < fit->cloud.size() ? fit->cloud[i] : carry_(raw_cloud_[i].X));
                put(c.rgb, raw_cloud_[i].rgb);
            }
            c.metric = fit->metric;
            c.upright = fit->upright;
            c.epoch++;
            lv.clear();
        });
    }

    void closeChunk(int chunk) {
        const sfm::slam::Trajectory& tr = tracker_.trajectory();
        if (chunk < 0 || chunk >= (int)tr.chunks.size()) return;
        {
            std::lock_guard<std::mutex> lk(mu_);
            done_.reset();
        }
        std::vector<float> path;
        std::vector<int64_t> frames;
        int64_t first = 0, last = 0;
        pathOf(tr, chunk, tr.frames.size(), Carry(), 0, {}, path, frames, first, last);
        // The chunk's points as written, each in the colour its map point was seen in.
        const std::vector<std::vector<Vec3>>& clouds = tracker_.chunkPoints();
        const std::vector<std::vector<uint32_t>>& ids = tracker_.chunkPointIds();
        std::vector<float> cloud;
        std::vector<uint8_t> rgb;
        if (chunk < (int)clouds.size()) {
            const std::vector<Vec3>& all = clouds[(size_t)chunk];
            const std::vector<uint32_t>* id = chunk < (int)ids.size() ? &ids[(size_t)chunk] : nullptr;
            const size_t step = std::max<size_t>(1, all.size() / kCloudCap);
            for (size_t i = 0; i < all.size(); i += step) {
                const size_t p = id && i < id->size() ? (*id)[i] : colour_.size();
                put(cloud, all[i]);
                put(rgb, p < colour_.size() && colour_[p] ? colour_[p] : 0x808080u);
            }
        }
        const sfm::slam::TrackedChunk& tc = tr.chunks[(size_t)chunk];
        live_.write([&](std::vector<TrackLiveChunk>& chunks, std::vector<float>& lv,
                        TrackLiveStatus& s) {
            if ((int)chunks.size() <= chunk) chunks.resize((size_t)chunk + 1);
            TrackLiveChunk& c = chunks[(size_t)chunk];
            c.path = std::move(path);
            c.frame = std::move(frames);
            c.cloud = std::move(cloud);
            c.rgb = std::move(rgb);
            c.first = first;
            c.last = last;
            c.metric = tc.metric;
            c.upright = tc.upright;
            c.closed = true;
            c.epoch++;
            lv.clear();
            s.open = -1;
        });
        open_ = -1;
        shown_ = (int)tr.chunks.size();
    }

    void dropOpen() {
        live_.write([&](std::vector<TrackLiveChunk>& chunks, std::vector<float>& lv,
                        TrackLiveStatus&) {
            if (open_ >= 0 && (int)chunks.size() > open_) chunks.resize((size_t)open_);
            lv.clear();
        });
    }

    TrackLive& live_;
    const sfm::slam::Tracker& tracker_;
    const LensPictures& pic_;
    const sfm::SensorTimeline* imu_;
    double t_start_, fps_;
    int64_t frames_total_;
    TrackLivePlanRule rule_;
    int open_ = -1, shown_ = 0;
    int turn_ = 0;
    size_t from_ = 0, seen_ = 0, stride_ = 1, fitted_ = 0, coloured_ = 0;
    bool synced_ = false, rgb_never_ = false, redraw_ = false;
    std::vector<RawPoint> raw_cloud_;
    std::vector<uint32_t> colour_;   // per map point of every chunk; 0 not yet seen
    std::vector<char> emitted_;      // ... and whether it has joined the shown map
    Carry carry_;
    double picture_every_ = 0.2, next_picture_ = 0, last_plan_ = 0, plan_ms_ = 0;
    int64_t pictures_ = 0;

    std::mutex mu_;
    std::condition_variable wake_;
    std::thread worker_;
    std::unique_ptr<Fit> job_, done_;
    bool quit_ = false;
    double last_fit_ = 0, fit_ms_ = 0;
};

// What was drawn as never scene, out of each lens's grey frame: drawn on the
// picture as written, which a phone's turn makes the grey frame turned.
void maskDrawn(sfm::slam::TrackRig& rig, const FrameStencil& drawn, const FrameLook& look, bool turns) {
    const std::vector<std::string> folders = frame_folders(look, (int)rig.lens.size());
    const int turn = turns ? ((look.rotate % 360) + 360) % 360 : 0;
    for (size_t i = 0; i < rig.lens.size() && i < folders.size(); i++) {
        const FrameMask& fm = drawn.for_camera(folders[i]).mask;
        sfm::slam::TrackLens& l = rig.lens[i];
        const int w = l.cam.width, h = l.cam.height;
        const bool side = turn == 90 || turn == 270;
        const int ww = side ? h : w;
        std::vector<uint8_t> keep;
        std::string err;
        if (fm.empty() || l.mask.size() != (size_t)w * h || !rasterize_frame_mask(fm, ww, side ? w : h, keep, err))
            continue;
        l.drawn.assign((size_t)w * h, 1);
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                int u = x, v = y;
                if (turn == 90) u = h - 1 - y, v = x;
                if (turn == 180) u = w - 1 - x, v = h - 1 - y;
                if (turn == 270) u = y, v = w - 1 - x;
                if (keep[(size_t)v * ww + u] != kMaskKeep) l.drawn[(size_t)y * w + x] = l.mask[(size_t)y * w + x] = 0;
            }
    }
}

}  // namespace

namespace {

// For experiments: SS_SLAM_BLIND=a:b,c:d hands the tracker a blank picture for
// those source frames, as a dark stair or a hand over the lens would.
struct Blindfold {
    std::vector<std::pair<int64_t, int64_t>> spans;
    std::vector<uint8_t> blank;
    Blindfold() {
        const char* e = spirula::env("SLAM_BLIND");
        long long a = 0, b = 0;
        for (int n = 0; e && std::sscanf(e, "%lld:%lld%n", &a, &b, &n) == 2; e += n + (e[n] == ',' ? 1 : 0))
            spans.push_back({a, b});
    }
    bool covers(int64_t i) const {
        return std::any_of(spans.begin(), spans.end(), [&](const auto& s) { return i >= s.first && i < s.second; });
    }
    void cover(const sfm::slam::TrackRig& rig, std::vector<const uint8_t*>& grey) {
        size_t most = 0;
        for (const sfm::slam::TrackLens& l : rig.lens) most = std::max(most, (size_t)l.cam.width * l.cam.height);
        blank.resize(most, 16);
        for (const uint8_t*& g : grey) g = blank.data();
    }
};

}  // namespace

bool track_camera(const std::string& video, const std::vector<std::pair<int, int>>& track_sizes,
                  int track, const FrameLook& look, const StatedLens& stated,
                  const GreyDecode& decode, TrackScan& out, std::string& error, TrackLive* live,
                  const FrameStencil* drawn) {
    const double t_start = nn::now_ms();
    out = TrackScan();
    if (track_sizes.empty() || track >= (int)track_sizes.size()) {
        error = "no video track to follow in " + video;
        return false;
    }
    LensPictures pic;
    // A 360 packing is read as the sphere it is; lenses packed into one frame
    // are cut apart; two square tracks are the two lenses of a 360 camera;
    // anything else is followed through its first track alone.
    std::vector<int> tracks{std::max(track, 0)};
    if (look.eac.valid() && track_sizes.size() >= (pano360_needs_track1(look.eac) ? 2u : 1u)) {
        pic.shape = TrackShape::Sphere;
        tracks = pano360_needs_track1(look.eac) ? std::vector<int>{0, 1} : std::vector<int>{0};
    } else if (look.packed_lenses >= 2) {
        pic.shape = TrackShape::Packed;
    } else if (track < 0 && track_sizes.size() == 2 && track_sizes[0] == track_sizes[1] &&
               track_sizes[0].first == track_sizes[0].second) {
        tracks = {0, 1};
    }
    out.shape = pic.shape;

    sfm::Telemetry tel;
    sfm::SensorTimeline timeline;
    std::string tel_error;
    bool have_imu = false;
    if (sfm::telemetry_read(video, tel, tel_error) && !tel.empty())
        have_imu = timeline.init(tel, sfm::telemetry_check(tel), tel_error) &&
                   timeline.hasRotation();
    if (have_imu) {
        // Both senses of the gyro, before a second thread may ask for one.
        Mat3 warm;
        timeline.rotationBetween(0.0, 0.1, warm, 1.0);
        timeline.rotationBetween(0.0, 0.1, warm, -1.0);
    }
    std::vector<sfm::LensCalibration> lenses;
    if (stated.factory) lenses = sfm::video_lenses(video);
    else tel.lens_focal = 0;
    const size_t want_lenses =
        pic.shape == TrackShape::Packed ? (size_t)look.packed_lenses : track_sizes.size();
    if (lenses.size() != want_lenses) lenses.clear();

    std::unique_ptr<sfm::slam::Tracker> tracker;
    std::unique_ptr<LiveFeed> feed;
    double fps = 0;
    int64_t frames_total = 0;
    const GreyPlan plan = [&](const GreySource& src) {
        GreyFormat fmt;
        fps = tel.video_fps > 0 ? tel.video_fps : src.fps;
        out.fps = fps;
        out.frames = frames_total = src.frames;
        // Every frame up to 30 a second: the tracker's reach is a frame's motion.
        fmt.stride = std::max(1, (int)std::lround(fps / 30.0));
        // For experiments: a camera so many times as fast.
        if (const char* e = spirula::env("SLAM_STRIDE")) fmt.stride *= std::max(1, std::atoi(e));
        out.stride = fmt.stride;
        sfm::slam::TrackRig rig;
        if (pic.shape == TrackShape::Sphere) {
            rig = sphereRig(look.eac, pic);
            out.calibrated = true;
        } else {
            std::vector<sfm::LensCalibration> used;
            if (pic.shape == TrackShape::Packed) {
                int lw = 0, lh = 0, gw = 0, gh = 0;
                packed_lens_size(src.sizes[0].first, src.sizes[0].second, look.packed_lenses, lw, lh);
                track_frame_size(lw, lh, gw, gh);
                const bool stacked = src.sizes[0].second > src.sizes[0].first;
                pic.lens.assign((size_t)look.packed_lenses, {gw, gh});
                pic.grey = {{stacked ? gw : gw * look.packed_lenses,
                             stacked ? gh * look.packed_lenses : gh}};
                used = lenses;
            } else {
                for (int k : tracks) {
                    int w = 0, h = 0;
                    track_frame_size(src.sizes[pic.grey.size()].first,
                                     src.sizes[pic.grey.size()].second, w, h);
                    pic.grey.push_back({w, h});
                    if (!lenses.empty()) used.push_back(lenses[(size_t)k]);
                }
                pic.lens = pic.grey;
            }
            rig = sfm::slam::rigFromCalibration(used, pic.lens);
            out.calibrated = !rig.lens.empty();
            if (rig.lens.empty()) {
                // Source pixels a lens is wide, and the focal a person gave in
                // them: a share of the written picture's width, which a
                // quarter turn makes the source's height.
                const int lens_w = std::max(1, pic.shape == TrackShape::Packed
                                                   ? src.sizes[0].first / look.packed_lenses
                                                   : src.sizes[0].first);
                const bool turned = pic.shape == TrackShape::Tracks && look.rotate % 180 != 0;
                const double said = stated.focal_px > 0 ? stated.focal_px / std::max(1e-6f, look.scale)
                                    : stated.focal * (turned ? src.sizes[0].second : lens_w);
                const double to_grey = (double)pic.lens[0].first / lens_w;
                // In this order: the last bit of a stated focal decides a
                // gyro fit that sits on its threshold.
                rig = sfm::slam::rigGuessed(pic.lens, (said > 0 ? said : tel.lens_focal) *
                                                          pic.lens[0].first / lens_w);
                if (rig.lens.size() == 1) rig.lens[0].fisheye = stated.fisheye;
                if (said > 0 && rig.lens.size() == 1) {
                    sfm::slam::TrackLens& l = rig.lens[0];
                    l.cam = sfm::Camera::defaultFor(0, l.cam.width, l.cam.height, said * to_grey,
                                                    stated.fisheye ? sfm::CamModel::OpenCVFisheye
                                                                   : sfm::CamModel::SimplePinhole);
                    l.stated = true;
                    l.exact = stated.exact;
                    sfm::slam::buildLensMask(l);
                    out.stated = true;
                    out.exact = stated.exact;
                }
            }
        }
        if (drawn && pic.shape != TrackShape::Sphere)
            maskDrawn(rig, *drawn, look, pic.shape == TrackShape::Tracks);
        fmt.sizes = pic.grey;
        pic.source = src.sizes;
        rig.readout = tel.frame_readout;
        out.lenses = (int)rig.lens.size();
        sfm::slam::TrackerOptions topt;
        topt.video_seconds = fps > 0 ? (double)frames_total / fps : 0;
        tracker = std::make_unique<sfm::slam::Tracker>(std::move(rig), topt,
                                                       have_imu ? &timeline : nullptr);
        if (!spirula::env("SLAM_NO_SIFT")) {
            std::string why;
            tracker->setKeys(sfm::slam::siftKeySource(2000, why));
            if (!why.empty() && spirula::env("SLAM_TRACE"))
                std::fprintf(stderr, "[slam] no keypoints, so no loops: %s\n", why.c_str());
        }
        if (live) {
            // Colour five times a second, for the points' colours and the
            // pictures; at 480 px and box-filtered down, not single pixels.
            fmt.rgb_every = std::max(1, (int)std::lround(0.2 * fps / fmt.stride));
            fmt.rgb_side = 480;
            live->reset();
            live->write([&](std::vector<TrackLiveChunk>&, std::vector<float>&, TrackLiveStatus& s) {
                s.frames = frames_total;
                s.fps = fps;
                s.lenses = out.lenses;
                s.calibrated = out.calibrated;
                s.imu = have_imu;
            });
            feed = std::make_unique<LiveFeed>(*live, *tracker, pic, have_imu ? &timeline : nullptr,
                                              t_start, fps, fmt.stride, frames_total);
            if (pic.shape == TrackShape::Tracks) feed->setTurn(look.rotate);
            tracker->watch([&](sfm::slam::TrackEvent e) { feed->on(e); });
        }
        return fmt;
    };

    std::vector<const uint8_t*> grey;
    Blindfold blind;
    GreyQueue queue([&](GreyInstant& at) {
        pic.lenses(at.grey, grey);
        if (blind.covers(at.index)) blind.cover(tracker->rig(), grey);
        tracker->push(at.index, sfm::telemetry_frame_time(tel.frame_times, fps, at.index) +
                                    0.5 * tel.frame_readout, grey);
        if (feed) feed->after(grey, at.rgb, at.index);
    });
    int64_t last = -1;
    const bool ok = decode(tracks, plan, queue.sink(), last, error);
    queue.finish();
    if (!ok) return false;
    if (!tracker) {
        error = "no frame of " + video + " could be read";
        return false;
    }
    tracker->finish();
    if (feed) feed->finish();
    out.trajectory = tracker->trajectory();
    out.rig = tracker->rig();
    out.points = tracker->chunkPoints();
    out.stats = tracker->stats();
    out.imu = have_imu;
    out.trajectory.fps = fps;
    // A lens a person gave as exact counts as the file's own would.
    out.trajectory.lens_from_file = out.calibrated || out.exact;
    if (pic.shape == TrackShape::Sphere) {
        // The dataset's pictures are the plan's views, not the two fisheyes
        // the camera was followed through: one lens a view, in folder order.
        out.trajectory.lenses.clear();
        for (const Pano360View& v : look.views) {
            sfm::slam::TrackedLens l;
            for (int k = 0; k < 9; k++) l.R[(size_t)k] = v.rot[k];
            out.trajectory.lenses.push_back(l);
        }
        if (out.trajectory.lenses.empty()) out.trajectory.lenses.push_back({});
    } else if (look.rotate % 360 != 0) {
        // The dataset's pictures are the followed ones turned (a phone held
        // upright). The file's own calibration is not carried over.
        sfm::slam::turnPictures(out.trajectory, look.rotate);
        out.trajectory.lens_from_file = out.exact;
    }
    {
        const sfm::Camera& cam = tracker->rig().lens[0].cam;
        if (!tracker->rig().full_sphere)
            out.fov = 2.0 * std::atan(0.5 * std::max(cam.width, cam.height) / cam.focal());
    }
    if (out.frames <= 0) out.frames = last + 1;
    out.seconds = (nn::now_ms() - t_start) / 1000.0;
    return true;
}

}  // namespace app
