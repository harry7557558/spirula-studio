#pragma once
// The ground under a set of photos: parallel level surfaces (walks, a basin's
// floor) sharing one tilt, found by tiles. Heights come from the dataset's points,
// or, once trained, from the splats about the layer those points gather in.

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace dsparse {

struct GroundSplat {
    std::array<double, 3> x;
    double area = 0;      // that stops light, square units
    double size = 0;      // its longest radius
};

// Lengths in grid cells, z up; cell (i, j) spans i..i+1, j..j+1.
struct GroundLevels {
    int tiles = 0;                  // along each side; 0 when no ground was found
    double lo[2] = {0, 0}, tile = 0;
    double z = 0, slope[2] = {0, 0};  // the main level, at the tiled square's middle
    double above = 0;               // from there to the top of its layer
    double eye = 0;                 // the photos' median height over it
    std::vector<double> levels;     // heights over the main one, which is first
    std::vector<double> offset;     // a tile's height over the main level
    std::vector<uint8_t> measured;  // tiles with ground of their own, or ringed by it
    bool empty() const { return tiles == 0; }
};

// `plan`: nx x ny columns of the grid, C order, where ground is wanted. Unmeasured
// tiles take the nearest measured height, or their own points' when those are lower.
GroundLevels find_ground(const std::vector<uint8_t>& plan, int nx, int ny,
                         const std::vector<std::array<double, 3>>& photos,
                         const std::vector<std::array<double, 3>>& points,
                         const std::vector<GroundSplat>* splats = nullptr);

// The ground's top in each column, steps between tiles smoothed upwards;
// -INFINITY past the tiles and, with `measured_only`, off the measured ones.
std::vector<double> ground_top(const GroundLevels& g, int nx, int ny, bool measured_only);

}  // namespace dsparse
