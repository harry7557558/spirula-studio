// A followed track as a graph: a turn and a shift for each submap, held to the
// next by the track itself, as firmly as its sweeps were held to the map each
// way, and to others by the places registered against each other (Loops.h).
// It also says how unsure it is of one submap against another, by direction.
// docs/notes/lidar-slam.md.
#pragma once

#include <array>
#include <atomic>
#include <memory>
#include <vector>

#include "sfm/lidar/BlockCholesky.h"
#include "sfm/lidar/Odometry.h"

namespace sfm::lidar {

// 6 x 6, row-major: the turn (radians, world axes), then the shift (metres).
using Block6 = std::array<double, 36>;

Block6 mulBlock(const Block6& A, const Block6& B);
Block6 transposeBlock(const Block6& A);
// v' S v.
double along(const Block6& S, const std::array<double, 6>& v);

// `b` turned by `R` about `centre` and then shifted lies on `a`, both as the
// track had them; `info` is how surely, of the turn and the shift.
struct GraphEdge {
    int a = 0, b = 0;
    Mat3 R = mat3Identity();
    Vec3 centre{0, 0, 0}, shift{0, 0, 0};
    Block6 info{};
    // The way walls that all run one way leave open: `info` holds nothing
    // along it. In a's axes as the track had them; none if it is held all round.
    Vec3 open{0, 0, 0};
    int wide = 0;                // submaps either side that were registered with the two
    double weight = 1;           // out: what the others leave of it, 1 none contradict it
};

// The tilt a submap is to end with, and how surely: radians about x and y.
struct Tilt {
    double x = 0, y = 0, sigma = 0.003;
};

struct GraphOptions {
    // What a fit to the map is out by over one depth of view, as a share of
    // it, where a room's walls hold it all round.
    double slip = 0.0025;
    // The least hold a direction has, against a return seen square on: with
    // no surface facing it at all the IMU and the map's grain still do that.
    double least_hold = 0.001;
    const std::atomic<bool>* cancel = nullptr;
};

class PoseGraph {
public:
    PoseGraph(const Track& track, const std::vector<OdometryMap::Submap>& submaps, const GraphOptions& opt);

    int size() const { return (int)at_.size(); }
    // The first submap stays where it is; `fixed`, or with no tilts, as it is turned too.
    void setTilts(std::vector<Tilt> tilts, bool fixed);
    std::vector<GraphEdge>& edges() { return edges_; }
    const std::vector<GraphEdge>& edges() const { return edges_; }

    // Everything moved to where its holds agree best. False when cancelled or
    // without an answer; the moves are then as they were.
    bool solve();
    // The moves as they are, the uncertainties by the edges as they are.
    bool refresh();

    Mat3 turn(int s) const { return turn_[(size_t)s]; }
    // A point of the track's world, carried with submap `s`.
    Vec3 moved(int s, const Vec3& x) const {
        return mul(turn_[(size_t)s], x - at_[(size_t)s]) + at_[(size_t)s] + shift_[(size_t)s];
    }
    // Where `a` has what `b` holds: b's points turned by R about `centre`, then shifted.
    void between(int a, int b, const Vec3& centre, Mat3& R, Vec3& shift) const;
    // How unsure that is, for every `a` asked against the one `b` given to `against`.
    void against(int b);
    Block6 unsure(int a, const Vec3& centre) const;
    // Submaps walked from the one given to `against`, by way of what is held all round.
    int hops(int a) const { return hops_[(size_t)a]; }
    // Of the track alone: how far out a submap may be where the next begins.
    const Block6& slip(int s) const { return slip_[(size_t)s]; }

    // Fills track.closed_R / closed_p. The furthest a sweep ends from where it was.
    double apply(Track& track) const;

    struct State {
        std::vector<Mat3> turn;
        std::vector<Vec3> shift;
        std::vector<GraphEdge> edges;
    };
    State state() const { return {turn_, shift_, edges_}; }
    void restore(State s) {
        turn_ = std::move(s.turn);
        shift_ = std::move(s.shift);
        edges_ = std::move(s.edges);
    }

private:
    bool assemble(std::vector<double>& g, bool first);

    const std::vector<OdometryMap::Submap>& submaps_;
    GraphOptions opt_;
    std::vector<Vec3> at_;           // where each submap begins, and the track ends
    std::vector<Block6> slip_, hold_;   // of each to the next: covariance and information
    std::vector<GraphEdge> edges_;
    std::vector<Tilt> tilts_;
    bool fixed_ = false;
    double scale_ = 1;               // metres, the track's median depth of view
    std::vector<Mat3> turn_;
    std::vector<Vec3> shift_;
    std::unique_ptr<BlockCholesky<6>> H_;
    size_t shaped_ = 0;              // edges H_'s pattern was made for
    std::vector<double> diagonal_, column_;   // blocks of H's inverse
    int from_ = 0;
    std::vector<int> hops_;
};

}  // namespace sfm::lidar
