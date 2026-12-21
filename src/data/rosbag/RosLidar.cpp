#include "data/rosbag/RosLidar.h"

#include "data/rosbag/RosReader.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace spirula::rosbag {

namespace {

constexpr double kPi = 3.14159265358979323846;

bool livox_type(const std::string& t) {
    return t == "livox_ros_driver/msg/CustomMsg" || t == "livox_ros_driver2/msg/CustomMsg";
}

template <class T> T rd(const uint8_t* p, bool big) {
    uint8_t b[sizeof(T)];
    if (big)
        for (size_t i = 0; i < sizeof(T); i++) b[i] = p[sizeof(T) - 1 - i];
    else
        std::memcpy(b, p, sizeof(T));
    T v;
    std::memcpy(&v, b, sizeof(T));
    return v;
}

// A PointField's value as a double, whatever it is stored as.
double field_value(const uint8_t* p, int datatype, bool big) {
    switch (datatype) {
        case 1: return (double)(int8_t)p[0];
        case 2: return (double)p[0];
        case 3: return (double)rd<int16_t>(p, big);
        case 4: return (double)rd<uint16_t>(p, big);
        case 5: return (double)rd<int32_t>(p, big);
        case 6: return (double)rd<uint32_t>(p, big);
        case 7: return (double)rd<float>(p, big);
        case 8: return rd<double>(p, big);
    }
    return 0.0;
}

int field_size(int datatype) {
    static const int kSize[9] = {0, 1, 1, 2, 2, 4, 4, 4, 8};
    return datatype >= 1 && datatype <= 8 ? kSize[datatype] : 0;
}

struct Field {
    int offset = -1, type = 0;
    bool has() const { return offset >= 0; }
};

std::string lower(std::string s) {
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

bool one_of(const std::string& s, std::initializer_list<const char*> names) {
    for (const char* n : names)
        if (s == n) return true;
    return false;
}

bool livox_head(MsgReader& r, Header& h, uint32_t& count) {
    r.header(h);
    r.align(8);
    r.bytes(8);   // timebase: the header stamp is the same instant
    r.u32();      // point_num
    r.u8();       // lidar_id
    r.bytes(3);
    count = r.u32();
    return r.ok();
}

bool decode_livox(const Connection& c, const uint8_t* data, size_t n, LidarSweep& out) {
    MsgReader r(c, data, n);
    uint32_t count = 0;
    if (!livox_head(r, out.header, count)) return false;
    // offset_time, x y z, reflectivity, tag, line: 19 bytes, padded to 20 in CDR.
    const size_t stride = r.cdr() ? 20 : 19;
    const size_t need = count ? (size_t)(count - 1) * stride + 19 : 0;
    if (r.left() < need) return false;
    const uint8_t* p = r.bytes((uint32_t)need);
    if (count && !p) return false;
    const bool big = r.big();
    out.declared = count;
    out.points.clear();
    out.points.reserve(count);
    uint32_t t_lo = UINT32_MAX, t_hi = 0;
    for (uint32_t i = 0; i < count; i++, p += stride) {
        LidarPoint q;
        const uint32_t off = rd<uint32_t>(p, big);
        q.x = rd<float>(p + 4, big);
        q.y = rd<float>(p + 8, big);
        q.z = rd<float>(p + 12, big);
        q.intensity = (float)p[16];
        q.tag = p[17];
        q.line = p[18];
        if (!std::isfinite(q.x) || !std::isfinite(q.y) || !std::isfinite(q.z)) continue;
        if (q.x == 0 && q.y == 0 && q.z == 0) continue;
        // Second and later returns of one pulse are the weak ones.
        if ((q.tag & 0x30) != 0x00 && (q.tag & 0x30) != 0x10) continue;
        q.t = (float)(off * 1e-9);
        t_lo = std::min(t_lo, off);
        t_hi = std::max(t_hi, off);
        out.points.push_back(q);
    }
    out.timed = t_hi > t_lo;
    if (out.points.empty()) t_lo = t_hi = 0;
    out.lead = t_lo * 1e-9;
    out.span = (t_hi - t_lo) * 1e-9;
    for (LidarPoint& q : out.points) q.t -= (float)out.lead;
    return true;
}

struct CloudHead {
    Header header;
    uint32_t height = 0, width = 0, step = 0, row_step = 0, bytes = 0;
    bool big = false;
    const uint8_t* data = nullptr;
    Field x, y, z, intensity, ring, time;
    std::string fields;
};

bool cloud_head(MsgReader& r, CloudHead& h) {
    r.header(h.header);
    h.height = r.u32();
    h.width = r.u32();
    const uint32_t nf = r.u32();
    if (!r.ok() || nf > 256) return false;
    for (uint32_t i = 0; i < nf && r.ok(); i++) {
        const std::string raw = r.str();
        Field f;
        f.offset = (int)r.u32();
        f.type = r.u8();
        r.u32();   // count
        if (!field_size(f.type)) continue;
        h.fields += (h.fields.empty() ? "" : " ") + raw;
        const std::string name = lower(raw);
        if (name == "x") h.x = f;
        else if (name == "y") h.y = f;
        else if (name == "z") h.z = f;
        else if (one_of(name, {"intensity", "reflectivity", "i", "signal", "reflectance"})) {
            if (!h.intensity.has() || name == "intensity") h.intensity = f;
        } else if (one_of(name, {"ring", "line", "channel", "laser_id", "scan_id"})) h.ring = f;
        else if (one_of(name, {"t", "time", "timestamp", "time_stamp", "offset_time", "timeoffset",
                               "time_offset", "point_time_offset", "ts", "dt"}))
            h.time = f;
    }
    h.big = r.u8() != 0;
    h.step = r.u32();
    h.row_step = r.u32();
    h.bytes = r.u32();
    if (!r.ok() || r.left() < h.bytes) return false;
    h.data = r.bytes(h.bytes);
    return r.ok() && h.x.has() && h.y.has() && h.z.has() && h.step > 0;
}

// The largest unit a raw span reads as no longer than a sweep in.
double unit_for(double raw_span, double period_s) {
    const double most = 1.5 * std::max(period_s, 0.02);
    for (double u : {1.0, 1e-3, 1e-6, 1e-9})
        if (raw_span * u <= most) return u;
    return 0.0;
}

bool decode_cloud(const Connection& c, const uint8_t* data, size_t n, double period_s,
                  LidarLayout& layout, LidarSweep& out) {
    MsgReader r(c, data, n);
    CloudHead h;
    if (!cloud_head(r, h)) return false;
    out.header = h.header;
    const uint64_t row_bytes = (uint64_t)h.width * h.step;
    if (row_bytes > h.row_step || (uint64_t)h.height * h.row_step > h.bytes) return false;
    const uint64_t count = (uint64_t)h.height * h.width;
    out.declared = (uint32_t)count;
    out.points.clear();
    out.points.reserve((size_t)count);
    auto fits = [&](const Field& f) {
        return f.has() && (uint64_t)f.offset + field_size(f.type) <= h.step;
    };
    if (!fits(h.x) || !fits(h.y) || !fits(h.z)) return false;
    const bool has_i = fits(h.intensity), has_ring = fits(h.ring);
    const bool has_time = fits(h.time) && !(layout.settled && layout.time_unit == 0);
    if (layout.fields.empty()) layout.fields = h.fields;

    std::vector<double> raw_t;
    if (has_time) raw_t.reserve((size_t)count);
    double t_lo = 1e300, t_hi = -1e300;
    const bool xyz_f32 = h.x.type == 7 && h.y.type == 7 && h.z.type == 7 && !h.big;
    for (uint64_t i = 0; i < count; i++) {
        const uint8_t* p = h.data + (i / h.width) * h.row_step + (i % h.width) * h.step;
        LidarPoint q;
        if (xyz_f32) {
            std::memcpy(&q.x, p + h.x.offset, 4);
            std::memcpy(&q.y, p + h.y.offset, 4);
            std::memcpy(&q.z, p + h.z.offset, 4);
        } else {
            q.x = (float)field_value(p + h.x.offset, h.x.type, h.big);
            q.y = (float)field_value(p + h.y.offset, h.y.type, h.big);
            q.z = (float)field_value(p + h.z.offset, h.z.type, h.big);
        }
        if (!std::isfinite(q.x) || !std::isfinite(q.y) || !std::isfinite(q.z)) continue;
        if (q.x == 0 && q.y == 0 && q.z == 0) continue;
        if (has_i) q.intensity = (float)field_value(p + h.intensity.offset, h.intensity.type, h.big);
        if (has_ring) q.line = (uint8_t)std::min(255.0, std::max(0.0, field_value(p + h.ring.offset, h.ring.type, h.big)));
        // An organized cloud's column is its place in the turn.
        if (!has_time && h.height > 1) q.t = (float)((double)(i % h.width) / h.width);
        if (has_time) {
            const double t = field_value(p + h.time.offset, h.time.type, h.big);
            raw_t.push_back(t);
            t_lo = std::min(t_lo, t);
            t_hi = std::max(t_hi, t);
        }
        out.points.push_back(q);
    }

    if (has_time && !layout.settled && !out.points.empty()) {
        const double span = t_hi - t_lo;
        if (span > 0) {
            layout.time_unit = unit_for(span, period_s);
            const double stamp = h.header.stamp_ns * 1e-9;
            // A clock reading: on the header's clock, or too large for an offset.
            layout.time_absolute = std::fabs(t_lo * layout.time_unit - stamp) < 5.0 ||
                                   std::fabs(t_lo * layout.time_unit) > 1e5;
            layout.settled = true;
        } else if (++layout.spans >= 5) {
            layout.settled = true;   // a field nobody filled in
        }
    } else if (!has_time) {
        layout.settled = true;
    }

    out.timed = has_time && layout.settled && layout.time_unit > 0 && t_hi > t_lo;
    if (out.timed) {
        const double u = layout.time_unit;
        const double stamp = h.header.stamp_ns * 1e-9;
        out.span = (t_hi - t_lo) * u;
        out.lead = layout.time_absolute ? t_lo * u - stamp : t_lo * u;
        if (std::fabs(out.lead) > 5.0) out.lead = 0;   // another epoch than the header's
        for (size_t i = 0; i < out.points.size(); i++)
            out.points[i].t = (float)((raw_t[i] - t_lo) * u);
        return true;
    }
    // No times: a spinning sensor sweeps its azimuth once a period.
    out.lead = 0;
    out.span = out.points.empty() ? 0.0 : period_s;
    if (h.height > 1) {
        for (LidarPoint& q : out.points) q.t *= (float)period_s;
        return true;
    }
    if (out.points.size() < 16) return true;
    // Which way it turns, by the steps between neighbours that are one firing apart.
    double turn = 0;
    for (size_t i = 1; i < out.points.size(); i++) {
        const LidarPoint& a = out.points[i - 1];
        const LidarPoint& b = out.points[i];
        double d = std::atan2(b.y, b.x) - std::atan2(a.y, a.x);
        if (d > kPi) d -= 2 * kPi;
        if (d < -kPi) d += 2 * kPi;
        if (std::fabs(d) < 0.1) turn += d;
    }
    const double dir = turn >= 0 ? 1.0 : -1.0;
    const double az0 = std::atan2(out.points[0].y, out.points[0].x);
    for (LidarPoint& q : out.points) {
        double a = (std::atan2(q.y, q.x) - az0) * dir;
        a -= 2 * kPi * std::floor(a / (2 * kPi));
        q.t = (float)(a / (2 * kPi) * period_s);
    }
    return true;
}

}  // namespace

bool lidar_type(const std::string& type) {
    return livox_type(type) || type == "sensor_msgs/msg/PointCloud2";
}

bool decode_lidar(const Connection& c, const uint8_t* data, size_t n, double period_s,
                  LidarLayout& layout, LidarSweep& out) {
    out = LidarSweep();
    if (livox_type(c.type)) {
        layout.settled = true;
        if (layout.fields.empty()) layout.fields = "x y z reflectivity tag line offset_time";
        layout.time_unit = 1e-9;
        return decode_livox(c, data, n, out);
    }
    if (c.type == "sensor_msgs/msg/PointCloud2") return decode_cloud(c, data, n, period_s, layout, out);
    return false;
}

bool decode_lidar_head(const Connection& c, const uint8_t* data, size_t n, Header& h,
                       uint32_t& points) {
    MsgReader r(c, data, n);
    if (livox_type(c.type)) return livox_head(r, h, points);
    if (c.type != "sensor_msgs/msg/PointCloud2") return false;
    r.header(h);
    const uint32_t height = r.u32(), width = r.u32();
    points = height * width;
    return r.ok();
}

}  // namespace spirula::rosbag
