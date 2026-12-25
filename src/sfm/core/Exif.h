// EXIF metadata: the focal-length prior and the camera identity, read straight
// from the file header.
//
// Why this exists at all: without a prior, a new camera starts at COLMAP's
// geometric guess (1.2*max(w,h) for a pinhole). On a 24 mm full-frame capture
// that guess is 6739 px against a true 3637 -- 85% long, and
// focal is the parameter the incremental mapper is least able to recover on its
// own, because a too-long focal is absorbed by distortion and a shallow
// baseline. EXIF turns that guess into a measurement for every camera that
// records one, which is most of them (D46).
//
// We parse the TIFF block ourselves rather than teaching the vendored stb_image
// about EXIF: stb hands back pixels and we only want ~six tags, the format is
// small and well specified, and keeping the vendored decoder pristine means it
// can still be updated by dropping in a new file (D5). Only the file header is
// read -- a few KB, not the image.
//
// Deliberately *not* ported: COLMAP's sensor-width database (specs.h, a few
// thousand hand-collected make/model -> sensor width rows). It is data, not an
// algorithm, and it only matters for cameras that record FocalLength but
// neither FocalLengthIn35mmFilm nor FocalPlaneXResolution. Those two cover
// every camera in our datasets; a miss just falls back to the geometric guess,
// exactly as before.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace sfm {

struct ExifData {
    bool valid = false;         // an EXIF block was found and parsed
    std::string make, model;
    double focal_mm = 0;        // Exif:FocalLength
    double focal_35mm = 0;      // Exif:FocalLengthIn35mmFilm
    double focal_plane_x_res = 0;   // Exif:FocalPlaneXResolution
    int focal_plane_unit = 0;       // Exif:FocalPlaneResolutionUnit (2=in, 3=cm, 4=mm, 5=um)
    int pixel_width = 0, pixel_height = 0;  // Exif:PixelXDimension/PixelYDimension
    int orientation = 1;        // Exif:Orientation, 1..8 (1 = stored as shown)

    double exposure_time = 0;   // Exif:ExposureTime, seconds
    double f_number = 0;        // Exif:FNumber
    double iso = 0;             // Exif:PhotographicSensitivity (+ SOS/REI/ISOSpeed fallbacks)
    // APEX forms, NaN when absent (Tv=0 means a 1 s exposure, so 0 cannot
    // mark "missing"): t = 2^-Tv, N = 2^(Av/2).
    double shutter_apex  = std::numeric_limits<double>::quiet_NaN();  // Exif:ShutterSpeedValue
    double aperture_apex = std::numeric_limits<double>::quiet_NaN();  // Exif:ApertureValue

    // GPS, from the separate IFD tag 0x8825 points at. Degrees, signed by the
    // hemisphere ref; altitude negated when GPSAltitudeRef says below sea level.
    bool has_gps = false;
    bool gps_zero = false;      // a GPS block at 0, 0: written with no fix, so not has_gps
    bool has_alt = false;
    double lat_deg = 0, lon_deg = 0, alt_m = 0;

    bool hasFocal() const { return focal_35mm > 0 || focal_mm > 0; }
};

namespace detail {

inline bool seekTo(FILE* f, uint64_t off) {
#if defined(_WIN32)
    return _fseeki64(f, (long long)off, SEEK_SET) == 0;
#else
    return fseeko(f, (off_t)off, SEEK_SET) == 0;
#endif
}

// Bounds-checked little/big-endian reader over the TIFF block. Every accessor
// returns 0 out of range, so a truncated or hostile file yields empty fields
// instead of a read past the buffer.
struct TiffReader {
    const uint8_t* p = nullptr;
    size_t n = 0;
    bool le = true;
    // Set instead of `p` for a TIFF file, which is read where it is asked for:
    // its directories often follow megabytes of pixels.
    FILE* f = nullptr;
    mutable std::vector<uint8_t> window;
    mutable size_t window_at = 0;

