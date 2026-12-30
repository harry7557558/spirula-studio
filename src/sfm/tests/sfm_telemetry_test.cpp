// Telemetry: the carriers and DJI SRT dialects on synthetic files, and the checks on
// synthetic readings. With file arguments it prints what each file carries.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

#include "core/Env.h"
#include "sfm/core/LensCalibration.h"
#include "sfm/core/Telemetry.h"
#include "sfm/tests/TestMain.h"

using namespace sfm;
namespace fs = std::filesystem;

static int fails = 0;

static void check(bool ok, const std::string& what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what.c_str());
        fails++;
    }
}

static bool close_to(double a, double b, double tol) { return std::fabs(a - b) <= tol; }

// ================
// Byte builders
// ================

using Bytes = std::vector<uint8_t>;

static void put_u8(Bytes& b, uint8_t v) { b.push_back(v); }
static void put_be16(Bytes& b, uint16_t v) { b.push_back((uint8_t)(v >> 8)); b.push_back((uint8_t)v); }
static void put_be32(Bytes& b, uint32_t v) { for (int i = 3; i >= 0; i--) b.push_back((uint8_t)(v >> (8 * i))); }
static void put_be64(Bytes& b, uint64_t v) { for (int i = 7; i >= 0; i--) b.push_back((uint8_t)(v >> (8 * i))); }
static void put_le16(Bytes& b, uint16_t v) { b.push_back((uint8_t)v); b.push_back((uint8_t)(v >> 8)); }
static void put_le32(Bytes& b, uint32_t v) { for (int i = 0; i < 4; i++) b.push_back((uint8_t)(v >> (8 * i))); }
static void put_le64(Bytes& b, uint64_t v) { for (int i = 0; i < 8; i++) b.push_back((uint8_t)(v >> (8 * i))); }
static void put_lef32(Bytes& b, float f) { uint32_t u; std::memcpy(&u, &f, 4); put_le32(b, u); }
static void put_lef64(Bytes& b, double d) { uint64_t u; std::memcpy(&u, &d, 8); put_le64(b, u); }
static void put_bef32(Bytes& b, float f) { uint32_t u; std::memcpy(&u, &f, 4); put_be32(b, u); }
static void put_str(Bytes& b, const char* s) { while (*s) b.push_back((uint8_t)*s++); }
static void put_raw(Bytes& b, const Bytes& v) { b.insert(b.end(), v.begin(), v.end()); }

static Bytes box(const char* type, const Bytes& payload) {
    Bytes b;
    put_be32(b, (uint32_t)(8 + payload.size()));
    put_str(b, type);
    put_raw(b, payload);
    return b;
}

static Bytes full(const char* type, const Bytes& payload, uint8_t version = 0) {
    Bytes p;
    put_u8(p, version);
    put_u8(p, 0); put_u8(p, 0); put_u8(p, 0);
    put_raw(p, payload);
    return box(type, p);
}

struct TrackSpec {
    const char* sample_type;
    const char* handler;
    const char* handler_name;
    uint32_t timescale;
    uint32_t sample_delta;
    std::vector<Bytes> samples;
    uint32_t width = 640, height = 480;
    std::vector<uint32_t> deltas;   // one per sample; empty: sample_delta each
    std::vector<uint32_t> chunk_sizes;   // sample counts; empty: one chunk
};

// ftyp, mdat (every track's samples in order), moov.
static Bytes build_mp4(const std::vector<TrackSpec>& tracks, uint32_t mv_timescale,
                       uint32_t mv_duration, uint32_t creation_1904) {
    Bytes ftyp_p;
    put_str(ftyp_p, "isom"); put_be32(ftyp_p, 0); put_str(ftyp_p, "isom");
    const Bytes ftyp = box("ftyp", ftyp_p);

    Bytes mdat_p;
    std::vector<uint32_t> first_offsets;
    for (const TrackSpec& t : tracks) {
        first_offsets.push_back((uint32_t)(ftyp.size() + 8 + mdat_p.size()));
        for (const Bytes& s : t.samples) put_raw(mdat_p, s);
    }
    const Bytes mdat = box("mdat", mdat_p);

    Bytes mvhd_p;
    put_be32(mvhd_p, creation_1904); put_be32(mvhd_p, creation_1904);
    put_be32(mvhd_p, mv_timescale); put_be32(mvhd_p, mv_duration);
    for (int i = 0; i < 20; i++) put_be32(mvhd_p, 0);
    Bytes moov_p = full("mvhd", mvhd_p);

    for (size_t ti = 0; ti < tracks.size(); ti++) {
        const TrackSpec& t = tracks[ti];
        Bytes tkhd_p(72, 0);   // version 0: the size sits at 76 of the payload
        put_be32(tkhd_p, t.width << 16); put_be32(tkhd_p, t.height << 16);
        Bytes mdhd_p;
        put_be32(mdhd_p, creation_1904); put_be32(mdhd_p, creation_1904);
        put_be32(mdhd_p, t.timescale);
        uint32_t span = (uint32_t)(t.samples.size() * t.sample_delta);
        if (!t.deltas.empty()) { span = 0; for (uint32_t d : t.deltas) span += d; }
        put_be32(mdhd_p, span);
        put_be16(mdhd_p, 0); put_be16(mdhd_p, 0);
        Bytes hdlr_p;
        put_be32(hdlr_p, 0); put_str(hdlr_p, t.handler);
        for (int i = 0; i < 3; i++) put_be32(hdlr_p, 0);
        put_str(hdlr_p, t.handler_name); put_u8(hdlr_p, 0);

        Bytes entry_p(8, 0);
        Bytes stsd_p; put_be32(stsd_p, 1); put_raw(stsd_p, box(t.sample_type, entry_p));
        Bytes stts_p;
        if (t.deltas.empty()) {
            put_be32(stts_p, 1); put_be32(stts_p, (uint32_t)t.samples.size()); put_be32(stts_p, t.sample_delta);
        } else {
            put_be32(stts_p, (uint32_t)t.deltas.size());
            for (uint32_t d : t.deltas) { put_be32(stts_p, 1); put_be32(stts_p, d); }
        }
        const std::vector<uint32_t> chunk_sizes = t.chunk_sizes.empty()
            ? std::vector<uint32_t>{(uint32_t)t.samples.size()} : t.chunk_sizes;
        Bytes stsc_p, stco_p;
        put_be32(stsc_p, (uint32_t)chunk_sizes.size());
        put_be32(stco_p, (uint32_t)chunk_sizes.size());
        uint32_t offset = first_offsets[ti];
        size_t sample = 0;
        for (size_t i = 0; i < chunk_sizes.size(); i++) {
            put_be32(stsc_p, (uint32_t)i + 1);
            put_be32(stsc_p, chunk_sizes[i]);
            put_be32(stsc_p, 1);
            put_be32(stco_p, offset);
            for (uint32_t j = 0; j < chunk_sizes[i]; j++, sample++)
                offset += (uint32_t)t.samples[sample].size();
        }
        Bytes stsz_p; put_be32(stsz_p, 0); put_be32(stsz_p, (uint32_t)t.samples.size());
        for (const Bytes& s : t.samples) put_be32(stsz_p, (uint32_t)s.size());

        Bytes stbl_p;
        put_raw(stbl_p, full("stsd", stsd_p)); put_raw(stbl_p, full("stts", stts_p));
        put_raw(stbl_p, full("stsc", stsc_p)); put_raw(stbl_p, full("stsz", stsz_p));
        put_raw(stbl_p, full("stco", stco_p));
        Bytes minf_p = box("stbl", stbl_p);
        Bytes mdia_p;
        put_raw(mdia_p, full("mdhd", mdhd_p)); put_raw(mdia_p, full("hdlr", hdlr_p));
        put_raw(mdia_p, box("minf", minf_p));
        Bytes trak_p;
        put_raw(trak_p, full("tkhd", tkhd_p)); put_raw(trak_p, box("mdia", mdia_p));
        put_raw(moov_p, box("trak", trak_p));
    }
    Bytes out = ftyp;
    put_raw(out, mdat);
    put_raw(out, box("moov", moov_p));
    return out;
}

// GPMF key-length-value; payload padded to 4.
static Bytes klv(const char* key, char type, uint8_t size, uint16_t repeat, const Bytes& data) {
    Bytes b;
    put_str(b, key); put_u8(b, (uint8_t)type); put_u8(b, size); put_be16(b, repeat);
    put_raw(b, data);
    while (b.size() % 4) put_u8(b, 0);
    return b;
}
static Bytes klv_str(const char* key, const char* s) {
    Bytes d; put_str(d, s);
    return klv(key, 'c', 1, (uint16_t)d.size(), d);
}
static Bytes klv_nest(const char* key, const Bytes& inner) { return klv(key, 0, 1, (uint16_t)inner.size(), inner); }

// Protobuf fields.
static void pb_varint(Bytes& b, uint64_t v) {
    while (v >= 0x80) { b.push_back((uint8_t)(v | 0x80)); v >>= 7; }
    b.push_back((uint8_t)v);
}
static Bytes pb_v(uint32_t num, uint64_t v) { Bytes b; pb_varint(b, (num << 3) | 0); pb_varint(b, v); return b; }
static Bytes pb_f32(uint32_t num, float f) { Bytes b; pb_varint(b, (num << 3) | 5); put_lef32(b, f); return b; }
static Bytes pb_f64(uint32_t num, double d) { Bytes b; pb_varint(b, (num << 3) | 1); put_lef64(b, d); return b; }
static Bytes pb_bytes(uint32_t num, const Bytes& v) { Bytes b; pb_varint(b, (num << 3) | 2); pb_varint(b, v.size()); put_raw(b, v); return b; }
static Bytes pb_str(uint32_t num, const char* s) { Bytes v; put_str(v, s); return pb_bytes(num, v); }
static Bytes cat(std::initializer_list<Bytes> parts) { Bytes b; for (const Bytes& p : parts) put_raw(b, p); return b; }

// ================
// Carriers
// ================

static void test_camm() {
    TrackSpec t{"camm", "camm", "CAMM", 1000, 100, {}};
    for (int i = 0; i < 3; i++) {
        Bytes s; put_le16(s, 0); put_le16(s, 2);
        put_lef32(s, 0.1f * i); put_lef32(s, 0); put_lef32(s, 0);
        t.samples.push_back(s);
        Bytes a; put_le16(a, 0); put_le16(a, 3);
        put_lef32(a, 0); put_lef32(a, 0); put_lef32(a, 9.81f);
        t.samples.push_back(a);
    }
    Bytes g; put_le16(g, 0); put_le16(g, 6);
    put_lef64(g, 1571230484.0); put_le32(g, 3); put_lef64(g, 43.5); put_lef64(g, -79.4);
    put_lef32(g, 100.0f); put_lef32(g, 2.5f); put_lef32(g, 4.0f);
    put_lef32(g, 3.0f); put_lef32(g, 4.0f); put_lef32(g, 0); put_lef32(g, 0.5f);
    t.samples.push_back(g);
    const Bytes file = build_mp4({t}, 1000, 700, 3600u * 24 * 365);

    Telemetry tm;
    std::string err;
    check(telemetry_read(file.data(), file.size(), tm, err), "camm: read (" + err + ")");
    check(tm.carrier == TelemetryCarrier::Camm, "camm: carrier");
    check(tm.gyro.size() == 3 && tm.accel.size() == 3 && tm.gps.size() == 1, "camm: counts");
    check(tm.gyro.size() == 3 && close_to(tm.gyro[2].x, 0.2, 1e-6) && close_to(tm.gyro[2].t, 0.4, 1e-9), "camm: gyro value and time");
    check(tm.accel.size() == 3 && close_to(tm.accel[0].z, 9.81, 1e-5) && close_to(tm.accel[0].t, 0.1, 1e-9), "camm: accel");
    check(tm.gps.size() == 1 && tm.gps[0].fix && close_to(tm.gps[0].lon, -79.4, 1e-9) && close_to(tm.gps[0].speed, 5.0, 1e-5) &&
          close_to(tm.gps[0].alt, 100.0, 1e-4) && close_to(tm.gps[0].t, 0.6, 1e-9), "camm: gps");
    check(close_to(tm.video_duration, 0.7, 1e-9), "camm: movie duration");
}

static Bytes gpmf_payload(uint64_t stmp_us, int16_t a0, int16_t a1, int16_t a2, int32_t lat_e7, int32_t lon_e7) {
    Bytes accl;
    for (int i = 0; i < 4; i++) { put_be16(accl, (uint16_t)a0); put_be16(accl, (uint16_t)a1); put_be16(accl, (uint16_t)a2); }
    Bytes stmp; put_be64(stmp, stmp_us);
    Bytes scal; put_be16(scal, 417);
    Bytes strm_accl = cat({klv("STMP", 'J', 8, 1, stmp), klv_str("STNM", "Accelerometer"),
                           klv_str("ORIN", "XzY"), klv_str("SIUN", "m/s\xc2\xb2"),
                           klv("SCAL", 's', 2, 1, scal), klv("ACCL", 's', 6, 4, accl)});

    Bytes gpsf; put_be32(gpsf, 3);
    Bytes gpsp; put_be16(gpsp, 172);
    Bytes gpsu; put_str(gpsu, "191016125444.000");
    Bytes gscal;
    for (int32_t v : {10000000, 10000000, 1000, 1000, 100}) put_be32(gscal, (uint32_t)v);
    Bytes gps5;
    for (int i = 0; i < 2; i++) {
        put_be32(gps5, (uint32_t)(lat_e7 + i * 100)); put_be32(gps5, (uint32_t)lon_e7);
        put_be32(gps5, 100000); put_be32(gps5, 2500); put_be32(gps5, 260);
    }
    Bytes gstmp; put_be64(gstmp, stmp_us - 30000);
    Bytes strm_gps = cat({klv("STMP", 'J', 8, 1, gstmp), klv_str("STNM", "GPS (Lat., Long., Alt., 2D speed, 3D speed)"),
                          klv("GPSF", 'L', 4, 1, gpsf), klv("GPSU", 'U', 16, 1, gpsu), klv("GPSP", 'S', 2, 1, gpsp),
                          klv("SCAL", 'l', 4, 5, gscal), klv("GPS5", 'l', 20, 2, gps5)});

    Bytes gscal2; put_be16(gscal2, 32767);
    Bytes grav;
    for (int i = 0; i < 2; i++) { put_be16(grav, 0); put_be16(grav, 0); put_be16(grav, (uint16_t)(int16_t)-32767); }
    Bytes strm_grav = cat({klv("STMP", 'J', 8, 1, stmp), klv_str("STNM", "Gravity Vector"),
                           klv("SCAL", 's', 2, 1, gscal2), klv("GRAV", 's', 6, 2, grav)});

    Bytes shut, isoe;
    for (int i = 0; i < 4; i++) { put_bef32(shut, 1.0f / (1000 + 1000 * i)); put_be16(isoe, (uint16_t)(100 + i)); }
    Bytes strm_shut = cat({klv("STMP", 'J', 8, 1, stmp), klv_str("STNM", "Exposure time (shutter speed)"),
                           klv_str("SIUN", "s"), klv("SHUT", 'f', 4, 4, shut)});
    Bytes strm_isoe = cat({klv("STMP", 'J', 8, 1, stmp), klv_str("STNM", "Sensor ISO"), klv("ISOE", 'S', 2, 4, isoe)});

    Bytes dvid; put_be32(dvid, 1);
    Bytes devc = cat({klv("DVID", 'L', 4, 1, dvid), klv_str("DVNM", "GoPro Max"),
                      klv_nest("STRM", strm_accl), klv_nest("STRM", strm_gps), klv_nest("STRM", strm_grav),
                      klv_nest("STRM", strm_shut), klv_nest("STRM", strm_isoe)});
    return klv_nest("DEVC", devc);
}

