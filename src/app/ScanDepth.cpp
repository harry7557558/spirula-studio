#include "app/ScanDepth.h"

#include "core/CameraModel.h"
#include "core/Env.h"
#include "data/CameraMath.h"
#ifdef SS_HAVE_SCAN_GPU
#include "scandepth/ScanDepthGpu.h"
#else
namespace scandepth { class ScanDepthGpu {}; }
#endif

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace app {
using namespace maprule;
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr float kNone = std::numeric_limits<float>::infinity();
constexpr float kFarthest = std::numeric_limits<float>::max();

// Pixels between a cell's neighbouring points below which it is thinned.
constexpr double kLodSpacing = 0.7;

}  // namespace


ScanCloud build_scan_cloud(const std::vector<double>& xyz, const std::vector<uint8_t>& rgb,
                           double cell_edge) {
    ScanCloud c;
    const size_t n = xyz.size() / 3;
    if (n == 0) return c;
    double lo[3], hi[3];
    for (int a = 0; a < 3; a++) {
        lo[a] = std::numeric_limits<double>::infinity();
        hi[a] = -lo[a];
    }
    for (size_t i = 0; i < n; i++)
        for (int a = 0; a < 3; a++) {
            lo[a] = std::min(lo[a], xyz[i * 3 + a]);
            hi[a] = std::max(hi[a], xyz[i * 3 + a]);
        }
    for (int a = 0; a < 3; a++) c.origin[a] = 0.5 * (lo[a] + hi[a]);

    constexpr uint64_t kAxis = (uint64_t(1) << 21) - 1;
    std::vector<std::pair<uint64_t, uint32_t>> order(n);
    for (size_t i = 0; i < n; i++) {
        uint64_t k = 0;
        for (int a = 0; a < 3; a++)
            k = (k << 21) | std::min(kAxis, (uint64_t)((xyz[i * 3 + a] - lo[a]) / cell_edge));
        order[i] = {k, (uint32_t)i};
    }
    std::sort(order.begin(), order.end());
    c.xyz.resize(n * 3);
    c.rgb.resize(n * 3);
    for (size_t j = 0; j < n; j++) {
        const size_t i = order[j].second;
        for (int a = 0; a < 3; a++) {
            c.xyz[j * 3 + a] = (float)(xyz[i * 3 + a] - c.origin[a]);
            c.rgb[j * 3 + a] = rgb[i * 3 + a];
        }
    }
    for (size_t b = 0; b < n;) {
        size_t e = b;
        float mn[3] = {kNone, kNone, kNone}, mx[3] = {-kNone, -kNone, -kNone};
        for (; e < n && order[e].first == order[b].first; e++)
            for (int a = 0; a < 3; a++) {
                mn[a] = std::min(mn[a], c.xyz[e * 3 + a]);
                mx[a] = std::max(mx[a], c.xyz[e * 3 + a]);
            }
        ScanCloud::Cell cell;
        cell.begin = (uint32_t)b;
        cell.end = (uint32_t)e;
        float r2 = 0;
        for (int a = 0; a < 3; a++) {
            cell.center[a] = 0.5f * (mn[a] + mx[a]);
            r2 += 0.25f * (mx[a] - mn[a]) * (mx[a] - mn[a]);
        }
        cell.radius = std::sqrt(r2);
        // A surface crossing a cube of edge `e` holds ~e^2 of area.
        cell.spacing = (float)(cell_edge / std::sqrt((double)(e - b)));
        c.cells.push_back(cell);
        b = e;
    }
    return c;
}

