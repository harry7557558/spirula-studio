// rosbag_test -- data/rosbag/ on bags written here, whose every stamp is known:
// a ROS 1 bag and an MCAP of the same recording (two cameras, an IMU in g,
// CameraInfo), with a duplicated message, a stamp an hour off, a frame the
// right camera takes a sensor frame late, and files that are not bags.
//
// SS_TEST_ROSBAG_DIR, when set, also reads every MCAP conformance file under
// it (fixtures/mcap_conformance/<case>/<variant>.mcap) and checks each message
// count against the .json beside it.

#include "data/rosbag/BagScan.h"
#include "data/rosbag/Decompress.h"
#include "data/rosbag/RosBag.h"
#include "data/rosbag/RosImage.h"
#include "data/rosbag/RosLidar.h"
#include "core/Env.h"
#include "external/zstd/zstd.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
namespace rb = spirula::rosbag;

namespace {

int g_failures = 0;

void check(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) g_failures++;
}

using Bytes = std::vector<uint8_t>;

void le32(Bytes& b, uint32_t v) {
    for (int i = 0; i < 4; i++) b.push_back((uint8_t)(v >> (8 * i)));
}
void le64(Bytes& b, uint64_t v) {
    for (int i = 0; i < 8; i++) b.push_back((uint8_t)(v >> (8 * i)));
}
void f64(Bytes& b, double d) {
    uint64_t u;
    std::memcpy(&u, &d, 8);
    le64(b, u);
}
void str32(Bytes& b, const std::string& s) {
    le32(b, (uint32_t)s.size());
    b.insert(b.end(), s.begin(), s.end());
}

// ROS 1 serialization: little-endian, packed, a Header with its seq.
void ros1_header(Bytes& b, uint32_t seq, int64_t ns, const std::string& frame) {
    le32(b, seq);
    le32(b, (uint32_t)(ns / 1000000000));
    le32(b, (uint32_t)(ns % 1000000000));
    str32(b, frame);
}

Bytes mono8_image(uint32_t seq, int64_t ns, const std::string& frame, int w, int h, uint8_t fill) {
    Bytes b;
    ros1_header(b, seq, ns, frame);
    le32(b, (uint32_t)h);
    le32(b, (uint32_t)w);
    str32(b, "mono8");
    b.push_back(0);
    le32(b, (uint32_t)w);
    le32(b, (uint32_t)(w * h));
    for (int i = 0; i < w * h; i++) b.push_back((uint8_t)(fill + i % 7));
    return b;
}

Bytes imu_msg(uint32_t seq, int64_t ns, double t) {
    Bytes b;
    ros1_header(b, seq, ns, "imu");
    for (double v : {0.0, 0.0, 0.0, 1.0}) f64(b, v);
    for (int i = 0; i < 9; i++) f64(b, -1.0);   // no orientation
    for (double v : {0.1 * std::sin(t), 0.2, 0.0}) f64(b, v);
    for (int i = 0; i < 9; i++) f64(b, 0.0);
    for (double v : {0.0, 0.0, 1.0}) f64(b, v);   // in g: a driver that publishes g
    for (int i = 0; i < 9; i++) f64(b, 0.0);
    return b;
}

Bytes camera_info(uint32_t seq, int64_t ns, const std::string& frame, int w, int h) {
    Bytes b;
    ros1_header(b, seq, ns, frame);
    le32(b, (uint32_t)h);
    le32(b, (uint32_t)w);
    str32(b, "plumb_bob");
    le32(b, 5);
    for (double v : {-0.1, 0.01, 0.001, -0.002, 0.0}) f64(b, v);
    for (double v : {100.0, 0.0, 31.5, 0.0, 101.0, 23.5, 0.0, 0.0, 1.0}) f64(b, v);
    for (double v : {1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0}) f64(b, v);
    for (double v : {100.0, 0.0, 31.5, 0.0, 0.0, 101.0, 23.5, 0.0, 0.0, 0.0, 1.0, 0.0}) f64(b, v);
    le32(b, 0);
    le32(b, 0);
    for (int i = 0; i < 4; i++) le32(b, 0);
    b.push_back(0);
    return b;
}

struct Msg {
    std::string topic;
    int64_t log_ns;
    Bytes data;
};

struct Recording {
    std::map<std::string, std::string> types;
    std::vector<Msg> msgs;   // in record order
    int64_t t0 = 1700000000LL * 1000000000LL;
};

