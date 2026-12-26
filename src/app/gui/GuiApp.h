#pragma once

// GuiApp -- top-level UI: screens, layout, state wiring
// between the config editor, COLMAP runner, train runner, and the native
// viewport.

#include "backend/api/BackendRuntime.h"
#include "config/TrainConfig.h"
#include "app/gui/BatchProcess.h"
#include "app/gui/ColmapRunner.h"
#include "app/gui/CommandPalette.h"
#include "app/gui/CommandRunner.h"
#include "app/gui/CompareView.h"
#include "app/gui/ExportDialog.h"
#include "app/gui/Fonts.h"
#include "app/gui/ConfigUI.h"
#include "app/gui/FileDialog.h"
#include "app/gui/FeatureWatcher.h"
#include "app/gui/FilmReel.h"
#include "app/gui/GeometryPanel.h"
#include "app/gui/PartitionPanel.h"
#include "app/gui/RoiEditor.h"
#include "app/gui/ImageCompare.h"
#include "app/gui/MatchMatrix.h"
#include "app/gui/MatchMatrixEditor.h"
#include "app/gui/PickSheet.h"
#include "app/gui/ProgressClock.h"
#include "app/gui/RunMemoryView.h"
#include "app/gui/PickSheetView.h"
#include "app/gui/PairPreview.h"
#include "app/gui/SfmProgress.h"
#include "app/gui/StepTimingView.h"
#include "app/gui/Layout.h"
#include "app/gui/LidarStep.h"
#include "app/gui/MeshRunner.h"
#include "app/gui/MeshMonitor.h"
#include "app/gui/ModelCache.h"
#include "app/gui/OwnWeightsPicker.h"
#include "app/gui/RecentList.h"
#include "app/gui/Screenshot.h"
#include "app/gui/SegmentPanel.h"
#include "app/gui/mask/MaskSession.h"
#include "app/gui/SfmOptions.h"
#include "app/gui/SourceList.h"
#include "app/gui/BagProbe.h"
#include "app/gui/SourceProbe.h"
#include "app/gui/SourcePreview.h"
#include "app/gui/StencilRows.h"
#include "app/gui/StoredViews.h"
#include "app/gui/LensTable.h"
#include "app/gui/TelemetryProbe.h"
#include "app/gui/Toasts.h"
#include "app/gui/TrackView.h"
#include "app/gui/TrainPreset.h"
#include "app/gui/TrainRunner.h"
#include "app/gui/ViewportPanel.h"
#include "data/PointCloudFile.h"
#ifdef SS_BUILD_SAM
#include "nn/Device.h"
#endif

#include <cstddef>
#include <atomic>
#include <cstdint>
#include <deque>
#include <fstream>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <set>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace gui {

// One kind of saved preset as the screen sees it: what is on disk, which one
// is in use, and what the last save or load said. `file` is "" while the
// built-in (or stock) settings are selected.
template <class T>
struct PresetPicker {
    std::vector<T> items;
    double scanned_at = -1.0;
    std::string file;
    // Which built-in is selected while `file` is empty, for the kinds that
    // have them. "" means the stock settings.
    std::string builtin;
    std::string display;
    std::string desc;
    std::string msg;          // already formatted
    bool msg_err = false;
};

class GuiApp {
public:
    static constexpr float kDefaultPanelW = 420.0f;
    static constexpr float kDefaultLogH = 150.0f;
    static constexpr float kDefaultPreviewH = 260.0f;
    static constexpr float kDefaultDsPanelW = 560.0f;
    static constexpr float kEditPanelW = 300.0f;

    GuiApp();
    ~GuiApp();

    // Draw one frame (between ImGui::NewFrame and ImGui::Render).
    void frame();
    // Something is moving without the user touching anything -- a render
    // playing back or being written -- so frames must keep coming.
    bool animating() const { return _compare.animating() || _images.animating() || _mask_editor.animating() || _source_view.animating(); }
    bool gpu_work_active() {
        return training_busy() || _runner.web_render_active() ||
               _viewport.render_work_active() || _images.render_work_active() ||
               _compare.render_work_active();
    }

    // What a script needs to know that is not on screen as a widget: the
    // screen, what is running, what is open. A JSON object body without the
    // braces, for gui::automation::set_state_source.
    std::string state_json();

    // Window close button pressed; may open a confirmation dialog instead
    // of quitting when training is in flight.
    void request_close();
    bool wants_exit() const { return _quit; }

    // What the screen is about, for the window's title: the model's file, the
    // run or the dataset. "" when nothing is open.
    std::string document_name();

    // Stop worker threads + free GL resources; call while the GL context is
    // still current.
    void shutdown();

    // The font atlas. GuiMain calls ensure() between frames -- swapping a face
    // invalidates every ImFont pointer, so it cannot happen mid-frame.
    FontSet& fonts() { return _fonts; }

    // The window's content scale, from GLFW. The interface size is this times
    // the user's preference (or times a factor read off the window, which is
    // the default).
    void set_dpi_scale(float s) { _scale.set_dpi(s); }

private:
    enum class Screen { Home, NewDataset, Train, Viewer, Batch, Mesh };
    enum class PickAction {
        None, OpenDataset, SourceImages, SourceVideo, SourceDataset,
        SourceReplace, Workspace,
        OutputPrefix, VocabTree, MaskModelFile, SplatFile,
        PresetFile, DatasetPresetFile, MeshPresetFile, PresetSaveFolder,
        BatchDataset, BatchOutput, BatchPresetFile, BatchDatasetPresetFile,
        BatchMeshPresetFile, BatchSourceImages, BatchSourceVideo, BatchModel,
        MeshSource, MeshPhotos, MeshOutput, AddSplatFile, SplatFolder,
        EditSaveFile, EditSaveFolder, RenderProjectSave, RenderProjectOpen,
        RenderOutput, RenderAddModel, RenderBackground, StencilFile, SeedPointcloud,
        ConfigPath, LidarSource, ResumeRun, SourceLut, ExportOutput, OwnWeights
    };
    // Which reconstruction back end the New Dataset screen runs.
    enum class Engine { BuiltIn, Colmap };
    // Which question the "stop training?" confirmation asks; _pending_then is
    // what runs once the stop lands. StopHere is the Stop button, so "without
    // saving" is offered on every route out of a run.
    enum class Pending {
        None, GoHome, OpenDataset, OpenSplat, Quit, StartBatch, StopHere, Leave
    };
    // Work a screen runs that leaving it would stop; training has its own modal.
    enum class Work { None, Dataset, Meshing, Render, Batch };
    // The viewer's depth: a render can sit over an edit, an edit over viewing.
    enum class ViewMode { View, Edit, Render };
    // A dataset and the folders a run read it with, which a link hands on.
    struct DatasetFolders {
        std::string dir, image_dir, mask_dir;
        bool mask_flipped = false;
    };
    // The links a screen's header offers for one dataset (draw_dataset_links).
    enum DatasetLink : unsigned {
        kLinkDataset = 1, kLinkTrain = 2, kLinkEdit = 4, kLinkDense = 8,
        kLinkMasks = 16, kLinkRegion = 32, kLinkPartition = 64, kLinkMesh = 128,
    };

    // ---- persistence (recents + tool paths) ----
    static std::string settings_path();
    void load_settings();
    void save_settings();
    // Onto the recent list, and saved. By value: callers pass paths out of
    // that list, which this reorders.
    void remember(RecentKind kind, std::string path);
    // Which remembered directory a pick starts from. Several actions share one
    // key -- a dataset is a dataset wherever it is picked -- and the mode is
    // what separates the two things SourceReplace picks.
    static const char* dir_key(PickAction a, FileDialog::Mode m);
    // Where the next pick of `key` starts: the PARENT of `path`, since the
    // next scene or model of a kind is usually its sibling, not inside it.
    void remember_dir(const std::string& key, const std::string& path);
    // Arm the dialog for `a`. It opens in `start_dir`, or where a pick of the
    // same kind last landed when that is empty.
    void open_pick(PickAction a, const std::string& title,
                   FileDialog::Mode mode,
                   const std::vector<std::string>& extensions = {},
                   const std::string& start_dir = "", bool multi = false,
                   const std::string& suggested_name = {});

    // ---- actions ----

    static DatasetFolders saved_dataset_folders(const std::string& dir);
    DatasetFolders resolve_dataset_folders(const std::string& dir) const;
    void remember_dataset_folders(const DatasetFolders& f, bool save = true);
    void forget_dataset_folders(const std::string& dir);

    // By value: callers pass paths out of _recent, which remember() reorders.
    // `keep_log` keeps a reconstruction handoff's build log; `seed` is the
    // cloud the editor just wrote, which the run then starts from.
    void open_dataset(std::string dir, std::string image_dir = "",
                      std::string mask_dir = "", bool mask_flipped = false,
                      bool keep_log = false, std::string seed = "");
    // Route for user-initiated opens: confirms first when training.
    void request_open_dataset(std::string dir);
    void request_open_dataset(const DatasetFolders& f, bool keep_log = false);
    // The Create Dataset screen on a dataset that already exists, inputs and
    // settings from its record when it has one.
    void open_dataset_screen(const std::string& dir);

    // The comparison panes, with the editing or render panel beside them.
    void draw_compare_panes();
    void open_render_output_pick(const std::string& start, const std::string& suggested);