MapLens make_map_lens(const MapCamera& cam, bool with_rays) {
    MapLens lens;
    lens.cam = cam;
    const int W = cam.width, H = cam.height;
    if (cam.model == (int)CameraModelType::FISHEYE || cam.model == (int)CameraModelType::EQUISOLID) {
        constexpr int kTurns = 180, kSteps = 180;   // 2 and 1 degree
        int last = -1;
        for (int k = 0; k < kTurns; k++) {
            const double phi = 2 * kPi * k / kTurns, cp = std::cos(phi), sp = std::sin(phi);
            for (int t = kSteps - 1; t > last; t--) {
                const double th = kPi * t / kSteps, st = std::sin(th);
                const double ray[3] = {st * cp, st * sp, std::cos(th)};
                double uv[2];
                if (!camhost::project_ray(ray, cam.model, cam.tier, cam.dist, uv)) continue;
                const double px = cam.fx * uv[0] + cam.cx, py = cam.fy * uv[1] + cam.cy;
                if (px >= 0 && py >= 0 && px < W && py < H) last = t;
            }
        }
        // Three degrees for what lies between the directions tried.
        lens.reach = std::min(kPi, kPi * (last + 3) / kSteps);
    }
    if (!with_rays) return lens;
    lens.rays.resize((size_t)W * H * 3);
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            double ray[3] = {0, 0, 0};
            camhost::generate_ray((x + 0.5 - cam.cx) / cam.fx, (y + 0.5 - cam.cy) / cam.fy,
                                  cam.model, cam.tier, cam.dist, ray);
            for (int a = 0; a < 3; a++) lens.rays[((size_t)y * W + x) * 3 + a] = (float)ray[a];
        }
    return lens;
}

std::vector<CellDraw> visible_cells(const ScanCloud& cloud, const MapCamera& cam, double reach,
                                    MapPose& pose) {
    const int W = cam.width, H = cam.height;
    // p_cam = R^T (origin + local - t)
    const double* M = cam.c2w;
    double d[3];
    double* R = pose.R;
    double* b = pose.b;
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 3; c++) R[r * 3 + c] = M[c * 4 + r];
    for (int a = 0; a < 3; a++) d[a] = cloud.origin[a] - M[a * 4 + 3];
    for (int r = 0; r < 3; r++) b[r] = R[r * 3] * d[0] + R[r * 3 + 1] * d[1] + R[r * 3 + 2] * d[2];

    const bool pinhole = cam.model == (int)CameraModelType::PINHOLE;
    // Barrel distortion shows more than the undistorted frame does.
    const double widen = cam.tier ? 1.5 : 1.0;
    const double tx = widen * std::max(cam.cx, W - cam.cx) / cam.fx;
    const double ty = widen * std::max(cam.cy, H - cam.cy) / cam.fy;
    const double sx = std::sqrt(1 + tx * tx), sy = std::sqrt(1 + ty * ty);
    std::vector<CellDraw> out;
    for (const ScanCloud::Cell& cell : cloud.cells) {
        const float* q = cell.center;
        double c[3];
        for (int r = 0; r < 3; r++)
            c[r] = R[r * 3] * q[0] + R[r * 3 + 1] * q[1] + R[r * 3 + 2] * q[2] + b[r];
        const double rad = cell.radius;
        const double away = std::sqrt(c[0] * c[0] + c[1] * c[1] + c[2] * c[2]);
        if (pinhole) {
            if (c[2] < -rad) continue;
            if (c[0] - tx * c[2] > rad * sx || -c[0] - tx * c[2] > rad * sx) continue;
            if (c[1] - ty * c[2] > rad * sy || -c[1] - ty * c[2] > rad * sy) continue;
        } else if (reach < kPi && away > rad &&
                   std::acos(std::clamp(c[2] / away, -1.0, 1.0)) - std::asin(rad / away) > reach) {
            continue;
        }
        // A cell far enough away that its points are several to a pixel is
        // drawn from every k-th of them: the front-most per pixel barely moves,
        // and the 2138-image XGRIDS set spent most of its time there.
        const double nearest = std::max(0.05, away - rad);
        const double px_spacing = cam.fx * cell.spacing / nearest;
        const uint32_t stride = px_spacing >= kLodSpacing ? 1u
            : (uint32_t)std::min(64.0, std::floor(kLodSpacing * kLodSpacing / (px_spacing * px_spacing)));
        out.push_back({cell.begin, cell.end, stride, cell.spacing, (float)away});
    }
    return out;
}

