// SfmRunner.cpp -- see SfmRunner.h.

#include "app/gui/SfmRunner.h"

#include "app/gui/SfmOptions.h"

#include "app/gui/SfmInProcess.h"

#include "sfm/core/FeatureFiles.h"
#include "sfm/core/WorkspaceLock.h"

#include <fstream>

#include "i18n/Locale.h"
#include "i18n/catalog/Dataset.h"
#include "i18n/catalog/Lidar.h"
#include "i18n/catalog/Log.h"
#include "i18n/catalog/Rosbag.h"

#include "app/AppPaths.h"
#include "app/gui/Subprocess.h"
#include "core/FileStamp.h"
#include "core/RelativePath.h"
#include "app/LidarDataset.h"
#ifdef SS_TOOL_SFM
// The stage tags the child prints and the manifest it reads; a build without the
// module has no child to run (see availability()).
#include "sfm/core/Log.h"
#include "sfm/core/Manifest.h"
#include "i18n/catalog/Sfm.h"
#endif

#include "app/OwnWeights.h"
#if defined(SS_TOOL_SFM) && defined(SS_HAVE_FLEXGLUE) && SS_HAVE_FLEXGLUE
#include "flexglue/model/Variants.h"
#endif
#if defined(SS_TOOL_SFM) && defined(SS_HAVE_ALIKED) && SS_HAVE_ALIKED
#include "aliked/model/Fetch.h"
#include "loma/Loma.h"
#include "app/gui/FetchSource.h"
#include "nn/io/Fetch.h"
#endif

#ifndef _WIN32
#include <ftw.h>
#endif

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <sstream>
#include <stdexcept>

namespace fs = std::filesystem;
namespace dmsg = spirula::i18n::msg::dataset;
namespace lmsg = spirula::i18n::msg::log;
using spirula::i18n::format;

// Shorthand: every log line that carries a path or a count is a format()
// call, and there are enough of them here to be worth a short name.
inline std::string fmt(const spirula::i18n::Msg& m,
                       std::initializer_list<spirula::i18n::Arg> a) {
    return format(m, a);
}

