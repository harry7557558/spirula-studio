#pragma once

// A video's factory lens calibration (Telemetry.h LensCalibration) as #119's
// per-camera COLMAP params: one CameraOverride per lens folder, only where no
// setting a person gave already covers it. docs/notes/imu-gps-for-sfm.md §2.1, §2.3.

#include "sfm/SfmConfig.h"
#include "sfm/core/Camera.h"
#include "sfm/core/CameraSetup.h"
#include "sfm/core/Exif.h"
#include "sfm/core/Image.h"
#include "sfm/core/Telemetry.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace sfm {

// Where the maker's own model puts a camera-frame ray, in pixels of the frame
// the calibration is stated in. False where the model has no image of it.
inline bool lensProject(const LensCalibration& l, const Vec3& ray, Vec2& px) {
    const double d = ray.norm();
    if (!(d > 0)) return false;
    double x, y;
    if (l.form == LensForm::OpenCV) {
        if (!(ray.z > 1e-9 * d)) return false;
        const double mx = ray.x / ray.z, my = ray.y / ray.z, r2 = mx * mx + my * my;
        const double num = 1 + r2 * (l.k[0] + r2 * (l.k[1] + r2 * l.k[2]));
        const double den = 1 + r2 * (l.den[0] + r2 * (l.den[1] + r2 * l.den[2]));
        if (!(den > 0)) return false;
        const double R = num / den;
        x = mx * R + 2 * l.p1 * mx * my + l.p2 * (r2 + 2 * mx * mx);
        y = my * R + l.p1 * (r2 + 2 * my * my) + 2 * l.p2 * mx * my;
    } else if (l.form == LensForm::Mei) {
        const double w = l.xi * d + ray.z;
        if (!(w > 1e-9 * d)) return false;
        const double mx = ray.x / w, my = ray.y / w, r2 = mx * mx + my * my;
        const double* c = l.mei;
        const double R = 1 + r2 * (c[0] + r2 * (c[1] + r2 * (c[2] + r2 * (c[3] + r2 * c[4]))));
        const double ta = c[5] + c[7] * r2, tb = c[6] + c[8] * r2;
        x = mx * R + (r2 + 2 * mx * mx) * ta + 2 * mx * my * tb + r2 * (c[9] + c[11] * r2);
        y = my * R + (r2 + 2 * my * my) * tb + 2 * mx * my * ta + r2 * (c[10] + c[12] * r2);
    } else {
        const double rho = std::hypot(ray.x, ray.y), th = std::atan2(rho, ray.z), t2 = th * th;
        const double thd =
            th * (1 + t2 * (l.k[0] + t2 * (l.k[1] + t2 * (l.k[2] + t2 * (l.k[3] + t2 * l.k[4])))));
        const double s = rho > 1e-12 ? thd / rho : 0.0;
        const double xp = s * ray.x, yp = s * ray.y, r2 = thd * thd;
        x = xp + 2 * l.p1 * xp * yp + l.p2 * (r2 + 2 * xp * xp);
        y = yp + l.p1 * (r2 + 2 * yp * yp) + 2 * l.p2 * xp * yp;
    }
    if (l.mirror) x = -x;
    px = {l.fx * x + l.cx, l.fy * y + l.cy};
    return true;
}

struct LensFit {
    std::vector<double> params;   // COLMAP order of the model asked for
    double max_px = 0;            // the radial refit's worst error, pixels
    double theta_max = 0;         // refitted over [0, theta_max], radians
};

inline bool lensParamsFitted(const LensCalibration& l, CamModel model, LensFit& out);
inline bool lensParamsPinhole(const LensCalibration& l, CamModel model, LensFit& out);

