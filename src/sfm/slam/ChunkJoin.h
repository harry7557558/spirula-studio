// One chunk of a track laid on another, and the places emptied so closed up:
// shared by what joins chunks across a gap (ImuBridge.h) and by what does so
// where they saw the same place (TrackLoops.h).
#pragma once

#include <cstdint>
#include <vector>

#include "sfm/slam/Trajectory.h"

namespace sfm::slam {

// Per chunk, its map points, the slot each was made at, and which each is.
struct ChunkClouds {
    std::vector<std::vector<Vec3>>& points;
    std::vector<std::vector<uint32_t>>& slots;
    std::vector<std::vector<uint32_t>>& ids;
    void resize(size_t n) {
        points.resize(n);
        slots.resize(n);
        ids.resize(n);
    }
};

// Chunk `b`'s frames and points become `a`'s: x_a = W x_b * scale + t. `b` is
// left with neither; dropEmptyChunks() takes it out.
void layChunk(Trajectory& tr, ChunkClouds clouds, int a, int b, const Mat3& W, const Vec3& t, double scale);

// Chunks no frame is of go, and the rest are numbered again.
void dropEmptyChunks(Trajectory& tr, ChunkClouds clouds);

}  // namespace sfm::slam