namespace {

// camhost::project_ray to a pixel of the map, but for its costly test that the
// lens has not folded, which is valid_distortion(uv) and the caller's to make.
// `cos_reach` is -2 where nothing is out of reach.
inline bool to_pixel(const MapCamera& cam, double cos_reach, const double p[3], double range,
                     double uv[2], double px[2]) {
    const bool wraps = cam.model == (int)CameraModelType::EQUIRECTANGULAR;
    double u, v;
    if (cam.model == (int)CameraModelType::PINHOLE) {
        if (p[2] < 0.01) return false;
        u = p[0] / p[2];
        v = p[1] / p[2];
    } else if (wraps) {
        u = std::atan2(p[0], p[2]);
        v = std::atan2(p[1], std::sqrt(p[0] * p[0] + p[2] * p[2]));
    } else {
        if (p[2] < cos_reach * range) return false;
        const double rxy = std::sqrt(p[0] * p[0] + p[1] * p[1]);
        const double theta = std::atan2(rxy, p[2]);
        if (theta >= kPi) return false;
        const double s = rxy < 1e-12 ? 0.0
            : (cam.model == (int)CameraModelType::FISHEYE ? theta : 2.0 * std::sin(0.5 * theta)) / rxy;
        u = p[0] * s;
        v = p[1] * s;
    }
    uv[0] = u;
    uv[1] = v;
    double bent[2] = {u, v};
    if (cam.tier != (int)CameraDistortionType::None && !wraps)
        camhost::distort_lens(u, v, cam.tier, cam.dist, bent);
    px[0] = cam.fx * bent[0] + cam.cx;
    px[1] = cam.fy * bent[1] + cam.cy;
    return px[0] >= 0 && px[1] >= 0 && px[0] < cam.width && px[1] < cam.height;
}

inline bool folded(const MapCamera& cam, const double uv[2]) {
    return cam.model != (int)CameraModelType::EQUIRECTANGULAR &&
           !camhost::valid_distortion(uv[0], uv[1], cam.tier, cam.dist);
}

// `best` and, when given, `index` take the front-most point per pixel.
void splat(const ScanCloud& cloud, const MapCamera& cam, double reach, bool ray_depth,
           std::vector<float>& best, uint32_t* index) {
    const int W = cam.width, H = cam.height;
    best.assign((size_t)W * H, kNone);
    MapPose pose;
    std::vector<CellDraw> cells = visible_cells(cloud, cam, reach, pose);
    // Near ones first, so most of what they hide is never written.
    std::sort(cells.begin(), cells.end(), [](const CellDraw& a, const CellDraw& b) {
        return a.away != b.away ? a.away < b.away : a.begin < b.begin;
    });
    const double* R = pose.R;
    const double* b = pose.b;
    const bool wraps = cam.model == (int)CameraModelType::EQUIRECTANGULAR;
    const double cos_reach = reach < kPi ? std::cos(reach) : -2.0;
    for (const CellDraw& cell : cells) {
        const double grow = 0.5 * cam.fx * cell.spacing;
        for (uint32_t i = cell.begin; i < cell.end; i += cell.stride) {
            const float* q = &cloud.xyz[(size_t)i * 3];
            double p[3];
            for (int r = 0; r < 3; r++)
                p[r] = R[r * 3] * q[0] + R[r * 3 + 1] * q[1] + R[r * 3 + 2] * q[2] + b[r];
            const double range = std::sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
            double uv[2], px[2];
            if (!to_pixel(cam, cos_reach, p, range, uv, px)) continue;
            const float dist = ray_depth ? (float)range : (float)p[2];
            // Behind the image plane of a wide lens there is no planar depth.
            if (!(dist > 0)) continue;
            const int r = std::min(kMaxFootprint, (int)(grow / range));
            const int x0 = (int)px[0], y0 = (int)px[1];
            if (r == 0) {
                // Most points are behind what is drawn already.
                const size_t k = (size_t)y0 * W + x0;
                if (dist < best[k] && !folded(cam, uv)) {
                    best[k] = dist;
                    if (index) index[k] = i;
                }
                continue;
            }
            if (folded(cam, uv)) continue;
            for (int y = std::max(0, y0 - r); y <= std::min(H - 1, y0 + r); y++)
                for (int dx = -r; dx <= r; dx++) {
                    int x = x0 + dx;
                    if (wraps) x = (x % W + W) % W;
                    else if (x < 0 || x >= W) continue;
                    const size_t k = (size_t)y * W + (size_t)x;
                    if (dist < best[k]) {
                        best[k] = dist;
                        if (index) index[k] = i;
                    }
                }
        }
    }
}

}  // namespace

bool map_pixel(const MapLens& lens, const double p[3], double px[2]) {
    double uv[2];
    return to_pixel(lens.cam, lens.reach < kPi ? std::cos(lens.reach) : -2.0, p,
                    std::sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]), uv, px) &&
           !folded(lens.cam, uv);
}

