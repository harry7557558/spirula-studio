// DatasetPrep.cpp -- see DatasetPrep.h.

#include "data/ImageDiscovery.h"
#include "app/gui/DatasetPrep.h"

#include "app/TrackLive.h"

#include "app/CubeLut.h"
#include "data/DatasetOwnership.h"
#include "core/LongPath.h"
#include "app/FfmpegVideo.h"
#include "app/LidarDataset.h"
#include "core/FileStamp.h"
#ifdef SS_TOOL_SFM
#include "app/BagLidar.h"
#endif
#include "data/rosbag/BagScan.h"
#include "app/gui/DatasetRecord.h"
#include "dense/Artifact.h"
#include "app/gui/mask/MaskLayer.h"
#include "sfm/core/Resume.h"
#include "sfm/core/WorkspaceLock.h"
#include "i18n/catalog/Dataset.h"

#include "i18n/catalog/Data.h"
#include "i18n/catalog/Lidar.h"
#include "i18n/catalog/Log.h"
#include "i18n/catalog/MaskEdit.h"
#include "i18n/catalog/Rosbag.h"

#include "app/gui/FrameSelect.h"
#include "app/gui/HeifPhoto.h"
#include "app/gui/PickSheet.h"
#include "app/gui/Subprocess.h"

#include "core/BufferedFile.h"
#include "core/HardwareThreads.h"
#include "core/ImageFile.h"
#include "core/ImageOrient.h"
#include "core/Sha256.h"
#include <utility>
#include "sfm/core/AndroidSession.h"
#include "sfm/core/Exif.h"
#ifdef SS_TOOL_SFM
#include "sfm/core/Telemetry.h"
#endif
#include "external/stb_image.h"      // stbi_info (image size probe), stbi_load
#include "external/stb_image_write.h"  // stbi_write_jpg (the photo re-encode)

#if defined(SS_BUILD_SAM) || defined(SS_HAVE_VIDEO)
#include "app/FrameExtract.h"
#endif
#ifdef SS_BUILD_SAM
#include "app/InferenceWorkerDevices.h"
#include "app/MaskFrames.h"
#include "nn/Device.h"
#include "nn/io/Image.h"
#include "sam/Masking.h"
#endif
#ifdef SS_HAVE_VIDEO
#include "video/Video.h"
#endif

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <ftw.h>
#endif

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <numeric>
#include <set>
#include <thread>
#include <tuple>

namespace fs = std::filesystem;
namespace lmsg = spirula::i18n::msg::log;
namespace mmsg = spirula::i18n::msg::maskedit;

// Shorthand: most log lines here carry a path or a count, so they are
// format() calls. See i18n/Message.h on why they are whole sentences with
// {0} placeholders rather than concatenated pieces.
inline std::string fmt(const spirula::i18n::Msg& m,
                       std::initializer_list<spirula::i18n::Arg> a) {
    return spirula::i18n::format(m, a);
}

namespace gui {

namespace owned = dataset_ownership;
using owned::SourceStamp;
using owned::stamp_source;

// Not decltype(&std::fclose): GCC drops fclose's attributes there and warns.
struct FileClose {
    void operator()(std::FILE* f) const { std::fclose(f); }
};

const char* const kVideoExtensions[kNumVideoExtensions] = {
    ".mp4", ".mov", ".mkv", ".webm", ".m4v", ".insv", ".osv", ".avi",
    ".mts", ".m2ts", ".360", ".ts", ".wmv", ".lrv", ".prx", ".xtv", ".lrf", ".xrf",
    ".bag", ".mcap", ".db3",
};

bool is_image_file(const fs::path& p) {
    if (image_discovery::generated_cache(p) || image_discovery::is_hidden(p)) return false;
    std::string e = p.extension().string();
    for (auto& c : e) c = (char)std::tolower((unsigned char)c);
    return e == ".jpg" || e == ".jpeg" || e == ".png" || e == ".webp" ||
           e == ".tif" || e == ".tiff" || e == ".bmp" || e == ".exr" ||
           e == ".insp" || is_heif_path(p.string());
}

spirula::ImageColor probe_photo_color(const std::string& path, const std::atomic<bool>& cancel) {
    std::error_code walk, ec;
    for (fs::recursive_directory_iterator it(path, fs::directory_options::skip_permission_denied, walk), end;
         !walk && it != end && !cancel.load(); it.increment(walk)) {
        if (image_discovery::skip_ignored(it)) continue;
        if (it->is_directory(ec) && it->path().filename() == "masks") {
            it.disable_recursion_pending();
            continue;
        }
        if (!it->is_regular_file(ec) || !is_image_file(it->path())) continue;
        imagefile::DeclaredColor declared;
        if (imagefile::declared_color_space(it->path().string(), declared))
            return {declared.gamut, declared.is_linear};
        break;
    }
    return {};
}

bool MaskOutputOwners::Less::operator()(const fs::path& a, const fs::path& b) const {
#ifdef _WIN32
    return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_LESS_THAN;
#else
    return a < b;
#endif
}

void MaskOutputOwners::claim(const fs::path& path) {
    if (!paths.insert(fs::weakly_canonical(fs::absolute(path))).second)
        throw std::runtime_error("Multiple mask images own the same output path");
}

namespace {

// NOT std::filesystem::remove_all -- on the torch build libtorch.so interposes
// an ABI-incompatible copy (see AGENTS.md gotchas).
std::error_code remove_tree(const fs::path& p) {
#ifndef _WIN32
    if (nftw(p.c_str(), [](const char* f, const struct stat*, int, struct FTW*) {
            return ::remove(f);
        }, 16, FTW_DEPTH | FTW_PHYS) != 0)
        return {errno, std::generic_category()};
    return {};
#else
    std::error_code ec;
    fs::remove_all(spirula::long_path(p), ec);
    return ec;
#endif
}

// Candidates ffmpeg resamples per frame kept. Adaptive selection picks from
// them, so there have to be enough for the fastest rate it may ask for.
int candidate_group(const PrepJob& job, const PrepInput& in) {
    if (every_frame(job, in)) return 1;
    const int window = std::max(job.sharp_window, 1);
    return video_sampling(job, in).adaptive()
               ? std::max(window, (int)std::ceil(job.adaptive_range))
               : window;
}

#ifndef SS_BUILD_SAM
// How ffmpeg is told to write every decoded frame exactly once: the image2
// muxer is constant-rate by default, and pads or drops a variable-rate file to
// fit. -vsync rather than -fps_mode, which ffmpeg before 5.1 rejects.
void append_every_frame_args(std::vector<std::string>& argv, int max_frames) {
    argv.insert(argv.end(), {"-vsync", "passthrough"});
    if (max_frames > 0) argv.insert(argv.end(), {"-frames:v", std::to_string(max_frames)});
}
#endif

bool clear_generated(const fs::path& dir, const fs::path& workspace,
                     const std::function<void(const std::string&)>& log, std::string& error,
                     bool backup_unowned = true) {
    const auto fail = [&] {
        error = fmt(lmsg::err_move_folder, {dir.string()});
        return false;
    };
    std::error_code ec;
    const auto status = fs::symlink_status(dir, ec);
    if (status.type() == fs::file_type::not_found) return true;
    if (ec) return fail();
    const fs::path ws = fs::canonical(workspace, ec);
    if (ec) return fail();
    const fs::path parent = fs::canonical(dir.parent_path(), ec);
    if (ec || !owned::under(parent, ws)) return fail();
    if (owned::may_delete(dir)) {
        if (!(ec = remove_tree(dir))) return true;
        error = fmt(spirula::i18n::msg::dataset::clear_project_failed, {dir.string(), ec.message()});
        return false;
    }
    if (!backup_unowned) return true;

    static std::mutex backup_mutex;
    const std::lock_guard lock(backup_mutex);
    const fs::path backup = ws / ".spirula-before-redo";
    fs::create_directory(backup, ec);
    if (ec || !fs::is_directory(fs::symlink_status(backup, ec))) return fail();
    fs::path to = backup / dir.filename();
    for (size_t i = 2; fs::symlink_status(to, ec).type() != fs::file_type::not_found; ++i) {
        if (ec) return fail();
        to = backup / (dir.filename().string() + "_" + std::to_string(i));
    }
    fs::rename(spirula::long_path(dir), spirula::long_path(to), ec);
    if (ec) return fail();
    log(fmt(lmsg::redo_folder_moved, {to.string()}));
    return true;
}

// Every walk over an image tree follows directory symlinks. A prepared capture
// whose images/ and masks/ are links into the raw one is an ordinary layout,
// and the default iterator returns nothing at all for it -- which reads as "no
// images here" rather than as "not looked".
constexpr fs::directory_options kWalk =
    fs::directory_options::skip_permission_denied |
    fs::directory_options::follow_directory_symlink;

// Images under `dir`, sorted, never descending into `skip` (see count_images).
std::vector<fs::path> walk_images(const fs::path& dir, const std::vector<fs::path>& skip) {
    std::vector<fs::path> out;
    std::error_code ec;
    std::vector<fs::path> guard;
    for (const fs::path& s : skip)
        if (!s.empty() && fs::is_directory(s, ec)) guard.push_back(s);
    for (fs::recursive_directory_iterator it(dir, kWalk, ec), end; !ec && it != end;
         it.increment(ec)) {
        if (image_discovery::skip_ignored(it)) continue;
        if (!guard.empty() && it->is_directory(ec) &&
            std::any_of(guard.begin(), guard.end(), [&](const fs::path& s) {
                std::error_code eq;
                return fs::equivalent(it->path(), s, eq);
            })) {
            it.disable_recursion_pending();
            continue;
        }
        if (it->is_regular_file(ec) && is_image_file(it->path()))
            out.push_back(it->path());
    }
    std::sort(out.begin(), out.end());
    return out;
}
std::vector<fs::path> walk_images(const fs::path& dir, const fs::path& skip = {}) {
    return walk_images(dir, std::vector<fs::path>{skip});
}

// The other inputs' folders inside this one's `images`: a lone video keeps
// images/ to itself, and the photographs of a scan join it in folders of their own.
std::vector<fs::path> nested_inputs(const PrepJob& job, const PrepInput& in,
                                    const fs::path& images) {
    std::vector<fs::path> out;
    const std::string mine =
        in.subdir.empty() ? "" : fs::path(in.subdir).lexically_normal().generic_string() + "/";
    for (const PrepInput& o : job.inputs) {
        if (o.subdir.empty()) continue;
        const std::string theirs = fs::path(o.subdir).lexically_normal().generic_string();
        if (theirs.size() > mine.size() && theirs.compare(0, mine.size(), mine) == 0)
            out.push_back(images / theirs.substr(mine.size()));
    }
    return out;
}

// An input's own images: neither its masks nor another input's folder in it.
std::vector<fs::path> own_images(const PrepJob& job, const PrepInput& in,
                                 const std::string& images, const std::string& masks) {
    std::vector<fs::path> skip = nested_inputs(job, in, images);
    skip.push_back(masks);
    return walk_images(images, skip);
}

// Where a file sits under the tree it was walked from. Lexical on purpose:
// fs::relative resolves symlinks, and an images/ of links into a raw capture
// then relativizes to "../../<capture>/..." -- which sent every generated mask
// into the folder the run was only asked to read.
fs::path under_root(const fs::path& file, const fs::path& root) {
    fs::path rel = file.lexically_relative(root);
    if (rel.empty() || *rel.begin() == "..") rel = file.filename();
    return rel;
}

// Lexical for the same reason: does this folder sit inside that one?
bool inside(const fs::path& p, const fs::path& root) {
    const fs::path rel = p.lexically_relative(root);
    return !rel.empty() && *rel.begin() != "..";
}

#ifdef SS_BUILD_SAM
bool separate_frame_dirs(const fs::path& a, const fs::path& b) {
    std::error_code ec;
    const auto left = fs::weakly_canonical(a, ec);
    if (ec) return false;
    const auto right = fs::weakly_canonical(b, ec);
    if (ec) return false;
    auto l = left.begin(), r = right.begin();
    for (; l != left.end() && r != right.end(); ++l, ++r)
#ifdef _WIN32
        if (CompareStringOrdinal(l->c_str(), -1, r->c_str(), -1, TRUE) != CSTR_EQUAL)
            return true;
#else
        if (*l != *r) return true;
#endif
    return false;
}

// The digits an extracted frame's name ends with, -1 for none.
int64_t stem_number(const fs::path& file) {
    const std::string stem = file.stem().string();
    size_t b = stem.size();
    while (b > 0 && std::isdigit((unsigned char)stem[b - 1])) b--;
    return b == stem.size() ? -1 : std::strtoll(stem.c_str() + b, nullptr, 10);
}

// The frame number the masker should be given for each file, taken from the
// digits the extractors end a frame's name with. Only when the whole list is
// one camera: cam0/ and cam1/ restart the numbering, and a frame id that goes
// backwards re-triggers seeds that have already been applied.
bool frame_ids_from_stems(const std::vector<fs::path>& files,
                          std::vector<int64_t>& ids) {
    ids.clear();
    if (files.empty()) return false;
    const fs::path dir = files.front().parent_path();
    for (const fs::path& f : files) {
        const int64_t n = f.parent_path() == dir ? stem_number(f) : -1;
        if (n < 0) return false;
        ids.push_back(n);
    }
    return true;
}

class HostBytes {
public:
    explicit HostBytes(uint64_t total) : _total(total), _free(total) {}
    uint64_t total() const { return _total; }
    void acquire(uint64_t bytes) {
        std::unique_lock<std::mutex> lock(_mutex);
        _ready.wait(lock, [&] { return _free >= bytes; });
        _free -= bytes;
    }
    void release(uint64_t bytes) {
        {
            std::lock_guard<std::mutex> lock(_mutex);
            _free += bytes;
        }
        _ready.notify_all();
    }

private:
    const uint64_t _total;
    uint64_t _free;
    std::mutex _mutex;
    std::condition_variable _ready;
};

bool valid_retained_mask(const fs::path& path, uint64_t size, int width, int height, HostBytes& host) {
    // Allow for the read buffer, grayscale plane, PNG expansion/filter/conversion and IDAT storage.
    constexpr uint64_t overhead = spirula::kFileBufferBytes + 4096;
    const uint64_t pixels = uint64_t(width) * height;
    const uint64_t room = host.total() > overhead ? host.total() - overhead : 0;
    const bool fits = pixels <= room / 64 && size <= (room - pixels * 64) / 3;
    const uint64_t need = fits ? overhead + pixels * 64 + size * 3 : 0;
    if (fits) host.acquire(need);
    struct Lease {
        HostBytes& host;
        uint64_t bytes;
        ~Lease() { if (bytes) host.release(bytes); }
    } lease{host, need};
#ifdef _WIN32
    std::unique_ptr<std::FILE, FileClose> file(_wfopen(path.c_str(), L"rb"));
#else
    std::unique_ptr<std::FILE, FileClose> file(std::fopen(path.c_str(), "rb"));
#endif
    if (!file) return false;
    std::FILE* f = file.get();
    std::unique_ptr<char[]> buffer;
    if (fits) {
        buffer.reset(new char[spirula::kFileBufferBytes]);
        if (std::setvbuf(f, buffer.get(), _IOFBF, spirula::kFileBufferBytes) != 0) return false;
    }

    constexpr unsigned char ihdr[] = {137, 80, 78, 71, 13, 10, 26, 10, 0, 0, 0, 13, 'I', 'H', 'D', 'R'};
    unsigned char header[sizeof ihdr + 8];
    auto be32 = [](const unsigned char* p) {
        return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3];
    };
    if (std::fread(header, 1, sizeof header, f) != sizeof header ||
        std::memcmp(header, ihdr, sizeof ihdr) != 0 ||
        be32(header + sizeof ihdr) != uint32_t(width) ||
        be32(header + sizeof ihdr + 4) != uint32_t(height)) return false;

    constexpr unsigned char iend[] = {0, 0, 0, 0, 'I', 'E', 'N', 'D', 0xae, 0x42, 0x60, 0x82};
    unsigned char tail[sizeof iend];
    if (std::fseek(f, -long(sizeof iend), SEEK_END) != 0 ||
        std::fread(tail, 1, sizeof tail, f) != sizeof tail ||
        std::memcmp(tail, iend, sizeof iend) != 0 || std::fseek(f, 0, SEEK_SET) != 0)
        return false;
    if (!fits) throw std::runtime_error("Mask image exceeds shared host-memory budget");
    int w = 0, h = 0, channels = 0;
    unsigned char* data = stbi_load_from_file(f, &w, &h, &channels, 1);
    const bool valid = data && w == width && h == height && std::fgetc(f) == EOF && !std::ferror(f);
    stbi_image_free(data);
    return valid;
}

// Preview clicks -> the masker's seeds, against the list it will walk.
std::vector<sam::SeedPrompt> seeds_from_clicks(const std::vector<MaskClick>& clicks,
                                               const std::vector<std::string>& cameras,
                                               const std::vector<int64_t>& ids,
                                               const std::vector<int64_t>& numbers,
                                               ClickMatch match) {
    std::vector<sam::SeedPrompt> seeds;
    for (const MaskClick& c : clicks) {
        const int64_t frame = click_seed_id(c, cameras, ids, numbers, match);
        sam::SeedPrompt* seed = nullptr;
        for (sam::SeedPrompt& s : seeds)
            if (s.object == c.object && s.frame == frame) seed = &s;
        if (!seed) {
            seeds.push_back({});
            seed = &seeds.back();
            seed->object = c.object;
            seed->frame = frame;
        }
        if (c.positive) seed->prompt.pos_points.push_back({c.x, c.y});
        else            seed->prompt.neg_points.push_back({c.x, c.y});
    }
    return seeds;
}

// One input's stencil, resolved per camera folder and rasterized once per
// frame size, so a generated mask can be intersected with it in memory.
class StencilRaster {
public:
    using ReportFn = std::function<void(const std::string& camera,
                                        const app::BorderDetect&)>;

    void build(const app::FrameStencil& st, const fs::path& root,
               const std::vector<fs::path>& files, const ReportFn& report) {
        std::map<std::string, std::vector<std::string>> groups;
        std::error_code ec;
        for (const fs::path& f : files) {
            groups[under_root(f, root).parent_path().generic_string()]
                .push_back(f.string());
        }
        for (auto& [camera, group] : groups) {
            const app::CameraStencil& cs = st.for_camera(camera);
            app::FrameMask fm = cs.mask;
            app::BorderDetect border;
            if (cs.detect_border) {
                app::BorderDetectOptions o;
                o.shrink = cs.shrink;
                border = app::detect_fisheye_border(group, o);
                if (border.found) fm.border = border.shape;
            }
            if (report) report(camera, border);
            if (!fm.empty()) _fm[camera] = std::move(fm);
        }
    }

    bool apply(const fs::path& file, const fs::path& root, sam::Mask& mask,
               std::string& error) {
        if (_fm.empty() || mask.data.empty()) return true;
        std::error_code ec;
        const auto it =
            _fm.find(under_root(file, root).parent_path().generic_string());
        if (it == _fm.end()) return true;

        Key key{it->first, mask.width, mask.height};
        const std::vector<uint8_t>* px = nullptr;
        {
            std::lock_guard<std::mutex> lock(_cache_mutex);
            const auto cached = _cache.find(key);
            if (cached != _cache.end()) px = &cached->second;
        }
        if (!px) {
            std::vector<uint8_t> raster;
            if (!app::rasterize_frame_mask(it->second, mask.width, mask.height,
                                           raster, error))
                return false;
            std::lock_guard<std::mutex> lock(_cache_mutex);
            px = &_cache.try_emplace(std::move(key), std::move(raster)).first->second;
        }
        for (size_t i = 0; i < mask.data.size() && i < px->size(); i++)
            if (!(*px)[i]) mask.data[i] = 0;
        return true;
    }

private:
    struct Key {
        std::string camera;
        int w, h;
        bool operator<(const Key& o) const {
            if (camera != o.camera) return camera < o.camera;
            if (w != o.w) return w < o.w;
            return h < o.h;
        }
    };
    std::map<std::string, app::FrameMask> _fm;
    std::map<Key, std::vector<uint8_t>> _cache;
    std::mutex _cache_mutex;
};
#endif

std::string lower_ext(const std::string& path) {
    std::string e = fs::path(path).extension().string();
    for (auto& c : e) c = (char)std::tolower((unsigned char)c);
    return e;
}

// base / sub, where an empty `sub` means base itself (and not "base/").
fs::path under(const std::string& base, const std::string& sub) {
    return sub.empty() ? fs::path(base) : fs::path(base) / sub;
}

// The clicks that prompt this input; an unnamed source is the single-input case.
std::vector<MaskClick> clicks_for(const PrepJob& job, const PrepInput& in) {
    std::vector<MaskClick> out;
    for (const MaskClick& c : job.mask_clicks)
        if (c.source.empty() || c.source == in.path) out.push_back(c);
    return out;
}

std::string round_to(double v, int decimals) {
    char b[64];
    std::snprintf(b, sizeof b, "%.*f", decimals, v);
    return b;
}

// The adaptive pass writes nothing, so the step's tally cannot move and a long
// video would sit on an unchanged bar. It shows its own share of `frames`
// instead -- the whole group, which is measured before any of it is written.
class ScanProgress {
public:
    using Clock = std::chrono::steady_clock;

    // `what` is the pass's line: "{0} of {1} frames of {2}".
    ScanProgress(RunProgress* prog, int64_t frames,
                 const spirula::i18n::Msg& what = lmsg::scanning_motion)
        : _prog(prog), _what(&what), _total(frames), _last(Clock::now()) {}

    // The step has to be RUNNING or the panel draws no bar at all: nothing has
    // entered Frames yet when a group is being measured. The same line goes to
    // the log, which is the other place a user looks for signs of life.
    void begin(std::string name) {
        _name = std::move(name);
        // One bar over every input: a new label would start it over.
        if (_base == 0) _prog->enter(Stage::Frames, line(_base));
        else _prog->detail(Stage::Frames, line(_base));
        _prog->fraction(Stage::Frames, share(_base));
        // Only once the length is known: the first update() brings it where the
        // caller could not, and "0 of 0" is not a sign of life.
        if (_total > 0) _prog->note(Stage::Frames, line(_base), /*detail=*/false);
    }

    void update(int64_t done, int64_t total) {
        const int64_t at = _total > 0 ? _base + done : done;
        if (_total <= 0) _total = total;
        _prog->fraction(Stage::Frames, share(at));
        const auto now = Clock::now();
        if (now - _last < std::chrono::milliseconds(150)) return;
        _last = now;
        _prog->detail(Stage::Frames, line(at));
    }

    void finish(int64_t frames) { _base += frames; }

    // Another video of the same bar is being read now.
    void rename(std::string name) {
        if (name == _name) return;
        _name = std::move(name);
        _last = Clock::time_point();
    }

private:
    float share(int64_t at) const {
        return _total > 0 ? (float)std::min(1.0, (double)at / (double)_total)
                          : -1.0f;
    }
    std::string line(int64_t at) const {
        return fmt(*_what, {(long long)at, (long long)_total, _name});
    }

    RunProgress* _prog;
    const spirula::i18n::Msg* _what;
    int64_t _total = 0, _base = 0;
    std::string _name;
    Clock::time_point _last;
};

// A kept-frame plan as a strip: the local rate at each slice of the capture,
// against the fastest. Read off the gaps rather than counted per slice, so a
// plan of forty frames is a curve and not forty ticks.
std::vector<float> spacing_bars(const std::vector<int64_t>& plan, int64_t frames) {
    // Sliced exactly as the measured curve is, since the panel draws the two
    // against one another: a strip of its own width would end short of it.
    if (plan.size() < 2 || frames <= 0) return {};
    std::vector<float> bars((size_t)kScanSlices, 0.0f);
    size_t k = 0;
    for (int b = 0; b < kScanSlices; b++) {
        const int64_t at = (int64_t)(((double)b + 0.5) * frames / kScanSlices);
        while (k + 2 < plan.size() && plan[k + 1] < at) k++;
        bars[(size_t)b] = 1.0f / (float)std::max<int64_t>(1, plan[k + 1] - plan[k]);
    }
    const float top = *std::max_element(bars.begin(), bars.end());
    if (top > 0.0f)
        for (float& v : bars) v /= top;
    return bars;
}

// Counts span the whole step. Only the rate caption and log are throttled.
class RateLimitedProgress {
public:
    using Clock = std::chrono::steady_clock;

    RateLimitedProgress(RunProgress* prog, Stage stage,
                        const spirula::i18n::Msg& noun, StageTally& tally)
        : _prog(prog), _stage(stage), _noun(&noun), _tally(&tally),
          _base(tally.done), _start(Clock::now()), _last(_start) {}

    // `at`, when given, is where the bar stands in this segment, which a
    // planned video's count of frames written is not (WritePace).
    void update(int64_t in_segment, bool force = false, int64_t at = -1) {
        const auto now = Clock::now();
        _tally->done = std::max(_tally->done, _base + in_segment);
        const int64_t done = _tally->done;
        const int64_t total = _tally->total;
        _prog->count(_stage, std::min(total, at >= 0 ? _base + at : done), total);
        const double since =
            std::chrono::duration<double>(now - _last).count();
        if (!force && (done == _reported || since < 2.0)) return;
        _reported = done;
        _last = now;
        // Anchor throughput after the first report to exclude setup costs.
        if (_anchor_done < 0) {
            _anchor_done = done;
            _start = now;
        }
        const double elapsed = std::chrono::duration<double>(now - _start).count();
        const int64_t measured = done - _anchor_done;
        const std::string noun = _noun->get();
        if (measured <= 0 || elapsed <= 0.5) {
            say(total > 0 ? fmt(lmsg::prog_count_total, {noun, done, total})
                           : fmt(lmsg::prog_count, {noun, done}));
            return;
        }
        const double per = elapsed / (double)measured;
        const std::string rate =
            per >= 0.5 ? fmt(lmsg::rate_each, {round_to(per, 1)})
                       : fmt(lmsg::rate_per_second, {round_to(1.0 / per, 0)});
        say(total > 0 ? fmt(lmsg::prog_count_total_rate, {noun, done, total, rate})
                      : fmt(lmsg::prog_count_rate, {noun, done, rate}));
    }

private:
    void say(const std::string& s) {
        _prog->detail(_stage, s);
        _prog->note(_stage, s, /*detail=*/true);
    }

    RunProgress* _prog;
    Stage _stage;
    const spirula::i18n::Msg* _noun;
    StageTally* _tally;
    int64_t     _base = 0;           // the tally when this input started
    int64_t     _reported = -1;
    int64_t     _anchor_done = -1;   // count at the first report; see update()
    Clock::time_point _start, _last;
};

// How far a planned video's writing is, as a share of its time. It reads every
// frame and writes those the plan keeps, bunched where the camera moved, so
// it costs reads plus writes, at a ratio fitted as it goes.
class WritePace {
public:
    using Clock = std::chrono::steady_clock;

    WritePace(double reads, double writes) : _reads(reads), _writes(writes), _last(Clock::now()) {}

    double share(int64_t read, int64_t written) {
        // A count that starts over is the next pass over the clip.
        if (read < _read) _read_base += (double)_read;
        if (written < _written) _written_base += (double)_written;
        const double dr = std::max<int64_t>(0, read - _read), dw = std::max<int64_t>(0, written - _written);
        _read = read;
        _written = written;
        const auto now = Clock::now();
        if (dr + dw > 0) {
            const double dt = std::chrono::duration<double>(now - _last).count();
            _last = now;
            // Fit dt = a * dr + b * dw over recent stretches.
            for (double* s : {&_rr, &_rw, &_ww, &_rt, &_wt}) *s *= kFade;
            _rr += dr * dr, _rw += dr * dw, _ww += dw * dw, _rt += dr * dt, _wt += dw * dt;
            const double det = _rr * _ww - _rw * _rw;
            // Reads and writes moving in step say nothing of their ratio.
            if (det > 0.05 * _rr * _ww) {
                const double a = (_rt * _ww - _wt * _rw) / det, b = (_wt * _rr - _rt * _rw) / det;
                if (a > 0 && b > 0) _ratio = std::min(1e4, b / a);
            }
        }
        const double cost = _reads + _ratio * _writes;
        const double at = cost > 0 ? ((_read_base + (double)read) + _ratio * (_written_base + (double)written)) / cost : 0;
        _shown = std::max(_shown, std::min(1.0, at));
        return _shown;
    }

private:
    static constexpr double kFade = 0.97;   // per report: about the last hundred
    double _reads, _writes;
    double _ratio = 10.0;                   // a write costs this many reads, until fitted
    double _rr = 0, _rw = 0, _ww = 0, _rt = 0, _wt = 0;
    int64_t _read = 0, _written = 0;
    double _read_base = 0, _written_base = 0, _shown = 0;
    Clock::time_point _last;
};

using app::frame_skip;

// How many of a video's frames its clip holds.
int64_t clip_length(const PrepInput& in, double src_fps, int64_t src_frames) {
    if (!in.clipped()) return src_frames;
    return app::clip_frames(in.clip_start, in.clip_end, src_fps).length(src_frames);
}

#ifdef SS_BUILD_SAM
// How many images one kept instant of a video becomes: a view each of a 360
// plan, a lens each of a rig, one of a single camera.
int images_per_instant(const PrepJob& job, const PrepInput& in, int tracks) {
    if (in.pano360.valid()) {
        const size_t views = app::pano360_views(in.pano360, input_pano(job, in)).size();
        if (views > 0) return (int)views;
    }
    if (in.active_lens >= 0) return 1;
    if (cut_lenses(in) > 0) return cut_lenses(in);
    return std::max(tracks, 1);
}
#endif

// What a video is expected to yield, for the step's bar. The extraction loop
// stops on the real end of stream either way.
int64_t expected_frames(const PrepJob& job, float fps, double src_fps,
                        int64_t src_frames, int tracks) {
    int64_t expect = src_frames > 0
                         ? (src_frames / frame_skip(fps, src_fps)) * (int64_t)tracks
                         : 0;
    if (job.max_frames > 0 &&
        (expect == 0 || expect > (int64_t)job.max_frames * tracks))
        expect = (int64_t)job.max_frames * tracks;
    return expect;
}

}  // namespace

