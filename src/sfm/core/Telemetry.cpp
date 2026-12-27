// Telemetry.cpp -- see Telemetry.h.
//
// The ISO-BMFF walk here overlaps src/video/Mp4Demuxer.cpp on purpose: that
// one is compiled only with SS_ENABLE_PATENTED and hands out coded pictures,
// this one must exist in every build and never touches a picture.

#include "sfm/core/Telemetry.h"

#include "core/HostMemory.h"
#include "core/KandaoBox.h"
#include "sfm/core/AndroidCapture.h"
#include "sfm/core/DjiSrt.h"
#include "sfm/core/Protobuf.h"
#include "sfm/core/SensorLog.h"
#include "sfm/geometry/LinAlg.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <sstream>
#include <tuple>

namespace sfm {

const char* telemetry_carrier_name(TelemetryCarrier c) {
    switch (c) {
        case TelemetryCarrier::Gpmf:     return "GoPro GPMF track";
        case TelemetryCarrier::Insta360: return "Insta360 trailer";
        case TelemetryCarrier::DjiDvtm:  return "DJI djmd track";
        case TelemetryCarrier::Camm:     return "CAMM track";
        case TelemetryCarrier::Kandao:   return "Kandao kvar box";
        case TelemetryCarrier::DjiSrt:   return "DJI SRT subtitles";
        case TelemetryCarrier::SensorLog: return "sensor log";
        case TelemetryCarrier::OpenCameraSensors: return "OpenCamera Sensors logs";
        case TelemetryCarrier::VideoImuCapture: return "VideoIMUCapture protobuf";
        case TelemetryCarrier::AiCapture: return "AI Capture logs";
        default:                         return "none";
    }
}

const char* telemetry_carrier_token(TelemetryCarrier c) {
    switch (c) {
        case TelemetryCarrier::Gpmf:     return "gpmf";
        case TelemetryCarrier::Insta360: return "insta360";
        case TelemetryCarrier::DjiDvtm:  return "dji";
        case TelemetryCarrier::Camm:     return "camm";
        case TelemetryCarrier::Kandao:   return "kandao";
        case TelemetryCarrier::DjiSrt:   return "dji-srt";
        case TelemetryCarrier::SensorLog: return "sensor-log";
        case TelemetryCarrier::OpenCameraSensors: return "opencamera-sensors";
        case TelemetryCarrier::VideoImuCapture: return "videoimucapture";
        case TelemetryCarrier::AiCapture: return "ai-capture";
        default:                         return "none";
    }
}

namespace {

constexpr double kG = 9.80665;
constexpr double kPi = 3.14159265358979323846;

// ================
// Byte sources
// ================

struct Source {
    virtual ~Source() = default;
    virtual uint64_t size() const = 0;
    virtual bool read(uint64_t off, void* dst, size_t n) const = 0;
    bool readVec(uint64_t off, size_t n, std::vector<uint8_t>& out) const {
        if (n > size() || off > size() - n) return false;
        out.resize(n);
        return n == 0 || read(off, out.data(), n);
    }
};

struct FileSource : Source {
    mutable std::ifstream f;
    uint64_t n = 0;
    bool open(const std::string& path) {
        f.open(path, std::ios::binary);
        if (!f) return false;
        f.seekg(0, std::ios::end);
        n = (uint64_t)f.tellg();
        return true;
    }
    uint64_t size() const override { return n; }
    bool read(uint64_t off, void* dst, size_t len) const override {
        if (len > n || off > n - len) return false;
        f.clear();
        f.seekg((std::streamoff)off, std::ios::beg);
        f.read((char*)dst, (std::streamsize)len);
        return (size_t)f.gcount() == len;
    }
};

struct MemorySource : Source {
    const uint8_t* p = nullptr;
    size_t n = 0;
    uint64_t size() const override { return n; }
    bool read(uint64_t off, void* dst, size_t len) const override {
        if (len > n || off > n - len) return false;
        std::memcpy(dst, p + off, len);
        return true;
    }
};

struct CallbackSource : Source {
    const TelemetryRead* fn = nullptr;
    uint64_t n = 0;
    uint64_t size() const override { return n; }
    bool read(uint64_t off, void* dst, size_t len) const override {
        if (len > n || off > n - len) return false;
        return len == 0 || (*fn)(off, dst, len);
    }
};

inline uint16_t be16(const uint8_t* p) { return (uint16_t)((p[0] << 8) | p[1]); }
inline uint32_t be32(const uint8_t* p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}
inline uint64_t be64(const uint8_t* p) { return ((uint64_t)be32(p) << 32) | be32(p + 4); }
inline uint16_t le16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
inline uint32_t le32(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
inline uint64_t le64(const uint8_t* p) { return (uint64_t)le32(p) | ((uint64_t)le32(p + 4) << 32); }
inline float bef32(const uint8_t* p) { uint32_t u = be32(p); float f; std::memcpy(&f, &u, 4); return f; }
inline double bef64(const uint8_t* p) { uint64_t u = be64(p); double d; std::memcpy(&d, &u, 8); return d; }
inline float lef32(const uint8_t* p) { uint32_t u = le32(p); float f; std::memcpy(&f, &u, 4); return f; }
inline double lef64(const uint8_t* p) { uint64_t u = le64(p); double d; std::memcpy(&d, &u, 8); return d; }

constexpr uint32_t fourcc(const char s[5]) {
    return ((uint32_t)(uint8_t)s[0] << 24) | ((uint32_t)(uint8_t)s[1] << 16) |
           ((uint32_t)(uint8_t)s[2] << 8) | (uint32_t)(uint8_t)s[3];
}

std::string fourcc_str(uint32_t v) {
    char s[5] = {(char)(v >> 24), (char)(v >> 16), (char)(v >> 8), (char)v, 0};
    for (char& c : s) if (c && (c < 32 || c > 126)) c = '?';
    return s;
}

// ================
// ISO-BMFF
// ================

struct Box {
    uint32_t type = 0;
    const uint8_t* payload = nullptr;
    size_t payload_size = 0;
    size_t total_size = 0;
};

bool read_box(const uint8_t* data, size_t avail, Box& out) {
    if (avail < 8) return false;
    uint64_t size = be32(data);
    out.type = be32(data + 4);
    size_t header = 8;
    if (size == 1) {
        if (avail < 16) return false;
        size = be64(data + 8);
        header = 16;
    } else if (size == 0) {
        size = avail;
    }
    if (size < header || size > avail) return false;
    out.payload = data + header;
    out.payload_size = (size_t)size - header;
    out.total_size = (size_t)size;
    return true;
}

bool find_box(const uint8_t* data, size_t size, uint32_t type, Box& out) {
    size_t off = 0;
    while (off + 8 <= size) {
        Box b;
        if (!read_box(data + off, size - off, b)) return false;
        if (b.type == type) { out = b; return true; }
        off += b.total_size;
    }
    return false;
}

void each_box(const uint8_t* data, size_t size, const std::function<void(const Box&)>& fn) {
    size_t off = 0;
    while (off + 8 <= size) {
        Box b;
        if (!read_box(data + off, size - off, b)) return;
        fn(b);
        off += b.total_size;
    }
}

struct Sample {
    uint64_t offset = 0;
    uint32_t size = 0;
    double t = 0;   // seconds, decode order
    double cto = 0; // presentation minus decode time, seconds
};

struct Track {
    uint32_t sample_type = 0;   // stsd entry fourcc
    uint32_t handler = 0;
    std::string handler_name;
    uint32_t timescale = 0;
    uint64_t duration = 0;
    int width = 0, height = 0;
    std::vector<Sample> samples;
    double fps() const {
        return (samples.size() > 1 && duration > 0 && timescale > 0)
                   ? (double)samples.size() / ((double)duration / timescale) : 0.0;
    }
    // DJI's dvtm protobuf, which an Xtra 360 tags `xtmd`.
    bool dvtm() const { return sample_type == fourcc("djmd") || sample_type == fourcc("xtmd"); }
};

struct Movie {
    uint32_t timescale = 0;
    uint64_t duration = 0;
    uint64_t creation_1904 = 0;
    VideoProjection projection;
    std::vector<Track> tracks;
    // Where makers put their settings as text or KLV: udta, moov/meta, and a
    // top-level meta (Sony's XML). Copies, for video_log_profile.
    std::vector<uint8_t> udta, moov_meta, file_meta;
    // Kandao's two top-level boxes, payload offset and size; 0 when absent.
    uint64_t kfix_off = 0, kfix_size = 0, kvar_off = 0, kvar_size = 0;
    double durationSec() const { return timescale ? (double)duration / timescale : 0.0; }
    // 1904-01-01 to 1970-01-01.
    double unixStart() const { return creation_1904 ? (double)creation_1904 - 2082844800.0 : 0.0; }
};

struct SampleBudget {
    uint64_t payload;
    size_t entries;
};

bool parse_trak(const uint8_t* data, size_t size, SampleBudget& budget, Track& tk,
                std::string& error) {
    Box mdia, minf, stbl, b;
    if (!find_box(data, size, fourcc("mdia"), mdia)) return false;
    if (find_box(data, size, fourcc("tkhd"), b) && b.payload_size >= 84) {
        const size_t o = b.payload[0] == 1 ? 96 : 84;
        if (b.payload_size >= o) {
            tk.width = (int)(be32(b.payload + o - 8) >> 16);
            tk.height = (int)(be32(b.payload + o - 4) >> 16);
        }
    }
    if (find_box(mdia.payload, mdia.payload_size, fourcc("hdlr"), b) && b.payload_size >= 24) {
        tk.handler = be32(b.payload + 8);
        const char* s = (const char*)b.payload + 24;
        size_t n = b.payload_size - 24;
        // QuickTime writes a Pascal string, ISO a NUL-terminated one.
        if (n > 0 && (uint8_t)s[0] == n - 1) { s++; n--; }
        while (n > 0 && s[n - 1] == 0) n--;
        tk.handler_name.assign(s, n);
    }
    if (find_box(mdia.payload, mdia.payload_size, fourcc("mdhd"), b) && b.payload_size >= 20) {
        if (b.payload[0] == 1 && b.payload_size >= 32) {
            tk.timescale = be32(b.payload + 20);
            tk.duration = be64(b.payload + 24);
        } else {
            tk.timescale = be32(b.payload + 12);
            tk.duration = be32(b.payload + 16);
        }
    }
    if (!find_box(mdia.payload, mdia.payload_size, fourcc("minf"), minf)) return false;
    if (!find_box(minf.payload, minf.payload_size, fourcc("stbl"), stbl)) return false;

    if (find_box(stbl.payload, stbl.payload_size, fourcc("stsd"), b) && b.payload_size > 16)
        tk.sample_type = be32(b.payload + 12);

    Box sizes, chunks, mapping, timing, composition;
    if (!find_box(stbl.payload, stbl.payload_size, fourcc("stsz"), sizes) || sizes.payload_size < 12)
        return false;
    const uint32_t fixed_size = be32(sizes.payload + 4);
    const uint32_t declared = be32(sizes.payload + 8);
    if (!declared || (!fixed_size && sizes.payload_size < 12 + 4ull * declared)) return false;
    const auto sample_size = [&](size_t i) {
        return fixed_size ? fixed_size : be32(sizes.payload + 12 + 4 * i);
    };

    const bool wide = !find_box(stbl.payload, stbl.payload_size, fourcc("stco"), chunks) ||
                      chunks.payload_size < 8;
    if (wide && (!find_box(stbl.payload, stbl.payload_size, fourcc("co64"), chunks) ||
                 chunks.payload_size < 8)) return false;
    const size_t stride = wide ? 8 : 4;
    const uint64_t chunk_count = be32(chunks.payload + 4);
    if (!chunk_count || chunks.payload_size < 8 + stride * chunk_count) return false;

    const uint32_t runs = find_box(stbl.payload, stbl.payload_size, fourcc("stsc"), mapping) &&
                          mapping.payload_size >= 8 ? be32(mapping.payload + 4) : 0;
    if (runs && mapping.payload_size < 8 + 12ull * runs) return false;
    const auto first_chunk = [&](uint32_t run) { return be32(mapping.payload + 8 + 12ull * run); };
    const auto samples_per_chunk = [&](uint32_t run) {
        return runs ? be32(mapping.payload + 12 + 12ull * run) : 1u;
    };
    const uint64_t chunk_end = chunk_count + 1;
    uint64_t mapped = runs ? 0 : chunk_count;
    if (runs && first_chunk(0) != 1) return false;
    uint64_t first = 1;
    for (uint32_t run = 0; run < runs; run++) {
        const bool last_run = run + 1 == runs;
        const uint64_t next = last_run ? chunk_end : first_chunk(run + 1);
        if (!last_run && next <= first) return false;
        mapped += (std::min(next, chunk_end) - std::min(first, chunk_end)) * samples_per_chunk(run);
        first = next;
    }

    const uint32_t time_runs = find_box(stbl.payload, stbl.payload_size, fourcc("stts"), timing) &&
                               timing.payload_size >= 8 ? be32(timing.payload + 4) : 0;
    const uint32_t composition_runs = tk.timescale &&
        find_box(stbl.payload, stbl.payload_size, fourcc("ctts"), composition) &&
        composition.payload_size >= 8 ? be32(composition.payload + 4) : 0;
    if ((time_runs && timing.payload_size < 8 + 8ull * time_runs) ||
        (composition_runs && composition.payload_size < 8 + 8ull * composition_runs)) return false;

    size_t count = (size_t)std::min<uint64_t>(declared, mapped);
    uint64_t payload = 0;
    if (fixed_size) {
        count = (size_t)std::min<uint64_t>(count, budget.payload / fixed_size);
        payload = (uint64_t)count * fixed_size;
    } else {
        size_t i = 0;
        for (; i < count && i <= budget.entries; i++) {
            const uint32_t bytes = sample_size(i);
            if (bytes > budget.payload - payload) break;
            payload += bytes;
        }
        count = i;
    }
    if (count > budget.entries) {
        error = "video sample tables exceed the memory budget";
        return false;
    }
    if (count == 0) return false;

    tk.samples.resize(count);
    uint32_t run = 0;
    size_t si = 0;
    for (uint64_t ci = 1; ci < chunk_end && si < count; ci++) {
        if (run + 1 < runs && ci == first_chunk(run + 1)) run++;
        const uint32_t per = samples_per_chunk(run);
        const uint8_t* offset = chunks.payload + 8 + stride * (ci - 1);
        uint64_t off = wide ? be64(offset) : be32(offset);
        for (uint32_t k = 0; k < per && si < count; k++, si++) {
            const uint32_t bytes = sample_size(si);
            tk.samples[si].offset = off;
            tk.samples[si].size = bytes;
            off += bytes;
        }
    }

    if (time_runs) {
        uint64_t dts = 0;
        size_t k = 0;
        for (uint32_t i = 0; i < time_runs && k < count; i++) {
            const uint32_t n = be32(timing.payload + 8 + 8ull * i);
            const uint32_t delta = be32(timing.payload + 12 + 8ull * i);
            for (uint32_t j = 0; j < n && k < count; j++, k++) {
                tk.samples[k].t = tk.timescale ? (double)dts / tk.timescale : 0.0;
                dts += delta;
            }
        }
    }
    if (composition_runs) {
        const bool is_signed = composition.payload[0] == 1;
        size_t k = 0;
        for (uint32_t i = 0; i < composition_runs && k < count; i++) {
            const uint32_t n = be32(composition.payload + 8 + 8ull * i);
            const uint32_t v = be32(composition.payload + 12 + 8ull * i);
            const double off = (is_signed ? (double)(int32_t)v : (double)v) / tk.timescale;
            for (uint32_t j = 0; j < n && k < count; j++, k++) tk.samples[k].cto = off;
        }
    }
    budget.payload -= payload;
    budget.entries -= count;
    return true;
}

// The two `udta` keys this needs: what a GoPro calls the projection, and that
// projection's own numbers. Nested rather than scanned for, so four bytes
// spelling PRJT inside somebody's payload cannot answer.
void gpmf_projection(const uint8_t* p, size_t n, int depth, VideoProjection& out) {
    for (size_t off = 0; off + 8 <= n;) {
        const uint32_t key = be32(p + off);
        const uint8_t type = p[off + 4];
        const size_t len = (size_t)p[off + 5] * be16(p + off + 6);
        if (off + 8 + len > n) break;
        if (key == fourcc("PRJT") && type == 'F' && len >= 4)
            out.name.assign((const char*)p + off + 8, 4);
        else if (key == fourcc("PMOD") && type == 'L' && out.mode.empty())
            for (size_t i = 0; i + 4 <= len && i < 64; i += 4)
                out.mode.push_back(be32(p + off + 8 + i));
        else if (type == 0 && depth < 4)
            gpmf_projection(p + off + 8, len, depth + 1, out);
        off += 8 + ((len + 3) & ~(size_t)3);
    }
}

// Scans the top-level boxes for moov, which may follow mdat, and stops at the
// first thing that is not a box (an Insta360 trailer, say).
bool read_movie(const Source& src, Movie& mv, bool& is_mp4, std::string& error) {
    is_mp4 = false;
    uint8_t hdr[16];
    uint64_t off = 0;
    std::vector<uint8_t> moov;
    while (off + 8 <= src.size()) {
        if (!src.read(off, hdr, 8)) break;
        uint64_t size = be32(hdr);
        const uint32_t type = be32(hdr + 4);
        uint64_t h = 8;
        if (size == 1) {
            if (!src.read(off + 8, hdr + 8, 8)) break;
            size = be64(hdr + 8);
            h = 16;
        } else if (size == 0) {
            size = src.size() - off;
        }
        if (size < h || size > src.size() - off) break;
        if (type == fourcc("ftyp")) is_mp4 = true;
        if (type == fourcc("meta") && size - h < (4u << 20))
            src.readVec(off + h, (size_t)(size - h), mv.file_meta);
        if (type == fourcc("kfix")) { mv.kfix_off = off + h; mv.kfix_size = size - h; }
        if (type == fourcc("kvar")) { mv.kvar_off = off + h; mv.kvar_size = size - h; }
        if (type == fourcc("moov")) {
            if (size - h > (1ull << 30)) { error = "moov box over 1 GiB"; return false; }
            if (!src.readVec(off + h, (size_t)(size - h), moov)) { error = "truncated moov"; return false; }
            is_mp4 = true;
        }
        off += size;
    }
    if (moov.empty()) return false;

    const auto host = spirula::hostMemory();
    const size_t headroom = host.available && host.commit ? std::min(host.available, host.commit)
                                                         : std::max(host.available, host.commit);
    // Source, telemetry and preview workers can probe concurrently.
    const size_t sample_ram = std::min<size_t>(128u << 20, (headroom ? headroom : 512u << 20) / 16);
    SampleBudget budget{src.size(), sample_ram / sizeof(Sample)};
    each_box(moov.data(), moov.size(), [&](const Box& b) {
        if (!error.empty()) return;
        if (b.type == fourcc("mvhd") && b.payload_size >= 20) {
            if (b.payload[0] == 1 && b.payload_size >= 32) {
                mv.creation_1904 = be64(b.payload + 4);
                mv.timescale = be32(b.payload + 20);
                mv.duration = be64(b.payload + 24);
            } else {
                mv.creation_1904 = be32(b.payload + 4);
                mv.timescale = be32(b.payload + 12);
                mv.duration = be32(b.payload + 16);
            }
        } else if (b.type == fourcc("trak")) {
            Track tk;
            if (parse_trak(b.payload, b.payload_size, budget, tk, error)) mv.tracks.push_back(std::move(tk));
        } else if (b.type == fourcc("udta")) {
            mv.udta.assign(b.payload, b.payload + b.payload_size);
            Box g;
            if (find_box(b.payload, b.payload_size, fourcc("GPMF"), g))
                gpmf_projection(g.payload, g.payload_size, 0, mv.projection);
        } else if (b.type == fourcc("meta")) {
            mv.moov_meta.assign(b.payload, b.payload + b.payload_size);
        }
    });
    return error.empty();
}

// ================
// Time helpers
// ================

// Spreads the `count` readings of payload `i` from its own start to the
// next payload's, the way gpmf-parser does; the last payload reuses the
// previous spacing.
void spread_times(const std::vector<double>& starts, const std::vector<size_t>& counts,
                  std::vector<double>& out) {
    out.clear();
    double prev_step = 0;
    for (size_t i = 0; i < starts.size(); i++) {
        double step = prev_step;
        if (i + 1 < starts.size() && counts[i] > 0)
            step = (starts[i + 1] - starts[i]) / (double)counts[i];
        if (!(step > 0)) step = prev_step;
        for (size_t j = 0; j < counts[i]; j++) out.push_back(starts[i] + step * (double)j);
        if (step > 0) prev_step = step;
    }
}

// ================
// GPMF (GoPro)
// ================

struct Klv {
    uint32_t key = 0;
    uint8_t type = 0;
    uint8_t size = 0;
    uint16_t repeat = 0;
    const uint8_t* data = nullptr;
    size_t len() const { return (size_t)size * repeat; }
    size_t padded() const { return (len() + 3) & ~(size_t)3; }
};

bool klv_read(const uint8_t* p, size_t avail, Klv& k) {
    if (avail < 8) return false;
    k.key = be32(p);
    k.type = p[4];
    k.size = p[5];
    k.repeat = be16(p + 6);
    k.data = p + 8;
    return 8 + k.len() <= avail;
}

// One STRM: the numbers a data key needs to be decoded.
struct GpmfStream {
    bool has_stmp = false;
    uint64_t stmp = 0;
    std::vector<double> scal;
    std::string orin, type_def, unit;
    uint32_t gpsf = 0;
    bool has_gpsf = false;
    double gpsp = 0;
    double gpsu_unix = 0;
    Klv data;
    bool has_data = false;
};

// Element width of one GPMF type letter; 0 for anything not a number.
size_t gpmf_width(char c) {
    switch (c) {
        case 'b': case 'B': return 1;
        case 's': case 'S': return 2;
        case 'l': case 'L': case 'f': return 4;
        case 'd': case 'j': case 'J': return 8;
        default: return 0;
    }
}

double gpmf_typed(char c, const uint8_t* p) {
    switch (c) {
        case 'b': return (double)(int8_t)p[0];
        case 'B': return (double)p[0];
        case 's': return (double)(int16_t)be16(p);
        case 'S': return (double)be16(p);
        case 'l': return (double)(int32_t)be32(p);
        case 'L': return (double)be32(p);
        case 'f': return (double)bef32(p);
        case 'd': return bef64(p);
        case 'j': return (double)(int64_t)be64(p);
        case 'J': return (double)be64(p);
        default:  return 0.0;
    }
}

// "yymmddhhmmss.sss" -> unix seconds; 0 when malformed.
double gpsu_to_unix(const uint8_t* s, size_t n) {
    if (n < 12) return 0;
    auto two = [&](size_t o) { return (s[o] - '0') * 10 + (s[o + 1] - '0'); };
    for (size_t i = 0; i < 12; i++) if (s[i] < '0' || s[i] > '9') return 0;
    int y = 2000 + two(0), m = two(2), d = two(4);
    int hh = two(6), mm = two(8), ss = two(10);
    double frac = 0;
    if (n >= 16 && s[12] == '.') frac = (two(13) * 10 + (s[15] - '0')) / 1000.0;
    // Days since the epoch, civil-from-days (Howard Hinnant).
    y -= m <= 2;
    const int era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = (unsigned)(y - era * 400);
    const unsigned doy = (153 * (unsigned)(m + (m > 2 ? -3 : 9)) + 2) / 5 + (unsigned)d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    const long long days = (long long)era * 146097 + (long long)doe - 719468;
    return (double)days * 86400.0 + hh * 3600.0 + mm * 60.0 + ss + frac;
}

struct GpmfAccum {
    // Per data key: payload start times (us), counts, and the decoded rows.
    std::vector<double> starts;
    std::vector<size_t> counts;
    std::vector<std::vector<double>> rows;
    std::vector<uint8_t> fix;   // GPS only
    std::vector<double> dop;
    std::vector<double> unix_time;
    std::string orin, unit;
    double first_sample_t = 0;   // sample-table time of the first payload
};

void gpmf_walk(const uint8_t* p, size_t n, GpmfStream* strm,
               const std::function<void(const GpmfStream&)>& on_stream,
               std::string& device_name, int depth = 0) {
    size_t off = 0;
    while (off + 8 <= n) {
        Klv k;
        if (!klv_read(p + off, n - off, k)) return;
        const size_t adv = 8 + k.padded();
        if (k.type == 0 && depth < 4) {
            if (k.key == fourcc("STRM")) {
                GpmfStream s;
                gpmf_walk(k.data, k.len(), &s, on_stream, device_name, depth + 1);
                if (s.has_data) on_stream(s);
            } else {
                gpmf_walk(k.data, k.len(), strm, on_stream, device_name, depth + 1);
            }
        } else if (k.key == fourcc("DVNM") && k.type == 'c') {
            device_name.assign((const char*)k.data, k.len());
            while (!device_name.empty() && device_name.back() == 0) device_name.pop_back();
        } else if (strm) {
            GpmfStream& s = *strm;
            if (k.key == fourcc("STMP") && k.type == 'J' && k.len() >= 8) {
                s.stmp = be64(k.data);
                s.has_stmp = true;
            } else if (k.key == fourcc("SCAL")) {
                s.scal.clear();
                const size_t w = gpmf_width((char)k.type);
                if (w) for (size_t i = 0; i < k.len() / w; i++) s.scal.push_back(gpmf_typed((char)k.type, k.data + i * w));
            } else if (k.key == fourcc("ORIN") && k.type == 'c') {
                s.orin.assign((const char*)k.data, k.len());
            } else if (k.key == fourcc("TYPE") && k.type == 'c') {
                s.type_def.assign((const char*)k.data, k.len());
                while (!s.type_def.empty() && s.type_def.back() == 0) s.type_def.pop_back();
            } else if ((k.key == fourcc("SIUN") || k.key == fourcc("UNIT")) && k.type == 'c') {
                s.unit.assign((const char*)k.data, std::min<size_t>(k.len(), 16));
            } else if (k.key == fourcc("GPSF") && k.type == 'L' && k.len() >= 4) {
                s.gpsf = be32(k.data);
                s.has_gpsf = true;
            } else if (k.key == fourcc("GPSP") && k.type == 'S' && k.len() >= 2) {
                s.gpsp = be16(k.data) / 100.0;
            } else if (k.key == fourcc("GPSU") && k.type == 'U') {
                s.gpsu_unix = gpsu_to_unix(k.data, k.len());
            } else if (k.key == fourcc("ACCL") || k.key == fourcc("GYRO") || k.key == fourcc("MAGN") ||
                       k.key == fourcc("GRAV") || k.key == fourcc("CORI") || k.key == fourcc("GPS5") ||
                       k.key == fourcc("GPS9") || k.key == fourcc("SHUT") || k.key == fourcc("ISOE")) {
                s.data = k;
                s.has_data = true;
            }
        }
        off += adv;
    }
}

// Decodes one STRM's data key into rows of doubles, scaled.
bool gpmf_rows(const GpmfStream& s, std::vector<std::vector<double>>& rows) {
    const Klv& k = s.data;
    rows.clear();
    std::vector<char> layout;
    if (k.type == '?') {
        for (char c : s.type_def) if (gpmf_width(c)) layout.push_back(c);
    } else {
        const size_t w = gpmf_width((char)k.type);
        if (!w || k.size % w) return false;
        layout.assign(k.size / w, (char)k.type);
    }
    size_t row_bytes = 0;
    for (char c : layout) row_bytes += gpmf_width(c);
    if (layout.empty() || row_bytes != k.size) return false;
    for (size_t r = 0; r < k.repeat; r++) {
        std::vector<double> row(layout.size());
        const uint8_t* p = k.data + r * k.size;
        for (size_t c = 0; c < layout.size(); c++) {
            double v = gpmf_typed(layout[c], p);
            p += gpmf_width(layout[c]);
            if (!s.scal.empty()) {
                const double sc = s.scal.size() == layout.size() ? s.scal[c] : s.scal[0];
                if (sc != 0) v /= sc;
            }
            row[c] = v;
        }
        rows.push_back(std::move(row));
    }
    return true;
}

// ORIN names each column's axis, lower case negated: "XzY" is x, -z, y.
// Missing, it is the (z, x, y) the early GPMF spec documents for HERO5.
void orin_apply(const std::string& orin, const std::vector<double>& row, TelemetryVec& v) {
    std::string o = orin.size() >= 3 ? orin.substr(0, 3) : "ZXY";
    double out[3] = {0, 0, 0};
    for (int c = 0; c < 3 && c < (int)row.size(); c++) {
        const char ch = o[c];
        const int axis = std::tolower(ch) - 'x';
        if (axis < 0 || axis > 2) continue;
        out[axis] = std::isupper(ch) ? row[c] : -row[c];
    }
    v.x = out[0]; v.y = out[1]; v.z = out[2];
}

bool read_gpmf(const Source& src, const Track& tk, Telemetry& out, std::string& error) {
    std::map<uint32_t, GpmfAccum> acc;
    std::string device_name;
    std::vector<uint8_t> buf;
    bool any = false;
    for (size_t i = 0; i < tk.samples.size(); i++) {
        const Sample& sm = tk.samples[i];
        if (sm.size < 8 || sm.size > (64u << 20)) continue;
        if (!src.readVec(sm.offset, sm.size, buf)) { error = "truncated gpmd sample"; return false; }
        auto on_stream = [&](const GpmfStream& s) {
            std::vector<std::vector<double>> rows;
            if (!gpmf_rows(s, rows) || rows.empty()) return;
            GpmfAccum& a = acc[s.data.key];
            if (a.starts.empty()) a.first_sample_t = sm.t;
            // The payload's place on the video clock comes from the sample
            // table; STMP only spaces the readings within it.
            a.starts.push_back(s.has_stmp ? (double)s.stmp * 1e-6 : sm.t);
            a.counts.push_back(rows.size());
            if (a.orin.empty()) a.orin = s.orin;
            if (a.unit.empty()) a.unit = s.unit;
            if (s.data.key == fourcc("GPS5")) {
                a.fix.push_back((uint8_t)(s.has_gpsf ? s.gpsf : 3));
                a.dop.push_back(s.gpsp);
                a.unix_time.push_back(s.gpsu_unix);
            }
            for (auto& r : rows) a.rows.push_back(std::move(r));
            any = true;
        };
        gpmf_walk(buf.data(), buf.size(), nullptr, on_stream, device_name);
    }
    if (!any) return true;

    out.carrier = TelemetryCarrier::Gpmf;
    if (!device_name.empty()) out.camera = device_name;

    // STMP runs on the camera clock, whose zero is not the first frame: shift
    // each stream so its first payload lands where the sample table put it.
    for (auto& kv : acc) {
        GpmfAccum& a = kv.second;
        if (a.starts.empty()) continue;
        const double shift = a.first_sample_t - a.starts[0];
        for (double& s : a.starts) s += shift;
    }

    auto vec_stream = [&](uint32_t key, std::vector<TelemetryVec>& dst, double unit_scale,
                          bool apply_orin) {
        auto it = acc.find(key);
        if (it == acc.end()) return;
        GpmfAccum& a = it->second;
        std::vector<double> times;
        spread_times(a.starts, a.counts, times);
        dst.reserve(a.rows.size());
        for (size_t i = 0; i < a.rows.size() && i < times.size(); i++) {
            TelemetryVec v;
            v.t = times[i];
            if (apply_orin) orin_apply(a.orin, a.rows[i], v);
            else if (a.rows[i].size() >= 3) { v.x = a.rows[i][0]; v.y = a.rows[i][1]; v.z = a.rows[i][2]; }
            v.x *= unit_scale; v.y *= unit_scale; v.z *= unit_scale;
            dst.push_back(v);
        }
        if (apply_orin && a.orin.empty())
            out.notes.push_back(fourcc_str(key) + ": no ORIN, columns taken as (z, x, y)");
    };
    vec_stream(fourcc("ACCL"), out.accel, 1.0, true);
    vec_stream(fourcc("GYRO"), out.gyro, 1.0, true);
    vec_stream(fourcc("MAGN"), out.magnet, 1.0, true);
    vec_stream(fourcc("GRAV"), out.gravity, 1.0, false);
    // GRAV is written as (X, Z, Y) of the ORIN frame: 3-4 deg from the
    // averaged accelerometer on three MAX files once swapped, 60-97 deg before.
    for (TelemetryVec& g : out.gravity) std::swap(g.y, g.z);
    if (!out.gravity.empty()) out.notes.push_back("GRAV columns swapped from (X, Z, Y) into the ORIN frame");
    if (auto it = acc.find(fourcc("ACCL")); it != acc.end() && !it->second.orin.empty())
        out.notes.push_back("ACCL/GYRO ORIN " + it->second.orin.substr(0, 3) +
                            " applied: axes are GoPro's documented camera frame");
    if (auto it = acc.find(fourcc("GYRO")); it != acc.end() && it->second.unit.rfind("deg", 0) == 0) {
        for (TelemetryVec& v : out.gyro) { v.x *= kPi / 180; v.y *= kPi / 180; v.z *= kPi / 180; }
        out.notes.push_back("GYRO unit was deg/s; converted");
    }

    if (auto it = acc.find(fourcc("CORI")); it != acc.end()) {
        GpmfAccum& a = it->second;
        std::vector<double> times;
        spread_times(a.starts, a.counts, times);
        for (size_t i = 0; i < a.rows.size() && i < times.size(); i++) {
            if (a.rows[i].size() < 4) continue;
            TelemetryQuat q;
            q.t = times[i];
            q.w = a.rows[i][0]; q.x = a.rows[i][1]; q.y = a.rows[i][2]; q.z = a.rows[i][3];
            out.orientation.push_back(q);
        }
        out.orientation_axes = "XZY";
        out.notes.push_back("orientation is CORI, one per frame; its conjugate takes (X, Z, Y) sensor vectors "
                            "to a fixed world vector (2-8 deg over three MAX files)");
    }

    for (uint32_t key : {fourcc("GPS5"), fourcc("GPS9")}) {
        auto it = acc.find(key);
        if (it == acc.end()) continue;
        GpmfAccum& a = it->second;
        std::vector<double> times;
        spread_times(a.starts, a.counts, times);
        size_t payload = 0, in_payload = 0;
        for (size_t i = 0; i < a.rows.size() && i < times.size(); i++) {
            while (payload < a.counts.size() && in_payload >= a.counts[payload]) { payload++; in_payload = 0; }
            const std::vector<double>& r = a.rows[i];
            TelemetryGps g;
            g.t = times[i];
            if (key == fourcc("GPS5") && r.size() >= 5) {
                g.lat = r[0]; g.lon = r[1]; g.alt = r[2]; g.has_alt = true;
                g.speed = r[3];
                if (payload < a.fix.size()) g.fix = a.fix[payload] >= 2;
                if (payload < a.dop.size()) g.dop = a.dop[payload];
                if (payload < a.unix_time.size() && a.unix_time[payload] > 0)
                    g.unix_time = a.unix_time[payload] + (times[i] - a.starts[payload]);
            } else if (key == fourcc("GPS9") && r.size() >= 9) {
                g.lat = r[0]; g.lon = r[1]; g.alt = r[2]; g.has_alt = true;
                g.speed = r[3];
                g.unix_time = 946684800.0 + r[5] * 86400.0 + r[6];
                g.dop = r[7];
                g.fix = r[8] >= 2;
            } else {
                in_payload++;
                continue;
            }
            out.gps.push_back(g);
            in_payload++;
        }
        out.notes.push_back(std::string(key == fourcc("GPS5") ? "GPS5" : "GPS9") +
                            ": one fix flag per payload; unix time from GPSU");
    }

    // SHUT (seconds) and ISOE, one per frame each, in streams of their own.
    if (auto sh = acc.find(fourcc("SHUT")); sh != acc.end()) {
        const auto iso = acc.find(fourcc("ISOE"));
        std::vector<double> ts, ti;
        spread_times(sh->second.starts, sh->second.counts, ts);
        if (iso != acc.end()) spread_times(iso->second.starts, iso->second.counts, ti);
        size_t j = 0;
        for (size_t i = 0; i < sh->second.rows.size() && i < ts.size(); i++) {
            TelemetryExposure e;
            e.t = ts[i];
            e.shutter = sh->second.rows[i].empty() ? -1 : sh->second.rows[i][0];
            if (!(e.shutter > 0)) continue;
            while (j + 1 < ti.size() && std::fabs(ti[j + 1] - e.t) <= std::fabs(ti[j] - e.t)) j++;
            if (j < ti.size() && j < iso->second.rows.size() && !iso->second.rows[j].empty() &&
                std::fabs(ti[j] - e.t) < 0.5)
                e.iso = iso->second.rows[j][0];
            out.exposure.push_back(e);
        }
    }
    return true;
}

// ================
// CAMM (Google camera motion metadata)
// ================

bool read_camm(const Source& src, const Track& tk, Telemetry& out, std::string& error) {
    std::vector<uint8_t> buf;
    bool any = false;
    for (const Sample& sm : tk.samples) {
        if (sm.size < 4 || sm.size > 4096) continue;
        if (!src.readVec(sm.offset, sm.size, buf)) { error = "truncated camm sample"; return false; }
        const uint16_t type = le16(buf.data() + 2);
        const uint8_t* p = buf.data() + 4;
        const size_t n = buf.size() - 4;
        auto vec3 = [&](std::vector<TelemetryVec>& dst) {
            if (n < 12) return;
            dst.push_back({sm.t, (double)lef32(p), (double)lef32(p + 4), (double)lef32(p + 8)});
            any = true;
        };
        switch (type) {
            case 0: {
                if (n < 12) break;
                const double ax = lef32(p), ay = lef32(p + 4), az = lef32(p + 8);
                const double a = std::sqrt(ax * ax + ay * ay + az * az);
                TelemetryQuat q;
                q.t = sm.t;
                if (a > 1e-12) {
                    const double s = std::sin(a / 2) / a;
                    q.w = std::cos(a / 2); q.x = ax * s; q.y = ay * s; q.z = az * s;
                }
                out.orientation.push_back(q);
                any = true;
                break;
            }
            case 1:
                if (n >= 8) out.frame_readout = (double)(int32_t)le32(p + 4) * 1e-9;
                break;
            case 2: vec3(out.gyro); break;
            case 3: vec3(out.accel); break;
            case 5:
                if (n >= 24) {
                    TelemetryGps g;
                    g.t = sm.t;
                    g.lat = lef64(p); g.lon = lef64(p + 8); g.alt = lef64(p + 16); g.has_alt = true;
                    g.fix = true;
                    out.gps.push_back(g);
                    any = true;
                }
                break;
            case 6:
                if (n >= 56) {
                    TelemetryGps g;
                    g.t = sm.t;
                    g.unix_time = lef64(p);
                    g.fix = (int32_t)le32(p + 8) >= 2;
                    g.lat = lef64(p + 12); g.lon = lef64(p + 20);
                    g.alt = lef32(p + 28); g.has_alt = true;
                    g.dop = lef32(p + 32);
                    const double ve = lef32(p + 40), vn = lef32(p + 44);
                    g.speed = std::sqrt(ve * ve + vn * vn);
                    g.track = std::fmod(std::atan2(ve, vn) * 180 / kPi + 360.0, 360.0);
                    out.gps.push_back(g);
                    any = true;
                }
                break;
            case 7: vec3(out.magnet); break;
            default: break;
        }
    }
    if (!any) return true;
    out.carrier = TelemetryCarrier::Camm;
    out.notes.push_back("CAMM: type 6 'dop' is the horizontal accuracy in metres; orientation is the "
                        "angle-axis record as written");
    return true;
}

// ================
// DJI djmd (dvtm protobuf)
// ================

struct DjiClip {
    std::string proto, product, serial, firmware;
    double sensor_fps = 0, imu_rate = 0, readout = 0, focal = 0;
};

// Field numbers per dvtm proto; 0 = not carried. The defaults are the Osmo
// 360's (dvtm_oq101), and stay the guess for any proto not checked on a clip.
struct DjiLayout {
    uint32_t clip_focal = 8, clip_rate = 10, clip_fps = 11;
    uint32_t cam_accel = 10;
    uint32_t cam_iso = 0, cam_shutter = 0, cam_ct = 0;
    uint32_t gps = 2, gps_status = 3;
    bool coord_has_unit = true;   // false: degrees, no unit field
    uint32_t rel_alt = 0;         // f32 mm
    // The attitude's world is z-down: 0.23 deg from the GPS-levelled +Z of a
    // 2090-image model of an Avata 360 flight.
    bool attitude_z_down = false;
    bool verified = false;
    bool imu_raw = false;         // raw six axes at imu.5; both batches timed by their stamps
};

// Avata 360: checked frame by frame against the SRT of a 139 s flight. Its
// ClipMeta.8 is the Osmo's .10, the IMU rate (table "ClipMeta.8"):
// https://github.com/Kemerd/OpenOSV/blob/c09a2bfa017d0799553f01c58ccdd6063ac281cd/docs/FORMAT.md
DjiLayout dji_layout(const std::string& proto) {
    DjiLayout l;
    // The Xtra 360 (dh2501) writes the Osmo 360's message tree, field for field.
    if (proto == "dvtm_oq101.proto" || proto == "dvtm_dh2501.proto") {
        l.verified = true;
    } else if (proto == "dvtm_AVATA360.proto") {
        l.clip_focal = 0; l.clip_rate = 8; l.clip_fps = 9;
        l.cam_accel = 0;
        l.cam_iso = 3; l.cam_shutter = 4; l.cam_ct = 6;
        l.gps = 4; l.gps_status = 0;
        l.coord_has_unit = false;
        l.rel_alt = 5;
        l.attitude_z_down = true;
        l.verified = true;
    } else if (proto == "dvtm_OQ102.proto") {
        // The Osmo 360 II writes the Avata 360's eagle4_wa530 format under a new
        // declared name -- the wire format follows the product, as Schema::detect does.
        l = dji_layout("dvtm_AVATA360.proto");
        l.imu_raw = true;
        l.cam_shutter = 0;   // 3.2.4.1 is not the two-varint fraction here
    }
    return l;
}

std::string dji_camera_name(const DjiClip& c) {
    if (c.product.empty()) return "DJI";
    const bool branded = c.product.rfind("DJI", 0) == 0 || c.product.rfind("XTRA", 0) == 0;
    return branded ? c.product : "DJI " + c.product;
}

// A PbField points into the buffer it was parsed from, so a sub-message's
// field list has to outlive any pointer taken into it.
void dji_clip(const std::vector<PbField>& clip, DjiLayout& layout, DjiClip& c) {
    const auto hdr = pb_sub(pb_find(clip, 1));
    c.proto = pb_string(pb_find(hdr, 1));
    c.serial = pb_string(pb_find(hdr, 5));
    c.firmware = pb_string(pb_find(hdr, 6));
    c.product = pb_string(pb_find(hdr, 10));
    layout = dji_layout(c.proto);
    const auto readout = pb_sub(pb_find(clip, 4));
    if (const PbField* f = pb_find(readout, 1)) c.readout = (double)f->varint * 1e-9;
    // pb_each never yields field 0, so a layout's 0 finds nothing.
    const auto focal = pb_sub(pb_find(clip, layout.clip_focal));
    if (const PbField* f = pb_find(focal, 1)) c.focal = f->f32();
    const auto rate = pb_sub(pb_find(clip, layout.clip_rate));
    if (const PbField* f = pb_find(rate, 1)) c.imu_rate = (double)f->varint;
    const auto fps = pb_sub(pb_find(clip, layout.clip_fps));
    if (const PbField* f = pb_find(fps, 1)) c.sensor_fps = f->f32();
}

// One IMU batch: its samples hold their row index in t until dji_time_batches.
struct DjiBatch {
    double start;
    size_t begin, end, rows;
};

// A batch stamp is the low 32 bits of the frame's microsecond clock
// (telemetry-parser timing.rs anchor_us), so it is read against this frame's stamp.
double dji_batch_start(uint64_t stamp, uint64_t frame_us, double t) {
    return t + (double)(int32_t)(uint32_t)(stamp - frame_us) * 1e-6;
}

// Rows are spaced by the next batch's stamp: the Osmo 360 II reads every 995 us,
// not the stated 1000, so 41 rows at 1 ms run into the next batch. A missing
// next batch (the .LRF keeps every other one) falls back to the stated rate.
template <class S>
void dji_time_batches(const std::vector<DjiBatch>& bs, std::vector<S>& v, double rate) {
    for (size_t k = 0; k < bs.size(); k++) {
        const DjiBatch& b = bs[k];
        double dt = 1.0 / rate;
        if (k + 1 < bs.size() && b.rows) {
            const double gap = (bs[k + 1].start - b.start) / (double)b.rows;
            if (gap > 0.5 * dt && gap < 1.5 * dt) dt = gap;
        }
        for (size_t i = b.begin; i < b.end; i++) v[i].t = b.start + v[i].t * dt;
    }
}

bool read_dji(const Source& src, const Track& tk, Telemetry& out, std::string& error) {
    std::vector<uint8_t> buf;
    DjiClip clip;
    DjiLayout layout;
    bool have_clip = false, any = false, first = true;
    double t0 = 0;
    size_t attitude_frames = 0;
    std::vector<DjiBatch> raw_batches, attitude_batches;
    for (const Sample& sm : tk.samples) {
        if (sm.size < 2 || sm.size > (16u << 20)) continue;
        if (!src.readVec(sm.offset, sm.size, buf)) { error = "truncated dvtm sample"; return false; }
        const auto top = pb_fields(buf.data(), buf.size());
        if (top.empty()) continue;
        if (!have_clip) {
            if (const PbField* c = pb_find(top, 1)) {
                dji_clip(pb_sub(c), layout, clip);
                have_clip = !clip.proto.empty();
            }
        }
        const auto frame = pb_sub(pb_find(top, 3));
        if (frame.empty()) continue;
        const auto fh = pb_sub(pb_find(frame, 1));
        const PbField* ts = pb_find(fh, 2);
        if (!ts) continue;
        const double t_abs = (double)ts->varint * 1e-6;
        if (first) { t0 = t_abs; first = false; }
        const double t = t_abs - t0;

        const auto cam = pb_sub(pb_find(frame, 2));
        if (layout.cam_iso || layout.cam_shutter || layout.cam_ct) {
            TelemetryExposure e;
            e.t = t;
            const auto iso = pb_sub(pb_find(cam, layout.cam_iso));
            if (const PbField* f = pb_find(iso, 1); f && f->wire == 5) e.iso = f->f32();
            // Two varints [n, d] in one bytes field: n/d seconds.
            const auto shutter = pb_sub(pb_find(cam, layout.cam_shutter));
            if (const PbField* f = pb_find(shutter, 1); f && f->wire == 2) {
                const uint8_t *p = f->data, *end = f->data + f->len;
                uint64_t n = 0, d = 0;
                if (pb_varint(p, end, n) && pb_varint(p, end, d) && p == end && n && d)
                    e.shutter = (double)n / (double)d;
            }
            const auto ct = pb_sub(pb_find(cam, layout.cam_ct));
            if (const PbField* f = pb_find(ct, 1); f && f->wire == 0) e.color_temp = (double)f->varint;
            if (e.iso >= 0 || e.shutter >= 0 || e.color_temp >= 0) out.exposure.push_back(e);
        }
        if (const PbField* acc = pb_find(cam, layout.cam_accel)) {
            const auto a = pb_sub(acc);
            const PbField *x = pb_find(a, 2), *y = pb_find(a, 3), *z = pb_find(a, 4);
            if (x && y && z) {
                out.accel.push_back({t, x->f32() * kG, y->f32() * kG, z->f32() * kG});
                any = true;
            }
        }

        // oq101 (Osmo 360) and wa530 wrap the attitude in a cur/prev/next
        // message; wm169 stores it bare. The bare form has field 1 as a
        // varint timestamp, the wrapper has field 1 as a message.
        const auto imu = pb_sub(pb_find(frame, 3));
        const PbField* att = pb_find(imu, 2);
        auto attitude = pb_sub(att);
        if (!attitude.empty() && attitude[0].number == 1 && attitude[0].wire == 2)
            attitude = pb_sub(pb_find(attitude, 1));
        const bool stamped = layout.imu_raw && clip.imu_rate > 0;
        const PbField* att_stamp = stamped ? pb_find(attitude, 1) : nullptr;
        if (att_stamp && att_stamp->wire == 0) {
            DjiBatch b{dji_batch_start(att_stamp->varint, ts->varint, t), out.orientation.size(), 0, 0};
            for (const PbField& f : attitude) {
                if (f.number != 3 || f.wire != 2) continue;
                const auto q = pb_sub(&f);
                const PbField *w = pb_find(q, 1), *x = pb_find(q, 2), *y = pb_find(q, 3), *z = pb_find(q, 4);
                if (w && x && y && z) out.orientation.push_back({(double)b.rows, w->f32(), x->f32(), y->f32(), z->f32()});
                b.rows++;
            }
            b.end = out.orientation.size();
            if (b.end > b.begin) { attitude_batches.push_back(b); attitude_frames++; any = true; }
        } else if (!attitude.empty()) {
            std::vector<TelemetryQuat> qs;
            double offset = 0;
            for (const PbField& f : attitude) {
                if (f.number == 3 && f.wire == 2) {
                    const auto q = pb_sub(&f);
                    const PbField *w = pb_find(q, 1), *x = pb_find(q, 2), *y = pb_find(q, 3), *z = pb_find(q, 4);
                    if (w && x && y && z) qs.push_back({0, w->f32(), x->f32(), y->f32(), z->f32()});
                } else if (f.number == 4) {
                    offset = f.f32();
                }
            }
            const double frame_dt = clip.sensor_fps > 0 ? 1.0 / clip.sensor_fps : 0.0;
            for (size_t i = 0; i < qs.size(); i++) {
                qs[i].t = t + frame_dt * ((double)i - offset) / (double)qs.size();
                out.orientation.push_back(qs[i]);
            }
            if (!qs.empty()) { attitude_frames++; any = true; }
        }

        // DeviceRawAttitude: one row of gyro rad/s and accel g per quaternion.
        const auto raw = pb_sub(stamped ? pb_find(imu, 5) : nullptr);
        if (const PbField* stamp = pb_find(raw, 1); stamp && stamp->wire == 0) {
            DjiBatch b{dji_batch_start(stamp->varint, ts->varint, t), out.gyro.size(), 0, 0};
            for (const PbField& row : raw) {
                if (row.number != 2 || row.wire != 2) continue;
                float v[6];
                int have = 0;
                for (const PbField& axis : pb_sub(&row))
                    if (axis.number >= 1 && axis.number <= 6 && axis.wire == 5 && std::isfinite(axis.f32())) {
                        v[axis.number - 1] = axis.f32();
                        have |= 1 << (axis.number - 1);
                    }
                if (have == 0x3f) {
                    out.gyro.push_back({(double)b.rows, v[0], v[1], v[2]});
                    out.accel.push_back({(double)b.rows, v[3] * kG, v[4] * kG, v[5] * kG});
                }
                b.rows++;
            }
            b.end = out.gyro.size();
            if (b.end > b.begin) { raw_batches.push_back(b); any = true; }
        }

        const auto gimbal = pb_sub(pb_find(frame, 4));
        if (const PbField* gb = pb_find(gimbal, layout.gps)) {
            const auto g = pb_sub(gb);
            const auto coord = pb_sub(pb_find(g, 1));
            const PbField *lat = pb_find(coord, 2), *lon = pb_find(coord, 3);
            if (lat && lon) {
                const PbField* unit = pb_find(coord, 1);
                const bool rad = layout.coord_has_unit && (!unit || unit->varint == 0);
                TelemetryGps gp;
                gp.t = t;
                gp.lat = lat->f64() * (rad ? 180 / kPi : 1.0);
                gp.lon = lon->f64() * (rad ? 180 / kPi : 1.0);
                if (const PbField* alt = pb_find(g, 2)) { gp.alt = (double)(int32_t)alt->varint * 1e-3; gp.has_alt = true; }
                const PbField* st = pb_find(g, layout.gps_status);
                gp.fix = !st || st->varint != 1;
                const auto rel = pb_sub(pb_find(gimbal, layout.rel_alt));
                if (const PbField* r = pb_find(rel, 1); r && r->wire == 5) {
                    gp.rel_alt = r->f32() * 1e-3;
                    gp.has_rel_alt = true;
                }
                out.gps.push_back(gp);
                any = true;
            }
        }
    }
    if (!any) return true;
    dji_time_batches(raw_batches, out.gyro, clip.imu_rate);
    dji_time_batches(raw_batches, out.accel, clip.imu_rate);
    dji_time_batches(attitude_batches, out.orientation, clip.imu_rate);
    out.carrier = TelemetryCarrier::DjiDvtm;
    out.camera = dji_camera_name(clip);
    out.serial = clip.serial;
    out.firmware = clip.firmware;
    if (clip.readout > 0) out.frame_readout = clip.readout;
    if (clip.focal > 0) out.lens_focal = clip.focal;
    if (layout.attitude_z_down && attitude_frames) out.attitude_world_up[2] = -1;
    out.notes.push_back("dvtm proto " + clip.proto + (layout.verified ? "" : " (layout not verified on a sample)"));
    if (clip.imu_rate > 0) {
        char s[96];
        std::snprintf(s, sizeof s, "IMU fusion rate %.0f Hz, sensor %.3f fps", clip.imu_rate, clip.sensor_fps);
        std::string note = s;
        if (clip.focal > 0) {
            std::snprintf(s, sizeof s, ", focal %.1f px", clip.focal);
            note += s;
        }
        out.notes.push_back(note);
    }
    if (!raw_batches.empty()) out.notes.push_back("raw gyro rad/s and accel g per IMU sample, converted; timed by the batch stamps");
    else if (layout.cam_accel) out.notes.push_back("accel is one reading per frame in g, converted; no raw gyro is written");
    else out.notes.push_back("no accelerometer and no raw gyro are written");
    if (attitude_frames) out.notes.push_back("orientation is IMU_attitude_after_fusion: sense not documented, see the check");
    return true;
}

// ================
// Insta360 trailer
// ================

constexpr const char* kInstaMagic = "8db42d694ccc418790edff439fe026bf";
constexpr size_t kInstaHeader = 32 + 4 + 4 + 32;

struct InstaMeta {
    std::string camera, serial, firmware;
    int64_t first_frame_ts = 0;
    double readout = 0;
    double gyro_ts = 0;
    bool has_gyro_ts = false;
    int64_t first_gps_ts = 0;
    bool raw_gyro = false;
    double acc_range = 16, gyro_range = 2000;
    int fps = 0;
    std::string offset_v3, offset_v6;
    int stream_type = 0;
    double crop_src_w = 0, crop_dst_w = 0;   // the sensor window a track is scaled from
};

void insta_meta(const uint8_t* p, size_t n, InstaMeta& m) {
    pb_each(p, n, [&](const PbField& f) {
        switch (f.number) {
            case 1: m.serial = pb_string(&f); break;
            case 2: m.camera = pb_string(&f); break;
            case 3: m.firmware = pb_string(&f); break;
            case 20: m.fps = (int)f.varint; break;
            case 24: m.first_frame_ts = (int64_t)f.varint; break;
            case 25: m.readout = f.f64(); break;
            case 27: {
                const auto crop = pb_sub(&f);
                if (const PbField* a = pb_find(crop, 1)) m.crop_src_w = (double)a->varint;
                if (const PbField* b = pb_find(crop, 3)) m.crop_dst_w = (double)b->varint;
                break;
            }
            case 28: m.gyro_ts = f.f64(); break;
            case 29: m.has_gyro_ts = f.varint != 0; break;
            case 36: m.first_gps_ts = (int64_t)f.varint; break;
            case 54: m.offset_v3 = pb_string(&f); break;
            case 62: m.raw_gyro = f.varint != 0; break;
            case 111: m.offset_v6 = pb_string(&f); break;
            case 131: m.stream_type = (int)f.varint; break;
            case 65: {
                const auto cfg = pb_sub(&f);
                if (const PbField* a = pb_find(cfg, 1)) m.acc_range = (double)a->varint;
                if (const PbField* g = pb_find(cfg, 2)) m.gyro_range = (double)g->varint;
                break;
            }
            default: break;
        }
    });
}

// The vendor's player prefers the newest generation that states a lens model.
const std::string& insta_best_offset(const InstaMeta& m) {
    return insta360_lenses(m.offset_v6).empty() ? m.offset_v3 : m.offset_v6;
}

bool insta_detect(const Source& src) {
    if (src.size() < kInstaHeader) return false;
    char magic[32];
    return src.read(src.size() - 32, magic, 32) && std::memcmp(magic, kInstaMagic, 32) == 0;
}

struct InstaRec { uint8_t id, format; uint64_t offset, size; };

// A table of (id, format, size, offset) nearest the header is the only index:
// an Antigravity A1 writes records in 256 KiB slots with no [format u8][id u8]
// [size u32] descriptor after each, which an X5 has and the fallback walks.
std::vector<InstaRec> insta_records(const Source& src, uint64_t extra_size) {
    std::vector<InstaRec> recs;
    const uint64_t extra_start = src.size() - extra_size;
    uint64_t back = kInstaHeader + 6;
    std::vector<uint8_t> buf;
    uint8_t r[6];
    if (src.read(src.size() - back, r, 6) && r[1] == 0) {
        const uint64_t size = le32(r + 2);
        if (size <= src.size() - back && src.readVec(src.size() - back - size, (size_t)size, buf)) {
            // By overlap, not id: a slotted file has several records per id.
            std::map<uint64_t, uint64_t> taken;   // offset -> end
            for (size_t o = 0; o + 10 <= buf.size(); o += 10) {
                const uint8_t* e = buf.data() + o;
                const uint64_t rsize = le32(e + 2), roff = le32(e + 6);
                if (e[0] == 0 || rsize == 0 || roff + rsize > extra_size) continue;
                const auto after = taken.lower_bound(roff + rsize);
                if (after != taken.begin() && std::prev(after)->second > roff) continue;
                taken.emplace(roff, roff + rsize);
                recs.push_back({e[0], e[1], extra_start + roff, rsize});
            }
            if (!recs.empty()) return recs;
        }
    }
    while (back <= extra_size) {
        if (!src.read(src.size() - back, r, 6)) break;
        const uint64_t size = le32(r + 2);
        if (size > src.size() - back) break;
        recs.push_back({r[1], r[0], src.size() - back - size, size});
        back += size + 6;
    }
    return recs;
}

bool insta_extra_size(const Source& src, uint64_t& extra_size) {
    uint8_t hdr[kInstaHeader];
    if (!src.read(src.size() - kInstaHeader, hdr, kInstaHeader)) return false;
    extra_size = le32(hdr + 32);
    return extra_size <= src.size();
}

InstaMeta insta_read_meta(const Source& src, const std::vector<InstaRec>& recs) {
    InstaMeta meta;
    std::vector<uint8_t> buf;
    for (const InstaRec& r : recs) {
        if (r.id != 1 || r.size > (16u << 20)) continue;
        if (!src.readVec(r.offset, (size_t)r.size, buf)) continue;
        insta_meta(buf.data(), buf.size(), meta);
    }
    return meta;
}

bool insta_has_sensors(const std::vector<InstaRec>& recs) {
    return std::any_of(recs.begin(), recs.end(), [](const InstaRec& r) { return r.id == 3 || r.id == 7; });
}

// An exposure record's stamps as frame times. The record starts a second
// before the video and runs past its end: frame 0 is the stamp nearest zero.
// Empty unless every stamp after it steps like the frame rate.
std::vector<double> insta_frame_times(const std::vector<double>& stamps, double fps) {
    if (stamps.size() < 2 || !(fps > 0)) return {};
    size_t k0 = 0;
    for (size_t i = 1; i < stamps.size(); i++)
        if (std::fabs(stamps[i]) < std::fabs(stamps[k0])) k0 = i;
    if (std::fabs(stamps[k0]) > 0.75 / fps) return {};
    std::vector<double> out(stamps.begin() + (std::ptrdiff_t)k0, stamps.end());
    for (size_t i = 1; i < out.size(); i++) {
        const double step = out[i] - out[i - 1];
        if (step < 0.5 / fps || step > 1.5 / fps) return {};
    }
    return out;
}

// `original`, when given, is the full-resolution file of a proxy that carries
// no IMU or GPS of its own (an A1 PRX_*.prx beside its VID_*.insv). It is used
// only when it names the same camera and the same first frame.
bool read_insta360(const Source& own, const Movie* mv, Telemetry& out, std::string& error,
                   const Source* original = nullptr, const std::string& original_name = {}) {
    uint64_t extra_size = 0;
    if (!insta_extra_size(own, extra_size)) { error = "Insta360 trailer size exceeds the file"; return false; }
    std::vector<InstaRec> recs = insta_records(own, extra_size);
    const InstaMeta meta = insta_read_meta(own, recs);

    const Source* data_src = &own;
    InstaMeta dec = meta;
    uint64_t orig_extra = 0;
    if (!insta_has_sensors(recs) && original && insta_detect(*original) && insta_extra_size(*original, orig_extra)) {
        std::vector<InstaRec> orecs = insta_records(*original, orig_extra);
        const InstaMeta ometa = insta_read_meta(*original, orecs);
        if (insta_has_sensors(orecs) && ometa.serial == meta.serial &&
            ometa.first_frame_ts == meta.first_frame_ts) {
            recs = std::move(orecs);
            dec = ometa;
            data_src = original;
        }
    }
    const Source& src = *data_src;
    std::vector<uint8_t> buf;

    // Timestamps are relative to the first frame, as telemetry-parser (the
    // reference for this layout) computes them; the raw-gyro variant stamps
    // in microseconds and the float one in milliseconds.
    const double fft = (double)meta.first_frame_ts / 1000.0;
    const double gyro_shift = dec.has_gyro_ts ? dec.gyro_ts / 1000.0 : 0.0;
    auto fix_time = [&](double raw_ms) {
        double t = raw_ms / 1000.0 - fft;
        if (dec.raw_gyro) t /= 1000.0;
        return t - gyro_shift;
    };

    bool any = false;
    for (const InstaRec& r : recs) {
        if (r.id == 3) {
            if (r.size > (1ull << 31) || !src.readVec(r.offset, (size_t)r.size, buf)) { error = "unreadable Insta360 gyro record"; return false; }
            const size_t item = dec.raw_gyro ? 8 + 6 * 2 : 8 + 6 * 8;
            const size_t n = buf.size() / item;
            out.accel.reserve(out.accel.size() + n);
            out.gyro.reserve(out.gyro.size() + n);
            const double acc_scale = dec.raw_gyro ? dec.acc_range / 32768.0 : 1.0;
            const double gyro_scale = dec.raw_gyro ? dec.gyro_range / 32768.0 * kPi / 180.0 : 1.0;
            for (size_t i = 0; i < n; i++) {
                const uint8_t* p = buf.data() + i * item;
                const double t = fix_time((double)le64(p));
                double a[3], g[3];
                if (dec.raw_gyro) {
                    for (int k = 0; k < 3; k++) a[k] = ((double)le16(p + 8 + 2 * k) - 32768.0) * acc_scale;
                    for (int k = 0; k < 3; k++) g[k] = ((double)le16(p + 14 + 2 * k) - 32768.0) * gyro_scale;
                } else {
                    for (int k = 0; k < 3; k++) a[k] = lef64(p + 8 + 8 * k);
                    for (int k = 0; k < 3; k++) g[k] = lef64(p + 32 + 8 * k);
                }
                out.accel.push_back({t, a[0] * kG, a[1] * kG, a[2] * kG});
                out.gyro.push_back({t, g[0], g[1], g[2]});
            }
            any = any || n > 0;
        } else if (r.id == 7) {
            if (r.size > (256u << 20) || !src.readVec(r.offset, (size_t)r.size, buf)) { error = "unreadable Insta360 GPS record"; return false; }
            const size_t item = 53;
            const size_t n = buf.size() / item;
            for (size_t i = 0; i < n; i++) {
                const uint8_t* p = buf.data() + i * item;
                TelemetryGps g;
                g.unix_time = (double)le64(p) + le16(p + 8) / 1000.0;
                if (g.unix_time <= 0 || (p[10] != 'A' && p[10] != 'V')) continue;   // padding
                g.fix = p[10] == 'A';
                g.lat = std::fabs(lef64(p + 11)) * (p[19] == 'S' ? -1 : 1);
                g.lon = std::fabs(lef64(p + 20)) * (p[28] == 'W' ? -1 : 1);
                g.speed = lef64(p + 29);
                g.track = lef64(p + 37);
                g.alt = lef64(p + 45);
                g.has_alt = true;
                out.gps.push_back(g);
            }
            any = any || n > 0;
        } else if (r.id == 4) {
            // One (time, shutter in seconds) pair per frame, on the gyro's clock.
            // Unreadable, it is skipped: the IMU and GPS do not depend on it.
            if (r.size > (256u << 20) || !src.readVec(r.offset, (size_t)r.size, buf)) continue;
            const size_t n = buf.size() / 16;
            std::vector<double> stamps;
            for (size_t i = 0; i < n; i++) {
                const uint8_t* p = buf.data() + i * 16;
                TelemetryExposure e;
                e.t = fix_time((double)le64(p));
                e.shutter = lef64(p + 8);
                stamps.push_back(e.t);
                if (e.shutter > 0 && e.shutter < 60) out.exposure.push_back(e);
            }
            // A proxy that borrowed its sensors has its own frames, not these.
            if (data_src == &own) out.frame_times = insta_frame_times(stamps, out.video_fps);
            any = any || !out.exposure.empty();
        }
    }
    if (!any) return true;

    out.carrier = TelemetryCarrier::Insta360;
    out.camera = meta.camera;
    out.serial = meta.serial;
    out.firmware = meta.firmware;
    if (meta.readout > 0) out.frame_readout = meta.readout / 1000.0;

    // GPS carries wall-clock time only. The metadata's creation_time is a
    // local-time YYYYMMDDHHMMSS number, so the movie header (UTC) is what
    // places the video on that clock; on an X5 it matched the first fix.
    double start = mv ? mv->unixStart() : 0.0;
    if (start > 0 && !out.gps.empty()) {
        out.video_unix_start = start;
        for (TelemetryGps& g : out.gps) g.t = g.unix_time - start;
    }
    if (data_src != &own) out.notes.push_back("IMU and GPS read from " + original_name + ": this file carries none");
    out.notes.push_back(std::string("gyro record ") + (dec.raw_gyro ? "raw int16" : "float64") +
                        "; accel converted from g; axes are the IMU's own, not the lens frame");
    const size_t lenses = insta360_lenses(insta_best_offset(meta)).size();
    if (lenses) out.notes.push_back("lens calibration for " + std::to_string(lenses) + " lens(es)");
    if (!out.gps.empty() && !(start > 0)) out.notes.push_back("no movie creation time: GPS t left at 0");
    return true;
}

// ================
// Kandao kfix / kvar (QooCam)
// ================

// Measured on QooCam 3 Ultras (docs/notes/imu-gps-for-sfm.md §2.4): 20-byte
// IMU records at 0.8 to 1 kHz, stamped on the clock PTS stamps the frames with.
bool read_kandao(const Source& src, const Movie& mv, Telemetry& out, std::string& error) {
    if (mv.kvar_size > (1ull << 30)) { error = "kvar box over 1 GiB"; return false; }
    std::vector<uint8_t> kvar, kfix;
    if (!src.readVec(mv.kvar_off, (size_t)mv.kvar_size, kvar)) { error = "truncated kvar"; return false; }
    if (mv.kfix_size > (1u << 20) || !src.readVec(mv.kfix_off, (size_t)mv.kfix_size, kfix)) kfix.clear();
    const std::vector<kandao::Field> var = kandao::fields(kvar.data(), kvar.size());
    const std::vector<kandao::Field> fix = kandao::fields(kfix.data(), kfix.size());

    const kandao::Field* imu = kandao::find(var, "IMU");
    const kandao::Field* info_f = kandao::find(var, "INFO");
    const std::string info = info_f ? info_f->str() : std::string();
    const double gyro_range = kandao::info_value(info, "V_G_RANGE");    // deg/s at int16 full scale
    const double accel_range = kandao::info_value(info, "V_A_RANGE");   // g at int16 full scale
    const double axes = kandao::info_value(info, "V_IMU_F");
    const size_t item = 8 + 6 * 2;
    const bool imu_ok = imu && imu->size >= item && gyro_range > 0 && accel_range > 0 && (axes < 0 || axes == 6);

    // PTS_UNIT 1 is microseconds; 0 and 2 are ExifTool's reading of the field.
    double tick = 1e-6;
    if (const kandao::Field* u = kandao::find(var, "PTS_UNIT"); u && u->size >= 4)
        tick = le32(u->data) == 0 ? 1e-3 : le32(u->data) == 2 ? 1e-9 : 1e-6;
    const kandao::Field* pts = kandao::find(var, "PTS");
    const bool have_pts = pts && pts->size >= 8;
    const uint64_t first_frame = have_pts ? le64(pts->data) : imu_ok ? le64(imu->data) : 0;
    // The first and last frame in seconds on that clock, which the logs' ms share.
    const double first_s = (double)first_frame * tick;
    const double last_s = have_pts ? (double)le64(pts->data + (pts->size / 8 - 1) * 8) * tick
                                   : first_s + mv.durationSec();

    size_t reordered = 0;
    if (imu_ok) {
        const size_t n = imu->size / item;
        // Firmware 1.0.1 writes a record a few places late now and then (1554 of
        // 377240 in one clip); in time order every step is 1.2 ms again.
        std::vector<size_t> order(n);
        for (size_t i = 0; i < n; i++) order[i] = i;
        for (size_t i = 1; i < n; i++) reordered += le64(imu->data + i * item) < le64(imu->data + (i - 1) * item);
        if (reordered)
            std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
                return le64(imu->data + a * item) < le64(imu->data + b * item);
            });
        const double gyro_scale = gyro_range / 32768.0 * kPi / 180.0;
        const double accel_scale = accel_range / 32768.0 * kG;
        out.gyro.reserve(n);
        out.accel.reserve(n);
        for (size_t i : order) {
            const uint8_t* p = imu->data + i * item;
            const double t = (double)((int64_t)le64(p) - (int64_t)first_frame) * tick;
            double v[6];
            for (int k = 0; k < 6; k++) v[k] = (double)(int16_t)le16(p + 8 + 2 * k);
            out.gyro.push_back({t, v[0] * gyro_scale, v[1] * gyro_scale, v[2] * gyro_scale});
            out.accel.push_back({t, v[3] * accel_scale, v[4] * accel_scale, v[5] * accel_scale});
        }
    }

