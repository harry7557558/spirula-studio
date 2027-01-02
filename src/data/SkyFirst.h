#pragma once

// The sky-first half of the sky prior (data/SkyPrior.h): which photos to search
// for sky, and a map whose sky is sky all the way up. docs/notes/
// spherical-voronoi-skybox.md has the measurements behind the constants.

#include <array>
#include <cstdint>
#include <random>
#include <vector>

namespace skyprior {

// Per texel: median (3), agreement, the views' summed weights, views.
struct Stat {
    float m[3] = {};
    float agree = 0;
    float support = 0;
    uint32_t views = 0, kept = 0;
    bool sky = false;
};

using Dir = std::array<double, 3>;

// Chooses photos in batches, half of each at random and half near cameras whose
// photos showed sky. `sees` lists the directions above the horizon each photo
// covers, `area` their solid angles; a photo that covers none is never chosen.
class SkyPicker {
public:
    SkyPicker(std::vector<std::vector<uint16_t>> sees, std::vector<float> area,
              const std::vector<Dir>& at, int most);
    std::vector<int> next();                                      // empty when done
    void searched(int photo, const std::vector<uint16_t>& sky);   // the ones it saw sky in

private:
    std::vector<std::vector<uint16_t>> _sees;
    std::vector<float> _area, _need;
    std::vector<Dir> _at;
    std::vector<double> _gap, _weight, _hits;
    std::vector<uint8_t> _taken;
    std::mt19937 _rng{0};
    int _most, _count = 0, _found = 0;
};

// Makes sky of all above the visible sky's smoothed lower edge, taken down by
// the fraction `lower` of its height so that roofs leave no ghost of themselves
// behind them. Returns the share of the upper half seen as sky; 0 changed nothing.
double sky_first(std::vector<Stat>& rest, const std::vector<Stat>& sky, const std::vector<Dir>& dirs,
                 const std::vector<float>& area, const Dir& up, double lower);

}  // namespace skyprior