bool is_video_path(const std::string& path) {
    if (image_discovery::is_hidden(path)) return false;
    const std::string e = lower_ext(path);
    for (const char* v : kVideoExtensions)
        if (e == v) return true;
    return false;
}

bool is_bag_path(const std::string& path) {
    if (image_discovery::is_hidden(path)) return false;
    std::error_code ec;
    if (fs::is_directory(path, ec)) return spirula::rosbag::Bag::probe(path);
    const std::string e = lower_ext(path);
    return e == ".bag" || e == ".mcap" || e == ".db3";
}

int64_t click_seed_id(const MaskClick& c, const std::vector<std::string>& cameras,
                      const std::vector<int64_t>& ids, const std::vector<int64_t>& numbers,
                      ClickMatch match) {
    if (match == ClickMatch::Id || ids.empty()) return c.frame;
    // Within its OWN camera: the same place through a 360 plan lands in another view.
    std::vector<size_t> mine;
    for (size_t i = 0; i < ids.size(); i++)
        if (i >= cameras.size() || cameras[i] == c.camera) mine.push_back(i);
    // A capture the run split differently from what the panel offered:
    // the whole list beats dropping the prompt on the floor.
    if (mine.empty())
        for (size_t i = 0; i < ids.size(); i++) mine.push_back(i);
    if (match == ClickMatch::Position) {
        const double at = std::min(1.0, std::max(0.0, (double)c.position)) * (double)(mine.size() - 1);
        return ids[mine[(size_t)std::llround(at)]];
    }
    auto off = [&](size_t i) { return i < numbers.size() ? std::llabs(numbers[i] - c.frame) : INT64_MAX; };
    size_t best = mine[0];
    for (size_t i : mine)
        if (off(i) < off(best)) best = i;
    return ids[best];
}

std::vector<std::string> bag_folders(const PrepInput& in) {
    spirula::rosbag::Choice c;
    std::string error;
    // Without the rig: the folders do not depend on it, and grouping is not cheap.
    if (!in.is_bag || !in.bag_scan ||
        !spirula::rosbag::choose(*in.bag_scan, in.bag.topics, "none", "none", false, c, error))
        return {};
    return c.folders;
}

const spirula::rosbag::TopicScan* bag_folder_topic(const PrepInput& in, const std::string& folder) {
    spirula::rosbag::Choice c;
    std::string error;
    if (!in.is_bag || !in.bag.calibration || !in.bag_scan ||
        !spirula::rosbag::choose(*in.bag_scan, in.bag.topics, "none", "none", false, c, error))
        return nullptr;
    for (size_t k = 0; k < c.folders.size(); k++) {
        const spirula::rosbag::TopicScan& t = in.bag_scan->topics[(size_t)c.topics[k]];
        if ((folder.empty() || c.folders[k] == folder) && t.calib.valid) return &t;
    }
    return nullptr;
}

const spirula::rosbag::TopicScan* bag_camera_topic(const PrepInput& in, const std::string& folder) {
    spirula::rosbag::Choice c;
    std::string error;
    if (!in.is_bag || !in.bag_scan ||
        !spirula::rosbag::choose(*in.bag_scan, in.bag.topics, "none", "none", false, c, error))
        return nullptr;
    for (size_t k = 0; k < c.folders.size(); k++)
        if (c.folders[k] == folder) return &in.bag_scan->topics[(size_t)c.topics[k]];
    return nullptr;
}

// The model topic `folder` ("" the first) states, by CameraInfo or by its name.
static std::string bag_topic_model(const PrepInput& in, const std::string& folder) {
    spirula::rosbag::Choice c;
    std::string error;
    if (!in.is_bag || !in.bag_scan ||
        !spirula::rosbag::choose(*in.bag_scan, in.bag.topics, "none", "none", false, c, error))
        return {};
    for (size_t k = 0; k < c.folders.size(); k++)
        if (folder.empty() || c.folders[k] == folder)
            return spirula::rosbag::topic_lens_model(in.bag_scan->topics[(size_t)c.topics[k]], in.bag.calibration);
    return {};
}

std::string bag_lens_model(const PrepInput& in) { return bag_topic_model(in, ""); }

std::vector<std::string> bag_folder_lenses(const PrepInput& in, const std::string& own) {
    const std::vector<std::string> folders = bag_folders(in);
    std::vector<std::string> out;
    std::string above = own;
    for (size_t k = 0; k < folders.size(); k++) {
        const auto it = k > 0 ? in.bag.models.find(folders[k]) : in.bag.models.end();
        if (it != in.bag.models.end() && !it->second.empty()) above = it->second;
        out.push_back(above);
    }
    return out;
}

std::string bag_folder_lens(const PrepInput& in, const std::string& folder, const std::string& own) {
    const std::vector<std::string> folders = bag_folders(in);
    const std::vector<std::string> lenses = bag_folder_lenses(in, own);
    for (size_t k = 0; k < folders.size(); k++)
        if (folders[k] == folder) return lenses[k];
    return own;
}

void bag_start_lenses(PrepInput& in) {
    const std::vector<std::string> folders = bag_folders(in);
    bool stated = !bag_lens_model(in).empty();
    for (size_t k = 1; k < folders.size(); k++) {
        const std::string m = bag_topic_model(in, folders[k]);
        if (!in.bag.models.count(folders[k]))
            in.bag.models[folders[k]] = !m.empty() ? m : stated ? "opencv" : "";
        stated = stated || !m.empty();
    }
}

void bag_keep_lenses(PrepInput& in, const app::BagSelect& before, const std::string& own) {
    PrepInput was = in;
    was.bag = before;
    const std::vector<std::string> folders = bag_folders(was);
    const std::vector<std::string> lenses = bag_folder_lenses(was, own);
    for (size_t k = 0; k < folders.size(); k++) in.bag.models[folders[k]] = lenses[k];
    bag_start_lenses(in);
}

bool bag_has_rig(const PrepInput& in) {
    spirula::rosbag::Choice c;
    std::string error;
    if (!in.is_bag || !in.bag_scan ||
        !spirula::rosbag::choose(*in.bag_scan, in.bag.topics, "none", "none", false, c, error))
        return false;
    std::map<int, int> members;
    for (int t : c.topics) {
        const int g = in.bag_scan->topics[(size_t)t].sync_group;
        if (g >= 0 && ++members[g] >= 2) return true;
    }
    return false;
}

std::vector<std::vector<std::string>> bag_rigs(const PrepInput& in) {
    spirula::rosbag::Choice c;
    std::string error;
    std::vector<std::vector<std::string>> out;
    if (!in.is_bag || !in.bag.rig || !in.bag_scan ||
        !spirula::rosbag::choose(*in.bag_scan, in.bag.topics, "none", "none", true, c, error))
        return out;
    for (const std::vector<int>& g : c.groups) {
        if (g.size() < 2) continue;
        out.emplace_back();
        for (int t : g)
            out.back().push_back(c.folders[(size_t)(std::find(c.topics.begin(), c.topics.end(), t) - c.topics.begin())]);
    }
    return out;
}

std::string bag_sensor_dir(const std::string& workspace, const PrepInput& in) {
    return (fs::path(workspace) / "sensors" / (in.subdir.empty() ? std::string("images") : in.subdir)).string();
}

bool is_dual_fisheye_path(const std::string& path) {
    const std::string e = lower_ext(path);
    return e == ".insv" || e == ".osv" || e == ".xtv";
}

bool is_pano360_path(const std::string& path) {
    return lower_ext(path) == ".360";
}

app::Pano360Layout input_layout(const app::Pano360Options& job, const PrepInput& in) {
    const app::Pano360Options o = input_pano(job, in);
    if (in.pano360_fit.fisheye.valid() && o.mode == app::Pano360Mode::Off) return {};
    return in.pano360_fit.chosen(o.read, app::sphere_lenses_of(in.active_lens));
}

int input_pano_size(const app::Pano360Options& job, const PrepInput& in) {
    const app::Pano360Options o = input_pano(job, in);
    return o.size > 0 ? o.size : app::pano360_default_size(input_layout(job, in), o);
}

bool is_packed_lens_path(const std::string& path) { return app::packed_lens_path(path); }

bool may_be_360(const std::string& path) {
    return is_pano360_path(path) || is_dual_fisheye_path(path) ||
           (is_packed_lens_path(path) && lower_ext(path) != ".insp") || app::kandao_recording(path);
}

LensCamera lens_camera(const std::string& path) {
    LensCamera out;
#ifdef SS_TOOL_SFM
    const sfm::VideoCamera cam = sfm::video_camera(path);
    if (cam.camera.empty() && cam.serial.empty()) return out;
    out.name = cam.camera + " " + cam.serial;
    const std::vector<sfm::LensCalibration> lenses = sfm::video_lenses(path);
    if (!lenses.empty() && lenses[0].width > 0) out.focal = lenses[0].fx / lenses[0].width;
#else
    (void)path;
#endif
    return out;
}

std::string lens_setup(const PrepInput& in, int width, int height, const LensCamera& cam) {
    if (!is_dual_lens(in)) return {};
    const std::string size =
        std::to_string(std::max(width, 0)) + "x" + std::to_string(std::max(height, 0));
    if (cam.name.empty()) {
        // A folder holds .insp photos, the only packed kind that comes as one.
        return (in.is_video ? lower_ext(in.path) : "/") + " " + size;
    }
    if (!(cam.focal > 0)) return cam.name + " " + size;
    // Crop modes differ by 1% of focal or more (an X5's 5312 of 5376 px).
    char focal[32];
    std::snprintf(focal, sizeof focal, " f%.3f", cam.focal);
    return cam.name + focal;
}

int probe_packed_lenses(const std::string& dir) {
    std::error_code ec;
    for (fs::recursive_directory_iterator it(dir, kWalk, ec), end;
         !ec && it != end; it.increment(ec)) {
        if (image_discovery::skip_ignored(it)) continue;
        if (!it->is_regular_file(ec) || lower_ext(it->path().string()) != ".insp")
            continue;
        int w = 0, h = 0, ch = 0;
        if (!stbi_info(it->path().string().c_str(), &w, &h, &ch)) continue;
        bool exact = false;
        return app::packed_lens_count(w, h, exact);
    }
    return 0;
}

std::optional<app::MaskShape> input_lens_border(const app::Pano360Options& pano, const PrepInput& in) {
    const app::Pano360Options o = input_pano(pano, in);
    if (!in.pano360.valid() || o.mode != app::Pano360Mode::Equirect) return std::nullopt;
    const std::vector<app::Pano360View> views = app::pano360_views(in.pano360, o);
    return views.empty() ? std::nullopt : app::equirect_lens_region(views[0].rot, in.pano360.lenses);
}

void apply_lens_borders(std::vector<PrepInput>& inputs, const app::Pano360Options& pano) {
    for (PrepInput& in : inputs) {
        // A stitch's lens circles lie past its seam: nothing to find.
        if (in.pano360.is_fisheye()) {
            in.stencil.detect_border = false;
            for (auto& [camera, cs] : in.stencil.cameras) cs.detect_border = false;
        }
        if (const std::optional<app::MaskShape> border = input_lens_border(pano, in)) {
            in.stencil.mask.border = *border;
            in.stencil.detect_border = false;
        }
    }
}

std::string first_packed_photo(const std::string& dir) {
    std::error_code ec;
    if (fs::is_regular_file(dir, ec))
        return !image_discovery::is_hidden(dir) && lower_ext(dir) == ".insp" ? dir : std::string();
    std::vector<fs::path> found;
    for (fs::recursive_directory_iterator it(dir, kWalk, ec), end; !ec && it != end; it.increment(ec)) {
        if (image_discovery::skip_ignored(it)) continue;
        if (it->is_regular_file(ec) && lower_ext(it->path().string()) == ".insp") found.push_back(it->path());
    }
    return found.empty() ? std::string() : std::min_element(found.begin(), found.end())->string();
}

app::Pano360Layout packed_photo_stitch(const std::string& photo) {
    app::Pano360Layout out;
#ifdef SS_TOOL_SFM
    int w = 0, h = 0, ch = 0;
    if (!photo.empty() && stbi_info(photo.c_str(), &w, &h, &ch))
        app::pano360_fisheye(sfm::video_lenses(photo), {{w, h}}, out);
#else
    (void)photo;
#endif
    return out;
}

// ---------------------------------------------------------------------------
// The ffmpeg fallback, on its own
// ---------------------------------------------------------------------------

bool ffmpeg_extract_frame(const std::string& ffmpeg_exe, const std::string& video,
                          double seconds, const std::string& out_path,
                          const std::atomic<bool>& cancel,
                          const FfmpegStillOpts& opts) {
    return ffmpeg_extract_frames(ffmpeg_exe, video, seconds, {opts.track}, {out_path},
                                 cancel, opts);
}

bool ffmpeg_extract_frames(const std::string& ffmpeg_exe, const std::string& video,
                           double seconds, const std::vector<int>& tracks,
                           const std::vector<std::string>& out_paths,
                           const std::atomic<bool>& cancel, const FfmpegStillOpts& opts,
                           std::string* said) {
    if (said) said->clear();
    if (!command_exists(ffmpeg_exe) || out_paths.empty() || tracks.size() != out_paths.size())
        return false;
    std::error_code ec;
    for (const std::string& p : out_paths) fs::remove(p, ec);
    char ts[32];
    std::snprintf(ts, sizeof ts, "%.3f", seconds > 0.0 ? seconds : 0.0);
    // -ss before -i: seek first, decode one frame, stop. The other order
    // decodes the whole file up to that point, which on a ten-minute capture
    // is the difference between a preview and a coffee break.
    std::vector<std::string> argv{ffmpeg_exe, "-nostdin", "-y", "-loglevel", "error"};
    // A 360 capture's geometry is the EAC layout, not the display matrix.
    if (!opts.auto_rotate || opts.eac.valid()) argv.push_back("-noautorotate");
    // -copyts, or the sync sample before `seconds` is dropped for a negative time.
    if (opts.keyframe)
        argv.insert(argv.end(), {"-skip_frame", "nokey", "-noaccurate_seek", "-copyts"});
    const size_t time_arg = argv.size() + 1;
    argv.insert(argv.end(), {"-ss", ts, "-i", video});
    if (opts.eac.valid()) {
        argv.insert(argv.end(), {"-filter_complex",
                                 app::pano360_graph(opts.eac, ""), "-map",
                                 std::string("[") + app::pano360_canvas_pad() + "]",
                                 "-frames:v", "1", "-q:v", "2", out_paths[0]});
    } else {
        // One output per track from the one run: a rig's streams share the
        // seek and decode side by side.
        for (size_t i = 0; i < tracks.size(); i++) {
            // One track 0 is ffmpeg's own pick, as it always was here.
            if (tracks.size() > 1 || tracks[i] > 0)
                argv.insert(argv.end(), {"-map", "0:v:" + std::to_string(tracks[i])});
            if (opts.max_side > 0) {
                const std::string side = std::to_string(opts.max_side);
                argv.insert(argv.end(), {"-vf", "scale=w='min(iw," + side + ")':h='min(ih," +
                                                    side + ")':force_original_aspect_ratio=decrease"});
            }
            argv.insert(argv.end(), {"-frames:v", "1", "-q:v", "2", out_paths[i]});
        }
    }
    const size_t outputs = opts.eac.valid() ? 1 : out_paths.size();
    bool ok = false;
    // Past the last frame a track can decode ffmpeg succeeds and writes nothing,
    // and a container may hold a few such frames: step back from the end.
    for (const double back : {0.0, 0.25, 1.0}) {
        if (back > 0.0 && !(seconds > 0.0)) break;
        std::snprintf(ts, sizeof ts, "%.3f", std::max(0.0, seconds - back));
        argv[time_arg] = ts;
        std::string first;
        const int rc = run_process(argv, "", [&first](const std::string& line) {
            if (first.empty()) first = app::ffmpeg_message(line);
        }, cancel);
        ok = rc == 0;
        for (size_t i = 0; i < outputs && ok; i++)
            ok = fs::exists(out_paths[i], ec) && fs::file_size(out_paths[i], ec) > 0;
        if (!ok && said && said->empty()) *said = first;
        if (ok || rc != 0) break;
    }
    if (!ok)
        for (const std::string& p : out_paths) fs::remove(p, ec);
    return ok;
}

int probe_video_tracks(const std::string& ffmpeg_exe, const std::string& path,
                       const std::atomic<bool>& cancel) {
#ifdef SS_HAVE_VIDEO
    {
        std::string err;
        const std::vector<std::pair<int, int>> tracks = app::video_track_sizes(path, err);
        if (!tracks.empty()) return (int)tracks.size();
    }
#endif
    VideoFacts facts;
    if (ffmpeg_probe_video(ffmpeg_exe, path, facts, cancel)) return (int)facts.tracks.size();
    return 0;
}

std::vector<std::string> lens_dirs(const app::Pano360Options& pano, const PrepInput& in) {
    // A bag's topics are its lenses, each in its folder however many there are.
    if (in.is_bag) return bag_folders(in);
    std::vector<std::string> out;
    // One lens of the file keeps its own folder, so what is keyed by it -- the
    // file's lens calibration (sfm/core/LensCalibration.h), a drawn area, a
    // clicked prompt -- still finds it.
    if (in.active_lens >= 0 && !in.pano360.valid())
        return {"cam" + std::to_string(in.active_lens)};
    for (int k = 0; cut_lenses(in) >= 2 && k < cut_lenses(in); k++)
        out.push_back("cam" + std::to_string(k));
    if (!out.empty() || (!in.is_video && !in.pano360.valid())) return out;
    if (in.pano360.valid()) {
        for (const app::Pano360View& v : app::pano360_views(in.pano360, input_pano(pano, in)))
            if (!v.dir.empty()) out.push_back(v.dir);
        if (out.size() < 2) out.clear();
        return out;
    }
    for (int t = 0; in.video_tracks >= 2 && t < in.video_tracks; t++)
        out.push_back("cam" + std::to_string(t));
    return out;
}

std::vector<std::string> stencil_cameras(const PrepJob& job, const PrepInput& in) {
    std::vector<std::string> out;
    for (const SubCamera& sc : in.subcameras) out.push_back(sc.rel);
    if (out.empty() && !in.pano360.valid() && !is_pano360_path(in.path))
        out = lens_dirs(job, in);
    // The other lens of a file cut to one writes nothing, whatever it has drawn
    // (a 360 file's lens is half its sphere: its views stay rows).
    if (in.active_lens >= 0 && !in.pano360.valid()) return out;
    for (const auto& [camera, cs] : in.stencil.cameras)
        if (std::find(out.begin(), out.end(), camera) == out.end()) out.push_back(camera);
    if (out.empty()) out.push_back("");
    return out;
}

std::vector<std::vector<std::string>> input_sequences(const PrepJob& job,
                                                      const PrepInput& in) {
    auto join = [](const std::string& a, const std::string& b) {
        return a.empty() ? b : b.empty() ? a : a + "/" + b;
    };
    std::vector<std::vector<std::string>> out;
    if (!in.sequential) return out;
    if (in.subcameras.empty()) {
        out.emplace_back();
        for (const std::string& lens : lens_dirs(job, in))
            out.back().push_back(join(in.subdir, lens));
        if (out.back().empty()) out.back().push_back(in.subdir);
        return out;
    }
    bool nested = false;
    for (const SubCamera& sc : in.subcameras)
        nested = nested || sc.rel.find('/') != std::string::npos;
    // Only lenses share positions -- a rig's, or the cam0, cam1, ... a file's
    // lenses went to (lens_dirs). Flights numbered from 00000 each must not.
    auto lens_folder = [](const std::string& rel) {
        const std::string leaf = rel.substr(rel.find_last_of('/') + 1);
        return leaf.size() > 3 && leaf.compare(0, 3, "cam") == 0 &&
               leaf.find_first_not_of("0123456789", 3) == std::string::npos;
    };
    std::vector<std::string> keys;
    for (const SubCamera& sc : in.subcameras) {
        const std::string top = nested ? sc.rel.substr(0, sc.rel.find('/')) : std::string();
        const std::string key = sc.rig != kRigNone    ? top + '/' + std::to_string(sc.rig)
                                : lens_folder(sc.rel) ? top + '/'
                                                      : '\n' + sc.rel;
        const size_t at = (size_t)(std::find(keys.begin(), keys.end(), key) - keys.begin());
        if (at == keys.size()) {
            keys.push_back(key);
            out.emplace_back();
        }
        out[at].push_back(join(in.subdir, sc.rel));
    }
    return out;
}

Pano360Probe probe_pano360(const std::string& ffmpeg_exe,
                           const std::string& path,
                           const std::atomic<bool>& cancel,
                           const app::Pano360BuiltinGate& builtin) {
    return app::pano360_probe(path, ffmpeg_exe, builtin, cancel);
}

namespace {

// The last component, without a trailing separator ("a/b/" -> "b").
std::string leaf_name(const fs::path& p) {
    return p.filename().empty() ? p.parent_path().filename().string()
                                : p.filename().string();
}

bool named(const fs::path& p, const char* what) {
    std::string n = leaf_name(p);
    for (auto& c : n) c = (char)std::tolower((unsigned char)c);
    return n == what;
}

// A folder that exists and has at least one image in it, at any depth. Stops at
// the first one: this runs on the UI thread, and the tree can hold thousands.
bool any_image(const fs::path& p) {
    std::error_code ec;
    if (!fs::is_directory(p, ec)) return false;
    for (fs::recursive_directory_iterator it(p, kWalk, ec), end; !ec && it != end;
         it.increment(ec)) {
        if (image_discovery::skip_ignored(it)) continue;
        if (it->is_regular_file(ec) && is_image_file(it->path())) return true;
    }
    return false;
}

}  // namespace

bool folder_has_images(const std::string& dir) { return any_image(dir); }

std::vector<std::string> capture_session_videos(const std::string& path) {
    std::error_code ec;
    if (!fs::is_directory(path, ec)) return {};
    std::vector<std::string> out = sfm::android_session::videos(path);
    if (!out.empty() || any_image(path)) return out;
    // A folder of sessions, as the apps keep them.
    std::vector<fs::path> subs;
    for (fs::directory_iterator it(path, ec), end; !ec && it != end && subs.size() < 256; it.increment(ec))
        if (it->is_directory(ec) && !image_discovery::is_hidden(it->path())) subs.push_back(it->path());
    std::sort(subs.begin(), subs.end());
    for (const fs::path& d : subs) {
        const std::vector<std::string> v = sfm::android_session::videos(d.string());
        out.insert(out.end(), v.begin(), v.end());
    }
    return out;
}

std::string capture_session_of(const std::string& video, size_t* videos) {
    const fs::path p(video), dir = p.parent_path();
    const std::vector<std::string> v = sfm::android_session::videos(dir.string());
    for (const std::string& s : v) {
        if (fs::path(s).filename() != p.filename()) continue;
        if (videos) *videos = v.size();
        return dir.string();
    }
    if (videos) *videos = 0;
    return {};
}

bool folder_has_heif(const std::string& dir) {
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) return false;
    for (fs::recursive_directory_iterator it(dir, kWalk, ec), end; !ec && it != end;
         it.increment(ec)) {
        if (image_discovery::skip_ignored(it)) continue;
        if (it->is_regular_file(ec) && is_heif_path(it->path().string())) return true;
    }
    return false;
}

namespace {

// Recursion for camera_subfolders. Collects the folder itself when it holds an
// image directly, then descends -- one readdir per folder, which is what
// answering both questions at once costs.
void collect_image_folders(const fs::path& dir, const std::string& rel, int depth,
                           std::vector<std::string>& out) {
    if (out.size() >= kMaxCameraFolders) return;
    std::vector<fs::path> sub;
    bool here = false;
    std::error_code ec;
    for (fs::directory_iterator it(dir, kWalk, ec), end; !ec && it != end;
         it.increment(ec)) {
        if (image_discovery::generated_cache(it->path()) || image_discovery::is_hidden(it->path())) continue;
        if (it->is_directory(ec)) {
            if (!is_mask_folder(it->path().string()) &&
                !is_mask_edits_folder(it->path().string()) &&
                !is_feature_mask_folder(it->path().string()))
                sub.push_back(it->path());
        } else if (!here && it->is_regular_file(ec) && is_image_file(it->path())) {
            here = true;
        }
    }
    if (here) out.push_back(rel);
    if (depth >= kMaxCameraFolderDepth) return;
    std::sort(sub.begin(), sub.end());
    for (const fs::path& s : sub)
        collect_image_folders(s, rel.empty() ? s.filename().string()
                                             : rel + "/" + s.filename().string(),
                              depth + 1, out);
}

}  // namespace

std::vector<std::string> camera_subfolders(const std::string& dir) {
    std::vector<std::string> out;
    collect_image_folders(dir, "", 0, out);
    return out;
}

std::vector<CameraGroup> camera_groups(const std::vector<PrepInput>& inputs) {
    std::vector<CameraGroup> out;
    for (size_t i = 0; i < inputs.size(); i++) {
        const PrepInput& in = inputs[i];
        if (in.subcameras.empty()) {
            out.push_back({i, -1, in.subdir});
            continue;
        }
        for (size_t k = 0; k < in.subcameras.size(); k++) {
            const std::string& rel = in.subcameras[k].rel;
            std::string full = in.subdir;
            if (!rel.empty()) full = full.empty() ? rel : full + "/" + rel;
            out.push_back({i, (int)k, full});
        }
    }
    return out;
}

std::vector<std::string> camera_group_models(const std::vector<PrepInput>& inputs,
                                             const std::vector<CameraGroup>& groups,
                                             const std::string& fallback) {
    std::vector<std::string> out;
    out.reserve(groups.size());
    std::string above = fallback;
    for (const CameraGroup& g : groups) {
        const std::string& m = group_model(inputs, g);
        if (!m.empty()) above = m;
        out.push_back(above);
        const PrepInput& in = inputs[g.input];
        if (in.is_bag && g.sub < 0) {
            const std::vector<std::string> bag = bag_folder_lenses(in, above);
            if (!bag.empty()) above = bag.back();
        }
    }
    return out;
}

std::string input_lens(const std::vector<PrepInput>& inputs, size_t at, const std::string& fallback) {
    const std::vector<CameraGroup> groups = camera_groups(inputs);
    const std::vector<std::string> models = camera_group_models(inputs, groups, fallback);
    for (size_t i = 0; i < groups.size(); i++)
        if (groups[i].input == at) return models[i];
    return fallback;
}

void set_camera_group_rig(std::vector<PrepInput>& inputs,
                          const std::vector<CameraGroup>& groups,
                          const CameraGroup& group, int rig) {
    int& current = group_rig(inputs, group);
    if (current == rig) return;
    for (const CameraGroup& row : groups) {
        const int row_rig = group_rig(inputs, row);
        if ((row_rig >= kRigFirstShared || (row_rig == kRigOwn && row.input == group.input)) &&
            (row_rig == current || row_rig == rig))
            group_rig_dual_fisheye(inputs, row) = false;
    }
    group_rig_dual_fisheye(inputs, group) = false;
    current = rig;
}

std::vector<size_t> shared_rig_videos(const std::vector<PrepInput>& inputs,
                                       const PrepJob& settings, int rig_id) {
    if (rig_id < kRigFirstShared) return {};
    struct Part {
        size_t input = 0;
        std::vector<std::string> dirs;
    };
    std::vector<Part> parts;
    for (size_t i = 0; i < inputs.size(); i++) {
        const PrepInput& in = inputs[i];
        std::vector<std::string> dirs;
        if (in.subcameras.empty()) {
            if (in.rig == rig_id) {
                dirs = lens_dirs(settings.pano, in);
                if (dirs.empty()) dirs.push_back("");
            }
        } else {
            for (const SubCamera& sc : in.subcameras)
                if (sc.rig == rig_id) dirs.push_back(sc.rel);
        }
        if (!dirs.empty()) parts.push_back({i, std::move(dirs)});
    }
    // Sequential takes from the same multi-lens file pair frames within each file.
    bool same = parts.size() > 1 && parts[0].dirs.size() > 1;
    for (const Part& p : parts) same = same && p.dirs == parts[0].dirs;
    if (same) return {};

    std::vector<size_t> videos;
    for (const Part& p : parts)
        if (inputs[p.input].is_video && !inputs[p.input].is_bag)
            videos.push_back(p.input);
    if (videos.size() < 2) return {};
    return videos;
}

