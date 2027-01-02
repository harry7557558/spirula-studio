#pragma once

// A reconstruction moved into a laser scan's frame and given the scan's
// geometry: every model of the run aligned (LidarAlign.h) and merged into one
// COLMAP model at sparse/0, the scan's points as its seed points -- each with
// the images that see it as its track, so partitioning works on them -- and
// depth and normal maps rendered from the scan. docs/notes/lidar-alignment.md.

#include "app/AlignLive.h"
#include "app/LidarAlign.h"
#include "data/Json.h"

#include <atomic>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace app::lidar {

enum class AlignMode {
    Auto,      // anchors, then ICP
    Anchors,   // the anchors' fit alone
    Keep,      // the model is already in the scan's frame (an XGRIDS export)
    Refine,    // close to it already: ICP from where it is
};

// Whether the clouds share one frame: by their files' word
// (scans_share_frame), or as the caller knows.
enum class ScanFrameMode { Auto, Shared, Separate };

struct DatasetOptions {
    std::string dataset;                 // the reconstruction, and where maps go
    std::string image_dir = "images";    // relative to `dataset`, or absolute
    std::string mask_dir = "masks";      // the same; the maps are blank where they mask
    std::vector<std::string> clouds;     // .e57 / .las / .ply
    std::string bag_settings;            // scan-only topics and clips for the rerun plan
    ScanFrameMode frames = ScanFrameMode::Auto;
    std::string anchors;                 // "" = <dataset>/lidar/anchors.json, if there
    AlignMode mode = AlignMode::Auto;
    int64_t seed_points = 500000;        // 0 keeps the model's own points only
    bool all_points = false;
    bool depth_maps = true;
    int track_cap = 12;                  // images listed per scan point
    bool sfm_points_in_gaps = true;      // keep model points where the scan has none
    bool flip_masks = false;             // the dataset's masks paint what to remove
    bool overwrite = false;              // redo a result whose inputs have not changed
    bool scanner_poses_only = false;     // the reconstruction failed: use none of it
};

struct DatasetResult {
    int models = 0, aligned = 0;
    int64_t images = 0, seed_points = 0, sfm_points = 0, depth_maps = 0;
    double residual_m = 0;               // median point-to-plane, largest model
    bool cancelled = false;
};

// Which part write_lidar_dataset is in, and how far through it, 0..1.
enum class DatasetPhase { Reading, Placing, Maps };
using DatasetProgress = std::function<void(DatasetPhase, double)>;

// Numbered inputs are kept in sparse_unaligned/; older ones move to sparse_unaligned.N.
// The model is swapped in once complete; maps may be incomplete after cancellation.
// `live` is shown the placing as it goes. Throws on what it cannot read.
DatasetResult write_lidar_dataset(const DatasetOptions& opt,
                                  const std::function<void(const std::string&)>& log,
                                  const std::atomic<bool>* cancel = nullptr,
                                  const DatasetProgress& progress = nullptr,
                                  app::AlignLive* live = nullptr);

// Beside sparse/0's model once write_lidar_dataset aligned it.
inline constexpr const char* kAlignedMarker = "lidar_alignment.json";

// The reconstruction's own points in the scan's frame, under the dataset: the
// aligned model holds the scan's instead, and a run may start from either.
inline constexpr const char* kSfmPoints = "lidar/sfm_points.ply";

inline const char* align_mode_name(AlignMode m) {
    return m == AlignMode::Keep      ? "keep"
           : m == AlignMode::Refine  ? "refine"
           : m == AlignMode::Anchors ? "anchors"
                                     : "auto";
}

// The clouds and mode sparse/0 was last aligned with, read off that marker;
// false when it has none. Whether a run reuses it is the run's to decide.
struct AlignedWith {
    std::vector<std::string> clouds;
    std::string bag_settings;
    AlignMode mode = AlignMode::Auto;
};
inline bool read_aligned_with(const std::string& dataset, AlignedWith& out) {
    std::error_code ec;
    const std::filesystem::path marker =
        std::filesystem::path(dataset) / "sparse" / "0" / kAlignedMarker;
    if (!std::filesystem::exists(marker, ec)) return false;
    out = AlignedWith{};
    try {
        const JsonValue v = json_parse_file(marker.string());
        if (const JsonValue* cs = v.find("clouds"); cs && cs->is_array())
            for (const JsonValue& c : cs->arr) out.clouds.push_back(c.as_string());
        if (const JsonValue* settings = v.find("bag_settings")) out.bag_settings = settings->as_string();
        if (const JsonValue* m = v.find("mode"))
            for (AlignMode a : {AlignMode::Keep, AlignMode::Refine, AlignMode::Anchors})
                if (m->as_string() == align_mode_name(a)) out.mode = a;
    } catch (const std::exception&) {
    }
    return true;
}

// The images of an E57 file as anchors: written under `images_dir`/`subdir`
// (in pinhole/ and panorama/ below it when it has both), their poses added to
// `anchors_path`.
struct ExtractedPhotos {
    int64_t pinhole = 0, panorama = 0;
    double focal = 0;                    // the pinholes' median, pixels
    double focal_factor = 0;             // ... over their width
    bool split = false;
};
ExtractedPhotos extract_e57_anchors(const std::string& e57_path, const std::string& images_dir,
                                    const std::string& subdir, const std::string& anchors_path);

// Views rendered from where the scanner stood (E57 scan poses, a PLY `camera`,
// a `<name>.trajectory.las` beside it), recorded as anchors; `each_scan` renders
// each cloud alone, in its own frame. Returns how many.
int64_t render_anchor_views(const std::vector<std::string>& clouds, bool each_scan,
                            const std::string& images_dir, const std::string& subdir,
                            const std::string& anchors_path,
                            const std::function<void(const std::string&)>& log,
                            const std::atomic<bool>* cancel = nullptr);

// scans_share_frame() of the files' own stations.
bool scans_share_frame(const std::vector<std::string>& clouds);

// Scans with no picture among them, as one cloud: each in a frame of its own
// is put in the first's by the shape they share, and all are written to `out`
// (x y z and colour, or the intensity as grey). The same scans again keep it.
struct MergeOptions {
    std::vector<std::string> clouds;     // .e57 / .las / .ply
    std::string out;                     // the merged .ply
    ScanFrameMode frames = ScanFrameMode::Auto;
    bool overwrite = false;
};
struct MergeResult {
    int placed = 0, left_out = 0;        // scans; the first counts as placed
    int64_t points = 0;
    bool reused = false, cancelled = false;
};
// `progress` is told the share done, 0 to 1. Throws on what it cannot read.
MergeResult merge_scans(const MergeOptions& opt, const std::function<void(const std::string&)>& log,
                        const std::function<void(double)>& progress = nullptr,
                        const std::atomic<bool>* cancel = nullptr);
// Where a run with scans alone leaves them merged, under the dataset folder.
inline constexpr const char* kMergedCloud = "lidar/merged.ply";

std::vector<Anchor> read_anchors(const std::string& path);
void write_anchors(const std::string& path, const std::vector<Anchor>& anchors);
// Anchors that belong to one cloud and are kept beside it (a bag's cameras,
// app/BagLidar.h): read with the dataset's own whenever the cloud is used.
std::string cloud_anchors_path(const std::string& cloud);

}  // namespace app::lidar
