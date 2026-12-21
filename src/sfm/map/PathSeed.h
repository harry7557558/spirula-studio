// Models started from the paths a source followed (PriorSource::stretches,
// a camera track's): each stretch seeded from its own poses, or map by map
// where that does not stand; stretches laid beside one another where points
// both triangulated say how, and what lies together solved again as one
// path. Every mapper and every bottom-up atom starts here; what no stretch
// covers is theirs to add. docs/notes/slam-pass.md, "Stretches as units".
#pragma once

#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <set>
#include <utility>
#include <vector>

#include "i18n/TimeFormat.h"
#include "i18n/catalog/Sfm.h"
#include "sfm/core/Log.h"
#include "sfm/core/PriorSource.h"
#include "sfm/map/Mapper.h"
#include "sfm/map/ModelOps.h"

namespace sfm {

struct PathSeedOptions {
    ManagerOptions manager;       // the consistency split's bars
    bool verbose = true;
    size_t min_frames = 8;        // a stretch of fewer kept frames is left to growth
    size_t min_model = 30;        // ... and so is a model of fewer images laid beside nothing
    size_t link_matches = 200;    // matched features that make two stretches worth laying together
    size_t join_points = 40;      // shared points a stretch is laid beside another on
    // How far through the seeding, 0 to 1, and each image a seed placed.
    std::function<void(double)> progress;
    std::function<void(uint32_t)> placed;
};

struct PathSeedStats {
    size_t stretches = 0, seeded = 0, refused = 0;
    size_t by_map = 0;            // stretches seeded map by map
    size_t joined = 0;            // units laid beside another
    size_t lots = 0;              // ... and the models that made
    size_t models = 0;
};

namespace pathseed {

// Steps a map begun again may lie from where the last left the camera: two
// blind seconds are a dozen kept frames at most.
constexpr double kJoinSteps = 15;
constexpr size_t kAbout = 20;   // images either side of a passage that say how its two sides lie

inline double nowSecs() {
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}

inline Mapper::SeedDrift seedDrift(const PathDrift& d) {
    Mapper::SeedDrift out;
    out.step = d.step;
    out.rate = d.rate;
    out.up_step = d.up_step;
    out.up_rate = d.up_rate;
    out.turn_deg = d.turn_deg;
    out.step_rot = d.step_rot;
    out.scale_step = d.scale_step;
    return out;
}

// A stretch, one of its maps (`map` >= 0) or a sound part of either, as a
// model of its own. `sure`: it stood every test a model alone has to.
struct Unit {
    size_t stretch = 0;
    int map = -1;
    bool sure = false;
    Reconstruction model;
};

using Poses = std::vector<std::pair<uint32_t, Pose>>;

// A stretch's poses, or one map's; `maps` gets each one's map.
inline Poses posesOf(const FollowedStretch& s, int map, std::vector<int>* maps = nullptr) {
    Poses out;
    for (size_t k = 0; k < s.poses.size(); k++) {
        const int m = k < s.map.size() ? s.map[k] : 0;
        if (map >= 0 && m != map) continue;
        out.push_back(s.poses[k]);
        if (maps) maps->push_back(m);
    }
    return out;
}

// Kept frames among poses: a rig's lenses are one.
inline size_t frameCount(const Mapper& mapper, const Poses& poses) {
    std::set<std::pair<int64_t, int64_t>> frames;
    for (const auto& p : poses) {
        const RigSlot sl = mapper.rigs() ? mapper.rigs()->slot(p.first) : RigSlot{};
        frames.insert(sl.valid() ? std::make_pair((int64_t)sl.rig, (int64_t)sl.frame)
                                 : std::make_pair((int64_t)-1, (int64_t)p.first));
    }
    return frames.size();
}

// Whether poses are worth a model of their own. Those that are not firm
// must have gone somewhere: turned on the spot, a path's size against the
// scene's is not in the pictures, and a seed's came out a fifth of it off.
inline bool seedable(const Mapper& mapper, const FollowedStretch& s, const Poses& poses,
                     const PathSeedOptions& opt) {
    if (poses.empty() || frameCount(mapper, poses) < opt.min_frames) return false;
    if (s.firm) return true;
    Vec3 lo{1e300, 1e300, 1e300}, hi{-1e300, -1e300, -1e300};
    for (const auto& p : poses) {
        const Vec3 c = cameraCenter(p.second);
        lo = {std::min(lo.x, c.x), std::min(lo.y, c.y), std::min(lo.z, c.z)};
        hi = {std::max(hi.x, c.x), std::max(hi.y, c.y), std::max(hi.z, c.z)};
    }
    return s.depth > 0 && (hi - lo).norm() >= 0.5 * s.depth;
}

// A path that wanders, where a map began again: the step in is as free as
// a few ordinary ones, and its scale anybody's.
inline void markJoins(const Poses& poses, const std::vector<int>& maps, Mapper::SeedDrift& drift) {
    std::vector<double> steps;
    for (size_t i = 1; i < poses.size(); i++) {
        if (maps[i] != maps[i - 1]) drift.joins.insert(poses[i].first);
        else steps.push_back((cameraCenter(poses[i].second) - cameraCenter(poses[i - 1].second)).norm());
    }
    if (steps.empty()) return;
    std::nth_element(steps.begin(), steps.begin() + (std::ptrdiff_t)(steps.size() / 2), steps.end());
    drift.join_pos = 5.0 * steps[steps.size() / 2];
}

// Poses that are not firm are believed as far as the pictures bear them
// out: most images kept, cut where their own pairs do not hold. `sure`:
// and no place held twice, unless look-alikes are expected (`in_order`).
inline std::vector<Reconstruction> soundParts(Mapper& mapper, Reconstruction m, size_t placed,
                                              const PathSeedOptions& opt, bool in_order, bool& sure) {
    std::vector<Reconstruction> out;
    sure = false;
    if (m.numRegistered() < 2 || m.points3D.empty() || m.numRegistered() * 2 < placed) return out;
    sure = in_order || mapper.seedLoops().open * 10 <= (size_t)m.numRegistered();
    const ManagerOptions& mo = opt.manager;
    Mapper::SplitStats ss;
    std::vector<Reconstruction> parts = mapper.splitInconsistent(
        m, mo.merge.max_reproj_error, mo.seam_min_pair_fraction, mo.split_min_matches, mo.split_min_group, &ss);
    size_t kept = 0;
    for (const Reconstruction& p : parts) kept += p.numRegistered();
    const bool sound = ss.groups <= 1 || kept * 2 >= placed;
    if (opt.verbose && ss.groups > 1)
        slog::diag(slog::Tag::Map, "[track] %zu of %zu pairs inside the seeded model hold, in %zu groups: "
                   "%zu part(s) of %zu image(s) %s", ss.pairs_agree, ss.pairs_tested, ss.groups, parts.size(),
                   kept, sound ? "kept" : "would be");
    if (!sound) return out;
    if (parts.size() > 1) return parts;
    out.push_back(std::move(m));
    return out;
}

// Firm models of one place are laid beside the largest (Mapper::alignLevel)
// and built again as one: two walks through the same floors agree nowhere
// to a pixel, so no rigid merge takes them; their loops close across.
inline void joinLevel(Mapper& mapper, const std::vector<FollowedStretch>& stretches,
                      std::vector<Unit>& units, const PathSeedOptions& opt, PathSeedStats& st) {
    if (units.size() < 2) return;
    std::vector<size_t> order(units.size());
    for (size_t i = 0; i < order.size(); i++) order[i] = i;
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        return units[a].model.numRegistered() > units[b].model.numRegistered();
    });
    std::vector<int> joined(units.size(), 0);
    std::vector<Sim3> into(units.size());   // each joined model's world onto the largest's
    joined[order[0]] = 1;
    for (bool grew = true; grew;) {
        grew = false;
        for (size_t m : order) {
            if (joined[m]) continue;
            for (size_t r : order) {
                if (!joined[r]) continue;
                const LevelAlign a = mapper.alignLevel(units[r].model, units[m].model, 2.0);
                const bool taken = a.taken();
                if (opt.verbose && a.points)
                    slog::diag(slog::Tag::Map, "[track] chunk %zu beside chunk %zu: %zu of %zu shared points "
                               "agree on one placement to 2 m, %zu on its best rival (%.1f m over, "
                               "%.1f m up, turned %.0f deg)%s",
                               units[m].stretch + 1, units[r].stretch + 1, a.agree, a.points, a.rival,
                               std::hypot(a.rival_off.x, a.rival_off.y), a.rival_off.z,
                               a.rival_turn * 180.0 / M_PI, taken ? "" : " -- not joined");
                if (!taken) continue;
                into[m] = composeSim3(into[r], a.T);
                joined[m] = 1;
                grew = true;
                break;
            }
        }
    }
    if (std::count(joined.begin(), joined.end(), 1) < 2) return;
    Poses poses;
    Mapper::SeedDrift drift = seedDrift(stretches[units[order[0]].stretch].drift);
    for (size_t m : order) {
        if (!joined[m]) continue;
        bool first = true;
        for (const auto& p : stretches[units[m].stretch].poses) {
            auto it = units[m].model.images.find(p.first);
            if (it == units[m].model.images.end() || !it->second.registered) continue;
            if (first && !poses.empty()) drift.joins.insert(p.first);
            first = false;
            poses.push_back({p.first, transformPose(into[m], it->second.pose)});
        }
    }
    const double t0 = nowSecs();
    Reconstruction one = mapper.seedFromPoses(poses, drift);
    if (opt.verbose)
        slog::diag(slog::Tag::Map, "[track] %d chunks joined into one model: %u of %zu images, %zu points, %s",
                   (int)std::count(joined.begin(), joined.end(), 1), one.numRegistered(), poses.size(),
                   one.points3D.size(), spirula::i18n::format_duration(nowSecs() - t0).c_str());
    if (one.numRegistered() < 2 || one.points3D.empty()) return;
    mapper.recordCameras(one);
    st.joined += (size_t)std::count(joined.begin(), joined.end(), 1) - 1;
    st.lots++;
    std::vector<Unit> out;
    out.push_back({units[order[0]].stretch, -1, true, std::move(one)});
    for (size_t i = 0; i < units.size(); i++)
        if (!joined[i]) out.push_back(std::move(units[i]));
    units.swap(out);
}

