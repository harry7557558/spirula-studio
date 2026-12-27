#pragma once

#include "data/ImageColors.h"

// The depth-and-normal step of a dataset run: `spirula geometry` over the
// dataset the reconstruction just wrote, or over one that was already there.
//
// A child process for the reasons SfmRunner gives, and a free function rather
// than a class because both runners end with it -- one copy of the argument
// list, so a flag cannot reach only the built-in path.

#include "app/gui/FilmReel.h"
#include "app/gui/ModelCache.h"
#include "app/gui/PrepProgress.h"
#include "i18n/Message.h"

#include <atomic>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace gui {

struct GeometryJob {
    bool enable = false;
    // Canonical UUID from the frozen GUI choice; children must not re-rank.
    std::string device_uuid;
    std::string worker_devices;
    // A model id (geometry_models()) or a path to an .onnx, .pt or .sswp file.
    std::string model = "spirula-geometry-base";
    std::string weights_revision;
    int  max_size = 1008;         // longest side of the maps, and of one face; follows the model
    int  num_tokens = 3600;       // MoGe's ViT budget; Metric3D ignores it
    bool want_normal = true;
    bool want_depth = false;
    bool normal_jpg = false;
    int  jpeg_quality = 95;
    bool depth_mm = false;
    // 0 auto, 1 yes, 2 no -- `spirula geometry --ray-depth` and `--split`.
    int  ray_depth = 0;
    int  split = 0;
    int  face_res = 0;            // `--face-res`: 0 output, 1 source
    bool overwrite = false;       // recompute maps that are already on disk
    // The dataset's colour space; frames convert to sRGB before inference.
    spirula::ImageColors image_colors;
    std::string image_gamut;
    std::optional<bool> image_is_linear;
    std::string image_exposure;
};

// One checkpoint the screen offers. Index 0 is the default: Spirula base, which
// is downloaded, metric, rejects the sky and reads fisheye frames as they are;
// Spirula small follows it, then each other family, its largest last.
struct GeometryModel {
    const char* id;               // what --model spells
    const spirula::i18n::Msg* label;
    const spirula::i18n::Msg* blurb;
    uint64_t bytes;               // what is downloaded; 0 for a file the user brings
};
const std::vector<GeometryModel>& geometry_models();
// What a saved choice runs: a listed id or a weights file's path as it is, any
// other id (a newer build's, which the list cannot show) the default, index 0.
std::string known_geometry_model(const std::string& id);
// A size the user typed stays; one at the old model's default follows the pick.
void pick_geometry_model(GeometryJob& g, const std::string& id);
bool geometry_model_cached(const std::string& id);
// The path a model setting names when no file is there, else empty: no
// download brings it, so the screen says so instead of offering one.
std::string geometry_file_missing(const std::string& id);
// The size the model runs at unless the user typed one (app::default_geometry_size).
int geometry_default_size(const std::string& id);
std::string geometry_weights_revision(const std::string& id);

// The weights file `id` reads that the user brings (app/OwnWeights.h): the id
// itself, or MoGe-2 ViT-B for Marigold's depth; empty for a path or a download.
// The second form only while no file is chosen for it.
std::string geometry_own_weights(const std::string& id);
std::string geometry_own_weights_missing(const std::string& id);

// What is left to fetch for `id`: Spirula's pack, Marigold's install, or nothing.
std::vector<PendingDownload> geometry_model_downloads(const std::string& id);

// The disk an install that is built rather than downloaded (Marigold v2) still
// needs, beside what it has; `needed` false for every other model.
struct GeometryDisk {
    bool needed = false, fits = true;
    uint64_t disk = 0, free = 0, spare = 0;
    uint64_t download = 0;   // over the network: what no chosen folder holds
    std::string where;
};
GeometryDisk geometry_model_disk(const std::string& id);
// While a download or install is still to run: the files or folders a local
// copy can be chosen as (app/OwnWeights.h).
std::vector<std::string> geometry_fetched_weights(const std::string& id);
// A downloaded model a chosen file can stand in for: the id, else empty.
std::string geometry_downloaded_weights(const std::string& id);

// "" when this build can estimate geometry, otherwise why it cannot.
std::string geometry_availability();

// Run the step over `dataset`, reporting into `prog` and showing what it
// writes on `reel` (null for no screen). `images` is where the frames are,
// which for photos read in place is outside the dataset.
bool run_geometry_step(const GeometryJob& job, const std::string& dataset,
                       const std::string& images, RunProgress& prog,
                       FilmReel* reel, const std::atomic<bool>& cancel,
                       std::string& error);

}  // namespace gui
