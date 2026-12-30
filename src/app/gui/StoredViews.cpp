// StoredViews.cpp -- see StoredViews.h.

#include "app/gui/StoredViews.h"

#include "app/LidarDataset.h"
#ifdef SS_TOOL_SFM
#include "app/TrackFile.h"
#endif
#include "data/ImageDiscovery.h"
#include "data/Json.h"
#include "data/SparseEdit.h"

#include <algorithm>
#include <filesystem>
#include <map>
#include <unordered_set>
#include <utility>

namespace fs = std::filesystem;

namespace gui {

namespace {

// Most lenses of one instant drawn side by side over a track.
constexpr size_t kTrackPanels = 4;

// Files under `dir` that `want` takes, sorted, following links as DatasetPrep's
// walks do and never descending into `skip`.
template <class Want>
std::vector<fs::path> walk(const fs::path& dir, const std::vector<fs::path>& skip,
                           const std::atomic<bool>& stop, Want want) {
    std::vector<fs::path> out;
    std::error_code ec, each;
    for (fs::recursive_directory_iterator
             it(dir, fs::directory_options::skip_permission_denied |
                         fs::directory_options::follow_directory_symlink, ec), end;
         !ec && it != end && !stop.load(); it.increment(ec)) {
        if (image_discovery::skip_ignored(it)) continue;
        if (it->is_directory(each)) {
            for (const fs::path& s : skip)
                if (!s.empty() && fs::equivalent(it->path(), s, each)) it.disable_recursion_pending();
        } else if (it->is_regular_file(each) && want(it->path())) {
            out.push_back(it->path());
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

// A file's path under `root` without its extension, which is how an image's
// mask and features are named. Lexical, as FeatureWatcher's is.
std::string stem_under(const fs::path& file, const fs::path& root) {
    const fs::path rel = file.lexically_relative(root);
    return (rel.parent_path() / rel.stem()).generic_string();
}

std::unordered_set<std::string> stems(const fs::path& dir, const char* extension,
                                      const std::atomic<bool>& stop) {
    std::unordered_set<std::string> out;
    for (const fs::path& f : walk(dir, {}, stop, [&](const fs::path& p) { return p.extension() == extension; }))
        out.insert(stem_under(f, dir));
    return out;
}

#ifdef SS_TOOL_SFM
// The kept frames of one video by the source frame their names carry.
std::vector<app::TrackLivePicture> kept_pictures(const fs::path& dir, const std::vector<fs::path>& skip,
                                                 const std::atomic<bool>& stop) {
    std::map<int64_t, std::vector<std::string>> at;
    for (const fs::path& f : walk(dir, skip, stop, is_image_file)) {
        const std::string stem = f.stem().string();
        if (stem.empty() || stem.size() > 12 ||
            stem.find_first_not_of("0123456789") != std::string::npos)
            continue;
        std::vector<std::string>& files = at[std::stoll(stem)];
        if (files.size() < kTrackPanels) files.push_back(f.string());
    }
    std::vector<app::TrackLivePicture> out;
    for (auto& [frame, files] : at) {
        app::TrackLivePicture p;
        p.frame = frame;
        p.files = std::move(files);
        out.push_back(std::move(p));
    }
    return out;
}
#endif

}  // namespace

StoredViews::~StoredViews() { stop(); }

void StoredViews::start(StoredViewsJob job) {
    stop();
    _stop = false;
    _matrix_wanted = job.matrix;
    _worker = std::thread([this, job = std::move(job)] {
        try {
            run(job);
        } catch (...) {
            // What was listed stands; the rest of the folder is unreadable.
            std::lock_guard<std::mutex> lk(_mu);
            _matrix_wanted = false;
        }
    });
}

void StoredViews::stop() {
    {
        std::lock_guard<std::mutex> lk(_mu);
        _stop = true;
    }
    _cv.notify_all();
    if (_worker.joinable()) _worker.join();
    _has_model = false;
    _model_wanted = _model_new = _matrix_wanted = _matrix_new = false;
    _model = LiveModel{};
    _matrix = PairMatrix{};
}

void StoredViews::request_model() {
    {
        std::lock_guard<std::mutex> lk(_mu);
        _model_wanted = true;
    }
    _cv.notify_all();
}

bool StoredViews::take_model(LiveModel& out, std::string& error) {
    std::lock_guard<std::mutex> lk(_mu);
    if (!_model_new) return false;
    _model_new = false;
    out = std::move(_model);
    _model = LiveModel{};
    error = _model_error;
    return true;
}

bool StoredViews::take_matrix(PairMatrix& out, int64_t& matches_mtime) {
    std::lock_guard<std::mutex> lk(_mu);
    if (!_matrix_new) return false;
    _matrix_new = false;
    out = std::move(_matrix);
    matches_mtime = _matches_mtime;
    return true;
}

bool StoredViews::matrix_settled() {
    std::lock_guard<std::mutex> lk(_mu);
    return !_matrix_wanted && !_matrix_new;
}

// The furthest result first: the screen opens on it, and would step through
// the others if they were listed in the order a run makes them.
void StoredViews::run(const StoredViewsJob& job) {
    const fs::path ws(job.workspace), root(job.image_dir);
    const std::string progress = (ws / ".progress").string();
    std::error_code ec;
    std::string recon;
    if (job.model) {
        recon = spirula::resolve_sparse_dir(job.workspace);
        // Interrupted before it wrote one, the mapper's last snapshot is there.
        _has_model = !recon.empty() || fs::is_regular_file(fs::path(progress) / "model.bin", ec);
    }
    if (job.matrix) {
        PairMatrix m;
        int64_t matches = 0, pairs = 0;
        const bool read = read_pair_matrix_from_matches((ws / "matches.bin").string(), matches, m) ||
                          read_pair_matrix(progress, pairs, m);
        std::lock_guard<std::mutex> lk(_mu);
        _matrix = std::move(m);
        _matches_mtime = matches;
        _matrix_new = read;
        _matrix_wanted = false;
    }

    const std::vector<fs::path> images =
        root.empty() ? std::vector<fs::path>{}
                     : walk(root, {job.mask_dir, ws, ws / "normals", ws / "depths", ws / "images_skipped"},
                            _stop, is_image_file);
    const std::unordered_set<std::string> masks =
        job.mask_dir.empty() || !(job.masks || job.features) ? std::unordered_set<std::string>{}
                                                              : stems(job.mask_dir, ".png", _stop);
    const std::unordered_set<std::string> features =
        job.features ? stems(ws / "features", ".bin", _stop) : std::unordered_set<std::string>{};
    const auto list = [&](FilmReel* reel, const std::unordered_set<std::string>* only, bool points,
                          bool masked) {
        std::vector<FilmFrame> frames;
        for (const fs::path& f : images) {
            const std::string stem = stem_under(f, root);
            if (only && !only->count(stem)) continue;
            FilmFrame frame;
            frame.name = f.lexically_relative(root).generic_string();
            frame.image_path = f.string();
            if (masked && masks.count(stem)) {
                frame.mask_path = (fs::path(job.mask_dir) / (stem + ".png")).string();
                frame.mask_flipped = job.mask_flipped;
            }
            if (points) frame.points_path = (ws / "features" / (stem + ".bin")).string();
            frames.push_back(std::move(frame));
        }
        if (!frames.empty() && !_stop.load()) reel->relist(std::move(frames));
    };
    if (job.features && !features.empty()) list(job.features, &features, true, true);
    if (job.masks && !masks.empty()) list(job.masks, &masks, false, true);
    if (job.tracks) list_tracks(job);
    if (job.scans) list_scans(job);
    if (job.align) read_align(job);
    if (job.frames) list(job.frames, nullptr, false, false);
    if (job.geometry && !_stop.load()) {
        const bool normals = fs::is_directory(ws / "normals", ec);
        OutputWatch maps(job.geometry, normals ? ws / "normals" : ws / "depths", root,
                         normals ? ws / "depths" : fs::path(), /*fresh_only=*/false,
                         /*atomic_outputs=*/true, &_stop);
        maps.poll(/*flush=*/true);
    }

    std::unique_lock<std::mutex> lk(_mu);
    for (;;) {
        _cv.wait(lk, [&] { return _stop.load() || _model_wanted; });
        if (_stop.load()) return;
        _model_wanted = false;
        lk.unlock();
        LiveModel m;
        std::string error;
        try {
            if (recon.empty()) {
                int64_t stamp = 0;
                read_live_model(progress, stamp, m);
            } else {
                DatasetParserConfig cfg;
                cfg.require_image_files = false;
                m.ds = parse_dataset(recon, cfg, "");
                m.post = bake_post_split(m.ds, false, false);
                m.n_registered = (uint32_t)m.ds.num_cameras;
                m.n_images = std::max(m.n_registered, (uint32_t)images.size());
                m.n_points = (uint64_t)m.ds.points.num();
            }
        } catch (const std::exception& e) {
            error = e.what();
            m = LiveModel{};
        }
        lk.lock();
        _model = std::move(m);
        _model_error = std::move(error);
        _model_new = true;
    }
}

void StoredViews::list_tracks(const StoredViewsJob& job) {
#ifdef SS_TOOL_SFM
    const fs::path root = fs::path(job.workspace) / "tracks";
    const fs::path images = fs::path(job.workspace) / "images";
    std::error_code ec;
    for (const fs::path& f :
         walk(root, {}, _stop, [](const fs::path& p) { return p.extension() == ".track"; })) {
        if (_stop.load()) return;
        const auto here = job.tracks->passes();
        if (std::any_of(here.begin(), here.end(),
                        [&](const auto& p) { return fs::equivalent(p->file, f, ec); }))
            continue;
        auto pass = std::make_shared<app::TrackLiveSet::Pass>();
        pass->file = f.string();
        pass->name = f.stem().string();
        pass->order = (int)job.captures.size();
        std::vector<fs::path> others;
        fs::path mine;
        bool numbered = false, stale = false;
        for (size_t i = 0; i < job.captures.size(); i++) {
            const PrepCapture& c = job.captures[i];
            if (!fs::equivalent(track_file(job.workspace, c.subdir), f, ec)) {
                if (!c.subdir.empty()) others.push_back(images / c.subdir);
                continue;
            }
            stale = std::find(job.untracked.begin(), job.untracked.end(), c.subdir) != job.untracked.end();
            pass->order = (int)i;
            if (const fs::path name = fs::path(c.path).filename(); !name.empty()) pass->name = name.string();
            mine = images / c.subdir;
            numbered = c.source_indices();
        }
        if (stale) continue;
        std::string error;
        if (app::read_track_live(pass->file, numbered ? kept_pictures(mine, others, _stop)
                                                      : std::vector<app::TrackLivePicture>{},
                                 pass->live, error) &&
            !_stop.load())
            job.tracks->add(pass);
    }
#else
    (void)job;
#endif
}

// Only the steps of the alignment sparse/0 is now: a new reconstruction, or a
// run without the scans, leaves an earlier one's file behind.
void StoredViews::read_align(const StoredViewsJob& job) {
    const fs::path ws(job.workspace), marker = ws / "sparse" / "0" / app::lidar::kAlignedMarker;
    std::error_code ec;
    if (!fs::exists(marker, ec)) return;
    std::string of;
    try {
        const JsonValue v = json_parse_file(marker.string());
        if (const JsonValue* s = v.find("signature")) of = s->as_string();
    } catch (const std::exception&) {
    }
    if (!of.empty() && !_stop.load()) app::read_align_steps((ws / app::kAlignSteps).string(), of, *job.align);
}

// A LiDAR's own pass has no picture: its path and its map alone.
void StoredViews::list_scans(const StoredViewsJob& job) {
#ifdef SS_TOOL_SFM
    const fs::path root = fs::path(job.workspace) / "lidar";
    std::error_code ec;
    int order = 1000;
    for (const fs::path& f :
         walk(root, {}, _stop, [](const fs::path& p) { return p.extension() == ".track"; })) {
        if (_stop.load()) return;
        const auto here = job.scans->passes();
        if (std::any_of(here.begin(), here.end(),
                        [&](const auto& p) { return fs::equivalent(p->file, f, ec); }))
            continue;
        auto pass = std::make_shared<app::TrackLiveSet::Pass>();
        pass->file = f.string();
        pass->name = f.stem().string();
        pass->order = order++;
        std::string error;
        if (app::read_track_live(pass->file, {}, pass->live, error) && !_stop.load()) job.scans->add(pass);
    }
#else
    (void)job;
#endif
}

}  // namespace gui
