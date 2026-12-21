// Klt.cpp -- see Klt.h.

#include "sfm/slam/Klt.h"

#include "sfm/ba/CpuParallel.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace sfm::slam {

void Pyramid::build(const uint8_t* src, int width, int height, int levels) {
    level.resize(1);
    w.assign(1, width);
    h.assign(1, height);
    level[0].assign(src, src + (size_t)width * height);
    while ((int)level.size() < levels && w.back() >= 80 && h.back() >= 80) {
        const int pw = w.back(), nw = pw / 2, nh = h.back() / 2;
        level.emplace_back((size_t)nw * nh);
        const std::vector<uint8_t>& up = level[level.size() - 2];
        std::vector<uint8_t>& d = level.back();
        for (int y = 0; y < nh; y++) {
            const uint8_t* r0 = up.data() + (size_t)(2 * y) * pw;
            const uint8_t* r1 = r0 + pw;
            uint8_t* o = d.data() + (size_t)y * nw;
            for (int x = 0; x < nw; x++)
                o[x] = (uint8_t)((r0[2 * x] + r0[2 * x + 1] + r1[2 * x] + r1[2 * x + 1] + 2) >> 2);
        }
        w.push_back(nw);
        h.push_back(nh);
    }
}

namespace {

constexpr int kMaxRadius = 7;
constexpr int kMaxSide = 2 * kMaxRadius + 1;

// A (2r+1)^2 window with its top-left sample at (x - r, y - r), bilinear with
// one pair of weights for the whole window. False when it leaves the image.
bool sampleWindow(const uint8_t* im, int w, int h, float x, float y, int r, float* out) {
    const float fx = std::floor(x), fy = std::floor(y);
    const int x0 = (int)fx - r, y0 = (int)fy - r, side = 2 * r + 1;
    if (x0 < 0 || y0 < 0 || x0 + side + 1 > w || y0 + side + 1 > h) return false;
    const float ax = x - fx, ay = y - fy;
    const float w00 = (1 - ax) * (1 - ay), w01 = ax * (1 - ay), w10 = (1 - ax) * ay, w11 = ax * ay;
    for (int j = 0; j < side; j++) {
        const uint8_t* p = im + (size_t)(y0 + j) * w + x0;
        const uint8_t* q = p + w;
        float* o = out + j * side;
        for (int i = 0; i < side; i++)
            o[i] = w00 * p[i] + w01 * p[i + 1] + w10 * q[i] + w11 * q[i + 1];
    }
    return true;
}

// The same with the frame's edge repeated outwards. For the coarse levels, where
// a window near the edge would otherwise skip the level and leave the fine
// one a shift beyond its reach.
void sampleWindowClamped(const uint8_t* im, int w, int h, float x, float y, int r, float* out) {
    const float fx = std::floor(x), fy = std::floor(y);
    const int x0 = (int)fx - r, y0 = (int)fy - r, side = 2 * r + 1;
    const float ax = x - fx, ay = y - fy;
    auto at = [&](int xi, int yi) {
        xi = std::min(std::max(xi, 0), w - 1);
        yi = std::min(std::max(yi, 0), h - 1);
        return (float)im[(size_t)yi * w + xi];
    };
    for (int j = 0; j < side; j++)
        for (int i = 0; i < side; i++) {
            const float t = at(x0 + i, y0 + j) * (1 - ax) + at(x0 + i + 1, y0 + j) * ax;
            const float b = at(x0 + i, y0 + j + 1) * (1 - ax) + at(x0 + i + 1, y0 + j + 1) * ax;
            out[j * side + i] = t * (1 - ay) + b * ay;
        }
}

// One point, coarse to fine, inverse compositional: the template's gradients
// and normal matrix are built once per level. `d` is the displacement at
// level 0 and carries the caller's guess in.
bool trackOne(const Pyramid& a, const Pyramid& b, Pt from, Pt& d, const KltOptions& opt) {
    const int r = std::min(opt.radius, kMaxRadius), side = 2 * r + 1, n = side * side;
    const int big = side + 2;
    float tpl[(kMaxSide + 2) * (kMaxSide + 2)], gx[kMaxSide * kMaxSide], gy[kMaxSide * kMaxSide];
    float t0[kMaxSide * kMaxSide], cur[kMaxSide * kMaxSide];
    bool fitted = false;
    float residual = 1e9f;
    for (int L = a.levels() - 1; L >= 0; --L) {
        const float sc = 1.0f / (float)(1 << L);
        const int w = a.w[(size_t)L], h = a.h[(size_t)L];
        const float px = from.x * sc, py = from.y * sc;
        if (!sampleWindow(a.level[(size_t)L].data(), w, h, px, py, r + 1, tpl)) {
            if (L == 0 || px < 0 || py < 0 || px > w - 1 || py > h - 1) continue;
            sampleWindowClamped(a.level[(size_t)L].data(), w, h, px, py, r + 1, tpl);
        }
        float gxx = 0, gxy = 0, gyy = 0, mean_t = 0;
        for (int j = 0; j < side; j++)
            for (int i = 0; i < side; i++) {
                const float* c = tpl + (j + 1) * big + (i + 1);
                const int k = j * side + i;
                gx[k] = 0.5f * (c[1] - c[-1]);
                gy[k] = 0.5f * (c[big] - c[-big]);
                t0[k] = c[0];
                mean_t += c[0];
                gxx += gx[k] * gx[k];
                gxy += gx[k] * gy[k];
                gyy += gy[k] * gy[k];
            }
        mean_t /= (float)n;
        const float det = gxx * gyy - gxy * gxy;
        const float lo = 0.5f * (gxx + gyy - std::sqrt((gxx - gyy) * (gxx - gyy) + 4 * gxy * gxy));
        if (det < 1e-3f || lo < 1.5f * (float)n) continue;
        const float inv = 1.0f / det;
        float dx = d.x * sc, dy = d.y * sc;
        bool level_ok = false;
        for (int it = 0; it < opt.iterations; it++) {
            if (!sampleWindow(b.level[(size_t)L].data(), w, h, px + dx, py + dy, r, cur)) {
                const float qx = px + dx, qy = py + dy;
                if (L == 0 || qx < 0 || qy < 0 || qx > w - 1 || qy > h - 1) {
                    level_ok = false;
                    break;
                }
                sampleWindowClamped(b.level[(size_t)L].data(), w, h, qx, qy, r, cur);
            }
            float mean_c = 0;
            for (int k = 0; k < n; k++) mean_c += cur[k];
            mean_c /= (float)n;
            float bx = 0, by = 0, err = 0;
            for (int k = 0; k < n; k++) {
                const float e = (t0[k] - mean_t) - (cur[k] - mean_c);
                bx += gx[k] * e;
                by += gy[k] * e;
                err += std::fabs(e);
            }
            residual = err / (float)n;
            level_ok = true;
            const float sx = (gyy * bx - gxy * by) * inv, sy = (gxx * by - gxy * bx) * inv;
            dx += sx;
            dy += sy;
            if (sx * sx + sy * sy < 0.0009f) break;
        }
        if (!level_ok) {
            if (L == 0) return false;
            continue;
        }
        d.x = dx / sc;
        d.y = dy / sc;
        fitted = L == 0;
    }
    return fitted && residual <= opt.max_residual;
}

}  // namespace

