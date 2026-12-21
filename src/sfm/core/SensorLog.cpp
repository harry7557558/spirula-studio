#include "sfm/core/SensorLog.h"

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace sfm {

namespace {

constexpr char kMagic[] = "spirula-sensors ";

struct Line {
    const char* p;
    const char* end;
    std::string word() {
        while (p < end && (*p == ' ' || *p == '\t')) p++;
        const char* s = p;
        while (p < end && *p != ' ' && *p != '\t') p++;
        return std::string(s, (size_t)(p - s));
    }
    std::string rest() {
        while (p < end && (*p == ' ' || *p == '\t')) p++;
        std::string r(p, (size_t)(end - p));
        while (!r.empty() && (r.back() == '\r' || r.back() == ' ')) r.pop_back();
        return r;
    }
    bool nums(double* out, int n) {
        for (int i = 0; i < n; i++) {
            while (p < end && (*p == ' ' || *p == '\t')) p++;
            if (p >= end) return false;
            char buf[64];
            const size_t len = std::min<size_t>(63, (size_t)(end - p));
            std::memcpy(buf, p, len);
            buf[len] = 0;
            char* stop = nullptr;
            out[i] = std::strtod(buf, &stop);
            if (stop == buf) return false;
            p += stop - buf;
        }
        return true;
    }
};

void put(std::string& o, const char* f, ...) {
    char b[512];
    va_list ap;
    va_start(ap, f);
    const int n = std::vsnprintf(b, sizeof b, f, ap);
    va_end(ap);
    if (n > 0) o.append(b, (size_t)std::min(n, (int)sizeof b - 1));
}

}  // namespace

bool sensor_log_detect(const uint8_t* head, size_t n) {
    const size_t m = sizeof kMagic - 1;
    return n >= m && std::memcmp(head, kMagic, m) == 0;
}

bool sensor_log_read(const char* text, size_t n, Telemetry& out,
                     std::vector<LensCalibration>* lenses, std::string& error) {
    out = Telemetry();
    out.carrier = TelemetryCarrier::SensorLog;
    if (lenses) lenses->clear();
    if (!sensor_log_detect((const uint8_t*)text, n)) {
        error = "not a sensor log";
        return false;
    }
    const char* p = text;
    const char* end = text + n;
    size_t line_no = 0;
    while (p < end) {
        const char* e = (const char*)std::memchr(p, '\n', (size_t)(end - p));
        if (!e) e = end;
        Line l{p, e};
        p = e + 1;
        line_no++;
        if (line_no == 1) continue;
        const std::string key = l.word();
        double v[16];
        bool ok = true;
        if (key.empty() || key[0] == '#') continue;
        if (key == "f") {
            ok = l.nums(v, 1);
            if (ok) out.frame_times.push_back(v[0]);
        } else if (key == "g" || key == "a") {
            ok = l.nums(v, 4);
            if (ok) (key == "g" ? out.gyro : out.accel).push_back({v[0], v[1], v[2], v[3]});
        } else if (key == "q") {
            ok = l.nums(v, 5);
            if (ok) out.orientation.push_back({v[0], v[1], v[2], v[3], v[4]});
        } else if (key == "o") {
            ok = l.nums(v, 4);
            if (ok) out.position.push_back({v[0], v[1], v[2], v[3]});
        } else if (key == "p") {
            ok = l.nums(v, 7);
            if (ok) {
                TelemetryGps g;
                g.t = v[0];
                g.unix_time = v[1];
                g.lat = v[2];
                g.lon = v[3];
                g.alt = v[4];
                g.has_alt = v[5] != 0;
                g.fix = v[6] != 0;
                out.gps.push_back(g);
            }
        } else if (key == "camera") {
            out.camera = l.rest();
        } else if (key == "fps") {
            ok = l.nums(v, 1);
            if (ok) out.video_fps = v[0];
        } else if (key == "duration") {
            ok = l.nums(v, 1);
            if (ok) out.video_duration = v[0];
        } else if (key == "unix_start") {
            ok = l.nums(v, 1);
            if (ok) out.video_unix_start = v[0];
        } else if (key == "attitude") {
            ok = l.nums(v, 1);
            if (ok) out.attitude_sense = v[0] > 0 ? 1 : v[0] < 0 ? -1 : 0;
        } else if (key == "up") {
            ok = l.nums(v, 3);
            if (ok) std::copy(v, v + 3, out.attitude_world_up);
        } else if (key == "note") {
            out.notes.push_back(l.rest());
        } else if (key == "lens") {
            LensCalibration c;
            double track = 0;
            ok = l.nums(&track, 1);
            const std::string form = l.word();
            ok = ok && (form == "opencv" || form == "theta") && l.nums(v, 16);
            if (ok && lenses) {
                c.track = (int)track;
                c.form = form == "opencv" ? LensForm::OpenCV : LensForm::ThetaPoly;
                c.width = (int)v[0];
                c.height = (int)v[1];
                c.fx = v[2], c.fy = v[3], c.cx = v[4], c.cy = v[5];
                for (int k = 0; k < 5; k++) c.k[k] = v[6 + k];
                c.p1 = v[11];
                c.p2 = v[12];
                for (int k = 0; k < 3; k++) c.den[k] = v[13 + k];
                c.lens = "stated";
                lenses->push_back(c);
            }
        }
        if (!ok) {
            error = "sensor log line " + std::to_string(line_no) + ": malformed '" + key + "' line";
            return false;
        }
    }
    return true;
}

std::string sensor_log_text(const Telemetry& t, const std::vector<LensCalibration>& lenses) {
    std::string o = "spirula-sensors 1\n";
    o.reserve(64 * (t.frame_times.size() + t.gyro.size() + t.accel.size() + t.orientation.size() +
                    t.position.size()) +
              1024);
    if (!t.camera.empty()) o += "camera " + t.camera + "\n";
    if (t.video_fps > 0) put(o, "fps %.9g\n", t.video_fps);
    if (t.video_duration > 0) put(o, "duration %.9g\n", t.video_duration);
    if (t.video_unix_start > 0) put(o, "unix_start %.6f\n", t.video_unix_start);
    for (const std::string& n : t.notes) o += "note " + n + "\n";
    if (t.attitude_sense != 0) put(o, "attitude %d\n", t.attitude_sense);
    const double* up = t.attitude_world_up;
    if (up[0] != 0 || up[1] != 0 || up[2] != 0) put(o, "up %.9g %.9g %.9g\n", up[0], up[1], up[2]);
    for (const LensCalibration& c : lenses)
        put(o, "lens %d %s %d %d %.12g %.12g %.12g %.12g %.12g %.12g %.12g %.12g %.12g %.12g %.12g %.12g %.12g %.12g\n",
            c.track, c.form == LensForm::OpenCV ? "opencv" : "theta", c.width, c.height, c.fx, c.fy, c.cx, c.cy,
            c.k[0], c.k[1], c.k[2], c.k[3], c.k[4], c.p1, c.p2, c.den[0], c.den[1], c.den[2]);
    for (double f : t.frame_times) put(o, "f %.9f\n", f);
    for (const TelemetryVec& v : t.gyro) put(o, "g %.6f %.7g %.7g %.7g\n", v.t, v.x, v.y, v.z);
    for (const TelemetryVec& v : t.accel) put(o, "a %.6f %.7g %.7g %.7g\n", v.t, v.x, v.y, v.z);
    for (const TelemetryQuat& q : t.orientation) put(o, "q %.6f %.7g %.7g %.7g %.7g\n", q.t, q.w, q.x, q.y, q.z);
    for (const TelemetryVec& v : t.position) put(o, "o %.6f %.4f %.4f %.4f\n", v.t, v.x, v.y, v.z);
    for (const TelemetryGps& g : t.gps)
        put(o, "p %.6f %.6f %.9f %.9f %.4f %d %d\n", g.t, g.unix_time, g.lat, g.lon, g.alt, g.has_alt ? 1 : 0,
            g.fix ? 1 : 0);
    return o;
}

}  // namespace sfm
