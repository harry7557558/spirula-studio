#include <cstdio>
#include <stdexcept>
#include <vector>

#include "sfm/map/GlobalTracks.h"
#include "sfm/tests/TestMain.h"

using namespace sfm;

static int testGlobalTracks(int, char**) {
    MatchesDatabase db;
    db.images.resize(3);
    std::vector<FeatureSet> features(3);
    for (FeatureSet& f : features) {
        f.keypoints.resize(5);
        for (size_t i = 0; i < f.keypoints.size(); i++) f.keypoints[i].x = (float)i * 20;
    }
    db.pairs.push_back({0, 1, (int)TwoViewConfig::Uncalibrated,
                        {{0, 0}, {1, 1}, {2, 2}, {3, 3}, {4, 4}}});
    db.pairs.push_back({1, 2, (int)TwoViewConfig::Uncalibrated,
                        {{0, 0}, {1, 1}, {2, 2}, {3, 3}, {4, 4}}});
    db.pairs.push_back({0, 2, (int)TwoViewConfig::Uncalibrated, {{1, 0}}});
    std::vector<RelativeViewEdge> edges(3);
    for (RelativeViewEdge& e : edges) {
        e.status = RelativeViewStatus::Accepted;
        e.inliers = 100;
    }
    edges[2].inliers = 1;
    edges[0].match_mask = {0b11011};
    edges[1].match_mask = {0b10111};
    edges[2].match_mask = {1};

    const GlobalTracks tracks = buildGlobalTracks(db, features, edges);
    int failures = 0;
    auto check = [&](bool ok, const char* name) {
        std::printf("%s: %s\n", name, ok ? "PASS" : "FAIL");
        failures += !ok;
    };
    check(tracks.size() == 5 && tracks.conflicting == 1 && tracks.observations.size() == 13,
          "connected tracks and conflicts");
    bool has_three_view = false, has_split_zero = false, has_split_one = false;
    bool has_short_12 = false, has_short_01 = false;
    for (size_t t = 0; t < tracks.size(); t++) {
        const size_t begin = tracks.offsets[t], end = tracks.offsets[t + 1];
        if (end - begin == 3) {
            bool zero = true, one = true, four = true;
            for (size_t i = begin; i < end; i++) {
                const bool img_ok = tracks.observations[i].image_id == i - begin;
                four = four && img_ok && tracks.observations[i].point2D_idx == 4;
                zero = zero && img_ok && tracks.observations[i].point2D_idx == 0;
                one = one && img_ok && tracks.observations[i].point2D_idx == 1;
            }
            has_three_view = has_three_view || four;
            has_split_zero = has_split_zero || zero;
            has_split_one = has_split_one || one;
        } else if (end - begin == 2) {
            const auto& a = tracks.observations[begin];
            const auto& b = tracks.observations[begin + 1];
            has_short_12 = has_short_12 || (a.image_id == 1 && b.image_id == 2 &&
                                             a.point2D_idx == 2 && b.point2D_idx == 2);
            has_short_01 = has_short_01 || (a.image_id == 0 && b.image_id == 1 &&
                                             a.point2D_idx == 3 && b.point2D_idx == 3);
        }
    }
    check(has_three_view && has_short_12 && has_short_01, "inlier masks and observation indices");
    check(has_split_zero && has_split_one, "split conflict retains both long tracks");
    const GlobalTracks longer = buildGlobalTracks(db, features, edges, 3);
    check(longer.size() == 3 && longer.conflicting == 1 && longer.too_short == 2,
          "minimum views");
    edges[2].status = RelativeViewStatus::NoPose;
    const GlobalTracks no_conflict = buildGlobalTracks(db, features, edges, 3);
    check(no_conflict.size() == 3 && no_conflict.conflicting == 0,
          "ignore rejected pair");
    edges[2].status = RelativeViewStatus::Accepted;
    const std::vector<uint8_t> accepted{1, 1, 0};
    const GlobalTracks filtered = buildGlobalTracks(db, features, edges, 3, &accepted);
    check(filtered.size() == 3 && filtered.conflicting == 0,
          "ignore rotation outliers");
    for (FeatureSet& f : features) f.keypoints[1].x = f.keypoints[0].x + 2;
    const GlobalTracks close_duplicates = buildGlobalTracks(db, features, edges);
    check(close_duplicates.size() == 4 && close_duplicates.conflicting == 0 &&
          close_duplicates.observations.size() == 10,
          "nearby duplicates retain one observation per image");
    bool threw = false;
    db.pairs[0].matches.mut()[0].idx1 = 999;
    try { buildGlobalTracks(db, features, edges); }
    catch (const std::invalid_argument&) { threw = true; }
    check(threw, "invalid feature rejected");

    // Empty database returns empty tracks.
    {
        MatchesDatabase empty_db;
        const GlobalTracks empty = buildGlobalTracks(empty_db, {}, {});
        check(empty.size() == 0 && empty.observations.empty() && empty.conflicting == 0,
              "empty input");
    }

    // Multiple conflicting components interleaved with clean ones exercise in-place CSR bucketing.
    {
        MatchesDatabase mdb;
        constexpr uint32_t nimg = 4, nfeat = 6;
        mdb.images.resize(nimg);
        std::vector<FeatureSet> mfeat(nimg);
        for (FeatureSet& f : mfeat) {
            f.keypoints.resize(nfeat);
            for (uint32_t i = 0; i < nfeat; i++) f.keypoints[i].x = (float)i * 40.0f;
        }
        // Features 0,1 merge in comp A (close); 2,3 conflict in comp B; 4 clean len 4; 5 clean len 3.
        for (FeatureSet& f : mfeat) f.keypoints[1].x = f.keypoints[0].x + 2.0f;
        std::vector<RelativeViewEdge> medges;
        auto addPair = [&](uint32_t i1, uint32_t i2, std::initializer_list<FeatureMatch> ms,
                           uint32_t inliers) {
            mdb.pairs.push_back({i1, i2, (int)TwoViewConfig::Uncalibrated, ms});
            RelativeViewEdge e;
            e.status = RelativeViewStatus::Accepted;
            e.inliers = inliers;
            e.match_mask = {~uint64_t{0}};
            medges.push_back(std::move(e));
        };
        // Interleave link insertion across components so CSR scatter swaps buckets.
        addPair(0, 1, {{2, 2}, {3, 3}, {4, 4}, {0, 0}, {1, 1}, {5, 5}}, 50);
        addPair(1, 2, {{5, 5}, {4, 4}, {2, 2}, {3, 3}, {0, 0}, {1, 1}}, 50);
        addPair(2, 3, {{3, 3}, {2, 2}, {4, 4}, {0, 0}, {1, 1}}, 50);
        addPair(0, 2, {{3, 2}}, 2);
        addPair(0, 3, {{1, 0}}, 2);
        addPair(0, 1, {{5, 5}}, 1);
        const GlobalTracks mt = buildGlobalTracks(mdb, mfeat, medges, 3);
        bool no_dup_image = true;
        for (size_t t = 0; t < mt.size(); t++)
            for (size_t a = mt.offsets[t]; a < mt.offsets[t + 1]; a++)
                for (size_t b = a + 1; b < mt.offsets[t + 1]; b++)
                    no_dup_image = no_dup_image &&
                        mt.observations[a].image_id != mt.observations[b].image_id;
        check(mt.size() == 5 && mt.conflicting == 1 && mt.too_short == 0 && no_dup_image,
              "interleaved conflicting and clean components");
        // Verify feature 0 beats feature 1 on image 0 (higher support via bridge pair).
        bool picked_zero_or_one_clean = false;
        for (size_t t = 0; t < mt.size(); t++) {
            const size_t b = mt.offsets[t], e = mt.offsets[t + 1];
            if (e - b != 4) continue;
            for (size_t i = b; i < e; i++)
                if (mt.observations[i].image_id == 0 && mt.observations[i].point2D_idx == 1)
                    picked_zero_or_one_clean = true;
        }
        check(picked_zero_or_one_clean, "merged nearby duplicate keeps higher-support feature");
    }

    // Conflict-free fast path emits all tracks with zero conflict allocations.
    {
        MatchesDatabase cdb;
        cdb.images.resize(4);
        std::vector<FeatureSet> cfeat(4);
        for (FeatureSet& f : cfeat) f.keypoints.resize(10);
        std::vector<RelativeViewEdge> cedges;
        for (uint32_t i = 0; i + 1 < 4; i++) {
            TwoViewMatches pair;
            pair.image1 = i;
            pair.image2 = i + 1;
            for (uint32_t k = 0; k < 10; k++) pair.matches.push_back({k, k});
            cdb.pairs.push_back(std::move(pair));
            RelativeViewEdge e;
            e.status = RelativeViewStatus::Accepted;
            e.inliers = 10;
            e.match_mask = {~uint64_t{0}};
            cedges.push_back(std::move(e));
        }
        const GlobalTracks ct = buildGlobalTracks(cdb, cfeat, cedges, 3);
        check(ct.size() == 10 && ct.observations.size() == 40 && ct.conflicting == 0 &&
                  ct.too_short == 0,
              "conflict-free fast path");
    }

    // Word-boundary feature offsets (empty image + spans crossing 64-bit boundaries) and
    // forced multi-batch conflict processing must match single-batch output exactly.
    {
        MatchesDatabase bdb;
        const size_t sizes[5] = {60, 0, 70, 5, 130};
        bdb.images.resize(5);
        std::vector<FeatureSet> bfeat(5);
        for (size_t i = 0; i < 5; i++) {
            bfeat[i].keypoints.resize(sizes[i]);
            for (size_t k = 0; k < sizes[i]; k++) bfeat[i].keypoints[k].x = (float)k * 30.0f;
        }
        std::vector<RelativeViewEdge> bedges;
        auto addPair = [&](uint32_t i1, uint32_t i2, std::vector<FeatureMatch> ms,
                           uint32_t inliers) {
            bdb.pairs.push_back({i1, i2, (int)TwoViewConfig::Uncalibrated, std::move(ms)});
            RelativeViewEdge e;
            e.status = RelativeViewStatus::Accepted;
            e.inliers = inliers;
            e.match_mask.assign((bdb.pairs.back().matches.size() + 63) / 64, ~uint64_t{0});
            bedges.push_back(std::move(e));
        };
        // Mix clean tracks and 6 conflicting components crossing 64-bit word boundaries.
        std::vector<FeatureMatch> m02, m24, m04;
        for (uint32_t k = 0; k < 12; k++) {
            m02.push_back({k * 4, k * 5});
            m24.push_back({k * 5, k * 10});
        }
        for (uint32_t k = 0; k < 6; k++) m04.push_back({k * 8, k * 20 + 1});
        addPair(0, 2, std::move(m02), 50);
        addPair(2, 4, std::move(m24), 50);
        addPair(0, 4, std::move(m04), 5);
        addPair(2, 3, {{64, 0}, {65, 1}, {66, 2}, {69, 4}}, 20);
        addPair(3, 4, {{0, 128}, {1, 129}, {2, 120}}, 20);

        const GlobalTracks single = buildGlobalTracks(bdb, bfeat, bedges, 2);
        const GlobalTracks batched = global_tracks_detail::buildGlobalTracksBatched(
            bdb, bfeat, bedges, 2, nullptr, 1);
        bool same = single.conflicting == batched.conflicting &&
                    single.too_short == batched.too_short &&
                    single.offsets == batched.offsets &&
                    single.observations.size() == batched.observations.size();
        for (size_t i = 0; same && i < single.observations.size(); i++)
            same = single.observations[i].image_id == batched.observations[i].image_id &&
                   single.observations[i].point2D_idx == batched.observations[i].point2D_idx;
        check(same && single.conflicting == 6, "word boundaries and multi-batch equivalence");
    }
    return failures ? 1 : 0;
}

int main(int argc, char** argv) { return sfmTestMain(argc, argv, testGlobalTracks); }