// The fisheye models stop at k4 and the lens has a k5: the radial curve is
// refitted, focal free, to the inscribed circle; 1.2-2.0 px worst, +0.1 px on
// real matches (imu-gps-for-sfm.md §2.3). A fisheye lens has no pinhole model.
inline bool lensParams(const LensCalibration& l, CamModel model, LensFit& out) {
    out = LensFit();
    if (l.form == LensForm::OpenCV) return lensParamsPinhole(l, model, out);
    if (model != CamModel::ThinPrismFisheye && model != CamModel::OpenCVFisheye) return false;
    if (!(l.fx > 0) || l.width <= 0 || l.height <= 0) return false;
    if (l.form == LensForm::Mei) return lensParamsFitted(l, model, out);
    auto thetaD = [&](double th) {
        const double t2 = th * th;
        return th * (1 + t2 * (l.k[0] + t2 * (l.k[1] + t2 * (l.k[2] + t2 * (l.k[3] + t2 * l.k[4])))));
    };
    const double edge = 0.5 * std::min(l.width, l.height) / l.fx;
    double lo = 0, hi = 110 * M_PI / 180;
    for (int i = 0; i < 60; i++) {
        const double mid = 0.5 * (lo + hi);
        (thetaD(mid) < edge ? lo : hi) = mid;
    }
    out.theta_max = lo;

    // Least squares of theta_d on theta, theta^3 .. theta^9: normal equations.
    constexpr int kN = 1001, kP = 5;
    double A[kP][kP + 1] = {};
    for (int s = 0; s < kN; s++) {
        const double th = out.theta_max * s / (kN - 1), t2 = th * th;
        double b[kP];
        b[0] = th;
        for (int j = 1; j < kP; j++) b[j] = b[j - 1] * t2;
        const double y = thetaD(th);
        for (int i = 0; i < kP; i++) {
            for (int j = 0; j < kP; j++) A[i][j] += b[i] * b[j];
            A[i][kP] += b[i] * y;
        }
    }
    for (int c = 0; c < kP; c++) {
        int piv = c;
        for (int r = c + 1; r < kP; r++)
            if (std::fabs(A[r][c]) > std::fabs(A[piv][c])) piv = r;
        for (int j = 0; j <= kP; j++) std::swap(A[c][j], A[piv][j]);
        if (A[c][c] == 0) return false;
        for (int r = 0; r < kP; r++) {
            if (r == c) continue;
            const double f = A[r][c] / A[c][c];
            for (int j = c; j <= kP; j++) A[r][j] -= f * A[c][j];
        }
    }
    double a[kP];
    for (int i = 0; i < kP; i++) a[i] = A[i][kP] / A[i][i];
    if (!(a[0] > 0)) return false;
    for (int s = 0; s < kN; s++) {
        const double th = out.theta_max * s / (kN - 1), t2 = th * th;
        const double fit = th * (a[0] + t2 * (a[1] + t2 * (a[2] + t2 * (a[3] + t2 * a[4]))));
        out.max_px = std::max(out.max_px, l.fx * std::fabs(fit - thetaD(th)));
    }

    // The focal takes the fit's scale; p acts on unscaled equidistant coordinates.
    const double s = a[0], fx = l.fx * s, fy = l.fy * s;
    const double k1 = a[1] / s, k2 = a[2] / s, k3 = a[3] / s, k4 = a[4] / s;
    if (model == CamModel::ThinPrismFisheye)
        out.params = {fx, fy, l.cx, l.cy, k1, k2, l.p1 / s, l.p2 / s, k3, k4, 0, 0};
    else
        out.params = {fx, fy, l.cx, l.cy, k1, k2, k3, k4};
    return true;
}

inline bool lensParamsToRays(const LensCalibration& l, CamModel model, const std::vector<Vec3>& rays,
                             const std::vector<Vec2>& pix, LensFit& out);