static void test_gpmf() {
    TrackSpec t{"gpmd", "meta", "GoPro MET", 1000, 1000, {}};
    t.samples.push_back(gpmf_payload(1000000, 100, 200, 4170, 435000000, -794000000));
    t.samples.push_back(gpmf_payload(2000000, 100, 200, 4170, 435001000, -794000000));
    const Bytes file = build_mp4({t}, 1000, 2000, 0);

    Telemetry tm;
    std::string err;
    check(telemetry_read(file.data(), file.size(), tm, err), "gpmf: read (" + err + ")");
    check(tm.carrier == TelemetryCarrier::Gpmf, "gpmf: carrier");
    check(tm.camera == "GoPro Max", "gpmf: camera name");
    check(tm.accel.size() == 8, "gpmf: 8 accel readings");
    if (tm.accel.size() == 8) {
        // ORIN XzY: x = col0, z = -col1, y = col2; SCAL 417.
        check(close_to(tm.accel[0].x, 100.0 / 417, 1e-9) && close_to(tm.accel[0].y, 4170.0 / 417, 1e-9) &&
              close_to(tm.accel[0].z, -200.0 / 417, 1e-9), "gpmf: ORIN and SCAL");
        check(close_to(tm.accel[0].t, 0.0, 1e-9) && close_to(tm.accel[1].t, 0.25, 1e-9) && close_to(tm.accel[5].t, 1.25, 1e-9),
              "gpmf: readings spread by STMP");
    }
    check(tm.gps.size() == 4, "gpmf: 4 gps readings");
    if (tm.gps.size() == 4) {
        check(close_to(tm.gps[0].lat, 43.5, 1e-9) && close_to(tm.gps[0].lon, -79.4, 1e-9) && close_to(tm.gps[0].alt, 100.0, 1e-9) &&
              close_to(tm.gps[0].speed, 2.5, 1e-9), "gpmf: GPS5 scaling");
        check(tm.gps[0].fix && close_to(tm.gps[0].dop, 1.72, 1e-9), "gpmf: GPSF and GPSP");
        check(close_to(tm.gps[0].unix_time, 1571230484.0, 1e-3), "gpmf: GPSU to unix");
        check(close_to(tm.gps[0].t, 0.0, 1e-9) && close_to(tm.gps[2].t, 1.0, 1e-9), "gpmf: GPS anchored to its own first payload");
    }
    check(tm.gravity.size() == 4 && close_to(tm.gravity[0].y, -1.0, 1e-4) && tm.orientation_axes == "XYZ", "gpmf: GRAV swapped into the ORIN frame");
    check(tm.exposure.size() == 8 && close_to(tm.exposure[1].t, 0.25, 1e-9) &&
              close_to(tm.exposure[1].shutter, 1.0 / 2000, 1e-9) && tm.exposure[1].iso == 101 &&
              close_to(tm.exposure[5].t, 1.25, 1e-9) && tm.exposure[5].iso == 101,
          "gpmf: SHUT with the ISOE of the same frame");

    // A receiver without a fix: the first payload's first row is 0, 0.
    TrackSpec z{"gpmd", "meta", "GoPro MET", 1000, 1000, {}};
    z.samples.push_back(gpmf_payload(1000000, 100, 200, 4170, 0, 0));
    z.samples.push_back(gpmf_payload(2000000, 100, 200, 4170, 435001000, -794000000));
    z.samples.push_back(gpmf_payload(3000000, 100, 200, 4170, 435002000, -794000000));
    z.chunk_sizes = {1, 2};
    const Bytes zfile = build_mp4({z}, 1000, 3000, 0);
    Telemetry zt;
    check(telemetry_read(zfile.data(), zfile.size(), zt, err), "gpmf zeros: read (" + err + ")");
    bool any_zero = false;
    for (const TelemetryGps& g : zt.gps) any_zero = any_zero || (g.lat == 0 && g.lon == 0);
    check(zt.gps.size() == 5 && !any_zero, "gpmf zeros: both chunks read and the fix at 0, 0 is dropped");
}

static Bytes insta_trailer(const Bytes& meta, const Bytes& gyro, const Bytes& gps,
                           const Bytes& exposure = {}) {
    Bytes out;
    auto rec = [&](uint8_t id, uint8_t format, const Bytes& data) {
        put_raw(out, data);
        put_u8(out, format); put_u8(out, id); put_le32(out, (uint32_t)data.size());
    };
    if (!exposure.empty()) rec(4, 0, exposure);
    rec(7, 0, gps);
    rec(3, 0, gyro);
    rec(1, 1, meta);
    Bytes hdr(32, 0);
    put_le32(hdr, (uint32_t)(out.size() + 72));
    put_le32(hdr, 3);
    put_str(hdr, "8db42d694ccc418790edff439fe026bf");
    put_raw(out, hdr);
    return out;
}

static void test_insta360(bool raw) {
    const uint64_t creation_unix = 1762745253ull;
    Bytes cfg = cat({pb_v(1, 16), pb_v(2, 2000)});
    Bytes meta = cat({pb_str(1, "IAHEA2509USE64"), pb_str(2, "Insta360 X5"), pb_str(3, "v1.1.22"),
                      pb_v(7, 20251109222733ull), pb_v(24, raw ? 1000000 : 1000), pb_f64(25, 8.5),
                      pb_v(62, raw ? 1 : 0), pb_bytes(65, cfg)});
    Bytes gyro;
    for (int i = 0; i < 3; i++) {
        if (raw) {
            put_le64(gyro, 1000000 + 1000ull * i);
            put_le16(gyro, 32768); put_le16(gyro, 32768); put_le16(gyro, 32768 + 2048);   // 1 g on z
            put_le16(gyro, 32768 + 1638); put_le16(gyro, 32768); put_le16(gyro, 32768);   // ~100 deg/s on x
        } else {
            put_le64(gyro, 1000 + i);
            put_lef64(gyro, 0); put_lef64(gyro, 0); put_lef64(gyro, 1.0);
            put_lef64(gyro, 0.1); put_lef64(gyro, 0); put_lef64(gyro, 0);
        }
    }
    Bytes gps;
    for (int i = 0; i < 2; i++) {
        put_le64(gps, creation_unix + i); put_le16(gps, 500);
        put_u8(gps, i == 0 ? 'A' : 'V');
        put_lef64(gps, 43.5); put_u8(gps, 'N');
        put_lef64(gps, 79.4); put_u8(gps, 'W');
        put_lef64(gps, 1.5); put_lef64(gps, 270.0); put_lef64(gps, 64.8);
    }
    // On the gyro's clock: microseconds with raw gyro, milliseconds without.
    Bytes exposure;
    for (int i = 0; i < 2; i++) {
        put_le64(exposure, raw ? 1000000 + 41667ull * i : 1000 + 42ull * i);
        put_lef64(exposure, i == 0 ? 0.005 : 0.008);
    }
    Bytes file = build_mp4({}, 24000, 24000 * 44, (uint32_t)(creation_unix + 2082844800ull));
    put_raw(file, insta_trailer(meta, gyro, gps, exposure));

    Telemetry tm;
    std::string err;
    const std::string tag = raw ? "insta360 raw: " : "insta360: ";
    check(telemetry_read(file.data(), file.size(), tm, err), tag + "read (" + err + ")");
    check(tm.carrier == TelemetryCarrier::Insta360, tag + "carrier");
    check(tm.camera == "Insta360 X5" && tm.serial == "IAHEA2509USE64", tag + "identity");
    check(close_to(tm.frame_readout, 0.0085, 1e-9), tag + "readout");
    check(tm.gyro.size() == 3 && tm.accel.size() == 3, tag + "imu counts");
    if (tm.gyro.size() == 3) {
        check(close_to(tm.accel[0].z, 9.80665, raw ? 0.01 : 1e-9) && close_to(tm.accel[0].x, 0, 1e-9), tag + "accel in m/s^2");
        check(close_to(tm.gyro[0].x, raw ? 1638.0 / 32768 * 2000 * 3.14159265358979 / 180 : 0.1, 1e-6), tag + "gyro rad/s");
        check(close_to(tm.gyro[0].t, 0.0, 1e-9) && close_to(tm.gyro[2].t, 0.002, 1e-9), tag + "time from the first frame");
    }
    check(tm.gps.size() == 2, tag + "gps count");
    if (tm.gps.size() == 2) {
        check(tm.gps[0].fix && !tm.gps[1].fix, tag + "fix flag");
        check(close_to(tm.gps[0].lon, -79.4, 1e-9) && close_to(tm.gps[0].alt, 64.8, 1e-9) && close_to(tm.gps[0].speed, 1.5, 1e-9), tag + "gps fields");
        check(close_to(tm.gps[0].t, 0.5, 1e-6) && close_to(tm.gps[1].t, 1.5, 1e-6), tag + "gps time from the movie header");
    }
    check(close_to(tm.video_duration, 44.0, 1e-9), tag + "duration from the movie header");
    check(tm.exposure.size() == 2 && close_to(tm.exposure[0].t, 0.0, 1e-9) &&
              close_to(tm.exposure[1].t, raw ? 0.041667 : 0.042, 1e-9) &&
              tm.exposure[1].shutter == 0.008 && tm.exposure[1].iso < 0,
          tag + "exposure: a shutter per frame, on the gyro's clock");
}

// The Antigravity A1 layout: each record at the start of a slot, the slot's
// tail filled with bytes that are not a descriptor, and an offsets table.
static Bytes insta_slotted_trailer(const std::vector<std::pair<uint8_t, Bytes>>& recs) {
    const size_t slot = 4096;
    Bytes out, table;
    for (const auto& [id, data] : recs) {
        put_u8(table, id); put_u8(table, id == 1 ? 1 : 0);
        put_le32(table, (uint32_t)data.size()); put_le32(table, (uint32_t)out.size());
        put_raw(out, data);
        out.resize((out.size() + slot - 1) / slot * slot, 0xA5);
    }
    for (int i = 0; i < 3; i++) { put_u8(table, 0); put_u8(table, 0); put_le32(table, 0); put_le32(table, 0); }
    put_raw(out, table);
    put_u8(out, 0); put_u8(out, 0); put_le32(out, (uint32_t)table.size());
    Bytes hdr(32, 0);
    put_le32(hdr, (uint32_t)(out.size() + 72));
    put_le32(hdr, 3);
    put_str(hdr, "8db42d694ccc418790edff439fe026bf");
    put_raw(out, hdr);
    return out;
}

static Bytes a1_meta(const char* serial) {
    return cat({pb_str(1, serial), pb_str(2, "Antigravity A1"), pb_str(3, "7.2.633.3_5.5"),
                pb_v(24, 555759889), pb_v(62, 1), pb_bytes(65, cat({pb_v(1, 32), pb_v(2, 2000)}))});
}

static Bytes a1_gyro() {
    Bytes gyro;
    for (int i = 0; i < 4; i++) {
        put_le64(gyro, 555759889ull + 1000ull * i);
        put_le16(gyro, 32768); put_le16(gyro, 32768 + 1024); put_le16(gyro, 32768);   // 1 g on y
        put_le16(gyro, 32768); put_le16(gyro, 32768); put_le16(gyro, 32768 + 16384);  // 1000 deg/s on z
    }
    return gyro;
}

static void test_insta360_slotted() {
    Bytes file = build_mp4({}, 30000, 30000 * 10, 0);
    put_raw(file, insta_slotted_trailer({{1, a1_meta("2137FDE1AL1BBB333B6K")}, {3, a1_gyro()}}));
    Telemetry tm;
    std::string err;
    check(telemetry_read(file.data(), file.size(), tm, err), "insta360 slotted: read (" + err + ")");
    check(tm.camera == "Antigravity A1", "insta360 slotted: identity");
    check(tm.gyro.size() == 4, "insta360 slotted: gyro count");
    if (tm.gyro.size() == 4) {
        check(close_to(tm.accel[0].y, 9.80665, 1e-9) && close_to(tm.gyro[1].z, 1000 * 3.14159265358979 / 180, 1e-6),
              "insta360 slotted: units");
        check(close_to(tm.gyro[0].t, 0.0, 1e-9) && close_to(tm.gyro[3].t, 0.003, 1e-9), "insta360 slotted: time");
    }
}

// A PRX_*.prx proxy holds metadata alone; the IMU is in VID_*.insv beside it.
static void test_insta360_proxy() {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "sfm_telemetry_proxy_test";
    fs::remove_all(dir);
    fs::create_directories(dir);
    auto write = [&](const char* name, const char* serial, bool sensors) {
        Bytes file = build_mp4({}, 30000, 30000 * 10, 0);
        std::vector<std::pair<uint8_t, Bytes>> recs = {{1, a1_meta(serial)}};
        if (sensors) recs.push_back({3, a1_gyro()});
        put_raw(file, insta_slotted_trailer(recs));
        std::ofstream((dir / name).string(), std::ios::binary).write((const char*)file.data(), (std::streamsize)file.size());
    };
    write("PRX_20251223_144539_030.prx", "SN1", false);
    write("VID_20251223_144539_030.insv", "SN1", true);
    write("PRX_20251223_150000_031.prx", "SN1", false);
    write("VID_20251223_150000_031.insv", "SN2", true);

    Telemetry tm;
    std::string err;
    check(telemetry_read((dir / "PRX_20251223_144539_030.prx").string(), tm, err), "insta360 proxy: read (" + err + ")");
    check(tm.carrier == TelemetryCarrier::Insta360 && tm.gyro.size() == 4, "insta360 proxy: IMU from the VID file");
    check(telemetry_read((dir / "PRX_20251223_150000_031.prx").string(), tm, err) && tm.empty(),
          "insta360 proxy: another camera's VID is not borrowed");
    fs::remove_all(dir);
}

// An Insta360 photo (.insp): a JPEG with both lenses side by side, then the
// trailer with an offset string, whose lenses it is cut into.
static void test_insta360_photo() {
    const std::string v3 =
        "2_2.0_1600_1601_500_502_0.5_-0.2_90.5_0_0_0_0.2_2.0_-3.0_0.0003_-0.003_2000_1000_113_"
        "2.0_1590_1591_1498_497_-0.6_-0.3_90.1_-0.0015_0.0_-0.032_0.19_2.0_-3.1_-0.002_-0.002_2000_1000_113_"
        "197632";
    Bytes jpeg = {0xFF, 0xD8, 0xFF, 0xE1, 0x00, 0x04, 0x00, 0x00,    // SOI, an empty APP1
                  0xFF, 0xC0, 0x00, 0x11, 0x08, 0x01, 0xF4, 0x03, 0xE8};   // SOF0 1000 x 500
    jpeg.resize(jpeg.size() + 15, 0);
    put_raw(jpeg, insta_trailer(cat({pb_str(1, "SN1"), pb_str(2, "Insta360 X5"), pb_str(54, v3.c_str())}),
                                {}, {}));
    const std::vector<LensCalibration> ls = video_lenses(jpeg.data(), jpeg.size());
    check(ls.size() == 2 && ls[0].track == 0 && ls[1].track == 1, "insta360 photo: a lens per half");
    if (ls.size() != 2) return;
    check(ls[0].width == 500 && ls[0].height == 500 && close_to(ls[0].fx, 1600 * 0.5, 1e-9) &&
              close_to(ls[1].cx, (1498 - 1000) * 0.5, 1e-9),
          "insta360 photo: each lens scaled to its half");
    Bytes plain(jpeg.begin(), jpeg.begin() + 32);
    check(video_lenses(plain.data(), plain.size()).empty(), "insta360 photo: none without the trailer");
}

// A QooCam's LENS string: per lens a digit, then the record in hex, camera
// from world turned `roll` degrees about z for the first, 180 about y after.
static std::string kandao_lens_string(double roll_deg) {
    std::string out;
    for (int k = 0; k < 2; k++) {
        Bytes r;
        put_raw(r, Bytes{'K', 'a', 'N', 'D', 'a', 'O', 'C', '@', 'm', 'E', 'R', 'a', 0xff, '1', '3', (uint8_t)k});
        auto u32 = [&](uint32_t v) {
            for (int i = 0; i < 4; i++) r.push_back((uint8_t)(v >> (8 * i)));
        };
        auto f32 = [&](float v) {
            uint32_t u;
            std::memcpy(&u, &v, 4);
            u32(u);
        };
        u32(13888);
        u32(6944);
        f32(2138.0f + (float)k);
        f32(3472.0f + 6944.0f * (float)k);
        f32(3470.0f);
        for (float c : {-0.011f, 0.0019f, -0.0036f, 0.0002f}) f32(c);
        for (int i = 0; i < 4; i++) f32(0);
        const double a = roll_deg * M_PI / 180.0;
        const float Rz[9] = {(float)std::cos(a), (float)-std::sin(a), 0, (float)std::sin(a), (float)std::cos(a), 0, 0, 0, 1};
        const float Ry[9] = {-1, 0, 0, 0, 1, 0, 0, 0, -1};
        for (float v : (k ? Ry : Rz)) f32(v);
        while (r.size() < 133) r.push_back(0);
        out += (char)('1' + k);
        static const char* hex = "0123456789abcdef";
        for (uint8_t b : r) {
            out += hex[b >> 4];
            out += hex[b & 15];
        }
    }
    return out;
}

