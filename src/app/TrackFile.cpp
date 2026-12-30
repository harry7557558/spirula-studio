// TrackFile.cpp -- see TrackFile.h.

#include "app/TrackFile.h"

#include "sfm/slam/Trajectory.h"

#include <cstring>
#include <filesystem>
#include <fstream>
#include <utility>

namespace fs = std::filesystem;

namespace app {

namespace {

constexpr char kMagic[4] = {'S', 'S', 'T', 'M'};
constexpr uint32_t kVersion = 1;
constexpr uint64_t kPointBytes = 3 * sizeof(float) + 3;

struct Head {
    char magic[4];
    uint32_t version, imu, chunks;
    int64_t frame, frames, posed;   // TrackLiveStatus's
};

// Which chunk of which track the points are of: its frames, and how many.
struct ChunkHead {
    int64_t first, last;
    uint64_t poses, points;
};

ChunkHead head_of(const TrackLiveChunk& c) {
    return {c.first, c.last, c.path.size() / 3, c.cloud.size() / 3};
}

// The points onto `chunks`, all of them or none.
bool read_map(const std::string& path, std::vector<TrackLiveChunk>& chunks, TrackLiveStatus& status) {
    std::error_code ec;
    uint64_t left = fs::file_size(path, ec);
    std::ifstream f(path, std::ios::binary);
    Head h{};
    if (ec || !f || left < sizeof h || !f.read((char*)&h, sizeof h)) return false;
    if (std::memcmp(h.magic, kMagic, sizeof kMagic) != 0 || h.version != kVersion ||
        h.chunks != chunks.size())
        return false;
    left -= sizeof h;
    std::vector<std::pair<std::vector<float>, std::vector<uint8_t>>> read(chunks.size());
    for (size_t i = 0; i < chunks.size(); i++) {
        ChunkHead c{};
        const ChunkHead want = head_of(chunks[i]);
        if (left < sizeof c || !f.read((char*)&c, sizeof c)) return false;
        left -= sizeof c;
        if (c.first != want.first || c.last != want.last || c.poses != want.poses ||
            c.points > left / kPointBytes)
            return false;
        left -= c.points * kPointBytes;
        read[i].first.resize((size_t)c.points * 3);
        read[i].second.resize((size_t)c.points * 3);
        f.read((char*)read[i].first.data(), (std::streamsize)(c.points * 3 * sizeof(float)));
        f.read((char*)read[i].second.data(), (std::streamsize)(c.points * 3));
        if (!f) return false;
    }
    for (size_t i = 0; i < chunks.size(); i++) {
        chunks[i].cloud = std::move(read[i].first);
        chunks[i].rgb = std::move(read[i].second);
    }
    status.imu = h.imu != 0;
    status.frame = h.frame;
    status.frames = h.frames;
    status.posed = h.posed;
    return true;
}

}  // namespace

std::string track_map_file(const std::string& track_file) {
    return fs::path(track_file).replace_extension(".trackmap").string();
}

bool write_track_map(const std::string& track_file, const TrackLive& live) {
    TrackLive::View v;
    live.read(v);
    const fs::path path = track_map_file(track_file);
    const fs::path part = path.string() + ".part";
    std::error_code ec;
    {
        std::ofstream f(part, std::ios::binary | std::ios::trunc);
        Head h{};
        std::memcpy(h.magic, kMagic, sizeof kMagic);
        h.version = kVersion;
        h.imu = v.status.imu ? 1 : 0;
        h.chunks = (uint32_t)v.chunks.size();
        h.frame = v.status.frame;
        h.frames = v.status.frames;
        h.posed = v.status.posed;
        f.write((const char*)&h, sizeof h);
        for (const TrackLiveChunk& c : v.chunks) {
            const ChunkHead ch = head_of(c);
            std::vector<uint8_t> rgb = c.rgb;
            rgb.resize(c.cloud.size(), 160);
            f.write((const char*)&ch, sizeof ch);
            f.write((const char*)c.cloud.data(), (std::streamsize)(ch.points * 3 * sizeof(float)));
            f.write((const char*)rgb.data(), (std::streamsize)(ch.points * 3));
        }
        f.close();
        if (!f) {
            fs::remove(part, ec);
            return false;
        }
    }
    fs::rename(part, path, ec);
    if (!ec) return true;
    fs::remove(part, ec);
    return false;
}

bool read_track_live(const std::string& track_file, std::vector<TrackLivePicture> pictures,
                     TrackLive& out, std::string& error) {
    sfm::slam::Trajectory tr;
    if (!sfm::slam::readTrajectory(track_file, tr, error)) return false;
    std::vector<TrackLiveChunk> chunks(tr.chunks.size());
    TrackLiveStatus status;
    for (size_t i = 0; i < chunks.size(); i++) {
        chunks[i].closed = true;
        chunks[i].metric = tr.chunks[i].metric;
        chunks[i].upright = tr.chunks[i].upright;
        // Placed by the accelerometer, whether or not the file says it calibrated one.
        status.imu = status.imu || chunks[i].metric || chunks[i].upright;
    }
    for (const sfm::slam::TrackedFrame& f : tr.frames) {
        if (f.chunk < 0 || f.status == sfm::slam::FrameStatus::Untracked) continue;
        TrackLiveChunk& c = chunks[(size_t)f.chunk];
        if (c.path.empty()) c.first = f.index;
        c.last = f.index;
        c.path.insert(c.path.end(), {(float)f.c.x, (float)f.c.y, (float)f.c.z});
        c.frame.push_back(f.index);
        status.posed++;
        status.frame = f.index;
    }
    status.imu = status.imu || tr.imu_calibrated;
    status.frames = status.frame + 1;
    status.fps = tr.fps;
    status.lenses = (int)tr.lenses.size();
    status.calibrated = tr.lens_from_file;
    // A LiDAR's own sweeps have no lens; cameras posed by one do.
    status.lidar = !tr.ranged ? 0 : tr.lenses.empty() ? 1 : 2;
    status.done = true;
    read_map(track_map_file(track_file), chunks, status);

    std::vector<int64_t> plan;
    for (const TrackLivePicture& p : pictures) plan.push_back(p.frame);
    out.reset();
    out.write([&](std::vector<TrackLiveChunk>& to, std::vector<float>&, TrackLiveStatus& s) {
        to = std::move(chunks);
        s = status;
    });
    for (TrackLivePicture& p : pictures) out.addPicture(std::move(p));
    out.setPlan(std::move(plan), true);
    return true;
}

}  // namespace app
