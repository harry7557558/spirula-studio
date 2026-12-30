#pragma once

// TrackLive -- a camera-tracking pass (app/FrameTrack.h) as it runs, for a
// panel that draws it.
//
// The tracking thread appends as it goes and a viewer on another thread takes
// what is new since it last looked: a path a frame longer costs twelve bytes
// to hand over, and only a chunk whose frame was re-fitted (the accelerometer
// puts it in metres and upright every few seconds) is copied whole. Each
// chunk is in its own frame; nothing here places one beside another. Pictures
// of the video are kept as JPEG and fetched one at a time.

#include <algorithm>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace app {

struct TrackLiveChunk {
    std::vector<float> path;      // xyz per posed frame, in source order
    std::vector<int64_t> frame;   // ... and the source frame each one is
    std::vector<float> cloud;     // xyz per map point that will not move again
    std::vector<uint8_t> rgb;     // ... and its colour, three bytes a point
    uint32_t epoch = 0;           // raised when they were rewritten, not appended to
    bool closed = false;          // as it will be written
    bool metric = false;          // one unit is a metre
    bool upright = false;         // +Z is up
    int64_t first = 0, last = 0;  // source frames
};

struct TrackLiveStatus {
    int64_t frame = -1;         // the source frame read last
    int64_t frames = 0;         // of the video; 0 unknown
    int64_t posed = 0, keyframes = 0;
    double fps = 0;             // of the video
    double seconds = 0;         // the pass so far
    int open = -1;              // the chunk being followed, -1 between chunks
    bool following = false;     // the last frame was posed
    bool searching = false;     // the lens is still being worked out
    float rig[12] = {1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};   // world <- rig rows, then centre
    int lenses = 0;
    bool calibrated = false, imu = false;
    // 1 a LiDAR's sweeps followed alone, 2 the cameras that ride one.
    int lidar = 0;
    // The LiDAR's cloud being built: sweeps laid of how many; -1 outside it.
    int64_t laid = -1, sweeps = 0;
    bool done = false;
};

// A picture of the video at one source frame, the lenses side by side.
struct TrackLivePicture {
    int64_t frame = -1;
    int w = 0, h = 0;
    std::vector<uint8_t> jpeg;
    std::vector<std::string> files;   // read from these where there is no `jpeg`
};

// How the frames will be kept, so a plan can be drawn before it is made.
struct TrackLivePlanRule {
    double overlap = 0.8;
    int keep = 1;               // the sharpness window, source frames
    int fallback = 0;           // source frames between kept ones where untracked; 0 = half a second
};

class TrackLive {
public:
    // ---- the tracking thread ----
    void reset() {
        std::lock_guard<std::mutex> lk(mu_);
        chunks_.clear();
        live_.clear();
        status_ = TrackLiveStatus();
        pictures_.clear();
        plan_.clear();
        plan_final_ = false;
        serial_++;
        generation_++;
    }
    template <typename F>
    void write(F&& edit) {
        std::lock_guard<std::mutex> lk(mu_);
        edit(chunks_, live_, status_);
        serial_++;
    }
    void addPicture(TrackLivePicture p) {
        std::lock_guard<std::mutex> lk(mu_);
        pictures_.push_back(std::move(p));
        serial_++;
    }
    // The frames the run keeps: a guess while the pass runs, then the plan.
    void setPlan(std::vector<int64_t> plan, bool final) {
        std::lock_guard<std::mutex> lk(mu_);
        if (plan_final_ && !final) return;
        plan_ = std::move(plan);
        plan_final_ = final;
        serial_++;
    }
    void setPlanRule(const TrackLivePlanRule& r) {
        std::lock_guard<std::mutex> lk(mu_);
        rule_ = r;
    }
    TrackLivePlanRule planRule() const {
        std::lock_guard<std::mutex> lk(mu_);
        return rule_;
    }