void render_front(const ScanCloud& cloud, const MapCamera& cam, bool ray_depth,
                  std::vector<uint32_t>& index, std::vector<float>& depth) {
    index.assign((size_t)cam.width * cam.height, UINT32_MAX);
    splat(cloud, cam, kPi, ray_depth, depth, index.data());
    for (float& d : depth)
        if (d == kNone) d = 0.0f;
}

void render_color(const ScanCloud& cloud, const MapCamera& cam, std::vector<uint8_t>& rgb) {
    std::vector<uint32_t> index;
    std::vector<float> depth;
    render_front(cloud, cam, false, index, depth);
    const int W = cam.width, H = cam.height;
    rgb.assign((size_t)W * H * 3, 0);
    // A far point seen through a gap in a nearer surface is not what a camera
    // there would see.
    std::vector<float> rows((size_t)W * H);
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            float m = kNone;
            for (int k = std::max(0, x - 2); k <= std::min(W - 1, x + 2); k++) {
                const float v = depth[(size_t)y * W + k];
                if (v > 0) m = std::min(m, v);
            }
            rows[(size_t)y * W + x] = m;
        }
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            float m = kNone;
            for (int k = std::max(0, y - 2); k <= std::min(H - 1, y + 2); k++)
                m = std::min(m, rows[(size_t)k * W + x]);
            const size_t j = (size_t)y * W + x;
            if (depth[j] > m * kBleedRatio + kBleedSlack) {
                depth[j] = 0;
                index[j] = UINT32_MAX;
            }
        }
    std::vector<float> col((size_t)W * H * 3, 0.0f);
    for (size_t k = 0; k < index.size(); k++)
        if (index[k] != UINT32_MAX)
            for (int c = 0; c < 3; c++) col[k * 3 + c] = cloud.rgb[(size_t)index[k] * 3 + c];
    for (int pass = 0; pass < kFillPasses; pass++) {
        std::vector<float> d2 = depth, c2 = col;
        for (int y = 1; y < H - 1; y++)
            for (int x = 1; x < W - 1; x++) {
                const size_t k = (size_t)y * W + x;
                if (depth[k] > 0) continue;
                float lo = kNone, hi = 0, sum = 0, cs[3] = {0, 0, 0};
                int n = 0;
                for (int dy = -1; dy <= 1; dy++)
                    for (int dx = -1; dx <= 1; dx++) {
                        const size_t j = (size_t)(y + dy) * W + (x + dx);
                        if (!(depth[j] > 0)) continue;
                        lo = std::min(lo, depth[j]);
                        hi = std::max(hi, depth[j]);
                        sum += depth[j];
                        for (int c = 0; c < 3; c++) cs[c] += col[j * 3 + c];
                        n++;
                    }
                if (n >= kFillNeighbours && hi <= lo * kFillSpread) {
                    d2[k] = sum / n;
                    for (int c = 0; c < 3; c++) c2[k * 3 + c] = cs[c] / n;
                }
            }
        depth.swap(d2);
        col.swap(c2);
    }
    for (size_t k = 0; k < col.size(); k++) rgb[k] = (uint8_t)std::lround(col[k]);
}

void render_depth_normal(const ScanCloud& cloud, const MapCamera& cam, bool ray_depth,
                         std::vector<float>& depth, std::vector<float>& normal) {
    render_depth_normal(cloud, cam, make_map_lens(cam), ray_depth, depth, normal);
}

