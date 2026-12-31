#include "data/StereoSeeds.h"

#include "core/CameraModel.h"
#include "core/HardwareThreads.h"
#include "core/HostMemory.h"
#include "core/ImageFile.h"
#include "data/CameraMath.h"
#include "external/stb_image.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <exception>
#include <limits>
#include <list>
#include <mutex>
#include <numeric>
#include <random>
#include <set>
#include <unordered_map>
#include <vector>

#ifdef _OPENMP
#include <omp.h>
#endif

#if defined(_MSC_VER)
#include <intrin.h>
#endif

namespace {

struct Vec3d {
    double x = 0.0, y = 0.0, z = 0.0;
};

inline Vec3d operator+(const Vec3d& a, const Vec3d& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3d operator-(const Vec3d& a, const Vec3d& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3d operator*(const Vec3d& a, double s) { return {a.x * s, a.y * s, a.z * s}; }
inline double dot3(const Vec3d& a, const Vec3d& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3d cross3(const Vec3d& a, const Vec3d& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline double norm3(const Vec3d& a) { return std::sqrt(dot3(a, a)); }
inline Vec3d normalize3(const Vec3d& a) {
    const double n = norm3(a);
    return n > 1e-12 ? a * (1.0 / n) : Vec3d{};
}

// Row-major 3x3 matrix.
using Mat3d = std::array<double, 9>;

inline Vec3d mul_mat_vec(const Mat3d& m, const Vec3d& v) {
    return {m[0] * v.x + m[1] * v.y + m[2] * v.z,
            m[3] * v.x + m[4] * v.y + m[5] * v.z,
            m[6] * v.x + m[7] * v.y + m[8] * v.z};
}

inline Mat3d mul_mat_transpose(const Mat3d& a, const Mat3d& b) {
    Mat3d out{};
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 3; c++)
            out[r * 3 + c] = a[r * 3 + 0] * b[c * 3 + 0] +
                             a[r * 3 + 1] * b[c * 3 + 1] +
                             a[r * 3 + 2] * b[c * 3 + 2];
    return out;
}

struct RgbImage {
    int w = 0, h = 0;
    std::vector<uint8_t> rgb;
    std::vector<uint8_t> keep;
};

struct ViewInfo {
    int64_t ds_index = -1;
    std::string path;
    std::string mask_path;
    int turns_cw = 0;
    int orig_w = 0, orig_h = 0;
    int w = 0, h = 0;
    double fx = 0.0, fy = 0.0, cx = 0.0, cy = 0.0;
    int dist_tier = 0;
    float dist[kCameraDistortionParams] = {};
    bool has_dist = false;
    Mat3d R_w2c{};  // world -> OpenCV camera (+X right, +Y down, +Z forward)
    Vec3d center{};
    Vec3d forward{};
};

void turn_bytes(std::vector<uint8_t>& px, int& w, int& h, int ch, int turns_cw) {
    const int t = ((turns_cw % 4) + 4) % 4;
    if (t == 0 || w <= 0 || h <= 0) return;
    const int ow = (t & 1) ? h : w;
    const int oh = (t & 1) ? w : h;
    std::vector<uint8_t> out((size_t)ow * (size_t)oh * (size_t)ch);
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            int dx = x, dy = y;
            if (t == 1) { dx = h - 1 - y; dy = x; }
            else if (t == 2) { dx = w - 1 - x; dy = h - 1 - y; }
            else if (t == 3) { dx = y; dy = w - 1 - x; }
            std::memcpy(&out[((size_t)dy * ow + dx) * (size_t)ch],
                        &px[((size_t)y * w + x) * (size_t)ch], (size_t)ch);
        }
    }
    px.swap(out);
    w = ow;
    h = oh;
}

void resize_rgb_box_bilinear(const uint8_t* src, int sw, int sh, uint8_t* dst, int dw, int dh) {
    if (sw == dw && sh == dh) {
        std::memcpy(dst, src, (size_t)sw * (size_t)sh * 3);
        return;
    }
    const double sx = (double)sw / (double)dw;
    const double sy = (double)sh / (double)dh;
    for (int y = 0; y < dh; y++) {
        const double y0 = y * sy;
        const double y1 = std::min((double)sh, (y + 1) * sy);
        const int iy0 = std::max(0, (int)std::floor(y0));
        const int iy1 = std::min(sh - 1, (int)std::ceil(y1) - 1);
        for (int x = 0; x < dw; x++) {
            const double x0 = x * sx;
            const double x1 = std::min((double)sw, (x + 1) * sx);
            const int ix0 = std::max(0, (int)std::floor(x0));
            const int ix1 = std::min(sw - 1, (int)std::ceil(x1) - 1);
            if (sx <= 1.0 && sy <= 1.0) {
                const float fx = std::clamp((float)((x + 0.5) * sx - 0.5), 0.0f, (float)(sw - 1));
                const float fy = std::clamp((float)((y + 0.5) * sy - 0.5), 0.0f, (float)(sh - 1));
                const int px0 = (int)fx, py0 = (int)fy;
                const int px1 = std::min(px0 + 1, sw - 1), py1 = std::min(py0 + 1, sh - 1);
                const float wx = fx - px0, wy = fy - py0;
                for (int c = 0; c < 3; c++) {
                    const float v00 = src[((size_t)py0 * sw + px0) * 3 + c];
                    const float v10 = src[((size_t)py0 * sw + px1) * 3 + c];
                    const float v01 = src[((size_t)py1 * sw + px0) * 3 + c];
                    const float v11 = src[((size_t)py1 * sw + px1) * 3 + c];
                    const float top = v00 + (v10 - v00) * wx;
                    const float bot = v01 + (v11 - v01) * wx;
                    dst[((size_t)y * dw + x) * 3 + c] =
                        (uint8_t)std::clamp((int)std::lround(top + (bot - top) * wy), 0, 255);
                }
            } else {
                // Area-box downsample avoids aliasing high-frequency texture before stereo matching.
                double sum[3] = {0.0, 0.0, 0.0};
                double wsum = 0.0;
                for (int py = iy0; py <= iy1; py++) {
                    const double wy = std::min((double)(py + 1), y1) - std::max((double)py, y0);
                    if (wy <= 0.0) continue;
                    const size_t row = (size_t)py * sw;
                    for (int px = ix0; px <= ix1; px++) {
                        const double wx = std::min((double)(px + 1), x1) - std::max((double)px, x0);
                        if (wx <= 0.0) continue;
                        const double w = wx * wy;
                        const uint8_t* p = &src[(row + px) * 3];
                        sum[0] += w * p[0];
                        sum[1] += w * p[1];
                        sum[2] += w * p[2];
                        wsum += w;
                    }
                }
                const double inv = wsum > 0.0 ? 1.0 / wsum : 0.0;
                uint8_t* d = &dst[((size_t)y * dw + x) * 3];
                for (int c = 0; c < 3; c++)
                    d[c] = (uint8_t)std::clamp((int)std::lround(sum[c] * inv), 0, 255);
            }
        }
    }
}

bool decode_mask_u8(const std::string& path, int& w, int& h, std::vector<uint8_t>& out) {
    if (imagefile::handles(path)) {
        imagefile::Options opt;
        opt.channels = 1;
        opt.threads = 1;
        imagefile::Info info;
        if (!imagefile::decode_srgb8(path, opt, info, out, "", false).empty()) return false;
        w = info.width;
        h = info.height;
        return w > 0 && h > 0 && out.size() == (size_t)w * (size_t)h;
    }
    int ch = 0;
    stbi_uc* px = stbi_load(path.c_str(), &w, &h, &ch, 1);
    if (!px) return false;
    out.assign(px, px + (size_t)w * (size_t)h);
    stbi_image_free(px);
    return w > 0 && h > 0;
}

bool decode_view_rgb(const ViewInfo& v, bool use_masks, bool flip_mask, RgbImage& out) {
    int w = 0, h = 0;
    std::vector<uint8_t> raw;
    std::vector<uint8_t> raw_alpha;
    if (imagefile::handles(v.path)) {
        imagefile::Options opt;
        opt.channels = use_masks ? 4 : 3;
        opt.threads = 1;
        imagefile::Info info;
        std::vector<uint8_t> buf;
        if (!imagefile::decode_srgb8(v.path, opt, info, buf).empty()) return false;
        w = info.width;
        h = info.height;
        if (w <= 0 || h <= 0) return false;
        if (use_masks) {
            const size_t px_count = (size_t)w * (size_t)h;
            raw.resize(px_count * 3);
            const bool has_alpha = info.channels == 2 || info.channels == 4;
            if (has_alpha) raw_alpha.resize(px_count);
            for (size_t i = 0; i < px_count; i++) {
                raw[i * 3 + 0] = buf[i * 4 + 0];
                raw[i * 3 + 1] = buf[i * 4 + 1];
                raw[i * 3 + 2] = buf[i * 4 + 2];
                if (has_alpha) raw_alpha[i] = buf[i * 4 + 3];
            }
        } else {
            raw.swap(buf);
        }
    } else {
        int iw = 0, ih = 0, ich = 0;
        const bool probe_alpha =
            use_masks && stbi_info(v.path.c_str(), &iw, &ih, &ich) && (ich == 2 || ich == 4);
        int ch = 0;
        stbi_uc* px = stbi_load(v.path.c_str(), &w, &h, &ch, probe_alpha ? 4 : 3);
        if (!px) return false;
        if (probe_alpha && (ch == 2 || ch == 4)) {
            const size_t px_count = (size_t)w * (size_t)h;
            raw.resize(px_count * 3);
            raw_alpha.resize(px_count);
            for (size_t i = 0; i < px_count; i++) {
                raw[i * 3 + 0] = px[i * 4 + 0];
                raw[i * 3 + 1] = px[i * 4 + 1];
                raw[i * 3 + 2] = px[i * 4 + 2];
                raw_alpha[i] = px[i * 4 + 3];
            }
        } else if (probe_alpha) {
            const size_t px_count = (size_t)w * (size_t)h;
            raw.resize(px_count * 3);
            for (size_t i = 0; i < px_count; i++) {
                raw[i * 3 + 0] = px[i * 4 + 0];
                raw[i * 3 + 1] = px[i * 4 + 1];
                raw[i * 3 + 2] = px[i * 4 + 2];
            }
        } else {
            raw.assign(px, px + (size_t)w * (size_t)h * 3);
        }
        stbi_image_free(px);
    }
    if (w <= 0 || h <= 0) return false;
    const int alpha_w = w, alpha_h = h;
    turn_bytes(raw, w, h, 3, v.turns_cw);
    out.w = v.w;
    out.h = v.h;
    out.rgb.resize((size_t)v.w * (size_t)v.h * 3);
    resize_rgb_box_bilinear(raw.data(), w, h, out.rgb.data(), v.w, v.h);
    out.keep.assign((size_t)v.w * (size_t)v.h, 1);
    auto intersect = [&](std::vector<uint8_t> vals, int mw, int mh, bool invert, bool band) {
        if (mw <= 0 || mh <= 0 || vals.size() != (size_t)mw * (size_t)mh) return false;
        turn_bytes(vals, mw, mh, 1, v.turns_cw);
        // Match DataManager.h / DenseProcessing.cpp: 0-127 ignore, 128-250 segment, 251-255 keep.
        uint8_t pass[256];
        for (int val = 0; val < 256; val++)
            pass[val] = (uint8_t)(((val >= 128) != invert) && !(band && val >= 128 && val <= 250));
        std::vector<int> cols((size_t)v.w);
        for (int x = 0; x < v.w; x++)
            cols[(size_t)x] = std::min(mw - 1, (int)((x + 0.5) * mw / v.w));
        for (int y = 0; y < v.h; y++) {
            const uint8_t* row = &vals[(size_t)std::min(mh - 1, (int)((y + 0.5) * mh / v.h)) * mw];
            uint8_t* dst = &out.keep[(size_t)y * v.w];
            for (int x = 0; x < v.w; x++) dst[x] &= pass[row[cols[(size_t)x]]];
        }
        return true;
    };
    if (use_masks && !raw_alpha.empty())
        intersect(std::move(raw_alpha), alpha_w, alpha_h, false, false);
    if (use_masks && !v.mask_path.empty()) {
        int mw = 0, mh = 0;
        std::vector<uint8_t> mask;
        if (!decode_mask_u8(v.mask_path, mw, mh, mask) ||
            !intersect(std::move(mask), mw, mh, flip_mask, true))
            return false;
    }
    return true;
}

class ImageCache {
public:
    ImageCache(size_t capacity, bool use_masks, bool flip_mask)
        : cap_(std::max<size_t>(3, capacity)), use_masks_(use_masks), flip_mask_(flip_mask) {}

    bool get(size_t id, const ViewInfo& view, RgbImage& copy) {
        {
            std::lock_guard<std::mutex> lk(mu_);
            auto it = map_.find(id);
            if (it != map_.end()) {
                lru_.splice(lru_.begin(), lru_, it->second);
                copy = it->second->img;
                return true;
            }
        }
        RgbImage decoded;
        if (!decode_view_rgb(view, use_masks_, flip_mask_, decoded)) return false;
        std::lock_guard<std::mutex> lk(mu_);
        auto it = map_.find(id);
        if (it != map_.end()) {
            lru_.splice(lru_.begin(), lru_, it->second);
            copy = it->second->img;
            return true;
        }
        if (lru_.size() >= cap_) {
            map_.erase(lru_.back().id);
            lru_.pop_back();
        }
        lru_.push_front({id, std::move(decoded)});
        map_[id] = lru_.begin();
        copy = lru_.front().img;
        return true;
    }

private:
    struct Entry {
        size_t id;
        RgbImage img;
    };
    size_t cap_;
    bool use_masks_;
    bool flip_mask_;
    std::mutex mu_;
    std::list<Entry> lru_;
    std::unordered_map<size_t, std::list<Entry>::iterator> map_;
};

inline uint8_t rgb_to_gray(const uint8_t* p) {
    return (uint8_t)((77 * p[0] + 150 * p[1] + 29 * p[2] + 128) >> 8);
}

void rectify_view(const ViewInfo& v, const RgbImage& src, const Mat3d& R_rect_from_cam,
                  int rw, int rh, double f_rect, double cx_r, double cy_r,
                  std::vector<uint8_t>& out_rgb, std::vector<uint8_t>& out_gray,
                  std::vector<uint8_t>& out_valid) {
    const size_t pixels = (size_t)rw * (size_t)rh;
    out_rgb.assign(pixels * 3, 0);
    out_gray.assign(pixels, 0);
    out_valid.assign(pixels, 0);
    // R_cam_from_rect = transpose(R_rect_from_cam).
    const Mat3d R_cr = {R_rect_from_cam[0], R_rect_from_cam[3], R_rect_from_cam[6],
                        R_rect_from_cam[1], R_rect_from_cam[4], R_rect_from_cam[7],
                        R_rect_from_cam[2], R_rect_from_cam[5], R_rect_from_cam[8]};
    const double inv_f = 1.0 / f_rect;
    for (int y = 0; y < rh; y++) {
        const double ry = ((double)y - cy_r) * inv_f;
        for (int x = 0; x < rw; x++) {
            const double rx = ((double)x - cx_r) * inv_f;
            const Vec3d rc = mul_mat_vec(R_cr, {rx, ry, 1.0});
            if (rc.z <= 1e-6) continue;
            double nx = rc.x / rc.z, ny = rc.y / rc.z;
            if (v.has_dist) {
                double dxy[2];
                camhost::distort_point(nx, ny, (int)CameraModelType::PINHOLE, v.dist_tier, v.dist, dxy);
                nx = dxy[0];
                ny = dxy[1];
            }
            const double sx = v.fx * nx + v.cx;
            const double sy = v.fy * ny + v.cy;
            if (sx < 0.0 || sy < 0.0 || sx > (double)(src.w - 1) || sy > (double)(src.h - 1)) continue;
            const int x0 = (int)sx, y0 = (int)sy;
            const int x1 = std::min(x0 + 1, src.w - 1), y1 = std::min(y0 + 1, src.h - 1);
            if (!src.keep[(size_t)y0 * src.w + x0] || !src.keep[(size_t)y0 * src.w + x1] ||
                !src.keep[(size_t)y1 * src.w + x0] || !src.keep[(size_t)y1 * src.w + x1])
                continue;
            const float wx = (float)(sx - x0), wy = (float)(sy - y0);
            const size_t idx = (size_t)y * rw + x;
            uint8_t* dst = &out_rgb[idx * 3];
            for (int c = 0; c < 3; c++) {
                const float v00 = src.rgb[((size_t)y0 * src.w + x0) * 3 + c];
                const float v10 = src.rgb[((size_t)y0 * src.w + x1) * 3 + c];
                const float v01 = src.rgb[((size_t)y1 * src.w + x0) * 3 + c];
                const float v11 = src.rgb[((size_t)y1 * src.w + x1) * 3 + c];
                const float top = v00 + (v10 - v00) * wx;
                const float bot = v01 + (v11 - v01) * wx;
                dst[c] = (uint8_t)std::clamp((int)std::lround(top + (bot - top) * wy), 0, 255);
            }
            out_gray[idx] = rgb_to_gray(dst);
            out_valid[idx] = 1;
        }
    }
}

void compute_census5x5(const std::vector<uint8_t>& gray, int w, int h, std::vector<uint32_t>& out) {
    out.assign((size_t)w * (size_t)h, 0u);
    for (int y = 2; y < h - 2; y++) {
        for (int x = 2; x < w - 2; x++) {
            const uint8_t center = gray[(size_t)y * w + x];
            uint32_t bits = 0u;
            int shift = 0;
            for (int dy = -2; dy <= 2; dy++) {
                const uint8_t* row = &gray[(size_t)(y + dy) * w];
                for (int dx = -2; dx <= 2; dx++) {
                    if (dx == 0 && dy == 0) continue;
                    if (row[x + dx] < center) bits |= (1u << shift);
                    shift++;
                }
            }
            out[(size_t)y * w + x] = bits;
        }
    }
}

inline uint32_t popcount32(uint32_t v) {
#if defined(_MSC_VER)
    return (uint32_t)__popcnt(v);
#else
    return (uint32_t)__builtin_popcount(v);
#endif
}

struct WorkerScratch {
    std::vector<uint8_t> left_rgb, left_gray, left_valid;
    std::vector<uint8_t> right_rgb, right_gray, right_valid;
    std::vector<uint32_t> census_l, census_r;
    std::vector<uint8_t> cost;
    std::vector<uint16_t> agg;
    std::vector<uint16_t> dp_prev, dp_cur, dp_row_prev, dp_row_cur;
    std::vector<int> best_r_d;
    std::vector<uint32_t> best_r_cost;
};

struct CandidateSeed {
    std::array<double, 3> xyz;
    std::array<uint8_t, 3> rgb;
};

// Accumulate one SGM scanline transition with standard small/large disparity penalties.
inline void sgm_step(const uint8_t* raw, const uint16_t* prev, uint16_t prev_min,
                     uint16_t* cur, uint16_t* agg, int num_disp, uint16_t p1, uint16_t p2,
                     uint16_t& out_min) {
    const uint32_t base = (uint32_t)prev_min + p2;
    uint16_t cur_min = std::numeric_limits<uint16_t>::max();
    for (int d = 0; d < num_disp; d++) {
        uint32_t best = prev[d];
        if (d > 0) best = std::min(best, (uint32_t)prev[d - 1] + p1);
        if (d + 1 < num_disp) best = std::min(best, (uint32_t)prev[d + 1] + p1);
        best = std::min(best, base);
        const uint16_t val = (uint16_t)((uint32_t)raw[d] + best - prev_min);
        cur[d] = val;
        agg[d] = (uint16_t)(agg[d] + val);
        if (val < cur_min) cur_min = val;
    }
    out_min = cur_min;
}

void run_sgm_4path(WorkerScratch& s, int w, int h, int num_disp) {
    constexpr uint16_t kP1 = 16;
    constexpr uint16_t kP2 = 64;
    const size_t pixels = (size_t)w * (size_t)h;
    const size_t vol = pixels * (size_t)num_disp;
    s.cost.assign(vol, 128);
    s.agg.assign(vol, 0);

    // Cost = 4 * Census5x5 Hamming [0..96] + clamped intensity diff [0..32].
    for (int y = 2; y < h - 2; y++) {
        const size_t row = (size_t)y * w;
        for (int x = 2; x < w - 2; x++) {
            const size_t idx_l = row + x;
            if (!s.left_valid[idx_l]) continue;
            const uint32_t cl = s.census_l[idx_l];
            const int gl = s.left_gray[idx_l];
            uint8_t* dst = &s.cost[idx_l * num_disp];
            const int dmax = std::min(num_disp, x - 1);
            for (int d = 0; d < dmax; d++) {
                const size_t idx_r = row + (x - d);
                if (!s.right_valid[idx_r]) continue;
                const uint32_t ham = popcount32(cl ^ s.census_r[idx_r]);
                const int ad = std::min(std::abs(gl - (int)s.right_gray[idx_r]), 32);
                dst[d] = (uint8_t)(ham * 4u + (uint32_t)ad);
            }
        }
    }

    s.dp_prev.resize(num_disp);
    s.dp_cur.resize(num_disp);
    // Horizontal passes: L -> R and R -> L.
    for (int y = 0; y < h; y++) {
        const size_t row = (size_t)y * w * num_disp;
        std::memset(s.dp_prev.data(), 0, (size_t)num_disp * sizeof(uint16_t));
        uint16_t pmin = 0;
        for (int x = 0; x < w; x++) {
            const size_t off = row + (size_t)x * num_disp;
            uint16_t cmin = 0;
            sgm_step(&s.cost[off], s.dp_prev.data(), pmin, s.dp_cur.data(), &s.agg[off],
                     num_disp, kP1, kP2, cmin);
            s.dp_prev.swap(s.dp_cur);
            pmin = cmin;
        }
        std::memset(s.dp_prev.data(), 0, (size_t)num_disp * sizeof(uint16_t));
        pmin = 0;
        for (int x = w - 1; x >= 0; x--) {
            const size_t off = row + (size_t)x * num_disp;
            uint16_t cmin = 0;
            sgm_step(&s.cost[off], s.dp_prev.data(), pmin, s.dp_cur.data(), &s.agg[off],
                     num_disp, kP1, kP2, cmin);
            s.dp_prev.swap(s.dp_cur);
            pmin = cmin;
        }
    }

    const size_t row_d = (size_t)w * num_disp;
    s.dp_row_prev.resize(row_d);
    s.dp_row_cur.resize(row_d);
    std::vector<uint16_t> col_min(w, 0), next_col_min(w, 0);
    // Vertical passes: T -> B and B -> T.
    std::memset(s.dp_row_prev.data(), 0, row_d * sizeof(uint16_t));
    std::fill(col_min.begin(), col_min.end(), 0);
    for (int y = 0; y < h; y++) {
        const size_t row = (size_t)y * row_d;
        for (int x = 0; x < w; x++) {
            const size_t r_off = (size_t)x * num_disp;
            uint16_t cmin = 0;
            sgm_step(&s.cost[row + r_off], &s.dp_row_prev[r_off], col_min[x],
                     &s.dp_row_cur[r_off], &s.agg[row + r_off], num_disp, kP1, kP2, cmin);
            next_col_min[x] = cmin;
        }
        s.dp_row_prev.swap(s.dp_row_cur);
        col_min.swap(next_col_min);
    }
    std::memset(s.dp_row_prev.data(), 0, row_d * sizeof(uint16_t));
    std::fill(col_min.begin(), col_min.end(), 0);
    for (int y = h - 1; y >= 0; y--) {
        const size_t row = (size_t)y * row_d;
        for (int x = 0; x < w; x++) {
            const size_t r_off = (size_t)x * num_disp;
            uint16_t cmin = 0;
            sgm_step(&s.cost[row + r_off], &s.dp_row_prev[r_off], col_min[x],
                     &s.dp_row_cur[r_off], &s.agg[row + r_off], num_disp, kP1, kP2, cmin);
            next_col_min[x] = cmin;
        }
        s.dp_row_prev.swap(s.dp_row_cur);
        col_min.swap(next_col_min);
    }
}

double median_of(std::vector<double>& v) {
    if (v.empty()) return 0.0;
    const size_t mid = v.size() / 2;
    std::nth_element(v.begin(), v.begin() + (ptrdiff_t)mid, v.end());
    const double hi = v[mid];
    if (v.size() % 2) return hi;
    return 0.5 * (hi + *std::max_element(v.begin(), v.begin() + (ptrdiff_t)mid));
}

}  // namespace

int64_t append_stereo_seeds(const ParsedDataset& ds,
                            const StereoSeedConfig& cfg,
                            ColmapPoints3D& points,
                            StereoSeedStats* stats,
                            const std::function<void(const std::string&)>& log) {
    const auto t0 = std::chrono::steady_clock::now();
    StereoSeedStats st;
    if (stats) *stats = st;
    if (cfg.max_points <= 0 || cfg.max_anchors <= 0 || ds.train_indices.size() < 3) return 0;

    // Only use training split views so held-out validation frames never leak into seeding.
    std::vector<ViewInfo> views;
    views.reserve(ds.train_indices.size());
    const int pinhole_id = (int)CameraModelType::PINHOLE;
    for (int32_t idx : ds.train_indices) {
        if (idx < 0 || idx >= ds.num_cameras) continue;
        const size_t i = (size_t)idx;
        if (i >= ds.camera_models.size() || ds.camera_models[i] != pinhole_id) continue;
        if (!ds.redistort.empty() && i < ds.redistort.size() && ds.redistort[i].source_model >= 0)
            continue;
        if (i >= ds.image_filenames.size() || ds.image_filenames[i].empty()) continue;
        const int ow = ds.widths[i], oh = ds.heights[i];
        const double fx = ds.intrins[i * 4 + 0], fy = ds.intrins[i * 4 + 1];
        const double cx = ds.intrins[i * 4 + 2], cy = ds.intrins[i * 4 + 3];
        if (ow <= 16 || oh <= 16 || !(fx > 0.0) || !(fy > 0.0) ||
            !std::isfinite(fx) || !std::isfinite(fy) || !std::isfinite(cx) || !std::isfinite(cy))
            continue;
        ViewInfo v;
        v.ds_index = idx;
        v.path = ds.image_filenames[i];
        if (cfg.use_masks && i < ds.mask_filenames.size() && !ds.mask_filenames[i].empty())
            v.mask_path = ds.mask_filenames[i];
        v.turns_cw = (!ds.exif_quarter_turns.empty() && i < ds.exif_quarter_turns.size())
                         ? (int)ds.exif_quarter_turns[i] : 0;
        v.orig_w = ow;
        v.orig_h = oh;
        v.w = std::min(ow, std::max(64, cfg.max_width));
        v.h = std::max(64, (int)std::lround((double)v.w * (double)oh / (double)ow));
        if (v.h > oh) {
            v.h = oh;
            v.w = std::max(64, (int)std::lround((double)v.h * (double)ow / (double)oh));
        }
        const double sx = (double)v.w / (double)ow;
        const double sy = (double)v.h / (double)oh;
        v.fx = fx * sx;
        v.fy = fy * sy;
        // COLMAP pixel centers are half-integer; our resampled image centers sit at integers.
        v.cx = cx * sx - 0.5;
        v.cy = cy * sy - 0.5;
        v.dist_tier = i < ds.camera_distortions.size() ? ds.camera_distortions[i] : 0;
        if (i * kCameraDistortionParams + kCameraDistortionParams <= ds.dist_coeffs.size())
            std::copy(&ds.dist_coeffs[i * kCameraDistortionParams],
                      &ds.dist_coeffs[i * kCameraDistortionParams] + kCameraDistortionParams, v.dist);
        v.has_dist = camhost::has_distortion(v.dist_tier, v.dist);
        // c2w is OpenGL (+X right, +Y up, -Z forward); flip Y,Z columns to OpenCV.
        const float* m = &ds.c2w[i * 12];
        const Mat3d R_cv = {
            (double)m[0], -(double)m[1], -(double)m[2],
            (double)m[4], -(double)m[5], -(double)m[6],
            (double)m[8], -(double)m[9], -(double)m[10]};
        v.R_w2c = {
            R_cv[0], R_cv[3], R_cv[6],
            R_cv[1], R_cv[4], R_cv[7],
            R_cv[2], R_cv[5], R_cv[8]};
        v.center = {(double)m[3], (double)m[7], (double)m[11]};
        v.forward = normalize3({R_cv[2], R_cv[5], R_cv[8]});
        views.push_back(std::move(v));
    }

    st.eligible_views = (int)views.size();
    if (views.size() < 3) {
        if (stats) *stats = st;
        return 0;
    }

    // Scene extent: 1.1x max distance from camera center mean (standard 3DGS radius).
    Vec3d mean_c{};
    for (const ViewInfo& v : views) mean_c = mean_c + v.center;
    mean_c = mean_c * (1.0 / (double)views.size());
    double max_rad = 0.0;
    for (const ViewInfo& v : views) max_rad = std::max(max_rad, norm3(v.center - mean_c));
    const double extent = std::max(max_rad * 1.1, 1e-6);

    const int n_anchors = std::min((int)views.size(), cfg.max_anchors);
    std::vector<size_t> anchors;
    anchors.reserve(n_anchors);
    if (n_anchors == 1) {
        anchors.push_back(0);
    } else {
        for (int k = 0; k < n_anchors; k++)
            anchors.push_back((size_t)std::llround((double)k * (double)(views.size() - 1) /
                                                   (double)(n_anchors - 1)));
    }

    struct AnchorPlan {
        size_t a = 0, b = 0, check = 0;
        bool valid = false;
    };
    std::vector<AnchorPlan> plans(anchors.size());
    std::set<std::pair<size_t, size_t>> seen_pairs;
    for (size_t k = 0; k < anchors.size(); k++) {
        const size_t anc = anchors[k];
        const ViewInfo& va = views[anc];
        std::vector<std::pair<double, size_t>> scored;
        for (size_t j = 0; j < views.size(); j++) {
            if (j == anc) continue;
            const Vec3d off = mul_mat_vec(va.R_w2c, views[j].center - va.center);
            const double lat = std::max(std::abs(off.x), std::abs(off.y));
            const double align = dot3(views[j].forward, va.forward);
            if (lat <= 0.01 * extent || lat <= std::abs(off.z) || align <= 0.86) continue;
            const double cost = std::abs(lat / extent - 0.06) + 2.0 * (1.0 - align);
            scored.push_back({cost, j});
        }
        if (scored.size() < 2) continue;
        std::partial_sort(scored.begin(), scored.begin() + 2, scored.end());
        size_t a = anc, b = scored[0].second, check = scored[1].second;
        const Vec3d off_b = mul_mat_vec(va.R_w2c, views[b].center - va.center);
        const int axis = std::abs(off_b.x) >= std::abs(off_b.y) ? 0 : 1;
        const double signed_off = axis == 0 ? off_b.x : off_b.y;
        if (signed_off < 0.0) std::swap(a, b);
        if (!seen_pairs.emplace(std::min(a, b), std::max(a, b)).second) continue;
        plans[k] = {a, b, check, true};
        st.anchors_used++;
    }
    if (st.anchors_used == 0) {
        if (stats) *stats = st;
        return 0;
    }

    // Reserve ~384 MiB per worker (portrait cost volumes alone reach 190-230 MB).
    const size_t avail = spirula::availableRamBytes();
    const int ram_cap = avail > 0
        ? std::max(1, (int)(avail / (size_t)(384ull * 1024ull * 1024ull)))
        : 4;
    const int workers = std::max(1, std::min({spirula::omp_threads(), ram_cap, 8, st.anchors_used}));
    ImageCache cache(std::min<size_t>(views.size(), 96), cfg.use_masks, cfg.flip_mask);
    std::vector<std::vector<CandidateSeed>> per_anchor(plans.size());
    const int stride = std::max(1, cfg.sample_stride);
    std::mutex err_mu;
    std::exception_ptr failure;
    std::atomic<bool> failed{false};

    #pragma omp parallel num_threads(workers)
    {
        WorkerScratch scratch;
        #pragma omp for schedule(dynamic)
        for (int k = 0; k < (int)plans.size(); k++) {
            if (failed.load(std::memory_order_relaxed)) continue;
            try {
                const AnchorPlan& pl = plans[k];
                if (!pl.valid) continue;
                const ViewInfo& va = views[pl.a];
                const ViewInfo& vb = views[pl.b];
                const ViewInfo& vc = views[pl.check];
                RgbImage img_a, img_b, img_c;
                if (!cache.get(pl.a, va, img_a) || !cache.get(pl.b, vb, img_b) ||
                    !cache.get(pl.check, vc, img_c))
                    continue;

                const Vec3d baseline_vec = vb.center - va.center;
                const double baseline = norm3(baseline_vec);
                if (!(baseline > 1e-9)) continue;
                const Vec3d e1 = baseline_vec * (1.0 / baseline);
                const Vec3d fwd_mean = normalize3(va.forward + vb.forward);
                Vec3d e2 = cross3(fwd_mean, e1);
                if (norm3(e2) < 1e-6) continue;
                e2 = normalize3(e2);
                Vec3d e3 = cross3(e1, e2);
                if (dot3(e3, fwd_mean) < 0.0) {
                    e2 = e2 * -1.0;
                    e3 = cross3(e1, e2);
                }
                const Mat3d R_rect = {e1.x, e1.y, e1.z, e2.x, e2.y, e2.z, e3.x, e3.y, e3.z};
                const Vec3d off_a = mul_mat_vec(va.R_w2c, baseline_vec);
                const bool vertical = std::abs(off_a.y) > std::abs(off_a.x);
                const int rw = vertical ? va.h : va.w;
                const int rh = vertical ? va.w : va.h;
                const int num_disp = std::min(cfg.max_disparity, ((rw - 5) / 16) * 16);
                if (num_disp < 16 || rh < 16) continue;

                const double f_rect = 0.25 * (va.fx + va.fy + vb.fx + vb.fy);
                const double cx_r = 0.5 * (double)(rw - 1);
                const double cy_r = 0.5 * (double)(rh - 1);
                const Mat3d R_ra = mul_mat_transpose(R_rect, va.R_w2c);
                const Mat3d R_rb = mul_mat_transpose(R_rect, vb.R_w2c);
                rectify_view(va, img_a, R_ra, rw, rh, f_rect, cx_r, cy_r,
                             scratch.left_rgb, scratch.left_gray, scratch.left_valid);
                rectify_view(vb, img_b, R_rb, rw, rh, f_rect, cx_r, cy_r,
                             scratch.right_rgb, scratch.right_gray, scratch.right_valid);
                compute_census5x5(scratch.left_gray, rw, rh, scratch.census_l);
                compute_census5x5(scratch.right_gray, rw, rh, scratch.census_r);
                run_sgm_4path(scratch, rw, rh, num_disp);

                // R_rect transpose maps rectified camera coordinates back to world.
                const Mat3d R_rect_T = {R_rect[0], R_rect[3], R_rect[6],
                                        R_rect[1], R_rect[4], R_rect[7],
                                        R_rect[2], R_rect[5], R_rect[8]};
                scratch.best_r_d.assign(rw, -1);
                scratch.best_r_cost.assign(rw, std::numeric_limits<uint32_t>::max());
                auto& out = per_anchor[k];
                const double z_max = 20.0 * extent;
                for (int y = 3; y < rh - 3; y++) {
                    if ((y - 3) % stride != 0) continue;
                    const size_t row_px = (size_t)y * rw;
                    const size_t row_agg = row_px * num_disp;
                    std::fill(scratch.best_r_d.begin(), scratch.best_r_d.end(), -1);
                    std::fill(scratch.best_r_cost.begin(), scratch.best_r_cost.end(),
                              std::numeric_limits<uint32_t>::max());
                    // Build right-to-left winner-takes-all map directly from the same cost volume.
                    for (int x = 3; x < rw - 3; x++) {
                        if (!scratch.left_valid[row_px + x]) continue;
                        const uint16_t* arow = &scratch.agg[row_agg + (size_t)x * num_disp];
                        const int dmax = std::min(num_disp, x - 2);
                        for (int d = 1; d < dmax; d++) {
                            const int xr = x - d;
                            if (!scratch.right_valid[row_px + xr]) continue;
                            const uint32_t c = arow[d];
                            if (c < scratch.best_r_cost[xr]) {
                                scratch.best_r_cost[xr] = c;
                                scratch.best_r_d[xr] = d;
                            }
                        }
                    }
                    for (int x = 3; x < rw - 3; x += stride) {
                        const size_t idx_l = row_px + x;
                        if (!scratch.left_valid[idx_l] || scratch.left_gray[idx_l] <= 3) continue;
                        // Require valid, textured 5x5 patch so flat regions and mask borders are skipped.
                        uint8_t gmin = 255, gmax = 0;
                        bool patch_ok = true;
                        for (int dy = -2; dy <= 2 && patch_ok; dy++) {
                            const size_t prow = (size_t)(y + dy) * rw;
                            for (int dx = -2; dx <= 2; dx++) {
                                const size_t pidx = prow + (x + dx);
                                if (!scratch.left_valid[pidx]) { patch_ok = false; break; }
                                const uint8_t gv = scratch.left_gray[pidx];
                                if (gv < gmin) gmin = gv;
                                if (gv > gmax) gmax = gv;
                            }
                        }
                        if (!patch_ok || (int)gmax - (int)gmin < 8) continue;
                        const uint16_t* arow = &scratch.agg[row_agg + (size_t)x * num_disp];
                        const int dmax = std::min(num_disp - 1, x - 2);
                        int best_d = -1;
                        uint32_t best_c = std::numeric_limits<uint32_t>::max();
                        for (int d = 3; d < dmax; d++) {
                            if (!scratch.right_valid[row_px + (x - d)]) continue;
                            const uint32_t c = arow[d];
                            if (c < best_c) { best_c = c; best_d = d; }
                        }
                        if (best_d <= 3 || best_d + 1 >= num_disp) continue;
                        uint32_t second_c = std::numeric_limits<uint32_t>::max();
                        for (int d = 3; d < dmax; d++) {
                            if (std::abs(d - best_d) <= 1) continue;
                            if (!scratch.right_valid[row_px + (x - d)]) continue;
                            if (arow[d] < second_c) second_c = arow[d];
                        }
                        if (second_c < std::numeric_limits<uint32_t>::max() &&
                            (second_c <= best_c || second_c * 100u < best_c * 110u))
                            continue;
                        const float c_prev = (float)arow[best_d - 1];
                        const float c_cur = (float)arow[best_d];
                        const float c_next = (float)arow[best_d + 1];
                        const float denom = c_prev - 2.0f * c_cur + c_next;
                        float disp = (float)best_d;
                        if (denom > 1e-4f)
                            disp += std::clamp(0.5f * (c_prev - c_next) / denom, -0.5f, 0.5f);
                        if (disp <= 3.0f) continue;
                        const int xr = std::clamp((int)std::lround((float)x - disp), 0, rw - 1);
                        if (scratch.best_r_d[xr] < 0 ||
                            std::abs(disp - (float)scratch.best_r_d[xr]) >= 1.2f)
                            continue;
                        const uint8_t* rgb_l = &scratch.left_rgb[idx_l * 3];
                        const uint8_t* rgb_r = &scratch.right_rgb[(row_px + xr) * 3];
                        const int lr_max = std::max({std::abs((int)rgb_l[0] - (int)rgb_r[0]),
                                                     std::abs((int)rgb_l[1] - (int)rgb_r[1]),
                                                     std::abs((int)rgb_l[2] - (int)rgb_r[2])});
                        if (lr_max >= 32) continue;

                        const double z_val = f_rect * baseline / (double)disp;
                        if (!(z_val > 0.0) || !(z_val < z_max)) continue;
                        const Vec3d p_rect = {((double)x - cx_r) * z_val / f_rect,
                                              ((double)y - cy_r) * z_val / f_rect, z_val};
                        const Vec3d p_world = va.center + mul_mat_vec(R_rect_T, p_rect);
                        const Vec3d p_chk = mul_mat_vec(vc.R_w2c, p_world - vc.center);
                        if (p_chk.z <= 1e-6) continue;
                        double nx = p_chk.x / p_chk.z, ny = p_chk.y / p_chk.z;
                        if (vc.has_dist) {
                            double dxy[2];
                            camhost::distort_point(nx, ny, (int)CameraModelType::PINHOLE,
                                                   vc.dist_tier, vc.dist, dxy);
                            nx = dxy[0];
                            ny = dxy[1];
                        }
                        const int ux = (int)std::lround(vc.fx * nx + vc.cx);
                        const int vy = (int)std::lround(vc.fy * ny + vc.cy);
                        if (ux <= 0 || vy <= 0 || ux >= img_c.w - 1 || vy >= img_c.h - 1) continue;
                        if (!img_c.keep[(size_t)vy * img_c.w + ux]) continue;
                        const uint8_t* rgb_c = &img_c.rgb[((size_t)vy * img_c.w + ux) * 3];
                        const int diff_sum = std::abs((int)rgb_l[0] - (int)rgb_c[0]) +
                                             std::abs((int)rgb_l[1] - (int)rgb_c[1]) +
                                             std::abs((int)rgb_l[2] - (int)rgb_c[2]);
                        if (diff_sum >= 54) continue;  // mean abs diff < 18
                        out.push_back({{p_world.x, p_world.y, p_world.z}, {rgb_l[0], rgb_l[1], rgb_l[2]}});
                    }
                }
            } catch (...) {
                std::lock_guard<std::mutex> lk(err_mu);
                if (!failure) failure = std::current_exception();
                failed.store(true, std::memory_order_relaxed);
            }
        }
    }
    if (failure) std::rethrow_exception(failure);

    std::vector<CandidateSeed> all;
    size_t total = 0;
    for (const auto& batch : per_anchor) total += batch.size();
    st.candidates = (int64_t)total;
    if (total > 0) {
        all.reserve(total);
        for (const auto& batch : per_anchor) all.insert(all.end(), batch.begin(), batch.end());
        const size_t keep = std::min(total, (size_t)cfg.max_points);
        if (keep < total) {
            std::mt19937 rng(cfg.seed);
            for (size_t i = 0; i < keep; i++) {
                std::uniform_int_distribution<size_t> dist(i, total - 1);
                std::swap(all[i], all[dist(rng)]);
            }
            all.resize(keep);
        }
        points.xyz.reserve(points.xyz.size() + all.size() * 3);
        points.rgb.reserve(points.rgb.size() + all.size() * 3);
        for (const CandidateSeed& c : all) {
            points.xyz.push_back(c.xyz[0]);
            points.xyz.push_back(c.xyz[1]);
            points.xyz.push_back(c.xyz[2]);
            points.rgb.push_back(c.rgb[0]);
            points.rgb.push_back(c.rgb[1]);
            points.rgb.push_back(c.rgb[2]);
        }
        st.added = (int64_t)all.size();
    }

    st.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    if (stats) *stats = st;
    if (log) {
        std::vector<double> zs;
        zs.reserve(all.size());
        for (const CandidateSeed& c : all) zs.push_back(norm3({c.xyz[0] - mean_c.x,
                                                                c.xyz[1] - mean_c.y,
                                                                c.xyz[2] - mean_c.z}));
        char msg[160];
        std::snprintf(msg, sizeof msg,
                      "stereo_init: +%lld seeds (%lld candidates, %d anchors, %.2fs, med rad %.3g)",
                      (long long)st.added, (long long)st.candidates, st.anchors_used,
                      st.seconds, median_of(zs));
        log(msg);
    }
    return st.added;
}