// `in`'s own choices over what the rows above left in `s`. Only what its mode
// uses: a box the table does not show must not move the rows below it.
static void take_sampling(VideoSampling& s, const PrepInput& in) {
    if (!in.is_video) return;
    if (in.track != 0) s.track = in.track > 0;
    if (s.track) {
        if (in.track_overlap > 0.0f) s.overlap = in.track_overlap;
        return;
    }
    if (in.fps != 0.0f) s.fps = std::max(in.fps, 0.0f);
    if (s.fps > 0.0f && in.motion != kMotionAbove) s.motion = in.motion;
}

static VideoSampling job_sampling(const PrepJob& job) {
    return {job.track_camera, std::max(job.video_fps, 0.0f), job.track_overlap,
            job.adaptive_fps ? job.adaptive_group : kMotionOff};
}

VideoSampling video_sampling(const std::vector<PrepInput>& inputs, const PrepJob& job, size_t at) {
    VideoSampling s = job_sampling(job);
    for (size_t k = 0; k <= at && k < inputs.size(); k++) take_sampling(s, inputs[k]);
    return s;
}

size_t motion_group(const std::vector<PrepInput>& inputs, const PrepJob& job, size_t at) {
    if (at >= inputs.size() || inputs[at].is_bag) return at;
    const VideoSampling mine = video_sampling(inputs, job, at);
    if (!mine.adaptive() || mine.motion < kMotionFirstShared) return at;
    VideoSampling s = job_sampling(job);
    for (size_t k = 0; k < at; k++) {
        take_sampling(s, inputs[k]);
        if (inputs[k].is_video && !inputs[k].is_bag && s.adaptive() && s.motion == mine.motion)
            return k;
    }
    return at;
}

bool tracks_any(const std::vector<PrepInput>& inputs, const PrepJob& job) {
    VideoSampling s = job_sampling(job);
    for (const PrepInput& in : inputs) {
        take_sampling(s, in);
        if (in.is_video && s.track) return true;
    }
    return false;
}

static void store_job_sampling(PrepJob& job, const VideoSampling& s) {
    job.track_camera = s.track;
    if (s.track) {
        job.track_overlap = s.overlap;
        return;
    }
    job.video_fps = s.fps;
    if (!(s.fps > 0.0f)) return;
    job.adaptive_fps = s.motion != kMotionOff;
    if (job.adaptive_fps) job.adaptive_group = s.motion;
}

static void clear_sampling(PrepInput& in) {
    in.track = 0;
    in.fps = in.track_overlap = 0.0f;
    in.motion = kMotionAbove;
}

void set_video_samplings(std::vector<PrepInput>& inputs, PrepJob& job,
                         const std::vector<VideoSampling>& want) {
    bool first = true;
    VideoSampling above;
    for (size_t i = 0; i < inputs.size() && i < want.size(); i++) {
        PrepInput& in = inputs[i];
        if (!in.is_video) continue;
        const VideoSampling& w = want[i];
        if (first) {
            clear_sampling(in);
            store_job_sampling(job, w);
            above = job_sampling(job);
            first = false;
            continue;
        }
        const auto now = [&] {
            VideoSampling s = above;
            take_sampling(s, in);
            return s;
        };
        if (now().track != w.track) in.track = above.track == w.track ? 0 : w.track ? 1 : -1;
        if (w.track) {
            if (now().overlap != w.overlap) in.track_overlap = above.overlap == w.overlap ? 0.0f : w.overlap;
        } else {
            if (now().fps != w.fps)
                in.fps = above.fps == w.fps ? 0.0f : w.fps > 0.0f ? w.fps : kFpsEveryFrame;
            if (w.fps > 0.0f && now().motion != w.motion)
                in.motion = above.motion == w.motion ? kMotionAbove : w.motion;
        }
        above = now();
    }
}

void normalize_video_sampling(std::vector<PrepInput>& inputs, PrepJob& job) {
    if (!(job.video_fps >= 0.0f)) job.video_fps = 2.0f;
    for (PrepInput& in : inputs) {
        if (!in.is_video) continue;
        VideoSampling s = job_sampling(job);
        take_sampling(s, in);
        store_job_sampling(job, s);
        clear_sampling(in);
        return;
    }
}

// Two videos asked for frames the same way, so one's instants can be both's.
static bool same_instants(const VideoSampling& a, const VideoSampling& b) {
    if (a.track || b.track) return a.track == b.track && std::fabs(a.overlap - b.overlap) < 1e-4f;
    return a.every_frame() == b.every_frame() && std::fabs(a.fps - b.fps) < 1e-4f;
}

SharedRigVideoSync shared_rig_video_sync(const std::vector<PrepInput>& inputs,
                                         const PrepJob& settings, int rig_id) {
    SharedRigVideoSync out;
    const auto videos = shared_rig_videos(inputs, settings, rig_id);
    if (videos.empty()) return out;

    const VideoSampling lead = video_sampling(inputs, settings, videos[0]);
    const size_t lead_group = motion_group(inputs, settings, videos[0]);
    for (size_t idx : videos) {
        const VideoSampling v = video_sampling(inputs, settings, idx);
        out.mismatched = out.mismatched || !same_instants(lead, v) ||
                         lead.adaptive() != v.adaptive() ||
                         (v.adaptive() && motion_group(inputs, settings, idx) != lead_group);
        out.per_file_selection = out.per_file_selection || v.track || v.adaptive() ||
                                 (v.at_rate() && settings.sharp_window > 1);
    }
#ifdef SS_BUILD_SAM
    if (out.per_file_selection && settings.sync_tracks) {
        for (const SyncedVideoRig& rig : synced_video_rigs(inputs, settings))
            if (rig.rig_id == rig_id) out.per_file_selection = false;
    }
#endif
    return out;
}

void maybe_default_dual_fisheye(std::vector<PrepInput>& sources,
                                const std::vector<CameraGroup>& groups,
                                const PrepJob& prep, int rig_id) {
    if (rig_id < kRigFirstShared) return;
    std::vector<size_t> rows;
    for (size_t i = 0; i < groups.size(); i++) {
        if (group_rig(sources, groups[i]) != rig_id) continue;
        const PrepInput& in = sources[groups[i].input];
        if (groups[i].sub >= 0 || !in.is_video || in.is_bag || in.video_tracks != 1 ||
            in.active_lens >= 0 || in.pano360.valid() ||
            in.packed_lenses >= 2 || !is_dual_fisheye_path(in.path) ||
            lens_dirs(prep, in).size() > 1)
            return;
        rows.push_back(i);
    }
    if (rows.size() != 2) return;
    for (size_t r : rows) group_rig_dual_fisheye(sources, groups[r]) = true;
}


std::vector<SyncedVideoRig> synced_video_rigs(const std::vector<PrepInput>& inputs,
                                              const PrepJob& settings) {
    std::vector<SyncedVideoRig> out;
    for (int rig_id = kRigFirstShared; rig_id < kRigFirstShared + kRigShared; rig_id++) {
        std::vector<size_t> videos = shared_rig_videos(inputs, settings, rig_id);
        if (std::any_of(videos.begin(), videos.end(),
                        [&](size_t i) { return !inputs[i].subcameras.empty(); }))
            continue;
        if (videos.size() < 2) continue;

        const VideoSampling lead = video_sampling(inputs, settings, videos[0]);
        const bool compatible = std::all_of(videos.begin(), videos.end(), [&](size_t i) {
            return same_instants(lead, video_sampling(inputs, settings, i)) &&
                   std::fabs(inputs[i].clip_start - inputs[videos[0]].clip_start) <= 1e-3;
        });
        if (compatible) out.push_back({rig_id, std::move(videos)});
    }
    return out;
}

#ifdef SS_BUILD_SAM
static bool needs_rig_lead_plan(const PrepJob& job, const PrepInput& lead) {
    const VideoSampling v = video_sampling(job, lead);
    if (v.every_frame()) return false;
    return job.sharp_window > 1 || v.adaptive() || v.track ||
           job.skip_blurry || job.similar_bits > 0 || job.keep_skipped ||
           job.review_frames;
}

