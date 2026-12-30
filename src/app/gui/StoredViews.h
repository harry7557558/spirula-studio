#pragma once

// StoredViews -- the dataset screen's run pane, filled from what runs left in
// the output folder instead of from one going on: the frames, masks, features,
// maps and camera tracks as listings, the match map, and the model.
//
// One worker thread. Listings read no picture and the model only when asked
// for, so that opening a large dataset costs a walk of its folders.

#include "app/AlignLive.h"
#include "app/TrackLive.h"
#include "app/gui/DatasetPrep.h"
#include "app/gui/FilmReel.h"
#include "app/gui/SfmProgress.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace gui {

struct StoredViewsJob {
    std::string workspace, image_dir, mask_dir;   // absolute; no masks: ""
    bool mask_flipped = false;
    // The views to fill; null and false for one that has its content already.
    FilmReel *frames = nullptr, *masks = nullptr, *features = nullptr, *geometry = nullptr;
    app::TrackLiveSet* tracks = nullptr;
    // ... and where a LiDAR followed on its own is shown (lidar/*.track).
    app::TrackLiveSet* scans = nullptr;
    app::AlignLive* align = nullptr;   // how the model was placed in the scans
    bool matrix = false, model = false;
    // The videos the frames were cut from, which name the tracks.
    std::vector<PrepCapture> captures;
    // Of those, the folders whose frames went by a rate: a track there is an
    // earlier run's.
    std::vector<std::string> untracked;
};

class StoredViews {
public:
    ~StoredViews();

    void start(StoredViewsJob job);
    // Joins the worker: nothing is written to a view after it returns.
    void stop();

    // ---- the GUI thread ----
    bool has_model() const { return _has_model.load(); }
    void request_model();
    // Each true once per result. `error` is set where the model is unreadable.
    bool take_model(LiveModel& out, std::string& error);
    // `matches_mtime` as read_pair_matrix_from_matches keeps it.
    bool take_matrix(PairMatrix& out, int64_t& matches_mtime);
    // The match map was looked for, and taken if there was one.
    bool matrix_settled();

private:
    void run(const StoredViewsJob& job);
    void list_tracks(const StoredViewsJob& job);
    void list_scans(const StoredViewsJob& job);
    void read_align(const StoredViewsJob& job);

    std::thread _worker;
    std::atomic<bool> _stop{false}, _has_model{false};

    std::mutex _mu;
    std::condition_variable _cv;
    bool _model_wanted = false, _model_new = false;
    bool _matrix_wanted = false, _matrix_new = false;
    LiveModel _model;
    std::string _model_error;
    PairMatrix _matrix;
    int64_t _matches_mtime = 0;
};

}  // namespace gui
