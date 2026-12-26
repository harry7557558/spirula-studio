// The MP4 demuxer ends in a result or an error whatever sizes and counts the file states.

#include "video/Demuxer.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <new>
#include <string>
#include <utility>
#include <vector>

// No file here needs this much, so a request this large came from a stated size.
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
Bytes u32(uint32_t v) { return {uint8_t(v >> 24), uint8_t(v >> 16), uint8_t(v >> 8), uint8_t(v)}; }
Bytes u64(uint64_t v) { return u32(uint32_t(v >> 32)) + u32(uint32_t(v)); }
Bytes box(const char* type, const Bytes& body) {
    return u32(uint32_t(body.size() + 8)) + Bytes(type, type + 4) + body;
}
// A box header with a 64-bit size that need not be true.
Bytes large(const char* type, uint64_t size) { return u32(1) + Bytes(type, type + 4) + u64(size); }

const Bytes kFtyp = box("ftyp", Bytes(8, 0));
const Bytes kSample = {0, 0, 0, 1, 0x65};

const uint32_t kData = uint32_t(kFtyp.size() + 8);  // where the mdat payload starts

// `stsc` for {first chunk, samples per chunk} runs, and `stco` for chunk offsets.
Bytes chunk_runs(const std::vector<std::pair<uint32_t, uint32_t>>& runs) {
    Bytes body = u32(0) + u32(uint32_t(runs.size()));
    for (const auto& r : runs)
        for (const uint32_t v : {r.first, r.second, 1u})
            for (const uint8_t byte : u32(v)) body.push_back(byte);
    return box("stsc", body);
}
Bytes chunk_offsets(const std::vector<uint32_t>& offsets) {
    Bytes body = u32(0) + u32(uint32_t(offsets.size()));
    for (const uint32_t v : offsets)
        for (const uint8_t byte : u32(v)) body.push_back(byte);
    return box("stco", body);
}

// One H.264 track; `chunks` holds its stco and stsc.
Bytes trak(uint32_t uniform, uint32_t count, const Bytes& table, const Bytes& chunks) {
    const Bytes avc1 = box("avc1", Bytes(78, 0) + box("avcC", {1, 66, 0, 30, 0xFF}));
    const Bytes stbl =
        box("stsd", u32(0) + u32(1) + avc1) +
        box("stsz", u32(0) + u32(uniform) + u32(count) + table) +
        box("stts", u32(0) + u32(1) + u32(count) + u32(1)) + chunks;
    return box("trak", box("mdia", box("minf", box("stbl", stbl))));
}
// The same with every sample in a single chunk right after the leading `ftyp`.
Bytes trak(uint32_t uniform, uint32_t count, const Bytes& table) {
    return trak(uniform, count, table, chunk_offsets({kData}) + chunk_runs({{1, count}}));
}

Bytes movie(const Bytes& traks, const Bytes& data = kSample) {
    return kFtyp + box("mdat", data) + box("moov", traks);
}

std::string write(const Bytes& bytes) {
    const auto path = std::filesystem::temp_directory_path() / "spirula_security_video.mp4";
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

void rejected(const char* name, const Bytes& bytes, const char* want) {
    run(name, bytes, [&](video::Demuxer* d, const std::string& error) {
        check(name, !d && error.find(want) != std::string::npos, d ? "opened" : error);
    });
}

}  // namespace

int main() {
    const Bytes good = movie(trak(0, 1, u32(uint32_t(kSample.size()))));
    run("valid file", good, [](video::Demuxer* d, std::string error) {
        video::Packet p;
        const bool got = d && d->next(p, error);
        check("valid file", got && p.data == kSample && !d->next(p, error) && error.empty(), error);
    });

    rejected("box size that wraps the offset", kFtyp + large("free", 0 - uint64_t(kFtyp.size())),
             "no moov box");
    rejected("moov of 1 TiB", kFtyp + large("moov", uint64_t(1) << 40), "truncated moov box");

    run("constant size, huge count", movie(trak(5, 0xFFFFFFFFu, {})),
        [](video::Demuxer* d, const std::string& error) {
            check("constant size, huge count",
                  d && d->tracks()[0].frame_count <= 4096 / 5, error);
        });
    const Bytes two = movie(trak(1, 0xFFFFFFFFu, {}) + trak(1, 0xFFFFFFFFu, {}));
    run("constant size, two tracks", two, [&](video::Demuxer* d, const std::string& error) {
        int64_t frames = 0;
        if (d)
            for (const auto& t : d->tracks()) frames += t.frame_count;
        check("constant size, two tracks", d && frames <= int64_t(two.size()), error);
    });
    const Bytes unmapped =
        trak(1, 4096, {}, chunk_offsets({kData}) + chunk_runs({{1, 2}}));
    run("samples outside every chunk", movie(unmapped, Bytes(4096, 0)),
        [](video::Demuxer* d, const std::string& error) {
            check("samples outside every chunk", d && d->tracks()[0].frame_count == 2, error);
        });
    run("track without chunks, then a valid one",
        movie(trak(1, 0xFFFFFFFFu, {}, {}) + trak(1, 5, {})),
        [](video::Demuxer* d, const std::string& error) {
            check("track without chunks, then a valid one",
                  d && d->tracks().size() == 1 && d->tracks()[0].frame_count == 5, error);
        });
    const uint32_t too_many = 4u << 20;
    rejected("table over the memory budget",
             movie(trak(1, too_many, {}), Bytes(too_many, 0)), "memory budget");
    // Chunks of 1, 2 and 2 samples, stored back to front.
    const Bytes layout = chunk_offsets({kData + 4, kData + 2, kData}) + chunk_runs({{1, 1}, {2, 2}});
    run("chunk runs", movie(trak(1, 5, {}, layout), {4, 5, 2, 3, 1}),
        [](video::Demuxer* d, std::string error) {
            Bytes got;
            for (video::Packet p; d && d->next(p, error);) got = got + p.data;
            check("chunk runs", got == Bytes({1, 2, 3, 4, 5}) && error.empty(), error);
        });
    // Quadratic in this count, the chunk walk outlasts the test's time limit.
    std::vector<uint32_t> offsets(1000000, kData);
    std::vector<std::pair<uint32_t, uint32_t>> runs(offsets.size());
    for (size_t i = 0; i < runs.size(); ++i) runs[i] = {uint32_t(i + 1), i + 1 == runs.size()};
    run("one run per chunk",
        movie(trak(1, 1, {}, chunk_offsets(offsets) + chunk_runs(runs))),
        [&](video::Demuxer* d, const std::string& error) {
            check("one run per chunk",
                  d && d->tracks()[0].frame_count == 1, error);
        });
    run("explicit table, huge count", movie(trak(0, 0xFFFFFFFFu, u32(uint32_t(kSample.size())))),
        [](video::Demuxer* d, const std::string& error) {
            check("explicit table, huge count", d && d->tracks()[0].frame_count == 1, error);
        });
    run("sample of 4 GiB", movie(trak(0, 1, u32(0xFFFFFFFFu))),
        [](video::Demuxer* d, std::string error) {
            video::Packet p;
            const bool refused = d && !d->next(p, error);
            check("sample of 4 GiB",
                  refused && error.find("truncated sample data") != std::string::npos, error);
        });
    return failures ? 1 : 0;
}
