#pragma once
// Large flat surfaces found where sightlines end: walls and ceilings that a trained
// model may leave full of holes. Representative pieces, not exact planes.

#include "data/BubbleFit.h"

#include <vector>

namespace dsparse {

constexpr int kPanelTile = 3;   // cells along a tile's side

// Tile (a, b) covers p + ((lo + a..a+1) u + (lo + b..b+1) v) * kPanelTile.
struct BubblePanel {
    cells::V3 p, n, u, v;
    int lo[2] = {0, 0};
    cells::Grid tiles{{0, 0, 1}};
    cells::Mask on;
    bool wall() const { return n[2] < 0.5 && n[2] > -0.5; }
};

// `seed` is for the search's random draws.
std::vector<BubblePanel> find_panels(const SightCounts& s, unsigned seed = 0);

// The share of level directions from the photos that meet a wall.
double walled_share(const std::vector<BubblePanel>& panels, const std::vector<cells::V3>& photos);

struct PanelCells {
    cells::Mask solid, roof;       // closed by panels; of those, by a ceiling
    cells::Mask start;             // the first Bubble less what lies beyond the walls
    std::vector<uint8_t> beyond;   // columns hardly any photo sees but through a wall
    int walls = 0;
};
PanelCells place_panels(const std::vector<BubblePanel>& panels, const SightCounts& s);

}  // namespace dsparse