// 4 s: cameras at 10 Hz, the right one 3 ms after the left except once, a
// sensor frame (33 ms) late; an IMU at 200 Hz in g; one IMU message recorded
// twice; one left stamp a stray an hour off.
Recording make_recording() {
    Recording r;
    r.types = {{"/cam/left/image_raw", "sensor_msgs/Image"},
               {"/cam/right/image_raw", "sensor_msgs/Image"},
               {"/cam/left/camera_info", "sensor_msgs/CameraInfo"},
               {"/imu", "sensor_msgs/Imu"}};
    struct Ev {
        int64_t log;
        Msg m;
    };
    std::vector<Ev> ev;
    for (int i = 0; i < 800; i++) {
        const int64_t ns = r.t0 + (int64_t)i * 5000000;
        ev.push_back({ns + 1000000, {"/imu", 0, imu_msg((uint32_t)i, ns, i * 0.005)}});
        if (i == 400) ev.push_back({ns + 1500000, {"/imu", 0, imu_msg((uint32_t)i, ns, i * 0.005)}});
    }
    for (int i = 0; i < 40; i++) {
        const int64_t ns = r.t0 + (int64_t)i * 100000000;
        const int64_t stamp = i == 20 ? ns + 3600LL * 1000000000LL : ns;
        ev.push_back({ns + 20000000, {"/cam/left/image_raw", 0, mono8_image((uint32_t)i, stamp, "left", 64, 48, 10)}});
        ev.push_back({ns + 20000001, {"/cam/left/camera_info", 0, camera_info((uint32_t)i, stamp, "left", 64, 48)}});
        const int64_t right = ns + (i == 30 ? 36333333 : 3000000);
        ev.push_back({ns + 23000000, {"/cam/right/image_raw", 0, mono8_image((uint32_t)i, right, "right", 64, 48, 90)}});
    }
    std::stable_sort(ev.begin(), ev.end(), [](const Ev& a, const Ev& b) { return a.log < b.log; });
    for (Ev& e : ev) {
        e.m.log_ns = e.log;
        r.msgs.push_back(std::move(e.m));
    }
    return r;
}

// ---------------------------------------------------------------------------
// ROS 1 bag v2.0, one uncompressed chunk per `per_chunk` messages, indexed.
// ---------------------------------------------------------------------------

void field(Bytes& h, const std::string& name, const Bytes& value) {
    le32(h, (uint32_t)(name.size() + 1 + value.size()));
    h.insert(h.end(), name.begin(), name.end());
    h.push_back('=');
    h.insert(h.end(), value.begin(), value.end());
}
Bytes u8v(uint8_t v) { return {v}; }
Bytes u32v(uint32_t v) {
    Bytes b;
    le32(b, v);
    return b;
}
Bytes u64v(uint64_t v) {
    Bytes b;
    le64(b, v);
    return b;
}
Bytes timev(int64_t ns) {
    Bytes b;
    le32(b, (uint32_t)(ns / 1000000000));
    le32(b, (uint32_t)(ns % 1000000000));
    return b;
}
Bytes strv(const std::string& s) { return Bytes(s.begin(), s.end()); }
void record(Bytes& out, const Bytes& header, const Bytes& data) {
    le32(out, (uint32_t)header.size());
    out.insert(out.end(), header.begin(), header.end());
    le32(out, (uint32_t)data.size());
    out.insert(out.end(), data.begin(), data.end());
}

