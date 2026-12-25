// Pano360.cpp -- see app/Pano360.h.

#include "app/Pano360.h"

#include "app/SphereLenses.h"

#include "core/HardwareThreads.h"
#include "core/KandaoBox.h"
#include "sfm/core/LensModel.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <thread>

namespace app {

namespace {

constexpr double kPi = 3.14159265358979323846;

struct Mat3 {
    float m[9];   // row major
    float operator()(int r, int c) const { return m[3 * r + c]; }
};

Mat3 mul(const Mat3& a, const Mat3& b) {
    Mat3 o{};
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 3; c++) {
            float s = 0.0f;
            for (int k = 0; k < 3; k++) s += a(r, k) * b(k, c);
            o.m[3 * r + c] = s;
        }
    return o;
}

// About the down (y), right (x) and forward (z) axes. Signs are fixed by the
// EAC face table below, which is ffmpeg's: they were checked against
// `v360=eac:flat` over five rotations, agreeing to the resampling floor.
Mat3 rotY(double a) {
    const float c = (float)std::cos(a), s = (float)std::sin(a);
    return {{c, 0, s, 0, 1, 0, -s, 0, c}};
}
Mat3 rotX(double a) {
    const float c = (float)std::cos(a), s = (float)std::sin(a);
    return {{1, 0, 0, 0, c, s, 0, -s, c}};
}
Mat3 rotZ(double a) {
    const float c = (float)std::cos(a), s = (float)std::sin(a);
    return {{c, -s, 0, s, c, 0, 0, 0, 1}};
}

double rad(double deg) { return deg * kPi / 180.0; }

Mat3 transpose(const Mat3& a) {
    return {{a.m[0], a.m[3], a.m[6], a.m[1], a.m[4], a.m[7], a.m[2], a.m[5], a.m[8]}};
}

Mat3 level_of(const Pano360Layout& l) {
    Mat3 m;
    std::memcpy(m.m, l.level, sizeof m.m);
    return m;
}

// Positive pitch tilts the view up, as everyone else spells it.
Mat3 orientation(const Pano360Options& o) {
    return mul(mul(rotY(rad(o.yaw)), rotX(-rad(o.pitch))), rotZ(rad(o.roll)));
}

// A direction to its EAC cell and the position within it, in [-1, 1]. The cell
// order is [left front right / down back up] with the bottom row rotated,
// which is what makes both rows continuous across their cells.
void dir_to_cell(float x, float y, float z, int& cell, float& u, float& v) {
    const float ax = std::fabs(x), ay = std::fabs(y), az = std::fabs(z);
    auto safe = [](float d) { return d == 0.0f ? 1e-12f : d; };
    if (ax >= ay && ax >= az) {
        const float d = safe(x);
        u = -z / d;
        v = (x > 0.0f ? y : -y) / d;
        cell = x > 0.0f ? 2 : 0;
    } else if (ay >= az) {
        const float d = safe(y);
        // Both poles are stored turned a quarter: (u, v) -> (v, -u).
        const float a = (y > 0.0f ? x : -x) / d, b = -z / d;
        u = b;
        v = -a;
        cell = y > 0.0f ? 3 : 5;
    } else {
        const float d = safe(z);
        if (z > 0.0f) {
            u = x / d;
            v = y / d;
            cell = 1;
        } else {
            const float a = x / d, b = -y / d;
            u = -b;   // a quarter the other way
            v = a;
            cell = 4;
        }
    }
}

// dir_to_cell run backwards, cell by cell: the face axis is +-1 and the two
// in-cell coordinates are what the table above put where.
void cell_to_dir(int cell, float u, float v, float d[3]) {
    switch (cell) {
        case 0: d[0] = -1; d[1] = v;  d[2] = u;  break;
        case 1: d[0] = u;  d[1] = v;  d[2] = 1;  break;
        case 2: d[0] = 1;  d[1] = v;  d[2] = -u; break;
        case 3: d[0] = -v; d[1] = 1;  d[2] = -u; break;
        case 4: d[0] = -v; d[1] = -u; d[2] = -1; break;
        default: d[0] = -v; d[1] = -1; d[2] = u; break;
    }
    const float n = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    d[0] /= n;
    d[1] /= n;
    d[2] /= n;
}

}  // namespace

namespace {

// A MAX 2 track was once read as a whole panorama, a few rows short of the 2:1
// its own scale asks for and padded at the sides: PMOD states both, a fourth
// entry a MAX 2. The layout stays for a file that is one; docs/datasets.md.
bool sphere_layout(int width, int height, const std::vector<uint32_t>& mode,
                   Pano360Layout& out) {
    if (mode.size() < 4 || mode[1] == 0 || mode[1] >= (uint32_t)width) return false;
    const int face = (width - (int)mode[1]) / 4;
    if (face <= 0 || 2 * face - height != (int)mode[0]) return false;
    out.packing = Pano360Packing::Sphere;
    out.track_w = width;
    out.track_h = height;
    out.face = face;
    out.margin = (width - 4 * face) / 2;
    return out.margin > 0;
}

bool eac_layout(int width, int height, Pano360Layout& out) {
    const int strips = width - 3 * height;
    // 64 px in both of a MAX's recording modes, 192 at a MAX 2's 8K. A quarter
    // face still rejects every other two-track file: an .insv is two squares.
    if (strips < 0 || strips % 2 != 0 || strips > height / 4) return false;
    out.packing = Pano360Packing::Eac;
    out.track_w = width;
    out.track_h = height;
    out.face = height;
    out.strip = strips / 2;
    return true;
}

}  // namespace

