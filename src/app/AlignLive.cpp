#include "app/AlignLive.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <utility>

namespace fs = std::filesystem;

namespace app {

namespace {

constexpr char kMagic[4] = {'S', 'S', 'A', 'L'};
constexpr uint32_t kVersion = 1;
// More than any alignment records; a count past them is a damaged file.
constexpr uint32_t kMostBodies = 4096, kMostSteps = 100000, kMostName = 65536;

struct Head {
    char magic[4];
    uint32_t version, signature, bodies, steps, zero;
};
struct BodyHead {
    double origin[3];
    uint32_t scan, name;
    int32_t index;
    uint32_t points, colours, cameras;
};
struct StepHead {
    double scale, R[9], t[3];
    int32_t stage, moved, measured, attempt, attempts, iteration;
    float median;
    uint32_t gaps;
};

// Reads no further than the file goes, whatever its counts say.
struct In {
    std::ifstream f;
    uint64_t left = 0;
    template <class T> bool take(T* to, uint64_t n) {
        if (n > left / sizeof(T)) return false;
        left -= n * sizeof(T);
        return n == 0 || (bool)f.read((char*)to, (std::streamsize)(n * sizeof(T)));
    }
    template <class V> bool fill(V& to, uint64_t n) {
        if (n > left / sizeof(to[0])) return false;
        to.resize((size_t)n);
        return take(to.data(), n);
    }
};

template <class T> void put(std::ofstream& f, const T* from, size_t n) {
    if (n) f.write((const char*)from, (std::streamsize)(n * sizeof(T)));
}

}  // namespace

uint8_t align_gap_code(double metres) {
    if (!(metres < kAlignGapHi)) return 255;
    const double t = std::log(std::max(metres, kAlignGapLo) / kAlignGapLo) / std::log(kAlignGapHi / kAlignGapLo);
    return (uint8_t)std::lround(255.0 * t);
}

double align_gap_metres(uint8_t code) {
    return kAlignGapLo * std::pow(kAlignGapHi / kAlignGapLo, code / 255.0);
}

void AlignLive::reset() {
    std::lock_guard<std::mutex> lk(mu_);
    now_.bodies.clear();
    now_.steps.clear();
    now_.done = false;
    now_.serial++;
    now_.generation++;
}

int AlignLive::add(AlignBody body) {
    auto p = std::make_shared<const AlignBody>(std::move(body));
    std::lock_guard<std::mutex> lk(mu_);
    now_.bodies.push_back(std::move(p));
    now_.serial++;
    return (int)now_.bodies.size() - 1;
}

void AlignLive::add(AlignStep step) {
    auto p = std::make_shared<const AlignStep>(std::move(step));
    std::lock_guard<std::mutex> lk(mu_);
    now_.steps.push_back(std::move(p));
    now_.serial++;
}

void AlignLive::finish() {
    std::lock_guard<std::mutex> lk(mu_);
    now_.done = true;
    now_.serial++;
}

bool AlignLive::read(View& v) const {
    std::lock_guard<std::mutex> lk(mu_);
    if (v.serial == now_.serial && v.generation == now_.generation) return false;
    v = now_;
    return true;
}

bool write_align_steps(const std::string& path, const std::string& signature, const AlignLive& live) {
    AlignLive::View v;
    live.read(v);
    const fs::path part = path + ".part";
    std::error_code ec;
    fs::create_directories(fs::path(path).parent_path(), ec);
    {
        std::ofstream f(part, std::ios::binary | std::ios::trunc);
        Head h{};
        std::memcpy(h.magic, kMagic, sizeof kMagic);
        h.version = kVersion;
        h.signature = (uint32_t)signature.size();
        h.bodies = (uint32_t)v.bodies.size();
        h.steps = (uint32_t)v.steps.size();
        put(f, &h, 1);
        put(f, signature.data(), signature.size());
        for (const auto& b : v.bodies) {
            BodyHead bh{};
            std::copy(b->origin, b->origin + 3, bh.origin);
            bh.scan = b->scan ? 1 : 0;
            bh.name = (uint32_t)b->name.size();
            bh.index = b->index;
            bh.points = (uint32_t)(b->xyz.size() / 3);
            bh.colours = (uint32_t)(b->rgb.size() / 3);
            bh.cameras = (uint32_t)(b->cameras.size() / 3);
            put(f, &bh, 1);
            put(f, b->name.data(), b->name.size());
            put(f, b->xyz.data(), (size_t)bh.points * 3);
            put(f, b->rgb.data(), (size_t)bh.colours * 3);
            put(f, b->cameras.data(), (size_t)bh.cameras * 3);
        }
        for (const auto& s : v.steps) {
            StepHead sh{};
            sh.scale = s->pose.scale;
            std::copy(s->pose.R.begin(), s->pose.R.end(), sh.R);
            sh.t[0] = s->pose.t.x;
            sh.t[1] = s->pose.t.y;
            sh.t[2] = s->pose.t.z;
            sh.stage = (int32_t)s->stage;
            sh.moved = s->moved;
            sh.measured = s->measured;
            sh.attempt = s->attempt;
            sh.attempts = s->attempts;
            sh.iteration = s->iteration;
            sh.median = s->median;
            sh.gaps = (uint32_t)s->gap.size();
            put(f, &sh, 1);
            put(f, s->gap.data(), s->gap.size());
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

bool read_align_steps(const std::string& path, const std::string& signature, AlignLive& out) {
    std::error_code ec;
    In in;
    in.left = fs::file_size(path, ec);
    if (ec) return false;
    in.f.open(path, std::ios::binary);
    Head h{};
    if (!in.f || !in.take(&h, 1) || std::memcmp(h.magic, kMagic, sizeof kMagic) != 0 || h.version != kVersion ||
        h.bodies > kMostBodies || h.steps > kMostSteps || h.signature > kMostName)
        return false;
    std::string of;
    if (!in.fill(of, h.signature) || of != signature) return false;
    std::vector<AlignBody> bodies;
    for (uint32_t i = 0; i < h.bodies; i++) {
        BodyHead bh{};
        AlignBody b;
        if (!in.take(&bh, 1) || bh.name > kMostName || !in.fill(b.name, bh.name) ||
            (bh.colours != bh.points && bh.colours != 0) ||
            !in.fill(b.xyz, (uint64_t)bh.points * 3) || !in.fill(b.rgb, (uint64_t)bh.colours * 3) ||
            !in.fill(b.cameras, (uint64_t)bh.cameras * 3))
            return false;
        std::copy(bh.origin, bh.origin + 3, b.origin);
        b.scan = bh.scan != 0;
        b.index = bh.index;
        bodies.push_back(std::move(b));
    }
    std::vector<AlignStep> steps;
    for (uint32_t i = 0; i < h.steps; i++) {
        StepHead sh{};
        AlignStep s;
        if (!in.take(&sh, 1) || !in.fill(s.gap, sh.gaps)) return false;
        if (sh.stage < 0 || sh.stage > (int32_t)AlignStage::Dropped || sh.moved < 0 || sh.measured < 0 ||
            (size_t)sh.moved >= bodies.size() || (size_t)sh.measured >= bodies.size() ||
            (!s.gap.empty() && s.gap.size() * 3 != bodies[(size_t)sh.measured].xyz.size()))
            return false;
        s.stage = (AlignStage)sh.stage;
        s.moved = sh.moved;
        s.measured = sh.measured;
        s.pose.scale = sh.scale;
        std::copy(sh.R, sh.R + 9, s.pose.R.begin());
        s.pose.t = {sh.t[0], sh.t[1], sh.t[2]};
        s.attempt = sh.attempt;
        s.attempts = sh.attempts;
        s.iteration = sh.iteration;
        s.median = sh.median;
        steps.push_back(std::move(s));
    }
    out.reset();
    for (AlignBody& b : bodies) out.add(std::move(b));
    for (AlignStep& s : steps) out.add(std::move(s));
    out.finish();
    return true;
}

}  // namespace app
