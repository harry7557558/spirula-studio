#pragma once

// Training session shared by the CLI and GUI.
// The engine is a process-global singleton: one live session at a time.
// setup_engine() resets it before starting another run.

#include "app/SystemRecorder.h"
#include "app/BatchSize.h"
#include "app/TrainPerfLog.h"
#include "app/TrainForecast.h"
#include "engine/Engine.h"
#include "core/ColorSpace.h"
#include "data/DatasetParser.h"
#include "data/SkyPrior.h"
#include "data/Json.h"
#include "data/Region.h"
#include "data/ResolutionSchedule.h"
#include "app/webviewer/RenderWorker.h"
#include "config/TrainConfig.h"
#include "i18n/TimeFormat.h"

#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <memory>
#include <string>
#include <vector>

namespace spirula {

struct RegionCameras;

// ===========================================================================
// Color-space handling
// ===========================================================================

using Mat3f = std::array<float, 9>;

Mat3f gamut_to_rec709(const std::string& name);
Mat3f invert3x3(const Mat3f& m);

struct ColorResolution {
    std::string splat_gamut;   // "" = Rec.709 / none
    std::string image_gamut;
    std::string point_gamut;   // the seed cloud's colours
    // Storage encoding and output curve are independent: `*_linear` says
    // whether the buffer holds linear light, `*_transfer` is the curve out of
    // it. See docs/notes/color-transfer.md.
    bool splat_linear  = false;
    bool image_linear  = false;
    bool point_linear  = false;
    colorspace::Transfer splat_transfer = colorspace::Transfer::Srgb;
    colorspace::Transfer image_transfer = colorspace::Transfer::Srgb;
    colorspace::Transfer point_transfer = colorspace::Transfer::Srgb;

