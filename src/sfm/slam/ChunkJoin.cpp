// ChunkJoin.cpp -- see ChunkJoin.h.

#include "sfm/slam/ChunkJoin.h"

#include <algorithm>

#include "sfm/core/Pose.h"

namespace sfm::slam {

void layChunk(Trajectory& tr, ChunkClouds clouds, int a, int b, const Mat3& W, const Vec3& t, double scale) {
    double walked = 0;
    int pieces = 0;
    for (const TrackedFrame& f : tr.frames)
        if (f.chunk == a) {
            walked = std::max(walked, f.path);
            pieces = std::max(pieces, f.piece + 1);
        }
    TrackedChunk &A = tr.chunks[(size_t)a], &B = tr.chunks[(size_t)b];
    // A chunk in metres is one map whatever it was put together from.
    const bool one = A.metric && B.metric;
    for (TrackedFrame& f : tr.frames) {
        if (f.chunk != b) continue;
        f.R = mul(f.R, transpose(W));
        f.c = mul(W, f.c) * scale + t;
        f.depth = (float)(f.depth * scale);
        f.near_depth = (float)(f.near_depth * scale);
        f.path = f.path * scale + walked;
        f.piece = one ? 0 : f.piece + pieces;
        f.chunk = a;
    }
    A.first = std::min(A.first, B.first);
    A.last = std::max(A.last, B.last);
    A.keyframes += B.keyframes;
    A.joins += B.joins + (one ? 0 : 1);
    A.slips += B.slips;
    A.scale_sigma = std::max(A.scale_sigma, B.scale_sigma);
    std::vector<Vec3>& P = clouds.points[(size_t)a];
    for (const Vec3& X : clouds.points[(size_t)b]) P.push_back(mul(W, X) * scale + t);
    for (std::vector<std::vector<uint32_t>>* v : {&clouds.slots, &clouds.ids}) {
        (*v)[(size_t)a].insert((*v)[(size_t)a].end(), (*v)[(size_t)b].begin(), (*v)[(size_t)b].end());
        (*v)[(size_t)b].clear();
    }
    clouds.points[(size_t)b].clear();
}

void dropEmptyChunks(Trajectory& tr, ChunkClouds clouds) {
    std::vector<int> as(tr.chunks.size(), -1);
    for (const TrackedFrame& f : tr.frames)
        if (f.chunk >= 0) as[(size_t)f.chunk] = 0;
    int n = 0;
    for (size_t c = 0; c < as.size(); c++) {
        if (as[c] < 0) continue;
        as[c] = n++;
        if ((size_t)as[c] == c) continue;
        tr.chunks[(size_t)as[c]] = tr.chunks[c];
        clouds.points[(size_t)as[c]] = std::move(clouds.points[c]);
        clouds.slots[(size_t)as[c]] = std::move(clouds.slots[c]);
        clouds.ids[(size_t)as[c]] = std::move(clouds.ids[c]);
    }
    tr.chunks.resize((size_t)n);
    clouds.resize((size_t)n);
    for (TrackedFrame& f : tr.frames)
        if (f.chunk >= 0) f.chunk = as[(size_t)f.chunk];
}

}  // namespace sfm::slam
