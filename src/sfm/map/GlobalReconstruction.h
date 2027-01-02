// Build initial reconstructions from globally averaged rotations and tracks.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <map>
#include <numeric>
#include <set>
#include <stdexcept>
#include <vector>

#include "sfm/core/PriorSource.h"
#include "sfm/core/Sequence.h"
#include "sfm/map/GlobalPaths.h"
#include "sfm/map/GlobalPosition.h"
#include "sfm/map/GlobalTracks.h"
#include "sfm/map/RotationAverage.h"
#include "sfm/map/ViewGraphCalibration.h"

namespace sfm {

struct GlobalReconstructionOptions {
    RelativeViewOptions relative;
    RotationAverageOptions rotation;
    GlobalPositionOptions position;
    FocalGraphOptions focal;
    std::set<uint32_t> fixed_focals;
    const RigTable* rigs = nullptr;
    const PriorSource* rotation_priors = nullptr;
    PriorSource* position_priors = nullptr;
    bool yield_to_paths = true;   // see GlobalReconstructionStats::path_contradicted
    // Images within `sequence_window` positions of each other along a
    // sequence are neighbours the rotations are first laid through.
    const SequenceTable* sequences = nullptr;
    int sequence_window = 2;
    std::function<GlobalPositionResult(GlobalPositionProblem&, const GlobalPositionOptions&)>
        position_solver;
    std::function<void(double)> progress;
    std::function<void(const Reconstruction&)> preview;
    double max_initial_angle = 0.017453292519943295;
    double min_triangulation_angle = 0.02617993877991494;
    double gravity_sigma_radians = 0.017453292519943295;
    double imu_gravity_sigma_radians = 0.08726646259971647;  // ~5 deg for raw per-frame IMU up
    size_t min_gravity_votes = 3;
};

struct GlobalReconstructionStats {
    size_t edges = 0, rotation_priors = 0, position_priors = 0, tracks = 0, conflicting = 0, models = 0,
           calibrated_focals = 0, gravity_priors = 0, gravity_components = 0;
    // Stretches of a followed path the positions were started from, and how
    // many of the cameras that gave a place (sfm/map/GlobalPaths.h).
    size_t path_units = 0, path_cameras = 0, cameras = 0;
    size_t path_turned = 0;   // maps whose frames took the path's turns over the average's
    // The rotation average contradicted the path on over half its frames:
    // nothing was built, and the caller starts from the path's stretches.
    bool path_contradicted = false;
    bool rotation_converged = false;
};

inline void initializeMetricRigCalibrations(Reconstruction& model, const RigTable* rigs) {
    if (!rigs) return;
    model.rigs.resize(rigs->rigs.size());
    for (size_t r = 0; r < rigs->rigs.size(); r++) {
        const RigSpec& spec = rigs->rigs[r];
        RigCalib& calib = model.rigs[r];
        for (size_t m = 0; m < spec.members.size(); m++)
            if (spec.members[m].has_ext && spec.members[m].ext_fixed) {
                calib.ref = (int)m;
                break;
            }
        if (calib.ref < 0) continue;
        calib.resize(spec.members.size());
        const Pose base = invertPose(spec.members[(size_t)calib.ref].ext);
        for (size_t m = 0; m < spec.members.size(); m++) {
            const RigMemberDef& member = spec.members[m];
            if (!member.has_ext) continue;
            calib.cam_from_rig[m] = composePose(member.ext, base);
            if (member.ext_fixed) calib.established[m] = calib.fixed[m] = 1;
        }
    }
}

inline std::vector<Reconstruction> buildGlobalReconstructions(
    const MatchesDatabase& db, const std::vector<FeatureSet>& features,
    const std::vector<uint32_t>& camera_ids, const std::map<uint32_t, Camera>& camera_groups,
    const std::set<uint32_t>& known_focals, const GlobalReconstructionOptions& opt,
    GlobalReconstructionStats& stats) {
    stats = {};
    const size_t n = db.images.size();
    if (features.size() != n || camera_ids.size() != n ||
        !(opt.max_initial_angle > 0 && opt.max_initial_angle <= 1.5707963267948966) ||
        !(opt.min_triangulation_angle >= 0 && opt.min_triangulation_angle <= 3.141592653589793) ||
        !(opt.gravity_sigma_radians > 0 && std::isfinite(opt.gravity_sigma_radians)) ||
        !(opt.imu_gravity_sigma_radians > 0 && std::isfinite(opt.imu_gravity_sigma_radians)))
        throw std::invalid_argument("global reconstruction: invalid inputs");
    double reported_work = 0;
    auto report = [&](double work) {
        reported_work = std::clamp(work, reported_work, 1.0);
        if (opt.progress) opt.progress(reported_work);
    };
    report(0);
    std::set<uint32_t> fixed_focals = known_focals;
    fixed_focals.insert(opt.fixed_focals.begin(), opt.fixed_focals.end());
    const auto calibration = calibrateViewGraph(db, features, camera_ids, camera_groups, fixed_focals,
                                                opt.relative.geometry, opt.relative.threads, opt.focal,
                                                [&](size_t done, size_t total) {
        report(0.1 * (double)done / std::max<size_t>(1, total));
    });
    const auto& calibrated_groups = calibration.cameras;
    stats.calibrated_focals = calibration.calibrated.size();
    std::vector<Camera> cameras(n);
    for (size_t i = 0; i < n; i++) {
        auto it = calibrated_groups.find(camera_ids[i]);
        if (it == calibrated_groups.end())
            throw std::invalid_argument("global reconstruction: missing camera group");
        cameras[i] = it->second;
        cameras[i].pixel_scale = features[i].pixelScale();
    }
    report(0.1);
    auto relative = opt.relative;
    std::vector<uint8_t> calibrated_images;
    if (!relative.calibrated_cameras && !relative.geometry.calibrated_essential) {
        calibrated_images.resize(n, 0);
        for (size_t i = 0; i < n; i++)
            calibrated_images[i] = fixed_focals.count(camera_ids[i]) ||
                                   calibration.calibrated.count(camera_ids[i]) ||
                                   cameras[i].isSpherical();
        relative.calibrated_cameras = &calibrated_images;
    }
    relative.progress = [&](size_t done, size_t total) {
        report(0.1 + 0.15 * (double)done / std::max<size_t>(1, total));
    };
    const auto edges = buildRelativeViewGraph(db, features, cameras, relative);
    report(0.25);
    auto rotation = opt.rotation;
    rotation.progress = [&](int done, int total) {
        report(0.25 + 0.05 * (double)done / std::max(1, total));
    };
    RotationAverageResult rotations;
    std::vector<uint8_t> along;
    auto neighbours = [&](uint32_t a, uint32_t b) {
        return opt.sequences && opt.sequences->nearby(a, b, opt.sequence_window);
    };
    // A followed path's own turns are laid first too, declared order or not.
    if ((opt.sequences && !opt.sequences->empty()) || opt.rotation_priors) {
        along.reserve(db.pairs.size());
        for (const TwoViewMatches& p : db.pairs) along.push_back(neighbours(p.image1, p.image2) ? 1 : 0);
        rotation.preferred = &along;
    }
    std::vector<RotationGravityPrior> gravity;
    if (opt.rotation_priors && rotation.gravity_weight > 0 && !rotation.gravity) {
        for (uint32_t i = 0; i < n; i++) {
            Vec3 u;
            double sigma = opt.gravity_sigma_radians;
            if (!opt.rotation_priors->declaredUp(i, u)) {
                if (!opt.rotation_priors->gravityUp(i, u)) continue;
                sigma = opt.imu_gravity_sigma_radians;
            }
            if (!rotation_average_detail::finiteVec3(u) || !(u.norm() > 1e-12)) continue;
            gravity.push_back({i, u.normalized(), sigma});
        }
        if (gravity.size() >= opt.min_gravity_votes) {
            rotation.gravity = &gravity;
            if (rotation.gravity_max_spread_radians == 0.0)
                rotation.gravity_max_spread_radians = 15.0 * M_PI / 180.0;
        }
    }
    if (!opt.rotation_priors) {
        rotations = averageRigViewRotations(db, edges, opt.rigs, rotation);
    } else {
        MatchesDatabase rotation_db;
        rotation_db.images.resize(n);
        rotation_db.pairs.reserve(db.pairs.size());
        std::vector<RelativeViewEdge> rotation_edges;
        rotation_edges.reserve(edges.size());
        std::set<std::pair<uint32_t, uint32_t>> visual_pairs;
        for (size_t i = 0; i < db.pairs.size(); i++) {
            TwoViewMatches pair;
            pair.image1 = db.pairs[i].image1;
            pair.image2 = db.pairs[i].image2;
            rotation_db.pairs.push_back(std::move(pair));
            rotation_edges.push_back({edges[i].pose, edges[i].inliers, {}, edges[i].status});
            if (edges[i].status == RelativeViewStatus::Accepted)
                visual_pairs.emplace(std::min(db.pairs[i].image1, db.pairs[i].image2),
                                     std::max(db.pairs[i].image1, db.pairs[i].image2));
        }
        std::set<std::pair<uint32_t, uint32_t>> added;
        for (uint32_t i = 0; i < n; i++)
            for (uint32_t j : opt.rotation_priors->neighbours(i)) {
                if (j >= n || i == j) continue;
                const std::pair<uint32_t, uint32_t> key{std::min(i, j), std::max(i, j)};
                if (visual_pairs.count(key) || !added.emplace(key).second) continue;
                Mat3 R;
                double sigma;
                bool fit = true;
                if (!opt.rotation_priors->pairRotation(key.first, key.second, R, sigma, fit) ||
                    !(sigma > 0) || !std::isfinite(sigma))
                    continue;
                bool finite = true;
                for (double value : R) finite = finite && std::isfinite(value);
                if (!finite) continue;
                TwoViewMatches pair;
                pair.image1 = key.first;
                pair.image2 = key.second;
                rotation_db.pairs.push_back(std::move(pair));
                RelativeViewEdge edge;
                edge.pose.R = R;
                edge.inliers = 1;
                edge.status = RelativeViewStatus::Accepted;
                rotation_edges.push_back(std::move(edge));
                // A gyro's or a track's turn between two frames is the walk itself.
                if (rotation.preferred) along.push_back(1);
                stats.rotation_priors++;
            }
        rotations = averageRigViewRotations(rotation_db, rotation_edges, opt.rigs, rotation);
    }
    const FixedRigFrames rig_frames = fixedRigFrames(n, opt.rigs);
    stats.rotation_converged = rotations.converged;
    stats.gravity_components = rotations.gravity_components;
    for (uint8_t ok : rotations.gravity_accepted) stats.gravity_priors += ok ? 1 : 0;
    std::vector<uint8_t> accepted_edges(edges.size());
    for (size_t i = 0; i < edges.size(); i++) accepted_edges[i] = rotations.accepted[i];
    const std::vector<FollowedStretch> path_stretches =
        opt.rotation_priors ? opt.rotation_priors->stretches() : std::vector<FollowedStretch>();
    if (!path_stretches.empty()) {
        std::vector<uint8_t> has(n);
        for (size_t i = 0; i < n; i++) has[i] = rotations.component[i] != UINT32_MAX;
        const GlobalPathTurns turns = turnOntoPaths(rotations.rotations, has, path_stretches);
        stats.path_turned = turns.maps;
        // Pairs that look alike and face alike (a hall of identical gates)
        // pass every test of rotation, and the position solve then draws
        // the laps into one: with the average that far out, nothing is built.
        if (opt.yield_to_paths && turns.frames * 2 > turns.of) {
            stats.path_contradicted = true;
            report(1);
            return {};
        }
        // The pairs are judged again by the rotations as they now stand.
        for (size_t i = 0; stats.path_turned && i < edges.size(); i++) {
            const uint32_t a = db.pairs[i].image1, b = db.pairs[i].image2;
            if (edges[i].status != RelativeViewStatus::Accepted || !has[a] || !has[b]) continue;
            const Mat3 expected = mul(rotations.rotations[b], transpose(rotations.rotations[a]));
            accepted_edges[i] = so3Log(mul(expected, transpose(edges[i].pose.R))).norm() <= rotation.max_error_radians;
        }
    }
    for (size_t i = 0; i < edges.size(); i++) stats.edges += accepted_edges[i];
    report(0.3);
    const auto tracks = buildGlobalTracks(db, features, edges, 3, &accepted_edges);
    stats.tracks = tracks.size();
    stats.conflicting = tracks.conflicting;
    std::vector<size_t> parent(n + tracks.size());
    std::iota(parent.begin(), parent.end(), 0);
    auto root = [&](size_t x) {
        while (parent[x] != x) { parent[x] = parent[parent[x]]; x = parent[x]; }
        return x;
    };
    for (size_t t = 0; t < tracks.size(); t++)
        for (size_t j = tracks.offsets[t]; j < tracks.offsets[t + 1]; j++) {
            const size_t a = root(n + t), b = root(tracks.observations[j].image_id);
            if (a != b) parent[b] = a;
        }
    for (size_t i = 0; i < n; i++) {
        const size_t a = root(i), b = root(rig_frames.frame[i]);
        if (a != b) parent[b] = a;
    }
    std::map<size_t, std::vector<size_t>> groups;
    for (size_t t = 0; t < tracks.size(); t++) groups[root(n + t)].push_back(t);
    std::vector<Reconstruction> models;
    size_t completed_tracks = 0;
    for (const auto& group : groups) {
        const double begin = 0.35 + 0.65 * (double)completed_tracks / std::max<size_t>(1, tracks.size());
        const double share = 0.65 * (double)group.second.size() / std::max<size_t>(1, tracks.size());
        completed_tracks += group.second.size();
        report(begin);
        cancel::check();
        std::set<uint32_t> image_set;
        for (size_t t : group.second)
            for (size_t j = tracks.offsets[t]; j < tracks.offsets[t + 1]; j++)
                image_set.insert(tracks.observations[j].image_id);
        if (image_set.size() < 2) continue;
        std::vector<uint32_t> images(image_set.begin(), image_set.end());
        std::vector<uint32_t> local(n, UINT32_MAX);
        std::vector<Vec3> offsets(n);
        std::map<uint32_t, uint32_t> local_frames;
        for (uint32_t image : images) {
            const uint32_t frame = rig_frames.frame[image];
            auto found = local_frames.find(frame);
            if (found == local_frames.end())
                found = local_frames.emplace(frame, (uint32_t)local_frames.size()).first;
            local[image] = found->second;
            offsets[image] = mul(transpose(rotations.rotations[image]),
                                 rig_frames.sensor_from_rig[image].t) * -1.0;
        }
        GlobalPositionProblem problem;
        problem.cameras.resize(local_frames.size());
        problem.points.resize(group.second.size());
        std::vector<Vec3> first_offset(local_frames.size());
        std::vector<uint8_t> seen_offset(local_frames.size(), 0);
        for (size_t p = 0; p < group.second.size(); p++) {
            const size_t t = group.second[p];
            for (size_t j = tracks.offsets[t]; j < tracks.offsets[t + 1]; j++) {
                const TrackElement& obs = tracks.observations[j];
                const Keypoint& kp = features[obs.image_id].keypoints[obs.point2D_idx];
                const Vec3 ray = cameras[obs.image_id].bearing({kp.x, kp.y}).normalized();
                const Vec3 world = mul(transpose(rotations.rotations[obs.image_id]), ray);
                problem.observations.push_back({local[obs.image_id], (uint32_t)p, world,
                    known_focals.count(camera_ids[obs.image_id]) ? 1.0 : 0.5, offsets[obs.image_id]});
                const uint32_t frame = local[obs.image_id];
                if (!seen_offset[frame]) {
                    first_offset[frame] = offsets[obs.image_id];
                    seen_offset[frame] = 1;
                } else if ((first_offset[frame] - offsets[obs.image_id]).norm() > 1e-12) {
                    problem.metric_scale = true;
                }
            }
        }
        if (problem.cameras.size() < 2 && !problem.metric_scale) continue;
        auto position = opt.position;
        int position_pass = 0;
        position.progress = [&](int done, int total) {
            const double fraction = (double)done / std::max(1, total);
            report(begin + share * (opt.position_priors ? 0.45 * (position_pass + fraction)
                                                       : 0.9 * fraction));
        };
        if (opt.preview) position.preview = [&](const GlobalPositionProblem& current) {
            Reconstruction preview;
            for (uint32_t id : images) {
                Image image;
                image.id = id;
                image.camera_id = camera_ids[id];
                image.name = db.images[id].name;
                image.exif_orientation = features[id].exif_orientation;
                image.registered = true;
                image.pose.R = rotations.rotations[id];
                image.pose.t = mul(image.pose.R, current.cameras[local[id]] + offsets[id]) * -1.0;
                preview.cameras[image.camera_id] = calibrated_groups.at(image.camera_id);
                preview.images.emplace(id, std::move(image));
            }
            constexpr size_t preview_points = 50000;
            const size_t stride = std::max<size_t>(1, (current.points.size() + preview_points - 1) / preview_points);
            for (size_t p = 0; p < current.points.size(); p += stride) {
                Point3D point;
                point.xyz = current.points[p];
                const auto& obs = tracks.observations[tracks.offsets[group.second[p]]];
                const auto& f = features[obs.image_id];
                if (f.hasColors())
                    for (int c = 0; c < 3; c++) point.rgb[c] = f.colors[3 * (size_t)obs.point2D_idx + c];
                preview.points3D.emplace(p, std::move(point));
            }
            opt.preview(preview);
        };
        initializeGlobalPosition(problem, opt.position.seed);
        if (opt.rotation_priors) {
            const GlobalPathStart start = startFromPaths(problem, path_stretches, rotations.rotations, local, offsets);
            stats.cameras += problem.cameras.size();
            if (start.used) {
                stats.path_units += start.units;
                stats.path_cameras += start.cameras;
                // From there the solve is all but done in forty rounds (cost
                // 250.8 against 250.1 at 150, a third of the time).
                if (start.cameras * 10 >= problem.cameras.size() * 9)
                    position.max_iterations = std::min(position.max_iterations, 50);
            }
        }
        const GlobalPositionResult solved = opt.position_solver
            ? opt.position_solver(problem, position)
            : solveGlobalPosition(problem, position);
        if (!std::isfinite(solved.final_cost) || (!solved.accepted && !solved.converged)) continue;
        if (opt.position_priors) {
            std::vector<PosedImage> posed;
            posed.reserve(images.size());
            for (uint32_t id : images) {
                const Vec3 center = problem.cameras[local[id]] + offsets[id];
                posed.push_back({id, camera_ids[id], {rotations.rotations[id],
                                                       mul(rotations.rotations[id], center) * -1.0}});
            }
            const PosePriors priors = opt.position_priors->factors(posed);
            GlobalPositionProblem metric = problem;
            std::set<uint32_t> prior_frames;
            for (const PriorCentre& q : priors.centres) {
                if (!q.absolute() || q.img[0] >= n || local[q.img[0]] == UINT32_MAX) continue;
                metric.position_priors.push_back(
                    {local[q.img[0]], offsets[q.img[0]], q.A[0], q.b, q.sigma, q.cauchy});
                prior_frames.insert(local[q.img[0]]);
            }
            if (!metric.position_priors.empty() &&
                (metric.metric_scale || prior_frames.size() >= 2)) {
                const size_t prior_count = metric.position_priors.size();
                metric.metric_scale = metric.metric_scale || prior_frames.size() >= 2;
                position_pass = 1;
                const GlobalPositionResult positioned = opt.position_solver
                    ? opt.position_solver(metric, position)
                    : solveGlobalPosition(metric, position);
                if (std::isfinite(positioned.final_cost) &&
                    (positioned.accepted || positioned.converged))
                    problem = std::move(metric);
                stats.position_priors += prior_count;
            }
        }
        report(begin + share * 0.9);
        // A camera its rays could not hold is flung out, a million times the
        // rest's reach on one capture, and the model was then refined at that
        // size: it is left for the assembly to register instead.
        std::vector<uint8_t> flung(problem.cameras.size(), 0);
        if (!problem.metric_scale && problem.cameras.size() >= 8) {
            std::vector<double> axis[3], reach;
            for (const Vec3& c : problem.cameras) {
                axis[0].push_back(c.x);
                axis[1].push_back(c.y);
                axis[2].push_back(c.z);
            }
            for (auto& a : axis) std::nth_element(a.begin(), a.begin() + (std::ptrdiff_t)(a.size() / 2), a.end());
            const Vec3 mid{axis[0][axis[0].size() / 2], axis[1][axis[1].size() / 2], axis[2][axis[2].size() / 2]};
            for (const Vec3& c : problem.cameras) reach.push_back((c - mid).norm());
            std::vector<double> sorted = reach;
            std::nth_element(sorted.begin(), sorted.begin() + (std::ptrdiff_t)(sorted.size() * 9 / 10), sorted.end());
            const double most = 50.0 * sorted[sorted.size() * 9 / 10];
            for (size_t c = 0; most > 0 && c < reach.size(); c++) flung[c] = reach[c] > most;
        }
        Reconstruction model;
        if (problem.metric_scale) initializeMetricRigCalibrations(model, opt.rigs);
        for (size_t i = 0; i < images.size(); i++) {
            const uint32_t id = images[i], cid = camera_ids[id];
            model.cameras[cid] = calibrated_groups.at(cid);
            if (flung[local[id]]) continue;
            Image image;
            image.id = id;
            image.camera_id = cid;
            image.name = db.images[id].name;
            image.exif_orientation = features[id].exif_orientation;
            image.registered = true;
            image.pose.R = rotations.rotations[id];
            image.pose.t = mul(image.pose.R, problem.cameras[local[id]] + offsets[id]) * -1.0;
            image.points2D.reserve(features[id].count());
            for (const Keypoint& kp : features[id].keypoints) image.points2D.push_back({kp.x, kp.y});
            image.point3D_ids.assign(features[id].count(), kInvalidPoint3D);
            model.images.emplace(id, std::move(image));
        }
        for (size_t p = 0; p < group.second.size(); p++) {
            const size_t t = group.second[p];
            std::vector<TrackElement> keep;
            std::vector<Vec3> rays;
            for (size_t j = tracks.offsets[t]; j < tracks.offsets[t + 1]; j++) {
                const TrackElement obs = tracks.observations[j];
                if (flung[local[obs.image_id]]) continue;
                const Vec3 delta = problem.points[p] - problem.cameras[local[obs.image_id]] -
                                   offsets[obs.image_id];
                if (delta.norm() < 1e-12) continue;
                const Keypoint& kp = features[obs.image_id].keypoints[obs.point2D_idx];
                const Vec3 observed = mul(transpose(rotations.rotations[obs.image_id]),
                    cameras[obs.image_id].bearing({kp.x, kp.y}).normalized());
                const Vec3 actual = delta.normalized();
                const double max_angle = opt.max_initial_angle *
                    (known_focals.count(camera_ids[obs.image_id]) ? 1.0 : 2.0);
                if (observed.dot(actual) < std::cos(max_angle)) continue;
                keep.push_back(obs);
                rays.push_back(actual);
            }
            bool parallax = false;
            const double max_cos = std::cos(opt.min_triangulation_angle);
            for (size_t a = 0; a < rays.size() && !parallax; a++)
                for (size_t b = a + 1; b < rays.size(); b++)
                    if (rays[a].dot(rays[b]) < max_cos) { parallax = true; break; }
            if (keep.size() < 2 || !parallax) continue;
            const uint64_t id = model.addPoint3D(problem.points[p], keep);
            uint64_t colors[3] = {0, 0, 0};
            size_t count = 0;
            for (const TrackElement& obs : keep) {
                const auto& f = features[obs.image_id];
                if (!f.hasColors()) continue;
                for (int c = 0; c < 3; c++) colors[c] += f.colors[3 * (size_t)obs.point2D_idx + c];
                count++;
            }
            if (count)
                for (int c = 0; c < 3; c++) model.points3D[id].rgb[c] = (uint8_t)(colors[c] / count);
        }
        if (model.points3D.size() >= 10) {
            if (opt.preview) opt.preview(model);
            models.push_back(std::move(model));
        }
        report(begin + share);
    }
    report(1);
    stats.models = models.size();
    std::sort(models.begin(), models.end(), [](const Reconstruction& a, const Reconstruction& b) {
        return a.numRegistered() > b.numRegistered();
    });
    return models;
}

}  // namespace sfm