    // Whether the render needs the conversion pass at all.
    bool splat_on() const {
        return splat_linear || splat_transfer != colorspace::Transfer::Srgb ||
               !splat_gamut.empty();
    }
    bool image_on() const {
        return image_linear || image_transfer != colorspace::Transfer::Srgb ||
               !image_gamut.empty();
    }
    bool point_is_splat() const {
        return point_linear == splat_linear && point_transfer == splat_transfer &&
               point_gamut == splat_gamut;
    }
};

ColorResolution resolve_color(const TrainConfig& c);


// ===========================================================================
// LR schedule
// ===========================================================================

float scheduled_lr(int step, int max_steps, float lr,
                   std::optional<float> lr_final = std::nullopt,
                   std::optional<int> warmup = std::nullopt);


// ===========================================================================
// Splat seeding (3dgs branch)
// ===========================================================================

struct SeedSplats {
    int64_t num = 0;                 // live splats (<= cap rows)
    std::vector<float> means;        // [cap, 3]
    std::vector<float> quats;        // [cap, 4]
    std::vector<float> scales;       // [cap, 3]  (log)
    std::vector<float> opacities;    // [cap, 1]  (logit)
    std::vector<float> features_dc;  // [cap, 3]
    // [cap, K, 3], K = ColorBasis{sh_degree, sb_lobes}.coeffs(): zero bands,
    // then lobes seeded by core/SphericalBeta.h.
    std::vector<float> features_sh;
};

SeedSplats seed_splats(const ColmapPoints3D& pts, const TrainConfig& cfg,
                       const ColorResolution& color,
                       const PostSplitCameras* post = nullptr);

// A warm start from a trained 3DGS PLY (--init-ply): the file supplies every
// parameter, and only the layout is re-fitted to this run (cap_max, sh_degree,
// relative_scale, splat gamut). The PLY must be in this run's training frame.
SeedSplats seed_splats_from_ply(const std::string& path, const TrainConfig& cfg,
                                const ColorResolution& color);

// The dataset's own seeds appended after the PLY's (--init-ply-add-points), so
// the warm start covers what the source model has and the point cloud covers
// what it does not. Adds nothing once `s` already fills cap_max.
void append_point_seeds(SeedSplats& s, const ColmapPoints3D& pts,
                        const TrainConfig& cfg, const ColorResolution& color,
                        const PostSplitCameras* post = nullptr);


// ===========================================================================
// Per-step EngineStepConfig
// ===========================================================================

struct RunState {
    float train_frame_scale = 1.0f;
    int   steps_per_epoch = 1;   // optimizer steps per pass over the train set
    bool  splat_linear = false;
    // Resolved against the dataset's lenses when the flag is unset; see
    // TrainerCore.cpp.
    bool  input_depth_is_ray_depth = false;
    bool  bilagrid_rgb_init    = false;
    bool  bilagrid_depth_init  = false;
    bool  bilagrid_normal_init = false;
    bool  ppisp_init           = false;
    // (first step, splats): the progressive splat budget's growth ceilings.
    std::vector<std::pair<int, int64_t>> growth_caps;
};

std::array<float, (int)LossWeightIndex::length>
build_loss_weights(const TrainConfig& c, int step);

EngineStepConfig build_step_config(const TrainConfig& c, const RunState& st,
                                   int step);

// Flat config.json dump, one key per flag (config/TrainConfigJson.h).
void save_config_json(const TrainConfig& c, const std::filesystem::path& out_dir,
                      const std::string& preset);
// scene_transform.json: the similarity from the dataset's own frame to the
// one the splats are trained in (data/SceneTransform.h).
void save_scene_transform_json(const ParsedDataset& ds, const TrainConfig& c,
                               const std::filesystem::path& out_dir);

// Shared validation for CLI training and GUI preflight; empty means valid.
std::string train_config_error(const TrainConfig& c);

// Median short side the training views render at, split faces counted singly.
int progressive_short_side(const PostSplitCameras& post, const std::vector<int32_t>& train_indices);
// The step setpoints of progressive resolution, empty when off; throws on a bad
// schedule. Unset, the start follows progressive_resolution_min_pixels.
progressive::Setpoints resolution_setpoints(const TrainConfig& c, int short_side);


// ===========================================================================
// TrainerSession
// ===========================================================================

// The one duration format: i18n/TimeFormat.h, which the SfM summary uses too.
inline std::string format_duration(double seconds) {
    return i18n::format_duration(seconds);
}

struct ValidationMetrics;
struct ViewScoring;
struct ViewScores;
// Renders one pass of `source` under the engine lock: the views rendered, and
// how many passes the source takes.
using ViewForward = std::function<int(int64_t source, int pass, int* passes)>;

struct TrainerProgress {
    int step = 0;              // 0-based step that just finished
    int total_steps = 0;
    // Wall seconds, including any wait for a viewer render this step stood
    // aside for -- what the run costs, not what the kernels cost.
    double step_latency = 0.0;
    int64_t num_splats = 0;
    int batch_size = 1;        // images the step is set to use
    std::map<std::string, float> losses;
    bool  has_validation = false;
    float val_psnr = 0.0f;
    float val_ssim = 0.0f;
    float best_val_psnr = 0.0f;
    int   best_val_step = 0;
    bool  val_has_best = false;   // false in a coarse stage: best_val_* are this check's
    int   val_stale_checks = 0;
    bool  early_stopped = false;
};

struct EvalProgress {
    int64_t completed = 0;
    int64_t total = 0;
};

// LPIPS for eval(). This library has no inference layer, so a front end built
// with one installs these (app/EvalLpips.h); without them eval() leaves LPIPS
// to reference/python/eval_lpips.py.
class LpipsScorer {
public:
    virtual ~LpipsScorer() = default;
    // The metrics score() fills, in order: "lpips_alex", "lpips_vgg".
    virtual std::vector<std::string> names() const = 0;
    // [metric][i]: preds[i] against gt, all [height, width, 3] in [0, 1].
    virtual std::vector<std::vector<float>> score(const float* gt,
                                                  const std::vector<const float*>& preds,
                                                  int width, int height) = 0;
};

struct LpipsHooks {
    // The checkpoints on disk, downloading what is missing; throws. Called by
    // setup_engine(), so a failed download stops the run before it trains.
    std::function<void(const TrainConfig&)> prepare;
    // The networks for one eval pass.
    std::function<std::unique_ptr<LpipsScorer>(const TrainConfig&)> open;
};
// Process-wide: Main.cpp installs them once, before any session starts.
void set_lpips_hooks(LpipsHooks hooks);
// Whether a run of `cfg` holds views out and scores them with LPIPS.
bool lpips_wanted(const TrainConfig& cfg);

// Marks the sky in photos; app/SkyFinder.cpp is the one the application installs.
class SkyFinder {
public:
    virtual ~SkyFinder() = default;
    // The model it would use, and that file's identity; false when no model that
    // can is on this computer.
    virtual bool installed(std::string& model, std::string& identity) = 0;
    virtual bool open(std::string& error) = 0;
    // An upright RGBA image's sky, nonzero in `sky` [w*h].
    virtual bool find(const uint8_t* rgba, int w, int h, std::vector<uint8_t>& sky,
                      std::string& error) = 0;
};
void set_sky_finder(std::function<std::unique_ptr<SkyFinder>()> make);

struct TrainerCallbacks {
    // Called after every completed step, engine mutex released.
    std::function<void(const TrainerProgress&)> on_step;