std::string write_ros1(const Recording& r, const fs::path& path, size_t per_chunk) {
    std::map<std::string, uint32_t> conn_of;
    std::vector<std::string> topics;
    for (const Msg& m : r.msgs)
        if (!conn_of.count(m.topic)) {
            conn_of[m.topic] = (uint32_t)topics.size();
            topics.push_back(m.topic);
        }
    auto conn_record = [&](Bytes& out, uint32_t c) {
        Bytes h, d;
        field(h, "op", u8v(7));
        field(h, "conn", u32v(c));
        field(h, "topic", strv(topics[c]));
        field(d, "topic", strv(topics[c]));
        field(d, "type", strv(r.types.at(topics[c])));
        field(d, "md5sum", strv("*"));
        field(d, "message_definition", strv(""));
        record(out, h, d);
    };
    Bytes file = strv("#ROSBAG V2.0\n");
    const size_t header_at = file.size();
    Bytes placeholder(4096, ' ');
    {
        Bytes h;
        field(h, "op", u8v(3));
        field(h, "index_pos", u64v(0));
        field(h, "conn_count", u32v(0));
        field(h, "chunk_count", u32v(0));
        record(file, h, Bytes(4096 - 4 - h.size() - 4, ' '));
    }
    struct ChunkInfo {
        uint64_t pos;
        int64_t start, end;
        std::map<uint32_t, uint32_t> counts;
    };
    std::vector<ChunkInfo> chunks;
    for (size_t at = 0; at < r.msgs.size(); at += per_chunk) {
        Bytes body;
        ChunkInfo ci{file.size(), INT64_MAX, INT64_MIN, {}};
        std::map<uint32_t, std::vector<std::pair<int64_t, uint32_t>>> index;
        std::vector<bool> said(topics.size(), false);
        for (size_t k = at; k < std::min(r.msgs.size(), at + per_chunk); k++) {
            const Msg& m = r.msgs[k];
            const uint32_t c = conn_of[m.topic];
            if (!said[c]) {
                conn_record(body, c);
                said[c] = true;
            }
            index[c].push_back({m.log_ns, (uint32_t)body.size()});
            Bytes h;
            field(h, "op", u8v(2));
            field(h, "conn", u32v(c));
            field(h, "time", timev(m.log_ns));
            record(body, h, m.data);
            ci.start = std::min(ci.start, m.log_ns);
            ci.end = std::max(ci.end, m.log_ns);
            ci.counts[c]++;
        }
        Bytes h;
        field(h, "op", u8v(5));
        field(h, "compression", strv("none"));
        field(h, "size", u32v((uint32_t)body.size()));
        record(file, h, body);
        for (auto& [c, entries] : index) {
            Bytes ih, id;
            field(ih, "op", u8v(4));
            field(ih, "ver", u32v(1));
            field(ih, "conn", u32v(c));
            field(ih, "count", u32v((uint32_t)entries.size()));
            for (auto& [t, off] : entries) {
                const Bytes tv = timev(t);
                id.insert(id.end(), tv.begin(), tv.end());
                le32(id, off);
            }
            record(file, ih, id);
        }
        chunks.push_back(ci);
    }
    const uint64_t index_pos = file.size();
    for (uint32_t c = 0; c < topics.size(); c++) conn_record(file, c);
    for (const ChunkInfo& ci : chunks) {
        Bytes h, d;
        field(h, "op", u8v(6));
        field(h, "ver", u32v(1));
        field(h, "chunk_pos", u64v(ci.pos));
        field(h, "start_time", timev(ci.start));
        field(h, "end_time", timev(ci.end));
        field(h, "count", u32v((uint32_t)ci.counts.size()));
        for (auto& [c, n] : ci.counts) {
            le32(d, c);
            le32(d, n);
        }
        record(file, h, d);
    }
    // The bag header again, now that the index is known, in the same 4096 bytes.
    Bytes fixed;
    {
        Bytes h;
        field(h, "op", u8v(3));
        field(h, "index_pos", u64v(index_pos));
        field(h, "conn_count", u32v((uint32_t)topics.size()));
        field(h, "chunk_count", u32v((uint32_t)chunks.size()));
        record(fixed, h, Bytes(4096 - 4 - h.size() - 4, ' '));
    }
    std::copy(fixed.begin(), fixed.end(), file.begin() + (long)header_at);
    std::ofstream(path, std::ios::binary).write((const char*)file.data(), (std::streamsize)file.size());
    return path.string();
}

// ---------------------------------------------------------------------------
// MCAP with one zstd chunk and no summary: the reader walks the data section.
// The messages are CDR, as rosbag2 writes them.
// ---------------------------------------------------------------------------

// The same message, CDR little-endian: an encapsulation header, then 4-byte
// alignment for the 32-bit fields and 8-byte for the doubles, measured after it.
struct Cdr {
    Bytes b{0, 1, 0, 0};
    void align(size_t n) {
        while ((b.size() - 4) % n) b.push_back(0);
    }
    void u32(uint32_t v) {
        align(4);
        le32(b, v);
    }
    void d(double v) {
        align(8);
        f64(b, v);
    }
    void s(const std::string& v) {
        u32((uint32_t)v.size() + 1);
        b.insert(b.end(), v.begin(), v.end());
        b.push_back(0);
    }
    void header(int64_t ns, const std::string& frame) {
        u32((uint32_t)(ns / 1000000000));
        u32((uint32_t)(ns % 1000000000));
        s(frame);
    }
};

Bytes cdr_of(const std::string& type, const Bytes& ros1) {
    // Re-read the ROS 1 message's fields in order and write them as CDR.
    size_t at = 0;
    auto u32 = [&] {
        uint32_t v = 0;
        for (int i = 0; i < 4; i++) v |= (uint32_t)ros1[at++] << (8 * i);
        return v;
    };
    auto dbl = [&] {
        double v;
        std::memcpy(&v, &ros1[at], 8);
        at += 8;
        return v;
    };
    auto str = [&] {
        const uint32_t n = u32();
        std::string s(ros1.begin() + (long)at, ros1.begin() + (long)(at + n));
        at += n;
        return s;
    };
    Cdr c;
    u32();   // seq: ROS 2 has none
    const uint32_t sec = u32(), nsec = u32();
    c.header((int64_t)sec * 1000000000 + nsec, str());
    if (type == "sensor_msgs/msg/Image") {
        c.u32(u32());
        c.u32(u32());
        c.s(str());
        c.b.push_back(ros1[at++]);
        c.u32(u32());
        const uint32_t n = u32();
        c.u32(n);
        c.b.insert(c.b.end(), ros1.begin() + (long)at, ros1.begin() + (long)(at + n));
    } else if (type == "sensor_msgs/msg/Imu") {
        for (int i = 0; i < 4 + 9 + 3 + 9 + 3 + 9; i++) c.d(dbl());
    } else {
        c.u32(u32());
        c.u32(u32());
        c.s(str());
        const uint32_t nd = u32();
        c.u32(nd);
        for (uint32_t i = 0; i < nd; i++) c.d(dbl());
        for (int i = 0; i < 9 + 9 + 12; i++) c.d(dbl());
        c.u32(u32());
        c.u32(u32());
        for (int i = 0; i < 4; i++) c.u32(u32());
        c.b.push_back(ros1[at++]);
    }
    return c.b;
}