bool trackPoint(const Pyramid& a, const Pyramid& b, Pt from, Pt& to, const KltOptions& opt) {
    Pt d{to.x - from.x, to.y - from.y};
    if (!trackOne(a, b, from, d, opt)) return false;
    const Pt landed{from.x + d.x, from.y + d.y};
    if (opt.max_round_trip > 0) {
        Pt back{-d.x, -d.y};
        if (!trackOne(b, a, landed, back, opt)) return false;
        const float ex = d.x + back.x, ey = d.y + back.y;
        if (ex * ex + ey * ey > opt.max_round_trip * opt.max_round_trip) return false;
    }
    to = landed;
    return true;
}

void trackPoints(const Pyramid& a, const Pyramid& b, const std::vector<Pt>& from,
                 std::vector<Pt>& to, std::vector<uint8_t>& ok, const KltOptions& opt) {
    const size_t n = from.size();
    to.resize(n, Pt{});
    ok.assign(n, 0);
    if (n == 0 || a.empty() || b.empty()) return;
    const int tasks = (int)((n + kTrackGrain - 1) / kTrackGrain);
    bacpu::Pool::get().run(tasks, [&](int task, int) {
        const size_t lo = (size_t)task * kTrackGrain, hi = std::min(n, lo + kTrackGrain);
        for (size_t i = lo; i < hi; i++) ok[i] = trackPoint(a, b, from[i], to[i], opt) ? 1 : 0;
    });
}