    // A dataset file went unreadable mid-run; blocks as long as the front end
    // needs. true retries the decode, false stops the run (still saving a
    // checkpoint). Unset fails the run outright, which is what a script wants.
    std::function<bool(const std::string&)> on_data_error;
};

class TrainerSession {
public:
    TrainerSession() = default;
    TrainerSession(const TrainerSession&) = delete;
    TrainerSession& operator=(const TrainerSession&) = delete;

    // Inputs. Set before check_config().
    TrainConfig cfg;
    std::string preset = "3dgs";
    // Human-readable progress/warning messages. Default (unset) = stdout.
    std::function<void(const std::string&)> log_fn;

    // Output-dir / config.json overrides, for a front-end that owns them.
    std::string out_dir_override;      // "" = derive from cfg
    // Also gates run.json (docs/run-records.md).
    bool        write_config_json = true;
    // For run.json: the front end's <dataset>/logs/train_*.log, and its version.
    std::string run_log;
    std::string app_version;
    // Where region masks are kept between runs with the same cameras, seed points and
    // region (cached_region_masks); "" computes them every run.
    std::string roi_mask_cache;

    // Filled by load_dataset().
    TrainConfig cfg_as_set;   // cfg before load_dataset() resolves it; names the run
    ParsedDataset ds;
    PostSplitCameras post;
    bool has_mask = false;
    bool has_depth = false;
    bool has_normal = false;
    bool random_seeded = false;
    // probe_alpha_masks over `ds`: [N] flags, empty when no image is a cut-out.
    std::vector<uint8_t> alpha_images;

    // Filled by setup_engine().
    std::filesystem::path out_dir;
    RunState st;
    // Step the restored checkpoint stopped at; train() starts here. 0 unless
    // setup_engine() resumed.
    int start_step = 0;

    // Filled by train(), reported in metrics.json: benchmark runs are separate
    // processes, so this is the only way they see the in-process totals.
    double training_time_s = 0.0;   // wall clock of the step loop
    double engine_vram_mb  = 0.0;   // pool high-water mark + scratch
    // Set by the front-end from viewer_upload_cameras()'s return value;
    // copied into ViewerRenderConfig::base_camera_size for the live
    // frustum-size control.
    float viewer_base_camera_size = 0.0f;

    // Coordination between the train loop, viewer render workers, and
    // front-end controls.
    std::mutex engine_mutex;
    std::atomic<bool> paused{false};
    std::atomic<bool> stop_requested{false};
    // Clear before stop_requested to end the run without writing the final
    // checkpoint: whatever the last periodic save left on disk is the result.
    std::atomic<bool> save_on_stop{true};
    // Photos read for the skybox's starting colours, 0 of 0 when not at it; the
    // dataset is loaded and settled by then. Setting `skip_sky_photos` starts it grey.
    std::atomic<int>  sky_photos_done{0};
    std::atomic<int>  sky_photos_total{0};
    std::atomic<int>  sky_photos_stage{0};   // skyprior::Params::Stage
    std::atomic<bool> skip_sky_photos{false};
    std::atomic<bool> render_pending{false};
    std::atomic<int>  cur_step{0};
    std::atomic<bool>  early_stopped{false};
    std::atomic<bool>  has_val_metrics{false};
    std::atomic<float> last_val_psnr{0.0f};
    std::atomic<float> last_val_ssim{0.0f};
    std::atomic<float> best_val_psnr{0.0f};
    std::atomic<float> best_val_ssim{0.0f};
    std::atomic<int>   best_val_step{0};