void mcap_record(Bytes& out, uint8_t op, const Bytes& body) {
    out.push_back(op);
    le64(out, body.size());
    out.insert(out.end(), body.begin(), body.end());
}
void mcap_str(Bytes& b, const std::string& s) {
    le32(b, (uint32_t)s.size());
    b.insert(b.end(), s.begin(), s.end());
}

std::string write_mcap(const Recording& r, const fs::path& path) {
    static const char kMagic[] = "\x89MCAP0\r\n";
    Bytes file(kMagic, kMagic + 8);
    Bytes header;
    mcap_str(header, "ros2");
    mcap_str(header, "rosbag_test");
    mcap_record(file, 0x01, header);
    std::map<std::string, uint16_t> chan;
    Bytes records;
    for (const Msg& m : r.msgs) {
        std::string type = r.types.at(m.topic);
        type.insert(type.find('/'), "/msg");
        if (!chan.count(m.topic)) {
            const uint16_t id = (uint16_t)(chan.size() + 1);
            chan[m.topic] = id;
            Bytes schema;
            schema.push_back((uint8_t)id);
            schema.push_back(0);
            mcap_str(schema, type);
            mcap_str(schema, "ros2msg");
            le32(schema, 0);
            mcap_record(records, 0x03, schema);
            Bytes ch;
            ch.push_back((uint8_t)id);
            ch.push_back(0);
            ch.push_back((uint8_t)id);
            ch.push_back(0);
            mcap_str(ch, m.topic);
            mcap_str(ch, "cdr");
            le32(ch, 0);
            mcap_record(records, 0x04, ch);
        }
        Bytes msg;
        msg.push_back((uint8_t)chan[m.topic]);
        msg.push_back(0);
        le32(msg, 0);
        le64(msg, (uint64_t)m.log_ns);
        le64(msg, (uint64_t)m.log_ns);
        const Bytes cdr = cdr_of(type, m.data);
        msg.insert(msg.end(), cdr.begin(), cdr.end());
        mcap_record(records, 0x05, msg);
    }
    Bytes packed(ZSTD_compressBound(records.size()));
    packed.resize(ZSTD_compress(packed.data(), packed.size(), records.data(), records.size(), 3));
    Bytes chunk;
    le64(chunk, (uint64_t)r.msgs.front().log_ns);
    le64(chunk, (uint64_t)r.msgs.back().log_ns);
    le64(chunk, records.size());
    le32(chunk, 0);
    mcap_str(chunk, "zstd");
    le64(chunk, packed.size());
    chunk.insert(chunk.end(), packed.begin(), packed.end());
    mcap_record(file, 0x06, chunk);
    Bytes end;
    le32(end, 0);
    mcap_record(file, 0x0F, end);
    Bytes footer;
    le64(footer, 0);
    le64(footer, 0);
    le32(footer, 0);
    mcap_record(file, 0x02, footer);
    file.insert(file.end(), kMagic, kMagic + 8);
    std::ofstream(path, std::ios::binary).write((const char*)file.data(), (std::streamsize)file.size());
    return path.string();
}

// ---------------------------------------------------------------------------