// The Mei form has no radial curve to refit term by term: the fisheye model's
// parameters are fitted, all free, to where the lens puts a fan of rays, out
// to the smaller of the stated field and the frame's inscribed circle.
inline bool lensParamsFitted(const LensCalibration& l, CamModel model, LensFit& out) {
    out = LensFit();
    const double edge = 0.5 * std::min(l.width, l.height);
    double theta_max = l.fov_limit > 0 ? l.fov_limit : 110 * M_PI / 180;
    std::vector<Vec3> rays;
    std::vector<Vec2> pix;
    constexpr int kRings = 60, kSpokes = 48;
    auto fan = [&](double tmax) {
        rays.clear();
        pix.clear();
        double reach = 0;
        for (int i = 1; i <= kRings; i++) {
            const double th = tmax * i / kRings;
            for (int j = 0; j < kSpokes; j++) {
                const double ph = 2 * M_PI * j / kSpokes;
                const Vec3 ray{std::sin(th) * std::cos(ph), std::sin(th) * std::sin(ph), std::cos(th)};
                Vec2 p;
                if (!lensProject(l, ray, p)) continue;
                reach = std::max(reach, std::hypot(p.x - l.cx, p.y - l.cy));
                rays.push_back(ray);
                pix.push_back(p);
            }
        }
        return reach;
    };
    for (int it = 0; it < 30 && fan(theta_max) > edge; it++) theta_max *= 0.98;
    if (rays.size() < 100) return false;
    if (!lensParamsToRays(l, model, rays, pix, out)) return false;
    out.theta_max = theta_max;
    return true;
}

// A photo's pinhole lens as `model`: as stated where the model holds every
// term, else fitted, all free, to where the lens puts a grid of rays that
// covers the frame, corners and all.
inline bool lensParamsPinhole(const LensCalibration& l, CamModel model, LensFit& out) {
    out = LensFit();
    if (model == CamModel::Equirect || !(l.fx > 0) || !(l.fy > 0) || l.width <= 0 || l.height <= 0)
        return false;
    const bool rational = l.den[0] != 0 || l.den[1] != 0 || l.den[2] != 0;
    const bool radial3 = l.k[2] != 0 || rational;
    const bool any = l.k[0] != 0 || l.k[1] != 0 || l.p1 != 0 || l.p2 != 0 || radial3;
    if (model == CamModel::FullOpenCV) {
        out.params = {l.fx, l.fy, l.cx, l.cy, l.k[0], l.k[1], l.p1, l.p2,
                      l.k[2], l.den[0], l.den[1], l.den[2]};
        return true;
    }
    if (model == CamModel::OpenCV && !radial3) {
        out.params = {l.fx, l.fy, l.cx, l.cy, l.k[0], l.k[1], l.p1, l.p2};
        return true;
    }
    if (model == CamModel::Pinhole && !any) {
        out.params = {l.fx, l.fy, l.cx, l.cy};
        return true;
    }
    std::vector<Vec3> rays;
    std::vector<Vec2> pix;
    constexpr int kCols = 48, kRows = 36;
    // A third past the frame in the undistorted plane, as barrel distortion
    // pulls it in; only rays landing inside are kept.
    const double x0 = -l.cx / l.fx, x1 = (l.width - l.cx) / l.fx;
    const double y0 = -l.cy / l.fy, y1 = (l.height - l.cy) / l.fy;
    for (int j = 0; j <= kRows; j++)
        for (int i = 0; i <= kCols; i++) {
            const double u = 1.3 * (x0 + (x1 - x0) * i / kCols), v = 1.3 * (y0 + (y1 - y0) * j / kRows);
            const Vec3 ray{u, v, 1.0};
            Vec2 p;
            if (!lensProject(l, ray, p) || p.x < 0 || p.y < 0 || p.x > l.width || p.y > l.height)
                continue;
            rays.push_back(ray);
            pix.push_back(p);
        }
    return rays.size() >= 100 && lensParamsToRays(l, model, rays, pix, out);
}