    // Throws std::runtime_error for features the managed C++ path does not
    // support; logs warnings for approximated ones.
    void check_config();

    // Parse the dataset + bake POST-split cameras. No GPU work.
    void load_dataset();
    // --partition / --partition-part: keeps one part's frames and points of a
    // freshly parsed dataset. A no-op without the flag.
    void apply_partition_config(ParsedDataset& d);
    // The region the run may grow in (data/Region.h): the partition's part,
    // --roi-region (by default the dataset's first roi/*.json), or both
    // intersected. Null for all of space.
    std::shared_ptr<const Region> roi;
    std::shared_ptr<const RegionCameras> roi_cameras;
    // The whole seed cloud (parsed frame) and which of it the part owns, kept
    // from before the partition cut it down: what the region masks project.
    std::vector<double> roi_cloud;
    std::vector<uint8_t> roi_cloud_inside;
    // Reads --roi-region into `roi`, writing back the file it picked.
    void load_region();
    RegionCameras build_region_cameras() const;
    void setup_region();

    // Create the output dir, dump config.json, reset + seed the engine,
    // set up the DataManager and bilagrid/PPISP. Requires load_dataset().
    void setup_engine();

    // The training loop. Returns when all steps ran or stop_requested was
    // set (a final checkpoint is saved either way unless steps_per_save==0
    // or save_on_stop was cleared).
    void train(const TrainerCallbacks& cb = {});

    // One step: build the EngineStepConfig for `step` and run it. This is the
    // whole of train()'s per-step work, and the reason TrainerCore exists --
    // build_step_config() is the ported logic that would otherwise drift.
    // Front-ends that keep their own loop (the Python trainer, for resume /
    // profiling / eval / debug dumps) call this instead of train(). The
    // caller must hold engine_mutex.
    std::map<std::string, float> train_step(int step);

    // Synchronous save for callers outside train(); acquires engine_mutex.
    void save_checkpoint(int step, bool full);

    // Scores the held-out views into metrics.json: l1/psnr/ssim, LPIPS when its
    // hooks are installed, and cc_ variants on the colour-corrected render.
    // Replaces the engine's DataManager, so it must run AFTER training.
    void eval(const std::function<void(const EvalProgress&)>& on_progress = {});

    // The seeds setup_engine() hands the engine, from the point cloud and/or
    // cfg.init_ply.
    SeedSplats seed_world(const ColorResolution& color);

    // Restore engine state from cfg.resume; sets start_step. Called by
    // setup_engine().
    void restore_checkpoint();

    // Wall clock of the step loop, with paused spans excluded. 0 before
    // train() starts, frozen once it returns.
    double elapsed_seconds() const;

    // Remaining wall clock, from TrainForecast's step-time model and the
    // densify schedule still to come; -1 before the first step lands.
    double eta_seconds() const;
    // The run's ETA and VRAM forecast, fed by train().
    const TrainForecast& forecast() const { return _forecast; }
    // Where the time goes: per step over the last window, or this whole run
    // with the steps still to come forecast.
    TimeBreakdown time_breakdown(bool whole_run) const;

    // The /progress response body.
    std::string progress_json();

    // Viewer wiring shared by the web viewer and the GUI viewport.
    ViewerRenderConfig make_viewer_config() const;
    ViewerHooks make_viewer_hooks();

    void log(const std::string& msg);

private:
    void setup_engine_steps();
    void train_steps(const TrainerCallbacks& cb);
    // <out_dir>/run.json. A no-op until setup_engine() has made out_dir.
    void write_run_record(const char* status, const std::string& error = {});
    std::chrono::system_clock::time_point _run_started{};
    std::string _device_name;
    bool _final_saved = false;
    // The records a run.json already in out_dir held: a resume reuses the folder.
    std::vector<JsonValue> _earlier_runs;