    const uint8_t* at(size_t o, size_t len) const {
        if (o > n || len > n - o) return nullptr;
        if (!f) return p + o;
        if (o < window_at || o + len > window_at + window.size()) {
            window.resize(std::max<size_t>(len, std::min<size_t>(4096, n - o)));
            window_at = o;
            if (!seekTo(f, o) || std::fread(window.data(), 1, window.size(), f) != window.size()) {
                window.clear();
                return nullptr;
            }
        }
        return window.data() + (o - window_at);
    }
    uint16_t u16(size_t o) const {
        const uint8_t* q = at(o, 2);
        if (!q) return 0;
        return le ? (uint16_t)(q[0] | (q[1] << 8)) : (uint16_t)((q[0] << 8) | q[1]);
    }
    uint32_t u32(size_t o) const {
        const uint8_t* q = at(o, 4);
        if (!q) return 0;
        return le ? (uint32_t)(q[0] | (q[1] << 8) | (q[2] << 16) | ((uint32_t)q[3] << 24))
                  : (uint32_t)(((uint32_t)q[0] << 24) | (q[1] << 16) | (q[2] << 8) | q[3]);
    }
};

inline size_t tiffTypeSize(uint16_t t) {
    switch (t) {
        case 1: case 2: case 6: case 7: return 1;   // BYTE, ASCII, SBYTE, UNDEFINED
        case 3: case 8: return 2;                   // SHORT, SSHORT
        case 4: case 9: case 11: case 13: return 4; // LONG, SLONG, FLOAT, IFD
        case 5: case 10: case 12: return 8;         // RATIONAL, SRATIONAL, DOUBLE
        default: return 0;
    }
}

// One IFD entry's value as a double (first component only, which is all any tag
// we read is). Returns false for types we do not decode.
inline bool tiffValue(const TiffReader& r, size_t entry, double& out) {
    uint16_t type = r.u16(entry + 2);
    uint32_t count = r.u32(entry + 4);
    if (count == 0) return false;
    size_t esz = tiffTypeSize(type);
    if (esz == 0) return false;
    size_t vo = (esz * count <= 4) ? entry + 8 : r.u32(entry + 8);
    switch (type) {
        case 1: case 7: {
            const uint8_t* q = r.at(vo, 1);
            out = q ? *q : 0;
            return q != nullptr;
        }
        case 3: out = r.u16(vo); return true;
        case 4: case 13: out = r.u32(vo); return true;   // ffmpeg points at IFDs with 13
        case 9: out = (int32_t)r.u32(vo); return true;
        case 5: {
            uint32_t num = r.u32(vo), den = r.u32(vo + 4);
            if (den == 0) return false;
            out = (double)num / den;
            return true;
        }
        case 10: {
            int32_t num = (int32_t)r.u32(vo), den = (int32_t)r.u32(vo + 4);
            if (den == 0) return false;
            out = (double)num / den;
            return true;
        }
        default: return false;
    }
}

// The first `n` components of a RATIONAL entry. tiffValue reads one, which is
// all the lens tags need; a DMS coordinate is three.
inline bool tiffRationals(const TiffReader& r, size_t entry, int n, double* out) {
    if (r.u16(entry + 2) != 5 || (int)r.u32(entry + 4) < n) return false;
    const size_t vo = (8u * (unsigned)n <= 4) ? entry + 8 : r.u32(entry + 8);
    for (int i = 0; i < n; i++) {
        const uint32_t num = r.u32(vo + 8 * (size_t)i), den = r.u32(vo + 8 * (size_t)i + 4);
        if (den == 0) return false;
        out[i] = (double)num / den;
    }
    return true;
}

inline std::string tiffString(const TiffReader& r, size_t entry) {
    uint32_t count = r.u32(entry + 4);
    if (count == 0) return {};
    size_t vo = (count <= 4) ? entry + 8 : r.u32(entry + 8);
    if (vo >= r.n) return {};
    size_t len = std::min({(size_t)count, r.n - vo, (size_t)4096});
    const uint8_t* q = r.at(vo, len);
    if (!q) return {};
    while (len > 0 && q[len - 1] == '\0') len--;
    std::string s((const char*)q, len);
    // Trailing spaces are common ("NIKON CORPORATION   ").
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.pop_back();
    return s;
}

// The GPS IFD, which numbers its own tags 1..31 -- the same numbers IFD0 uses
// for width, height and compression. It gets its own switch for that reason.
inline void parseGpsIfd(const TiffReader& r, size_t off, ExifData& out) {
    if (off + 2 > r.n) return;
    uint16_t count = r.u16(off);
    if ((size_t)count * 12 + off + 2 > r.n) count = (uint16_t)((r.n - off - 2) / 12);
    double lat[3] = {0, 0, 0}, lon[3] = {0, 0, 0}, alt = 0, v = 0;
    bool has_lat = false, has_lon = false, has_alt = false;
    char lat_ref = 0, lon_ref = 0;
    int alt_ref = 0;
    for (uint16_t i = 0; i < count; i++) {
        const size_t e = off + 2 + (size_t)i * 12;
        switch (r.u16(e)) {
            case 0x0001: { std::string s = tiffString(r, e); if (!s.empty()) lat_ref = s[0]; } break;
            case 0x0002: has_lat = tiffRationals(r, e, 3, lat); break;
            case 0x0003: { std::string s = tiffString(r, e); if (!s.empty()) lon_ref = s[0]; } break;
            case 0x0004: has_lon = tiffRationals(r, e, 3, lon); break;
            case 0x0005: if (tiffValue(r, e, v)) alt_ref = (int)v; break;
            case 0x0006: has_alt = tiffRationals(r, e, 1, &alt); break;
            default: break;
        }
    }
    if (!has_lat || !has_lon || !lat_ref || !lon_ref) return;
    // Zeros are what a camera writes with no fix, not a position.
    if (lat[0] == 0 && lat[1] == 0 && lat[2] == 0 && lon[0] == 0 && lon[1] == 0 && lon[2] == 0) {
        out.gps_zero = true;
        return;
    }
    out.lat_deg = lat[0] + lat[1] / 60.0 + lat[2] / 3600.0;
    out.lon_deg = lon[0] + lon[1] / 60.0 + lon[2] / 3600.0;
    if (lat_ref == 'S' || lat_ref == 's') out.lat_deg = -out.lat_deg;
    if (lon_ref == 'W' || lon_ref == 'w') out.lon_deg = -out.lon_deg;
    out.has_alt = has_alt;
    out.alt_m = alt_ref == 1 ? -alt : alt;
    out.has_gps = true;
}

// Walk one IFD, filling `out`. `depth` guards against a file whose Exif-IFD
// pointer loops back on itself.
inline void parseIfd(const TiffReader& r, size_t off, ExifData& out, int depth) {
    if (depth > 3 || off + 2 > r.n) return;
    uint16_t count = r.u16(off);
    if ((size_t)count * 12 + off + 2 > r.n) count = (uint16_t)((r.n - off - 2) / 12);
    for (uint16_t i = 0; i < count; i++) {
        size_t e = off + 2 + (size_t)i * 12;
        uint16_t tag = r.u16(e);
        double v = 0;
        switch (tag) {
            case 0x0112:
                if (tiffValue(r, e, v) && v >= 1 && v <= 8) out.orientation = (int)v;
                break;
            case 0x010F: out.make = tiffString(r, e); break;
            case 0x0110: out.model = tiffString(r, e); break;
            case 0x8769:  // Exif sub-IFD, where the lens tags live
                if (tiffValue(r, e, v) && v > 0) parseIfd(r, (size_t)v, out, depth + 1);
                break;
            case 0x8825:  // GPS IFD; a separate walk, not this switch
                if (tiffValue(r, e, v) && v > 0) parseGpsIfd(r, (size_t)v, out);
                break;
            case 0x829A: if (tiffValue(r, e, v) && v > 0) out.exposure_time = v; break;
            case 0x829D: if (tiffValue(r, e, v) && v > 0) out.f_number = v; break;
            case 0x8827: if (tiffValue(r, e, v) && v > 0) out.iso = v; break;
            // SOS / REI / ISOSpeed, also where ISOSpeedRatings stops at 65535
            case 0x8831: case 0x8832: case 0x8833:
                if ((out.iso == 0 || out.iso >= 65535) && tiffValue(r, e, v) && v > 0)
                    out.iso = v;
                break;
            case 0x9201: if (tiffValue(r, e, v)) out.shutter_apex = v; break;
            case 0x9202: if (tiffValue(r, e, v)) out.aperture_apex = v; break;
            case 0x920A: if (tiffValue(r, e, v)) out.focal_mm = v; break;
            case 0xA405: if (tiffValue(r, e, v)) out.focal_35mm = v; break;
            case 0xA20E: if (tiffValue(r, e, v)) out.focal_plane_x_res = v; break;
            case 0xA210: if (tiffValue(r, e, v)) out.focal_plane_unit = (int)v; break;
            case 0xA002: if (tiffValue(r, e, v)) out.pixel_width = (int)v; break;
            case 0xA003: if (tiffValue(r, e, v)) out.pixel_height = (int)v; break;
            default: break;
        }
    }
}

}  // namespace detail