static void test_kandao_lenses() {
    const std::vector<LensCalibration> ls = kandao_lenses(kandao_lens_string(1.0));
    check(ls.size() == 2 && ls[0].form == LensForm::ThetaPoly && ls[0].width == 6944 &&
              close_to(ls[0].fx, 2138, 1e-3) && close_to(ls[1].cx, 3472, 1e-3) &&
              close_to(ls[0].k[2], -0.0036, 1e-6),
          "kandao lenses: each in its own square, the second's centre off the frame both share");
    if (ls.size() != 2) return;
    // Camera from world: lens 1 in lens 0's frame is Rz(1 deg) Ry(180).
    const double c = std::cos(M_PI / 180), sn = std::sin(M_PI / 180);
    const double* R = ls[1].rig_from_cam;
    check(close_to(R[0], -c, 1e-6) && close_to(R[1], -sn, 1e-6) && close_to(R[3], -sn, 1e-6) &&
              close_to(R[4], c, 1e-6) && close_to(R[8], -1, 1e-6) && ls[1].has_pose,
          "kandao lenses: the second posed as camera-from-world says");
    check(kandao_lenses(kandao_lens_string(0).substr(0, 300)).empty() && kandao_lenses("1zz").empty(),
          "kandao lenses: a short or foreign string gives none");
}

static Bytes dji_sample(bool with_clip, uint64_t ts_us, float az, const char* proto = "dvtm_oq101.proto",
                        const char* product = "Osmo 360") {
    Bytes out;
    if (with_clip) {
        Bytes hdr = cat({pb_str(1, proto), pb_str(5, "SN123"), pb_str(6, "10.00.14.27"), pb_str(10, product)});
        Bytes clip = cat({pb_bytes(1, hdr), pb_bytes(4, pb_v(1, 24020639)), pb_bytes(8, pb_f32(1, 1061.5f)),
                          pb_bytes(10, pb_v(1, 1000)), pb_bytes(11, pb_f32(1, 30.0f))});
        put_raw(out, pb_bytes(1, clip));
    }
    Bytes quat = cat({pb_f32(1, 1.0f), pb_f32(2, 0), pb_f32(3, 0), pb_f32(4, 0)});
    Bytes att = cat({pb_v(1, 123), pb_v(2, 5), pb_bytes(3, quat), pb_bytes(3, quat), pb_bytes(3, quat), pb_f32(4, 1.0f)});
    Bytes imu = pb_bytes(2, pb_bytes(1, att));
    Bytes acc = cat({pb_f32(2, 0), pb_f32(3, 0), pb_f32(4, az)});
    Bytes cam = pb_bytes(10, acc);
    Bytes frame = cat({pb_bytes(1, pb_v(2, ts_us)), pb_bytes(2, cam), pb_bytes(3, imu)});
    put_raw(out, pb_bytes(3, frame));
    return out;
}

static bool no_declared_up(const Telemetry& tm) {
    return tm.attitude_world_up[0] == 0 && tm.attitude_world_up[1] == 0 && tm.attitude_world_up[2] == 0;
}

static void test_dji() {
    TrackSpec t{"djmd", "meta", "CAM meta", 30000, 1001, {}};
    t.samples.push_back(dji_sample(true, 19260701001ull, -1.0f));
    t.samples.push_back(dji_sample(false, 19260734367ull, -1.0f));
    const Bytes file = build_mp4({t}, 30000, 2002, 0);

    Telemetry tm;
    std::string err;
    check(telemetry_read(file.data(), file.size(), tm, err), "dji: read (" + err + ")");
    check(tm.carrier == TelemetryCarrier::DjiDvtm, "dji: carrier");
    check(tm.camera == "DJI Osmo 360" && tm.serial == "SN123", "dji: identity");
    check(close_to(tm.frame_readout, 0.024020639, 1e-12), "dji: readout");
    check(tm.accel.size() == 2 && close_to(tm.accel[0].z, -9.80665, 1e-5) && close_to(tm.accel[1].t, 0.033366, 1e-6), "dji: accel per frame");
    check(tm.orientation.size() == 6, "dji: 3 quaternions per frame");
    if (tm.orientation.size() == 6) {
        check(close_to(tm.orientation[0].t, -1.0 / 30 / 3, 1e-9) && close_to(tm.orientation[1].t, 0.0, 1e-9), "dji: attitude times use the offset");
        check(close_to(tm.orientation[3].t, 0.033366 - 1.0 / 30 / 3, 1e-6), "dji: second frame");
    }
    check(tm.gps.empty(), "dji: no gps");
    check(tm.exposure.empty(), "dji: no exposure on the Osmo");
    check(no_declared_up(tm), "dji: no attitude vertical declared on the Osmo");
}

// An Xtra 360 .XTV: the Osmo 360's messages in a track tagged xtmd.
static void test_xtra() {
    TrackSpec t{"xtmd", "meta", "CAM meta", 30000, 1001, {}};
    t.samples.push_back(dji_sample(true, 141030395ull, -1.0f, "dvtm_dh2501.proto", "XTRA 360"));
    t.samples.push_back(dji_sample(false, 141063762ull, -1.0f));
    const Bytes file = build_mp4({t}, 30000, 2002, 0);

    Telemetry tm;
    std::string err;
    check(telemetry_read(file.data(), file.size(), tm, err), "xtra: read (" + err + ")");
    check(tm.carrier == TelemetryCarrier::DjiDvtm, "xtra: an xtmd track is read as djmd");
    check(tm.camera == "XTRA 360" && tm.serial == "SN123", "xtra: identity, not prefixed DJI");
    check(tm.accel.size() == 2 && close_to(tm.accel[0].z, -9.80665, 1e-5), "xtra: accel at the Osmo's field");
    check(tm.orientation.size() == 6, "xtra: attitude");
    check(close_to(tm.lens_focal, 1061.5, 1e-3), "xtra: clip focal");
    bool verified = false;
    for (const std::string& n : tm.notes) verified = verified || n == "dvtm proto dvtm_dh2501.proto";
    check(verified, "xtra: layout verified");
    const fs::path path = fs::temp_directory_path() / "sfm_telemetry_test_xtra.xtv";
    std::ofstream(path, std::ios::binary).write((const char*)file.data(), (std::streamsize)file.size());
    check(video_camera(path.string()).camera == "XTRA 360", "xtra: video_camera");
    fs::remove(path);
}

// An Avata 360 frame, numbered as the real ones read. 3.2.10 is Osmo-shaped
// on purpose: the real 4-byte payload does not parse, so it cannot catch an
// Avata reader that takes it as accel.
static Bytes avata_sample(const char* proto, bool with_clip, uint64_t ts_us) {
    Bytes out;
    if (with_clip) {
        Bytes hdr = cat({pb_str(1, proto), pb_str(5, "SN9"), pb_str(6, "01.00.06.00"), pb_str(10, "DJI Avata360")});
        Bytes clip = cat({pb_bytes(1, hdr), pb_bytes(4, pb_v(1, 21203282)), pb_bytes(8, pb_v(1, 4000)),
                          pb_bytes(9, pb_f32(1, 59.94f)), pb_bytes(10, pb_v(1, 18446744073709551061ull)),
                          pb_bytes(11, pb_v(1, 4207))});
        put_raw(out, pb_bytes(1, clip));
    }
    Bytes shutter; pb_varint(shutter, 1); pb_varint(shutter, 5000);
    Bytes cam = cat({pb_bytes(3, pb_f32(1, 800.0f)), pb_bytes(4, pb_bytes(1, shutter)), pb_bytes(6, pb_v(1, 6217)),
                     pb_bytes(10, cat({pb_f32(2, 0), pb_f32(3, 0), pb_f32(4, -1.0f)})),
                     pb_bytes(11, pb_f32(1, 325.291f))});
    Bytes quat = cat({pb_f32(1, 1.0f), pb_f32(2, 0), pb_f32(3, 0), pb_f32(4, 0)});
    Bytes att = cat({pb_v(1, ts_us - 770), pb_v(2, 10239), pb_bytes(3, quat), pb_bytes(3, quat), pb_bytes(3, quat)});
    Bytes coord = cat({pb_f64(2, 42.2174447), pb_f64(3, -83.6715616)});
    Bytes pos = cat({pb_bytes(4, cat({pb_bytes(1, coord), pb_v(2, 325291), pb_v(4, 1)})),
                     pb_bytes(5, cat({pb_f32(1, 36700.0f), pb_v(2, 1)}))});
    Bytes frame = cat({pb_bytes(1, pb_v(2, ts_us)), pb_bytes(2, cam), pb_bytes(3, pb_bytes(2, pb_bytes(1, att))),
                       pb_bytes(4, pos)});
    put_raw(out, pb_bytes(3, frame));
    return out;
}

static Telemetry read_samples(const std::vector<Bytes>& samples, const std::string& tag) {
    TrackSpec t{"djmd", "meta", "CAM meta", 60000, 1001, samples};
    const Bytes file = build_mp4({t}, 60000, (uint32_t)(1001 * samples.size()), 0);
    Telemetry tm;
    std::string err;
    check(telemetry_read(file.data(), file.size(), tm, err), tag + "read (" + err + ")");
    return tm;
}

static bool has_note(const Telemetry& tm, const std::string& needle, bool exact) {
    for (const std::string& n : tm.notes)
        if (exact ? n == needle : n.find(needle) != std::string::npos) return true;
    return false;
}

static Bytes kandao_field(const char* name, const char* type, uint32_t count, const Bytes& data) {
    Bytes b(40, 0);
    std::memcpy(b.data(), name, std::strlen(name));
    std::memcpy(b.data() + 32, type, std::strlen(type));
    put_le32(b, count);
    put_raw(b, data);
    return b;
}

static Bytes kandao_box(const char* type, const std::vector<Bytes>& fields) {
    Bytes p;
    put_le32(p, (uint32_t)fields.size());
    for (const Bytes& f : fields) put_raw(p, f);
    return box(type, p);
}

static Bytes kandao_chars(const char* name, const char* s) {
    Bytes d; put_str(d, s); put_u8(d, 0);
    return kandao_field(name, "CHAR", (uint32_t)d.size(), d);
}

// One GPS record: 28 bytes after the log's 0xffffffff mark, 20 with no
// altitude, 36 (GPSX) with a UTC time in ms after the u32 one.
static Bytes kandao_fix(size_t size, uint32_t ms, double lat, double lon, double alt, uint64_t utc_ms = 0) {
    Bytes b;
    put_le32(b, ms);
    if (size == 36) put_le64(b, utc_ms);
    put_lef64(b, lat); put_lef64(b, lon);
    if (size != 20) put_lef64(b, alt);
    return b;
}

// `imu_f` is INFO's V_IMU_F; a negative one leaves the ranges out as well.
// `gps` is the GPS log's bytes, under `gps_name`.
// `late` writes the second IMU record after the third, as firmware 1.0.1 can.
static Bytes kandao_file(int imu_f, bool with_pts, const Bytes& gps = Bytes(20, 0),
                         const char* gps_name = "GPS", bool late = false) {
    const uint64_t first_frame = 5000000;   // microseconds
    Bytes imu;
    for (int k = 0; k < 4; k++) {
        const int i = late && k == 1 ? 2 : late && k == 2 ? 1 : k;
        put_le64(imu, first_frame - 1000 + 1000 * i);
        put_le16(imu, (uint16_t)(int16_t)(-16384 + i)); put_le16(imu, 0); put_le16(imu, 8192);
        put_le16(imu, 0); put_le16(imu, (uint16_t)(int16_t)-2048); put_le16(imu, 1024);
    }
    Bytes pts; put_le64(pts, first_frame); put_le64(pts, first_frame + 40000);
    Bytes unit; put_le32(unit, 1);
    std::vector<Bytes> var = {kandao_field("PTS_UNIT", "U32", 1, unit)};
    if (imu_f >= 0)
        var.push_back(kandao_chars("INFO", ("V_FPS=25.0 V_IMU_F=" + std::to_string(imu_f) +
                                            " V_G_RANGE=2000 V_A_RANGE=16 V_VERSION=3").c_str()));
    if (with_pts) var.push_back(kandao_field("PTS", "U64", 2, pts));
    var.push_back(kandao_field("IMU", "U8", (uint32_t)imu.size(), imu));
    var.push_back(kandao_field(gps_name, "U8", (uint32_t)gps.size(), gps));
    Bytes exp; put_le32(exp, 5000); put_le32(exp, 33333); put_le32(exp, 5040); put_le32(exp, 1250);
    var.push_back(kandao_field("EXP", "U8", (uint32_t)exp.size(), exp));

    Bytes file = build_mp4({}, 1000, 80, 0);
    Bytes ev; put_lef64(ev, -1.0 / 3.0);
    put_raw(file, kandao_box("kfix", {kandao_chars("PRODUCT", "QooCam 3 Ultra"), kandao_field("EV", "DOUBLE", 1, ev),
                                      kandao_chars("SN", "QU0001"), kandao_chars("SW_VER", "V1.1.2.15")}));
    put_raw(file, kandao_box("kvar", var));
    return file;
}