    // ds.points drawn at random when --random-init asks for it.
    void seed_at_random();
    void set_mask_classes(DataManagerConfig& dm) const;
    void set_downscale_cache(DataManagerConfig& dm) const;
    void set_alpha_config(DataManagerConfig& dm,
                          const std::vector<uint8_t>& alpha) const;
    // Swaps d's masks for what it shows of `roi`, ANDed with its own when
    // `own_masks`, written under `dir`. False, d untouched, without a region.
    bool apply_region_masks(ParsedDataset& d, bool own_masks, const std::filesystem::path& dir);
    skyprior::Result build_sky_prior(const std::filesystem::path& out_dir);
    // A resumed checkpoint's skybox into cfg, before anything reads the mode.
    void adopt_checkpoint_background();
    bool masks_mark_segments() const;
    // No mask marks a segment: a transparency draw would hide the whole skybox.
    void settle_background();
    // Logs training images the DataManager found fully masked: the first few by
    // name, the total when training ends. Region masks counted theirs up front.
    void report_empty_masks(const std::vector<int32_t>& found);
    bool _region_masks = false;
    int64_t _empty_masks = 0;
    // What eval and the unsplit validation views decode with: one image at a time.
    DataManagerConfig scoring_dm_config(bool masks, const std::vector<uint8_t>& alpha,
                                        const std::vector<uint8_t>& turns) const;
    // Whether `how` scores on the GPU: the arena it adds for views of
    // how.view_pixels fits beside this process and, mid-run, training's forecast peak.
    bool scores_on_device(const ViewScoring& how, bool mask, bool training) const;
    // Split cameras' validation views get a manager of their own that renders
    // them unsplit, unless eval_on_faces. After the training DataManager.
    void setup_val_views();
    std::vector<int32_t> _val_views;   // engine_val_forward's index per ds.val_indices entry

    // Bracket the train loop's pause gate so paused time stays out of
    // elapsed_seconds().
    void pause_clock_start();
    void pause_clock_stop();

    // Seconds per step over the window, or -1 while it is empty.
    double avg_step_latency() const;

    mutable std::mutex _time_mutex;                        // guards the clock
    std::chrono::steady_clock::time_point _start_time{};   // {} = not started
    std::chrono::steady_clock::time_point _end_time{};     // {} = running
    std::chrono::steady_clock::time_point _pause_start{};  // {} = not paused
    double _paused_s = 0.0;
    mutable std::mutex _progress_mutex;    // guards the latency window
    std::deque<double> _step_latencies;    // last 100, seconds
    bool _diverged_loss_reported = false;

    std::future<void> write_checkpoint(int step, bool full, bool periodic);
    void render_and_score(int64_t sources, const ViewForward& forward,
                          const ViewScoring& how, ViewScores& out);
    ValidationMetrics evaluate_validation(int completed_step);
    void prune_checkpoints();

    void observe_memory(int step, int64_t splats_ran);
    TrainForecast _forecast;
    int _batches_per_epoch = 1;
    int plan_batch_size(int64_t num_train);
    std::atomic<int> _batch_size{1};
    int _resolution_divisor = 0;   // of the last step; 0 before the first
    std::vector<std::pair<int, int>> _resolution_stages;   // (first step, divisor)
    TrainPerfLog _perf;            // log_performance, SS_TRAIN_PERF
    std::filesystem::path _perf_dir;   // this session's, under <run>/perf; empty without log_performance
    SystemRecorder _system;        // log_performance: setup_engine() to the end of train()
    std::atomic<int64_t> _live_splats{0};
    OomRisk _warned_risk = OomRisk::Low;
    size_t _sh_bytes = 0;          // observe_memory's, refreshed once a window
    std::unique_ptr<std::FILE, int (*)(std::FILE*)> _forecast_dump{nullptr, std::fclose};
};

}  // namespace spirula
