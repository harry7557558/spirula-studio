#pragma once

// A trained or edited model's view volume (data/GridBubble.h), fitted again from
// the dataset's first one: what `spirula fit-volume` and the viewer's menu run.
// docs/notes/viewer-navigation.md.

#include <functional>
#include <string>

namespace app {

struct VolumeFitOptions {
    std::string model;   // a splat file, run or checkpoint
    std::string run;     // the run it came from; "" is the folder it is in
    std::string data;    // the dataset; "" is the run's
    std::string output;  // "" is fitted_volume_path()
};

struct VolumeFitResult {
    std::string output;
    double size = 0;     // of the volume, as a share of the dataset's first one
};

// Throws std::runtime_error, translated, when the model has moved from its run's
// frame, or the dataset's first volume is not about its photos. Uses the engine.
VolumeFitResult fit_view_volume(const VolumeFitOptions& options,
                                const std::function<void(const std::string&)>& log);

// Whether `folder` holds a training run.
bool is_run_folder(const std::string& folder);
// Where a model's volume goes: its run's bubble_grid.bin for the run's own model,
// else <name>_bubble_grid.bin beside it, which viewers try first.
std::string own_volume_path(const std::string& model_file);
std::string fitted_volume_path(const std::string& model_file, const std::string& run_dir);

}  // namespace app