// Units with no scale between them: each laid beside one already placed by
// the similarity their shared points agree on, as an image is registered
// against a model, and merged into it under the ordinary merge's tests.
inline std::vector<Reconstruction> joinBeside(Mapper& mapper, const std::vector<FollowedStretch>& stretches,
                                              std::vector<Unit>& units, const PathSeedOptions& opt,
                                              PathSeedStats& st, const std::function<void(double)>& tell) {
    std::vector<Reconstruction> out;
    const size_t n = units.size();
    if (n == 0) return out;
    std::vector<Reconstruction> models;
    // What each unit placed, before any of them is merged into another.
    std::vector<std::vector<uint8_t>> has(n);
    std::vector<size_t> held(n, 0);
    for (size_t u = 0; u < n; u++) {
        has[u].assign(mapper.cameraIds().size(), 0);
        for (const auto& kv : units[u].model.images)
            if (kv.second.registered && kv.first < has[u].size()) has[u][kv.first] = 1, held[u]++;
        models.push_back(std::move(units[u].model));
    }
    auto strideOf = [&](size_t u) -> const FollowedStretch& { return stretches[units[u].stretch]; };
    // Where a stretch passes from one unit's images straight to another's:
    // the two images either side, or none.
    auto passage = [&](size_t a, size_t b, uint32_t& ia, uint32_t& ib) {
        if (units[a].stretch != units[b].stretch) return false;
        int last = -1;   // 0: a's, 1: b's
        uint32_t last_img = 0;
        for (const auto& p : strideOf(a).poses) {
            if (!has[a][p.first] && !has[b][p.first]) continue;
            const int now = has[a][p.first] ? 0 : 1;
            if (last >= 0 && now != last) {
                ia = now == 0 ? p.first : last_img;
                ib = now == 0 ? last_img : p.first;
                return true;
            }
            last = now;
            last_img = p.first;
        }
        return false;
    };
    // Where somebody said the frames are in order, look-alikes are expected:
    // only units the path passes between are laid together there.
    const SequenceTable* seqs = mapper.sequences();
    auto ordered = [&](size_t u) {
        return seqs && !seqs->empty() && seqs->has(strideOf(u).poses.front().first);
    };
    // The usual step between a unit's images, in the model that holds them.
    auto stepOf = [&](size_t u, const Reconstruction& in) {
        std::vector<double> steps;
        const Image* prev = nullptr;
        for (const auto& p : strideOf(u).poses) {
            auto it = in.images.find(p.first);
            if (!has[u][p.first] || it == in.images.end() || !it->second.registered) continue;
            if (prev) steps.push_back((cameraCenter(it->second.pose) - cameraCenter(prev->pose)).norm());
            prev = &it->second;
        }
        if (steps.empty()) return 0.0;
        std::nth_element(steps.begin(), steps.begin() + (std::ptrdiff_t)(steps.size() / 2), steps.end());
        return steps[steps.size() / 2];
    };
    std::vector<Mapper::StructureLink> links = mapper.structureLinks(models, opt.link_matches);
    std::vector<char> near_link(links.size());
    for (size_t k = 0; k < links.size(); k++) {
        uint32_t ia, ib;
        near_link[k] = passage(links[k].a, links[k].b, ia, ib) ? 1 : 0;
    }
    std::vector<size_t> by(links.size());
    for (size_t k = 0; k < by.size(); k++) by[k] = k;
    std::stable_sort(by.begin(), by.end(), [&](size_t x, size_t y) { return near_link[x] > near_link[y]; });
    std::vector<Mapper::StructureLink> sorted;
    for (size_t k : by) sorted.push_back(links[k]);
    links.swap(sorted);

    MergeOptions mo = opt.manager.merge;
    mo.verbose = false;
    MergeSession session(std::move(models), mo);
    std::vector<char> tried(links.size(), 0);
    std::vector<int> lot(n, -1);
    std::vector<size_t> roots;
    size_t total = 0, done = 0;
    for (size_t u = 0; u < n; u++) total += held[u];
    for (;;) {
        size_t root = n;
        for (size_t u = 0; u < n; u++)
            if (lot[u] < 0 && (root == n || held[u] > held[root])) root = u;
        if (root == n) break;
        const int g = (int)roots.size();
        lot[root] = g;
        done += held[root];
        for (bool grew = true; grew;) {
            grew = false;
            for (size_t k = 0; k < links.size() && !grew; k++) {
                const Mapper::StructureLink& l = links[k];
                if (tried[k] || (lot[l.a] == g) == (lot[l.b] == g)) continue;
                const size_t dst = lot[l.a] == g ? l.a : l.b, src = lot[l.a] == g ? l.b : l.a;
                if (lot[src] >= 0) continue;
                tried[k] = 1;
                uint32_t at_dst = 0, at_src = 0;
                const bool next = passage(dst, src, at_dst, at_src);
                const bool in_order = ordered(dst) && ordered(src);
                if (in_order && !next) continue;
                // Look-alikes expected, only what was seen about the passage
                // lays the two together: 36 of 6000 agreed over all they share.
                std::vector<uint8_t> about;
                if (in_order) {
                    about.assign(mapper.cameraIds().size(), 0);
                    const Poses& all = strideOf(dst).poses;
                    for (size_t i = 0; i < all.size(); i++) {
                        if (all[i].first != at_dst && all[i].first != at_src) continue;
                        for (size_t j = i > kAbout ? i - kAbout : 0; j < all.size() && j <= i + kAbout; j++)
                            about[all[j].first] = 1;
                    }
                }
                const Reconstruction& whole = session.model(root);
                const AlignmentResult al =
                    mapper.alignByStructure(whole, session.model(src), mo, 6000, in_order ? &about : nullptr);
                bool taken = al.success && al.inliers >= opt.join_points;
                // The path went on where it left off: laid a long way from
                // there, a unit is beside the look-alike of where it was.
                double apart = 0;
                if (taken && next && in_order) {
                    const Vec3 from = cameraCenter(whole.images.at(at_dst).pose);
                    const Vec3 to =
                        transformPoint(al.transform, cameraCenter(session.model(src).images.at(at_src).pose));
                    const double step =
                        std::max(stepOf(dst, whole), al.transform.scale * stepOf(src, session.model(src)));
                    apart = step > 0 ? (to - from).norm() / step : 0;
                    taken = apart <= kJoinSteps;
                }
                std::string why = taken || al.success ? "" : ": " + al.reason;
                if (taken) {
                    const MergeAttempt m = session.tryMerge(root, src, al);
                    taken = m.merged;
                    if (!taken) why = ": " + m.reason;
                }
                if (opt.verbose)
                    slog::diag(slog::Tag::Map, "[track] unit %zu beside unit %zu (%zu matched features%s): "
                               "%zu of %zu shared points agree, %.2f px, %.0f steps apart%s%s", src + 1, dst + 1,
                               l.matches, next ? ", next on the path" : "", al.inliers, al.structure_pairs,
                               al.mean_error, apart, taken ? "" : " -- not laid beside it", why.c_str());
                if (!taken) continue;
                lot[src] = g;
                done += held[src];
                tell((double)done / (double)std::max<size_t>(1, total));
                grew = true;
            }
        }
        roots.push_back(root);
    }
    for (size_t g = 0; g < roots.size(); g++) {
        const size_t root = roots[g];
        size_t in = 0;
        for (size_t u = 0; u < n; u++) in += lot[u] == (int)g ? 1 : 0;
        Reconstruction m = std::move(session.modelMut(root));
        if (in < 2) {
            // Solved loose alone (Mapper::seedFromPoses): once at the tolerance.
            if (units[root].sure && m.numRegistered() >= opt.min_model) {
                out.push_back(mapper.refine(m, /*coarse=*/true));
            } else if (m.numRegistered() >= opt.min_model) {
                // Sound pair by pair, and holding places twice: said, not dropped unsaid.
                st.refused++;
                if (opt.verbose)
                    slog::out(slog::Tag::Map, spirula::i18n::msg::sfm::track_seed_refused,
                              {(long long)(units[root].stretch + 1)});
            }
            continue;
        }
        // Merged, the lot is refined once and asked what any seed is.
        const double t0 = nowSecs();
        const size_t placed = m.numRegistered();
        m = mapper.refine(m, /*coarse=*/true);
        std::vector<Reconstruction> parts = soundParts(mapper, std::move(m), placed, opt, true, units[root].sure);
        if (opt.verbose)
            slog::diag(slog::Tag::Map, "[track] %zu units laid together: %zu images, %zu sound part(s), %s", in,
                       placed, parts.size(), spirula::i18n::format_duration(nowSecs() - t0).c_str());
        if (!parts.empty()) st.joined += in - 1, st.lots++;
        for (Reconstruction& p : parts) {
            mapper.recordCameras(p);
            out.push_back(std::move(p));
        }
    }
    return out;
}

}  // namespace pathseed

