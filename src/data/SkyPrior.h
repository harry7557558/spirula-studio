#pragma once

// A first guess at the sky from the photos themselves: each is warped onto a
// cube of directions, and each direction takes the weighted median of the
// views that see it, in OKLAB with a log lightness. A wide Gaussian average of
// those is the guess: parallax makes any sharp edge wrong for most views.

#include <cstdint>
#include <string>
#include <vector>

struct ParsedDataset;

namespace skyprior {

struct Params {
    int    face = 256;       // cube face, texels
    int    keep = 64;        // views kept per texel, at most 64
    int    shrink = 4;       // images are read at this fraction of their size
    int    width = 2048;     // the equirectangular result; height is half
    int    black = 2;        // pixels at or under this in every channel hold no data
    double tau = 0.08;       // agreement: distance from the median
    double feather = 0.1;    // weights fade in over this fraction of the short side
    double smooth = 8.0;     // sigma of the average, degrees; 0 keeps the medians
    bool   vignette = true;  // fit the lenses' falloff from the stack and take it off
};

struct Result {
    std::vector<uint8_t> rgba;   // sRGB, alpha 0 where no photo looks
    int    width = 0, height = 0;
    int    images = 0, left_out = 0;
    double seen = 0;             // share of the sphere some photo sees
    double agreement = 0;        // mean over what is seen
    double seconds = 0;
};

// In the frame of `ds.c2w`. `image_dir` is where the dataset's images sit, for
// the downscaled copies training keeps beside it.
Result build(const ParsedDataset& ds, const std::string& image_dir, const Params& p = {});

// The colour of `r` along each of the `n` directions `dirs` [n,3]: working
// space less 0.5, as skybox parameters. Unseen ones take the mean of the rest.
std::vector<float> colors_along(const Result& r, const float* dirs, int n, int transfer,
                                bool is_linear);

}  // namespace skyprior
