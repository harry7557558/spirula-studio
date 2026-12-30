#pragma once

// A meshing run's progress as a share of its estimated time, and the memory it
// expects to peak at, both from the sizes known so far. Each stage's real size
// revises the estimates of the stages after it. docs/notes/progress-bars.md
// has the run the costs were measured on.

#include <cstdint>
#include <functional>

namespace meshing {

struct MeshingConfig;

struct MeshProgressReport {
    double work = 0.0;                          // 0..1 of the estimated time
    double host_peak = 0.0, host_sigma = 0.0;   // this process's RAM, bytes
    double device_peak = 0.0, device_sigma = 0.0;
};
using MeshProgressSink = std::function<void(const MeshProgressReport&)>;

enum class MeshPhase {
    Fuse, Extract, PointCloud, Delaunay, Occupancy, CutEdges, Bisection, Marching, Merge,
    Pass1, Pass2, Quality, Orient, Color, Write, Atlas, Bake, Count
};

class MeshProgress {
public:
    // `points` the point cloud's size, which the evaluator knows before it is sampled.
    MeshProgress(const MeshingConfig& cfg, const MeshProgressSink& sink, double points,
                 bool vertex_color, bool texture);

    // A TSDF run over `pixels` camera pixels in all: the opacity-field stages
    // drop out, and the fusion's stages size from the pixels.
    void tsdf(double pixels);
    void edges(double e);
    void raw_faces(double f);
    // The mesh as it stands after a merge pass, which sets what every later stage costs.
    void faces(double f);
    void texels(double t);
    void enter(MeshPhase p);
    // A camera of a field query is rendered: `done` of the query, 0..1, which
    // takes `loops` loops over the cameras. `now` in seconds, on any clock.
    void cameras(double done, int loops, double now);
    void finish();

private:
    void sizes(double& edges, double faces[4]) const;
    int bisection_steps(double edges) const;
    void plan();
    double cost(int phase) const;
    void report();

    const MeshProgressSink& _sink;
    int _bisection_iters = 3, _quality_iters = 3;
    bool _merge = true;
    bool _on[(int)MeshPhase::Count] = {};
    // `cost` by the table, `share` of it in `loops` loops over the cameras.
    struct Stage { double cost = 0.0, share = 0.0, loops = 0.0; };
    Stage _stage[(int)MeshPhase::Count];
    int _cur = -1;
    // Loops of the current stage: in its finished queries, and in this one.
    double _before = 0.0, _query = 0.0, _query_done = 0.0;
    double _at = -1.0, _reported = -1.0;         // the last camera, the last report
    double _timed_s = 0.0, _timed_loops = 0.0;   // over the run
    double _loop_s = 0.0;                        // seconds a loop, 0 until measured
    // Sizes: measured once the stage that makes them has run, estimated until then.
    double _points = 0, _edges = 0, _raw_faces = 0, _faces[4] = {}, _texels = 0;
    bool _tsdf = false;
    double _pixels = 0;
    int _faces_known = 0;
    bool _edges_known = false, _raw_known = false;
    double _host_base = 0.0, _device_base = 0.0;
};

}  // namespace meshing