static void test_kandao() {
    Telemetry tm;
    std::string err;
    Bytes file = kandao_file(6, true);
    check(telemetry_read(file.data(), file.size(), tm, err), "kandao: read (" + err + ")");
    check(tm.carrier == TelemetryCarrier::Kandao, "kandao: carrier");
    check(tm.camera == "QooCam 3 Ultra" && tm.serial == "QU0001" && tm.firmware == "V1.1.2.15", "kandao: identity");
    check(tm.gyro.size() == 4 && tm.accel.size() == 4 && tm.gps.empty() && tm.gps_zero == 1, "kandao: counts");
    const double pi = 3.14159265358979323846;
    check(tm.gyro.size() == 4 && close_to(tm.gyro[0].x, -1000.0 * pi / 180.0, 1e-9) &&
          close_to(tm.gyro[0].z, 500.0 * pi / 180.0, 1e-9), "kandao: gyro in rad/s from the range in INFO");
    check(tm.accel.size() == 4 && close_to(tm.accel[0].y, -9.80665, 1e-9) && close_to(tm.accel[0].z, 4.903325, 1e-9),
          "kandao: accel in m/s^2 from the range in INFO");
    check(tm.gyro.size() == 4 && close_to(tm.gyro[0].t, -0.001, 1e-12) && close_to(tm.gyro[3].t, 0.002, 1e-12),
          "kandao: time counted from the first frame's PTS");
    check(tm.exposure.size() == 2 && close_to(tm.exposure[0].t, 0, 1e-12) && close_to(tm.exposure[1].t, 0.04, 1e-12) &&
          close_to(tm.exposure[0].shutter, 0.033333, 1e-12) && close_to(tm.exposure[1].shutter, 0.00125, 1e-12),
          "kandao: EXP is ms on the frames' clock and a shutter in microseconds");

    // Firmware 1.0.1: about one record a second on the frames' clock, each fix
    // written again until the next arrives.
    Bytes gps = {0xff, 0xff, 0xff, 0xff};
    put_raw(gps, kandao_fix(28, 5500, 40.761318, -73.963555, 82.1));
    put_raw(gps, kandao_fix(28, 5500, 40.761318, -73.963555, 82.1));
    put_raw(gps, kandao_fix(28, 6533, 40.761301, -73.963536, 86.9));
    put_raw(gps, kandao_fix(28, 7566, 0, 0, 0));
    file = kandao_file(6, true, gps);
    check(telemetry_read(file.data(), file.size(), tm, err) && tm.gps.size() == 2 && tm.gps_zero == 1,
          "kandao: a repeated record is one fix, and 0, 0 is no fix");
    check(tm.gps.size() == 2 && close_to(tm.gps[0].t, 0.5, 1e-9) && close_to(tm.gps[1].t, 1.533, 1e-9) &&
          tm.gps[0].fix && tm.gps[0].has_alt && close_to(tm.gps[1].alt, 86.9, 1e-12) &&
          close_to(tm.gps[1].lat, 40.761301, 1e-12) && close_to(tm.gps[1].lon, -73.963536, 1e-12),
          "kandao: 28-byte GPS records, timed on the frames' clock");

    // Firmware 1.0.0: a record per frame, stamped on some other clock.
    gps = {0xff, 0xff, 0xff, 0xff};
    put_raw(gps, kandao_fix(28, 457791600, 35.6596485, 139.7004801, 12.1));
    put_raw(gps, kandao_fix(28, 457791600, 35.6596485, 139.7004801, 12.1));
    put_raw(gps, kandao_fix(28, 457792600, 35.6596490, 139.7004810, 12.3));
    file = kandao_file(6, true, gps);
    check(telemetry_read(file.data(), file.size(), tm, err) && tm.gps.size() == 2 && close_to(tm.gps[0].t, 0, 1e-12) &&
          close_to(tm.gps[1].t, 0.04, 1e-12) && has_note(tm, "not on the frames' clock", false),
          "kandao: GPS times off the frames' clock are spread over the frames in order");

    gps = kandao_fix(20, 5500, 46.127222, 85.773012, 0);
    file = kandao_file(6, true, gps);
    check(telemetry_read(file.data(), file.size(), tm, err) && tm.gps.size() == 1 && !tm.gps[0].has_alt &&
          close_to(tm.gps[0].lon, 85.773012, 1e-12), "kandao: 20-byte GPS records have no altitude");

    gps = kandao_fix(36, 5500, 38.731875, 139.847356, 18.3, 1723894925500ull);
    file = kandao_file(6, true, gps, "GPSX");
    check(telemetry_read(file.data(), file.size(), tm, err) && tm.gps.size() == 1 &&
          close_to(tm.gps[0].unix_time, 1723894925.5, 1e-6) && close_to(tm.gps[0].alt, 18.3, 1e-12) &&
          close_to(tm.gps[0].t, 0.5, 1e-9), "kandao: GPSX records carry a UTC time");

    file = kandao_file(6, true, Bytes(20, 0), "GPS", true);
    check(telemetry_read(file.data(), file.size(), tm, err) && tm.gyro.size() == 4 &&
          close_to(tm.gyro[1].t, 0, 1e-12) && close_to(tm.gyro[2].t, 0.001, 1e-12) &&
          close_to(tm.gyro[1].x, (-16384 + 1) * 2000.0 / 32768.0 * pi / 180.0, 1e-9) &&
          has_note(tm, "out of time order 1 times", false),
          "kandao: a record written late is put back in time order with its readings");

    file = kandao_file(6, false);
    check(telemetry_read(file.data(), file.size(), tm, err) && tm.gyro.size() == 4 && close_to(tm.gyro[0].t, 0, 1e-12) &&
          has_note(tm, "no PTS table", false), "kandao: without PTS, time counts from the first sample and says so");

    for (int imu_f : {9, -1}) {
        file = kandao_file(imu_f, true);
        check(telemetry_read(file.data(), file.size(), tm, err) && tm.gyro.empty() && tm.accel.empty() &&
              has_note(tm, "IMU log not read", false),
              "kandao: a record layout or range it cannot name is not read (V_IMU_F " + std::to_string(imu_f) + ")");
    }

    file = kandao_file(6, true);
    file.resize(file.size() - 30);
    check(telemetry_read(file.data(), file.size(), tm, err) && tm.empty(), "kandao: a cut-off kvar reads as empty");
}

static void test_dji_avata() {
    const Telemetry tm = read_samples({avata_sample("dvtm_AVATA360.proto", true, 200830583ull),
                                       avata_sample("dvtm_AVATA360.proto", false, 200847283ull)}, "avata: ");
    check(tm.camera == "DJI Avata360" && tm.serial == "SN9" && close_to(tm.frame_readout, 0.021203282, 1e-12),
          "avata: identity and readout");
    // Kills the radians rule on a coord with no unit field (2418.9 deg), and GPS read at 3.4.2.
    check(tm.gps.size() == 2 && close_to(tm.gps[0].lat, 42.2174447, 1e-9) && close_to(tm.gps[0].lon, -83.6715616, 1e-9),
          "avata: GPS at 3.4.4.1, in degrees");
    check(!tm.gps.empty() && tm.gps[0].has_alt && close_to(tm.gps[0].alt, 325.291, 1e-9), "avata: abs alt in mm");
    check(!tm.gps.empty() && tm.gps[0].has_rel_alt && close_to(tm.gps[0].rel_alt, 36.7, 1e-9),
          "avata: rel alt at 3.4.5.1, f32 mm");
    check(tm.accel.empty(), "avata: 3.2.10 is not accel");
    check(tm.attitude_world_up[0] == 0 && tm.attitude_world_up[1] == 0 && tm.attitude_world_up[2] == -1,
          "avata: attitude world declared z-down");
    // Kills sensor fps read at 1.11 (every quaternion of a frame on one time).
    check(tm.orientation.size() == 6 &&
              close_to(tm.orientation[1].t - tm.orientation[0].t, 1.0 / (double)59.94f / 3, 1e-9),
          "avata: attitude spread over the frame at 1.9.1 fps");
    check(has_note(tm, "IMU fusion rate 4000 Hz, sensor 59.940 fps", true),
          "avata: rate from 1.8.1, fps from 1.9.1, no focal");
    check(!has_note(tm, "not verified", false), "avata: layout verified");
    const TelemetryCheck c = telemetry_check(tm);
    check(c.gps.count == 2 && c.gps_fix_fraction == 1, "avata: 3.4.4.4 is not a fix status");
    check(tm.exposure.size() == 2, "avata: one exposure per frame");
    if (tm.exposure.size() == 2) {
        const TelemetryExposure& e = tm.exposure[1];
        check(close_to(e.t, 0.0167, 1e-9), "avata: exposure on the frame time");
        check(e.iso == 800, "avata: ISO at 3.2.3.1, f32");
        check(close_to(e.shutter, 2e-4, 1e-12), "avata: shutter at 3.2.4.1 is n/d seconds");
        check(e.color_temp == 6217, "avata: colour temperature at 3.2.6.1, varint K");
        check(e.fnum == -1 && !e.has_ev, "avata: fnum and EV not located, left unknown");
    }
    const std::string report = telemetry_report(tm, c);
    check(report.find("exposure     : 2 frames, ISO 800..800, shutter 1/5000..1/5000 s, ct 6217..6217 K\n") !=
                  std::string::npos && report.find(", rel alt 36.7..36.7 m\n") != std::string::npos,
          "avata: report shows exposure and rel alt");
}

// An Osmo 360 II frame: the Avata's numbers, plus raw rows at 3.3.5. Both batch
// stamps are the low 32 bits of the frame clock, 800 us before the frame.
static Bytes osmo2_sample(bool with_clip, uint64_t frame_us, int rows) {
    Bytes out;
    if (with_clip) {
        Bytes hdr = cat({pb_str(1, "dvtm_OQ102.proto"), pb_str(10, "Osmo 360 II")});
        Bytes clip = cat({pb_bytes(1, hdr), pb_bytes(8, pb_v(1, 1000)), pb_bytes(9, pb_f32(1, 25.0f)),
                          pb_bytes(10, pb_v(1, 18446744073709551288ull)), pb_bytes(11, pb_v(1, 4810))});
        put_raw(out, pb_bytes(1, clip));
    }
    const uint64_t stamp = (frame_us - 800) & 0xffffffffull;
    Bytes quat = pb_bytes(3, cat({pb_f32(1, 1.0f), pb_f32(2, 0), pb_f32(3, 0), pb_f32(4, 0)}));
    Bytes row = pb_bytes(2, cat({pb_f32(1, 0.25f), pb_f32(2, 0), pb_f32(3, 0),
                                 pb_f32(4, 0), pb_f32(5, 0), pb_f32(6, -1.0f)}));
    Bytes att = cat({pb_v(1, stamp), pb_v(2, 32571)}), raw = pb_v(1, stamp);
    for (int i = 0; i < rows; i++) { put_raw(att, quat); put_raw(raw, row); }
    Bytes cam = pb_bytes(10, cat({pb_f32(2, 0), pb_f32(3, 0), pb_f32(4, -1.0f)}));
    Bytes imu = cat({pb_bytes(2, pb_bytes(1, att)), pb_bytes(5, raw)});
    put_raw(out, pb_bytes(3, cat({pb_bytes(1, pb_v(2, frame_us)), pb_bytes(2, cam), pb_bytes(3, imu)})));
    return out;
}

static void test_osmo_360_ii() {
    const uint64_t f0 = 5000000000ull;   // past 2^32 us: the stamps wrapped, the frame clock did not
    const Telemetry tm = read_samples({osmo2_sample(true, f0, 41), osmo2_sample(false, f0 + 40000, 40),
                                       osmo2_sample(false, f0 + 80000, 40)}, "osmo II: ");
    const bool sized = tm.gyro.size() == 121 && tm.accel.size() == 121 && tm.orientation.size() == 121;
    check(sized, "osmo II: one gyro, accel and quaternion per row; 3.2.10 is not accel");
    if (sized) {
        check(close_to(tm.gyro[0].x, 0.25, 1e-7) && close_to(tm.accel[0].z, -9.80665, 1e-5),
              "osmo II: gyro rad/s, accel g converted");
        check(close_to(tm.gyro[0].t, -0.0008, 1e-9) && close_to(tm.gyro[41].t, 0.0392, 1e-9),
              "osmo II: batches start at their stamps, unwrapped against the frame");
        check(close_to(tm.gyro[1].t - tm.gyro[0].t, 0.04 / 41, 1e-9) && tm.gyro[40].t < tm.gyro[41].t,
              "osmo II: 41 rows spaced by the next stamp, not run into the next batch");
        check(close_to(tm.gyro[120].t - tm.gyro[119].t, 0.001, 1e-9), "osmo II: last batch at the stated rate");
        bool shared = true;
        for (size_t i = 0; i < 121; i++)
            shared &= tm.gyro[i].t == tm.accel[i].t && tm.gyro[i].t == tm.orientation[i].t;
        check(shared, "osmo II: raw rows and quaternions share the batch times");
    }
    check(has_note(tm, "IMU fusion rate 1000 Hz, sensor 25.000 fps", true), "osmo II: Avata clip fields");
    check(tm.attitude_world_up[2] == -1, "osmo II: attitude world z-down, as the Avata");

    // The .LRF drops every other batch: a gap of two frames is not a row spacing.
    const Telemetry lrf = read_samples({osmo2_sample(true, f0, 41), osmo2_sample(false, f0 + 80000, 40)}, "osmo II lrf: ");
    check(lrf.gyro.size() == 81 && close_to(lrf.gyro[1].t - lrf.gyro[0].t, 0.001, 1e-9),
          "osmo II: a skipped batch falls back to the stated rate");
}

// An Osmo frame carrying the Avata's numbers must not be read at them.
static void test_dji_osmo_ignores_avata_fields() {
    Bytes coord = cat({pb_f64(2, 42.2174447), pb_f64(3, -83.6715616)});
    Bytes shutter; pb_varint(shutter, 1); pb_varint(shutter, 5000);
    Bytes cam = cat({pb_bytes(3, pb_f32(1, 800.0f)), pb_bytes(4, pb_bytes(1, shutter)), pb_bytes(6, pb_v(1, 6217))});
    Bytes pos = cat({pb_bytes(4, cat({pb_bytes(1, coord), pb_v(2, 325291)})), pb_bytes(5, pb_f32(1, 36700.0f))});
    Bytes decoy = pb_bytes(3, cat({pb_bytes(1, pb_v(2, 19260767733ull)), pb_bytes(2, cam), pb_bytes(4, pos)}));
    const Telemetry tm = read_samples({dji_sample(true, 19260701001ull, -1.0f), dji_sample(false, 19260734367ull, -1.0f),
                                       decoy}, "osmo decoy: ");
    check(tm.gps.empty(), "osmo decoy: Avata 3.4.4 and 3.4.5 not read on the Osmo");
    check(tm.exposure.empty(), "osmo decoy: Avata 3.2.3, 3.2.4, 3.2.6 not read on the Osmo");
    const std::string report = telemetry_report(tm, telemetry_check(tm));
    check(report.find("exposure") == std::string::npos && report.find("rel alt") == std::string::npos,
          "osmo decoy: report has no exposure or rel alt line");
    check(has_note(tm, "IMU fusion rate 1000 Hz, sensor 30.000 fps, focal 1061.5 px", true) &&
              has_note(tm, "dvtm proto dvtm_oq101.proto", true),
          "osmo decoy: Osmo clip fields unchanged");
}

// A proto nobody has checked keeps the Osmo numbers and says so.
static void test_dji_unknown_proto() {
    const Telemetry tm = read_samples({avata_sample("dvtm_wm169.proto", true, 200830583ull),
                                       avata_sample("dvtm_wm169.proto", false, 200847283ull)}, "wm169: ");
    check(tm.gps.empty() && tm.exposure.empty(), "wm169: no Avata GPS or exposure on an unknown proto");
    check(has_note(tm, "(layout not verified on a sample)", false), "wm169: layout flagged unverified");
    check(no_declared_up(tm), "wm169: no attitude vertical declared");
}

// ================
// Real Avata 360 clips, when SS_TEST_AVATA_* name them
// ================

static bool same_bits(double a, double b) { return std::memcmp(&a, &b, sizeof a) == 0; }

static bool read_file(const char* path, Telemetry& tm, const std::string& tag) {
    std::string err;
    const bool ok = telemetry_read(path, tm, err);
    check(ok, tag + "read (" + err + ")");
    return ok;
}

// Expected values are from the flight's SRT (FrameCnt 1 = djmd packet 0).
static void test_avata_flight() {
    const char* path = spirula::env("TEST_AVATA_OSV");
    if (!path) { std::printf("SKIP avata real clip (SS_TEST_AVATA_OSV unset)\n"); return; }
    Telemetry tm;
    if (!read_file(path, tm, "avata flight: ")) return;
    const TelemetryCheck c = telemetry_check(tm);
    check(tm.gps.size() == 8354, "avata flight: 8354 GPS fixes");
    if (!tm.gps.empty()) {
        const TelemetryGps& g = tm.gps[0];
        check(close_to(g.lat, 42.217445, 1e-5) && close_to(g.lon, -83.671562, 1e-5), "avata flight: first fix");
        check(close_to(g.alt, 325.291, 0.002) && close_to(g.rel_alt, 36.700, 0.001), "avata flight: altitudes");
    }
    check(!tm.exposure.empty() && tm.exposure[0].iso == 800 && tm.exposure[0].color_temp == 6217 &&
              std::fabs(std::log(5000 * tm.exposure[0].shutter)) <= std::log(1.19),
          "avata flight: first exposure ISO 800, 1/5000, 6217 K");
    check(c.orientation.rate_hz >= 3950 && c.orientation.rate_hz <= 4050, "avata flight: attitude at 4 kHz");
    check(c.gps_usable && c.gps_distinct >= 1000 && c.gps_spread_m >= 55 && c.gps_spread_m <= 70,
          "avata flight: GPS usable");
    check(!has_note(tm, "not verified", false), "avata flight: layout verified");
    check(telemetry_report(tm, c).find("GPS usable") != std::string::npos, "avata flight: verdict GPS usable");
}