    // The viewer screen: a splat file (or a checkpoint / run directory) opened
    // for looking at. Takes the engine over, so it goes through the same
    // confirmation as any other session-destroying action.
    void open_splat(std::string path);
    void request_open_splat(std::string path);
    // Another model beside the ones already open, in the same view.
    void add_splat(std::string path);
    // Give the engine back and leave the screen. Called before anything that
    // needs the engine for itself.
    void close_splat();
    // Close GPU-backed previews before another native handoff.
    void close_native_previews();
    // close_native_previews(), and the mask editor releases its SAM session.
    void stop_inference_users();

public:
    // Drag-and-drop entry (GLFW drop callback, main thread): auto-detects
    // whether each path is an SfM dataset folder, a folder of photos, or a
    // video file, and routes them like the corresponding Home-screen action.
    // Several videos dropped together become several inputs of one dataset.
    void handle_drop(const std::vector<std::string>& paths);

private:
    // ---- moving between screens (Navigation.cpp) ----
    // The screen change itself: what the old screen held is released, and a
    // screen already in the history is returned to, so Back never cycles.
    void go_to(Screen s);
    // A change made for the user rather than by them (a batch moving on to
    // its next step): the way back stays as it was, unless the list is left.
    void follow_to(Screen s);
    // Every user route off the current screen: unsaved viewer edits and the
    // screen's running work are asked about first, then `go` runs.
    void request_leave(Screen to, std::function<void()> go,
                       Pending reason = Pending::Leave);
    void request_screen(Screen s);
    void request_go_home();
    // The previous screen, or one step out of the viewer's edit or render.
    void request_back();
    Screen back_target() const;
    // Where request_back() goes, as the button names it.
    const spirula::i18n::Msg& back_name() const;
    static const spirula::i18n::Msg& screen_name(Screen s);
    ViewMode viewer_mode() const;
    // What the viewer shows, noted as it is left, and opened again by Back.
    void remember_viewer();
    void reopen_viewer();
    // The edit or render a model was being opened for, dropped with the open.
    void forget_open_intents();
    Work screen_work(Screen s) const;
    // Switching between a running batch's list and the screen of its task.
    bool batch_view_switch(Screen to) const;
    void stop_work(Work w);
    // What quitting would stop, besides training.
    std::vector<const spirula::i18n::Msg*> running_work() const;
    // ---- the header row and the modals behind it (NavHeader.cpp) ----
    // Back, the screen's name, then `links` to where its work goes next.
    // The caller continues the row with its own controls.
    void draw_screen_header(const spirula::i18n::Msg* title,
                            const std::function<void()>& links = {},
                            bool enabled = true);
    // `reserve`: the width the caller keeps at the row's right end. kLinkMesh
    // meshes `model`; the others need a dataset in `f`.
    void draw_dataset_links(const DatasetFolders& f, unsigned links, float reserve = 0.0f,
                            const std::string& model = {});
    void draw_viewer_links(float reserve);
    void draw_leave_modal();
    void draw_quit_modal();
    void handle_back_input();
    void apply_preset(const std::string& preset);
    // A preset the user saved (or a run's config.json). Replaces the whole
    // config the way a built-in preset does, but keeps the GUI-owned context
    // -- which dataset is open, where its runs go.
    void apply_user_preset(const TrainPreset& p);
    // Read `path` and apply it. Reports the outcome in the preset panel and
    // the log rather than throwing; refuses while training, because applying
    // one re-parses the dataset and would take the running session down.
    void load_preset_file(const std::string& path);
    // Re-scan each kind's preset folder, rate-limited: these run while a
    // dropdown is open.
    void refresh_presets();
    void refresh_dataset_presets();
    void refresh_mesh_presets();

    // ---- dataset and meshing presets ----
    // The New Dataset screen's settings as a preset carries them, and back.
    // Applying one never touches the inputs or the output folder.
    DatasetSettings capture_dataset_settings() const;
    void apply_dataset_settings(const DatasetSettings& s);
    void apply_dataset_preset(const DatasetPreset& p);
    // A built-in, which is the capture's own answers with the preset's over
    // them -- and then the one question only the frames can settle.
    void apply_dataset_builtin(const std::string& name);
    // ... and again once the inputs change, so the order they were picked in
    // does not decide which of the two wins.
    void reapply_dataset_builtin();
    void load_dataset_preset_file(const std::string& path);
    // Meshing, the same way: the model, its photographs and the output path
    // are what the preset is applied TO.
    void apply_mesh_preset(const MeshPreset& p);
    void load_mesh_preset_file(const std::string& path);
    // The picker a screen draws above its options: combo, save, load, delete.
    void draw_dataset_preset_picker();
    void draw_mesh_preset_picker();
    // Arm the shared save dialog for `kind`, seeded from what is on screen.
    void open_preset_save(PresetKind kind);
    void start_training();
    // The run's folder name from the Run name field, as the trainer builds it.
    std::string run_folder_name(const std::string& time);
    // ---- screenshots (defined in Screenshot.cpp) ----
    // The button and its settings popup, ending `right` px from the row's end.
    void draw_screenshot_controls(float right);
    void take_screenshot();
    // The viewer's: every splat pane, each beside its own dataset.
    void draw_viewer_screenshot_controls();
    void take_viewer_screenshots();
    // The shared "..." popup, and the log lines of writes that finished.
    void draw_screenshot_settings();
    void poll_screenshot_jobs();

    // Everything that renders from the training session, released together.
    // Every path that replaces or destroys the session goes through this.
    void detach_session_views();
    // Hand a config to the runner. Everything a new session invalidates --
    // the splat viewer holding the engine, the viewport's render worker --
    // is released here, so both the Start button and the batch queue go
    // through it.
    void launch_training(const TrainConfig& cfg, const std::string& preset,
                         const std::string& out_dir = "");
    bool training_busy() const;   // Preparing or Training

    // ---- batch ----
    // Append a row that trains this dataset, seeded with the preset the
    // trainer screen is on. Shared by the picker, recents and the drop handler.
    void add_batch_row(const std::string& dataset);
    // ... and one that builds a dataset from these inputs, or meshes a model.
    void add_batch_source_row(const std::vector<std::string>& sources);
    void add_batch_mesh_row(const std::string& model);
    // The training run a new row (or a new run on one) starts with: whatever
    // the trainer screen is on, its region too when `dataset` is open there.
    BatchRun batch_run_on_screen(const std::string& dataset = {}) const;
    void batch_edited();                    // persist, and re-check
    void save_batch();
    // Pre-flight every row. Cheap enough (a few stats and a small JSON per
    // preset) that nothing waits for a button: check_batch_if_stale() runs it
    // whenever an edit or a couple of seconds have gone by.
    void check_batch();
    void check_batch_if_stale();
    BatchCapabilities batch_capabilities() const;
    void request_start_batch(bool skip_invalid);
    void start_batch(bool skip_invalid);
    // Called once per frame while a batch is live: records the task that just
    // finished and launches the next one.
    void advance_batch();
    // Is the runner that owns this stage still working?
    bool batch_stage_busy(BatchStage stage) const;
    // Record the finished task, and skip what depended on it.
    void record_batch_task();
    bool launch_batch_task(BatchTask& task);
    bool launch_batch_dataset(BatchTask& task, const BatchRow& row);
    bool launch_batch_train(BatchTask& task, const BatchRow& row);
    bool launch_batch_mesh(BatchTask& task, const BatchRow& row);
    // The dataset / model a task reads, from what its row has produced so far.
    const BatchTask* batch_task_of(int row, BatchStage stage, int variant) const;
    void fail_batch_task(BatchTask& task, const std::string& error);
    void finish_batch();
    // Give up on the queue without waiting for the current task (the stop
    // confirmation took the session away).
    void cancel_batch();
    // Show the screen the running stage belongs to, unless the user has
    // walked off to look at something else.
    void follow_batch_screen(BatchStage stage);

    // ---- dataset creation ----
    // Which engines this build and this machine can actually offer.
    bool builtin_sfm_available() const;
    bool colmap_available() const;
    Engine effective_engine() const;
    void draw_pano360_options();
    void draw_frames_advanced();
    void draw_pano360_rows(const std::vector<size_t>& rows, float& combo_w,
                           const std::function<void(const char*, size_t, bool, bool)>& combo,
                           const std::function<void(size_t, bool)>& size_box);
    bool dataset_busy() const;
    bool native_work_busy() const;
    // Which step a running job is on, or nullptr when none is. Both runners
    // report through the same object, so the screen reads one thing.
    RunProgress* dataset_steps();
    // Has the running job already read what `s` decides? A section of the form
    // is greyed only once the step that consumes it has started -- the whole
    // form used to grey the moment a run began, which left nothing to do for
    // the twenty minutes a capture takes to extract.
    bool dataset_locked(Stage s);
    void start_dataset_job();
    void cancel_dataset_job();
    // Push edits made while a job runs into the runner, which takes each half
    // as it reaches it (SfmRunner::update).
    void update_dataset_job();
    void advance_dataset_training();
    void poll_dataset_finish_command();
    // Copies the panel-level state into whichever job struct will run.
    void sync_dataset_jobs();
    // The selected checkpoint and detector; empty paths until both are here.
    MaskModelFiles selected_mask_model() const;
    // Fetch them, and whether a run would need them and not
    // find them. `detector_id` is ignored for an entry that takes none.
    void request_model_download(const std::string& id, const std::string& detector_id);
    bool mask_model_missing() const;
    bool mask_model_missing(bool enable, const std::vector<PrepInput>& inputs) const;
    // What is missing and the button that fetches it, or its download's bar.
    void draw_model_fetch(FileDownload& dl, const spirula::i18n::Msg& missing,
                          const spirula::i18n::Msg& get, const std::function<void()>& request);