// Levenberg-Marquardt of `model`'s COLMAP parameters to where the maker's
// model puts `rays`, starting from its focal and centre.
inline bool lensParamsToRays(const LensCalibration& l, CamModel model, const std::vector<Vec3>& rays,
                             const std::vector<Vec2>& pix, LensFit& out) {
    out = LensFit();
    Camera cam = Camera::defaultFor(0, l.width, l.height, 0, model);
    const double paraxial = l.form == LensForm::Mei ? 1.0 / (1.0 + l.xi) : 1.0;
    cam.fx = l.fx * paraxial * (l.mirror ? -1.0 : 1.0);
    cam.fy = l.fy * paraxial;
    cam.cx = l.cx;
    cam.cy = l.cy;
    const int np = camInfo(model).colmap_params;
    double x[12];
    packColmap(cam, x);
    auto cost = [&](const double* q, std::vector<double>* r) {
        Camera c = cam;
        unpackColmap(c, q);
        double sum = 0;
        if (r) r->resize(2 * rays.size());
        for (size_t i = 0; i < rays.size(); i++) {
            const Vec2 p = c.project(rays[i]);
            const double ex = p.x - pix[i].x, ey = p.y - pix[i].y;
            if (r) (*r)[2 * i] = ex, (*r)[2 * i + 1] = ey;
            sum += ex * ex + ey * ey;
        }
        return sum;
    };
    // Levenberg-Marquardt with a forward-difference Jacobian; twelve unknowns.
    std::vector<double> r, rp, J;
    double lambda = 1e-3, f = cost(x, &r);
    for (int it = 0; it < 100; it++) {
        J.assign(r.size() * (size_t)np, 0.0);
        for (int k = 0; k < np; k++) {
            double q[12];
            std::copy(x, x + np, q);
            const double h = 1e-6 * std::max(1.0, std::fabs(x[k]));
            q[k] += h;
            cost(q, &rp);
            for (size_t i = 0; i < r.size(); i++) J[i * (size_t)np + (size_t)k] = (rp[i] - r[i]) / h;
        }
        double A[12][12] = {}, g[12] = {};
        for (size_t i = 0; i < r.size(); i++) {
            const double* row = &J[i * (size_t)np];
            for (int a = 0; a < np; a++) {
                g[a] += row[a] * r[i];
                for (int b = a; b < np; b++) A[a][b] += row[a] * row[b];
            }
        }
        bool stepped = false;
        for (int tries = 0; tries < 12 && !stepped; tries++) {
            double M[12][13];
            for (int a = 0; a < np; a++) {
                for (int b = 0; b < np; b++) M[a][b] = a <= b ? A[a][b] : A[b][a];
                M[a][a] *= 1 + lambda;
                M[a][np] = -g[a];
            }
            bool ok = true;
            for (int c = 0; c < np && ok; c++) {
                int piv = c;
                for (int q = c + 1; q < np; q++)
                    if (std::fabs(M[q][c]) > std::fabs(M[piv][c])) piv = q;
                for (int j = 0; j <= np; j++) std::swap(M[c][j], M[piv][j]);
                ok = M[c][c] != 0;
                for (int q = 0; q < np && ok; q++) {
                    if (q == c) continue;
                    const double w = M[q][c] / M[c][c];
                    for (int j = c; j <= np; j++) M[q][j] -= w * M[c][j];
                }
            }
            double q[12];
            for (int a = 0; a < np && ok; a++) q[a] = x[a] + M[a][np] / M[a][a];
            const double fn = ok ? cost(q, nullptr) : f;
            if (ok && fn < f) {
                std::copy(q, q + np, x);
                stepped = true;
                lambda = std::max(1e-9, lambda * 0.3);
                const bool done = f - fn < 1e-12 * std::max(1.0, f);
                f = cost(x, &r);
                if (done) it = 100;
            } else {
                lambda *= 10;
            }
        }
        if (!stepped) break;
    }
    unpackColmap(cam, x);
    for (size_t i = 0; i < rays.size(); i++) {
        const Vec2 p = cam.project(rays[i]);
        out.max_px = std::max(out.max_px, std::hypot(p.x - pix[i].x, p.y - pix[i].y));
    }
    out.params.assign(x, x + np);
    return std::isfinite(out.max_px);
}

enum class LensUse { Used, Override, DatasetWide, Model, Size, NoImages };

struct LensPlan {
    std::string prefix;          // the lens's folder under the image directory
    std::string source;          // the file the calibration came from
    LensCalibration lens;
    int width = 0, height = 0;   // of the folder's first frame; 0 = none read
    LensUse use = LensUse::Used;
    CamModel model = CamModel::OpenCV;
    LensFit fit;
};

