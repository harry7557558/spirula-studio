#pragma once

// Batch processing: a list of rows, each of which can build a dataset, train
// it any number of times, and mesh what came out. None of those three has to
// exist yet when the queue is started.
//
// The list is data, not a runner. Driving it is GuiApp::advance_batch() --
// launch a task, wait for the runner that owns that stage, record, launch the
// next -- which reuses the live screens rather than being a second
// implementation of what those runners already are.
//
// Two properties an unattended queue must have: a failed task is an ordinary
// transition (the rest of its row is skipped, the next row still runs), and
// batch_check_row() reports the reasons a row will fail BEFORE anything starts.

#include "app/Pano360Probe.h"
#include "app/gui/DatasetPreset.h"
#include "app/gui/MeshPreset.h"
#include "config/TrainConfig.h"
#include "i18n/Message.h"

#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace gui {

// The three things a row can do, in the order they happen.
enum class BatchStage { Dataset, Train, Mesh, Merge };
inline constexpr int kNumBatchStages = 4;

enum class BatchStatus { Pending, Running, Done, Failed, Skipped, Stopped };

// One thing a pre-flight found. `text` is interface copy with an optional
// {0}; `raw` is engine text (a flag name, a parser message) that stays in
// English -- exactly the ui:: / ui::*Raw split. Exactly one of them is set.
struct BatchIssue {
    const spirula::i18n::Msg* text = nullptr;
    std::string arg;      // fills {0} in `text`
    std::string raw;      // the whole line, untranslated
    bool fatal = false;   // blocks the start; otherwise a warning
    BatchStage stage = BatchStage::Dataset;   // which half of the row it is about
};

// The line to draw. Already translated and formatted, so it goes on screen
// through a ui::*Raw call.
std::string batch_issue_line(const BatchIssue& issue);
bool batch_has_error(const std::vector<BatchIssue>& issues);

// A preset a stage points at: a saved file, or -- with no path -- the built-in
// of that name (kTrainPresets, kDatasetPresets). Meshing has no built-ins, so
// there an empty name is the stock settings.
struct BatchPreset {
    std::string path;
    std::string name;
};

struct BatchRun {
    BatchPreset preset{"", "3dgs"};
    // "" is "whatever the preset says". TEXT, because 0 is a legal
    // --sh-degree and so is "unset", and those are different answers.
    std::string cap_max;
    std::string sh_degree;
    std::string iterations;
    std::string floater_suppression;
    // --roi-region's spelling: "" the dataset's first region, "off" none,
    // "roi/<name>.json" that one.
    std::string roi_region;
    // Does the row's Mesh stage cover this run? Off for the big appearance
    // run that would run out of memory meshing, on for the cheap one trained
    // beside it for exactly that purpose.
    bool mesh = true;
};

// What the Mesh stage writes, over whatever its preset says. Both sets are
// empty for "whatever the preset says"; otherwise they are the colors and the
// formats themselves, as bits over kMeshColorModes / kMeshFormats.
struct BatchMeshOptions {
    BatchPreset preset{"", ""};
    int colors = 0;
    int formats = 0;
};

struct BatchRow {
    // ---- what it builds a dataset from ----
    std::vector<std::string> sources;   // videos and folders of photos
    BatchPreset dataset_preset{"", "general"};

    // Where the Dataset stage writes and what the Train stage reads. Left
    // empty on a row that creates one, it is derived from the sources and
    // filled in as that stage finishes.
    std::string dataset;

    // Where the dataset's photographs and masks are when not under it. A
    // Dataset stage of this batch fills them in itself; these are for a row
    // pointed at a finished folder whose images lie elsewhere.
    std::string image_dir, mask_dir;
    bool mask_flipped = false;

    // ---- training ----
    // One run each; empty means one run on the built-in default, so a row that
    // just says "train this" needs nothing filled in.
    std::vector<BatchRun> runs;
    std::string output_dir;             // "" = <dataset>/outputs
    // One part of a scene partition (data/ScenePartition.h), trained with
    // --partition / --partition-part; a Merge row names the partition with no
    // part and joins the parts' models found under `output_dir`.
    std::string partition;
    int partition_part = -1;

    // ---- meshing ----
    // The model to mesh. Empty means the runs this row trained, which is what
    // lets a mesh be asked for before the model exists.
    std::string model;
    BatchMeshOptions mesh;

    bool stages[kNumBatchStages] = {false, true, false, false};
    bool enabled = true;      // kept on the list, left out of this run
    // Ran through in a finished batch; ticking the row again clears it.
    bool done = false;

    // From the last batch_check_row(); empty until one has run.
    std::vector<BatchIssue> issues;

    bool does(BatchStage s) const { return stages[(int)s]; }
    bool& does(BatchStage s) { return stages[(int)s]; }
};

// One unit of work: one stage of one row. What it reads is resolved when it
// starts rather than when the queue was planned, because for most of them it
// does not exist yet.
struct BatchTask {
    int row = 0;
    BatchStage stage = BatchStage::Train;
    // Which training run this is, and which of them a meshing task follows.
    int variant = 0;
    BatchStatus status = BatchStatus::Pending;

    std::string message;      // engine text (English) when it failed
    std::string result;       // the dataset folder / run folder / mesh file
    // A Dataset task hands these to the row's training runs: a dataset whose
    // photographs are read where they lie names them itself.
    std::string image_dir, mask_dir;
    bool mask_flipped = false;
    int steps = 0;
    // Wall clock, for the progress block: when it was launched, and how long
    // it took once it is over.
    double started_at = 0.0;
    double seconds = 0.0;
};

// The tasks the rows expand into, in the order they will run.
std::vector<BatchTask> batch_plan(const std::vector<BatchRow>& rows);