void check_scan(const std::string& label, const std::string& path, size_t expect_msgs) {
    rb::Bag bag;
    std::string err;
    check(rb::Bag::probe(path), label + ": probed as a bag");
    if (!bag.open(path, err)) {
        check(false, label + ": open: " + err);
        return;
    }
    size_t n = 0;
    std::vector<bool> all(bag.connections().size(), true);
    check(bag.read(all, [&](const rb::Message&) { return ++n, true; }, err), label + ": read");
    check(n == expect_msgs, label + ": every message read (" + std::to_string(n) + ")");
    rb::BagScan s;
    if (!rb::scan_bag(bag, s, err)) {
        check(false, label + ": scan: " + err);
        return;
    }
    const int left = s.topic("/cam/left/image_raw"), right = s.topic("/cam/right/image_raw");
    const int imu = s.topic("/imu");
    check(left >= 0 && right >= 0 && imu >= 0, label + ": topics found");
    if (left < 0 || right < 0 || imu < 0) return;
    const rb::TopicScan& L = s.topics[(size_t)left];
    const rb::TopicScan& R = s.topics[(size_t)right];
    const rb::TopicScan& I = s.topics[(size_t)imu];
    check(L.role == rb::Role::Camera && I.role == rb::Role::Imu, label + ": roles");
    check(L.width == 64 && L.height == 48 && L.encoding == "mono8", label + ": picture size");
    check(std::fabs(L.timing.rate_hz - 10.0) < 0.05, label + ": camera rate");
    check(I.imu.size() == 800 && I.timing.duplicates == 1, label + ": repeated IMU message dropped");
    check(I.imu_in_g && std::fabs(I.imu[0].accel[2] - 9.80665f) < 1e-3f, label + ": accelerometer in g scaled");
    check(L.timing.strays == 1, label + ": the stray stamp found");
    check(L.stamps.size() == 40 && std::llabs(L.stamps[20] - (L.stamps[19] + 100000000)) < 2000000,
          label + ": the stray put back on its record time");
    check(L.sync_group >= 0 && L.sync_group == R.sync_group, label + ": left and right are one rig");
    int64_t off = 0;
    const std::vector<int64_t> m = rb::rig_match(L, R, off);
    size_t paired = 0;
    for (int64_t v : m) paired += v >= 0;
    check(paired == 39 && m[30] < 0 && std::llabs(off - 3000000) < 100000,
          label + ": the late frame is not paired; the offset is 3 ms");
    check(L.calib.valid && L.calib.model == "OPENCV", label + ": CameraInfo read (" + L.calib.model + ")");
    check(L.calib.params.size() >= 4 && std::fabs(L.calib.params[2] - 32.0) < 1e-9 &&
              std::fabs(L.calib.params[3] - 24.0) < 1e-9,
          label + ": principal point moved to COLMAP's pixel corners");
    check(!R.calib.valid, label + ": no calibration borrowed for the right camera");
    const sfm::Telemetry t = rb::bag_telemetry(s, left, imu, -1);
    check(t.frame_times.size() == 40 && std::fabs(t.frame_times[39] - 3.9) < 1e-6, label + ": frame times");
    check(!t.gyro.empty() && std::fabs(t.gyro.front().t) < 0.01 && std::fabs(t.video_fps - 10.0) < 0.05,
          label + ": IMU on the camera's clock");
    std::vector<uint8_t> bytes;
    rb::Rgb8 rgb;
    check(L.refs.size() == 40 && bag.fetch(L.refs[5], bytes, err) &&
              rb::decode_rgb8(bag.connections()[L.conn], bytes.data(), bytes.size(), rgb, nullptr, err) &&
              rgb.width == 64 && rgb.rgb.size() == 64 * 48 * 3 && rgb.rgb[0] == 10,
          label + ": a frame fetched again and decoded");
    if (L.refs.size() == 40) {
        const auto expected = bytes;
        rb::FetchCache cache(16 << 20);
        check(bag.fetch(L.refs[5], bytes, err, &cache) && bytes == expected &&
                  bag.fetch(L.refs[6], bytes, err, &cache) &&
                  bag.fetch(L.refs[5], bytes, err, &cache) && bytes == expected,
              label + ": indexed extraction reuses a chunk without changing frame bytes");
    }
}

void check_not_bags(const fs::path& dir) {
    const fs::path text = dir / "not_a_bag.bag";
    std::ofstream(text) << "hello";
    rb::Bag bag;
    std::string err;
    check(!rb::Bag::probe(text.string()) && !bag.open(text.string(), err) && !err.empty(),
          "a text file is not a bag");
    const fs::path cut = dir / "cut.bag";
    {
        std::ifstream in((dir / "rec.bag").string(), std::ios::binary);
        std::string head(6000, '\0');
        in.read(&head[0], (std::streamsize)head.size());
        std::ofstream(cut, std::ios::binary).write(head.data(), (std::streamsize)in.gcount());
    }
    // Cut short: the index is gone; whatever opens must not read past the end.
    rb::Bag c;
    if (c.open(cut.string(), err)) {
        std::vector<bool> all(c.connections().size(), true);
        size_t n = 0;
        c.read(all, [&](const rb::Message&) { return ++n, true; }, err);
        check(n < 100, "a bag cut short reads only what is there");
    } else {
        check(!err.empty(), "a bag cut short says why it cannot open");
    }
}