// Decides each plan and appends an override for each used one. Any matching
// override that sets a focal, extra or params wins whole, whichever its prefix:
// a factory override for the folder would outrank it by prefix length.
inline void applyLensPlans(CameraSetupOptions& cam, std::vector<LensPlan>& plans) {
    for (LensPlan& p : plans) {
        bool given = false;
        CameraOverride* exact = nullptr;
        const CameraOverride* model_from = nullptr;
        for (CameraOverride& o : cam.overrides) {
            if (!detail::cameraPrefixMatches(p.prefix + "/", o.prefix)) continue;
            if (o.has_focal || o.has_extra || !o.params.empty()) given = true;
            if (o.has_model && (!model_from || o.prefix.size() > model_from->prefix.size())) model_from = &o;
            if (o.prefix == p.prefix && !exact) exact = &o;
        }
        p.model = model_from ? model_from->model : cam.model;
        if (given)
            p.use = LensUse::Override;
        else if (cam.focal > 0 || !cam.extra.empty() || !cam.params.empty())
            p.use = LensUse::DatasetWide;
        else if (p.width <= 0 || p.height <= 0)
            p.use = LensUse::NoImages;
        else if (p.width != p.lens.width || p.height != p.lens.height)
            p.use = LensUse::Size;
        else if (!lensParams(p.lens, p.model, p.fit))
            p.use = LensUse::Model;
        else
            p.use = LensUse::Used;
        if (p.use != LensUse::Used) continue;
        if (exact) {
            exact->has_model = true;
            exact->model = p.model;
            exact->params = p.fit.params;
            continue;
        }
        CameraOverride o;
        o.prefix = p.prefix;
        o.has_model = true;
        o.model = p.model;
        o.params = p.fit.params;
        cam.overrides.push_back(o);
    }
}

// The plans for every telemetry input's lenses: capture prefix + camN, sized by
// the folder's first readable frame.
using LensReader = std::vector<LensCalibration> (*)(const std::string&);
inline std::vector<LensPlan> collectLensPlans(const std::vector<TelemetryInput>& inputs,
                                              const std::string& image_dir,
                                              LensReader read = video_lenses) {
    namespace fs = std::filesystem;
    std::vector<LensPlan> out;
    for (const TelemetryInput& in : inputs) {
        for (const LensCalibration& l : read(in.path)) {
            LensPlan p;
            const std::string cam = "cam" + std::to_string(l.track);
            p.prefix = in.prefix.empty() ? cam : in.prefix + "/" + cam;
            p.source = in.path;
            p.lens = l;
            std::error_code ec;
            std::vector<fs::path> files;
            for (fs::directory_iterator it(fs::path(image_dir) / p.prefix, ec), end; !ec && it != end;
                 it.increment(ec))
                if (it->is_regular_file(ec)) files.push_back(it->path());
            std::sort(files.begin(), files.end());
            for (const fs::path& f : files) {
                if (imageSize(f.string(), p.width, p.height) && p.width > 0 && p.height > 0) break;
                p.width = p.height = 0;
            }
            out.push_back(p);
        }
    }
    return out;
}