    // ExifTool's three layouts (Kandao.pm): GPSX, 36 bytes with a UTC time in
    // ms; GPS after a 0xffffffff mark, 28 with an altitude; GPS without, 20.
    // Each opens with a u32 time in ms and repeats the last fix until the next.
    const kandao::Field* gpsx = kandao::find(var, "GPSX");
    const kandao::Field* glog = gpsx && gpsx->size >= 36 ? gpsx : kandao::find(var, "GPS");
    size_t head = 0, rec = glog == gpsx ? 36 : 20;
    if (glog && glog != gpsx && glog->size >= 4 && le32(glog->data) == 0xffffffffu) { head = 4; rec = 28; }
    const size_t records = glog && glog->size > head ? (glog->size - head) / rec : 0;
    const size_t at = rec == 36 ? 12 : 4;
    // Firmware 1.0.0.x stamps another clock and writes a record per frame, so
    // there the records are spread over the frames in order.
    bool on_clock = true;
    for (size_t i = 0; i < records; i++) {
        const uint8_t* p = glog->data + head + i * rec;
        const double t = le32(p) * 1e-3;
        const bool zero = lef64(p + at) == 0 && lef64(p + at + 8) == 0;
        if (!zero && (t < first_s - 10 || t > last_s + 10)) on_clock = false;
    }
    const uint8_t* prev = nullptr;
    for (size_t i = 0; i < records; i++) {
        const uint8_t* p = glog->data + head + i * rec;
        const bool zero = lef64(p + at) == 0 && lef64(p + at + 8) == 0;
        // 0, 0 repeats stay, for read_any to count as no fix.
        if (prev && !zero && std::memcmp(p, prev, rec) == 0) continue;
        prev = p;
        TelemetryGps g;
        g.t = on_clock ? le32(p) * 1e-3 - first_s
                       : (last_s - first_s) * (double)i / (double)std::max<size_t>(records - 1, 1);
        if (rec == 36) g.unix_time = (double)le64(p + 4) * 1e-3;
        g.lat = lef64(p + at);
        g.lon = lef64(p + at + 8);
        g.has_alt = rec != 20;
        if (g.has_alt) g.alt = lef64(p + at + 16);
        // No fix flag: a receiver without one writes 0, 0, which read_any drops.
        g.fix = true;
        out.gps.push_back(g);
    }

