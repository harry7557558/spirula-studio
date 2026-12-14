#include "nn/io/WeightPack.h"

#define ZSTD_STATIC_LINKING_ONLY   // ZSTD_decompressBound; zstd is compiled in, not a shared library
#include "external/zstd/zstd.h"
#include "nn/core/Error.h"
#include "nn/core/Half.h"

#include <cstring>

namespace nn {
namespace {

constexpr uint32_t kVersion = 1;
constexpr uint64_t kMaxElements = 1ull << 40;

uint32_t le32(const uint8_t* p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

// A decimal integer that is the whole field: no sign, no blanks, no overflow.
bool number(const std::string& s, uint64_t& v) {
    if (s.empty() || s.size() > 19) return false;
    v = 0;
    for (char c : s) {
        if (c < '0' || c > '9') return false;
        v = v * 10 + (uint64_t)(c - '0');
    }
    return true;
}

std::vector<std::string> fields(const std::string& line) {
    std::vector<std::string> out;
    size_t at = 0;
    while (true) {
        const size_t space = line.find(' ', at);
        out.push_back(line.substr(at, space - at));
        if (space == std::string::npos) return out;
        at = space + 1;
    }
}

}  // namespace

int64_t WeightPack::Entry::numel() const {
    int64_t n = 1;
    for (int64_t d : shape) n *= d;
    return n;
}

WeightPack::WeightPack(const std::string& path)
    : path_(path), file_(std::make_unique<spirula::MappedFile>()) {
    const std::string err = file_->open(path);
    NN_CHECK(err.empty(), "%s", err.c_str());
    const uint8_t* p = file_->data();
    const uint64_t size = file_->size();
    NN_CHECK(size >= 16 && std::memcmp(p, "SSWP", 4) == 0, "%s: not a Spirula weight pack", path.c_str());
    const uint32_t version = le32(p + 4), toc_bytes = le32(p + 8), count = le32(p + 12);
    NN_CHECK(version == kVersion, "%s: weight pack version %u; this build reads version %u",
             path.c_str(), version, kVersion);
    NN_CHECK(16 + (uint64_t)toc_bytes <= size, "%s: table of contents runs past the end of the file",
             path.c_str());
    data_offset_ = 16 + (uint64_t)toc_bytes;
    const std::string toc((const char*)p + 16, toc_bytes);
    NN_CHECK(toc.empty() || toc.back() == '\n', "%s: unterminated table of contents", path.c_str());

    uint64_t next = 0;
    size_t at = 0;
    while (at < toc.size()) {
        const size_t eol = toc.find('\n', at);
        const std::string line = toc.substr(at, eol - at);
        at = eol + 1;
        NN_CHECK(!line.empty(), "%s: empty line in the table of contents", path.c_str());
        if (line[0] == '@') {
            const size_t space = line.find(' ');
            NN_CHECK(space != std::string::npos && space > 1, "%s: bad metadata line '%s'",
                     path.c_str(), line.c_str());
            meta_[line.substr(1, space - 1)] = line.substr(space + 1);
            continue;
        }
        const std::vector<std::string> f = fields(line);
        NN_CHECK(f.size() == 5 && !f[0].empty(), "%s: bad tensor line '%s'", path.c_str(), line.c_str());
        Entry e;
        NN_CHECK(f[1] == "f16" || f[1] == "f32", "%s: tensor '%s' is %s; packs hold f16 or f32",
                 path.c_str(), f[0].c_str(), f[1].c_str());
        e.f16 = f[1] == "f16";
        uint64_t elements = 1;
        if (f[2] != "-") {
            size_t from = 0;
            while (true) {
                const size_t x = f[2].find('x', from);
                uint64_t dim = 0;
                NN_CHECK(number(f[2].substr(from, x - from), dim) && dim > 0 && dim <= kMaxElements / elements,
                         "%s: tensor '%s' has a bad shape '%s'", path.c_str(), f[0].c_str(), f[2].c_str());
                elements *= dim;
                e.shape.push_back((int64_t)dim);
                if (x == std::string::npos) break;
                from = x + 1;
            }
        }
        NN_CHECK(number(f[3], e.offset) && number(f[4], e.bytes),
                 "%s: tensor '%s' has a bad offset or length", path.c_str(), f[0].c_str());
        NN_CHECK(e.offset == next, "%s: tensor '%s' is not where the previous frame ends",
                 path.c_str(), f[0].c_str());
        NN_CHECK(e.bytes <= size - data_offset_ - next, "%s: tensor '%s' runs past the end of the file "
                 "(truncated download?)", path.c_str(), f[0].c_str());
        next += e.bytes;
        NN_CHECK(entries_.emplace(f[0], std::move(e)).second, "%s: tensor '%s' appears twice",
                 path.c_str(), f[0].c_str());
        order_.push_back(f[0]);
    }
    NN_CHECK(order_.size() == count, "%s: header counts %u tensors, the table lists %zu", path.c_str(),
             count, order_.size());
    NN_CHECK(data_offset_ + next == size, "%s: %llu bytes after the last frame", path.c_str(),
             (unsigned long long)(size - data_offset_ - next));
}

const WeightPack::Entry& WeightPack::entry(const std::string& name) const {
    auto it = entries_.find(name);
    NN_CHECK(it != entries_.end(), "%s: no tensor '%s'", path_.c_str(), name.c_str());
    return it->second;
}

std::string WeightPack::meta(const std::string& key) const {
    auto it = meta_.find(key);
    return it == meta_.end() ? std::string() : it->second;
}

std::vector<uint8_t> WeightPack::read_bytes(const std::string& name) const {
    const Entry& e = entry(name);
    const size_t elem = e.f16 ? 2 : 4, n = (size_t)e.numel(), bytes = n * elem;
    const uint8_t* frame = file_->data() + data_offset_ + e.offset;
    ZSTD_FrameHeader h{};
    NN_CHECK(ZSTD_getFrameHeader(&h, frame, (size_t)e.bytes) == 0 && h.frameType == ZSTD_frame &&
                 h.checksumFlag && h.frameContentSize != ZSTD_CONTENTSIZE_UNKNOWN &&
                 ZSTD_findFrameCompressedSize(frame, (size_t)e.bytes) == e.bytes,
             "%s: tensor '%s' is not one zstd frame with its size and checksum", path_.c_str(), name.c_str());
    NN_CHECK(h.frameContentSize == bytes, "%s: tensor '%s' holds %llu bytes for %zu %s elements",
             path_.c_str(), name.c_str(), (unsigned long long)h.frameContentSize, n, e.f16 ? "f16" : "f32");
    // The block headers bound the output, so a damaged size field cannot force a huge allocation.
    const unsigned long long bound = ZSTD_decompressBound(frame, (size_t)e.bytes);
    NN_CHECK(bound != ZSTD_CONTENTSIZE_ERROR && bound >= bytes, "%s: tensor '%s' has too few blocks for its size",
             path_.c_str(), name.c_str());
    std::vector<uint8_t> grouped(bytes);
    const size_t got = ZSTD_decompress(grouped.data(), bytes, frame, (size_t)e.bytes);
    NN_CHECK(!ZSTD_isError(got) && got == bytes, "%s: tensor '%s' does not decompress (%s)", path_.c_str(),
             name.c_str(), ZSTD_isError(got) ? ZSTD_getErrorName(got) : "short");
    std::vector<uint8_t> out(bytes);
    for (size_t b = 0; b < elem; ++b) {
        const uint8_t* src = grouped.data() + b * n;
        for (size_t i = 0; i < n; ++i) out[i * elem + b] = src[i];
    }
    return out;
}

std::vector<uint16_t> WeightPack::read_f16(const std::string& name) const {
    NN_CHECK(entry(name).f16, "%s: tensor '%s' is stored as f32", path_.c_str(), name.c_str());
    const std::vector<uint8_t> raw = read_bytes(name);
    std::vector<uint16_t> out(raw.size() / 2);
    std::memcpy(out.data(), raw.data(), raw.size());
    return out;
}

OnnxTensor WeightPack::read(const std::string& name) const {
    const Entry& e = entry(name);
    const std::vector<uint8_t> raw = read_bytes(name);
    OnnxTensor t;
    t.name = name;
    t.shape = e.shape;
    t.data.resize((size_t)e.numel());
    if (!e.f16) {
        std::memcpy(t.data.data(), raw.data(), raw.size());
        return t;
    }
    t.was_f16 = true;
    for (size_t i = 0; i < t.data.size(); ++i) {
        uint16_t h;
        std::memcpy(&h, raw.data() + 2 * i, 2);
        t.data[i] = half_to_float(h);
    }
    return t;
}

}  // namespace nn
