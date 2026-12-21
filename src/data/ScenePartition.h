#pragma once

// Splitting a reconstruction into parts that train separately and merge back:
// who sees what (the model's tracks, the seed cloud projected into the frames,
// or camera proximity when there is nothing else), a normalized cut of the
// joint camera-point graph into parts under the image cap, the region of space
// each part owns (a LabelField over its points), and the ring of outside
// cameras each part borrows so a seam is trained from both sides.
// docs/notes/scene-partition.md has the design and the file format.

#include "core/GraphCut.h"
#include "data/DatasetParser.h"
#include "data/LabelField.h"
#include "data/SparseEdit.h"

#include <atomic>
#include <cstdint>
#include <exception>
#include <functional>
#include <string>
#include <vector>

namespace spirula {

enum class CovisibilitySource { Auto = 0, Tracks, Projection, Proximity };
const char* covisibility_source_name(CovisibilitySource s);
bool covisibility_source_from_name(const std::string& s, CovisibilitySource& out);

// Graph cuts the joint camera-point visibility graph; ViewGraph cuts the
// cameras by covisibility. Voronoi uses convex camera-centroid cells.
enum class PartitionMethod { Graph = 0, ViewGraph, Voronoi };
const char* partition_method_name(PartitionMethod m);
bool partition_method_from_name(const std::string& s, PartitionMethod& out);

struct PartitionOptions {
    PartitionMethod method = PartitionMethod::ViewGraph;
    // Exactly `parts` parts when > 0; otherwise as many as it takes to keep
    // every part at or under `max_images` cameras.
    int parts = 0;
    int max_images = 2000;
    // A camera outside a part joins its ring when at least this fraction of
    // the points it sees, and at least `ring_min_points` of them, belong to
    // the part.
    float ring_fraction = 0.1f;
    int ring_min_points = 20;
    // Of the seed points a part's cameras see outside its region, the share
    // it starts from; the rest would only grow splats the merge discards.
    float outside_seed_fraction = 0.2f;
    // The ownership field keeps at most this many seed points (strided).
    int max_seeds = 1000000;
    CovisibilitySource source = CovisibilitySource::Auto;
    // Projection covisibility subsamples the cloud to this many points.
    int max_projected_points = 200000;
    float projection_depth_slack = 0.0f;
    // Proximity covisibility: neighbours per camera.
    int proximity_neighbours = 8;
    // The region of interest split, as --roi-region spells it; a split records the one it read,
    // "off" for none, so the parts' runs train in it. "" in a file from before regions.
    std::string roi_region;
};

// Projection rows are shared by nearby file-order points to bound observer storage.
struct Covisibility {
    std::vector<int64_t> beg;
    std::vector<int32_t> frame;
    std::vector<int32_t> point_row;
    graph::WeightedGraph cameras;
    bool camera_graph_built = true;
    CovisibilitySource source = CovisibilitySource::Proximity;
    // [n_frames,3] where each frame stands when space is shared out; empty: its centre. A
    // region crop moves a frame outside the region to where it looks into it.
    std::vector<float> anchors;
    int64_t num_points() const { return point_row.empty() ? (beg.empty() ? 0 : (int64_t)beg.size() - 1) : (int64_t)point_row.size(); }
    int64_t begin(int64_t i) const { return beg[point_row.empty() ? (size_t)i : (size_t)point_row[(size_t)i]]; }
    int64_t end(int64_t i) const { return beg[(point_row.empty() ? (size_t)i : (size_t)point_row[(size_t)i]) + 1]; }
    bool has_tracks() const { return !frame.empty(); }
};

using PartitionLog = std::function<void(const std::string&)>;

// Thrown by the calls below that take a `cancel` flag once it is set.
struct PartitionCancelled : std::exception {
    const char* what() const noexcept override { return "partition: cancelled"; }
};

// Builds the covisibility the options ask for. `tracks`, when it has any, is
// the model's own (read_sparse_stats); Auto takes tracks, then projection of
// the seed cloud, then proximity. Throws only when cancelled.
Covisibility build_covisibility(const ParsedDataset& ds, const SparseStats* tracks,
                                const PartitionOptions& opt, const PartitionLog& log = {},
                                const std::atomic<bool>* cancel = nullptr);

// Whether `tracks` can serve as the covisibility of `ds`: a COLMAP model's
// own, one row per seed point.
bool tracks_usable(const ParsedDataset& ds, const SparseStats& tracks);

struct ScenePartition {
    int num_parts = 0;
    CovisibilitySource source = CovisibilitySource::Proximity;
    PartitionOptions options;
    // Per frame of the dataset it was made from: the leaf of the image name,
    // which is how a trainer that parsed the folder itself finds them again,
    // and the part whose core the frame is in (-1 none: outside the region of interest).
    std::vector<std::string> frame_names;
    std::vector<int32_t> frame_label;
    // Per part: frame indices of its ring, sorted.
    std::vector<std::vector<int32_t>> ring;
    // Per seed point (file order): its owner. Per part: the points it seeds
    // from -- everything its core and ring cameras see, plus what it owns.
    std::vector<int32_t> point_label;
    std::vector<std::vector<int64_t>> part_points;
    // Who owns each point of space (data/LabelField.h), and the cameras'
    // positions [N,3], which orient a splat's normal at the merge.
    std::shared_ptr<LabelField> field;
    std::vector<float> frame_centers;

