#pragma once
// Fitting the grid Bubble to a trained model, from what its photos' sightlines do in
// each cell: walls full of holes are closed, tree crowns and poles kept out, and the
// floor lies at its measured height. docs/notes/viewer-navigation.md.

#include "data/GridCells.h"

#include <array>
#include <cstdint>
#include <vector>

namespace dsparse {

// Per cell, the sightlines that pass it, end in it, or would cross it past their end;
// `shut` are those passing that end on a surface at all. z is up, lengths in cells.
struct SightCounts {
    cells::Grid g{{0, 0, 0}};
    std::vector<uint32_t> passes, ends, behind, shut;
    cells::Mask dense;                 // stops the Bubble
    cells::Mask start;                 // the first Bubble, over the ground
    cells::Mask valid;                 // all of it, which the fit stays in; empty for no limit
    std::vector<double> top;           // the ground in each column, -INFINITY for none
    std::vector<cells::V3> photos;
    std::vector<uint32_t> points;      // the dataset's points in each cell, or empty
};

enum class SceneKind { Auto, Indoor, Outdoor };

struct CellFit {
    std::vector<float> sdf;            // cells, negative inside
    cells::Mask start;                 // cut at the walls, around every photo
    bool indoor = false;
    double walled = 0;                 // share of the horizon about the photos behind walls
    int panels = 0, walls = 0, poles = 0;
};

// Every photo inside: a ball of 4 cells about each, joined to the start, and the
// bays between them closed; past a wall, which cut `was` there, 2 cells of it.
cells::Mask enclose(const cells::Grid& g, const cells::Mask& start, const cells::Mask& was,
                    const std::vector<cells::V3>& photos);

CellFit fit_cells(const SightCounts& s, SceneKind kind = SceneKind::Auto);

// The ground evened out over 4 cells but not across steps, so it can be walked on;
// gaps up to 8 cells wide take the nearest height.
std::vector<double> walking_level(const std::vector<double>& top, int nx, int ny);

}  // namespace dsparse