// How many training runs a row asks for: one per entry, and one when it names
// none at all. batch_run_of() is that implicit run made explicit.
int batch_num_runs(const BatchRow& row);
BatchRun batch_run_of(const BatchRow& row, int variant);
// How many of those runs the Mesh stage covers.
int batch_num_meshes(const BatchRow& row);

// What the queue has taken and what is left. `frac` is how far through the
// running task its own runner says it is (<0 when it cannot say), and
// `elapsed` is the task's wall time. `runner_remaining` is preferred when known.
struct BatchProgress {
    int done = 0, total = 0, running = 0;
    double task_remaining = -1.0;   // the running task, seconds; -1 unknown
    double remaining = -1.0;        // the whole queue, seconds; -1 unknown
};
BatchProgress batch_progress(const std::vector<BatchTask>& tasks, int current,
                             double frac, double elapsed, double runner_remaining);

// What this build and this machine can do, asked once and handed to every
// row's check so that no two rows can get different answers.
struct BatchCapabilities {
    bool device = false;          // a GPU the engine can use
    bool builtin_sfm = false;
    bool colmap = false;
    bool masking = false;         // segmentation is compiled in and usable
    bool geometry = false;        // `spirula geometry` is available
    // Is that checkpoint (and its text detector) already on disk? A batch cannot
    // stop to accept a licence or wait on a 2 GB download, so a missing one is
    // found here.
    std::function<bool(const std::string&, const std::string&)> mask_model_ready;
    // Does it read the text prompt? BiRefNet needs none, and runs without one.
    std::function<bool(const std::string&)> mask_model_prompted;
    // Does it read MaskSettings::classes instead (MaskModelKind::Classes)?
    std::function<bool(const std::string&)> mask_model_classes;
    // The geometry model a saved id runs as (known_geometry_model).
    std::function<std::string(const std::string&)> geometry_model;
    std::function<bool(const std::string&)> geometry_model_ready;
    // Is the model a path with no file there (geometry_file_missing)?
    std::function<bool(const std::string&)> geometry_file_missing;
    std::function<bool(const std::string&)> dense_model_ready;   // by DenseConfig::checkpoint
    // For a mask, geometry or dense model: the name of one whose weights file
    // the user has yet to choose (app/OwnWeights.h), else empty.
    std::function<std::string(const std::string&)> own_weights_missing;
};

// Check one row. `all`/`index` are for the checks that are about the list
// rather than the row. Does no GPU work and writes nothing.
std::vector<BatchIssue> batch_check_row(const BatchRow& row,
                                        const std::vector<BatchRow>& all,
                                        int index,
                                        const BatchCapabilities& caps);

// The checkpoints a row's Dataset stage will read. Nothing is checked against the
// disk: it names what the preset switches on, so the queue can ask for every
// licence it needs once, up front, rather than stop halfway to ask.
struct BatchModelNeeds {
    bool mask = false;
    std::string mask_model_id, mask_detector_id;
    bool geometry = false;
    std::string geometry_model;
    bool dense = false;
    std::string dense_checkpoint;
};
// False for a row that is off, has no Dataset stage, or whose preset cannot be read
// (the pre-flight reports that one); `out` is then untouched.
bool batch_model_needs(const BatchRow& row, BatchModelNeeds& out);

// ---- what each stage runs with ------------------------------------------
//
// Each returns false with `error` (English) when a preset file has gone
// missing since the pre-flight -- the one thing that can change under a queue.

// The input list, the settings and the folder a row's Dataset stage needs.
// The capture's own defaults are applied first and the preset over them, so a
// preset decides everything except the lens a capture is KNOWN to need.
using BagTopics = std::map<std::string, std::vector<std::string>>;
bool batch_build_dataset_job(const BatchRow& row, const std::string& ffmpeg_exe,
                             std::vector<PrepInput>& sources,
                             DatasetSettings& settings, std::string& workspace,
                             std::string& error,
                             const app::Pano360BuiltinGate& builtin = {},
                             const BagTopics& topics = {});

// The config a row's `variant`-th training run uses; `dataset` and the two
// folders beside it are what the Train stage resolved. `preset_base` comes
// back as the built-in name to record in the run's config.json.
bool batch_build_train_config(const BatchRow& row, int variant,
                              const std::string& dataset,
                              const std::string& image_dir,
                              const std::string& mask_dir, bool mask_flipped,
                              TrainConfig& cfg, std::string& preset_base,
                              std::string& error,
                              std::set<std::string>* touched_fields = nullptr);

// The meshing job for one model. `dataset` is what the row resolved; empty
// lets the child read it out of the run's own config.json.
bool batch_build_mesh_job(const BatchRow& row, const std::string& model,
                          const std::string& dataset, MeshJob& job,
                          std::string& error);

// Where a row's dataset goes when the row does not say: derived from the
// sources exactly as the New Dataset screen derives it.
std::string batch_dataset_workspace(const BatchRow& row);

// The list lives in <config_dir>/batch.json. An unreadable list comes back
// empty; a failed save throws without replacing the previous list.
std::vector<BatchRow> load_batch_list();
void save_batch_list(const std::vector<BatchRow>& rows);

class BatchSaveState {
    enum class State { Clean, Dirty, Failed };
    State state_ = State::Clean;
    std::string error_;

public:
    void edited() { state_ = State::Dirty; }
    bool dirty() const { return state_ != State::Clean; }
    bool needs_autosave() const { return state_ == State::Dirty; }
    bool failed() const { return state_ == State::Failed; }
    const char* error() const { return error_.empty() ? "batch.json" : error_.c_str(); }
    bool save(const std::vector<BatchRow>& rows) noexcept;
};

}  // namespace gui
