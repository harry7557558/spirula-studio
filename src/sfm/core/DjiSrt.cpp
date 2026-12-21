// DjiSrt.cpp -- see DjiSrt.h.
//
// One tolerant scan serves every dialect: a cue's text, tags removed, is read
// as `key: value`, `key value`, `key(a, b, c)` and `F/value` items, and the
// keys each dialect names a quantity by are looked up afterwards.

#include "sfm/core/DjiSrt.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>
#include <vector>

namespace sfm {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr size_t kChunk = 1u << 20;
constexpr size_t kMaxCue = 1u << 20;   // bytes of one cue's text kept

bool is_space(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }
bool is_digit(char c) { return c >= '0' && c <= '9'; }
bool is_alpha(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
bool ident_char(char c) { return is_alpha(c) || is_digit(c) || c == '_' || c == '.'; }

// "HH:MM:SS,mmm", or with '.'; advances `p` past it.
bool parse_clock(const char*& p, const char* end, double& sec) {
    long v[3] = {0, 0, 0};
    for (int k = 0; k < 3; k++) {
        const char* s = p;
        while (p < end && is_digit(*p) && p - s < 9) v[k] = v[k] * 10 + (*p++ - '0');
        if (p == s) return false;
        if (k < 2) {
            if (p >= end || *p != ':') return false;
            p++;
        }
    }
    double frac = 0, scale = 1;
    if (p < end && (*p == ',' || *p == '.')) {
        for (p++; p < end && is_digit(*p); p++)
            if (scale > 1e-9) frac += (*p - '0') * (scale *= 0.1);
    }
    sec = (double)v[0] * 3600 + (double)v[1] * 60 + (double)v[2] + frac;
    return true;
}

bool parse_range(const char* p, const char* end, double& start, double& stop) {
    if (!parse_clock(p, end, start)) return false;
    while (p < end && is_space(*p)) p++;
    if (end - p < 3 || std::memcmp(p, "-->", 3) != 0) return false;
    for (p += 3; p < end && is_space(*p); p++) {}
    return parse_clock(p, end, stop);
}

struct Item {
    std::string key;                 // lower case
    std::string value;
    std::vector<std::string> args;   // key(a, b, c)
};

std::string trimmed(const std::string& s, size_t a, size_t b) {
    while (a < b && is_space(s[a])) a++;
    while (b > a && is_space(s[b - 1])) b--;
    return s.substr(a, b - a);
}

size_t token_end(const std::string& s, size_t k) {
    while (k < s.size() && !is_space(s[k]) && !std::strchr(",;[]<", s[k])) k++;
    return k;
}

void scan_items(const std::string& s, std::vector<Item>& items) {
    items.clear();
    const size_t n = s.size();
    size_t i = 0;
    while (i < n) {
        if (s[i] == '<') {   // <font size="28">
            const size_t close = s.find('>', i);
            if (close == std::string::npos) return;
            i = close + 1;
            continue;
        }
        // "33ms" holds no key: one starts after a separator.
        if (!is_alpha(s[i]) || (i > 0 && (ident_char(s[i - 1]) || s[i - 1] == '/'))) {
            i++;
            continue;
        }
        size_t j = i;
        while (j < n && ident_char(s[j])) j++;
        size_t key_end = j;
        while (key_end > i && s[key_end - 1] == '.') key_end--;
        Item it;
        it.key = s.substr(i, key_end - i);
        for (char& c : it.key) c = (char)std::tolower((unsigned char)c);
        size_t k = j;
        while (k < n && (s[k] == ' ' || s[k] == '\t')) k++;
        if (k < n && s[k] == '(') {
            const size_t close = s.find(')', k);
            if (close == std::string::npos) return;
            for (size_t a = k + 1; a <= close;) {
                size_t b = s.find(',', a);
                if (b == std::string::npos || b > close) b = close;
                it.args.push_back(trimmed(s, a, b));
                a = b + 1;
            }
            i = close + 1;
        } else if (k < n && s[k] == ':') {
            for (k++; k < n && (s[k] == ' ' || s[k] == '\t'); k++) {}
            size_t e = token_end(s, k);
            // "EV: Fnum:2.2" -- an empty value, not the key after it.
            if (e > k && is_alpha(s[k]) && std::memchr(s.data() + k, ':', e - k)) e = k;
            it.value = s.substr(k, e - k);
            i = e;
        } else if (it.key == "f" && j < n && s[j] == '/') {
            const size_t e = token_end(s, j + 1);
            it.value = s.substr(j + 1, e - j - 1);
            i = e;
        } else if (k > j && k < n && (is_digit(s[k]) || s[k] == '-' || s[k] == '+' || s.compare(k, 3, "n/a") == 0)) {
            const size_t e = token_end(s, k);   // "SS 30.15", "H 200.70m"
            it.value = s.substr(k, e - k);
            i = e;
        } else {
            i = j;
            continue;
        }
        items.push_back(std::move(it));
    }
}

const Item* find(const std::vector<Item>& items, std::initializer_list<const char*> keys) {
    for (const char* key : keys)
        for (const Item& it : items)
            if (it.key == key) return &it;
    return nullptr;
}

// The leading number: "200.70m", "0.3M", "2.88m/s".
bool num(const std::string& s, double& v) {
    const char* p = s.c_str();
    char* e = nullptr;
    v = std::strtod(p, &e);
    return e != p && std::isfinite(v);
}

bool num_of(const Item* it, double& v) {
    if (!it) return false;
    return num(it->args.empty() ? it->value : it->args[0], v);
}

// "1/3" or "-1/3"; anything else as a number.
bool fraction(const std::string& s, double& v) {
    const size_t slash = s.find('/');
    if (slash == std::string::npos) return num(s, v);
    double a = 0, b = 0;
    if (!num(s.substr(0, slash), a) || !num(s.substr(slash + 1), b) || b == 0) return false;
    v = a / b;
    return true;
}

struct Fixes {
    std::vector<char> bracketed;   // per out.gps entry: [latitude: ...] rather than GPS(...)
    size_t cues = 0, gimbal = 0;
    double first_start = 0, last_start = 0, last_stop = 0;
    bool lat_first = false, lon_first = false, altitude_key = false;
};

void read_cue(double start, const std::vector<Item>& items, Telemetry& out, Fixes& f) {
    TelemetryGps g;
    g.t = start;
    g.fix = true;
    bool have = false, bracketed = false;
    const Item *lat = find(items, {"latitude"}), *lon = find(items, {"longitude", "longtitude"});
    if (lat && lon && num(lat->value, g.lat) && num(lon->value, g.lon)) {
        have = bracketed = true;
    } else if (const Item* gps = find(items, {"gps"}); gps && gps->args.size() >= 2) {
        double a = 0, b = 0;
        const std::string third = gps->args.size() > 2 ? gps->args[2] : std::string();
        if (num(gps->args[0], a) && num(gps->args[1], b)) {
            have = true;
            // A Matrice 300 puts latitude first and ends on "0.0M"; every
            // other GPS(...) puts longitude first, then satellites or "12.3m".
            if (!third.empty() && third.back() == 'M') {
                g.lat = a;
                g.lon = b;
                f.lat_first = true;
            } else {
                g.lon = a;
                g.lat = b;
                f.lon_first = true;
                double v = 0;
                if (!third.empty() && third.back() == 'm' && num(third, v)) {
                    g.alt = v;
                    g.has_alt = true;
                } else if (num(third, v)) {
                    g.fix = v >= 4;   // satellites in view
                }
            }
            if (std::fabs(g.lat) > 90 && std::fabs(g.lon) <= 90) std::swap(g.lat, g.lon);
        }
    }
    if (have && std::fabs(g.lat) <= 90 && std::fabs(g.lon) <= 180) {
        double v = 0;
        if (num_of(find(items, {"abs_alt"}), v)) {
            g.alt = v;
            g.has_alt = true;
        } else if (num_of(find(items, {"altitude"}), v)) {
            g.alt = v;
            g.has_alt = true;
            f.altitude_key = true;
        }
        if (num_of(find(items, {"rel_alt", "barometer", "hb", "h"}), v)) {
            g.rel_alt = v;
            g.has_rel_alt = true;
        }
        if (num_of(find(items, {"h.s"}), v) && v >= 0) g.speed = v;
        out.gps.push_back(g);
        f.bracketed.push_back(bracketed);
    }

    TelemetryExposure e;
    e.t = start;
    double v = 0;
    if (num_of(find(items, {"iso"}), v) && v > 0) e.iso = v;
    // "1/100.0" is a fraction of a second; a bare "Shutter:60" or "SS 30.15" its denominator.
    if (const Item* s = find(items, {"shutter", "ss", "tv"})) {
        if (s->value.find('/') != std::string::npos) {
            if (fraction(s->value, v) && v > 0) e.shutter = v;
        } else if (num(s->value, v) && v >= 1) {
            e.shutter = 1 / v;
        }
    }
    // "fnum: 280" is f/2.8 on 2018-2022 bodies; "IR:F2.8" carries the F.
    if (const Item* a = find(items, {"fnum", "f", "ir"})) {
        std::string s = a->value;
        if (!s.empty() && (s[0] == 'F' || s[0] == 'f')) s.erase(0, 1);
        if (num(s, v) && v > 0) e.fnum = v > 50 ? v / 100 : v;
    }
    if (const Item* ev = find(items, {"ev"}); ev && fraction(ev->value, v)) {
        e.ev = v;
        e.has_ev = true;
    }
    if (num_of(find(items, {"ct"}), v) && v > 0) e.color_temp = v;
    if (e.iso > 0 || e.shutter > 0 || e.fnum > 0 || e.color_temp > 0) out.exposure.push_back(e);

    if (find(items, {"gb_yaw", "g.pry"})) f.gimbal++;
}

// The Mavic Air 2 wrote radians under the degree keys for a while
// (DJI_SRT_Parser's deduceRadians): every fix inside +-pi/2, +-pi and
// within 0.001 of the others, which in degrees is a patch of open sea.
bool radians(const Telemetry& out, const Fixes& f) {
    double lo[2] = {INFINITY, INFINITY}, hi[2] = {-INFINITY, -INFINITY};
    size_t n = 0;
    for (size_t i = 0; i < out.gps.size(); i++) {
        const TelemetryGps& g = out.gps[i];
        if (!f.bracketed[i]) return false;
        if (g.lat == 0 && g.lon == 0) continue;
        lo[0] = std::min(lo[0], g.lat);
        hi[0] = std::max(hi[0], g.lat);
        lo[1] = std::min(lo[1], g.lon);
        hi[1] = std::max(hi[1], g.lon);
        n++;
    }
    return n > 0 && std::fabs(lo[0]) <= kPi / 2 && std::fabs(hi[0]) <= kPi / 2 && std::fabs(lo[1]) <= kPi &&
           std::fabs(hi[1]) <= kPi && hi[0] - lo[0] <= 0.001 && hi[1] - lo[1] <= 0.001;
}

class Reader {
public:
    explicit Reader(Telemetry& out) : _out(out) {}

    void line(const char* p, size_t n) {
        while (n >= 3 && (uint8_t)p[0] == 0xEF && (uint8_t)p[1] == 0xBB && (uint8_t)p[2] == 0xBF) {
            p += 3;
            n -= 3;
        }
        while (n && is_space(p[n - 1])) n--;
        while (n && is_space(*p)) {
            p++;
            n--;
        }
        if (!n) return;
        double a = 0, b = 0;
        if (is_digit(*p) && parse_range(p, p + n, a, b)) {
            flush();
            _open = true;
            _start = a;
            if (!_f.cues++) _f.first_start = a;
            _f.last_start = a;
            _f.last_stop = std::max(_f.last_stop, b);
            return;
        }
        if (!_open || std::all_of(p, p + n, is_digit)) return;   // the next cue's number
        if (_cue.size() + n < kMaxCue) {
            _cue.push_back(' ');
            _cue.append(p, n);
        }
    }

    void finish() {
        flush();
        Telemetry& out = _out;
        if (radians(out, _f)) {
            for (TelemetryGps& g : out.gps) {
                g.lat *= 180 / kPi;
                g.lon *= 180 / kPi;
            }
            out.notes.push_back("SRT latitude and longitude are in radians (a Mavic Air 2 firmware fault); converted");
        }
        if (out.gps.empty() && out.exposure.empty()) return;
        out.carrier = TelemetryCarrier::DjiSrt;
        out.video_duration = _f.last_stop;
        const double step = _f.cues > 1 ? (_f.last_start - _f.first_start) / (double)(_f.cues - 1) : 0;
        if (step > 0 && step < 0.25) out.video_fps = 1 / step;
        char s[96];
        std::snprintf(s, sizeof s, "SRT: %zu cues %.1f ms apart", _f.cues, step * 1e3);
        std::string note = s;
        if (_f.lat_first || _f.lon_first)
            note += _f.lat_first ? "; GPS(lat, lon, ...M)" : "; GPS(lon, lat, satellites)";
        else if (!out.gps.empty())
            note += "; [latitude] [longitude]";
        out.notes.push_back(note);
        if (_f.altitude_key) out.notes.push_back("SRT [altitude] read as alt: above sea level or take-off, by model");
        if (_f.gimbal) out.notes.push_back("gimbal angles in " + std::to_string(_f.gimbal) + " cues, not read");
    }

private:
    void flush() {
        if (!_open) return;
        scan_items(_cue, _items);
        read_cue(_start, _items, _out, _f);
        _cue.clear();
        _open = false;
    }

    Telemetry& _out;
    Fixes _f;
    std::string _cue;
    std::vector<Item> _items;
    double _start = 0;
    bool _open = false;
};

}  // namespace

bool srt_detect(const uint8_t* head, size_t n) {
    const char* p = (const char*)head;
    const char* end = p + n;
    if (n >= 3 && head[0] == 0xEF && head[1] == 0xBB && head[2] == 0xBF) p += 3;
    while (p < end && is_space(*p)) p++;
    const char* digits = p;
    while (p < end && is_digit(*p)) p++;
    if (p == digits || p - digits > 9) return false;
    while (p < end && (*p == ' ' || *p == '\t' || *p == '\r')) p++;
    if (p >= end || *p != '\n') return false;
    const char* line = ++p;
    while (p < end && *p != '\n') p++;
    double a = 0, b = 0;
    while (line < p && (*line == ' ' || *line == '\t')) line++;
    return parse_range(line, p, a, b);
}

bool srt_read(uint64_t size, const TelemetryRead& read, Telemetry& out, std::string& error) {
    Reader r(out);
    std::vector<char> buf((size_t)std::min<uint64_t>(size, kChunk));
    std::string carry;
    for (uint64_t off = 0; off < size;) {
        const size_t n = (size_t)std::min<uint64_t>(kChunk, size - off);
        if (!read(off, buf.data(), n)) {
            error = "unreadable SRT";
            return false;
        }
        off += n;
        size_t b = 0;
        for (size_t i = 0; i < n; i++) {
            if (buf[i] != '\n') continue;
            if (carry.empty()) {
                r.line(buf.data() + b, i - b);
            } else {
                carry.append(buf.data() + b, i - b);
                r.line(carry.data(), carry.size());
                carry.clear();
            }
            b = i + 1;
        }
        if (carry.size() + (n - b) < kMaxCue) carry.append(buf.data() + b, n - b);
    }
    if (!carry.empty()) r.line(carry.data(), carry.size());
    r.finish();
    return true;
}

}  // namespace sfm