// `total` images in the capture: what the progress is a share of.
inline std::vector<Reconstruction> seedFollowedPaths(Mapper& mapper, const PriorSource& source, size_t total,
                                                     const PathSeedOptions& opt, PathSeedStats* stats = nullptr) {
    using namespace pathseed;
    PathSeedStats st;
    const std::vector<FollowedStretch> stretches = source.stretches();
    st.stretches = stretches.size();
    // Largest first: a model publishes its lens, and the next starts from it.
    std::vector<size_t> order;
    size_t images = 0;
    for (size_t i = 0; i < stretches.size(); i++)
        if (seedable(mapper, stretches[i], stretches[i].poses, opt)) {
            order.push_back(i);
            images += stretches[i].poses.size();
        }
    std::vector<Reconstruction> out;
    if (order.empty()) {
        if (stats) *stats = st;
        return out;
    }
    std::stable_sort(order.begin(), order.end(),
                     [&](size_t a, size_t b) { return stretches[a].poses.size() > stretches[b].poses.size(); });
    // Each stretch alone is two thirds of the work; laying them together the rest.
    const double share = total ? std::min(1.0, (double)images / (double)total) : 1.0;
    auto tell = [&](double done) {
        if (opt.progress) opt.progress(share * std::min(1.0, std::max(0.0, done)));
    };
    struct Unhook {
        Mapper& m;
        ~Unhook() { m.onSeedProgress(nullptr); }
    } unhook{mapper};
    std::vector<Unit> firm, loose;
    size_t seeded = 0;
    auto seedOne = [&](size_t i, int map, const Poses& poses, const std::vector<int>& maps, size_t weigh) {
        const FollowedStretch& s = stretches[i];
        const double t0 = nowSecs();
        Mapper::SeedDrift drift = seedDrift(s.drift);
        if (!s.firm) markJoins(poses, maps, drift);
        mapper.onSeedProgress([&](double part) {
            tell(0.65 * ((double)seeded + part * (double)weigh) / (double)images);
        });
        Reconstruction m = mapper.seedFromPoses(poses, drift);
        if (opt.verbose) {
            slog::out(slog::Tag::Map, spirula::i18n::msg::sfm::track_seeded,
                      {(long long)(i + 1), (long long)m.numRegistered(), (long long)poses.size(),
                       (long long)m.points3D.size(), spirula::i18n::format_duration(nowSecs() - t0)});
            if (!s.firm)
                slog::diag(slog::Tag::Map, "[track] chunk %zu%s seeded from a path whose scale wanders: %zu join(s), "
                           "%zu loop tie(s) closed, %zu left open%s", i + 1, map >= 0 ? ", one map of it," : "",
                           drift.joins.size(), mapper.seedLoops().closed, mapper.seedLoops().open,
                           mapper.seedLoops().undone ? ", a pass undone" : "");
        }
        return m;
    };
    for (size_t i : order) {
        const FollowedStretch& s = stretches[i];
        std::vector<int> maps;
        const Poses poses = posesOf(s, -1, &maps);
        Reconstruction m = seedOne(i, -1, poses, maps, s.firm ? poses.size() : poses.size() / 2);
        if (opt.placed)
            for (const auto& p : poses) opt.placed(p.first);
        if (s.firm) {
            seeded += poses.size();
            if (m.numRegistered() < 2 || m.points3D.empty()) continue;
            mapper.recordCameras(m);
            firm.push_back({i, -1, true, std::move(m)});
            st.seeded++;
            continue;
        }
        seeded += poses.size() / 2;
        const SequenceTable* seqs = mapper.sequences();
        const bool in_order = seqs && !seqs->empty() && seqs->has(poses.front().first);
        bool sure = false;
        std::vector<Reconstruction> parts = soundParts(mapper, std::move(m), poses.size(), opt, in_order, sure);
        std::set<int> distinct(maps.begin(), maps.end());
        if ((parts.empty() || !sure) && distinct.size() > 1) {
            // Its joins were guesses the matches do not bear out: each map
            // alone, then, to be laid beside the others on what they share.
            if (opt.verbose)
                slog::diag(slog::Tag::Map, "[track] chunk %zu does not stand as one path: its %zu maps are seeded apart",
                           i + 1, distinct.size());
            st.by_map++;
            for (int map : distinct) {
                std::vector<int> own;
                const Poses part = posesOf(s, map, &own);
                if (!seedable(mapper, s, part, opt)) continue;
                Reconstruction pm = seedOne(i, map, part, own, 0);
                bool ok = false;
                for (Reconstruction& p : soundParts(mapper, std::move(pm), part.size(), opt, in_order, ok)) {
                    mapper.recordCameras(p);
                    loose.push_back({i, map, ok, std::move(p)});
                }
            }
            seeded += poses.size() - poses.size() / 2;
            continue;
        }
        seeded += poses.size() - poses.size() / 2;
        if (parts.empty()) {
            st.refused++;
            if (opt.verbose) slog::out(slog::Tag::Map, spirula::i18n::msg::sfm::track_seed_refused, {(long long)(i + 1)});
            continue;
        }
        if (parts.size() > 1 && opt.verbose)
            slog::out(slog::Tag::Map, spirula::i18n::msg::sfm::track_seed_parts,
                      {(long long)(i + 1), (long long)parts.size()});
        st.seeded++;
        for (Reconstruction& p : parts) {
            mapper.recordCameras(p);
            loose.push_back({i, -1, sure, std::move(p)});
        }
    }
    joinLevel(mapper, stretches, firm, opt, st);
    for (Unit& u : firm) out.push_back(std::move(u.model));
    size_t loose_images = 0;
    for (const Unit& u : loose) loose_images += u.model.numRegistered();
    std::vector<Reconstruction> beside = joinBeside(mapper, stretches, loose, opt, st, [&](double done) {
        tell(0.65 + 0.35 * (loose_images ? done / (double)loose_images : 1.0));
    });
    tell(1.0);
    // Where frames were declared in order, look-alikes are expected, and a
    // merge of two models is judged on pairs four in five of which are of
    // those: 61 refused. Only the largest starts; the rest is grown into.
    const SequenceTable* seqs = mapper.sequences();
    auto inOrder = [&](const Reconstruction& m) {
        if (!seqs || seqs->empty()) return false;
        for (const auto& kv : m.images)
            if (kv.second.registered) return seqs->has(kv.first);
        return false;
    };
    size_t best = beside.size();
    for (size_t i = 0; i < beside.size(); i++)
        if (inOrder(beside[i]) && (best == beside.size() || beside[i].numRegistered() > beside[best].numRegistered()))
            best = i;
    for (size_t i = 0; i < beside.size(); i++)
        if (i == best || !inOrder(beside[i])) out.push_back(std::move(beside[i]));
    st.models = out.size();
    if (stats) *stats = st;
    return out;
}