// A hover, with its .LRF proxy as the oracle: the same metadata at 30 fps,
// paired to the OSV by exact frame time (both anchor on one timestamp).
static void test_avata_hover() {
    const char* osv = spirula::env("TEST_AVATA_OSV_HOVER");
    const char* lrf = spirula::env("TEST_AVATA_LRF_HOVER");
    if (!osv || !lrf) {
        std::printf("SKIP avata hover (SS_TEST_AVATA_OSV_HOVER or SS_TEST_AVATA_LRF_HOVER unset)\n");
        return;
    }
    Telemetry tm, px;
    if (!read_file(osv, tm, "avata hover: ") || !read_file(lrf, px, "avata hover lrf: ")) return;
    const TelemetryCheck c = telemetry_check(tm);
    check(tm.gps.size() == 634 && tm.exposure.size() == 634, "avata hover: 634 fixes and exposures");
    check(c.gps_distinct >= 100 && c.gps_spread_m < 1, "avata hover: GPS present, standing still");
    if (!tm.gps.empty() && !tm.exposure.empty())
        check(close_to(tm.gps[0].rel_alt, 2.600, 0.001) && close_to(tm.gps[0].alt, 237.503, 0.001) &&
                  tm.exposure[0].iso == 400,
              "avata hover: rel alt 2.6 m, alt 237.503 m, ISO 400");
    // A hover has no GPS spread: not usable is the right answer, not a reader defect.
    check(!c.gps_usable, "avata hover: GPS not usable");

    std::map<double, size_t> gps_at, exp_at;
    for (size_t i = 0; i < tm.gps.size(); i++) gps_at[tm.gps[i].t] = i;
    for (size_t i = 0; i < tm.exposure.size(); i++) exp_at[tm.exposure[i].t] = i;
    size_t pairs = 0, differ = 0;
    for (size_t j = 0; j < px.gps.size() && j < px.exposure.size(); j++) {
        const auto g = gps_at.find(px.gps[j].t);
        const auto e = exp_at.find(px.exposure[j].t);
        if (g == gps_at.end() || e == exp_at.end()) continue;
        pairs++;
        const TelemetryGps &a = tm.gps[g->second], &b = px.gps[j];
        const TelemetryExposure &x = tm.exposure[e->second], &y = px.exposure[j];
        if (!a.has_rel_alt || !b.has_rel_alt || x.iso < 0 || x.shutter < 0 || x.color_temp < 0 ||
            !same_bits(a.lat, b.lat) || !same_bits(a.lon, b.lon) || !same_bits(a.alt, b.alt) ||
            !same_bits(a.rel_alt, b.rel_alt) || !same_bits(x.iso, y.iso) || !same_bits(x.shutter, y.shutter) ||
            !same_bits(x.color_temp, y.color_temp))
            differ++;
    }
    check(px.gps.size() == 317 && pairs == 317, "avata hover: 317 LRF frames pair by exact time, got " +
                                                    std::to_string(pairs));
    check(pairs > 0 && differ == 0, "avata hover: paired frames bit-identical, " + std::to_string(differ) + " differ");
}

// ================
// DJI SRT subtitles: one cue per dialect, coordinates made up
// ================

static Telemetry read_srt(const std::string& text, const std::string& tag) {
    Telemetry tm;
    std::string err;
    check(telemetry_read((const uint8_t*)text.data(), text.size(), tm, err), tag + "read (" + err + ")");
    return tm;
}

static std::string srt_cue(int n, const char* range, const std::string& body) {
    return std::to_string(n) + "\n" + range + "\n" + body + "\n\n";
}

static void test_srt_current() {
    // A BOM and CRLF, as Windows tools leave them; FrameCnt and decimal units.
    std::string text = "\xEF\xBB\xBF";
    const char* ranges[3] = {"00:00:00,000 --> 00:00:00,033", "00:00:00,033 --> 00:00:00,066",
                             "00:00:00,066 --> 00:00:00,100"};
    for (int i = 0; i < 3; i++) {
        std::string cue = srt_cue(i + 1, ranges[i],
                                  "<font size=\"28\">FrameCnt: " + std::to_string(i + 1) + ", DiffTime: 33ms\n"
                                  "2026-01-02 10:00:00.0" + std::to_string(33 * i) + "\n"
                                  "[iso: 220] [shutter: 1/100.0] [fnum: 2.8] [ev: -0.7] [ct: 5555, tint: 0] "
                                  "[color_md: default] [ae_meter_md: 1] [dzoom_ratio: 1.00], [latitude: 10.25000" +
                                  std::to_string(i) + "] [longitude: -20.5] [rel_alt: 3.000 abs_alt: 519.726] "
                                  "[gb_yaw: -162.8 gb_pitch: 0.0 gb_roll: 0.0] [shift x: 0.00, y: 0.00] </font>");
        for (size_t k = 0; k < cue.size(); k++)
            if (cue[k] == '\n') cue.insert(k++, 1, '\r');
        text += cue;
    }
    const Telemetry tm = read_srt(text, "srt current: ");
    check(tm.carrier == TelemetryCarrier::DjiSrt && tm.gps.size() == 3 && tm.exposure.size() == 3,
          "srt current: 3 fixes and 3 exposures");
    if (tm.gps.size() == 3) {
        const TelemetryGps& g = tm.gps[2];
        check(close_to(g.t, 0.066, 1e-9) && close_to(g.lat, 10.250002, 1e-12) && close_to(g.lon, -20.5, 1e-12),
              "srt current: third fix at its cue's start");
        check(g.fix && g.has_alt && close_to(g.alt, 519.726, 1e-9) && g.has_rel_alt && close_to(g.rel_alt, 3.0, 1e-9),
              "srt current: abs_alt and rel_alt");
    }
    if (tm.exposure.size() == 3) {
        const TelemetryExposure& e = tm.exposure[0];
        check(e.iso == 220 && close_to(e.shutter, 0.01, 1e-12) && close_to(e.fnum, 2.8, 1e-12) &&
                  e.color_temp == 5555 && e.has_ev && close_to(e.ev, -0.7, 1e-12),
              "srt current: ISO, shutter, f-number, ct, EV");
    }
    check(close_to(tm.video_fps, 1 / 0.033, 1e-6) && close_to(tm.video_duration, 0.1, 1e-9), "srt current: fps, duration");
    check(has_note(tm, "gimbal angles in 3 cues", false), "srt current: gimbal angles noted");
}

static void test_srt_legacy() {
    // Mavic 2 and Air 2S, 2018-2022: spaced colons, x100 f-number, "longtitude".
    std::string m2 = srt_cue(1, "00:00:00,000 --> 00:00:00,040",
                             "<font size=\"36\">SrtCnt : 1, DiffTime : 40ms\n2020-08-12 08:55:21,745,078\n"
                             "[iso : 100] [shutter : 1/4000.0] [fnum : 280] [ev : 0] [ct : 5574] [color_md : default] "
                             "[focal_len : 280] [latitude : -30.5] [longtitude : -50.25] [altitude: 74.725998] </font>");
    Telemetry tm = read_srt(m2, "srt mavic 2: ");
    check(tm.gps.size() == 1 && close_to(tm.gps[0].lon, -50.25, 1e-12) && tm.gps[0].has_alt &&
              close_to(tm.gps[0].alt, 74.725998, 1e-9) && !tm.gps[0].has_rel_alt,
          "srt mavic 2: longtitude, altitude");
    check(tm.exposure.size() == 1 && close_to(tm.exposure[0].fnum, 2.8, 1e-12) &&
              close_to(tm.exposure[0].shutter, 1 / 4000.0, 1e-15),
          "srt mavic 2: fnum 280 is f/2.8");

    // Phantom 4 and Mavic Pro, 2016-2018: GPS(lon, lat, satellites), one cue a second.
    std::string pro = srt_cue(1, "00:00:01,000 --> 00:00:02,000",
                              "HOME(140.25,-20.5) 2017.08.05 14:11:51\nGPS(140.25,-20.5,16) BAROMETER:1.9\n"
                              "ISO:100 Shutter:60 EV: Fnum:2.2") +
                      srt_cue(2, "00:00:02,000 --> 00:00:03,000",
                              "HOME(140.25,-20.5) 2017.8.5 14:11:52\nGPS(140.2501,-20.5001,3) Hb:2.0 Hs:2.0\n"
                              "ISO:100 TV:60 EV:-1/3 IR:F2.8");
    tm = read_srt(pro, "srt mavic pro: ");
    check(tm.gps.size() == 2 && close_to(tm.gps[0].lat, -20.5, 1e-12) && close_to(tm.gps[0].lon, 140.25, 1e-12) &&
              close_to(tm.gps[0].t, 1.0, 1e-12) && !tm.gps[0].has_alt && close_to(tm.gps[0].rel_alt, 1.9, 1e-12),
          "srt mavic pro: longitude first, barometer as rel alt");
    check(tm.gps.size() == 2 && tm.gps[0].fix && !tm.gps[1].fix && close_to(tm.gps[1].rel_alt, 2.0, 1e-12),
          "srt mavic pro: 3 satellites is no fix; Hb");
    check(tm.exposure.size() == 2 && close_to(tm.exposure[0].shutter, 1 / 60.0, 1e-15) &&
              close_to(tm.exposure[0].fnum, 2.2, 1e-12) && !tm.exposure[0].has_ev &&
              close_to(tm.exposure[1].ev, -1 / 3.0, 1e-12) && close_to(tm.exposure[1].fnum, 2.8, 1e-12),
          "srt mavic pro: Shutter:60, an empty EV, TV, IR:F2.8");
    check(tm.video_fps == 0 && close_to(tm.video_duration, 3.0, 1e-12), "srt mavic pro: no frame rate at 1 Hz");

    // Mavic Mini and Phantom 4 RTK: comma-separated "key value" items.
    tm = read_srt(srt_cue(1, "00:00:00,000 --> 00:00:01,000",
                          "F/2.8, SS 30.15, ISO 260, EV -1.7, GPS (-120.5, 40.25, 17), HOME (-120.5, 40.24, 7.60m), "
                          "D 221.21m, H 200.70m, H.S 1.50m/s, V.S n/a, F.PRY (2.7\xC2\xB0, -7.0\xC2\xB0, 110.1\xC2\xB0), "
                          "G.PRY (-24.4\xC2\xB0, 0.0\xC2\xB0, 110.4\xC2\xB0)"),
                  "srt mini: ");
    check(tm.gps.size() == 1 && close_to(tm.gps[0].lat, 40.25, 1e-12) && close_to(tm.gps[0].lon, -120.5, 1e-12) &&
              close_to(tm.gps[0].rel_alt, 200.7, 1e-12) && close_to(tm.gps[0].speed, 1.5, 1e-12),
          "srt mini: GPS, H and H.S");
    check(tm.exposure.size() == 1 && close_to(tm.exposure[0].shutter, 1 / 30.15, 1e-15) &&
              close_to(tm.exposure[0].fnum, 2.8, 1e-12) && close_to(tm.exposure[0].ev, -1.7, 1e-12),
          "srt mini: F/, SS, EV");
    check(has_note(tm, "gimbal angles in 1 cues", false), "srt mini: G.PRY noted");

    // Matrice 300: GPS(lat, lon, 0.0M).
    tm = read_srt(srt_cue(1, "00:00:00,000 --> 00:00:01,000", "2022.06.21 16:06:17\nGPS(36.5,-6.25,0.0M) BAROMETER:0.3M"),
                  "srt m300: ");
    check(tm.gps.size() == 1 && close_to(tm.gps[0].lat, 36.5, 1e-12) && close_to(tm.gps[0].lon, -6.25, 1e-12) &&
              close_to(tm.gps[0].rel_alt, 0.3, 1e-12),
          "srt m300: latitude first");
}

static void test_srt_edge_cases() {
    // A Mavic Air 2 firmware wrote radians under the degree keys.
    std::string rad;
    for (int i = 0; i < 2; i++)
        rad += srt_cue(i + 1, i ? "00:00:00,033 --> 00:00:00,066" : "00:00:00,000 --> 00:00:00,033",
                       "[latitude: 0.8369817] [longitude: 0.19383" + std::to_string(i) + "] [rel_alt: 1.0 abs_alt: 9.0]");
    Telemetry tm = read_srt(rad, "srt radians: ");
    check(tm.gps.size() == 2 && close_to(tm.gps[0].lat, 0.8369817 * 180 / M_PI, 1e-9) &&
              close_to(tm.gps[0].lon, 0.193830 * 180 / M_PI, 1e-9) && has_note(tm, "radians", false),
          "srt radians: converted to degrees");

    // No fix yet: 0, 0 is dropped and counted, as for every carrier.
    tm = read_srt(srt_cue(1, "00:00:00,000 --> 00:00:00,033", "[iso: 480] [latitude: 0.000000] [longitude: 0.000000]") +
                      srt_cue(2, "00:00:00,033 --> 00:00:00,066", "[iso: 480] [latitude: 10.5] [longitude: 20.5]"),
                  "srt no fix: ");
    check(tm.gps.size() == 1 && tm.gps_zero == 1 && tm.exposure.size() == 2, "srt no fix: 0, 0 dropped");

    // A film's subtitles are SubRip too, and carry nothing.
    tm = read_srt(srt_cue(1, "00:00:01,000 --> 00:00:02,500", "Hello there.") +
                      srt_cue(2, "00:00:03,000 --> 00:00:04,000", "- General Kenobi!"),
                  "srt film: ");
    check(tm.carrier == TelemetryCarrier::None && tm.empty() && tm.exposure.empty(), "srt film: no telemetry");

    // Lines cut by the 1 MiB read chunks reassemble.
    std::string big;
    for (int i = 0; i < 12000; i++) {
        char range[64];
        std::snprintf(range, sizeof range, "%02d:%02d:%02d,%03d --> 00:59:59,999", i / 108000, i / 1800 % 60,
                      i / 30 % 60, i % 30 * 33);
        big += srt_cue(i + 1, range, "<font size=\"28\">FrameCnt: " + std::to_string(i + 1) +
                                         ", DiffTime: 33ms\n[iso: 100] [shutter: 1/50.0] [latitude: " +
                                         std::to_string(10 + i * 1e-5) + "] [longitude: 20.000000] "
                                         "[rel_alt: 1.000 abs_alt: 2.000] </font>");
    }
    tm = read_srt(big, "srt large: ");
    check(big.size() > (2u << 20) && tm.gps.size() == 12000 && close_to(tm.gps.back().lat, 10 + 11999e-5, 1e-6),
          "srt large: 12000 cues across read chunks");

    Telemetry bad;
    std::string err;
    const std::string not_srt = "1\nno time range here\n";
    check(!telemetry_read((const uint8_t*)not_srt.data(), not_srt.size(), bad, err), "srt: a number alone is not SubRip");
}

// DJI_<stamp>_D.SRT beside a video with no GPS of its own is read with it.
static void test_srt_sidecar() {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "sfm_telemetry_srt_test";
    fs::remove_all(dir);
    fs::create_directories(dir);
    auto write = [&](const std::string& name, const Bytes& b) {
        std::ofstream((dir / name).string(), std::ios::binary).write((const char*)b.data(), (std::streamsize)b.size());
    };
    Bytes srt;
    put_str(srt, (srt_cue(1, "00:00:00,000 --> 00:00:00,033", "[iso: 100] [latitude: 10.5] [longitude: 20.5] "
                                                               "[rel_alt: 1.000 abs_alt: 2.000]") +
                  srt_cue(2, "00:00:00,033 --> 00:00:00,066", "[iso: 100] [latitude: 10.6] [longitude: 20.5] "
                                                               "[rel_alt: 1.000 abs_alt: 2.000]")).c_str());
    write("DJI_0001_D.MP4", build_mp4({}, 1000, 2000, 0));
    write("DJI_0001_D.SRT", srt);

    // A CAMM track's own GPS wins over a sidecar.
    TrackSpec t{"camm", "camm", "CAMM", 1000, 100, {}};
    Bytes g; put_le16(g, 0); put_le16(g, 6);
    put_lef64(g, 1571230484.0); put_le32(g, 3); put_lef64(g, 43.5); put_lef64(g, -79.4);
    for (float v : {100.0f, 2.5f, 4.0f, 3.0f, 4.0f, 0.0f, 0.5f}) put_lef32(g, v);
    t.samples.push_back(g);
    write("DJI_0002_D.MP4", build_mp4({t}, 1000, 2000, 0));
    write("DJI_0002_D.SRT", srt);

    Telemetry tm;
    std::string err;
    check(telemetry_read((dir / "DJI_0001_D.MP4").string(), tm, err), "srt sidecar: read (" + err + ")");
    check(tm.carrier == TelemetryCarrier::DjiSrt && tm.gps.size() == 2 && tm.exposure.size() == 2 &&
              close_to(tm.video_duration, 2.0, 1e-12) && has_note(tm, "flight log read from DJI_0001_D.SRT", true),
          "srt sidecar: GPS from the SRT, duration from the movie");
    check(telemetry_read((dir / "DJI_0002_D.MP4").string(), tm, err) && tm.carrier == TelemetryCarrier::Camm &&
              tm.gps.size() == 1 && close_to(tm.gps[0].lat, 43.5, 1e-12),
          "srt sidecar: a video's own GPS is kept");
    check(telemetry_read((dir / "DJI_0001_D.SRT").string(), tm, err) && tm.carrier == TelemetryCarrier::DjiSrt &&
              tm.gps.size() == 2,
          "srt sidecar: the SRT alone");
    fs::remove_all(dir);
}

