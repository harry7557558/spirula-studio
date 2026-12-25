#pragma once

// TrainRunner -- runs a spirula::TrainerSession on a worker thread for the
// GUI: async dataset preview, the full train pipeline (check -> parse ->
// engine setup -> step loop), pause/stop controls, metric history for the
// plots, and an optional web-viewer server (so a GUI run can still be
// monitored from a browser / another machine).
//
// Lifetime rules the GUI must follow:
//  - session() stays valid until the next load_dataset()/start_training()
//    call; anything holding hooks into it (the viewport's RenderWorker)
//    must detach first (GuiApp does this).
//  - engine_ready() flips true after engine setup; only then may a
//    RenderWorker attach.

#include "app/TrainerCore.h"
#include "app/webviewer/Viewer.h"

#include <atomic>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace gui {

class TrainRunner {
public:
    enum class Phase {
        Idle,       // nothing loaded
        Loading,    // dataset preview parse in flight
        Ready,      // dataset parsed; can start training
        LoadError,  // preview parse failed
        Preparing,  // start_training: re-parse + engine setup
        Training,   // step loop running
        Evaluating, // held-out render and metrics pass running
        Done,       // finished or stopped (checkpoint saved); engine viewable
        TrainError, // training pipeline failed
    };

    struct MetricPoint {
        int step = 0;
        float psnr = 0, ssim = 0, rgb_loss = 0;
        float num_splats = 0;
    };

    struct LidarStatus {
        int step = 0, rays = 0;
        float loss = 0, mae = 0, hit = 0, weight = 0;
        double pose_time = 0, gps_time = 0;
        bool optix = false, rebuilt = false;
    };

    struct ValStatus {
        bool has = false;
        bool has_best = false;
        bool early_stopped = false;
        int step = 0;
        int best_step = 0;
        int stale_checks = 0;
        float psnr = 0.0f;
        float ssim = 0.0f;
        float best_psnr = 0.0f;
    };
    // One validation check, at the 0-based step MetricPoint uses; best_step
    // in ValStatus counts completed steps, one more.
    struct ValPoint {
        int step = 0;
        float psnr = 0.0f;
        float ssim = 0.0f;
    };

    ~TrainRunner() { shutdown(); }

    // Async dataset preview (parse only; no GPU). Replaces the session.
    void load_dataset(const TrainConfig& cfg, const std::string& preset);

    // Async full run with the final config (re-parses the dataset). Replaces the
    // session: detach viewers from the old one first. run.json names `run_log`;
    // a non-empty `out_dir` is the run's folder, as the user confirmed it.
    void start_training(const TrainConfig& cfg, const std::string& preset,
                        const std::string& run_log = "", const std::string& out_dir = "");

    void set_paused(bool p);
    bool paused() const;
    // Graceful: finish the step in flight, then save a final checkpoint
    // unless `save` is false. Refusing to save is sticky for the session --
    // shutdown() asks to stop too, and must not undo the user's answer.
    void request_stop(bool save = true);
    void shutdown();              // stop + join (app exit / new session)
    // ... and give the engine's VRAM back with it. The session goes too, so
    // the trainer screen has nothing left to render: call it only when
    // something else needs the device -- a reconstruction, a meshing child.
    void release_engine();

    Phase phase() const { return _phase.load(); }
    bool web_render_active() const {
        // The worker publishes _web_viewer before leaving Preparing.
        return phase() != Phase::Preparing && _web_viewer && _web_viewer->render_work_active();
    }
    // Bumped after each parse reaches Ready: a reload quicker than a frame
    // never shows phase() leave Ready.
    unsigned loads_ready() const { return _loads_ready.load(); }
    // Did the finished run write a final checkpoint? False only after a stop
    // the user asked not to save.
    bool saved_on_stop() const {
        return !_session || _session->save_on_stop.load();
    }
    bool engine_ready() const { return _engine_ready.load(); }
    // The engine is a process-global singleton, and something else (a splat
    // file in the viewer, the mesh preview) has just reset it -- which takes
    // this session's engine state with it. Nothing may attach a renderer to
    // the session after that, so engine_ready() goes back to false.
    void note_engine_taken() { _engine_ready = false; }
    std::string error();

    // Valid between load_dataset()/start_training() calls; see lifetime
    // rules above.
    spirula::TrainerSession* session() { return _session.get(); }

    // Latest per-step progress (copy).
    spirula::TrainerProgress latest_progress();
    spirula::EvalProgress latest_eval_progress();
    // Mean over the last 100 steps. A single step's latency swings
    // several-fold with whether a viewer render landed on it, so it is not a
    // number to put on screen.
    double avg_step_latency();
    double eta_seconds();         // TrainerSession::eta_seconds; < 0 when unknown
    // Time spent in the step loop, pauses excluded: < 0 before a session
    // exists, 0 until the loop starts, frozen once it ends.
    double elapsed_seconds();
    void get_metrics(std::vector<MetricPoint>& out, LidarStatus* lidar = nullptr);
    ValStatus latest_validation();
    void get_validation(std::vector<ValPoint>& out);
    std::vector<std::string> drain_log();

    // While start_training() downloads an LPIPS checkpoint: the line to show
    // and 0..1 (-1 unknown). Empty otherwise.
    std::string fetch_line();
    float fetch_progress();

    // ---- Unreadable dataset file ------------------------------------------

    // Non-empty while the training thread is blocked on a file it could not
    // read. The GUI shows it and answers with resolve_data_error().
    std::string data_error();
    // true retries the decode and the run picks up where it stopped; false
    // stops the run, which still saves a checkpoint.
    void resolve_data_error(bool retry);

private:
    void push_log(const std::string& s);
    double avg_latency_locked() const;   // caller holds _mu
    void join_worker();
    bool await_data_decision(const std::string& what);
    // What setup_engine() would download, fetched with a progress readout
    // instead; throws when a file does not arrive.
    void fetch_eval_models(const TrainConfig& cfg);

    std::unique_ptr<spirula::TrainerSession> _session;
    std::unique_ptr<ViewerServer> _web_viewer;
    std::thread _worker;
    std::atomic<Phase> _phase{Phase::Idle};
    std::atomic<unsigned> _loads_ready{0};
    std::atomic<bool> _engine_ready{false};

    std::mutex              _data_mu;
    std::condition_variable _data_cv;
    std::string             _data_err;     // non-empty while awaiting an answer
    int                     _data_answer = 0;   // 0 pending, 1 retry, 2 stop

    mutable std::mutex _mu;       // guards everything below
    std::string _error;
    spirula::TrainerProgress _latest;
    spirula::EvalProgress _eval;
    std::deque<double> _latencies;
    std::vector<MetricPoint> _metrics;
    LidarStatus _lidar;
    ValStatus _val;
    std::vector<ValPoint> _val_points;
    std::vector<std::string> _log;
    std::string _fetch_line;
    float _fetch_progress = -1.0f;
};

}  // namespace gui