// Parse a TIFF block (starting at the "II"/"MM" byte-order mark).
inline ExifData parseExifTiff(const uint8_t* data, size_t size) {
    ExifData out;
    if (size < 8) return out;
    detail::TiffReader r;
    r.p = data;
    r.n = size;
    if (data[0] == 'I' && data[1] == 'I') r.le = true;
    else if (data[0] == 'M' && data[1] == 'M') r.le = false;
    else return out;
    if (r.u16(2) != 42) return out;
    uint32_t ifd0 = r.u32(4);
    if (ifd0 == 0 || ifd0 >= size) return out;
    detail::parseIfd(r, ifd0, out, 0);
    out.valid = true;
    return out;
}

namespace detail {

// The first APP1 segment whose payload starts with `sig`, `sig` included. The
// marker chain is SEEKED -- a dataset parse asks every image for its
// Orientation, and a fixed prefix would read megabytes per image.
inline std::vector<uint8_t> readApp1Segment(const std::string& path, const char* sig,
                                            size_t sig_len) {
    std::vector<uint8_t> seg_buf;
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return seg_buf;
    auto at = [f](long off, void* dst, size_t n) {
        return std::fseek(f, off, SEEK_SET) == 0 && std::fread(dst, 1, n, f) == n;
    };
    uint8_t hdr[2];
    long o = 2;
    if (!at(0, hdr, 2) || hdr[0] != 0xFF || hdr[1] != 0xD8) { fclose(f); return seg_buf; }
    while (at(o, hdr, 2)) {
        if (hdr[0] != 0xFF) break;
        const uint8_t marker = hdr[1];
        // 0xFF is also the fill byte writers pad with before a marker.
        if (marker == 0xFF) { o += 1; continue; }
        if (marker == 0xD8 || marker == 0x01 || (marker >= 0xD0 && marker <= 0xD7)) {
            o += 2;
            continue;
        }
        if (marker == 0xDA || marker == 0xD9) break;  // scan data / end: no more metadata
        if (!at(o + 2, hdr, 2)) break;
        const size_t seg = (size_t)(hdr[0] << 8 | hdr[1]);
        if (seg < 2) break;
        // APP1 carries both Exif and XMP, so a segment of the other kind keeps
        // the walk going rather than ending it.
        if (marker == 0xE1 && seg >= 2 + sig_len) {
            seg_buf.resize(sig_len);
            if (!at(o + 4, seg_buf.data(), sig_len)) break;
            if (std::memcmp(seg_buf.data(), sig, sig_len) == 0) {
                seg_buf.resize(seg - 2);
                const bool whole = at(o + 4, seg_buf.data(), seg_buf.size());
                fclose(f);
                if (!whole) seg_buf.clear();
                return seg_buf;
            }
            seg_buf.clear();
        }
        o += 2 + (long)seg;
    }
    fclose(f);
    seg_buf.clear();
    return seg_buf;
}

}  // namespace detail

