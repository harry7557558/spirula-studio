// BagDecode.cpp -- see app/BagDecode.h.

#include "app/BagDecode.h"

#include "app/CubeLut.h"
#include "app/FramePick.h"
#include "app/FrameSharpness.h"
#include "core/AtomicFile.h"
#include "core/HardwareThreads.h"
#include "core/HostMemory.h"
#include "data/rosbag/RosImage.h"
#include "i18n/catalog/Rosbag.h"
#include "nn/core/Log.h"
#ifdef SS_TOOL_SFM
#include "sfm/core/Manifest.h"
#include "sfm/core/SensorLog.h"
#endif

#include <algorithm>
#include <cctype>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <functional>
#include <future>
#include <map>
#include <mutex>
#include <set>
#include <thread>

namespace fs = std::filesystem;

namespace app {

namespace rb = spirula::rosbag;
namespace rmsg = spirula::i18n::msg::rosbag;
using spirula::i18n::format;

namespace {

// Jobs run in submission order's spirit, results taken back in that order.
class Pool {
public:
    explicit Pool(unsigned n) {
        for (unsigned i = 0; i < std::max(1u, n); i++)
            threads_.emplace_back([this] {
                for (;;) {
                    std::function<void()> job;
                    {
                        std::unique_lock<std::mutex> lk(mu_);
                        cv_.wait(lk, [&] { return quit_ || !jobs_.empty(); });
                        if (jobs_.empty()) return;
                        job = std::move(jobs_.front());
                        jobs_.pop_front();
                    }
                    job();
                }
            });
    }
    ~Pool() {
        {
            std::lock_guard<std::mutex> lk(mu_);
            quit_ = true;
        }
        cv_.notify_all();
        for (std::thread& t : threads_) t.join();
    }
    template <class T>
    std::future<T> run(std::function<T()> f) {
        auto task = std::make_shared<std::packaged_task<T()>>(std::move(f));
        std::future<T> out = task->get_future();
        {
            std::lock_guard<std::mutex> lk(mu_);
            jobs_.push_back([task] { (*task)(); });
        }
        cv_.notify_one();
        return out;
    }
    size_t size() const { return threads_.size(); }

private:
    std::vector<std::thread> threads_;
    std::deque<std::function<void()>> jobs_;
    std::mutex mu_;
    std::condition_variable cv_;
    bool quit_ = false;
};

// One stem's messages, one per track that has a frame there.
struct Slot {
    std::vector<std::vector<uint8_t>> bytes;
    std::vector<uint8_t> have;
    size_t cost = 0;
    int got = 0;
};

size_t bag_available_bytes() {
    const auto mem = spirula::hostMemory();
    if (mem.available && mem.commit) return std::min(mem.available, mem.commit);
    return std::max(mem.available, mem.commit);
}

size_t pending_budget() {
    constexpr size_t MiB = size_t{1} << 20;
    const size_t available = bag_available_bytes();
    return available ? std::min(64 * MiB, available / 16) : 16 * MiB;
}

unsigned stage_threads(double bytes_per_worker, unsigned limit) {
    constexpr size_t MiB = size_t{1} << 20;
    const size_t available = bag_available_bytes();
    const size_t budget = available ? std::min(256 * MiB, available / 8) : 64 * MiB;
    return (unsigned)std::clamp(budget / std::max(bytes_per_worker, (double)MiB), 1.0, (double)limit);
}

unsigned read_threads(const rb::Bag& bag) {
    if (bag.info().format == rb::Format::Sqlite || bag.info().compression == "none") return 1;
    return std::max(1u, spirula::hardware_threads() / 4);
}

unsigned decode_cpu_threads(const BagTracks& b) {
    const bool encoded = std::any_of(b.topics.begin(), b.topics.end(), [&](int topic) {
        const auto conn = b.scan->topics[(size_t)topic].conn;
        return b.bag->connections()[conn].type != "sensor_msgs/msg/Image";
    });
    return std::max(1u, spirula::hardware_threads() / (encoded ? 3 : 8));
}

unsigned decode_threads(const BagTracks& b, const std::vector<int>& tracks, double scale) {
    double bytes = 0;
    for (int track : tracks) {
        const auto [w, h] = b.sizes[(size_t)track];
        // Input samples, RGB, conversion scratch and an extra ordered result.
        bytes += (double)w * h * (16 + 6 * scale * scale);
    }
    return stage_threads(bytes, decode_cpu_threads(b));
}

// Walks a group's messages in record order and hands each stem's bytes over
// once every track that has a frame there has sent it.
class StemFeed {
public:
    StemFeed(const BagTracks& b, const std::vector<int>& tracks, size_t budget)
        : b_(b), tracks_(tracks), budget_(budget) {
        const size_t n = tracks.size();
        ordinal_.assign(n, 0);
        kept_.assign(n, 0);
        need_.assign((size_t)b.frames, 0);
        for (size_t k = 0; k < n; k++)
            for (int64_t s : b.stem_of[(size_t)tracks[k]])
                if (s >= 0 && s < b.frames) need_[(size_t)s]++;
        for (size_t k = 0; k < n; k++) conn_to_track_[b.scan->topics[(size_t)b.topics[(size_t)tracks[k]]].conn] = (int)k;
    }
    std::vector<bool> want() const {
        std::vector<bool> w(b_.scan->topics.size(), false);
        for (auto& [conn, k] : conn_to_track_) w[conn] = true;
        return w;
    }
    int need(int64_t stem) const { return stem >= 0 && stem < (int64_t)need_.size() ? need_[(size_t)stem] : 0; }