    // A batch chooses every weights file its rows need, once, before the first row
    // starts, then fetches what is missing, then starts. Never mid-batch.
    struct BatchFetchPlan {
        std::vector<std::pair<std::string, std::string>> masks;      // model id, detector id
        std::vector<std::string> geometries;
        std::vector<size_t> fetchers;                                // _batch_fetchers still to run
        std::vector<std::string> own;                                // weights files to choose
        bool empty() const {
            return masks.empty() && geometries.empty() && fetchers.empty() && own.empty();
        }
    };
    // A download a batch needs beyond the masking and geometry checkpoints. A
    // feature registers one; the plan and the pump know no feature by name.
    struct BatchFetcher {
        // True when `needs` calls for a download that is not on disk yet.
        std::function<bool(const BatchModelNeeds& needs)> due;
        std::function<FileDownload*()> active;   // its download while it runs, else null
        std::function<void()> start;             // begins it
    };
    void add_batch_fetcher(BatchFetcher f) { _batch_fetchers.push_back(std::move(f)); }
    std::vector<BatchFetcher> _batch_fetchers;
    BatchFetchPlan batch_fetch_plan() const;
    void begin_batch(bool skip_invalid);
    void pump_batch_fetch();

    // ---- the frame around every screen (Shell.cpp) ----
    void draw_menu_bar();
    // The workspaces down the left edge, and the settings button under them.
    void draw_rail(float height);
    // Where a workspace's rail button goes: its screen, or a picker first
    // when there is nothing for it to show yet.
    void open_workspace(Screen s);
    bool workspace_working(Screen s) const;
    // A run that holds the device cannot be joined by a new dataset run, and a
    // run being prepared cannot be left.
    bool workspace_blocked(Screen s) const;
    // The workspaces in rail order, for the rail, the palette and Cmd+1..6.
    struct WorkspaceDef {
        Screen screen;
        const spirula::i18n::Msg* name;
        Icon icon;
    };
    static const std::vector<WorkspaceDef>& workspaces();
    // The Settings window (SettingsWindow.cpp): the View, language and GPU
    // menus' choices, and the interface's look.
    void draw_settings_window();
    void draw_cpu_threads();
    int _settings_section = 0;
    bool _settings_shown = false;
    // gui.conf's cpu_threads=; --cpu-threads or SS_CPU_THREADS can override it until changed here.
    unsigned _cpu_threads = 0;
    // What is running and how far it has got, the GPU, and the log switch.
    void draw_status_bar();
    float status_bar_height() const;

    // ---- the command palette and keyboard shortcuts (Commands.cpp) ----
    // The window-wide keys; none of them while a popup or dialog is up.
    void handle_shortcuts();
    std::vector<PaletteEntry> palette_entries();
    void draw_shortcuts_help();
    void draw_shortcut_table();
    // The panels back to their first sizes, both shown.
    void reset_panel_sizes();
    CommandPalette _palette;
    bool _shortcuts_open = false;
    bool _open_settings = false;   // asked for this frame; opened by draw_settings_window

    // ---- notes when work ends, and the Activity list (Activity.cpp) ----
    // Dataset, mesh and render ends; training's is in frame(), the batch's
    // in finish_batch(). A batch's own jobs make no notes.
    void poll_toasts();
    void draw_activity_popup();
    bool toasts_quiet() const;
    Toasts _toasts;
    bool _toast_dataset_busy = false;
    uint64_t _toast_mesh_run = 0;
    double _batch_quiet_until = 0.0;