static std::vector<int64_t> kept_source_indices(const PrepJob& job, const PrepInput& in,
                                                const std::string& images) {
    std::vector<int64_t> out;
    for (const fs::path& p : own_images(job, in, images, "")) {
        const std::string stem = p.stem().string();
        if (stem.empty()) continue;
        bool digits = true;
        for (char c : stem) digits = digits && std::isdigit((unsigned char)c);
        if (!digits) continue;
        char* end = nullptr;
        const long long idx = std::strtoll(stem.c_str(), &end, 10);
        if (end == stem.c_str() + stem.size() && idx >= 0) out.push_back((int64_t)idx);
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

static bool match_rig_frame_stems(const PrepJob& job, size_t row, const std::string& images,
                                  const std::string& masks, std::vector<std::string>& expected) {
    std::map<fs::path, std::vector<std::string>> cameras;
    for (const fs::path& image : own_images(job, job.inputs[row], images, masks))
        cameras[image.parent_path()].push_back(image.stem().string());
    for (auto& [dir, stems] : cameras) {
        std::sort(stems.begin(), stems.end());
        if (expected.empty()) expected = std::move(stems);
        else if (stems != expected) return false;
    }
    return !cameras.empty();
}

static void merge_synced_rig_motion(const PrepJob& job, const std::vector<size_t>& rows,
                                    std::vector<app::MotionPlanInput>& measured) {
    if (!job.sync_tracks) return;
    for (const SyncedVideoRig& rig : synced_video_rigs(job)) {
        std::vector<size_t> at;
        at.reserve(rig.inputs.size());
        for (size_t in_idx : rig.inputs) {
            const auto it = std::find(rows.begin(), rows.end(), in_idx);
            if (it == rows.end()) {
                at.clear();
                break;
            }
            at.push_back((size_t)(it - rows.begin()));
        }
        if (at.size() < 2) continue;
        const app::MotionPlanInput& ref = measured[at[0]];
        if (ref.cost.empty()) continue;
        bool aligned = true;
        bool match_steps = ref.step.size() == ref.cost.size();
        for (size_t k = 1; k < at.size() && aligned; k++) {
            const app::MotionPlanInput& m = measured[at[k]];
            aligned = m.ends == ref.ends && m.cost.size() == ref.cost.size() &&
                      m.view == ref.view && m.frames == ref.frames &&
                      m.skip == ref.skip && m.window == ref.window &&
                      m.max_frames == ref.max_frames;
            match_steps = match_steps && m.step.size() == ref.cost.size();
        }
        if (!aligned) continue;
        const float inv = 1.0f / (float)at.size();
        app::MotionPlanInput shared = ref;
        for (size_t j = 0; j < shared.cost.size(); j++) {
            float sum = 0.0f, drift = 0.0f;
            for (size_t k : at) {
                sum += measured[k].cost[j];
                if (match_steps) drift += measured[k].step[j].drift;
            }
            shared.cost[j] = sum * inv;
            if (match_steps) shared.step[j].drift = drift * inv;
        }
        for (size_t k : at) measured[k] = shared;
    }
}
#endif

// A camera .xml next to a point-cloud .ply, or a .psx project, which is what
// MetashapeParser probes for.
static bool metashape_export_here(const fs::path& p) {
    std::error_code ec;
    bool has_xml = false, has_ply = false;
    for (fs::directory_iterator it(p, ec), end; !ec && it != end;
         it.increment(ec)) {
        if (!it->is_regular_file(ec) || image_discovery::is_hidden(it->path())) continue;
        std::string e = it->path().extension().string();
        for (auto& c : e) c = (char)std::tolower((unsigned char)c);
        if (e == ".psx") return true;
        has_xml = has_xml || e == ".xml";
        has_ply = has_ply || e == ".ply";
    }
    return has_xml && has_ply;
}

// A COLMAP model written straight into the folder rather than under sparse/,
// the last place ColmapParser looks. points3D is optional, as it is there.
static bool colmap_model_here(const fs::path& p) {
    std::error_code ec;
    for (const char* base : {"cameras", "images"})
        if (!fs::exists(p / (std::string(base) + ".bin"), ec) &&
            !fs::exists(p / (std::string(base) + ".txt"), ec))
            return false;
    return true;
}

// No photograph and no folder to hold one: `sparse/0`, or a model exported on
// its own. A reconstruction to look at, not a dataset to train on.
static bool nothing_beside_model(const fs::path& p) {
    std::error_code ec;
    for (fs::directory_iterator it(p, kWalk, ec), end; !ec && it != end; it.increment(ec)) {
        if (image_discovery::is_hidden(it->path())) continue;
        if (it->is_directory(ec) || is_image_file(it->path())) return false;
    }
    return true;
}

bool folder_looks_like_dataset(const std::string& dir) {
    std::error_code ec;
    const fs::path p(dir);
    if (fs::exists(p / "transforms.json", ec) ||
        fs::is_directory(p / "sparse", ec) || fs::is_directory(p / "colmap", ec))
        return true;
    return (colmap_model_here(p) && !nothing_beside_model(p)) || metashape_export_here(p);
}

// A folder is the run's leftover only if the run would write it. When images/
// or masks/ under the output IS an input, it is the capture.
static bool is_input_folder(const fs::path& dir,
                            const std::vector<PrepInput>& inputs, bool masks) {
    std::error_code ec;
    for (const PrepInput& in : inputs) {
        const std::string& p = masks ? in.mask_dir : in.path;
        if (!p.empty() && fs::equivalent(dir, p, ec)) return true;
    }
    return false;
}

WorkspaceState probe_workspace(const std::string& workspace,
                               const std::vector<PrepInput>& inputs) {
    WorkspaceState st;
    std::error_code ec;
    const fs::path ws(workspace);
    if (workspace.empty() || !fs::is_directory(ws, ec)) return st;
    {
        std::ifstream list(ws / kSkippedListFile);
        std::string head;
        if (std::getline(list, head) && head.rfind("# ", 0) == 0) st.sorted_rule = head.substr(2);
        while (!st.sorted_rule.empty() && st.sorted_rule.back() == '\r') st.sorted_rule.pop_back();
    }

    auto is_input = [&](const fs::path& dir, bool masks) {
        return is_input_folder(dir, inputs, masks);
    };
    auto has_content = [&](const fs::path& p) {
        return fs::is_directory(p, ec) && !fs::is_empty(p, ec) && !owned::only_marker(p);
    };

    st.frames = has_content(ws / "images") && !is_input(ws / "images", false);
    st.masks = has_content(ws / "masks") && !is_input(ws / "masks", true);
    for (const PrepInput& in : inputs)
        st.input_masks = st.input_masks || (!in.mask_dir.empty() && has_content(in.mask_dir));
    st.features = has_content(ws / "features") || fs::exists(ws / "matches.bin", ec) ||
                  fs::exists(ws / "database.db", ec);
    // Stricter than folder_looks_like_dataset, which answers "where should a
    // dropped folder go" and takes an empty sparse/ for a model. An empty one
    // is a directory somebody made, and reconstructing into it is right.
    st.model = has_content(ws / "sparse") || has_content(ws / "colmap") ||
               fs::exists(ws / "transforms.json", ec) ||
               colmap_model_here(ws) || metashape_export_here(ws);
    st.geometry = has_content(ws / "normals") || has_content(ws / "depths");
    st.dense = spirula::dense::artifact_complete(ws.string(), true);
    st.record = fs::exists(ws / kDatasetRecordFile, ec);
    const fs::path resume = ws / sfm::resume::kDir;
    st.extracted = has_content(ws / "features") &&
                   fs::exists(resume / sfm::resume::kExtractSig, ec);
    if (st.extracted) {
        const std::string key = sfm::resume::kSignedImages;
        std::ifstream sig(resume / sfm::resume::kExtractSig);
        for (std::string line; std::getline(sig, line);) {
            if (line.rfind(key, 0) != 0) continue;
            std::string val = line.substr(key.size());
            while (!val.empty() && (val.back() == '\r' || val.back() == '\n')) val.pop_back();
            const fs::path p(val);
            st.extracted_images =
                p.empty() || p.is_absolute() ? val : (ws / p).lexically_normal().string();
        }
    }
    st.matched = fs::exists(ws / "matches.bin", ec) &&
                 fs::exists(resume / sfm::resume::kMatchSig, ec);
    st.matching_part = fs::exists(resume / sfm::resume::kMatchJournal, ec);
    app::lidar::AlignedWith aligned;
    st.aligned = app::lidar::read_aligned_with(workspace, aligned);
    st.aligned_clouds = aligned.clouds;
    st.aligned_bag_settings = aligned.bag_settings;
    st.aligned_kept_frame = aligned.mode == app::lidar::AlignMode::Keep;
    return st;
}

bool prepare_scan_views_output(const fs::path& dir, const fs::path& workspace, bool rebuild,
                               const std::function<void(const std::string&)>& log,
                               std::string& error) {
    return clear_generated(dir, workspace, log, error, rebuild);
}

std::vector<std::string> workspace_artifacts(const std::string& workspace,
                                             const std::vector<PrepInput>& inputs,
                                             bool verify_sources) {
    std::vector<std::string> out;
    std::error_code ec;
    const fs::path ws(workspace);
    if (workspace.empty() || !fs::is_directory(ws, ec)) return out;

    const auto add = [&](const char* name) {
        const fs::path p = ws / name;
        const auto status = fs::symlink_status(p, ec);
        if (fs::is_regular_file(status) || (fs::is_directory(status) && !fs::is_empty(p, ec)))
            out.push_back(p.string());
    };
    const auto add_owned = [&](const char* name, bool is_input) {
        const fs::path p = ws / name;
        if (is_input || !owned::marked(p) || owned::only_marker(p) ||
            (verify_sources && !owned::may_delete(p))) return false;
        out.push_back(p.string());
        return true;
    };
    add_owned("masks", is_input_folder(ws / "masks", inputs, true));
    add_owned("images_skipped", false);
    const bool clearing_images = add_owned("images", is_input_folder(ws / "images", inputs, false));

    const DatasetRecord record = read_dataset_record(workspace);
    if (record.step(Step::Model).complete)
        for (const char* name : {"sparse", "colmap", "database.db"}) add(name);
    const auto& geometry = record.step(Step::Geometry);
    for (const auto& kind : geometry.made) {
        if (kind == "normal") add("normals");
        if (kind == "depth") add("depths");
    }
    if (record.step(Step::Masks).complete) add(kLegacyFeatureMaskDirName);
    for (const char* name : {"features", "matches.bin", "matches.bin.bak",
                             ".spirula-recon", ".spirula-frames"})
        add(name);
    if (record.step(Step::Model).present) add(".progress");
    const fs::path resume = ws / sfm::resume::kDir;
    if (fs::is_directory(fs::symlink_status(resume, ec)))
        for (fs::directory_iterator it(resume, ec), end; !ec && it != end; it.increment(ec)) {
            if (it->path().filename() == sfm::resume::kRunLock) continue;
            out.push_back(resume.string());
            break;
        }
    const fs::path images = ws / "images";
    if (clearing_images || fs::symlink_status(images, ec).type() == fs::file_type::not_found ||
        owned::only_marker(images))
        add(kDatasetRecordFile);
    return out;
}

void clear_workspace_artifacts(const sfm::resume::WorkspaceLock& lock,
                               const std::vector<PrepInput>& inputs,
                               const std::vector<std::string>& shown,
                               const std::function<void(const std::string&)>& log) {
    namespace dmsg = spirula::i18n::msg::dataset;
    const fs::path ws(lock.workspace());
    const auto allowed = workspace_artifacts(lock.workspace(), inputs, false);
    for (const std::string& path : shown) {
        const fs::path target(path);
        const auto name = target.filename();
        std::error_code ec;
        if (std::find(allowed.begin(), allowed.end(), path) == allowed.end() ||
            ((name == "images" || name == "masks" || name == "images_skipped") &&
                !owned::may_delete(target)) ||
            (name == kDatasetRecordFile &&
                fs::symlink_status(ws / "images", ec).type() != fs::file_type::not_found &&
                !owned::only_marker(ws / "images"))) {
            log(fmt(lmsg::folder_kept, {path}));
            continue;
        }
        if (name == sfm::resume::kDir) {
            ec = lock.clear();
        } else {
            ec = remove_tree(target);
        }
        if (ec) log(fmt(dmsg::clear_project_failed, {path, ec.message()}));
    }
}

bool is_mask_folder(const std::string& path) {
    return named(fs::path(path), "masks");
}

bool is_mask_edits_folder(const std::string& path) {
    return named(fs::path(path), gui::mask::kLayerDirName);
}

bool is_feature_mask_folder(const std::string& path) {
    return named(fs::path(path), kLegacyFeatureMaskDirName);
}

void resolve_photo_folder(const std::string& picked, std::string& images,
                          std::string& masks) {
    std::error_code ec;
    const fs::path p = fs::absolute(picked, ec);
    images = p.string();
    masks.clear();
    // A dataset folder: index images/, not the folder holding it (which also
    // holds the masks, the point cloud, and whatever else was left there).
    // This is the same probe `spirula sfm auto` prints as "<dir> contains
    // images/, using <dir>/images as the image directory".
    if (any_image(p / "images")) images = (p / "images").string();
    // The masks belong beside the images: under the folder that holds them, or
    // -- when the folder IS the images/ of a dataset -- next to it.
    std::vector<fs::path> candidates{fs::path(images) / "masks"};
    if (named(images, "images"))
        candidates.push_back(fs::path(images).parent_path() / "masks");
    for (const fs::path& cand : candidates) {
        if (fs::is_directory(cand, ec) && any_image(cand)) {
            masks = cand.string();
            break;
        }
    }
}

std::string planned_image_dir(const std::vector<PrepInput>& inputs,
                              const std::string& workspace, PhotoImport mode) {
    std::error_code ec;
    if (reads_photos_in_place(inputs, mode))
        return fs::absolute(inputs[0].path, ec).string();
    return workspace.empty() ? std::string()
                             : (fs::path(workspace) / "images").string();
}

const Backends& backends() {
    static const Backends probed = [] {
        Backends b;
#ifdef SS_HAVE_VIDEO
        b.builtin_video = true;
#else
        b.video_reason = "built without the video decoder "
                         "(-DSS_ENABLE_PATENTED=OFF)";
        b.video_note = "frames are extracted with FFmpeg";
#endif
#ifdef SS_BUILD_SAM
        b.builtin_masking = true;
#else
        b.masking_reason = "built without the segmentation module "
                           "(-DSS_BUILD_SAM=OFF)";
#endif
#if defined(SS_BUILD_SAM) && defined(SS_TOOL_SFM)
        b.builtin_tracking = true;
#else
        b.tracking_reason = "built without the reconstruction or segmentation module "
                            "(-DSS_BUILD_SFM=OFF or -DSS_BUILD_SAM=OFF)";
#endif
        return b;
    }();
    return probed;
}

// The decoder's own capability answer for THIS device; empty means yes. It
// creates the inference context, so it is only asked after a job's device
// request is frozen, at that job's first extraction.
static const std::string& native_decode_reason() {
#ifdef SS_HAVE_VIDEO
    static const std::string reason = app::video_decode_availability();
    return reason;
#else
    return backends().video_reason;
#endif
}

int DatasetPrep::count_images(const std::string& dir, const std::string& skip) {
    return (int)walk_images(dir, skip).size();
}

// A file under the name the identity records and the path it is read from,
// which a Move transfer can have changed.
struct SourceFile {
    fs::path name, at;
    // The original's, taken before a copy to another drive dated the copy now.
    std::optional<SourceStamp> copied;
};

struct SourceFiles {
    std::string fixed;  // the identity itself when no file is read
    fs::path root;
    std::vector<SourceFile> files;
};

static bool list_frame_sources(const PrepJob& job, const PrepInput& in, SourceFiles& out,
                               const std::vector<SourceFile>* transferred = nullptr,
                               const std::atomic<bool>* cancel = nullptr) {
    std::error_code ec;
    out.root = fs::absolute(in.path, ec).lexically_normal();
    if (ec) return false;
    if (!in.is_video &&
        (reads_photos_in_place(job.inputs, job.photo_import) ||
         fs::equivalent(out.root, fs::path(job.workspace) / "images", ec))) {
        out.fixed = "in-dataset";
        return true;
    }
    ec.clear();
    if (transferred) out.files = *transferred;
    else if (in.is_bag) {
        std::vector<std::string> files;
        std::string error;
        if (!spirula::rosbag::Bag::source_files(out.root.string(), files, error)) return false;
        for (const std::string& file : files) out.files.push_back({file, file, {}});
    } else if (in.is_video) out.files.push_back({out.root, out.root, {}});
    else {
        const fs::path workspace = fs::absolute(job.workspace, ec).lexically_normal();
        if (ec) return false;
        std::vector<fs::path> found;
        for (fs::recursive_directory_iterator it(out.root, fs::directory_options::follow_directory_symlink, ec),
             end; !ec && it != end; it.increment(ec)) {
            if (cancel && cancel->load()) return false;
            if (image_discovery::skip_ignored(it)) continue;
            if (it->is_directory(ec) && it->path().lexically_normal() == workspace) {
                it.disable_recursion_pending();
                continue;
            }
            if (it->is_regular_file(ec) && is_image_file(it->path())) found.push_back(it->path());
        }
        if (ec || found.empty()) return false;
        std::sort(found.begin(), found.end());
        for (const fs::path& file : found) out.files.push_back({file, file, {}});
    }
    const std::string lut = input_lut(job, in);
    if (in.is_video && !lut.empty() && !app::is_builtin_lut(lut)) out.files.push_back({lut, lut, {}});
    return true;
}

// Names, sizes and modification times, not bytes: reading a multi-GB video
// before every run took minutes on a slow drive.
static std::string identify_source(const PrepJob& job, const PrepInput& in,
                                   const std::vector<SourceFile>* transferred = nullptr,
                                   const std::atomic<bool>* cancel = nullptr) {
    SourceFiles src;
    if (!list_frame_sources(job, in, src, transferred, cancel)) return {};
    if (!src.fixed.empty()) return src.fixed;
    spirula::Sha256 identity;
    const auto append = [&](const std::string& value) {
        identity.update(reinterpret_cast<const uint8_t*>(value.data()), value.size());
        const uint8_t zero = 0;
        identity.update(&zero, 1);
    };
    for (const SourceFile& f : src.files) {
        if (cancel && cancel->load()) return {};
        SourceStamp stamp;
        if (f.copied) stamp = *f.copied;
        else if (!stamp_source(f.at, stamp)) return {};
        append(f.name.lexically_relative(src.root).generic_string());
        append(std::to_string(stamp.size));
        append(std::to_string(stamp.time));
    }
    return identity.hex();
}

std::string frame_source_identity(const PrepJob& job, const PrepInput& in,
                                  const std::atomic<bool>* cancel) {
    return identify_source(job, in, nullptr, cancel);
}

bool snapshot_frame_sources(PrepJob& job, std::string& error) {
    std::vector<std::string> identities;
    for (const PrepInput& in : job.inputs) {
        identities.push_back(frame_source_identity(job, in));
        if (identities.back().empty()) {
            error = "Cannot identify frame source: " + in.path;
            return false;
        }
    }
    job.source_identity = std::move(identities);
    return true;
}

// Pixel size from the header alone, no decode. STORED, not displayed: an
// import that does not re-encode leaves the EXIF turn on the file, and the
// focal prior this feeds describes the pixels every reader then sees.
static bool probe_dims(const fs::path& f, int& W, int& H) {
    if (is_heif_path(f.string())) return heif_size(f.string(), W, H);
    if (imagefile::handles(f.string())) {
        imagefile::Info info;
        if (!imagefile::probe(f.string(), info).empty()) return false;
        W = info.width;
        H = info.height;
        return true;
    }
    int c = 0;
    return stbi_info(f.string().c_str(), &W, &H, &c) != 0;
}

bool DatasetPrep::first_image_dims(const std::string& dir, int& W, int& H) {
    for (const fs::path& f : walk_images(dir))
        if (probe_dims(f, W, H)) return true;
    return false;
}

std::vector<DatasetPrep::ImageSize> DatasetPrep::image_sizes(
        const std::string& dir, const std::string& skip) {
    std::vector<ImageSize> out;
    for (const fs::path& f : walk_images(dir, skip)) {
        ImageSize s;
        s.name = under_root(f, dir).generic_string();
        if (!probe_dims(f, s.w, s.h)) s.w = s.h = 0;
        out.push_back(std::move(s));
    }
    return out;
}

void DatasetPrep::log(const std::string& s, bool detail) {
    _prog->note(s, detail);
}

void DatasetPrep::enter(Stage s, const std::string& text) {
    _prog->enter(s, text);
}

int DatasetPrep::exec(
        const std::vector<std::string>& argv,
        const std::function<void(const std::string&)>& on_line) {
    std::string cmd;
    for (const auto& a : argv) cmd += (cmd.empty() ? "$ " : " ") + a;
    log(cmd);
    return run_process(argv, "", [this, &on_line](const std::string& line) {
        log(line);
        if (on_line) on_line(line);
    }, _cancel);
}

struct FrameSourceInfo {
    double fps = 0.0;
    int64_t frames = 0;
    int tracks = 0;
};

static bool probe_frame_source(const PrepJob& job, const PrepInput& in,
                                FrameSourceInfo& out,
                                const std::atomic<bool>& cancel,
                                std::string& error) {
    std::string probe_error;
    if (in.is_bag) {
        // The first camera written times the frames: what its scan found.
        spirula::rosbag::Choice c;
        if (!in.bag_scan) {
            error = spirula::i18n::format(spirula::i18n::msg::rosbag::gui_not_read, {in.path});
            return false;
        }
        if (!spirula::rosbag::choose(*in.bag_scan, in.bag.topics, "none", "none", false, c, error))
            return false;
        const spirula::rosbag::TopicScan& t = in.bag_scan->topics[(size_t)c.topics[0]];
        out = {t.frame_rate_hz(), (int64_t)t.stamps.size(), (int)c.topics.size()};
        return true;
    }
#ifdef SS_HAVE_VIDEO
    if (!job.force_external_decode) {
        video::VideoProbe probe;
        if (video::probe_video(in.path, probe, probe_error) && probe.tracks > 0) {
            out = {probe.fps, probe.frame_count, probe.tracks};
            return true;
        }
    }
#endif
    VideoFacts facts;
    if (ffmpeg_probe_video(job.ffmpeg_exe, in.path, facts, cancel) &&
        !facts.tracks.empty()) {
        out = {facts.fps, facts.frames, (int)facts.tracks.size()};
        return true;
    }
    if (!cancel.load())
        error = app::ffmpeg_failure_text(job.ffmpeg_exe, facts.error,
                                         app::FfmpegPathAt::Settings, cancel, probe_error);
    if (cancel.load()) error = lmsg::err_cancelled.get();
    else if (error.empty()) error = probe_error.empty() ? "no video track" : probe_error;
    return false;
}

static bool same_path(const std::string& a, const std::string& b) {
    std::error_code ec;
    return fs::absolute(a, ec).lexically_normal() == fs::absolute(b, ec).lexically_normal();
}

static const PrepCapture* recorded_capture(const PrepJob& job, const PrepInput& in) {
    for (const PrepCapture& capture : job.recorded_captures)
        if (capture.subdir == in.subdir && same_path(capture.path, in.path))
            return &capture;
    return nullptr;
}

static bool check_shared_rig_timing(const PrepJob& job, const std::vector<bool>& kept_frames,
                                    const std::atomic<bool>& cancel,
                                    std::string& error) {
    for (int letter = 0; letter < kRigShared; ++letter) {
        const auto videos = shared_rig_videos(job.inputs, job, kRigFirstShared + letter);
        double rate = 0.0, offset = 0.0;
        for (size_t i : videos) {
            const PrepInput& in = job.inputs[i];
            PrepCapture capture = video_capture(job, in, kStreamingFrameExtraction);
            if (kept_frames[i]) {
                if (const PrepCapture* saved = recorded_capture(job, in))
                    capture = *saved;
            }
            double fps = capture.fps;
            if (!(fps > 0.0)) {
                FrameSourceInfo source;
                if (!probe_frame_source(job, in, source, cancel, error)) return false;
                fps = source.fps;
            }
            if (!(fps > 0.0) ||
                (rate > 0.0 && (std::fabs(rate - fps) > 1e-4 ||
                                std::fabs(offset - capture.time_offset) > 1e-6))) {
                error = fmt(lmsg::err_rig_video_timing, {rig_letter(letter)});
                return false;
            }
            if (rate == 0.0) {
                rate = fps;
                offset = capture.time_offset;
            }
        }
    }
    return true;
}

int64_t DatasetPrep::estimate_frames(const PrepJob& job, const PrepInput& in,
                                     const std::string& images) {
    // What a resumed run keeps is exactly what is there already.
    if (job.resume && !job.redo_frames) {
        const int64_t have = (int64_t)own_images(job, in, images, "").size();
        if (have > 0) return have;
    }
    if (!in.is_video) {
        int64_t n = (int64_t)walk_images(in.path).size();
        // The masks an input brings move in the same pass (gather_photos).
        if (!in.mask_dir.empty()) n += (int64_t)walk_images(in.mask_dir).size();
        return n;
    }
    // A 360 capture writes one image per view; its two tracks are one frame.
    const int per_frame = in.pano360.valid()
                              ? (int)app::pano360_views(in.pano360, input_pano(job, in)).size()
                          : in.active_lens >= 0 ? 1
                                                : std::max(cut_lenses(in), 0);
#ifdef SS_BUILD_SAM
    if (in.is_bag && in.bag_scan) {
        spirula::rosbag::Choice choice;
        std::string error;
        if (!spirula::rosbag::choose(*in.bag_scan, in.bag.topics, "none", "none", in.bag.rig, choice, error))
            return 0;
        int64_t total = 0;
        for (const auto& group : choice.groups) {
            const auto& lead = in.bag_scan->topics[(size_t)group.front()];
            const double fps = lead.frame_rate_hz();
            total += expected_frames(job, input_fps(job, in), fps,
                                     clip_length(in, fps, (int64_t)lead.stamps.size()), (int)group.size());
        }
        return total;
    }
    FrameSourceInfo source;
    std::string error;
    if (probe_frame_source(job, in, source, _cancel, error)) {
        const double src_fps = source.fps > 1.0 ? source.fps : 30.0;
        return expected_frames(job, input_fps(job, in), src_fps,
                               clip_length(in, src_fps, source.frames),
                               per_frame > 0 ? per_frame : source.tracks);
    }
    return 0;
#else
    VideoFacts facts;
    if (ffmpeg_probe_video(job.ffmpeg_exe, in.path, facts, _cancel) &&
        facts.fps > 1.0)
        return expected_frames(job, input_fps(job, in), facts.fps,
                               clip_length(in, facts.fps, facts.frames),
                               per_frame > 0 ? per_frame
                                             : (is_dual_fisheye_path(in.path) ? 2 : 1));
    return 0;
#endif
}

// ---------------------------------------------------------------------------
// Entry point
// ---------------------------------------------------------------------------

bool DatasetPrep::run(const PrepJob& job_in, PrepResult& out, std::string& error,
                      const RefreshFn& refresh_masks, const DoneFn& done,
                      const RefreshFn& review_frames) {
    PrepJob job = job_in;
#ifdef SS_BUILD_SAM
    // Hand the GPU back on any exit: a ~2 GB SAM 3 pool would outlive the run.
    // Safe: stop_inference_users() freed every other Session before launch --
    // both previews' and the mask editor's -- and the editor refuses during a run.
    struct ReleaseDevice {
        ~ReleaseDevice() { nn::shutdown(); }
    } release_device;
#endif
    const fs::path ws = job.workspace;
    std::error_code ec;
    if (job.inputs.empty()) {
        error = lmsg::err_nothing_to_prepare.get();
        return false;
    }
    // Asked of the disk rather than trusted: a folder that gained a HEIC since
    // it was added would otherwise be read in place.
    for (PrepInput& in : job.inputs)
        if (!in.is_video) in.heif = folder_has_heif(in.path);
    if (job.source_identity.empty() && !snapshot_frame_sources(job, error)) return false;
    std::vector<bool> kept_frames(job.inputs.size(), false);
    if (job.resume && !job.redo_frames) {
        const DatasetRecord record = read_dataset_record(job.workspace);
        const StepRecord& frames = record.step(Step::Frames);
        for (size_t i = 0; i < job.inputs.size(); ++i) {
            const PrepInput& in = job.inputs[i];
            if (!in.is_video ||
                own_images(job, in, under((ws / "images").string(), in.subdir).string(), "")
                    .empty())
                continue;
            kept_frames[i] = true;
            const std::string scope = in.subdir.empty() ? "." : in.subdir;
            const bool identified = std::any_of(frames.fields.begin(), frames.fields.end(),
                [&](const StepField& field) {
                    return field.key == "source_inventory" && field.scope == scope &&
                           i < job.source_identity.size() && field.value == job.source_identity[i];
                });
            if (!frames.complete || !identified) {
                error = "Existing frames have no matching completed source identity; extract frames again.";
                return false;
            }
        }
    }
    if (!check_shared_rig_timing(job, kept_frames, _cancel, error)) return false;
    fs::create_directories(ws, ec);

    // Software decoding still shares GPU frame selection with native decoding.
#ifdef SS_BUILD_SAM
    bool wants_frame_device = false;
    for (const PrepInput& in : job.inputs)
        if (in.is_video || (in.heif && !job.force_external_decode)) {
            wants_frame_device = true;
            break;
        }
    if (wants_frame_device && !sam::freeze_device(job.device, error))
        return false;
    const auto synced_rigs = job.sync_tracks ? synced_video_rigs(job) : std::vector<SyncedVideoRig>{};
#endif

    out.frames_rebuilt = job.redo_frames;

    // Where each input's images and masks ended up, so the masking pass below
    // can run per input (see generate_masks) instead of over one flat tree.
    struct Prepared {
        std::string images, masks;      // absolute
        // This input's masks already exist: brought along by the input, taken
        // from its alpha channel, or kept by a resumed run.
        bool have_masks = false;
        // Segmentation already intersected this input's stencil into them.
        bool stencil_folded = false;
        // The tree the stencil or sky pass folds in, when it is not `masks`
        // itself: the masks the photos arrived with, which stay as they are.
        std::string merge_from;
    };
    std::vector<Prepared> per(job.inputs.size());
    // A masks/ nested under the images is not a folder of views (see
    // count_images); only the in-place case can have one, since everything else
    // writes into the dataset's own images/.
    std::string skip_dir;
    // Is the dataset's own masks/ this run's, rather than an earlier one's? A
    // stale masks/ from a previous run with masking on must not be picked up by
    // a run that turned it off -- that is what --no-masks exists to say.
    bool want_masks = job.mask_enable;
    // A subject model (BiRefNet) finds what to mask by itself, and reads no
    // words to find the sky with.
    bool subject = false;
#ifdef SS_BUILD_SAM
    subject = job.mask_enable && sam::is_subject_model(job.mask_model_path);
#endif
    // The sky goes into masks/ as the segment class, so masks an input
    // brought are folded into a copy like a stencil.
    const bool want_features =
        job.mask_enable && !subject && !job.mask_feature_prompt.empty();

    if (reads_photos_in_place(job.inputs, job.photo_import)) {
        // Photos are referenced where they are, not copied: a 40 GB folder of
        // raw captures does not want a second copy, and the parsers accept an
        // absolute image_dir.
        const PrepInput& in = job.inputs[0];
        out.image_dir = fs::absolute(in.path).string();
        out.image_dir_cfg = out.image_dir;
        // A capture handed over already split into cam/, cam0/, cam1/ is
        // several cameras, exactly as a multi-track video is -- and the folders
        // are what says so, since this path copies nothing.
        if (camera_subfolders(out.image_dir).size() > 1)
            out.per_folder_cameras = true;
        per[0].images = out.image_dir;
        if (in.mask_dir.empty()) {
            // Nothing came with them, so anything generated goes in the
            // dataset, next to the reconstruction rather than next to the
            // photos -- a folder we were only asked to read.
            per[0].masks = (ws / "masks").string();
            skip_dir = per[0].masks;
        } else {
            const std::string bundled = fs::absolute(in.mask_dir, ec).string();
            per[0].have_masks = true;
            log(fmt(lmsg::using_bundled_masks, {bundled}), /*detail=*/false);
            if (in.stencil.empty() && !want_features) {
                // Nothing to fold in, so they are read where they lie and keep
                // whichever convention they arrived in.
                per[0].masks = out.mask_dir_cfg = bundled;
                out.mask_dir_flipped = job.flip_found_masks;
            } else {
                // The stencil has to go somewhere, and a masks/ under the
                // images is the one folder every reader already skips -- so
                // when theirs is there, the combination replaces it.
                per[0].merge_from = bundled;
                const bool under_images =
                    inside(fs::path(bundled), fs::path(out.image_dir));
                per[0].masks = under_images ? bundled : (ws / "masks").string();
                out.mask_dir_cfg = under_images ? bundled : std::string("masks");
            }
            out.mask_dir = per[0].masks;
            skip_dir = per[0].masks;
        }
    } else {
        out.image_dir = (ws / "images").string();
        out.image_dir_cfg = "images";
        // Every input is measured before any of them is extracted, so the bar
        // covers the whole step from the first frame rather than restarting on
        // each input (StageTally).
        std::vector<int64_t> planned(job.inputs.size(), 0);
        // `planned` is this block's: the hook goes when the block does.
        struct Unhook {
            std::function<void(size_t, int64_t)>& f;
            ~Unhook() { f = nullptr; }
        } unhook{_replan};
        _replan = [&](size_t row, int64_t images) {
            if (row >= planned.size() || images <= 0) return;
            _frames_tally.replan(planned[row], images);
            planned[row] = images;
        };
        for (size_t i = 0; i < job.inputs.size(); i++) {
            const PrepInput& in = job.inputs[i];
            Prepared& p = per[i];
            p.images = under(out.image_dir, in.subdir).string();
            p.masks = under((ws / "masks").string(), in.subdir).string();
            // Folded in from where they lie, not from the copies gathered next
            // to the images: a second run would otherwise fold the fold.
            if (!in.mask_dir.empty() &&
                (!in.stencil.empty() || job.flip_found_masks || want_features))
                p.merge_from = fs::absolute(in.mask_dir, ec).string();
            // Several inputs share one image tree only by living in their own
            // folders, and a folder is what makes them separate cameras.
            if (!in.subdir.empty()) out.per_folder_cameras = true;
            planned[i] = estimate_frames(job, in, p.images);
            _frames_tally.plan(planned[i]);
        }
        _plans.assign(job.inputs.size(), std::vector<int64_t>());
        _planned.assign(job.inputs.size(), false);
        _exact_plans.assign(job.inputs.size(), false);
        _synced_rig_member.assign(job.inputs.size(), false);
#ifdef SS_BUILD_SAM
        std::vector<int> rig_lead_of(job.inputs.size(), -1);
        std::vector<std::vector<size_t>> rig_followers_of(job.inputs.size());
        for (const SyncedVideoRig& rig : synced_rigs) {
            const size_t lead = rig.inputs[0];
            const bool lead_kept =
                job.resume && !job.redo_frames &&
                !own_images(job, job.inputs[lead], per[lead].images, per[lead].masks).empty();
            const bool need_sync = needs_rig_lead_plan(job, job.inputs[lead]);
            for (size_t row : rig.inputs) _synced_rig_member[row] = true;
            for (size_t m = 1; m < rig.inputs.size(); m++) {
                const size_t f = rig.inputs[m];
                if (need_sync || lead_kept) {
                    rig_lead_of[f] = (int)lead;
                    rig_followers_of[lead].push_back(f);
                }
                if (need_sync && (lead_kept || motion_group(job.inputs, job, f) !=
                                                   motion_group(job.inputs, job, lead)))
                    _planned[f] = true;
            }
        }
#endif
        // The panel that watches the measuring pass wants the whole list, so
        // a folder of photographs among the clips is a row that says so rather
        // than a gap. A video's length arrives with its first measured step.
        std::vector<ScanRow> scan_rows(job.inputs.size());
        bool measures = false;
        for (size_t i = 0; i < job.inputs.size(); i++) {
            const PrepInput& in = job.inputs[i];
            ScanRow& r = scan_rows[i];
            r.name = leaf_name(in.path);
            r.video = in.is_video;
            r.shown = !in.is_video || video_sampling(job, in).adaptive();
            if (!in.is_video) r.frames = planned[i];
            measures = measures || (in.is_video && r.shown);
        }
        if (measures) _prog->scan_reset(std::move(scan_rows));
        if (_films.picks && (job.make_frames || job.sort_frames)) {
            std::vector<std::string> names;
            for (const PrepInput& in : job.inputs) names.push_back(leaf_name(in.path));
            _films.picks->reset(std::move(names));
        }
        _left_out.clear();
        _unbuilt.clear();
        _sorted = false;
        _streamed.assign(job.inputs.size(), false);
        _split_later = job.make_frames && _films.picks &&
                       ((job.review_frames && review_frames) || job.skip_blurry);
#ifdef SS_BUILD_SAM
        for (size_t i = 0; i < job.inputs.size(); ++i)
            if (job.inputs[i].is_video &&
                !(job.resume && !job.redo_frames &&
                  !own_images(job, job.inputs[i], per[i].images, per[i].masks).empty()) &&
                !plan_group(job, i, error))
                return false;
        std::vector<bool> extracted(job.inputs.size(), false);
#endif
        if (job.make_frames) {
            for (int letter = 0; letter < kRigShared; letter++)
                if (shared_rig_video_sync(job.inputs, job, kRigFirstShared + letter).any())
                    log(fmt(lmsg::warn_rig_video_unsynced, {rig_letter(letter)}),
                        /*detail=*/false);
        }
        for (size_t i = 0; i < job.inputs.size(); i++) {
            const PrepInput& in = job.inputs[i];
            Prepared& p = per[i];
#ifdef SS_BUILD_SAM
            // A bag decodes on every core itself: it runs alone.
            if (in.is_video && !in.is_bag && !extracted[i] && i + 1 < job.inputs.size() &&
                job.inputs[i + 1].is_video && !job.inputs[i + 1].is_bag &&
                rig_lead_of[i + 1] != (int)i &&
                spirula::hardware_threads() >= 2 &&
                separate_frame_dirs(per[i].images, per[i + 1].images)) {
                std::mutex progress_mu;
                int64_t written[2] = {}, standing[2] = {};
                StageTally wave_tally = _frames_tally;
                RateLimitedProgress progress(_prog, Stage::Frames, lmsg::noun_frames_written,
                                             wave_tally);
                // Tracked, both clips are read through before a frame of
                // either is written: that pass is the bar until both are done.
                int64_t scanned[2] = {}, clip_frames = 0;
                bool read[2] = {true, true};
                for (size_t k = 0; k < 2; ++k) {
                    const PrepInput& vin = job.inputs[i + k];
                    FrameSourceInfo source;
                    std::string ignored;
                    if (!video_sampling(job, vin).track || !_plans[i + k].empty() ||
                        !probe_frame_source(job, vin, source, _cancel, ignored))
                        continue;
                    read[k] = false;
                    clip_frames += clip_length(vin, source.fps > 1.0 ? source.fps : 30.0, source.frames);
                }
                bool reading = !read[0] || !read[1];
                // Both read under one decoder lock: the second waits for the
                // first to start, so they go in the order they are listed.
                std::condition_variable first_cv;
                bool first_started = read[0] || read[1];
                ScanProgress wave_scan(_prog, clip_frames, lmsg::tracking_camera);
                if (reading) wave_scan.begin(leaf_name(job.inputs[read[0] ? i + 1 : i].path));
                const std::string writing = job.force_external_decode
                                                ? lmsg::stage_extract_ffmpeg.get()
                                                : lmsg::stage_extract_gpu.get();
                // Under progress_mu: clip `k` has been read through.
                auto clip_read = [&](size_t k) {
                    read[k] = true;
                    if (!reading || !read[0] || !read[1]) return;
                    reading = false;
                    enter(Stage::Frames, writing);
                    progress.update(written[0] + written[1], false, standing[0] + standing[1]);
                };
                struct VideoResult {
                    PrepResult output;
                    std::string error;
                    bool ok = false, streamed = false;
                };
                struct ReleaseFirstWaiter {
                    bool first;
                    std::mutex& mutex;
                    std::condition_variable& cv;
                    bool& started;
                    ~ReleaseFirstWaiter() {
                        if (!first) return;
                        const std::lock_guard<std::mutex> lock(mutex);
                        if (!started) {
                            started = true;
                            cv.notify_all();
                        }
                    }
                };
                std::future<VideoResult> pending[2];
                for (size_t k = 0; k < 2; ++k) {
                    const size_t row = i + k;
                    pending[k] = std::async(std::launch::async,
                        [&, row, k, plan = std::move(_plans[row])]() mutable {
                            const ReleaseFirstWaiter release{k == 0, progress_mu, first_cv, first_started};
                            DatasetPrep child(_prog, _films, _cancel);
                            child._plans.resize(job.inputs.size());
                            child._plans[row] = std::move(plan);
                            child._exact_plans = _exact_plans;
                            child._synced_rig_member = _synced_rig_member;
                            child._streamed.assign(job.inputs.size(), false);
                            child._split_later = _split_later;
                            child._frame_threads = (int)spirula::hardware_threads() / 2;
                            child._frames_tally.plan(planned[row]);
                            // The wave's bar and the step's own, which waits.
                            child._replan = [&, k](size_t r, int64_t images) {
                                std::lock_guard<std::mutex> lock(progress_mu);
                                if (r >= planned.size() || images <= 0) return;
                                wave_tally.replan(planned[r], images);
                                _frames_tally.replan(planned[r], images);
                                planned[r] = images;
                                clip_read(k);
                            };
                            child._scan_hook = [&, k](int64_t done) {
                                std::lock_guard<std::mutex> lock(progress_mu);
                                scanned[k] = done;
                                if (k == 0 && !first_started) {
                                    first_started = true;
                                    first_cv.notify_all();
                                }
                                if (!reading) return;
                                wave_scan.rename(leaf_name(job.inputs[row].path));
                                wave_scan.update(scanned[0] + scanned[1], 0);
                            };
                            child._frame_progress = [&, k](int64_t count, int64_t bar) {
                                std::lock_guard<std::mutex> lock(progress_mu);
                                written[k] = count;
                                standing[k] = bar;
                                if (!reading)
                                    progress.update(written[0] + written[1], false, standing[0] + standing[1]);
                            };
                            if (k == 1) {
                                std::unique_lock<std::mutex> lock(progress_mu);
                                first_cv.wait(lock, [&] { return first_started; });
                            }
                            VideoResult result;
                            try {
                                result.ok = child.extract_video(job, job.inputs[row],
                                    per[row].images, result.output, result.error);
                            } catch (const fs::filesystem_error& e) {
                                result.error = e.what();
                            }
                            {
                                // One that kept its frames never read its clip.
                                std::lock_guard<std::mutex> lock(progress_mu);
                                clip_read(k);
                            }
                            result.streamed = child._streamed[row];
                            return result;
                        });
                }
                VideoResult results[2] = {pending[0].get(), pending[1].get()};
                for (size_t k = 0; k < 2; ++k) {
                    if (!results[k].ok) {
                        error = results[k].error;
                        return false;
                    }
                    extracted[i + k] = true;
                    _streamed[i + k] = results[k].streamed;
                    out.per_folder_cameras |= results[k].output.per_folder_cameras;
                    out.lens_folders |= results[k].output.lens_folders;
                    for (auto& capture : results[k].output.captures)
                        out.captures.push_back(std::move(capture));
                }
            }
#endif
            if (in.is_video) {
                const bool keeping =
                    job.resume && !job.redo_frames &&
                    !own_images(job, in, p.images, p.masks).empty();
                if (!keeping && !plan_group(job, i, error))
                    return false;
#ifdef SS_BUILD_SAM
                if (!extracted[i] && !extract_video(job, in, p.images, out, error))
#else
                if (!extract_video(job, in, p.images, out, error))
#endif
                    return false;
            } else if (!gather_photos(job, in, p.images, p.masks, p.have_masks,
                                      error) ||
                       !judge_photos(job, in, p.images, error)) {
                return false;
            }
            if (job.sort_frames && !every_frame(job, in) && !sort_frames(job, in, p.images, error))
                return false;
#ifdef SS_BUILD_SAM
            if (i < rig_followers_of.size() && !rig_followers_of[i].empty()) {
                bool src_idx = false;
                for (const PrepCapture& c : out.captures)
                    if (c.path == in.path && c.subdir == in.subdir && c.source_indices())
                        src_idx = true;
                const std::vector<int64_t> kept =
                    src_idx ? kept_source_indices(job, in, p.images) : std::vector<int64_t>{};
                if (!kept.empty()) {
                    for (size_t f : rig_followers_of[i]) {
                        _plans[f] = kept;
                        _exact_plans[f] = true;
                        const bool f_kept =
                            job.resume && !job.redo_frames &&
                            !own_images(job, job.inputs[f], per[f].images, per[f].masks).empty();
                        if (!f_kept) {
                            const int64_t n =
                                (int64_t)kept.size() *
                                images_per_instant(job, job.inputs[f],
                                                   std::max(1, job.inputs[f].video_tracks));
                            _frames_tally.replan(planned[f], n);
                            planned[f] = n;
                        }
                    }
                }
            }
#endif
            int64_t produced = (int64_t)own_images(job, in, p.images, p.masks).size();
            if (!in.is_video && !in.mask_dir.empty())
                produced += count_images(p.masks);
            _frames_tally.settle(produced, planned[i]);
            // Masks an input brought with it -- or carried in its alpha --
            // are in the dataset now, so they count even when nothing asked
            // for masking.
            if (p.have_masks) want_masks = true;
        }
        // A capture that arrived split into cam/, cam0/, cam1/ keeps those
        // folders on the way in, and they are what make it several cameras --
        // not only a job whose inputs each got one.
        if (camera_subfolders(out.image_dir).size() > 1)
            out.per_folder_cameras = true;
    }

    // The frames are out and nothing is made from them yet: another threshold
    // costs a rename now. Only where every frame has a file to move, or the
    // record would name a rule the disk does not hold.
    const bool picked = (job.make_frames || job.sort_frames) && _films.picks && _films.picks->any();
    bool movable = picked;
    for (size_t i = 0; movable && i < job.inputs.size(); i++)
        movable = _films.picks->picks(i).empty() || _films.picks->movable(i);
    const bool pause = picked && job.review_frames && review_frames && movable;
    if (picked && job.review_frames && review_frames && !movable)
        log(lmsg::review_not_movable.get(), /*detail=*/false);
    // Streaming selection can settle the rule against the whole capture.
    if (picked && !pause && job.skip_blurry) {
        const app::PickRule rule = pick_rule(job);
        int moved = 0;
        for (size_t i = 0; i < job.inputs.size(); i++)
            if (i < _streamed.size() && _streamed[i] && _films.picks->movable(i))
                moved += _films.picks->resort(i, rule);
        if (moved > 0) log(fmt(lmsg::frames_settled, {(long long)moved}), /*detail=*/false);
    }
    if (pause) {
        review_frames(job);
        if (_cancel.load()) {
            error = lmsg::err_cancelled.get();
            return false;
        }
        const app::PickRule rule = pick_rule(job);
        int moved = 0;
        std::vector<std::string>& listed = job.sort_frames ? _left_out : _unbuilt;
        listed.clear();
        for (size_t i = 0; i < job.inputs.size(); i++) {
            moved += _films.picks->resort(i, rule);
            if (job.inputs[i].is_video && !job.sort_frames) continue;
            for (const std::string& rel : _films.picks->left_out(i))
                listed.push_back((fs::path(job.inputs[i].subdir) / rel).generic_string());
        }
        if (moved > 0) log(fmt(lmsg::frames_resorted, {(long long)moved}), /*detail=*/false);
    }
    // Held only so that a frame could come back. Photographs moved in have no
    // other copy, and frames sorted where they lie stay so the rule can be eased.
    if (picked && !job.keep_skipped && !job.sort_frames &&
        job.photo_import != PhotoImport::Move) {
        int gone = 0;
        const fs::path skipped = ws / "images_skipped";
        for (size_t i = 0; i < job.inputs.size(); i++)
            if (owned::may_delete(under(skipped.string(), job.inputs[i].subdir)))
                gone += _films.picks->discard_skipped(i);
        std::error_code left;
        fs::remove(fs::path(job.workspace) / "images_skipped", left);
        if (gone > 0) log(fmt(lmsg::skipped_discarded, {(long long)gone}), /*detail=*/false);
    }

    if (_split_later) {
        _split_later = false;
        for (size_t i = 0; i < job.inputs.size(); i++)
            if (job.inputs[i].is_video &&
                !split_packed_frames(job, job.inputs[i], per[i].images, out, error))
                return false;
    }

#ifdef SS_BUILD_SAM
    for (const SyncedVideoRig& rig : synced_rigs) {
        std::vector<std::string> expected;
        for (size_t row : rig.inputs) {
            if (!match_rig_frame_stems(job, row, per[row].images, per[row].masks, expected)) {
                error = fmt(lmsg::err_rig_frame_sets, {rig_letter(rig.rig_id - kRigFirstShared)});
                return false;
            }
        }
    }
#endif

    // What the rule left out of the photographs, for the run that keeps them.
    if (job.make_frames || job.sort_frames) {
        const fs::path list = ws / kSkippedListFile;
        std::error_code lec;
        const std::string sorted_by = blur_rule_text(job);
        // Photographs left out as the frames were made stay listed: they have
        // no camera to come back to, and gathering would copy them in again.
        if (_sorted) {
            std::ifstream old(list);
            for (std::string line; std::getline(old, line);) {
                while (!line.empty() && line.back() == '\r') line.pop_back();
                if (line.rfind("- ", 0) == 0) _unbuilt.push_back(line.substr(2));
            }
        }
        fs::remove(list, lec);
        if (!_left_out.empty() || !_unbuilt.empty() || (_sorted && !sorted_by.empty())) {
            std::ofstream to(list, std::ios::binary);
            to << "# " << sorted_by << "\n";
            for (const std::string& rel : _unbuilt) to << "- " << rel << "\n";
            for (const std::string& rel : _left_out) to << rel << "\n";
        }
    }

    // Reused frames and lenses split after decoding also need reel entries.
    if (_films.frames) {
        std::vector<FilmFrame> listed;
        for (size_t i = 0; i < per.size(); i++)
            for (const fs::path& f :
                 own_images(job, job.inputs[i], per[i].images, per[i].masks)) {
                const Prepared& p = per[i];
                FilmFrame ff;
                ff.name = under_root(f, p.images).generic_string();
                ff.image_path = f.string();
                listed.push_back(std::move(ff));
            }
        _films.frames->relist(std::move(listed));
    }

    // Only once the images are there, so an interrupted extraction is not
    // recorded as having produced what it was asked for.
    for (size_t i = 0; i < job.inputs.size(); ++i) {
        // Move imports were checked at the ownership transfer, before sorting
        // can relocate their only remaining copies into images_skipped/.
        if (!job.inputs[i].is_video && job.photo_import == PhotoImport::Move) continue;
        if (i >= job.source_identity.size() ||
            frame_source_identity(job, job.inputs[i]) != job.source_identity[i]) {
            error = "Frame source changed during preparation; run frame extraction again.";
            return false;
        }
    }
    if (done) done(Stage::Frames, job);

    out.n_images = count_images(out.image_dir, skip_dir);
    log(fmt(lmsg::found_images, {(long long)out.n_images, out.image_dir}),
        /*detail=*/false);
    if (out.n_images < 3) {
        error = fmt(lmsg::err_too_few_images, {(long long)out.n_images});
        return false;
    }

    // The frames exist now, so what masking is asked to do can still be the
    // answer the user gave while watching them go by.
    if (refresh_masks) refresh_masks(job);
    if (!job.keep_masks) {
        std::vector<std::string> images, masks;
        for (const Prepared& p : per) {
            images.push_back(p.images);
            masks.push_back(p.masks);
        }
        fit_shared_borders(job, images, masks);
    }


    // Masks kept whole skip both passes below and only name their folders.
    const bool segment = job.mask_enable && !job.keep_masks;
    if (job.keep_masks)
        log(fmt(lmsg::resume_keep_masks, {(ws / "masks").string()}), /*detail=*/false);
    std::vector<int64_t> mask_planned(job.inputs.size(), 0);
    if (segment) {
        if (!subject && job.mask_prompt.empty() && job.mask_clicks.empty() &&
            !want_features) {
            error = lmsg::err_mask_no_target.get();
            return false;
        }
        // Half-masking reads as a masking run that worked, so refuse instead:
        // without a text prompt, every input needs clicks of its own.
        if (!subject && job.mask_prompt.empty() && !job.mask_clicks.empty()) {
            std::string unprompted;
            for (size_t i = 0; i < job.inputs.size(); i++) {
                if (per[i].have_masks || !clicks_for(job, job.inputs[i]).empty())
                    continue;
                if (!unprompted.empty()) unprompted += ", ";
                unprompted += job.inputs[i].path;
            }
            if (!unprompted.empty()) {
                error = fmt(lmsg::err_inputs_without_prompt, {unprompted});
                return false;
            }
        }
        for (size_t i = 0; i < job.inputs.size(); i++)
            if (!per[i].have_masks || want_features) {
                mask_planned[i] = (int64_t)own_images(job, job.inputs[i], per[i].images,
                                                      per[i].masks).size();
                _masks_tally.plan(mask_planned[i]);
            }
    }
    // The step's bar covers the stencil pass as well as segmentation, so both
    // are planned before either runs. A stencil the built-in masker folds in
    // is not a pass: planned and dropped afterwards, it doubled the total.
    const bool folds = segment && backends().builtin_masking;
    std::vector<int64_t> stencil_planned(job.inputs.size(), 0);
    for (size_t i = 0; i < job.inputs.size() && !job.keep_masks; i++) {
        if (folds && !per[i].have_masks && !job.inputs[i].stencil.empty())
            continue;
        if (!job.inputs[i].stencil.empty() || !per[i].merge_from.empty()) {
            stencil_planned[i] = (int64_t)own_images(job, job.inputs[i], per[i].images,
                                                         per[i].masks).size();
            _masks_tally.plan(stencil_planned[i]);
        }
    }

    if (job.redo_masks && !job.keep_masks)
        for (size_t i = 0; i < job.inputs.size(); ++i)
            if (job.inputs[i].mask_dir.empty() && !per[i].have_masks &&
                (segment || !job.inputs[i].stencil.empty()) &&
                !clear_generated(per[i].masks, ws, [this](const std::string& line) { log(line); },
                                 error))
                return false;

    if (segment) {
        for (size_t i = 0; i < job.inputs.size(); i++) {
            // Masks the input arrived with, or its alpha, are an answer the user
            // already has and are not segmented over; the feature prompt asks
            // another question, so it still runs.
            if (per[i].have_masks && !want_features) continue;
            if (!generate_masks(job, job.inputs[i], per[i].images, per[i].masks,
                                per[i].merge_from, want_features, !per[i].have_masks,
                                per[i].stencil_folded, error))
                return false;
            _masks_tally.settle(mask_planned[i], mask_planned[i]);
        }
    }

    for (size_t i = 0; i < job.inputs.size(); i++) {
        if (job.inputs[i].stencil.empty() && per[i].merge_from.empty()) continue;
        want_masks = true;
        if (job.keep_masks) continue;
        // Segmentation intersected it as it went, so the pass planned for it
        // is not going to run.
        if (per[i].stencil_folded) {
            _masks_tally.drop(stencil_planned[i]);
            continue;
        }
        if (!apply_stencil(job, job.inputs[i], per[i].images, per[i].masks,
                           per[i].merge_from, error))
            return false;
        _masks_tally.settle(stencil_planned[i], stencil_planned[i]);
    }
    // Masks are whatever ended up in the dataset's own masks/ -- generated
    // here, written by the decoder, or linked in beside gathered photos. The
    // in-place case has already named the folder it reads them from.
    std::error_code mec;
    if (out.mask_dir.empty() && want_masks && fs::is_directory(ws / "masks", mec) &&
        !fs::is_empty(ws / "masks", mec) && !owned::only_marker(ws / "masks")) {
        out.mask_dir = (ws / "masks").string();
        out.mask_dir_cfg = "masks";
    }
    out.masks_segment = want_features && !out.mask_dir.empty();
    // Hand corrections outlive a re-run: whatever wrote masks/ this time, the
    // editor's layers are re-applied over every mask whose bytes changed.
    const fs::path layer_root = ws / gui::mask::kLayerDirName;
    if (fs::exists(layer_root / gui::mask::kIndexFileName, mec)) {
        std::string rerr;
        const int n = gui::mask::recomposite_all(layer_root.string(), rerr);
        // Success and failure are independent: a partial batch, or every frame
        // failing (n == 0 with rerr non-empty), must still say so.
        if (n > 0) log(fmt(mmsg::log_recomposited, {(long long)n}), /*detail=*/false);
        if (!rerr.empty()) log(fmt(mmsg::log_recomposite_failed, {rerr}), /*detail=*/false);
        if (!job.inference_devices.empty() && !rerr.empty()) {
            error = rerr;
            return false;
        }
    }
    if (_films.masks && !out.mask_dir.empty()) {
        std::vector<FilmFrame> listed;
        for (const fs::path& f : walk_images(out.image_dir, out.mask_dir)) {
            const fs::path rel = under_root(f, out.image_dir);
            const fs::path mask_rel = rel.parent_path() / (rel.stem().string() + ".png");
            FilmFrame ff;
            ff.name = rel.generic_string();
            ff.image_path = f.string();
            if (fs::is_regular_file(fs::path(out.mask_dir) / mask_rel, mec))
                ff.mask_path = (fs::path(out.mask_dir) / mask_rel).string();
            if (ff.mask_path.empty()) continue;
            ff.mask_flipped = out.mask_dir_flipped;
            listed.push_back(std::move(ff));
        }
        _films.masks->relist(std::move(listed));
    }
    if (!job.inference_devices.empty() && _cancel.load()) {
        error = lmsg::err_cancelled.get();
        return false;
    }
    if (done) done(Stage::Masks, job);
    return true;
}

// ---------------------------------------------------------------------------
// Video -> frames
// ---------------------------------------------------------------------------

static bool lockstep_extraction(const PrepJob& job, const PrepInput& in, bool streaming) {
    if (in.pano360.valid()) return input_pano(job, in).mode != app::Pano360Mode::Off;
    if (cut_lenses(in) >= 2) return true;
    return streaming && job.sync_tracks;
}

std::string track_file(const std::string& workspace, const std::string& subdir) {
    return (fs::path(workspace) / "tracks" / ((subdir.empty() ? "images" : subdir) + ".track"))
        .string();
}

PrepCapture video_capture(const PrepJob& job, const PrepInput& in, bool source_indices) {
    const double fps = source_indices ? 0.0 : (double)input_fps(job, in) * candidate_group(job, in);
    PrepCapture c{in.subdir, in.path, fps, lockstep_extraction(job, in, source_indices)};
    if (!source_indices && in.clipped()) c.time_offset = in.clip_start;
    return c;
}


bool DatasetPrep::extract_video(const PrepJob& job, const PrepInput& in,
                                const std::string& images, PrepResult& out,
                                std::string& error) {
    if (job.redo_frames &&
        !clear_generated(images, job.workspace, [this](const std::string& line) { log(line); },
                         error))
        return false;
    if (job.resume && !job.redo_frames) {
        const int have = (int)own_images(job, in, images, "").size();
        if (have > 0) {
            log(fmt(lmsg::resume_keep_frames, {(long long)have, images}),
                /*detail=*/false);
            std::error_code ec;
            if (in.active_lens < 0 && fs::is_directory(fs::path(images) / "cam1", ec)) {
                out.per_folder_cameras = true;
                if (!in.pano360.valid()) out.lens_folders = true;
            }
            if (in.is_bag && bag_folders(in).size() > 1) out.per_folder_cameras = out.lens_folders = true;
            const PrepCapture* capture = recorded_capture(job, in);
            if (!capture) {
                error = "Frame timing is not recorded; extract this video's frames again.";
                return false;
            }
            PrepCapture cap = *capture;
            cap.path = in.path;
            out.captures.push_back(cap);
            return split_packed_frames(job, in, images, out, error);
        }
    }

#ifdef SS_BUILD_SAM
    if (!extract_video_streaming(job, in, images, out, error)) return false;
    return split_packed_frames(job, in, images, out, error);
#else
    if (in.is_bag) {
        error = spirula::i18n::msg::rosbag::gui_no_extract.get();
        return false;
    }
    if (video_sampling(job, in).track) {
        error = "this build cannot follow the camera: " + backends().tracking_reason;
        return false;
    }
    const bool ok = in.pano360.valid() && input_pano(job, in).mode != app::Pano360Mode::Off
                        ? extract_360_ffmpeg(job, in, images, out, error)
                        : extract_video_ffmpeg(job, in, images, out, error);
    if (ok) out.captures.push_back(video_capture(job, in, false));
    return ok && split_packed_frames(job, in, images, out, error);
#endif
}

static void record_video_output(const PrepJob& job, const PrepInput& in,
                                const fs::path& root, const fs::path& dir) {
    std::vector<fs::path> sources;
    std::error_code ec;
    if (fs::is_directory(in.path, ec))  // a bag directory: its storage files
        for (fs::recursive_directory_iterator it(in.path, ec), end; !ec && it != end; it.increment(ec))
            if (it->is_regular_file(ec) && is_bag_path(it->path().string()))
                sources.push_back(it->path());
    if (sources.empty()) sources.emplace_back(in.path);
    const std::string lut = input_lut(job, in);
    if (!lut.empty() && !app::is_builtin_lut(lut)) sources.emplace_back(lut);
    owned::add_sources(fs::path(job.workspace) / root, {{dir, std::move(sources)}});
}

#ifdef SS_BUILD_SAM
static bool streaming_job(const PrepJob& job, const PrepInput& in,
                          app::FrameExtractJob& fx, FrameSourceInfo& source,
                          const std::atomic<bool>& cancel, std::string& error) {
    if (!probe_frame_source(job, in, source, cancel, error)) return false;
    const double src_fps = source.fps > 1.0 ? source.fps : 30.0;
    fx.clip_start = in.clip_start;
    fx.clip_end = in.clip_end;
    fx.track = kept_track(in);
    const VideoSampling sampling = video_sampling(job, in);
    const bool every = sampling.every_frame();
    const int window = every ? 1 : std::max(job.sharp_window, 1);
    fx.input = in.path;
    fx.device = job.device;
    fx.decoder = job.force_external_decode ? app::FrameDecoder::Ffmpeg
                                          : app::FrameDecoder::Auto;
    fx.ffmpeg_exe = job.ffmpeg_exe;
    fx.ffmpeg_path_at = app::FfmpegPathAt::Settings;
    fx.skip = frame_skip(sampling.rate(), src_fps);
    fx.max_frames = job.max_frames;
    fx.sync_tracks = job.sync_tracks;
    fx.slam = sampling.track;
    // Tracked, the rate spaces nothing but the untracked stretches, and the
    // sharpness window is its own.
    fx.keep = window > 1 ? (fx.slam || in.is_bag ? window : std::min(window, fx.skip)) : 0;
    fx.slam_overlap = sampling.overlap;
    fx.slam_lens.focal = in.focal_factor;
    const std::string lens = input_lens(job, in);
    fx.slam_lens.fisheye = stated_fisheye(lens);
    fx.slam_lens.equirect = lens == "equirectangular" && !in.pano360.valid();
    fx.slam_lens.exact = in.lens_exact && in.focal_factor > 0;
    fx.slam_lens.factory = in.track_factory;
    if (!(in.focal_factor > 0) && in.track_focal_px > 0) {
        fx.slam_lens.focal_px = in.track_focal_px;
        fx.slam_lens.exact = in.track_focal_exact;
    }
    fx.slam_fallback = fx.skip;
    if (fx.slam) fx.slam_drawn = in.stencil;
    fx.track_lenses = cut_lenses(in);
    fx.track_file = track_file(job.workspace, in.subdir);
    if (in.is_bag) {
        fx.bag = in.bag;
        fx.fps = sampling.rate();
        fx.image_subdir = in.subdir;
        fx.bag.sensor_dir = bag_sensor_dir(job.workspace, in);
        fx.bag.lidar_dir = (fs::path(job.workspace) / "lidar").string();
        // Every camera's model as the reconstruction gets it, for the track of each group.
        fx.bag.models.clear();
        for (const std::string& f : bag_folders(in)) fx.bag.models[f] = bag_folder_lens(in, f, lens);
    }
    fx.adaptive = sampling.adaptive();
    fx.adaptive_range = job.adaptive_range;
    const app::PickRule rule = pick_rule(job);
    fx.blur_reject = every ? 0.0f : rule.max_blur;
    fx.blur_neighbour = rule.neighbour;
    fx.similar_bits = every ? 0 : rule.similar_bits;
    fx.auto_rotate = job.auto_rotate;
    fx.lut = input_lut(job, in);
    fx.quality = 95;
    if (in.pano360.valid()) {
        const std::vector<app::Pano360View> views =
            app::pano360_views(in.pano360, input_pano(job, in));
        if (!views.empty()) {
            fx.eac = in.pano360;
            fx.views = views;
        }
    }
    return true;
}
#endif

// The videos of one motion group, planned together: a brisk clip takes frames
// off one shot from a bench, as far as the two were measured the same way.
// Scanned here so the group is measured before any of it is written.
bool DatasetPrep::plan_group(const PrepJob& job, size_t at, std::string& error) {
#ifndef SS_BUILD_SAM
    (void)job; (void)at; (void)error;
    return true;
#else
    if (_plans.size() != job.inputs.size()) return true;
    // A bag spaces each of its rigs by its own motion (app::extract_bag).
    auto plannable = [&](size_t i) {
        const PrepInput& in = job.inputs[i];
        return in.is_video && !in.is_bag && !_planned[i] && video_sampling(job, in).adaptive();
    };
    if (!plannable(at)) return true;
    const size_t g = motion_group(job.inputs, job, at);
    std::vector<size_t> rows;
    for (size_t i = 0; i < job.inputs.size(); i++)
        if (plannable(i) && motion_group(job.inputs, job, i) == g) rows.push_back(i);

    // Probed first, so the bar covers the group from its first frame instead of
    // restarting at each video of it.
    std::vector<app::FrameExtractJob> jobs(rows.size());
    std::vector<int64_t> lengths(rows.size(), 0);
    int64_t group_frames = 0;
    for (size_t k = 0; k < rows.size(); k++) {
        FrameSourceInfo source;
        if (!streaming_job(job, job.inputs[rows[k]], jobs[k], source, _cancel, error))
            return false;
        lengths[k] = clip_length(job.inputs[rows[k]],
                                 source.fps > 1.0 ? source.fps : 30.0, source.frames);
        group_frames += std::max<int64_t>(0, lengths[k]);
    }

    app::FrameExtractSinks sinks;
    sinks.log = [this](const std::string& l) { log(l); };
    sinks.cancel = &_cancel;
    ScanProgress scan(_prog, group_frames);
    std::mutex scan_mu;
    std::vector<int64_t> scanned(rows.size(), 0);
    int64_t scanned_total = 0;
    std::vector<app::MotionPlanInput> measured(rows.size());
    std::vector<double> fps(rows.size(), 0.0);
    for (size_t k = 0; k < rows.size(); k++) {
        scan.begin(leaf_name(job.inputs[rows[k]].path));
        _prog->scan_open(rows[k]);
    }
    std::atomic<size_t> next{0};
    std::vector<std::string> errors(rows.size());
    const size_t concurrency = std::min(rows.size(),
        (size_t)std::min(2u, std::max(1u, spirula::hardware_threads())));
    std::vector<std::future<void>> scans;
    for (size_t t = 0; t < concurrency; ++t)
        scans.push_back(std::async(std::launch::async, [&] {
            for (;;) {
                const size_t k = next.fetch_add(1);
                if (k >= rows.size()) return;
                auto local = sinks;
                local.scanning = [&, k](int64_t done, int64_t) {
                    std::lock_guard<std::mutex> lock(scan_mu);
                    scanned_total += done - scanned[k];
                    scanned[k] = done;
                    scan.update(scanned_total, group_frames);
                };
                local.measured = [this, row = rows[k]](int64_t at, int64_t of, float c) {
                    _prog->scan_step(row, at, of, c);
                };
                app::FrameExtractStats stats;
                if (!app::scan_motion(jobs[k], local, measured[k], stats, errors[k]))
                    return;
                fps[k] = measured[k].fps;
            }
        }));
    for (auto& pending : scans) pending.get();
    for (const auto& why : errors)
        if (!why.empty()) { error = why; return false; }
    for (size_t k = 0; k < rows.size(); k++) measured[k].rate = input_fps(job, job.inputs[rows[k]]);
    merge_synced_rig_motion(job, rows, measured);
    const std::vector<std::vector<int64_t>> plans =
        app::plan_by_motion(measured, job.adaptive_range);
    for (size_t k = 0; k < rows.size() && k < plans.size(); k++) {
        if (plans[k].empty()) {
            error = lmsg::err_capture_too_short.get();
            return false;
        }
        _plans[rows[k]] = plans[k];
        _planned[rows[k]] = true;
        if (_replan) {
            FrameSourceInfo source;
            std::string ignored;
            const PrepInput& in = job.inputs[rows[k]];
            if (probe_frame_source(job, in, source, _cancel, ignored))
                _replan(rows[k], (int64_t)plans[k].size() * images_per_instant(job, in, source.tracks));
        }
        _prog->scan_kept(rows[k], spacing_bars(plans[k], measured[k].frames),
                         (int64_t)plans[k].size());
        sinks.planned = nullptr;
        app::report_plan(sinks, plans[k], measured[k].frames, fps[k]);
    }
    return true;
#endif
}

#ifdef SS_BUILD_SAM
bool DatasetPrep::extract_video_streaming(const PrepJob& job, const PrepInput& in,
                                          const std::string& images,
                                          PrepResult& out, std::string& error) {
    enter(Stage::Frames, job.force_external_decode ? lmsg::stage_extract_ffmpeg.get()
                                                   : lmsg::stage_extract_gpu.get());
    log(fmt(lmsg::video_input, {in.path}), /*detail=*/false);

    app::FrameExtractJob fx;
    FrameSourceInfo source;
    if (!streaming_job(job, in, fx, source, _cancel, error)) return false;
    fx.image_dir = kept_track(in) >= 0
                       ? (fs::path(images) / lens_dirs(job, in).front()).string()
                       : images;
    if (_frame_threads > 0) fx.threads = std::max(1, _frame_threads - 1);
    const std::vector<app::Pano360View>& views = fx.views;
    if (!views.empty()) out.per_folder_cameras = out.per_folder_cameras || views.size() > 1;
    else if (source.tracks > 1 && in.active_lens < 0)
        out.per_folder_cameras = out.lens_folders = true;
    const size_t row = input_index(job, in);
    const bool synced_member = row < _synced_rig_member.size() && _synced_rig_member[row];
    const bool exact_plan = row < _exact_plans.size() && _exact_plans[row];
    if (row < _plans.size()) fx.plan = _plans[row];
    if (exact_plan) {
        // Replay exact indices from the rig leader without re-scoring or dropping frames.
        fx.keep = 0;
        fx.adaptive = false;
        fx.slam = false;
        fx.max_frames = 0;
        fx.blur_reject = 0.0f;
        fx.similar_bits = 0;
    }
    if (!views.empty())
        log(fmt(lmsg::pano360_plan, {(long long)views.size(), views[0].width,
                                     views[0].height}), /*detail=*/false);

    app::FrameExtractSinks sinks;
    sinks.log = [this](const std::string& l) { log(l); };
    sinks.cancel = &_cancel;
    RateLimitedProgress progress(_prog, Stage::Frames, lmsg::noun_frames_written,
                                 _frames_tally);
    // A plan bunches its frames where the camera moved: the bar goes by time
    // (WritePace), not by frames written, or a minute standing still stalls it.
    int64_t plan_images = 0;
    std::unique_ptr<WritePace> pace;
    const int64_t clip = clip_length(in, source.fps > 1.0 ? source.fps : 30.0, source.frames);
    const int passes = fx.views.empty() && !fx.sync_tracks && !in.is_bag && kept_track(in) < 0 &&
                               cut_lenses(in) < 2 ? std::max(1, source.tracks) : 1;
    sinks.progress = [&](int64_t written, int64_t decoded) {
        int64_t at = -1;
        if (plan_images > 0 && clip > 0) {
            if (!pace) pace = std::make_unique<WritePace>((double)clip * passes, (double)plan_images);
            at = (int64_t)std::llround((double)plan_images * pace->share(decoded, written));
        }
        if (_frame_progress) _frame_progress(written, at >= 0 ? at : written);
        else progress.update(written, false, at);
    };
    // Only where this run reads the clip before writing from it (to measure
    // motion, or to follow the camera): a plan handed in reported its own pass.
    ScanProgress scan(_prog, clip_length(in, source.fps > 1.0 ? source.fps : 30.0,
                                         source.frames),
                      fx.slam ? lmsg::tracking_camera : lmsg::scanning_motion);
    const bool reads_first = (fx.adaptive || fx.slam) && fx.plan.empty();
    if (reads_first && _scan_hook) {
        sinks.scanning = [&](int64_t done, int64_t) { _scan_hook(done); };
    } else if (reads_first) {
        scan.begin(leaf_name(in.path));
        sinks.scanning = [&](int64_t done, int64_t total) {
            scan.update(done, total);
        };
    }
    // A bag's LiDAR is followed first, on the same bar.
    sinks.ranging = [this](int pass, double done) {
        _prog->fraction(Stage::Frames, (float)done);
        namespace ldmsg = spirula::i18n::msg::lidar;
        _prog->detail(Stage::Frames, format(pass == 0   ? ldmsg::slam_progress_follow
                                            : pass == 1 ? ldmsg::slam_progress_cloud
                                                        : ldmsg::slam_progress_start,
                                            {(long long)std::llround(done * 100.0)}));
    };
    std::shared_ptr<app::TrackLiveSet::Pass> pass;
    const bool follows = fx.slam && fx.plan.empty();
    // A bag's LiDAR is shown as it is followed, with or without the camera.
    bool ranged = false;
#ifdef SS_TOOL_SFM
    ranged = in.is_bag && in.bag_scan && in.bag.lidar != "none" &&
             (in.bag.lidar != "auto" || spirula::rosbag::default_lidar(*in.bag_scan) >= 0);
#endif
    if ((follows || ranged) && _films.tracks) {
        std::string file = fx.track_file;
#ifdef SS_TOOL_SFM
        if (!follows)
            file = app::lidar_view_path(
                app::bag_cloud_path(in.path, (fs::path(job.workspace) / "lidar").string(), /*with_frames=*/true));
#endif
        pass = _films.tracks->begin(leaf_name(in.path), (int)row, file);
        sinks.tracking = &pass->live;
    }
    sinks.measured = [this, row](int64_t at, int64_t of, float c) {
        _prog->scan_step(row, at, of, c);
    };
    const int per_instant = images_per_instant(job, in, kept_track(in) >= 0 ? 1 : source.tracks);
    const std::string writing = job.force_external_decode ? lmsg::stage_extract_ffmpeg.get()
                                                          : lmsg::stage_extract_gpu.get();
    sinks.planned = [this, row, per_instant, reads_first, writing, &plan_images](
                        const std::vector<int64_t>& plan, int64_t frames) {
        plan_images = (int64_t)plan.size() * per_instant;
        _prog->scan_kept(row, spacing_bars(plan, frames), (int64_t)plan.size());
        if (_replan) _replan(row, (int64_t)plan.size() * per_instant);
        // The pass over the clip filled the bar once; the frames fill it again.
        if (reads_first && !_scan_hook) enter(Stage::Frames, writing);
    };
    // One track of ordinary video is the case a frame left out has a file of
    // its own to be looked at: a rig or a sphere is several pictures a frame.
    const bool single = views.empty() && source.tracks == 1 && !synced_member;
    const fs::path skipped = under((fs::path(job.workspace) / "images_skipped").string(),
                                   in.subdir);
    if (!clear_generated(skipped, job.workspace, [this](const std::string& line) { log(line); },
                         error))
        return false;
    if (!views.empty()) {
        for (const auto& view : views)
            record_video_output(job, in, "images", under(fx.image_dir, view.dir));
    } else if (in.is_bag) {
        for (const std::string& folder : bag_folders(in))
            record_video_output(job, in, "images", under(fx.image_dir, folder));
    } else if (kept_track(in) < 0 && source.tracks > 1) {
        for (int tr = 0; tr < source.tracks; ++tr)
            record_video_output(job, in, "images", fs::path(images) / ("cam" + std::to_string(tr)));
    } else {
        record_video_output(job, in, "images", fx.image_dir);
    }
    // Written when asked for, or while a review or the closing pass in run()
    // can still bring one back.
    const bool hold = single && (job.keep_skipped || job.review_frames ||
                                 (fx.blur_reject > 0.0f && _films.picks));
    if (hold) {
        record_video_output(job, in, "images_skipped", skipped);
        fx.skipped_dir = skipped.string();
    }
    if (hold && _films.picks) _films.picks->set_dirs(row, images, skipped.string());
    if (row < _streamed.size()) _streamed[row] = hold && fx.blur_reject > 0.0f && _films.picks;
    if (_films.picks && !every_frame(job, in) && !exact_plan)
        sinks.judged = [this, row, single, hold, skipped,
                        images](const app::FramePick& p, const nn::Image& im) {
            std::string path;
            if (single && (hold || p.verdict == app::PickVerdict::Kept)) {
                char name[32];
                std::snprintf(name, sizeof name, "%05lld.jpg", (long long)p.index);
                path = ((p.verdict == app::PickVerdict::Kept ? fs::path(images) : skipped) /
                        name).string();
            }
            const bool rgb = im.channels == 3;
            _films.picks->add(row, p, rgb ? im.data.data() : nullptr, im.width,
                              im.height, std::move(path));
            // One frame fewer to write, or the bar stops short of its end
            // with time still "left" on it.
            if (p.verdict != app::PickVerdict::Kept) _frames_tally.drop(1);
        };
    if (_films.frames) {
        const fs::path root(images);
        sinks.preview = [this, root](const uint8_t* rgb, int w, int h,
                                     const std::string& path) {
            FilmFrame f;
            f.name = under_root(fs::path(path), root).generic_string();
            f.image_path = path;
            const std::string dir = fs::path(path).parent_path().generic_string();
            // Registered whether or not its picture is wanted: the reel's
            // slider covers every frame, and the ones nobody watched go by are
            // read back from disk.
            _films.frames->add(
                f, _films.frames->wants(0.12, dir.empty() ? "." : dir) ? rgb : nullptr,
                w, h);
        };
    }

    app::FrameExtractStats stats;
    if (!app::extract_frames(fx, sinks, stats, error)) return false;
    log(app::format_extract_stats(stats, images, /*masked=*/false));
    if (stats.write_failures > 0) {
        error = fmt(spirula::i18n::msg::data::write_failures, {stats.write_failures});
        return false;
    }
    if (stats.written == 0) {
        error = lmsg::err_no_frames_extracted.get();
        return false;
    }
    PrepCapture capture = video_capture(job, in, true);
    if (!stats.lidar_cloud.empty()) {
        capture.lidar_file = fs::path(stats.lidar_cloud).filename().string();
        capture.lidar_stamp = spirula::size_time_stamp(stats.lidar_cloud);
    }
    out.captures.push_back(std::move(capture));
    return true;
}
#endif

#ifndef SS_BUILD_SAM

// The clip as input options, before `-i`: a seek, then how much to read.
// Stems count from the seek (PrepCapture::time_offset).
static void append_clip_args(std::vector<std::string>& argv, const PrepInput& in) {
    if (!in.clipped()) return;
    char b[32];
    if (in.clip_start > 0.0) {
        std::snprintf(b, sizeof b, "%.6f", in.clip_start);
        argv.insert(argv.end(), {"-ss", b});
    }
    if (in.clip_end > in.clip_start) {
        std::snprintf(b, sizeof b, "%.6f", in.clip_end - in.clip_start);
        argv.insert(argv.end(), {"-t", b});
    }
}

bool DatasetPrep::append_lut_filter(const PrepJob& job, const PrepInput& in,
                                    std::string& chain, std::string& error) {
    const std::string lut = input_lut(job, in);
    if (lut.empty()) return true;
    // ffmpeg's own lut3d reads the file, but its complaint is buried in the
    // child's output; one read here says which file and why.
    std::string file;
    if (!app::cube_lut_cached(lut, error) || !app::cube_lut_file(lut, file, error))
        return false;
    log(fmt(lmsg::video_lut_applied, {app::lut_display_name(lut)}), false);
    chain += (chain.empty() ? "" : ",") + app::ffmpeg_lut3d_filter(file);
    return true;
}

bool DatasetPrep::extract_video_ffmpeg(const PrepJob& job, const PrepInput& in,
                                       const std::string& images,
                                       PrepResult& out, std::string& error) {
    const fs::path ws = job.workspace;
    if (!command_exists(job.ffmpeg_exe)) {
        error = app::ffmpeg_missing_text(job.ffmpeg_exe, app::FfmpegPathAt::Settings);
        return false;
    }
    log(fmt(lmsg::video_input, {in.path}), /*detail=*/false);

    // Multi-track videos (an Insta360 .insv, a DJI .osv): one folder per track,
    // one camera per folder. Counted off the stream table rather than ffprobe's
    // stream list, which calls an attached cover picture a video track.
    VideoFacts facts;
    ffmpeg_probe_video(job.ffmpeg_exe, in.path, facts, _cancel);
    const bool lens_tracks = is_dual_fisheye_path(in.path) && facts.tracks.size() > 1;
    const int kept = kept_track(in);
    size_t streams = 1;
    if (lens_tracks && kept < 0) streams = facts.tracks.size();
    if (streams > 1) out.per_folder_cameras = out.lens_folders = true;
    // A packed frame's lenses are one picture, so only separate tracks drift.
    if (streams > 1 && job.sync_tracks) log(lmsg::sync_needs_builtin.get(), /*detail=*/false);

    const bool every = every_frame(job, in);
    const int window = every ? 1 : std::max(job.sharp_window, 1);
    const int group = candidate_group(job, in);
    const bool fisheye = lens_tracks && facts.tracks[0].first == facts.tracks[0].second;
    const size_t start_tr = kept >= 0 ? (size_t)kept : 0;
    const size_t end_tr = kept >= 0 ? start_tr + 1 : streams;
    for (size_t tr = start_tr; tr < end_tr; tr++) {
        std::string track_path = in.path;
        const bool lens_folder = streams > 1 || kept >= 0;
        const fs::path out_dir = lens_folder
            ? fs::path(images) / ("cam" + std::to_string(tr))
            : fs::path(images);
        if (job.resume && !job.redo_frames &&
            count_images(out_dir.string()) > 0) {
            log(fmt(lmsg::resume_keep_frames_dir, {out_dir.string()}),
                /*detail=*/false);
            continue;
        }
        fs::path skipped = under((ws / "images_skipped").string(), in.subdir);
        if (lens_folder) skipped /= "cam" + std::to_string(tr);
        if (!clear_generated(skipped, ws, [this](const std::string& line) { log(line); }, error))
            return false;
        record_video_output(job, in, "images", out_dir);
        if (lens_folder) {
            enter(Stage::Frames, fmt(lmsg::stage_split_track, {(long long)tr}));
            const fs::path tmp_track =
                ws / ("track_cam" + std::to_string(tr) + ".mp4");
            int rc = exec({job.ffmpeg_exe, "-nostdin", "-y", "-i", in.path,
                           "-map", "0:v:" + std::to_string(tr), "-c", "copy",
                           tmp_track.string()});
            if (rc == kCancelled) { error = lmsg::err_cancelled.get(); return false; }
            if (rc != 0) {
                error = lmsg::err_ffmpeg_split_failed.get();
                return false;
            }
            track_path = tmp_track.string();
        }
        enter(Stage::Frames, window > 1 ? lmsg::stage_extract_candidates.get()
                                       : lmsg::stage_extract_ffmpeg.get());
        RateLimitedProgress progress(_prog, Stage::Frames,
                                     lmsg::noun_frames_written, _frames_tally);
        progress.update(0, /*force=*/true);
        const fs::path cand = ws / "frames_tmp";
        remove_tree(cand);
        std::error_code ec;
        fs::create_directories(cand, ec);
        char rate[64];
        std::snprintf(rate, sizeof rate, "fps=%g", (double)input_fps(job, in) * group);
        std::string vf = every ? std::string() : std::string(rate);
        if (!append_lut_filter(job, in, vf, error)) return false;
        // ffmpeg turns the picture by the container's matrix unless told not
        // to, which is what the built-in decoder's auto_rotate matches.
        std::vector<std::string> argv{job.ffmpeg_exe, "-nostdin", "-y"};
        if (!job.auto_rotate) argv.push_back("-noautorotate");
        append_clip_args(argv, in);
        argv.insert(argv.end(), {"-i", track_path});
        if (every) append_every_frame_args(argv, job.max_frames);
        if (!vf.empty()) argv.insert(argv.end(), {"-vf", vf});
        argv.insert(argv.end(), {"-qscale:v", "2", (cand / "c_%06d.jpg").string()});
        const int max_frames = job.max_frames;
        int rc = exec(argv, [&progress, window, max_frames](const std::string& line) {
            const size_t at = line.find_first_not_of(" \t");
            if (at == std::string::npos || line.compare(at, 6, "frame=") != 0)
                return;
            const char* first = line.c_str() + at + 6;
            char* end = nullptr;
            const long long frame = std::strtoll(first, &end, 10);
            if (end == first || frame < 0) return;
            int64_t projected = (frame + window - 1) / window;
            if (max_frames > 0) projected = std::min<int64_t>(projected, max_frames);
            progress.update(projected);
        });
        if (rc == kCancelled) { error = lmsg::err_cancelled.get(); return false; }
        if (rc != 0) {
            error = lmsg::err_ffmpeg_extract_failed.get();
            return false;
        }

        if (window > 1) enter(Stage::Frames, lmsg::stage_select_sharpest.get());
        fs::create_directories(out_dir, ec);
        FrameSelectOptions so;
        so.group = group;
        // ffmpeg already stopped at the cap, which is where the built-in
        // decoder stops too; spreading the cap would skip frames.
        so.max_frames = every ? 0 : job.max_frames;
        so.adaptive = video_sampling(job, in).adaptive();
        so.range = job.adaptive_range;
        so.window = window;
        const app::PickRule rule = pick_rule(job);
        so.blur_reject = every ? 0.0f : rule.max_blur;
        so.blur_neighbour = rule.neighbour;
        so.similar_bits = every ? 0 : rule.similar_bits;
        if (job.keep_skipped || job.review_frames) {
            record_video_output(job, in, "images_skipped", skipped);
            so.skipped_dir = skipped.string();
        }
        // Each track picks and is ruled on alone here, so the view has the
        // first's and a review cannot move the others' (PickSheet::movable).
        if (_films.picks && !so.skipped_dir.empty() && streams == 1)
            _films.picks->set_dirs(input_index(job, in), out_dir.string(), so.skipped_dir);
        if (_films.picks && !every && tr == 0)
            so.judged = [this, row = input_index(job, in)](
                            const app::FramePick& p, std::vector<uint8_t>&& jpeg,
                            const std::string& path) {
                _films.picks->add(row, p, std::move(jpeg), path);
            };
        if (fisheye) so.view = app::MotionView::Fisheye;
        so.out_fov = fisheye ? 3.4034f : 1.5708f;
        ScanProgress scan(_prog, 0);
        scan.begin(leaf_name(in.path));
        const size_t row = input_index(job, in);
        _prog->scan_open(row);
        so.scanning = [&](int64_t done, int64_t total) { scan.update(done, total); };
        so.measured = [this, row](int64_t at, int64_t of, float c) {
            _prog->scan_step(row, at, of, c);
        };
        so.planned = [this, row](const std::vector<int64_t>& plan, int64_t frames) {
            _prog->scan_kept(row, spacing_bars(plan, frames), (int64_t)plan.size());
        };
        const int kept = select_sharpest_frames(
            cand.string(), out_dir.string(), "", so,
            [this](const std::string& l) { log(l); }, _cancel);
        progress.update(std::max<int64_t>(kept, 0), /*force=*/true);
        remove_tree(cand);
        if (streams > 1) fs::remove(track_path, ec);
        if (kept < 0) {
            error = _cancel.load() ? "cancelled" : "frame selection failed";
            return false;
        }
        log(fmt(lmsg::kept_frames, {(long long)kept, out_dir.string()}),
            /*detail=*/false);
    }
    return true;
}

// ---------------------------------------------------------------------------
// 360 -> views
// ---------------------------------------------------------------------------

namespace {

// The canvas frames selection kept, resampled into the plan's views. One
// thread per view, each with a share of the cores: the resampler threads and
// the JPEG encode does not, so overlapping them is what fills the machine.
bool warp_canvases(const fs::path& from, const fs::path& to,
                   const app::Pano360Layout& layout,
                   const std::vector<app::Pano360View>& views,
                   const std::atomic<bool>& cancel,
                   const std::function<void(int64_t)>& progress,
                   std::string& error) {
    std::error_code ec;
    std::vector<app::Pano360Remap> maps(views.size());
    for (size_t i = 0; i < views.size(); i++) {
        app::pano360_remap(layout, views[i], maps[i]);
        fs::create_directories(to / views[i].dir, ec);
    }
    std::vector<fs::path> files;
    for (const auto& e : fs::directory_iterator(from, ec))
        if (e.is_regular_file(ec)) files.push_back(e.path());
    std::sort(files.begin(), files.end());

    const int cores = std::max(1, (int)spirula::hardware_threads());
    const int per_view = std::max(1, cores / (int)views.size());
    int64_t done = 0;
    for (const fs::path& f : files) {
        if (cancel.load()) { error = lmsg::err_cancelled.get(); return false; }
        int w = 0, h = 0, ch = 0;
        stbi_uc* px = stbi_load(f.string().c_str(), &w, &h, &ch, 3);
        if (!px || w != layout.canvasW() || h != layout.canvasH()) {
            if (px) stbi_image_free(px);
            error = fmt(lmsg::err_360_frame_read, {f.string()});
            return false;
        }
        std::atomic<bool> ok{true};
        std::vector<std::thread> pool;
        pool.reserve(views.size());
        for (size_t i = 0; i < views.size(); i++) {
            pool.emplace_back([&, i] {
                std::vector<uint8_t> out((size_t)maps[i].width * maps[i].height * 3);
                app::pano360_apply(maps[i], px, w, h, per_view, out.data());
                const std::string path =
                    (to / views[i].dir / (f.stem().string() + ".jpg")).string();
                if (!stbi_write_jpg(path.c_str(), maps[i].width, maps[i].height, 3,
                                    out.data(), kPhotoJpegQuality))
                    ok = false;
            });
        }
        for (std::thread& t : pool) t.join();
        stbi_image_free(px);
        if (!ok) {
            error = fmt(lmsg::err_360_frame_write, {(to / f.stem()).string()});
            return false;
        }
        if (progress) progress(++done);
    }
    return true;
}

}  // namespace

bool DatasetPrep::extract_360_ffmpeg(const PrepJob& job, const PrepInput& in,
                                     const std::string& images, PrepResult& out,
                                     std::string& error) {
    if (!command_exists(job.ffmpeg_exe)) {
        error = app::ffmpeg_missing_text(job.ffmpeg_exe, app::FfmpegPathAt::Settings);
        return false;
    }
    const std::vector<app::Pano360View> views =
        app::pano360_views(in.pano360, input_pano(job, in));
    if (views.empty()) {
        error = lmsg::err_ffmpeg_extract_failed.get();
        return false;
    }
    if (views.size() > 1) out.per_folder_cameras = true;
    log(fmt(lmsg::video_input, {in.path}), /*detail=*/false);
    log(fmt(lmsg::pano360_plan, {(long long)views.size(), views[0].width,
                                 views[0].height}), /*detail=*/false);

    const fs::path ws = job.workspace;
    const bool every = every_frame(job, in);
    const int window = every ? 1 : std::max(job.sharp_window, 1);
    const int group = candidate_group(job, in);
    std::error_code ec;

    // ffmpeg decodes both tracks and cuts the overlap strips out; the warp is
    // ours, in both decode paths, because ffmpeg's own EAC sampler insets every
    // face (app/Pano360.h).
    enter(Stage::Frames, window > 1 ? lmsg::stage_extract_candidates.get()
                                    : lmsg::stage_extract_ffmpeg.get());
    const fs::path cand = ws / "frames_tmp";
    remove_tree(cand);
    fs::create_directories(cand, ec);
    char rate[64] = "";
    if (!every)
        std::snprintf(rate, sizeof rate, "fps=%g", (double)input_fps(job, in) * group);
    std::string pre = rate;
    if (!append_lut_filter(job, in, pre, error)) return false;
    const std::string graph = app::pano360_graph(in.pano360, pre);
    // A 360 capture's geometry is the EAC layout, not the display matrix: the
    // built-in path leaves it alone and so must this one.
    std::vector<std::string> argv{job.ffmpeg_exe, "-nostdin", "-y", "-noautorotate"};
    append_clip_args(argv, in);
    const std::vector<std::string> threads = app::ffmpeg_thread_args();
    argv.insert(argv.end(), threads.begin(), threads.end());
    argv.insert(argv.end(), {"-i", in.path, "-filter_complex", graph, "-map",
                             std::string("[") + app::pano360_canvas_pad() + "]"});
    if (every) append_every_frame_args(argv, job.max_frames);
    argv.insert(argv.end(), {"-qscale:v", "2", (cand / "c_%06d.jpg").string()});
    int rc = exec(argv);
    if (rc == kCancelled) { error = lmsg::err_cancelled.get(); return false; }
    if (rc != 0) {
        error = lmsg::err_ffmpeg_extract_failed.get();
        return false;
    }

    // Selection scores the canvas, so a frame is ranked on the whole sphere
    // rather than on whichever view happens to be pointing at texture.
    if (window > 1) enter(Stage::Frames, lmsg::stage_select_sharpest.get());
    const fs::path kept = ws / "canvas_tmp";
    remove_tree(kept);
    fs::create_directories(kept, ec);
    FrameSelectOptions so;
    so.group = group;
    so.max_frames = every ? 0 : job.max_frames;
    so.adaptive = video_sampling(job, in).adaptive();
    so.range = job.adaptive_range;
    so.window = window;
    const app::PickRule rule = pick_rule(job);
    so.blur_reject = every ? 0.0f : rule.max_blur;
    so.blur_neighbour = rule.neighbour;
    so.similar_bits = every ? 0 : rule.similar_bits;
    // No file to look at: what is kept here is a canvas the views are cut from.
    if (_films.picks && !every)
        so.judged = [this, row = input_index(job, in)](
                        const app::FramePick& p, std::vector<uint8_t>&& jpeg,
                        const std::string&) {
            _films.picks->add(row, p, std::move(jpeg), std::string());
        };
    so.view = app::MotionView::Packed360;
    so.eac = in.pano360;
    so.out_fov = app::motion_out_fov(views);
    ScanProgress scan(_prog, 0);
    scan.begin(leaf_name(in.path));
    const size_t row = input_index(job, in);
    _prog->scan_open(row);
    so.scanning = [&](int64_t done, int64_t total) { scan.update(done, total); };
    so.measured = [this, row](int64_t at, int64_t of, float c) {
        _prog->scan_step(row, at, of, c);
    };
    so.planned = [this, row](const std::vector<int64_t>& plan, int64_t frames) {
        _prog->scan_kept(row, spacing_bars(plan, frames), (int64_t)plan.size());
    };
    const int n = select_sharpest_frames(
        cand.string(), kept.string(), "", so,
        [this](const std::string& l) { log(l); }, _cancel);
    remove_tree(cand);
    if (n < 0) {
        remove_tree(kept);
        error = _cancel.load() ? lmsg::err_cancelled.get()
                               : lmsg::err_ffmpeg_extract_failed.get();
        return false;
    }

    enter(Stage::Frames, lmsg::stage_warp_360.get());
    RateLimitedProgress progress(_prog, Stage::Frames, lmsg::noun_frames_written,
                                 _frames_tally);
    const fs::path skipped = under((ws / "images_skipped").string(), in.subdir);
    if (!clear_generated(skipped, ws, [this](const std::string& line) { log(line); }, error))
        return false;
    for (const auto& view : views)
        record_video_output(job, in, "images", under(images, view.dir));
    const bool ok = warp_canvases(
        kept, fs::path(images), in.pano360, views, _cancel,
        [&](int64_t done) { progress.update(done * (int64_t)views.size()); },
        error);
    remove_tree(kept);
    if (!ok) return false;
    log(fmt(lmsg::kept_frames, {(long long)n * (long long)views.size(), images}),
        /*detail=*/false);
    return true;
}
#endif

// ---------------------------------------------------------------------------
// Photos -> the dataset's own images/
// ---------------------------------------------------------------------------

namespace {

// Extensions worth handing to the re-encoder. EXR is HDR, and the two stb
// cannot decode (TIFF, WebP) would only reach the fallback. A JPEG is already
// JPEG and is re-encoded only to bake in an orientation (photo_exif_turn).
bool jpeg_candidate_ext(const fs::path& f) {
    std::string e = f.extension().string();
    for (auto& c : e) c = (char)std::tolower((unsigned char)c);
    return e == ".png" || e == ".bmp";
}

bool is_jpeg_ext(const fs::path& f) {
    std::string e = f.extension().string();
    for (auto& c : e) c = (char)std::tolower((unsigned char)c);
    return e == ".jpg" || e == ".jpeg";
}

// A photo whose EXIF asks to be turned before it is shown. Baking that in is
// what keeps the dataset readable by everything downstream: the trainer, the
// viewer and COLMAP all take the stored pixels at face value.
int photo_exif_turn(const fs::path& f) {
    return is_jpeg_ext(f) ? sfm::exifOrientation(f.string()) : 1;
}

// JPEG bytes plus the source's own EXIF, with the orientation flattened out of
// it. stb writes no metadata, so the segment is spliced in behind the SOI --
// without it a re-encode would drop the focal-length prior and the GPS.
bool write_jpeg_with_exif(const fs::path& to, int w, int h, int channels,
                          const stbi_uc* px, std::vector<uint8_t> exif,
                          bool drop_focal = false) {
    std::vector<uint8_t> jpeg;
    auto sink = [](void* ctx, void* data, int size) {
        auto* out = (std::vector<uint8_t>*)ctx;
        out->insert(out->end(), (uint8_t*)data, (uint8_t*)data + size);
    };
    if (!stbi_write_jpg_to_func(sink, &jpeg, w, h, channels, px, kPhotoJpegQuality))
        return false;
    if (jpeg.size() < 2) return false;
    // A maker note past a segment's 16-bit length is dropped rather than
    // written back malformed.
    if (exif.size() > 6 && exif.size() + 2 <= 65535) {
        sfm::exifFlattenOrientation(exif.data() + 6, exif.size() - 6, w, h);
        if (drop_focal) sfm::exifClearFocal(exif.data() + 6, exif.size() - 6);
        sfm::jpegInsertApp1(jpeg, exif);
    }
    std::ofstream f(to, std::ios::binary | std::ios::trunc);
    if (!f) return false;
    f.write((const char*)jpeg.data(), (std::streamsize)jpeg.size());
    return (bool)f;
}

// A HEIC photo as the JPEG at `to`, through a temporary name so an interrupted
// run leaves nothing a resumed one would keep. The in-process decoder carries
// the EXIF across; ffmpeg, where it has to stand in, does not (`via_ffmpeg`).
bool heif_to_jpeg(const fs::path& from, const fs::path& to, bool builtin,
                  const std::string& ffmpeg_exe, const std::atomic<bool>& cancel,
                  bool& via_ffmpeg, std::string& note, std::string& error) {
    via_ffmpeg = false;
    fs::path part = to;
    part += ".part";
    std::error_code ec;
    bool done = false;
    if (builtin) {
        int w = 0, h = 0;
        std::vector<uint8_t> rgb, exif;
        std::string why;
        if (decode_heif_builtin(from.string(), w, h, rgb, &exif, why)) {
            if (!write_jpeg_with_exif(part, w, h, 3, rgb.data(), std::move(exif))) {
                fs::remove(part, ec);
                error = fmt(lmsg::err_heif_convert_failed,
                            {from.string(), "cannot write " + part.string()});
                return false;
            }
            done = true;
        } else {
            note = fmt(lmsg::decode_fallback_ffmpeg, {why});
        }
    }
    if (!done) {
        via_ffmpeg = true;
        if (!ffmpeg_heif_to_jpeg(ffmpeg_exe, from.string(), part.string(), cancel, error))
            return false;
    }
    fs::rename(part, to, ec);
    if (ec) {
        error = fmt(lmsg::err_heif_convert_failed, {from.string(), ec.message()});
        fs::remove(part, ec);
        return false;
    }
    return true;
}

bool jpeg_input_info(const std::string& src, int& w, int& h, int& ch) {
    return stbi_info(src.c_str(), &w, &h, &ch) && ch >= 1 && ch <= 4 &&
           !stbi_is_16_bit(src.c_str());
}

// Decode, turn by `orientation`, then JPEG. Alpha is a cut-out, not decoration,
// so it becomes `mask_to` gated at 128 (opaque = keep). The mask is written
// FIRST: a resumed run reads the photo's existence as proof the pair is complete.
bool convert_to_jpeg(const fs::path& from, const fs::path& to,
                     const fs::path& mask_to, int orientation, bool& wrote_mask) {
    wrote_mask = false;
    const std::string src = from.string();
    int w = 0, h = 0, ch = 0;
    if (!jpeg_input_info(src, w, h, ch)) return false;
    const bool alpha = ch == 2 || ch == 4;
    // Nowhere to put the cut-out: copying keeps it, re-encoding would lose it.
    if (alpha && mask_to.empty()) return false;
    stbi_uc* px = stbi_load(src.c_str(), &w, &h, &ch, 0);
    if (!px) return false;

    const int color = alpha ? ch - 1 : ch;
    const size_t n = (size_t)w * (size_t)h;
    std::vector<stbi_uc> opaque, mask;
    std::error_code ec;
    bool ok = true;
    if (alpha) {
        opaque.resize(n * (size_t)color);
        mask.resize(n);
        for (size_t i = 0; i < n; i++) {
            for (int c = 0; c < color; c++)
                opaque[i * (size_t)color + (size_t)c] = px[i * (size_t)ch + (size_t)c];
            mask[i] = px[i * (size_t)ch + (size_t)color] >= 128 ? 255 : 0;
        }
    }
    const stbi_uc* rgb = alpha ? opaque.data() : px;

    // The mirror is applied here as freely as the turn: these are pixels, and
    // the reconstruction is fitted to what this writes.
    const sfm::ExifTransform xf = sfm::exifTransform(orientation);
    std::vector<stbi_uc> turned_rgb, turned_mask;
    int dw = w, dh = h;
    if (!xf.identity()) {
        spirula::oriented_size(xf.turns_cw, dw, dh);
        turned_rgb.resize(n * (size_t)color);
        spirula::orient_pixels(rgb, w, h, color, xf.turns_cw, xf.mirror,
                               turned_rgb.data());
        rgb = turned_rgb.data();
        if (alpha) {
            turned_mask.resize(n);
            spirula::orient_pixels(mask.data(), w, h, 1, xf.turns_cw, xf.mirror,
                                   turned_mask.data());
            mask.swap(turned_mask);
        }
    }

    if (alpha) {
        fs::create_directories(mask_to.parent_path(), ec);
        ok = stbi_write_png(mask_to.string().c_str(), dw, dh, 1, mask.data(), dw) != 0;
    }
    if (ok)
        ok = write_jpeg_with_exif(to, dw, dh, color, rgb,
                                  sfm::readExifSegment(src));
    stbi_image_free(px);
    // A half-written pair is worse than none: the next run would keep it.
    if (!ok) {
        fs::remove(to, ec);
        if (alpha) fs::remove(mask_to, ec);
        return false;
    }
    wrote_mask = alpha;
    return true;
}

// `from`'s lenses in frame order, one file each in `to` (empty skips the lens),
// turned by `orientation` after the cut: the layout is in the STORED pixels.
// The last is written last, so its existence means the set is whole.
bool split_packed_image(const fs::path& from, const std::vector<fs::path>& to,
                        int orientation) {
    const std::string src = from.string();
    int w = 0, h = 0, ch = 0;
    stbi_uc* px = stbi_load(src.c_str(), &w, &h, &ch, 3);
    if (!px) return false;
    const std::vector<uint8_t> exif = sfm::readExifSegment(src);
    const sfm::ExifTransform xf = sfm::exifTransform(orientation);
    std::error_code ec;
    bool ok = true;
    for (size_t k = 0; k < to.size() && ok; k++) {
        if (to[k].empty()) continue;
        std::vector<uint8_t> lens;
        int lw = 0, lh = 0;
        app::packed_lens_crop(px, w, h, 3, (int)to.size(), (int)k, lens, lw, lh);
        app::turn_pixels(xf, 3, lens, lw, lh);
        fs::create_directories(to[k].parent_path(), ec);
        ok = is_jpeg_ext(to[k])
                 ? write_jpeg_with_exif(to[k], lw, lh, 3, lens.data(), exif,
                                        /*drop_focal=*/true)
                 : stbi_write_png(to[k].string().c_str(), lw, lh, 3, lens.data(),
                                  lw * 3) != 0;
    }
    stbi_image_free(px);
    if (!ok)
        for (const fs::path& f : to) fs::remove(f, ec);
    return ok;
}

// The warning for a packed frame of neither shape, once per size.
void note_packed_shape(const fs::path& f, int w, int h, int lenses,
                       std::set<std::pair<int, int>>& warned,
                       std::vector<std::string>& notes) {
    if (!warned.insert({w, h}).second) return;
    notes.push_back(fmt(lenses >= 2 ? lmsg::packed_shape_as_dual
                                    : lmsg::packed_shape_as_single,
                        {f.string(), w, h}));
}

// One photo's journey. `fallback` is where it goes when the re-encode cannot
// happen after all -- its own name, which nothing else can have claimed.
// `mask_to` is empty for a photo that gets no mask of its own.
struct PhotoMove {
    fs::path from, to, fallback, mask_to;
    bool convert = false;
    int orientation = 1;   // EXIF, baked into the pixels by the re-encode
    // A packed .insp: one JPEG per lens, `to` being the last of them -- or,
    // `stitch`, one per view of the stitch.
    std::vector<fs::path> split;
    bool stitch = false;
    bool heif = false;     // converted to `to` whatever the import mode
};

// A packed photo folder stitched: per frame size, the views and their maps
// out of the first photo of that size's own calibration, built once and shared.
class PhotoStitch {
public:
    struct Plan {
        app::Pano360Layout layout;
        std::vector<app::Pano360View> views;
        std::vector<app::Pano360Remap> maps;
    };
    PhotoStitch(const app::Pano360Options& pano, int lenses) : _pano(pano), _lenses(lenses) {}
    // Null where the photo calibrates no stitch at its size.
    std::shared_ptr<const Plan> plan_for(const fs::path& photo, int w, int h) {
        std::lock_guard<std::mutex> lk(_mu);
        auto it = _plans.find({w, h});
        if (it != _plans.end()) return it->second;
        auto plan = std::make_shared<Plan>();
        plan->layout = packed_photo_stitch(photo.string());
        if (plan->layout.valid() && plan->layout.track_w == w && plan->layout.track_h == h) {
            plan->layout.lenses = _lenses;
            plan->views = app::pano360_views(plan->layout, _pano);
            plan->maps.resize(plan->views.size());
            for (size_t k = 0; k < plan->views.size(); k++)
                app::pano360_remap(plan->layout, plan->views[k], plan->maps[k]);
        }
        if (plan->views.empty()) plan.reset();
        _plans[{w, h}] = plan;
        return plan;
    }

private:
    app::Pano360Options _pano;
    int _lenses;
    std::mutex _mu;
    std::map<std::pair<int, int>, std::shared_ptr<const Plan>> _plans;
};

// A packed photo as `stitch` cuts its views, one JPEG each to `to` in view
// order; the photo's EXIF goes along, but its focal, the whole frame's.
bool stitch_packed_image(const fs::path& from, const std::vector<fs::path>& to, PhotoStitch& stitch) {
    int w = 0, h = 0, ch = 0;
    stbi_uc* px = stbi_load(from.string().c_str(), &w, &h, &ch, 3);
    if (!px) return false;
    const std::shared_ptr<const PhotoStitch::Plan> plan = stitch.plan_for(from, w, h);
    bool ok = plan && plan->views.size() == to.size();
    const std::vector<uint8_t> exif = ok ? sfm::readExifSegment(from.string()) : std::vector<uint8_t>{};
    std::error_code ec;
    std::vector<uint8_t> view;
    for (size_t k = 0; ok && k < to.size(); k++) {
        const app::Pano360Remap& m = plan->maps[k];
        view.resize((size_t)m.width * m.height * 3);
        // A packed layout's canvas is the photo itself.
        app::pano360_apply(m, px, w, h, 1, view.data());
        fs::create_directories(to[k].parent_path(), ec);
        ok = write_jpeg_with_exif(to[k], m.width, m.height, 3, view.data(), exif, /*drop_focal=*/true);
    }
    stbi_image_free(px);
    if (!ok)
        for (const fs::path& f : to) fs::remove(f, ec);
    return ok;
}

// A re-encoded photo takes the .jpg its bytes now are; the parsers match a
// mask by stem (find_aux_file), so that is free. A name already spoken for --
// a.jpg beside a.png, or two stems meeting in `mask_root` -- is not taken twice.
std::vector<PhotoMove> plan_photo_moves(const std::vector<fs::path>& files,
                                        const fs::path& from, const fs::path& to,
                                        const fs::path& mask_root, bool convert,
                                        int kept_lens, std::vector<std::string>& notes,
                                        const std::vector<std::string>* stitch_dirs = nullptr) {
    std::vector<PhotoMove> plan;
    plan.reserve(files.size());
    std::set<fs::path> taken, mask_taken;
    std::set<std::pair<int, int>> warned;
    for (const fs::path& f : files)
        taken.insert(to / under_root(f, from));
    for (const fs::path& f : files) {
        PhotoMove m;
        m.from = f;
        const fs::path rel = under_root(f, from);
        m.to = m.fallback = to / rel;
        if (stitch_dirs && is_packed_lens_path(f.string())) {
            // Stitched: a JPEG per view, each in its view's folder.
            std::string stem = rel.stem().string();
            for (size_t k = 0; k < stitch_dirs->size(); k++) {
                const fs::path dir = (*stitch_dirs)[k].empty() ? to : to / (*stitch_dirs)[k];
                fs::path cand = dir / rel.parent_path() / (stem + ".jpg");
                if (k == 0 && taken.count(cand)) {
                    stem += "_insp";
                    cand = dir / rel.parent_path() / (stem + ".jpg");
                }
                taken.insert(cand);
                m.split.push_back(cand);
                m.to = cand;
            }
            m.stitch = true;
            plan.push_back(std::move(m));
            continue;
        }
        if (is_packed_lens_path(f.string())) {
            // Always cut and re-encoded, whatever the import mode: nothing
            // downstream reads an .insp by that name.
            int w = 0, h = 0, ch = 0;
            bool exact = true;
            const int lenses = stbi_info(f.string().c_str(), &w, &h, &ch)
                                   ? app::packed_lens_count(w, h, exact)
                                   : 1;
            if (!exact) note_packed_shape(f, w, h, lenses, warned, notes);
            std::string stem = rel.stem().string();
            bool first = true;
            for (int k = 0; k < lenses; k++) {
                if (lenses > 1 && kept_lens >= 0 && k != kept_lens) {
                    m.split.emplace_back();
                    continue;
                }
                const fs::path dir = lenses > 1 ? to / ("cam" + std::to_string(k)) : to;
                fs::path cand = dir / rel.parent_path() / (stem + ".jpg");
                if (first && taken.count(cand)) {
                    stem += "_insp";
                    cand = dir / rel.parent_path() / (stem + ".jpg");
                }
                first = false;
                taken.insert(cand);
                m.split.push_back(cand);
                m.to = cand;
            }
            m.orientation = sfm::exifOrientation(f.string());
            plan.push_back(std::move(m));
            continue;
        }
        if (is_heif_path(f.string())) {
            // Converted whatever the import mode, for the same reason.
            fs::path cand = m.to.parent_path() / (rel.stem().string() + ".jpg");
            if (taken.count(cand))
                cand = m.to.parent_path() / (rel.stem().string() + "_heic.jpg");
            taken.insert(cand);
            m.to = cand;
            m.heif = true;
            plan.push_back(std::move(m));
            continue;
        }
        if (convert && jpeg_candidate_ext(f)) {
            const fs::path cand =
                m.to.parent_path() / (m.to.stem().string() + ".jpg");
            if (taken.insert(cand).second) {
                m.to = cand;
                m.convert = true;
            }
        } else if (convert) {
            // A JPEG keeps its name, so nothing has to be claimed: it is
            // re-encoded only when its EXIF asks for the picture to be turned.
            m.orientation = photo_exif_turn(f);
            m.convert = m.orientation != 1;
        }
        // Only a format that can carry alpha needs a name held for its mask.
        if (m.convert && !mask_root.empty() && !is_jpeg_ext(f)) {
            const fs::path cand =
                mask_root / rel.parent_path() / (rel.stem().string() + ".png");
            if (mask_taken.insert(cand).second) m.mask_to = cand;
        }
        plan.push_back(std::move(m));
    }
    return plan;
}

// The photograph in `given` that became images/`rel`: the same path, or the
// same name under another extension when the import re-encoded it. "" if gone.
std::string photo_behind(const std::string& given, const fs::path& rel) {
    std::error_code ec;
    if (rel.empty() || *rel.begin() == "..") return {};
    const fs::path same = fs::path(given) / rel;
    if (fs::is_regular_file(same, ec)) return same.string();
    for (fs::directory_iterator it(same.parent_path(), ec), end; !ec && it != end; it.increment(ec))
        if (it->path().stem() == rel.stem() && it->is_regular_file(ec) && is_image_file(it->path()))
            return it->path().string();
    return {};
}

// What a run did with one tree, for the line it logs afterwards.
struct GatherTally {
    std::atomic<int> converted{0}, linked{0}, copied{0}, moved{0}, kept{0};
    std::atomic<int> masked{0};
    std::atomic<int> heif_by_ffmpeg{0};
    std::atomic<int64_t> done{0};
};

}  // namespace

// Camera folders under `images` that make a rig: two or more, each holding the
// same file names (counting those moved to `skipped`), so a frame is one name
// across them. Empty otherwise: photographs in day1/ and day2/ are one sequence.
static std::vector<std::string> rig_folders(const fs::path& images, const fs::path& skipped) {
    std::error_code ec;
    std::vector<std::string> folders = camera_subfolders(images.string());
    // Loose files in images/ beside the folders make it no rig; in skipped/
    // they are a packed frame left out whole, before it was cut apart.
    if (!folders.empty() && folders[0].empty()) return {};
    for (const std::string& f : camera_subfolders(skipped.string()))
        if (!f.empty() && std::find(folders.begin(), folders.end(), f) == folders.end())
            folders.push_back(f);
    std::sort(folders.begin(), folders.end());
    if (folders.size() < 2) return {};
    std::set<std::string> first;
    for (size_t k = 0; k < folders.size(); k++) {
        std::set<std::string> names;
        for (const fs::path& root : {images, skipped})
            for (fs::directory_iterator it(root / folders[k], ec), end; !ec && it != end;
                 it.increment(ec))
                if (it->is_regular_file(ec) && is_image_file(it->path()))
                    names.insert(it->path().filename().string());
        if (k == 0) first = std::move(names);
        else if (names != first) return {};
    }
    return folders;
}

static void protect_skipped(const fs::path& root, const fs::path& skipped) {
    owned::drop_on_move(root, skipped);
    std::error_code ec;
    for (fs::recursive_directory_iterator it(skipped, ec), end; !ec && it != end; it.increment(ec))
        if (fs::is_directory(it->symlink_status(ec)) && owned::marked(it->path()))
            owned::drop_on_move(root, it->path());
    if (ec && ec != std::errc::no_such_file_or_directory)
        throw fs::filesystem_error("protect skipped frames", skipped, ec);
}

// The rule over photographs, or a sequence an editor exported: what
// gather_photos put in images/ is the frames. Never over photos read where
// they are, or a dataset's own images: nothing of the user's is moved.
bool DatasetPrep::judge_photos(const PrepJob& job, const PrepInput& in,
                               const std::string& images, std::string& error) {
    const fs::path ws(job.workspace);
    if (!job.make_frames) {
        if (!owned::may_delete(images)) return true;
        // Kept as an earlier run sorted them: what gather_photos has just
        // brought back goes out again, and nothing is judged a second time.
        std::ifstream list(fs::path(job.workspace) / kSkippedListFile);
        std::error_code rec;
        for (std::string line; std::getline(list, line);) {
            while (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.rfind("- ", 0) == 0) line.erase(0, 2);
            const fs::path rel = fs::path(line).lexically_normal();
            if (line.empty() || line[0] == '#') continue;
            if (rel.empty() || rel.is_absolute() || *rel.begin() == "..") continue;
            const fs::path file = ws / "images" / rel;
            if (owned::under(file, images)) fs::remove(file, rec);
        }
        return true;
    }
    if (!job.skip_blurry) return true;
    std::error_code ec;
    if (job.photo_import == PhotoImport::InPlace ||
        (fs::exists(images, ec) && fs::equivalent(in.path, images, ec) && !ec)) {
        log(lmsg::photos_in_place_unsorted.get(), /*detail=*/false);
        return true;
    }
    FrameSelectOptions so;
    so.blur_reject = job.blur_px;
    so.blur_neighbour = job.blur_neighbour;
    so.similar_bits = job.similar_bits;
    const fs::path skip_root = ws / "images_skipped";
    const fs::path skipped = under(skip_root.string(), in.subdir);
    owned::Sources origins;
    const bool want_skipped = job.keep_skipped || job.review_frames;
    const bool replaceable = owned::may_delete(images, want_skipped ? &origins : nullptr);
    if (!replaceable || want_skipped) {
        so.skipped_dir = skipped.string();
        if (replaceable) {
            owned::Sources outputs;
            const fs::path base = fs::absolute(images).lexically_normal();
            for (auto& [dir, paths] : origins)
                outputs[dir == base ? skipped : skipped / dir.lexically_relative(base)] = std::move(paths);
            owned::add_sources(skip_root, outputs);
        } else {
            protect_skipped(skip_root, skipped);
        }
    }
    const size_t row = input_index(job, in);
    if (_films.picks && !so.skipped_dir.empty())
        _films.picks->set_dirs(row, images, so.skipped_dir);
    const std::vector<std::string> rig = rig_folders(
        images, under((fs::path(job.workspace) / "images_skipped").string(), in.subdir));
    // A photograph left out may have no file in the dataset any more, but the
    // one it was copied from is still where it was given. A rig's other lenses
    // go with the first, and are listed with it.
    so.judged = [this, row, rig, images, skipped = so.skipped_dir, given = in.path,
                 sub = in.subdir](const app::FramePick& p, std::vector<uint8_t>&& jpeg,
                                  const std::string& path) {
        std::error_code at;
        std::string origin;
        fs::path side = images, rel = fs::path(path).lexically_relative(images);
        if (rel.empty() || *rel.begin() == "..") {
            side = skipped;
            rel = fs::path(path).lexically_relative(skipped);
        }
        std::vector<std::string> more;
        for (size_t k = 1; k < rig.size(); k++) {
            const fs::path other = side / rig[k] / rel.filename();
            if (fs::exists(other, at)) more.push_back(other.string());
        }
        if (p.verdict != app::PickVerdict::Kept) {
            origin = photo_behind(given, rel);
            _unbuilt.push_back((fs::path(sub) / rel).generic_string());
            for (size_t k = 1; k < rig.size(); k++)
                _unbuilt.push_back((fs::path(sub) / rig[k] / rel.filename()).generic_string());
        }
        if (_films.picks)
            _films.picks->add(row, p, std::move(jpeg),
                              fs::exists(path, at) ? path : std::string(), origin,
                              std::move(more));
    };
    enter(Stage::Frames, lmsg::stage_judging_photos.get());
    so.scanning = [this](int64_t done, int64_t total) {
        if (total > 0) _prog->fraction(Stage::Frames, (float)done / (float)total);
    };
    const auto say = [this](const std::string& l) { log(l, false); };
    if ((rig.empty() ? judge_image_folder(images, so, say, _cancel)
                     : judge_image_sets(images, rig, so, say, _cancel)) < 0) {
        error = lmsg::err_cancelled.get();
        return false;
    }
    return true;
}

// The images a reconstruction has cameras for, as it names them (relative to
// images/); empty when there is none to read.
static std::set<std::string> model_image_names(const fs::path& workspace) {
    std::set<std::string> out;
    std::ifstream f(workspace / "sparse" / "0" / "images.bin", std::ios::binary);
    uint64_t n = 0;
    if (!f.read((char*)&n, 8)) return out;
    for (uint64_t i = 0; i < n && f; i++) {
        f.seekg(4 + 7 * 8 + 4, std::ios::cur);   // id, rotation, translation, camera
        std::string name;
        std::getline(f, name, '\0');
        uint64_t points = 0;
        f.read((char*)&points, 8);
        f.seekg((std::streamoff)points * 24, std::ios::cur);
        if (f) out.insert(fs::path(name).generic_string());
    }
    return out;
}

// The rule over frames that are already a dataset's, where they lie. Each has
// its place in the reconstruction, so the ones left out only move to
// images_skipped/ and come back when the rule is eased: nothing is made again.
bool DatasetPrep::sort_frames(const PrepJob& job, const PrepInput& in,
                              const std::string& images, std::string& error) {
    std::error_code ec;
    if (job.photo_import == PhotoImport::InPlace ||
        (fs::exists(images, ec) && fs::equivalent(in.path, images, ec) && !ec)) {
        log(lmsg::photos_in_place_unsorted.get(), /*detail=*/false);
        return true;
    }
    const fs::path image_root = fs::path(job.workspace) / "images";
    const fs::path skip_root = fs::path(job.workspace) / "images_skipped";
    const fs::path skipped = under(skip_root.string(), in.subdir);
    // A rig's lens folders hold one file a frame each, by the same name, and a
    // frame goes or stays whole: a video's lenses, or photographs that look so.
    std::vector<std::string> folders;
    if (in.is_video) {
        for (const std::string& f : lens_dirs(job, in))
            if (fs::is_directory(fs::path(images) / f, ec) || fs::is_directory(skipped / f, ec))
                folders.push_back(f);
    } else {
        folders = rig_folders(images, skipped);
    }
    // Back come the frames an earlier sort moved aside, and any with a camera.
    // One the rule left out as the frames were made is in the same folder and
    // has neither: it stays there.
    const std::set<std::string> built = model_image_names(job.workspace);
    std::set<std::string> aside;
    {
        std::ifstream list(fs::path(job.workspace) / kSkippedListFile);
        for (std::string line; std::getline(list, line);) {
            while (!line.empty() && line.back() == '\r') line.pop_back();
            if (!line.empty() && line[0] != '#' && line.rfind("- ", 0) != 0) aside.insert(line);
        }
    }
    const bool skipped_owned = owned::may_delete(skipped);
    const auto bring_back = [&](const fs::path& from, const fs::path& rel) {
        const std::string name = (fs::path(in.subdir) / rel).generic_string();
        const fs::path to = fs::path(images) / rel;
        if ((built.empty() || built.count(name) || aside.count(name)) && !fs::exists(to, ec)) {
            if (!skipped_owned) owned::drop_on_move(image_root, to.parent_path());
            fs::rename(from, to, ec);
        }
    };
    if (folders.empty()) {
        std::vector<fs::path> files;
        for (fs::recursive_directory_iterator it(skipped, ec), end; !ec && it != end;
             it.increment(ec)) {
            if (image_discovery::skip_hidden(it)) continue;
            if (it->is_regular_file(ec)) files.push_back(it->path());
        }
        for (const fs::path& f : files) {
            const fs::path rel = f.lexically_relative(skipped);
            fs::create_directories((fs::path(images) / rel).parent_path(), ec);
            bring_back(f, rel);
        }
    } else {
        // Loose files beside the lens folders are a packed frame left out
        // before it was cut apart: never built, so never brought back.
        for (const std::string& f : folders)
            for (fs::directory_iterator it(skipped / f, ec), end; !ec && it != end;
                 it.increment(ec)) {
                if (image_discovery::is_hidden(it->path())) continue;
                if (it->is_regular_file(ec))
                    bring_back(it->path(), fs::path(f) / it->path().filename());
            }
    }
    _sorted = true;
    if (!job.skip_blurry) return true;
    protect_skipped(skip_root, skipped);
    FrameSelectOptions so;
    so.blur_reject = job.blur_px;
    so.blur_neighbour = job.blur_neighbour;
    so.similar_bits = job.similar_bits;
    so.skipped_dir = skipped.string();
    const size_t row = input_index(job, in);
    if (_films.picks) _films.picks->set_dirs(row, images, so.skipped_dir);
    if (_films.picks) _films.picks->set_in_place(row, true);
    so.judged = [this, row, folders, skipped, images, sub = in.subdir](const app::FramePick& p,
                                                               std::vector<uint8_t>&& jpeg,
                                                               const std::string& path) {
        const fs::path at(path);
        std::vector<std::string> more;
        if (folders.empty()) {
            if (p.verdict != app::PickVerdict::Kept)
                _left_out.push_back((fs::path(sub) / at.lexically_relative(skipped)).generic_string());
        } else {
            // Every lens's file is listed: the list is what brings them back.
            for (size_t k = 0; k < folders.size() && p.verdict != app::PickVerdict::Kept; k++)
                _left_out.push_back((fs::path(sub) / folders[k] / at.filename()).generic_string());
            // The other lenses' files, on the same side under their own folders.
            const fs::path side =
                at.lexically_relative(skipped).empty() ||
                        *at.lexically_relative(skipped).begin() == ".."
                    ? fs::path(images)
                    : skipped;
            for (size_t k = 1; k < folders.size(); k++)
                more.push_back((side / folders[k] / at.filename()).string());
        }
        if (_films.picks)
            _films.picks->add(row, p, std::move(jpeg), path, std::string(), std::move(more));
    };
    enter(Stage::Frames, lmsg::stage_judging_photos.get());
    so.scanning = [this](int64_t done, int64_t total) {
        if (total > 0) _prog->fraction(Stage::Frames, (float)done / (float)total);
    };
    const auto say = [this](const std::string& l) { log(l, false); };
    const int kept = folders.empty() ? judge_image_folder(images, so, say, _cancel)
                                     : judge_image_sets(images, folders, so, say, _cancel);
    if (kept < 0) {
        error = lmsg::err_cancelled.get();
        return false;
    }
    return true;
}

// Copying hard-links where the filesystem gives one, which costs a directory
// entry rather than a second copy of a folder of raw captures; falling back to
// a real copy is what makes it work across devices and where links do not.
bool DatasetPrep::gather_photos(const PrepJob& job, const PrepInput& in,
                                const std::string& images,
                                const std::string& masks, bool& have_masks,
                                std::string& error) {
    std::error_code ec;
    const fs::path src = fs::absolute(in.path, ec);
    if (!fs::is_directory(src, ec)) {
        error = fmt(lmsg::err_not_a_folder, {in.path});
        return false;
    }
    enter(Stage::Frames, lmsg::stage_collecting_photos.get());

    // The masks come across too, into the folder that mirrors the images -- a
    // mask is found by its image's relative name, so the two trees have to move
    // together or every mask stops matching.
    const bool with_masks = !in.mask_dir.empty();
    // Photos and masks move the same way but are named differently at every
    // step, so each carries its three messages rather than a noun that gets
    // pasted into an English sentence.
    struct Tree {
        fs::path from, to;
        bool photos;
        const spirula::i18n::Msg* moving;   // "<kind>: <from> -> <to>"
        const spirula::i18n::Msg* empty;    // "there are no <kind> in <from>"
        const spirula::i18n::Msg* counted;  // what the progress line counts
    };
    std::vector<Tree> trees{{src, fs::path(images), true, &lmsg::copying_photos,
                             &lmsg::err_no_photos_in,
                             &lmsg::noun_photos_collected}};
    if (with_masks)
        trees.push_back({fs::absolute(in.mask_dir, ec), fs::path(masks), false,
                         &lmsg::copying_masks, &lmsg::err_no_masks_in,
                         &lmsg::noun_masks_collected});

    // Masks this pass made out of the photos' alpha, which is what tells the
    // run there are masks in the dataset even though nothing asked for any.
    bool derived_any_masks = false;
    for (const Tree& t : trees) {
        // The output folder is often the input folder -- the point of the
        // images/ + masks/ layout -- and then there is nothing to do. A
        // re-encode there would be rewriting the capture.
        std::error_code same_ec;
        if (fs::exists(t.to, same_ec) &&
            fs::equivalent(t.from, t.to, same_ec) && !same_ec) {
            if (t.photos && in.heif) {
                error = fmt(lmsg::err_heif_in_dataset_folder, {t.to.string()});
                return false;
            }
            log(fmt(lmsg::photos_already_in_dataset, {t.to.string()}),
                /*detail=*/false);
            continue;
        }
        log(fmt(*t.moving, {t.from.string(), t.to.string()}), /*detail=*/false);
        // A destination nested inside the source would otherwise be walked as
        // input, so a resumed run would gather its own output.
        const std::vector<fs::path> files =
            walk_images(t.from, inside(t.to, t.from) ? t.to : fs::path());
        if (files.empty()) {
            error = fmt(*t.empty, {t.from.string()});
            return false;
        }
        // Packed photos are always rewritten, never moved, so a redo may clear
        // what the last cut or stitch left: its folders differ by the settings.
        if (t.photos && job.redo_frames &&
            std::all_of(files.begin(), files.end(),
                        [](const fs::path& f) { return is_packed_lens_path(f.string()); }) &&
            !clear_generated(t.to, job.workspace, [this](const std::string& line) { log(line); },
                             error))
            return false;
        // Masks are never re-encoded: they are binary, and JPEG's ringing
        // around every edge is exactly what a mask cannot survive.
        const bool convert =
            t.photos && job.photo_import == PhotoImport::ConvertJpeg;
        const bool move = job.photo_import == PhotoImport::Move;
        // An alpha channel becomes a mask -- but not over a masks/ the input
        // brought, which is the answer its owner already gave and which this
        // loop fills after the photos.
        const fs::path derived_masks =
            convert && !with_masks ? fs::path(masks) : fs::path();
        std::vector<std::string> shape_notes;
        // A stitched folder's photos become its views; its masks stay as named.
        std::vector<std::string> view_dirs;
        std::unique_ptr<PhotoStitch> stitch;
        if (t.photos && in.pano360.is_fisheye()) {
            const app::Pano360Options o = input_pano(job, in);
            for (const app::Pano360View& v : app::pano360_views(in.pano360, o)) view_dirs.push_back(v.dir);
            stitch = std::make_unique<PhotoStitch>(o, in.pano360.lenses);
        }
        const std::vector<PhotoMove> plan =
            plan_photo_moves(files, t.from, t.to, derived_masks, convert, in.active_lens, shape_notes,
                             stitch ? &view_dirs : nullptr);
        for (const std::string& n : shape_notes) log(n, /*detail=*/false);
        bool any_split = false, any_heif = false;
        for (const PhotoMove& m : plan) {
            any_split = any_split || !m.split.empty();
            any_heif = any_heif || m.heif;
        }
        const fs::path root = fs::path(job.workspace) / (t.photos ? "images" : "masks");
        owned::Sources copied_sources, alpha_sources;
        std::set<fs::path> moved_dirs;
        bool alpha_conflict = false;
        for (const PhotoMove& m : plan) {
            if (fs::exists(m.to, ec)) continue;
            if (!m.split.empty()) {
                for (const auto& dst : m.split)
                    if (!dst.empty()) copied_sources[dst.parent_path()].push_back(m.from);
            } else if (!move || m.heif) {
                copied_sources[m.to.parent_path()].push_back(m.from);
            } else {
                moved_dirs.insert(m.to.parent_path());
            }
            if (!m.mask_to.empty()) {
                alpha_sources[m.mask_to.parent_path()].push_back(m.from);
                if (!alpha_conflict &&
                    fs::symlink_status(m.mask_to, ec).type() != fs::file_type::not_found) {
                    int w = 0, h = 0, ch = 0;
                    alpha_conflict = jpeg_input_info(m.from.string(), w, h, ch) && (ch == 2 || ch == 4);
                }
            }
        }
        if (alpha_conflict && !owned::may_delete(derived_masks) &&
            !clear_generated(derived_masks, job.workspace,
                             [this](const std::string& line) { log(line); }, error))
            return false;
        owned::add_sources(root, copied_sources);
        owned::add_sources(fs::path(job.workspace) / "masks", alpha_sources);
        for (const fs::path& dir : moved_dirs) owned::drop_on_move(root, dir);

        // Asked only now: the answer creates the inference context, which run()
        // froze a device for because this input holds HEIC.
        const bool heif_builtin =
            any_heif && !job.force_external_decode && native_decode_reason().empty();

        GatherTally tally;
        std::mutex notes_mu;
        std::vector<std::string> notes;   // capped in step()
        std::atomic<size_t> next{0};
        std::atomic<bool> stop{false};
        std::string failure;              // guarded by notes_mu
        std::vector<std::optional<SourceStamp>> copied(plan.size());

        auto step = [&](size_t i) {
            const PhotoMove& m = plan[i];
            std::error_code probe_ec;
            if (fs::exists(m.to, probe_ec)) { tally.kept++; return true; }
            std::error_code dir_ec;
            fs::create_directories(m.to.parent_path(), dir_ec);
            if (dir_ec && !fs::is_directory(m.to.parent_path(), dir_ec)) {
                std::lock_guard<std::mutex> lk(notes_mu);
                if (failure.empty())
                    failure = fmt(lmsg::err_copy_failed,
                                  {m.from.string(), t.to.string(),
                                   dir_ec.message()});
                return false;
            }
            if (m.stitch) {
                if (stitch && stitch_packed_image(m.from, m.split, *stitch)) {
                    tally.converted++;
                    return true;
                }
                std::lock_guard<std::mutex> lk(notes_mu);
                if (failure.empty())
                    failure = fmt(lmsg::err_packed_stitch_failed, {m.from.string()});
                return false;
            }
            if (!m.split.empty()) {
                if (split_packed_image(m.from, m.split, m.orientation)) {
                    tally.converted++;
                    return true;
                }
                std::lock_guard<std::mutex> lk(notes_mu);
                if (failure.empty())
                    failure = fmt(lmsg::err_packed_split_failed, {m.from.string()});
                return false;
            }
            if (m.heif) {
                bool by_ffmpeg = false;
                std::string note, why;
                const bool ok = heif_to_jpeg(m.from, m.to, heif_builtin, job.ffmpeg_exe,
                                             _cancel, by_ffmpeg, note, why);
                if (ok) {
                    tally.converted++;
                    if (by_ffmpeg) tally.heif_by_ffmpeg++;
                }
                std::lock_guard<std::mutex> lk(notes_mu);
                if (!note.empty() && notes.size() < 20) notes.push_back(note);
                if (!ok && failure.empty()) failure = why;
                return ok;
            }
            if (m.convert) {
                bool wrote_mask = false;
                if (convert_to_jpeg(m.from, m.to, m.mask_to, m.orientation,
                                    wrote_mask)) {
                    tally.converted++;
                    if (wrote_mask) tally.masked++;
                    return true;
                }
                // 16-bit, or a format stb cannot read. Its own name is free --
                // plan_photo_moves reserved it.
                std::lock_guard<std::mutex> lk(notes_mu);
                if (notes.size() < 20)
                    notes.push_back(fmt(lmsg::photo_kept_unconverted,
                                        {m.from.string()}));
            }
            const fs::path& dst = m.convert ? m.fallback : m.to;
            if (m.convert && fs::exists(dst, probe_ec)) { tally.kept++; return true; }
            std::error_code op_ec;
            if (move) {
                fs::rename(m.from, dst, op_ec);
                if (!op_ec) { tally.moved++; return true; }
                // Another filesystem: copy, then drop the original only once the
                // copy is on disk and the original is unchanged. The copy is dated
                // now, so the transfer check takes the original's stamp.
                op_ec.clear();
                SourceStamp before, after;
                const bool stamped = stamp_source(m.from, before);
                fs::copy_file(m.from, dst, op_ec);
                if (!op_ec) {
                    if (stamped && stamp_source(m.from, after) && after.size == before.size &&
                        after.time == before.time) {
                        std::error_code rm_ec;
                        fs::remove(m.from, rm_ec);
                        copied[i] = before;
                    }
                    tally.moved++;
                    return true;
                }
            } else {
                fs::create_hard_link(m.from, dst, op_ec);
                if (!op_ec) { tally.linked++; return true; }
                op_ec.clear();
                fs::copy_file(m.from, dst, op_ec);
                if (!op_ec) { tally.copied++; return true; }
            }
            std::lock_guard<std::mutex> lk(notes_mu);
            if (failure.empty())
                failure = fmt(lmsg::err_copy_failed,
                              {m.from.string(), t.to.string(), op_ec.message()});
            return false;
        };

        // Copying and moving are the disk's work, so one thread; the re-encode
        // is the CPU's, ~60 ms a photo (1.4 s for a 24 MP HEIC). Each worker holds a
        // decoded frame that glibc faults in on every call: 24 MB at 4K, ~320 MB .insp.
        const unsigned cores = spirula::hardware_threads();
        const int threads =
            convert || any_split || any_heif
                ? (int)std::clamp<unsigned>(cores ? cores : 1u, 1u, any_split ? 4u : 8u)
                : 1;
        std::atomic<int> live{0};
        auto worker = [&] {
            for (;;) {
                const size_t i = next.fetch_add(1);
                if (i >= plan.size() || stop.load() || _cancel.load()) break;
                if (!step(i)) { stop.store(true); break; }
                tally.done.fetch_add(1);
            }
            live.fetch_sub(1);
        };
        RateLimitedProgress progress(_prog, Stage::Frames, *t.counted,
                                     _frames_tally);
        std::vector<std::thread> pool;
        pool.reserve((size_t)threads);
        for (int i = 0; i < threads; i++) {
            live.fetch_add(1);
            try {
                pool.emplace_back(worker);
            } catch (const std::system_error&) {
                live.fetch_sub(1);
                break;
            }
        }
        if (pool.empty()) {
            // No thread could be started, so this one does the plan itself.
            for (size_t i = 0; i < plan.size(); i++) {
                if (_cancel.load()) break;
                if (!step(i)) { stop.store(true); break; }
                tally.done.fetch_add(1);
                progress.update(tally.done.load());
            }
        } else {
            while (live.load() > 0) {
                progress.update(tally.done.load());
                std::this_thread::sleep_for(std::chrono::milliseconds(30));
            }
            for (std::thread& th : pool) th.join();
        }
        progress.update(tally.done.load());

        // Before the failure: a HEIC that ffmpeg could not convert either says
        // here why the built-in decoder passed it on.
        for (const std::string& n : notes) log(n);
        if (!failure.empty()) { error = failure; return false; }
        if (_cancel.load()) { error = lmsg::err_cancelled.get(); return false; }
        if (move && t.photos) {
            std::vector<SourceFile> transferred;
            for (size_t i = 0; i < plan.size(); ++i) {
                const PhotoMove& m = plan[i];
                std::error_code exists_ec;
                if (fs::exists(m.from, exists_ec)) transferred.push_back({m.from, m.from, {}});
                else transferred.push_back({m.from, m.convert ? m.fallback : m.to, copied[i]});
            }
            const size_t row = input_index(job, in);
            if (row >= job.source_identity.size() ||
                identify_source(job, in, &transferred) != job.source_identity[row]) {
                error = "Frame source changed during photo transfer; run preparation again.";
                return false;
            }
            for (const fs::path& file : walk_images(t.from, inside(t.to, t.from) ? t.to : fs::path())) {
                if (!std::binary_search(files.begin(), files.end(), file)) {
                    error = "Frame source inventory changed during photo transfer.";
                    return false;
                }
            }
        }
        if (move)
            log(fmt(lmsg::moved_kept,
                    {(long long)tally.moved.load(), (long long)tally.kept.load()}));
        else if (convert || any_heif)
            log(fmt(lmsg::converted_copied_kept,
                    {(long long)tally.converted.load(),
                     (long long)(tally.linked.load() + tally.copied.load()),
                     (long long)tally.kept.load()}));
        else
            log(fmt(lmsg::linked_copied_kept,
                    {(long long)tally.linked.load(),
                     (long long)tally.copied.load(),
                     (long long)tally.kept.load()}));
        if (tally.heif_by_ffmpeg.load() > 0)
            log(fmt(lmsg::heif_exif_left_behind,
                    {(long long)tally.heif_by_ffmpeg.load()}),
                /*detail=*/false);
        if (tally.masked.load() > 0) {
            log(fmt(lmsg::masks_from_alpha,
                    {(long long)tally.masked.load(), masks}),
                /*detail=*/false);
            derived_any_masks = true;
        }
    }
    if (with_masks || derived_any_masks) have_masks = true;
    return true;
}

bool DatasetPrep::split_packed_frames(const PrepJob& job, const PrepInput& in,
                                      const std::string& images,
                                      PrepResult& out, std::string& error) {
    if (cut_lenses(in) < 2) return true;
    if (in.active_lens < 0) out.per_folder_cameras = out.lens_folders = true;
    // A review moves whole frames between images/ and images_skipped/, so
    // the lenses are cut apart only once it is over (run() calls again).
    if (_split_later) return true;
    std::error_code ec;
    std::vector<fs::path> frames;
    for (fs::directory_iterator it(images, ec), end; !ec && it != end;
         it.increment(ec))
        if (it->is_regular_file(ec) && is_image_file(it->path()))
            frames.push_back(it->path());
    if (frames.empty()) return true;
    if (!owned::may_delete(images)) {
        error = fmt(lmsg::err_packed_split_failed, {images});
        return false;
    }
    std::sort(frames.begin(), frames.end());
    for (int k = 0; k < in.packed_lenses; ++k)
        if (in.active_lens < 0 || in.active_lens == k)
            record_video_output(job, in, "images", fs::path(images) / ("cam" + std::to_string(k)));

    int w = 0, h = 0, ch = 0;
    bool exact = true;
    if (stbi_info(frames[0].string().c_str(), &w, &h, &ch))
        app::packed_lens_count(w, h, exact);
    if (!exact) {
        std::set<std::pair<int, int>> warned;
        std::vector<std::string> notes;
        note_packed_shape(fs::path(in.path), w, h, in.packed_lenses, warned, notes);
        for (const std::string& n : notes) log(n, /*detail=*/false);
    }

    std::atomic<size_t> next{0};
    std::atomic<bool> failed{false};
    std::mutex mu;
    auto worker = [&] {
        for (;;) {
            const size_t i = next.fetch_add(1);
            if (i >= frames.size() || failed.load() || _cancel.load()) return;
            const fs::path& f = frames[i];
            std::vector<fs::path> to((size_t)in.packed_lenses);
            for (int k = 0; k < in.packed_lenses; k++)
                if (in.active_lens < 0 || in.active_lens == k)
                    to[(size_t)k] = fs::path(images) / ("cam" + std::to_string(k)) /
                                    f.filename();
            const fs::path& last = in.active_lens < 0 ? to.back() : to[(size_t)in.active_lens];
            std::error_code fec;
            if (fs::exists(last, fec) || split_packed_image(f, to, 1)) {
                fs::remove(f, fec);
                continue;
            }
            std::lock_guard<std::mutex> lk(mu);
            if (!failed.exchange(true))
                error = fmt(lmsg::err_packed_split_failed, {f.string()});
        }
    };
    const unsigned cores = spirula::hardware_threads();
    const int threads = (int)std::clamp<unsigned>(
        _frame_threads > 0 ? (unsigned)_frame_threads : cores ? cores : 1u, 1u, 8u);
    std::vector<std::thread> pool;
    for (int t = 1; t < threads; t++) pool.emplace_back(worker);
    worker();
    for (std::thread& t : pool) t.join();
    if (failed.load()) return false;
    if (_cancel.load()) {
        error = lmsg::err_cancelled.get();
        return false;
    }
    log(fmt(lmsg::packed_frames_split, {images}), /*detail=*/false);
    return true;
}

// ---------------------------------------------------------------------------
// Masks
// ---------------------------------------------------------------------------

// Written into the destination when the fold flipped what it read, so a second
// run over the same folder does not flip an already-flipped mask.
static const char* kFlippedMarker = ".spirula-mask-convention";

static void record_mask_outputs(const PrepJob& job, const std::string& images,
                                const std::string& masks, const std::string& merge_from,
                                const std::vector<fs::path>& files) {
    const fs::path root = fs::path(job.workspace) / "masks";
    if (!owned::under(masks, root)) return;
    if (!merge_from.empty() && fs::path(merge_from) == fs::path(masks)) {
        owned::drop_on_move(root, masks);
        return;
    }
    owned::Sources sources;
    for (const fs::path& file : files) {
        const fs::path rel = under_root(file, images).parent_path();
        const fs::path dir = rel.empty() ? fs::path(masks) : fs::path(masks) / rel;
        auto& reads = sources[dir];
        reads.push_back(file);
        if (!merge_from.empty()) {
            const fs::path mask = fs::path(merge_from) / rel / (file.stem().string() + ".png");
            std::error_code ec;
            if (fs::is_regular_file(mask, ec)) reads.push_back(mask);
        }
    }
    owned::add_sources(root, sources);
}

bool DatasetPrep::generate_masks(const PrepJob& job, const PrepInput& in,
                                 const std::string& images,
                                 const std::string& masks,
                                 const std::string& merge_from, bool features,
                                 bool train, bool& folded, std::string& error) {
    if (!backends().builtin_masking) {
        error = lmsg::err_no_builtin_segmentation.get();
        return false;
    }
    if (job.mask_model_path.empty()) {
        error = lmsg::err_mask_model_not_downloaded.get();
        return false;
    }
    return generate_masks_builtin(job, in, images, masks, merge_from, features, train,
                                  folded, error);
}

bool DatasetPrep::generate_masks_builtin(const PrepJob& job, const PrepInput& in,
                                         const std::string& images,
                                         const std::string& masks,
                                         const std::string& merge_from, bool features,
                                         bool train, bool& folded, std::string& error) {
#ifndef SS_BUILD_SAM
    (void)job; (void)in; (void)images; (void)masks; (void)merge_from; (void)features;
    (void)train; (void)folded;
    error = backends().masking_reason;
    return false;
#else
    enter(Stage::Masks, lmsg::stage_masks_builtin.get());

    std::error_code ec;
    // Never the masks themselves: a nested masks/ is only possible for photos
    // read where they are, and those already have masks -- but the guard costs
    // nothing and the alternative is masking a folder of masks.
    std::vector<fs::path> files = own_images(job, in, images, masks);
    if (files.empty()) {
        error = lmsg::err_no_images_to_mask.get();
        return false;
    }
    const fs::path image_root(images);
    // A resumed extraction keeps the numbering recorded when it was written.
    PrepCapture capture = video_capture(job, in, kStreamingFrameExtraction);
    if (job.resume && !job.redo_frames)
        for (const PrepCapture& c : job.recorded_captures)
            if (c.subdir == in.subdir && same_path(c.path, in.path)) capture = c;
    std::vector<int64_t> ids;
    const bool by_stem = in.is_video && !in.is_bag && capture.source_indices() &&
                         frame_ids_from_stems(files, ids);
    if (!by_stem) {
        ids.resize(files.size());
        for (size_t i = 0; i < ids.size(); i++) ids[i] = (int64_t)i;
    }
    // Which camera folder each file belongs to, keyed as the preview keyed a
    // click (SegmentPanel::shown_camera).
    std::vector<std::string> cameras;
    for (const fs::path& f : files)
        cameras.push_back(under_root(f, image_root).parent_path().generic_string());
    // A bag's cameras can run on clocks of their own, so the share of the way
    // through does not find a click's frame; the number each file is named by does.
    std::vector<int64_t> numbers;
    if (in.is_bag)
        for (const fs::path& f : files) numbers.push_back(stem_number(f));

    sam::MaskOptions mo;
    mo.model = job.mask_model_path;
    mo.detector = job.mask_detector_path;
    mo.detector_threshold = job.mask_detector_threshold;
    mo.device = job.device;
    mo.text = train ? job.mask_prompt : "";
    mo.neg_text = train ? job.mask_negative_prompt : "";
    mo.feature_text = features ? job.mask_feature_prompt : "";
    mo.keep_prompted = job.mask_keep_subject;
    mo.dilate_ratio = job.mask_dilate_ratio;
    mo.threshold = job.mask_threshold;
    mo.nms = job.mask_nms;
    mo.detect_every = job.mask_detect_every;
    mo.memory_frames = job.mask_memory_frames;
    const std::vector<MaskClick> clicks =
        train ? clicks_for(job, in) : std::vector<MaskClick>{};
    mo.track_text = in.is_video && job.mask_memory && train && mo.detector.empty();
    mo.video = mo.track_text || !clicks.empty();
    // Packed photo previews count files before the lens split.
    mo.seeds = seeds_from_clicks(
        clicks, cameras, ids, numbers,
        in.is_bag                                            ? ClickMatch::FrameNumber
        : (!in.is_video && in.packed_lenses < 2) || by_stem ? ClickMatch::Id
                                                             : ClickMatch::Position);

    const bool isolated = !job.inference_devices.empty();
    // Nothing named for training still writes masks/ when there is a stencil
    // to put in it, and an all-white one when there is not would be noise.
    const bool write_train = train && (app::mask_has_target(mo) || !in.stencil.empty());
    const bool write_features = features && app::mask_has_features(mo);
    if (!write_train && !write_features) return true;

    // The stencil goes in here rather than in a pass of its own: it is one AND
    // over a mask that is already in memory, against a decode and a re-encode
    // of every PNG on disk (~131 ms per 2880-square fisheye frame).
    StencilRaster stencil;
    const bool fold_stencil = !in.stencil.empty();
    auto build_stencil = [&] {
        stencil.build(in.stencil, image_root, files,
                      [&](const std::string& camera, const app::BorderDetect& d) {
                          const std::string name =
                              camera.empty() ? in.path : camera;
                          if (!in.stencil.for_camera(camera).detect_border) return;
                          if (!d.found) {
                              log(fmt(lmsg::frame_mask_no_border, {name}), false);
                              return;
                          }
                          char pct[16];
                          std::snprintf(pct, sizeof pct, "%.0f",
                                        100.0f * d.kept_fraction);
                          log(fmt(lmsg::frame_mask_border, {name, pct}), false);
                      });
    };
    if (fold_stencil || !train) folded = true;
    if (fold_stencil && !isolated) build_stencil();

    // Without `train` the masks are the input's own, read from `merge_from`
    // (or the mask itself) and folded with the stencil and the sky here.
    const fs::path mask_root(masks), merge_root(merge_from);
    bool flip_base = !train && job.flip_found_masks && !merge_from.empty();
    const bool base_in_place =
        !merge_from.empty() &&
        fs::weakly_canonical(masks, ec) == fs::weakly_canonical(merge_from, ec);
    const fs::path flip_marker = mask_root / kFlippedMarker;
    if (base_in_place && flip_base && fs::exists(flip_marker, ec)) flip_base = false;
    if (!train && base_in_place) log(fmt(lmsg::masks_combined_in_place, {masks}), false);
    // The trainer's mask in the model's frame (`turn` from the stored one):
    // the input's own without `train`, then the stencil. mask_frames folds the
    // sky in after this.
    auto compose = [&](const fs::path& source, const sfm::ExifTransform& turn,
                       sam::Mask& mask, std::string& why) {
        if (!train) {
            const fs::path rel = under_root(source, image_root);
            const fs::path name = rel.parent_path() / (rel.stem().string() + ".png");
            int w = mask.width, h = mask.height;
            spirula::oriented_size(app::inverse_turn(turn).turns_cw, w, h);
            mask.data = app::read_mask_classes(
                ((merge_from.empty() ? mask_root : merge_root) / name).string(), w, h, flip_base);
            mask.width = w;
            mask.height = h;
            app::turn_pixels(turn, 1, mask.data, mask.width, mask.height);
        }
        return !fold_stencil || stencil.apply(source, image_root, mask, why);
    };

    auto probe_size = [](const fs::path& file, int& width, int& height) {
        if (imagefile::handles(file.string())) {
            imagefile::Info info;
            if (!imagefile::probe(file.string(), info).empty()) return false;
            width = info.width; height = info.height;
            return width > 0 && height > 0;
        }
        int channels = 0;
        return stbi_info(file.string().c_str(), &width, &height, &channels) != 0 &&
            width > 0 && height > 0;
    };

    struct Dst {
        fs::path path;       // "" = a mask this run does not make
        bool write = false;  // final publication, not inference demand
    };
    std::vector<size_t> todo;
    std::vector<Dst> todo_dst;
    const bool resume = job.resume && !job.redo_masks;
    const uint64_t budget = isolated ? app::default_worker_memory_bytes() : 0;
    bool pending = false;
    int done = 0;
    try {
        std::vector<Dst> dsts(files.size());
        {
            MaskOutputOwners owners;
            for (size_t i = 0; i < files.size(); ++i) {
                if (isolated && _cancel.load()) { error = lmsg::err_cancelled.get(); return false; }
                const fs::path rel = under_root(files[i], image_root);
                Dst& d = dsts[i];
                d.path = mask_root / rel.parent_path() / (rel.stem().string() + ".png");
                if (isolated) owners.claim(d.path);
                d.write = !(resume && !isolated && fs::exists(d.path, ec));
            }
        }
        if (isolated && resume) {
            HostBytes host(budget);
            std::atomic<size_t> next{0};
            std::atomic<bool> failed{false};
            std::mutex failure_mutex;
            std::string failure;
            auto worker = [&] {
                try {
                    for (size_t i = 0; !failed.load() && !_cancel.load() && (i = next++) < files.size();) {
                        int width = 0, height = 0;
                        Dst* d = &dsts[i];
                        std::error_code fec;
                        if (d->path.empty() || !fs::is_regular_file(d->path, fec)) continue;
                        const auto size = fs::file_size(d->path, fec);
                        if (fec || size < 45) continue;  // Signature, IHDR and IEND alone.
                        if (!probe_size(files[i], width, height))
                            throw std::runtime_error("Cannot size required mask input");
                        d->write = !valid_retained_mask(d->path, size, width, height, host);
                    }
                } catch (const std::exception& e) {
                    std::lock_guard<std::mutex> lock(failure_mutex);
                    if (!failed.exchange(true)) failure = e.what();
                }
            };
            const size_t threads = std::min<size_t>(files.size(),
                std::clamp(spirula::hardware_threads(), 1u, 16u));
            std::vector<std::thread> pool;
            for (size_t t = 1; t < threads; ++t) pool.emplace_back(worker);
            worker();
            for (auto& t : pool) t.join();
            if (failed.load()) throw std::runtime_error(failure);
            if (_cancel.load()) { error = lmsg::err_cancelled.get(); return false; }
        }
        for (size_t i = 0; i < files.size(); ++i) {
            Dst& dst = dsts[i];
            if (dst.write) pending = true;
            else if (!(isolated && mo.video)) {
                ++done;
                continue;
            }
            todo.push_back(i);
            todo_dst.push_back(std::move(dst));
        }
    } catch (const std::exception& e) {
        if (!isolated) throw;
        error = e.what();
        return false;
    }

    if (isolated && !pending) return true;

    record_mask_outputs(job, images, masks, merge_from, files);
    app::MaskFramesJob masking;
    masking.mask = mo;
    const spirula::ImageColor color = in.color.value_or(
        spirula::ImageColor{job.image_gamut, job.image_is_linear});
    masking.gamut = color.gamut;
    masking.linear = color.linear;
    masking.exposure = job.image_exposure;
    masking.train = write_train;
    masking.features = write_features;
    masking.scratch = fs::path(job.workspace) / ".spirula-mask-attempts";
    for (size_t k = 0; k < todo.size(); ++k)
        masking.frames.push_back({files[todo[k]], todo_dst[k].path, ids[todo[k]],
                                  todo_dst[k].write});

    RateLimitedProgress progress(_prog, Stage::Masks, lmsg::noun_images_masked,
                                 _masks_tally);
    auto film = [&](size_t k) {
        FilmFrame f;
        f.name = under_root(masking.frames[k].source, image_root).generic_string();
        f.image_path = masking.frames[k].source.string();
        f.mask_path = masking.frames[k].output.string();
        return f;
    };
    // Worker-made frames the reel reads back once they are published.
    std::vector<char> reload(masking.frames.size(), 0);
    app::MaskFramesSinks sinks;
    sinks.cancel = &_cancel;
    sinks.log = [&](const std::string& line) { log(line); };
    sinks.warn = [&](const std::string& line) { log(line, /*detail=*/false); };
    sinks.compose = [&](size_t k, const sfm::ExifTransform& turn, sam::Mask& mask,
                        std::string& why) {
        return compose(masking.frames[k].source, turn, mask, why);
    };
    sinks.done = [&](const app::MaskFrameDone& d) {
        if (_films.masks) {
            if (d.image)
                _films.masks->add(film(d.index),
                                  _films.masks->wants() ? d.image->data.data() : nullptr,
                                  d.image->width, d.image->height, d.mask->data.data());
            else if (_films.masks->wants(1.0))
                reload[d.index] = 1;
            else
                _films.masks->add(film(d.index));
        }
        // Sequenced deliberately: `update(++done, done == n)` leaves the
        // argument's read of `done` unsequenced against the increment.
        ++done;
        progress.update(done, done == (int)files.size());
    };
    sinks.settled = [&](size_t k) {
        if (reload[k]) _films.masks->add_loaded(film(k));
    };
    try {
        if (isolated) {
            if (fold_stencil) build_stencil();
            masking.workers = app::expand_worker_devices(
                app::parse_worker_devices(job.inference_devices), app::workers_per_gpu());
        }
    } catch (const std::exception& e) {
        error = e.what();
        return false;
    }
    if (!app::mask_frames(masking, sinks, error)) return false;
    if (_cancel.load()) {
        error = lmsg::err_cancelled.get();
        return false;
    }
    if (base_in_place && flip_base) std::ofstream(flip_marker.string());
    return true;
#endif
}


bool DatasetPrep::apply_stencil(const PrepJob& job, const PrepInput& in,
                                const std::string& images,
                                const std::string& masks,
                                const std::string& merge_from,
                                std::string& error) {
    std::error_code ec;
    enter(Stage::Masks, lmsg::stage_frame_mask.get());

    app::FrameStencilRun run;
    run.image_dir = images;
    run.mask_dir = masks;
    run.skip_dirs = {masks};
    for (const fs::path& other : nested_inputs(job, in, images))
        run.skip_dirs.push_back(other.string());
    run.stencil = in.stencil;
    run.merge_dir = merge_from;
    run.flip_merge = job.flip_found_masks && !merge_from.empty();
    // Reading and writing one folder cannot be repeated under a flip: the
    // marker records that it has been done, and travels with the files.
    const bool in_place =
        !merge_from.empty() &&
        fs::weakly_canonical(masks, ec) == fs::weakly_canonical(merge_from, ec);
    const fs::path marker = fs::path(masks) / kFlippedMarker;
    if (in_place) {
        if (run.flip_merge && fs::exists(marker, ec)) run.flip_merge = false;
        log(fmt(lmsg::masks_combined_in_place, {masks}), /*detail=*/false);
    }

    RateLimitedProgress progress(_prog, Stage::Masks, lmsg::noun_images_masked,
                                 _masks_tally);
    app::FrameStencilSinks sinks;
    sinks.cancel = &_cancel;
    sinks.progress = [&](int64_t done, int64_t total) {
        progress.update(done, done == total);
    };
    sinks.resolved = [&](const std::string& camera, const app::FrameMask&,
                         const app::BorderDetect& d) {
        if (!in.stencil.for_camera(camera).detect_border) return;
        const std::string name = camera.empty() ? in.path : camera;
        if (!d.found) {
            log(fmt(lmsg::frame_mask_no_border, {name}), /*detail=*/false);
            return;
        }
        char pct[16];
        std::snprintf(pct, sizeof pct, "%.0f", 100.0f * d.kept_fraction);
        log(fmt(lmsg::frame_mask_border, {name, pct}), /*detail=*/false);
    };

    record_mask_outputs(job, images, masks, merge_from, own_images(job, in, images, masks));
    if (app::apply_frame_stencil(run, sinks, error) < 0) return false;
    if (_cancel.load()) {
        error = lmsg::err_cancelled.get();
        return false;
    }
    if (in_place && job.flip_found_masks) std::ofstream(marker.string());
    return true;
}

void DatasetPrep::fit_shared_borders(PrepJob& job, const std::vector<std::string>& images,
                                     const std::vector<std::string>& masks) {
    struct Member {
        size_t input;
        std::string camera;
        std::vector<std::string> files;
    };
    // Frames of another aspect are another lens, so they fit apart. One lens
    // mode at two sizes is one circle: the fit scales them onto one grid.
    std::map<std::tuple<int, int, int>, std::vector<Member>> groups;   // share, aspect
    for (size_t i = 0; i < job.inputs.size() && i < images.size(); i++) {
        const PrepInput& in = job.inputs[i];
        std::map<std::string, std::vector<std::string>> by_camera;
        bool listed = false;
        for (const auto& [camera, f] : in.stencil_follow) {
            if (!f.share || !in.stencil.for_camera(camera).detect_border) continue;
            if (!listed)
                for (const fs::path& p : own_images(job, in, images[i], masks[i]))
                    by_camera[under_root(p, images[i]).parent_path().generic_string()]
                        .push_back(p.string());
            listed = true;
            const auto it = by_camera.find(camera);
            int w = 0, h = 0;
            if (it == by_camera.end() || !app::image_size(it->second.front(), w, h) ||
                w <= 0 || h <= 0)
                continue;
            const int g = std::gcd(w, h);
            groups[{f.share, w / g, h / g}].push_back({i, camera, it->second});
        }
    }
    bool entered = false;
    for (const auto& [key, members] : groups) {
        if (members.size() < 2 || _cancel.load()) continue;
        if (!entered) enter(Stage::Masks, lmsg::stage_frame_mask.get());
        entered = true;
        std::vector<std::vector<std::string>> captures;
        std::string names;
        for (const Member& m : members) {
            captures.push_back(m.files);
            const PrepInput& in = job.inputs[m.input];
            std::string name = in.subdir.empty() || m.camera.empty() ? in.subdir + m.camera
                                                                    : in.subdir + "/" + m.camera;
            names += (names.empty() ? "" : ", ") + (name.empty() ? in.path : name);
        }
        // Unshrunk: each row applies its own shrink to the one circle.
        app::BorderDetectOptions o;
        o.shrink = 0.0f;
        const app::BorderDetect d = app::detect_fisheye_border(captures, o);
        // Not found together, each row still looks for its own.
        if (!d.found) continue;
        std::vector<app::MaskShape> circles;
        for (const Member& m : members) {
            app::FrameStencil& st = job.inputs[m.input].stencil;
            app::CameraStencil cs = st.for_camera(m.camera);
            circles.push_back(app::shrink_border(d.shape, cs.shrink));
            cs.detect_border = false;
            cs.mask.border = circles.back();
            st.cameras[m.camera] = cs;
        }
        const int w = std::get<1>(key), h = std::get<2>(key);
        char pct[16];
        std::snprintf(pct, sizeof pct, "%.0f",
                      100.0f * app::kept_fraction(circles[0], 512, std::max(1, 512 * h / w)));
        log(fmt(lmsg::frame_mask_border, {names, pct}), /*detail=*/false);
    }
}

}  // namespace gui