    // Per frame, a u32 time in ms and the shutter in microseconds.
    if (const kandao::Field* e = kandao::find(var, "EXP"))
        for (size_t o = 0; o + 8 <= e->size; o += 8) {
            TelemetryExposure x;
            x.t = le32(e->data + o) * 1e-3 - first_s;
            x.shutter = le32(e->data + o + 4) * 1e-6;
            out.exposure.push_back(x);
        }

    if (out.gyro.empty() && out.gps.empty() && out.exposure.empty()) return true;
    out.carrier = TelemetryCarrier::Kandao;
    if (const kandao::Field* f = kandao::find(fix, "PRODUCT")) out.camera = f->str();
    if (const kandao::Field* f = kandao::find(fix, "SN")) out.serial = f->str();
    if (const kandao::Field* f = kandao::find(fix, "SW_VER")) out.firmware = f->str();
    if (imu_ok) {
        char scale[64];
        std::snprintf(scale, sizeof scale, "%.0f deg/s and %.0f g", gyro_range, accel_range);
        out.notes.push_back(std::string("gyro and accel raw int16 at ") + scale +
                            " full scale; axes are the IMU's own, not the lens frame");
        if (reordered) out.notes.push_back("IMU records out of time order " + std::to_string(reordered) + " times: sorted");
    } else if (imu) {
        out.notes.push_back("IMU log not read: INFO names no range or a record other than six axes");
    }
    if (!have_pts) out.notes.push_back("no PTS table: times counted from the IMU's first sample");
    if (records > 0)
        out.notes.push_back(std::string(glog->name) + " log: " + std::to_string(records) + " records of " +
                            std::to_string(rec) + " bytes, " + std::to_string(out.gps.size()) +
                            " once repeats are dropped");
    if (records > 0 && !on_clock)
        out.notes.push_back("GPS record times are not on the frames' clock: spread over the frames in order");
    return true;
}

// ================
// Driver
// ================

bool read_carrier(const Source& src, Telemetry& out, std::string& error,
                  const Source* original, const std::string& original_name) {
    out = Telemetry();
    uint8_t head[512];
    const size_t head_n = (size_t)std::min<uint64_t>(sizeof head, src.size());
    if (head_n && src.read(0, head, head_n) && srt_detect(head, head_n)) {
        const TelemetryRead read = [&](uint64_t off, void* dst, size_t n) { return src.read(off, dst, n); };
        return srt_read(src.size(), read, out, error);
    }
    if (head_n && sensor_log_detect(head, head_n)) {
        std::vector<uint8_t> text;
        if (!src.readVec(0, (size_t)src.size(), text)) {
            error = "cannot read the sensor log";
            return false;
        }
        return sensor_log_read((const char*)text.data(), text.size(), out, nullptr, error);
    }
    Movie mv;
    bool is_mp4 = false;
    const bool have_movie = read_movie(src, mv, is_mp4, error);
    if (!error.empty()) return false;
    const bool insta = insta_detect(src);
    if (!have_movie && !insta) {
        error = is_mp4 ? "no moov box" : "not an ISO-BMFF file and no Insta360 trailer";
        return false;
    }
    if (have_movie) {
        out.video_duration = mv.durationSec();
        out.video_unix_start = mv.unixStart();
        out.projection = mv.projection;
        for (const Track& tk : mv.tracks)
            if (tk.handler == fourcc("vide") && tk.fps() > 0) { out.video_fps = tk.fps(); break; }
    }
    if (insta) return read_insta360(src, have_movie ? &mv : nullptr, out, error, original, original_name);
    for (const Track& tk : mv.tracks) {
        if (tk.sample_type == fourcc("gpmd")) { if (!read_gpmf(src, tk, out, error)) return false; }
        else if (tk.sample_type == fourcc("camm")) { if (!read_camm(src, tk, out, error)) return false; }
        else if (tk.dvtm()) { if (!read_dji(src, tk, out, error)) return false; }
        if (out.carrier != TelemetryCarrier::None) break;
    }
    if (out.carrier == TelemetryCarrier::None && mv.kvar_size > 0) return read_kandao(src, mv, out, error);
    return true;
}

// A receiver without a fix writes 0, 0 on several cameras (a GoPro before
// lock, an Insta360 without its phone), and nothing downstream should read
// that as a position in the Gulf of Guinea.
bool read_any(const Source& src, Telemetry& out, std::string& error,
              const Source* original = nullptr, const std::string& original_name = {}) {
    if (!read_carrier(src, out, error, original, original_name)) return false;
    const size_t before = out.gps.size();
    out.gps.erase(std::remove_if(out.gps.begin(), out.gps.end(),
                                 [](const TelemetryGps& g) { return g.lat == 0 && g.lon == 0; }),
                  out.gps.end());
    out.gps_zero = before - out.gps.size();
    if (out.gps_zero)
        out.notes.push_back(std::to_string(out.gps_zero) + " GPS samples at 0, 0 (no fix) ignored");
    return true;
}

// ================
// Checks
// ================

template <class T>
TelemetryStreamCheck stream_check(const std::vector<T>& v, const std::function<bool(const T&)>& finite) {
    TelemetryStreamCheck c;
    c.count = v.size();
    if (v.empty()) return c;
    c.t_first = v.front().t;
    c.t_last = v.back().t;
    std::vector<double> dts;
    dts.reserve(v.size());
    for (size_t i = 0; i < v.size(); i++) {
        if (!finite(v[i]) || !std::isfinite(v[i].t)) c.non_finite++;
        if (i == 0) continue;
        const double dt = v[i].t - v[i - 1].t;
        if (dt < 0) c.non_monotonic++;
        else dts.push_back(dt);
        c.max_gap = std::max(c.max_gap, dt);
    }
    if (!dts.empty()) {
        std::nth_element(dts.begin(), dts.begin() + dts.size() / 2, dts.end());
        const double med = dts[dts.size() / 2];
        if (med > 0) c.rate_hz = 1.0 / med;
    }
    return c;
}

double median_of(std::vector<double> v) {
    if (v.empty()) return 0;
    std::nth_element(v.begin(), v.begin() + v.size() / 2, v.end());
    return v[v.size() / 2];
}

struct Q { double w, x, y, z; };
Q qconj(const Q& q) { return {q.w, -q.x, -q.y, -q.z}; }
void qrotate(const Q& q, const double v[3], double out[3]) {
    const double w = q.w, x = q.x, y = q.y, z = q.z;
    out[0] = (1 - 2 * (y * y + z * z)) * v[0] + 2 * (x * y - w * z) * v[1] + 2 * (x * z + w * y) * v[2];
    out[1] = 2 * (x * y + w * z) * v[0] + (1 - 2 * (x * x + z * z)) * v[1] + 2 * (y * z - w * x) * v[2];
    out[2] = 2 * (x * z - w * y) * v[0] + 2 * (y * z + w * x) * v[1] + (1 - 2 * (x * x + y * y)) * v[2];
}

double angle_deg(const double a[3], const double b[3]) {
    const double na = std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
    const double nb = std::sqrt(b[0] * b[0] + b[1] * b[1] + b[2] * b[2]);
    if (!(na > 0) || !(nb > 0)) return 180.0;
    const double c = std::max(-1.0, std::min(1.0, (a[0] * b[0] + a[1] * b[1] + a[2] * b[2]) / (na * nb)));
    return std::acos(c) * 180.0 / kPi;
}

// Box average over +-half_window seconds: the accelerometer's low-frequency
// content is gravity, the rest is motion and vibration.
std::vector<TelemetryVec> smooth_accel(const std::vector<TelemetryVec>& a, double half_window) {
    std::vector<TelemetryVec> out(a.size());
    size_t lo = 0, hi = 0;
    double sx = 0, sy = 0, sz = 0;
    for (size_t i = 0; i < a.size(); i++) {
        while (hi < a.size() && a[hi].t <= a[i].t + half_window) { sx += a[hi].x; sy += a[hi].y; sz += a[hi].z; hi++; }
        while (lo < hi && a[lo].t < a[i].t - half_window) { sx -= a[lo].x; sy -= a[lo].y; sz -= a[lo].z; lo++; }
        const double n = (double)(hi - lo);
        out[i] = {a[i].t, sx / n, sy / n, sz / n};
    }
    return out;
}

// Median angle between the accelerometer rotated into the world by the
// attitude and the mean of those vectors: near zero when the quaternion sense
// is right and the camera moved gently.
double world_gravity_spread(const std::vector<TelemetryVec>& accel,
                            const std::vector<TelemetryQuat>& att, bool conj) {
    std::vector<std::array<double, 3>> w;
    size_t j = 0;
    const size_t step = std::max<size_t>(1, accel.size() / 2000);
    for (size_t i = 0; i < accel.size(); i += step) {
        while (j + 1 < att.size() && att[j + 1].t <= accel[i].t) j++;
        if (std::fabs(att[j].t - accel[i].t) > 0.05) continue;
        Q q{att[j].w, att[j].x, att[j].y, att[j].z};
        if (conj) q = qconj(q);
        const double v[3] = {accel[i].x, accel[i].y, accel[i].z};
        std::array<double, 3> r;
        qrotate(q, v, r.data());
        w.push_back(r);
    }
    if (w.size() < 10) return -1;
    double m[3] = {0, 0, 0};
    for (auto& r : w) for (int k = 0; k < 3; k++) m[k] += r[k];
    std::vector<double> ang;
    for (auto& r : w) ang.push_back(angle_deg(r.data(), m));
    return median_of(ang);
}

double haversine_m(double lat1, double lon1, double lat2, double lon2) {
    const double r = 6371000.0, d = kPi / 180.0;
    const double dlat = (lat2 - lat1) * d, dlon = (lon2 - lon1) * d;
    const double a = std::sin(dlat / 2) * std::sin(dlat / 2) +
                     std::cos(lat1 * d) * std::cos(lat2 * d) * std::sin(dlon / 2) * std::sin(dlon / 2);
    return 2 * r * std::asin(std::min(1.0, std::sqrt(a)));
}

std::string fmt(const char* f, double a, double b = 0, double c = 0) {
    char s[256];
    std::snprintf(s, sizeof s, f, a, b, c);
    return s;
}

}  // namespace

