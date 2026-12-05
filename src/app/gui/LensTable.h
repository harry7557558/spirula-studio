#pragma once

// The Mapping section's starting intrinsics: a row per lens folder the
// reconstruction gives its own camera. Each box holds a value, "^" for the row
// above's, or nothing for the automatic one -- the file's factory calibration
// refitted to the row's model, else "^" under a row of the same model, else 0.
// resolve_lens_rows turns the rows into what the boxes show and the run uses.

#include "app/gui/DatasetPrep.h"

#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <tuple>
#include <vector>

namespace gui {

struct LensRow {
    size_t input = 0;
    int sub = -1;          // as CameraGroup::sub
    std::string lens;      // lens folder under the input (lens_dirs), "" for one lens
    std::string prefix;    // under images/: what the manifest names
    std::string model;     // the camera model it is fitted with, "same as above" followed
    int track = -1;        // the video track its factory calibration is keyed by; -1 none
};

// Every lens the reconstruction fits, skipping 360 files unwrapped into views
// (the unwrap sets their lens exactly) and panoramas (nothing to start).
std::vector<LensRow> lens_rows(const std::vector<PrepInput>& inputs,
                               const app::Pano360Options& pano,
                               const std::string& camera_model);
std::vector<LensRow> lens_rows(const PrepJob& job, const std::string& camera_model);

// Where rows after the first keep their boxes; the first row's are the job's.
LensPrior& lens_prior(std::vector<PrepInput>& inputs, const LensRow& row);
const LensPrior& lens_prior(const std::vector<PrepInput>& inputs, const LensRow& row);

// How many distortion coefficients a model takes, and their names in order,
// "" for none. -1 for a model the panel does not offer.
int lens_coefficient_count(const std::string& model);
const char* lens_coefficient_names(const std::string& model);

// A factory calibration fitted to one camera model, in pixels of its frame.
struct FactoryFit {
    int width = 0, height = 0;
    double fx = 0, fy = 0, cx = 0, cy = 0;
    std::vector<double> distortion;   // the model's coefficients, in order
    double max_px = 0;                // the refit's worst error
};

// Reads `path`'s calibrations and fits the one for `track` to `model`; false
// when the file states none, or the model cannot hold it. Slow: a file read
// and a least-squares fit.
bool fit_factory_lens(const std::string& path, int track, const std::string& model,
                      FactoryFit& out);

// What the boxes of one row show and what the run is told.
struct LensCell {
    std::string shown;      // the text in the box
    bool automatic = false; // not typed: a factory, inherited or default value
    bool factory = false;   // the value is the file's calibration
    std::string error;      // why the text cannot be used; it is then ignored
};
struct LensResolved {
    LensCell focal, distortion, centre;
    bool exact = false;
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
};

using FactoryLookup = std::function<const FactoryFit*(const PrepInput&, const LensRow&)>;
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

// Factory fits for the panel, read off the UI thread: the first ask queues the
// fit and returns nullptr until it is done.
class FactoryLensProbe {
public:
    ~FactoryLensProbe();
    const FactoryFit* get(const std::string& path, int track, const std::string& model);

private:
    struct Entry {
        bool done = false;
        bool ok = false;
        FactoryFit fit;
    };
    void run();

    std::mutex _mu;
    std::condition_variable _cv;
    std::map<std::string, std::shared_ptr<Entry>> _known;
    std::deque<std::pair<std::string, std::tuple<std::string, int, std::string>>> _queue;
    std::thread _worker;
    bool _quit = false;
};

}  // namespace gui