// A JPEG's APP1 Exif segment, "Exif\0\0" and the TIFF block after it; empty
// when there is none.
inline std::vector<uint8_t> readExifSegment(const std::string& path) {
    return detail::readApp1Segment(path, "Exif\0\0", 6);
}

// A PNG's eXIf chunk in the same form; empty when none comes before the pixels.
inline std::vector<uint8_t> readPngExif(const std::string& path) {
    std::vector<uint8_t> out;
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return out;
    uint8_t h[8];
    bool more = std::fread(h, 1, 8, f) == 8 && std::memcmp(h, "\x89PNG\r\n\x1a\n", 8) == 0;
    while (more && std::fread(h, 1, 8, f) == 8 && std::memcmp(h + 4, "IDAT", 4) != 0) {
        const uint32_t n = (uint32_t)h[0] << 24 | (uint32_t)h[1] << 16 | (uint32_t)h[2] << 8 | h[3];
        if (std::memcmp(h + 4, "eXIf", 4) == 0 && n <= 65535) {
            out = {'E', 'x', 'i', 'f', 0, 0};
            out.resize(6 + (size_t)n);
            if (std::fread(out.data() + 6, 1, n, f) != n) out.clear();
            break;
        }
        more = n < 0x7fffffffu - 4 && std::fseek(f, (long)n + 4, SEEK_CUR) == 0;
    }
    fclose(f);
    return out;
}

// A JPEG's XMP packet, the text after the namespace header; empty when there
// is none.
inline std::string readXmpPacket(const std::string& path) {
    static const char kSig[] = "http://ns.adobe.com/xap/1.0/";   // the NUL is part of it
    const std::vector<uint8_t> seg = detail::readApp1Segment(path, kSig, sizeof kSig);
    if (seg.size() <= sizeof kSig) return {};
    return std::string((const char*)seg.data() + sizeof kSig, seg.size() - sizeof kSig);
}

// A TIFF file's first directory is its EXIF block. Orientation is dropped: no
// reader turns a TIFF's pixels, so all of them take the stored ones, as for a PNG.
inline ExifData readTiffFileExif(const std::string& path) {
    ExifData out;
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return out;
    uint8_t h[8];
    const bool tiff = std::fread(h, 1, 8, f) == 8 &&
                      ((h[0] == 'I' && h[1] == 'I' && h[2] == 42 && h[3] == 0) ||
                       (h[0] == 'M' && h[1] == 'M' && h[2] == 0 && h[3] == 42));
    long long size = -1;
#if defined(_WIN32)
    if (tiff && _fseeki64(f, 0, SEEK_END) == 0) size = _ftelli64(f);
#else
    if (tiff && fseeko(f, 0, SEEK_END) == 0) size = (long long)ftello(f);
#endif
    if (size > 8) {
        detail::TiffReader r;
        r.f = f;
        r.n = (size_t)size;
        r.le = h[0] == 'I';
        const uint32_t ifd0 = r.u32(4);
        if (ifd0 >= 8 && ifd0 < r.n) {
            detail::parseIfd(r, ifd0, out, 0);
            out.orientation = 1;
            out.valid = true;
        }
    }
    fclose(f);
    return out;
}