    // ---- screens ----
    void draw_home();
    void draw_home_banner(float avail, float indent);
    // The recent list under its tabs. `scroll`: in a scrolling child of its
    // own, filling the space left; otherwise inline, as tall as it is.
    void draw_home_recent(bool scroll);
    // One entry as two lines; true when clicked. `badge` names its kind.
    bool draw_recent_row(const RecentItem& item, bool badge);
    void draw_recent_menu(const RecentItem& item, int tab_kind);
    // An entry's own action. By value: every one of them reorders the list.
    void open_recent(RecentItem item);
    // A workspace with nothing in it: what belongs here, the `ways` to fill
    // it (the first leads), and the recent items of `kinds`, which open there.
    struct EmptyWay {
        const spirula::i18n::Msg* label;
        Icon icon;
        std::function<void()> go;
        bool disabled = false;
    };
    void draw_empty_workspace(Icon icon, const spirula::i18n::Msg& title,
                              const spirula::i18n::Msg& body, const std::vector<EmptyWay>& ways,
                              std::initializer_list<RecentKind> kinds);
    // A reconstruction while something else holds the device -- unless it is
    // the one running, whose screen it already is.
    bool recent_blocked(const RecentItem& item) const;
    // A dataset run's output folder back on the screen that built it: its
    // inputs from the folder's record, and its settings once the panel
    // arrives there (draw_dataset_form).
    void open_reconstruction(const std::string& workspace);
    // Drop what is gone from the list, at most every few seconds and never
    // on this thread.
    void probe_recent();
    void draw_new_dataset();
    void draw_dataset_source();       // input list / output / resume
    void draw_source_lut(size_t input);
    void draw_sensor_toggles(PrepInput& s);
    void draw_dataset_basics();       // the four or five knobs a beginner needs
    void draw_source_cameras();       // one lens per input, when there are several
    void draw_rig_kinds(const std::vector<CameraGroup>& groups,
                        const std::vector<std::string>& names);
    // The line under a lens picker when the input contradicts the model, a
    // panorama model on frames that are not 2:1 or an ordinary lens on dual
    // fisheye; silent unless it is sure. True when it drew one.
    bool draw_lens_warning(const std::string& path, bool is_video,
                           const std::string& model, bool builtin);
    // First photograph in a folder, or one frame of a video. Probed once per
    // path (an image header, or one `ffmpeg -i`) and remembered.
    bool input_pixel_size(const std::string& path, bool is_video,
                          int& w, int& h);
    // What the masking options edit: the inputs and switches it is handed.
    struct MaskingPanel {
        std::vector<PrepInput>* inputs = nullptr;
        bool* enable = nullptr;
        bool* border = nullptr;
        bool* features = nullptr;       // null: no reconstruction to keep them from
        int* preview_input = nullptr;
        std::string* frame_shapes = nullptr;
        bool fit_lens_border = true;    // ticking the stencil fits a fisheye rim
        bool preview_ready = true;      // frames to try the mask on
        const spirula::i18n::Msg* preview_wait = nullptr;   // why not, when not
        std::function<void()> open_preview;
    };
    MaskingPanel dataset_masking_panel();
    // The checkpoint picker of the dataset screen, also offered in the panel.
    void draw_dataset_model_picker();
    void open_segment(const PreviewSource& src,
                      std::optional<PreviewFrame> initial = std::nullopt);
    void draw_masking_options(const MaskingPanel& p);
    // A class model's settings, which are boxes to tick: no polarity, words or clicks.
    void draw_class_masking();
    // The job's mask_* fields from the shared settings; `mask_enable` excepted.
    void fill_masking(PrepJob& prep) const;
    std::string resolved_worker_devices() const;
#ifdef SS_BUILD_SAM
    void draw_additional_gpus();
#endif
    void draw_geometry_options();
    // Opens the geometry preview on the output folder when it already holds a
    // reconstruction -- the only case where the real cameras are known -- and
    // on the input the mask combo points at otherwise.
    void open_geometry_preview();
    // Choose the selected model's weights file, or fetch Marigold's install.
    void request_geometry_download();
    bool geometry_model_missing() const;
    // How a file chosen for `own` may move the model selection; empty for
    // Marigold's anchor.
    OwnWeightsSwitch geometry_weights_switch(const std::string& own);
    // The same for the learned frontend: ALIKED's detector and matcher are
    // downloads (src/aliked/model/Fetch.h), LoMa's and FlexGlue's the user's files.
    void request_feature_download();
    bool feature_model_missing() const;
    OwnWeightsSwitch feature_weights_switch();
    // The step list and its bars, in place of the one stage line.
    void draw_dataset_steps();
    void draw_scan_view(float h);
    void draw_sharpness_view(float h);
    void continue_frame_review();
    // The form and the button that acts on it, `height` tall.
    void draw_dataset_form(float height, bool running);
    // The frames / match map / model area, and the poll that feeds it from what
    // the running child writes. `height` of 0 means "as tall as the splitter
    // says", which is what the one-column layout uses.
    void draw_dataset_preview(float height);
    bool preview_has_content() const;
    // Points the run's views at the output folder: at the run making it, or
    // else at what is on disk there.
    void sync_run_views();
    void load_stored_views();
    void show_model(LiveModel m, const std::string& key);
    // The files the match map and its pair view read.
    struct ViewPaths {
        std::string images, masks, features, matches, live_matches;
    };
    ViewPaths view_paths();
    void poll_sfm_progress();
    void poll_dense_progress();
    // Which of the three the running step implies, or -1 for none.
    int preview_for_stage();
    // Release everything the preview holds -- GL buffers, the watcher thread,
    // the snapshot. Called when the screen is left and at shutdown.
    // `keep_tracks` leaves the camera tracks to a run over the same frames.
    void reset_dataset_preview(bool sweep = true, bool keep_tracks = false);
    // The views alone: an open mask or geometry preview stays.
    void clear_run_views(bool keep_tracks = false);
    // "Re-run masking only" and friends: what probe_workspace already knows,
    // as the actions it implies.
    void draw_dataset_rerun(const WorkspaceState& prior);
    void open_mask_editor(const std::string& workspace, const std::string& image_dir,
                          const std::string& mask_dir, bool mask_flipped);
    // Throwing the whole project away rather than one step of it: the run's
    // own files, and the options, each on its own button.
    void draw_dataset_reset();
    void draw_clear_project_modal();
    // Turning "keep intermediate files" OFF is the one option here that
    // destroys work: it is what makes a cancelled run resumable.
    void draw_drop_intermediate_modal();
    // What pressing the button will reuse and redo (DatasetPlan.h), from the
    // panel as it stands; `exact` forces a fresh source inventory check.
    const DatasetPlan& dataset_plan(bool exact = false);
    std::vector<std::string> dataset_source_identities(const PrepJob& prep,
                                                       const WorkspaceState& ws, bool exact);
    void draw_dataset_plan(const DatasetPlan& plan);
    bool draw_plan_rows(const DatasetPlan& plan, bool interactive);
    // A rebuild nobody asked for -- the frames or the reconstruction differ
    // from the panel -- is confirmed first, with the option to keep them.
    void draw_rebuild_confirm_modal();
    // The settings the output folder's record says built it, onto the panel:
    // when the folder changes, and from the plan's own button.
    void restore_from_record(bool announce);
    void restore_record_rows(const DatasetRecord& rec);
    // The re-dos and the stages kept or forced: one run's worth each.
    void forget_redo_requests();
    // Everything start_dataset_job does once the confirmation is settled.
    // False when the run did not start (busy, or the device could not be frozen).
    bool launch_dataset_job();
    // An existing dataset as an input: its images/ become the source and the
    // folder itself the output, so the run adds to it instead of building a
    // copy beside it.
    void add_existing_dataset(const std::string& dir);
    void add_dataset_folder(const std::string& dir);
    // Every option back to what a freshly picked input would have given it.
    // The inputs, the output folder and the mask prompt are not options.
    void reset_recon_options();
    // What one input's lenses are fitted with and start from, for the geometry preview.
    PreviewLenses preview_lenses(size_t input);
    // What the output folder holds, at 1 Hz rather than per frame: the answer
    // now costs a directory scan (a Metashape export is found by extension).
    const WorkspaceState& workspace_state();
    // How a panel must read one input's frames: the decoder the run will use,
    // and the FrameLook it will write them with.
    PreviewSource preview_source(size_t input) const;
    // The same for any input, `lut` the one its frames go through.
    PreviewSource preview_source_for(const PrepInput& in, const std::string& lut) const;
    // Opens "Try the mask" on the input the combo points at, which is also the
    // input whose clicks and stencil it edits.
    void open_mask_preview();
    void draw_color_space_options(bool with_point_color);
    void draw_sfm_advanced(bool locked);
    void draw_lens_table();
    std::vector<LensResolved> resolve_lens_table(const std::vector<LensRow>& rows);
    // The table's rows, a photo folder split as the run will split it.
    std::vector<LensRow> lens_table_rows();
    void draw_dataset_finish_command();
    void draw_feature_download();
    void draw_colmap_options(bool locked);
    void draw_tool_locations();
    void draw_language_menu();       // the picker, and the CJK font prompt
    void draw_font_offer(float wrap);   // that prompt, wrapped at `wrap` (0: the window)
    void draw_train();
    void draw_viewer();
    void draw_mesh();
    void draw_mesh_options();
    // Set the meshing source (and derive the output name from it). Shared by
    // the picker, the drop handler and the "mesh this run" shortcut.
    void set_mesh_source(const std::string& path);
    void start_meshing();
    // LiDAR scans on the dataset screen (LidarSources.cpp): rows laid out as
    // the inputs' above them, and the switches a run with them has.
    void draw_lidar_rows(float path_w, bool one_line);
    void draw_lidar_options();
    void add_lidar_sources(const std::vector<std::string>& paths);
    void replace_lidar_source(size_t i, const std::string& path);
    void clear_lidar_sources();
    // An XGRIDS export picked as a dataset: its fisheye model, its LAS, its
    // masks the other way round. False when `dir` is no such export.
    bool add_xgrids_export(const std::string& dir);
    // E57 / LAS / LAZ by name; a PLY says in its header, and is a scan where
    // a dataset is being put together and something to look at elsewhere.
    static bool is_lidar_drop(const std::string& path);
    std::vector<std::string> raw_inputs(const std::vector<std::string>& paths);
    static bool ply_is_point_cloud(const std::string& path);
    // The scans' photographs are the only images and could keep their poses.
    bool scanner_poses_offered() const;
    LidarJob lidar_job() const;
    // The input list emptied for a different capture, with what was decided
    // about it; the scans stay.
    void clear_sources();
    // Would the run about to start actually get cameras? Resolves the dataset
    // the way the child does -- the folder typed here, else the `data` entry
    // in the run's config.json -- so the screen can warn BEFORE the run that
    // the mesh is about to be the density-only, much rougher kind. Touches
    // the disk, so the answer is cached until the source or folder changes.
    bool mesh_dataset_found();
    // Load whatever the run wrote, plus the model it came from, into the two
    // preview panels. No-op (mesh side only) while training holds the engine.
    void open_mesh_preview();
    void close_mesh_preview();
    // On the viewer over a finished mesh: what the run made, and which of its
    // files are shown.
    void draw_mesh_result();
    void draw_batch();
    void draw_batch_rows();
    void draw_batch_row(BatchRow& row, int index, int& remove, int& move);
    void draw_batch_row_dataset(BatchRow& row, int index);
    void draw_batch_row_train(BatchRow& row, int index);
    void draw_batch_row_mesh(BatchRow& row, int index);
    // The dataset folder: written by the Dataset stage, read by the Train
    // stage, so one field serves both and they cannot disagree.
    void draw_batch_row_common_dataset(BatchRow& row, int index);
    // The one-line summary on a collapsed row: what it does, to what.
    std::string batch_row_summary(const BatchRow& row) const;
    // The built-in / saved picker one stage of one row uses. True when the
    // choice moved.
    bool draw_batch_train_preset(BatchPreset& p, const char* id, int row, int slot);
    // A non-empty `roi_dataset` adds the region column, choosing among `roi_files`.
    bool draw_batch_run(BatchRun& run, int row, int slot, bool meshing,
                        const std::string& roi_dataset = {},
                        const std::vector<std::string>& roi_files = {});
    bool draw_batch_run_roi(BatchRun& run, const std::string& dataset,
                            const std::vector<std::string>& files, float width);
    // The colour and format sets a row writes, over what its preset says.
    bool draw_batch_mesh_outputs(BatchMeshOptions& mesh);
    void draw_batch_issues();
    void draw_batch_plan();          // the tasks a start would run, in order
    // What is running, as bars: the queue, the task, and how long each has
    // left. Drawn on the batch screen and on whichever work screen the
    // running task belongs to, so neither has to be guessed from the other.
    void draw_batch_progress();
    void draw_batch_stop_buttons();
    // Stop the queue and cancel the task it is running.
    void stop_batch_now();
    // The runner's progress and ETA. Negative values indicate unknowns.
    float batch_task_fraction(double& remaining);
    double batch_task_elapsed() const;
    ProgressClock _batch_queue_clock, _batch_task_clock;
    ProgressClock _train_clock, _eval_clock;
    double tick_train_clock(TrainRunner::Phase phase, const spirula::TrainerProgress& p);
    int _batch_clock_task = -1;
    // The row the running task belongs to, null when nothing is running.
    // `_batch_current` indexes the TASKS, which outnumber the rows.
    const BatchRow* batch_running_row() const;
    // The command the queue runs when it is over: the field and its Test
    // button, and starting it with a message.
    void draw_batch_command();
    void run_batch_command(const std::string& message);
    // A finished queue's command or a run's --finish-command, one at a time,
    // and what it printed and how it ended.
    void run_finish_command(const std::string& command, const std::string& message);
    void poll_finish_command();
    const spirula::i18n::Msg& batch_stage_name(BatchStage s) const;
    void draw_train_settings();      // left panel
    void draw_device_issue_banner();
    // Native picker and frozen identity, available from shared settings/View menu.
    void draw_engine_device_picker(bool busy);
    void draw_device_picker(bool as_menu = false);
    // Lists the native devices once per session. Enumeration is side-effect
    // free (a throwaway Vulkan instance) and never creates a logical device.
    void load_native_devices();
    // Resolve and register the canonical UUID without creating the inference
    // context; reject later conflicting requests as restart-required.
    bool freeze_native_device();
    bool freeze_cuda_device();
    // Copies the frozen UUID into every native job field this session owns, so
    // one choice reaches the dataset, mask/geometry previews, reconstruction,
    // geometry child and mesh child. Called from the freeze point.
    void propagate_frozen_device();
    bool draw_preset_picker();       // built-in + saved presets; true once one applies
    void draw_preset_save_modal();
    void draw_preset_delete_modal();
    void draw_basic_options();
    void draw_train_controls();
    void draw_metrics();
    void draw_train_hud();
    void draw_status_strip();
    // Right-aligned VRAM readout on the status strip; x0/avail describe the
    // strip's content region (window-local left edge and width).
    void draw_vram_readout(float x0, float avail);
    // "details" beside the step rate: where the time goes, on hover and pinned.
    void draw_timing_link();
    SavingsContext savings_context(const spirula::TrainerSession& session) const;

