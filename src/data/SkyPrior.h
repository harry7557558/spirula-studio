#pragma once

// A first guess at the sky from the photos themselves: each is warped onto a
// cube of directions, and each direction takes the weighted median of the
// views that see it, in OKLAB with a log lightness. A wide Gaussian average of
// those is the guess: parallax makes any sharp edge wrong for most views.
// Where the sky can be told apart it comes first: directions some views see it
// in take only those views, and the sky no photo reaches is predicted.

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

struct ParsedDataset;

namespace skyprior {

struct Params {
    int    face = 256;       // cube face, texels
    int    keep = 64;        // views kept per texel, at most 64
    int    views = 64;       // enough photos are read for this many per direction; 0 reads all
    int    shrink = 4;       // images are read at this fraction of their size
    int    width = 2048;     // the equirectangular result; height is half
    int    black = 2;        // pixels at or under this in every channel hold no data
    double tau = 0.08;       // agreement: distance from the median
    double feather = 0.1;    // weights fade in over this fraction of the short side
    double smooth = 8.0;     // sigma of the average, degrees
    bool   vignette = true;  // fit the lenses' falloff from the stack and take it off
    bool   y_up = false;     // the result laid out as an upright background.webp
    double lower = 0.5;      // the sky's lower edge comes down by this fraction of its height
    int    sky_photos = 350; // photos searched for sky, at most
    // Marks the sky of an upright RGBA image, nonzero in `sky` [w*h]; false
    // gives up on finding any. Called from one thread. Unset: masks only.
    std::function<bool(const uint8_t* rgba, int w, int h, std::vector<uint8_t>& sky)> find_sky;
    // A mask file's byte as 0 ignored, 1 kept or 2 background, which counts as
    // sky. Unset: masks are not read.
    std::function<uint8_t(uint8_t)> mask_class;
    enum class Stage { Search, More, Read };   // find_sky's photos, the rest after them, or all
    // Photos done of `total` in a stage, each starting at 0. Called from several
    // threads at once; false gives up, and the result comes back empty.
    std::function<bool(Stage stage, int done, int total)> progress;
};

struct Result {
    std::vector<uint8_t> rgb;    // sRGB; the average colour where no photo looks
    int    width = 0, height = 0;
    bool   y_up = false;
    int    images = 0, left_out = 0;
    double seen = 0;             // share of the sphere some photo sees
    double agreement = 0;        // mean over what is seen
    double seconds = 0;
    int    sky_searched = 0, sky_found = 0;   // photos searched for sky, and with some
    double sky_seen = 0;         // share of the directions above the horizon seen as sky
};

// From training photos only. `image_dir` is where the dataset's images sit, for
// the downscaled copies training keeps beside it.
Result build(const ParsedDataset& ds, const std::string& image_dir, const Params& p = {});

// The colour of `r` along each of the `n` directions `dirs` [n,3]: working
// space less 0.5, as skybox parameters. `dirs` are in the frame of `ds.c2w`.
std::vector<float> colors_along(const Result& r, const float* dirs, int n, int transfer,
                                bool is_linear);

}  // namespace skyprior