// ================
// Public entry points
// ================

// An Antigravity A1 writes PRX_<stamp>.prx, a proxy, beside VID_<stamp>.insv.
static std::string insta_original_of(const std::string& path) {
    namespace fs = std::filesystem;
    const fs::path p(path);
    const std::string stem = p.stem().string();
    std::string ext = p.extension().string();
    for (char& c : ext) c = (char)std::tolower((unsigned char)c);
    if (ext != ".prx" || stem.rfind("PRX_", 0) != 0) return {};
    for (const char* e : {".insv", ".INSV"}) {
        const fs::path v = p.parent_path() / ("VID_" + stem.substr(4) + e);
        std::error_code ec;
        if (fs::is_regular_file(v, ec)) return v.string();
    }
    return {};
}

// A DJI drone logs its position in DJI_<stamp>_D.SRT beside the video, not in
// a djmd layout this reads; it is taken only where the video has no GPS.
static void read_srt_sidecar(const std::string& video, Telemetry& out) {
    namespace fs = std::filesystem;
    if (out.carrier == TelemetryCarrier::DjiSrt || !out.gps.empty()) return;
    for (const char* ext : {".SRT", ".srt"}) {
        const fs::path p = fs::path(video).replace_extension(ext);
        std::error_code ec;
        FileSource src;
        if (!fs::is_regular_file(p, ec) || !src.open(p.string())) continue;
        Telemetry t;
        std::string err;
        if (!read_any(src, t, err) || t.carrier != TelemetryCarrier::DjiSrt) return;
        out.gps = std::move(t.gps);
        out.gps_zero += t.gps_zero;
        if (out.exposure.empty()) out.exposure = std::move(t.exposure);
        if (out.carrier == TelemetryCarrier::None) out.carrier = TelemetryCarrier::DjiSrt;
        if (!(out.video_fps > 0)) out.video_fps = t.video_fps;
        if (!(out.video_duration > 0)) out.video_duration = t.video_duration;
        if (out.camera.empty()) {
            const VideoCamera c = video_camera(video);
            out.camera = c.camera;
            out.serial = c.serial;
        }
        out.notes.push_back("flight log read from " + p.filename().string());
        out.notes.insert(out.notes.end(), t.notes.begin(), t.notes.end());
        return;
    }
}