    // ---- layout ----
    // The height the log panel gets when `avail` vertical pixels are shared
    // between a screen's body, the splitter and the log. 0 when it is hidden.
    // Never more than 60% of what there is, so a short window still shows the
    // screen; the body is a scrolling child and takes the rest.
    float log_height(float avail) const;
    // The body height to hand BeginChild, given what log_height() returned.
    static float body_height(float log_h);
    // The splitter and then the panel. Call after the body child has ended.
    void draw_log_panel(float height);
    void draw_confirm_modal();
    // A stopped run, continued: its own config.json, as `spirula train --resume` builds it.
    void open_resume(const std::string& path);
    void draw_resume_error();
    // Start pressed with a run name whose folder exists: overwrite, _2, or back.
    void draw_run_dir_exists();
    std::string _run_dir_taken, _run_dir_free;
    bool _open_run_dir_exists = false;
    void draw_data_error_modal();
    void handle_dialog_result(const std::vector<std::string>& paths);
    // Take paths onto the input list; `replace` clears a fresh pick's inputs.
    // Sets defaults and the output folder; false means no input was accepted.
    bool add_sources(const std::vector<std::string>& paths, bool replace);
    void replace_source(size_t input, const std::string& path);
    // Re-derive what is a function of the list: the sub-folder each input's
    // images go into, and the default workspace.
    void refresh_sources();
    void pump_source_probes();
    // A bag's scan into its row: its lens count, frame size and first rig.
    void adopt_bag_scan(PrepInput& s, std::shared_ptr<const spirula::rosbag::BagScan> scan);
    void mark_source_metadata_dirty();
    void rescan_found_masks();
    // Did any input arrive with masks of its own?
    bool any_found_masks() const;
    // Adopt the EXR colour space when the pictures are EXRs, unless the user
    // has already set one by hand.
    void run_pending_if_stopped();
    void append_logs();
    void log(const std::string& s, bool detail = false);
    // The full panel snapshot, written at the top of each run's log file
    // before the separator that the timestamped log lines follow.
    void write_run_settings(std::ofstream& f);
    // The only way to empty the log: _log_shown indexes into _log, so a
    // bare _log.clear() leaves the panel dereferencing stale indices.
    void clear_log();

    Screen _screen = Screen::Home;
    // A new screen fades in; the rail's highlight slides to it (pixels from
    // the rail's top, -1 before the first frame).
    Screen _shown_screen = Screen::Home;
    float _screen_fade = 1.0f;
    float _rail_mark_y = -1.0f, _rail_mark_h = 0.0f;
    // The way back: the screens that led here, the most recent last.
    std::vector<Screen> _nav_back;
    // What the viewer was opened into; Back steps out of anything deeper.
    ViewMode _viewer_base_mode = ViewMode::View;
    // What the viewer showed when a link or Back left it.
    struct ViewerReopen {
        std::vector<std::string> paths;
        bool mesh = false;
    } _viewer_reopen;
    // The leave confirmation for work other than training, and the one at quit.
    struct LeaveAsk {
        Work work = Work::None;
        std::function<void()> go;
        bool open = false, shown = false;
    } _leave_ask;
    bool _quit_ask = false, _quit_shown = false;
    // What one of the train screen's links needs to know about its dataset,
    // probed at most once a second.
    struct DatasetProbe {
        std::string key;
        double at = -1.0;
        bool sparse = false, masks = false;
    } _train_probe;
    const DatasetProbe& train_dataset_probe();
    // The dataset behind the viewer's main pane, cached by the path it opened.
    struct ViewerDataset {
        std::string asked;
        DatasetFolders f;
        bool sparse = false;
    } _viewer_ds;
    const ViewerDataset& viewer_dataset();
    // Which save target the editor's file picker was armed for, and whether
    // the next model opened is being opened in order to edit it.
    int _edit_save_target = 0;
    bool _edit_after_open = false;
    // The dataset screen's run behind a sparse edit it opened: its photos and
    // masks may live outside the dataset, and training the edit needs them.
    DatasetFolders _sparse_edit_src;
    // Progressive splat budget: the mode and one box per resolution stage.
    void draw_splat_budget(float w);
    int64_t starting_points();
    std::string _seed_count_path;
    int64_t _seed_count = -1;
    std::filesystem::file_time_type _seed_count_time{};
    // A dataset already in the output folder, read the way a run would read it.
    DatasetFolders workspace_folders(const WorkspaceState& prior) const;
    // The dataset the screen's run made or found, and which links it offers;
    // 0 when there is none yet.
    unsigned dataset_screen_links(DatasetFolders& f);
    // A saved edit on its way to the trainer: the dataset to open, the one it
    // was edited from, and the cloud to start from. Taken up at the top of the
    // next frame, outside the edit session that asked for it.
    std::string _edit_train_dataset, _edit_train_source, _edit_train_seed;
    void open_edited_dataset();
    // The same, for a model opened in order to render it.
    bool _render_after_open = false;
    std::string _render_project_after_open;
    bool open_render_project(const std::string& path);
    // Quitting with unsaved edits: the question is asked before the training
    // one, because the answer decides whether anything is written at all.
    bool _edit_exit_confirm = false;
    void draw_edit_exit_modal();
    // The same for the render's camera move, at quit or on leaving the viewer:
    // `_render_exit_then` is what continues once it is settled. "Discard" lets
    // the move go until the viewer closes.
    bool _render_exit_confirm = false, _render_discarded = false;
    std::function<void()> _render_exit_then;
    bool _quit_after_render_save = false;
    void draw_render_exit_modal();
    bool _quit = false;
    bool _open_confirm = false;      // arm the stop-training modal
    bool _confirm_shown = false;     // modal currently expected open
    bool _stop_confirmed = false;    // user chose one of the stops
    bool _data_error_shown = false;  // unreadable-file modal currently open
    // Training is paused for as long as the modal is up -- deciding should not
    // cost GPU time. This is what it goes back to if the user keeps training.
    bool _confirm_was_paused = false;
    Pending _pending = Pending::None;
    std::function<void()> _pending_then;   // runs once the stop has landed
    bool _parse_dirty = false;       // dataparser option edited -> reload

    // ---- the one frozen native GPU choice ----
    // Typed request, including explicit Auto; frozen flag makes it immutable.
    std::string _native_device_request;
    bool _native_device_choice_set = false;
    std::string _native_device_uuid;   // canonical uuid:<hex>, "" before freeze
    std::string _native_device_name;   // driver name of the frozen device
    std::string _native_device_error;  // last rejected request, shown inline
    bool _native_device_frozen = false;

    // The session-level CUDA engine picker is an ordinal the native side never
    // sees. Enforced here because CUDA's device_select cannot reject a later
    // change.
    bool _cuda_device_locked = false;
    int _cuda_device_index = -1;

    // What the picker lists: the native Vulkan records when the build has one,
    // backend rows otherwise. Cached: enumeration spins up a throwaway
    // instance, and the machine's device set does not change under a session.
#ifdef SS_BUILD_SAM
    using NativeDeviceRow = nn::DeviceInfo;
#else
    struct NativeDeviceRow {
        std::string name, type, uuid;   // uuid canonical, "" when unreported
        uint64_t vram_bytes = 0;
        bool usable = false;
    };
#endif
    std::vector<NativeDeviceRow> _native_devices;
    bool _native_devices_loaded = false;

    // Config being edited + the preset baseline it diffs against.
    TrainConfig _cfg;
    TrainConfig _defaults;
    // The built-in preset the config descends from. Still set when a saved
    // preset is in use -- it is what the run's config.json records, and what
    // the options editor's "preset default" tooltips are relative to.
    std::string _preset = "3dgs";
    ConfigUIState _cfg_ui;
    // Persisted: the last value the user gave save_full_checkpoint by hand. A
    // preset only overrides it by turning it on.
    bool _keep_full_ckpt = false;
    ScreenshotSettings _shot;
    std::vector<std::future<std::string>> _shot_jobs;   // path written, or throws

    // Saved presets, one picker per kind.
    PresetPicker<TrainPreset> _train_presets;
    PresetPicker<DatasetPreset> _ds_presets;
    PresetPicker<MeshPreset> _mesh_presets;
    // The save dialog, which the three kinds share -- it asks the same three
    // questions whatever is being saved.
    PresetKind _preset_save_kind = PresetKind::Train;
    bool _preset_save_open = false;    // arm the modal
    bool _preset_save_shown = false;
    // The modal stepped aside for the file dialog and wants to come back.
    bool _preset_save_reopen = false;
    std::string _preset_save_name;
    std::string _preset_save_desc;
    std::string _preset_save_path;
    // The path field follows the name until the user edits it by hand.
    bool _preset_path_edited = false;
    // The delete confirmation, which always targets the picker's own file.
    PresetKind _preset_delete_kind = PresetKind::Train;
    bool _preset_delete_open = false;
    bool _preset_delete_shown = false;

    TrainRunner _runner;
    enum class PlotMetric { Psnr, Ssim, Loss, LogLoss };
    PlotMetric _plot_metric = PlotMetric::Psnr;
    ViewportPanel _viewport;
    // The trainer screen's other preview: one training photograph beside the
    // render of the same camera. Reads from the session's engine, so it is
    // released together with the viewport (detach_session_views).
    ImageCompare _images;
    bool _preview_images = false;    // which of the two the trainer screen shows
    // Finished models opened for looking at, up to four side by side: the
    // viewer screen. It owns the engine while it is open, and the engine is a
    // singleton.
    CompareView _compare;
    ExportDialog _export;
    // What the File menu's Export writes: the viewer's splat model while its
    // edits are saved, or a finished training run. "" when there is none.
    std::string export_source();
    // The Export dialog for `path`, or for export_source() when it is "".
    void open_export(const std::string& path = {});

    // ---- meshing ----
    // The extraction runs as a child process (MeshRunner); the viewer shows
    // the result, _compare holding the surface and the splats it came from.
    MeshRunner _mesh;
    MeshJob _mesh_job;
    MeshMonitor _mesh_monitor;
    std::string _mesh_search;
    int _mesh_tier = 0;
    bool _mesh_preview_open = false; // _compare is showing the mesh run's result
    // The MeshRunner::run_id() whose result has already been opened. The
    // runner stays Done for the rest of the session, so without this the
    // screen would reopen the preview the frame after it is closed -- which
    // is what made "make another mesh" impossible without a restart.
    uint64_t _mesh_shown_run = 0;
    // mesh_dataset_found()'s cache: the (source, folder) it was asked about
    // and what it answered.
    std::string _mesh_data_probe_key;
    bool _mesh_data_probe_found = false;

