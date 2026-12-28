#pragma once

// The laser-scan half of a dataset run (docs/notes/lidar-alignment.md): before
// the reconstruction, the scans' photographs -- or, for a scan that has none,
// views rendered from where it was taken -- go in beside the frames with their
// poses as anchors; after it, app::lidar::write_lidar_dataset moves the model
// into the scans' frame and renders depth and normals from them, in place of
// the geometry step.

#include "app/gui/DatasetPrep.h"
#include "app/gui/FilmReel.h"
#include "app/gui/PrepProgress.h"

#include <atomic>
#include <string>
#include <vector>

namespace gui {

// A bag of a LiDAR and no camera, among the scans: followed into `cloud`.
struct ScanBag {
    std::string bag, cloud;
    std::string lidar = "auto", imu = "auto";   // as app::BagSelect names them
    double from = 0.0, to = 0.0;                // seconds of its sweeps followed; `to` 0 = all
};

struct LidarJob {
    std::vector<std::string> clouds;   // .e57 / .las / .ply
    std::vector<std::string> with_photos;   // those of them an E57 with photographs
    // Those of them a bag's LiDAR leaves at the frames step (app/BagLidar.h):
    // not there before it, and anchored by the bag's own cameras.
    std::vector<std::string> followed;
    std::vector<ScanBag> bags;         // followed before the frames, each into one of `followed`
    std::string bag_settings;
    bool scan_photos = true;           // an E57's photographs join the reconstruction
    bool in_frame = false;             // the model is already in the scans' frame
    bool scanner_only = false;         // its photographs are all the images: no reconstruction
    std::string mask_dir;              // the dataset's masks, "" for none
    bool flip_masks = false;           // the dataset's masks paint what to remove
    bool scanner_poses_only = false;   // no reconstruction, or one that failed: use none of it
    bool overwrite = false;            // align again although nothing it was made from changed
    bool enabled() const { return !clouds.empty(); }
};

struct LidarPrep {
    std::vector<std::string> sfm_args;   // the rendered views' lens, for `spirula sfm`
    int64_t photos = 0;                  // scanner photographs with known poses
    int64_t views = 0;                   // views rendered from the scans
    std::vector<std::string> photographed;   // the clouds those photographs came from
};

// Each scan's folder under <workspace>/lidar/photos/, in `clouds` order.
std::vector<std::string> scan_photo_subdirs(const std::vector<std::string>& clouds);

// Before the frames: each scan's photographs, extracted under
// <workspace>/lidar/photos/ with their poses recorded as anchors, become
// inputs of their own, imported and masked like any other with `stencils`.
bool add_scan_photo_inputs(const LidarJob& job, const std::string& workspace,
                           const std::map<std::string, app::FrameStencil>& stencils,
                           std::vector<PrepInput>& inputs, LidarPrep& out, std::string& error);

// Before the frames: each of `job.bags` followed into its cloud, or that cloud
// kept when it came from the same bag the same way (app/BagLidar.h).
// `tracks`, when given, has each pass as it goes, for the panel that draws it.
bool follow_scan_bags(const LidarJob& job, RunProgress& prog, const std::atomic<bool>& cancel,
                      std::string& error, app::TrackLiveSet* tracks = nullptr);

// A run of scans and nothing else: `job.clouds` placed against each other and
// written as one under <workspace>/lidar, or the one there is. `cloud` is it.
bool merge_scan_clouds(const LidarJob& job, const std::string& workspace, RunProgress& prog,
                       const std::atomic<bool>& cancel, std::string& cloud, int& placed, std::string& error);

// Where a run puts one scan's photographs, and so what clicks on them name.
std::string scan_photo_dir(const std::vector<std::string>& clouds, size_t scan,
                           const std::string& workspace);

// One scan's photographs taken out under `into`, to draw on with no dataset
// made: `dir` is the folder holding them.
bool extract_scan_photos(const std::string& cloud, const std::string& into, std::string& dir,
                         std::string& error);

// After the frames: views of the scans without photographs rendered into
// `image_dir`/scan_views as anchors, unless one sharing their frame has them,
// and only when that folder is inside `workspace` (else it is the user's).
bool render_scan_views(const LidarJob& job, const std::string& workspace,
                       const std::string& image_dir, RunProgress& prog,
                       const std::atomic<bool>& cancel, LidarPrep& out, std::string& error);

// `reel` takes the depth and normal maps, `live` the placing before them.
bool run_lidar_step(const LidarJob& job, const std::string& dataset,
                    const std::string& image_dir, RunProgress& prog, FilmReel* reel,
                    app::AlignLive* live, const std::atomic<bool>& cancel, std::string& error);

}  // namespace gui
