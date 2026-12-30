// SourceList.cpp -- see SourceList.h.

#include "data/ImageDiscovery.h"
#include "app/gui/SourceList.h"

#include "data/rosbag/BagScan.h"
#include "app/LogLuts.h"
#include "app/gui/RigGuess.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cmath>
#include <filesystem>

namespace fs = std::filesystem;

namespace gui {

namespace {

// A file or folder name that can be a directory of its own: what a path
// separator, a colon or a space would do to `--camera-model DIR=MODEL` is not
// worth finding out.
std::string sanitize_name(std::string s) {
    for (char& c : s) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                        (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.';
        if (!ok) c = '_';
    }
    while (!s.empty() && s.front() == '.') s.erase(s.begin());
    return s.empty() ? std::string("input") : s;
}

// Folder names that say what is inside rather than which capture it is.
// `/lab/images` and `/lab/omni/images` are two different inputs whose own
// names are both "images", so the folder ABOVE is what tells them apart.
bool is_generic_folder_name(std::string n) {
    for (char& c : n) c = (char)std::tolower((unsigned char)c);
    return n == "images" || n == "image" || n == "img" || n == "imgs" ||
           n == "photos" || n == "pictures" || n == "pics" || n == "frames" ||
           n == "input" || n == "inputs" || n == "data";
}

// Names that mean something else inside a dataset: `<ws>/images/images` is
// the layout `sfm auto`'s nested-images shorthand exists for, and taking that
// shorthand drops every other input from the reconstruction.
bool is_reserved_dataset_name(std::string n) {
    for (char& c : n) c = (char)std::tolower((unsigned char)c);
    return n == "images" || n == "masks" || n == "sparse" || n == "features" ||
           n == "depths" || n == "normals" || n == "colmap" || n == "outputs";
}

// The session folder of a capture app's video (VideoIMUCapture, AI Capture),
// whose name is the capture's; the video's own is the app's. Empty otherwise.
fs::path session_folder(const PrepInput& s, size_t* videos = nullptr) {
    if (!s.is_video || s.is_bag) return {};
    return fs::path(capture_session_of(s.path, videos));
}

// The sub-folder one input's frames go into, before de-duplication. It climbs
// past a folder whose name only describes its contents, so `X/images` and
// `Y/images` come out as `X` and `Y`, not `images` and `images_2`.
std::string source_folder_base(const PrepInput& s) {
    fs::path p(s.path);
    size_t videos = 0;
    if (const fs::path session = session_folder(s, &videos); !session.empty()) {
        // One name per session; a second camera in it adds its own.
        return sanitize_name(session.filename().string() + (videos > 1 ? "_" + p.stem().string() : ""));
    }
    if (s.is_video) return sanitize_name(p.stem().string());
    if (!p.empty() && p.filename().empty()) p = p.parent_path();  // trailing '/'
    for (int up = 0; up < 2 && !p.empty(); up++) {
        std::string n = p.filename().string();
        if (n.empty()) break;
        if (!is_generic_folder_name(n)) return sanitize_name(n);
        p = p.parent_path();
    }
    // Nothing but generic names all the way up: keep the leaf, but never as a
    // name the dataset layout already uses.
    fs::path leaf(s.path);
    if (!leaf.empty() && leaf.filename().empty()) leaf = leaf.parent_path();
    std::string n = sanitize_name(leaf.filename().string());
    return is_reserved_dataset_name(n) ? n + "_input" : n;
}

// Never point at an existing non-empty directory (e.g. a previous run) --
// append _2, _3, ... instead of overwriting.
std::string fresh_workspace(const std::string& base) {
    std::error_code ec;
    if (!fs::exists(base, ec) || fs::is_empty(base, ec)) return base;
    for (int i = 2; i < 1000; i++) {
        std::string cand = base + "_" + std::to_string(i);
        if (!fs::exists(cand, ec) || fs::is_empty(cand, ec)) return cand;
    }
    return base;
}

// The outermost DCIM folder at or above `p`, or empty if there is none.
fs::path camera_media_root(const fs::path& p) {
    fs::path at;
    for (const fs::path& part : p) {
        at /= part;
        std::string n = part.string();
        for (char& c : n) c = (char)std::tolower((unsigned char)c);
        if (n == "dcim") return at;
    }
    return {};
}

// Is this folder the `images/` of a dataset folder, rather than a folder of
// photos that happens to hold them? (resolve_photo_folder is what put us here.)
bool named_images(const fs::path& p) {
    std::string n = p.filename().empty() ? p.parent_path().filename().string()
                                         : p.filename().string();
    for (char& c : n) c = (char)std::tolower((unsigned char)c);
    return n == "images";
}

}  // namespace


std::string default_lens(const PrepInput& s) {
    return has_fisheye_lens(s) ? "thin-prism-fisheye" : "opencv";
}


void set_packed_lenses(PrepInput& s, int width, int height, bool unstitched) {
    if (s.packed_lenses > 0 || width <= 0 || height <= 0) return;
    // `unstitched` is the probe's reading of the Kandao box, made once.
    bool exact = false;
    const bool named = is_packed_lens_path(s.path);
    const int lenses = named || unstitched ? app::packed_lens_count(width, height, exact) : 0;
    if (named) {
        s.packed_lenses = lenses;
    } else if (lenses >= 2) {
        const bool uses_default = s.camera_model.empty() || s.camera_model == default_lens(s);
        s.packed_lenses = lenses;
        if (uses_default) s.camera_model = default_lens(s);
    }
    if (s.packed_lenses >= 2) s.rig = kRigOwn;
}


PrepInput make_source(const std::string& path, bool use_found_masks) {
    std::error_code ec;
    PrepInput s;
    s.path = path;
    s.is_bag = is_bag_path(path);
    if (s.is_bag && fs::path(path).filename().empty()) s.path = fs::path(path).parent_path().string();
    s.is_video = s.is_bag || (!fs::is_directory(path, ec) && is_video_path(path));
    // Resolved on the path the user picked, so the row shows the folder that
    // will actually be indexed rather than one that merely contains it.
    if (!s.is_video) {
        resolve_photo_folder(path, s.path, s.mask_dir);
        if (!use_found_masks) s.mask_dir.clear();
        s.packed_lenses = probe_packed_lenses(s.path);
        if (s.packed_lenses >= 2) s.rig = kRigOwn;
        // Insta360 photos can be stitched, as their videos are.
        if (s.packed_lenses >= 2) s.pano360_fit.fisheye = packed_photo_stitch(first_packed_photo(s.path));
        s.heif = folder_has_heif(s.path);
    }
    s.camera_model = default_lens(s);
    return s;
}


void probe_sources(std::vector<PrepInput>& sources,
                   const std::string& ffmpeg_exe,
                   const app::Pano360BuiltinGate& builtin) {
    static const std::atomic<bool> never{false};
    // A bag is read through once here, as the dataset screen reads it.
    for (PrepInput& s : sources) {
        if (!s.is_bag || s.bag_scan) continue;
        auto bag = std::make_shared<spirula::rosbag::Bag>();
        auto scan = std::make_shared<spirula::rosbag::BagScan>();
        std::string error;
        if (!bag->open(s.path, error) || !spirula::rosbag::scan_bag(*bag, *scan, error)) continue;
        s.bag_scan = scan;
        s.video_tracks = (int)bag_folders(s).size();
        if (bag_has_rig(s)) s.rig = kRigOwn;
        const std::string model = bag_lens_model(s);
        if (!model.empty() && s.bag.models.empty() && (s.camera_model.empty() || s.camera_model == default_lens(s)))
            s.camera_model = model;
        bag_start_lenses(s);
    }
    // What a .360 actually holds: the extraction plan and the lens both follow
    // from the packing, not from the extension.
    for (PrepInput& s : sources) {
        if (!s.is_video || s.is_bag || s.pano360_fit.any() || !may_be_360(s.path)) continue;
        const Pano360Probe p = probe_pano360(ffmpeg_exe, s.path, never, builtin);
        s.pano360_fit = p.fit;
        // A back lens found repeating the front starts switched off.
        if (p.fit.found.lenses == 1 && s.active_lens < 0) s.active_lens = 0;
        s.pano360 = p.fit.found;
        s.pano360_unsupported = p.unsupported;
    }
    // A file with several lenses starts as a rig of its own; the row can
    // still say otherwise.
    for (PrepInput& s : sources) {
        if (!s.is_video || s.is_bag || s.video_tracks > 0) continue;
        s.video_tracks = std::max(1, probe_video_tracks(ffmpeg_exe, s.path, never));
        if (s.pano360.valid() || s.video_tracks >= 2) s.rig = kRigOwn;
    }
    for (PrepInput& s : sources) {
        int w = 0, h = 0;
        if (!s.is_video || s.is_bag || s.packed_lenses != 0) continue;
        const bool kandao = s.video_tracks == 1 && app::kandao_recording(s.path);
        const bool packed_fisheye = has_packed_fisheye(s);
        if ((kandao || packed_fisheye || is_packed_lens_path(s.path)) &&
            source_pixel_size(s, ffmpeg_exe, w, h))
            set_packed_lenses(s, w, h,
                              packed_fisheye || (kandao && app::kandao_unstitched(s.path, w, h)));
    }
    for (PrepInput& s : sources) {
        if (s.is_bag) continue;
        if (s.is_video) s.lut_detected = app::detect_log_lut(s.path);
        else s.detected_color = probe_photo_color(s.path, never);
    }
    normalize_source_luts(sources);
}


void assign_source_subdirs(std::vector<PrepInput>& sources) {
    // One input keeps the layout a one-video dataset has always had: frames
    // straight into images/. Several need a folder each, which is also what
    // makes them separate cameras.
    std::vector<std::string> taken;
    for (PrepInput& s : sources) {
        if (sources.size() < 2) {
            s.subdir.clear();
            continue;
        }
        std::string base = source_folder_base(s);
        if (is_reserved_dataset_name(base)) base += "_input";
        std::string name = base;
        for (int n = 2; std::find(taken.begin(), taken.end(), name) != taken.end();
             n++)
            name = base + "_" + std::to_string(n);
        taken.push_back(name);
        s.subdir = name;
    }
}


void refresh_subcameras(std::vector<PrepInput>& sources) {
    for (PrepInput& s : sources) {
        std::vector<std::string> found;
        if (!s.is_video && !s.path.empty()) {
            std::error_code ec;
            if (fs::is_directory(s.path, ec)) found = camera_subfolders(s.path);
        }
        // One folder is a nested layout, not a choice to make.
        if (found.size() < 2) {
            s.subcameras.clear();
            continue;
        }
        std::vector<SubCamera> next;
        next.reserve(found.size());
        for (const std::string& rel : found) {
            SubCamera sc;
            sc.rel = rel;
            // Empty means "same as the row above", so a folder nobody has
            // seen starts on the lens its input's kind suggests -- inheriting
            // a 360 file's fisheye is what ordinary photos must not do.
            sc.camera_model = s.camera_model;
            for (const SubCamera& old : s.subcameras)
                if (old.rel == rel) sc = old;
            next.push_back(std::move(sc));
        }
        s.subcameras.swap(next);
    }
}


void guess_source_rigs(std::vector<PrepInput>& sources, bool force) {
    const std::vector<CameraGroup> groups = camera_groups(sources);
    std::vector<size_t> rows;
    std::vector<size_t> video_inputs;
    auto is_split_video = [](const PrepInput& in) {
        return in.subcameras.empty() && in.is_video && !in.is_bag &&
               in.video_tracks == 1 && !in.pano360.valid() &&
               in.packed_lenses < 2 && in.active_lens < 0 &&
               is_dual_fisheye_path(in.path);
    };
    for (size_t i = 0; i < groups.size(); i++) {
        const CameraGroup& group = groups[i];
        if (!force && group_rig(sources, group) != kRigNone) continue;
        const PrepInput& in = sources[group.input];
        if (!in.is_video && in.packed_lenses < 2) {
            rows.push_back(i);
        } else if (group.sub < 0 && is_split_video(in)) {
            video_inputs.push_back(i);
        }
    }

    std::vector<bool> reassigned(groups.size(), false);
    for (const auto* candidates : {&rows, &video_inputs})
        if (candidates->size() >= 2)
            for (size_t i : *candidates) reassigned[i] = true;
    std::array<bool, kRigShared> used{};
    for (size_t i = 0; i < groups.size(); i++) {
        const int slot = group_rig(sources, groups[i]) - kRigFirstShared;
        if (!reassigned[i] && slot >= 0 && slot < kRigShared) used[(size_t)slot] = true;
    }
    int next_slot = 0;
    auto assign = [&](const std::vector<size_t>& candidates, const std::vector<int>& guesses) {
        std::vector<int> ids(guesses.size(), kRigNone);
        for (int guess : guesses) {
            if (guess < 0 || ids[(size_t)guess] != kRigNone) continue;
            while (next_slot < kRigShared && used[(size_t)next_slot]) ++next_slot;
            if (next_slot == kRigShared) break;
            ids[(size_t)guess] = kRigFirstShared + next_slot++;
        }
        for (size_t k = 0; k < candidates.size(); k++) {
            const CameraGroup& group = groups[candidates[k]];
            const int rig = guesses[k] < 0 ? kRigNone : ids[(size_t)guesses[k]];
            if (rig != kRigNone || (force && group_rig(sources, group) >= kRigFirstShared))
                set_camera_group_rig(sources, groups, group, rig);
        }
    };

    if (rows.size() >= 2) {
        std::vector<RigCandidate> folders;
        for (size_t i : rows) {
            const CameraGroup& g = groups[i];
            const PrepInput& in = sources[g.input];
            RigCandidate c;
            c.name = g.rel.empty() ? fs::path(in.path).filename().string() : g.rel;
            fs::path dir(in.path);
            if (g.sub >= 0) dir /= in.subcameras[(size_t)g.sub].rel;
            std::error_code ec;
            const auto opts = fs::directory_options::follow_directory_symlink |
                              fs::directory_options::skip_permission_denied;
            // A subcamera's images sit directly in its folder; an input's may be
            // nested, and matching is by path relative to it, as the rig's is.
            for (fs::recursive_directory_iterator it(dir, opts, ec), end;
                 !ec && it != end; it.increment(ec)) {
                if (image_discovery::skip_ignored(it)) continue;
                if (g.sub >= 0) it.disable_recursion_pending();
                if (!it->is_regular_file(ec) || !is_image_file(it->path())) continue;
                fs::path rel = it->path().lexically_relative(dir);
                c.images.push_back(rel.replace_extension().generic_string());
            }
            std::sort(c.images.begin(), c.images.end());
            c.images.erase(std::unique(c.images.begin(), c.images.end()), c.images.end());
            folders.push_back(std::move(c));
        }

        assign(rows, guess_rigs(folders));
    }

    if (video_inputs.size() >= 2) {
        std::vector<std::string> paths;
        paths.reserve(video_inputs.size());
        for (size_t i : video_inputs) paths.push_back(sources[groups[i].input].path);
        assign(video_inputs, guess_video_rigs(paths));
        for (size_t i : video_inputs)
            if (group_rig(sources, groups[i]) >= kRigFirstShared)
                group_rig_dual_fisheye(sources, groups[i]) = true;
    }
}


namespace {

std::string workspace_base(const std::vector<PrepInput>& sources, bool& exact) {
    exact = false;
    if (sources.empty()) return {};
    std::string base;
    if (sources.size() == 1) {
        const fs::path p(sources[0].path);
        if (const fs::path session = session_folder(sources[0]); !session.empty()) {
            base = session.string() + "_dataset";
        } else if (sources[0].is_video) {
            base = (p.parent_path() / (p.stem().string() + "_dataset")).string();
        } else if (named_images(p) && !sources[0].heif) {
            // A dataset folder: images/ (and masks/) are already where every
            // parser looks for them, so the reconstruction belongs beside them
            // as sparse/ -- in that folder, not in a copy of it with a suffix.
            base = p.parent_path().string();
            exact = true;
        } else if (named_images(p)) {
            // ... unless they are HEIC, whose JPEGs need an images/ of their own.
            base = p.parent_path().string() + "_dataset";
        } else {
            base = sources[0].path + "_dataset";
        }
    } else {
        // Several inputs have no single name; the folder they came from is
        // the closest thing to one.
        const fs::path session = session_folder(sources[0]);
        const fs::path dir = session.empty() ? fs::path(sources[0].path).parent_path() : session.parent_path();
        base = (dir / (dir.filename().string() + "_dataset")).string();
    }
    // Beside a camera card's DCIM/, not in it: the camera can stop listing its
    // own videos once thousands of other files land there.
    const fs::path dcim = camera_media_root(base);
    if (!exact && !dcim.empty() && !dcim.parent_path().empty())
        base = (dcim.parent_path() / fs::path(base).filename()).string();
    return base;
}

}  // namespace

std::string default_workspace(const std::vector<PrepInput>& sources) {
    // Normally a folder of its own, suffixed _2, _3, ... rather than pointing
    // at something that already has content in it.
    bool exact = false;
    const std::string base = workspace_base(sources, exact);
    if (base.empty()) return {};
    return exact ? base : fresh_workspace(base);
}

bool workspace_named_by(const std::vector<PrepInput>& sources, const std::string& ws) {
    bool exact = false;
    const std::string base = workspace_base(sources, exact);
    if (base.empty() || ws.empty()) return false;
    if (ws == base) return true;
    if (exact || ws.size() <= base.size() + 1 || ws.compare(0, base.size() + 1, base + "_") != 0)
        return false;
    for (size_t i = base.size() + 1; i < ws.size(); i++)
        if (!std::isdigit((unsigned char)ws[i])) return false;
    return true;
}


bool in_camera_folder(const std::string& path) {
    return !path.empty() && !camera_media_root(fs::path(path)).empty();
}

bool any_pano360(const std::vector<PrepInput>& sources) {
    for (const PrepInput& s : sources)
        if (s.pano360.valid()) return true;
    return false;
}

bool any_pano360_fit(const std::vector<PrepInput>& sources) {
    for (const PrepInput& s : sources)
        if (s.pano360_fit.any()) return true;
    return false;
}

void settle_source_pano(std::vector<PrepInput>& sources, app::Pano360Options& pano) {
    // One pass in the order the rows are listed. A .360 row and a dual fisheye
    // choose from different lists, so a row follows only one of its own kind
    // straight above it; each kind's first row is the job's.
    enum class Kind { None, Unwrap, Stitch };
    Kind above_kind = Kind::None;
    bool first_unwrap = true, first_stitch = true;
    app::Pano360Mode mode = app::Pano360Mode::Off;   // the .360 above's; Off = the job's
    app::Pano360Read read = app::Pano360Read::Auto;
    app::Pano360Mode stitch = pano.stitch;            // the dual fisheye above's
    for (PrepInput& s : sources) {
        const bool fisheye = s.pano360_fit.fisheye.valid();
        if (!fisheye && !s.pano360_fit.any() && !s.pano360.valid()) continue;
        const Kind kind = fisheye ? Kind::Stitch : Kind::Unwrap;
        const bool may_follow = above_kind == kind;
        above_kind = kind;
        if (fisheye) {
            // Off is "as recorded" here, not "the job's".
            if (first_stitch) {
                if (!s.pano_follows) pano.stitch = s.stitch;
                s.stitch = stitch = pano.stitch;
                s.pano_follows = true;
                first_stitch = false;
                continue;
            }
            if (!may_follow) s.pano_follows = false;
            else if (!s.pano_follows && s.stitch == stitch) s.pano_follows = true;
            if (s.pano_follows) s.stitch = stitch;
            else stitch = s.stitch;
            continue;
        }
        if (first_unwrap) {
            // Nothing above it, so a row the removal of the one above promoted
            // keeps what it was read as by becoming the job's.
            if (s.pano_mode != app::Pano360Mode::Off) {
                pano.mode = s.pano_mode;
                pano.read = s.pano_read;
            }
            s.pano_mode = app::Pano360Mode::Off;
            s.pano_follows = true;
            first_unwrap = false;
            continue;
        }
        const app::Pano360Mode above_mode = mode == app::Pano360Mode::Off ? pano.mode : mode;
        const app::Pano360Read above_read = mode == app::Pano360Mode::Off ? pano.read : read;
        if (!may_follow) {
            // What it was read as becomes its own choice.
            if (s.pano_follows || s.pano_mode == app::Pano360Mode::Off) {
                s.pano_mode = above_mode;
                s.pano_read = above_read;
            }
            s.pano_follows = false;
        } else if (!s.pano_follows && (s.pano_mode == app::Pano360Mode::Off ||
                                       (s.pano_mode == above_mode && s.pano_read == above_read))) {
            // Choosing what the row above has is following it.
            s.pano_follows = true;
        }
        if (s.pano_follows) {
            s.pano_mode = mode;
            s.pano_read = read;
        } else {
            mode = s.pano_mode;
            read = s.pano_read;
        }
    }
    // With no .360 the job's mode is the first stitch's, so a preset saved
    // off it speaks of what is stitched.
    if (first_unwrap && !first_stitch && pano.stitch != app::Pano360Mode::Off) pano.mode = pano.stitch;
}

bool apply_pano_read(std::vector<PrepInput>& sources, app::Pano360Options& pano) {
    settle_source_pano(sources, pano);
    bool changed = false;
    for (PrepInput& s : sources) {
        if (!s.pano360_fit.any()) continue;
        const app::Pano360Layout l = input_layout(pano, s);
        if (l == s.pano360) continue;
        // A stitch has no lens circle to cut; as recorded again, its lenses do.
        if (s.pano360_fit.fisheye.valid() && l.valid() != s.pano360.valid()) {
            s.stencil.detect_border = !l.valid();
            for (auto& [camera, cs] : s.stencil.cameras) cs.detect_border = cs.detect_border && !l.valid();
        }
        s.pano360 = l;
        changed = true;
        // Tracks left as they are again: the lens a file of theirs has.
        if (!l.valid()) {
            s.camera_model = default_lens(s);
            s.focal_factor = 0.0f;
            s.lens_exact = false;
        }
    }
    return changed;
}

bool pano_read_unfit(const std::vector<PrepInput>& sources, const app::Pano360Options& pano) {
    for (const PrepInput& s : sources)
        if (!s.pano360_fit.fits(input_pano(pano, s).read)) return true;
    return false;
}

bool any_fisheye_or_pano_lens(const std::vector<PrepInput>& sources,
                              const std::string& fallback) {
    const std::vector<CameraGroup> groups = camera_groups(sources);
    const std::vector<std::string> models = camera_group_models(sources, groups, fallback);
    auto wide = [](const std::string& m) { return sfm_model_is_fisheye(m) || m == "equirectangular"; };
    for (size_t i = 0; i < groups.size(); i++) {
        if (wide(models[i])) return true;
        const PrepInput& in = sources[groups[i].input];
        for (const std::string& f : in.is_bag ? bag_folders(in) : std::vector<std::string>())
            if (wide(bag_folder_lens(in, f, models[i]))) return true;
    }
    return false;
}


bool source_pixel_size(const PrepInput& s, const std::string& ffmpeg_exe,
                       int& w, int& h) {
    static const std::atomic<bool> never{false};
    w = h = 0;
    std::error_code ec;
    if (s.path.empty()) return false;
    if (s.is_bag) {
        // The first camera written, as published.
        spirula::rosbag::Choice c;
        std::string error;
        if (!s.bag_scan || !spirula::rosbag::choose(*s.bag_scan, s.bag.topics, "none", "none", false, c, error))
            return false;
        w = s.bag_scan->topics[(size_t)c.topics[0]].width;
        h = s.bag_scan->topics[(size_t)c.topics[0]].height;
    } else if (s.is_video) {
        if (!fs::is_regular_file(s.path, ec)) return false;
        VideoFacts f;
        if (!ffmpeg_probe_video(ffmpeg_exe, s.path, f, never)) return false;
        w = f.width;
        h = f.height;
    } else {
        if (!fs::is_directory(s.path, ec)) return false;
        if (!DatasetPrep::first_image_dims(s.path, w, h)) return false;
    }
    return w > 0 && h > 0;
}


bool sources_look_equirect(const std::vector<PrepInput>& sources,
                           const std::string& ffmpeg_exe) {
    if (sources.empty()) return false;
    for (const PrepInput& s : sources) {
        int w = 0, h = 0;
        if (!source_pixel_size(s, ffmpeg_exe, w, h)) return false;
        if (std::fabs((double)w / (double)h - 2.0) > 0.02) return false;
    }
    return true;
}


void normalize_source_lenses(std::vector<PrepInput>& sources,
                             std::string& camera_model) {
    // A bag's first camera is the input's row, whichever topic is first now.
    for (PrepInput& s : sources) {
        const std::vector<std::string> folders = bag_folders(s);
        const auto it = folders.empty() ? s.bag.models.end() : s.bag.models.find(folders[0]);
        if (it == s.bag.models.end()) continue;
        if (!it->second.empty()) s.camera_model = it->second;
        s.bag.models.erase(it);
    }
    const std::vector<CameraGroup> groups = camera_groups(sources);
    if (groups.empty()) return;
    std::string above;
    bool above_views = false, above_known = true;
    for (size_t i = 0; i < groups.size(); i++) {
        std::string& m = group_model(sources, groups[i]);
        const PrepInput& in = sources[groups[i].input];
        const bool views = in.pano360.valid();
        if (i == 0) {
            // Nothing above to inherit from, so a row the removal of the one
            // above just promoted keeps what it was resolving to.
            if (m.empty()) m = camera_model;
            if (m.empty()) m = default_lens(in);
        } else if (views != above_views) {
            // A 360 file's views take their lens from its unwrap (apply_pano_lens),
            // so a flat input never follows one, nor one a flat input.
            if (m.empty()) m = views ? above : default_lens(in);
        } else if (m == above && above_known) {
            m.clear();
        }
        if (!m.empty()) above = m;
        above_views = views;
        // A bag not read yet ends in cameras whose lenses nobody knows.
        above_known = !in.is_bag || in.bag_scan;
        // A bag's later cameras are rows below its own, as for the rows themselves.
        PrepInput& bag = sources[groups[i].input];
        const std::vector<std::string> folders = bag.is_bag && groups[i].sub < 0 ? bag_folders(bag)
                                                                                 : std::vector<std::string>();
        for (size_t k = 1; k < folders.size(); k++) {
            const auto it = bag.bag.models.find(folders[k]);
            if (it == bag.bag.models.end()) continue;
            if (it->second == above) it->second.clear();
            if (!it->second.empty()) above = it->second;
        }
    }
    // A group whose images are the whole capture carries no prefix, so nothing
    // names it on the command line -- the dataset-wide --camera-model is what
    // it gets. Keep that equal to the first row, which is the row it is.
    camera_model = group_model(sources, groups[0]);
}


void normalize_source_fps(std::vector<PrepInput>& sources, float& video_fps) {
    for (PrepInput& s : sources) {
        if (!s.is_video) continue;
        if (s.fps != 0.0f) video_fps = std::max(s.fps, 0.0f);
        if (!(video_fps >= 0.0f)) video_fps = 2.0f;
        s.fps = 0.0f;
        break;
    }
}

void fix_rig_video_sync(std::vector<PrepInput>& sources, PrepJob& prep, int rig_id) {
    const auto videos = shared_rig_videos(sources, prep, rig_id);
    if (videos.empty()) return;
    prep.sharp_window = 1;
    prep.track_camera = false;
    prep.adaptive_fps = false;
    if (!shared_rig_video_sync(sources, prep, rig_id).mismatched_fps) return;

    std::vector<float> rates;
    rates.reserve(sources.size());
    for (size_t i = 0; i < sources.size(); ++i)
        rates.push_back(input_fps(sources, prep.video_fps, i));
    for (size_t i : videos) {
        if (rates[i] <= 0.0f) continue;
        const float target = rates[i];
        for (size_t row : videos) rates[row] = target;
        break;
    }
    float above = std::max(prep.video_fps, 0.0f);
    for (size_t i = 0; i < sources.size(); ++i) {
        PrepInput& in = sources[i];
        if (std::binary_search(videos.begin(), videos.end(), i) ||
            (in.is_video && in.fps == 0.0f && rates[i] != above))
            in.fps = rates[i] == above ? 0.0f : rates[i] > 0.0f ? rates[i] : kFpsEveryFrame;
        if (in.fps != 0.0f) above = std::max(in.fps, 0.0f);
    }
    normalize_source_fps(sources, prep.video_fps);
}


void normalize_source_luts(std::vector<PrepInput>& sources) {
    for (size_t i = 0; i < sources.size(); i++) {
        PrepInput& s = sources[i];
        if (!s.is_video || s.lut.empty()) continue;
        const std::string chosen = s.lut;
        s.lut.clear();
        if (input_lut(sources, i) != (chosen == kLutNone ? std::string() : chosen))
            s.lut = chosen;
    }
}


void apply_lens_to_sources(std::vector<PrepInput>& sources, SfmJob& sfm,
                           const std::string& model) {
    sfm.camera_model = model;
    for (PrepInput& s : sources) {
        s.camera_model = model;
        for (SubCamera& sc : s.subcameras) sc.camera_model.clear();
        for (auto& [folder, m] : s.bag.models) m.clear();
    }
    normalize_source_lenses(sources, sfm.camera_model);
}


void apply_pano_lens(std::vector<PrepInput>& sources, SfmJob& sfm,
                     ColmapJob& colmap) {
    if (sfm.prep.pano.mode == app::Pano360Mode::Off) return;
    // All ten views share one focal length in PIXELS, and the factor is
    // resolved against the first image in the tree -- cam0, the view on the
    // lens axis, which is the 90-degree one this halves (build_manifest).
    bool any_faces = false;
    for (PrepInput& s : sources) {
        if (!s.pano360.valid()) continue;
        const app::Pano360Mode mode = input_pano(sfm.prep.pano, s).mode;
        if (mode == app::Pano360Mode::Off) continue;
        const bool faces = mode == app::Pano360Mode::Faces;
        const float focal = faces ? 0.5f : 0.0f;
        any_faces = any_faces || faces;
        s.camera_model = faces ? "pinhole" : "equirectangular";
        s.focal_factor = focal;
        // The faces' focal is the plan's own, exactly half the width.
        s.lens_exact = false;
        for (SubCamera& sc : s.subcameras) {
            sc.camera_model.clear();
            sc.focal_factor = 0.0f;
        }
    }
    if (!sources.empty() && sources[0].pano360.valid())
        sfm.camera_model = sources[0].camera_model;
    // COLMAP has no spherical model; only the faces can reach that engine.
    if (any_faces) {
        colmap.camera_model = "PINHOLE";
        colmap.init_focal_factor = 0.5f;
    }
    normalize_source_lenses(sources, sfm.camera_model);
}


void apply_pano_sharing(const std::vector<PrepInput>& sources, SfmJob& sfm,
                        ColmapJob& colmap) {
    // Views of one mode and width are one camera -- one focal, one centre, no
    // distortion -- so folder grouping would hand bundle adjustment six
    // copies of it to drift apart.
    const app::Pano360Options& pano = sfm.prep.pano;
    bool all = !sources.empty();
    for (const PrepInput& s : sources)
        all = all && s.pano360.valid() &&
              input_pano(pano, s).mode == input_pano(pano, sources[0]).mode &&
              input_pano_size(pano, s) == input_pano_size(pano, sources[0]);
    sfm.camera_mode = all ? 0 : 1;
    colmap.camera_mode = all ? 0 : 1;
}


void apply_capture_order(const std::vector<PrepInput>& sources, ColmapJob& colmap) {
    if (sources.empty()) return;
    const PrepInput& head = sources[0];
    const bool ordered = head.is_video && head.sequential;
    // NOT sequential for a dual-lens video or a 360 file's views: temporal
    // neighbours miss every cross-lens pair -- 68/118 registered on an X5
    // capture against 116/118 for automatic, which is content-based.
    if (colmap.matcher != 3)
        colmap.matcher = ordered && !is_dual_lens(head) && !any_pano360(sources) ? 2 : 1;
}


void apply_capture_defaults(std::vector<PrepInput>& sources, SfmJob& sfm,
                            ColmapJob& colmap) {
    normalize_source_fps(sources, sfm.prep.video_fps);
    if (sources.empty()) return;
    apply_pano_read(sources, sfm.prep.pano);
    const bool dual = is_dual_lens(sources[0]) ||
                      (!sources[0].pano360.valid() && sources[0].video_tracks >= 2);
    sfm.pairs = kPairsPrefilter;
    apply_capture_order(sources, colmap);
    colmap.seq_loop_closure = true;   // if switched to sequential
    if (has_fisheye_lens(sources[0])) {
        colmap.camera_model = "THIN_PRISM_FISHEYE";
    }
    // Several inputs are several cameras, and so is one file of two lenses.
    if (sources.size() > 1 || dual) {
        sfm.camera_mode = 1;
        colmap.camera_mode = 1;
    }
    if (any_pano360(sources)) {
        if (sfm.prep.pano.mode == app::Pano360Mode::Off)
            sfm.prep.pano.mode = app::Pano360Mode::Faces;
        // Each input's views take its own width (input_pano_size), not the first one's.
        sfm.prep.pano.size = 0;
        apply_pano_sharing(sources, sfm, colmap);
        apply_pano_lens(sources, sfm, colmap);
    }
}


void dataset_adapt_preset(const std::string& preset,
                          std::vector<PrepInput>& sources, SfmJob& sfm,
                          ColmapJob& colmap, bool& border_enable,
                          const std::string& ffmpeg_exe) {
    if (preset != "360-camera" || sources.empty()) return;
    // Lens borders are the mask model's, but a lens switched off blacks out a known half.
    for (const PrepInput& s : sources)
        if (input_lens_border(sfm.prep.pano, s)) border_enable = true;
    // A packed dual-lens file (.insv/.360) is already handled: the pano plan
    // warps it into views and decides their lens, which is not this question.
    // An .insp, .lrv, .prx or .lrf measures 2:1 and is two fisheye circles, not a panorama.
    if (any_pano360(sources)) return;
    for (const PrepInput& s : sources)
        if (has_fisheye_lens(s)) return;
    if (!sources_look_equirect(sources, ffmpeg_exe)) return;
    apply_lens_to_sources(sources, sfm, "equirectangular");
    // COLMAP has no spherical model, so its own choice is left alone; the
    // panel warns about the pair, and the built-in engine is the default.
    (void)colmap;
}


void resolve_source_lenses(std::vector<PrepInput>& sources, SfmJob& sfm,
                           ColmapJob& colmap) {
    if (sources.empty()) return;
    apply_pano_read(sources, sfm.prep.pano);
    if (any_pano360(sources)) {
        // Nothing on the panel can say "leave the packed tracks alone", and
        // the combo draws that state as "views", so a preset saved off a flat
        // capture must not be able to leave a 360 one in it.
        if (sfm.prep.pano.mode == app::Pano360Mode::Off)
            sfm.prep.pano.mode = app::Pano360Mode::Faces;
        apply_pano_lens(sources, sfm, colmap);
        return;
    }
    // A capture whose lens the file itself names keeps it; anything else takes
    // the one the settings carry, which is how a preset reaches a whole batch.
    for (const PrepInput& s : sources)
        if (has_fisheye_lens(s)) {
            normalize_source_lenses(sources, sfm.camera_model);
            return;
        }
    apply_lens_to_sources(sources, sfm, sfm.camera_model);
}

}  // namespace gui