// The first video track's frames, for logs an app wrote beside the file.
static VideoFrames video_frames_of(const Source& src) {
    VideoFrames out;
    Movie mv;
    bool is_mp4 = false;
    std::string error;
    if (!read_movie(src, mv, is_mp4, error)) return out;
    for (const Track& tk : mv.tracks) {
        if (tk.handler != fourcc("vide") || tk.samples.empty()) continue;
        for (const Sample& s : tk.samples) out.pts.push_back(s.t + s.cto);
        std::sort(out.pts.begin(), out.pts.end());
        const double first = out.pts.front();
        for (double& t : out.pts) t -= first;
        out.width = tk.width;
        out.height = tk.height;
        break;
    }
    return out;
}

bool telemetry_read(const std::string& path, Telemetry& out, std::string& error) {
    FileSource src;
    if (!src.open(path)) { error = "cannot open '" + path + "'"; return false; }
    FileSource original;
    const std::string original_path = insta_original_of(path);
    const bool ok = !original_path.empty() && original.open(original_path)
                        ? read_any(src, out, error, &original, std::filesystem::path(original_path).filename().string())
                        : read_any(src, out, error);
    if (ok && out.empty()) android_capture_read(path, [&] { return video_frames_of(src); }, out);
    if (ok) read_srt_sidecar(path, out);
    return ok;
}

VideoProjection video_projection(const std::string& path) {
    FileSource src;
    if (!src.open(path)) return VideoProjection();
    Movie mv;
    bool is_mp4 = false;
    std::string error;
    if (!read_movie(src, mv, is_mp4, error)) return VideoProjection();
    return mv.projection;
}

