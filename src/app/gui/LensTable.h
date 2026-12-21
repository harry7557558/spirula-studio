#pragma once

// The Mapping section's starting intrinsics: a row per camera the
// reconstruction makes -- a lens folder, or one group of a photo folder that
// `spirula sfm` splits by frame size, EXIF camera and focal. Each box holds a
// value, "^" for the row above's, or nothing for the automatic one -- the
// file's factory calibration, else the photos' EXIF focal, else "^" under a row
// of the same model, else 0. resolve_lens_rows turns the rows into what the
// boxes show and the run uses.

#include "app/gui/DatasetPrep.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace gui {

// One camera group of a photo folder, as `spirula sfm` splits it
// (sfm::buildCameras): frame size, EXIF camera, EXIF focal cluster.
struct PhotoGroup {
    std::string dir;              // under the input; "" for its top
    int width = 0, height = 0;    // as written into the dataset
    std::string exif_camera;      // "Make-Model"; "" when EXIF names none
    double focal = 0, focal_lo = 0, focal_hi = 0;   // EXIF focal, px: median and range; 0 none
    double mm_lo = 0, mm_hi = 0;                    // ... and as EXIF states it, mm
    size_t images = 0;
    std::string first;            // its first photo
    std::shared_ptr<const std::vector<std::string>> members;
    int rank = 0;                 // by focal, among its dir's groups of one size and camera
    // What its boxes are kept under in PrepInput::lens_priors.
    std::string key() const;
};
struct PhotoScan {
    std::vector<PhotoGroup> groups;
    bool collection = false;      // sfm gives each photo its own camera (looksLikePhotoCollection)
};

// Every photo's size and EXIF under `dir`, as `turn` (a re-encode baking the
// EXIF orientation in) writes it. Slow: a header read per photo.
PhotoScan scan_photo_groups(const std::string& dir, bool turn);

// The scan of a row's folder, or nullptr while there is none: `rel` is where
// lens_rows puts it under images/.
using PhotoGroupLookup =
    std::function<const PhotoScan*(const PrepInput& in, int sub, const std::string& rel)>;

struct LensRow {
    size_t input = 0;
    int sub = -1;          // as CameraGroup::sub
    std::string lens;      // lens folder under the input (lens_dirs), "" for one lens
    std::string prefix;    // under images/: what the manifest names
    std::string model;     // the camera model it is fitted with, "same as above" followed
    int track = -1;        // the video track its factory calibration is keyed by; -1 none
    // The photo group the row is (width 0: none known); `split` when its folder
    // holds others, so the run names it by more than `prefix`.
    PhotoGroup group;
    bool split = false;
};

// Every lens the reconstruction fits, but 360 files unwrapped into views (set
// exactly) and panoramas; a photo folder `photos` has read, a row per group
// unless each photo gets its own camera anyway.
std::vector<LensRow> lens_rows(const std::vector<PrepInput>& inputs,
                               const app::Pano360Options& pano,
                               const std::string& camera_model,
                               const PhotoGroupLookup& photos = {}, bool per_image = false);
std::vector<LensRow> lens_rows(const PrepJob& job, const std::string& camera_model);

// Where rows after the first keep their boxes; the first row's are the job's.
LensPrior& lens_prior(std::vector<PrepInput>& inputs, const LensRow& row);
const LensPrior& lens_prior(const std::vector<PrepInput>& inputs, const LensRow& row);

// How many distortion coefficients a model takes, and their names in order,
// "" for none. -1 for a model the panel does not offer.
int lens_coefficient_count(const std::string& model);
const char* lens_coefficient_names(const std::string& model);
// A model and a row's values as a COLMAP camera; false for a panorama.
bool lens_colmap_camera(const std::string& model, double focal, double cx, double cy,
                        const std::vector<double>& coeffs, int& id, std::vector<double>& params);

// A factory calibration fitted to one camera model, in pixels of its frame.
struct FactoryFit {
    int width = 0, height = 0;
    double fx = 0, fy = 0, cx = 0, cy = 0;
    std::vector<double> distortion;   // the model's coefficients, in order
    double max_px = 0;                // the refit's worst error
};

// Reads `path`'s calibrations and fits the one for `track` to `model`; false
// when the file states none, or the model cannot hold it. Slow: a file read
// and a least-squares fit. kPhotoTrack: `path` is a photo stating its own.
constexpr int kPhotoTrack = -2;
bool fit_factory_lens(const std::string& path, int track, const std::string& model,
                      FactoryFit& out);

// A factory refit off by more than this is worth saying so: another model may
// hold the calibration as it is.
constexpr double kFactoryLoosePx = 2.0;

