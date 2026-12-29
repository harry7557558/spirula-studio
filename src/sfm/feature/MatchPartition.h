#pragma once

// A plan is the ordered, final candidate list followed by the matcher outputs
// sampled for focal and sensor calibration. A part records every assigned pair,
// including rejections. Neither is a matches.bin; only a complete join is one.
#include "core/AtomicFile.h"
#include "core/MappedFile.h"
#include "core/Sha256.h"
#include "sfm/core/Matches.h"
#include "sfm/core/Resume.h"
#include "sfm/geometry/TwoView.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace sfm::match_parts {

namespace fs = std::filesystem;
using Pair = std::pair<uint32_t, uint32_t>;
struct Invalid { fs::path file; };

// Consecutive ranges, with at most one pair of imbalance and empty tails.
inline size_t boundary(size_t pairs, uint32_t parts, uint32_t index) {
    return (pairs / parts) * index + std::min<size_t>(pairs % parts, index);
}

class Output {
    spirula::AtomicOutputFile file_;
    spirula::Sha256 hash_;

    void write(const void* data, size_t size) {
        if (!size) return;
        hash_.update(static_cast<const uint8_t*>(data), size);
        file_.stream().write(static_cast<const char*>(data), (std::streamsize)size);
    }

public:
    Output(const fs::path& path, const char* magic, const std::string& identity) : file_(path) {
        write(magic, 4);
        write(identity.data(), identity.size());
    }
    void number(uint64_t value) { write(&value, sizeof value); }
    void real(double value) { write(&value, sizeof value); }
    void pair(Pair p) { number(resume::pairKey(p.first, p.second)); }
    void matches(const FeatureMatch* data, size_t n) {
        number(n);
        write(data, n * sizeof(FeatureMatch));
    }
    void finish() {
        const auto digest = hash_.hex();
        file_.stream().write(digest.data(), (std::streamsize)digest.size());
        file_.close_checked();
        file_.commit(spirula::FileSync::BeforePublish);
    }
};

class Input {
    static constexpr size_t hex_size = 64;
    fs::path path_;
    spirula::MappedFile file_;
    const uint8_t* at_ = nullptr;
    size_t left_ = 0;
    std::string digest_;

    const uint8_t* read(size_t size) {
        if (size > left_) throw Invalid{path_};
        const auto* data = at_;
        at_ += size;
        left_ -= size;
        return data;
    }

    Input(const fs::path& path, const char* magic) : path_(path) {
        std::error_code ec;
        if (!fs::is_regular_file(fs::symlink_status(path, ec)) ||
            !file_.open(path.string()).empty() || file_.size() < hex_size)
            throw Invalid{path};
        at_ = file_.data();
        left_ = file_.size() - hex_size;
        spirula::Sha256 hash;
        hash.update(at_, left_);
        digest_ = hash.hex();
        if (std::memcmp(at_ + left_, digest_.data(), hex_size) || std::memcmp(read(4), magic, 4))
            throw Invalid{path};
    }

    std::pair<uint32_t, size_t> planSize() {
        const uint64_t parts = number(), n = number();
        if (!parts || parts > INT32_MAX || n > left_ / sizeof(uint64_t)) throw Invalid{path_};
        return {(uint32_t)parts, (size_t)n};
    }

public:
    Input(const fs::path& path, const char* magic, const std::string& identity) : Input(path, magic) {
        if (std::memcmp(read(identity.size()), identity.data(), identity.size())) throw Invalid{path};
    }