// What no stretch covers is first grown into from the seeded models, largest
// first; only the rest seeds models of its own. Seeded first, a phone clip
// beside a 360 walk made twelve models to join.
inline std::vector<Reconstruction> growSeeded(Mapper& mapper, std::vector<Reconstruction> start, bool verbose) {
    std::vector<size_t> order(start.size());
    for (size_t i = 0; i < order.size(); i++) order[i] = i;
    std::sort(order.begin(), order.end(),
              [&](size_t a, size_t b) { return start[a].numRegistered() > start[b].numRegistered(); });
    for (size_t i : order) {
        std::vector<const Reconstruction*> others;
        for (size_t j = 0; j < start.size(); j++)
            if (j != i) others.push_back(&start[j]);
        Mapper::GrowStats gs;
        Reconstruction grown = mapper.continueFrom(start[i], &gs, others);
        if (!gs.registered) continue;
        if (verbose)
            slog::diag(slog::Tag::Map, "[map] seeded model %zu grew from %u to %u image(s)", i + 1,
                       (unsigned)gs.before, (unsigned)gs.after);
        start[i] = std::move(grown);
        mapper.recordCameras(start[i]);
    }
    mapper.claimAll(start);
    mapper.seedFurtherModels(start);
    return start;
}

}  // namespace sfm