bool coarseShift(const Pyramid& a, const Pyramid& b, Pt& shift) {
    if (a.empty() || b.empty() || a.levels() != b.levels()) return false;
    // Zero-mean correlation over the part both pictures hold, so an exposure
    // step between them is no mismatch.
    auto score = [&](int L, int dx, int dy) {
        const int w = a.w[(size_t)L], h = a.h[(size_t)L];
        const uint8_t* A = a.level[(size_t)L].data();
        const uint8_t* B = b.level[(size_t)L].data();
        const int x0 = std::max(0, -dx), x1 = std::min(w, w - dx);
        const int y0 = std::max(0, -dy), y1 = std::min(h, h - dy);
        if (x1 - x0 < w / 5 || y1 - y0 < h / 5) return -1.0;
        double sa = 0, sb = 0, saa = 0, sbb = 0, sab = 0;
        for (int y = y0; y < y1; y++) {
            const uint8_t* pa = A + (size_t)y * w;
            const uint8_t* pb = B + (size_t)(y + dy) * w + dx;
            int la = 0, lb = 0, laa = 0, lbb = 0, lab = 0;
            for (int x = x0; x < x1; x++) {
                const int u = pa[x], v = pb[x];
                la += u;
                lb += v;
                laa += u * u;
                lbb += v * v;
                lab += u * v;
            }
            sa += la;
            sb += lb;
            saa += laa;
            sbb += lbb;
            sab += lab;
        }
        const double n = (double)(x1 - x0) * (y1 - y0);
        const double va = saa - sa * sa / n, vb = sbb - sb * sb / n;
        return va > n && vb > n ? (sab - sa * sb / n) / std::sqrt(va * vb) : -1.0;
    };
    int L = a.levels() - 1;
    const int rx = (int)(0.4 * a.w[(size_t)L]), ry = (int)(0.4 * a.h[(size_t)L]);
    double best = -2;
    int bx = 0, by = 0;
    for (int dy = -ry; dy <= ry; dy += 2)
        for (int dx = -rx; dx <= rx; dx += 2) {
            const double c = score(L, dx, dy);
            if (c > best) best = c, bx = dx, by = dy;
        }
    // To a pixel on that level, then on each finer one down to the second.
    for (;; L--) {
        const int cx = bx, cy = by;
        for (int dy = cy - 1; dy <= cy + 1; dy++)
            for (int dx = cx - 1; dx <= cx + 1; dx++) {
                const double c = score(L, dx, dy);
                if (c > best) best = c, bx = dx, by = dy;
            }
        if (L <= 1) break;
        bx *= 2;
        by *= 2;
        best = score(L - 1, bx, by);
    }
    shift = {(float)(bx << L), (float)(by << L)};
    return best > 0.6;
}

