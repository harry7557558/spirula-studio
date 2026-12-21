#pragma once

// A factory lens calibration (Telemetry.h LensCalibration) evaluated: a ray to
// its pixel and back. Header-only over LinAlg.h, so app/Pano360.cpp stitches
// with it in builds that do not link the SfM library.

#include "sfm/core/Telemetry.h"
#include "sfm/geometry/LinAlg.h"

#include <cmath>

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

// lensProject run backwards: the unit camera-frame ray `px` sees. Newton on
// the ray's polar angles from the equidistant guess; false where it does not
// land back within 0.01 px.
inline bool lensUnproject(const LensCalibration& l, const Vec2& px, Vec3& ray) {
    auto dir = [](double th, double ph) {
        return Vec3{std::sin(th) * std::cos(ph), std::sin(th) * std::sin(ph), std::cos(th)};
    };
    Vec2 c;
    if (!lensProject(l, dir(1e-3, 0), c)) return false;
    const double f = std::hypot(c.x - l.cx, c.y - l.cy) / 1e-3;
    if (!(f > 0)) return false;
    const double dx = (l.mirror ? -1 : 1) * (px.x - l.cx), dy = (l.fx / l.fy) * (px.y - l.cy);
    double th = std::hypot(dx, dy) / f, ph = std::atan2(dy, dx);
    for (int it = 0; it < 20; it++) {
        Vec2 p, pt, pp;
        const double h = 1e-6;
        if (!lensProject(l, dir(th, ph), p) || !lensProject(l, dir(th + h, ph), pt) ||
            !lensProject(l, dir(th, ph + h), pp))
            return false;
        const double ex = px.x - p.x, ey = px.y - p.y;
        if (ex * ex + ey * ey < 1e-4) {
            ray = dir(th, ph);
            return true;
        }
        const double a = (pt.x - p.x) / h, b = (pp.x - p.x) / h;
        const double cc = (pt.y - p.y) / h, d = (pp.y - p.y) / h, det = a * d - b * cc;
        if (!(std::fabs(det) > 1e-12)) return false;
        th = std::max(0.0, std::min(M_PI, th + (d * ex - b * ey) / det));
        ph += (a * ey - cc * ex) / det;
    }
    return false;
}

}  // namespace sfm