void check_codecs() {
    const std::string text = "spirula rosbag codec check, repeated repeated repeated repeated";
    Bytes packed(ZSTD_compressBound(text.size()));
    packed.resize(ZSTD_compress(packed.data(), packed.size(), text.data(), text.size(), 5));
    std::vector<uint8_t> out;
    std::string err;
    check(rb::decompress("zstd", packed.data(), packed.size(), out, text.size(), err) &&
              std::string(out.begin(), out.end()) == text,
          "zstd round trip");
    // An LZ4 frame of one uncompressed block (the high bit of its size).
    Bytes lz4 = {0x04, 0x22, 0x4D, 0x18, 0x60, 0x40, 0x82};
    le32(lz4, (uint32_t)text.size() | 0x80000000u);
    lz4.insert(lz4.end(), text.begin(), text.end());
    le32(lz4, 0);
    out.clear();   // decompress appends
    check(rb::decompress("lz4", lz4.data(), lz4.size(), out, text.size(), err) &&
              std::string(out.begin(), out.end()) == text,
          "lz4 frame, stored block");
    // bzip2 of "hello\n" as `bzip2 -9` writes it.
    const Bytes bz = {0x42, 0x5a, 0x68, 0x39, 0x31, 0x41, 0x59, 0x26, 0x53, 0x59, 0xc1, 0xc0, 0x80, 0xe2,
                      0x00, 0x00, 0x01, 0x41, 0x00, 0x00, 0x10, 0x02, 0x44, 0xa0, 0x00, 0x30, 0xcd, 0x00,
                      0xc3, 0x46, 0x29, 0x97, 0x17, 0x72, 0x45, 0x38, 0x50, 0x90, 0xc1, 0xc0, 0x80, 0xe2};
    out.clear();
    check(rb::decompress("bz2", bz.data(), bz.size(), out, 6, err) && std::string(out.begin(), out.end()) == "hello\n",
          "bzip2 stream");
}

// Each conformance file's messages, counted against its .json.
void check_conformance(const fs::path& root) {
    const fs::path dir = root / "fixtures" / "mcap_conformance";
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) {
        std::printf("skip conformance: no %s\n", dir.string().c_str());
        return;
    }
    int files = 0, good = 0;
    for (fs::recursive_directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        if (it->path().extension() != ".mcap") continue;
        fs::path json = it->path();
        json.replace_extension(".json");
        std::ifstream jf(json);
        if (!jf) continue;
        std::stringstream ss;
        ss << jf.rdbuf();
        const std::string j = ss.str();
        size_t expect = 0;
        for (size_t p = j.find("\"Message\""); p != std::string::npos; p = j.find("\"Message\"", p + 1)) expect++;
        files++;
        rb::Bag bag;
        std::string err;
        size_t n = 0;
        if (bag.open(it->path().string(), err)) {
            std::vector<bool> all(bag.connections().size(), true);
            if (!bag.read(all, [&](const rb::Message&) { return ++n, true; }, err)) n = (size_t)-1;
        }
        if (n == expect) good++;
        else std::printf("     %s: %zu messages, expected %zu %s\n", it->path().filename().string().c_str(), n, expect, err.c_str());
    }
    check(files > 0 && good == files, "MCAP conformance: " + std::to_string(good) + " of " + std::to_string(files));
}

}  // namespace