namespace {

// DVID 1 is the "Global Settings" device; its PTCL is the colour profile.
// FLAT is a log curve too, but not GP-Log's, so it is not one of these.
std::string gpmf_protune_color(const uint8_t* p, size_t n) {
    for (size_t off = 0; off + 8 <= n;) {
        Klv k;
        if (!klv_read(p + off, n - off, k)) break;
        if (k.type == 0 && k.key == fourcc("DEVC")) {
            bool global = false;
            std::string ptcl;
            for (size_t o = 0; o + 8 <= k.len();) {
                Klv c;
                if (!klv_read(k.data + o, k.len() - o, c)) break;
                if (c.key == fourcc("DVID") && c.type == 'L' && c.len() >= 4)
                    global = be32(c.data) == 1;
                else if (c.key == fourcc("PTCL") && c.type == 'c')
                    ptcl.assign((const char*)c.data, strnlen((const char*)c.data, c.len()));
                o += 8 + c.padded();
            }
            if (global && !ptcl.empty()) return ptcl;
        }
        off += 8 + k.padded();
    }
    return {};
}

// `<Item name="NAME" value="VALUE"/>` in Sony's NonRealTimeMeta XML.
std::string xml_item(const std::string& xml, const char* name) {
    const std::string key = std::string("name=\"") + name + "\" value=\"";
    const size_t a = xml.find(key);
    if (a == std::string::npos) return {};
    const size_t b = xml.find('"', a + key.size());
    return b == std::string::npos ? std::string() : xml.substr(a + key.size(), b - a - key.size());
}

// ColorMode.color_mode, where each dvtm proto keeps it; 0 is Default and is
// omitted, as proto3 does. -1 for a proto whose path was not read off a clip.
int dji_color_mode(const uint8_t* sample, size_t n, std::string& proto) {
    const auto top = pb_fields(sample, n);
    proto = pb_string(pb_find(pb_sub(pb_find(pb_sub(pb_find(top, 1)), 1)), 1));
    const auto stream = pb_sub(pb_find(top, 2));
    std::vector<PbField> color;
    if (proto == "dvtm_ac204.proto" || proto == "dvtm_oq101.proto" || proto == "dvtm_dh2501.proto")
        color = pb_sub(pb_find(stream, 4));
    else if (proto == "dvtm_AVATA360.proto" || proto == "dvtm_eagle4_wa530.proto")
        color = pb_sub(pb_find(pb_sub(pb_find(stream, 2)), 4));
    else
        return -1;
    const PbField* f = pb_find(color, 1);
    return f && f->wire == 0 ? (int)f->varint : 0;
}

}  // namespace

VideoLogProfile video_log_profile(const std::string& path) {
    VideoLogProfile out;
    FileSource src;
    Movie mv;
    bool is_mp4 = false;
    std::string error;
    if (!src.open(path) || !read_movie(src, mv, is_mp4, error)) return out;

    const std::string xml(mv.file_meta.begin(), mv.file_meta.end());
    const std::string gamma = xml_item(xml, "CaptureGammaEquation");
    if (gamma == "s-log3-cine" ||
        (gamma == "s-log3" && xml_item(xml, "CaptureColorPrimaries") == "S-Gamut3-Cine")) {
        out.log = "s-log3-cine";
        return out;
    }

    std::vector<uint8_t> buf;
    for (const Track& tk : mv.tracks) {
        if (!tk.dvtm() || tk.samples.empty()) continue;
        const Sample& sm = tk.samples[0];
        if (sm.size < 2 || sm.size > (16u << 20) || !src.readVec(sm.offset, sm.size, buf)) continue;
        // dvtm_library.proto's ColorMode: 2 D-Log, 19 D-Log M (22 D-Log2, 9 HLG).
        const int mode = dji_color_mode(buf.data(), buf.size(), out.camera);
        out.log = mode == 2 ? "dji-d-log" : mode == 19 ? "dji-d-log-m" : "";
        return out;
    }

    Box gpmf;
    if (find_box(mv.udta.data(), mv.udta.size(), fourcc("GPMF"), gpmf)) {
        // The one GP-Log LUT GoPro publishes as a technical transform is the
        // MAX 2's, so only a 360 capture is matched to it.
        if (gpmf_protune_color(gpmf.payload, gpmf.payload_size) == "LOG" &&
            !mv.projection.name.empty()) {
            out.log = "gp-log";
            out.camera = mv.projection.name;
        }
        return out;
    }

    // Panasonic's Semi-Pro XML, the value of a QuickTime key of that name.
    const std::string keys(mv.moov_meta.begin(), mv.moov_meta.end());
    if (keys.find("com.panasonic.Semi-Pro.metadata.xml") != std::string::npos &&
        keys.find("<CaptureGamma>V-Log</CaptureGamma>") != std::string::npos)
        out.log = "v-log";
    return out;
}

// Layout after telemetry-parser's insta360/rig.rs: `n` lenses, a packed tail
// (version << 16 | X << 8), and per lens xi, fx fy, cx cy, yaw pitch roll
// (degrees), a translation (metres), the distortion block, the frame, a type.
std::vector<LensCalibration> insta360_lenses(const std::string& offset) {
    std::vector<double> v;
    for (size_t i = 0; i <= offset.size();) {
        size_t e = offset.find('_', i);
        if (e == std::string::npos) e = offset.size();
        char* end = nullptr;
        const std::string tok = offset.substr(i, e - i);
        const double x = std::strtod(tok.c_str(), &end);
        if (tok.empty() || end != tok.c_str() + tok.size() || !std::isfinite(x)) return {};
        v.push_back(x);
        i = e + 1;
    }
    if (v.size() < 3 || v[0] < 1 || v[0] > 8 || v.back() < 0) return {};
    const size_t n = (size_t)v[0];
    const long tail = (long)v.back();
    const int version = (int)(tail >> 16), coeffs = version == 3 ? 5 : 13;
    if (version != 3 && version != 6) return {};
    const size_t per = 14 + (size_t)coeffs;
    if (v.size() != n * per + 2) return {};

    // World to camera: Ry(pitch + 90) Rz(yaw) Rx(roll), and the half turn about
    // Z between two back-to-back lenses, which the string leaves out of lens 0.
    auto rot = [](int axis, double a) {
        const double c = std::cos(a), s = std::sin(a);
        if (axis == 0) return Mat3{1, 0, 0, 0, c, -s, 0, s, c};
        if (axis == 1) return Mat3{c, 0, s, 0, 1, 0, -s, 0, c};
        return Mat3{c, -s, 0, s, c, 0, 0, 0, 1};
    };
    std::vector<Mat3> world_to_cam(n);
    std::vector<Vec3> centre(n);
    std::vector<LensCalibration> out(n);
    for (size_t i = 0; i < n; i++) {
        const double* b = v.data() + 1 + i * per;
        LensCalibration& l = out[i];
        l.form = LensForm::Mei;
        l.lens = version == 3 ? "offset_v3" : "offset_v6";
        l.xi = b[0];
        l.fx = b[1]; l.fy = b[2]; l.cx = b[3]; l.cy = b[4];
        const double rad = M_PI / 180.0;
        world_to_cam[i] = mul(rot(1, b[6] * rad + M_PI / 2), mul(rot(2, b[5] * rad), rot(0, b[7] * rad)));
        if (i == 0 && n == 2) world_to_cam[i] = mul(world_to_cam[i], rot(2, M_PI));
        centre[i] = {b[8], b[9], b[10]};
        if (version == 3) {
            // Brown k1 k2 k3 p1 p2, as the 13-term block states the same thing.
            l.mei[0] = b[11]; l.mei[1] = b[12]; l.mei[2] = b[13];
            l.mei[6] = b[14]; l.mei[5] = b[15];
        } else {
            for (int k = 0; k < 13; k++) l.mei[k] = b[11 + k];
        }
        l.width = (int)std::lround(b[11 + coeffs]);
        l.height = (int)std::lround(b[12 + coeffs]);
        // The vendor's lens-type table: a 200, 195 or (the default) 190 degree
        // lens, read to two degrees inside its half field.
        const int type = (int)b[13 + coeffs];
        double full = 190;
        for (int t : {19, 33, 38, 40, 41, 44, 70, 71, 85, 113, 131, 142, 149, 150, 193})
            if (type == t) full = 200;
        for (int t : {140, 141, 156})
            if (type == t) full = 195;
        l.fov_limit = (full / 2 - 2) * rad;
        l.mirror = i == 0 && n == 2 && ((tail >> 8) & 0xff) == 5;
        l.track = (int)i;
        if (!(l.fx > 0 && l.fy > 0 && l.width > 0 && l.height > 0)) return {};
    }
    // The centres are stated in the frame a lens at 0, 0, 90 would look along.
    const Mat3 nominal = mul(mul(rot(1, M_PI / 2), rot(0, M_PI / 2)), n == 2 ? rot(2, M_PI) : mat3Identity());
    const Mat3 lens0_from_body = mul(world_to_cam[0], transpose(nominal));
    for (size_t i = 0; i < n; i++) {
        const Mat3 R = mul(world_to_cam[0], transpose(world_to_cam[i]));
        const Vec3 t = mul(lens0_from_body, centre[i] - centre[0]);
        for (int k = 0; k < 9; k++) out[i].rig_from_cam[k] = R[(size_t)k];
        out[i].rig_from_cam_t[0] = t.x;
        out[i].rig_from_cam_t[1] = t.y;
        out[i].rig_from_cam_t[2] = t.z;
        out[i].has_pose = true;
    }
    return out;
}

// Per lens a digit, then 133 bytes in hex: "KaNDaOC@mERa" ff "13", its index,
// the lenses' side-by-side frame, f cx cy, theta k1..k4, 16 zero bytes, R, t.
// Read off QooCam 3 Ultra firmware 1.0.0 and 1.0.1; docs/datasets.md.
std::vector<LensCalibration> kandao_lenses(const std::string& hex) {
    constexpr size_t kRec = 133;
    std::vector<LensCalibration> out;
    std::vector<Mat3> cam_from_world;
    auto nibble = [](char c) {
        return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10
                                            : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
    };
    for (size_t at = 1; at + 2 * kRec <= hex.size(); at += 2 * kRec + 1) {
        uint8_t b[kRec];
        for (size_t i = 0; i < kRec; i++) {
            const int hi = nibble(hex[at + 2 * i]), lo = nibble(hex[at + 2 * i + 1]);
            if (hi < 0 || lo < 0) return {};
            b[i] = (uint8_t)(hi << 4 | lo);
        }
        if (std::memcmp(b, "KaNDaOC@mERa", 12) != 0 || b[15] != out.size()) return {};
        const int side = (int)le32(b + 20);
        LensCalibration l;
        l.lens = "kandao";
        l.form = LensForm::ThetaPoly;
        l.fx = l.fy = lef32(b + 24);
        l.cx = lef32(b + 28) - (double)side * (double)out.size();
        l.cy = lef32(b + 32);
        for (int k = 0; k < 4; k++) l.k[k] = lef32(b + 36 + 4 * k);
        l.width = l.height = side;
        l.track = (int)out.size();
        Mat3 R;
        for (int k = 0; k < 9; k++) R[(size_t)k] = lef32(b + 68 + 4 * k);
        const double v[] = {l.fx, l.cx, l.cy, l.k[0], l.k[1], l.k[2], l.k[3], R[0], R[4], R[8]};
        for (double x : v)
            if (!std::isfinite(x)) return {};
        if (!(l.fx > 0) || side <= 0 || (int)le32(b + 16) < side * (int)(out.size() + 1)) return {};
        cam_from_world.push_back(R);
        out.push_back(l);
    }
    if (out.size() < 2) return {};
    // R is camera from world: so read, distant edges meet across the seam to a
    // pixel; transposed, 1.3 degrees off. t's unit is unstated: left out, as DJI's.
    for (size_t i = 0; i < out.size(); i++) {
        const Mat3 R = mul(cam_from_world[0], transpose(cam_from_world[i]));
        for (int k = 0; k < 9; k++) out[i].rig_from_cam[k] = R[(size_t)k];
        out[i].has_pose = true;
    }
    return out;
}

// The body's silhouette (DewarpParams 22, 23): an open contour across the
// bottom of the frame, prefixed with a repeat of one of its points. Closed on
// the far side from the axis, as telemetry-parser's occlusion_mask does.
static std::vector<double> dji_body_outline(const std::vector<PbField>& d, const LensCalibration& l) {
    auto floats = [&](uint32_t num) {
        std::vector<double> v;
        const PbField* f = pb_find(d, num);
        if (f && f->wire == 2)
            for (size_t i = 0; i + 4 <= f->len; i += 4) v.push_back((double)lef32(f->data + i));
        return v;
    };
    const std::vector<double> xs = floats(22), ys = floats(23);
    std::vector<std::pair<double, double>> pts;
    for (size_t i = 0; i < std::min(xs.size(), ys.size()); i++) {
        if (!std::isfinite(xs[i]) || !std::isfinite(ys[i])) return {};
        pts.push_back({xs[i], ys[i]});
    }
    bool zero = true;
    for (const auto& p : pts) zero = zero && p.first == 0 && p.second == 0;
    if (pts.size() < 3 || zero) return {};
    bool ring = false;
    for (size_t j = 1; j < pts.size(); j++) {
        if (pts[j] != pts[0]) continue;
        if (j + 1 == pts.size()) {
            pts.pop_back();
            ring = true;
        } else {
            pts.erase(pts.begin());
        }
        break;
    }
    if (!ring) {
        auto angle = [&](const std::pair<double, double>& p) { return std::atan2(p.second - l.cy, p.first - l.cx); };
        auto wrap = [](double a) { return a - 2 * M_PI * std::round(a / (2 * M_PI)); };
        double sweep_sum = 0;
        for (size_t i = 1; i < pts.size(); i++) sweep_sum += wrap(angle(pts[i]) - angle(pts[i - 1]));
        if (!(std::fabs(sweep_sum) <= 170 * M_PI / 180)) return {};
        double sweep = std::fabs(angle(pts.front()) - angle(pts.back()));
        if (sweep > M_PI) sweep = 2 * M_PI - sweep;
        const double far_x = std::max(std::fabs(l.cx), std::fabs(l.width - l.cx));
        const double far_y = std::max(std::fabs(l.cy), std::fabs(l.height - l.cy));
        const double reach = 2 * std::hypot(far_x, far_y) / std::cos(0.5 * sweep);
        for (const auto& p : {pts.back(), pts.front()}) {
            const double dx = p.first - l.cx, dy = p.second - l.cy, r = std::hypot(dx, dy);
            if (!(r > 0)) return {};
            pts.push_back({l.cx + dx / r * reach, l.cy + dy / r * reach});
        }
    }
    std::vector<double> out;
    for (const auto& p : pts) {
        out.push_back(p.first);
        out.push_back(p.second);
    }
    return out;
}

// PanoDewarpParams as telemetry-parser's dji/rig.rs reads it: where the body's
// schema keeps it, its default slot pair, and which video track the master lens
// went to. Checked against lens-to-lens matches: docs/notes/imu-gps-for-sfm.md §2.3.
std::vector<LensCalibration> djmd_lenses(const uint8_t* sample, size_t n) {
    std::vector<LensCalibration> out;
    const auto top = pb_fields(sample, n);
    const auto hdr = pb_sub(pb_find(pb_sub(pb_find(top, 1)), 1));
    const std::string proto = pb_string(pb_find(hdr, 1));
    const std::string product = pb_string(pb_find(hdr, 10));
    // The schema goes by product: the Osmo 360 (and Xtra 360) keeps the pairs
    // at 6, the Avata 360's layout (the Osmo 360 II and Air write it too) at 5.
    auto has = [&](const char* s) { return proto.find(s) != std::string::npos; };
    bool oq101 = false;
    if (product == "Osmo 360" || product == "DJI Osmo360" || product == "XTRA 360")
        oq101 = true;
    else if (product == "DJI Avata360" || product == "Osmo 360 II" || product == "Osmo 360 Air")
        oq101 = false;
    else if (has("oq101") || has("OQ101") || has("dh2501"))
        oq101 = true;
    else if (!has("wa530") && !has("WA530") && proto != "dvtm_AVATA360.proto" && proto != "dvtm_OQ102.proto")
        return out;
    const auto stream = pb_sub(pb_find(top, 2));
    const auto pano = pb_sub(pb_find(stream, oq101 ? 6 : 5));
    const PbField* mode_f = pb_find(pb_sub(pb_find(stream, oq101 ? 7 : 6)), 1);
    const int mode = mode_f && mode_f->wire == 0 ? (int)mode_f->varint : 0;
    // The Osmo 360 and Xtra 360 record the master lens (yaw 0) to the second track.
    const bool master_first = !oq101;
    // (slave, master) slots: the stitch ladder's rung 11, refined at infinity,
    // the unlabelled far pair; lens guards or under water first in those modes.
    std::vector<std::pair<uint32_t, uint32_t>> order{{17, 18}, {1, 2}, {3, 4}};
    if (mode == 1) order.insert(order.begin(), {5, 6});
    if (mode == 2) order.insert(order.begin(), {9, 10});
    auto read = [&](uint32_t slot, int track, const char* name, LensCalibration& l) {
        const auto d = pb_sub(pb_find(pano, slot));
        auto f32 = [&](uint32_t num) {
            const PbField* f = pb_find(d, num);
            return f && f->wire == 5 ? f->f32() : 0.0;
        };
        // A unified-sphere lens states its xi; this theta polynomial has none.
        if (f32(9) != 0.0) return false;
        l = LensCalibration();
        l.track = track;
        l.lens = name;
        l.fx = f32(1); l.fy = f32(2); l.cx = f32(3); l.cy = f32(4);
        for (int i = 0; i < 4; i++) l.k[i] = f32(5 + (uint32_t)i);
        l.k[4] = f32(15);
        l.width = (int)f32(10);
        l.height = (int)f32(11);
        const PbField* p = pb_find(d, 20);
        if (p && p->wire == 2 && p->len == 8) {
            l.p1 = (double)lef32(p->data);
            l.p2 = (double)lef32(p->data + 4);
        }
        // No tangential pair: the table is OpenCV's k1 k2 p1 p2 k3 order.
        if (l.p1 == 0 && l.p2 == 0) {
            l.p1 = l.k[2]; l.p2 = l.k[3];
            l.k[2] = l.k[3] = 0;
        }
        // Camera from body is Ry(yaw) Rz(roll) Rx(pitch - 90), OpenCV axes.
        const double rad = M_PI / 180.0;
        auto rot = [](int axis, double a) {
            const double c = std::cos(a), s = std::sin(a);
            if (axis == 0) return Mat3{1, 0, 0, 0, c, -s, 0, s, c};
            if (axis == 1) return Mat3{c, 0, s, 0, 1, 0, -s, 0, c};
            return Mat3{c, -s, 0, s, c, 0, 0, 0, 1};
        };
        const Mat3 body_from_cam = transpose(mul(rot(1, f32(12) * rad),
                                                 mul(rot(2, f32(14) * rad), rot(0, (f32(13) - 90) * rad))));
        for (int k = 0; k < 9; k++) l.rig_from_cam[k] = body_from_cam[(size_t)k];
        l.occlusion = dji_body_outline(d, l);
        const double v[] = {l.fx, l.fy, l.cx, l.cy, l.k[0], l.k[1], l.k[2], l.k[3], l.k[4], l.p1, l.p2};
        for (double x : v)
            if (!std::isfinite(x)) return false;
        return l.fx > 0 && l.fy > 0 && l.width > 0 && l.height > 0;
    };
    for (const auto& [slave_slot, master_slot] : order) {
        LensCalibration master, slave;
        if (!read(master_slot, master_first ? 0 : 1, "master", master) ||
            !read(slave_slot, master_first ? 1 : 0, "slave", slave))
            continue;
        out = master_first ? std::vector<LensCalibration>{master, slave}
                           : std::vector<LensCalibration>{slave, master};
        // The rig frame is the first track's lens; DJI states no baseline.
        Mat3 R0;
        for (int k = 0; k < 9; k++) R0[(size_t)k] = out[0].rig_from_cam[k];
        for (LensCalibration& l : out) {
            Mat3 R;
            for (int k = 0; k < 9; k++) R[(size_t)k] = l.rig_from_cam[k];
            R = mul(transpose(R0), R);
            for (int k = 0; k < 9; k++) l.rig_from_cam[k] = R[(size_t)k];
            l.has_pose = true;
        }
        // An Avata 360 flies with the master lens to the sky (docs/datasets.md).
        if (product == "DJI Avata360" || proto == "dvtm_AVATA360.proto") {
            const LensCalibration& m = master_first ? out[0] : out[1];
            for (LensCalibration& l : out)
                for (int k = 0; k < 3; k++) l.rig_up[k] = m.rig_from_cam[3 * k + 2];
        }
        return out;
    }
    return {};
}

