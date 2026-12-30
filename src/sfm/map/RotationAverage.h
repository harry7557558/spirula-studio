// Robust rotation averaging on relative-view edges, with one gauge per component.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <numeric>
#include <queue>
#include <stdexcept>
#include <vector>

#include "sfm/core/Pose.h"
#include "sfm/core/Rig.h"
#include "sfm/map/RelativeViewGraph.h"

namespace sfm {

struct RotationGravityPrior {
    uint32_t image = 0;
    Vec3 up{0, -1, 0};     // world up expressed in camera frame
    double sigma = 0.017453292519943295;  // angular 1-sigma, radians
};

struct RotationAverageOptions {
    int max_iterations = 500;
    int l1_iterations = 5;
    int irls_iterations = 100;
    int l1_admm_initial_iterations = 10;
    int l1_admm_max_iterations = 100;
    int cg_iterations = 1000;
    double l1_admm_rho = 1.0;
    double l1_admm_alpha = 1.0;
    double l1_admm_absolute_tolerance = 1e-4;
    double l1_admm_relative_tolerance = 1e-2;
    double l1_step_tolerance = 1e-3;
    double irls_sigma_radians = 0.08726646259971647;
    double irls_step_tolerance = 1e-3;
    double ridge_regularization = 1e-9;
    double max_error_radians = 0.20;
    Vec3 world_up{0, 0, 1};
    double gravity_weight = 1.0;
    double gravity_max_error_radians = 0.17453292519943295;
    // Median tree-vote spread limit per component (0 disables fail-closed gate).
    double gravity_max_spread_radians = 0.0;
    const std::vector<RotationGravityPrior>* gravity = nullptr;
    // Per pair, non-zero for neighbours along a walk somebody vouched for (a
    // sequence, a camera track): the first tree is laid through those, so a
    // look-alike far along the walk is an outlier and not the start.
    const std::vector<uint8_t>* preferred = nullptr;
    double cg_tolerance = 1e-6;
    std::function<void(int, int)> progress;
};

struct RotationAverageResult {
    std::vector<Mat3> rotations;
    // Isolated images have no component; all others use their smallest image index.
    std::vector<uint32_t> component;
    std::vector<uint8_t> accepted;
    std::vector<uint8_t> gravity_accepted;
    size_t gravity_components = 0;
    bool converged = false;
};

namespace rotation_average_detail {

inline bool finiteVec3(const Vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

inline Vec3 perpUnit(const Vec3& n) {
    const Vec3 a = std::abs(n.x) < 0.9 ? Vec3{1, 0, 0} : Vec3{0, 1, 0};
    return n.cross(a).normalized();
}

// Shortest-arc rotation taking unit vector `from` onto unit vector `to`.
inline Mat3 rotateVectorTo(const Vec3& from, const Vec3& to) {
    const double c = std::clamp(from.dot(to), -1.0, 1.0);
    const Vec3 axis = from.cross(to);
    const double s = axis.norm();
    if (s > 1e-12) return angleAxisToRotation(axis * (std::atan2(s, c) / s));
    return c < 0.0 ? angleAxisToRotation(perpUnit(from) * M_PI) : mat3Identity();
}

// Tangent vector e such that Exp(e) * up_w aligns with g = R^T * u (zero yaw).
inline Vec3 gravityError(const Mat3& R, const Vec3& u, const Vec3& up_w, double& angle) {
    const Vec3 g = mul(transpose(R), u);
    const double c = std::clamp(up_w.dot(g), -1.0, 1.0);
    angle = std::acos(c);
    const Vec3 axis = up_w.cross(g);
    const double s = axis.norm();
    if (s > 1e-12) return axis * (angle / s);
    return c < 0.0 ? perpUnit(up_w) * M_PI : Vec3{};
}

inline bool gravityConsensus(const std::vector<Vec3>& votes, double max_error_rad,
                             Vec3& out_up, double& out_spread_rad) {
    if (votes.empty()) return false;
    if (votes.size() == 1) {
        out_up = votes[0];
        out_spread_rad = 0.0;
        return true;
    }
    if (votes.size() == 2) {
        const Vec3 sum = votes[0] + votes[1];
        const double ang = std::acos(std::clamp(votes[0].dot(votes[1]), -1.0, 1.0));
        if (sum.norm() <= 1e-9 || ang > 2.0 * max_error_rad) return false;
        out_up = sum.normalized();
        out_spread_rad = 0.5 * ang;
        return true;
    }
    Vec3 m{};
    for (const Vec3& v : votes) m = m + v;
    if (!(m.norm() > 1e-9)) return false;
    m = m.normalized();
    std::vector<double> res(votes.size()), sorted(votes.size());
    auto median = [&](const std::vector<double>& src) {
        sorted = src;
        std::nth_element(sorted.begin(), sorted.begin() + (ptrdiff_t)(sorted.size() / 2),
                         sorted.end());
        return sorted[sorted.size() / 2];
    };
    for (int round = 0; round < 6; round++) {
        for (size_t i = 0; i < votes.size(); i++)
            res[i] = std::acos(std::clamp(votes[i].dot(m), -1.0, 1.0));
        const double sigma = std::max(1.4826 * median(res), 0.3 * M_PI / 180.0);
        Vec3 s{};
        for (size_t i = 0; i < votes.size(); i++) {
            const double r = res[i] / sigma;
            const double w = r <= 1.345 ? 1.0 : 1.345 / r;
            s = s + votes[i] * w;
        }
        if (!(s.norm() > 1e-9)) return false;
        m = s.normalized();
    }
    size_t inliers = 0;
    for (size_t i = 0; i < votes.size(); i++) {
        res[i] = std::acos(std::clamp(votes[i].dot(m), -1.0, 1.0));
        inliers += res[i] <= max_error_rad;
    }
    out_up = m;
    out_spread_rad = median(res);
    return inliers >= 3;
}

}  // namespace rotation_average_detail

struct FixedRigFrames {
    std::vector<uint32_t> frame;
    std::vector<Pose> sensor_from_rig;
};

inline FixedRigFrames fixedRigFrames(size_t n, const RigTable* rigs) {
    if (n >= UINT32_MAX) throw std::invalid_argument("rotation averaging: too many images");
    FixedRigFrames out;
    out.frame.resize(n);
    std::iota(out.frame.begin(), out.frame.end(), 0);
    out.sensor_from_rig.assign(n, Pose{mat3Identity(), {0, 0, 0}});
    if (!rigs) return out;
    std::map<std::pair<uint32_t, uint32_t>, uint32_t> frame_id;
    for (uint32_t image = 0; image < n; image++) {
        const RigSlot slot = rigs->slot(image);
        if (!slot.valid()) continue;
        if (slot.rig >= rigs->rigs.size() || slot.member >= rigs->rigs[slot.rig].members.size() ||
            slot.frame >= rigs->rigs[slot.rig].frames.size())
            throw std::invalid_argument("rotation averaging: invalid rig slot");
        const RigMemberDef& member = rigs->rigs[slot.rig].members[slot.member];
        if (!member.has_ext || !member.ext_fixed) continue;
        for (double v : member.ext.R)
            if (!std::isfinite(v)) throw std::invalid_argument("rotation averaging: invalid rig rotation");
        if (!std::isfinite(member.ext.t.x) || !std::isfinite(member.ext.t.y) ||
            !std::isfinite(member.ext.t.z))
            throw std::invalid_argument("rotation averaging: invalid rig translation");
        out.frame[image] = frame_id.emplace(std::make_pair(slot.rig, slot.frame), image).first->second;
        out.sensor_from_rig[image] = member.ext;
    }
    return out;
}

inline RotationAverageResult averageViewRotations(const MatchesDatabase& db,
                                                   const std::vector<RelativeViewEdge>& views,
                                                   const RotationAverageOptions& opt = {}) {
    if (views.size() != db.pairs.size() || db.images.size() >= UINT32_MAX ||
        opt.max_iterations < 1 || opt.l1_iterations < 0 || opt.irls_iterations < 0 ||
        opt.l1_iterations + opt.irls_iterations < 1 || opt.l1_admm_initial_iterations < 1 ||
        opt.l1_admm_max_iterations < opt.l1_admm_initial_iterations || opt.cg_iterations < 1 ||
        !(opt.l1_admm_rho > 0) || !(opt.l1_admm_alpha > 0) ||
        !(opt.l1_admm_alpha < 2) || !(opt.l1_admm_absolute_tolerance >= 0) ||
        !(opt.l1_admm_relative_tolerance >= 0) || !(opt.l1_step_tolerance > 0) ||
        !(opt.irls_sigma_radians > 0) || !(opt.irls_step_tolerance > 0) ||
        !(opt.ridge_regularization >= 0) || !(opt.max_error_radians > 0) ||
        !(opt.cg_tolerance > 0) || !(opt.gravity_weight >= 0) ||
        !(opt.gravity_max_error_radians > 0) || !(opt.gravity_max_spread_radians >= 0) ||
        !rotation_average_detail::finiteVec3(opt.world_up) || !(opt.world_up.norm() > 1e-12) ||
        !std::isfinite(opt.l1_admm_rho) ||
        !std::isfinite(opt.l1_admm_alpha) || !std::isfinite(opt.l1_admm_absolute_tolerance) ||
        !std::isfinite(opt.l1_admm_relative_tolerance) || !std::isfinite(opt.l1_step_tolerance) ||
        !std::isfinite(opt.irls_sigma_radians) || !std::isfinite(opt.irls_step_tolerance) ||
        !std::isfinite(opt.ridge_regularization) ||
        !std::isfinite(opt.max_error_radians) || !std::isfinite(opt.cg_tolerance) ||
        !std::isfinite(opt.gravity_weight) || !std::isfinite(opt.gravity_max_error_radians) ||
        !std::isfinite(opt.gravity_max_spread_radians))
        throw std::invalid_argument("rotation averaging: invalid inputs");
    const uint32_t n = (uint32_t)db.images.size();
    const Vec3 up_w = opt.world_up.normalized();
    struct GravityItem { uint32_t image; Vec3 up; double sigma; double l1_weight; };
    std::vector<GravityItem> grav_items;
    if (opt.gravity) {
        grav_items.reserve(opt.gravity->size());
        for (const RotationGravityPrior& g : *opt.gravity) {
            if (g.image >= n || !rotation_average_detail::finiteVec3(g.up) ||
                !(g.up.norm() > 1e-12) || !(g.sigma > 0) || !std::isfinite(g.sigma))
                throw std::invalid_argument("rotation averaging: invalid gravity prior");
            const double l1_w = opt.gravity_weight *
                std::clamp(opt.irls_sigma_radians / g.sigma, 0.25, 10.0);
            grav_items.push_back({g.image, g.up.normalized(), g.sigma, l1_w});
        }
    }
    const size_t ng = grav_items.size();
    RotationAverageResult out;
    out.rotations.assign(n, mat3Identity());
    out.component.assign(n, UINT32_MAX);
    out.accepted.assign(views.size(), 0);
    out.gravity_accepted.assign(ng, opt.gravity_weight > 0 ? 1 : 0);
    std::vector<size_t> order;
    for (size_t i = 0; i < views.size(); i++) {
        if (views[i].status != RelativeViewStatus::Accepted) continue;
        const auto& p = db.pairs[i];
        if (p.image1 >= n || p.image2 >= n || p.image1 == p.image2)
            throw std::invalid_argument("rotation averaging: invalid accepted pair");
        for (double v : views[i].pose.R)
            if (!std::isfinite(v))
                throw std::invalid_argument("rotation averaging: non-finite rotation");
        out.accepted[i] = 1;
        order.push_back(i);
    }
    struct Adjacent { uint32_t other; size_t edge; };
    std::vector<std::vector<Adjacent>> adjacency(n);
    for (size_t e : order) {
        const auto& p = db.pairs[e];
        adjacency[p.image1].push_back({p.image2, e});
        adjacency[p.image2].push_back({p.image1, e});
    }
    for (auto& list : adjacency)
        std::sort(list.begin(), list.end(), [](const Adjacent& a, const Adjacent& b) {
            return a.other != b.other ? a.other < b.other : a.edge < b.edge;
        });
    auto fromTo = [&](uint32_t from, size_t e) {
        return db.pairs[e].image1 == from ? views[e].pose.R : transpose(views[e].pose.R);
    };
    std::vector<double> consistency(views.size(), 0.5);
    for (size_t e : order) {
        const auto& p = db.pairs[e];
        const auto& a = adjacency[p.image1];
        const auto& b = adjacency[p.image2];
        size_t ia = 0, ib = 0;
        int checked = 0, agreed = 0;
        while (ia < a.size() && ib < b.size() && checked < 32) {
            if (a[ia].other < b[ib].other) { ia++; continue; }
            if (b[ib].other < a[ia].other) { ib++; continue; }
            const uint32_t common = a[ia].other;
            const Mat3 implied = mul(transpose(fromTo(p.image2, b[ib].edge)),
                                     fromTo(p.image1, a[ia].edge));
            const double error = rotationToAngleAxis(mul(implied, transpose(views[e].pose.R))).norm();
            agreed += error <= opt.max_error_radians;
            checked++;
            while (ia < a.size() && a[ia].other == common) ia++;
            while (ib < b.size() && b[ib].other == common) ib++;
        }
        if (checked) consistency[e] = (double)agreed / checked;
    }
    auto preferred = [&](size_t e) {
        return opt.preferred && e < opt.preferred->size() && (*opt.preferred)[e];
    };
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        if (preferred(a) != preferred(b)) return preferred(a);
        return consistency[a] != consistency[b] ? consistency[a] > consistency[b]
                                               : views[a].inliers > views[b].inliers;
    });
    int progress_done = 0;
    const int progress_total = 2 * (std::min(opt.max_iterations, opt.l1_iterations) +
                                    std::min(opt.max_iterations, opt.irls_iterations));
    auto solve = [&]() {
        std::vector<uint32_t> parent(n);
        std::iota(parent.begin(), parent.end(), 0);
        auto root = [&](uint32_t x) {
            while (parent[x] != x) {
                parent[x] = parent[parent[x]];
                x = parent[x];
            }
            return x;
        };
        std::vector<std::vector<size_t>> tree(n);
        for (size_t e : order) {
            if (!out.accepted[e]) continue;
            const auto& p = db.pairs[e];
            uint32_t a = root(p.image1), b = root(p.image2);
            if (a == b) continue;
            parent[b] = a;
            tree[p.image1].push_back(e);
            tree[p.image2].push_back(e);
        }
        std::fill(out.component.begin(), out.component.end(), UINT32_MAX);
        std::fill(out.rotations.begin(), out.rotations.end(), mat3Identity());
        std::vector<uint8_t> comp_has_gravity(n, 0);
        std::vector<uint8_t> active_grav(ng, 0);
        for (uint32_t start = 0; start < n; start++) {
            if (tree[start].empty() || out.component[start] != UINT32_MAX) continue;
            std::queue<uint32_t> q;
            out.component[start] = start;
            q.push(start);
            while (!q.empty()) {
                const uint32_t u = q.front();
                q.pop();
                for (size_t e : tree[u]) {
                    const auto& p = db.pairs[e];
                    const bool forward = p.image1 == u;
                    const uint32_t v = forward ? p.image2 : p.image1;
                    if (out.component[v] != UINT32_MAX) continue;
                    out.rotations[v] = mul(forward ? views[e].pose.R : transpose(views[e].pose.R),
                                           out.rotations[u]);
                    out.component[v] = start;
                    q.push(v);
                }
            }
        }
        // Align each component's tree consensus to up_w; fail closed if spread exceeds gate.
        if (opt.gravity_weight > 0 && ng > 0) {
            std::vector<std::vector<size_t>> comp_grav(n);
            for (size_t k = 0; k < ng; k++) {
                if (!out.gravity_accepted[k]) continue;
                const uint32_t c = out.component[grav_items[k].image];
                if (c != UINT32_MAX) comp_grav[c].push_back(k);
            }
            for (uint32_t c = 0; c < n; c++) {
                if (comp_grav[c].empty()) continue;
                std::vector<Vec3> votes;
                votes.reserve(comp_grav[c].size());
                for (size_t k : comp_grav[c])
                    votes.push_back(mul(transpose(out.rotations[grav_items[k].image]),
                                        grav_items[k].up));
                Vec3 up_c;
                double spread = 0.0;
                const bool ok = rotation_average_detail::gravityConsensus(
                    votes, opt.gravity_max_error_radians, up_c, spread);
                if (!ok || (opt.gravity_max_spread_radians > 0 &&
                            spread > opt.gravity_max_spread_radians))
                    continue;
                comp_has_gravity[c] = 1;
                for (size_t k : comp_grav[c]) active_grav[k] = 1;
                const Mat3 R_align_T = transpose(rotation_average_detail::rotateVectorTo(up_c, up_w));
                for (uint32_t i = 0; i < n; i++)
                    if (out.component[i] == c) out.rotations[i] = mul(out.rotations[i], R_align_T);
            }
        }
        out.gravity_components = 0;
        for (uint32_t c = 0; c < n; c++) out.gravity_components += comp_has_gravity[c];
        std::vector<Vec3> rhs(n), step(n), residual(n), preconditioned(n), direction(n), product(n);
        std::vector<double> diagonal(n), grav_diag(n), unit_weight(views.size(), 1.0);
        std::vector<double> unit_grav_weight(ng, 1.0);
        std::vector<Mat3> candidate(n);
        auto projectPerp = [&](const Vec3& v) { return v - up_w * v.dot(up_w); };
        auto isolated = [&](uint32_t i) { return out.component[i] == UINT32_MAX; };
        auto projectNode = [&](uint32_t i, const Vec3& v) -> Vec3 {
            const uint32_t c = out.component[i];
            if (c == UINT32_MAX) return {};
            if (c == i) return comp_has_gravity[c] ? projectPerp(v) : Vec3{};
            return v;
        };
        auto applyDiagInv = [&](uint32_t i, const Vec3& v) -> Vec3 {
            const double a = diagonal[i] + opt.ridge_regularization;
            const double b = grav_diag[i];
            if (!(a > 0) || !(a + b > 0)) return {};
            const double vy = v.dot(up_w);
            const Vec3 vp = v - up_w * vy;
            return up_w * (vy / a) + vp * (1.0 / (a + b));
        };
        auto dot = [&](const std::vector<Vec3>& a, const std::vector<Vec3>& b) {
            double sum = 0;
            for (uint32_t i = 0; i < n; i++) sum += a[i].dot(b[i]);
            return sum;
        };
        enum class Stage { L1, GemanMcClure };
        auto objective = [&](const std::vector<Mat3>& rotations, Stage stage) {
            double value = 0;
            for (size_t e : order) {
                if (!out.accepted[e]) continue;
                const auto& pair = db.pairs[e];
                const Vec3 r = rotationToAngleAxis(mul(mul(transpose(rotations[pair.image2]),
                                                           views[e].pose.R), rotations[pair.image1]));
                const double squared = r.dot(r);
                if (stage == Stage::L1)
                    value += std::abs(r.x) + std::abs(r.y) + std::abs(r.z);
                else
                    value += squared / (squared + opt.irls_sigma_radians * opt.irls_sigma_radians);
            }
            for (size_t k = 0; k < ng; k++) {
                if (!active_grav[k]) continue;
                const auto& g = grav_items[k];
                double angle = 0.0;
                rotation_average_detail::gravityError(rotations[g.image], g.up, up_w, angle);
                if (stage == Stage::L1) {
                    value += g.l1_weight * angle;
                } else {
                    const double s2 = g.sigma * g.sigma;
                    const double a2 = angle * angle;
                    value += opt.gravity_weight * a2 / (a2 + s2);
                }
            }
            return value;
        };
        auto solveNormal = [&](const std::vector<Vec3>& target, const std::vector<double>& weights,
                               const std::vector<Vec3>& grav_target,
                               const std::vector<double>& grav_weights) {
            std::fill(rhs.begin(), rhs.end(), Vec3{});
            std::fill(diagonal.begin(), diagonal.end(), 0.0);
            std::fill(grav_diag.begin(), grav_diag.end(), 0.0);
            for (size_t e : order) {
                if (!out.accepted[e]) continue;
                const auto& p = db.pairs[e];
                const double w = weights[e];
                if (!(w > 0) || !std::isfinite(w)) return false;
                rhs[p.image1] = rhs[p.image1] - target[e] * w;
                rhs[p.image2] = rhs[p.image2] + target[e] * w;
                diagonal[p.image1] += w;
                diagonal[p.image2] += w;
            }
            for (size_t k = 0; k < ng; k++) {
                if (!active_grav[k]) continue;
                const uint32_t i = grav_items[k].image;
                const double w = grav_weights[k];
                if (!(w >= 0) || !std::isfinite(w)) return false;
                rhs[i] = rhs[i] + projectPerp(grav_target[k]) * w;
                grav_diag[i] += w;
            }
            std::fill(step.begin(), step.end(), Vec3{});
            for (uint32_t i = 0; i < n; i++) {
                const double a = diagonal[i] + opt.ridge_regularization;
                const double b = grav_diag[i];
                if (isolated(i)) {
                    residual[i] = preconditioned[i] = direction[i] = {};
                    continue;
                }
                if (!(a > 0) || !(a + b > 0) || !std::isfinite(a) || !std::isfinite(b)) return false;
                residual[i] = projectNode(i, rhs[i]);
                preconditioned[i] = projectNode(i, applyDiagInv(i, residual[i]));
                direction[i] = preconditioned[i];
            }
            double rz = dot(residual, preconditioned);
            const double initial = dot(residual, residual);
            if (initial == 0) return true;
            if (!(rz > 0) || !std::isfinite(rz) || !std::isfinite(initial)) return false;
            for (int cg = 0; cg < opt.cg_iterations; cg++) {
                if (cg % 32 == 0) cancel::check();
                std::fill(product.begin(), product.end(), Vec3{});
                for (size_t e : order) {
                    if (!out.accepted[e]) continue;
                    const auto& p = db.pairs[e];
                    const Vec3 v = (direction[p.image2] - direction[p.image1]) * weights[e];
                    product[p.image1] = product[p.image1] - v;
                    product[p.image2] = product[p.image2] + v;
                }
                for (uint32_t i = 0; i < n; i++) {
                    if (isolated(i)) {
                        product[i] = {};
                        continue;
                    }
                    Vec3 prod = product[i] + direction[i] * opt.ridge_regularization;
                    if (grav_diag[i] > 0) prod = prod + projectPerp(direction[i]) * grav_diag[i];
                    product[i] = projectNode(i, prod);
                }
                const double denom = dot(direction, product);
                if (!(denom > 0) || !std::isfinite(denom)) return false;
                const double alpha = rz / denom;
                for (uint32_t i = 0; i < n; i++) {
                    step[i] = step[i] + direction[i] * alpha;
                    residual[i] = residual[i] - product[i] * alpha;
                }
                if (dot(residual, residual) <= opt.cg_tolerance * opt.cg_tolerance * initial)
                    return true;
                for (uint32_t i = 0; i < n; i++) {
                    if (isolated(i)) {
                        preconditioned[i] = {};
                        continue;
                    }
                    preconditioned[i] = projectNode(i, applyDiagInv(i, residual[i]));
                }
                const double next = dot(residual, preconditioned);
                if (!(next > 0) || !std::isfinite(next)) return false;
                const double beta = next / rz;
                for (uint32_t i = 0; i < n; i++)
                    direction[i] = preconditioned[i] + direction[i] * beta;
                rz = next;
            }
            return std::isfinite(dot(residual, residual));
        };
        auto acceptStep = [&](Stage stage, bool& converged) {
            double sum = 0;
            size_t count = 0;
            for (uint32_t i = 0; i < n; i++)
                if (!isolated(i)) {
                    sum += step[i].norm();
                    count++;
                }
            const double mean = count ? sum / count : 0;
            const double tolerance = stage == Stage::L1 ? opt.l1_step_tolerance
                                                         : opt.irls_step_tolerance;
            if (mean < tolerance) {
                converged = true;
                return true;
            }
            const double before = objective(out.rotations, stage);
            for (double scale = 1; scale >= 1.0 / 1024; scale *= 0.5) {
                for (uint32_t i = 0; i < n; i++)
                    candidate[i] = mul(out.rotations[i], angleAxisToRotation(step[i] * scale));
                if (objective(candidate, stage) <= before + 1e-15 * std::max(1.0, before)) {
                    out.rotations.swap(candidate);
                    converged = mean * scale < tolerance;
                    return true;
                }
            }
            converged = true;
            return true;
        };
        auto solveL1 = [&]() {
            std::vector<Vec3> target(views.size()), z(views.size()), z_old(views.size()),
                dual(views.size());
            std::vector<Vec3> grav_target(ng), grav_z(ng), grav_z_old(ng), grav_dual(ng),
                grav_errors(ng);
            int admm_iterations = opt.l1_admm_initial_iterations;
            const int iterations = std::min(opt.max_iterations, opt.l1_iterations);
            for (int iter = 0; iter < iterations; iter++) {
                if (opt.progress) opt.progress(++progress_done, progress_total);
                cancel::check();
                std::fill(z.begin(), z.end(), Vec3{});
                std::fill(dual.begin(), dual.end(), Vec3{});
                std::fill(grav_z.begin(), grav_z.end(), Vec3{});
                std::fill(grav_dual.begin(), grav_dual.end(), Vec3{});
                std::vector<Vec3> errors(views.size());
                size_t constraint_dims = 0;
                for (size_t e : order) {
                    if (!out.accepted[e]) continue;
                    const auto& p = db.pairs[e];
                    errors[e] = rotationToAngleAxis(mul(mul(transpose(out.rotations[p.image2]),
                                                               views[e].pose.R), out.rotations[p.image1]));
                    constraint_dims += 3;
                }
                for (size_t k = 0; k < ng; k++) {
                    if (!active_grav[k]) continue;
                    double angle = 0.0;
                    grav_errors[k] = rotation_average_detail::gravityError(
                        out.rotations[grav_items[k].image], grav_items[k].up, up_w, angle);
                    constraint_dims += 2;
                }
                bool converged = false;
                for (int admm = 0; admm < admm_iterations; admm++) {
                    if (admm % 8 == 0) cancel::check();
                    for (size_t e : order)
                        if (out.accepted[e]) target[e] = errors[e] + z[e] - dual[e];
                    for (size_t k = 0; k < ng; k++)
                        if (active_grav[k])
                            grav_target[k] = grav_errors[k] + grav_z[k] - grav_dual[k];
                    if (!solveNormal(target, unit_weight, grav_target, unit_grav_weight))
                        return false;
                    std::swap(z, z_old);
                    std::swap(grav_z, grav_z_old);
                    double error_norm = 0, ax_norm = 0, z_norm = 0, primal_squared = 0;
                    std::fill(residual.begin(), residual.end(), Vec3{});
                    std::fill(product.begin(), product.end(), Vec3{});
                    for (size_t e : order) {
                        if (!out.accepted[e]) continue;
                        const auto& p = db.pairs[e];
                        const Vec3 ax = step[p.image2] - step[p.image1];
                        const Vec3 ax_hat = ax * opt.l1_admm_alpha +
                            (z_old[e] + errors[e]) * (1.0 - opt.l1_admm_alpha);
                        auto shrink = [&](double v) {
                            return std::copysign(std::max(0.0, std::abs(v) - 1.0 / opt.l1_admm_rho), v);
                        };
                        z[e] = {shrink(ax_hat.x - errors[e].x + dual[e].x),
                                shrink(ax_hat.y - errors[e].y + dual[e].y),
                                shrink(ax_hat.z - errors[e].z + dual[e].z)};
                        dual[e] = dual[e] + ax_hat - z[e] - errors[e];
                        const Vec3 primal = ax - z[e] - errors[e];
                        const Vec3 dual_step = (z[e] - z_old[e]) * opt.l1_admm_rho;
                        const Vec3 dual_value = dual[e] * opt.l1_admm_rho;
                        residual[p.image1] = residual[p.image1] - dual_step;
                        residual[p.image2] = residual[p.image2] + dual_step;
                        product[p.image1] = product[p.image1] - dual_value;
                        product[p.image2] = product[p.image2] + dual_value;
                        error_norm += errors[e].dot(errors[e]);
                        ax_norm += ax.dot(ax);
                        z_norm += z[e].dot(z[e]);
                        primal_squared += primal.dot(primal);
                    }
                    for (size_t k = 0; k < ng; k++) {
                        if (!active_grav[k]) continue;
                        const uint32_t i = grav_items[k].image;
                        const Vec3 ax = projectPerp(step[i]);
                        const Vec3 ax_hat = ax * opt.l1_admm_alpha +
                            (grav_z_old[k] + grav_errors[k]) * (1.0 - opt.l1_admm_alpha);
                        const Vec3 v = projectPerp(ax_hat - grav_errors[k] + grav_dual[k]);
                        const double vn = v.norm();
                        const double tau = grav_items[k].l1_weight / opt.l1_admm_rho;
                        grav_z[k] = vn > tau ? v * ((vn - tau) / vn) : Vec3{};
                        grav_dual[k] = grav_dual[k] + ax_hat - grav_z[k] - grav_errors[k];
                        const Vec3 primal = ax - grav_z[k] - grav_errors[k];
                        const Vec3 dual_step = (grav_z[k] - grav_z_old[k]) * opt.l1_admm_rho;
                        const Vec3 dual_value = grav_dual[k] * opt.l1_admm_rho;
                        residual[i] = residual[i] + dual_step;
                        product[i] = product[i] + dual_value;
                        error_norm += grav_errors[k].dot(grav_errors[k]);
                        ax_norm += ax.dot(ax);
                        z_norm += grav_z[k].dot(grav_z[k]);
                        primal_squared += primal.dot(primal);
                    }
                    const double primal_norm = std::sqrt(primal_squared);
                    const double dual_norm = std::sqrt(dot(residual, residual));
                    const double eps_primal = std::sqrt((double)constraint_dims) * opt.l1_admm_absolute_tolerance +
                        opt.l1_admm_relative_tolerance * std::max({std::sqrt(error_norm), std::sqrt(ax_norm), std::sqrt(z_norm)});
                    const double eps_dual = std::sqrt(3.0 * n) * opt.l1_admm_absolute_tolerance +
                        opt.l1_admm_relative_tolerance * std::sqrt(dot(product, product));
                    if (!std::isfinite(primal_norm) || !std::isfinite(dual_norm) ||
                        !std::isfinite(eps_primal) || !std::isfinite(eps_dual)) return false;
                    if (primal_norm <= eps_primal && dual_norm <= eps_dual) {
                        converged = true;
                        break;
                    }
                }
                if (!converged && admm_iterations < opt.l1_admm_max_iterations)
                    admm_iterations = std::min(2 * admm_iterations, opt.l1_admm_max_iterations);
                bool done = false;
                if (!acceptStep(Stage::L1, done)) return false;
                if (done) return true;
            }
            return true;
        };
        auto solveIrls = [&]() {
            std::vector<Vec3> target(views.size()), grav_target(ng);
            std::vector<double> weights(views.size()), grav_weights(ng);
            const int iterations = std::min(opt.max_iterations, opt.irls_iterations);
            for (int iter = 0; iter < iterations; iter++) {
                if (opt.progress) opt.progress(++progress_done, progress_total);
                cancel::check();
                for (size_t e : order) {
                    if (!out.accepted[e]) continue;
                    const auto& p = db.pairs[e];
                    target[e] = rotationToAngleAxis(mul(mul(transpose(out.rotations[p.image2]),
                                                               views[e].pose.R), out.rotations[p.image1]));
                    const double squared = target[e].dot(target[e]);
                    const double denom = squared + opt.irls_sigma_radians * opt.irls_sigma_radians;
                    weights[e] = opt.irls_sigma_radians * opt.irls_sigma_radians / (denom * denom);
                }
                for (size_t k = 0; k < ng; k++) {
                    if (!active_grav[k]) continue;
                    const auto& g = grav_items[k];
                    double angle = 0.0;
                    grav_target[k] = rotation_average_detail::gravityError(
                        out.rotations[g.image], g.up, up_w, angle);
                    const double s2 = g.sigma * g.sigma;
                    const double denom = angle * angle + s2;
                    grav_weights[k] = opt.gravity_weight * s2 / (denom * denom);
                }
                bool done = false;
                if (!solveNormal(target, weights, grav_target, grav_weights) ||
                    !acceptStep(Stage::GemanMcClure, done)) return false;
                if (done) return true;
            }
            return true;
        };
        const bool l1_converged = solveL1();
        const bool irls_converged = solveIrls();
        return std::make_pair(l1_converged && irls_converged, active_grav);
    };
    const auto first = solve();
    bool removed = false;
    for (size_t e : order) {
        const auto& p = db.pairs[e];
        const Mat3 predicted = mul(out.rotations[p.image2], transpose(out.rotations[p.image1]));
        const double error = rotationToAngleAxis(mul(predicted, transpose(views[e].pose.R))).norm();
        if (error > opt.max_error_radians) {
            out.accepted[e] = 0;
            removed = true;
        }
    }
    for (size_t k = 0; k < ng; k++) {
        if (!first.second[k]) continue;
        double angle = 0.0;
        rotation_average_detail::gravityError(out.rotations[grav_items[k].image],
                                              grav_items[k].up, up_w, angle);
        if (angle > opt.gravity_max_error_radians) {
            out.gravity_accepted[k] = 0;
            removed = true;
        }
    }
    if (removed) {
        const auto second = solve();
        out.converged = second.first;
        out.gravity_accepted = second.second;
    } else {
        out.converged = first.first;
        out.gravity_accepted = first.second;
    }
    return out;
}