// ================
// Android capture apps: logs beside a phone video
// ================

// Frame spacing in 90 kHz ticks, uneven as a phone's is: what pairs stamps with frames.
static std::vector<uint32_t> phone_deltas(size_t n, uint32_t seed) {
    std::vector<uint32_t> d;
    for (size_t i = 0; i < n; i++) {
        seed = seed * 1103515245u + 12345u;
        d.push_back(2920 + (seed >> 16) % 9 * 20);
    }
    return d;
}

static Bytes phone_video(const std::vector<uint32_t>& deltas, uint32_t w, uint32_t h) {
    TrackSpec t{"avc1", "vide", "VideoHandle", 90000, 3000, {}};
    t.samples.assign(deltas.size(), Bytes(16, 0));
    t.deltas = deltas;
    t.width = w;
    t.height = h;
    uint64_t ticks = 0;
    for (uint32_t d : deltas) ticks += d;
    return build_mp4({t}, 1000, (uint32_t)(ticks / 90), 0);
}

// Video frame i's stamp on the phone's clock, `t0` the first's.
static std::vector<int64_t> phone_stamps(const std::vector<uint32_t>& deltas, int64_t t0) {
    std::vector<int64_t> out;
    uint64_t ticks = 0;
    for (uint32_t d : deltas) {
        out.push_back(t0 + std::llround((double)ticks * 1e9 / 90000));
        ticks += d;
    }
    return out;
}

static void write_text(const fs::path& p, const std::string& text) {
    fs::create_directories(p.parent_path());
    std::ofstream(p.string(), std::ios::binary) << text;
}

static void write_bytes(const fs::path& p, const Bytes& b) {
    fs::create_directories(p.parent_path());
    std::ofstream(p.string(), std::ios::binary).write((const char*)b.data(), (std::streamsize)b.size());
}

static Bytes pb_floats(uint32_t num, std::initializer_list<float> v) {
    Bytes b;
    for (float f : v) put_lef32(b, f);
    return pb_bytes(num, b);
}

// A stamp folder beside VID_<stamp>.mp4, its frame stamps one past the video at each end.
static void test_opencamera_sensors() {
    const fs::path dir = fs::temp_directory_path() / "sfm_telemetry_ocs_test";
    fs::remove_all(dir);
    const std::vector<uint32_t> deltas = phone_deltas(40, 0);
    const int64_t T = 300000000123457;
    std::vector<int64_t> stamps = phone_stamps(deltas, T);
    stamps.insert(stamps.begin(), T - 33333333);
    stamps.push_back(stamps.back() + 33333333);
    write_bytes(dir / "VID_20240101_120000.mp4", phone_video(deltas, 1920, 1080));
    const fs::path logs = dir / "20240101_120000";
    std::string text;
    for (int64_t st : stamps) text += std::to_string(st) + "\n";
    write_text(logs / "VID_20240101_120000_imu_timestamps.csv", text);
    std::string gyro, accel;
    for (int k = 0; k < 20; k++) {
        const std::string ts = std::to_string(T - 50000000 + k * 2452187LL);
        gyro += "0.1,0.2,-0.3," + ts + "\n";
        accel += "-1.25,9.75,1.5," + ts + "\n";
    }
    write_text(logs / "VID_20240101_120000gyro.csv", gyro);
    write_text(logs / "VID_20240101_120000accel.csv", accel + "0.5,9.8");

    Telemetry tm;
    std::string err;
    check(telemetry_read((dir / "VID_20240101_120000.mp4").string(), tm, err), "ocs: read (" + err + ")");
    check(tm.carrier == TelemetryCarrier::OpenCameraSensors && tm.gyro.size() == 20 && tm.accel.size() == 20 &&
              tm.magnet.empty() && tm.gps.empty(),
          "ocs: gyro and accelerometer from the stamp folder");
    check(tm.frame_times.size() == 40 && tm.frame_times[0] == 0 &&
              close_to(tm.frame_times[39], (double)(stamps[40] - stamps[1]) * 1e-9, 1e-9),
          "ocs: one time per video frame, from the stamps");
    check(has_note(tm, "video frame 0 is stamp 1", false),
          "ocs: the extra stamps at both ends are found by the frame spacing");
    check(close_to(tm.gyro[0].t, (double)(T - 50000000 - stamps[1]) * 1e-9, 1e-9) && close_to(tm.gyro[0].z, -0.3, 1e-12) &&
              close_to(tm.accel[0].y, 9.75, 1e-12),
          "ocs: samples timed from video frame 0, values as written");
    check(has_note(tm, "1 malformed lines skipped", false), "ocs: a cut-off last line is skipped");

    write_text(logs / "VID_20240101_120000_imu_timestamps.csv",
               std::to_string(stamps[1]) + "\n" + std::to_string(stamps[2]) + "\n");
    check(telemetry_read((dir / "VID_20240101_120000.mp4").string(), tm, err) &&
              tm.carrier == TelemetryCarrier::None && tm.empty() && tm.frame_times.empty() &&
              has_note(tm, "too few frame stamps match the video", false),
          "ocs: two valid stamps cannot establish timing for forty frames");

    write_bytes(dir / "VID_20240101_120100.mp4", phone_video(deltas, 1920, 1080));
    write_text(dir / "VID_20240101_120100_imu_timestamps.csv", "");
    check(telemetry_read((dir / "VID_20240101_120100.mp4").string(), tm, err) &&
              tm.carrier == TelemetryCarrier::None && tm.empty() &&
              has_note(tm, "OpenCamera Sensors logs beside the video not read", false),
          "ocs: logs beside the video itself, unreadable, say so");
    fs::remove_all(dir);
}

// video_meta.pb3: concatenated VideoCaptureData messages, frames numbered as the encoder wrote them.
static Bytes vic_meta(const std::vector<int64_t>& stamps, int64_t first_number, size_t count) {
    Bytes out;
    put_raw(out, pb_bytes(2, cat({pb_floats(1, {500, 500, 239.5f, 319.5f, 0}), pb_v(3, 1), pb_v(4, 1), pb_v(5, 1)})));
    put_raw(out, pb_bytes(3, cat({pb_str(1, "{Sensor name=\"G-Uncalibrated\", vendor=\"V\", type=16}"),
                                  pb_str(3, "{Sensor name=\"A-Uncalibrated\", vendor=\"V\", type=35}"),
                                  pb_f32(5, 100)})));
    for (int k = 0; k < 3; k++)
        put_raw(out, pb_bytes(4, cat({pb_v(1, (uint64_t)(stamps[0] + 10000000LL * k)),
                                      pb_floats(2, {0.1f, 0.2f, 0.3f}), pb_floats(3, {0.01f, 0.02f, 0.03f}),
                                      pb_floats(4, {0, 9.8f, 0}), pb_floats(5, {0, 0.1f, 0}), pb_v(6, 3),
                                      pb_v(7, 3)})));
    for (size_t k = 0; k < count; k++) {
        const int64_t number = first_number + (int64_t)k;
        put_raw(out, pb_bytes(5, cat({pb_v(1, (uint64_t)stamps[(size_t)number]),
                                      number ? pb_v(2, (uint64_t)number) : Bytes{}, pb_v(3, 5000000),
                                      pb_v(4, 33333333), pb_v(5, 20000000), pb_v(6, 100), pb_f32(7, 4.0f),
                                      pb_f32(8, 501.0f)})));
    }
    return out;
}

static void test_videoimucapture() {
    const fs::path dir = fs::temp_directory_path() / "sfm_telemetry_vic_test";
    fs::remove_all(dir);
    const std::vector<uint32_t> deltas = phone_deltas(6, 3);
    const std::vector<int64_t> stamps = phone_stamps(deltas, 400000000654321);
    write_bytes(dir / "a" / "video_recording.mp4", phone_video(deltas, 1080, 1440));
    write_bytes(dir / "a" / "video_meta.pb3", vic_meta(stamps, 1, 4));
    Telemetry tm;
    std::string err;
    check(telemetry_read((dir / "a" / "video_recording.mp4").string(), tm, err), "vic: read (" + err + ")");
    check(tm.carrier == TelemetryCarrier::VideoImuCapture && tm.gyro.size() == 3 && tm.accel.size() == 3 &&
              tm.exposure.size() == 4 && tm.frame_times.size() == 6,
          "vic: IMU, exposure and every video frame's time");
    check(close_to(tm.gyro[0].x, 0.09, 1e-6) && close_to(tm.gyro[0].z, 0.27, 1e-6) &&
              close_to(tm.accel[0].y, 9.7, 1e-5) && close_to(tm.gyro[1].t - tm.gyro[0].t, 0.01, 1e-9),
          "vic: the phone's drift and bias are taken off");
    check(close_to(tm.exposure[0].t, tm.frame_times[1], 1e-9) &&
              close_to(tm.frame_times[1], (double)(stamps[1] - stamps[0]) * 1e-9, 1e-9) &&
              close_to(tm.gyro[0].t, 0, 1e-9),
          "vic: a frame's number is its sample in the video");
    check(close_to(tm.exposure[0].shutter, 0.005, 1e-12) && tm.exposure[0].iso == 100 &&
              close_to(tm.frame_readout, 0.02, 1e-12) && tm.lens_focal == 500 &&
              has_note(tm, "optical image stabilisation was on", true) &&
              has_note(tm, "electronic video stabilisation was on", true) &&
              has_note(tm, "G-Uncalibrated, A-Uncalibrated", false),
          "vic: exposure, readout, the stated focal and the sensors");

    // Frame 0 carries no number: proto3 leaves a zero out.
    write_bytes(dir / "b" / "video_recording.mp4", phone_video(deltas, 1080, 1440));
    write_bytes(dir / "b" / "video_meta.pb3", vic_meta(stamps, 0, 4));
    check(telemetry_read((dir / "b" / "video_recording.mp4").string(), tm, err) &&
              tm.carrier == TelemetryCarrier::VideoImuCapture && tm.exposure.size() == 4 &&
              tm.exposure[0].t == 0 && close_to(tm.frame_times[5], (double)(stamps[5] - stamps[0]) * 1e-9, 1e-9),
          "vic: an unnumbered first frame is frame 0; the last keeps the video's spacing");
    write_bytes(dir / "b" / "unrelated.mp4", phone_video(deltas, 1080, 1440));
    check(telemetry_read((dir / "b" / "unrelated.mp4").string(), tm, err) &&
              tm.carrier == TelemetryCarrier::None && tm.empty() && tm.exposure.empty(),
          "vic: the session metadata belongs to video_recording.mp4");

    const std::vector<uint32_t> slower_deltas(6, 6000);
    write_bytes(dir / "b" / "video_recording.mp4", phone_video(slower_deltas, 1080, 1440));
    check(telemetry_read((dir / "b" / "video_recording.mp4").string(), tm, err) &&
              tm.carrier == TelemetryCarrier::None && tm.empty() && tm.exposure.empty() &&
              has_note(tm, "too few frame stamps match the video", false),
          "vic: the expected filename still needs compatible frame timing");
    fs::remove_all(dir);
}

static void test_ai_capture() {
    const fs::path dir = fs::temp_directory_path() / "sfm_telemetry_aicap_test";
    fs::remove_all(dir);
    const std::vector<uint32_t> deltas = phone_deltas(8, 1);
    const int64_t E = 500000000987654, diff = 350000000123456;
    const std::vector<int64_t> stamps = phone_stamps(deltas, E);
    write_bytes(dir / "camera_0.mp4", phone_video(deltas, 1920, 1080));
    std::string frames = "Frame, Timestamp, Time, PTS, Bytes\n", caps =
        "Frame, Timestamp, Time, SENSOR_ROLLING_SHUTTER_SKEW, SENSOR_EXPOSURE_TIME, SENSOR_SENSITIVITY, "
        "CONTROL_POST_RAW_SENSITIVITY_BOOST, LENS_APERTURE, LENS_OPTICAL_STABILIZATION_MODE, SCALER_CROP_REGION, "
        "LENS_INTRINSIC_CALIBRATION\n";
    for (size_t i = 0; i < stamps.size(); i++) {
        // The encoder's stamps: System.nanoTime, to the microsecond.
        frames += std::to_string(i + 1) + ", " + std::to_string((stamps[i] - diff) / 1000 * 1000) + ", 0.0, 0, 100\n";
        if (i == 3) continue;
        caps += std::to_string(i + 1) + ", " + std::to_string(stamps[i]) + ", 0.0, 28284300, 2000000, 200, 150, 1.8, " + (i == 5 ? "1, " : "0, ") +
                (i == 0 ? "[0|0|4000|3000], [3000.0|3000.0|0.0|0.0|0.0]" : ", ") + "\n";
    }
    write_text(dir / "camera_0_frames.csv", frames);
    write_text(dir / "camera_0_captures.csv", caps);
    write_text(dir / "capture_results.json",
               "{\n  \"clock\": {\n    \"start\": {\"elapsedRealtimeNanos\": 1, \"nanoTime\": 2},\n"
               "    \"meanDifferenceNanos\": " + std::to_string(diff) + ",\n    \"disagreementNanos\": 1850\n  }\n}\n");
    write_text(dir / "capture_info.json",
               "{\n  \"device\": {\"model\": \"Phone X\", \"api\": 31},\n"
               "  \"camera\": {\"type\": \"video\\/mp4\", \"sizes\": [{\"width\": 1, \"height\": [2, 3]}], \"on\": true,"
               " \"none\": null, \"q\": \"a \\\"b\\\" \\u00e9\"},\n"
               "  \"sensor\": {\n    \"captureConfig\": {\n      \"sensors\": {\n"
               "        \"LSM Accelerometer@1#1\": {\"runID\": 0, \"sampleRate\": 200},\n"
               "        \"LSM Gyroscope-Uncalibrated@16#1\": {\"runID\": 10, \"sampleRate\": 200},\n"
               "        \"Game Rotation Vector  Non-wakeup@15#1\": {\"runID\": 9},\n"
               "        \"gravity  Non-wakeup@9#1\": {\"runID\": 5}\n      }\n    },\n"
               "    \"recordingConfig\": {\"sensorFilePath\": \"sensors.csv\", \"locationFilePath\": \"location.csv\"}\n"
               "  }\n}\n");
    const std::string ts0 = std::to_string(E - 4000000), ts1 = std::to_string(E + 1000000);
    write_text(dir / "sensors.csv",
               "Sensor, Timestamp, Time, Accuracy, Value0, Value1, Value2, Value3, Value4\n"
               "0, " + ts0 + ", 0.0, H, 0.1, 9.8, 0.2, , \n"
               "10, " + ts0 + ", 0.0, H, 0.11, 0.22, 0.33, 0.01, 0.02, 0.03\n"
               "9, " + ts1 + ", 0.0, H, 0.0, 0.0, 0.6, 0.8\n"
               "5, " + ts1 + ", 0.0, H, 0.0, 9.8, 0.0, , \n");
    write_text(dir / "location.csv",
               "Type, Provider, Timestamp, Uncertainty, Time, Latitude, Longitude, Accuracy, Altitude, "
               "Altitude Accuracy, Speed, Speed Accuracy, Bearing, Bearing Accuracy\n"
               "fine, fused, " + ts0 + ", 0, 0.0, 10.00000000, 20.00000000, 7.334, 71.800, 1.651, 0.000, 0.0, 0.0, 0.0\n"
               "fine, fused, " + ts1 + ", 0, 1.0, 10.00000270, 20.00000160, 3.0, 71.800, 1.657, 1.5, 0.3, 45.0, 10.0\n");

    Telemetry tm;
    std::string err;
    check(telemetry_read((dir / "camera_0.mp4").string(), tm, err), "ai capture: read (" + err + ")");
    check(tm.carrier == TelemetryCarrier::AiCapture && tm.camera == "Phone X" && tm.frame_times.size() == 8 &&
              tm.gyro.size() == 1 && tm.accel.size() == 1 && tm.orientation.size() == 1 && tm.gravity.empty(),
          "ai capture: the streams picked from sensors.csv by capture_info's names");
    check(close_to(tm.gyro[0].x, 0.10, 1e-12) && close_to(tm.gyro[0].z, 0.30, 1e-12) &&
              close_to(tm.gyro[0].t, -0.004, 2e-6) && close_to(tm.accel[0].y, 9.8, 1e-12),
          "ai capture: uncalibrated gyro less its drift, timed from video frame 0");
    check(close_to(tm.frame_times[7], (double)(stamps[7] - stamps[0]) * 1e-9, 1e-6),
          "ai capture: the frames' clock moved onto the sensors'");
    check(close_to(tm.orientation[0].w, 0.8, 1e-12) && close_to(tm.orientation[0].z, 0.6, 1e-12) &&
              tm.attitude_sense == 1 && tm.attitude_world_up[2] == 1,
          "ai capture: the game rotation vector as a sensor-to-world attitude");
    check(tm.gps.size() == 2 && tm.gps[0].speed < 0 && tm.gps[0].track < 0 && tm.gps[1].speed == 1.5 &&
              tm.gps[1].track == 45 && tm.gps[1].has_alt && close_to(tm.gps[1].t, 0.001, 2e-6) &&
              has_note(tm, "location: fused fixes, horizontal accuracy 3.0-7.3 m", true),
          "ai capture: location fixes, speed and bearing only where stated");
    check(tm.exposure.size() == 7 && tm.exposure[0].iso == 300 && close_to(tm.exposure[0].shutter, 0.002, 1e-12) &&
              tm.exposure[0].fnum == 1.8 && close_to(tm.frame_readout, 0.0282843, 1e-12) &&
              close_to(tm.lens_focal, 1440, 1e-9) && has_note(tm, "1 of 8 frames have no capture record", true) &&
              has_note(tm, "optical image stabilisation was on", true) &&
              !has_note(tm, "electronic video stabilisation was on", true),
          "ai capture: exposure, readout, the focal on the video's crop, and OIS");
    fs::remove(dir / "capture_results.json");
    check(telemetry_read((dir / "camera_0.mp4").string(), tm, err) &&
              tm.carrier == TelemetryCarrier::None && tm.empty() && tm.exposure.empty() &&
              has_note(tm, "capture_results.json is missing a usable clock offset", false),
          "ai capture: different clocks require a usable offset");
    fs::remove(dir / "camera_0_captures.csv");
    fs::remove(dir / "sensors.csv");
    check(telemetry_read((dir / "camera_0.mp4").string(), tm, err) &&
              tm.carrier == TelemetryCarrier::None && tm.gps.empty() &&
              has_note(tm, "capture_results.json is missing a usable clock offset", false),
          "ai capture: the GPS clock is checked in a location-only session");

    frames = "Frame, Timestamp, Time, PTS, Bytes\n";
    for (size_t i = 0; i < stamps.size(); i++)
        frames += std::to_string(i + 1) + ", " + std::to_string(stamps[i]) + ", 0.0, 0, 100\n";
    write_text(dir / "camera_0_frames.csv", frames);
    check(telemetry_read((dir / "camera_0.mp4").string(), tm, err) &&
              tm.carrier == TelemetryCarrier::AiCapture && tm.gps.size() == 2 &&
              close_to(tm.gps[1].t, 0.001, 1e-9),
          "ai capture: an already shared clock needs no offset file");
    fs::remove_all(dir);
}

