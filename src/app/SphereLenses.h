#pragma once

// SphereLenses -- which of a two-lens 360 camera's lenses a picture of the
// sphere keeps. Lens 0 looks along +z and holds the half where z >= 0, lens 1
// the other, in the camera frame Pano360View::rot maps into. A GoPro .360's
// cube map and (one day) a dual fisheye stitched to equirect share this, so a
// lens switched off is read the same way and masked the same way.

#include "app/FrameMask.h"

#include <optional>

namespace app {

// Bit k keeps lens k; 3 is both.
inline constexpr int kBothLenses = 3;

inline int sphere_lens_of(float z) { return z >= 0.0f ? 0 : 1; }
inline bool sphere_lens_kept(int lenses, float z) { return (lenses >> sphere_lens_of(z)) & 1; }

// What an input's lens switch (PrepInput::active_lens: -1 both, else the one
// kept) asks of the sphere.
inline int sphere_lenses_of(int active_lens) {
    return active_lens < 0 || active_lens > 1 ? kBothLenses : 1 << active_lens;
}

// The part of an equirectangular picture `lenses` keeps, as a keep-inside path
// in its normalized coordinates (MaskShape); `rot` turns its rays into the
// camera frame, row major, as Pano360View::rot. Nothing when it keeps all.
std::optional<MaskShape> equirect_lens_region(const float rot[9], int lenses);

}  // namespace app