    // ---- a viewer ----
    // What a viewer keeps between looks, starting from a default one.
    struct View {
        std::vector<TrackLiveChunk> chunks;
        std::vector<float> live;          // xyz of the points the tracker is solving for now
        TrackLiveStatus status;
        std::vector<int64_t> pictures;    // the source frame of each picture held
        std::vector<int64_t> plan;
        bool plan_final = false;
        uint64_t serial = 0;              // moves with every write
        uint64_t generation = 0;
    };
    // False when nothing changed since `v` was last brought up to date.
    bool read(View& v) const {
        std::lock_guard<std::mutex> lk(mu_);
        if (v.serial == serial_ && v.generation == generation_) return false;
        if (v.generation != generation_) {
            v.chunks.clear();
            v.pictures.clear();
        }
        v.chunks.resize(chunks_.size());
        for (size_t i = 0; i < chunks_.size(); i++) {
            const TrackLiveChunk& from = chunks_[i];
            TrackLiveChunk& to = v.chunks[i];
            const bool whole = to.epoch != from.epoch || to.path.size() > from.path.size() ||
                               to.cloud.size() > from.cloud.size();
            if (whole) {
                to = from;
                continue;
            }
            append(to.path, from.path);
            append(to.frame, from.frame);
            append(to.cloud, from.cloud);
            append(to.rgb, from.rgb);
            to.closed = from.closed;
            to.metric = from.metric;
            to.upright = from.upright;
            to.first = from.first;
            to.last = from.last;
        }
        for (size_t i = v.pictures.size(); i < pictures_.size(); i++)
            v.pictures.push_back(pictures_[i].frame);
        v.live = live_;
        v.status = status_;
        if (v.plan.size() != plan_.size() || v.plan_final != plan_final_) v.plan = plan_;
        v.plan_final = plan_final_;
        v.serial = serial_;
        v.generation = generation_;
        return true;
    }
    // The picture at or before source frame `frame`, else the first one.
    bool picture(int64_t frame, TrackLivePicture& out) const {
        std::lock_guard<std::mutex> lk(mu_);
        if (pictures_.empty()) return false;
        auto it = std::upper_bound(pictures_.begin(), pictures_.end(), frame,
                                   [](int64_t f, const TrackLivePicture& p) { return f < p.frame; });
        out = it == pictures_.begin() ? pictures_.front() : *(it - 1);
        return true;
    }

private:
    template <typename T>
    static void append(std::vector<T>& to, const std::vector<T>& from) {
        if (from.size() > to.size()) to.insert(to.end(), from.begin() + (std::ptrdiff_t)to.size(), from.end());
    }

    mutable std::mutex mu_;
    std::vector<TrackLiveChunk> chunks_;
    std::vector<float> live_;
    TrackLiveStatus status_;
    std::vector<TrackLivePicture> pictures_;
    std::vector<int64_t> plan_;
    bool plan_final_ = false;
    TrackLivePlanRule rule_;
    uint64_t serial_ = 0, generation_ = 0;
};

// Every video's pass of one run, in the order the run lists its inputs.
class TrackLiveSet {
public:
    struct Pass {
        std::string name;
        std::string file;   // the track it writes, or was read from
        int order = 0;
        TrackLive live;
    };
    // Where input `order`'s pass reports; the caller holds it while it runs.
    // Takes the place of an earlier pass of the same file.
    std::shared_ptr<Pass> begin(const std::string& name, int order, const std::string& file) {
        std::lock_guard<std::mutex> lk(mu_);
        auto p = std::make_shared<Pass>();
        p->name = name;
        p->file = file;
        p->order = order;
        passes_.erase(std::remove_if(passes_.begin(), passes_.end(),
                                     [&](const std::shared_ptr<Pass>& q) { return q->file == file; }),
                      passes_.end());
        insert(p);
        return p;
    }
    // A pass read back from disk.
    void add(const std::shared_ptr<Pass>& p) {
        std::lock_guard<std::mutex> lk(mu_);
        insert(p);
    }
    void clear() {
        std::lock_guard<std::mutex> lk(mu_);
        passes_.clear();
        serial_++;
    }
    std::vector<std::shared_ptr<Pass>> passes() const {
        std::lock_guard<std::mutex> lk(mu_);
        return passes_;
    }
    bool empty() const {
        std::lock_guard<std::mutex> lk(mu_);
        return passes_.empty();
    }

private:
    void insert(const std::shared_ptr<Pass>& p) {
        auto at = std::upper_bound(passes_.begin(), passes_.end(), p->order,
                                   [](int o, const std::shared_ptr<Pass>& q) { return o < q->order; });
        passes_.insert(at, p);
        serial_++;
    }

    mutable std::mutex mu_;
    std::vector<std::shared_ptr<Pass>> passes_;
    uint64_t serial_ = 0;
};

}  // namespace app