void render_depth_normal(const ScanCloud& cloud, const MapCamera& cam, const MapLens& lens, bool ray_depth,
                         std::vector<float>& depth, std::vector<float>& normal) {
    splat(cloud, cam, lens.reach, ray_depth, depth, nullptr);
    const int W = cam.width, H = cam.height;
    const bool wraps = cam.model == (int)CameraModelType::EQUIRECTANGULAR;
    const int r = map_stencil(W, H);

    // Nearest depth over the window, rows then columns; a row is padded by
    // what lies past its ends so the inner loops hold no branch.
    std::vector<float> rows((size_t)W * H), pad((size_t)W + 2 * r), nearest((size_t)W);
    for (int y = 0; y < H; y++) {
        const float* in = &depth[(size_t)y * W];
        for (int k = 0; k < r; k++) {
            pad[(size_t)k] = wraps ? in[(((k - r) % W) + W) % W] : in[0];
            pad[(size_t)W + r + k] = wraps ? in[k % W] : in[W - 1];
        }
        std::copy(in, in + W, pad.begin() + r);
        float* out = &rows[(size_t)y * W];
        std::copy(pad.begin(), pad.begin() + W, out);
        for (int k = 1; k <= 2 * r; k++) {
            const float* p = &pad[(size_t)k];
            for (int x = 0; x < W; x++) out[x] = p[x] < out[x] ? p[x] : out[x];
        }
    }
    for (int y = 0; y < H; y++) {
        std::copy_n(&rows[(size_t)std::max(0, y - r) * W], W, nearest.begin());
        for (int k = -r + 1; k <= r; k++) {
            const float* p = &rows[(size_t)std::clamp(y + k, 0, H - 1) * W];
            for (int x = 0; x < W; x++) nearest[(size_t)x] = p[x] < nearest[(size_t)x] ? p[x] : nearest[(size_t)x];
        }
        // Nothing at all (kNone) fails the same comparison and becomes 0.
        float* d = &depth[(size_t)y * W];
        for (int x = 0; x < W; x++) {
            const float most = std::min(nearest[(size_t)x] * kBleedRatio + kBleedSlack, kFarthest);
            d[x] = d[x] > most ? 0.0f : d[x];
        }
    }

    // A pass changes only what touches a pixel the last one filled, so later
    // passes look at those alone.
    std::vector<uint32_t> look, next;
    std::vector<uint8_t> queued((size_t)W * H, 0);
    std::vector<std::pair<uint32_t, float>> filled;
    for (size_t k = 0; k < depth.size(); k++)
        if (!(depth[k] > 0)) look.push_back((uint32_t)k);
    for (int pass = 0; pass < kFillPasses && !look.empty(); pass++) {
        filled.clear();
        for (uint32_t k : look) {
            const int x = (int)(k % (uint32_t)W), y = (int)(k / (uint32_t)W);
            float lo = kNone, hi = 0, sum = 0;
            int n = 0;
            for (int yy = std::max(0, y - 1); yy <= std::min(H - 1, y + 1); yy++)
                for (int dx = -1; dx <= 1; dx++) {
                    const int xx = wraps ? (x + dx + W) % W : std::clamp(x + dx, 0, W - 1);
                    const float v = depth[(size_t)yy * W + xx];
                    if (!(v > 0)) continue;
                    lo = std::min(lo, v);
                    hi = std::max(hi, v);
                    sum += v;
                    n++;
                }
            if (n >= kFillNeighbours && hi <= lo * kFillSpread) filled.push_back({k, sum / n});
        }
        for (const auto& [k, v] : filled) depth[k] = v;
        next.clear();
        for (const auto& [k, v] : filled) {
            const int x = (int)(k % (uint32_t)W), y = (int)(k / (uint32_t)W);
            for (int yy = std::max(0, y - 1); yy <= std::min(H - 1, y + 1); yy++)
                for (int dx = -1; dx <= 1; dx++) {
                    const int xx = wraps ? (x + dx + W) % W : std::clamp(x + dx, 0, W - 1);
                    const size_t j = (size_t)yy * W + xx;
                    if (depth[j] > 0 || queued[j]) continue;
                    queued[j] = 1;
                    next.push_back((uint32_t)j);
                }
        }
        for (uint32_t k : next) queued[k] = 0;
        look.swap(next);
    }

    auto point = [&](size_t k, float out[3]) {
        const float* ray = &lens.rays[k * 3];
        // Planar depth scales the ray to z = 1.
        const float s = ray_depth ? depth[k] : (ray[2] > 1e-6f ? depth[k] / ray[2] : 0.0f);
        for (int a = 0; a < 3; a++) out[a] = ray[a] * s;
    };
    normal.assign((size_t)W * H * 3, 0.0f);
    for (int y = r; y < H - r; y++)
        for (int x = wraps ? 0 : r; x < (wraps ? W : W - r); x++) {
            const size_t row = (size_t)y * W, k = row + x;
            const float d0 = depth[k];
            if (!(d0 > 0)) continue;
            const size_t at[4] = {x >= r ? k - r : row + (size_t)((x - r) % W + W) % W,
                                  x + r < W ? k + r : row + (size_t)(x + r) % W,
                                  k - (size_t)r * W, k + (size_t)r * W};
            const float most = kNormalSpread * d0;
            bool ok = true;
            for (size_t j : at) ok = ok && depth[j] > 0 && std::fabs(depth[j] - d0) <= most;
            if (!ok) continue;
            float p[4][3], c[3];
            for (int j = 0; j < 4; j++) point(at[j], p[j]);
            point(k, c);
            const float dx[3] = {p[1][0] - p[0][0], p[1][1] - p[0][1], p[1][2] - p[0][2]};
            const float dy[3] = {p[2][0] - p[3][0], p[2][1] - p[3][1], p[2][2] - p[3][2]};
            float n[3] = {dx[1] * dy[2] - dx[2] * dy[1], dx[2] * dy[0] - dx[0] * dy[2],
                          dx[0] * dy[1] - dx[1] * dy[0]};
            const float len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
            if (!(len > 0)) continue;
            const float face = n[0] * c[0] + n[1] * c[1] + n[2] * c[2] > 0 ? -1.0f : 1.0f;
            for (int a = 0; a < 3; a++) normal[k * 3 + a] = face * n[a] / len;
        }
}