    bool empty() const { return num_parts == 0; }
    // Core plus ring, sorted.
    std::vector<int32_t> frames_of(int part) const;
    int64_t core_count(int part) const;
    // Connected pieces of the covisibility graph each part's core makes: 1 is
    // a part in one place, more is one the cut could not keep together.
    std::vector<int32_t> core_pieces;
    // Sum of cut edge weight over total edge weight: how much covisibility the
    // partition severed, 0..1.
    double cut_fraction = 0.0;
    // Per part: of what its cameras see, the share that is its own, averaged
    // over the cameras (0..1; 0 without tracks). Not saved.
    std::vector<float> view_share;
};

// The partition of `ds` by `cov`. Throws when the dataset has no cameras, and
// PartitionCancelled once `cancel` is set.
ScenePartition partition_scene(const ParsedDataset& ds, const Covisibility& cov,
                               const PartitionOptions& opt, const PartitionLog& log = {},
                               const std::atomic<bool>* cancel = nullptr);

// What a region of interest leaves to split: the seed points inside `roi` (the dataset's frame)
// and the frames that observe at least `ring_min_points` of them, or with no observations, those
// with a ray through it. `ds` and `cov` hold that subset; `frames` and `points` index the whole.
struct RegionCrop {
    ParsedDataset ds;
    Covisibility cov;
    std::vector<int32_t> frames;
    std::vector<int64_t> points;
};

// Throws when nothing lies inside or no frame sees it, and PartitionCancelled once `cancel` is set.
RegionCrop crop_to_region(const ParsedDataset& ds, const SparseStats* tracks, const Region& roi,
                          const PartitionOptions& opt, const PartitionLog& log = {},
                          const std::atomic<bool>* cancel = nullptr);

// `sub`, the partition of `crop.ds`, over all of `ds`: frames the crop left out are in no part
// (-1), and the ownership field labels every point.
ScenePartition uncrop_partition(ScenePartition sub, const ParsedDataset& ds, const RegionCrop& crop);

// partition.json beside a `.bin` of the same stem holding the volume and the
// point tables. `dataset` is recorded as given.
void write_partition(const ScenePartition& p, const std::string& json_path,
                     const std::string& dataset);
ScenePartition read_partition(const std::string& json_path, std::string* dataset = nullptr);

struct PartitionApplied {
    int64_t frames_before = 0, frames_after = 0, core = 0, ring = 0;
    int64_t points_before = 0, points_after = 0;
    // Frames of the part the dataset did not have (renamed, or filtered by a
    // stricter parse).
    int64_t missing = 0;
};

// The frames `keep` marks ([src.num_cameras]) into `dst`, which may be `src`:
// their per-frame fields in order, the train/val indices renumbered. Nothing
// else of `dst` changes, its points included.
void keep_frames(const ParsedDataset& src, const std::vector<uint8_t>& keep, ParsedDataset& dst);

// Keeps only part `part`'s frames and seed points in `ds`, matched by image
// leaf; train/val indices follow. False when `part` is out of range.
bool apply_partition(ParsedDataset& ds, const ScenePartition& p, int part,
                     PartitionApplied& out);

// What a set of region masks leaves out.
struct RegionMaskStats {
    double masked_share = 0;   // of all pixels
    int64_t empty_frames = 0;  // frames that keep no pixel
};

// Per frame of `ds`, a quarter-size PNG under `dir`: pixels whose nearest of
// the `n` points (`xyz`, ds's frame) is inside or none and whose ray meets
// `region` (`to_region` into its frame), plus a margin, ANDed with its mask.
std::vector<std::string> write_region_masks(const ParsedDataset& ds, const double* xyz, int64_t n,
                                            const uint8_t* point_inside,
                                            const std::string& dir, bool flip_existing, bool segment_and_ignore,
                                            RegionMaskStats* stats = nullptr,
                                            const Region* region = nullptr, const Sim3& to_region = {});

// write_region_masks, or the masks an earlier call kept under `cache_root` for the same cameras,
// points, labels, region and existing masks, copied to `dir`; `*reused` says which. The last few
// sets are kept. "" computes every time, and a cache that cannot be used only costs the reuse.
std::vector<std::string> cached_region_masks(const ParsedDataset& ds, const double* xyz, int64_t n,
                                             const uint8_t* point_inside, const std::string& dir,
                                             bool flip_existing, bool segment_and_ignore, const std::string& cache_root,
                                             RegionMaskStats* stats = nullptr, const Region* region = nullptr,
                                             const Sim3& to_region = {}, bool* reused = nullptr);

// A distinct colour per part for displays, 0..1 RGB, stable across runs.
void part_color(int part, float rgb[3]);

}  // namespace spirula