    void take(const rb::Message& m, const std::function<bool(int64_t)>& wanted) {
        auto it = conn_to_track_.find(m.conn);
        if (it == conn_to_track_.end()) return;
        const size_t k = (size_t)it->second;
        const rb::TopicScan& t = b_.scan->topics[(size_t)b_.topics[(size_t)tracks_[k]]];
        const rb::Connection& c = b_.bag->connections()[m.conn];
        if (!rb::frame_message(c, m.data, m.size)) return;   // as the scan counted
        const uint64_t ord = ordinal_[k]++;
        if (ord >= t.keep.size() || !t.keep[ord]) return;
        const uint64_t j = kept_[k]++;
        const std::vector<int64_t>& map = b_.stem_of[(size_t)tracks_[k]];
        const int64_t stem = j < map.size() ? map[j] : -1;
        if (stem < 0 || !wanted(stem)) return;
        const auto it_pending = pending_.find(stem);
        const bool fresh = it_pending == pending_.end();
        const size_t overhead = fresh ? sizeof(Slot) + 64 + tracks_.size() * (sizeof(std::vector<uint8_t>) + 1) : 0;
        if (overhead > budget_ - pending_bytes_ || m.size > budget_ - pending_bytes_ - overhead) {
            overflow_ = true;
            return;
        }
        Slot& s = pending_[stem];
        if (s.bytes.empty()) {
            s.bytes.resize(tracks_.size());
            s.have.assign(tracks_.size(), 0);
        }
        if (!s.have[k]) {
            s.bytes[k].assign(m.data, m.data + m.size);
            s.have[k] = 1;
            s.got++;
            s.cost += overhead + m.size;
            pending_bytes_ += overhead + m.size;
        }
    }
    bool ready(int64_t stem) const {
        auto it = pending_.find(stem);
        const int got = it == pending_.end() ? 0 : it->second.got;
        return got >= need(stem);
    }
    Slot pop(int64_t stem) {
        Slot s;
        auto it = pending_.find(stem);
        if (it != pending_.end()) {
            s = std::move(it->second);
            pending_bytes_ -= s.cost;
            pending_.erase(it);
        }
        if (s.bytes.empty()) {
            s.bytes.resize(tracks_.size());
            s.have.assign(tracks_.size(), 0);
        }
        return s;
    }
    bool overflowed() const { return overflow_; }

private:
    const BagTracks& b_;
    const std::vector<int>& tracks_;
    std::map<uint32_t, int> conn_to_track_;
    std::vector<uint64_t> ordinal_, kept_;
    std::vector<int> need_;
    std::map<int64_t, Slot> pending_;
    size_t budget_, pending_bytes_ = 0;
    bool overflow_ = false;
};

bool read_slots(const BagTracks& b, const std::vector<int>& tracks, int64_t first, int64_t end,
                const std::function<bool(int64_t)>& wanted, const std::atomic<bool>* cancel,
                const std::function<bool(int64_t, Slot)>& submit, std::string& error) {
    if (first >= end) return true;
    bool stop = false;
    int64_t next = first;
    {
        StemFeed feed(b, tracks, pending_budget());
        rb::ReadOptions ro;
        ro.threads = read_threads(*b.bag);
        ro.cancel = cancel;
        if (!b.bag->read(feed.want(), [&](const rb::Message& m) {
                feed.take(m, [&](int64_t s) { return s >= next && s < end && wanted(s); });
                if (feed.overflowed()) return false;
                while (next < end && !stop) {
                    if (wanted(next) && feed.need(next) > 0) {
                        if (!feed.ready(next)) break;
                        stop = !submit(next, feed.pop(next));
                    }
                    ++next;
                }
                return !stop && next < end;
            }, error, ro))
            return false;
        if (stop || next == end) return true;
    }

    // A camera may be far ahead in storage order. Retrieve the tail by frame
    // reference once the pending queue cannot hold that lead.
    std::vector<std::vector<const rb::MessageRef*>> by_stem(tracks.size());
    for (size_t k = 0; k < tracks.size(); ++k) {
        const size_t track = (size_t)tracks[k];
        const auto& refs = b.scan->topics[(size_t)b.topics[track]].refs;
        const auto& stems = b.stem_of[track];
        by_stem[k].resize((size_t)(end - next));
        for (size_t i = 0; i < stems.size() && i < refs.size(); ++i)
            if (stems[i] >= next && stems[i] < end)
                by_stem[k][(size_t)(stems[i] - next)] = &refs[i];
    }
    rb::FetchCache cache(pending_budget());
    for (int64_t stem = next; stem < end; ++stem) {
        if (cancel && cancel->load()) {
            error = "cancelled";
            return false;
        }
        if (!wanted(stem)) continue;
        Slot slot;
        slot.bytes.resize(tracks.size());
        slot.have.resize(tracks.size());
        for (size_t k = 0; k < tracks.size(); ++k) {
            const auto* ref = by_stem[k][(size_t)(stem - next)];
            if (!ref) continue;
            if (!b.bag->fetch(*ref, slot.bytes[k], error, &cache)) return false;
            slot.cost += slot.bytes[k].size();
            slot.have[k] = 1;
            ++slot.got;
        }
        if (slot.got && !submit(stem, std::move(slot))) break;
    }
    return true;
}

// A 16-bit topic's shift, settled once on its first frame, whichever thread
// decodes that.
struct Depth16Shared {
    std::mutex mu;
    rb::Depth16 d;
};

bool decode_one(const rb::Connection& c, const std::vector<uint8_t>& bytes, Depth16Shared& d16,
                nn::Image& out, std::string& err) {
    rb::Rgb8 rgb;
    rb::Depth16 local;
    {
        std::lock_guard<std::mutex> lk(d16.mu);
        local = d16.d;
    }
    const bool first = local.shift < 0;
    if (!rb::decode_rgb8(c, bytes.data(), bytes.size(), rgb, &local, err)) return false;
    if (first) {
        std::lock_guard<std::mutex> lk(d16.mu);
        if (d16.d.shift < 0) d16.d = local;
    }
    out.width = rgb.width;
    out.height = rgb.height;
    out.channels = 3;
    out.data = std::move(rgb.rgb);
    return true;
}

void look_apply(const FrameExtractJob& o, const CubeLut* lut, nn::Image& im) {
    if (lut) apply_cube_lut(*lut, im.data.data(), (size_t)im.width * im.height, 1);
    if (o.scale > 0 && o.scale != 1.0f) {
        const int w = std::max(1, (int)std::lround(im.width * o.scale));
        const int h = std::max(1, (int)std::lround(im.height * o.scale));
        im = nn::resize_image(im, w, h);
    }
    const int turns = ((o.rotate / 90) % 4 + 4) % 4;
    if (turns) turn_pixels(sfm::ExifTransform{turns, false}, 3, im.data, im.width, im.height);
}

void luma_box(const uint8_t* rgb, int sw, int sh, int ow, int oh, uint8_t* out) {
    std::vector<float> y((size_t)sw * sh);
    for (size_t i = 0; i < y.size(); i++)
        y[i] = 0.299f * rgb[3 * i] + 0.587f * rgb[3 * i + 1] + 0.114f * rgb[3 * i + 2];
    for (int oy = 0; oy < oh; oy++) {
        const int y0 = (int)((int64_t)oy * sh / oh);
        const int y1 = std::min(sh, std::max(y0 + 1, (int)((int64_t)(oy + 1) * sh / oh)));
        for (int ox = 0; ox < ow; ox++) {
            const int x0 = (int)((int64_t)ox * sw / ow);
            const int x1 = std::min(sw, std::max(x0 + 1, (int)((int64_t)(ox + 1) * sw / ow)));
            float sum = 0.0f;
            for (int yy = y0; yy < y1; yy++)
                for (int xx = x0; xx < x1; xx++) sum += y[(size_t)yy * sw + xx];
            const float v = sum / float((x1 - x0) * (y1 - y0));
            out[(size_t)oy * ow + ox] = (uint8_t)std::min(255.0f, std::max(0.0f, v + 0.5f));
        }
    }
}

struct Decoded {
    int64_t stem = 0;
    std::vector<nn::Image> imgs;
    std::vector<uint8_t> have;     // a frame was published there for that track
    double score = 0;
    std::string err;
};

}  // namespace

std::string bag_sensor_dir(const FrameExtractJob& job) {
    if (!job.bag.sensor_dir.empty()) return job.bag.sensor_dir;
    fs::path dir(job.image_dir);
    if (dir.filename().empty()) dir = dir.parent_path();
    return (dir.parent_path() / "sensors" / dir.filename()).string();
}

bool bag_layout(const std::shared_ptr<rb::Bag>& bag, const std::shared_ptr<const rb::BagScan>& scan,
                const BagSelect& select, BagLayout& out, std::string& error) {
    out = BagLayout();
    const rb::BagScan& s = *scan;
    rb::Choice choice;
    if (!rb::choose(s, select.topics, select.imu, select.gps, select.rig, choice, error)) return false;
    out.imu = choice.imu;
    out.gps = choice.gps;
    const std::vector<int>& chosen = choice.topics;
    const std::vector<std::vector<int>>& groups = choice.groups;
    const std::vector<std::string>& folders = choice.folders;
    auto folder_of = [&](int topic) {
        return folders[(size_t)(std::find(chosen.begin(), chosen.end(), topic) - chosen.begin())];
    };
    for (const std::vector<int>& g : groups) {
        BagTracks b;
        b.bag = bag;
        b.scan = scan;
        const rb::TopicScan& ref = s.topics[(size_t)g[0]];
        b.frames = (int64_t)ref.stamps.size();
        b.fps = ref.frame_rate_hz();
        for (int topic : g) {
            const rb::TopicScan& t = s.topics[(size_t)topic];
            b.topics.push_back(topic);
            b.folders.push_back(folder_of(topic));
            b.sizes.push_back({t.width, t.height});
            std::vector<int64_t> stem_of(t.stamps.size(), -1), stamps((size_t)b.frames, 0);
            if (topic == g[0]) {
                for (size_t j = 0; j < stem_of.size(); j++) stem_of[j] = (int64_t)j;
                stamps = t.stamps;
            } else {
                int64_t mid = 0;
                const std::vector<int64_t> m = rb::rig_match(ref, t, mid);
                int64_t paired = 0;
                for (size_t i = 0; i < m.size(); i++) {
                    stamps[i] = m[i] >= 0 ? t.stamps[(size_t)m[i]] : ref.stamps[i] + mid;
                    if (m[i] >= 0) stem_of[(size_t)m[i]] = (int64_t)i, paired++;
                }
                const int64_t left = (int64_t)t.stamps.size() - paired;
                if (left * 50 > (int64_t)t.stamps.size())
                    out.notes.push_back(format(rmsg::note_rig_unpaired,
                                               {t.topic, (long long)left, (long long)t.stamps.size(), ref.topic,
                                                std::round(mid * 1e-4) / 100.0}));
            }
            b.stem_of.push_back(std::move(stem_of));
            b.stamps.push_back(std::move(stamps));
        }
        out.groups.push_back(std::move(b));
    }
    return true;
}

unsigned bag_writer_threads(const BagLayout& layout, const FrameExtractJob& job) {
    const double scale = job.scale > 0 ? job.scale : 1.0;
    double pixels = 0;
    unsigned reserved = 1;
    for (const BagTracks& group : layout.groups) {
        const unsigned reader = read_threads(*group.bag);
        const unsigned reading = reader > 1 ? reader + 1 : 1;
        reserved = std::max(reserved, reading + decode_cpu_threads(group));
        for (const auto& [w, h] : group.sizes)
            pixels = std::max(pixels, (double)w * h * scale * scale);
    }
    const unsigned cores = spirula::hardware_threads();
    const unsigned limit = job.threads > 0 ? (unsigned)spirula::limit_threads(job.threads)
                                           : cores > reserved ? cores - reserved : 1u;
    // Three queued RGB images, one active, and image encoder scratch.
    return stage_threads(16 * pixels, limit);
}

bool bag_written_lens(const FrameExtractJob& job, const rb::TopicScan& t, sfm::LensCalibration& out) {
    if (!job.bag.calibration || job.rotate % 360 != 0 || !rb::bag_lens(t, out)) return false;
    if (job.scale > 0 && job.scale != 1.0f) {
        const int w = std::max(1, (int)std::lround(out.width * job.scale));
        const int h = std::max(1, (int)std::lround(out.height * job.scale));
        const double sx = (double)w / out.width, sy = (double)h / out.height;
        out.fx *= sx, out.cx *= sx, out.fy *= sy, out.cy *= sy;
        out.width = w, out.height = h;
    }
    return true;
}

bool write_bag_sensors(BagLayout& layout, const FrameExtractJob& job, const std::string& dir,
                       std::string& error) {
#ifdef SS_TOOL_SFM
    std::error_code ec;
    fs::create_directories(dir, ec);
    std::set<std::string> said;
    for (BagTracks& g : layout.groups) {
        g.sensors.assign(g.topics.size(), "");
        for (size_t k = 0; k < g.topics.size(); k++) {
            std::vector<std::string> notes;
            const sfm::Telemetry tel =
                rb::bag_telemetry(*g.scan, g.topics[k], layout.imu, layout.gps, &notes, &g.stamps[k]);
            std::vector<sfm::LensCalibration> lenses;
            sfm::LensCalibration l;
            if (bag_written_lens(job, g.scan->topics[(size_t)g.topics[k]], l)) lenses.push_back(l);
            const std::string path = (fs::path(dir) / (g.folders[k] + sfm::kSensorLogExt)).string();
            const std::string text = sfm::sensor_log_text(tel, lenses);
            if (!spirula::write_file_atomic(path, text.data(), text.size())) {
                error = "cannot write " + path;
                return false;
            }
            g.sensors[k] = path;
            for (const std::string& n : notes)
                if (said.insert(n).second) layout.notes.push_back(n);
        }
    }
#else
    (void)layout;
    (void)job;
    (void)dir;
    (void)error;
#endif
    return true;
}

bool write_bag_manifest(const BagLayout& layout, const FrameExtractJob& job, const std::string& dir,
                        const std::vector<std::string>& tracks, std::string& path, std::string& error) {
#ifdef SS_TOOL_SFM
    sfm::Manifest m;
    std::error_code ec;
    auto rel = [&](const std::string& p) {
        const fs::path r = fs::relative(fs::absolute(p, ec), fs::absolute(dir, ec), ec);
        return ec || r.empty() ? fs::absolute(p, ec).generic_string() : r.generic_string();
    };
    m.image_dir = rel(job.image_dir);
    for (size_t gi = 0; gi < layout.groups.size(); gi++) {
        const BagTracks& g = layout.groups[gi];
        const rb::BagScan& s = *g.scan;
        for (size_t k = 0; k < g.topics.size(); k++) {
            const rb::TopicScan& t = s.topics[(size_t)g.topics[k]];
            sfm::LensCalibration lens;
            const bool stated = bag_written_lens(job, t, lens);
            // A model given wins; uncalibrated, a fisheye or panorama by its name is fitted as one.
            std::string model = job.bag.model_for(t.topic, g.folders[k]);
            if (model.empty()) model = stated ? rb::cli_model_name(t.calib.model) : rb::topic_lens_model(t, false);
            if (!model.empty()) {
                sfm::ManifestCamera c;
                c.prefix = g.folders[k];
                c.model = model;
                m.cameras.push_back(c);
            }
            sfm::ManifestCapture c;
            c.prefix = g.folders[k];
            c.telemetry = k < g.sensors.size() && !g.sensors[k].empty() ? rel(g.sensors[k]) : "";
            c.imu = layout.imu >= 0;
            c.gps = layout.gps >= 0;
            if (k == 0 && gi < tracks.size() && !tracks[gi].empty()) c.track = rel(tracks[gi]);
            if (!c.telemetry.empty() || !c.track.empty()) m.captures.push_back(c);
        }
        if (g.topics.size() < 2) continue;
        sfm::RigDef d;
        d.name = g.folders[0];
        // The rig is the first camera's frame; tf places the others in it
        // where each picture's frame_id is its own optical frame.
        auto optical = [&](std::string f) -> std::string {
            while (!f.empty() && f[0] == '/') f.erase(0, 1);
            if (f.find("optical") != std::string::npos) return f;
            for (const rb::TfEdge& e : s.tf)
                if (e.fixed && e.parent == f && e.child.find("optical") != std::string::npos) return e.child;
            return {};
        };
        std::set<std::string> frames;
        bool placed = true;
        std::vector<std::string> opt(g.topics.size());
        for (size_t k = 0; k < g.topics.size(); k++) {
            opt[k] = optical(s.topics[(size_t)g.topics[k]].frame_id);
            placed = placed && !opt[k].empty() && frames.insert(opt[k]).second;
        }
        for (size_t k = 0; k < g.topics.size(); k++) {
            sfm::RigMemberDef md;
            md.prefix = g.folders[k];
            rb::Transform T;
            if (placed && rb::tf_between(s, opt[k], opt[0], T)) {
                md.has_ext = true;
                for (int i = 0; i < 9; i++) md.ext.R[(size_t)i] = T.R[i];
                md.ext.t = {T.t[0], T.t[1], T.t[2]};
                md.ext_fixed = false;
            }
            d.members.push_back(md);
        }
        m.rigs.push_back(d);
    }
    fs::create_directories(dir, ec);
    path = (fs::path(dir) / "manifest.yaml").string();
    const std::string text = sfm::manifest_write(m);
    if (!spirula::write_file_atomic(path, text.data(), text.size())) {
        error = "cannot write " + path;
        return false;
    }
#else
    (void)layout;
    (void)job;
    (void)dir;
    (void)tracks;
    (void)error;
    path.clear();
#endif
    return true;
}

bool decode_lockstep_bag(const FrameExtractJob& o, const FrameExtractSinks& sinks, const BagTracks& b,
                         const std::vector<int>& tracks, bool convert, const std::vector<int64_t>& plan,
                         FrameExtractStats& t, std::string& error, const InstantSink& on_frame) {
    const size_t n = tracks.size();
    std::shared_ptr<const CubeLut> lut;
    if (convert && !o.lut.empty()) {
        lut = cube_lut_cached(o.lut, error);
        if (!lut) return false;
    }
    const FrameSpan span = clip_frames(o, b.fps);
    SelectClock clock{o.keep, o.skip, plan, 0};
    clock.span = span;
    // Which stems are read, settled before reading: the feed keeps only their bytes.
    std::vector<uint8_t> cand((size_t)b.frames, 0);
    {
        SelectClock c = clock;
        for (int64_t i = span.first; i < b.frames && !span.past(i); i++) cand[(size_t)i] = c.candidate(i);
    }
    const int64_t stop_at = plan.empty() ? b.frames : std::min<int64_t>(b.frames, *std::max_element(plan.begin(), plan.end()) + 1);
    const int keep = o.keep;
    PickRule rule{o.blur_reject, o.blur_neighbour, o.similar_bits};
    const bool judge = rule.on() || (bool)sinks.judged;
    std::unique_ptr<EdgeMeter> meter;
    if (rule.max_blur > 0.0f) meter = std::make_unique<EdgeMeter>();
    std::vector<Depth16Shared> d16(n);
    std::vector<const rb::Connection*> conn(n);
    for (size_t k = 0; k < n; k++)
        conn[k] = &b.bag->connections()[b.scan->topics[(size_t)b.topics[(size_t)tracks[k]]].conn];

    Pool pool(decode_threads(b, tracks, convert && o.scale > 0 ? o.scale : 1.0));
    std::deque<std::pair<size_t, std::future<Decoded>>> queue;
    size_t queued_bytes = 0;
    const size_t budget = pending_budget();
    std::vector<nn::Image> best;
    double best_score = -1;
    int64_t best_index = -1;
    bool held = false, stop = false;
    int written = 0;
    const size_t limit = pool.size();
    auto consume = [&](bool all) {
        while (!queue.empty() && !stop &&
               (all || queue.size() > limit || queued_bytes > budget ||
                queue.front().second.wait_for(std::chrono::seconds(0)) == std::future_status::ready)) {
            Decoded d = queue.front().second.get();
            queued_bytes -= queue.front().first;
            queue.pop_front();
            if (!d.err.empty()) log_line(sinks, "frame " + std::to_string(d.stem) + ": " + d.err);
            // Whatever was published at the instant read, or nothing of it written.
            bool whole = d.have.size() == d.imgs.size() && !d.imgs.empty() && !d.imgs[0].empty();
            for (size_t k = 0; k < d.imgs.size() && whole; k++) whole = !d.have[k] || !d.imgs[k].empty();
            t.decoded = d.stem + 1 - span.first;
            if (keep != 0) t.measured++;
            if (sinks.progress && t.decoded % 32 == 0) sinks.progress(t.written, t.decoded);
            clock.candidate(d.stem);
            if (whole && (!held || d.score > best_score)) {
                best = std::move(d.imgs);
                best_score = d.score;
                best_index = d.stem;
                held = true;
            }
            if (!clock.step(d.stem) || !held) continue;
            held = false;
            if (judge) {
                FramePick p;
                p.index = best_index;
                measure_pick(p, best[0].data.data(), best[0].width, best[0].height, meter.get());
                rule.judge(p);
                if (sinks.judged) sinks.judged(p, best[0]);
                if (p.verdict != PickVerdict::Kept) {
                    ++(p.verdict == PickVerdict::Blurry ? t.blurry : t.similar);
                    continue;
                }
            }
            std::string err;
            if (!on_frame(best, best_index, err)) {
                log_line(sinks, "frame " + std::to_string(best_index) + ": " + err);
            } else {
                ++written;
                if (sinks.progress) sinks.progress(t.written, t.decoded);
                if (o.max_frames > 0 && written >= o.max_frames) stop = true;
            }
        }
    };

    auto submit = [&](int64_t stem, Slot frames) {
        auto slot = std::make_shared<Slot>(std::move(frames));
        queued_bytes += slot->cost;
        queue.emplace_back(slot->cost, pool.run<Decoded>([&, slot, stem] {
            Decoded d;
            d.stem = stem;
            d.imgs.resize(n);
            d.have = slot->have;
            for (size_t k = 0; k < n; k++) {
                if (!slot->have[k]) continue;
                std::string err;
                if (!decode_one(*conn[k], slot->bytes[k], d16[k], d.imgs[k], err)) {
                    d.err = err;
                    d.imgs[k] = nn::Image();
                    continue;
                }
                if (convert) look_apply(o, lut.get(), d.imgs[k]);
                if (keep != 0)
                    d.score += sharpness_score(d.imgs[k].data.data(), d.imgs[k].width, d.imgs[k].height);
            }
            return d;
        }));
        consume(false);
        return !stop;
    };
    const double t0 = nn::now_ms();
    if (!read_slots(b, tracks, span.first, std::min(stop_at, span.end >= 0 ? span.end : b.frames),
                    [&](int64_t stem) { return cand[(size_t)stem]; }, sinks.cancel, submit, error))
        return false;
    consume(true);
    t.decode += nn::now_ms() - t0;
    if (sinks.cancel && sinks.cancel->load()) {
        error = "cancelled";
        return false;
    }
    return true;
}

bool decode_grey_bag(const FrameExtractJob& o, const FrameExtractSinks& sinks, const BagTracks& b,
                     const std::vector<int>& tracks, const GreyPlan& plan, const GreySink& on_frame,
                     int64_t& last, std::string& error) {
    last = -1;
    const size_t n = tracks.size();
    GreySource src;
    src.fps = b.fps;
    src.frames = b.frames;
    for (int k : tracks) src.sizes.push_back(b.sizes[(size_t)k]);
    src.span = clip_frames(o, src.fps);
    const GreyFormat fmt = plan(src);
    if (fmt.sizes.size() != n) {
        error = "grey scan: no size for a track";
        return false;
    }
    const int stride = std::max(1, fmt.stride);
    const bool colour = fmt.rgb_every > 0 && fmt.rgb_side > 0;
    std::vector<Depth16Shared> d16(n);
    std::vector<const rb::Connection*> conn(n);
    for (size_t k = 0; k < n; k++)
        conn[k] = &b.bag->connections()[b.scan->topics[(size_t)b.topics[(size_t)tracks[k]]].conn];
    Pool pool(decode_threads(b, tracks, 1.0));
    std::deque<std::pair<size_t, std::future<GreyInstant>>> queue;
    size_t queued_bytes = 0;
    const size_t budget = pending_budget();
    int64_t delivered = 0;
    bool stop = false;
    const size_t limit = pool.size();
    auto consume = [&](bool all) {
        while (!queue.empty() && !stop &&
               (all || queue.size() > limit || queued_bytes > budget ||
                queue.front().second.wait_for(std::chrono::seconds(0)) == std::future_status::ready)) {
            GreyInstant at = queue.front().second.get();
            queued_bytes -= queue.front().first;
            queue.pop_front();
            bool whole = true;
            for (const std::vector<uint8_t>& g : at.grey) whole = whole && !g.empty();
            if (!whole) continue;
            last = at.index;
            if (sinks.scanning) sinks.scanning(at.index + 1 - src.span.first, src.span.length(src.frames));
            if (!on_frame(at)) stop = true;
        }
    };

    auto submit = [&](int64_t stem, Slot frames) {
        auto slot = std::make_shared<Slot>(std::move(frames));
        const bool coloured = colour && delivered++ % fmt.rgb_every == 0;
        queued_bytes += slot->cost;
        queue.emplace_back(slot->cost, pool.run<GreyInstant>([&, slot, stem, coloured] {
            GreyInstant at;
            at.index = stem;
            at.grey.resize(n);
            if (coloured) at.rgb.resize(n);
            for (size_t k = 0; k < n; k++) {
                nn::Image im;
                std::string err;
                if (!slot->have[k] || !decode_one(*conn[k], slot->bytes[k], d16[k], im, err)) continue;
                const int gw = fmt.sizes[k].first, gh = fmt.sizes[k].second;
                at.grey[k].resize((size_t)gw * gh);
                luma_box(im.data.data(), im.width, im.height, gw, gh, at.grey[k].data());
                if (coloured) {
                    const double sc = std::min(1.0 / 3.0, (double)fmt.rgb_side / std::max(1, std::max(im.width, im.height)));
                    at.rgb[k] = nn::resize_image(im, std::max(1, (int)(im.width * sc)), std::max(1, (int)(im.height * sc)));
                }
            }
            return at;
        }));
        consume(false);
        return !stop;
    };
    if (!read_slots(b, tracks, src.span.first, src.span.end >= 0 ? std::min(b.frames, src.span.end) : b.frames,
                    [&](int64_t stem) { return stem % stride == 0; }, sinks.cancel, submit, error))
        return false;
    consume(true);
    if (sinks.cancel && sinks.cancel->load()) {
        error = "cancelled";
        return false;
    }
    return true;
}

bool bag_frame(rb::Bag& bag, const rb::BagScan& scan, int topic, int64_t index, nn::Image& out,
               std::string& error) {
    out = nn::Image();
    if (topic < 0 || topic >= (int)scan.topics.size()) {
        error = "no such topic";
        return false;
    }
    const rb::TopicScan& t = scan.topics[(size_t)topic];
    if (index < 0 || index >= (int64_t)t.refs.size()) {
        error = "no such frame";
        return false;
    }
    std::vector<uint8_t> bytes;
    if (!bag.fetch(t.refs[(size_t)index], bytes, error)) return false;
    Depth16Shared d16;
    return decode_one(bag.connections()[t.conn], bytes, d16, out, error);
}

}  // namespace app
