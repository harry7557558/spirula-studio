#include "data/LidarRays.h"
#include "core/BufferedFile.h"
#include "core/HostMemory.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <random>
#include <sstream>
#include <unordered_set>

namespace spirula {

LidarWeightSchedule::LidarWeightSchedule(const TrainConfig& c) {
    const int total = std::max(0, c.num_iterations);
    const auto steps = [total](float value) {
        if (!(value > 0) || total == 0) return 0;
        if (value < 1) return std::max(1, (int)std::round((double)value * total));
        return (int)std::min<double>(total, value);
    };
    fixed_steps = c.lidar_supervision_stop_iter > 0 ? steps(c.lidar_supervision_stop_iter) : total;
    const float decay = c.lidar_supervision_decay_iters;
    decay_steps = std::min(total - fixed_steps, decay < 0 ? total : steps(decay));
    fixed = c.lidar_supervision_weight;
    start = c.lidar_supervision_weight2 < 0 ? fixed : c.lidar_supervision_weight2;
    minimum = std::min(start, c.lidar_supervision_weight2_end);
}

float LidarWeightSchedule::weight(int step) const {
    if (step < fixed_steps) return fixed;
    if (decay_steps == 0) return 0;
    // Include both endpoints. A one-step tail uses the minimum.
    const int offset = step - fixed_steps;
    if (offset >= decay_steps - 1) return minimum;
    const double t = (double)offset / (decay_steps - 1);
    return (float)(minimum + ((double)start - minimum) * 0.5 * (1 + std::cos(3.141592653589793 * t)));
}

double LidarRays::delta(const Frame& f, const uint8_t* p, double* d) const {
    double r2 = 0;
    for (int k = 0; k < 3; ++k) {
        d[k] = layout_.get<int32_t>(p + 4 * k) * layout_.scale[k] + layout_.shift[k] - f.xyz[k];
        r2 += d[k] * d[k];
    }
    return r2;
}

LidarRays::LidarRays(const TrainConfig& c, const std::array<double, 3>& center)
    : schedule(c), center_(center), scale_(c.relative_scale.value_or(1.f)), seed_(c.lidar_sample_seed), rays_(c.lidar_num_rays) {
    namespace fs = std::filesystem;
    const fs::path dir = fs::path(c.data) / c.lidar_dir;
    const std::string poses = (dir / c.lidar_poses_file).string();
    const std::string las = (dir / c.lidar_las_file).string();
    for (float v : {scale_, c.lidar_min, c.lidar_max, c.lidar_supervision_weight,
                    c.lidar_supervision_stop_iter, c.lidar_supervision_weight2,
                    c.lidar_supervision_weight2_end, c.lidar_supervision_decay_iters})
        if (!std::isfinite(v)) throw std::runtime_error("LiDAR-RT: non-finite parameter");
    const double lo = std::max(0.2, (double)c.lidar_min), hi = c.lidar_max;
    if (rays_ < 1 || rays_ > 16777216 || c.lidar_update_every < 1 || seed_ < 0 ||
        scale_ <= 0 || c.lidar_min <= 0 || hi <= lo || c.lidar_supervision_weight < 0 ||
        c.lidar_supervision_weight2_end < 0 || (c.lidar_loss_mode != "l1" && c.lidar_loss_mode != "log_l1"))
        throw std::runtime_error("LiDAR-RT: check ray count, update interval, scale, range, loss and weights");
    std::ifstream in(poses);
    if (!in) throw std::runtime_error("LiDAR-RT: cannot open " + poses);
    std::string line;
    while (std::getline(in, line)) {
        std::istringstream row(line.substr(0, line.find('#')));
        if ((row >> std::ws).eof()) continue;
        double v[8];
        for (auto& x : v)
            if (!(row >> x) || !std::isfinite(x))
                throw std::runtime_error(poses + ": expected timestamp x y z qw qx qy qz");
        if (!(row >> std::ws).eof() || (!frames_.empty() && v[0] <= frames_.back().time))
            throw std::runtime_error(poses + ": expected 8 columns and strictly increasing times");
        frames_.push_back({v[0], {v[1], v[2], v[3]}, 0, false, {}});
    }
    if (frames_.empty() || !in.eof()) throw std::runtime_error(poses + ": missing or incomplete trajectory");
    const auto error = file_.open(las);
    if (!error.empty()) throw std::runtime_error(las + ": " + error);
    layout_.parse(file_.data(), file_.size(), las);
    const auto& l = layout_;
    for (int a = 0; a < 3; ++a)
        if (!std::isfinite(l.scale[a]) || l.scale[a] <= 0 || !std::isfinite(l.shift[a]))
            throw std::runtime_error(las + ": invalid LAS scale or offset");
    if (l.format == 0 || l.format == 2) throw std::runtime_error(las + ": LAS must include gps_time");
    if (!l.count || l.offset < 227 || l.offset > file_.size() || l.count > (file_.size() - l.offset) / l.record)
        throw std::runtime_error(las + ": empty or truncated LAS");
    // Scan in bounded chunks so indexing does not fault the entire LAS into
    // the mapping used for random access during training.
    std::ifstream input(las, std::ios::binary);
    input.seekg(l.offset);
    const size_t chunk = std::min<uint64_t>(l.count, kFileBufferBytes / l.record);
    std::vector<uint8_t> block(chunk * l.record);
    const auto budget = availableRamBytes() / 4;
    uint64_t spans = 0, next = 0;
    Frame* frame = nullptr;
    uint64_t first = 0, end = 0;
    for (uint64_t i = 0; i < l.count; ++i) {
        if (i == end) {
            first = i;
            end = std::min<uint64_t>(i + chunk, l.count);
            if (!input.read(reinterpret_cast<char*>(block.data()), (end - first) * l.record))
                throw std::runtime_error(las + ": failed to read LAS records");
        }
        const auto* record = block.data() + (i - first) * l.record;
        const double t = l.get<double>(record + (l.format < 6 ? 20 : 22));
        if (!frame || frame->stamp != t) {
            auto it = std::lower_bound(frames_.begin(), frames_.end(), t,
                [](const Frame& f, double time) { return f.time < time; });
            const bool tie = it != frames_.begin() && it != frames_.end() && t - it[-1].time == it->time - t;
            if (it == frames_.end() || (it != frames_.begin() && t - it[-1].time < it->time - t)) --it;
            if (!std::isfinite(t) || tie || std::abs(it->time - t) > 0.5e-6)
                throw std::runtime_error(las + ": no unique matching pose for gps_time at point " + std::to_string(i));
            if (it->seen && it->stamp != t)
                throw std::runtime_error(las + ": distinct LAS gps_time values map to one pose");
            it->seen = true;
            it->stamp = t;
            frame = &*it;
            next = 0;
        }
        double d[3];
        const double r2 = delta(*frame, record, d);
        if (!(r2 >= lo * lo && r2 <= hi * hi)) continue;
        auto& v = frame->spans;
        if (v.empty() || next != i) {
            if (++spans > budget / (2 * sizeof(Span))) throw std::runtime_error(las + ": frame index exceeds RAM budget");
            v.push_back({i, v.empty() ? 0 : v.back().end});
        }
        ++v.back().end;
        next = i + 1;
    }
    frames_.erase(std::remove_if(frames_.begin(), frames_.end(),
        [](const Frame& f) { return f.spans.empty(); }), frames_.end());
    if (frames_.empty()) throw std::runtime_error(las + ": no returns within LiDAR range");
}

const std::vector<float>& LidarRays::sample(int step) {
    std::mt19937_64 rng((uint64_t)seed_ + step);
    const auto pick = [&](uint64_t n) { return std::uniform_int_distribution<uint64_t>(0, n - 1)(rng); };
    // Choose one pose timestamp, then sample from all its spans in file order.
    const auto& f = frames_[pick(frames_.size())];
    pose_time_ = f.time;
    gps_time_ = f.stamp;
    const uint64_t count = f.spans.back().end, n = std::min<uint64_t>(count, rays_);
    offsets_.clear();
    // Same Floyd draws for both paths. For typical scans, a reusable mask
    // avoids one hash allocation per return and gives file order directly.
    if (count > n && count <= 16*n) {
        selected_.assign(count, 0);
        for (uint64_t j = count - n; j < count; ++j) {
            const uint64_t k = pick(j + 1);
            selected_[selected_[k] ? j : k] = 1;
        }
        offsets_.reserve(n);
        for (uint64_t j = 0; j < count; ++j)
            if (selected_[j]) offsets_.push_back(j);
    } else if (count > n) {
        std::unordered_set<uint64_t> chosen;
        chosen.reserve(n);
        for (uint64_t j = count - n; j < count; ++j) {
            const uint64_t k = pick(j + 1);
            if (chosen.insert(k).second) offsets_.push_back(k);
            else { chosen.insert(j); offsets_.push_back(j); }
        }
        std::sort(offsets_.begin(), offsets_.end());
    }
    batch_.resize(4 * (n + 1));
    for (int a = 0; a < 3; ++a) batch_[a] = (float)((f.xyz[a] - center_[a]) * scale_);
    batch_[3] = scale_;
    size_t span = 0;
    for (uint64_t i = 0; i < n; ++i) {
        const uint64_t off = count > n ? offsets_[i] : i;
        while (off >= f.spans[span].end) ++span;
        const uint64_t row = f.spans[span].first + off - (span ? f.spans[span - 1].end : 0);
        double d[3];
        const auto* record = file_.data() + layout_.offset + row * layout_.record;
        const double range = std::sqrt(delta(f, record, d));
        for (int a = 0; a < 3; ++a) batch_[4 * i + 4 + a] = (float)(d[a] / range);
        batch_[4 * i + 7] = (float)range;
    }
    return batch_;
}

}  // namespace spirula