// A fisheye by its name, and odometry in an absent IMU's place.
void check_name_and_attitude() {
    rb::TopicScan t;
    t.role = rb::Role::Camera;
    auto named = [&](const std::string& topic, const std::string& frame) {
        t.topic = topic;
        t.frame_id = frame;
        return rb::fisheye_by_name(t);
    };
    check(named("/camera/fisheye1/image_raw", "") && named("/t265/image", "") && named("/cam0", "cam_Fish_Eye"),
          "fisheye by name");
    check(!named("/fisheye1/image_raw_undistorted", "") && !named("/t265/fisheye1/image_rect", "") &&
              !named("/cam0/image_raw", "cam0"),
          "not a fisheye by name");
    t.topic = "/fisheye1/image_raw";
    check(rb::topic_lens_model(t, true) == "opencv-fisheye" && rb::topic_lens_model(t, false) == "opencv-fisheye",
          "an uncalibrated fisheye's model");
    auto pano = [&](const std::string& topic, int w, int h) {
        t.topic = topic;
        t.frame_id.clear();
        t.width = w;
        t.height = h;
        return rb::topic_lens_model(t, true) == "equirectangular";
    };
    check(pano("/theta/image_raw", 1920, 960) && pano("/insta360/equirectangular/image", 3840, 1920) &&
              pano("/cam360/image", 2048, 1024),
          "a panorama by its name");
    check(!pano("/theta/image_raw", 1920, 1080) && !pano("/insta360/dual_fisheye/image", 3840, 1920) &&
              !pano("/front/image_raw", 1920, 960),
          "not a panorama by its name");

    rb::BagScan s;
    rb::TopicScan odom;
    odom.topic = "/odom/sample";
    odom.role = rb::Role::Odometry;
    odom.timing.rate_hz = 200;
    for (int k = 0; k < 20; k++) {
        rb::PoseSample p;
        p.ns = k * 5000000LL;
        const double a = 0.5 * k * 3.14159265358979 / 180.0;   // a degree a pose, about z
        p.q[2] = std::sin(a * 0.5);
        p.q[3] = std::cos(a * 0.5);
        p.p[0] = 0.02 * k;
        odom.poses.push_back(p);
    }
    rb::TopicScan still = odom;
    still.topic = "/pose";
    still.role = rb::Role::Pose;
    still.timing.rate_hz = 400;
    for (rb::PoseSample& p : still.poses) p.q[2] = 0, p.q[3] = 1, p.p[0] = 0;
    s.topics = {still, odom};
    check(rb::default_imu(s) == 1, "no IMU: the odometry that turns");
    check(rb::imu_role(s, 0) && rb::imu_role(s, 1), "odometry and poses may stand in for an IMU");
    rb::TopicScan imu;
    imu.topic = "/imu";
    imu.role = rb::Role::Imu;
    imu.has_gyro = imu.has_accel = true;
    imu.timing.rate_hz = 100;
    s.topics.push_back(imu);
    check(rb::default_imu(s) == 2, "an IMU before odometry");

    rb::TopicScan cam;
    cam.topic = "/fisheye1/image_raw";
    cam.role = rb::Role::Camera;
    cam.timing.rate_hz = 30;
    for (int k = 0; k < 4; k++) cam.stamps.push_back(k * 33000000LL);
    s.topics.push_back(cam);
    const sfm::Telemetry moving = rb::bag_telemetry(s, 3, 1, -1);
    check(moving.orientation.size() == 20 && moving.position.size() == 20 &&
              std::fabs(moving.position[19].x - 0.38) < 1e-9 && moving.attitude_sense == 1,
          "odometry: attitude and positions");
    const sfm::Telemetry fixed = rb::bag_telemetry(s, 3, 0, -1);
    check(fixed.orientation.size() == 20 && fixed.position.empty(), "a pose that never moves: no positions");
}

void f32(Bytes& b, float v) {
    uint32_t u;
    std::memcpy(&u, &v, 4);
    le32(b, u);
}

// A PointCloud2 whose points carry nanosecond offsets and a ring, and a Livox
// message, each decoded into a sweep of timed points.
// 100 points, one in ten a second return; all at the origin when it `sees` nothing.
Bytes livox_msg(uint32_t seq, int64_t ns, bool sees) {
    Bytes v;
    ros1_header(v, seq, ns, "livox_frame");
    le64(v, (uint64_t)ns);
    le32(v, 100);
    v.push_back(0);
    v.insert(v.end(), 3, 0);
    le32(v, 100);
    for (uint32_t i = 0; i < 100; i++) {
        le32(v, i * 1000000u);
        f32(v, sees ? 3.0f : 0.0f);
        f32(v, sees ? 0.1f * (float)i : 0.0f);
        f32(v, sees ? 0.2f : 0.0f);
        v.push_back(80);
        v.push_back(i % 10 == 9 ? 0x20 : 0x00);
        v.push_back((uint8_t)(i % 4));
    }
    return v;
}

// A drone's LiDAR sees nothing until it has left the ground: still one to follow.
void check_blind_start(const fs::path& dir) {
    Recording r;
    r.types = {{"/livox/lidar", "livox_ros_driver/CustomMsg"}};
    for (uint32_t k = 0; k < 40; k++) {
        const int64_t ns = 5000000000LL + 100000000LL * k;
        r.msgs.push_back({"/livox/lidar", ns, livox_msg(k, ns, k >= 20)});
    }
    rb::Bag bag;
    rb::BagScan scan;
    std::string err;
    check(bag.open(write_ros1(r, dir / "blind.bag", 7), err) && rb::scan_bag(bag, scan, err), "lidar: a blind start is read " + err);
    const int at = rb::default_lidar(scan);
    check(at >= 0 && scan.topics[(size_t)at].lidar_points == 90, "lidar: one that sees nothing at first is found");
}