// What the boxes of one row show and what the run is told.
struct LensCell {
    std::string shown;      // the text in the box
    bool automatic = false; // not typed: a factory, inherited or default value
    bool factory = false;   // the value is the file's calibration
    bool exif = false;      // ... or the photos' EXIF focal, which the run reads itself
    std::string error;      // why the text cannot be used; it is then ignored
};
struct LensResolved {
    LensCell focal, distortion, centre;
    bool exact = false;
    bool auto_exact = false;    // what `exact` is until the box is clicked
    // The values, after "^" and the automatic ones; zero where none is given.
    double focal_px = 0;
    std::vector<double> coeffs;
    double dx = 0, dy = 0;
    // The frame a factory pixel value is stated in; 0 for a typed one, which
    // is in pixels of the frames as written.
    int focal_ref_w = 0, focal_ref_h = 0;
    int centre_ref_w = 0, centre_ref_h = 0;
    double factory_max_px = 0;
    // The file states a calibration this model cannot hold: its refit's worst error.
    double factory_misfit_px = 0;
    bool has_factory = false;   // the file states a calibration for this row
    bool factory_off = false;   // ... and it is switched off by hand
    bool factory_used = false;  // ... or it fits the model and starts the row
};

struct PreviewLens {
    std::string folder;
    std::shared_ptr<const std::vector<std::string>> photos;
    std::string model;
    float focal_factor = 0.0f;
    bool has_start = false;
    LensResolved start;
};

const PreviewLens& preview_lens_for_frame(const std::vector<PreviewLens>& lenses,
                                          const std::string& folder, const std::string& path);

using FactoryLookup = std::function<const FactoryFit*(const PrepInput&, const LensRow&)>;
// fit_factory_lens on the calling thread, each file, track and model once.
FactoryLookup factory_lookup_now();
// The size of a row's frames, for a focal given as a fraction of their width.
using LensFrameSize = std::function<bool(const LensRow&, int& w, int& h)>;

// `first` is the table's first row as the job stores it.
std::vector<LensResolved> resolve_lens_rows(const std::vector<LensRow>& rows,
                                            const std::vector<PrepInput>& inputs,
                                            const LensPrior& first,
                                            const FactoryLookup& factory,
                                            const LensFrameSize& frame_size);

// "1234.5", "0.1,-0.02": the shortest text that reads back as the value.
std::string lens_number(double v);

// Answers worked out off the UI thread, one at a time: the first ask for a
// key queues `job` and returns nullptr until it is done.
template <class T>
class BackgroundCache {
public:
    ~BackgroundCache() {
        {
            std::lock_guard<std::mutex> lk(_mu);
            _quit = true;
        }
        _cv.notify_all();
        if (_worker.joinable()) _worker.join();
    }
    const T* get(const std::string& key, std::function<bool(T&)> job,
                 const std::atomic<bool>* cancel = nullptr) {
        std::unique_lock<std::mutex> lk(_mu);
        auto [it, inserted] = _known.try_emplace(key);
        if (inserted) {
            it->second = std::make_shared<Entry>();
            _queue.push_back({it->second, std::move(job)});
            if (!_worker.joinable()) _worker = std::thread([this] { run(); });
            _cv.notify_all();
        }
        const auto e = it->second;
        while (cancel && !e->done && !cancel->load())
            _cv.wait_for(lk, std::chrono::milliseconds(50));
        return e->done && e->ok ? &e->value : nullptr;
    }

private:
    struct Entry {
        bool done = false, ok = false;
        T value;
    };
    void run() {
        for (;;) {
            std::shared_ptr<Entry> e;
            std::function<bool(T&)> job;
            {
                std::unique_lock<std::mutex> lk(_mu);
                _cv.wait(lk, [this] { return _quit || !_queue.empty(); });
                if (_quit) return;
                e = _queue.front().first;
                job = std::move(_queue.front().second);
                _queue.pop_front();
            }
            T value;
            const bool ok = job(value);
            std::lock_guard<std::mutex> lk(_mu);
            e->value = std::move(value);
            e->ok = ok;
            e->done = true;
            _cv.notify_all();
        }
    }
    std::mutex _mu;
    std::condition_variable _cv;
    std::map<std::string, std::shared_ptr<Entry>> _known;
    std::deque<std::pair<std::shared_ptr<Entry>, std::function<bool(T&)>>> _queue;
    std::thread _worker;
    bool _quit = false;
};

// Factory fits and photo scans for the panel, off the UI thread.
class FactoryLensProbe {
public:
    const FactoryFit* get(const std::string& path, int track, const std::string& model);
    // A bag topic's CameraInfo, by its folder (bag_folder_topic).
    const FactoryFit* get_bag(const PrepInput& in, const std::string& folder, const std::string& model);

private:
    BackgroundCache<FactoryFit> _cache;
};
class PhotoGroupProbe {
public:
    const PhotoScan* get(const std::string& dir, bool turn, const std::atomic<bool>* cancel = nullptr);

private:
    BackgroundCache<PhotoScan> _cache;
};

}  // namespace gui