bool Pano360Layout::operator==(const Pano360Layout& o) const {
    if (packing != o.packing || track_w != o.track_w || track_h != o.track_h || face != o.face ||
        strip != o.strip || margin != o.margin || lenses != o.lenses || packed != o.packed ||
        fisheye.size() != o.fisheye.size() || std::memcmp(level, o.level, sizeof level) != 0)
        return false;
    for (size_t k = 0; k < fisheye.size(); k++) {
        const sfm::LensCalibration &a = fisheye[k].cal, &b = o.fisheye[k].cal;
        if (fisheye[k].x != o.fisheye[k].x || fisheye[k].y != o.fisheye[k].y || a.form != b.form ||
            a.fx != b.fx || a.fy != b.fy || a.cx != b.cx || a.cy != b.cy || a.xi != b.xi ||
            a.width != b.width || a.height != b.height || a.mirror != b.mirror ||
            !std::equal(a.k, a.k + 5, b.k) || !std::equal(a.mei, a.mei + 13, b.mei) ||
            a.p1 != b.p1 || a.p2 != b.p2 || !std::equal(a.rig_from_cam, a.rig_from_cam + 9, b.rig_from_cam))
            return false;
    }
    return true;
}

namespace {

// Lens k's view of rig direction d, in canvas pixels; false where its picture
// does not show it.
bool fisheye_tap(const Pano360Layout& l, int k, const double d[3], float& sx, float& sy) {
    const Pano360Lens& lens = l.fisheye[(size_t)k];
    const double* R = lens.cal.rig_from_cam;
    const sfm::Vec3 c{R[0] * d[0] + R[3] * d[1] + R[6] * d[2], R[1] * d[0] + R[4] * d[1] + R[7] * d[2],
                      R[2] * d[0] + R[5] * d[1] + R[8] * d[2]};
    sfm::Vec2 p;
    if (!sfm::lensProject(lens.cal, c, p) || !(p.x >= 0 && p.y >= 0 && p.x <= lens.cal.width - 1.0 &&
                                               p.y <= lens.cal.height - 1.0))
        return false;
    sx = (float)(p.x + lens.x);
    sy = (float)(p.y + lens.y);
    return true;
}

// Each lens is read to the seam halfway between their axes, and both across
// this band of it (degrees either side): every lens here sees 93 degrees or
// more off its axis, so neither runs out inside it.
constexpr double kSeamBand = 2.0;

// Rig direction d as the stitch reads it: one tap, or two across the seam band
// with `w` the second's weight. 0 where nothing is read: a lens switched off.
int fisheye_taps(const Pano360Layout& l, const double d[3], float t[4], float& w) {
    w = 0.0f;
    int first = 0, second = -1;
    if (l.lens_count() == 2) {
        const double* R = l.fisheye[1].cal.rig_from_cam;
        // Axis 0 is the rig's z; the seam is where d is as far from either.
        const double s = d[2] - (R[2] * d[0] + R[5] * d[1] + R[8] * d[2]);
        first = s >= 0 ? 0 : 1;
        const double band = 2 * std::sin(rad(kSeamBand)), a = std::min(1.0, std::fabs(s) / band);
        if (a < 1.0) {
            second = 1 - first;
            w = (float)(0.5 - 0.5 * a * a * (3 - 2 * a));
        }
    } else {
        if (!sphere_lens_kept(l.lenses, (float)d[2])) return 0;
        first = sphere_lens_of((float)d[2]);
    }
    if (!fisheye_tap(l, first, d, t[0], t[1])) {
        if (second < 0 || !fisheye_tap(l, second, d, t[0], t[1])) return 0;
        w = 0.0f;
        return 1;
    }
    if (second < 0 || !fisheye_tap(l, second, d, t[2], t[3])) {
        w = 0.0f;
        return 1;
    }
    return 2;
}

// The rig turned upright: down where the body says up is not (its first
// lens's picture's down where nothing says), forward the first lens's axis
// made level, or its picture's up where that axis is near vertical.
void fisheye_level(const sfm::LensCalibration& c, float out[9]) {
    double up[3] = {c.rig_up[0], c.rig_up[1], c.rig_up[2]};
    double n = std::sqrt(up[0] * up[0] + up[1] * up[1] + up[2] * up[2]);
    if (!(n > 0.5)) up[0] = 0, up[1] = -1, up[2] = 0, n = 1;
    const double ey[3] = {-up[0] / n, -up[1] / n, -up[2] / n};
    auto level = [&](const double v[3], double o[3]) {
        const double dot = v[0] * ey[0] + v[1] * ey[1] + v[2] * ey[2];
        for (int i = 0; i < 3; i++) o[i] = v[i] - dot * ey[i];
        const double m = std::sqrt(o[0] * o[0] + o[1] * o[1] + o[2] * o[2]);
        for (int i = 0; i < 3; i++) o[i] /= m > 0 ? m : 1;
        return m;
    };
    const double axis[3] = {0, 0, 1}, pic_up[3] = {0, -1, 0};
    double ez[3];
    if (level(axis, ez) < 0.3) level(pic_up, ez);
    const double ex[3] = {ey[1] * ez[2] - ey[2] * ez[1], ey[2] * ez[0] - ey[0] * ez[2],
                          ey[0] * ez[1] - ey[1] * ez[0]};
    for (int r = 0; r < 3; r++) {
        out[3 * r + 0] = (float)ex[r];
        out[3 * r + 1] = (float)ey[r];
        out[3 * r + 2] = (float)ez[r];
    }
}

}  // namespace

