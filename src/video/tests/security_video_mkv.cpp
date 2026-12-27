// The Matroska demuxer ends in a result or an error whatever element sizes the file states.

#include "video/Demuxer.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <new>
#include <string>
#include <vector>

// No file here is over 4 KiB, so a request this large came from a stated size.
void* operator new(std::size_t n) {
    void* p = n <= (64u << 20) ? std::malloc(n ? n : 1) : nullptr;
    if (!p) throw std::bad_alloc();
    return p;
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }

namespace {

using Bytes = std::vector<uint8_t>;
int failures = 0;

Bytes operator+(Bytes a, const Bytes& b) { a.insert(a.end(), b.begin(), b.end()); return a; }
// An element header with an 8-byte size that need not be true.
Bytes head(uint32_t id, uint64_t size) {
    Bytes out;
    for (int shift = 24; shift >= 0; shift -= 8)
        if (id >> shift) out.push_back(uint8_t(id >> shift));
    out.push_back(0x01);
    for (int shift = 48; shift >= 0; shift -= 8) out.push_back(uint8_t(size >> shift));
    return out;
}
Bytes element(uint32_t id, const Bytes& body) { return head(id, body.size()) + body; }
Bytes text(const char* s) { return Bytes(s, s + std::char_traits<char>::length(s)); }

const Bytes kFrame = {0, 0, 0, 1, 0x65};
const Bytes kCodecId = element(0x86, text("V_MPEG4/ISO/AVC"));
const Bytes kBlockHeader = {0x81, 0, 0, 0x80};  // track 1, time 0, keyframe

Bytes file(const Bytes& codec, const Bytes& cluster) {
    const Bytes entry = element(0xD7, {1}) + element(0x83, {1}) + codec;
    return element(0x1A45DFA3, {}) +
           element(0x18538067, element(0x1654AE6B, element(0xAE, entry)) + cluster);
}

const Bytes kCluster = element(0x1F43B675, element(0xA3, kBlockHeader + kFrame));

std::string write(const Bytes& bytes) {
    const auto path = std::filesystem::temp_directory_path() / "spirula_security_video.mkv";
    std::ofstream(path, std::ios::binary)
        .write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
    return path.string();
}

void check(const char* name, bool ok, const std::string& what) {
    std::printf("%s %s: %s\n", ok ? "ok  " : "FAIL", name, what.c_str());
    std::fflush(stdout);
    failures += !ok;
}

template <class F>
void run(const char* name, const Bytes& bytes, F&& body) {
    std::printf("     %s\n", name);
    std::fflush(stdout);
    try {
        std::string error;
        auto demux = video::open_demuxer(write(bytes), error);
        body(demux.get(), error);
    } catch (const std::exception& e) {
        check(name, false, e.what());
    }
}

void rejected(const char* name, const Bytes& bytes) {
    run(name, bytes, [&](video::Demuxer* d, const std::string& error) {
        check(name, !d && !error.empty(), d ? "opened" : error);
    });
}

void truncated(const char* name, const Bytes& bytes) {
    run(name, bytes, [&](video::Demuxer* d, std::string error) {
        video::Packet p;
        const bool refused = d && !d->next(p, error);
        check(name, refused && error.find("truncated Matroska block") != std::string::npos, error);
    });
}

}  // namespace

int main() {
    run("valid file", file(kCodecId, kCluster), [](video::Demuxer* d, std::string error) {
        video::Packet p;
        const bool got = d && d->next(p, error);
        check("valid file", got && p.data == kFrame && !d->next(p, error) && error.empty(), error);
    });

    rejected("CodecPrivate of 2^50", file(kCodecId + head(0x63A2, uint64_t(1) << 50), kCluster));
    rejected("CodecID of 2^50", file(head(0x86, uint64_t(1) << 50), kCluster));
    // Each of the first two claims bytes of the entries after it.
    const Bytes head_of = element(0xD7, {1}) + element(0x83, {1}) + element(0x86, text("V_AV1"));
    const Bytes over = element(0xAE, head_of + head(0x63A2, 30));
    const Bytes own = element(0xAE, head_of);
    run("CodecPrivate past its track entry",
        element(0x1A45DFA3, {}) +
            element(0x18538067, element(0x1654AE6B, over + over + own) + kCluster),
        [](video::Demuxer* d, const std::string& error) {
            check("CodecPrivate past its track entry", d && d->tracks().size() == 1, error);
        });
    truncated("block shorter than its header",
              file(kCodecId, element(0x1F43B675, head(0xA3, 2) + kBlockHeader)));
    truncated("block past the end of the file",
              file(kCodecId, head(0x1F43B675, uint64_t(1) << 50) +
                                 head(0xA3, uint64_t(1) << 40) + kBlockHeader));
    return failures ? 1 : 0;
}