// GPS from `photo.jpg.xmp` or `photo.xmp`: exif: properties, `DDD,MM.mmmK` or
// signed decimal degrees. GPSAltitudeRef 1 is below sea level; false leaves `out`.
namespace detail {

inline bool xmpProperty(const std::string& xmp, const std::string& name, std::string& out) {
    auto trim = [](std::string v) {
        const char* ws = " \t\r\n";
        const size_t a = v.find_first_not_of(ws);
        if (a == std::string::npos) return std::string();
        return v.substr(a, v.find_last_not_of(ws) - a + 1);
    };
    for (size_t p = xmp.find(name); p != std::string::npos; p = xmp.find(name, p + 1)) {
        const size_t after = p + name.size();
        if (after >= xmp.size()) break;
        if (xmp[after] == '=') {
            size_t q = after + 1;
            while (q < xmp.size() && (xmp[q] == ' ' || xmp[q] == '\t' || xmp[q] == '\n' || xmp[q] == '\r')) q++;
            if (q >= xmp.size() || (xmp[q] != '"' && xmp[q] != '\'')) continue;
            const size_t end = xmp.find(xmp[q], q + 1);
            if (end == std::string::npos) return false;
            out = trim(xmp.substr(q + 1, end - q - 1));
            return !out.empty();
        }
        if (xmp[after] == '>' && p > 0 && xmp[p - 1] == '<') {
            const size_t end = xmp.find('<', after + 1);
            if (end == std::string::npos) return false;
            out = trim(xmp.substr(after + 1, end - after - 1));
            return !out.empty();
        }
    }
    return false;
}

// std::stod's leading number without its exceptions, which the browser
// telemetry module is built without.
inline bool parseXmpNumber(const std::string& s, double& v) {
    char* end = nullptr;
    errno = 0;
    const double x = std::strtod(s.c_str(), &end);
    if (end == s.c_str() || errno == ERANGE) return false;
    v = x;
    return true;
}

inline bool parseXmpCoordinate(const std::string& text, double& deg) {
    std::string s = text;
    char hemi = 0;
    if (!s.empty() && std::isalpha((unsigned char)s.back())) {
        hemi = (char)std::toupper((unsigned char)s.back());
        s.pop_back();
    }
    const size_t comma = s.find(',');
    double value = 0;
    if (comma != std::string::npos) {
        double minutes = 0;
        if (!parseXmpNumber(s.substr(0, comma), value) || !parseXmpNumber(s.substr(comma + 1), minutes)) return false;
        value += minutes / 60.0;
    } else if (!parseXmpNumber(s, value)) {
        return false;
    }
    if (hemi == 'S' || hemi == 'W') value = -std::fabs(value);
    else if (hemi == 'N' || hemi == 'E') value = std::fabs(value);
    deg = value;
    return std::isfinite(deg);
}

inline bool parseXmpRational(const std::string& text, double& v) {
    const size_t slash = text.find('/');
    if (slash == std::string::npos) return parseXmpNumber(text, v) && std::isfinite(v);
    double num = 0, den = 0;
    if (!parseXmpNumber(text.substr(slash + 1), den) || den == 0) return false;
    if (!parseXmpNumber(text.substr(0, slash), num)) return false;
    v = num / den;
    return std::isfinite(v);
}

}  // namespace detail