bool pano360_fisheye(const std::vector<sfm::LensCalibration>& lenses,
                     const std::vector<std::pair<int, int>>& tracks, Pano360Layout& out) {
    out = Pano360Layout{};
    if (lenses.size() != 2 || tracks.empty()) return false;
    for (size_t k = 0; k < 2; k++) {
        const sfm::LensCalibration& c = lenses[k];
        if (c.form == sfm::LensForm::OpenCV || c.track != (int)k || !(c.fx > 0) || c.width <= 0 ||
            c.height <= 0)
            return false;
    }
    const int w = lenses[0].width, h = lenses[0].height;
    if (lenses[1].width != w || lenses[1].height != h) return false;
    Pano360Layout l;
    l.packing = Pano360Packing::Fisheye;
    l.track_w = tracks[0].first;
    l.track_h = tracks[0].second;
    bool stacked = false;
    if (tracks.size() == 2 && tracks[0] == tracks[1] && l.track_w == w && l.track_h == h) {
        l.packed = false;
    } else if (tracks.size() == 1 && l.track_w == 2 * w && l.track_h == h) {
        l.packed = true;
    } else if (tracks.size() == 1 && l.track_w == w && l.track_h == 2 * h) {
        l.packed = stacked = true;
    } else {
        return false;
    }
    double f = 0;
    for (int k = 0; k < 2; k++) {
        Pano360Lens lens;
        lens.cal = lenses[(size_t)k];
        lens.cal.occlusion.clear();
        lens.x = stacked ? 0 : k * w;
        lens.y = stacked ? k * h : 0;
        // Pixels a radian at the centre, which every default size scales from.
        sfm::Vec2 p;
        const double a = 1e-3;
        if (!sfm::lensProject(lens.cal, {std::sin(a), 0, std::cos(a)}, p)) return false;
        f += 0.5 * std::hypot(p.x - lens.cal.cx, p.y - lens.cal.cy) / a;
        l.fisheye.push_back(std::move(lens));
    }
    l.face = (int)std::lround(f * kPi / 2);
    fisheye_level(lenses[0], l.level);
    out = std::move(l);
    return out.valid();
}

bool pano360_detect(int tracks, int width, int height, const Pano360Meta& meta,
                    Pano360Layout& out) {
    out = Pano360Layout{};
    if (tracks != 2 || width <= 0 || height <= 0) return false;
    if (!meta.projection.empty() && meta.projection != "EACO") return false;
    // The cube map by its shape, which every MAX mode fits; a panorama pair
    // only where the shape is not one and PMOD places it.
    return eac_layout(width, height, out) || sphere_layout(width, height, meta.mode, out);
}

bool pano360_place(Pano360Packing packing, int width, int height, const Pano360Meta& meta,
                   Pano360Layout& out) {
    out = Pano360Layout{};
    if (width <= 0 || height <= 0) return false;
    if (packing == Pano360Packing::Eac) {
        if (eac_layout(width, height, out)) return true;
        if (width < 3 * height) return false;
        out.packing = Pano360Packing::Eac;
        out.track_w = width;
        out.track_h = out.face = height;
        out.strip = (width - 3 * height) / 2;
        return true;
    }
    if (sphere_layout(width, height, meta.mode, out)) return true;
    // PMOD's second entry is the padding both sides together; without it, a
    // 2:1 panorama as large as the track holds.
    int face = 0;
    if (meta.mode.size() >= 2 && meta.mode[1] > 0 && meta.mode[1] < (uint32_t)width)
        face = (width - (int)meta.mode[1]) / 4;
    if (face <= 0) face = std::min(width / 4, height / 2);
    if (face <= 0) return false;
    out.packing = Pano360Packing::Sphere;
    out.track_w = width;
    out.track_h = height;
    out.face = face;
    out.margin = (width - 4 * face) / 2;
    return true;
}

bool pano360_unsupported(int tracks, int width, int height,
                         const Pano360Meta& meta) {
    Pano360Layout l;
    // Only a .360 names a projection at all, so naming one and not being placed
    // is a packing this build has not met -- not an ordinary two-lens file.
    return tracks == 2 && !meta.projection.empty() &&
           !pano360_detect(tracks, width, height, meta, l);
}

namespace {

// Pearson correlation, accumulated a pair at a time.
struct Corr {
    double sa = 0, sb = 0, saa = 0, sbb = 0, sab = 0;
    long long n = 0;
    void add(double a, double b) { sa += a, sb += b, saa += a * a, sbb += b * b, sab += a * b, n++; }
    float value() const {
        if (n < 2) return 0.0f;
        const double va = saa - sa * sa / n, vb = sbb - sb * sb / n;
        return va > 0 && vb > 0 ? (float)((sab - sa * sb / n) / std::sqrt(va * vb)) : 0.0f;
    }
};

}  // namespace

bool pano360_evidence(const Pano360Layout& l, const uint8_t* grey, int width, int height,
                      Pano360Evidence& out) {
    out = Pano360Evidence{};
    if (!l.valid() || l.sphere() || l.is_fisheye() || width <= 0 || height <= 0) return false;
    const double k = (double)width / l.track_w;
    const int half = (int)std::lround(l.strip * 0.5 * k);
    // The second lens's outer half face, and how far over the first lens holds
    // the same directions turned 180 degrees: two faces and the strip.
    const int margin = (int)std::lround(l.face * 0.5 * k);
    const int period = (int)std::lround((2 * l.face + l.strip) * k);
    const int y0 = std::max(1, height / 10), y1 = std::min(height - 1, height - height / 10);
    if (half < 4 || y1 - y0 < 16 || margin < 8 || margin + period > width) return false;
    auto at = [&](int x, int y) { return (double)grey[(size_t)y * width + x]; };
    // Sky and ground correlate with anything, so the seams compare gradients.
    auto grad = [&](int x, int y) {
        return at(x + 1, y) - at(x - 1, y) + at(x, y + 1) - at(x, y - 1);
    };
    // Each lens's copy of a seam ends at the strip's middle, and the half strip
    // after it is the other lens's copy of the half strip before it. The edge
    // columns are left out: their gradients reach across the cut.
    for (int seam = 0; seam < 2; seam++) {
        const double cut = seam == 0 ? l.face / 2 + l.strip / 2.0
                                     : l.track_w - l.face / 2 - l.strip / 2.0;
        const int x0 = (int)std::lround(cut * k);
        if (x0 - 2 * half < 1 || x0 + half + 1 >= width) return false;
        Corr c;
        for (int y = y0; y < y1; y++)
            for (int x = x0 + 1; x < x0 + half - 1; x++) c.add(grad(x, y), grad(x - 2 * half, y));
        out.strip += 0.5f * c.value();
    }
    // A repeat runs through the second lens's calibration, so it matches only
    // to a few pixels: compared as 16 px block means, each block row's mean
    // taken out, as sky over ground matches between any two halves.
    const int b = std::max(2, (int)std::lround(16 * k));
    const int cols = margin / b, rows = (y1 - y0) / b;
    if (cols < 2 || rows < 2) return false;
    auto blocks = [&](int x0) {
        std::vector<double> m((size_t)cols * rows, 0.0);
        for (int r = 0; r < rows; r++) {
            double row = 0;
            for (int c = 0; c < cols; c++) {
                double sum = 0;
                for (int y = y0 + r * b; y < y0 + (r + 1) * b; y++)
                    for (int x = x0 + c * b; x < x0 + (c + 1) * b; x++) sum += at(x, y);
                m[(size_t)r * cols + c] = sum;
                row += sum;
            }
            for (int c = 0; c < cols; c++) m[(size_t)r * cols + c] -= row / cols;
        }
        return m;
    };
    for (int side = 0; side < 2; side++) {
        const int x0 = side == 0 ? 0 : width - cols * b;
        const std::vector<double> a = blocks(x0), c = blocks(side == 0 ? x0 + period : x0 - period);
        Corr r;
        for (size_t i = 0; i < a.size(); i++) r.add(a[i], c[i]);
        out.repeat += 0.5f * r.value();
    }
    return true;
}