inline RotationAverageResult averageRigViewRotations(const MatchesDatabase& db,
                                                      const std::vector<RelativeViewEdge>& views,
                                                      const RigTable* rigs,
                                                      const RotationAverageOptions& opt = {}) {
    if (!rigs || rigs->empty()) return averageViewRotations(db, views, opt);
    if (views.size() != db.pairs.size() || db.images.size() >= UINT32_MAX)
        throw std::invalid_argument("rotation averaging: invalid inputs");
    const size_t n = db.images.size();
    const FixedRigFrames layout = fixedRigFrames(n, rigs);
    const auto& frame = layout.frame;
    MatchesDatabase frames;
    frames.images.resize(n);
    frames.pairs.resize(db.pairs.size());
    std::vector<RelativeViewEdge> frame_views(views.size());
    for (size_t i = 0; i < views.size(); i++) {
        const auto& pair = db.pairs[i];
        if (views[i].status != RelativeViewStatus::Accepted) continue;
        if (pair.image1 >= n || pair.image2 >= n || pair.image1 == pair.image2)
            throw std::invalid_argument("rotation averaging: invalid accepted pair");
        const uint32_t a = pair.image1, b = pair.image2;
        frames.pairs[i].image1 = frame[a];
        frames.pairs[i].image2 = frame[b];
        if (frame[a] == frame[b]) continue;
        frame_views[i].status = RelativeViewStatus::Accepted;
        frame_views[i].inliers = views[i].inliers;
        frame_views[i].pose.R = mul(mul(transpose(layout.sensor_from_rig[b].R), views[i].pose.R),
                                   layout.sensor_from_rig[a].R);
    }
    RotationAverageOptions frame_opt = opt;
    std::vector<RotationGravityPrior> frame_gravity;
    if (opt.gravity && !opt.gravity->empty()) {
        frame_gravity.reserve(opt.gravity->size());
        for (const RotationGravityPrior& g : *opt.gravity) {
            if (g.image >= n || !rotation_average_detail::finiteVec3(g.up) ||
                !(g.up.norm() > 1e-12) || !(g.sigma > 0) || !std::isfinite(g.sigma))
                throw std::invalid_argument("rotation averaging: invalid gravity prior");
            frame_gravity.push_back(
                {frame[g.image], mul(transpose(layout.sensor_from_rig[g.image].R), g.up), g.sigma});
        }
        frame_opt.gravity = &frame_gravity;
    }
    RotationAverageResult out = averageViewRotations(frames, frame_views, frame_opt);
    const auto frame_rotations = out.rotations;
    const auto frame_components = out.component;
    for (uint32_t image = 0; image < n; image++) {
        out.rotations[image] = mul(layout.sensor_from_rig[image].R, frame_rotations[frame[image]]);
        out.component[image] = frame_components[frame[image]];
    }
    for (size_t i = 0; i < views.size(); i++) {
        if (views[i].status != RelativeViewStatus::Accepted) continue;
        const uint32_t a = db.pairs[i].image1, b = db.pairs[i].image2;
        if (frame[a] != frame[b] || out.component[a] == UINT32_MAX) continue;
        const Mat3 expected = mul(layout.sensor_from_rig[b].R, transpose(layout.sensor_from_rig[a].R));
        out.accepted[i] = rotationToAngleAxis(mul(expected, transpose(views[i].pose.R))).norm()
                          <= opt.max_error_radians;
    }
    return out;
}

}  // namespace sfm