// A real flight, when SS_TEST_DJI_SRT_MP4 names a video with its .SRT beside it.
static void test_srt_flight() {
    const char* path = spirula::env("TEST_DJI_SRT_MP4");
    if (!path) { std::printf("SKIP dji srt real clip (SS_TEST_DJI_SRT_MP4 unset)\n"); return; }
    Telemetry tm;
    if (!read_file(path, tm, "srt flight: ")) return;
    const TelemetryCheck c = telemetry_check(tm);
    check(tm.carrier == TelemetryCarrier::DjiSrt && !tm.gps.empty() && tm.gps.size() == tm.exposure.size(),
          "srt flight: one fix and one exposure per cue");
    check(c.gps.rate_hz > 20 && c.gps.t_last <= tm.video_duration && tm.gps.front().has_alt && tm.gps.front().has_rel_alt,
          "srt flight: per-frame fixes with both altitudes");
    std::printf("srt flight: %zu fixes, GPS %s\n", tm.gps.size(), c.gps_usable ? "usable" : "not usable");
}

// ================
// Checks
// ================

// ================
// Lens calibration: StreamMeta.5, numbered as real Avata 360 clips read
// ================

struct DewarpSpec { float fx, fy, cx, cy, k[5], p[2], w, h, model; };

// The two lenses of a real clip; distinct in every field, so a swap shows.
static const DewarpSpec kSlave = {1046.979f, 1047.15088f, 1906.91724f, 1911.23059f,
                                  {0.0674323887f, -0.0157264061f, 0.0115848193f, -0.00665603066f, 0.000904370507f},
                                  {0.000813371211f, 0.000434809597f}, 3840, 3840, 8};
static const DewarpSpec kMaster = {1038.1936f, 1038.35229f, 1926.75354f, 1923.78381f,
                                   {0.0909626037f, -0.0467612185f, 0.0301645789f, -0.0117680114f, 0.00143191358f},
                                   {-0.000353124284f, -0.000570476695f}, 3840, 3840, 8};

// One DewarpParams: k1..k4 at 5..8, xi at 9, k5 at 15, p packed at 20, yaw
// pitch roll at 12..14, lens_model at 24.
static Bytes dewarp(const DewarpSpec& d, float yaw = -179.489f, float roll = 0.334f, float xi = 0) {
    Bytes pp;
    put_lef32(pp, d.p[0]);
    put_lef32(pp, d.p[1]);
    return cat({pb_f32(1, d.fx), pb_f32(2, d.fy), pb_f32(3, d.cx), pb_f32(4, d.cy), pb_f32(5, d.k[0]),
                pb_f32(6, d.k[1]), pb_f32(7, d.k[2]), pb_f32(8, d.k[3]), xi != 0 ? pb_f32(9, xi) : Bytes(),
                pb_f32(10, d.w), pb_f32(11, d.h), pb_f32(12, yaw), pb_f32(13, 90.159f), pb_f32(14, roll),
                pb_f32(15, d.k[4]), pb_bytes(20, pp), pb_f32(24, d.model), pb_f32(25, 34.0f)});
}

// Entries 1 and 2 hold only a temperature on every real Avata clip; `field` is
// where the product's StreamMeta keeps the pairs, `slots` the pair written.
static Bytes lens_sample(const char* proto, const Bytes& slave, const Bytes& master, const char* product = "cam",
                         uint32_t field = 5, uint32_t slots = 3) {
    Bytes hdr = cat({pb_str(1, proto), pb_str(10, product)});
    Bytes pano = slots == 1 ? Bytes() : cat({pb_bytes(1, pb_f32(25, 34.0f)), pb_bytes(2, pb_f32(25, 38.0f))});
    pano = cat({pano, pb_bytes(slots, slave), pb_bytes(slots + 1, master)});
    Bytes stream = cat({pb_bytes(1, pb_str(3, "video")), pb_bytes(3, pb_v(1, 3840)), pb_bytes(field, pano)});
    return cat({pb_bytes(1, pb_bytes(1, hdr)), pb_bytes(2, stream)});
}

static bool lens_is(const LensCalibration& l, const DewarpSpec& d) {
    bool ok = l.fx == (double)d.fx && l.fy == (double)d.fy && l.cx == (double)d.cx && l.cy == (double)d.cy &&
              l.p1 == (double)d.p[0] && l.p2 == (double)d.p[1] && l.width == (int)d.w && l.height == (int)d.h;
    for (int i = 0; i < 5; i++) ok = ok && l.k[i] == (double)d.k[i];
    return ok;
}

static const LensCalibration* on_track(const std::vector<LensCalibration>& ls, int track) {
    for (const LensCalibration& l : ls)
        if (l.track == track) return &l;
    return nullptr;
}

static std::vector<LensCalibration> lenses_of(const Bytes& b) { return djmd_lenses(b.data(), b.size()); }

static void test_dji_lenses() {
    const auto ls = lenses_of(lens_sample("dvtm_AVATA360.proto", dewarp(kSlave), dewarp(kMaster)));
    check(ls.size() == 2, "lens: two lenses in an Avata 360 header");
    const LensCalibration *t0 = on_track(ls, 0), *t1 = on_track(ls, 1);
    check(t0 && t0->lens == "master" && lens_is(*t0, kMaster), "lens: 2.5.4 is the master lens, on track 0");
    check(t1 && t1->lens == "slave" && lens_is(*t1, kSlave), "lens: 2.5.3 is the slave lens, on track 1");

    // The Osmo 360 keeps the pairs at StreamMeta 6, its master on track 1.
    check(lenses_of(lens_sample("dvtm_oq101.proto", dewarp(kSlave), dewarp(kMaster), "Osmo 360")).empty(),
          "lens: an Osmo 360 header is not read at 5");
    const auto oq = lenses_of(lens_sample("dvtm_oq101.proto", dewarp(kSlave, 179.9f, -1.18f),
                                          dewarp(kMaster, -0.08f, -0.33f), "Osmo 360", 6, 1));
    const LensCalibration *o0 = on_track(oq, 0), *o1 = on_track(oq, 1);
    check(oq.size() == 2 && o1 && o1->lens == "master" && lens_is(*o1, kMaster) && o0 && o0->lens == "slave" &&
              lens_is(*o0, kSlave),
          "lens: an Osmo 360 header read at 6, master on track 1");
    // Track 0's lens is the rig; the other is a half turn about y, rolled by
    // the 0.85 degrees between the two stated rolls.
    check(o0 && o1 && o0->has_pose && o0->rig_from_cam[0] == 1 && o1->rig_from_cam[0] < -0.999 &&
              o1->rig_from_cam[4] > 0.9998 && std::fabs(std::fabs(o1->rig_from_cam[1]) - std::sin(0.85 * M_PI / 180)) < 2e-4,
          "lens: the stated turn between the two lenses");
    // Rung 11 of the stitch ladder is the pair the vendor's player uses.
    DewarpSpec rung = kMaster;
    rung.fx = 1030;
    const Bytes ladder = cat({pb_bytes(1, dewarp(kSlave)), pb_bytes(2, dewarp(kMaster)), pb_bytes(17, dewarp(kSlave)),
                              pb_bytes(18, dewarp(rung))});
    const auto rung_ls = lenses_of(cat({pb_bytes(1, pb_bytes(1, cat({pb_str(1, "dvtm_oq101.proto"),
                                                                     pb_str(10, "Osmo 360")}))),
                                        pb_bytes(2, pb_bytes(6, ladder))}));
    check(rung_ls.size() == 2 && on_track(rung_ls, 1) && on_track(rung_ls, 1)->fx == 1030,
          "lens: rung 11 before the refined pair");
    const auto xtra = lenses_of(lens_sample("dvtm_dh2501.proto", dewarp(kSlave), dewarp(kMaster), "XTRA 360", 6, 1));
    check(xtra.size() == 2 && on_track(xtra, 1) && on_track(xtra, 1)->lens == "master" &&
              lens_is(*on_track(xtra, 1), kMaster),
          "lens: an Xtra 360 reads as an Osmo 360, master on track 1");
    check(lenses_of(lens_sample("dvtm_new.proto", dewarp(kSlave), dewarp(kMaster))).empty(),
          "lens: none read from an unknown proto");
    check(lenses_of(lens_sample("dvtm_AVATA360.proto", dewarp(kSlave, -179.489f, 0.334f, 0.9f), dewarp(kMaster)))
              .empty(),
          "lens: a unified-sphere lens (xi) is not read as this model");
    DewarpSpec zero = kMaster;
    zero.fx = 0;
    check(lenses_of(lens_sample("dvtm_AVATA360.proto", dewarp(kSlave), dewarp(zero))).empty(),
          "lens: a pair with a lens of no focal is not read");
    DewarpSpec flat = kMaster;
    flat.p[0] = flat.p[1] = 0;
    const auto legacy = lenses_of(lens_sample("dvtm_AVATA360.proto", dewarp(kSlave), dewarp(flat)));
    check(legacy.size() == 2 && legacy[0].p1 == (double)flat.k[2] && legacy[0].p2 == (double)flat.k[3] &&
              legacy[0].k[2] == 0 && legacy[0].k[3] == 0,
          "lens: no tangential pair reads k3 k4 as OpenCV's p1 p2");

    // Through a file: the header is looked for in the first samples, as for the colour.
    TrackSpec t{"djmd", "meta", "CAM meta", 60000, 1001,
                {lens_sample("dvtm_AVATA360.proto", dewarp(kSlave), dewarp(kMaster)),
                 avata_sample("dvtm_AVATA360.proto", false, 200847283ull)}};
    const Bytes file = build_mp4({t}, 60000, 2002, 0);
    const auto fl = video_lenses(file.data(), file.size());
    check(fl.size() == 2 && on_track(fl, 0) && lens_is(*on_track(fl, 0), kMaster),
          "lens: read from a file's clip header");

    // A proxy (.LRF, .XRF): both tracks' pictures resized side by side in one track.
    TrackSpec proxy{"vide", "vide", "VideoHandler", 60000, 1001, {Bytes(16, 0), Bytes(16, 0)}, 2048, 1024};
    TrackSpec meta{"xtmd", "meta", "CAM meta", 60000, 1001,
                   {lens_sample("dvtm_dh2501.proto", dewarp(kSlave), dewarp(kMaster), "XTRA 360", 6, 1),
                    dji_sample(false, 141063762ull, -1.0f)}};
    const Bytes pfile = build_mp4({proxy, meta}, 60000, 2002, 0);
    const auto px = video_lenses(pfile.data(), pfile.size());
    const double s = 1024.0 / 3840.0;
    const LensCalibration *p0 = on_track(px, 0), *p1 = on_track(px, 1);
    check(px.size() == 2 && p0 && p1 && p0->lens == "slave" && p1->lens == "master" && p1->width == 1024 &&
              p1->height == 1024 && close_to(p1->fx, kMaster.fx * s, 1e-3) &&
              close_to(p1->cy, (kMaster.cy + 0.5) * s - 0.5, 1e-3) && p1->k[0] == (double)kMaster.k[0] &&
              close_to(p0->cx, (kSlave.cx + 0.5) * s - 0.5, 1e-3),
          "lens: a proxy's halves hold each track's lens, resized about pixel centres");
}

// Real clips: values as an independent protobuf walker read them.
static void test_avata_lenses() {
    const char* flight = spirula::env("TEST_AVATA_OSV");
    const char* hover = spirula::env("TEST_AVATA_OSV_HOVER");
    if (!flight && !hover) {
        std::printf("SKIP avata lenses (SS_TEST_AVATA_OSV and SS_TEST_AVATA_OSV_HOVER unset)\n");
        return;
    }
    if (hover) {
        const auto ls = video_lenses(std::string(hover));
        check(ls.size() == 2 && on_track(ls, 0) && lens_is(*on_track(ls, 0), kMaster) && on_track(ls, 1) &&
                  lens_is(*on_track(ls, 1), kSlave),
              "avata hover: factory lenses");
    }
    if (flight) {
        const DewarpSpec m = {1038.18347f, 1038.34192f, 1927.07397f, 1924.07776f,
                              {kMaster.k[0], kMaster.k[1], kMaster.k[2], kMaster.k[3], kMaster.k[4]},
                              {kMaster.p[0], kMaster.p[1]}, 3840, 3840, 8};
        const DewarpSpec sl = {1046.1012f, 1046.27332f, 1905.30188f, 1911.14246f,
                               {kSlave.k[0], kSlave.k[1], kSlave.k[2], kSlave.k[3], kSlave.k[4]},
                               {kSlave.p[0], kSlave.p[1]}, 3840, 3840, 8};
        const auto ls = video_lenses(std::string(flight));
        check(ls.size() == 2 && on_track(ls, 0) && lens_is(*on_track(ls, 0), m) && on_track(ls, 1) &&
                  lens_is(*on_track(ls, 1), sl),
              "avata flight: factory lenses");
    }
}