Pano360Verdict pano360_verdict(const std::vector<Pano360Evidence>& frames) {
    float strip = -1.0f, repeat = 0.0f;
    for (const Pano360Evidence& e : frames) {
        strip = std::max(strip, e.strip);
        repeat += e.repeat / (float)frames.size();
    }
    // Thirteen clips, three frames each: an 8K cube map's strips echo at 0.64 or
    // more; a repeated lens repeats at 0.52 or more, any two-lens file at 0.21
    // or less. docs/datasets.md "A MAX 2 that repeats one lens".
    if (strip >= 0.2f) return Pano360Verdict::BothLenses;
    if (!frames.empty() && repeat >= 0.4f) return Pano360Verdict::OneLens;
    return Pano360Verdict::Undecided;
}

Pano360Layout Pano360Fit::chosen(Pano360Read read, int lenses) const {
    if (fisheye.valid()) {
        Pano360Layout out = fisheye;
        if (lenses > 0) out.lenses = lenses;
        return out;
    }
    const Pano360Layout& want = read == Pano360Read::Sphere ? sphere : read == Pano360Read::Eac ? eac : found;
    Pano360Layout out = want.valid() ? want : found;
    if (lenses > 0 && out.valid()) out.lenses = lenses;
    else if (out.valid()) out.lenses = found.valid() ? found.lenses : 3;
    return out;
}

std::vector<Eac360Slice> eac360_slices(const Pano360Layout& l) {
    const int half = l.face / 2;
    return {{0, 0, half},
            {half + l.strip, half, 2 * l.face},
            {2 * l.face + half + 2 * l.strip, 2 * l.face + half, half}};
}

namespace {

// Rows the panorama is short of the 2:1 its own scale asks for, per edge.
int sphere_vpad(const Pano360Layout& l) { return (2 * l.face - l.track_h) / 2; }

void sphere_dir(const Pano360Layout& l, float cx, float cy, float dir[3]) {
    const double az = ((double)cx / l.canvasW() - 0.5) * 2 * kPi;
    const double el = ((cy + sphere_vpad(l)) / (2.0 * l.face) - 0.5) * kPi;
    dir[0] = (float)(std::cos(el) * std::sin(az));
    dir[1] = (float)std::sin(el);
    dir[2] = (float)(std::cos(el) * std::cos(az));
}

}  // namespace

bool pano360_direction(const Pano360Layout& l, int row, float x, float y,
                       float dir[3]) {
    if (!l.valid() || row < 0 || row > 1 || y < 0 || y >= (float)l.track_h)
        return false;
    if (l.is_fisheye()) {
        if (l.packed && row != 0) return false;
        const float cx = x + (l.packed ? 0.0f : (float)(row * l.track_w));
        for (size_t k = 0; k < l.fisheye.size(); k++) {
            const Pano360Lens& lens = l.fisheye[k];
            const float lx = cx - (float)lens.x, ly = y - (float)lens.y;
            if (lx < 0 || ly < 0 || lx >= (float)lens.cal.width || ly >= (float)lens.cal.height)
                continue;
            sfm::Vec3 c;
            if (!sfm::lensUnproject(lens.cal, {lx, ly}, c)) return false;
            const double* R = lens.cal.rig_from_cam;
            const double d[3] = {R[0] * c.x + R[1] * c.y + R[2] * c.z, R[3] * c.x + R[4] * c.y + R[5] * c.z,
                                 R[6] * c.x + R[7] * c.y + R[8] * c.z};
            // Only where the stitch reads this lens for it, across the seam too.
            float t[4], w;
            const int n = fisheye_taps(l, d, t, w);
            auto here = [&](int k) { return std::fabs(t[2 * k] - cx) <= 1.0f && std::fabs(t[2 * k + 1] - y) <= 1.0f; };
            if (n == 0 || !(here(0) || (n == 2 && here(1)))) return false;
            for (int i = 0; i < 3; i++) dir[i] = (float)d[i];
            return true;
        }
        return false;
    }
    if (l.sphere()) {
        // Only the first track: the second holds the same sphere on its side,
        // and nothing here knows which way round.
        const float row_y = y + (float)sphere_vpad(l);
        if (row != 0 || x < (float)l.margin || x >= (float)(l.track_w - l.margin) ||
            row_y < 0 || row_y >= 2.0f * l.face)
            return false;
        sphere_dir(l, x - l.margin, y, dir);
        return sphere_lens_kept(l.lenses, dir[2]);
    }
    int dst_x = -1;
    for (const Eac360Slice& s : eac360_slices(l))
        if (x >= (float)s.src_x && x < (float)(s.src_x + s.width))
            dst_x = (int)(s.dst_x + (x - (float)s.src_x));
    if (dst_x < 0) return false;

    const float face = (float)l.face;
    const int col = std::min(2, (int)(dst_x / l.face));
    const float uf = 2.0f * ((float)dst_x - col * face) / face - 1.0f;
    const float vf = 2.0f * y / face - 1.0f;
    cell_to_dir(row * 3 + col, (float)std::tan(kPi / 4 * uf),
                (float)std::tan(kPi / 4 * vf), dir);
    return sphere_lens_kept(l.lenses, dir[2]);
}

