#pragma once

#include "dense/DenseConfig.h"
#include "dense/Filters.h"
#include "data/DatasetParser.h"

#include <atomic>
#include <array>
#include <memory>

namespace spirula::dense {

struct ViewPixels {
    int width = 0, height = 0;
    std::vector<float> rgb;
    std::vector<uint8_t> keep;
};

struct ReconstructionStatistics {
    uint64_t tested = 0, masked = 0, low_overlap = 0, cycle = 0, geometry = 0;
    uint64_t triangulated = 0, insufficient_support = 0, refined = 0, fused = 0, exported = 0;
    double resolved_voxel_size = 0;
    uint64_t refinement_workers = 1;
    uint64_t fusion_workers = 1, fusion_partitions = 0, fusion_boundary_candidates = 0;
    double reference_work_seconds = 0;
    double max_reference_reprojection_error = 0, sum_reference_max_reprojection_error = 0;
    uint64_t min_reference_support = 0, max_reference_support = 0, sum_reference_support = 0;
    std::array<uint64_t,16> reference_reprojection_histogram{};
    uint64_t two_image_candidates = 0, two_image_admitted = 0, two_image_over_bar = 0, seen_through = 0;
    uint64_t imprecise = 0, far_beyond = 0, far_isolated = 0, free_space_bytes = 0;
    double two_image_bar = -1, depth_precision = -1;
    // References and pairs a kept result of an interrupted run stood in for.
    uint64_t restored_references = 0, restored_pairs = 0;
    // Tiles of observations sorted in memory, and through files.
    uint64_t memory_tiles = 0, disk_tiles = 0;
    FarFilter far_filter;
    ReprojectionSummary reprojection;
};


using DenseProgress = std::function<void(const char*, uint64_t, uint64_t)>;

struct PreviewCheckpoint {
    std::string file, error;
    uint64_t points = 0;
    bool provisional = true;
    bool filtered = false;
};

class Reconstruction {
public:
    Reconstruction(const std::string& work_dir, const std::vector<View>& views,
                   const DenseConfig& config, const std::atomic<bool>* cancel = nullptr,
                   const std::string& preview_dir = {});
    ~Reconstruction();
    void add_pair(uint32_t a, uint32_t b, const ViewPixels& pixels_a, const ViewPixels& pixels_b,
                  const roma::PairPrediction& prediction);
    void complete_reference(uint32_t reference, bool background = false);
    // Before the first add_pair.
    void set_filter_plan(const FilterPlan& plan);
    // Before the first add_pair. Completed references are kept in `directory`, named by all that
    // decides their result, and those a previous run left there are reused. One is kept only
    // while the volume has `reserve`, what the run itself still has to write, to spare.
    void keep_references(const std::string& directory, uint64_t reserve = 0);
    // Whether kept results cover both ends of a pair, so skip_pair can stand in for add_pair.
    bool pair_restored(uint32_t a, uint32_t b) const;
    void skip_pair(uint32_t a, uint32_t b);
    // Host bytes the filters hold for the whole run, independent of image_cache_bytes.
    uint64_t filter_bytes() const;
    // The published prefix is immutable; final points use a separate file.
    PreviewCheckpoint checkpoint();
    // Writes only a temporary output; the application publishes after a nonempty success.
    ReconstructionStatistics finish(const std::string& temporary_ply, const ParsedDataset& dataset,
                                     const DenseProgress& progress = {});
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace spirula::dense