namespace {

// Lens `i` of `n` into a `lens_w` x `lens_h` picture: the centred crop window of
// its share of the string's frame, scaled (an X5 keeps 5312 of 5376, 1.2 % of
// focal), with the X4's 8000 x 6000 frame's own vertical margin taken off.
void insta_fit_lens(LensCalibration& l, size_t i, size_t n, double lens_w, int lens_h,
                    const InstaMeta& meta) {
    const double frame_w = (double)l.width / (double)n;
    const bool cropped = meta.crop_src_w == frame_w && meta.crop_dst_w > 0 &&
                         meta.crop_dst_w <= frame_w;
    const double window = cropped ? meta.crop_dst_w : frame_w;
    const double s = lens_w / window, margin = 0.5 * (frame_w - window),
                 margin_y = 0.5 * ((double)l.height - window);
    l.cx = (l.cx - frame_w * (double)i - margin) * s;
    l.cy = (l.cy - margin_y) * s;
    l.fx *= s;
    l.fy *= s;
    l.width = (int)std::lround(lens_w);
    l.height = lens_h;
}

// In track order, the rig frame made the first lens's, as a cam0-first rig expects.
void insta_rig_from_first(std::vector<LensCalibration>& lenses) {
    std::sort(lenses.begin(), lenses.end(),
              [](const LensCalibration& a, const LensCalibration& b) { return a.track < b.track; });
    Mat3 R0;
    for (int k = 0; k < 9; k++) R0[(size_t)k] = lenses[0].rig_from_cam[k];
    const Vec3 t0{lenses[0].rig_from_cam_t[0], lenses[0].rig_from_cam_t[1], lenses[0].rig_from_cam_t[2]};
    for (LensCalibration& l : lenses) {
        Mat3 R;
        for (int k = 0; k < 9; k++) R[(size_t)k] = l.rig_from_cam[k];
        R = mul(transpose(R0), R);
        const Vec3 t = mul(transpose(R0),
                           Vec3{l.rig_from_cam_t[0], l.rig_from_cam_t[1], l.rig_from_cam_t[2]} - t0);
        for (int k = 0; k < 9; k++) l.rig_from_cam[k] = R[(size_t)k];
        l.rig_from_cam_t[0] = t.x;
        l.rig_from_cam_t[1] = t.y;
        l.rig_from_cam_t[2] = t.z;
    }
}

// One track per lens, in lens order or (stream type 4, an X5) reversed.
std::vector<LensCalibration> insta_track_lenses(const Source& src, const Movie& mv) {
    uint64_t extra = 0;
    if (!insta_detect(src) || !insta_extra_size(src, extra)) return {};
    const InstaMeta meta = insta_read_meta(src, insta_records(src, extra));
    std::vector<LensCalibration> lenses = insta360_lenses(insta_best_offset(meta));
    std::vector<const Track*> video;
    for (const Track& tk : mv.tracks)
        if (tk.handler == fourcc("vide") && tk.width > 0 && tk.height > 0) video.push_back(&tk);
    const size_t n = lenses.size();
    // A proxy (.lrv, .prx) holds the lenses side by side in its one track, as
    // the calibration's own frame does: lens i is slot i, and cam<i> its folder.
    const bool packed = n >= 2 && video.size() == 1 &&
                        (double)video[0]->width == (double)n * (double)video[0]->height;
    if (n == 0 || (video.size() != n && !packed)) return {};
    for (size_t i = 0; i < n; i++) {
        LensCalibration& l = lenses[i];
        l.track = (int)(!packed && meta.stream_type == 4 ? n - 1 - i : i);
        const Track& tk = *video[packed ? 0 : (size_t)l.track];
        insta_fit_lens(l, i, n, packed ? (double)tk.width / (double)n : (double)tk.width, tk.height, meta);
    }
    insta_rig_from_first(lenses);
    // An Antigravity A1 flies with its second track's lens to the sky.
    if (n == 2 && meta.camera.find("Antigravity A1") != std::string::npos)
        for (LensCalibration& l : lenses)
            for (int k = 0; k < 3; k++) l.rig_up[k] = lenses[1].rig_from_cam[3 * k + 2];
    return lenses;
}

// The width and height a JPEG's frame header states; false for any other file.
bool jpeg_size(const Source& src, int& w, int& h) {
    uint8_t b[9];
    if (!src.read(0, b, 2) || b[0] != 0xFF || b[1] != 0xD8) return false;
    for (uint64_t at = 2; at + 4 <= src.size();) {
        if (!src.read(at, b, 4) || b[0] != 0xFF) return false;
        const uint8_t m = b[1];
        if (m == 0xFF) { at++; continue; }
        const uint64_t len = (uint64_t)b[2] << 8 | b[3];
        // Every SOF but the DHT, JPG and DAC markers that share the range.
        if (m >= 0xC0 && m <= 0xCF && m != 0xC4 && m != 0xC8 && m != 0xCC) {
            if (!src.read(at + 4, b, 5)) return false;
            h = (int)((uint32_t)b[1] << 8 | b[2]);
            w = (int)((uint32_t)b[3] << 8 | b[4]);
            return w > 0 && h > 0;
        }
        if (m == 0xDA || len < 2) return false;
        at += 2 + len;
    }
    return false;
}

// An Insta360 photo (.insp): one JPEG with the lenses side by side, and after
// it the trailer a video carries, calibration included.
std::vector<LensCalibration> insta_photo_lenses(const Source& src) {
    uint64_t extra = 0;
    int w = 0, h = 0;
    if (!insta_detect(src) || !insta_extra_size(src, extra) || !jpeg_size(src, w, h)) return {};
    const InstaMeta meta = insta_read_meta(src, insta_records(src, extra));
    std::vector<LensCalibration> lenses = insta360_lenses(insta_best_offset(meta));
    const size_t n = lenses.size();
    if (n < 2 || (double)w != (double)n * (double)h) return {};
    for (size_t i = 0; i < n; i++) {
        lenses[i].track = (int)i;
        insta_fit_lens(lenses[i], i, n, (double)w / (double)n, h, meta);
    }
    insta_rig_from_first(lenses);
    return lenses;
}

// A DJI proxy (.LRF, .XRF) resizes each track's picture into its one 2:1 track,
// side by side: lens k is slot k, and cam<k> its folder. About pixel centres:
// measured -0.25 px against -0.37 px at 1024, imu-gps-for-sfm.md §2.3.
void dji_fit_proxy(const Movie& mv, std::vector<LensCalibration>& lenses) {
    std::vector<const Track*> video;
    for (const Track& tk : mv.tracks)
        if (tk.handler == fourcc("vide") && tk.width > 0 && tk.height > 0) video.push_back(&tk);
    const size_t n = lenses.size();
    if (n < 2 || video.size() != 1 || (size_t)video[0]->width != n * (size_t)video[0]->height) return;
    const int side = video[0]->height;
    for (LensCalibration& l : lenses) {
        if (l.width <= 0 || l.height <= 0) continue;
        const double sx = (double)side / l.width, sy = (double)side / l.height;
        l.fx *= sx;
        l.fy *= sy;
        l.cx = (l.cx + 0.5) * sx - 0.5;
        l.cy = (l.cy + 0.5) * sy - 0.5;
        for (size_t i = 0; i + 1 < l.occlusion.size(); i += 2) {
            l.occlusion[i] = (l.occlusion[i] + 0.5) * sx - 0.5;
            l.occlusion[i + 1] = (l.occlusion[i + 1] + 0.5) * sy - 0.5;
        }
        l.width = l.height = side;
    }
}

// A QooCam's lenses packed into its one track, stacked or side by side in
// LENS_INDEX order (lens k is slot k, cam<k> its folder), each scaled whole.
std::vector<LensCalibration> kandao_track_lenses(const Source& src, const Movie& mv) {
    if (mv.kvar_size == 0) return {};
    // LENS comes before the logs: the box's head holds it.
    std::vector<uint8_t> head;
    if (!src.readVec(mv.kvar_off, (size_t)std::min<uint64_t>(mv.kvar_size, 1 << 16), head)) return {};
    const kandao::Field* f = nullptr;
    const std::vector<kandao::Field> var = kandao::fields(head.data(), head.size());
    if (!(f = kandao::find(var, "LENS"))) return {};
    std::vector<LensCalibration> lenses = kandao_lenses(f->str());
    const Track* video = nullptr;
    for (const Track& tk : mv.tracks)
        if (tk.handler == fourcc("vide") && tk.width > 0 && tk.height > 0) video = video ? video : &tk;
    const size_t n = lenses.size();
    if (!video || n < 2) return {};
    const bool stacked = video->height > video->width;
    // An export already stitched is 2:1 as well: only the camera's own frames.
    std::vector<uint8_t> fixb;
    if (mv.kfix_size > 0 && mv.kfix_size <= (1u << 20)) src.readVec(mv.kfix_off, (size_t)mv.kfix_size, fixb);
    const std::vector<kandao::Field> fix = kandao::fields(fixb.data(), fixb.size());
    if (kandao::byte_value(fix, "STITCHED") == 1 || kandao::byte_value(fix, "STEREO") == 1 ||
        (!stacked && kandao::byte_value(fix, "STITCHED") != 0))
        return {};
    const int side = stacked ? video->height / (int)n : video->width / (int)n;
    if ((stacked ? video->width : video->height) != side) return {};
    for (LensCalibration& l : lenses) {
        const double s = (double)side / l.width;
        l.fx *= s;
        l.fy *= s;
        l.cx = (l.cx + 0.5) * s - 0.5;
        l.cy = (l.cy + 0.5) * s - 0.5;
        l.width = l.height = side;
    }
    return lenses;
}

std::vector<LensCalibration> lenses_of(const Source& src) {
    uint8_t head[32];
    const size_t head_n = (size_t)std::min<uint64_t>(sizeof head, src.size());
    if (head_n && src.read(0, head, head_n) && sensor_log_detect(head, head_n)) {
        std::vector<uint8_t> text;
        Telemetry t;
        std::vector<LensCalibration> lenses;
        std::string err;
        if (src.readVec(0, (size_t)src.size(), text))
            sensor_log_read((const char*)text.data(), text.size(), t, &lenses, err);
        return lenses;
    }
    Movie mv;
    bool is_mp4 = false;
    std::string error;
    // An .insp reads as a movie with no tracks: the trailer is all it finds.
    if (!read_movie(src, mv, is_mp4, error) || mv.tracks.empty()) return insta_photo_lenses(src);
    if (std::vector<LensCalibration> insta = insta_track_lenses(src, mv); !insta.empty()) return insta;
    std::vector<uint8_t> buf;
    for (const Track& tk : mv.tracks) {
        if (!tk.dvtm()) continue;
        for (size_t i = 0; i < tk.samples.size() && i < 8; i++) {
            const Sample& sm = tk.samples[i];
            if (sm.size < 2 || sm.size > (16u << 20) || !src.readVec(sm.offset, sm.size, buf))
                continue;
            std::vector<LensCalibration> lenses = djmd_lenses(buf.data(), buf.size());
            if (lenses.empty()) continue;
            dji_fit_proxy(mv, lenses);
            return lenses;
        }
    }
    return kandao_track_lenses(src, mv);
}

}  // namespace

std::vector<LensCalibration> video_lenses(const std::string& path) {
    FileSource src;
    if (!src.open(path)) return {};
    return lenses_of(src);
}

std::vector<LensCalibration> video_lenses(const uint8_t* data, size_t size) {
    MemorySource src;
    src.p = data;
    src.n = size;
    return lenses_of(src);
}

VideoCamera video_camera(const std::string& path) {
    VideoCamera out;
    FileSource src;
    if (!src.open(path)) return out;
    uint64_t extra = 0;
    if (insta_detect(src) && insta_extra_size(src, extra)) {
        const InstaMeta m = insta_read_meta(src, insta_records(src, extra));
        out.camera = m.camera;
        out.serial = m.serial;
        return out;
    }
    Movie mv;
    bool is_mp4 = false;
    std::string error;
    if (!read_movie(src, mv, is_mp4, error)) return out;
    std::vector<uint8_t> buf;
    for (const Track& tk : mv.tracks) {
        if (!tk.dvtm()) continue;
        for (size_t i = 0; i < tk.samples.size() && i < 8; i++) {
            const Sample& sm = tk.samples[i];
            if (sm.size < 2 || sm.size > (16u << 20) || !src.readVec(sm.offset, sm.size, buf))
                continue;
            const auto top = pb_fields(buf.data(), buf.size());
            const PbField* c = pb_find(top, 1);
            if (!c) continue;
            DjiClip clip;
            DjiLayout layout;
            dji_clip(pb_sub(c), layout, clip);
            if (clip.proto.empty()) continue;
            out.camera = dji_camera_name(clip);
            out.serial = clip.serial;
            return out;
        }
    }
    if (mv.kfix_size > 0 && mv.kfix_size <= (1u << 20) &&
        src.readVec(mv.kfix_off, (size_t)mv.kfix_size, buf)) {
        const std::vector<kandao::Field> fix = kandao::fields(buf.data(), buf.size());
        if (const kandao::Field* f = kandao::find(fix, "PRODUCT")) out.camera = f->str();
        if (const kandao::Field* f = kandao::find(fix, "SN")) out.serial = f->str();
    }
    return out;
}

bool telemetry_read(const uint8_t* data, size_t size, Telemetry& out, std::string& error) {
    MemorySource src;
    src.p = data;
    src.n = size;
    return read_any(src, out, error);
}

bool telemetry_read(uint64_t size, const TelemetryRead& read, Telemetry& out, std::string& error) {
    CallbackSource src;
    src.fn = &read;
    src.n = size;
    return read_any(src, out, error);
}

bool gps_valid(const TelemetryGps& g) {
    return g.fix && std::fabs(g.lat) <= 90 && std::fabs(g.lon) <= 180 && (g.lat != 0 || g.lon != 0);
}

size_t telemetry_gps_filter(const Telemetry& t, std::vector<TelemetryGps>& kept) {
    // Speed is measured from where a position was FIRST reported, since a
    // 1 Hz receiver logged at 10 Hz repeats each fix nine times.
    kept.clear();
    size_t outliers = 0;
    double seen_t = 0;
    for (const TelemetryGps& g : t.gps) {
        if (!gps_valid(g)) continue;
        if (g.dop > 10) { outliers++; continue; }
        if (kept.empty()) {
            seen_t = g.t;
        } else if (const TelemetryGps& p = kept.back(); g.lat != p.lat || g.lon != p.lon) {
            const double dt = g.t - seen_t;
            const double d = haversine_m(p.lat, p.lon, g.lat, g.lon);
            if (dt > 0 && d / dt > 50.0) { outliers++; continue; }
            seen_t = g.t;
        }
        kept.push_back(g);
    }
    return outliers;
}