int pano360_default_size(const Pano360Layout& l, const Pano360Options& o) {
    if (!l.valid()) return 0;
    // Four faces around a panorama, so a pixel spans a source pixel's angle. A
    // rectilinear face would need 4/pi to hold the density at its centre and
    // spends the extra on its corners; 1.125 splits the difference.
    if (o.mode == Pano360Mode::Equirect) return 4 * l.face;
    return 32 * (int)std::lround(l.face * 1.125 / 32.0);
}

std::vector<Pano360View> pano360_views(const Pano360Layout& l,
                                       const Pano360Options& o) {
    std::vector<Pano360View> views;
    if (!l.valid() || o.mode == Pano360Mode::Off) return views;
    // The options turn the sphere about its upright axes.
    const Mat3 level = level_of(l);
    const Mat3 base = mul(mul(level, orientation(o)), transpose(level));

    if (o.mode == Pano360Mode::Equirect) {
        Pano360View v;
        v.width = o.size > 0 ? o.size : pano360_default_size(l, o);
        v.height = v.width / 2;
        v.fov = 0.0f;
        const Mat3 r = mul(base, level);
        std::memcpy(v.rot, r.m, sizeof v.rot);
        views.push_back(std::move(v));
        return views;
    }

    const int side = o.size > 0 ? o.size : pano360_default_size(l, o);
    if (l.sphere()) {
        // A cube stood on a corner, so no face centres on a pole, where a
        // panorama's rows fan out into a starburst, and each holds horizon. A
        // face looking into a lens not read is left out.
        const double tilt = std::asin(1.0 / std::sqrt(3.0));   // 35.26 degrees
        for (int k = 0; k < 6; k++) {
            const double up = (k % 2) ? -tilt : tilt;
            const double az = rad(60.0 * k);
            // z forward, y down: the axis this looks along, then a level right
            // and the down that follows, so all six agree on which way gravity is.
            const float ez[3] = {(float)(std::cos(up) * std::sin(az)),
                                 (float)-std::sin(up),
                                 (float)(std::cos(up) * std::cos(az))};
            const float n = std::sqrt(ez[0] * ez[0] + ez[2] * ez[2]);
            const float ex[3] = {ez[2] / n, 0.0f, -ez[0] / n};
            const float ey[3] = {ez[1] * ex[2] - ez[2] * ex[1],
                                 ez[2] * ex[0] - ez[0] * ex[2],
                                 ez[0] * ex[1] - ez[1] * ex[0]};
            const Mat3 r{{ex[0], ey[0], ez[0], ex[1], ey[1], ez[1],
                          ex[2], ey[2], ez[2]}};
            const Mat3 m = mul(base, r);
            if (!sphere_lens_kept(l.lenses, m(2, 2))) continue;
            Pano360View v;
            v.dir = "cam" + std::to_string(k);   // as with every face read
            v.width = v.height = side;
            // Wider than the 90 a cube face needs, so neighbours share the
            // features along their edge rather than meeting exactly on it.
            v.fov = 100.0f;
            std::memcpy(v.rot, m.m, sizeof v.rot);
            views.push_back(std::move(v));
        }
        return views;
    }
    const double focal = side * 0.5;
    // Half of a side face is 45 of its 90 degrees. Rounded DOWN and to an even
    // count, so a bilinear tap at the outer edge cannot reach past the seam
    // into the other lens.
    const int half = 2 * (int)std::floor(side * std::tan(rad(22.5)) / 2.0);
    const double av = std::atan(half / (double)side);   // half its height / focal
    // A tilted view narrows in azimuth as it nears the seam, so 90 degrees
    // would leave a wedge uncovered between neighbours; this circumscribes the
    // half face exactly, and widening is free -- that axis parallels the seam.
    const int wide = 2 * (int)std::ceil(side / std::cos(av) / 2.0);

    // The lenses' axes with the level's down, as near as at right angles to
    // them: a fisheye rig's first lens may lie on its side.
    Mat3 frame{{1, 0, 0, 0, 1, 0, 0, 0, 1}};
    if (l.is_fisheye()) {
        float ey[3] = {level(0, 1), level(1, 1), 0.0f};
        const float n = std::sqrt(ey[0] * ey[0] + ey[1] * ey[1]);
        if (n > 0.3f) frame = {{ey[1] / n, ey[0] / n, 0, -ey[0] / n, ey[1] / n, 0, 0, 0, 1}};
    }
    // A view keeps its folder with a lens off, as a dual fisheye's lens does:
    // what is keyed by it -- a drawn area, a click -- still finds it.
    int index = 0;
    auto push = [&](const Mat3& r, int w, int h) {
        Pano360View v;
        v.dir = "cam" + std::to_string(index++);
        v.width = w;
        v.height = h;
        v.fov = (float)(2.0 * std::atan(w * 0.5 / focal) * 180.0 / kPi);
        const Mat3 f = mul(mul(base, frame), r);
        std::memcpy(v.rot, f.m, sizeof v.rot);
        views.push_back(std::move(v));
    };
    for (int lens = 0; lens < 2; lens++) {
        index = 5 * lens;
        if (!l.uses(lens)) continue;
        // The two lenses look along +z and -z, and the seam between them is the
        // z = 0 plane -- the centre line of the side faces (Pano360Layout).
        const Mat3 axis = lens == 0 ? Mat3{{1, 0, 0, 0, 1, 0, 0, 0, 1}}
                                    : rotY(rad(180.0));
        push(axis, side, side);
        // Tilted so the INNER edge meets the axial face's exactly, leaving the
        // rounding as a sliver at the seam and not a gap where there is scene.
        // Each keeps the sphere's up, so all ten agree on which way gravity is.
        const double tilt = rad(45.0) + av;
        push(mul(axis, rotX(-tilt)), wide, half);   // above the lens axis
        push(mul(axis, rotX(tilt)), wide, half);    // below
        push(mul(axis, rotY(tilt)), half, wide);    // beside, and so portrait
        push(mul(axis, rotY(-tilt)), half, wide);
    }
    return views;
}

