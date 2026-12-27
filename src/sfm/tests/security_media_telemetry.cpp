// Camera metadata whose counts and sizes do not fit the file: every read ends
// in a result, without a hang or an outsized allocation. argv[2] runs one case.

#include "sfm/core/Telemetry.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <new>
#include <string>
#include <vector>

// Every input here is under 1 MB, so no honest case asks for this much in all.
static std::size_t g_allocated = 0;

void* operator new(std::size_t n) {
    if (n <= (256u << 20) - g_allocated)
        if (void* p = std::malloc(n ? n : 1)) {
            g_allocated += n;
            return p;
        }
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }

namespace {

using Bytes = std::vector<uint8_t>;

int g_failures = 0;

void expect(bool ok, const char* what) {
    std::printf("%s  %s\n", ok ? "ok  " : "BAD ", what);
    if (!ok) g_failures++;
}

void be(Bytes& b, uint64_t v, int n) { while (n--) b.push_back((uint8_t)(v >> (8 * n))); }
void le(Bytes& b, uint64_t v, int n) { for (int i = 0; i < n; i++) b.push_back((uint8_t)(v >> (8 * i))); }
void text(Bytes& b, const char* s) { while (*s) b.push_back((uint8_t)*s++); }
void append(Bytes& b, const Bytes& v) { b.insert(b.end(), v.begin(), v.end()); }

Bytes box(const char* type, const Bytes& payload) {
    Bytes b;
    be(b, 8 + payload.size(), 4);
    text(b, type);
    append(b, payload);
    return b;
}

// One GoPro metadata track with a single chunk at `offset`, then `data`.
Bytes gpmd_mp4(const Bytes& data, uint32_t const_size, uint32_t count, uint64_t offset = 8) {
    Bytes hdlr(8, 0);
    text(hdlr, "meta");
    hdlr.resize(24, 0);
    Bytes stsd(4, 0);
    be(stsd, 1, 4);
    append(stsd, box("gpmd", Bytes(8, 0)));
    Bytes stsz(4, 0);
    be(stsz, const_size, 4);
    be(stsz, count, 4);
    if (const_size == 0) be(stsz, data.size(), 4);
    Bytes co64(4, 0);
    be(co64, 1, 4);
    be(co64, offset, 8);
    Bytes stbl = box("stsd", stsd);
    append(stbl, box("stsz", stsz));
    append(stbl, box("co64", co64));
    Bytes mdia = box("hdlr", hdlr);
    append(mdia, box("minf", box("stbl", stbl)));
    Bytes file = box("mdat", data);
    append(file, box("moov", box("trak", box("mdia", mdia))));
    return file;
}

bool read(const Bytes& file, sfm::Telemetry& t, std::string& error) {
    return sfm::telemetry_read(file.data(), file.size(), t, error);
}

void box_size() {
    Bytes file = box("ftyp", Bytes(8, 0));
    be(file, 1, 4);
    text(file, "free");
    be(file, 0 - (uint64_t)16, 8);   // wraps back over the 16 bytes before it
    sfm::Telemetry t;
    std::string error;
    read(file, t, error);
    expect(true, "a box size past the end of the file returns");
}

void chunk_offset() {
    sfm::Telemetry t;
    std::string error;
    const bool ok = read(gpmd_mp4(Bytes(64, 0), 0, 1, 0 - (uint64_t)16), t, error);
    expect(!ok && error.find("truncated") != std::string::npos,
           "a sample offset past the end of the file is an error");
}

void sample_count() {
    sfm::Telemetry t;
    std::string error;
    read(gpmd_mp4(Bytes(8, 0), 8, 0xFFFFFFFFu), t, error);
    expect(true, "a sample count larger than the file is bounded by it");
}

// Each track claims the whole file, by a constant size or by listed ones.
void many_tracks() {
    Bytes stco(4, 0);
    be(stco, 1, 4);
    be(stco, 8, 4);
    Bytes stsc(4, 0);
    be(stsc, 1, 4);
    be(stsc, 1, 4);
    be(stsc, 0xFFFFFFFFu, 4);
    be(stsc, 1, 4);
    Bytes traks;
    for (int i = 0; i < 1400; i++) {
        Bytes stsz(4, 0);
        be(stsz, i % 2 ? 0 : 1, 4);
        be(stsz, i % 2 ? 1 : 0xFFFFFFFFu, 4);
        if (i % 2) be(stsz, 1, 4);
        Bytes stbl = box("stsz", stsz);
        append(stbl, box("stco", stco));
        append(stbl, box("stsc", stsc));
        append(traks, box("trak", box("mdia", box("minf", box("stbl", stbl)))));
    }
    sfm::Telemetry t;
    std::string error;
    read(box("moov", traks), t, error);
    expect(true, "many tracks share one file's worth of samples");
}

void nested_klv() {
    constexpr uint32_t kLevels = 60000;
    Bytes data;
    for (uint32_t i = kLevels; i--;) {
        text(data, "DEVC");
        data.push_back(0);
        data.push_back(8);
        be(data, i, 2);
    }
    sfm::Telemetry t;
    std::string error;
    read(gpmd_mp4(data, 0, 1), t, error);
    expect(true, "deeply nested GPMF returns");
}

void repeated_record() {
    Bytes file;
    auto gyro = [&](int first, int n) {
        for (int i = first; i < first + n; i++) {
            le(file, (uint64_t)i, 8);
            for (int k = 0; k < 6; k++) le(file, 0, 8);
        }
    };
    gyro(0, 100);
    const size_t a = file.size();
    gyro(100, 10);
    const size_t b = file.size() - a;
    Bytes index;
    auto entry = [&](size_t size, size_t off) {
        index.push_back(3);
        index.push_back(0);
        le(index, size, 4);
        le(index, off, 4);
    };
    for (int i = 0; i < 3; i++) entry(a, 0);
    entry(b, a);
    entry(a, 0);
    append(file, index);
    le(file, 0, 2);
    le(file, index.size(), 4);
    const size_t total = file.size() + 72;
    file.resize(file.size() + 32, 0);
    le(file, total, 4);
    le(file, 3, 4);
    text(file, "8db42d694ccc418790edff439fe026bf");
    sfm::Telemetry t;
    std::string error;
    const bool ok = read(file, t, error);
    std::printf("      %zu gyro samples %s\n", t.gyro.size(), error.c_str());
    expect(ok && t.gyro.size() == 110, "a record the index repeats is read once");
}

}  // namespace

int main(int argc, char** argv) {
    const struct { const char* name; void (*run)(); } cases[] = {
        {"box_size", box_size},           {"chunk_offset", chunk_offset},
        {"sample_count", sample_count},   {"nested_klv", nested_klv},
        {"repeated_record", repeated_record}, {"many_tracks", many_tracks}};
    for (const auto& c : cases) {
        if (argc > 2 && std::strcmp(argv[2], c.name) != 0) continue;
        std::printf("case %s\n", c.name);
        std::fflush(stdout);
        g_allocated = 0;
        try {
            c.run();
        } catch (const std::exception& e) {
            expect(false, e.what());
        }
        std::fflush(stdout);
    }
    return g_failures ? 1 : 0;
}