double telemetry_haversine_m(double lat1, double lon1, double lat2, double lon2) {
    return haversine_m(lat1, lon1, lat2, lon2);
}

TelemetryCheck telemetry_check(const Telemetry& t) {
    TelemetryCheck c;
    auto vfinite = [](const TelemetryVec& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); };
    auto qfinite = [](const TelemetryQuat& q) { return std::isfinite(q.w) && std::isfinite(q.x) && std::isfinite(q.y) && std::isfinite(q.z); };
    auto gfinite = [](const TelemetryGps& g) { return std::isfinite(g.lat) && std::isfinite(g.lon); };
    c.gyro = stream_check<TelemetryVec>(t.gyro, vfinite);
    c.accel = stream_check<TelemetryVec>(t.accel, vfinite);
    c.gravity = stream_check<TelemetryVec>(t.gravity, vfinite);
    c.orientation = stream_check<TelemetryQuat>(t.orientation, qfinite);
    c.gps = stream_check<TelemetryGps>(t.gps, gfinite);

    const double dur = t.video_duration;
    auto covers = [&](const TelemetryStreamCheck& s, const char* name) {
        if (!s.count) return;
        if (dur > 0 && (s.t_first > 1.0 || s.t_last < dur - 1.0))
            c.warnings.push_back(std::string(name) +
                                 fmt(" covers %.1f..%.1f s of a %.1f s video", s.t_first, s.t_last, dur));
        if (s.non_monotonic) c.warnings.push_back(std::string(name) + ": " + std::to_string(s.non_monotonic) + " timestamps run backwards");
        if (s.non_finite) c.warnings.push_back(std::string(name) + ": " + std::to_string(s.non_finite) + " non-finite readings");
        if (s.rate_hz > 0 && s.max_gap > 5.0 / s.rate_hz && s.max_gap > 0.05)
            c.warnings.push_back(std::string(name) + fmt(": a %.2f s gap at %.0f Hz", s.max_gap, s.rate_hz));
    };
    covers(c.gyro, "gyro");
    covers(c.accel, "accel");
    covers(c.orientation, "orientation");
    covers(c.gravity, "gravity");

    // Half a second of averaging leaves gravity and removes a bike's
    // vibration; on the one MAX ride measured the raw norm median was 12.6.
    const std::vector<TelemetryVec> accel_lp = smooth_accel(t.accel, 0.25);
    if (!t.accel.empty()) {
        std::vector<double> norms, dev;
        norms.reserve(t.accel.size());
        dev.reserve(t.accel.size());
        for (size_t i = 0; i < t.accel.size(); i++) {
            const TelemetryVec& v = accel_lp[i];
            norms.push_back(std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z));
            const double dx = t.accel[i].x - v.x, dy = t.accel[i].y - v.y, dz = t.accel[i].z - v.z;
            dev.push_back(std::sqrt(dx * dx + dy * dy + dz * dz));
        }
        c.accel_norm_median = median_of(norms);
        c.accel_norm_spread = median_of(dev);
        if (std::fabs(c.accel_norm_median - 1.0) < 0.2)
            c.warnings.push_back("accel norm is ~1: readings are in g, not m/s^2");
        else if (std::fabs(c.accel_norm_median - kG) > 0.2 * kG)
            c.warnings.push_back(fmt("accel norm median %.2f m/s^2 is far from gravity", c.accel_norm_median));
    }
    if (!t.gyro.empty()) {
        std::vector<double> norms;
        norms.reserve(t.gyro.size());
        for (const TelemetryVec& v : t.gyro) norms.push_back(std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z));
        c.gyro_norm_median = median_of(norms);
        if (c.gyro_norm_median > 10.0)
            c.warnings.push_back(fmt("gyro norm median %.1f rad/s: a handheld camera does not spin that fast, deg/s?", c.gyro_norm_median));
    }
    if (!t.orientation.empty()) {
        double prev[4] = {0, 0, 0, 0};
        for (size_t i = 0; i < t.orientation.size(); i++) {
            const TelemetryQuat& q = t.orientation[i];
            const double n = std::sqrt(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
            c.orientation_norm_err = std::max(c.orientation_norm_err, std::fabs(n - 1.0));
            if (i > 0 && n > 0) {
                const double dot = std::fabs(prev[0] * q.w + prev[1] * q.x + prev[2] * q.y + prev[3] * q.z) / n;
                const double step = 2 * std::acos(std::min(1.0, dot)) * 180 / kPi;
                c.orientation_max_step_deg = std::max(c.orientation_max_step_deg, step);
            }
            prev[0] = q.w / (n > 0 ? n : 1); prev[1] = q.x / (n > 0 ? n : 1);
            prev[2] = q.y / (n > 0 ? n : 1); prev[3] = q.z / (n > 0 ? n : 1);
        }
        if (c.orientation_norm_err > 0.01) c.warnings.push_back(fmt("orientation quaternions off unit norm by up to %.3f", c.orientation_norm_err));
        if (!t.accel.empty()) {
            std::vector<TelemetryVec> permuted = accel_lp;
            if (t.orientation_axes.size() == 3 && t.orientation_axes != "XYZ") {
                for (size_t i = 0; i < permuted.size(); i++) {
                    const double c[3] = {accel_lp[i].x, accel_lp[i].y, accel_lp[i].z};
                    double o[3] = {0, 0, 0};
                    for (int k = 0; k < 3; k++) {
                        const int axis = std::tolower(t.orientation_axes[k]) - 'x';
                        if (axis >= 0 && axis < 3) o[k] = c[axis];
                    }
                    permuted[i].x = o[0]; permuted[i].y = o[1]; permuted[i].z = o[2];
                }
            }
            const double a = world_gravity_spread(permuted, t.orientation, false);
            const double b = world_gravity_spread(permuted, t.orientation, true);
            if (a >= 0 && b >= 0) {
                c.attitude_is_sensor_to_world = a <= b;
                c.accel_in_world_spread_deg = std::min(a, b);
                if (c.accel_in_world_spread_deg > 10.0)
                    c.warnings.push_back(fmt("accel rotated by the attitude is not a fixed world vector (%.1f deg spread either sense)", c.accel_in_world_spread_deg));
            }
        }
        if (t.attitude_sense != 0) c.attitude_is_sensor_to_world = t.attitude_sense > 0;
    }
    if (!t.gravity.empty() && !t.accel.empty()) {
        std::vector<double> ang;
        size_t j = 0;
        for (const TelemetryVec& g : t.gravity) {
            while (j + 1 < accel_lp.size() && accel_lp[j + 1].t <= g.t) j++;
            if (std::fabs(accel_lp[j].t - g.t) > 0.05) continue;
            const double a[3] = {accel_lp[j].x, accel_lp[j].y, accel_lp[j].z};
            const double b[3] = {g.x, g.y, g.z};
            ang.push_back(angle_deg(a, b));
        }
        if (!ang.empty()) {
            c.grav_vs_accel_deg = median_of(ang);
            if (c.grav_vs_accel_deg > 15.0)
                c.warnings.push_back(fmt("GRAV and the accelerometer disagree by %.0f deg (median): different frames?", c.grav_vs_accel_deg));
        }
    }

    if (!t.gps.empty()) {
        size_t fixes = 0, frozen = 0, run = 0, longest_run = 0;
        double hold_start = t.gps[0].t;
        for (size_t i = 0; i < t.gps.size(); i++) {
            const TelemetryGps& g = t.gps[i];
            if (gps_valid(g)) fixes++;
            const bool same = i > 0 && g.lat == t.gps[i - 1].lat && g.lon == t.gps[i - 1].lon;
            if (same) { frozen++; run++; }
            else { c.gps_distinct++; hold_start = g.t; run = 0; }
            longest_run = std::max(longest_run, run);
            c.gps_longest_hold = std::max(c.gps_longest_hold, g.t - hold_start);
            if (g.speed > c.gps_speed_max) c.gps_speed_max = g.speed;
        }
        // A stale X5 fix repeats its timestamp too, so the hold is also
        // measured in log samples at the log's mean spacing.
        if (dur > 0) c.gps_longest_hold = std::max(c.gps_longest_hold, (double)longest_run * dur / (double)t.gps.size());
        c.gps_fix_fraction = (double)fixes / (double)t.gps.size();
        c.gps_frozen_fraction = t.gps.size() > 1 ? (double)frozen / (double)(t.gps.size() - 1) : 0.0;

        std::vector<TelemetryGps> kept_v;
        c.gps_outliers = telemetry_gps_filter(t, kept_v);
        std::vector<const TelemetryGps*> kept;
        for (const TelemetryGps& g : kept_v) kept.push_back(&g);
        if (!kept.empty()) {
            double mlat = 0, mlon = 0;
            for (const TelemetryGps* g : kept) { mlat += g->lat; mlon += g->lon; }
            mlat /= (double)kept.size(); mlon /= (double)kept.size();
            double var = 0;
            for (const TelemetryGps* g : kept) {
                const double d = haversine_m(mlat, mlon, g->lat, g->lon);
                var += d * d;
            }
            c.gps_spread_m = std::sqrt(var / (double)kept.size());
            for (size_t i = 1; i < kept.size(); i++)
                c.gps_path_m += haversine_m(kept[i - 1]->lat, kept[i - 1]->lon, kept[i]->lat, kept[i]->lon);
        }
        if (c.gps_fix_fraction < 0.5) c.warnings.push_back(fmt("GPS: only %.0f%% of samples are fixes", 100 * c.gps_fix_fraction));
        if (c.gps_distinct < 5) c.warnings.push_back("GPS: only " + std::to_string(c.gps_distinct) + " distinct positions (stale fix)");
        else if (c.gps_longest_hold > std::max(30.0, 0.2 * dur)) c.warnings.push_back(fmt("GPS: one position held for %.0f s (stale fix)", c.gps_longest_hold));
        if (c.gps_outliers) c.warnings.push_back("GPS: " + std::to_string(c.gps_outliers) + " fixes dropped as outliers (DOP over 10, or a jump over 50 m/s)");
        if (c.gps_speed_max > 60) c.warnings.push_back(fmt("GPS: reported speed up to %.0f m/s", c.gps_speed_max));
        if (dur > 0 && c.gps.count > 1 && (c.gps.t_first < -5 || c.gps.t_last > dur + 5 || c.gps.t_last < 0))
            c.warnings.push_back(fmt("GPS times %.1f..%.1f s do not sit inside the video", c.gps.t_first, c.gps.t_last));
        for (const TelemetryGps& g : t.gps)
            if (g.has_alt && (g.alt < -500 || g.alt > 10000)) { c.warnings.push_back("GPS: an altitude outside -500..10000 m"); break; }
    }

    c.imu_usable = (c.gyro.count > 0 || c.orientation.count > 0) && c.accel.count > 0 &&
                   std::fabs(c.accel_norm_median - kG) <= 0.2 * kG &&
                   c.accel.non_monotonic == 0 && c.accel.non_finite == 0 &&
                   (dur <= 0 || (c.accel.t_first <= 1.0 && c.accel.t_last >= dur - 1.0));
    // An attitude that states its sense and its world's up (odometry) gives
    // the turns and the up an accelerometer would have.
    const double* up = t.attitude_world_up;
    if (!c.imu_usable && t.attitude_sense != 0 && (up[0] != 0 || up[1] != 0 || up[2] != 0))
        c.imu_usable = c.orientation.count > 1 && c.orientation.non_monotonic == 0 &&
                       c.orientation.non_finite == 0 && c.orientation_norm_err <= 0.01 &&
                       (dur <= 0 || (c.orientation.t_first <= 1.0 && c.orientation.t_last >= dur - 1.0));
    // One outage in a long walk is not a stale log: 74 s of no update inside
    // an 18-minute campus walk still left 1.6 km of usable path.
    const double hold_limit = std::max(30.0, 0.2 * dur);
    c.gps_usable = c.gps.count >= 3 && c.gps_fix_fraction >= 0.5 && c.gps_distinct >= 5 &&
                   c.gps_longest_hold <= hold_limit && c.gps_spread_m > 5.0;
    return c;
}

std::string telemetry_report(const Telemetry& t, const TelemetryCheck& c) {
    std::ostringstream o;
    o << "carrier      : " << telemetry_carrier_name(t.carrier) << "\n";
    if (!t.camera.empty()) {
        o << "camera       : " << t.camera;
        if (!t.firmware.empty()) o << "  fw " << t.firmware;
        if (!t.serial.empty()) o << "  sn " << t.serial;
        o << "\n";
    }
    if (!t.projection.name.empty()) {
        o << "projection   : " << t.projection.name;
        for (uint32_t v : t.projection.mode) o << " " << v;
        o << "\n";
    }
    o << "video        : " << fmt("%.1f s", t.video_duration);
    if (t.video_fps > 0) o << fmt(", %.2f fps", t.video_fps);
    if (t.frame_readout > 0) o << fmt(", readout %.1f ms", t.frame_readout * 1e3);
    o << "\n";
    auto stream = [&](const char* name, const TelemetryStreamCheck& s) {
        if (!s.count) return;
        o << name << ": " << s.count << " samples";
        if (s.rate_hz > 0) o << fmt(", %.1f Hz", s.rate_hz);
        o << fmt(", %.2f..%.2f s", s.t_first, s.t_last);
        if (s.count > 1) o << fmt(", max gap %.1f ms", s.max_gap * 1e3);
        if (s.non_monotonic) o << ", " << s.non_monotonic << " backwards";
        if (s.non_finite) o << ", " << s.non_finite << " non-finite";
    };
    if (c.gyro.count) { stream("gyro         ", c.gyro); o << fmt(", |w| median %.3f rad/s\n", c.gyro_norm_median); }
    if (c.accel.count) { stream("accel        ", c.accel); o << fmt(", |a| median %.2f m/s^2 over 0.5 s, vibration %.2f\n", c.accel_norm_median, c.accel_norm_spread); }
    if (c.gravity.count) {
        stream("gravity      ", c.gravity);
        if (c.grav_vs_accel_deg >= 0) o << fmt(", %.1f deg from accel", c.grav_vs_accel_deg);
        o << "\n";
    }
    if (c.orientation.count) {
        stream("orientation  ", c.orientation);
        o << fmt(", norm err %.4f, max step %.2f deg", c.orientation_norm_err, c.orientation_max_step_deg);
        if (c.accel_in_world_spread_deg >= 0)
            o << fmt(", gravity in world spread %.1f deg", c.accel_in_world_spread_deg)
              << " (" << (c.attitude_is_sensor_to_world ? "q" : "conj(q)") << " maps sensor->world"
              << (t.orientation_axes == "XYZ" ? "" : ", accel as " + t.orientation_axes) << ")";
        o << "\n";
    }
    if (c.gps.count) {
        stream("gps          ", c.gps);
        o << fmt(", fix %.0f%%, %.0f%% repeats", 100 * c.gps_fix_fraction, 100 * c.gps_frozen_fraction)
          << " (" << c.gps_distinct << fmt(" distinct, longest hold %.1f s)", c.gps_longest_hold)
          << fmt(", spread %.1f m, path %.1f m", c.gps_spread_m, c.gps_path_m);
        if (c.gps_outliers) o << ", " << c.gps_outliers << " outliers dropped";
        if (c.gps_speed_max > 0) o << fmt(", speed max %.1f m/s", c.gps_speed_max);
        double rlo = INFINITY, rhi = -INFINITY;
        for (const TelemetryGps& g : t.gps)
            if (g.has_rel_alt) { rlo = std::min(rlo, g.rel_alt); rhi = std::max(rhi, g.rel_alt); }
        if (rlo <= rhi) o << fmt(", rel alt %.1f..%.1f m", rlo, rhi);
        const TelemetryGps& g = t.gps.front();
        o << fmt("\n               first fix %.6f, %.6f", g.lat, g.lon);
        if (g.has_alt) o << fmt(", alt %.1f m", g.alt);
        if (g.unix_time > 0) o << fmt(", unix %.3f", g.unix_time);
        o << "\n";
    }
    if (!t.exposure.empty()) {
        double lo[4] = {INFINITY, INFINITY, INFINITY, INFINITY}, hi[4] = {-INFINITY, -INFINITY, -INFINITY, -INFINITY};
        for (const TelemetryExposure& e : t.exposure) {
            const double v[4] = {e.iso, e.shutter, e.color_temp, e.fnum};
            for (int k = 0; k < 4; k++)
                if (v[k] >= 0) { lo[k] = std::min(lo[k], v[k]); hi[k] = std::max(hi[k], v[k]); }
        }
        o << "exposure     : " << t.exposure.size() << " frames";
        if (lo[0] <= hi[0]) o << fmt(", ISO %.0f..%.0f", lo[0], hi[0]);
        if (lo[1] <= hi[1] && lo[1] > 0) o << fmt(", shutter 1/%.0f..1/%.0f s", 1 / hi[1], 1 / lo[1]);
        if (lo[3] <= hi[3]) o << fmt(", f/%.1f..%.1f", lo[3], hi[3]);
        if (lo[2] <= hi[2]) o << fmt(", ct %.0f..%.0f K", lo[2], hi[2]);
        o << "\n";
    }
    if (t.magnet.size()) o << "magnetometer : " << t.magnet.size() << " samples\n";
    for (const std::string& n : t.notes) o << "note         : " << n << "\n";
    for (const std::string& w : c.warnings) o << "WARNING      : " << w << "\n";
    o << "verdict      : IMU " << (c.imu_usable ? "usable" : (c.accel.count ? "suspect" : "absent"))
      << ", GPS " << (c.gps_usable ? "usable" : (c.gps.count ? "not usable" : "absent")) << "\n";
    return o.str();
}

}  // namespace sfm