namespace {

// Where a direction in the camera frame reads from the canvas; -1 where it
// belongs to a lens the layout does not read.
void canvas_at(const Pano360Layout& l, float x, float y, float z, float& sx, float& sy) {
    if (l.is_fisheye()) {
        const double n = std::sqrt((double)x * x + (double)y * y + (double)z * z);
        const double d[3] = {x / n, y / n, z / n};
        float t[4], w;
        if (!(n > 0) || fisheye_taps(l, d, t, w) == 0) {
            sx = sy = -1.0f;
            return;
        }
        sx = t[0];
        sy = t[1];
        return;
    }
    if (!sphere_lens_kept(l.lenses, z)) {
        sx = sy = -1.0f;
        return;
    }
    if (l.sphere()) {
        const double n = std::sqrt((double)x * x + (double)y * y + (double)z * z);
        const double az = std::atan2((double)x, (double)z);
        const double el = std::asin(std::min(1.0, std::max(-1.0, y / n)));
        // Wrapped in azimuth, clamped in elevation: the panorama is a
        // ring, and the rows the format cut off it are not there.
        sx = (float)((az / (2 * kPi) + 0.5) * l.canvasW());
        sy = std::min(std::max((float)((el / kPi + 0.5) * 2 * l.face - sphere_vpad(l)), 0.0f),
                      (float)(l.track_h - 1));
        return;
    }
    const float face = (float)l.face;
    int cell;
    float u, w;
    dir_to_cell(x, y, z, cell, u, w);
    const float cu = (float)(2.0 / kPi * std::atan(u) + 0.5);
    const float cv = (float)(2.0 / kPi * std::atan(w) + 0.5);
    const float row = (float)(cell / 3);
    sx = (cu + (cell % 3)) * face;
    sy = (cv + row) * face;
    // The two rows are unrelated cube faces, so a bilinear tap must not
    // cross between them; within a row the cells are sphere-adjacent
    // and a tap across is the right pixel.
    sx = std::min(std::max(sx, 0.0f), 3 * face - 1.0f);
    sy = std::min(std::max(sy, row * face), (row + 1) * face - 1.0f);
}

}  // namespace

void pano360_source(const Pano360Layout& l, float x, float y, float z, int& row, float& tx,
                    float& ty) {
    float sx, sy;
    canvas_at(l, x, y, z, sx, sy);
    row = 0;
    if (sx < 0.0f) {
        tx = ty = -1.0f;
        return;
    }
    if (l.sphere()) {
        tx = sx + (float)l.margin;
        ty = sy;
        return;
    }
    if (l.is_fisheye()) {
        row = !l.packed && sx >= (float)l.track_w ? 1 : 0;
        tx = sx - (float)(row * l.track_w);
        ty = sy;
        return;
    }
    row = sy >= (float)l.face ? 1 : 0;
    ty = sy - (float)(row * l.face);
    tx = sx;
    for (const Eac360Slice& s : eac360_slices(l))
        if (sx >= (float)s.dst_x && sx < (float)(s.dst_x + s.width)) tx = (float)s.src_x + (sx - (float)s.dst_x);
}

void pano360_remap(const Pano360Layout& l, const Pano360View& v,
                   Pano360Remap& out) {
    out.width = v.width;
    out.height = v.height;
    out.x.resize((size_t)v.width * v.height);
    out.y.resize((size_t)v.width * v.height);
    out.blend.clear();
    const Mat3 r{{v.rot[0], v.rot[1], v.rot[2], v.rot[3], v.rot[4], v.rot[5],
                  v.rot[6], v.rot[7], v.rot[8]}};
    const double focal = v.fov > 0.0f
                             ? (v.width * 0.5) / std::tan(rad(v.fov) * 0.5)
                             : 0.0;

    for (int j = 0; j < v.height; j++) {
        for (int i = 0; i < v.width; i++) {
            float dx, dy, dz;
            if (v.fov > 0.0f) {
                dx = (float)(i + 0.5 - v.width * 0.5);
                dy = (float)(j + 0.5 - v.height * 0.5);
                dz = (float)focal;
            } else {
                const double phi = (2.0 * (i + 0.5) / v.width - 1.0) * kPi;
                const double th = (2.0 * (j + 0.5) / v.height - 1.0) * kPi / 2;
                dx = (float)(std::cos(th) * std::sin(phi));
                dy = (float)std::sin(th);
                dz = (float)(std::cos(th) * std::cos(phi));
            }
            const float x = r(0, 0) * dx + r(0, 1) * dy + r(0, 2) * dz;
            const float y = r(1, 0) * dx + r(1, 1) * dy + r(1, 2) * dz;
            const float z = r(2, 0) * dx + r(2, 1) * dy + r(2, 2) * dz;

            const size_t k = (size_t)j * v.width + i;
            if (l.is_fisheye()) {
                const double n = std::sqrt((double)x * x + (double)y * y + (double)z * z);
                const double d[3] = {x / n, y / n, z / n};
                float t[4], w = 0.0f;
                const int taps = n > 0 ? fisheye_taps(l, d, t, w) : 0;
                out.x[k] = taps ? t[0] : -1.0f;
                out.y[k] = taps ? t[1] : -1.0f;
                if (taps == 2) out.blend.push_back({(uint32_t)k, t[2], t[3], w});
                continue;
            }
            float sx, sy;
            canvas_at(l, x, y, z, sx, sy);
            out.x[k] = sx;
            out.y[k] = sy;
        }
    }
}