// ================
// Many views of one scan
// ================

namespace {

bool same_lens(const MapCamera& a, const MapCamera& b) {
    return a.model == b.model && a.tier == b.tier && a.width == b.width && a.height == b.height &&
           a.fx == b.fx && a.fy == b.fy && a.cx == b.cx && a.cy == b.cy &&
           std::equal(a.dist, a.dist + 8, b.dist);
}

}  // namespace

MapRenderer::MapRenderer(const ScanCloud& cloud, size_t max_pixels) : _cloud(cloud) {
#ifdef SS_HAVE_SCAN_GPU
    const char* cpu = spirula::env("SCAN_CPU");
    if (cpu && std::string(cpu) == "1") {
        _why_host = "SS_SCAN_CPU=1";
        return;
    }
    auto gpu = std::make_unique<scandepth::ScanDepthGpu>();
    _why_host = gpu->open(cloud, max_pixels);
    if (_why_host.empty()) _gpu = std::move(gpu);
#else
    (void)max_pixels;
#endif
}

MapRenderer::~MapRenderer() = default;

std::string MapRenderer::device() const {
#ifdef SS_HAVE_SCAN_GPU
    if (_gpu) return _gpu->device_name();
#endif
    return "";
}

std::shared_ptr<const MapLens> MapRenderer::lens(const MapCamera& cam, bool with_rays) {
    // Enough for a rig's cameras; photographs that each have a lens of their
    // own hold no more than this many ray tables beyond the ones in use.
    constexpr size_t kKept = 4;
    {
        std::lock_guard<std::mutex> lk(_mu);
        for (size_t k = 0; k < _lenses.size(); k++)
            if (same_lens(_lenses[k]->cam, cam) && (!with_rays || !_lenses[k]->rays.empty())) {
                std::rotate(_lenses.begin(), _lenses.begin() + (long)k, _lenses.begin() + (long)k + 1);
                return _lenses.front();
            }
    }
    auto made = std::make_shared<const MapLens>(make_map_lens(cam, with_rays));
    std::lock_guard<std::mutex> lk(_mu);
    _lenses.insert(_lenses.begin(), made);
    if (_lenses.size() > kKept) _lenses.pop_back();
    return made;
}

void MapRenderer::render(const MapCamera& cam, bool ray_depth, std::vector<float>& depth,
                         std::vector<uint8_t>& normal) {
#ifdef SS_HAVE_SCAN_GPU
    if (_gpu) {
        const std::shared_ptr<const MapLens> l = lens(cam, false);
        MapPose pose;
        const std::vector<CellDraw> cells = visible_cells(_cloud, cam, l->reach, pose);
        if (_gpu->render(cam, l->reach, pose, cells, ray_depth, depth, normal)) return;
    }
#endif
    std::vector<float> n;
    render_depth_normal(_cloud, cam, *lens(cam, true), ray_depth, depth, n);
    normal.assign(n.size(), 0);
    for (size_t k = 0; k < n.size(); k += 3) {
        if (n[k] == 0 && n[k + 1] == 0 && n[k + 2] == 0) continue;
        for (size_t c = k; c < k + 3; c++)
            normal[c] = (uint8_t)(std::clamp(127.5f + 127.5f * n[c], 0.0f, 255.0f) + 0.5f);
    }
}

}  // namespace app