    // ---- laser scans the dataset is aligned with (LidarSources.cpp) ----
    struct LidarInput {
        std::string path;
        std::string edit;             // the path box, until it is committed
        int64_t points = 0;           // as the header declares
        int64_t photos = 0;           // images it carries with poses, of the cameras taken
        std::vector<spirula::cloud::Station> stations;
        // An XGRIDS capture's cameras, and the photographs each gives.
        struct Camera {
            std::string name;
            bool fisheye = false;
            int64_t frames = 0;
            double seconds = 0;           // first frame to last
            bool spare = false;           // off at first, as in LCC Studio
            app::lidar::XbinCameraPick pick;
            std::string fps_text;         // its rate box, kept while typed in
            bool fps_editing = false;
        };
        std::vector<Camera> cameras;
        bool place_only = false;      // its photographs place the model, the others train it
        // Drawn areas for its photographs, apart from every input's (issue #99).
        app::FrameStencil stencil;
        std::map<std::string, StencilFollow> stencil_follow;
    };
    bool read_lidar_input(const std::string& path, LidarInput& in);
    static int64_t taken_photos(const LidarInput& in);
    void draw_capture_cameras(LidarInput& in, float rate_x);
    std::vector<LidarInput> _lidar;
    int _pick_lidar = -1;             // the row a Browse... replaces; -1 adds
    bool _lidar_photos = true;        // the scans' photographs join the reconstruction
    bool _lidar_in_frame = false;     // the model is already in the scans' frame
    bool _lidar_keep_poses = true;    // ... or are all there is: no reconstruction

    // Dataset creation. Both runners exist; only one runs, chosen by _engine
    // (and forced when only one is available).
    Engine _engine = Engine::BuiltIn;
    ColmapRunner _colmap;
    ColmapJob _colmap_job;
    SfmRunner _sfm;
    SfmJob _sfm_job;
    bool _dataset_run_builtin = false;
    std::string _dataset_finish_command, _pending_dataset_finish_command;
    struct DatasetTraining {
        bool enabled = false, pending = false;
        BatchRun run;
        TrainPreset preset;
        std::string error;
    };
    DatasetTraining _dataset_training;
    // ALIKED and LightGlue, when the advanced options ask for them. Fetched
    // here rather than by the run's child process, whose download nobody
    // asked for and nobody can see.
    DownloadQueue _feat_download;
    // ---- what a running job shows about itself ----
    // One reel per step that produces pictures: the frames as they are
    // written, the masks as they are made, and the frames again with the
    // features found on them. Separate because they answer different questions
    // and a run that does all three would otherwise overwrite its own evidence.
    FilmReel _film_frames, _film_masks, _film_features, _film_geometry;
    FeatureWatcher _features;
    MatchMatrix _matrix;
    MatchMatrixEditor _matrix_editor;
    // Every frame a run chose and what the rule made of it (the Sharpness view).
    PickSheet _picks;
    PickSheetView _picks_view;
    TrackViews _track_views;   // each video's camera-tracking pass, as it runs
    // All of these again from what runs left on disk. Below the reels and the
    // tracks its worker writes to, so that it is destroyed first.
    StoredViews _stored;
    ViewPaths _stored_at;
    bool _stored_model_asked = false;
    std::string _stored_model_error;
    std::string _views_ws;        // the output folder the views are of; "" for none
    bool _views_live = false;     // ... filled by a run of this session
    bool _views_busy = false;     // dataset_busy(), the frame before
    std::string _views_next;      // the folder being settled on, and since when
    double _views_next_at = 0.0;
    std::string _run_ws;          // the folder dataset_steps() is about
    bool _picks_pictures = false;
    std::string _picks_workspace;    // the output folder _picks was measured for
    float _picks_size = 48.0f;       // a thumbnail's width, unscaled
    bool _was_reviewing = false;     // SfmRunner::reviewing(), the frame before
    // The Sharpness view's walk of the rule over _picks, and what it was for.
    struct PickWalk {
        std::string key;
        std::vector<std::vector<Pick>> rows;
        std::vector<float> blurs, steps;
        bool differs = false;
    } _pick_walk;
    // The two images behind whichever cell of the match map the cursor is on.
    PairPreview _pairs_view;
    // The model as the mapper builds it, drawn by the same GL preview the
    // trainer screen uses before training starts.
    ViewportPanel _model_view;
    LiveModel _live_model;
    bool _model_attached = false;
    // Snapshot files already read, by their write time; 0 means "not yet".
    int64_t _model_mtime = 0, _pairs_mtime = 0, _matches_mtime = 0;
    double _sfm_polled_at = -1.0;
    // The dense step's own model.bin (dense::progress_dir), shown in the same view.
    int64_t _dense_model_mtime = 0;
    double _dense_polled_at = -1.0;
    double _dense_refresh_seconds = 0.5;
    struct DenseLiveRead {
        LiveModel model;
        int64_t stamp = 0;
        double seconds = 0;
        bool updated = false, during_run = false;
        std::string error;
    };
    std::future<DenseLiveRead> _dense_model_read;
    std::string _dense_preview_error;
    bool _dense_live = false;
    RunMemoryView _run_memory;
    Stage _run_memory_step = Stage::Frames;   // whose memory it holds; Frames for none
    std::string _resume_error;
    bool _open_resume_error = false;
    bool _show_preview = true;
    // Which view the panel shows: -1 follows the running step, otherwise the
    // one the user picked and wants to keep.
    int _preview_tab = -1;
    int _preview_shown = -1;   // the view on screen, whoever picked it
    // The last step a run was on, so a finished run keeps showing its result.
    int _preview_last_stage = -1;
    // Stages a re-run is to redo rather than reuse, set by draw_dataset_rerun
    // and by the checkbox beside the output folder, consumed by
    // start_dataset_job. Without one, what is there is reused.
    bool _redo_frames = false, _redo_masks = false, _redo_model = false;
    // ... and the same for the maps, which is an overwrite rather than a step
    // to skip. Separate from GeometryJob::overwrite so pressing the button
    // does not leave the option ticked for every run after it.
    bool _redo_geometry = false;
    bool _redo_dense = false;
    bool _dense_rebuild = false;   // this run matches again, ignoring saved pair predictions
    // Panel-level state, copied into whichever job runs. The inputs are kept as
    // the struct both runners take (PrepInput), so the panel edits the thing
    // that runs instead of a parallel copy of it: a video file or photo folder
    // each, plus the sub-folder and the lens that belong to it.
    std::vector<PrepInput> _sources;
    // The photo folders rigs were last guessed for; guessed again only when
    // they change, so clearing the guessed letters sticks.
    std::string _rig_guess_key;
    // Keep the committed source stable while a path is edited.
    std::vector<std::string> _source_path_edits;
    // What an input row draws after its path box, as last measured: the
    // buttons, then the label and sensor badge. 0 before any row was drawn.
    float _source_controls_w = 0.0f, _source_info_w = 0.0f;
    // Video headers are read off the UI thread; the results are applied in
    // pump_source_probes().
    SourceProbe _source_probe;
    mutable BagProbe _bag_probe;   // a ROS bag's scan, kept for the session; asking queues it
    bool _source_probes_ready = true;
    // The rate box's text per row, kept while it is being typed into: what is
    // in the model is a number or nothing, and the box shows a caret for the
    // nothing (draw_dataset_source).
    std::vector<std::string> _fps_text;
    int _fps_editing = -1;
    // What a rate box shows, and what a typed one is: 0 is every frame.
    static std::string fps_label(float fps);
    static std::optional<float> parse_fps(const std::string& text);
    // The screen's "Advanced" header as last drawn. What a beginner should not
    // have to read -- an input's LUT, starting focal, rig -- shows in place only
    // while it is open, so the input list is never drawn twice.
    bool _ds_advanced = false;
    SfmOptionFilter _detector_filter, _matcher_filter, _mapper_filter;
    // What each input's IMU / GPS holds, read on its own thread and keyed by
    // path, so re-choosing a file already read costs nothing.
    mutable TelemetryProbe _telemetry;   // a cache: asking queues the read
    FactoryLensProbe _factory_lenses;   // factory calibrations fitted per lens model
    PhotoGroupProbe _photo_groups;      // each photo folder's camera groups
    std::map<std::string, std::string> _packed_first;   // an .insp folder's first photo
    std::set<std::string> _lens_groups_open;   // folders whose many groups are shown
    // The lens table's first focal while it is typed and not yet a number.
    std::string _lens_focal_typed;
    // The input the right-hand column previews: a row of _sources, or of
    // _lidar when `_source_sel_scan`. Kept by path, so a row removed or moved
    // above it does not move the selection onto another file.
    SourcePreview _source_view;
    std::string _source_sel;
    bool _source_sel_scan = false;
    // Whether that column shows the input or the run, when there is both.
    bool _right_input = true;
    // Each row's height on the last frame: what its selection highlight spans.
    std::vector<float> _source_row_h, _lidar_row_h;
    float _source_preview_h = 540.0f;   // unscaled; the one-column layout's share
    std::string _ffmpeg_checked;
    bool _ffmpeg_found = false;
    bool _source_gpu_asked = false;   // a video preview froze the device, or tried to
    bool _lost_device_pending = false; // the inference device is lost and not yet freed
    void select_source(const std::string& path, bool scan);
    // -1 when nothing is selected, or the selection names no row.
    int selected_source() const;
    int selected_scan() const;
    bool source_preview_available() const;
    bool run_preview_available();
    PreviewInput source_preview_input() const;
    // Who may decode video on the inference device now, and the ffmpeg that
    // can stand in for it.
    void update_source_preview_gpu();
    // Logs why the inference device was lost; update_source_preview_gpu()
    // frees it once nothing runs on it, so the next GPU task opens a new one.
    void note_lost_device(const std::string& detail);
    // The run's preview or the input's, in the column or under the form.
    void draw_dataset_right(float height);
    void draw_source_preview(float height);
    void close_source_preview();
    // Selectable highlight behind an input row, sized from the last frame.
    bool row_select_begin(float last_h, bool selected);
    std::string _workspace;
    // The output folder this screen derived from the inputs. Kept so a folder
    // the user typed is never overwritten when the input list changes.
    std::string _workspace_auto;
    // Frames and a reconstruction whose settings differ from the panel's are
    // kept rather than rebuilt (PlanRequest::keep_built). Forgotten when the
    // output folder or the inputs change.
    bool _keep_built = false;
    std::string _keep_built_for;
    // The reconstruction's stages ticked or unticked in the plan list
    // (PlanRequest::parts), for this output folder only.
    PartChoice _part_choice[kNumModelParts] = {};
    std::string _part_choice_for;
    bool _resume = true;
    bool _mask_enable = false;
    // Hide what the masks cover from feature detection too, not only from
    // training (SfmJob::mask_features).
    bool _mask_features = true;
    // PrepJob::mask_memory. Off by default: a prompt that matches a crowd pays
    // one model pass per object per frame for it. The two below only apply
    // with it on, and are kept here rather than in MaskSettings because the
    // preview segments one still frame and has no bank to tune.
    bool _mask_memory = false;
    int  _mask_detect_every = 1;
    int  _mask_memory_frames = 0;
    std::string _additional_gpus = "auto";
    // The static stencils are kept on the inputs themselves (PrepInput::
    // stencil); this only says whether the run is given them, so that turning
    // the option off and on again does not throw away what was drawn.
    bool _border_enable = false;
    // The saved stencil every input draws, by name (StencilPreset.h), which a
    // dataset preset keeps; recomputed after every edit (common_set).
    std::string _frame_shapes;
    // The saved sets, loaded, for naming what a row draws. Reloaded after the
    // panel, which saves them, has closed.
    std::vector<StencilPreset> _stencil_sets;
    std::vector<app::MaskSet> _stencil_set_shapes;
    bool _stencil_sets_stale = true;
    bool _segment_was_open = false;
    StencilSetMenu _stencil_set_menu;
    void draw_stencil_set_dialogs();
    // The panel a scan's Edit opens only once its photographs are out.
    std::optional<SegmentPanel::EditRequest> _scan_edit;
    std::optional<std::string> _scan_camera;
    void load_stencil_sets();
    std::vector<StencilRow> stencil_table_rows(const std::vector<PrepInput>& inputs) const;
    // The table as drawn: the inputs' rows, then those of each scan whose
    // photographs join the run, which start a chain of their own.
    struct StencilTable {
        StencilOwners owners;
        std::vector<StencilRow> rows;
        std::vector<std::string> names, paths;   // per owner
        size_t inputs = 0;           // owners [0, inputs) are _sources
        std::vector<size_t> scans;   // the _lidar row of each owner past them
    };
    StencilTable stencil_table();
    // The owner the open panel edits, or -1.
    int panel_owner(const StencilTable& t) const;
    void refresh_frame_shapes(const std::vector<PrepInput>& inputs, std::string& frame_shapes);
    void draw_stencil_rows(const MaskingPanel& p);
    // The border column's header: a menu changing every row.
    void draw_border_header_menu(const StencilTable& t);
    // Try the mask on a scan's photographs, extracted first on a worker. A
    // capture's come one camera at a time: `camera`, "" its first one taken.
    // With `edit_camera`, the panel then edits that camera's stencil.
    void open_scan_mask_preview(size_t scan, const std::string& camera, bool edit_camera = false);
    void pump_scan_photos();
    bool scan_photos_busy() const;
    struct ScanPhotos {
        std::string dir, error;
        std::string scratch;   // a capture's frames, outside the dataset
    };
    std::future<ScanPhotos> _scan_photos;
    std::atomic<bool> _scan_photos_cancel{false};   // on shutdown, or its scan removed
    size_t _scan_photos_for = 0;
    // The frames the panel shows of a capture; removed once it shows something else.
    std::string _scan_scratch;
    std::string _scan_scratch_for;              // the capture they came from
    void drop_scan_scratch();
    // An E57's photographs go into the dataset; a capture's need no folder for it.
    bool scan_preview_needs_workspace(size_t scan) const;
    int _mask_preview_scan = -1;                // the _lidar row the panel shows, or -1
    int _mask_try_scan = -1;                    // the one "Try the mask" opens, or -1
    std::string _mask_try_camera;               // ... and of a capture, its camera
    // Rows past a removed scan move up; the panel on that scan closes.
    void forget_scan(size_t scan);
    void apply_frame_shapes(std::vector<PrepInput>& inputs, std::string& preset,
                            size_t first_input = 0);
    void save_run_stencils();
    MaskSettings _mask;
    SegmentPanel _segment;
    // The mask correction editor (app/gui/mask/). Opened from the dataset
    // screen and the train screen; drawn from frame() so both can reach it.
    mask::MaskSession _mask_editor;
    // Which input "Try the mask" runs on: which input a new clicked object
    // prompts (MaskClick::source) and which one's stencil the panel edits.
    int _mask_preview_input = 0;