void pano360_apply(const Pano360Remap& m, const uint8_t* canvas, int canvas_w,
                   int canvas_h, int threads, uint8_t* out) {
    if (threads <= 0)
        threads = std::max(1, (int)spirula::hardware_threads());
    threads = std::min(threads, std::max(1, m.height));

    auto tap = [&](float fx, float fy, float rgb[3]) {
        const int x0 = std::min((int)fx, canvas_w - 1);
        const int y0i = std::min((int)fy, canvas_h - 1);
        const int x1 = std::min(x0 + 1, canvas_w - 1);
        const int y1i = std::min(y0i + 1, canvas_h - 1);
        const float ax = fx - x0, ay = fy - y0i;
        const uint8_t* p00 = canvas + ((size_t)y0i * canvas_w + x0) * 3;
        const uint8_t* p01 = canvas + ((size_t)y0i * canvas_w + x1) * 3;
        const uint8_t* p10 = canvas + ((size_t)y1i * canvas_w + x0) * 3;
        const uint8_t* p11 = canvas + ((size_t)y1i * canvas_w + x1) * 3;
        for (int c = 0; c < 3; c++) {
            const float top = p00[c] + (p01[c] - p00[c]) * ax;
            const float bot = p10[c] + (p11[c] - p10[c]) * ax;
            rgb[c] = top + (bot - top) * ay;
        }
    };
    auto rows = [&](int y0, int y1) {
        for (int j = y0; j < y1; j++) {
            for (int i = 0; i < m.width; i++) {
                const size_t k = (size_t)j * m.width + i;
                uint8_t* d = out + k * 3;
                if (m.x[k] < 0.0f) {
                    d[0] = d[1] = d[2] = 0;
                    continue;
                }
                float rgb[3];
                tap(m.x[k], m.y[k], rgb);
                for (int c = 0; c < 3; c++) d[c] = (uint8_t)(rgb[c] + 0.5f);
            }
        }
        // The seam band: each of these pixels is also read from the other lens.
        const uint32_t lo = (uint32_t)((size_t)y0 * m.width), hi = (uint32_t)((size_t)y1 * m.width);
        auto it = std::lower_bound(m.blend.begin(), m.blend.end(), lo,
                                   [](const Pano360Blend& b, uint32_t at) { return b.at < at; });
        for (; it != m.blend.end() && it->at < hi; ++it) {
            float a[3], b[3];
            tap(m.x[it->at], m.y[it->at], a);
            tap(it->x, it->y, b);
            uint8_t* d = out + (size_t)it->at * 3;
            for (int c = 0; c < 3; c++) d[c] = (uint8_t)(a[c] + (b[c] - a[c]) * it->w + 0.5f);
        }
    };

    if (threads == 1) {
        rows(0, m.height);
        return;
    }
    std::vector<std::thread> pool;
    pool.reserve(threads);
    const int span = (m.height + threads - 1) / threads;
    for (int t = 0; t < threads; t++) {
        const int y0 = t * span, y1 = std::min(m.height, y0 + span);
        if (y0 >= y1) break;
        pool.emplace_back(rows, y0, y1);
    }
    for (std::thread& t : pool) t.join();
}

void pano360_canvas(const Pano360Layout& l, const uint8_t* track0,
                    const uint8_t* track1, uint8_t* out) {
    const int cw = l.canvasW();
    if (l.is_fisheye()) {
        const size_t row = (size_t)l.track_w * 3;
        for (int y = 0; y < l.track_h; y++) {
            std::memcpy(out + (size_t)y * cw * 3, track0 + (size_t)y * row, row);
            if (!l.packed) std::memcpy(out + (size_t)y * cw * 3 + row, track1 + (size_t)y * row, row);
        }
        return;
    }
    if (l.sphere()) {
        for (int y = 0; y < l.track_h; y++)
            std::memcpy(out + (size_t)y * cw * 3,
                        track0 + ((size_t)y * l.track_w + l.margin) * 3,
                        (size_t)cw * 3);
        return;
    }
    const std::vector<Eac360Slice> slices = eac360_slices(l);
    const uint8_t* src[2] = {track0, track1};
    for (int row = 0; row < 2; row++)
        for (const Eac360Slice& s : slices)
            for (int y = 0; y < l.track_h; y++)
                std::memcpy(out + ((size_t)(row * l.face + y) * cw + s.dst_x) * 3,
                            src[row] + ((size_t)y * l.track_w + s.src_x) * 3,
                            (size_t)s.width * 3);
}

int packed_lens_count(int width, int height, bool& exact) {
    exact = false;
    if (width <= 0 || height <= 0) return 1;
    const double r = (double)width / height;
    // Stacked only at exactly 1:2: a portrait phone clip is nearer that than 1:1.
    if (std::fabs(r * 2.0 - 1.0) <= 0.01) {
        exact = true;
        return 2;
    }
    // Nearer in log ratio, so the two meet at sqrt(2).
    const int lenses = r >= std::sqrt(2.0) ? 2 : 1;
    exact = std::fabs(r / lenses - 1.0) <= 0.01;
    return lenses;
}

void packed_lens_size(int width, int height, int lenses, int& out_width,
                      int& out_height) {
    lenses = std::max(lenses, 1);
    const bool stacked = height > width;
    out_width = stacked ? width : width / lenses;
    out_height = stacked ? height / lenses : height;
}