    // Scheduling needs only the partition sizes. Workers still check the
    // feature identity and parse the candidates and calibration records.
    static std::pair<uint32_t, size_t> planSize(const fs::path& path) {
        Input in(path, "SMP1");
        in.read(hex_size);
        return in.planSize();
    }
    const std::string& digest() const { return digest_; }
    uint64_t number() {
        uint64_t value;
        std::memcpy(&value, read(sizeof value), sizeof value);
        return value;
    }
    double real() {
        double value;
        std::memcpy(&value, read(sizeof value), sizeof value);
        if (!std::isfinite(value)) throw Invalid{path_};
        return value;
    }
    void expect(uint64_t value) {
        if (number() != value) throw Invalid{path_};
    }
    void pair(Pair p) { expect(resume::pairKey(p.first, p.second)); }
    uint32_t plan(std::vector<Pair>& pairs, size_t images) {
        const auto [parts, n] = planSize();
        if (n > uint64_t(images) * (images - 1) / 2) throw Invalid{path_};
        pairs.reserve(n);
        for (size_t i = 0; i < n; ++i) {
            const uint64_t key = number();
            const Pair p{uint32_t(key >> 32), uint32_t(key)};
            if (p.first >= p.second || p.second >= images || (!pairs.empty() && p <= pairs.back()))
                throw Invalid{path_};
            pairs.push_back(p);
        }
        return parts;
    }
    void matches(Pair p, const std::vector<ImageEntry>& images, std::vector<FeatureMatch>& out,
                 bool keep = true) {
        const auto count = number();
        if (count > UINT32_MAX || count > left_ / sizeof(FeatureMatch)) throw Invalid{path_};
        const size_t bytes = (size_t)count * sizeof(FeatureMatch);
        const auto* data = read(bytes);
        out.resize(keep ? (size_t)count : 0);
        if (out.empty()) return;
        std::memcpy(out.data(), data, bytes);
        for (const auto& m : out)
            if (m.idx1 >= images[p.first].num_features || m.idx2 >= images[p.second].num_features)
                throw Invalid{path_};
    }
    void finish() const {
        if (left_) throw Invalid{path_};
    }
};

inline void writeShard(const fs::path& file, const std::string& plan, uint32_t index,
                       const std::vector<Pair>& assigned, const std::vector<TwoViewMatches>& kept,
                       uint64_t putative) {
    Output out(file, "SMS1", plan);
    out.number(index);
    out.number(putative);
    size_t next = 0;
    for (const auto& p : assigned) {
        out.pair(p);
        if (next < kept.size() && kept[next].image1 == p.first && kept[next].image2 == p.second) {
            const auto& result = kept[next++];
            out.number(result.config);
            out.matches(result.matches.data(), result.matches.size());
        } else {
            out.number(0);
            out.matches(nullptr, 0);
        }
    }
    if (next != kept.size()) throw Invalid{file};
    out.finish();
}

inline std::vector<TwoViewMatches> join(const fs::path& dir, const std::string& plan,
                                        uint32_t parts, const std::vector<Pair>& pairs,
                                        const std::vector<ImageEntry>& images, bool verify,
                                        uint64_t& putative) {
    std::error_code ec;
    if (!fs::is_directory(fs::symlink_status(dir, ec))) throw Invalid{dir};
    size_t entries = 0;
    for (auto it = fs::directory_iterator(dir); it != fs::directory_iterator(); ++it)
        if (++entries > parts) throw Invalid{dir};
    if (entries != parts) throw Invalid{dir};
    std::vector<TwoViewMatches> kept;
    for (uint32_t i = 0; i < parts; ++i) {
        const auto path = dir / (std::to_string(i) + ".part");
        Input in(path, "SMS1", plan);
        in.expect(i);
        const auto offered = in.number();
        const auto begin = boundary(pairs.size(), parts, i);
        const auto end = boundary(pairs.size(), parts, i + 1);
        uint64_t accepted = 0;
        for (size_t k = begin; k < end; ++k) {
            const auto& p = pairs[k];
            in.pair(p);
            const auto config = in.number();
            std::vector<FeatureMatch> matches;
            in.matches(p, images, matches);
            if (!verify || matches.empty()) {
                if (config) throw Invalid{path};
            } else if (config != (uint64_t)TwoViewConfig::Uncalibrated &&
                       config != (uint64_t)TwoViewConfig::PlanarOrPanoramic) {
                throw Invalid{path};
            }
            if (matches.empty()) continue;
            accepted += matches.size();
            kept.push_back({p.first, p.second, (int32_t)config, std::move(matches)});
        }
        in.finish();
        if (offered < accepted || ((!verify || begin == end) && offered != accepted) ||
            offered > UINT64_MAX - putative) throw Invalid{path};
        putative += offered;
    }
    return kept;
}

}  // namespace sfm::match_parts