    // ---- depth and normals ----
    // One job for both engines (SfmJob / ColmapJob carry a copy), the panel
    // that tries it on one frame, and the checkpoint fetch.
    GeometryJob _geometry;
    DenseJob _dense;
    // Starting points the app chose for one dataset rather than the user:
    // dropped again when another dataset opens.
    std::string _app_seed;
    std::string _dense_config_error;   // why the last advanced edit is invalid
    void draw_dense_options();
    void draw_dense_advanced();
    void draw_train_mask_mode(float width);
    void draw_background_warning();
    // Whether a few of the dataset's masks hold a segment; keyed by what
    // decides it, so a frame redraw does not decode them again.
    std::string _bg_segment_probe_key;
    bool _bg_segment_probe_found = true;
    void draw_seed_cloud();
    void edit_dense_cloud(const DatasetFolders& folders);
    void refresh_dense_versions(const std::string& dataset, bool force = false);
    void draw_dense_versions();
    void pump_dense_delete();
    std::vector<std::pair<std::string, bool>> _dense_versions;
    std::string _dense_versions_dataset, _dense_version_error, _dense_deleted_path, _dense_delete_selection;
    double _dense_versions_at = -1.0;
    int _dense_version_index = 0;
    bool _dense_versions_open = false;
    std::future<void> _dense_delete;
    // Edited copies beside the dataset's own clouds, for Starting points: the
    // other models in sparse/ and the other PLY files in dense/.
    struct SeedFile { std::string label, seed; bool dense = false; };
    const std::vector<SeedFile>& dataset_seed_files();
    std::vector<SeedFile> _seed_files;
    std::string _seed_files_data;
    double _seed_files_time = -1.0;
    void draw_dataset_aux(float width);
    bool dense_cloud_present();
    // The loaded dataset has no points, so random_init=auto draws random ones.
    bool seeds_at_random();
    std::string _dense_probe_data;     // dense_cloud_present()'s cache
    double _dense_probe_time = -1.0;
    bool _dense_probe_found = false;
    bool _seed_other = false;          // "Other PLY file" picked, no file yet
    // Choose the RoMa v2 weights file.
    void request_dense_download();
    std::pair<std::string, OwnWeightsSwitch> first_missing_own_weights(bool mask, bool feat,
                                                                       bool geom, bool dense);
    WeightsChoice first_missing_fetched(bool mask, bool feat, bool geom);
    bool dense_model_missing() const;
    GeometryPanel _geometry_panel;
    PartitionPanel _partition_panel;
    void open_partition_panel(const DatasetFolders& f);
    // The region a dataset trains in: the editor, and the training screen's
    // row that picks which saved region a run uses.
    RoiEditor _roi_editor;
    void open_roi_editor(const std::string& dataset, const std::string& file = "");
    // Which saved region the run trains in, among the basic options.
    void draw_roi_row(float width);
    std::vector<std::string> _roi_files;
    std::string _roi_files_for;
    // Queueing a partition's parts: the modal with the run's settings, the
    // "clear what is still pending?" question, and the rows it finally adds.
    struct PartitionQueue {
        bool open = false, shown = false, ask_clear = false;
        std::string partition;
        int num_parts = 0;
        DatasetFolders folders;
        BatchRun run;
        bool merge = true;
    };
    PartitionQueue _pq;
    // One training row per part of a saved partition, with `_pq.run`'s
    // settings; returns how many.
    int add_batch_partition_rows(const DatasetFolders& f, const std::string& partition,
                                 int num_parts);
    void open_partition_queue(const DatasetFolders& f, const std::string& partition,
                              int num_parts, const std::string& roi_region);
    void draw_partition_queue_modal();
    int queue_partition_rows(bool clear_pending);
    // A Merge task runs on its own thread: the parts' models found beside
    // the dataset, joined and written next to them.
    std::thread _merge_thread;
    std::atomic<bool> _merge_busy{false};
    std::string _merge_result, _merge_error;
    bool launch_batch_merge(BatchTask& task, const BatchRow& row);
    // A merge that ends the queue opens in the viewer once the queue is over.
    std::string _open_after_batch;
    // The training session's region of interest as overlays for the trainer
    // view, built off the GUI thread; keyed by the region it was built from.
    struct RoiOverlays {
        std::shared_ptr<const spirula::RegionOverlay> engine, preview;
        std::shared_ptr<const std::vector<uint8_t>> points_inside;
    };
    const void* _roi_key = nullptr;
    std::future<RoiOverlays> _roi_job;
    void update_roi_overlay();
    void draw_batch_row_merge(BatchRow& row, int index);
    // Every task of the row ran and finished well.
    bool batch_row_done(int index) const;
    // "Clear list" and "Clear done rows" both ask first.
    enum class BatchConfirm { None, ClearList, ClearDone, ClearUnchecked };
    BatchConfirm _batch_confirm = BatchConfirm::None;
    bool _batch_confirm_shown = false;
    void draw_batch_confirm_modal();
    DownloadQueue _geom_download;
    // input_pixel_size()'s cache, keyed by input path. A zero pair is a
    // remembered "could not tell", so nothing is probed twice.
    std::map<std::string, std::pair<int, int>> _input_size;
    // Each probed video's camera; one not here is still being read.
    std::map<std::string, LensCamera> _input_lens;