static void test_checks() {
    Telemetry tm;
    tm.video_duration = 10;
    for (int i = 0; i < 1000; i++) {
        const double t = i * 0.01;
        const double th = 0.3 * std::sin(t);   // rocking about x
        // q maps sensor->world; the accelerometer reads world up (0,0,g)
        // brought into the sensor frame.
        tm.orientation.push_back({t, std::cos(th / 2), std::sin(th / 2), 0, 0});
        tm.accel.push_back({t, 0, 9.80665 * std::sin(th), 9.80665 * std::cos(th)});
        tm.gyro.push_back({t, 0.3 * std::cos(t), 0, 0});
    }
    for (int i = 0; i < 100; i++) tm.gps.push_back({i * 0.1, 0, 43.5 + i * 1e-5, -79.4, 100, true, true, 1.0, 0, 1});
    TelemetryCheck c = telemetry_check(tm);
    check(c.imu_usable, "check: synthetic IMU usable");
    check(close_to(c.accel.rate_hz, 100, 0.5) && close_to(c.accel_norm_median, 9.80665, 0.05), "check: rate and gravity norm");
    check(c.accel_in_world_spread_deg >= 0 && c.accel_in_world_spread_deg < 0.5 && c.attitude_is_sensor_to_world,
          "check: attitude sense found from gravity");
    check(c.gps_usable && c.gps_frozen_fraction == 0 && c.gps_spread_m > 5, "check: moving GPS usable");
    check(c.warnings.empty(), "check: no warnings on clean data");

    // A 1 Hz receiver logged at 10 Hz repeats 90% of its samples and is fine;
    // one jump of a kilometre is not.
    Telemetry slow = tm;
    slow.gps.clear();
    for (int i = 0; i < 100; i++) slow.gps.push_back({i * 0.1, 0, 43.5 + (i / 10) * 1e-4, -79.4, 100, true, true, 1.0, 0, 1});
    slow.gps[55].lat += 0.01;
    c = telemetry_check(slow);
    check(c.gps_usable && c.gps_distinct == 12 && c.gps_outliers == 1 && close_to(c.gps_longest_hold, 0.9, 1e-6),
          "check: slow receiver kept, jump dropped");

    // The other quaternion sense.
    for (TelemetryQuat& q : tm.orientation) { q.x = -q.x; }
    c = telemetry_check(tm);
    check(c.accel_in_world_spread_deg < 0.5 && !c.attitude_is_sensor_to_world, "check: conjugate sense found");

    // A stale fix repeated, in g, with a gap.
    Telemetry bad;
    bad.video_duration = 10;
    for (int i = 0; i < 500; i++) {
        const double t = i * 0.01 + (i > 250 ? 3.0 : 0.0);
        bad.accel.push_back({t, 0, 0, 1.0});
        bad.gyro.push_back({t, 0, 0, 0});
    }
    for (int i = 0; i < 50; i++) bad.gps.push_back({i * 0.2, 0, 43.5, -79.4, 100, true, true, 0, 0, 1});
    c = telemetry_check(bad);
    check(!c.imu_usable && !c.gps_usable, "check: bad data refused");
    check(close_to(c.gps_frozen_fraction, 1.0, 1e-9) && c.gps_distinct == 1 && c.gps_spread_m < 0.01, "check: frozen GPS measured");
    bool saw_g = false, saw_gap = false, saw_frozen = false;
    for (const std::string& w : c.warnings) {
        if (w.find("in g") != std::string::npos) saw_g = true;
        if (w.find("gap") != std::string::npos) saw_gap = true;
        if (w.find("stale") != std::string::npos) saw_frozen = true;
    }
    check(saw_g && saw_gap && saw_frozen, "check: warnings name the problems");
    const std::string report = telemetry_report(bad, c);
    check(report.find("verdict") != std::string::npos && report.find("WARNING") != std::string::npos, "report: renders");
}

static void test_rejects() {
    Telemetry tm;
    std::string err;
    const Bytes junk(64, 0x55);
    check(!telemetry_read(junk.data(), junk.size(), tm, err) && !err.empty(), "junk is refused with a reason");
    const Bytes plain = build_mp4({}, 1000, 1000, 0);
    err.clear();
    const bool ok = telemetry_read(plain.data(), plain.size(), tm, err);
    check(ok && tm.carrier == TelemetryCarrier::None && tm.empty(),
          "an MP4 without telemetry reads as empty, not as an error (" + err + ")");
}

// ================
// Entry
// ================

// `--head N` also prints the first N readings of every stream.
static void print_head(const Telemetry& tm, int n) {
    auto vecs = [&](const char* name, const std::vector<TelemetryVec>& v) {
        for (int i = 0; i < n && i < (int)v.size(); i++)
            std::printf("  %s[%d] t=%.6f  %.6f %.6f %.6f\n", name, i, v[i].t, v[i].x, v[i].y, v[i].z);
    };
    vecs("gyro", tm.gyro);
    vecs("accel", tm.accel);
    vecs("gravity", tm.gravity);
    for (int i = 0; i < n && i < (int)tm.orientation.size(); i++) {
        const TelemetryQuat& q = tm.orientation[i];
        std::printf("  quat[%d] t=%.6f  w=%.6f x=%.6f y=%.6f z=%.6f\n", i, q.t, q.w, q.x, q.y, q.z);
    }
    for (int i = 0; i < n && i < (int)tm.gps.size(); i++) {
        const TelemetryGps& g = tm.gps[i];
        std::printf("  gps[%d] t=%.3f unix=%.3f fix=%d  %.7f %.7f alt=%.3f speed=%.2f track=%.1f dop=%.2f",
                    i, g.t, g.unix_time, (int)g.fix, g.lat, g.lon, g.alt, g.speed, g.track, g.dop);
        if (g.has_rel_alt) std::printf(" rel_alt=%.3f", g.rel_alt);
        std::printf("\n");
    }
    for (int i = 0; i < n && i < (int)tm.exposure.size(); i++) {
        const TelemetryExposure& e = tm.exposure[i];
        std::printf("  exposure[%d] t=%.6f iso=%.1f shutter=%.9g ct=%.0f fnum=%.2f ev=%s\n", i, e.t, e.iso,
                    e.shutter, e.color_temp, e.fnum, e.has_ev ? std::to_string(e.ev).c_str() : "-");
    }
}

// ================
// Log profiles
// ================

// ftyp, then whatever the file wants at the top level, then a moov holding an
// mvhd and `moov_extra`.
static Bytes movie(const Bytes& top_extra, const Bytes& moov_extra) {
    Bytes ftyp_p;
    put_str(ftyp_p, "isom"); put_be32(ftyp_p, 0); put_str(ftyp_p, "isom");
    Bytes mvhd_p(96, 0);
    Bytes out = box("ftyp", ftyp_p);
    put_raw(out, top_extra);
    put_raw(out, box("moov", cat({full("mvhd", mvhd_p), moov_extra})));
    return out;
}

static VideoLogProfile log_profile_of(const Bytes& file) {
    const fs::path p = fs::temp_directory_path() / "sfm_telemetry_test_log.mp4";
    std::ofstream(p, std::ios::binary).write((const char*)file.data(), (std::streamsize)file.size());
    return video_log_profile(p.string());
}

// Each maker's marker on a file that carries nothing else, and the near misses
// that must not read as log: a log LUT on normal footage ruins every frame.
static void test_log_profile() {
    auto dji = [](const char* proto, bool nested, int mode, const char* type = "djmd") {
        const Bytes color = mode ? pb_v(1, (uint64_t)mode) : Bytes{};
        const Bytes stream = nested ? pb_bytes(2, pb_bytes(4, color)) : pb_bytes(4, color);
        const Bytes sample = cat({pb_bytes(1, pb_bytes(1, pb_str(1, proto))), pb_bytes(2, stream)});
        return build_mp4({TrackSpec{type, "meta", "CAM meta", 1000, 33, {sample}}}, 1000, 33, 0);
    };
    VideoLogProfile p = log_profile_of(dji("dvtm_ac204.proto", false, 19));
    check(p.log == "dji-d-log-m" && p.camera == "dvtm_ac204.proto", "log: Osmo Action 5 Pro D-Log M");
    check(log_profile_of(dji("dvtm_ac204.proto", false, 0)).log.empty(), "log: DJI Default");
    check(log_profile_of(dji("dvtm_oq101.proto", false, 1)).log.empty(), "log: D-Cinelike is not log");
    check(log_profile_of(dji("dvtm_oq101.proto", false, 2)).log == "dji-d-log", "log: D-Log");
    check(log_profile_of(dji("dvtm_dh2501.proto", false, 19, "xtmd")).log == "dji-d-log-m", "log: Xtra 360 D-Log M");
    check(log_profile_of(dji("dvtm_AVATA360.proto", true, 19)).log == "dji-d-log-m",
          "log: Avata 360 keeps it one level deeper");
    check(log_profile_of(dji("dvtm_AVATA360.proto", false, 19)).log.empty(),
          "log: and only there");
    check(log_profile_of(dji("dvtm_wm265e.proto", false, 19)).log.empty(),
          "log: a proto whose layout was never read is not guessed");

    auto gopro = [](const char* ptcl, bool pano) {
        Bytes dvid;
        put_be32(dvid, 1);
        Bytes prjt;
        put_str(prjt, "EACO");
        const Bytes gpmf = cat({klv_nest("DEVC", cat({klv("DVID", 'L', 4, 1, dvid), klv_str("PTCL", ptcl)})),
                                pano ? klv("PRJT", 'F', 4, 1, prjt) : Bytes{}});
        return movie({}, box("udta", box("GPMF", gpmf)));
    };
    p = log_profile_of(gopro("LOG", true));
    check(p.log == "gp-log" && p.camera == "EACO", "log: GP-Log on a MAX");
    check(log_profile_of(gopro("FLAT", true)).log.empty(), "log: FLAT is not GP-Log");
    check(log_profile_of(gopro("LOG", false)).log.empty(), "log: GP-Log on a HERO has no technical LUT");

    auto sony = [](const char* gamma, const char* primaries) {
        Bytes xml;
        put_str(xml, "<NonRealTimeMeta><AcquisitionRecord><Group name=\"CameraUnitMetadataSet\">"
                     "<Item name=\"CaptureGammaEquation\" value=\"");
        put_str(xml, gamma);
        put_str(xml, "\"/><Item name=\"CaptureColorPrimaries\" value=\"");
        put_str(xml, primaries);
        put_str(xml, "\"/></Group></AcquisitionRecord></NonRealTimeMeta>");
        return movie(full("meta", box("xml ", xml)), {});
    };
    check(log_profile_of(sony("s-log3-cine", "S-Gamut3-Cine")).log == "s-log3-cine", "log: S-Log3.Cine");
    check(log_profile_of(sony("s-log3", "S-Gamut3-Cine")).log == "s-log3-cine", "log: S-Log3 in S-Gamut3.Cine");
    check(log_profile_of(sony("s-log3", "S-Gamut3")).log.empty(), "log: S-Gamut3 is another LUT");
    check(log_profile_of(sony("rec709", "S-Gamut3-Cine")).log.empty(), "log: Cine2 primaries are not log");

    auto panasonic = [](const char* gamma) {
        Bytes keys, xml;
        put_str(keys, "com.panasonic.Semi-Pro.metadata.xml");
        put_str(xml, "<CameraUnitMetadata><Gamma><CaptureGamma>");
        put_str(xml, gamma);
        put_str(xml, "</CaptureGamma></Gamma></CameraUnitMetadata>");
        return movie({}, full("meta", cat({box("keys", keys), box("ilst", xml)})));
    };
    check(log_profile_of(panasonic("V-Log")).log == "v-log", "log: V-Log");
    check(log_profile_of(panasonic("V-LogL")).log.empty(), "log: V-Log L is another curve");
}

static int cmdTelemetryTest(int argc, char** argv) {
    if (argc > 1) {
        int rc = 0, head = 0;
        for (int i = 1; i < argc; i++) {
            if (std::strcmp(argv[i], "--head") == 0 && i + 1 < argc) { head = std::atoi(argv[++i]); continue; }
            Telemetry tm;
            std::string err;
            std::printf("==== %s\n", argv[i]);
            if (!telemetry_read(argv[i], tm, err)) {
                std::printf("error: %s\n", err.c_str());
                rc = 1;
                continue;
            }
            std::printf("%s", telemetry_report(tm, telemetry_check(tm)).c_str());
            for (const LensCalibration& l : video_lenses(std::string(argv[i]))) {
                std::printf("lens track %d (%s): %dx%d fx %.4f fy %.4f cx %.4f cy %.4f k %.7g %.7g %.7g %.7g %.7g "
                            "p %.7g %.7g\n", l.track, l.lens.c_str(), l.width, l.height, l.fx, l.fy, l.cx, l.cy,
                            l.k[0], l.k[1], l.k[2], l.k[3], l.k[4], l.p1, l.p2);
                if (l.form == LensForm::Mei) {
                    std::printf("  mei xi %.7g d", l.xi);
                    for (double d : l.mei) std::printf(" %.6g", d);
                    std::printf("%s, read to %.1f deg\n", l.mirror ? ", mirrored" : "",
                                l.fov_limit * 180 / M_PI);
                }
                if (l.has_pose) {
                    const double* R = l.rig_from_cam;
                    const double ang = std::acos(std::max(-1.0, std::min(1.0, (R[0] + R[4] + R[8] - 1) / 2)));
                    std::printf("  on the rig: turned %.3f deg, t %.2f %.2f %.2f mm, R %.5f %.5f %.5f / "
                                "%.5f %.5f %.5f / %.5f %.5f %.5f\n", ang * 180 / M_PI,
                                1e3 * l.rig_from_cam_t[0], 1e3 * l.rig_from_cam_t[1],
                                1e3 * l.rig_from_cam_t[2], R[0], R[1], R[2], R[3], R[4], R[5], R[6], R[7],
                                R[8]);
                }
                LensFit fit;
                if (lensParams(l, CamModel::ThinPrismFisheye, fit)) {
                    std::printf("  thin-prism-fisheye to %.1f deg, worst %.3f px:", fit.theta_max * 180 / M_PI,
                                fit.max_px);
                    for (double v : fit.params) std::printf(" %.7g", v);
                    std::printf("\n");
                }
            }
            const VideoLogProfile lp = video_log_profile(std::string(argv[i]));
            std::printf("log profile: %s (%s)\n", lp.log.empty() ? "none" : lp.log.c_str(),
                        lp.camera.c_str());
            if (head > 0) print_head(tm, head);
            if (tm.carrier == TelemetryCarrier::None) rc = 1;
        }
        return rc;
    }
    test_camm();
    test_gpmf();
    test_insta360(false);
    test_insta360(true);
    test_insta360_slotted();
    test_insta360_proxy();
    test_insta360_photo();
    test_kandao();
    test_kandao_lenses();
    test_dji();
    test_xtra();
    test_dji_avata();
    test_osmo_360_ii();
    test_dji_osmo_ignores_avata_fields();
    test_dji_unknown_proto();
    test_log_profile();
    test_avata_flight();
    test_avata_hover();
    test_srt_current();
    test_srt_legacy();
    test_srt_edge_cases();
    test_srt_sidecar();
    test_opencamera_sensors();
    test_videoimucapture();
    test_ai_capture();
    test_srt_flight();
    test_dji_lenses();
    test_avata_lenses();
    test_checks();
    test_rejects();
    if (fails) {
        std::printf("FAIL (%d)\n", fails);
        return 1;
    }
    std::printf("PASS\n");
    return 0;
}

int main(int argc, char** argv) { return sfmTestMain(argc, argv, cmdTelemetryTest); }
