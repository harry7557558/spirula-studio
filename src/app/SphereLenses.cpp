// SphereLenses.cpp -- see app/SphereLenses.h.

#include "app/SphereLenses.h"

#include <cmath>

namespace app {

std::optional<MaskShape> equirect_lens_region(const float rot[9], int lenses) {
    if ((lenses & kBothLenses) == kBothLenses || (lenses & kBothLenses) == 0) return std::nullopt;
    constexpr double kPi = 3.14159265358979323846;
    // A view ray d is kept where n . d >= 0, n the kept lens's axis in the view
    // frame: the camera's z row of `rot`, turned round for lens 1.
    const double sign = (lenses & 1) ? 1.0 : -1.0;
    const double nx = sign * rot[6], ny = sign * rot[7], nz = sign * rot[8];
    MaskShape s;
    s.kind = MaskShape::Kind::Path;
    // Its edge is a great circle: a band of azimuth when the axis is level,
    // else a curve across the whole width with everything above or below it.
    if (std::fabs(ny) < 1e-6) {
        const double u0 = 0.5 + std::atan2(nx, nz) / (2 * kPi);   // the axis's column
        double a = u0 - 0.25, b = u0 + 0.25;
        if (a < 0) a += 1, b += 1;
        if (b <= 1) {
            s.pts = {(float)a, 0, (float)b, 0, (float)b, 1, (float)a, 1};
        } else {
            // Across the seam: [0, b-1] and [a, 1], one path whose top edge
            // runs twice over the gap, which even-odd leaves out.
            b -= 1;
            s.pts = {0, 0, (float)b, 0, (float)b, 1, (float)a, 1, (float)a, 0, 1, 0, 1, 1, 0, 1};
        }
        return s;
    }
    // Per column, the latitude where n . d = 0: tan(th) = -(nx sin phi + nz cos phi) / ny.
    constexpr int kCols = 512;
    for (int i = 0; i <= kCols; i++) {
        const double u = (double)i / kCols, phi = (2 * u - 1) * kPi;
        const double th = std::atan(-(nx * std::sin(phi) + nz * std::cos(phi)) / ny);
        s.pts.push_back((float)u);
        s.pts.push_back((float)(th / kPi + 0.5));
    }
    // ny > 0 keeps the rows below the curve (th, and so y, larger).
    const float edge = ny > 0 ? 1.0f : 0.0f;
    s.pts.insert(s.pts.end(), {1.0f, edge, 0.0f, edge});
    return s;
}

}  // namespace app