// A DJI photo's own calibration, from its XMP: `DewarpDataK6` (rational) or else
// `DewarpData`, "date;fx,fy,cx,cy,k..." with cx, cy off the centre of the frame
// `CalibratedOpticalCenterX/Y` halves. docs/datasets.md "A photo's own lens".
inline bool djiPhotoLens(const std::string& xmp, int width, int height, LensCalibration& out) {
    out = LensCalibration();
    if (xmp.empty() || width <= 0 || height <= 0) return false;
    std::string flag, text;
    if (detail::xmpProperty(xmp, "drone-dji:DewarpFlag", flag) && std::atof(flag.c_str()) != 0) return false;
    const bool k6 = detail::xmpProperty(xmp, "drone-dji:DewarpDataK6", text);
    if (!k6 && !detail::xmpProperty(xmp, "drone-dji:DewarpData", text)) return false;
    const size_t semi = text.find(';');
    std::vector<double> v;
    for (size_t at = semi == std::string::npos ? 0 : semi + 1; at < text.size();) {
        char* end = nullptr;
        const double x = std::strtod(text.c_str() + at, &end);
        if (end == text.c_str() + at || !std::isfinite(x)) return false;
        v.push_back(x);
        at = (size_t)(end - text.c_str());
        while (at < text.size() && (text[at] == ',' || text[at] == ' ')) at++;
    }
    if (v.size() != (k6 ? 12u : 9u) || !(v[0] > 0) || !(v[1] > 0)) return false;
    double cal_w = width, cal_h = height;
    std::string ox, oy;
    if (detail::xmpProperty(xmp, "drone-dji:CalibratedOpticalCenterX", ox) &&
        detail::xmpProperty(xmp, "drone-dji:CalibratedOpticalCenterY", oy) && std::atof(ox.c_str()) > 0 &&
        std::atof(oy.c_str()) > 0) {
        cal_w = 2 * std::atof(ox.c_str());
        cal_h = 2 * std::atof(oy.c_str());
    }
    const double s = width / cal_w;
    if (std::fabs(height / cal_h - s) > 0.005 * s) return false;
    out.form = LensForm::OpenCV;
    out.lens = k6 ? "DewarpDataK6" : "DewarpData";
    out.width = width;
    out.height = height;
    out.fx = v[0] * s;
    out.fy = v[1] * s;
    out.cx = 0.5 * width + v[2] * s;
    out.cy = 0.5 * height + v[3] * s;
    out.k[0] = v[4];
    out.k[1] = v[5];
    out.p1 = v[6];
    out.p2 = v[7];
    out.k[2] = v[8];
    if (k6) {
        out.den[0] = v[9];
        out.den[1] = v[10];
        out.den[2] = v[11];
    }
    return true;
}

// One camera group whose first photo states its own lens (djiPhotoLens).
struct PhotoLensPlan {
    uint32_t camera = 0;
    std::string image;           // the photo the calibration was read from
    LensCalibration lens;
    LensUse use = LensUse::Used;
    CamModel model = CamModel::OpenCV;
    LensFit fit;
};

// Starts each group whose first photo carries a calibration at it, unless a
// setting a person gave covers the group; `path_of` finds a photo by its name
// under the image directory ("" when it cannot). Held only where --exact says.
inline std::vector<PhotoLensPlan> applyPhotoLenses(
    CameraSetup& cs, const std::vector<ImageEntry>& images, const std::vector<FeatureSet>& feats,
    const CameraSetupOptions& opt, const std::function<std::string(const std::string&)>& path_of,
    std::string (*read_xmp)(const std::string&) = readXmpPacket) {
    std::vector<PhotoLensPlan> out;
    std::map<uint32_t, size_t> first;
    for (size_t i = 0; i < cs.ids.size() && i < images.size(); i++) first.emplace(cs.ids[i], i);
    for (const auto& [id, i] : first) {
        Camera& cam = cs.cameras[id];
        if (cam.isSpherical()) continue;
        const std::string path = path_of ? path_of(images[i].name) : std::string();
        if (path.empty()) continue;
        PhotoLensPlan p;
        p.camera = id;
        p.image = images[i].name;
        p.model = cam.model;
        if (!djiPhotoLens(read_xmp(path), feats[i].width, feats[i].height, p.lens)) continue;
        const CameraOverride* o = detail::cameraOverrideFor(images[i].name, feats[i], opt.overrides);
        if (o && (o->has_focal || o->has_extra || !o->params.empty()))
            p.use = LensUse::Override;
        else if (opt.focal > 0 || !opt.extra.empty() || !opt.params.empty())
            p.use = LensUse::DatasetWide;
        else if (!lensParams(p.lens, p.model, p.fit))
            p.use = LensUse::Model;
        if (p.use == LensUse::Used) {
            const double scale = cam.pixel_scale;
            unpackColmap(cam, p.fit.params.data());
            cam.pixel_scale = scale;
            cs.focal_given.insert(id);
            cs.focal_known.insert(id);
            if (opt.exact || (o && o->exact)) cs.held.insert(id);
        }
        out.push_back(std::move(p));
    }
    return out;
}

}  // namespace sfm