    // The dataset run's checkpoint and the mask editor's (clicks, so the fast
    // one). Not persisted, like every masking setting: a fresh session never
    // runs a model the last one happened to pick.
    std::string _model_id = "sam2.1-base-plus";
    std::string _mask_detector_id = "gdino-base";   // its words (TextDetector)
    std::string _mask_editor_model_id = "sam2.1-base-plus";
    ModelDownload _download;
    // The pick _download is fetching: with a detector it is three files,
    // started one after another as each lands.
    std::string _download_model_id, _download_detector_id;

    // Interface language and the glyphs to draw it with. The font download is
    // separate from _download so that fetching a face cannot cancel a
    // half-finished 700 MB checkpoint.
    FontSet _fonts;
    FileDownload _font_download;
    const CjkFace* _font_fetching = nullptr;
    BatchFetchPlan _batch_fetch;      // what the batch is fetching before it starts
    bool _batch_fetching = false;
    bool _batch_fetch_skip = false;
    OwnWeightsPicker _own_weights;    // weights files Spirula does not download

    // Batch processing. The queue is data; the driver is advance_batch(), so a
    // running task is an ordinary dataset / training / meshing job, shown by
    // the same screen that shows a hand-started one.
    std::vector<BatchRow> _batch;
    // The rows expanded into the units of work they will run as, built by
    // start_batch() and by the plan preview. Only the running copy carries
    // results, so the preview may be rebuilt whenever the list changes.
    std::vector<BatchTask> _batch_tasks;
    BatchSaveState _batch_save;
    bool _batch_checked = false;      // a pre-flight has run since the last edit
    // When it ran. The list is re-checked on a timer as well as on an edit:
    // a preset file or a dataset folder can go missing while the screen is up.
    double _batch_checked_at = -1.0;
    bool _batch_active = false;
    bool _batch_launched = false;     // a task is in flight
    int  _batch_current = -1;         // which task that is
    bool _batch_stop_after = false;   // finish this task, then stop
    bool _batch_stop_now = false;     // ... and record it as stopped, not done
    // Which row is open in the list, so an unattended queue is not a wall of
    // expanded forms. -1 = none.
    int  _batch_open_row = -1;
    bool _batch_show_plan = false;
    std::string _batch_msg;           // already formatted; "" when there is none
    bool _batch_msg_err = false;
    // What to run once the queue is over -- a notification, usually. Empty is
    // "run nothing", and it is kept in gui.conf rather than in the list: it
    // belongs to this machine, not to the rows.
    std::string _batch_cmd;
    CommandRunner _finish_cmd_run;

    FileDialog _dialog;
    PickAction _pick = PickAction::None;
    std::string _pick_key;            // dir_key() of the pick in flight
    int _pick_lut = -1;               // which input PickAction::SourceLut sets
    int _pick_source = -1;            // which input PickAction::SourceReplace edits
    std::string _pick_field;          // which flag PickAction::ConfigPath sets
    // -1 appends a row; -2 edits the partition run; -3 edits post-creation training.
    int _pick_row = -1;
    // ... and which of that row's training runs, for a pick made in one of
    // their preset combos.
    int _pick_slot = -1;

    // Settings (persisted).
    RecentList _recent;
    std::string _recent_filter;   // the home screen's search over it
    double _recent_probed_at = -1.0;
    // Last frame's phase: a run is recorded, and its --finish-command started,
    // as it ends.
    TrainRunner::Phase _seen_phase = TrainRunner::Phase::Idle;
    // Last frame's TrainRunner::loads_ready(): each finished parse records its folders.
    unsigned _seen_loads = 0;
    // Where a pick of each kind last landed, so a session opens where the last
    // one left off rather than at the home directory.
    std::map<std::string, std::string> _dialog_dirs;
    static constexpr size_t kMaxDatasetFolders = 50;
    std::vector<DatasetFolders> _dataset_folders;
    std::string _colmap_exe = "colmap";
    std::string _ffmpeg_exe = "ffmpeg";

    // Log console. `_log_dropped` counts the lines trimmed off the front since
    // the panel was last drawn: every one of them moves the remaining text up
    // by a line, which walks the passage a user has scrolled back to off the
    // top of the panel unless the scroll position is moved with it.
    struct LogEntry {
        std::string text;
        // A line of the stream behind the progress bars, rather than one of the
        // handful that answer "what happened". Hidden unless Details is on.
        bool detail = false;
    };
    std::deque<LogEntry> _log;
    // Which entries the panel is showing, rebuilt when the log or the Details
    // toggle changes rather than every frame.
    std::vector<size_t> _log_shown;
    bool _log_shown_dirty = true;
    bool _log_details = false;
    size_t _log_dropped = 0;
    bool _log_follow = true;
    bool _log_unfollow = false;   // the Follow button turned off: step off the bottom
    std::string _log_filter;
    // Set from the jump button and the context menu, which are both drawn in
    // windows of their own -- ImGui's scroll calls act on the current window,
    // so neither can move the panel directly.
    bool _log_scroll_end = false;
    bool _show_log = true;
    // One file per run, opened at its start and named then:
    // <dataset>/logs/train_...log and <dataset>/logs/prep_...log.
    std::ofstream _train_log, _prep_log;

    // ---- interface size and panel extents ----
    // The extents are UNSCALED: multiplied by ui_scale() where they are used,
    // so what is saved survives a change of monitor or of size preference.
    UiScale _scale;
    float _panel_w = kDefaultPanelW;
    float _log_h = kDefaultLogH;
    float _preview_h = kDefaultPreviewH;
    // The New Dataset screen's own column width; the trainer's _panel_w is a
    // different screen with a different sensible size.
    float _ds_panel_w = kDefaultDsPanelW;
    float _mesh_panel_w = 560.0f;
    // The editing panel's own width, dragged like the other two.
    float _edit_panel_w = kEditPanelW;
    bool _show_settings = true;
    bool _layout_dirty = false;      // a splitter moved -> persist once idle
    float _train_footer_h = 0.0f;    // the Train screen's run card, as tall as last frame
    // The New Dataset screen's run/status band, measured last frame: the form
    // above it is sized against this, and how tall it is depends on what the
    // run is saying.
    float _ds_action_h = 0.0f;
    // ... and what the preview took under it when the window is too narrow for
    // two columns, measured the same way.
    float _ds_preview_h_used = 0.0f;
    // Masks sitting beside the photos are adopted automatically; this is the
    // way out for a folder whose masks/ describes something else.
    bool _use_found_masks = true;
    // Those masks are white where the image is REMOVED, the other convention
    // in the wild. Declared once here; the run normalizes what it writes.
    bool _flip_found_masks = false;
    // What a folder of photos does on its way into the dataset. The default
    // keeps an images/ copy inside the dataset so it stays self-contained.
    PhotoImport _photo_import = PhotoImport::ConvertJpeg;

    // "Clear this project's data": what the modal is about to delete, listed
    // when it opens so the user reads the same paths that go.
    bool _clear_open = false, _clear_shown = false;
    std::vector<std::string> _clear_targets;
    bool _drop_intermediate_open = false, _drop_intermediate_shown = false;
    bool _rebuild_open = false, _rebuild_shown = false;
    DatasetPlan _rebuild_plan;   // what the confirmation lists

    // workspace_state()'s cache: what it was asked about and when.
    WorkspaceState _ws_state;
    std::string _ws_state_key;
    std::vector<std::string> _ws_artifacts;
    double _ws_state_at = -1.0;
    struct WorkspaceProbeResult {
        uint64_t epoch = 0;
        std::string key;
        WorkspaceState state;
        std::vector<std::string> artifacts;
        DatasetRecord record;
    };
    std::future<WorkspaceProbeResult> _ws_probe_job;
    uint64_t _ws_probe_epoch = 0;
    bool _ws_was_busy = false;
    struct SourceIdentityResult {
        std::string key;
        std::vector<std::string> values;
        std::shared_ptr<std::atomic<bool>> cancel;
    };
    std::string _source_id_key, _source_id_pending_key;
    std::vector<std::string> _source_id_values;
    double _source_id_at = -1.0;
    bool _source_id_exact = false;
    std::shared_ptr<std::atomic<bool>> _source_id_cancel;
    std::future<SourceIdentityResult> _source_id_job;
    // ... the record it holds, read on the same clock, and the plan.
    DatasetRecord _ws_record;
    DatasetPlan _plan;
    // The output folder whose record last reached the panel, so a folder is
    // restored from once, when the panel arrives at it.
    std::string _restored_ws;

    // VRAM readout on the status strip, polled from the backend at ~2 Hz.
    backend::MemoryUsage _vram;
    StepTimingViewState _timing_view;
    double _vram_polled_at = -1.0;
};

}  // namespace gui
