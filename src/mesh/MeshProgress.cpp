// MeshProgress.cpp -- see MeshProgress.h.

#include "mesh/MeshProgress.h"

#include "backend/api/BackendRuntime.h"
#include "core/HostMemory.h"
#include "mesh/Delaunay3D.h"
#include "mesh/MeshStages.h"
#include "mesh/Meshing.h"

#include <algorithm>
#include <cmath>

namespace meshing {

namespace {

constexpr int kCount = (int)MeshPhase::Count;

// Seconds per unit on the RTX 3070 laptop for a 993k-splat model with 226
// cameras: 6.95M points, 6.1M cut edges, 12.2M raw faces, 1.19M final faces and
// an 8192^2 atlas, 125 s in all. Only their ratios reach the bar.
constexpr double kPointCloud = 0.065e-6, kDelaunay = 0.85e-6, kOccupancy = 0.92e-6;
constexpr double kCutEdges = 0.16e-6, kMarching = 0.16e-6, kBisection = 0.25e-6;  // per edge and iteration
constexpr double kMerge = 0.47e-6, kPass = 3.0e-6;                                // per face
constexpr double kQuality = 1.4e-6, kOrient = 0.46e-6, kColor = 3.5e-6, kWrite = 0.5e-6;
constexpr double kAtlas = 32e-6, kBakeTexel = 0.15e-6, kBakeFace = 3e-6;
// TSDF, one run on an RTX 5070 laptop (998k-splat model, 488 cameras at
// 2688x1512): fusion per camera pixel, extraction per raw face, raw faces per
// pixel (48.4M of 1.98G), and the volume's bytes per raw face (2.06 GB).
constexpr double kFuse = 21e-9, kExtract = 44e-9, kTsdfRawPerPixel = 0.024;
constexpr double kHostTsdf = 45.0;

// Edges per point and raw faces per edge from that run; per merge pass, the
// largest shrink of nine runs (docs/notes/mesh-check.md) raised a fifth, at most
// 1: an estimate that comes in high moves the bar forward when the real size arrives.
constexpr double kEdgesPerPoint = 1.0, kRawPerEdge = 2.0;
constexpr double kShrink[3] = {0.88, 0.62, 1.0};

// Bytes above what the process held on entry, from the same run's working set
// (processRamBytes): 0.28 GB, then 2.1 GB triangulating, 1.8 GB at the first merge
// and 1.15 GB baking; on the device, the occupancy renders, the culling BVH, the bake.
constexpr double kHostDelaunay = delaunay3d::kHostBytesPerPoint, kHostMerge = 130.0;   // per point, per raw face
constexpr double kHostTexel = 12.0, kHostFace = 50.0;
constexpr double kDeviceOccupancy = 45.0, kDeviceCull = 100.0;
// What the larger loops over the cameras hold (Meshing.h): the merge 8 probes a
// vertex beside 44 bytes of its own, at half a vertex a face; the bake a
// coloured point for each covered texel, a third of the atlas (27% and 33% of two).
constexpr double kProbesPerFace = 4.0, kProbeVertexPerFace = 22.0, kAtlasCoverage = 0.35;
// One run measured: a third of each predicted rise either way.
constexpr double kMemorySpread = 0.3;
constexpr int kAutoTextureMax = 8192;
// Of a loop, before its pace counts; and seconds between reports, as each
// samples memory and a camera can take a millisecond.
constexpr double kLeastTimed = 0.05, kReportEvery = 0.1;

double device_bytes() {
    const backend::MemoryUsage m = backend::memory_usage();
    return m.has_process ? (double)m.process_bytes : 0.0;
}

// Device bytes of a loop over the cameras that wants `points` at `bytes` each:
// all of them where the device has the room, as OccupancyEvaluator sizes it.
double loop_bytes(double points, size_t bytes, int least) {
    return (double)bytes * std::min(points, (double)camera_loop_points(bytes, 0, least));
}

}  // namespace

MeshProgress::MeshProgress(const MeshingConfig& cfg, const MeshProgressSink& sink, double points,
                           bool vertex_color, bool texture)
    : _sink(sink), _bisection_iters(std::max(1, cfg.bisection_iters)),
      _quality_iters(std::max(0, cfg.quality_iters)), _merge(cfg.merge_factor > 0.0f),
      _points(points) {
    for (int i = 0; i < kCount; ++i) _on[i] = true;
    _on[(int)MeshPhase::Fuse] = _on[(int)MeshPhase::Extract] = false;
    _on[(int)MeshPhase::Quality] = _quality_iters > 0;
    _on[(int)MeshPhase::Color] = vertex_color;
    _on[(int)MeshPhase::Atlas] = _on[(int)MeshPhase::Bake] = texture;
    const double side = cfg.texture_size > 0 ? cfg.texture_size : kAutoTextureMax;
    _texels = texture ? side * side : 0.0;
    if (!_sink) return;
    _host_base = (double)spirula::processRamBytes();
    _device_base = device_bytes();
    plan();
}

void MeshProgress::tsdf(double pixels) {
    _tsdf = true;
    _pixels = pixels;
    _on[(int)MeshPhase::Fuse] = _on[(int)MeshPhase::Extract] = true;
    for (int i = (int)MeshPhase::PointCloud; i <= (int)MeshPhase::Marching; ++i) _on[i] = false;
    plan();
}
void MeshProgress::edges(double e) { _edges = e; _edges_known = true; plan(); }
void MeshProgress::raw_faces(double f) { _raw_faces = f; _raw_known = true; plan(); }
void MeshProgress::texels(double t) { _texels = t; plan(); }

void MeshProgress::faces(double f) {
    if (_faces_known < 3) _faces[++_faces_known] = f;
    plan();
}

void MeshProgress::sizes(double& E, double F[4]) const {
    E = _edges_known ? _edges : kEdgesPerPoint * _points;
    F[0] = _raw_known ? _raw_faces : _tsdf ? kTsdfRawPerPixel * _pixels : kRawPerEdge * E;
    for (int k = 1; k <= 3; ++k) F[k] = _faces_known >= k ? _faces[k] : kShrink[k - 1] * F[k - 1];
}

// As bisect_edges fits them in a loop, 2^steps - 1 points an edge.
int MeshProgress::bisection_steps(double E) const {
    const double room = (double)camera_loop_points(kOccPointBytes, 0, (int64_t)E);
    int steps = 1;
    while (steps < std::min(_bisection_iters, kBisectionStepsPerLoop) &&
           ((2 << steps) - 1) * E <= room)
        ++steps;
    return steps;
}

void MeshProgress::plan() {
    double E, F[4];
    sizes(E, F);
    const double raw = F[0];
    auto set = [&](MeshPhase p, double cost, double share = 0.0, double loops = 0.0) {
        if ((int)p >= _cur) _stage[(int)p] = {cost, share, loops};
    };
    auto loops = [](double points, size_t bytes, int least) {
        return std::ceil(points / std::max(1.0, loop_bytes(points, bytes, least) / (double)bytes));
    };
    // a pass probes 8 points a vertex, after a loop for the footprints
    auto probe_loops = [&](double f) {
        return _merge ? 1.0 + loops(kProbesPerFace * f, kOccPointBytes, kProbesPerLoop) : 0.0;
    };
    set(MeshPhase::Fuse, kFuse * _pixels);
    set(MeshPhase::Extract, kExtract * raw);
    set(MeshPhase::PointCloud, kPointCloud * _points);
    set(MeshPhase::Delaunay, kDelaunay * _points);
    set(MeshPhase::Occupancy, kOccupancy * _points, 0.85, 1.0);
    set(MeshPhase::CutEdges, kCutEdges * _points);
    set(MeshPhase::Bisection, kBisection * E * _bisection_iters, 0.9,
        std::ceil((double)_bisection_iters / bisection_steps(E)));
    set(MeshPhase::Marching, kMarching * _points);
    set(MeshPhase::Merge, kMerge * raw, 0.4, _merge ? 1.0 : 0.0);
    set(MeshPhase::Pass1, kPass * F[1], 0.25, probe_loops(F[1]));
    set(MeshPhase::Pass2, kPass * F[2], 0.6, probe_loops(F[2]));
    set(MeshPhase::Quality, kQuality * F[3] * _quality_iters);
    set(MeshPhase::Orient, kOrient * F[3]);
    set(MeshPhase::Color, kColor * F[3], 1.0, loops(0.5 * F[3], kColorPointBytes, kColorsPerLoop));
    set(MeshPhase::Write, kWrite * F[3]);
    set(MeshPhase::Atlas, kAtlas * F[3]);
    set(MeshPhase::Bake, kBakeTexel * _texels + kBakeFace * F[3], 0.5,
        loops(kAtlasCoverage * _texels, kColorPointBytes, kColorsPerLoop));
    report();
}

void MeshProgress::enter(MeshPhase p) {
    const int next = (int)p;
    if (_cur >= 0 && _query > 0.0) _stage[_cur].loops = _before + _query;   // what it took
    // A stage passed over without being entered did not run, and costs nothing.
    for (int i = std::max(0, _cur + 1); i < next; ++i) _on[i] = false;
    _cur = next;
    _before = _query = _query_done = 0.0;
    _at = -1.0;
    report();
}

void MeshProgress::cameras(double done, int loops, double now) {
    if (_cur < 0) return;
    if (done <= _query_done) {   // the stage's next query
        _before += _query;
        _query_done = 0.0;
        _at = -1.0;
    }
    if (_at >= 0.0) {
        _timed_s += now - _at;
        _timed_loops += (done - _query_done) * loops;
        if (_timed_loops >= kLeastTimed) _loop_s = _timed_s / _timed_loops;
    }
    _at = now;
    _query = loops;
    _query_done = done;
    _stage[_cur].loops = std::max(_stage[_cur].loops, _before + _query);
    if (now - _reported < kReportEvery) return;
    _reported = now;
    report();
}

double MeshProgress::cost(int i) const {
    const Stage& s = _stage[i];
    if (_loop_s <= 0.0 || s.loops <= 0.0) return s.cost;
    return (1.0 - s.share) * s.cost + s.loops * _loop_s;
}

void MeshProgress::finish() {
    if (!_sink) return;
    MeshProgressReport r;
    r.work = 1.0;
    r.host_peak = (double)spirula::processRamBytes();
    r.device_peak = device_bytes();
    _sink(r);
}

void MeshProgress::report() {
    if (!_sink) return;
    double done = 0.0, left = 0.0, host = 0.0, device = 0.0;
    for (int i = 0; i < _cur; ++i)
        if (_on[i]) done += cost(i);
    double E, F[4];
    sizes(E, F);
    for (int i = std::max(0, _cur); i < kCount; ++i) {
        if (!_on[i]) continue;
        left += cost(i);
        switch ((MeshPhase)i) {
            case MeshPhase::Fuse:      host = std::max(host, kHostTsdf * F[0]); break;
            case MeshPhase::Delaunay:  host = std::max(host, kHostDelaunay * _points); break;
            case MeshPhase::Occupancy: device = std::max(device, kDeviceOccupancy * _points); break;
            case MeshPhase::Bisection: {
                const int points = (1 << bisection_steps(E)) - 1;   // an edge
                device = std::max(device, (double)kOccPointBytes * points * E);
                break;
            }
            case MeshPhase::Merge:     host = std::max(host, kHostMerge * F[0]); break;
            case MeshPhase::Pass1:
            case MeshPhase::Pass2: {
                const double f = F[i == (int)MeshPhase::Pass1 ? 1 : 2];
                const double probes = kProbeVertexPerFace * f +
                                      loop_bytes(kProbesPerFace * f, kOccPointBytes, kProbesPerLoop);
                device = std::max({device, kDeviceCull * f, probes});
                break;
            }
            case MeshPhase::Bake:
                host = std::max(host, kHostTexel * _texels + kHostFace * F[3]);
                device = std::max(device, loop_bytes(kAtlasCoverage * _texels, kColorPointBytes,
                                                     kColorsPerLoop));
                break;
            default: break;
        }
    }
    MeshProgressReport r;
    double part = 0.0;   // of the current stage: the loops it has done
    if (_cur >= 0 && _query > 0.0) {
        const Stage& s = _stage[_cur];
        part = (_before + _query * _query_done) * (_loop_s > 0.0 ? _loop_s : s.share * s.cost / s.loops);
    }
    r.work = done + left > 0.0 ? (done + part) / (done + left) : 0.0;
    r.host_peak = std::max((double)spirula::processRamBytes(), _host_base + host);
    r.host_sigma = kMemorySpread * host;
    r.device_peak = std::max(device_bytes(), _device_base + device);
    r.device_sigma = kMemorySpread * device;
    _sink(r);
}

}  // namespace meshing