void check_lidar() {
    rb::Connection c;
    c.topic = "/points";
    c.type = rb::normalize_type("sensor_msgs/PointCloud2");
    c.encoding = "ros1";
    c.serialization = rb::Serialization::Ros1;
    check(rb::lidar_type(c.type) && !rb::lidar_type(rb::normalize_type("sensor_msgs/LaserScan")),
          "lidar: a point cloud is one, a 2D scan is not");

    const uint32_t n = 500, step = 22;
    Bytes m;
    ros1_header(m, 7, 5000000000LL, "os_lidar");
    le32(m, 1);
    le32(m, n);
    le32(m, 6);
    const struct {
        const char* name;
        uint32_t offset;
        uint8_t type;
    } fields[6] = {{"x", 0, 7}, {"y", 4, 7}, {"z", 8, 7}, {"intensity", 12, 7}, {"t", 16, 6}, {"ring", 20, 4}};
    for (const auto& f : fields) {
        str32(m, f.name);
        le32(m, f.offset);
        m.push_back(f.type);
        le32(m, 1);
    }
    m.push_back(0);
    le32(m, step);
    le32(m, step * n);
    le32(m, step * n);
    for (uint32_t i = 0; i < n; i++) {
        // Two of them are no return at all.
        const bool none = i == 10 || i == 11;
        f32(m, none ? 0.0f : 1.0f + 0.01f * (float)i);
        f32(m, none ? 0.0f : 2.0f);
        f32(m, none ? (i == 10 ? 0.0f : std::nanf("")) : -0.5f);
        f32(m, (float)(i % 7));
        le32(m, i * 200000u);
        m.push_back((uint8_t)(i % 16));
        m.push_back(0);
    }
    m.push_back(1);

    rb::LidarLayout layout;
    rb::LidarSweep sweep;
    bool ok = true;
    for (int k = 0; k < 4; k++) ok = ok && rb::decode_lidar(c, m.data(), m.size(), 0.1, layout, sweep);
    check(ok && sweep.declared == n && sweep.points.size() == n - 2, "lidar: PointCloud2 points, less the empty returns");
    check(sweep.timed && std::fabs(sweep.span - 499 * 2e-4) < 1e-6 && std::fabs(layout.time_unit - 1e-9) < 1e-15 &&
              !layout.time_absolute,
          "lidar: nanosecond offsets found (span " + std::to_string(sweep.span) + ")");
    check(sweep.points.size() > 20 && std::fabs(sweep.points[20].t - 22 * 2e-4f) < 1e-6f && sweep.points[20].line == 6 &&
              std::fabs(sweep.points[20].x - 1.22f) < 1e-5f && sweep.points[20].intensity == 1.0f,
          "lidar: a point's own time, ring and intensity");
    rb::Header head;
    uint32_t declared = 0;
    check(rb::decode_lidar_head(c, m.data(), m.size(), head, declared) && declared == n && head.stamp_ns == 5000000000LL,
          "lidar: the head alone");
    check(!rb::decode_lidar(c, m.data(), m.size() / 2, 0.1, layout, sweep), "lidar: a message cut short is refused");

    Bytes padded;
    ros1_header(padded, 7, 5000000000LL, "os_lidar");
    le32(padded, 2);
    le32(padded, 2);
    le32(padded, 3);
    for (int i = 0; i < 3; i++) {
        str32(padded, fields[i].name);
        le32(padded, fields[i].offset);
        padded.push_back(fields[i].type);
        le32(padded, 1);
    }
    padded.push_back(0);
    le32(padded, 12);
    le32(padded, 36);
    le32(padded, 72);
    for (float x : {1.0f, 2.0f, 99.0f, 3.0f, 4.0f, 99.0f}) {
        f32(padded, x);
        f32(padded, 1.0f);
        f32(padded, 2.0f);
    }
    padded.push_back(1);
    rb::LidarLayout organized;
    check(rb::decode_lidar(c, padded.data(), padded.size(), 0.1, organized, sweep) &&
              sweep.points.size() == 4 && sweep.points[2].x == 3.0f && sweep.points[3].x == 4.0f,
          "lidar: row padding is skipped in an organized PointCloud2");

    rb::Connection lc = c;
    lc.type = rb::normalize_type("livox_ros_driver/CustomMsg");
    const Bytes v = livox_msg(3, 6000000000LL, true);
    rb::LidarLayout none;
    check(rb::lidar_type(lc.type) && rb::decode_lidar(lc, v.data(), v.size(), 0.1, none, sweep) &&
              sweep.declared == 100 && sweep.points.size() == 90,
          "lidar: Livox points, first returns only");
    check(sweep.timed && std::fabs(sweep.span - 0.098) < 1e-6 && sweep.points.back().line == 2 &&
              sweep.points.back().intensity == 80.0f,
          "lidar: Livox times and lines");
}

int main() {
    const fs::path dir = fs::temp_directory_path() / "spirula_rosbag_test";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir);
    const Recording r = make_recording();
    check_scan("ros1", write_ros1(r, dir / "rec.bag", 97), r.msgs.size());
    check_scan("mcap", write_mcap(r, dir / "rec.mcap"), r.msgs.size());
    check_not_bags(dir);
    check_codecs();
    check_name_and_attitude();
    check_lidar();
    check_blind_start(dir);
    if (const char* root = spirula::env("TEST_ROSBAG_DIR")) check_conformance(root);
    fs::remove_all(dir, ec);
    std::printf("%s\n", g_failures ? "FAILED" : "all passed");
    return g_failures ? 1 : 0;
}