namespace gui {

namespace {

// A failed Vulkan call is the child's own English diagnostic -- a result name
// and a source line -- not interface copy, so it is matched as one.
bool child_line_is_gpu_failure(const std::string& l) {
    return l.find("VK_ERROR_DEVICE_LOST") != std::string::npos ||
           l.find("VK_ERROR_OUT_OF_DEVICE_MEMORY") != std::string::npos;
}

// Worth showing to somebody who is not debugging: the child's own [run] block
// and anything it flagged. Both halves are asked of the catalog the child
// printed from, so a `--lang ja` run classifies as well as an English one.
bool child_line_is_notable(const std::string& l) {
#ifndef SS_TOOL_SFM
    (void)l;
    return false;
#else
    const std::string run = sfm::slog::prefix(sfm::slog::Tag::Run);
    if (l.compare(0, run.size(), run) == 0) return true;
    for (const char* word : {spirula::i18n::msg::sfm::word_warning.get(),
                             spirula::i18n::msg::sfm::word_error.get()}) {
        const size_t at = l.find(word);
        // After the tag column, not anywhere: a path with "error" in it is not
        // a warning.
        if (at != std::string::npos && at <= run.size() + 2) return true;
    }
    return false;
#endif
}

// NOT std::filesystem::remove_all -- on the torch build libtorch.so interposes
// an ABI-incompatible copy (see AGENTS.md gotchas).
void remove_tree(const fs::path& p) {
#ifndef _WIN32
    nftw(p.string().c_str(),
         [](const char* f, const struct stat*, int, struct FTW*) {
             return ::remove(f);
         }, 16, FTW_DEPTH | FTW_PHYS);
#else
    std::error_code ec;
    std::filesystem::remove_all(p, ec);
#endif
}
std::string sweep_sfm_intermediates(const std::string& ws,
                                    const sfm::resume::WorkspaceLock* held = nullptr) {
    std::error_code ec;
    if (ws.empty() || !fs::is_directory(ws, ec)) return {};
    try {
        const fs::path dir(ws);
        std::optional<sfm::resume::WorkspaceLock> own;
        if (!held || (held->workspace() != ws &&
                      !fs::equivalent(held->workspace(), dir, ec)))
            held = &own.emplace(ws);
        const fs::path features = dir / "features";
        if (sfm::isFeatureDirectoryLink(features)) {
            fs::remove(features);
        } else {
            sfm::sweepStaleFeatures(features);
            if (fs::is_directory(fs::symlink_status(features)) && fs::is_empty(features))
                fs::remove(features);
        }
        remove_tree(dir / ".progress");
        held->clear();
        fs::remove(dir / "matches.bin", ec);
        fs::remove(dir / "matches.bin.bak", ec);
    } catch (const sfm::resume::WorkspaceLockError& e) {
        return e.what();
    } catch (const fs::filesystem_error& e) {
        return fmt(spirula::i18n::msg::sfm::extract_failed_file,
                   {e.path1().string(), e.code().message()});
    }
    return {};
}


// The mapper only writes a model when it finishes, so any model on disk is
// from a completed run.
bool has_model(const fs::path& sparse) {
    std::error_code ec;
    for (fs::directory_iterator it(sparse, ec), end; !ec && it != end;
         it.increment(ec))
        if (fs::exists(it->path() / "cameras.bin", ec)) return true;
    return false;
}

}  // namespace

std::vector<std::string> sfm_fetched_weights(int features, int matcher) {
    std::vector<std::string> out;
#if defined(SS_TOOL_SFM) && defined(SS_HAVE_ALIKED) && SS_HAVE_ALIKED
    const std::string f = features > 0 ? sfm_pick(kSfmFeatures, features) : "";
    if (f.rfind("aliked", 0) == 0) {
        out.push_back(f);
        if (matcher == 1) out.push_back("aliked-lightglue");
    }
#else
    (void)features;
    (void)matcher;
#endif
    return out;
}

bool sfm_weights_missing(const std::string& id) {
#if defined(SS_TOOL_SFM) && defined(SS_HAVE_ALIKED) && SS_HAVE_ALIKED
    const aliked::ModelSource* src = aliked::find_model_source(id);
    return src && app::own_weights_path(id).empty() &&
           !file_is_cached(nn::cached_path(src->onnx), src->onnx.bytes);
#else
    (void)id;
    return false;
#endif
}

std::vector<PendingDownload> sfm_feature_downloads(int features, int matcher) {
    std::vector<PendingDownload> out;
#if defined(SS_TOOL_SFM) && defined(SS_HAVE_ALIKED) && SS_HAVE_ALIKED
    for (const std::string& id : sfm_fetched_weights(features, matcher))
        if (sfm_weights_missing(id))
            out.push_back(pending_download(aliked::find_model_source(id)->onnx));
#else
    (void)features;
    (void)matcher;
#endif
    return out;
}

std::vector<std::string> sfm_own_weights(int features, int matcher) {
    std::vector<std::string> out;
#if defined(SS_TOOL_SFM) && defined(SS_HAVE_LOMA) && SS_HAVE_LOMA
    const std::string f = features > 0 ? sfm_pick(kSfmFeatures, features) : "";
    // A bundle chosen for the matcher fills the other two, so it is asked first.
    if (f.rfind("loma", 0) == 0) {
        if (matcher == 1) out.push_back(f);
        out.push_back(loma::descriptor_for_matcher(f));
        out.push_back("loma-dad");
    }
#if defined(SS_HAVE_FLEXGLUE) && SS_HAVE_FLEXGLUE
    if (matcher == 2) out.push_back(flexglue::kModelId);
#endif
#else
    (void)features;
    (void)matcher;
#endif
    return out;
}

bool sfm_features_cached(int features, int matcher) {
    for (const std::string& id : sfm_own_weights(features, matcher))
        if (app::own_weights_path(id).empty()) return false;
    return sfm_feature_downloads(features, matcher).empty();
}

std::string SfmRunner::availability() {
#ifndef SS_TOOL_SFM
    return lmsg::err_no_sfm_module.get();
#else
    if (app::exe_path().empty())
        return lmsg::err_no_exe_path.get();
    return "";
#endif
}

SfmRunner::~SfmRunner() {
    cancel();
    if (_worker.joinable()) _worker.join();
}

void SfmRunner::start(const SfmJob& job, RunFilms films, MaskRecordDraft mask_draft) {
    if (_state.load() == State::Running) return;
    if (_worker.joinable()) _worker.join();
    _cancel = false;
    _partial = false;
    _not_metric = false;
    _have_status = false;
    _status_mtime = 0;
    _map_work = MappingWork(job.mapper == 1);
    _films = films;
    _prog.reset();
    if (_films.frames) _films.frames->clear();
    if (_films.masks) _films.masks->clear();
    if (_films.geometry) _films.geometry->clear();
    std::string sweep;
    {
        std::lock_guard<std::mutex> lk(_mu);
        _error.clear();
        _dataset_dir.clear();
        _made_cloud.clear();
        _cloud_scans = {};
        _image_dir.clear();
        _mask_dir.clear();
        _progress_dir.clear();
        _features_dir.clear();
        _matches_path.clear();
        _sfm_image_dir.clear();
        _sfm_mask_dir.clear();
        sweep.swap(_sweep_dir);
        std::error_code ec;
        if (sweep == job.prep.workspace || fs::equivalent(sweep, job.prep.workspace, ec))
            sweep.clear();
        _live = job;
    }
    _state = State::Running;
    _worker = std::thread([this, job = job, sweep = std::move(sweep),
                           mask_draft = std::move(mask_draft)]() mutable {
        if (const std::string err = sweep_sfm_intermediates(sweep); !err.empty())
            log(err, false);
        run(std::move(job), std::move(mask_draft));
    });
}

void SfmRunner::update(const SfmJob& job) {
    std::lock_guard<std::mutex> lk(_mu);
    _live = job;
}

void SfmRunner::take_reconstruction(SfmJob& job) {
    std::lock_guard<std::mutex> lk(_mu);
    static_cast<SfmReconSettings&>(job) = _live;
    // The lens is a reconstruction setting that happens to be stored on the
    // input it describes. The list itself cannot change while a run is live.
    for (size_t i = 0; i < job.prep.inputs.size() &&
                       i < _live.prep.inputs.size(); i++) {
        job.prep.inputs[i].camera_model = _live.prep.inputs[i].camera_model;
        job.prep.inputs[i].bag.models = _live.prep.inputs[i].bag.models;
        job.prep.inputs[i].focal_factor = _live.prep.inputs[i].focal_factor;
        job.prep.inputs[i].lens_exact = _live.prep.inputs[i].lens_exact;
        job.prep.inputs[i].lens_priors = _live.prep.inputs[i].lens_priors;
        job.prep.inputs[i].subcameras = _live.prep.inputs[i].subcameras;
        job.prep.inputs[i].sequential = _live.prep.inputs[i].sequential;
        job.prep.inputs[i].use_imu = _live.prep.inputs[i].use_imu;
        job.prep.inputs[i].use_gps = _live.prep.inputs[i].use_gps;
    }
}

void SfmRunner::take_geometry(SfmJob& job) {
    std::lock_guard<std::mutex> lk(_mu);
    job.geometry = _live.geometry;
}

void SfmRunner::take_dense(SfmJob& job) {
    std::lock_guard<std::mutex> lk(_mu);
    job.dense = _live.dense;
}

void SfmRunner::take_selection(PrepJob& prep) {
    std::lock_guard<std::mutex> lk(_mu);
    prep.skip_blurry = _live.prep.skip_blurry;
    prep.blur_px = _live.prep.blur_px;
    prep.blur_neighbour = _live.prep.blur_neighbour;
    prep.similar_bits = _live.prep.similar_bits;
}

void SfmRunner::take_masking(PrepJob& prep) {
    std::lock_guard<std::mutex> lk(_mu);
    prep.mask_enable = _live.prep.mask_enable;
    prep.inference_devices = _live.prep.inference_devices;
    prep.mask_prompt = _live.prep.mask_prompt;
    prep.mask_negative_prompt = _live.prep.mask_negative_prompt;
    prep.mask_feature_prompt = _live.prep.mask_feature_prompt;
    prep.mask_keep_subject = _live.prep.mask_keep_subject;
    prep.mask_max_image_size = _live.prep.mask_max_image_size;
    prep.mask_dilate_ratio = _live.prep.mask_dilate_ratio;
    prep.mask_threshold = _live.prep.mask_threshold;
    prep.mask_nms = _live.prep.mask_nms;
    prep.mask_memory = _live.prep.mask_memory;
    prep.mask_detect_every = _live.prep.mask_detect_every;
    prep.mask_memory_frames = _live.prep.mask_memory_frames;
    prep.mask_clicks = _live.prep.mask_clicks;
    prep.mask_model_path = _live.prep.mask_model_path;
    prep.mask_detector_path = _live.prep.mask_detector_path;
    prep.mask_detector_threshold = _live.prep.mask_detector_threshold;
    prep.image_gamut = _live.prep.image_gamut;
    prep.image_is_linear = _live.prep.image_is_linear;
    prep.image_exposure = _live.prep.image_exposure;
}

void SfmRunner::cancel() { _cancel = true; }

std::string SfmRunner::stage() {
    return _prog.stage(_prog.current()).detail;
}
float SfmRunner::progress() const {
    return _prog.stage(_prog.current()).fraction;
}
std::string SfmRunner::error() {
    std::lock_guard<std::mutex> lk(_mu);
    return _error;
}
std::string SfmRunner::dataset_dir() {
    std::lock_guard<std::mutex> lk(_mu);
    return _dataset_dir;
}
std::string SfmRunner::made_cloud() {
    std::lock_guard<std::mutex> lk(_mu);
    return _made_cloud;
}
std::pair<int, int> SfmRunner::cloud_scans() {
    std::lock_guard<std::mutex> lk(_mu);
    return _cloud_scans;
}
std::string SfmRunner::image_dir() {
    std::lock_guard<std::mutex> lk(_mu);
    return _image_dir;
}
bool SfmRunner::mask_flipped() const { return _mask_flipped.load(); }

std::string SfmRunner::mask_dir() {
    std::lock_guard<std::mutex> lk(_mu);
    return _mask_dir;
}
std::string SfmRunner::progress_dir() {
    std::lock_guard<std::mutex> lk(_mu);
    return _progress_dir;
}

std::string SfmRunner::thumbs_dir() {
    std::lock_guard<std::mutex> lk(_mu);
    return _progress_dir.empty() ? std::string()
                                : (fs::path(_progress_dir) / "thumbs").string();
}

std::string SfmRunner::live_matches_path() {
    std::lock_guard<std::mutex> lk(_mu);
    return _progress_dir.empty() ? std::string()
                                : (fs::path(_progress_dir) / "live_matches.bin").string();
}
std::string SfmRunner::features_dir() {
    std::lock_guard<std::mutex> lk(_mu);
    return _features_dir;
}
std::string SfmRunner::matches_path() {
    std::lock_guard<std::mutex> lk(_mu);
    return _matches_path;
}
std::string SfmRunner::sfm_image_dir() {
    std::lock_guard<std::mutex> lk(_mu);
    return _sfm_image_dir;
}
std::string SfmRunner::sfm_mask_dir() {
    std::lock_guard<std::mutex> lk(_mu);
    return _sfm_mask_dir;
}

void SfmRunner::sweep_intermediates(const sfm::resume::WorkspaceLock* held) {
    if (_state.load() == State::Running) return;
    std::string ws;
    {
        std::lock_guard<std::mutex> lk(_mu);
        ws.swap(_sweep_dir);
    }
    if (const std::string err = sweep_sfm_intermediates(ws, held); !err.empty())
        log(err, false);
}
void SfmRunner::keep_intermediates() {
    std::lock_guard<std::mutex> lk(_mu);
    _sweep_dir.clear();
}
void SfmRunner::log(const std::string& line, bool detail) {
    _prog.note(line, detail);
}

void SfmRunner::set_stage_if_new(Stage st, const char* s, bool relabel) {
    const bool same_stage = _prog.current() == st;
    if (same_stage && _prog.stage(st).detail == s) return;
    if (!same_stage || !relabel) return set_stage(st, s);
    _prog.detail(st, s);
    log(std::string("==== ") + s + " ====", /*detail=*/false);
}

void SfmRunner::set_stage(Stage st, const std::string& s) {
    _prog.enter(st, s);
    // One line per step, and the skeleton the default log view is read as:
    // without it a step whose own output is all detail looks like nothing
    // happening at all.
    log("==== " + s + " ====", /*detail=*/false);
}

// Where the run is, from the snapshot the child writes (status.bin) rather
// than from its translated stdout. Cheap to call per output line: one stat,
// and a read only when the file actually moved.
void SfmRunner::poll_status() {
    RunStatus st;
    if (read_status(_progress_dir, _status_mtime, st)) apply_status(st);
}

// One consumer for both transports: the child's status.bin and the in-process
// event fold say the same thing in the same shape.
void SfmRunner::apply_status(const RunStatus& st) {
    switch (st.stage) {
        case 0: set_stage_if_new(Stage::Features, lmsg::stage_finding_features.get());
                _prog.count(Stage::Features, st.done, st.total); break;
        // Reading the features and choosing pairs are matching too -- minutes
        // with a learned frontend. Each phase counts something different, so
        // each is a bar of its own.
        case 6: set_stage_if_new(Stage::Matching, lmsg::stage_reading_features.get());
                _prog.count(Stage::Matching, st.done, st.total); break;
        case 7: set_stage_if_new(Stage::Matching, lmsg::stage_selecting_pairs.get());
                _prog.count(Stage::Matching, st.done, st.total); break;
        case 10: set_stage_if_new(Stage::Matching, lmsg::stage_measuring_focals.get());
                 _prog.count(Stage::Matching, st.done, st.total); break;
        case 1: set_stage_if_new(Stage::Matching, lmsg::stage_matching_images.get());
                _prog.count(Stage::Matching, st.done, st.total); break;
        // One bar over the whole step, whatever it is doing: a seed retry comes
        // back to seeding mid-run, and the finishing solves place no image.
        case 2: case 3: case 4: case 8: case 9: case 11: {
            if (st.stage == 11) _map_work.initialized(st.done, st.total);
            if (st.stage == 2) _map_work.placed(st.done, st.total);
            if (st.stage == 3) _map_work.levels(st.done, st.total);
            if (st.stage == 9) _map_work.refining();
            set_stage_if_new(Stage::Mapping,
                             st.stage == 8   ? lmsg::stage_seeding.get()
                             : st.stage == 9 ? lmsg::stage_refining.get()
                                             : lmsg::stage_reconstructing.get(),
                             /*relabel=*/true);
            if (_map_work.work() > 0.0) _prog.fraction(Stage::Mapping, (float)_map_work.work());
            break;
        }
        default: break;
    }
    if (st.finished) {
        _partial = st.partial;
        _not_metric = !st.metric;
        _have_status = true;
    }
}

#ifdef SS_TOOL_SFM
// The panel's per-input rows become the manifest's camera groups, keyed on the
// sub-folder each input's frames went into. The focal is a fraction of the
// width up to here: the width is not known until the frames exist.
sfm::Manifest SfmRunner::build_manifest(const SfmJob& job, const PrepResult& prep) {
    const std::string& ws = job.prep.workspace;
    sfm::Manifest man;
    man.image_dir = spirula::relative_to_dir(prep.image_dir, ws);
    const bool per_file = job.prep.inputs.size() > 1 &&
                          job.image_gamut.empty() && !job.image_is_linear;
    man.image_colors = source_colors(job.prep, per_file);
    man.point_color = resolve_point_color(job, job.prep.inputs);
    // Named here only when the reconstruction is to read them: the manifest is
    // the other way masks reach it, so leaving it in would undo --no-masks.
    if (!prep.mask_dir.empty() && job.mask_features) {
        man.mask_dir = spirula::relative_to_dir(prep.mask_dir, ws);
        man.has_mask_flipped = true;
        man.mask_flipped = prep.mask_dir_flipped;
    }
    // The rows the panel showed, and the model each one resolved to once "same
    // as above" was followed through the list (camera_group_models).
    const std::vector<CameraGroup> groups = camera_groups(job.prep.inputs);
    const std::vector<std::string> models =
        camera_group_models(job.prep.inputs, groups, job.camera_model);

    for (size_t i = 0; i < groups.size(); i++) {
        const CameraGroup& g = groups[i];
        const PrepInput& in = job.prep.inputs[g.input];
        sfm::ManifestCamera c;
        c.prefix = g.rel;
        // For the whole capture the panel's own "Camera / lens" is the single
        // source of truth and is already in the argv; only a named group adds one.
        if (!g.rel.empty() && !models[i].empty()) c.model = models[i];
        // A 360 file's views are not in the lens table: their focal is the plan's.
        const bool unwrapped =
            in.pano360.valid() && input_pano(job.prep, in).mode != app::Pano360Mode::Off;
        const float focal = unwrapped ? group_focal(job.prep.inputs, g) : 0.0f;
        if (focal > 0) {
            const std::string dir =
                (g.rel.empty() ? fs::path(prep.image_dir)
                               : fs::path(prep.image_dir) / g.rel).string();
            int W = 0, H = 0;
            if (!DatasetPrep::first_image_dims(dir, W, H)) {
                log(fmt(lmsg::sfm_focal_unreadable, {dir}));
            } else {
                c.focal = (double)focal * W;
                c.exact = job.prep.inputs[g.input].lens_exact;
                char buf[32];
                std::snprintf(buf, sizeof buf, "%g", c.focal);
                log(fmt(lmsg::sfm_initial_focal,
                        {g.rel.empty() ? lmsg::sfm_the_capture.get() : g.rel.c_str(),
                         buf, focal, (long long)W}));
            }
        }
        if (!c.model.empty() || c.focal > 0) man.cameras.push_back(std::move(c));
    }
    append_lens_rows(job, prep, man);
    for (const PrepCapture& pc : prep.captures) {
        const PrepInput* bag = nullptr;
        for (const PrepInput& in : job.prep.inputs)
            if (in.is_bag && in.path == pc.path && in.subdir == pc.subdir) bag = &in;
        if (bag) {
            append_bag_captures(job, *bag, man);
            continue;
        }
        sfm::ManifestCapture c;
        c.prefix = pc.subdir;
        c.telemetry = spirula::relative_to_dir(pc.path, ws);
        c.fps = pc.fps;
        c.time_offset = pc.time_offset;
        // The track tracked extraction left; only frames named by source index fit it.
        if (job.prep.track_camera && pc.source_indices()) {
            const std::string track = track_file(ws, pc.subdir);
            std::error_code ec;
            if (fs::exists(track, ec)) c.track = spirula::relative_to_dir(track, ws);
        }
        for (const PrepInput& in : job.prep.inputs)
            if (in.is_video && in.path == pc.path && in.subdir == pc.subdir) {
                c.imu = in.use_imu;
                c.gps = in.use_gps;
                c.lens = !in.pano360.is_fisheye();
            }
        man.captures.push_back(std::move(c));
    }
    for (const PrepInput& in : job.prep.inputs)
        if (!in.is_video && (!in.use_imu || !in.use_gps))
            man.exif.push_back({in.subdir, in.use_gps, in.use_imu});
    man.rigs = build_rigs(job.prep, &prep);
    man.sequences = build_sequences(job);
    return man;
}

namespace {

// What extraction wrote beside a bag's sensor logs (app::extract_bag), its
// paths made the workspace's and its folders images/'s.
bool read_bag_manifest(const std::string& ws, const PrepInput& in, sfm::Manifest& out) {
    const fs::path path = fs::path(bag_sensor_dir(ws, in)) / "manifest.yaml";
    std::error_code ec;
    if (!fs::exists(path, ec)) return false;
    try {
        out = sfm::manifest_read(path.string());
    } catch (const std::exception&) {
        return false;
    }
    auto under = [&](const std::string& p) {
        return p.empty() ? p : spirula::relative_to_dir((fs::path(out.base_dir) / p).lexically_normal().string(), ws);
    };
    auto join = [&](const std::string& p) { return in.subdir.empty() ? p : p.empty() ? in.subdir : in.subdir + "/" + p; };
    for (sfm::ManifestCapture& c : out.captures) {
        c.prefix = join(c.prefix);
        c.telemetry = under(c.telemetry);
        c.track = under(c.track);
    }
    for (sfm::ManifestCamera& c : out.cameras) c.prefix = join(c.prefix);
    for (sfm::RigDef& d : out.rigs) {
        d.name = join(d.name);
        for (sfm::RigMemberDef& m : d.members) m.prefix = join(m.prefix);
    }
    return true;
}

}  // namespace

// A bag's capture is a capture per topic folder, each timed and calibrated by
// its sensor log; the row's switches say which halves are read.
void SfmRunner::append_bag_captures(const SfmJob& job, const PrepInput& in, sfm::Manifest& man) {
    sfm::Manifest bag;
    if (!read_bag_manifest(job.prep.workspace, in, bag)) {
        log(fmt(spirula::i18n::msg::rosbag::gui_no_manifest, {bag_sensor_dir(job.prep.workspace, in)}));
        return;
    }
    // A camera of another model than the row's, which the rest are fitted with,
    // is a camera of its own (bag_folder_lenses).
    const std::string own = input_lens(job.prep.inputs, input_index(job.prep, in), job.camera_model);
    const std::vector<std::string> folders = bag_folders(in);
    const std::vector<std::string> lenses = bag_folder_lenses(in, own);
    for (size_t k = 0; k < folders.size(); k++) {
        if (lenses[k] == own) continue;
        sfm::ManifestCamera c;
        c.prefix = in.subdir.empty() ? folders[k] : in.subdir + "/" + folders[k];
        c.model = lenses[k];
        auto same = std::find_if(man.cameras.begin(), man.cameras.end(), [&](const sfm::ManifestCamera& m) {
            return m.prefix == c.prefix && !m.selects();
        });
        if (same == man.cameras.end()) man.cameras.push_back(std::move(c));
        else same->model = c.model;
    }
    for (sfm::ManifestCapture& c : bag.captures) {
        c.imu = c.imu && in.use_imu;
        c.gps = c.gps && in.use_gps;
        c.lens = c.lens && in.bag.calibration;
        if (!job.prep.track_camera) c.track.clear();
        man.captures.push_back(std::move(c));
    }
}

// The Mapping table's rows as manifest cameras. Pixels are of the frames as
// written; a factory value stated at another size is scaled to them when the
// shape matches, and dropped when it does not.
void SfmRunner::append_lens_rows(const SfmJob& job, const PrepResult& prep, sfm::Manifest& man) {
    // The photos as written, which is what the run will split.
    std::map<std::string, PhotoScan> scans;
    const PhotoGroupLookup photos = [&](const PrepInput&, int, const std::string& rel) -> const PhotoScan* {
        const fs::path dir = rel.empty() ? fs::path(prep.image_dir) : fs::path(prep.image_dir) / rel;
        auto it = scans.find(dir.string());
        if (it == scans.end()) it = scans.emplace(dir.string(), scan_photo_groups(dir.string(), false)).first;
        return &it->second;
    };
    const std::vector<LensRow> rows =
        lens_rows(job.prep.inputs, job.prep.pano, job.camera_model, photos, job.camera_mode == 2);
    const FactoryLookup factory = factory_lookup_now();
    auto dir_of = [&](const LensRow& r) {
        return (r.prefix.empty() ? fs::path(prep.image_dir) : fs::path(prep.image_dir) / r.prefix)
            .string();
    };
    const LensFrameSize frame_size = [&](const LensRow& r, int& w, int& h) {
        if (r.group.width > 0) {
            w = r.group.width;
            h = r.group.height;
            return true;
        }
        return DatasetPrep::first_image_dims(dir_of(r), w, h);
    };
    const std::vector<LensResolved> res =
        resolve_lens_rows(rows, job.prep.inputs, first_lens_prior(job), factory, frame_size);
    for (size_t k = 0; k < rows.size(); k++) {
        const LensRow& row = rows[k];
        const LensResolved& r = res[k];
        const char* name = row.prefix.empty() ? lmsg::sfm_the_capture.get() : row.prefix.c_str();
        for (const LensCell* cell : {&r.focal, &r.distortion, &r.centre})
            if (!cell->error.empty()) log(fmt(lmsg::sfm_lens_ignored, {name, cell->error}));
        int W = 0, H = 0;
        const bool sized = frame_size(row, W, H);
        auto scale = [&](int rw, int rh, double& by) {
            by = 1.0;
            if (rw <= 0 || rh <= 0) return true;
            if (!sized) return false;
            const double sx = (double)W / rw, sy = (double)H / rh;
            by = sx;
            return std::fabs(sx - sy) <= 0.005 * sx;
        };
        sfm::ManifestCamera c;
        c.prefix = row.prefix;
        if (!row.prefix.empty() || row.split) c.model = row.model;
        if (row.split) {
            c.size[0] = row.group.width;
            c.size[1] = row.group.height;
            c.has_exif_camera = true;
            c.exif_camera = row.group.exif_camera;
            c.exif_focal = {row.group.focal_lo, row.group.focal_hi};
        }
        double by = 1.0;
        // An EXIF focal is the run's own reading, unless it is to be held.
        const bool exif_only = r.focal.automatic && r.focal.exif && !r.exact;
        if (r.focal.error.empty() && r.focal_px > 0 && !exif_only &&
            scale(r.focal_ref_w, r.focal_ref_h, by)) {
            c.focal = r.focal_px * by;
            c.exact = r.exact;
            c.from_factory = r.focal.factory;
            if (sized) {
                char buf[32];
                std::snprintf(buf, sizeof buf, "%g", c.focal);
                log(fmt(lmsg::sfm_initial_focal, {name, buf, c.focal / W, (long long)W}));
            }
        }
        if (r.distortion.error.empty() &&
            std::any_of(r.coeffs.begin(), r.coeffs.end(), [](double v) { return v != 0.0; }))
            c.distortion = r.coeffs;
        if (r.centre.error.empty() && (r.dx != 0.0 || r.dy != 0.0) && sized &&
            scale(r.centre_ref_w, r.centre_ref_h, by))
            c.principal_point = {0.5 * W + r.dx * by, 0.5 * H + r.dy * by};
        if (r.factory_max_px > 0)
            log(fmt(lmsg::sfm_lens_factory, {name, row.model, r.factory_max_px}));
        else if (r.factory_misfit_px > 0)
            log(fmt(lmsg::sfm_lens_misfit, {name, row.model, r.factory_misfit_px}));
        c.factory = !r.factory_off;
        if (c.focal <= 0 && c.distortion.empty() && c.principal_point.empty() && c.factory) continue;
        auto same = std::find_if(man.cameras.begin(), man.cameras.end(), [&](const sfm::ManifestCamera& m) {
            return m.prefix == c.prefix && !m.selects() && !c.selects();
        });
        if (same == man.cameras.end()) {
            man.cameras.push_back(std::move(c));
            continue;
        }
        same->focal = c.focal;
        same->exact = c.exact;
        same->from_factory = c.from_factory;
        same->distortion = c.distortion;
        same->principal_point = c.principal_point;
        same->factory = c.factory;
    }
}

std::vector<sfm::SequenceDef> SfmRunner::build_sequences(const SfmJob& job) {
    std::vector<sfm::SequenceDef> out;
    for (const PrepInput& in : job.prep.inputs)
        for (std::vector<std::string>& members : input_sequences(job.prep, in)) {
            sfm::SequenceDef d;
            d.members = std::move(members);
            out.push_back(std::move(d));
        }
    return out;
}

namespace {

// What input `in`'s file says about the lenses `d` lists (lens_dirs order), if
// its frames were kept at one instant (lenses sharing a frame always are): a
// 360 packing's views sit where extraction chose; a dual fisheye's back to back.
bool apply_known_lenses(const PrepJob& prep, const PrepResult* res, const PrepInput& in,
                        sfm::RigDef& d) {
    if (!in.subcameras.empty() || in.active_lens >= 0) return false;
    if (cut_lenses(in) == 2 && d.members.size() == 2) {
        d.kind = "dual-fisheye";
        return sfm::applyRigKind(d).empty();
    }
    // A stitched photo's views are of one instant by construction.
    const bool stitched_photo = !in.is_video && in.pano360.valid();
    if (!stitched_photo && (!in.is_video || !res)) return false;
    bool lockstep = stitched_photo;
    for (size_t k = 0; res && k < res->captures.size(); k++)
        if (res->captures[k].path == in.path && res->captures[k].subdir == in.subdir)
            lockstep = res->captures[k].lockstep;
    if (!lockstep) return false;
    if (in.pano360.valid()) {
        std::vector<app::Pano360View> views;
        for (app::Pano360View& v : app::pano360_views(in.pano360, input_pano(prep, in)))
            if (!v.dir.empty()) views.push_back(v);
        if (views.size() != d.members.size()) return false;
        // Faces of an EAC packing: five per lens read, lens by lens; a panorama
        // pair's share one centre. The rotations are refined all the same: a
        // GoPro calibrates 0.1-0.5 deg off the cut ones, 6 px here.
        const size_t per_lens = in.pano360.sphere() ? views.size()
                                                    : views.size() / (size_t)std::max(1, in.pano360.lens_count());
        for (size_t m = 0; m < views.size(); m++) {
            sfm::RigMemberDef& md = d.members[m];
            md.has_ext = true;
            for (int r = 0; r < 3; r++)
                for (int c = 0; c < 3; c++) md.ext.R[3 * r + c] = views[m].rot[3 * c + r];
            md.ext.t = {0, 0, 0};
            md.ext_fixed = false;
            md.dof = m < per_lens ? sfm::kRigDofRotation : sfm::kRigDofAll;
        }
        return true;
    }
    if (is_dual_lens(in) && d.members.size() == 2) {
        d.kind = "dual-fisheye";
        return sfm::applyRigKind(d).empty();
    }
    return false;
}

}  // namespace

// The rows' rig choices as definitions (sfm/core/Rig.h): "this input's
// lenses" is a rig per input; a shared letter joins rows across inputs, as
// captures of one rig when every input contributes the same lens folders.
std::vector<sfm::RigDef> SfmRunner::build_rigs(const PrepJob& prep, const PrepResult* res) {
    std::vector<sfm::RigDef> out;
    auto join = [](const std::string& a, const std::string& b) {
        return a.empty() ? b : b.empty() ? a : a + "/" + b;
    };
    // Per input, the lens folders under its subdir: the sub-camera rows, or a
    // video's tracks / views.
    std::vector<std::vector<std::string>> lenses(prep.inputs.size());
    for (size_t i = 0; i < prep.inputs.size(); i++) {
        const PrepInput& in = prep.inputs[i];
        if (!in.subcameras.empty()) continue;
        lenses[i] = lens_dirs(prep, in);
    }
    // "This input's lenses": one rig per input. A bag's are its cameras
    // triggered together, placed by its tf where extraction found them.
    for (size_t i = 0; i < prep.inputs.size(); i++) {
        const PrepInput& in = prep.inputs[i];
        if (in.is_bag) {
            sfm::Manifest bag;
            if (in.rig != kRigOwn || !in.bag.rig) continue;
            if (res && read_bag_manifest(prep.workspace, in, bag)) {
                out.insert(out.end(), bag.rigs.begin(), bag.rigs.end());
                continue;
            }
            for (const std::vector<std::string>& g : bag_rigs(in)) {
                sfm::RigDef d;
                d.name = join(in.subdir, g[0]);
                for (const std::string& m : g) {
                    sfm::RigMemberDef md;
                    md.prefix = join(in.subdir, m);
                    d.members.push_back(md);
                }
                out.push_back(std::move(d));
            }
            continue;
        }
        std::vector<std::string> members;
        if (in.subcameras.empty()) {
            if (in.rig == kRigOwn) members = lenses[i];
        } else {
            for (const SubCamera& sc : in.subcameras)
                if (sc.rig == kRigOwn) members.push_back(sc.rel);
        }
        if (members.size() < 2) continue;
        sfm::RigDef d;
        d.name = in.subdir.empty() ? std::string("rig") : in.subdir;
        bool dual = false;
        for (const SubCamera& sc : in.subcameras) dual = dual || (sc.rig == kRigOwn && sc.rig_dual_fisheye);
        for (const std::string& m : members) {
            sfm::RigMemberDef md;
            md.prefix = join(in.subdir, m);
            d.members.push_back(md);
        }
        if (!apply_known_lenses(prep, res, in, d) && dual && members.size() == 2) {
            d.kind = "dual-fisheye";
            sfm::applyRigKind(d);
        }
        out.push_back(std::move(d));
    }
    // The shared letters.
    for (int letter = 0; letter < kRigShared; letter++) {
        const int id = kRigFirstShared + letter;
        // input -> the lens folders it contributes under this letter
        std::vector<std::pair<size_t, std::vector<std::string>>> parts;
        bool dual = false;
        for (size_t i = 0; i < prep.inputs.size(); i++) {
            const PrepInput& in = prep.inputs[i];
            std::vector<std::string> mine;
            if (in.subcameras.empty()) {
                if (in.rig == id) {
                    mine = lenses[i].empty() ? std::vector<std::string>{""} : lenses[i];
                    dual = dual || in.rig_dual_fisheye;
                }
            } else {
                for (const SubCamera& sc : in.subcameras)
                    if (sc.rig == id) {
                        mine.push_back(sc.rel);
                        dual = dual || sc.rig_dual_fisheye;
                    }
            }
            if (!mine.empty()) parts.push_back({i, std::move(mine)});
        }
        if (parts.empty()) continue;
        sfm::RigDef d;
        d.name = rig_letter(letter);
        bool same = parts.size() > 1 && parts[0].second.size() > 1;
        for (const auto& p : parts) same = same && p.second == parts[0].second;
        if (same) {
            // One rig behind several inputs: captures, and members relative
            // to each.
            for (const auto& p : parts) d.captures.push_back(prep.inputs[p.first].subdir);
            for (const std::string& m : parts[0].second) {
                sfm::RigMemberDef md;
                md.prefix = m;
                d.members.push_back(md);
            }
        } else {
            for (const auto& p : parts)
                for (const std::string& m : p.second) {
                    sfm::RigMemberDef md;
                    md.prefix = join(prep.inputs[p.first].subdir, m);
                    d.members.push_back(md);
                }
        }
        if (d.members.size() < 2) continue;
        // One rig behind several files of one camera takes what the first
        // says, if every one of them says the same.
        bool known = parts.size() == 1 || same;
        for (size_t k = 1; known && k < parts.size(); k++) {
            const PrepInput& a = prep.inputs[parts[0].first];
            const PrepInput& b = prep.inputs[parts[k].first];
            known = a.pano360.valid() == b.pano360.valid() &&
                    a.pano360.packing == b.pano360.packing && a.pano360.lenses == b.pano360.lenses &&
                    is_dual_lens(a) == is_dual_lens(b);
            sfm::RigDef probe;
            probe.members = d.members;
            known = known && apply_known_lenses(prep, res, b, probe);
        }
        known = known && apply_known_lenses(prep, res, prep.inputs[parts[0].first], d);
        if (!known && dual && d.members.size() == 2) {
            d.kind = "dual-fisheye";
            sfm::applyRigKind(d);
        }
        out.push_back(std::move(d));
    }
    return out;
}
#endif  // SS_TOOL_SFM

// Flags that describe the model rather than the execution device, which is
// appended at launch. The manifest comes as its TEXT, written to a file there.
std::vector<std::string> SfmRunner::recon_args(const SfmJob& job,
                                               const PrepResult& prep) {
    std::vector<std::string> argv = {
        "--quality", sfm_pick(kSfmQuality, job.quality, 2),
        "--camera-model", job.camera_model,
        "--camera-mode", sfm_pick(kSfmCameraMode, job.camera_mode, 1),
        "--mapper", sfm_pick(kSfmMapper, job.mapper),
        "--features", sfm_pick(kSfmFeatures, job.features),
        // A descriptor-reading matcher with SIFT is a usage error, so the
        // choice goes through the frontend.
        "--matcher", sfm_matcher_for(job.features, job.matcher),
        "--pairs", sfm_pick(kSfmPairs, sfm_pairs(job.pairs)),
    };
    // Only where they mean something: they are in the match stage's signature.
    if (sequential_pairing(job)) {
        argv.push_back("--overlap");
        argv.push_back(std::to_string(job.overlap));
        if (!job.loop_closure) argv.push_back("--no-loop-closure");
    }
    // Two flags, three states: hold during mapping, and hold in the finishing
    // pass as well.
    if (job.distortion_refine >= 1) argv.push_back("--no-refine-extra-params");
    if (job.distortion_refine >= 2) argv.push_back("--no-final-extra-params");
    if (job.final_per_image_intrinsics)
        argv.push_back("--final-per-image-intrinsics");
    if (job.final_free_rig) argv.push_back("--final-free-rig");
    if (job.ba_cpu) {
        argv.push_back("--ba-real");
        argv.push_back("cpu");
        argv.push_back("--ba-real-coarse");
        argv.push_back("cpu");
    }
    // Not flags any more: per-folder lenses, the lens table's starting
    // intrinsics, rigs and sequences go in the manifest.
#ifdef SS_TOOL_SFM
    const std::string manifest = sfm::manifest_write(build_manifest(job, prep));
    if (!manifest.empty()) {
        argv.push_back("--manifest");
        argv.push_back(manifest);
    }
#endif
    append_sfm_option_args(active_sfm_options(job), argv);
    argv.push_back("--metric-gps");
    argv.push_back(sfm_pick(kSfmMetricGps, job.metric_gps, 3));
    if (job.sensor_gauge != 2) {
        argv.push_back("--sensor-gauge");
        argv.push_back(sfm_pick(kSfmSensorGauge, job.sensor_gauge, 2));
    }
    if (job.prep.track_camera && job.track_use != 3) {
        argv.push_back("--track-use");
        argv.push_back(sfm_pick(kSfmTrackUse, job.track_use, 3));
    }
    if (job.exif_attitude != 2) {
        argv.push_back("--exif-attitude");
        argv.push_back(sfm_pick(kSfmExifAttitude, job.exif_attitude, 2));
    }
    if (!job.image_gamut.empty()) {
        argv.push_back("--image-gamut");
        argv.push_back(job.image_gamut);
    }
    if (job.image_is_linear.has_value())
        argv.push_back(*job.image_is_linear ? "--image-linear"
                                            : "--no-image-linear");
    if (!job.image_exposure.empty()) {
        argv.push_back("--image-exposure");
        argv.push_back(job.image_exposure);
    }
    // The sky's 128 band is dropped whatever the checkbox says: it is there
    // only to be kept from the features.
    if (!prep.mask_dir.empty() && (job.mask_features || prep.masks_segment)) {
        argv.push_back("--masks");
        argv.push_back(prep.mask_dir);
        // Only masks the run handed on untouched are still the other way
        // round; anything it wrote is in the usual convention.
        if (prep.mask_dir_flipped) argv.push_back("--flip-mask");
        if (!job.mask_features) argv.push_back("--mask-segment-only");
    } else {
        // Otherwise `auto` picks up a stale masks/ sitting beside the images
        // from an earlier run with masking on.
        argv.push_back("--no-masks");
    }
    for (const std::string& a : split_args(job.extra_args)) {
        if (a == "--finish-command" || a.rfind("--finish-command=", 0) == 0)
            throw std::runtime_error(dmsg::finish_command_in_extra_flags.get());
        argv.push_back(a);
    }
    return argv;
}

void SfmRunner::require_capture_plan(const WorkspaceState& prior, const DatasetPlan& plan) {
    // A distributed solve cannot adopt an existing model, matches, or feature
    // stamps. Recomputing them needs consent even if a local run could reuse them.
    if (prior.features || prior.matched || prior.matching_part || prior.model ||
        prior.geometry || prior.dense || prior.aligned || plan.ask() ||
        (prior.frames && (makes(plan[Step::Frames].act) || plan[Step::Frames].sort)) ||
        (prior.masks && (makes(plan[Step::Masks].act) || plan[Step::Masks].why == Why::Unrecorded)))
        throw std::runtime_error("Existing dataset outputs would be rebuilt; set rebuild to true to continue.");
}

void SfmRunner::run(SfmJob job, MaskRecordDraft mask_draft, const PrepareOnly& prepare_only) {
    std::optional<sfm::resume::WorkspaceLock> workspace_lock;
    auto fail = [&](const std::string& why) {
        workspace_lock.reset();
        _prog.finish(_cancel.load() ? StageStatus::Skipped : StageStatus::Failed);
        std::lock_guard<std::mutex> lk(_mu);
        _error = why;
        _state = _cancel.load() ? State::Cancelled : State::Failed;
    };

    try {
        const fs::path ws = job.prep.workspace;
        std::error_code ec;
        fs::create_directories(ws, ec);
        // The default sits beside the source, which can be a read-only drive.
        if (ec)
            return fail(fmt(lmsg::err_create_output_folder, {ws.string(), ec.message()}));

        if (std::string why = availability(); !why.empty()) return fail(why);
        workspace_lock.emplace(job.prep.workspace);

        // Scans and nothing that photographed them: the scans, each bag's
        // LiDAR followed and all of them in one frame, are what the run makes.
        const bool scan_photos = job.lidar.scan_photos && !job.lidar.in_frame && !job.lidar.with_photos.empty();
        if (job.prep.inputs.empty() && !scan_photos &&
            (job.lidar.clouds.size() > 1 || !job.lidar.followed.empty())) {
            std::string cloud, err;
            int placed = 0;
            if (!follow_scan_bags(job.lidar, _prog, _cancel, err, _films.tracks)) return fail(err);
            if (!merge_scan_clouds(job.lidar, ws.string(), _prog, _cancel, cloud, placed, err)) return fail(err);
            workspace_lock.reset();
            set_stage(Stage::Finishing, lmsg::stage_done.get());
            _prog.finish(StageStatus::Done);
            {
                std::lock_guard<std::mutex> lk(_mu);
                _dataset_dir = ws.string();
                _made_cloud = cloud;
                _cloud_scans = {placed, (int)job.lidar.clouds.size()};
            }
            _state = State::Done;
            return;
        }

        // What was there before this run touched anything. Not a reason to
        // refuse: neither an existing model nor the input's own images, which
        // the dataset is deliberately written next to.
        const WorkspaceState prior = probe_workspace(ws.string(), job.prep.inputs);
        if (prior.resumable() && !job.prep.resume)
            return fail(lmsg::err_unfinished_run.get());
        if (prior.resumable())
            log(fmt(lmsg::sfm_resuming, {ws.string()}), /*detail=*/false);

        std::string identity_error;
        if (!snapshot_frame_sources(job.prep, identity_error)) return fail(identity_error);
        // Each step asks the plan again when it is reached, with the settings
        // the screen holds by then; what already ran stays as it went.
        const DatasetRecord rec = read_plan_record(ws.string(), job.prep);
        const PlanRequest req = job.request;
        DatasetPlan plan = plan_dataset(plan_job(job), prior, rec, req);
        if (prepare_only && !req.redo_frames) require_capture_plan(prior, plan);
        if (!req.redo_frames && plan[Step::Frames].ask && !plan[Step::Frames].can_keep)
            return fail(spirula::i18n::msg::dataset::rerun_section_help.get());
        if (prepare_only) {
            bool made[kNumSteps] = {};
            made[(int)Step::Frames] = makes(plan[Step::Frames].act) || plan[Step::Frames].sort;
            made[(int)Step::Masks] = makes(plan[Step::Masks].act);
            write_record_settings(ws.string(), mask_draft.settings, mask_draft.inputs, made);
        }
        StepRecorder record(ws.string(), rec, std::move(mask_draft));
        auto say = [&](Step s) {
            for (const std::string& l : plan_log_lines(s, plan[s], ws.string()))
                log(l, /*detail=*/false);
        };
        job.prep.redo_frames = plan[Step::Frames].act == Act::Redo;
        job.prep.make_frames = makes(plan[Step::Frames].act);
        job.prep.sort_frames = plan[Step::Frames].sort;
        say(Step::Frames);
        if (makes(plan[Step::Frames].act))
            record.begin(Step::Frames, frames_fields(job.prep));

        // Where the child will write its snapshots, and the two files it
        // leaves behind. Published before the stages that produce them, so the
        // screen is already watching when the first one lands.
        {
            std::lock_guard<std::mutex> lk(_mu);
            _progress_dir = (ws / ".progress").string();
            _features_dir = (ws / "features").string();
            _matches_path = (ws / "matches.bin").string();
        }

        // ---- 1. frames and masks ------------------------------------------
        // The scans' photographs are inputs too: their poses in the scan are
        // what places the model in it.
        LidarPrep lidar;
        {
            std::string err;
            if (!follow_scan_bags(job.lidar, _prog, _cancel, err, _films.tracks)) return fail(err);
            if (!add_scan_photo_inputs(job.lidar, ws.string(), job.prep.scan_stencils,
                                       job.prep.inputs, lidar, err))
                return fail(err);
        }
        // Their files are this run's own, just extracted from the scans, so
        // their identity is taken now; the check after the frames covers them.
        for (size_t i = job.prep.source_identity.size(); i < job.prep.inputs.size(); i++) {
            std::string identity = frame_source_identity(job.prep, job.prep.inputs[i]);
            if (identity.empty())
                return fail("Cannot identify frame source: " + job.prep.inputs[i].path);
            job.prep.source_identity.push_back(std::move(identity));
        }
        PrepResult prep;
        {
            DatasetPrep dp(&_prog, _films, _cancel);
            std::string err;
            auto refresh = [&](PrepJob& p) {
                take_masking(p);
                // The run's own copy too: the reconstruction is planned and
                // recorded from it.
                take_masking(job.prep);
                SfmJob now = job;
                now.prep = p;
                plan = plan_dataset(plan_job(now), prior, rec, req, &plan, Step::Masks);
                if (prepare_only && !req.redo_frames) require_capture_plan(prior, plan);
                apply_masks_plan(plan[Step::Masks], p);
                say(Step::Masks);
                if (makes(plan[Step::Masks].act))
                    record.begin_masks(p);
            };
            const StepFields asked = frames_fields(job.prep);
            auto done = [&](Stage s, const PrepJob& p) {
                if (s == Stage::Masks) return record.finish(Step::Masks);
                // A threshold moved while the frames were being looked at.
                if (makes(plan[Step::Frames].act) && !(frames_fields(p) == asked))
                    record.begin(Step::Frames, frames_fields(p));
                record.finish(Step::Frames, prep.captures);
            };
            auto review = [&](PrepJob& p) {
                _prog.fraction(Stage::Frames, 1.0f);
                _prog.detail(Stage::Frames, lmsg::stage_review_frames.get());
                _review_go = false;
                _reviewing = true;
                while (!_review_go.load() && !_cancel.load())
                    std::this_thread::sleep_for(std::chrono::milliseconds(40));
                _reviewing = false;
                take_selection(p);
                take_selection(job.prep);
            };
            job.prep.recorded_captures = recorded_captures(ws.string(), job.prep);
            if (!dp.run(job.prep, prep, err, refresh, done, review)) return fail(err);
        }
        // Frames a video made, brought back as a folder, still have its sensors.
        for (PrepCapture& c : captures_behind(job.prep)) {
            bool have = false;
            for (const PrepCapture& o : prep.captures)
                have = have || (o.subdir == c.subdir && o.path == c.path);
            if (!have) prep.captures.push_back(std::move(c));
        }
        {
            // The folders the previews draw from, published as soon as they
            // exist rather than beside the reconstruction: a run that finds a
            // model already there skips that step, and the screen still wants
            // to show the images it kept.
            std::lock_guard<std::mutex> lk(_mu);
            _sfm_image_dir = prep.image_dir;
            _sfm_mask_dir = prep.mask_dir;
        }
        // A cloud from a camera bag belongs to the extraction that made its frames.
        for (const std::string& c : job.lidar.followed) {
            if (std::any_of(job.lidar.bags.begin(), job.lidar.bags.end(),
                            [&](const ScanBag& bag) { return bag.cloud == c; })) continue;
            std::error_code ec;
            const std::string stamp = spirula::size_time_stamp(c);
            const auto file = fs::path(c).filename().string();
            if (!stamp.empty() && fs::exists(app::lidar::cloud_anchors_path(c), ec) &&
                std::any_of(prep.captures.begin(), prep.captures.end(), [&](const PrepCapture& cap) {
                    return cap.lidar_file == file && cap.lidar_stamp == stamp;
                })) continue;
            job.lidar.clouds.erase(std::remove(job.lidar.clouds.begin(), job.lidar.clouds.end(), c),
                                   job.lidar.clouds.end());
        }
        // A scan without photographs is matched through views of it.
        if (job.lidar.enabled()) {
            std::string err;
            if (!render_scan_views(job.lidar, ws.string(), prep.image_dir, _prog, _cancel,
                                   lidar, err))
                return fail(_cancel.load() ? lmsg::err_cancelled.get() : err);
        }
        // A reconstruction that fails is not the end of a run whose scans
        // carry photographs: those keep the scanner's poses.
        const bool scanner_stands_in = job.lidar.enabled() && lidar.photos > 0;
        // ... and when they are all the images there are, none is run: a
        // scanner's cube faces mostly will not reconstruct (Matterport: 26 of
        // 630), and its poses are what its points are in.
        const bool scanner_only = job.lidar.scanner_only && lidar.photos > 0;
        if (scanner_only) {
            log(spirula::i18n::msg::lidar::scanner_poses_used.get(), false);
            job.lidar.scanner_poses_only = true;
        }

        // ---- 2. reconstruction --------------------------------------------
        take_reconstruction(job);
        // Other folders stay shared: the run splits them by what each row says.
        if (prep.lens_folders && job.camera_mode == 0) {
            log(lmsg::one_camera_per_folder.get());
            job.camera_mode = 1;
        }
        if (!lidar.sfm_args.empty()) job.camera_mode = std::max(job.camera_mode, 1);
        PlanJob planned = plan_job(job);
        // The rendered views' lens makes the model as much as the panel does.
        if (!lidar.sfm_args.empty()) {
            std::string views;
            for (const std::string& a : lidar.sfm_args) views += (views.empty() ? "" : " ") + a;
            planned.model.push_back({"scan_views", "", views});
        }
        plan = plan_dataset(planned, prior, rec, req, &plan, Step::Model);
        if (prepare_only) {
            // Still under the native workspace lock, before any feature,
            // mapping or alignment output can be created.
            prepare_only(job, prep, lidar);
            write_record_folders(ws.string(),
                                 {prep.image_dir_cfg, prep.mask_dir_cfg, prep.mask_dir_flipped});
            _prog.finish(StageStatus::Done);
            _state = State::Done;
            return;
        }
        if (!scanner_only) say(Step::Model);
        const bool reuse_model = scanner_only || !makes(plan[Step::Model].act);
        if (!reuse_model) {
            std::vector<std::string> now = recon_args(job, prep);
            now.insert(now.end(), lidar.sfm_args.begin(), lidar.sfm_args.end());
            set_stage(Stage::Features, lmsg::stage_reconstructing_features.get());
            const fs::path progress = ws / ".progress";
            // An old snapshot must not attest that this child admitted extraction.
            if (job.subprocess) {
                const fs::path status = progress / "status.bin";
                fs::remove(status, ec);
                if (ec) {
                    const std::string error = fmt(spirula::i18n::msg::sfm::extract_failed_file,
                                                  {status.string(), ec.message()});
                    log(error, false);
                    return fail(error);
                }
            }
            remove_tree(progress);
            // What the run is asked for, the same list either way.
            std::vector<std::string> settings = {
                prep.image_dir, "-o", ws.string(),
                "--progress-dir", progress.string(),
            };
            for (size_t k = 0; k < now.size(); k++) {
                settings.push_back(now[k]);
                if (now[k] != "--manifest" || k + 1 >= now.size()) continue;
                // Dotted and prefixed: the workspace is the user's, and a
                // plain manifest.yaml there could be theirs.
                const fs::path mf = ws / ".spirula_manifest.yaml";
                std::ofstream(mf, std::ios::binary | std::ios::trunc) << now[++k];
                settings.push_back(mf.string());
            }
            // What the user kept or asked again of `spirula sfm`'s own stages;
            // the rest it decides by its signatures, as the plan predicted.
            for (const auto& [part, flag] : {std::pair{ModelPart::Features, "--reuse-features"},
                                             std::pair{ModelPart::Matching, "--reuse-matches"}}) {
                const StepPlan& sp = plan[part];
                if ((part == ModelPart::Features && prep.frames_rebuilt) ||
                    (sp.act == Act::Redo && sp.why == Why::Requested))
                    settings.insert(settings.end(), {flag, "redo"});
                else if (sp.act == Act::Keep) settings.insert(settings.end(), {flag, "keep"});
            }
            // Explicit for both in-process and self-child runs.
            if (!job.device_selector.empty()) {
                settings.push_back("--device");
                settings.push_back(job.device_selector);
            }

            // What to advise on failure depends on which stage lost the
            // device: a CPU bundle adjustment is no answer to one lost while
            // matching.
            bool mapping = false, gpu_failure = false;
            auto note_line = [&](const std::string& l) {
                mapping = mapping || _prog.current() == Stage::Mapping;
                if (mapping && child_line_is_gpu_failure(l)) gpu_failure = true;
            };
            bool admitted = false;
            auto note_admission = [&] {
                if (admitted || (_prog.stage(Stage::Features).total == 0 &&
                                 _prog.stage(Stage::Matching).status == StageStatus::Pending &&
                                 _prog.stage(Stage::Mapping).status == StageStatus::Pending))
                    return;
                admitted = true;
                record.begin(Step::Model, planned.model);
                std::lock_guard<std::mutex> lk(_mu);
                _sweep_dir = job.keep_intermediate ? "" : ws.string();
            };
            auto note_stages = [&] {
                note_admission();
                if (_prog.stage(Stage::Matching).status != StageStatus::Pending)
                    record.note(Step::Model, kMadeFeatures);
                if (_prog.stage(Stage::Mapping).status != StageStatus::Pending)
                    record.note(Step::Model, kMadeMatches);
            };
            int rc = 0;
            if (job.subprocess) {
                std::vector<std::string> argv = {
                    // The child is this same executable, so it has the same
                    // thirteen languages -- tell it which one, or its output
                    // lands in the log in whatever the machine's locale is.
                    app::exe_path(), "--lang",
                    spirula::i18n::code(spirula::i18n::current()), "sfm", "auto",
                };
                argv.insert(argv.end(), settings.begin(), settings.end());
                std::string cmd;
                for (const auto& a : argv) cmd += (cmd.empty() ? "$ " : " ") + a;
                log(cmd);
                const ChildFile inherited{sfm::resume::kInheritedLockEnv, workspace_lock->native_handle()};
                rc = run_process(argv, "", [&](const std::string& l) {
                    log(l, !child_line_is_notable(l));
                    note_line(l);
                }, _cancel, [&] { poll_status(); note_admission(); }, &inherited);
                // The last snapshot the child wrote, which is the one carrying
                // its verdict; the loop above may have missed it between lines.
                _status_mtime = 0;
                poll_status();
                note_stages();
                if (rc == kSpawnFailed)
                    return fail(fmt(lmsg::err_spawn_recon, {argv[0]}));
            } else {
                const InProcessResult r = run_sfm_in_process(
                    settings,
                    [&](const std::string& l) {
                        log(l, !child_line_is_notable(l));
                        note_line(l);
                    },
                    [&](const RunStatus& st) { apply_status(st); note_admission(); },
                    _cancel, *workspace_lock);
                note_stages();
                rc = r.exit_code;
                if (r.cancelled) rc = kCancelled;
                if (!r.error.empty()) return fail(r.error);
            }
            if (rc == kCancelled || _cancel.load())
                return fail(lmsg::err_cancelled.get());
            // Neither 3 (under half the images registered, or a high
            // reprojection error) nor 4 (no metric frame) is a failure here:
            // the model still trains, and it cost an hour (src/sfm/README.md).
            if (rc == 3 || rc == 4) {
                // status.bin reports both facts; the exit code can carry only
                // one of them, and 3 wins when a run is partial AND unscaled.
                if (!_have_status) {
                    _partial = rc == 3;
                    _not_metric = rc == 4;
                }
                if (_partial) log(lmsg::sfm_partial.get());
                if (_not_metric) log(lmsg::sfm_not_metric.get());
            } else if (rc != 0 && scanner_stands_in) {
                log(spirula::i18n::msg::lidar::sfm_failed_scanner_poses.get(), false);
                // Whatever sparse/ holds is an earlier run's, not this one's.
                job.lidar.scanner_poses_only = true;
            } else if (rc != 0) {
                return fail(gpu_failure
                                ? fmt(lmsg::err_recon_gpu,
                                      {spirula::i18n::msg::dataset::sfm_ba_cpu.get()})
                                : lmsg::err_recon_failed.get());
            }
        }

        // Only for a run that reconstructed: a reused model may be a
        // transforms.json or a Metashape export, which has no sparse/ at all.
        const bool modelled = !job.lidar.scanner_poses_only &&
                              (reuse_model || has_model(ws / "sparse"));
        if (!modelled && !scanner_stands_in)
            return fail(lmsg::err_no_reconstruction.get());
        if (!reuse_model && modelled) record.finish(Step::Model);

        // ---- 3. the laser scans: alignment, then their depth and normals ----
        const StepPlan& align = plan[ModelPart::Align];
        job.lidar.overwrite = align.act == Act::Redo && align.why == Why::Requested;
        if (job.lidar.enabled() && align.act != Act::Keep) {
            // Masks folded into masks/ are already the right way round; ones
            // read where they lie keep their own convention.
            job.lidar.flip_masks = prep.mask_dir_flipped;
            job.lidar.mask_dir = prep.mask_dir;
            std::string err;
            if (!run_lidar_step(job.lidar, ws.string(), prep.image_dir, _prog,
                                _films.geometry, _films.align, _cancel, err))
                return fail(err);
        }

        take_dense(job);
        job.dense.config.image_colors = source_colors(job.prep);
        plan = plan_dataset(plan_job(job), prior, rec, req, &plan, Step::Dense);
        verify_dense_reuse(plan, ws.string());
        say(Step::Dense);
        if (makes(plan[Step::Dense].act)) {
            record.begin(Step::Dense, dense_fields(job.dense), {"roma.ply"});
            std::string error;
            auto dense = job.dense;
            if (dense.config.mask_dir == "masks" && !prep.mask_dir_cfg.empty()) {
                dense.config.mask_dir = prep.mask_dir_cfg;
                dense.config.invert_masks = dense.config.invert_masks != prep.mask_dir_flipped;
            }
            if (!run_dense_step(dense, ws.string(), prep.image_dir, _prog, _cancel, error)) return fail(error);
            record.finish(Step::Dense);
        }

        // ---- 4. depth and normals -------------------------------------------
        take_geometry(job);
        job.geometry.image_colors = source_colors(job.prep);
        // The scans gave the run its depth and normals.
        if (job.lidar.enabled()) job.geometry.enable = false;
        plan = plan_dataset(plan_job(job), prior, rec, req, &plan, Step::Geometry);
        say(Step::Geometry);
        if (makes(plan[Step::Geometry].act)) {
            const GeometryJob g = geometry_for_plan(job.geometry, plan[Step::Geometry]);
            record.begin(Step::Geometry, geometry_fields(job.geometry),
                         geometry_made(plan[Step::Geometry], rec));
            std::string err;
            if (!run_geometry_step(g, ws.string(), prep.image_dir, _prog,
                                   _films.geometry, _cancel, err))
                return fail(err);
            record.finish(Step::Geometry);
        }

        // ---- 5. tidy up ----------------------------------------------------
        if (reads_photos_in_place(job.prep.inputs, job.prep.photo_import))
            log(fmt(lmsg::photos_referenced_in_place, {prep.image_dir_cfg}));
        write_record_folders(ws.string(),
                             {prep.image_dir_cfg, prep.mask_dir_cfg, prep.mask_dir_flipped});

        workspace_lock.reset();
        set_stage(Stage::Finishing, lmsg::stage_done.get());
        _prog.finish(StageStatus::Done);
        {
            std::lock_guard<std::mutex> lk(_mu);
            _dataset_dir = ws.string();
            _image_dir = prep.image_dir_cfg;
            _mask_dir = prep.mask_dir_cfg;
            _mask_flipped = prep.mask_dir_flipped;
        }
        _state = State::Done;
    } catch (const std::exception& e) {
        fail(e.what());
    }
}

}  // namespace gui
