// HeifPhoto.cpp -- see HeifPhoto.h.

#include "app/gui/HeifPhoto.h"

#include "app/FrameMask.h"
#include "app/gui/Subprocess.h"
#include "data/ImageDiscovery.h"
#include "i18n/catalog/Log.h"
#ifdef SS_HAVE_VIDEO
#include "video/Video.h"
#endif

#include <cctype>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <mutex>
#include <thread>

namespace fs = std::filesystem;
namespace lmsg = spirula::i18n::msg::log;

namespace gui {

namespace {

std::string lower_ext(const std::string& path) {
    std::string e = fs::path(path).extension().string();
    for (char& c : e) c = (char)std::tolower((unsigned char)c);
    return e;
}

// "8.1.2-full_build" -> 801, "n7.1" -> 701. 0 for anything else, such as a
// build from git ("N-118000-g..."), which is newer than any release refused.
int version_number(const std::string& v) {
    size_t i = (!v.empty() && v[0] == 'n') ? 1 : 0;
    if (i >= v.size() || !std::isdigit((unsigned char)v[i])) return 0;
    const int major = std::atoi(v.c_str() + i);
    const size_t dot = v.find('.', i);
    const int minor = dot == std::string::npos ? 0 : std::atoi(v.c_str() + dot + 1);
    return major * 100 + minor;
}

// The word after "ffmpeg version", asked once per executable.
std::string ffmpeg_version(const std::string& exe, const std::atomic<bool>& cancel) {
    static std::mutex mu;
    static std::map<std::string, std::string> seen;
    {
        std::lock_guard<std::mutex> lk(mu);
        auto it = seen.find(exe);
        if (it != seen.end()) return it->second;
    }
    std::string first;
    const int rc = run_process({exe, "-version"}, "",
                               [&first](const std::string& line) {
                                   if (first.empty()) first = line;
                               },
                               cancel);
    static const std::string kHead = "ffmpeg version ";
    std::string v;
    if (first.rfind(kHead, 0) == 0) {
        v = first.substr(kHead.size());
        v = v.substr(0, v.find(' '));
    }
    // A cancelled or failed probe is asked again next time, not remembered.
    if (rc != 0) return v;
    std::lock_guard<std::mutex> lk(mu);
    seen[exe] = v;
    return v;
}

// `argv` ends in the file it writes, which a failed run does not leave behind.
// `error` quotes the first line: the later ones only follow from it.
bool run_ffmpeg(const std::vector<std::string>& argv, const std::string& photo,
                const std::atomic<bool>& cancel, std::string& error) {
    const std::string& out = argv.back();
    std::error_code ec;
    fs::remove(out, ec);
    std::string first;
    const int rc = run_process(argv, "",
                               [&first](const std::string& line) {
                                   if (first.empty()) first = line;
                               },
                               cancel);
    if (rc == 0 && fs::exists(out, ec) && fs::file_size(out, ec) > 0) return true;
    fs::remove(out, ec);
    if (rc == kCancelled) {
        error = lmsg::err_cancelled.get();
    } else {
        if (first.empty()) first = "ffmpeg exited with " + std::to_string(rc);
        error = spirula::i18n::format(lmsg::err_heif_convert_failed, {photo, first});
    }
    return false;
}

// The space keeps "wmav1" from passing for "av1".
bool ffmpeg_decodes(const std::string& exe, const std::string& codec,
                    const std::atomic<bool>& cancel) {
    bool found = false;
    run_process({exe, "-v", "error", "-decoders"}, "",
                [&](const std::string& line) {
                    found = found || line.find(" " + codec) != std::string::npos;
                },
                cancel);
    return found;
}

// AVIF keeps alpha as an image of its own, named in the `meta` box up front.
// The filter that puts it back, "" without one; a tiled photo is a stream group.
std::string avif_alpha_filter(const std::string& path) {
    std::string head(1 << 16, '\0');
    std::ifstream f(path, std::ios::binary);
    f.read(head.data(), (std::streamsize)head.size());
    head.resize((size_t)f.gcount());
    if (head.find("auxiliary:alpha") == std::string::npos) return {};
    return head.find("grid") == std::string::npos ? "[0:v:0][0:v:1]alphamerge"
                                                  : "[0:g:0][0:g:1]alphamerge";
}

}  // namespace

bool is_heif_path(const std::string& path) {
    if (image_discovery::is_hidden(path)) return false;
    const std::string e = lower_ext(path);
    return e == ".heic" || e == ".heif" || e == ".hif";
}

bool is_import_only_photo(const std::string& path) {
    if (image_discovery::is_hidden(path)) return false;
    const std::string e = lower_ext(path);
    return e == ".jxl" || e == ".avif" || is_heif_path(path);
}

bool decode_heif_builtin(const std::string& path, int& w, int& h,
                         std::vector<uint8_t>& rgb, std::vector<uint8_t>* exif,
                         std::string& error) {
#ifdef SS_HAVE_VIDEO
    nn::Image im;
    if (!video::decode_heif(path, im, exif, error)) return false;
    w = im.width;
    h = im.height;
    rgb = std::move(im.data);
    return true;
#else
    (void)path; (void)w; (void)h; (void)rgb; (void)exif;
    error = "built without the in-process decoder (-DSS_ENABLE_PATENTED=OFF)";
    return false;
#endif
}

bool ffmpeg_heif_to_jpeg(const std::string& ffmpeg_exe, const std::string& heif,
                         const std::string& jpeg, const std::atomic<bool>& cancel,
                         std::string& error) {
    if (!command_exists(ffmpeg_exe)) {
        error = spirula::i18n::format(lmsg::err_ffmpeg_missing, {ffmpeg_exe});
        return false;
    }
    // Tiled HEIF arrived in 7.0; before it the grid is not put together, and a
    // lone tile is a size nothing downstream can tell from a real photo's.
    const std::string version = ffmpeg_version(ffmpeg_exe, cancel);
    const int n = version_number(version);
    if (n > 0 && n < 700) {
        error = spirula::i18n::format(lmsg::err_ffmpeg_heif_too_old,
                                      {ffmpeg_exe, version});
        return false;
    }
    // One at a time: ffmpeg 8.1 commits 2.6 GB for a 24 MP iPhone grid, and
    // two at once already failed with ENOMEM on a 16 GB machine.
    static std::mutex one_at_a_time;
    std::lock_guard<std::mutex> lk(one_at_a_time);
    // The muxer is named, not guessed from `jpeg`: callers write to a
    // temporary name ("a.jpg.part") that ffmpeg would refuse.
    return run_ffmpeg({ffmpeg_exe, "-nostdin", "-y", "-v", "error", "-i", heif,
                       "-frames:v", "1", "-q:v", "2", "-f", "mjpeg", jpeg},
                      heif, cancel, error);
}

bool ffmpeg_photo_to_png(const std::string& ffmpeg_exe, const std::string& photo,
                         const std::string& png, bool alpha,
                         const std::atomic<bool>& cancel, std::string& error) {
    if (!command_exists(ffmpeg_exe)) {
        error = spirula::i18n::format(lmsg::err_ffmpeg_missing, {ffmpeg_exe});
        return false;
    }
    const bool avif = lower_ext(photo) == ".avif";
    // -xerror: ffmpeg 9.0 retries a cut-off JPEG XL for ever without it.
    std::vector<std::string> argv{ffmpeg_exe, "-nostdin", "-y", "-v", "error",
                                  "-xerror", "-i", photo, "-frames:v", "1"};
    const std::string merge = alpha && avif ? avif_alpha_filter(photo) : "";
    if (!alpha)
        argv.insert(argv.end(), {"-pix_fmt", "rgb24"});
    else if (!merge.empty())
        argv.insert(argv.end(), {"-filter_complex", merge});
    // The PNG is read once and dropped: level 1 writes 33 MP in 0.4 s, not 2.3.
    argv.insert(argv.end(), {"-c:v", "png", "-compression_level", "1",
                             "-f", "image2pipe", png});
    if (run_ffmpeg(argv, photo, cancel, error)) return true;
    if (!cancel.load() && !ffmpeg_decodes(ffmpeg_exe, avif ? "av1" : "jpegxl", cancel))
        error = spirula::i18n::format(lmsg::err_ffmpeg_no_decoder,
                                      {ffmpeg_exe, avif ? "AVIF" : "JPEG XL"});
    return false;
}

bool heif_size(const std::string& path, int& w, int& h) {
#ifdef SS_HAVE_VIDEO
    std::string error;
    return video::probe_heif(path, w, h, error);
#else
    (void)path; (void)w; (void)h;
    return false;
#endif
}

bool load_import_only_photo(const std::string& path, bool builtin,
                            const std::string& ffmpeg_exe, int& w, int& h,
                            std::vector<uint8_t>& rgb, const std::atomic<bool>& cancel,
                            std::string& error) {
    const bool heif = is_heif_path(path);
    if (heif && builtin && decode_heif_builtin(path, w, h, rgb, nullptr, error)) return true;
    const fs::path tmp =
        fs::temp_directory_path() /
        ("spirula-photo-" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) +
         "-" + std::to_string(std::hash<std::thread::id>()(std::this_thread::get_id())) +
         (heif ? ".jpg" : ".png"));
    bool ok = heif ? ffmpeg_heif_to_jpeg(ffmpeg_exe, path, tmp.string(), cancel, error)
                   : ffmpeg_photo_to_png(ffmpeg_exe, path, tmp.string(), false, cancel, error);
    if (ok && !app::load_rgb(tmp.string(), w, h, rgb)) {
        error = spirula::i18n::format(lmsg::err_heif_convert_failed,
                                      {path, "ffmpeg wrote no readable image"});
        ok = false;
    }
    std::error_code ec;
    fs::remove(tmp, ec);
    return ok;
}

}  // namespace gui
