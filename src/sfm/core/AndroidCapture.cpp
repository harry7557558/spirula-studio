// AndroidCapture.cpp -- see AndroidCapture.h.

#include "sfm/core/AndroidCapture.h"

#include "core/BufferedFile.h"
#include "sfm/core/AndroidSession.h"
#include "sfm/core/Protobuf.h"

#include <algorithm>
#include <cerrno>
#include <cctype>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <string_view>

namespace sfm {

namespace {

namespace fs = std::filesystem;

// A stamp this far off the video's own frame times means the pairing is wrong.
constexpr double kMaxFrameSpread = 0.002;

constexpr const char* kPhoneAxes = "IMU in the phone's axes: x right, y up, z out of the screen";

bool is_file(const fs::path& p) {
    std::error_code ec;
    return fs::is_regular_file(p, ec);
}

std::string fmt(const char* f, double a, double b = 0, double c = 0) {
    char buf[256];
    std::snprintf(buf, sizeof buf, f, a, b, c);
    return buf;
}

// ================
// Text and CSV
// ================

// Calls `fn` with each line, '\r' dropped, until it returns false. False when
// the file cannot be opened.
bool each_line(const fs::path& p, const std::function<bool(const std::string&)>& fn) {
    spirula::BufferedInputFile f(p, std::ios::binary);
    if (!f) return false;
    std::string line;
    while (std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!fn(line)) break;
    }
    return true;
}

bool read_text(const fs::path& p, std::string& out) {
    out.clear();
    std::ifstream f(p, std::ios::binary);
    if (!f) return false;
    f.seekg(0, std::ios::end);
    const std::streamoff n = f.tellg();
    if (n < 0 || n > (16 << 20)) return false;
    out.resize((size_t)n);
    f.seekg(0, std::ios::beg);
    return f.read(out.data(), n) && f.gcount() == n;
}

// Comma-separated, each field trimmed of spaces.
void split(const std::string& line, std::vector<std::string_view>& out) {
    out.clear();
    const char* p = line.data();
    const char* const end = p + line.size();
    for (;;) {
        const char* c = (const char*)std::memchr(p, ',', (size_t)(end - p));
        const char* a = p;
        const char* b = c ? c : end;
        while (a < b && (*a == ' ' || *a == '\t')) a++;
        while (b > a && (b[-1] == ' ' || b[-1] == '\t')) b--;
        out.emplace_back(a, (size_t)(b - a));
        if (!c) break;
        p = c + 1;
    }
}

bool to_double(std::string_view f, double& v) {
    char buf[64];
    if (f.empty() || f.size() >= sizeof buf) return false;
    std::memcpy(buf, f.data(), f.size());
    buf[f.size()] = 0;
    char* stop = nullptr;
    v = std::strtod(buf, &stop);
    return stop == buf + f.size() && std::isfinite(v);
}

bool to_int64(std::string_view f, int64_t& v) {
    char buf[32];
    if (f.empty() || f.size() >= sizeof buf) return false;
    std::memcpy(buf, f.data(), f.size());
    buf[f.size()] = 0;
    char* stop = nullptr;
    errno = 0;
    v = (int64_t)std::strtoll(buf, &stop, 10);
    return stop == buf + f.size() && errno != ERANGE;
}

// Where each name sits in a header line; -1 for a missing one.
std::vector<int> columns(const std::vector<std::string_view>& header, std::initializer_list<const char*> names) {
    std::vector<int> out;
    for (const char* n : names) {
        int at = -1;
        for (size_t i = 0; i < header.size() && at < 0; i++)
            if (header[i] == n) at = (int)i;
        out.push_back(at);
    }
    return out;
}

std::string_view field(const std::vector<std::string_view>& f, int col) {
    return col >= 0 && (size_t)col < f.size() ? f[(size_t)col] : std::string_view();
}

// "[a|b|c]", as AI Capture writes an array into one CSV field.
std::vector<double> bracket_list(std::string_view f) {
    std::vector<double> out;
    if (f.size() < 2 || f.front() != '[' || f.back() != ']') return out;
    f = f.substr(1, f.size() - 2);
    while (!f.empty()) {
        const size_t bar = f.find('|');
        double v = 0;
        if (!to_double(f.substr(0, bar), v)) return {};
        out.push_back(v);
        if (bar == std::string_view::npos) break;
        f = f.substr(bar + 1);
    }
    return out;
}

// ================
// JSON, as far as the session files need it
// ================

const char* jws(const char* p, const char* e) {
    while (p < e && (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t')) p++;
    return p;
}

// A string at its opening quote; p ends past it. \u escapes read as '?'.
bool jstr(const char*& p, const char* e, std::string& out) {
    if (p >= e || *p != '"') return false;
    out.clear();
    for (p++; p < e; p++) {
        if (*p == '"') { p++; return true; }
        if (*p != '\\') { out += *p; continue; }
        if (++p >= e) return false;
        if (*p == 'u') {
            if (e - p < 5) return false;
            p += 4;
            out += '?';
            continue;
        }
        out += *p == 'n' ? '\n' : *p == 't' ? '\t' : *p == 'r' ? '\r' : *p;
    }
    return false;
}

bool jskip(const char*& p, const char* e, int depth = 0) {
    p = jws(p, e);
    if (p >= e || depth > 64) return false;
    std::string s;
    if (*p == '"') return jstr(p, e, s);
    if (*p == '{' || *p == '[') {
        const char close = *p == '{' ? '}' : ']';
        p = jws(p + 1, e);
        if (p < e && *p == close) { p++; return true; }
        for (;;) {
            if (close == '}') {
                if (!jstr(p, e, s)) return false;
                p = jws(p, e);
                if (p >= e || *p != ':') return false;
                p++;
            }
            if (!jskip(p, e, depth + 1)) return false;
            p = jws(p, e);
            if (p < e && *p == ',') { p = jws(p + 1, e); continue; }
            if (p < e && *p == close) { p++; return true; }
            return false;
        }
    }
    const char* start = p;
    while (p < e && *p != ',' && *p != '}' && *p != ']' && *p != ' ' && *p != '\n' && *p != '\r' && *p != '\t') p++;
    return p > start;
}

// Calls `fn` with each member of the object at p until it returns false.
bool jmembers(const char* p, const char* e, const std::function<bool(const std::string&, const char*)>& fn) {
    if (!p) return false;
    p = jws(p, e);
    if (p >= e || *p != '{') return false;
    p = jws(p + 1, e);
    if (p < e && *p == '}') return true;
    std::string key;
    for (;;) {
        if (!jstr(p, e, key)) return false;
        p = jws(p, e);
        if (p >= e || *p != ':') return false;
        p = jws(p + 1, e);
        if (!fn(key, p)) return true;
        if (!jskip(p, e)) return false;
        p = jws(p, e);
        if (p < e && *p == ',') { p = jws(p + 1, e); continue; }
        return p < e && *p == '}';
    }
}

// The value under `keys`, one object inside the next; nullptr when absent.
const char* jpath(const char* p, const char* e, std::initializer_list<const char*> keys) {
    for (const char* k : keys) {
        const char* found = nullptr;
        jmembers(p, e, [&](const std::string& key, const char* v) {
            if (key == k) found = v;
            return !found;
        });
        if (!found) return nullptr;
        p = found;
    }
    return p;
}

bool jint(const char* p, const char* e, int64_t& v) {
    if (!p || p >= e) return false;
    const char* s = jws(p, e);
    const char* t = s;
    while (t < e && (*t == '-' || (*t >= '0' && *t <= '9'))) t++;
    return to_int64(std::string_view(s, (size_t)(t - s)), v);
}

bool jstring(const char* p, const char* e, std::string& v) {
    if (!p) return false;
    p = jws(p, e);
    return jstr(p, e, v);
}

// ================
// Frames
// ================

int64_t median_i64(std::vector<int64_t> v) {
    std::nth_element(v.begin(), v.begin() + (ptrdiff_t)(v.size() / 2), v.end());
    return v[v.size() / 2];
}

double median_d(std::vector<double> v) {
    if (v.empty()) return 0;
    std::nth_element(v.begin(), v.begin() + (ptrdiff_t)(v.size() / 2), v.end());
    return v[v.size() / 2];
}

struct FrameFit {
    int64_t t0 = 0;              // ns on the logs' clock: video frame 0
    std::vector<double> times;   // seconds from t0, one per video frame
    double spread = 0;           // worst stamp off the video's own frame times, seconds
    size_t matched = 0;

    bool covers(size_t frames) const {
        // Allow two missing frames on short clips and up to 5% on long ones.
        return matched >= 2 && matched + std::max(size_t{2}, frames / 20) >= frames;
    }
};

// `index[k]` is the video frame stamp[k] was taken for. A frame without one
// keeps its place in the video against the stamps' consensus.
FrameFit fit_frames(const std::vector<int64_t>& index, const std::vector<int64_t>& stamp,
                    const std::vector<double>& pts) {
    FrameFit f;
    const int64_t m = (int64_t)pts.size();
    std::vector<int64_t> at((size_t)m, INT64_MIN), off;
    for (size_t k = 0; k < stamp.size(); k++) {
        if (index[k] < 0 || index[k] >= m) continue;
        at[(size_t)index[k]] = stamp[k];
        off.push_back(stamp[k] - std::llround(pts[(size_t)index[k]] * 1e9));
    }
    if (off.empty()) return f;
    const int64_t c = median_i64(off);
    for (int64_t o : off) {
        const double residual = std::fabs((double)(o - c)) * 1e-9;
        f.spread = std::max(f.spread, residual);
        if (residual <= kMaxFrameSpread) f.matched++;
    }
    auto stamp_of = [&](int64_t i) { return at[(size_t)i] != INT64_MIN ? at[(size_t)i] : c + std::llround(pts[(size_t)i] * 1e9); };
    f.t0 = stamp_of(0);
    f.times.resize((size_t)m);
    for (int64_t i = 0; i < m; i++) f.times[(size_t)i] = (double)(stamp_of(i) - f.t0) * 1e-9;
    return f;
}

// The shift s putting video frame i at stamps[i + s]: the one under which the
// stamps keep the video's own frame spacing, `prefer` among equals. Stamps run
// a frame or two past the video at either end.
int64_t fit_shift(const std::vector<int64_t>& stamps, const std::vector<double>& pts, int64_t prefer) {
    const int64_t n = (int64_t)stamps.size(), m = (int64_t)pts.size();
    if (n < 2 || m < 2) return 0;
    const int64_t need = std::max<int64_t>(2, std::min(n, m) / 2);
    const int64_t lo = -8, hi = std::min<int64_t>(std::max<int64_t>(0, n - m) + 8, 2048);
    double best = std::numeric_limits<double>::infinity();
    int64_t best_s = 0;
    std::vector<double> d;
    for (int64_t s = lo; s <= hi; s++) {
        const int64_t a = std::max<int64_t>(0, -s), b = std::min(m, n - s);
        if (b - a < need) continue;
        const int64_t step = std::max<int64_t>(1, (b - a) / 4096);
        d.clear();
        for (int64_t i = a; i < b; i += step)
            d.push_back((double)(stamps[(size_t)(i + s)] - stamps[(size_t)(a + s)]) * 1e-9 -
                        (pts[(size_t)i] - pts[(size_t)a]));
        const double med = median_d(d);
        double score = 0;
        for (double x : d) score += std::fabs(x - med);
        score /= (double)d.size();
        const bool tie = std::fabs(score - best) <= 1e-6;
        if ((!tie && score < best) || (tie && std::llabs(s - prefer) < std::llabs(best_s - prefer))) {
            if (!tie) best = score;
            best_s = s;
        }
    }
    return best_s;
}

// Stamps in video order, `first` stamps before the video's first frame.
FrameFit fit_by_shift(const std::vector<int64_t>& stamps, const std::vector<double>& pts, int64_t& first) {
    first = fit_shift(stamps, pts, (int64_t)stamps.size() - (int64_t)pts.size());
    std::vector<int64_t> index(stamps.size());
    for (size_t k = 0; k < stamps.size(); k++) index[k] = (int64_t)k - first;
    return fit_frames(index, stamps, pts);
}

// The container's frames, or the stamps' own spacing when it gave none.
std::vector<double> frame_pts(const VideoFrames& vf, const std::vector<int64_t>& stamps) {
    if (vf.pts.size() >= 2 || stamps.empty()) return vf.pts;
    std::vector<double> pts;
    for (int64_t s : stamps) pts.push_back((double)(s - stamps.front()) * 1e-9);
    return pts;
}

void set_frames(const FrameFit& f, Telemetry& t) {
    t.frame_times = f.times;
    if (f.spread > kMaxFrameSpread)
        t.notes.push_back(fmt("frame stamps stray up to %.1f ms from the video's own frame times", f.spread * 1e3));
}

TelemetryVec vec_at(int64_t ts, int64_t t0, double x, double y, double z) {
    return {(double)(ts - t0) * 1e-9, x, y, z};
}

// ================
// OpenCamera Sensors
// ================

// The yyyyMMdd_HHmmss OpenCamera names a recording by, and its sensor folder.
std::string name_stamp(const std::string& stem) {
    if (stem.size() < 15) return {};
    for (size_t i = stem.size() - 15 + 1; i-- > 0;) {
        bool ok = stem[i + 8] == '_';
        for (size_t k = 0; k < 15 && ok; k++)
            if (k != 8) ok = std::isdigit((unsigned char)stem[i + k]) != 0;
        if (ok) return stem.substr(i, 15);
    }
    return {};
}

fs::path ocs_dir(const fs::path& video) {
    const std::string stem = video.stem().string();
    const std::string stamp = name_stamp(stem);
    std::vector<fs::path> dirs;
    if (!stamp.empty()) dirs.push_back(video.parent_path() / stamp);
    dirs.push_back(video.parent_path());
    for (const fs::path& d : dirs)
        if (is_file(d / (stem + "_imu_timestamps.csv"))) return d;
    return {};
}

// x,y,z,timestamp_ns a line; a cut-off last line is skipped and counted.
bool read_xyzt(const fs::path& p, int64_t t0, std::vector<TelemetryVec>& out, size_t& bad) {
    std::vector<std::string_view> f;
    return each_line(p, [&](const std::string& line) {
        if (line.empty()) return true;
        split(line, f);
        double x, y, z;
        int64_t ts;
        if (f.size() >= 4 && to_double(f[0], x) && to_double(f[1], y) && to_double(f[2], z) && to_int64(f[3], ts))
            out.push_back(vec_at(ts, t0, x, y, z));
        else
            bad++;
        return true;
    });
}

bool read_opencamera_sensors(const fs::path& video, const fs::path& dir, const VideoFramesFn& frames,
                             Telemetry& t, std::string& why) {
    const std::string stem = video.stem().string();
    std::vector<int64_t> stamps;
    size_t bad = 0;
    each_line(dir / (stem + "_imu_timestamps.csv"), [&](const std::string& line) {
        int64_t v;
        if (line.empty()) return true;
        if (to_int64(line, v)) stamps.push_back(v);
        else bad++;
        return true;
    });
    if (stamps.size() < 2) {
        why = "fewer than two frame stamps";
        return false;
    }
    const VideoFrames vf = frames();
    int64_t first = 0;
    const FrameFit ff = fit_by_shift(stamps, vf.pts, first);
    if (!ff.covers(vf.pts.size())) {
        why = "too few frame stamps match the video";
        return false;
    }
    const struct { const char* name; std::vector<TelemetryVec>* dst; } streams[] = {
        {"gyro", &t.gyro}, {"accel", &t.accel}, {"magnetic", &t.magnet}};
    std::string read;
    for (const auto& s : streams) {
        const fs::path p = dir / (stem + s.name + ".csv");
        if (!is_file(p)) continue;
        if (!read_xyzt(p, ff.t0, *s.dst, bad)) {
            why = "cannot read " + p.filename().string();
            return false;
        }
        read += (read.empty() ? "" : ", ") + std::string(s.name);
    }
    t.carrier = TelemetryCarrier::OpenCameraSensors;
    set_frames(ff, t);
    t.notes.push_back("OpenCamera Sensors: " + (read.empty() ? std::string("no sensor") : read) +
                      " from " + dir.filename().string() + "; calibrated Android sensors");
    t.notes.push_back(kPhoneAxes);
    t.notes.push_back(fmt("%.0f frame stamps for %.0f video frames; video frame 0 is stamp %.0f",
                          (double)stamps.size(), (double)ff.times.size(), (double)first));
    if (bad) t.notes.push_back(fmt("%.0f malformed lines skipped", (double)bad));
    return true;
}

// ================
// VideoIMUCapture
// ================

// The picture then turns less than the phone: OIS left a gyro fit 7x looser
// on one clip (docs/notes/imu-gps-for-sfm.md section 2.8).
void stabilisation_notes(bool ois, bool eis, Telemetry& t) {
    if (ois) t.notes.push_back("optical image stabilisation was on");
    if (eis) t.notes.push_back("electronic video stabilisation was on");
}

// 0 at a clean end, 1 read, -1 cut off.
int stream_varint(std::istream& f, uint64_t& v) {
    v = 0;
    for (int shift = 0; shift < 64; shift += 7) {
        const int c = f.get();
        if (c == std::char_traits<char>::eof()) return shift == 0 ? 0 : -1;
        v |= (uint64_t)(c & 0x7f) << shift;
        if (!(c & 0x80)) return 1;
    }
    return -1;
}

// What the app's sensor description calls the sensor: `{Sensor name="X", ...}`.
std::string sensor_name(const std::string& info) {
    const size_t a = info.find("name=\"");
    if (a == std::string::npos) return {};
    const size_t b = info.find('"', a + 6);
    return b == std::string::npos ? std::string() : info.substr(a + 6, b - a - 6);
}

struct VicFrame {
    int64_t time = 0, number = -1, exposure = 0, readout = 0;
    double iso = 0, focal = 0;
};

struct VicImu {
    int64_t time = 0;
    float v[3][3] = {};   // gyro, accel, mag, each with its bias removed
    bool has[3] = {};
};

bool read_videoimucapture(const fs::path& meta, const VideoFramesFn& frames, Telemetry& t, std::string& why) {
    spirula::BufferedInputFile f(meta, std::ios::binary);
    if (!f) {
        why = "cannot open " + meta.filename().string();
        return false;
    }
    std::vector<VicImu> imu;
    std::vector<VicFrame> vf;
    std::vector<float> intrinsics;
    std::string gyro_info, accel_info, mag_info;
    bool ois = false, eis = false, truncated = false;
    std::vector<uint8_t> buf;
    for (;;) {
        uint64_t tag = 0, len = 0;
        const int r = stream_varint(f, tag);
        if (r == 0) break;
        const uint32_t number = (uint32_t)(tag >> 3), wire = (uint32_t)(tag & 7);
        if (r < 0 || number == 0) { truncated = true; break; }
        if (wire == 0) {
            if (stream_varint(f, len) != 1) { truncated = true; break; }
            continue;
        }
        if (wire == 1 || wire == 5) {
            f.ignore(wire == 1 ? 8 : 4);
            continue;
        }
        if (wire != 2 || stream_varint(f, len) != 1 || len > (64u << 20)) { truncated = true; break; }
        buf.resize((size_t)len);
        if (len && !f.read((char*)buf.data(), (std::streamsize)len)) { truncated = true; break; }
        const uint8_t* p = buf.data();
        const size_t n = buf.size();
        if (number == 2) {
            pb_each(p, n, [&](const PbField& x) {
                if (x.number == 1) { intrinsics.clear(); pb_append_floats(x, intrinsics); }
                if (x.number == 3) ois = x.varint != 0;
                if (x.number == 4) eis = x.varint != 0;
            });
        } else if (number == 3) {
            pb_each(p, n, [&](const PbField& x) {
                if (x.number == 1) gyro_info = pb_string(&x);
                if (x.number == 3) accel_info = pb_string(&x);
                if (x.number == 7) mag_info = pb_string(&x);
            });
        } else if (number == 4) {
            VicImu s;
            std::vector<float> raw[6];
            pb_each(p, n, [&](const PbField& x) {
                if (x.number == 1) s.time = (int64_t)x.varint;
                // gyro 2, drift 3, accel 4, bias 5, mag 8, bias 9
                const int slot = x.number == 2 ? 0 : x.number == 3 ? 1 : x.number == 4 ? 2 : x.number == 5 ? 3
                                 : x.number == 8 ? 4 : x.number == 9 ? 5 : -1;
                if (slot >= 0) pb_append_floats(x, raw[slot]);
            });
            for (int k = 0; k < 3; k++) {
                const std::vector<float>& v = raw[2 * k];
                const std::vector<float>& b = raw[2 * k + 1];
                if (v.size() < 3) continue;
                s.has[k] = true;
                for (int a = 0; a < 3; a++) s.v[k][a] = v[(size_t)a] - (b.size() >= 3 ? b[(size_t)a] : 0.0f);
            }
            imu.push_back(s);
        } else if (number == 5) {
            VicFrame fr;
            fr.number = 0;
            pb_each(p, n, [&](const PbField& x) {
                switch (x.number) {
                    case 1: fr.time = (int64_t)x.varint; break;
                    case 2: fr.number = (int64_t)x.varint; break;
                    case 3: fr.exposure = (int64_t)x.varint; break;
                    case 5: fr.readout = (int64_t)x.varint; break;
                    case 6: fr.iso = (double)(int32_t)x.varint; break;
                    case 8: fr.focal = x.f32(); break;
                    default: break;
                }
            });
            if (fr.time > 0) vf.push_back(fr);
        }
    }
    if (vf.size() < 2) {
        why = "fewer than two frames in " + meta.filename().string();
        return false;
    }
    // The app numbers a frame by the sample the encoder wrote it as.
    std::vector<int64_t> index, stamps;
    bool numbered = true;
    for (size_t k = 0; k < vf.size(); k++) {
        index.push_back(vf[k].number);
        stamps.push_back(vf[k].time);
        numbered = numbered && (k == 0 || vf[k].number > vf[k - 1].number);
    }
    const VideoFrames v = frames();
    FrameFit ff;
    if (numbered) ff = fit_frames(index, stamps, v.pts);
    if (!ff.covers(v.pts.size()) || ff.spread > kMaxFrameSpread) {
        std::vector<VicFrame> sorted = vf;
        std::sort(sorted.begin(), sorted.end(), [](const VicFrame& a, const VicFrame& b) { return a.time < b.time; });
        for (size_t k = 0; k < sorted.size(); k++) stamps[k] = sorted[k].time;
        int64_t first = 0;
        FrameFit shifted = fit_by_shift(stamps, v.pts, first);
        if (shifted.matched > ff.matched) ff = std::move(shifted);
    }
    if (!ff.covers(v.pts.size())) {
        why = "too few frame stamps match the video";
        return false;
    }
    std::vector<TelemetryVec>* dst[3] = {&t.gyro, &t.accel, &t.magnet};
    for (const VicImu& s : imu)
        for (int k = 0; k < 3; k++)
            if (s.has[k]) dst[k]->push_back(vec_at(s.time, ff.t0, s.v[k][0], s.v[k][1], s.v[k][2]));
    std::vector<double> readout, focal;
    for (const VicFrame& fr : vf) {
        TelemetryExposure e;
        e.t = (double)(fr.time - ff.t0) * 1e-9;
        if (fr.exposure > 0) e.shutter = (double)fr.exposure * 1e-9;
        if (fr.iso > 0) e.iso = fr.iso;
        t.exposure.push_back(e);
        if (fr.readout > 0) readout.push_back((double)fr.readout * 1e-9);
        if (fr.focal > 0) focal.push_back(fr.focal);
    }
    t.frame_readout = median_d(readout);
    t.lens_focal = !intrinsics.empty() && intrinsics[0] > 0 ? intrinsics[0] : median_d(focal);
    t.carrier = TelemetryCarrier::VideoImuCapture;
    set_frames(ff, t);
    std::string names;
    for (const std::string& s : {gyro_info, accel_info, mag_info})
        if (!sensor_name(s).empty()) names += (names.empty() ? "" : ", ") + sensor_name(s);
    t.notes.push_back("VideoIMUCapture: " + (names.empty() ? std::string("sensors unnamed") : names) +
                      "; the phone's own drift and bias estimates removed");
    t.notes.push_back(kPhoneAxes);
    t.notes.push_back(fmt("%.0f frame records for %.0f video frames", (double)vf.size(), (double)ff.times.size()));
    stabilisation_notes(ois, eis, t);
    if (truncated) t.notes.push_back(meta.filename().string() + " is cut off; read up to the cut");
    return true;
}

// ================
// AI Capture
// ================

enum AndroidSensor {
    kAccel = 1, kMagnet = 2, kGyro = 4, kRotationVector = 11, kMagnetRaw = 14, kGameRotationVector = 15,
    kGyroRaw = 16, kAccelRaw = 35
};

const char* android_sensor_name(int type) {
    switch (type) {
        case kAccel: return "accelerometer";
        case kAccelRaw: return "accelerometer (uncalibrated, bias removed)";
        case kGyro: return "gyroscope";
        case kGyroRaw: return "gyroscope (uncalibrated, drift removed)";
        case kMagnet: return "magnetometer";
        case kMagnetRaw: return "magnetometer (uncalibrated, bias removed)";
        case kGameRotationVector: return "game rotation vector";
        case kRotationVector: return "rotation vector";
        default: return "?";
    }
}

struct AiFiles {
    fs::path dir, frames, captures, sensors, location, info, results;
};

AiFiles ai_files(const fs::path& video) {
    AiFiles a;
    a.dir = video.parent_path();
    const std::string stem = video.stem().string();
    a.frames = a.dir / (stem + "_frames.csv");
    a.captures = a.dir / (stem + "_captures.csv");
    a.sensors = a.dir / "sensors.csv";
    a.location = a.dir / "location.csv";
    a.info = a.dir / "capture_info.json";
    a.results = a.dir / "capture_results.json";
    return a;
}

struct AiCaptureRow {
    int64_t ts = 0;
    double exposure = -1, iso = -1, fnum = -1, skew = 0;
};

// The first data line's sensor timestamp, for which clock the frames are on.
int64_t first_csv_stamp(const fs::path& p) {
    int64_t out = 0;
    int col = -1;
    std::vector<std::string_view> f;
    each_line(p, [&](const std::string& line) {
        split(line, f);
        if (col < 0) {
            col = columns(f, {"Timestamp"})[0];
            return col >= 0;
        }
        int64_t stamp;
        if (!to_int64(field(f, col), stamp) || stamp <= 0) return true;
        out = stamp;
        return false;
    });
    return out;
}

bool read_ai_capture(const AiFiles& a, const VideoFramesFn& frames, Telemetry& t, std::string& why) {
    std::string info, results;
    read_text(a.info, info);
    read_text(a.results, results);
    const char* ie = info.data() + info.size();
    const char* re = results.data() + results.size();
    fs::path sensors = a.sensors, location = a.location;
    std::string s;
    if (jstring(jpath(info.data(), ie, {"sensor", "recordingConfig", "sensorFilePath"}), ie, s)) sensors = a.dir / s;
    if (jstring(jpath(info.data(), ie, {"sensor", "recordingConfig", "locationFilePath"}), ie, s)) location = a.dir / s;

    std::vector<int64_t> stamps;
    std::vector<std::string_view> f;
    int ts_col = -1;
    each_line(a.frames, [&](const std::string& line) {
        split(line, f);
        int64_t v;
        if (ts_col < 0) ts_col = columns(f, {"Timestamp"})[0];
        else if (to_int64(field(f, ts_col), v) && v > 0) stamps.push_back(v);
        return ts_col >= 0;
    });
    if (stamps.size() < 2) {
        why = "fewer than two frames in " + a.frames.filename().string();
        return false;
    }

    std::vector<AiCaptureRow> caps;
    std::vector<double> intrinsics, crop;
    bool ois = false, eis = false;
    std::vector<int> cc;
    each_line(a.captures, [&](const std::string& line) {
        split(line, f);
        if (cc.empty()) {
            cc = columns(f, {"Timestamp", "SENSOR_EXPOSURE_TIME", "SENSOR_SENSITIVITY",
                             "CONTROL_POST_RAW_SENSITIVITY_BOOST", "LENS_APERTURE", "SENSOR_ROLLING_SHUTTER_SKEW",
                             "SCALER_CROP_REGION", "LENS_INTRINSIC_CALIBRATION", "LENS_OPTICAL_STABILIZATION_MODE",
                             "CONTROL_VIDEO_STABILIZATION_MODE"});
            return cc[0] >= 0;
        }
        AiCaptureRow r;
        double v = 0, boost = 100;
        if (!to_int64(field(f, cc[0]), r.ts) || r.ts <= 0) return true;
        if (to_double(field(f, cc[1]), v) && v > 0) r.exposure = v * 1e-9;
        to_double(field(f, cc[3]), boost);
        if (to_double(field(f, cc[2]), v) && v > 0) r.iso = v * (boost > 0 ? boost : 100) / 100;
        if (to_double(field(f, cc[4]), v) && v > 0) r.fnum = v;
        if (to_double(field(f, cc[5]), v) && v > 0) r.skew = v * 1e-9;
        if (crop.empty()) crop = bracket_list(field(f, cc[6]));
        if (intrinsics.empty()) intrinsics = bracket_list(field(f, cc[7]));
        ois = ois || field(f, cc[8]) == "1";
        eis = eis || field(f, cc[9]) == "1" || field(f, cc[9]) == "2";
        caps.push_back(r);
        return true;
    });

    // Frames are stamped on System.nanoTime and the rest on elapsedRealtimeNanos;
    // the session's results say how far apart, the captures which side a frame is on.
    int64_t diff = 0;
    const bool has_offset = jint(jpath(results.data(), re, {"clock", "meanDifferenceNanos"}), re, diff);
    const auto [first, last] = std::minmax_element(stamps.begin(), stamps.end());
    int64_t ref = !caps.empty() ? caps.front().ts : first_csv_stamp(sensors);
    if (!ref) ref = first_csv_stamp(location);
    const bool can_shift = has_offset && diff > -*first && diff <= INT64_MAX - *last;
    const int64_t shift = can_shift && (!ref || std::llabs(*first + diff - ref) <= std::llabs(*first - ref)) ? diff : 0;
    if (ref) {
        // The first log entry can precede recording or arrive after the first frame.
        constexpr int64_t kClockMarginNs = 2000000000;
        if (ref - (*first + shift) < -kClockMarginNs || ref - (*last + shift) > kClockMarginNs) {
            why = has_offset ? "capture_results.json clock offset does not align the logs with the video"
                             : "frame and log clocks differ; capture_results.json is missing a usable clock offset";
            return false;
        }
    }
    for (int64_t& st : stamps) st += shift;

    const VideoFrames v = frames();
    const std::vector<double> pts = frame_pts(v, stamps);
    std::vector<int64_t> index(stamps.size());
    for (size_t k = 0; k < stamps.size(); k++) index[k] = (int64_t)k;
    FrameFit ff = fit_frames(index, stamps, pts);
    if (ff.times.empty() || ff.spread > kMaxFrameSpread) {
        int64_t first = 0;
        ff = fit_by_shift(stamps, pts, first);
    }
    if (ff.times.empty()) {
        why = "its frame stamps do not cover the video";
        return false;
    }

    std::vector<double> skew;
    for (const AiCaptureRow& r : caps) {
        TelemetryExposure e;
        e.t = (double)(r.ts - ff.t0) * 1e-9;
        e.shutter = r.exposure;
        e.iso = r.iso;
        e.fnum = r.fnum;
        t.exposure.push_back(e);
        if (r.skew > 0) skew.push_back(r.skew);
    }
    t.frame_readout = median_d(skew);
    // Intrinsics are in active-array pixels; the video is that array cropped to its shape.
    if (intrinsics.size() >= 1 && intrinsics[0] > 0 && crop.size() == 4 && v.width > 0 && v.height > 0) {
        const double cw = crop[2] - crop[0], ch = crop[3] - crop[1];
        const double vl = std::max(v.width, v.height), vs = std::min(v.width, v.height);
        if (cw > 0 && ch > 0)
            t.lens_focal = intrinsics[0] * std::max(vl / std::max(cw, ch), vs / std::min(cw, ch));
    }

    // Each run's sensor numbers are its own: capture_info names them, and the
    // Android type follows '@' in the name.
    std::map<int64_t, int> type_of;
    std::map<int, bool> configured;
    jmembers(jpath(info.data(), ie, {"sensor", "captureConfig", "sensors"}), ie,
             [&](const std::string& name, const char* val) {
                 int64_t run = -1;
                 const size_t at = name.rfind('@');
                 if (at != std::string::npos && jint(jpath(val, ie, {"runID"}), ie, run)) {
                     const int type = std::atoi(name.c_str() + at + 1);
                     type_of[run] = type;
                     configured[type] = true;
                 }
                 return true;
             });
    auto pick = [&](int a, int b) { return configured.count(a) ? a : configured.count(b) ? b : 0; };
    const int gyro = pick(kGyro, kGyroRaw), accel = pick(kAccel, kAccelRaw), magnet = pick(kMagnet, kMagnetRaw);
    const int attitude = pick(kGameRotationVector, kRotationVector);
    if (is_file(sensors) && type_of.empty())
        t.notes.push_back(sensors.filename().string() + " skipped: capture_info.json does not name its sensors");
    if (!type_of.empty()) {
        std::vector<int> sc;
        each_line(sensors, [&](const std::string& line) {
            split(line, f);
            if (sc.empty()) {
                sc = columns(f, {"Sensor", "Timestamp", "Value0"});
                return sc[0] >= 0 && sc[1] >= 0 && sc[2] >= 0;
            }
            int64_t id = 0, ts = 0;
            if (!to_int64(field(f, sc[0]), id) || !to_int64(field(f, sc[1]), ts)) return true;
            const auto it = type_of.find(id);
            if (it == type_of.end() || !it->second) return true;
            const int type = it->second;
            double x[6] = {0, 0, 0, 0, 0, 0};
            int got = 0;
            while (got < 6 && to_double(field(f, sc[2] + got), x[got])) got++;
            const bool raw = type == kGyroRaw || type == kAccelRaw || type == kMagnetRaw;
            if (got < 3 || (raw && got < 6)) return true;
            if (raw)
                for (int k = 0; k < 3; k++) x[k] -= x[k + 3];
            if (type == gyro) t.gyro.push_back(vec_at(ts, ff.t0, x[0], x[1], x[2]));
            else if (type == accel) t.accel.push_back(vec_at(ts, ff.t0, x[0], x[1], x[2]));
            else if (type == magnet) t.magnet.push_back(vec_at(ts, ff.t0, x[0], x[1], x[2]));
            else if (type == attitude) {
                const double w = got >= 4 ? x[3] : std::sqrt(std::max(0.0, 1 - x[0] * x[0] - x[1] * x[1] - x[2] * x[2]));
                t.orientation.push_back({(double)(ts - ff.t0) * 1e-9, w, x[0], x[1], x[2]});
            }
            return true;
        });
    }
    if (!t.orientation.empty()) {
        // Android's rotation vectors take the phone's axes into a z-up world.
        t.attitude_sense = 1;
        t.attitude_world_up[2] = 1;
    }

    std::vector<int> lc;
    double acc_lo = 1e30, acc_hi = 0;
    std::map<std::string, int> providers;
    each_line(location, [&](const std::string& line) {
        split(line, f);
        if (lc.empty()) {
            lc = columns(f, {"Timestamp", "Latitude", "Longitude", "Accuracy", "Altitude", "Altitude Accuracy",
                             "Speed", "Speed Accuracy", "Bearing", "Bearing Accuracy", "Provider"});
            return lc[0] >= 0 && lc[1] >= 0 && lc[2] >= 0;
        }
        int64_t ts = 0;
        TelemetryGps g;
        if (!to_int64(field(f, lc[0]), ts) || !to_double(field(f, lc[1]), g.lat) ||
            !to_double(field(f, lc[2]), g.lon))
            return true;
        g.t = (double)(ts - ff.t0) * 1e-9;
        g.fix = true;
        double acc = 0, alt_acc = 0, speed = 0, speed_acc = 0, bearing = 0, bearing_acc = 0;
        if (to_double(field(f, lc[3]), acc) && acc > 0) {
            acc_lo = std::min(acc_lo, acc);
            acc_hi = std::max(acc_hi, acc);
        }
        to_double(field(f, lc[5]), alt_acc);
        g.has_alt = to_double(field(f, lc[4]), g.alt) && (alt_acc > 0 || g.alt != 0);
        if (to_double(field(f, lc[6]), speed) && to_double(field(f, lc[7]), speed_acc) && (speed_acc > 0 || speed > 0))
            g.speed = speed;
        if (to_double(field(f, lc[8]), bearing) && to_double(field(f, lc[9]), bearing_acc) && bearing_acc > 0)
            g.track = bearing;
        providers[std::string(field(f, lc[10]))]++;
        t.gps.push_back(g);
        return true;
    });

    t.carrier = TelemetryCarrier::AiCapture;
    if (t.camera.empty()) jstring(jpath(info.data(), ie, {"device", "model"}), ie, t.camera);
    set_frames(ff, t);
    std::string taken;
    for (int type : {gyro, accel, magnet, attitude})
        if (type) taken += (taken.empty() ? "" : ", ") + std::string(android_sensor_name(type));
    t.notes.push_back("AI Capture: " + (taken.empty() ? std::string("no IMU") : taken) + " from " +
                      sensors.filename().string());
    if (!t.gyro.empty() || !t.accel.empty()) t.notes.push_back(kPhoneAxes);
    stabilisation_notes(ois, eis, t);
    if (caps.size() < stamps.size())
        t.notes.push_back(fmt("%.0f of %.0f frames have no capture record", (double)(stamps.size() - caps.size()),
                              (double)stamps.size()));
    if (!t.gps.empty()) {
        std::string from;
        for (const auto& p : providers) from += (from.empty() ? "" : "+") + (p.first.empty() ? "?" : p.first);
        t.notes.push_back("location: " + from + " fixes" +
                          (acc_hi > 0 ? fmt(", horizontal accuracy %.1f-%.1f m", acc_lo, acc_hi) : std::string()));
    }
    return true;
}

// Whose logs sit beside a video, in the order they are tried.
enum class Logs { None, AiCapture, VideoImuCapture, OpenCameraSensors };

Logs logs_beside(const fs::path& v) {
    if (android_session::ai_capture(v)) return Logs::AiCapture;
    if (android_session::videoimucapture(v)) return Logs::VideoImuCapture;
    if (!ocs_dir(v).empty()) return Logs::OpenCameraSensors;
    return Logs::None;
}

const char* logs_app(Logs l) {
    switch (l) {
        case Logs::AiCapture: return "AI Capture";
        case Logs::VideoImuCapture: return "VideoIMUCapture";
        case Logs::OpenCameraSensors: return "OpenCamera Sensors";
        case Logs::None: break;
    }
    return "";
}

}  // namespace

bool android_capture_read(const std::string& video, const VideoFramesFn& frames, Telemetry& out) {
    const fs::path v(video);
    Telemetry t = out;
    std::string why;
    bool ok = false;
    const Logs logs = logs_beside(v);
    switch (logs) {
        case Logs::None: return false;
        case Logs::AiCapture: ok = read_ai_capture(ai_files(v), frames, t, why); break;
        case Logs::VideoImuCapture: ok = read_videoimucapture(v.parent_path() / "video_meta.pb3", frames, t, why); break;
        case Logs::OpenCameraSensors: ok = read_opencamera_sensors(v, ocs_dir(v), frames, t, why); break;
    }
    if (!ok) {
        out.notes.push_back(std::string(logs_app(logs)) + " logs beside the video not read: " + why);
        return false;
    }
    out = std::move(t);
    return true;
}

}  // namespace sfm