void detectCorners(const Pyramid& p, const uint8_t* mask, const std::vector<Pt>& taken,
                   int spacing, int max_count, std::vector<Pt>& out) {
    out.clear();
    if (p.empty() || max_count <= 0) return;
    const int w = p.w[0], h = p.h[0];
    const uint8_t* im = p.level[0].data();
    spacing = std::max(4, spacing);
    const int gw = (w + spacing - 1) / spacing, gh = (h + spacing - 1) / spacing;
    std::vector<uint8_t> used((size_t)gw * gh, 0);
    for (const Pt& t : taken) {
        const int cx = (int)(t.x / spacing), cy = (int)(t.y / spacing);
        if (cx >= 0 && cy >= 0 && cx < gw && cy < gh) used[(size_t)cy * gw + cx] = 1;
    }
    struct Best {
        float score = 0;
        Pt at;
    };
    std::vector<Best> best((size_t)gw * gh);
    // The smaller eigenvalue of the 5x5 structure tensor, one grid row a task.
    constexpr int kWin = 2, kBorder = 8;
    bacpu::Pool::get().run(gh, [&](int gy, int) {
        const int y_lo = std::max(kBorder, gy * spacing), y_hi = std::min(h - kBorder, (gy + 1) * spacing);
        std::vector<float> ixx((size_t)w * (2 * kWin + 1)), ixy(ixx.size()), iyy(ixx.size());
        std::vector<float> cxx((size_t)w), cxy((size_t)w), cyy((size_t)w);
        auto fillRow = [&](int y, int slot) {
            const uint8_t* r = im + (size_t)y * w;
            float* a = ixx.data() + (size_t)slot * w;
            float* b = ixy.data() + (size_t)slot * w;
            float* c = iyy.data() + (size_t)slot * w;
            for (int x = 1; x < w - 1; x++) {
                const float dx = 0.5f * (float)(r[x + 1] - r[x - 1]);
                const float dy = 0.5f * (float)(r[x + w] - r[x - w]);
                a[x] = dx * dx;
                b[x] = dx * dy;
                c[x] = dy * dy;
            }
        };
        for (int y = y_lo; y < y_hi; y++) {
            // Rebuilt per row rather than slid: a grid row is `spacing` rows.
            std::fill(cxx.begin(), cxx.end(), 0.0f);
            std::fill(cxy.begin(), cxy.end(), 0.0f);
            std::fill(cyy.begin(), cyy.end(), 0.0f);
            for (int j = -kWin; j <= kWin; j++) {
                const int slot = j + kWin;
                fillRow(y + j, slot);
                const float* a = ixx.data() + (size_t)slot * w;
                const float* b = ixy.data() + (size_t)slot * w;
                const float* c = iyy.data() + (size_t)slot * w;
                for (int x = 1; x < w - 1; x++) {
                    cxx[(size_t)x] += a[x];
                    cxy[(size_t)x] += b[x];
                    cyy[(size_t)x] += c[x];
                }
            }
            float sxx = 0, sxy = 0, syy = 0;
            for (int x = kBorder - kWin; x <= kBorder + kWin; x++) {
                sxx += cxx[(size_t)x];
                sxy += cxy[(size_t)x];
                syy += cyy[(size_t)x];
            }
            for (int x = kBorder; x < w - kBorder; x++) {
                if (x > kBorder) {
                    sxx += cxx[(size_t)(x + kWin)] - cxx[(size_t)(x - kWin - 1)];
                    sxy += cxy[(size_t)(x + kWin)] - cxy[(size_t)(x - kWin - 1)];
                    syy += cyy[(size_t)(x + kWin)] - cyy[(size_t)(x - kWin - 1)];
                }
                if (mask && !mask[(size_t)y * w + x]) continue;
                const float lo =
                    0.5f * (sxx + syy - std::sqrt((sxx - syy) * (sxx - syy) + 4 * sxy * sxy));
                Best& cell = best[(size_t)gy * gw + x / spacing];
                if (lo > cell.score) {
                    cell.score = lo;
                    cell.at = {(float)x, (float)y};
                }
            }
        }
    });
    std::vector<Best> picked;
    float top = 0;
    for (size_t c = 0; c < best.size(); c++) {
        if (used[c] || best[c].score <= 0) continue;
        picked.push_back(best[c]);
        top = std::max(top, best[c].score);
    }
    // 25 summed squared gradients: a corner needs about three grey levels of
    // contrast in both directions, and at least a hundredth of the best.
    const float floor_score = std::max(25.0f * 9.0f, 0.01f * top);
    picked.erase(std::remove_if(picked.begin(), picked.end(),
                                [&](const Best& b) { return b.score < floor_score; }),
                 picked.end());
    std::sort(picked.begin(), picked.end(),
              [](const Best& x, const Best& y) { return x.score > y.score; });
    if ((int)picked.size() > max_count) picked.resize((size_t)max_count);
    for (const Best& b : picked) out.push_back(b.at);
}

}  // namespace sfm::slam