inline bool readSidecarGps(const std::string& image, ExifData& out) {
    const size_t slash = image.find_last_of('/');
    const size_t dot = image.find_last_of('.');
    const std::string stem = (dot != std::string::npos && (slash == std::string::npos || dot > slash))
                                 ? image.substr(0, dot) : image;
    for (const std::string& path : {image + ".xmp", stem + ".xmp"}) {
        std::ifstream f(path, std::ios::binary);
        if (!f) continue;
        const std::string xmp((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        std::string lat, lon, alt, ref;
        double lat_deg = 0, lon_deg = 0;
        if (!detail::xmpProperty(xmp, "exif:GPSLatitude", lat) ||
            !detail::xmpProperty(xmp, "exif:GPSLongitude", lon) ||
            !detail::parseXmpCoordinate(lat, lat_deg) || !detail::parseXmpCoordinate(lon, lon_deg) ||
            std::fabs(lat_deg) > 90 || std::fabs(lon_deg) > 180)
            return false;
        out.has_gps = true;
        out.gps_zero = false;
        out.lat_deg = lat_deg;
        out.lon_deg = lon_deg;
        out.has_alt = false;
        out.alt_m = 0;
        double alt_value = 0;
        if (detail::xmpProperty(xmp, "exif:GPSAltitude", alt) && detail::parseXmpRational(alt, alt_value)) {
            out.has_alt = true;
            out.alt_m = alt_value;
            if (detail::xmpProperty(xmp, "exif:GPSAltitudeRef", ref) && ref == "1")
                out.alt_m = -alt_value;
        }
        return true;
    }
    return false;
}

// Read EXIF from an image file. Anything without one comes back invalid, which
// every caller treats as "no prior".
inline ExifData readExif(const std::string& path) {
    const std::vector<uint8_t> seg = readExifSegment(path);
    if (seg.size() <= 6) return readTiffFileExif(path);
    return parseExifTiff(seg.data() + 6, seg.size() - 6);
}

// Is `name`, a '/'-separated path under the image directory, under one of
// `prefixes`? "" covers every image. What SfmConfig::exif_gps_off and
// exif_attitude_off are matched with.
inline bool exifPrefixCovers(const std::vector<std::string>& prefixes, const std::string& name) {
    for (const std::string& p : prefixes)
        if (p.empty() || (name.size() > p.size() && name.compare(0, p.size(), p) == 0 &&
                          name[p.size()] == '/'))
            return true;
    return false;
}

// ---------------------------------------------------------------------------
// Orientation
// ---------------------------------------------------------------------------

// What an Orientation tag asks for, as the transform from the STORED pixels to
// the displayed image: turn clockwise first, then mirror horizontally.
struct ExifTransform {
    int  turns_cw = 0;      // 0..3 quarter turns
    bool mirror = false;    // horizontal mirror, applied after the turns
    bool identity() const { return turns_cw == 0 && !mirror; }
};

inline ExifTransform exifTransform(int orientation) {
    switch (orientation) {
        case 2:  return {0, true};
        case 3:  return {2, false};
        case 4:  return {2, true};
        case 5:  return {1, true};
        case 6:  return {1, false};
        case 7:  return {3, true};
        case 8:  return {3, false};
        default: return {0, false};
    }
}

// Up, in the camera frame of the STORED image (x right, y down, z forward).
// A mirror leaves it where it is, which is what lets an orientation carrying
// one still fix a reconstruction's gauge without touching any pixels.
inline void exifUpInCamera(int orientation, double up[3]) {
    static const double kX[4] = {0, -1, 0, 1};
    static const double kY[4] = {-1, 0, 1, 0};
    const int t = exifTransform(orientation).turns_cw;
    up[0] = kX[t];
    up[1] = kY[t];
    up[2] = 0;
}

// The Orientation tag alone; 1 for a file that carries none.
inline int exifOrientation(const std::string& path) {
    return readExif(path).orientation;
}

// Rewrite an EXIF block to describe pixels that already carry the turn, and
// unlink the thumbnail, which is still the old way up. Every tag written is a
// SHORT or LONG inside its own IFD entry, so no offset in the block moves.
inline void exifFlattenOrientation(uint8_t* tiff, size_t size, int w, int h) {
    if (size < 8) return;
    detail::TiffReader r;
    r.p = tiff;
    r.n = size;
    if (tiff[0] == 'I' && tiff[1] == 'I') r.le = true;
    else if (tiff[0] == 'M' && tiff[1] == 'M') r.le = false;
    else return;
    if (r.u16(2) != 42) return;
    const uint32_t ifd0 = r.u32(4);
    if (ifd0 == 0 || (size_t)ifd0 + 2 > size) return;

    auto put = [&](size_t entry, uint32_t value) {
        const uint16_t type = r.u16(entry + 2);
        if (r.u32(entry + 4) != 1 || entry + 12 > size) return;
        uint8_t* v = tiff + entry + 8;
        if (type == 3) {              // SHORT: the low half of the value field
            for (int i = 0; i < 2; i++) v[r.le ? i : 1 - i] = (uint8_t)(value >> (8 * i));
        } else if (type == 4) {       // LONG
            for (int i = 0; i < 4; i++) v[r.le ? i : 3 - i] = (uint8_t)(value >> (8 * i));
        }
    };
    auto entries = [&](size_t off) {
        uint16_t n = r.u16(off);
        if ((size_t)n * 12 + off + 2 > size) n = (uint16_t)((size - off - 2) / 12);
        return n;
    };

    const uint16_t n0 = entries(ifd0);
    size_t exif_ifd = 0;
    for (uint16_t i = 0; i < n0; i++) {
        const size_t e = ifd0 + 2 + (size_t)i * 12;
        const uint16_t tag = r.u16(e);
        if (tag == 0x0112) put(e, 1);
        else if (tag == 0x8769) exif_ifd = r.u32(e + 8);
    }
    if (exif_ifd > 0 && exif_ifd + 2 <= size) {
        const uint16_t n1 = entries(exif_ifd);
        for (uint16_t i = 0; i < n1; i++) {
            const size_t e = exif_ifd + 2 + (size_t)i * 12;
            const uint16_t tag = r.u16(e);
            if (tag == 0xA002) put(e, (uint32_t)w);
            else if (tag == 0xA003) put(e, (uint32_t)h);
        }
    }
    const size_t next = ifd0 + 2 + (size_t)n0 * 12;
    if (next + 4 <= size) for (int i = 0; i < 4; i++) tiff[next + i] = 0;
}

// Zero FocalLength and FocalLengthIn35mmFilm -- both read as "unknown" -- for
// pixels they no longer describe: a 360 camera states the pinhole equivalent
// of its whole frame, and exifFocalPx would make that a KNOWN fisheye focal.
inline void exifClearFocal(uint8_t* tiff, size_t size) {
    if (size < 8) return;
    detail::TiffReader r;
    r.p = tiff;
    r.n = size;
    if (tiff[0] == 'I' && tiff[1] == 'I') r.le = true;
    else if (tiff[0] == 'M' && tiff[1] == 'M') r.le = false;
    else return;
    if (r.u16(2) != 42) return;
    auto entries = [&](size_t off) {
        uint16_t n = r.u16(off);
        if ((size_t)n * 12 + off + 2 > size) n = (uint16_t)((size - off - 2) / 12);
        return n;
    };
    const uint32_t ifd0 = r.u32(4);
    if (ifd0 == 0 || (size_t)ifd0 + 2 > size) return;
    size_t exif_ifd = 0;
    for (uint16_t i = 0, n = entries(ifd0); i < n; i++) {
        const size_t e = ifd0 + 2 + (size_t)i * 12;
        if (r.u16(e) == 0x8769) exif_ifd = r.u32(e + 8);
    }
    if (exif_ifd == 0 || exif_ifd + 2 > size) return;
    for (uint16_t i = 0, n = entries(exif_ifd); i < n; i++) {
        const size_t e = exif_ifd + 2 + (size_t)i * 12;
        const uint16_t tag = r.u16(e), type = r.u16(e + 2);
        size_t at = 0, len = 0;
        if (tag == 0xA405 && (type == 3 || type == 4)) {
            at = e + 8;
            len = type == 3 ? 2 : 4;
        } else if (tag == 0x920A && type == 5) {
            at = r.u32(e + 8);   // the numerator; the denominator stays nonzero
            len = 4;
        }
        if (len > 0 && at + len <= size) std::memset(tiff + at, 0, len);
    }
}

// ---------------------------------------------------------------------------
// Writing
// ---------------------------------------------------------------------------

// An APP1 Exif payload ("Exif\0\0" + a little-endian TIFF block) that records
// a capture exposure and nothing else. A value that is unknown (<= 0) or that
// its tag cannot hold is left out, not clamped. Empty when none is left.
inline std::vector<uint8_t> exifExposureSegment(double exposure_time, double f_number,
                                                double iso) {
    struct Entry { uint16_t tag, type; uint32_t value; };
    std::vector<Entry> entries;
    std::vector<uint32_t> rationals;
    auto rational = [&](uint16_t tag, double v) {
        if (!(v >= 2.5e-10 && v < 4e9)) return;   // 1/4e9 .. 4e9; NaN fails too
        uint32_t num, den;
        const double n = std::round(1.0 / v);
        if (v < 1 && n <= 4e9 && std::fabs(1.0 / n - v) <= 1e-3 * v) {
            num = 1;
            den = (uint32_t)n;
        } else {
            den = 1000000;
            while (den > 1 && v * den > 4e9) den /= 10;
            num = (uint32_t)std::round(v * den);
            uint32_t a = num, b = den;
            while (b) { const uint32_t r = a % b; a = b; b = r; }
            if (a > 1) { num /= a; den /= a; }
        }
        entries.push_back({tag, 5, (uint32_t)rationals.size()});
        rationals.push_back(num);
        rationals.push_back(den);
    };
    rational(0x829A, exposure_time);
    rational(0x829D, f_number);
    // ISOSpeedRatings 65535 reads as "65535 or more".
    const double s = std::round(iso);
    if (s >= 1 && s < 65535) entries.push_back({0x8827, 3, (uint32_t)s});
    if (entries.empty()) return {};
    entries.push_back({0x9000, 7, 0x30333230});   // ExifVersion "0230"

    std::vector<uint8_t> out = {'E', 'x', 'i', 'f', 0, 0};
    auto u16 = [&](uint32_t v) { out.push_back((uint8_t)v); out.push_back((uint8_t)(v >> 8)); };
    auto u32 = [&](uint32_t v) { u16(v & 0xFFFF); u16(v >> 16); };
    const uint32_t exif_ifd = 8 + 2 + 12 + 4;
    const uint32_t data = exif_ifd + 2 + 12 * (uint32_t)entries.size() + 4;
    out.insert(out.end(), {'I', 'I'});
    u16(42);
    u32(8);
    u16(1);
    u16(0x8769); u16(4); u32(1); u32(exif_ifd);
    u32(0);
    u16((uint32_t)entries.size());
    for (const Entry& e : entries) {
        u16(e.tag);
        u16(e.type);
        u32(e.type == 7 ? 4 : 1);
        u32(e.type == 5 ? data + 4 * e.value : e.value);
    }
    u32(0);
    for (uint32_t v : rationals) u32(v);
    return out;
}

// `segment`, an APP1 payload with its signature, spliced into `jpeg` behind
// the SOI. False with `jpeg` untouched when it is not a JPEG or the segment
// is past what a marker's 16-bit length addresses.
inline bool jpegInsertApp1(std::vector<uint8_t>& jpeg, const std::vector<uint8_t>& segment) {
    if (jpeg.size() < 2 || jpeg[0] != 0xFF || jpeg[1] != 0xD8 || segment.empty() ||
        segment.size() + 2 > 65535)
        return false;
    const size_t len = segment.size() + 2;
    const uint8_t head[4] = {0xFF, 0xE1, (uint8_t)(len >> 8), (uint8_t)len};
    jpeg.insert(jpeg.begin() + 2, segment.begin(), segment.end());
    jpeg.insert(jpeg.begin() + 2, head, head + 4);
    return true;
}

// The focal length in pixels of the *stored* image, or 0 if EXIF cannot say.
// COLMAP's rules (sensor/bitmap.cc ExifFocalLength), in the same order:
//
//   1. FocalLengthIn35mmFilm: by the CIPA definition this is the focal a 35 mm
//      frame (43.27 mm diagonal) would need for the same angle of view, so
//      f_px = f35 / 43.27 * image_diagonal.
//   2. FocalLength with FocalPlaneXResolution: the resolution gives sensor
//      pixels per mm directly, so f_px = f_mm * px_per_mm.
//
// One addition over COLMAP: rule 2's resolution describes the sensor readout,
// and a file that was resized after capture keeps its EXIF while its pixel
// dimensions change. When EXIF records the capture dimensions and they differ
// from the actual ones, px_per_mm is rescaled by the ratio. A no-op whenever
// they agree, which is the common case.
inline double exifFocalPx(const ExifData& e, int width, int height) {
    if (!e.valid || width <= 0 || height <= 0) return 0;
    if (e.focal_35mm > 0) {
        const double diag = std::sqrt((double)width * width + (double)height * height);
        return e.focal_35mm / 43.27 * diag;
    }
    if (e.focal_mm > 0 && e.focal_plane_x_res > 0 && e.focal_plane_unit >= 2 &&
        e.focal_plane_unit <= 5) {
        double px_per_mm = 0;
        switch (e.focal_plane_unit) {
            case 2: px_per_mm = e.focal_plane_x_res / 25.4; break;   // inches
            case 3: px_per_mm = e.focal_plane_x_res / 10.0; break;   // cm
            case 4: px_per_mm = e.focal_plane_x_res; break;          // mm
            case 5: px_per_mm = e.focal_plane_x_res * 1000.0; break; // um
            default: return 0;
        }
        if (e.pixel_width > 0 && e.pixel_width != width)
            px_per_mm *= (double)width / e.pixel_width;
        double f = e.focal_mm * px_per_mm;
        // A sanity floor/ceiling: a focal outside [0.1, 100] x the long edge is
        // a misparsed tag, not a lens, and feeding it to the mapper is worse
        // than having no prior at all.
        if (f > 0.1 * std::max(width, height) && f < 100.0 * std::max(width, height)) return f;
    }
    return 0;
}

enum ExifExposurePart : unsigned { kExifTime = 1, kExifAperture = 2, kExifIso = 4 };

// Which of the three exposure factors the file records.
inline unsigned exifExposureParts(const ExifData& e) {
    if (!e.valid) return 0;
    return (e.exposure_time > 0 || std::isfinite(e.shutter_apex) ? unsigned(kExifTime) : 0u) |
           (e.f_number > 0 || std::isfinite(e.aperture_apex) ? unsigned(kExifAperture) : 0u) |
           (e.iso > 0 ? unsigned(kExifIso) : 0u);
}

// Relative capture exposure in EV stops, log2(t / N^2 * ISO), preferring the
// direct tags over their APEX forms. Factors missing or outside `parts` count
// as 1; false when no factor is left.
inline bool exifExposureEv(const ExifData& e, double& ev,
                           unsigned parts = kExifTime | kExifAperture | kExifIso) {
    if (!e.valid) return false;
    double t = !(parts & kExifTime) ? 0
             : e.exposure_time > 0 ? e.exposure_time
             : std::isfinite(e.shutter_apex) ? std::exp2(-e.shutter_apex) : 0;
    double N = !(parts & kExifAperture) ? 0
             : e.f_number > 0 ? e.f_number
             : std::isfinite(e.aperture_apex) ? std::exp2(e.aperture_apex / 2) : 0;
    double s = (parts & kExifIso) ? e.iso : 0;
    if (t <= 0 && N <= 0 && s <= 0) return false;
    double rel = (t > 0 ? t : 1) / ((N > 0 ? N : 1) * (N > 0 ? N : 1)) * (s > 0 ? s : 1);
    if (!(rel > 0) || !std::isfinite(rel)) return false;
    ev = std::log2(rel);
    return true;
}

// The identity two images must share to be assumed the same physical camera:
// make, model and frame size. Empty when EXIF cannot identify the camera, which
// means "do not group by it".
//
// COLMAP's ExifCameraModel also puts the focal length in this string, so a zoom
// lens at 24.0 and at 25.0 mm is two cameras. That is the right instinct and the
// wrong test: EXIF quantizes the focal to whole millimetres, which is a 4% step
// at the wide end, so string equality splits one fixed lens in two while
// treating a 1.02x zoom as decisive. The focal is compared separately, with a
// tolerance (detail::exifFocalClusters, D48).
inline std::string exifCameraKey(const ExifData& e, int width, int height) {
    if (!e.valid || e.make.empty() || e.model.empty() || !e.hasFocal()) return {};
    char buf[32];
    snprintf(buf, sizeof buf, "-%dx%d", width, height);
    return e.make + "-" + e.model + buf;
}

}  // namespace sfm