void packed_lens_crop(const uint8_t* px, int width, int height, int channels,
                      int lenses, int lens, std::vector<uint8_t>& out,
                      int& out_width, int& out_height) {
    lenses = std::max(lenses, 1);
    lens = std::min(std::max(lens, 0), lenses - 1);
    const bool stacked = height > width;
    int w = 0, h = 0;
    packed_lens_size(width, height, lenses, w, h);
    const size_t x0 = stacked ? 0 : (size_t)lens * w;
    const size_t y0 = stacked ? (size_t)lens * h : 0;
    const size_t row = (size_t)w * channels;
    out.resize(row * h);
    for (int y = 0; y < h; y++)
        std::memcpy(out.data() + (size_t)y * row,
                    px + ((y0 + y) * width + x0) * channels, row);
    out_width = w;
    out_height = h;
}

namespace {

// Kandao's `kfix` body (a few KB; `limit` keeps a damaged size field from
// asking for the whole file), and whether the file has a `kvar` box.
std::vector<uint8_t> kandao_kfix(const std::string& path, size_t limit, bool& kvar) {
    std::ifstream f(path, std::ios::binary);
    std::vector<uint8_t> kfix;
    kvar = false;
    uint8_t head[16];
    f.seekg(0, std::ios::end);
    const std::streamoff end = f.tellg();
    const uint64_t file_size = end > 0 ? (uint64_t)end : 0;
    for (uint64_t pos = 0; f.seekg((std::streamoff)pos) &&
                           f.read((char*)head, 8);) {
        uint64_t size = (uint64_t)head[0] << 24 | (uint64_t)head[1] << 16 |
                        (uint64_t)head[2] << 8 | head[3];
        uint64_t header = 8;
        if (size == 1) {
            if (!f.read((char*)head + 8, 8)) break;
            size = 0;
            for (int i = 8; i < 16; i++) size = size << 8 | head[i];
            header = 16;
        }
        // 0 = the last box, running to the end of the file.
        if (size != 0 && size < header) break;
        if (std::memcmp(head + 4, "kvar", 4) == 0) kvar = true;
        if (std::memcmp(head + 4, "kfix", 4) == 0 && kfix.empty()) {
            kfix.resize(size ? (size_t)std::min<uint64_t>(size - header, limit) : limit);
            f.read((char*)kfix.data(), (std::streamsize)kfix.size());
            kfix.resize((size_t)f.gcount());
            f.clear();
        }
        // Checked after the read: a box cut short still counts.
        if (size == 0 || size > file_size - pos) break;
        pos += size;
    }
    return kfix;
}

}  // namespace

bool kandao_recording(const std::string& path) {
    bool kvar = false;
    return !kandao_kfix(path, 1 << 16, kvar).empty() || kvar;
}

bool kandao_unstitched(const std::string& path, int width, int height) {
    bool kvar = false;
    const std::vector<uint8_t> box = kandao_kfix(path, 1 << 16, kvar);
    if (box.empty() && !kvar) return false;
    const std::vector<kandao::Field> fix = kandao::fields(box.data(), box.size());
    if (kandao::byte_value(fix, "STITCHED") == 1 || kandao::byte_value(fix, "STEREO") == 1)
        return false;
    bool exact = false;
    if (packed_lens_count(width, height, exact) == 2 && height > width) return true;
    const kandao::Field* lenses = kandao::find(fix, "LENS_INDEX");
    return kandao::byte_value(fix, "STITCHED") == 0 || (lenses && lenses->size >= 2);
}

bool packed_lens_path(const std::string& path) {
    std::string e = std::filesystem::path(path).extension().string();
    for (char& c : e) c = (char)std::tolower((unsigned char)c);
    return e == ".insp" || e == ".lrv" || e == ".prx" || e == ".lrf" || e == ".xrf";
}

int file_packed_lenses(const std::string& path, int width, int height) {
    if (width <= 0 || height <= 0) return 0;
    bool exact = false;
    const int lenses = packed_lens_count(width, height, exact);
    if (packed_lens_path(path)) return lenses;
    return lenses >= 2 && kandao_recording(path) && kandao_unstitched(path, width, height) ? lenses : 0;
}

std::string pano360_graph(const Pano360Layout& l, const std::string& pre) {
    if (!l.valid()) return std::string();
    char buf[192];
    if (l.is_fisheye()) {
        std::string f = l.packed ? "[0:v:0]null[cv];[cv]" : "[0:v:0][0:v:1]hstack=inputs=2[cv];[cv]";
        f += pre.empty() ? "null" : pre;
        f += "[";
        f += pano360_canvas_pad();
        f += "]";
        return f;
    }
    if (l.sphere()) {
        std::snprintf(buf, sizeof buf, "[0:v:0]crop=%d:%d:%d:0[cv];[cv]",
                      l.canvasW(), l.track_h, l.margin);
        std::string f = buf;
        f += pre.empty() ? "null" : pre;
        f += "[";
        f += pano360_canvas_pad();
        f += "]";
        return f;
    }
    const std::vector<Eac360Slice> slices = eac360_slices(l);
    std::string f;
    for (int track = 0; track < 2; track++) {
        for (size_t s = 0; s < slices.size(); s++) {
            std::snprintf(buf, sizeof buf,
                          "[0:v:%d]crop=%d:%d:%d:0[p%d_%zu];", track,
                          slices[s].width, l.track_h, slices[s].src_x, track, s);
            f += buf;
        }
        for (size_t s = 0; s < slices.size(); s++) {
            std::snprintf(buf, sizeof buf, "[p%d_%zu]", track, s);
            f += buf;
        }
        std::snprintf(buf, sizeof buf, "hstack=inputs=%zu[row%d];",
                      slices.size(), track);
        f += buf;
    }
    f += "[row0][row1]vstack=inputs=2[cv];[cv]";
    // A chain has to hold at least one filter, and null is the cheapest.
    f += pre.empty() ? "null" : pre;
    f += "[";
    f += pano360_canvas_pad();
    f += "]";
    return f;
}

}  // namespace app
