// Pipeline.cpp -- the stages of a run, and `auto`'s ordering of them.
//
// This is the half of the old sfm_main.cpp that is not argument parsing: what
// a stage does, in what order, and what it reports. It lives here so the CLI
// and an in-process front end drive one implementation rather than two
// (docs/notes/sfm-in-process-plan.md).
//
// Every stage still reads and writes the same files, so any one of them can
// still be replaced by COLMAP's equivalent to bisect a failure.

#include "sfm/Pipeline.h"
#include "data/ImageDiscovery.h"
#include "data/Json.h"
#include "data/SelectedImages.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <chrono>
#include <cstring>
#include <exception>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "core/AtomicFile.h"
#include "core/ColorSpace.h"
#include "core/Env.h"
#include "core/HardwareThreads.h"
#include "core/ImageFile.h"
#include "core/RelativePath.h"
#include "sfm/core/Cancel.h"
#include "sfm/core/Events.h"
#include "sfm/core/Exif.h"
#include "sfm/core/Progress.h"
#include "sfm/core/CameraSetup.h"
#include "sfm/core/FeatureCompaction.h"
#include "sfm/core/Log.h"
#include "sfm/core/Features.h"
#include "sfm/core/Image.h"
#include "sfm/core/LensCalibration.h"
#include "sfm/slam/TrackRig.h"
#include "sfm/core/ImageLoader.h"
#include "sfm/core/Manifest.h"
#include "sfm/core/Mask.h"
#include "sfm/core/Matches.h"
#include "sfm/core/SerialWorker.h"
#include "sfm/feature/Matcher.h"
#include "sfm/feature/MatchPartition.h"
#include "sfm/feature/PairSelection.h"
#include "sfm/feature/PairExpansion.h"
#include "sfm/core/Experiment.h"
#include "sfm/core/FeatureCoordinates.h"
#include "sfm/feature/Pairing.h"
#include "sfm/feature/RigPairs.h"
#include "sfm/feature/GpsPairs.h"
#include "sfm/feature/Sift.h"
#include "sfm/feature/Verification.h"
#include "sfm/geometry/TwoView.h"
#include "sfm/map/Assemble.h"
#include "sfm/map/AttitudeGauge.h"
#include "sfm/map/GlobalPositionGpu.h"
#include "sfm/map/GlobalReconstruction.h"
#include "sfm/map/Mapper.h"
#include "sfm/map/MetricGauge.h"
#include "sfm/map/Orient.h"
#include "sfm/map/PathSeed.h"
#include "sfm/map/SensorGauge.h"
#include "sfm/map/Merge.h"

#include "i18n/TimeFormat.h"
#include "i18n/catalog/Data.h"
#include "i18n/catalog/Sfm.h"
#include "i18n/catalog/SfmHelp.h"
#include "sfm/core/WorkspaceLock.h"

namespace fs = std::filesystem;

namespace sfm {

namespace L = sfm::slog;
namespace M = spirula::i18n::msg::sfm;
using sfm::slog::Tag;
using spirula::i18n::format_duration;

bool isImageExt(const std::string& e) {
    std::string s;
    for (char c : e) s += (char)std::tolower((unsigned char)c);
    return s == ".jpg" || s == ".jpeg" || s == ".png" || s == ".bmp" || s == ".tga" ||
           s == ".ppm" || s == ".pgm" || s == ".exr" || s == ".tif" || s == ".tiff";
}

// macOS AppleDouble sidecars (`._<name>`, written on exFAT / NTFS / SMB) keep
// the original's extension, so `._00333.jpg` enumerates as an image and
// `._00168.bin` stops the reconstruction on a magic the reader cannot place.
bool isSidecar(const fs::path& p) {
    return image_discovery::generated_cache(p) || image_discovery::is_hidden(p);
}

// Does `root` hold an image outside `nested`? Reinterpreting `auto DATASET`
// as `auto DATASET/images` is allowed only when it cannot lose one: otherwise
// a capture of two folders loses half, under names the trainer cannot resolve.
bool holdsImagesOutside(const fs::path& root, const fs::path& nested) {
    return image_discovery::holds_images_outside(root, nested, [](const fs::path& p) {
        return isImageExt(p.extension().string()) && !isSidecar(p);
    });
}

// Path of `p` relative to the directory it was enumerated from. NOT
// fs::relative(): it resolves symlinks, so a directory of symlinked images
// relativizes to "../.." and `extract` writes features outside -o.
fs::path relativeTo(const fs::path& p, const fs::path& root) {
    fs::path r = root;
    // "dir/" iterates to "dir/x.jpg" but has a trailing empty element, which
    // lexically_relative would mismatch into "../x.jpg". Drop it.
    if (!r.empty() && r.filename().empty()) r = r.parent_path();
    return p.lexically_relative(r);
}

// Wall-clock seconds since an arbitrary epoch, for the stage timings `auto`
// reports.
double now() {
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}

// Mean/median reprojection error over a reconstruction's observations. The one
// number that says whether a model is sane; reported by both `map` and `auto`.
void reprojStats(const Reconstruction& rec, const std::vector<FeatureSet>& feats,
                        double& mean, double& median, size_t& nobs) {
    std::vector<double> e;
    for (const auto& kv : rec.points3D)
        for (const TrackElement& t : kv.second.track) {
            auto img = rec.images.find(t.image_id);
            if (img == rec.images.end() || !img->second.registered) continue;
            auto cam = rec.cameras.find(img->second.camera_id);
            if (cam == rec.cameras.end()) continue;
            Vec3 pc = mul(img->second.pose.R, kv.second.xyz) + img->second.pose.t;
            if (pc.z <= 0) continue;
            Vec2 px = cam->second.project(pc);
            const Keypoint& k = feats[t.image_id].keypoints[t.point2D_idx];
            e.push_back(std::hypot(px.x - k.x, px.y - k.y));
        }
    nobs = e.size();
    mean = median = 0;
    if (e.empty()) return;
    double s = 0;
    for (double v : e) s += v;
    mean = s / e.size();
    std::nth_element(e.begin(), e.begin() + e.size() / 2, e.end());
    median = e[e.size() / 2];
}

// Sample an RGB color at every keypoint from the (already decoded) source image
// and store it in the feature set, so the point cloud can be colored without a
// second decode pass. No-op if the image was decoded without color.
void sampleFeatureColors(FeatureSet& fs, const GrayImage& img) {
    if (!img.hasColor()) return;
    fs.colors.resize((size_t)fs.count() * 3);
    for (uint32_t i = 0; i < fs.count(); i++)
        sampleColor(img, fs.keypoints[i].x, fs.keypoints[i].y, &fs.colors[(size_t)i * 3]);
}

// Put a freshly extracted set into the source image's frame and attach what
// EXIF said about the camera. Called once per image, after anything that
// indexes the *decoded* image (colors, masks) is done.
void finishFeatures(FeatureSet& fs, const GrayImage& img, bool colmap_corners) {
    scaleKeypoints(fs, img.orig_width, img.orig_height);
    if (colmap_corners) shiftKeypoints(fs, 0.5f, 0.5f);
    fs.exif_focal = exifFocalPx(img.exif, fs.width, fs.height);
    fs.exif_camera = exifCameraKey(img.exif, fs.width, fs.height);
    fs.exif_orientation = (uint8_t)img.exif.orientation;
}

// Why a metric fit was refused, with the numbers, so one line is a complete
// bug report.
std::string metricReason(const MetricFit& f) {
    switch (f.reason) {
        case MetricFail::Pairs:
            return spirula::i18n::format(M::metric_fail_pairs, {(long long)f.n});
        case MetricFail::Distinct:
            return spirula::i18n::format(
                M::metric_fail_distinct,
                {(long long)f.distinct, (long long)f.n, (long long)metricMinDistinct(f.flat)});
        case MetricFail::Spread:
            return spirula::i18n::format(M::metric_fail_spread, {L::num(f.spread, 3)});
        case MetricFail::Inliers:
            return spirula::i18n::format(M::metric_fail_inliers,
                                {L::num(f.max_error, 3), (long long)f.inliers,
                                 (long long)f.n});
        case MetricFail::Collinear:
            return spirula::i18n::format(
                M::metric_fail_collinear,
                {L::num(100.0 * f.perp_frac, 2), L::num(100.0 * kMetricMinPerpFraction, 1),
                 L::num(f.perp_frac > 0 ? 1.0 / f.perp_frac : 0.0, 0)});
        case MetricFail::Tilted:
            return spirula::i18n::format(
                M::metric_fail_tilted,
                {L::num(f.T.scale, 4), L::num(f.scale_3d > 0 ? f.T.scale / f.scale_3d : 0.0, 1),
                 L::num(f.scale_3d, 4)});
        case MetricFail::None: break;
    }
    return {};
}


static void logLensPlan(const LensPlan& p) {
    const std::string lens = p.lens.lens, model = camInfo(p.model).cli_name;
    if (p.use == LensUse::Used) {
        const std::vector<double>& v = p.fit.params;
        L::out(Tag::Run, M::lens_calib_used,
               {p.prefix, lens, p.source, model, L::num(v[0], 2), L::num(v[1], 2), L::num(v[2], 2),
                L::num(v[3], 2), L::num(p.fit.max_px, 2)});
        return;
    }
    std::string why;
    switch (p.use) {
        case LensUse::Override: why = M::lens_skip_override.get(); break;
        case LensUse::DatasetWide: why = M::lens_skip_dataset.get(); break;
        case LensUse::Model: why = spirula::i18n::format(M::lens_skip_model, {model}); break;
        case LensUse::Size:
            why = spirula::i18n::format(M::lens_skip_size,
                                        {(long long)p.width, (long long)p.height,
                                         (long long)p.lens.width, (long long)p.lens.height});
            break;
        case LensUse::NoImages: why = M::lens_skip_images.get(); break;
        case LensUse::Off: why = M::lens_skip_off.get(); break;
        case LensUse::Used: break;
    }
    L::out(Tag::Run, M::lens_calib_skipped, {p.prefix, lens, p.source, why});
}

// A photo's own calibration, in the words a video's gets (logLensPlan).
static void logPhotoLensPlan(const PhotoLensPlan& p) {
    const std::string model = camInfo(p.model).cli_name, cam = "camera " + std::to_string(p.camera);
    if (p.use == LensUse::Used) {
        const std::vector<double>& v = p.fit.params;
        L::out(Tag::Match, M::lens_calib_used,
               {cam, p.lens.lens, p.image, model, L::num(v[0], 2), L::num(v[1], 2), L::num(v[2], 2),
                L::num(v[3], 2), L::num(p.fit.max_px, 2)});
        return;
    }
    const std::string why = p.use == LensUse::Override      ? M::lens_skip_override.get()
                            : p.use == LensUse::Off         ? M::lens_skip_off.get()
                            : p.use == LensUse::DatasetWide ? M::lens_skip_dataset.get()
                                                            : spirula::i18n::format(M::lens_skip_model, {model});
    L::out(Tag::Match, M::lens_calib_skipped, {cam, p.lens.lens, p.image, why});
}

SensorCaptures loadSensorCaptures(const SfmConfig& cfg, bool verbose) {
    SensorCaptures out;
    // --sensor-gauge none is the IMU's off switch; the GPS log is --metric-gps's.
    const bool imu_on = cfg.sensor_gauge != "none";
    for (const TelemetryInput& in : cfg.telemetry_inputs) {
        const bool imu = in.imu && imu_on;
        if ((!imu && !in.gps) || in.path.empty()) continue;
        Telemetry t;
        std::string err;
        const bool read = telemetry_read(in.path, t, err);
        if (!read || t.empty()) {
            // A video with no sensors is still a capture when a track covers it.
            if (!read || in.track.empty())
                L::warn(Tag::Orient, M::sensor_file_bad, {in.path, err.empty() ? "-" : err});
            continue;
        }
        if (!imu) {
            t.gyro.clear();
            t.accel.clear();
            t.magnet.clear();
            t.gravity.clear();
            t.orientation.clear();
        }
        if (!in.gps) t.gps.clear();
        if (t.empty()) continue;
        const TelemetryCheck c = telemetry_check(t);
        auto lc = std::make_unique<LoadedCapture>();
        if (!lc->timeline.init(t, c, err)) {
            L::warn(Tag::Orient, M::sensor_file_bad, {in.path, err});
            continue;
        }
        lc->cap.prefix = in.prefix;
        lc->cap.path = in.path;
        lc->cap.camera = t.camera;
        lc->cap.fps = in.fps > 0 ? in.fps : t.video_fps;
        lc->cap.time_offset = in.time_offset;
        // A video cut from a longer recording starts seconds into its log,
        // which only its track has searched for; a small offset is refitted.
        double cut = 0;
        if (!in.track.empty() && slam::trackClockOffset(in.track, cut) && std::fabs(cut) > 0.25)
            lc->cap.time_offset += cut;
        lc->cap.readout = t.frame_readout;
        // The file's stamps count its own frames: not ones re-timed by hand.
        if (!(in.fps > 0) || std::fabs(in.fps - t.video_fps) < 1e-6 * t.video_fps)
            lc->cap.frame_times = t.frame_times;
        lc->cap.timeline = &lc->timeline;
        lc->cap.carrier = t.carrier;
        L::out(Tag::Orient, M::sensor_file,
               {in.path, t.camera.empty() ? "?" : t.camera, L::num(c.gyro.rate_hz, 0),
                L::num(c.accel.rate_hz, 0), L::num(c.orientation.rate_hz, 0),
                (long long)c.gps_distinct, L::num(c.gps_path_m, 0)});
        if (!(lc->cap.fps > 0)) {
            L::warn(Tag::Orient, M::sensor_file_no_fps, {in.path});
            continue;
        }
        if (verbose)
            for (const std::string& w : c.warnings) L::err_raw(Tag::Orient, w);
        out.loaded.push_back(std::move(lc));
    }
    return out;
}


std::vector<TrackFile> loadTracks(const SfmConfig& cfg) {
    std::vector<TrackFile> out;
    for (const TelemetryInput& in : cfg.telemetry_inputs) {
        if (in.track.empty()) continue;
        TrackFile tf;
        tf.prefix = in.prefix;
        std::string err;
        if (!slam::readTrajectory(in.track, tf.track, err)) {
            L::warn(Tag::Run, M::track_file_bad, {in.track, err});
            continue;
        }
        // The chunks the run goes by (--track-use); the lens the track found
        // stands whichever they are.
        size_t chunks = 0, used = 0;
        for (size_t c = 0; c < tf.track.chunks.size(); c++) {
            const slam::TrackedChunk& ch = tf.track.chunks[c];
            if (ch.first == SIZE_MAX) continue;
            chunks++;
            const bool firm = (tf.track.lens_from_file || tf.track.ranged) && ch.metric;
            const bool steady = ch.slips <= 0;
            if (cfg.track_use == "all" || (cfg.track_use != "none" && (firm || (cfg.track_use == "auto" && steady))))
                used++;
            else
                slam::dropChunk(tf.track, c);
        }
        if (used < chunks)
            L::out(Tag::Run, M::track_use_summary,
                   {in.prefix.empty() ? in.track : in.prefix, (long long)used, (long long)chunks, cfg.track_use});
        out.push_back(std::move(tf));
    }
    return out;
}

// A lens the tracker had to find starts the folder's camera, where nothing a
// person gave covers it: a rectilinear one as a focal, a fisheye as the model.
static void applyTrackLenses(CameraSetupOptions& cam, const std::vector<TrackFile>& tracks,
                             const LensFrameSize& frame_size) {
    for (const TrackFile& tf : tracks) {
        // One lens, or lenses with a folder each (a bag's cameras).
        const bool apart = !tf.track.lens_folders.empty();
        if (!apart && (tf.track.lens_cameras.size() != 1 || tf.track.lenses.size() != 1)) continue;
        for (size_t li = 0; li < tf.track.lens_cameras.size(); li++) {
            const Camera& lens = tf.track.lens_cameras[li];
            const std::string prefix = slam::lensPrefix(tf.track, tf.prefix, li);
            bool given = cam.focal > 0 || !cam.params.empty();
            CameraOverride* exact = nullptr;
            for (CameraOverride& o : cam.overrides) {
                if (!detail::cameraPrefixMatches(prefix + "/x", o.prefix)) continue;
                given = given || o.has_focal || !o.params.empty();
                if (o.prefix == prefix) exact = &o;
            }
            // A panorama has no lens to find, whatever an older track fitted to it.
            const CamModel folder_model = exact && exact->has_model ? exact->model : cam.model;
            if (given || lens.width <= 0 || folder_model == CamModel::Equirect) continue;
            int w = 0, h = 0;
            frame_size(prefix, w, h);
            if (w <= 0 || h <= 0) continue;
            const Camera full = slam::scaledCamera(lens, w, h);
            CameraOverride fresh;
            fresh.prefix = prefix;
            CameraOverride& o = exact ? *exact : fresh;
            o.from = FocalFrom::Track;
            if (lens.model == CamModel::OpenCVFisheye) {
                o.has_model = true;
                o.model = CamModel::OpenCVFisheye;
                o.params = {full.fx, full.fy, full.cx, full.cy, full.k1, full.k2, full.k3, full.k4};
            } else {
                o.has_focal = true;
                o.focal = full.focal();
                // Its radial terms too, where the folder's model has them first
                // among its own and nobody set any.
                const CamModel model = o.has_model ? o.model : cam.model;
                const bool radial = model == CamModel::Radial || model == CamModel::OpenCV ||
                                    model == CamModel::FullOpenCV;
                if (lens.model == CamModel::Radial && radial && !o.has_extra && cam.extra.empty()) {
                    o.has_extra = true;
                    o.extra = {full.k1, full.k2};
                }
            }
            if (!exact) cam.overrides.push_back(fresh);
            L::diag(Tag::Run, "[track] %s: lens from the camera track, %s, focal %.1f px of %d, k %.4f %.4f",
                    prefix.empty() ? "." : prefix.c_str(),
                    lens.model == CamModel::OpenCVFisheye ? "fisheye" : "rectilinear", full.focal(), w,
                    full.k1, full.k2);
        }
    }
}

void applyTrackLenses(CameraSetupOptions& cam, const std::vector<TrackFile>& tracks,
                      const std::string& image_dir) {
    applyTrackLenses(cam, tracks, [&](const std::string& prefix, int& w, int& h) {
        std::error_code ec;
        std::vector<fs::path> files;
        for (fs::directory_iterator it(fs::path(image_dir) / prefix, ec), end; !ec && it != end;
             it.increment(ec))
            if (it->is_regular_file(ec) && !isSidecar(it->path())) files.push_back(it->path());
        std::sort(files.begin(), files.end());
        for (const fs::path& f : files)
            if (imageSize(f.string(), w, h) && w > 0 && h > 0) break;
    });
}

void applyFeatureLenses(CameraSetupOptions& cam, const std::vector<TelemetryInput>& inputs,
                        const std::vector<TrackFile>& tracks, const MatchesDatabase& db,
                        const std::vector<FeatureSet>& feats) {
    if (inputs.empty() && tracks.empty()) return;
    // As in auto, take the first readable frame in the lens's own folder.
    std::map<std::string_view, size_t> first;
    for (size_t i = 0; i < db.images.size(); ++i) {
        if (feats[i].width <= 0 || feats[i].height <= 0) continue;
        const std::string_view name = db.images[i].name;
        const auto slash = name.rfind('/');
        first.try_emplace(name.substr(0, slash == name.npos ? 0 : slash), i);
    }
    const LensFrameSize size = [&](const std::string& prefix, int& w, int& h) {
        const auto it = first.find(prefix);
        if (it == first.end()) return;
        w = feats[it->second].width;
        h = feats[it->second].height;
    };
    auto plans = collectLensPlans(inputs, {}, video_lenses, size);
    applyLensPlans(cam, plans);
    for (const LensPlan& p : plans) logLensPlan(p);
    applyTrackLenses(cam, tracks, size);
}

std::unique_ptr<TrackPriors> makeTrackPriors(const std::vector<TrackFile>& tracks,
                                             const MatchesDatabase& db, PriorSource* base,
                                             bool verbose) {
    if (tracks.empty()) return nullptr;
    std::vector<std::string> names;
    names.reserve(db.images.size());
    for (const ImageEntry& im : db.images) names.push_back(im.name);
    auto priors = std::make_unique<TrackPriors>(tracks, names, base);
    if (!priors->trackedImages()) return nullptr;
    if (verbose) {
        size_t chunks = 0;
        for (const auto& c : priors->chunks()) chunks += c.empty() ? 0 : 1;
        L::out(Tag::Run, M::track_loaded,
               {(long long)priors->trackedImages(), (long long)db.images.size(), (long long)chunks});
    }
    return priors;
}

const spirula::i18n::Msg& extrinsicReason(ExtrinsicFail f) {
    switch (f) {
        case ExtrinsicFail::Frames: return M::sensor_calib_fail_frames;
        case ExtrinsicFail::Pairs: return M::sensor_calib_fail_pairs;
        case ExtrinsicFail::Disagree: return M::sensor_calib_fail_disagree;
        case ExtrinsicFail::NoStream: return M::sensor_calib_fail_nostream;
        case ExtrinsicFail::Degenerate: return M::sensor_calib_fail_degenerate;
        case ExtrinsicFail::None: break;
    }
    return M::sensor_calib_fail_pairs;
}

const spirula::i18n::Msg& noScaleReason(SensorNoScale r) {
    switch (r) {
        case SensorNoScale::NotAsked: return M::sensor_no_scale_not_asked;
        case SensorNoScale::ImuWeak: return M::sensor_no_scale_imu_weak;
        case SensorNoScale::GpsRefused: return M::sensor_no_scale_gps_refused;
        case SensorNoScale::OdomWeak: return M::sensor_no_scale_odom_weak;
        case SensorNoScale::Disagree: return M::sensor_no_scale_disagree;
        case SensorNoScale::NoSource:
        case SensorNoScale::None: break;
    }
    return M::sensor_no_scale_no_source;
}

void reportSensorGauge(size_t i, const SensorGaugeResult& r,
                       const std::vector<std::unique_ptr<LoadedCapture>>& caps, bool verbose) {
    const long long model = (long long)i;
    if (r.fail == SensorFail::NoFrames || r.fail == SensorFail::NoTelemetry) {
        L::err(Tag::Orient, M::sensor_declined, {model, M::sensor_fail_frames.get()});
        return;
    }
    if (r.frames_untimed > 0)
        L::err(Tag::Orient, M::sensor_untimed,
               {model, (long long)r.frames_untimed, (long long)(r.frames_untimed + r.frames_timed)});
    for (size_t c = 0; c < r.time_offsets.size() && c < caps.size(); c++)
        if (r.time_offsets[c].found)
            L::err(Tag::Orient, M::sensor_time_offset,
                   {caps[c]->cap.path, L::num(1000.0 * r.time_offsets[c].offset, 1),
                    (long long)r.time_offsets[c].pairs});
    for (const SensorGroupReport& g : r.groups) {
        const std::string name = g.name.empty() ? std::string(".") : g.name;
        if (!g.fit.ok) {
            L::err(Tag::Orient, M::sensor_calib_failed, {name, extrinsicReason(g.fit.reason).get()});
            continue;
        }
        if (verbose) {
            L::err(Tag::Orient, M::sensor_calib,
                   {name, (long long)g.fit.frames, L::num(g.fit.sig_rot_deg, 2),
                    L::num(g.fit.sig_grav_deg, 2)});
            if (g.triples > 0)
                L::err(Tag::Orient, M::sensor_calib_scale,
                       {name, L::num(g.scale, 6), L::num(100.0 * g.scale_sigma, 2),
                        (long long)g.triples, L::num(g.g_norm, 2), L::num(g.g_angle_deg, 1)});
        }
        if (g.fit.mirrored && !g.fit.degenerate)
            L::err(Tag::Orient, M::sensor_calib_mirrored, {name});
        if (g.fit.degenerate) L::err(Tag::Orient, M::sensor_calib_yaw_free, {name});
    }
    if (r.up_from_imu)
        L::out(Tag::Orient, M::sensor_up,
               {model, (long long)r.up.votes, L::num(r.up.spread_deg, 2), (long long)r.up.outliers});
    if (r.fail == SensorFail::NoUp) {
        const auto& why = r.up.votes > 0 ? M::sensor_fail_noup : M::sensor_fail_noup_noimu;
        L::err(Tag::Orient, M::sensor_declined, {model, why.get()});
        return;
    }
    if (r.scale_imu_sigma > 0) {
        int triples = 0;
        double g_norm = 0, g_angle = 0;
        for (const SensorGroupReport& g : r.groups) {
            triples += g.triples;
            if (g.triples > 0 && g.g_norm > 0) { g_norm = g.g_norm; g_angle = g.g_angle_deg; }
        }
        if (r.scale_from_imu || r.disagree)
            L::out(Tag::Orient, M::sensor_scale_imu,
                   {model, L::num(r.scale_imu, 6), L::num(100.0 * r.scale_imu_sigma, 2),
                    (long long)triples, L::num(g_norm, 2), L::num(g_angle, 1)});
        else
            L::err(Tag::Orient, M::sensor_scale_imu_weak,
                   {model, L::num(100.0 * r.scale_imu_sigma, 1), (long long)triples});
    }
    if (r.gps_frames > 0) {
        if (r.gps.ok)
            L::out(Tag::Orient, M::sensor_scale_gps,
                   {model, L::num(r.scale_gps, 6), L::num(100.0 * r.scale_gps_sigma, 2),
                    (long long)r.gps_frames, L::num(r.gps.max_error, 1), (long long)r.gps.inliers,
                    (long long)r.gps.n, L::num(r.gps.rms, 2)});
        else
            L::err(Tag::Orient, M::sensor_scale_gps_failed, {model, metricReason(r.gps)});
    }
    for (size_t k = 0; k < r.gps.track_ids.size() && k < r.gps.track_vertical_offsets.size(); k++) {
        const int track = r.gps.track_ids[k];
        if (track < 0 || (size_t)track >= caps.size()) continue;
        L::out(Tag::Orient, M::sensor_gps_track_altitude,
               {caps[(size_t)track]->cap.path, L::num(r.gps.track_vertical_offsets[k], 3)});
    }
    if (r.odom_tried) {
        if (r.scale_from_odom)
            L::out(Tag::Orient, M::sensor_scale_odom,
                   {model, L::num(r.scale_odom, 6), L::num(100.0 * r.scale_odom_sigma, 2),
                    (long long)r.odom_inliers, (long long)r.odom_intervals,
                    L::num(100.0 * r.odom_spread, 1)});
        else
            L::err(Tag::Orient, M::sensor_scale_odom_weak,
                   {model, (long long)r.odom_inliers, (long long)r.odom_intervals,
                    L::num(100.0 * r.odom_spread, 1)});
    }
    if (r.disagree)
        L::warn(Tag::Orient, M::sensor_disagree, {model, L::num(r.scale_imu, 6), L::num(r.scale_gps, 6)});
    if (!r.applied) return;
    if (!r.metric) {
        L::out(Tag::Orient, M::sensor_up_only,
               {model, L::num(r.T.scale, 4), noScaleReason(r.no_scale).get()});
        return;
    }
    const spirula::i18n::Msg& src = r.scale_from_imu && r.scale_from_gps ? M::sensor_src_both
                                    : r.scale_from_imu                    ? M::sensor_src_imu
                                    : r.scale_from_odom                   ? M::sensor_src_odom
                                                                          : M::sensor_src_gps;
    L::out(Tag::Orient, M::sensor_done,
           {model, src.get(), L::num(r.T.scale, 6), L::num(100.0 * r.scale_sigma, 2),
            L::num(r.tilt_sigma_deg, 2)});
}

// The gauge each model is written in: the video's sensors, else the attitude
// the images record, then a metric reference, else the orient frame -- each
// where it fits. False when a metric frame was asked for and missed.

// ---------------------------------------------------------------------------
// The sensors as priors (sfm/map/SensorPriors.h)
// ---------------------------------------------------------------------------

std::vector<Camera> perImageCameras(const CameraSetup& cs, size_t num_images) {
    std::vector<Camera> percam(num_images);
    for (size_t i = 0; i < num_images && i < cs.ids.size(); i++) {
        auto it = cs.cameras.find(cs.ids[i]);
        if (it != cs.cameras.end()) percam[i] = it->second;
    }
    return percam;
}

// --metric-gps none states no GPS centre factor, so no registration is checked
// against the GPS; positions still propose pairs. Otherwise it sets the factors'
// radius, whether "full" trusts them, and the flat fit.
static SensorPriorOptions sensorPriorOptions(const SfmConfig& cfg) {
    SensorPriorOptions po;
    po.max_dt = cfg.sensor_max_dt;
    po.gps_centres = cfg.metricGps();
    po.gps_max_error = cfg.metricGps() ? cfg.metric_max_error : 0.0;
    po.gps_max_error_frac = cfg.metric_max_error_frac;
    po.trusted_position = cfg.metric_gps == "full";
    po.gps_flat = cfg.metric_gps == "horizontal";
    po.verbose = !cfg.quiet;
    return po;
}

bool isPhoneMake(const std::string& make) {
    std::string m;
    for (char c : make) m += (char)std::tolower((unsigned char)c);
    while (!m.empty() && (m.back() == ' ' || m.back() == '\0')) m.pop_back();
    static const char* const phones[] = {"apple",  "google", "samsung", "huawei", "honor",
                                         "xiaomi", "oneplus", "oppo",   "vivo",   "motorola",
                                         "realme", "nothing"};
    for (const char* p : phones)
        if (m == p) return true;
    return false;
}

MetricGpsChoice resolveMetricGps(const MetricGpsEvidence& e) {
    if (e.positions_file) return {"none", MetricGpsWhy::Positions};
    if (e.telemetry_gps > 0)
        return e.telemetry_dji == e.telemetry_gps
                   ? MetricGpsChoice{"full", MetricGpsWhy::DjiTelemetry}
                   : MetricGpsChoice{"horizontal", MetricGpsWhy::OtherTelemetry};
    // Three fixes is the least a similarity fits; fewer is no GPS worth a mode.
    if (e.exif_fixes >= 3) {
        if (2 * e.exif_phone > e.exif_fixes) return {"horizontal", MetricGpsWhy::ExifPhone};
        if (10 * e.exif_no_alt > e.exif_fixes) return {"horizontal", MetricGpsWhy::ExifNoAltitude};
        return {"full", MetricGpsWhy::ExifAltitude};
    }
    return {"none", MetricGpsWhy::NoGps};
}

MetricGpsEvidence metricGpsEvidence(const SfmConfig& cfg, const SensorCaptures& sensors,
                                    const std::string& imagedir) {
    MetricGpsEvidence e;
    e.positions_file = !cfg.metric_positions.empty();
    for (const auto& lc : sensors.loaded) {
        if (!lc->timeline.hasGps()) continue;
        e.telemetry_gps++;
        const std::vector<TelemetryGps>& fixes = lc->timeline.gpsFixes();
        const bool dji = lc->cap.carrier == TelemetryCarrier::DjiDvtm || lc->cap.carrier == TelemetryCarrier::DjiSrt;
        e.telemetry_dji += dji && std::all_of(fixes.begin(), fixes.end(),
                                              [](const TelemetryGps& g) { return g.has_alt; });
    }
    if (imagedir.empty() || e.positions_file || e.telemetry_gps) return e;
    std::error_code walk, ec;
    for (auto it = fs::recursive_directory_iterator(
             imagedir, fs::directory_options::follow_directory_symlink, walk);
         !walk && it != fs::recursive_directory_iterator(); it.increment(walk)) {
        if (image_discovery::skip_ignored(it)) continue;
        if (!it->is_regular_file(ec) || isSidecar(it->path()) ||
            !isImageExt(it->path().extension().string()))
            continue;
        if (exifPrefixCovers(cfg.exif_gps_off, relativeTo(it->path(), imagedir).generic_string()))
            continue;
        ExifData x = readExif(it->path().string());
        if (!x.has_gps) readSidecarGps(it->path().string(), x);
        if (!x.has_gps) continue;
        e.exif_fixes++;
        e.exif_no_alt += !x.has_alt;
        if (isPhoneMake(x.make)) {
            e.exif_phone++;
            e.phone_make = x.make;
        }
    }
    return e;
}

MetricGpsChoice applyMetricGpsAuto(SfmConfig& cfg, const SensorCaptures& sensors,
                                   const std::string& imagedir) {
    if (cfg.metric_gps != "auto") return {cfg.metric_gps, MetricGpsWhy::Explicit};
    const MetricGpsEvidence e = metricGpsEvidence(cfg, sensors, imagedir);
    const MetricGpsChoice c = resolveMetricGps(e);
    cfg.metric_gps = c.mode;
    switch (c.why) {
        case MetricGpsWhy::Positions: L::out(Tag::Run, M::metric_gps_auto_positions); break;
        case MetricGpsWhy::DjiTelemetry:
            L::out(Tag::Run, M::metric_gps_auto_dji, {(long long)e.telemetry_gps});
            break;
        case MetricGpsWhy::OtherTelemetry:
            L::out(Tag::Run, M::metric_gps_auto_telemetry,
                   {(long long)(e.telemetry_gps - e.telemetry_dji), (long long)e.telemetry_gps});
            break;
        case MetricGpsWhy::ExifAltitude:
            L::out(Tag::Run, M::metric_gps_auto_exif_alt, {(long long)e.exif_fixes});
            break;
        case MetricGpsWhy::ExifNoAltitude:
            L::out(Tag::Run, M::metric_gps_auto_exif_noalt,
                   {(long long)e.exif_no_alt, (long long)e.exif_fixes});
            break;
        case MetricGpsWhy::ExifPhone:
            L::out(Tag::Run, M::metric_gps_auto_exif_phone,
                   {(long long)e.exif_phone, (long long)e.exif_fixes, e.phone_make});
            break;
        case MetricGpsWhy::NoGps:
        case MetricGpsWhy::Explicit: L::out(Tag::Run, M::metric_gps_auto_none); break;
    }
    return c;
}

std::unique_ptr<TelemetryPriors> makeSensorPriors(const SfmConfig& cfg,
                                                  const SensorCaptures& sensors,
                                                  const MatchesDatabase& db,
                                                  const std::vector<uint32_t>& cam_ids) {
    if (sensors.empty() || !(cfg.sensor_verify || cfg.sensor_map || cfg.sensor_pairs))
        return nullptr;
    std::vector<std::string> names;
    names.reserve(db.images.size());
    for (const ImageEntry& im : db.images) names.push_back(im.name);
    auto priors = std::make_unique<TelemetryPriors>(sensors.caps(), names, cam_ids,
                                                    sensorPriorOptions(cfg));
    return priors->timedImages() ? std::move(priors) : nullptr;
}


void reportSensorPriors(const TelemetryPriors& priors) {
    for (size_t c = 0; c < priors.timeOffsets().size(); c++)
        if (priors.timeOffsets()[c].found)
            L::err(Tag::Match, M::sensor_time_offset,
                   {priors.groups().empty() ? std::string("?") : std::to_string(c),
                    L::num(1000.0 * priors.timeOffsets()[c].offset, 1),
                    (long long)priors.timeOffsets()[c].pairs});
    for (const SensorGroupState& g : priors.groups()) {
        if (g.ok)
            L::out(Tag::Match, M::sensor_prior_calib,
                   {g.name, (long long)g.pairs, L::num(g.fit.sig_rot_deg, 2)});
        else
            L::err(Tag::Match, M::sensor_prior_calib_failed,
                   {g.name, (long long)g.pairs, extrinsicReason(g.fit.reason).get()});
    }
}

// Relative rotations from two-view geometry on bearings, over the pairs the
// source can calibrate on, then the source's own hand-eye fit.
void calibrateSensorPriorsFrom(TelemetryPriors& priors, const std::vector<FeatureSet>& feats,
                               const std::vector<std::pair<uint32_t, uint32_t>>& pairs,
                               const std::vector<std::vector<FeatureMatch>>& matches,
                               const std::vector<Camera>& cams, const TwoViewOptions& tvopt,
                               int threads, bool verbose, bool inliers_only,
                               std::vector<PairRotationObs>* calibration = nullptr) {
    std::vector<size_t> use;
    for (size_t p = 0; p < pairs.size() && p < matches.size(); p++)
        if (priors.calibrationPair(pairs[p].first, pairs[p].second) &&
            (int)matches[p].size() >= std::max(30, tvopt.min_num_inliers))
            use.push_back(p);
    // Spread over the capture rather than its first minute: the fit wants
    // every axis turned, and 600 pairs are plenty for a tenth of a degree.
    const size_t kMax = 600;
    if (use.size() > kMax) {
        std::vector<size_t> thin;
        const double step = (double)use.size() / (double)kMax;
        for (size_t k = 0; k < kMax; k++) thin.push_back(use[(size_t)(k * step)]);
        use.swap(thin);
    }
    std::vector<PairRotationObs> obs(use.size());
    std::vector<char> ok(use.size(), 0);
    std::atomic<size_t> next{0};
    auto worker = [&] {
        for (size_t k = next++; k < use.size(); k = next++) {
            const size_t p = use[k];
            const uint32_t i = pairs[p].first, j = pairs[p].second;
            const std::vector<FeatureMatch>& m = matches[p];
            std::vector<Vec3> b1(m.size()), b2(m.size());
            for (size_t q = 0; q < m.size(); q++) {
                b1[q] = cams[i].bearing({feats[i].keypoints[m[q].idx1].x, feats[i].keypoints[m[q].idx1].y});
                b2[q] = cams[j].bearing({feats[j].keypoints[m[q].idx2].x, feats[j].keypoints[m[q].idx2].y});
            }
            TwoViewOptions tvo = tvopt;
            tvo.recover_pose = true;
            // Verified inliers carry no outliers to reject; the homography
            // test still has to say whether the pair has a translation.
            const double sc = 0.5 * (feats[i].pixelScale() + feats[j].pixelScale());
            tvo.ransac.max_error = tvopt.ransac.max_error * sc /
                                   std::max(1.0, 0.5 * (cams[i].focal() + cams[j].focal()));
            if (inliers_only) tvo.ransac.max_num_trials = std::min(tvo.ransac.max_num_trials, 500);
            const TwoViewGeometry g = estimateTwoViewBearing(b1, b2, tvo);
            if (g.config != TwoViewConfig::Uncalibrated || !g.has_pose || g.num_inliers < 30) continue;
            obs[k] = {i, j, g.pose.R};
            ok[k] = 1;
        }
    };
    const unsigned hc = spirula::hardware_threads();
    const int nt = std::max(1, std::min<int>(threads > 0 ? threads : (hc ? (int)hc : 1),
                                             (int)std::max<size_t>(use.size(), 1)));
    std::vector<std::thread> pool;
    for (int t = 0; t < nt; t++) pool.emplace_back(worker);
    for (std::thread& t : pool) t.join();
    std::vector<PairRotationObs> kept;
    for (size_t k = 0; k < obs.size(); k++)
        if (ok[k]) kept.push_back(obs[k]);
    priors.calibrateFromPairs(kept);
    if (calibration) *calibration = std::move(kept);
    if (verbose) reportSensorPriors(priors);
}


void calibrateSensorPriors(TelemetryPriors& priors, const std::vector<FeatureSet>& feats,
                           const std::vector<std::pair<uint32_t, uint32_t>>& pairs,
                           const std::vector<std::vector<FeatureMatch>>& matches,
                           const std::vector<Camera>& cams, const TwoViewOptions& tvopt,
                           int threads, bool verbose, std::vector<PairRotationObs>& calibration) {
    calibrateSensorPriorsFrom(priors, feats, pairs, matches, cams, tvopt, threads, verbose, false,
                              &calibration);
}

uint64_t sensorCalibrationFingerprint(const TelemetryPriors& priors,
                                      const std::vector<FeatureSet>& feats,
                                      const std::vector<Camera>& cams,
                                      const TwoViewOptions& opt) {
    Fingerprint h;
    h.add(priors.calibrationFingerprint());
    h.add(cams.size());
    for (const Camera& c : cams) {
        h.add(c.id);
        h.add(c.model);
        h.add(c.width);
        h.add(c.height);
        h.add(c.pixel_scale);
        double p[16]{};
        packColmap(c, p);
        for (int i = 0; i < camColmapParams(c.model); i++) h.add(p[i]);
    }
    h.add(feats.size());
    for (const FeatureSet& f : feats) h.add(f.pixelScale());
    h.add(opt.min_num_inliers);
    h.add(opt.max_H_inlier_ratio);
    h.add(opt.estimate_homography);
    h.add(opt.ransac.max_error);
    h.add(opt.ransac.confidence);
    h.add(opt.ransac.min_num_trials);
    h.add(opt.ransac.max_num_trials);
    h.add(opt.ransac.min_inlier_ratio);
    h.add(opt.ransac.seed);
    h.add(opt.ransac.lo_iters);
    return h.value;
}

void calibrateSensorPriorsFromDatabase(TelemetryPriors& priors, MatchesDatabase& db,
                                       const std::vector<FeatureSet>& feats,
                                       const std::vector<Camera>& cams,
                                       const TwoViewOptions& tvopt, int threads, bool verbose) {
    const uint64_t fingerprint = sensorCalibrationFingerprint(priors, feats, cams, tvopt);
    if (db.sensor_calibration && db.sensor_calibration_fingerprint != 0 &&
        db.sensor_calibration_fingerprint == fingerprint) {
        priors.calibrateFromPairs(*db.sensor_calibration);
        if (verbose) reportSensorPriors(priors);
        return;
    }
    L::diag(Tag::Match, "[prior] %s; recalibrating sensors from verified inliers",
            db.sensor_calibration ? "sensor calibration inputs changed or provenance missing" :
                                    "no saved sensor calibration sample (legacy matches or fresh fallback)");
    std::vector<std::pair<uint32_t, uint32_t>> pairs;
    std::vector<std::vector<FeatureMatch>> matches;
    for (const TwoViewMatches& p : db.pairs) {
        if (p.config != (int)TwoViewConfig::Uncalibrated) continue;
        if (!priors.calibrationPair(p.image1, p.image2)) continue;
        pairs.emplace_back(p.image1, p.image2);
        matches.push_back(p.matches.toVector());
    }
    calibrateSensorPriorsFrom(priors, feats, pairs, matches, cams, tvopt, threads, verbose, true,
                              &db.sensor_calibration.emplace());
    db.sensor_calibration_fingerprint = fingerprint;
}


static std::vector<PosedImage> posedImagesOf(const Reconstruction& rec) {
    std::vector<PosedImage> out;
    for (const auto& kv : rec.images)
        if (kv.second.registered) out.push_back({kv.first, kv.second.camera_id, kv.second.pose});
    return out;
}

bool fixGauge(std::vector<Reconstruction>& models, const SfmConfig& cfg,
              const std::string& imagedir, bool verbose,
              std::vector<ModelGauge>& gauge, const SensorCaptures* sensors,
              PriorSource* mapped) {
    const bool gps = cfg.metricGps();
    const bool flat = cfg.metric_gps == "horizontal";
    const bool file = !cfg.metric_positions.empty();
    // A portrait capture's up is 90 degrees off its images'; `apply` already
    // turned the pixels, so only `orient` corrects anything. The tags arrive on
    // the models; a caller that read them off disk calls fillExifOrientations.
    const bool exif_up = cfg.exif_orientation == "orient";
    const bool on_ground = cfg.level == "ground";
    // The frame a model nothing measured is written in: upright on the
    // cameras, then levelled on its ground where one is found.
    auto unmeasured = [&](size_t i, GroundFit& g) {
        const Sim3 T = uprightTransform(models[i], exif_up);
        g = on_ground ? groundTransform(models[i], true, T) : GroundFit{};
        return g.found ? composeSim3(g.T, T) : T;
    };
    std::vector<GroundFit> levelled(models.size());

    // `gauge[i]` is the state, not just the record: `oriented` and `metric` say
    // what a source has already settled, and every source below reads them
    // before touching what an earlier one answered.
    gauge.assign(models.size(), ModelGauge());

    // ---- the video's own sensors -----------------------------------------
    SensorCaptures own;
    if (!sensors) {
        own = loadSensorCaptures(cfg, verbose);
        sensors = &own;
    }
    const std::vector<std::unique_ptr<LoadedCapture>>& loaded = sensors->loaded;
    std::vector<MetricFit> log_fit(models.size());   // the GPS log's, where it was fitted
    if (!loaded.empty() && (cfg.sensor_gauge != "none" || gps)) {
        std::vector<SensorCapture> caps = sensors->caps();
        SensorGaugeOptions opt;
        opt.mode = cfg.sensor_gauge == "auto" ? SensorMode::Auto : SensorMode::Up;
        opt.gps = gps;
        opt.gps_full = cfg.metric_gps == "full";
        opt.gps_max_error = gps ? cfg.metric_max_error : 0.0;
        opt.gps_max_error_frac = cfg.metric_max_error_frac;
        opt.verbose = verbose;
        for (size_t i = 0; i < models.size(); i++) {
            // What a camera track measured, read before anything moves the model.
            MeasuredFrame tracked;
            const bool has_track =
                mapped && mapped->measuredFrame(posedImagesOf(models[i]), tracked);
            const SensorGaugeResult r = fitSensorGauge(models[i], caps, opt);
            reportSensorGauge(i, r, loaded, verbose);
            if (r.gps_frames > 0) log_fit[i] = r.gps;
            double applied_scale = 1.0;
            if (r.applied) {
                applySim3(models[i], r.T);
                applied_scale = r.T.scale;
                gauge[i].oriented = true;
                gauge[i].up = "sensors";
                if (r.metric) {
                    gauge[i].metric = true;
                    gauge[i].scale = r.scale_from_imu && r.scale_from_gps ? "imu+gps"
                                     : r.scale_from_imu                   ? "imu"
                                     : r.scale_from_odom                  ? "odometry"
                                                                         : "gps";
                    gauge[i].scale_sigma = r.scale_sigma;
                    if (r.place_from_gps) gauge[i].origin = r.origin;
                }
            } else if (has_track) {
                const Sim3 T = normalizingTransform(models[i], tracked.up);
                applySim3(models[i], T);
                applied_scale = T.scale;
                gauge[i].oriented = true;
                gauge[i].up = "sensors";
            }
            // The track scaled every frame at its own moment; the sensor frame
            // fits one scale to the kept frames and read 1.7x on a half-hour
            // walk the lens spacing says was right. Only a GPS scale outranks it.
            if (has_track && !(r.applied && r.scale_from_gps)) {
                applySim3(models[i], Sim3{tracked.scale / applied_scale, mat3Identity(), {0, 0, 0}});
                L::out(Tag::Orient, M::metric_tracked,
                       {(long long)i, (long long)tracked.frames, L::num(tracked.scale, 6),
                        r.applied && r.metric ? L::num(applied_scale, 6) : std::string("-")});
                gauge[i].metric = true;
                gauge[i].scale = "track";
                gauge[i].scale_sigma = tracked.spread;
            }
        }
    }

    // ---- the attitude each image records ---------------------------------
    // A model the video's sensors levelled keeps their answer. `north` is what
    // a horizontal fit's heading is compared against.
    std::vector<char> north(models.size(), 0);
    const bool attitude = cfg.orient && cfg.exif_attitude != "none" && !imagedir.empty();
    for (size_t i = 0; i < models.size() && attitude; i++) {
        if (gauge[i].oriented) continue;
        const AttitudeRef ref =
            attitudeRefFromImages(models[i], imagedir, cfg.exif_orientation == "apply",
                                  cfg.exif_attitude_off);
        if (ref.image_ids.empty()) continue;
        const AttitudeFit fit = fitAttitudeGauge(models[i], ref, cfg.exif_attitude == "auto");
        const long long model = (long long)i;
        if (!fit.ok) {
            if (fit.reason == AttitudeFail::Disagree)
                L::warn(Tag::Orient, M::attitude_declined,
                        {model, (long long)fit.up.outliers, (long long)fit.up.votes});
            continue;
        }
        const double guess_deg = extrinsic_detail::angleDeg(
            fit.up.up, meanCameraUp(models[i], exif_up));
        L::out(Tag::Orient, M::attitude_up,
               {model, (long long)ref.image_ids.size(), (long long)ref.registered,
                L::num(fit.up.spread_deg, 2), (long long)fit.up.outliers, L::num(guess_deg, 1)});
        if (fit.north)
            L::out(Tag::Orient, M::attitude_north,
                   {model, (long long)fit.heading.votes, L::num(fit.heading.spread_deg, 2),
                    (long long)fit.heading.outliers});
        else if (fit.north_reason == AttitudeFail::Disagree)
            L::err(Tag::Orient, M::attitude_north_declined,
                   {model, (long long)fit.heading.outliers, (long long)fit.heading.votes});
        applySim3(models[i], fit.T);
        gauge[i].oriented = true;
        gauge[i].up = "attitude";
        north[i] = fit.north;
    }

    // ---- an outside metric reference --------------------------------------
    bool readable = true;
    std::map<std::string, Vec3> positions;
    if (file) {
        std::string err;
        if (!readMetricPositions(cfg.metric_positions, positions, err)) {
            L::fail(Tag::Orient, M::metric_positions_bad, {cfg.metric_positions, err});
            readable = false;
        }
    }
    // The GPS frame the mapper's bundle adjustments held the model in, refitted on its
    // final poses: a refused fit below keeps it rather than the normalized frame. The
    // cameras' guessed up never replaces one a sensor measured.
    auto keepMapped = [&](size_t i) {
        if (!mapped || !gps) return false;
        const GpsFrame f = mapped->factors(posedImagesOf(models[i])).gps;
        const bool guessed = f.up == GpsUp::Cameras;
        if (!f.ok || (guessed && gauge[i].oriented)) return false;
        const double s = std::sqrt(f.A[0] * f.A[0] + f.A[3] * f.A[3] + f.A[6] * f.A[6]);
        applySim3(models[i], Sim3{s, mat3Scale(f.A, 1.0 / s), f.t});
        gauge[i].metric = true;
        gauge[i].scale = "gps";
        gauge[i].origin = mapped->origin();
        gauge[i].oriented = !guessed;
        gauge[i].up = f.up == GpsUp::Imu        ? "sensors"
                      : f.up == GpsUp::Declared ? "level"
                      : f.up == GpsUp::Fitted   ? "gps"
                                                : "cameras";
        L::out(Tag::Orient, M::metric_mapped, {(long long)i, L::num(s, 6), L::num(f.gate, 3)});
        return true;
    };
    for (size_t i = 0; i < models.size() && readable && (gps || file); i++) {
        // A metric sensor frame settles the model; a second reference over it
        // could only disagree with the one already applied. Odometry is outranked.
        if (gauge[i].metric && gauge[i].scale != "odometry") continue;
        MetricRef ref;
        if (file) {
            const MetricPairCounts pc = pairMetricRef(models[i], positions, ref);
            L::out(Tag::Orient, M::metric_matched,
                   {(long long)pc.matched, (long long)(pc.matched + pc.unmatched_model),
                    (long long)pc.unmatched_file});
        } else {
            const MetricGpsCounts gc = metricRefFromGps(models[i], imagedir, ref, cfg.exif_gps_off);
            L::out(Tag::Orient, M::metric_gps_read,
                   {(long long)gc.matched, (long long)(gc.matched + gc.no_gps),
                    (long long)gc.no_alt});
        }
        // Horizontal mode takes the tilt from the caller's up axis, so its fit
        // -- scale, heading and place -- runs in an upright frame. Where a
        // sensor already levelled the model, that frame is the one it is in.
        const Sim3 pre = flat && !gauge[i].oriented ? unmeasured(i, levelled[i]) : Sim3{};
        for (Vec3& c : ref.centres) c = transformPoint(pre, c);
        const MetricFit fit =
            fitMetricGauge(ref, cfg.metric_max_error,
                           flat ? MetricAxes::Horizontal : MetricAxes::Full,
                           cfg.metric_max_error_frac);
        // Applying the identity a refused fit returns would still claim the metre.
        if (!fit.ok) {
            if (keepMapped(i)) continue;
            // A video's frames carry no EXIF fix; their GPS is the log the sensors fitted.
            const MetricFit& why = !file && fit.n == 0 && log_fit[i].n > 0 ? log_fit[i] : fit;
            const bool odom = gauge[i].metric && gauge[i].scale == "odometry";
            L::warn(Tag::Orient, odom ? M::metric_failed_odometry : M::metric_failed,
                    {(long long)i, metricReason(why)});
            continue;
        }
        applySim3(models[i], composeSim3(fit.T, pre));
        gauge[i].metric = true;
        gauge[i].scale = file ? "positions" : "gps";
        gauge[i].scale_sigma = fit.scale_unc;
        gauge[i].origin = ref.origin;
        // Horizontal fits scale, heading and place only, so which way is up is
        // still whatever `pre` left it as: the sensors, or the cameras.
        if (!flat) {
            gauge[i].oriented = true;
            gauge[i].up = file ? "positions" : "gps";
        } else if (levelled[i].found) {
            gauge[i].oriented = true;
            gauge[i].up = "ground";
        } else if (!gauge[i].oriented) {
            gauge[i].up = "cameras";
        }
        L::out(Tag::Orient, M::metric_done,
               {(long long)i,
                spirula::i18n::format(!gps    ? M::metric_source_positions
                                      : flat  ? M::metric_source_gps_flat
                                              : M::metric_source_gps,
                                      {}),
                L::num(fit.T.scale, 6), L::num(fit.max_error, 3), (long long)fit.inliers,
                (long long)fit.n, L::num(fit.rms, 4), L::num(fit.scale_unc, 3),
                L::num(fit.rot_unc_deg, 3)});
        if (!verbose) continue;
        if (flat && north[i])
            L::err(Tag::Orient, M::attitude_vs_gps,
                   {L::num(std::atan2(fit.T.R[3], fit.T.R[0]) * 180.0 / M_PI, 2)});
        // A drifting altitude offset is absorbed by the rotation as a tilt and
        // leaves the RMS looking fine; these two numbers are what show it.
        double e = 0, n = 0, u = 0;
        for (size_t k = 0; k < ref.centres.size(); k++) {
            if (!fit.inlier_mask[k]) continue;
            const Vec3 r = ref.targets[k] - transformPoint(fit.T, ref.centres[k]);
            e += r.x * r.x;
            n += r.y * r.y;
            u += r.z * r.z;
        }
        const double m = std::max(fit.inliers, 1);
        L::err(Tag::Orient, M::metric_axes,
               {L::num(std::sqrt(e / m), 4), L::num(std::sqrt(n / m), 4),
                L::num(std::sqrt(u / m), 4),
                L::num(metricUpDisagreementDeg(models[i]), 2)});
    }

    // ---- whatever no source settled ---------------------------------------
    // The only place that falls back on the cameras' mean up axis, so a model
    // something measured cannot be re-levelled by the guess it replaced.
    std::vector<char> placed(models.size(), 0);
    if (cfg.orient)
        for (size_t i = 0; i < models.size(); i++) {
            if (gauge[i].oriented || gauge[i].metric) continue;
            GroundFit g;
            const Sim3 T = unmeasured(i, g);
            applySim3(models[i], T);
            placed[i] = 1;
            const long long model = (long long)i;
            if (g.found) {
                gauge[i].oriented = true;
                gauge[i].up = "ground";
                L::out(Tag::Orient, M::orient_ground,
                       {model, (long long)std::lround(g.share * 100.0), L::num(T.scale, 4)});
                continue;
            }
            gauge[i].up = exif_up ? "cameras+exif" : "cameras";
            if (on_ground) L::out(Tag::Orient, M::orient_ground_missed, {model});
            else if (verbose) L::err(Tag::Orient, M::orient_done, {model, L::num(T.scale, 4)});
        }

    // A measured up keeps its tilt; only its height is free, unless a
    // reference measured that too (a positions file, GPS altitude).
    const bool height_measured = file || cfg.metric_gps == "full";
    if (cfg.orient && on_ground && !height_measured)
        for (size_t i = 0; i < models.size(); i++) {
            if (placed[i] || !gauge[i].oriented) continue;
            const GroundFit g = groundTransform(models[i], false);
            if (!g.found) continue;
            applySim3(models[i], g.T);
            gauge[i].origin.at.alt_m -= g.T.t.z;   // z = 0 is the ground now
            L::out(Tag::Orient, M::orient_ground_height,
                   {(long long)i, (long long)std::lround(g.share * 100.0)});
        }
    return true;
}

// An EXR's header or a TIFF's ICC profile carries the colour space. Reading
// needs no declaration -- the decoder falls back to the file's own -- but
// --point-color and the reported space both do, so adopt it before any stage.
void adoptFileColorSpace(SfmConfig& cfg, const std::string& imagedir,
                         const std::set<std::string>& seen) {
    if (cfg.image_colors.size() > 1) return;
    const auto color = cfg.image_colors.find(".");
    if (color != cfg.image_colors.end()) {
        cfg.image_gamut = color->second.gamut;
        cfg.image_is_linear = color->second.linear.value_or(false);
    }
    const bool from_root = color != cfg.image_colors.end();
    const bool take_gamut = from_root ? color->second.gamut.empty() : !seen.count("image-gamut");
    const bool take_linear = from_root ? !color->second.linear : !seen.count("image-linear");
    if (!take_gamut && !take_linear) return;
    std::error_code ec, walk;
    for (auto it = fs::recursive_directory_iterator(
             imagedir, fs::directory_options::follow_directory_symlink, walk);
         !walk && it != fs::recursive_directory_iterator(); it.increment(walk)) {
        if (image_discovery::skip_ignored(it)) continue;
        if (!it->is_regular_file(ec)) continue;
        if (!isImageExt(it->path().extension().string()) || isSidecar(it->path()))
            continue;
        imagefile::DeclaredColor d;
        if (!imagefile::declared_color_space(it->path().string(), d)) return;
        if (take_gamut) cfg.image_gamut = d.gamut;
        if (take_linear) cfg.image_is_linear = d.is_linear;
        const std::string name =
            cfg.image_gamut.empty() ? "Rec.709" : cfg.image_gamut;
        if (take_linear)
            L::out(Tag::Run, cfg.image_is_linear ? M::run_file_color_linear
                                                 : M::run_file_color_display,
                   {d.format, name});
        else
            L::out(Tag::Run, M::run_file_gamut_from_file, {d.format, name});
        if (take_gamut && !d.gamut_known)
            L::warn(Tag::Run, M::run_file_gamut_unknown, {d.format});
        return;
    }
}

// What the detectors were shown, and a linear capture that never passed white:
// the give-away of display-encoded pixels read as linear (docs/notes/exr.md).
void reportDecodedLight(const SfmConfig& cfg, const ExtractStats& stats) {
    if (!stats.decoded) return;
    auto stops = [](float gain) {
        char buf[16];
        std::snprintf(buf, sizeof buf, "%+.1f", std::log2(gain));
        return std::string(buf);
    };
    if (cfg.exposure.automatic)
        L::out(Tag::Extract, M::extract_exposure_auto,
               {stops(stats.gain_min), stops(stats.gain_max)});
    else if (cfg.exposure.active())
        L::out(Tag::Extract, M::extract_exposure_fixed, {stops(stats.gain_max)});
    if (cfg.image_is_linear && stats.peak == 1.0f)
        L::warn(Tag::Extract, M::extract_linear_peak_one, {});
}

void reportFeatureCompaction(const FeatureCompactionStats& stats) {
    const double removed_pct =
        stats.original_features ? 100.0 * stats.removedFeatures() / stats.original_features : 0.0;
    L::out(Tag::Map, M::map_feature_compaction,
           {(long long)stats.original_features, (long long)stats.compact_features,
            (long long)stats.removedFeatures(), L::num(removed_pct, 2), (long long)stats.images,
            (long long)stats.zero_feature_images, (long long)stats.pairs,
            (long long)stats.correspondences});
}

// Samples reach the mapper in sRGB, regardless of their source.
void recolorPoints(std::vector<Reconstruction>& models, const SfmConfig& cfg) {
    if (!cfg.point_color && (cfg.point_color_space != "image" || cfg.image_colors.size() > 1))
        return;
    const auto color = cfg.point_color.value_or(spirula::ImageColor{cfg.image_gamut, cfg.image_is_linear});
    const bool linear = color.linear.value_or(false);
    if (colorspace::is_identity(color.gamut, linear)) return;
    for (Reconstruction& m : models)
        for (auto& kv : m.points3D)
            colorspace::from_srgb_inplace(kv.second.rgb, 1, color.gamut, linear);
}

// A COLMAP camera *is* a frame size, and grouping buckets sizes within 2%
// (CameraSetup.h), so give each size in a group its own camera before writing.
// The parameters stay the group's: the images shared them through BA.
void splitCamerasBySize(std::vector<Reconstruction>& models,
                               const std::vector<FeatureSet>& feats) {
    uint32_t next = 0;
    for (const Reconstruction& rec : models)
        for (const auto& kv : rec.cameras) next = std::max(next, kv.first);
    // One id space over all the models: they overlap by design (D41), and a
    // merge keeps the destination's camera for an id both sides use.
    std::map<std::pair<uint32_t, uint64_t>, uint32_t> key2id;
    std::set<uint32_t> kept;  // groups that a first size took the id of
    for (Reconstruction& rec : models) {
        std::map<uint32_t, Camera> cams;
        for (auto& kv : rec.images) {
            Image& im = kv.second;
            if (!im.registered) continue;
            auto c = rec.cameras.find(im.camera_id);
            if (c == rec.cameras.end()) continue;
            int w = c->second.width, h = c->second.height;
            if (im.id < feats.size() && feats[im.id].width > 0 && feats[im.id].height > 0) {
                w = feats[im.id].width;
                h = feats[im.id].height;
            }
            const std::pair<uint32_t, uint64_t> key{
                im.camera_id, ((uint64_t)(uint32_t)w << 32) | (uint32_t)h};
            auto it = key2id.find(key);
            if (it == key2id.end())
                // The group keeps its id for the first size written with it, so
                // a capture of one frame size writes what it always did.
                it = key2id.emplace(
                    key, kept.insert(im.camera_id).second ? im.camera_id : ++next).first;
            if (!cams.count(it->second)) {
                Camera nc = c->second;
                nc.id = it->second;
                nc.width = w;
                nc.height = h;
                cams[nc.id] = nc;
            }
            im.camera_id = it->second;
        }
        if (!cams.empty()) rec.cameras = std::move(cams);
    }
}

// gauge.txt beside the model: whether +Z is up, whether a unit is a metre, and
// where on Earth (0,0,0) is. Plain text and not hidden, because it is as much
// for the user reading the folder as for the viewer that stops guessing an up axis.
void writeGauge(const fs::path& dir, const ModelGauge& g,
                const std::optional<spirula::ImageColor>& point_color) {
    std::ostringstream f;
    if (point_color) {
        f << "point_gamut " << point_color->gamut << "\n";
        f << "point_linear " << (point_color->linear.value_or(false) ? 1 : 0) << "\n";
    }
    f << "# What this model's frame means, from spirula sfm.\n";
    f << "oriented " << (g.oriented ? 1 : 0) << "\n";
    f << "metric " << (g.metric ? 1 : 0) << "\n";
    f << "up " << g.up << "\n";
    f << "scale " << g.scale << "\n";
    if (g.scale_sigma > 0) f << "scale_sigma " << g.scale_sigma << "\n";
    if (g.origin.ok) {
        // 1e-9 degrees is 0.1 mm.
        char buf[128];
        std::snprintf(buf, sizeof buf, "origin_lat %.9f\norigin_lon %.9f\n",
                      g.origin.at.lat_deg, g.origin.at.lon_deg);
        f << "# x east, y north of this WGS-84 point, in metres\n" << buf;
        if (!g.origin.alt.empty()) {
            std::snprintf(buf, sizeof buf, "origin_alt %.3f\n", g.origin.at.alt_m);
            f << buf << "alt_source " << g.origin.alt << "\n";
        }
    }
    const std::string metadata = f.str();
    const fs::path path = dir / "gauge.txt";
    if (!spirula::write_file_atomic(path, metadata.data(), metadata.size()))
        throw std::runtime_error("cannot write model metadata: " + path.string());
}

// rigs.txt beside a model that used one: each member's cam_from_rig as the
// run settled it, in the model's own units -- what a later run could be
// handed back as a manifest's `rotation` / `translation`.
void writeRigs(const fs::path& dir, const Reconstruction& m, const RigTable* rigs) {
    if (!rigs || m.rigs.empty()) return;
    std::ofstream f(dir / "rigs.txt", std::ios::trunc);
    if (!f) return;
    f << "# Rig calibration from spirula sfm, cam_from_rig per member as\n"
         "# rig member reference qw qx qy qz tx ty tz frames spread_deg, in this model's units.\n";
    f.precision(12);
    for (size_t r = 0; r < rigs->rigs.size() && r < m.rigs.size(); r++) {
        const RigSpec& spec = rigs->rigs[r];
        const RigCalib& c = m.rigs[r];
        if (c.ref < 0) continue;
        for (size_t k = 0; k < spec.members.size() && k < c.cam_from_rig.size(); k++) {
            if (!c.established[k]) continue;
            const Quat q = rotationToQuaternion(c.cam_from_rig[k].R);
            const Vec3& t = c.cam_from_rig[k].t;
            f << spec.name << ' ' << spec.members[k].prefix << ' '
              << spec.members[(size_t)c.ref].prefix << ' ' << q[0] << ' ' << q[1] << ' ' << q[2]
              << ' ' << q[3] << ' ' << t.x << ' ' << t.y << ' ' << t.z << ' ' << c.support[k]
              << ' ' << c.spread_deg[k] << "\n";
        }
    }
}

RigTable readRigs(const fs::path& dir, Reconstruction& m) {
    std::ifstream f(dir / "rigs.txt");
    if (!f) return {};
    struct Row {
        std::string member, ref;
        Quat q;
        Vec3 t;
        uint32_t frames = 0;
        double spread = 0;
    };
    std::vector<std::string> order;
    std::map<std::string, std::vector<Row>> rows;
    std::string line;
    while (std::getline(f, line)) {
        if (line.empty() || line[0] == '#') continue;
        std::istringstream ss(line);
        std::string rig;
        Row r;
        if (!(ss >> rig >> r.member >> r.ref >> r.q[0] >> r.q[1] >> r.q[2] >> r.q[3] >> r.t.x >>
              r.t.y >> r.t.z))
            throw std::runtime_error((dir / "rigs.txt").string() + ": cannot read '" + line + "'");
        ss >> r.frames >> r.spread;
        if (!rows.count(rig)) order.push_back(rig);
        rows[rig].push_back(r);
    }
    std::vector<RigDef> defs;
    for (const std::string& name : order) {
        RigDef d;
        d.name = name;
        for (const Row& r : rows[name]) d.members.push_back({r.member});
        defs.push_back(std::move(d));
    }
    uint32_t n = 0;
    for (const auto& kv : m.images) n = std::max(n, kv.first + 1);
    std::vector<std::string> names(n);
    for (const auto& kv : m.images) names[kv.first] = kv.second.name;
    RigTable rigs = buildRigTable(names, defs);
    m.rigs.assign(rigs.rigs.size(), RigCalib{});
    for (size_t r = 0; r < order.size(); r++) {
        const std::vector<Row>& rs = rows[order[r]];
        RigCalib& c = m.rigs[r];
        c.resize(rs.size());
        for (size_t k = 0; k < rs.size(); k++) {
            c.cam_from_rig[k] = {quaternionToRotation(rs[k].q), rs[k].t};
            c.established[k] = 1;
            c.support[k] = rs[k].frames;
            c.spread_deg[k] = rs[k].spread;
            if (rs[k].member == rs[k].ref) c.ref = (int)k;
        }
    }
    return rigs;
}

// Every reconstruction as <dir>/0, <dir>/1, ... (D41) -- COLMAP's layout for a
// view graph that is not connected. `sparse/0` has the most 3D points, so a
// single-model dataset still writes exactly `sparse/0`.
void writeModels(std::vector<Reconstruction>& models, const fs::path& dir,
                 bool verbose, const std::vector<ModelGauge>& gauge, const RigTable* rigs,
                 const std::optional<spirula::ImageColor>& point_color) {
    for (size_t i = 0; i < models.size(); i++) {
        fs::path p = dir / std::to_string(i);
        fs::create_directories(p);
        models[i].updatePointErrors();
        models[i].writeBinary(p.string());
        if (i < gauge.size()) writeGauge(p, gauge[i], point_color);
        writeRigs(p, models[i], rigs);
        if (verbose)
            L::err(Tag::Map, M::map_wrote_model,
                   {(long long)i, (long long)models[i].numRegistered(),
                    (long long)models[i].points3D.size(), p.string()});
    }
    // A re-run that produces fewer models than the last one left numbered
    // directories behind, and `--resume` would read them back as if they were
    // part of this reconstruction. Remove them.
    if (!fs::is_directory(dir)) return;
    for (const auto& e : fs::directory_iterator(dir)) {
        if (!e.is_directory()) continue;
        const std::string name = e.path().filename().string();
        if (name.find_first_not_of("0123456789") != std::string::npos) continue;
        size_t idx = std::stoull(name);
        if (idx < models.size()) continue;
        if (!fs::exists(e.path() / "images.bin")) continue;
        std::error_code ec;
        fs::remove_all(e.path(), ec);
        if (verbose && !ec)
            L::err(Tag::Map, M::map_removed_stale, {e.path().string()});
    }
}

// Distinct images covered by any model. Not the sum of the model sizes: models
// deliberately overlap by up to max_model_overlap images (D41), which is what a
// merge step aligns on, so summing double-counts the joins.
size_t distinctRegistered(const std::vector<Reconstruction>& models) {
    std::set<uint32_t> ids;
    for (const Reconstruction& m : models)
        for (const auto& kv : m.images)
            if (kv.second.registered) ids.insert(kv.first);
    return ids.size();
}

// One line per model beyond the first, so a fragmented capture is visible in
// the summary rather than only in the directory listing.
void printExtraModels(const std::vector<Reconstruction>& models,
                             const std::vector<FeatureSet>& feats) {
    for (size_t i = 1; i < models.size(); i++) {
        double mn = 0, md = 0;
        size_t nobs = 0;
        reprojStats(models[i], feats, mn, md, nobs);
        L::out(Tag::Run, M::map_model_line_error,
               {(long long)i, (long long)models[i].numRegistered(),
                (long long)models[i].points3D.size(), L::num(mn, 3)});
    }
}

// Registration per top-level image sub-folder: one folder per input, and an
// input that contributed nothing is a dataset silently describing half of what
// was handed over. Only printed for more than one folder.
void printFolderCoverage(const std::vector<Reconstruction>& models,
                         const MatchesDatabase& db) {
    auto group_of = [](const std::string& name) {
        size_t slash = name.find('/');
        return slash == std::string::npos ? std::string(".") : name.substr(0, slash);
    };
    std::map<std::string, std::pair<size_t, size_t>> per;  // folder -> {registered, total}
    for (const auto& im : db.images) per[group_of(im.name)].second++;
    if (per.size() < 2) return;
    std::set<uint32_t> ids;
    for (const Reconstruction& m : models)
        for (const auto& kv : m.images)
            if (kv.second.registered) ids.insert(kv.first);
    for (uint32_t id : ids)
        if (id < db.images.size()) per[group_of(db.images[id].name)].first++;
    L::out(Tag::Run, M::sum_per_folder);
    for (const auto& kv : per)
        L::out(Tag::Run, M::sum_folder_line,
               {kv.first, (long long)kv.second.first, (long long)kv.second.second});
    for (const auto& kv : per)
        if (kv.second.first == 0) L::warn(Tag::Run, M::sum_folder_empty, {kv.first});
}

// Map feature names (with or without a photo extension) to photo paths.
static std::map<std::string, std::string> imageStemMap(const std::string& imagedir) {
    std::map<std::string, std::string> stem2name;
    if (imagedir.empty()) return stem2name;
    std::vector<fs::path> photos;
    for (fs::recursive_directory_iterator it(imagedir), end; it != end; ++it) {
        if (image_discovery::skip_ignored(it)) continue;
        if (it->is_regular_file() && isImageExt(it->path().extension().string()) &&
            !isSidecar(it->path()))
            photos.push_back(relativeTo(it->path(), imagedir));
    }
    auto features = featureFileNames(photos);
    for (size_t i = 0; i < photos.size(); ++i)
        stem2name[features[i].replace_extension().generic_string()] = photos[i].generic_string();
    for (auto& photo : photos) {
        const auto name = photo.generic_string();
        stem2name.try_emplace(name, name);
        // Older databases may have stored the stem even for colliding photos.
        stem2name.try_emplace(photo.replace_extension().generic_string(), name);
    }
    return stem2name;
}

std::unique_ptr<ExifGpsPriors> makeExifGpsPriors(const SfmConfig& cfg, const std::string& imagedir,
                                                 const MatchesDatabase& db, const CameraSetup& cams,
                                                 bool verbose) {
    if (imagedir.empty() || !(cfg.sensor_map || cfg.sensor_pairs)) return nullptr;
    const std::map<std::string, std::string> stem2name = imageStemMap(imagedir);
    std::vector<std::optional<Geodetic>> fixes(db.images.size());
    std::vector<char> level_only(db.images.size(), 0);
    int with = 0, no_alt = 0;
    for (size_t i = 0; i < db.images.size(); i++) {
        auto it = stem2name.find(db.images[i].name);
        if (it == stem2name.end() || exifPrefixCovers(cfg.exif_gps_off, it->second)) continue;
        const std::string image = (fs::path(imagedir) / it->second).string();
        ExifData e = readExif(image);
        if (!e.has_gps) readSidecarGps(image, e);
        if (!e.has_gps) continue;
        // As the metric gauge reads it: a fix with no altitude sits at sea level.
        fixes[i] = Geodetic{e.lat_deg, e.lon_deg, e.alt_m};
        with++;
        if (!e.has_alt) no_alt++;
        level_only[i] = !e.has_alt;
    }
    if (!with) return nullptr;
    if (verbose)
        L::out(Tag::Match, M::metric_gps_read,
               {(long long)with, (long long)db.images.size(), (long long)no_alt});
    std::vector<char> level(db.images.size(), 0);
    if (cfg.level_erp)
        for (size_t i = 0; i < level.size() && i < cams.ids.size(); i++) {
            auto it = cams.cameras.find(cams.ids[i]);
            level[i] = it != cams.cameras.end() && it->second.isSpherical();
        }
    return std::make_unique<ExifGpsPriors>(fixes, sensorPriorOptions(cfg), std::move(level),
                                           std::move(level_only));
}

// The unregistered list as a data file, when SS_UNREG_LOG names one: per
// folder, every image no model took. Data only -- names need no translation;
// full coverage writes nothing.
static void writeUnregisteredList(const std::vector<Reconstruction>& models,
                                  const MatchesDatabase& db,
                                  const std::string& imagedir) {
    const char* path = spirula::env("UNREG_LOG");
    if (!path || !*path) return;
    std::set<uint32_t> ids;
    for (const Reconstruction& m : models)
        for (const auto& kv : m.images)
            if (kv.second.registered) ids.insert(kv.first);
    const std::map<std::string, std::string> stem2name = imageStemMap(imagedir);
    std::map<std::string, std::vector<std::string>> missing;
    for (size_t i = 0; i < db.images.size(); i++) {
        if (ids.count(uint32_t(i))) continue;
        std::string name = db.images[i].name;
        const auto stem = stem2name.find(name);
        if (stem != stem2name.end()) name = stem->second;
        const size_t slash = name.find('/');
        missing[slash == std::string::npos ? std::string(".")
                                           : name.substr(0, slash)]
            .push_back(name);
    }
    if (missing.empty()) return;
    std::ofstream f(path, std::ios::trunc);
    if (!f) return;
    size_t unreg = 0;
    for (const auto& kv : missing) unreg += kv.second.size();
    f << "unregistered " << unreg << '/' << db.images.size() << "\n";
    for (const auto& kv : missing) {
        f << '\n' << '[' << (kv.first == "." ? "(root)" : kv.first.c_str())
          << "] " << kv.second.size() << '\n';
        for (const std::string& n : kv.second) f << n << '\n';
    }
}


// What became of the mapper's models: one line, because a capture that comes
// back in several pieces is the case a user has to be able to reason about, and
// the counts say whether that was the view graph's doing or a refused merge.
void printAssembly(const AssembleStats& ast, size_t models, Tag tag) {
    if (!ast.models_in) return;
    const ManagerStats& f = ast.finish;
    L::out(tag, M::map_assembled,
           {format_duration(ast.t_merge + ast.t_ba + ast.t_grow + ast.finishSecs()),
            (long long)ast.models_in,
            (long long)models, (long long)ast.rounds, (long long)ast.merges,
            (long long)ast.merges_refused, (long long)ast.grown_images,
            (long long)f.covered_before, (long long)f.covered_after});
    L::out(tag, M::map_finishing,
           {format_duration(ast.finishSecs()), (long long)f.splits,
            (long long)f.duplicate_splits, (long long)f.reseeded_models,
            (long long)f.dropped_redundant, (long long)f.audited_repaired,
            (long long)f.audited_out, (long long)f.seams_welded});
}

// Flat or bottom-up, per --mapper; flat is the default and what the
// measurements are on. Either way the same schedule assembles the models (D63,
// sfm/map/Assemble.h) -- there is no separate manage stage.
RigTable buildRigs(const MatchesDatabase& db, const SfmConfig& cfg, bool verbose) {
    std::vector<std::string> names;
    names.reserve(db.images.size());
    for (const ImageEntry& im : db.images) names.push_back(im.name);
    RigTable rigs = buildRigTable(names, cfg.rigs);
    if (!verbose) return rigs;
    for (const RigSpec& r : rigs.rigs) {
        size_t full = 0;
        for (const auto& fr : r.frames) {
            bool all = true;
            for (uint32_t img : fr) all = all && img != kNoImage;
            full += all ? 1 : 0;
        }
        std::string members;
        for (const RigMemberDef& m : r.members)
            members += (members.empty() ? "" : ", ") + m.prefix;
        L::out(Tag::Map, M::rig_table,
               {r.name, members, (long long)r.frames.size(), (long long)full,
                r.anyKnownExt() ? M::rig_ext_given.get() : M::rig_ext_estimated.get()});
    }
    return rigs;
}

SequenceTable buildSequences(const MatchesDatabase& db, const SfmConfig& cfg, bool verbose) {
    std::vector<std::string> names;
    names.reserve(db.images.size());
    for (const ImageEntry& im : db.images) names.push_back(im.name);
    SequenceTable seqs = buildSequenceTable(names, cfg.sequences);
    if (!verbose) return seqs;
    for (size_t k = 0; k < seqs.length.size(); k++) {
        size_t images = 0;
        for (int32_t id : seqs.seq) images += id == (int32_t)k ? 1 : 0;
        std::string members;
        for (const std::string& m : seqs.members[k])
            members += (members.empty() ? "" : ", ") + (m.empty() ? std::string(".") : m);
        L::out(Tag::Map, M::sequence_table,
               {(long long)k, members, (long long)images, (long long)seqs.length[k],
                (long long)cfg.overlap});
    }
    return seqs;
}

// A camera track's stretches as models (sfm/map/PathSeed.h), with the bar
// and the live view told: every image of a stretch is placed at once and
// then solved for minutes, so the bar moves by how far each solve has got.
static std::vector<Reconstruction> seedTrackedModels(Mapper& mapper, const TrackPriors& track,
                                                     size_t n_images, const ManagerOptions& mo,
                                                     bool verbose) {
    PathSeedOptions po;
    po.manager = mo;
    po.verbose = verbose;
    po.progress = [](double done) {
        events::progress(Stage::GlobalInitialize, (int64_t)(10000 * done), 10000);
    };
    po.placed = [](uint32_t img) { events::map_placed(img); };
    PathSeedStats st;
    std::vector<Reconstruction> out = seedFollowedPaths(mapper, track, n_images, po, &st);
    if (verbose && st.joined)
        L::out(Tag::Map, M::track_joined, {(long long)(st.joined + st.lots), (long long)st.models});
    return out;
}

std::vector<Reconstruction> runMapper(Mapper& mapper, const MatchesDatabase& db,
                                      const std::vector<FeatureSet>& feats, SfmConfig& cfg,
                                      AssembleStats& ast, const TrackPriors* track) {
    const bool bup = cfg.mapper_mode == "bottom-up" || cfg.mapper_mode == "hierarchical";
    progress::capture_images((uint32_t)feats.size());
    AssembleOptions ao = cfg.assemble;
    ao.verbose = !cfg.quiet;
    std::vector<Reconstruction> models;
    // A camera track's poses start the model: a stretch followed is a
    // reconstruction already. Bottom-up takes them atom by atom, and the
    // global mapper as where its one solve begins (sfm/map/GlobalPaths.h).
    std::vector<Reconstruction> start;

    // ... unless one is firm: in metres and held through every solve, a
    // global solve can only find it again (18 images fewer of one walk).
    bool firm = false;
    if (track && cfg.mapper_mode == "global")
        for (const FollowedStretch& s : track->stretches()) firm = firm || s.firm;
    if (track && !bup && (cfg.mapper_mode != "global" || firm))
        start = seedTrackedModels(mapper, *track, db.images.size(), cfg.manager, !cfg.quiet);
    if (!start.empty()) {
        ao.tag = "map";
        models = assembleModels(mapper, growSeeded(mapper, std::move(start), !cfg.quiet), cfg.manager, ao, ast);
    } else if (cfg.mapper_mode == "global") {
        if (!cfg.quiet) L::out(Tag::Map, M::map_global_start);
        events::stage_begin(Stage::GlobalInitialize, 10000);
        mapper.initializeCameras();
        // View-graph calibration cannot refine fisheye focals.
        for (const auto& camera : mapper.startingCameras()) {
            if (camera.second.isFisheye() &&
                !mapper.options().given_focal_cameras.count(camera.first)) {
                mapper.bootstrapCameras();
                break;
            }
        }
        GlobalReconstructionOptions go;
        go.progress = [](double work) {
            events::progress(Stage::GlobalInitialize, (int64_t)(work * 10000), 10000);
        };
        if (progress::enabled()) go.preview = [](const Reconstruction& model) {
            progress::model(model);
        };
        go.relative.geometry = cfg.twoview;
        go.relative.threads = cfg.threads;
        go.rigs = mapper.rigs();
        go.rotation_priors = mapper.priors();
        go.position_priors = mapper.priors();
        go.sequences = mapper.sequences();
        go.sequence_window = mapper.options().sequence_window;
        go.fixed_focals = mapper.options().given_focal_cameras;
        go.min_triangulation_angle = cfg.mapper.min_tri_angle_deg * M_PI / 180.0;
        go.position_solver = [&](GlobalPositionProblem& problem, const GlobalPositionOptions& options) {
            return solveGlobalPositionGpu(problem, options, cfg.mapper.device, cfg.mapper.device_selector);
        };
        GlobalReconstructionStats gs;
        models = buildGlobalReconstructions(db, feats, mapper.cameraIds(), mapper.startingCameras(),
                                            mapper.options().known_focal_cameras, go, gs);
        if (!gs.rotation_converged) L::warn(Tag::Map, M::map_global_rotation_unconverged);
        if (!cfg.quiet)
            L::out(Tag::Map, M::map_global_initial,
                   {(long long)gs.edges, (long long)gs.tracks, (long long)gs.conflicting,
                    (long long)gs.models});
        if (!cfg.quiet && gs.path_units)
            L::out(Tag::Map, M::map_global_paths,
                   {(long long)gs.path_units, (long long)gs.path_cameras, (long long)gs.cameras});
        if (!cfg.quiet && gs.path_turned)
            L::diag(Tag::Map, "[global] %zu map(s) of the camera track kept its own turns: the rotation average "
                    "disagreed with them", gs.path_turned);
        if (gs.path_contradicted && track) {
            // Built on the track's stretches instead, as the flat mapper builds.
            if (!cfg.quiet) L::out(Tag::Map, M::map_global_yields);
            events::stage_end(Stage::GlobalInitialize);
            start = seedTrackedModels(mapper, *track, db.images.size(), cfg.manager, !cfg.quiet);
            ao.tag = "map";
            models = assembleModels(mapper, start.empty() ? mapper.run(/*wall_budget=*/false)
                                                           : growSeeded(mapper, std::move(start), !cfg.quiet),
                                    cfg.manager, ao, ast);
            if (!models.empty()) sfm::progress::model(models.front(), /*force=*/true);
            return models;
        }
        events::stage_end(Stage::GlobalInitialize);
        events::stage_begin(Stage::Refine);
        if (!models.empty()) progress::model(models.front(), true);
        for (Reconstruction& model : models) model = mapper.refine(model, false, true);
        mapper.claimAll(models);
        ao.tag = "global";
        if (!models.empty()) models = assembleModels(mapper, std::move(models), cfg.manager, ao, ast);
    } else if (!bup) {
        ao.tag = "map";
        models = assembleModels(mapper, mapper.run(), cfg.manager, ao, ast);
    } else {
        ao.tag = "bup";
        BottomUpStats bs;
        BottomUpOptions bo = cfg.bup;
        bo.verbose = !cfg.quiet;
        bo.follow_paths = track != nullptr;
        models = bottomUpReconstruct(mapper, db, feats, bo, cfg.manager, ao, bs);
        ast = bs.assemble;
    }
    // The assembly passes move images between models, so the last snapshot the
    // mapper took is not what came out. Leave the largest result on screen.
    if (!models.empty()) sfm::progress::model(models.front(), /*force=*/true);
    return models;
}

// The finishing passes: one global bundle adjustment per model releasing what
// the mapper held, then optionally another with every image on its own
// intrinsics. src/sfm/README.md, "The finishing passes", has the reasoning.
std::vector<Reconstruction> finishModels(Mapper& mapper,
                                         std::vector<Reconstruction> models,
                                         const SfmConfig& cfg, bool verbose) {
    const double t0 = now();
    const bool prof = MapProf::enabled();
    double polish_s = 0, per_image_s = 0, free_rig_s = 0;
    // Nothing to release is a solve that ends where it started, and a line in
    // the log saying it ran.
    if (cfg.final_principal_point ||
        (cfg.final_extra_params && !cfg.mapper.refine_extra_params)) {
        for (Reconstruction& m : models)
            if (m.numRegistered() >= 2)
                m = mapper.polish(m, cfg.final_principal_point, cfg.final_extra_params);
        if (verbose)
            L::err(Tag::Map, M::map_final_intrinsics,
                   {(long long)models.size(), format_duration(now() - t0)});
        if (prof) polish_s = now() - t0;
    }
    if (cfg.final_per_image_intrinsics) {
        const double t1 = now();
        for (Reconstruction& m : models)
            m = mapper.perImageIntrinsics(m, cfg.final_extra_params);
        if (verbose)
            L::err(Tag::Map, M::map_per_image_done,
                   {(long long)models.size(), format_duration(now() - t1)});
        if (prof) per_image_s = now() - t1;
    }
    if (cfg.final_free_rig && mapper.rigs()) {
        const double t1 = now();
        for (Reconstruction& m : models) m = mapper.releaseRigs(m);
        if (verbose)
            L::err(Tag::Map, M::map_free_rig_done,
                   {(long long)models.size(), format_duration(now() - t1)});
        if (prof) free_rig_s = now() - t1;
    }
    if (prof) {
        const double secs = now() - t0;
        L::diag(Tag::Map,
                "[prof] intrinsics passes %.3f s: shared polish %.3f, per-image %.3f, free rig %.3f, other %.3f",
                secs, polish_s, per_image_s, free_rig_s, secs - polish_s - per_image_s - free_rig_s);
    }
    return models;
}

// Put the real filename back into every model for COLMAP tooling. Walk the
// capture once, not once per partial model.
void resolveImageNames(std::vector<Reconstruction>& models, const std::string& imagedir) {
    if (imagedir.empty()) return;
    const std::map<std::string, std::string> stem2name = imageStemMap(imagedir);
    for (Reconstruction& rec : models)
        for (auto& kv : rec.images) {
            auto it = stem2name.find(kv.second.name);
            if (it != stem2name.end()) kv.second.name = it->second;
        }
}

static const spirula::i18n::Msg& focalSource(const CameraSetup& cs, uint32_t id) {
    const auto it = cs.focal_from.find(id);
    if (cs.held.count(id))
        return it != cs.focal_from.end() && it->second == FocalFrom::Factory ? M::focal_factory_held : M::focal_exact;
    if (cs.focal_measured.count(id)) return M::focal_measured;
    if (!cs.focal_known.count(id)) return cs.focal_given.count(id) ? M::focal_given : M::focal_guessed;
    switch (it == cs.focal_from.end() ? FocalFrom::Unrecorded : it->second) {
        case FocalFrom::Exif: return M::focal_exif;
        case FocalFrom::Factory: return M::focal_factory;
        case FocalFrom::Track: return M::focal_track;
        case FocalFrom::Given: return M::focal_given;
        case FocalFrom::Panorama: return M::focal_panorama;
        case FocalFrom::Unrecorded: break;
    }
    return M::focal_known;
}

// Report the grouping decision, one line per camera. Worth printing in full:
// a wrong --camera-mode is otherwise invisible until the intrinsics come out
// strange, and a mixed-model capture is exactly where it goes wrong.
void printCameraSetup(Tag tag, const CameraSetup& cs,
                      const CameraSetupOptions& sopt, size_t nimages) {
    std::map<uint32_t, size_t> counts;
    for (uint32_t id : cs.ids) counts[id]++;
    L::err(tag, M::match_camera_mode,
           {cameraModeName(cs.mode_used), (long long)cs.count(), (long long)nimages});
    if (cs.mode_switched)
        L::err(tag, M::match_camera_mode_switched,
               {(long long)cs.dim_buckets, (long long)nimages});
    if (cs.size_split_groups)
        L::warn(tag, M::match_camera_size_split, {(long long)cs.size_split_groups});
    if (cs.exif_focal_images)
        L::err(tag, sopt.exif_focal ? M::match_exif_focals : M::match_exif_focals_ignored,
               {(long long)cs.exif_focal_images, (long long)nimages});
    // Capped: --camera-mode image on an internet collection makes one camera
    // per image, and a thousand lines of stderr helps nobody.
    const size_t kMaxLines = 8;
    size_t shown = 0;
    for (const auto& kv : cs.cameras) {
        if (shown++ >= kMaxLines) {
            L::err(tag, M::match_more_cameras, {(long long)(cs.cameras.size() - kMaxLines)});
            break;
        }
        const Camera& c = kv.second;
        L::err(tag, M::match_camera_line,
               {(long long)kv.first, (long long)counts[kv.first], (long long)c.width,
                (long long)c.height, camInfo(c.model).cli_name, c.focal(),
                focalSource(cs, kv.first).get()});
    }
}


// Warn once per distinct (mask, image) size pair that disagrees in *aspect*.
// Differing size is fine -- masks are sampled in uv (D39) -- but a differing
// aspect means a mask cut for another crop, stretched over the wrong content.
void checkMaskShape(const std::string& mask_path, const Mask& m,
                    const std::pair<int, int>& img_dims) {
    static std::set<std::array<int, 4>> warned;
    if (m.empty() || img_dims.first <= 0 || img_dims.second <= 0) return;
    const double am = (double)m.width / m.height;
    const double ai = (double)img_dims.first / img_dims.second;
    if (std::fabs(am - ai) <= 0.01 * ai) return;
    if (!warned.insert({m.width, m.height, img_dims.first, img_dims.second}).second) return;
    L::warn(Tag::Extract, M::extract_mask_aspect,
            {mask_path, (long long)m.width, (long long)m.height,
             (long long)img_dims.first, (long long)img_dims.second});
}

// A mask that drops nearly every keypoint is more often inverted than meant:
// ours is white = keep, some tools export the excluded region instead. A
// warning, not a flip -- an object-centric capture masks away all but the
// object, and only the user knows which they have.
void warnIfMasksLookInverted(const ExtractStats& st) {
    // Over the images this run extracted: a resumed one cannot know what a
    // mask took out of a feature file somebody else wrote.
    const uint64_t before = st.features_new + st.masked_out;
    if (!st.masked_images || before == 0) return;
    const double dropped = (double)st.masked_out / (double)before;
    if (dropped < 0.7) return;
    L::warn(Tag::Extract, M::extract_masks_look_inverted, {(long long)(100.0 * dropped)});
}

namespace {

// The feature files as matching indexes them -- name, size and write time --
// folded into one token, since its leftovers are indices into this set. The
// write time is what sees a RE-extracted image: its size is the same budget.
std::string featureDirDigest(const fs::path& featdir, bool legacy_full_paths = false) {
    std::vector<std::string> rows;
    std::error_code walk, ec;
    for (auto it = fs::recursive_directory_iterator(featdir, walk);
         !walk && it != fs::recursive_directory_iterator(); it.increment(walk)) {
        if (image_discovery::skip_hidden(it)) continue;
        if (!isSidecar(it->path()) && isStoredFeature(*it))
            rows.push_back(
                (legacy_full_paths ? it->path() : relativeTo(it->path(), featdir)).generic_string() +
                ":" +
                std::to_string((uint64_t)fs::file_size(it->path(), ec)) + ":" +
                std::to_string((int64_t)fs::last_write_time(it->path(), ec)
                                   .time_since_epoch()
                                   .count()));
    }
    std::sort(rows.begin(), rows.end());
    uint64_t h = 1469598103934665603ull;   // FNV-1a
    for (const std::string& s : rows)
        for (unsigned char c : s) { h ^= c; h *= 1099511628211ull; }
    char buf[24];
    std::snprintf(buf, sizeof buf, "%016llx.%zu", (unsigned long long)h, rows.size());
    return buf;
}

bool containsImageDirectory(const fs::path& outdir, const fs::path& imagedir) {
    const fs::path out = fs::weakly_canonical(outdir);
    if (!fs::is_directory(out)) return false;
    for (fs::path p = fs::canonical(imagedir); ; p = p.parent_path()) {
        if (fs::equivalent(p, out)) return true;
        if (p == p.root_path()) return false;
    }
}

// Is `feat` a whole feature file that describes `img` as it stands now? By
// mtime: regenerated frames or masks leave the settings identical. Given
// `older`, a whole file with a newer image or mask passes and sets it.
bool featuresAreCurrent(const fs::path& feat, const fs::path& img,
                        const std::string& mask, uint32_t& count,
                        bool* older = nullptr) {
    std::error_code fe, ie, me;
    const auto t = fs::last_write_time(feat, fe);
    if (fe) return false;
    bool stale = t < fs::last_write_time(img, ie) || ie;
    stale = stale || (!mask.empty() && t < fs::last_write_time(mask, me) && !me);
    if (stale && !older) return false;
    if (older) *older = stale;
    return peekFeatures(feat.string(), count);
}

}  // namespace

static std::vector<fs::path> discoverExtractionImages(const fs::path& imagedir,
                                                     const fs::path& maskdir) {
    // Skip a nested mask directory, since masks also have image extensions.
    std::error_code skip_ec;
    const bool skip_masks = !maskdir.empty() && fs::is_directory(maskdir, skip_ec);
    std::vector<fs::path> found;
    for (auto it = fs::recursive_directory_iterator(imagedir, fs::directory_options::follow_directory_symlink);
         it != fs::recursive_directory_iterator(); ++it) {
        if (image_discovery::skip_ignored(it)) continue;
        if (skip_masks && it->is_directory() && fs::equivalent(it->path(), maskdir, skip_ec)) {
            it.disable_recursion_pending();
            continue;
        }
        if (it->is_regular_file() && isImageExt(it->path().extension().string()) &&
            !isSidecar(it->path()))
            found.push_back(relativeTo(it->path(), imagedir));
    }
    return found;
}

std::vector<ExtractionImage> extractionImages(const fs::path& imagedir, const fs::path& maskdir) {
    const auto images = discoverExtractionImages(imagedir, maskdir);
    auto features = featureFileNames(images);
    std::vector<ExtractionImage> rows;
    rows.reserve(images.size());
    for (size_t i = 0; i < images.size(); ++i)
        rows.push_back({images[i].generic_u8string(), std::move(features[i]), 0});
    // Appending or replacing the extension can change the relative order.
    std::sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) {
        return a.feature < b.feature;
    });
    for (size_t i = 0; i < rows.size(); ++i) rows[i].image_id = i;
    std::sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) {
        return a.name < b.name;
    });
    return rows;
}

static bool readExtractionList(const fs::path& file, const fs::path& root,
                               std::vector<fs::path>& images, std::vector<char>& take) {
    size_t row_number = 0;
    auto invalid = [&] {
        auto where = file.u8string();
        if (row_number) where += "[" + std::to_string(row_number - 1) + "]";
        L::fail(Tag::Extract, spirula::i18n::msg::sfmhelp::extract_list_invalid, {where});
        return false;
    };
    const auto& unreadable = spirula::i18n::msg::data::file_unreadable;
    std::error_code ec;
    if (!fs::is_regular_file(file, ec)) {
        L::fail(Tag::Extract, unreadable, {file.u8string()});
        return false;
    }
    try {
        const JsonValue doc = json_parse_file(file.u8string());
        spirula::ImageSelection selection;
        std::string_view previous;
        bool any = false;
        images.reserve(doc.arr.size());
        take.reserve(doc.arr.size());
        for (const auto& row : doc.arr) {
            ++row_number;
            const auto* name = row.find("name");
            const auto* selected = row.find("take");
            if (row.obj.size() != 2 || !name || name->type != JsonValue::Type::String ||
                !selected || selected->type != JsonValue::Type::Bool ||
                std::string_view(name->str) <= previous)
                return invalid();
            previous = name->str;
            selection.add(root, name->str, selected->b);
            auto rel = fs::u8path(name->str);
            if (!isImageExt(rel.extension().u8string()) || image_discovery::ignored_relative(rel) ||
                std::any_of(rel.begin(), rel.end(), image_discovery::is_hidden))
                return invalid();
            images.push_back(std::move(rel));
            take.push_back(selected->b);
            any |= selected->b;
        }
        row_number = 0;
        return any || invalid();
    } catch (const fs::filesystem_error& e) {
        L::fail(Tag::Extract, unreadable, {e.path1().u8string()});
        return false;
    } catch (const std::invalid_argument&) {
        return invalid();
    } catch (const std::runtime_error&) {
        return invalid();
    }
}

static bool plainFeatureParents(fs::path dir, const fs::path& name) {
    if (isFeatureDirectoryLink(dir)) return false;
    for (const auto& part : name.parent_path()) {
        dir /= part;
        const auto status = fs::symlink_status(dir);
        if (!fs::exists(status)) break;
        if (!fs::is_directory(status)) return false;
    }
    return true;
}

static int extractDirectoryImpl(const std::string& imagedir, const fs::path& outdir,
                                const SfmConfig& cfg, ExtractStats& stats, bool reuse,
                                std::vector<fs::path>* trusted, bool reset,
                                const std::function<void()>& on_ready,
                                const fs::path& file_list = {}) {
    if (containsImageDirectory(outdir, imagedir)) {
        L::fail(Tag::Extract, M::extract_output_contains_images, {outdir.string()});
        return 1;
    }
    const SiftOptions& opt = cfg.sift;
    const std::string& maskdir = cfg.mask_dir;
    const fs::path root(imagedir);
    std::vector<fs::path> rels;
    std::vector<char> take;
    if (!file_list.empty()) {
        if (!readExtractionList(file_list, root, rels, take)) return 1;
    } else {
        rels = discoverExtractionImages(root, maskdir);
        if (rels.empty()) {
            L::fail(Tag::Extract, M::extract_no_images, {imagedir});
            return 1;
        }
        std::sort(rels.begin(), rels.end());
    }

    // The full capture determines names even if a collision partner was not sent.
    struct Input { size_t index; int w, h; };
    std::vector<Input> order;
    for (size_t i = 0; i < rels.size(); ++i) {
        if (!take.empty() && !take[i]) continue;
        const fs::path p = root / rels[i];
        int w = 0, h = 0;
        if (!imageSize(p.string(), w, h) || w <= 0 || h <= 0) {
            stats.unreadable++;
            if (!take.empty()) {
                L::fail(Tag::Extract, spirula::i18n::msg::data::file_unreadable, {p.u8string()});
                return 1;
            }
            L::warn(Tag::Extract, M::extract_skipping_file, {p.filename().string()});
            continue;
        }
        order.push_back({i, w, h});
    }
    if (order.empty()) {
        L::fail(Tag::Extract, M::extract_no_decodable, {imagedir});
        return 1;
    }

    // Largest-first so the extractor allocates device buffers exactly once.
    std::stable_sort(order.begin(), order.end(), [](const Input& a, const Input& b) {
        return (int64_t)a.w * a.h > (int64_t)b.w * b.h;
    });
    std::vector<std::string> paths(order.size());
    std::vector<std::pair<int, int>> sorted_dims(order.size());
    for (size_t k = 0; k < order.size(); k++) {
        paths[k] = (root / rels[order[k].index]).string();
        sorted_dims[k] = {order[k].w, order[k].h};
    }

    ImageLoadOptions lopt;
    lopt.max_image_size = cfg.max_image_size;
    lopt.num_threads = cfg.decode_threads;
    lopt.want_color = true;  // sample per-keypoint colors while the image is hot
    lopt.gamut = cfg.image_gamut;
    lopt.is_linear = cfg.image_is_linear;
    if (!cfg.image_colors.empty()) {
        lopt.image_colors = &cfg.image_colors;
        lopt.image_root = fs::path(imagedir);
    }
    lopt.exposure = cfg.exposure;
    lopt.flip_mask = cfg.flip_mask;
    lopt.mask_segment_only = cfg.mask_segment_only;
    lopt.apply_exif_orientation = cfg.exif_orientation == "apply";
    if (cfg.decode_budget_mb > 0)
        lopt.memory_budget_bytes = (size_t)cfg.decode_budget_mb << 20;

    // Resolved up front (D39), in `paths` order, so the decode pool can pick
    // them up -- and so a mask directory matching nothing is reported before
    // the GPU stage burns an hour on unmasked features.
    MaskIndex masks(maskdir);
    if (!maskdir.empty() && !masks.valid())
        L::warn(Tag::Extract, M::extract_mask_dir_missing, {maskdir});
    if (masks.valid()) {
        lopt.mask_paths.assign(paths.size(), std::string());
        for (size_t k = 0; k < paths.size(); k++) {
            const std::string rel = rels[order[k].index].generic_string();
            lopt.mask_paths[k] = masks.find(rel, !file_list.empty());
            if (lopt.mask_paths[k].empty()) {
                stats.unmasked_images++;
                if (stats.first_unmasked.empty()) stats.first_unmasked = rel;
            } else {
                stats.masked_images++;
            }
        }
        L::out(Tag::Extract, M::extract_masks_matched,
               {(long long)stats.masked_images, (long long)paths.size(), maskdir});
        if (stats.masked_images == 0) {
            L::fail(Tag::Extract, M::extract_no_mask_matches,
                    {maskdir, stats.first_unmasked});
            return 1;
        }
        if (stats.unmasked_images)
            L::warn(Tag::Extract, M::extract_some_unmasked,
                    {(long long)stats.unmasked_images, stats.first_unmasked});
    }
    // Where each image's features belong, and what a previous run already put
    // there. The total the bar counts is the capture, not the work left.
    const size_t n_all = paths.size();
    std::vector<fs::path> outs(n_all);
    std::set<fs::path> live;
    const bool replace_link = reset && isFeatureDirectoryLink(outdir);
    const auto names = featureFileNames(rels);
    for (size_t k = 0; k < n_all; k++) {
        const auto& name = names[order[k].index];
        outs[k] = outdir / name;
        if ((!take.empty() && !plainFeatureParents(outdir, name)) ||
            (!replace_link && !canWriteFeatureFile(outs[k]))) {
            L::fail(Tag::Extract, M::extract_not_feature_file, {outs[k].string()});
            return 1;
        }
        if (!reset && take.empty()) live.insert(outs[k]);
    }
    try {
        if (replace_link) fs::remove(outdir);
        else if (take.empty()) sweepStaleFeatures(outdir, live);
    } catch (const fs::filesystem_error& e) {
        L::fail(Tag::Extract, M::extract_failed_file, {e.path1().string(), e.code().message()});
        return 1;
    }
    fs::create_directories(outdir);
    if (on_ready) on_ready();

    events::stage_begin(Stage::Extract, (int64_t)n_all);
    if (reuse) {
        std::vector<size_t> todo;
        for (size_t k = 0; k < n_all; k++) {
            uint32_t count = 0;
            const std::string mask =
                k < lopt.mask_paths.size() ? lopt.mask_paths[k] : std::string();
            bool older = false;
            if (!featuresAreCurrent(outs[k], paths[k], mask, count,
                                    trusted ? &older : nullptr)) {
                todo.push_back(k);
                continue;
            }
            if (older) trusted->push_back(outs[k]);
            stats.reused++;
            stats.features += count;
            stats.images++;
            Event ev;
            ev.kind = Event::Kind::ImageExtracted;
            ev.stage = Stage::Extract;
            ev.done = (int64_t)stats.images;
            ev.total = (int64_t)n_all;
            ev.name = fs::path(paths[k]).filename().string();
            ev.width = sorted_dims[k].first;
            ev.height = sorted_dims[k].second;
            ev.features = count;
            events::emit(ev);
        }
        if (stats.reused) {
            L::out(Tag::Extract, M::extract_reusing,
                   {(long long)stats.reused, (long long)n_all});
            for (size_t i = 0; i < todo.size(); i++) {
                const size_t k = todo[i];
                if (k == i) continue;   // self-move empties a std::string
                paths[i] = std::move(paths[k]);
                sorted_dims[i] = sorted_dims[k];
                outs[i] = std::move(outs[k]);
                if (!lopt.mask_paths.empty()) lopt.mask_paths[i] = std::move(lopt.mask_paths[k]);
            }
            paths.resize(todo.size());
            sorted_dims.resize(todo.size());
            outs.resize(todo.size());
            if (!lopt.mask_paths.empty()) lopt.mask_paths.resize(todo.size());
        }
    }
    if (paths.empty()) {
        events::stage_end(Stage::Extract);
        return 0;
    }

    ImageLoadPlan plan = planImageLoad(sorted_dims, lopt);
    if (opt.verbose)
        L::err(Tag::Extract, M::extract_plan,
               {(long long)paths.size(), (long long)plan.num_threads,
                (long long)plan.window,
                (long long)(((size_t)plan.num_threads * plan.decode_peak_bytes +
                             (size_t)plan.window * plan.held_bytes) >> 20)});

    std::unique_ptr<IFeatureExtractor> ext =
        createFeatureExtractor(cfg.features, opt, cfg.aliked, cfg.loma);
    if (opt.verbose) L::err(Tag::Extract, M::extract_frontend, {ext->name()});
    const bool colmap_corners = experimentInt("SFM_PIXEL_CENTER", 0, 1) != 0;
    // Everything after extract() reads only the image and its features, so it
    // runs on its own thread while the device works on the next image.
    static const std::string kNoPath;
    auto postProcess = [&](size_t k, GrayImage& img, FeatureSet& f) {
        if (colmap_corners) centerExtractedKeypoints(f, cfg.features == "sift");
        if (img.exif_mirror_dropped && !stats.warned_exif_mirror) {
            stats.warned_exif_mirror = true;
            L::warn(Tag::Extract, M::extract_exif_mirror_dropped,
                    {fs::path(paths[k]).filename().string()});
        }
        sampleFeatureColors(f, img);
        uint32_t dropped = 0;
        const std::string& mpath =
            k < lopt.mask_paths.size() ? lopt.mask_paths[k] : kNoPath;
        if (!mpath.empty()) {
            if (img.mask.empty()) {
                stats.mask_unreadable++;
                L::warn(Tag::Extract, M::extract_mask_undecodable,
                        {mpath, fs::path(paths[k]).filename().string()});
            } else {
                // img's own size, not the probed one: `apply` turned both.
                checkMaskShape(mpath, img.mask, {img.orig_width, img.orig_height});
                const uint32_t before = f.count();
                dropped = applyMask(f, img.mask);
                stats.masked_out += dropped;
                // An inverted mask, or one whose keep value is 0, masks
                // an image away entirely -- invisible until the model is
                // short of images. Warn once; the run continues.
                if (before && dropped == before && !stats.warned_empty) {
                    stats.warned_empty = true;
                    L::warn(Tag::Extract, M::extract_mask_empty,
                            {mpath, fs::path(paths[k]).filename().string()});
                }
            }
        }
        // Back to the source file's coordinates (D46), so cameras.bin
        // describes the user's images and not the working copy. Everything
        // reading a keypoint against the decoded image has already run.
        finishFeatures(f, img, colmap_corners);
        fs::create_directories(outs[k].parent_path());
        writeFeatures(outs[k].string(), f);
        stats.features += f.count();
        stats.features_new += f.count();
        stats.images++;
        Event ev;
        ev.kind = Event::Kind::ImageExtracted;
        ev.stage = Stage::Extract;
        ev.done = stats.images;
        ev.total = (int64_t)n_all;
        ev.name = fs::path(paths[k]).filename().string();
        ev.width = img.orig_width;
        ev.height = img.orig_height;
        ev.features = f.count();
        ev.masked = dropped;
        events::emit(ev);
        // The picture the reel draws, from the copy already in hand.
        if (progress::enabled()) {
            fs::path stem = relativeTo(paths[k], imagedir);
            stem.replace_extension();
            progress::thumbnail(stem.generic_string(), img.rgb.data(),
                                img.width, img.height);
        }
    };
    SerialWorker post;  // after postProcess: joined before it goes away
    auto extractOne = [&](size_t k, GrayImage& img, const GrayImage* next) {
        stats.gain_min = stats.decoded ? std::min(stats.gain_min, img.gain) : img.gain;
        stats.gain_max = stats.decoded ? std::max(stats.gain_max, img.gain) : img.gain;
        stats.peak = std::max(stats.peak, img.peak);
        stats.decoded++;
        FeatureSet f = ext->extractAhead(img, next);
        std::vector<float>().swap(img.data);  // the worker needs color, not luma
        post.submit([&postProcess, k, img = std::move(img), f = std::move(f)]() mutable {
            postProcess(k, img, f);
        });
    };
    // One image is held back, so the extractor knows the next one and can
    // queue its device work before finishing this one on the host.
    std::optional<std::pair<size_t, GrayImage>> held;
    loadImagesInOrder(
        paths, plan, lopt,
        [&](size_t k, GrayImage& img) {
            cancel::check();
            if (held) extractOne(held->first, held->second, &img);
            held.emplace(k, std::move(img));
        },
        [&](size_t k, const std::string& err) {
            L::fail(Tag::Extract, M::extract_failed_file,
                    {fs::path(paths[k]).filename().string(), err});
            stats.failed++;
        });
    if (held) {
        cancel::check();
        extractOne(held->first, held->second, nullptr);
    }
    post.finish();
    reportDecodedLight(cfg, stats);
    events::stage_end(Stage::Extract);
    return 0;
}

int extractDirectory(const std::string& imagedir, const fs::path& outdir,
                     const SfmConfig& cfg, ExtractStats& stats, bool reuse,
                     std::vector<fs::path>* trusted, const fs::path& file_list) {
    return extractDirectoryImpl(imagedir, outdir, cfg, stats, reuse, trusted, false, {}, file_list);
}

int loadFeatureDir(const std::string& featdir, const SfmConfig& cfg, bool with_descriptors,
                   std::vector<FeatureSet>& feats, MatchesDatabase& db) {
    // Recursively -- the tree mirrors the image tree -- sorted by name for
    // stable indices. The image name is the relative path without ".bin",
    // which is also COLMAP's convention for `images.bin` names.
    std::vector<fs::path> files;
    std::error_code walk;
    for (auto it = fs::recursive_directory_iterator(featdir, walk);
         !walk && it != fs::recursive_directory_iterator(); it.increment(walk)) {
        if (image_discovery::skip_hidden(it)) continue;
        if (!isSidecar(it->path()) && isStoredFeature(*it))
            files.push_back(it->path());
    }
    std::sort(files.begin(), files.end());
    if (files.size() < 2) {
        L::fail(Tag::Match, M::match_need_two, {featdir});
        return 1;
    }

    // Read in parallel: this is a gigabyte of descriptors on a large capture,
    // and it is pure per-file work with no shared state. Results land by index,
    // so the image order is the sorted file order either way.
    feats.assign(files.size(), FeatureSet());
    db.images.resize(files.size());
    events::stage_begin(Stage::Load, (int64_t)files.size());
    {
        const unsigned hc = spirula::hardware_threads();
        int nt = cfg.threads > 0 ? cfg.threads : (hc > 0 ? (int)hc : 1);
        nt = std::max(1, std::min<int>(nt, (int)files.size()));
        std::atomic<size_t> next{0}, done{0};
        std::mutex err_mtx;
        std::string first_error;  // a bad file must still report itself, not terminate
        std::vector<std::thread> pool;
        const size_t step = std::max<size_t>(1, files.size() / 200);
        for (int t = 0; t < nt; t++)
            pool.emplace_back([&] {
                for (size_t i = next++; i < files.size(); i = next++) {
                    try {
                        feats[i] = readFeatures(files[i].string(), with_descriptors,
                                                /*map=*/true);
                    } catch (const std::exception& e) {
                        std::lock_guard<std::mutex> lk(err_mtx);
                        if (first_error.empty()) first_error = e.what();
                    }
                    const size_t n = ++done;
                    if (n % step == 0 || n == files.size())
                        events::progress(Stage::Load, (int64_t)n, (int64_t)files.size());
                }
            });
        for (std::thread& t : pool) t.join();
        events::stage_end(Stage::Load);
        if (!first_error.empty()) {
            L::err_raw(Tag::Match, first_error);
            return 1;
        }
    }
    for (size_t i = 0; i < files.size(); i++) {
        fs::path rel = relativeTo(files[i], featdir);
        rel.replace_extension();
        db.images[i] = {rel.generic_string(), feats[i].count()};
    }
    return 0;
}

// A plan travels between workspaces. Bind it to actual feature bytes, not
// local timestamps, absolute directories, GPU ordinals or worker counts.
static std::string matchPlanIdentity(const fs::path& dir, const SfmConfig& cfg, PairMode mode,
                                     bool verify, const VerifyCalibration* calib,
                                     const std::vector<FeatureSet>& feats, const MatchesDatabase& db) {
    spirula::Sha256 hash;
    auto add = [&](const std::string& text) {
        const uint64_t length = text.size();
        hash.update(reinterpret_cast<const uint8_t*>(&length), sizeof length);
        hash.update(reinterpret_cast<const uint8_t*>(text.data()), text.size());
    };
    if (calib && !calib->manifest_path.empty()) {
        const auto manifest = fs::u8path(calib->manifest_path);
        const auto base = manifest.has_parent_path() ? manifest.parent_path() : fs::path(".");
        add(stageSignature(cfg, CMD_MATCH, base.u8string()));
        auto addFile = [&](const fs::path& path) {
            const auto content = spirula::sha256_file(path);
            if (content.empty()) throw match_parts::Invalid{path};
            add(content);
        };
        addFile(manifest);
        for (const auto& input : cfg.telemetry_inputs)
            if (!input.track.empty()) addFile(fs::u8path(input.track));
    } else {
        add(stageSignature(cfg, CMD_MATCH));
    }
    add(std::to_string((int)mode));
    add(verify ? "verify" : "raw");
    add(calib ? std::to_string(calib->sample_pairs) : "no-calibration");
    Fingerprint verification;
    const auto& tv = cfg.twoview;
    verification.add(tv.ransac.seed);
    verification.add(tv.ransac.max_error);
    verification.add(tv.ransac.confidence);
    verification.add(tv.ransac.min_num_trials);
    verification.add(tv.ransac.max_num_trials);
    verification.add(tv.ransac.min_inlier_ratio);
    verification.add(tv.ransac.lo_iters);
    verification.add(tv.max_H_inlier_ratio);
    verification.add(tv.estimate_homography);
    if (calib) {
        for (const auto& id : calib->cameras.ids) verification.add(id);
        for (const auto& entry : calib->cameras.cameras) {
            const Camera& camera = entry.second;
            verification.add(entry.first);
            verification.add(camera.model);
            verification.add(calib->cameras.focal_given.count(entry.first) != 0);
            double params[16]{};
            packColmap(camera, params);
            for (int i = 0; i < camColmapParams(camera.model); ++i) verification.add(params[i]);
        }
        if (calib->priors) verification.add(calib->priors->calibrationFingerprint());
    }
    add(std::to_string(verification.value));
    add(std::to_string(experimentInt("SFM_ESSENTIAL", 0, 3)));
    add(std::to_string(experimentInt("SFM_PAIR_EXPAND", 0, 32)));
    for (size_t i = 0; i < feats.size(); ++i) {
        cancel::check();
        const auto& name = db.images[i].name;
        add(name);
        if (const auto& file = feats[i].desc_map) {
            spirula::Sha256 content;
            content.update(file->data(), file->size());
            add(content.hex());
        } else {
            const auto path = dir / (name + ".bin");
            const auto content = spirula::sha256_file(path);
            if (content.empty()) throw match_parts::Invalid{path};
            add(content);
        }
    }
    return hash.hex();
}

int matchFeatureDir(const std::string& featdir, const SfmConfig& cfg, PairMode mode,
                    bool verify, std::vector<FeatureSet>& feats, MatchesDatabase& db,
                    MatchStats& stats, VerifyCalibration* calib,
                    const MatchResume* res, const MatchPartition* partition) try {
    if (partition) {
        if (res || !partition->valid()) throw match_parts::Invalid{partition->plan};
        db = {};
        stats = {};
    }
    const bool planning = partition && partition->count > 0;
    const bool sharding = partition && partition->index >= 0;
    const bool joining = partition && !partition->join_dir.empty();
    const MatchOptions& opt = cfg.match;
    PairSelectionOptions popt = cfg.prefilter;
    popt.num_threads = cfg.threads;
    const TwoViewOptions& tvopt = cfg.twoview;
    const bool verbose = !cfg.quiet;
    if (int rc = loadFeatureDir(featdir, cfg, /*with_descriptors=*/true, feats, db)) return rc;
    const size_t n_images = feats.size();
    stats.images = n_images;
    std::vector<std::string> image_names(n_images);
    for (size_t i = 0; i < n_images; i++) image_names[i] = db.images[i].name;
    // The grouping first: the sensors are keyed by camera group, and the GPS
    // pairs below go into the list before it is written.
    if (calib) {
        if (!calib->manifest_path.empty() && calib->tracks)
            applyFeatureLenses(calib->setup, cfg.telemetry_inputs, *calib->tracks, db, feats);
        calib->cameras = buildCameras(db.images, feats, calib->setup);
        if (!calib->image_dir.empty()) {
            const std::map<std::string, std::string> stem2name = imageStemMap(calib->image_dir);
            const auto path_of = [&](const std::string& name) {
                const auto it = stem2name.find(name);
                return it == stem2name.end() ? std::string()
                                             : (fs::path(calib->image_dir) / it->second).string();
            };
            for (const PhotoLensPlan& p :
                 applyPhotoLenses(calib->cameras, db.images, feats, calib->setup, path_of))
                logPhotoLensPlan(p);
        }
        if (verbose) printCameraSetup(Tag::Match, calib->cameras, calib->setup, feats.size());
        if (calib->sensors)
            calib->priors = makeSensorPriors(cfg, *calib->sensors, db, calib->cameras.ids);
        if (!calib->priors)
            calib->exif_priors = makeExifGpsPriors(cfg, calib->image_dir, db, calib->cameras, verbose);
        calib->makeTracks(db, verbose);
    }
    TelemetryPriors* priors = calib ? calib->priors.get() : nullptr;
    const TrackPriors* tracked = calib ? calib->track_priors.get() : nullptr;
    const PriorSource* placed = calib ? calib->positionPriors() : nullptr;

    std::vector<std::pair<uint32_t, uint32_t>> pairs;
    // Pair selection is minutes on a large capture and used to look like a
    // frozen program between the two stages that have a bar; it reports through
    // the same event stream everything else does.
    std::function<void(size_t, size_t)> sp = [&](size_t done, size_t total) {
        events::progress(Stage::Select, (int64_t)done, (int64_t)total);
        if (!verbose) return;
        // Redrawn in place, so it carries the tag itself rather than
        // going through L::err(), which always ends its line.
        fprintf(stderr, "\r%s%s", L::prefix(Tag::Match).c_str(),
                spirula::i18n::format(M::match_pairs_scored,
                             {(long long)done, (long long)total}).c_str());
    };
    // A pair list an interrupted run already chose. Selecting it again is a
    // fraction of matching, but not a small one, and it has to produce the same
    // list for the journal below to line up with it.
    std::unique_ptr<match_parts::Input> plan_in;
    std::unique_ptr<match_parts::Output> plan_out;
    uint32_t parts = 0;
    if (partition) {
        const auto identity = matchPlanIdentity(featdir, cfg, mode, verify, calib, feats, db);
        if (planning) {
            plan_out = std::make_unique<match_parts::Output>(partition->plan, "SMP1", identity);
        } else {
            plan_in = std::make_unique<match_parts::Input>(partition->plan, "SMP1", identity);
            parts = plan_in->plan(pairs, n_images);
            if (sharding && (uint32_t)partition->index >= parts)
                throw match_parts::Invalid{partition->plan};
        }
    }
    const bool reused_pairs = plan_in ||
        (res && resume::readPairs(res->dir / "pairs.bin", res->signature, pairs));
    if (reused_pairs) {
        L::out(Tag::Match, M::match_reusing_pairs, {(long long)pairs.size()});
    } else if (mode == PairMode::Prefilter) {
        stats.scored = n_images * (n_images - 1) / 2;
        double t0 = now();
        events::stage_begin(Stage::Select, (int64_t)(n_images * (n_images - 1)));
        pairs = prefilterPairs(feats, popt, sp);
        events::stage_end(Stage::Select);
        stats.select_seconds = now() - t0;
        if (verbose) {
            fprintf(stderr, "\n");
            L::err(Tag::Match, M::match_prefilter_kept,
                   {(long long)pairs.size(), (long long)stats.scored,
                    popt.num_features, popt.num_neighbors,
                    format_duration(stats.select_seconds)});
        }
    } else {
        pairs = mode == PairMode::Exhaustive
                    ? generatePairs((uint32_t)n_images, mode)
                    : sequentialPairs((uint32_t)n_images, cfg.overlap, cfg.quadratic_overlap,
                                      folderRuns(image_names));
        // Loop closure. A sequential chain has no link between the start and
        // end of a walk that comes back on itself, so one weak step splits the
        // reconstruction; the pair-selection shortlist supplies the missing
        // links from image content, the way COLMAP's loop_detection does from a
        // vocabulary tree. Exhaustive already has every pair.
        if (mode == PairMode::Sequential && cfg.loop_closure && n_images > 2) {
            const size_t seq = pairs.size();
            stats.scored = n_images * (n_images - 1) / 2;
            double t0 = now();
            events::stage_begin(Stage::Select, (int64_t)(n_images * (n_images - 1)));
            std::vector<std::pair<uint32_t, uint32_t>> extra = prefilterPairs(feats, popt, sp);
            events::stage_end(Stage::Select);
            stats.select_seconds = now() - t0;
            pairs.insert(pairs.end(), extra.begin(), extra.end());
            std::sort(pairs.begin(), pairs.end());
            pairs.erase(std::unique(pairs.begin(), pairs.end()), pairs.end());
            if (verbose) {
                fprintf(stderr, "\n");
                L::err(Tag::Match, M::match_loop_closure_added,
                       {(long long)(pairs.size() - seq), (long long)seq,
                        (long long)extra.size(),
                        format_duration(stats.select_seconds)});
            }
        }
    }
    // makes the mapper trust the sequence pairs,
    // but seems to make things less robust for datasets that already have a lot of pairs, so it's disabled for now
#if 0
    // A sequence's temporal window is matched whatever the mode chose: the
    // mapper trusts those pairs first, so they have to exist (D79).
    if (!reused_pairs && !cfg.sequences.empty()) {
        const size_t before = pairs.size();
        try {
            const SequenceTable st = buildSequenceTable(image_names, cfg.sequences);
            const std::vector<std::pair<uint32_t, uint32_t>> win =
                sequenceWindowPairs(st, cfg.overlap, cfg.quadratic_overlap);
            pairs.insert(pairs.end(), win.begin(), win.end());
            std::sort(pairs.begin(), pairs.end());
            pairs.erase(std::unique(pairs.begin(), pairs.end()), pairs.end());
            if (verbose)
                L::err(Tag::Match, M::match_sequence_added,
                       {(long long)(pairs.size() - before), (long long)before,
                        (long long)win.size()});
        } catch (const std::exception&) {
            // A definition the names do not fit is the mapper's to report.
        }
    }
#endif
    // Images the GPS puts near each other, whatever the shortlist thought.
    if (placed && cfg.sensor_pairs && !reused_pairs) {
        size_t positioned = 0;
        const std::vector<std::pair<uint32_t, uint32_t>> nearby = gpsProximityPairs(
            *placed, (uint32_t)n_images, cfg.sensor_pair_radius, 20, &positioned);
        const size_t before = pairs.size();
        pairs.insert(pairs.end(), nearby.begin(), nearby.end());
        std::sort(pairs.begin(), pairs.end());
        pairs.erase(std::unique(pairs.begin(), pairs.end()), pairs.end());
        if (positioned && verbose)
            L::err(Tag::Match, M::sensor_gps_pairs_added,
                   {(long long)(pairs.size() - before), L::num(cfg.sensor_pair_radius, 0),
                    (long long)positioned});
    }
    // The pairs a camera track makes neighbours: along the path, and where it
    // came back to a place.
    if (tracked && cfg.track_pairs && !reused_pairs) {
        const std::vector<std::pair<uint32_t, uint32_t>> along = tracked->pairs();
        const size_t before = pairs.size();
        pairs.insert(pairs.end(), along.begin(), along.end());
        std::sort(pairs.begin(), pairs.end());
        pairs.erase(std::unique(pairs.begin(), pairs.end()), pairs.end());
        if (verbose)
            L::err(Tag::Match, M::track_pairs_added,
                   {(long long)(pairs.size() - before), (long long)along.size()});
    }
    if (res && !reused_pairs) resume::writePairs(res->dir / "pairs.bin", res->signature, pairs);
    stats.pairs = pairs.size();
    if (plan_out) {
        plan_out->number(partition->count);
        plan_out->number(pairs.size());
        for (const auto& p : pairs) plan_out->pair(p);
        if (!verify) {
            plan_out->finish();
            return 0;
        }
    } else if (plan_in && !verify) {
        plan_in->finish();
    }
    if (verbose)
        L::err(Tag::Match, M::match_plan,
               {(long long)n_images, (long long)pairs.size(),
                mode == PairMode::Exhaustive ? "exhaustive"
                : mode == PairMode::Sequential
                    ? (cfg.loop_closure ? "sequential + loop closure" : "sequential")
                    : "prefilter"});
    if (verbose && mode == PairMode::Prefilter)
        L::err(Tag::Match, M::match_prefilter_params,
               {popt.num_features, popt.num_neighbors});

    // What an interrupted verification already finished, and so the subset this
    // run has left. Keyed on the image pair rather than on its position: the
    // workers finish out of order, so the journal is not in the list's order.
    std::unordered_map<uint64_t, TwoViewMatches> done_kept;
    std::vector<uint64_t> done_keys;
    const fs::path journal_path = res ? res->dir / resume::kMatchJournal : fs::path();
    std::error_code journal_read_error;
    const auto journal_end = res && verify
        ? resume::readJournal(journal_path, res->signature, db.images, done_kept, done_keys,
                              stats.putative, journal_read_error)
        : std::nullopt;
    if (journal_read_error)
        L::warn(Tag::Match, M::match_checkpoint_disabled,
                {journal_path.u8string(), journal_read_error.message()});
    std::set<uint64_t> done_set(done_keys.begin(), done_keys.end());
    std::vector<std::pair<uint32_t, uint32_t>> todo;
    if (sharding) {
        const auto first = match_parts::boundary(pairs.size(), parts, partition->index);
        const auto last = match_parts::boundary(pairs.size(), parts, partition->index + 1);
        todo.assign(pairs.begin() + first, pairs.begin() + last);
        stats.pairs = todo.size();
    } else if (joining) {
        db.pairs = match_parts::join(partition->join_dir, plan_in->digest(), parts, pairs,
                                     db.images, verify, stats.putative);
    } else if (journal_end && !done_set.empty()) {
        for (const auto& p : pairs)
            if (!done_set.count(resume::pairKey(p.first, p.second))) todo.push_back(p);
        L::out(Tag::Match, M::match_resuming,
               {(long long)(pairs.size() - todo.size()), (long long)pairs.size()});
    } else if (!planning) {
        todo = pairs;
    }

    // FlexGlue reads each image's pixels, so it is handed the file behind
    // every feature set.
    FlexGlueMatchOptions fgopt = cfg.flexglue;
    fgopt.image_colors = &cfg.image_colors;
    if (cfg.matcher == "flexglue") {
        if (fgopt.image_dir.empty() && calib) fgopt.image_dir = calib->image_dir;
        if (fgopt.image_dir.empty() || !fs::is_directory(fgopt.image_dir)) {
            L::fail(Tag::Match, M::run_not_a_directory,
                    {fgopt.image_dir.empty() ? "--flexglue-images" : fgopt.image_dir});
            return 1;
        }
        const std::map<std::string, std::string> stem2name = imageStemMap(fgopt.image_dir);
        fgopt.image_paths.resize(n_images);
        for (size_t i = 0; i < n_images; i++) {
            auto it = stem2name.find(db.images[i].name);
            if (it == stem2name.end()) {
                L::fail(Tag::Match, M::match_flexglue_no_image,
                        {db.images[i].name, fgopt.image_dir});
                return 1;
            }
            fgopt.image_paths[i] = (fs::path(fgopt.image_dir) / it->second).string();
        }
    }
    std::unique_ptr<IFeatureMatcher> instance;
    auto matcher = [&]() -> IFeatureMatcher& {
        if (!instance) {
            instance = createFeatureMatcher(cfg.matcher, opt, cfg.lightglue, cfg.loma_match, fgopt);
            if (verbose && cfg.matcher != "bruteforce")
                L::err(Tag::Match, M::match_matcher_name, {instance->name()});
        }
        return *instance;
    };
    if (!partition) matcher();
    // Both calibration passes consume samples from the full list. Compute the
    // putatives once in the plan, replay in that same order on workers and at
    // join, and let the usual premat cache feed them to verification.
    auto matchSample = [&](const std::vector<match_parts::Pair>& sample, size_t b, size_t e,
                           std::vector<std::vector<FeatureMatch>>& chunk) {
        if (plan_in) {
            chunk.resize(e - b);
            for (size_t k = b; k < e; ++k) {
                plan_in->pair(sample[k]);
                const bool assigned = !todo.empty() && sample[k] >= todo.front() && sample[k] <= todo.back();
                plan_in->matches(sample[k], db.images, chunk[k - b], assigned);
            }
        } else {
            matcher().matchBatch(feats, sample, b, e, chunk);
            if (plan_out) {
                for (size_t k = b; k < e; ++k) {
                    plan_out->pair(sample[k]);
                    plan_out->matches(chunk[k - b].data(), chunk[k - b].size());
                }
            }
        }
    };
    // Pairs the focal or gyro sample already matched, by pairKey: with a camera
    // per image the focal sample is every pair, which matching again would double.
    std::unordered_map<uint64_t, std::vector<FeatureMatch>> premat;
    auto matchFn = [&](size_t b, size_t e, std::vector<std::vector<FeatureMatch>>& mout) {
        if (premat.empty()) {
            matcher().matchBatch(feats, todo, b, e, mout);
            return;
        }
        mout.assign(e - b, {});
        std::vector<std::pair<uint32_t, uint32_t>> rest;
        std::vector<size_t> rest_at;
        for (size_t k = b; k < e; k++) {
            const auto it = premat.find(resume::pairKey(todo[k].first, todo[k].second));
            if (it == premat.end()) {
                rest.push_back(todo[k]);
                rest_at.push_back(k - b);
                continue;
            }
            mout[k - b] = std::move(it->second);
            premat.erase(it);
        }
        if (rest.empty()) return;
        std::vector<std::vector<FeatureMatch>> got;
        matcher().matchBatch(feats, rest, 0, rest.size(), got);
        for (size_t k = 0; k < rest.size(); k++) mout[rest_at[k]] = std::move(got[k]);
    };
    // Rate-limiting the printed line lives in the CLI's event sink, which is
    // the only thing that prints it; verifyPairs emits the fraction either way.
    std::function<void(size_t, size_t)> progress;

    if (verify) {
        // Verification runs on a worker pool fed by the (serial, GPU-bound)
        // matcher -- it is the pipeline's dominant cost, see sfm/feature/Verification.h.
        VerificationOptions vopt;
        vopt.two_view = tvopt;
        vopt.num_threads = cfg.threads;
        vopt.match_batch_pairs = opt.batch_pairs;

        // Wide-FOV verification requires rays; rectilinear ray-space fitting is optional.
        BearingCache bc;
        const int essential_mode = experimentInt("SFM_ESSENTIAL", 0, 3);
        std::vector<char> essential_images(feats.size(), 0);
        std::vector<Camera> percam;
        VerifyPriorStats pstats;
        if (calib) {
            CameraSetup& cs = calib->cameras;
            // Both focal searches want the same thing: putative matches for a
            // sample of pairs, spread over the list (a prefix would sample one
            // part of the capture, since pair lists are ordered). The fisheye
            // one has to run before verification because the focal decides the
            // bearings it verifies on; the rectilinear one could run after, but
            // sharing this sample costs nothing and keeps one code path.
            const bool want_rect = cs.anyGuessedRectilinear();
            std::vector<std::pair<uint32_t, uint32_t>> sample;
            std::vector<std::vector<FeatureMatch>> sm;
            if (cs.anyWide() || want_rect) {
                const size_t want = calib->sample_pairs * std::max<size_t>(1, cs.count());
                size_t stride = std::max<size_t>(1, pairs.size() / std::max<size_t>(1, want));
                for (size_t p = 0; p < pairs.size() && sample.size() < want; p += stride)
                    sample.push_back(pairs[p]);
                // With a camera per image the sample is every pair, which with a
                // learned matcher is as long as matching itself.
                std::vector<std::vector<FeatureMatch>> chunk;
                events::stage_begin(Stage::Focal, (int64_t)sample.size());
                for (size_t b = 0; b < sample.size(); b += 16) {
                    size_t e = std::min(b + 16, sample.size());
                    matchSample(sample, b, e, chunk);
                    for (size_t k = b; k < e; k++) sm.push_back(std::move(chunk[k - b]));
                    events::progress(Stage::Focal, (int64_t)e, (int64_t)sample.size());
                }
                events::stage_end(Stage::Focal);
            }
            if (!plan_in && want_rect) {
                double t_f = now();
                bootstrapRectilinearFocals(feats, cs.ids, sample, sm, cs.cameras, cs.focal_given,
                                           cs.focal_measured, tvopt, calib->sample_pairs,
                                           cfg.threads, verbose);
                if (verbose && !cs.focal_measured.empty())
                    L::err(Tag::Match, M::focal_epipolar_search,
                           {format_duration(now() - t_f)});
            }
            if (!plan_in && cs.anyWide()) {
                bootstrapGroupFocals(feats, cs.ids, sample, sm, cs.cameras, cs.focal_given,
                                     cs.focal_measured, tvopt, calib->sample_pairs, cfg.threads,
                                     verbose);
            }
            // Freeze the focal search itself too. A worker must use the same
            // rays even if its CPU would round a close vote differently.
            if (plan_out) {
                plan_out->number(cs.focal_measured.size());
                for (uint32_t id : cs.focal_measured) {
                    plan_out->number(id);
                    plan_out->real(cs.cameras.at(id).focal());
                }
            } else if (plan_in) {
                const auto count = plan_in->number();
                if (count > cs.cameras.size()) throw match_parts::Invalid{partition->plan};
                for (uint64_t i = 0; i < count; ++i) {
                    const auto id = plan_in->number();
                    const auto focal = plan_in->real();
                    if (id > UINT32_MAX || focal <= 0 || !cs.cameras.count((uint32_t)id) ||
                        cs.focal_given.count((uint32_t)id) || !cs.focal_measured.insert((uint32_t)id).second)
                        throw match_parts::Invalid{partition->plan};
                    cs.cameras.at((uint32_t)id).setFocal(focal);
                }
            }
            if (cs.anyWide() || essential_mode) {
                std::vector<Camera> percam(feats.size());
                for (size_t i = 0; i < feats.size(); i++) {
                    percam[i] = cs.cameras.at(cs.ids[i]);
                    essential_images[i] = essential_mode == 2 ||
                        (essential_mode == 1 && cs.focal_given.count(cs.ids[i]));
                }
                if (essential_mode) vopt.essential_images = &essential_images;
                double t_b = now();
                bc = precomputeBearings(feats, percam, !cs.mixed() && !essential_mode, cfg.threads);
                if (!cs.anyWide() && essential_mode != 3)
                    for (size_t i = 0; i < essential_images.size(); ++i)
                        if (!essential_images[i]) bc.bearings[i].clear();
                if (essential_mode)
                    L::diag(Tag::Match, "[essential] mode %d, five-point eligible images %zu/%zu",
                            essential_mode,
                            (size_t)std::count(essential_images.begin(), essential_images.end(), 1),
                            essential_images.size());
                vopt.bearings = &bc;
                calib->used_bearings = true;
                if (verbose) {
                    // The focal list is identifiers and numbers, built here and
                    // passed through the message as one argument.
                    std::string focals;
                    for (const auto& kv : cs.cameras) {
                        if (!focals.empty()) focals += ", ";
                        focals += "cam " + std::to_string(kv.first) + ": " +
                                  L::num(kv.second.focal(), 1);
                    }
                    L::err(Tag::Match, M::match_bearings,
                           {format_duration(now() - t_b),
                            L::num(bc.bytes() / 1048576.0, 0), focals});
                }
            }
            for (size_t k = 0; k < sample.size() && k < sm.size(); k++)
                premat.emplace(resume::pairKey(sample[k].first, sample[k].second),
                               std::move(sm[k]));
        }
        // The gyro's word on every pair it covers: calibrated on a sample of
        // time-adjacent pairs first, since the rotation prior needs the
        // IMU-to-lens rotation and the putative matches are gone after this.
        if (priors && cfg.sensor_verify && calib) {
            percam = perImageCameras(calib->cameras, feats.size());
            std::vector<std::pair<uint32_t, uint32_t>> sample;
            for (const auto& p : pairs)
                if (priors->calibrationPair(p.first, p.second)) sample.push_back(p);
            if (sample.size() > 900) {
                std::vector<std::pair<uint32_t, uint32_t>> thin;
                const double step = (double)sample.size() / 900.0;
                for (size_t k = 0; k < 900; k++) thin.push_back(sample[(size_t)(k * step)]);
                sample.swap(thin);
            }
            std::vector<std::vector<FeatureMatch>> sm(sample.size()), chunk;
            std::vector<std::pair<uint32_t, uint32_t>> rest;
            std::vector<size_t> rest_at;
            for (size_t k = 0; k < sample.size(); k++) {
                const auto it = premat.find(resume::pairKey(sample[k].first, sample[k].second));
                if (it != premat.end()) {
                    if (!plan_in) sm[k] = it->second;
                } else {
                    rest.push_back(sample[k]);
                    rest_at.push_back(k);
                }
            }
            for (size_t b = 0; b < rest.size(); b += 16) {
                const size_t e = std::min(b + 16, rest.size());
                matchSample(rest, b, e, chunk);
                for (size_t k = b; k < e; k++) sm[rest_at[k]] = std::move(chunk[k - b]);
            }
            const double t_c = now();
            db.sensor_calibration_fingerprint =
                sensorCalibrationFingerprint(*priors, feats, percam, tvopt);
            auto& observations = db.sensor_calibration.emplace();
            if (plan_in) {
                plan_in->expect(db.sensor_calibration_fingerprint);
                const auto count = plan_in->number();
                if (count > sample.size()) throw match_parts::Invalid{partition->plan};
                observations.resize((size_t)count);
                for (auto& obs : observations) {
                    const auto key = plan_in->number();
                    obs.i = (uint32_t)(key >> 32);
                    obs.j = (uint32_t)key;
                    if (!std::binary_search(sample.begin(), sample.end(), std::make_pair(obs.i, obs.j)))
                        throw match_parts::Invalid{partition->plan};
                    for (double& value : obs.R_ji) value = plan_in->real();
                }
                priors->calibrateFromPairs(observations);
            } else {
                calibrateSensorPriors(*priors, feats, sample, sm, percam, tvopt, cfg.threads, verbose,
                                      observations);
                if (plan_out) {
                    plan_out->number(db.sensor_calibration_fingerprint);
                    plan_out->number(observations.size());
                    for (const auto& obs : observations) {
                        plan_out->pair({obs.i, obs.j});
                        for (double value : obs.R_ji) plan_out->real(value);
                    }
                }
            }
            if (verbose)
                L::diag(Tag::Match, "[prior] calibrated on %zu pair(s) in %s", sample.size(),
                        format_duration(now() - t_c).c_str());
            for (size_t k : rest_at)
                premat.emplace(resume::pairKey(sample[k].first, sample[k].second),
                               std::move(sm[k]));
            if (priors->anyRotation()) {
                vopt.priors = priors;
                vopt.cameras = &percam;
            }
        }
        // The track answers for the gyro too, and adds what it knows itself.
        if (calib && calib->track_priors && cfg.sensor_verify) {
            if (percam.empty()) percam = perImageCameras(calib->cameras, feats.size());
            vopt.priors = calib->track_priors.get();
            vopt.cameras = &percam;
            vopt.place_veto = cfg.track_verify;
        }
        // A focal either search measured was measured *on that group's own
        // pairs*, which is what focal_known means: the mapper's per-image sweep
        // has nothing to add to it and every reason to leave it alone. On a
        // dual-fisheye rig the sweep was seen taking a group from the 552 px
        // the two-view stage measured to 397 px on one image's 80 inliers, with
        // the joint refinement then dragging it back to 517. It is deliberately
        // *not* focal_given: the mapper's probe reconstruction still runs and
        // bundle-adjusts the value, which measured better than the raw vote.
        if (calib)
            for (uint32_t id : calib->cameras.focal_measured)
                calib->cameras.focal_known.insert(id);
        // Hand the setup on through the database (D47), so `spirula-sfm map` inherits
        // the grouping and the focals this stage measured instead of
        // re-deriving them from the inliers it is about to produce.
        if (calib) storeCameraSetup(db, calib->cameras);
        if (plan_out) {
            plan_out->finish();
            return 0;
        }
        if (plan_in) plan_in->finish();
        if (verbose)
            L::err(Tag::Match, M::match_verifying, {(long long)verificationThreadCount(vopt)});
        sfm::progress::begin_matching((uint32_t)feats.size(), sharding ? todo : pairs);
        {
            std::vector<std::string> names;
            std::vector<uint32_t> nfeat;
            names.reserve(db.images.size());
            nfeat.reserve(db.images.size());
            for (const ImageEntry& im : db.images) {
                names.push_back(im.name);
                nfeat.push_back(im.num_features);
            }
            sfm::progress::live_matches_begin(names, nfeat);
        }
        // The pairs the journal carries are not re-verified, so nothing else
        // will report them: without this the match map draws a resumed run's
        // first half as "not reached yet" for the rest of the stage.
        for (uint64_t key : done_keys) {
            const auto it = done_kept.find(key);
            sfm::progress::pair((uint32_t)(key >> 32), (uint32_t)key,
                                it == done_kept.end() ? 0u
                                                      : (uint32_t)it->second.matches.size());
        }
        resume::MatchJournal journal;
        if (res && !journal_read_error) {
            const auto error = journal.open(journal_path, res->signature, journal_end);
            if (error)
                L::warn(Tag::Match, M::match_checkpoint_disabled,
                        {journal_path.u8string(), error.message()});
            else
                vopt.journal = &journal;
        }
        // The rig-mate pass below verifies pairs only this pass's results name.
        // Its bound is counted in now, so the bar jumps forward when the
        // real count is known rather than falling back.
        size_t mates_bound = 0;
        if (!sharding && cfg.rig_pairs && !cfg.rigs.empty()) {
            try {
                for (const auto& q : rigMatePairs(buildRigTable(image_names, cfg.rigs), pairs,
                                                  cfg.rig_pair_angle, /*weak_only=*/false))
                    if (!std::binary_search(pairs.begin(), pairs.end(), q) &&
                        !done_set.count(resume::pairKey(q.first, q.second)))
                        mates_bound++;
            } catch (const std::exception&) {}
        }
        vopt.progress_done_base = stats.pairs - todo.size();
        vopt.progress_total = stats.pairs + mates_bound;
        events::stage_begin(Stage::Match, (int64_t)vopt.progress_total);
        // Added, not assigned: the journal already counted what an earlier run
        // offered the verifier, and verifyPairs writes its own total.
        uint64_t putative = 0;
        std::vector<TwoViewMatches> fresh = joining ? std::move(db.pairs) :
            verifyPairs(feats, todo, matchFn, vopt, &putative, progress, &pstats);
        stats.putative += putative;
        if (vopt.priors && verbose && pstats.pairs)
            L::err(Tag::Match, M::sensor_verify_summary,
                   {(long long)pstats.pairs, (long long)pstats.kept, (long long)pstats.dropped,
                    (long long)pstats.rescued, (long long)pstats.disagreed,
                    (long long)pstats.contradicted});
        if (vopt.priors && verbose && pstats.placed) {
            L::err(Tag::Match, M::track_verify_summary,
                   {(long long)pstats.placed, (long long)(pstats.misplaced + pstats.still)});
            L::diag(Tag::Match,
                    "[prior] %llu match(es) stood still between places apart and were removed; "
                    "%llu pair(s) had too few others",
                    (unsigned long long)pstats.stilled, (unsigned long long)pstats.still);
        }
        // Back into the pair list's order, whichever run produced each entry:
        // the mapper's seed ranking breaks ties on it, so a resumed run must
        // hand it over in the order a single run would have.
        if (done_kept.empty()) {
            db.pairs = std::move(fresh);
        } else {
            std::unordered_map<uint64_t, size_t> at;
            at.reserve(fresh.size() * 2);
            for (size_t i = 0; i < fresh.size(); i++)
                at[resume::pairKey(fresh[i].image1, fresh[i].image2)] = i;
            db.pairs.reserve(done_kept.size() + fresh.size());
            for (const auto& p : pairs) {
                const uint64_t key = resume::pairKey(p.first, p.second);
                const auto old = done_kept.find(key);
                if (old != done_kept.end()) db.pairs.push_back(std::move(old->second));
                else if (const auto n = at.find(key); n != at.end())
                    db.pairs.push_back(std::move(fresh[n->second]));
            }
        }
        // Rig-mates, as a second pass over what verified: only a link the
        // images confirmed is extended to the other lenses (on a PortalCam
        // walk, three in four mates of unverified shortlist pairs failed).
        if (!sharding && cfg.rig_pairs && !cfg.rigs.empty()) {
            std::vector<std::pair<uint32_t, uint32_t>> seeds, mates;
            try {
                const RigTable rt = buildRigTable(image_names, cfg.rigs);
                for (const TwoViewMatches& t : db.pairs)
                    if ((int)t.matches.size() >= cfg.rig_pair_min_inliers)
                        seeds.emplace_back(t.image1, t.image2);
                mates = rigMatePairs(rt, seeds, cfg.rig_pair_angle);
            } catch (const std::exception&) {
                // A definition the names do not fit is the mapper's to report.
            }
            mates.erase(std::remove_if(mates.begin(), mates.end(),
                                       [&](const std::pair<uint32_t, uint32_t>& q) {
                                           return std::binary_search(pairs.begin(),
                                                                     pairs.end(), q);
                                       }),
                        mates.end());
            std::vector<std::pair<uint32_t, uint32_t>> mates_todo;
            for (const auto& q : mates)
                if (!done_set.count(resume::pairKey(q.first, q.second))) mates_todo.push_back(q);
            std::vector<TwoViewMatches> more;
            if (!mates_todo.empty()) {
                auto mateFn = [&](size_t b, size_t e,
                                  std::vector<std::vector<FeatureMatch>>& mout) {
                    matcher().matchBatch(feats, mates_todo, b, e, mout);
                };
                vopt.progress_done_base = pairs.size();
                vopt.progress_total = pairs.size() + mates_todo.size();
                uint64_t put2 = 0;
                more = verifyPairs(feats, mates_todo, mateFn, vopt, &put2, progress, &pstats);
                stats.putative += put2;
            }
            // In the mates' order whichever run verified each, as above.
            std::unordered_map<uint64_t, size_t> at;
            for (size_t i = 0; i < more.size(); i++)
                at[resume::pairKey(more[i].image1, more[i].image2)] = i;
            size_t kept = 0;
            for (const auto& q : mates) {
                const uint64_t key = resume::pairKey(q.first, q.second);
                const auto old = done_kept.find(key);
                if (old != done_kept.end()) db.pairs.push_back(std::move(old->second));
                else if (const auto n = at.find(key); n != at.end())
                    db.pairs.push_back(std::move(more[n->second]));
                else continue;
                kept++;
            }
            stats.pairs += mates.size();
            if (!mates.empty())
                L::err(Tag::Match, M::match_rig_pairs_added,
                       {(long long)kept, (long long)mates.size(), (long long)seeds.size()});
        }
        journal.close();
        const int expansion = experimentInt("SFM_PAIR_EXPAND", 0, 32);
        if (!sharding && expansion && mode != PairMode::Exhaustive) {
            PairSelectionOptions broad = popt;
            broad.num_neighbors = std::min<uint32_t>(128, std::max<uint32_t>(64, 2 * popt.num_neighbors));
            std::vector<uint32_t> retrieval_scores;
            const auto retrieval = prefilterPairs(feats, broad, nullptr, &retrieval_scores);
            const auto extra = expandVerifiedPairs(db, pairs, retrieval, expansion, retrieval_scores);
            auto extraFn = [&](size_t b, size_t e, std::vector<std::vector<FeatureMatch>>& matches) {
                matcher().matchBatch(feats, extra, b, e, matches);
            };
            vopt.journal = nullptr;
            vopt.progress_done_base = stats.pairs;
            vopt.progress_total = stats.pairs + extra.size();
            events::progress(Stage::Match, (int64_t)stats.pairs, (int64_t)vopt.progress_total);
            uint64_t extra_putative = 0;
            auto more = verifyPairs(feats, extra, extraFn, vopt, &extra_putative, progress, &pstats);
            L::diag(Tag::Match, "[pairs] expansion proposed %zu verified %zu", extra.size(), more.size());
            stats.pairs += extra.size();
            stats.putative += extra_putative;
            for (auto& p : more) db.pairs.push_back(std::move(p));
            std::sort(db.pairs.begin(), db.pairs.end(), [](const auto& a, const auto& b) {
                return std::make_pair(a.image1, a.image2) < std::make_pair(b.image1, b.image2);
            });
        }
        sfm::progress::flush();
        events::stage_end(Stage::Match);
        // Calibrated on the verified pairs when the sample could not do it
        // (or was never asked for): the mapper wants the rotations too.
        if (!sharding && priors && calib && !priors->anyRotation()) {
            db.sensor_calibration.reset();
            if (percam.empty()) percam = perImageCameras(calib->cameras, feats.size());
            calibrateSensorPriorsFromDatabase(*priors, db, feats, percam, tvopt, cfg.threads,
                                              verbose);
        }
    } else {
        const size_t batch = std::max(1, opt.batch_pairs);
        std::vector<std::vector<FeatureMatch>> mout;
        for (size_t b = 0; b < todo.size(); b += batch) {
            size_t e = std::min(b + batch, todo.size());
            matchFn(b, e, mout);
            for (size_t p = b; p < e; p++) {
                uint32_t i = todo[p].first, j = todo[p].second;
                std::vector<FeatureMatch>& m = mout[p - b];
                stats.putative += m.size();
                if (!m.empty()) {
                    db.pairs.push_back({i, j, 0, std::move(m)});
                }
                if (progress) progress(p + 1, todo.size());
            }
        }
    }
    if (sharding)
        match_parts::writeShard(partition->shard, plan_in->digest(), partition->index,
                                todo, db.pairs, stats.putative);
    for (const auto& tvm : db.pairs) stats.inliers += tvm.matches.size();
    stats.kept = db.pairs.size();
    return 0;
} catch (const match_parts::Invalid& error) {
    db = {};
    stats = {};
    L::fail(Tag::Match, spirula::i18n::msg::sfmhelp::match_partition_invalid,
            {error.file.u8string()});
    return 1;
}
// ---------------------------------------------------------------------------
// `auto`
// ---------------------------------------------------------------------------

AutoResult run_auto(SfmConfig& cfg, const AutoInputs& in,
                    const resume::WorkspaceLock& workspace_lock) {
    AutoResult r;
    std::string _imagedir = in.image_dir;
    const std::string& _workspace = workspace_lock.workspace();
    const bool verbose = !cfg.quiet;

    // ---- where the images and masks are (D39/D40) ----
    // The default layout is a dataset directory holding `images/` and `masks/`,
    // which is Spirula Studio's and nerfstudio's. Pointing straight at an image
    // directory still works: `masks` is then looked for as its sibling, so
    // `spirula-sfm auto DATASET/images` and `spirula-sfm auto DATASET` behave the same.
    if (_imagedir.empty()) _imagedir = "images";
    if (!fs::is_directory(_imagedir)) {
        L::fail(Tag::Run, M::run_not_a_directory, {_imagedir});
        { r.exit_code = 1; return r; }
    }
    {
        fs::path nested = fs::path(_imagedir) / "images";
        if (fs::is_directory(nested) && !holdsImagesOutside(_imagedir, nested)) {
            L::out(Tag::Run, M::run_nested_images, {_imagedir, nested.string()});
            _imagedir = nested.string();
        }
    }
    if (!in.mask_dir_explicit) {
        fs::path p = fs::path(_imagedir);
        if (!p.empty() && p.filename().empty()) p = p.parent_path();  // drop a trailing '/'
        fs::path sibling = p.parent_path() / "masks";
        if (fs::is_directory(sibling)) cfg.mask_dir = sibling.string();
    }
    adoptFileColorSpace(cfg, _imagedir, in.explicit_flags);

    const fs::path ws(_workspace);
    const fs::path featdir = ws / "features";
    const fs::path matchpath = ws / "matches.bin";
    // COLMAP's layout: sparse/<i> per reconstruction, sparse/0 the largest.
    const fs::path sparsedir = ws / "sparse";

    L::out(Tag::Run, M::run_header, {_imagedir, _workspace});
    L::out(Tag::Run, M::run_quality,
           {cfg.quality, (long long)cfg.max_image_size,
            (long long)cfg.sift.max_num_features});
    L::out(Tag::Run, M::run_cameras, {cfg.camera_model, cfg.camera_mode});
    std::vector<LensPlan> lens_plans = collectLensPlans(cfg.telemetry_inputs, _imagedir);
    applyLensPlans(cfg.camera, lens_plans);
    for (const LensPlan& p : lens_plans) logLensPlan(p);
    const std::vector<TrackFile> tracks = loadTracks(cfg);
    applyTrackLenses(cfg.camera, tracks, _imagedir);
    if (!cfg.mask_dir.empty()) L::out(Tag::Run, M::run_masks, {cfg.mask_dir});
    // What the two knobs moved, so a surprising run is explainable from its own
    // output rather than from reading the preset table.
    for (const PresetChange& p : in.preset_changes)
        L::out(Tag::Run, M::run_preset_moved, {"--" + p.flag, p.to, p.from});

    // ---- what an interrupted run left, and whether it is still ours ----
    // The signature is stored BEFORE the stage rather than after it, so that a
    // run interrupted half way through leaves files the next one may reuse.
    const fs::path rdir = resume::dir(_workspace);
    std::string extract_extra;
    if (int grid = experimentInt("SFM_SIFT_GRID", 0, 16))
        extract_extra += "sift-grid=" + std::to_string(grid) + "\n";
    if (experimentInt("SFM_PIXEL_CENTER", 0, 1)) extract_extra += "pixel-corners=1\n";
    const std::string extract_sig =
        stageSignature(cfg, CMD_EXTRACT, _workspace) + resume::kSignedImages +
        spirula::relative_to_dir(_imagedir, _workspace) + "\n" + extract_extra;
    // What the files on disk were recorded as made with, before this run
    // records itself: matches over kept features were made under it.
    const std::string old_extract = resume::recorded(rdir / resume::kExtractSig);
    // Signatures from before workspace-relative paths carry them as given.
    const bool legacy_sig =
        old_extract != extract_sig &&
        old_extract == stageSignature(cfg, CMD_EXTRACT) + resume::kSignedImages + _imagedir +
                           "\n" + extract_extra;
    const bool extract_current = old_extract == extract_sig || legacy_sig;
    std::error_code rm_ec;
    const bool reuse = cfg.reuse && cfg.reuse_features != "redo";
    const bool keep_features = reuse && cfg.reuse_features == "keep";
    const bool reset_features = !reuse || (!keep_features && !extract_current);
    const auto update_resume = [&] {
        if (reset_features) {
            workspace_lock.clear();
            fs::remove(matchpath, rm_ec);
        } else if (!extract_current && !fs::is_empty(featdir, rm_ec)) {
            L::out(Tag::Extract, M::extract_kept_other_settings, {featdir.string()});
        }
        if (cfg.reuse) resume::store(rdir / resume::kExtractSig, extract_sig);
    };

    // ---- 1. extract ----
    double t0 = now();
    ExtractStats est;
    std::vector<fs::path> trusted;
    if (int rc = extractDirectoryImpl(_imagedir, featdir, cfg, est, !reset_features,
                                      keep_features ? &trusted : nullptr, reset_features,
                                      update_resume)) {
        r.exit_code = rc;
        return r;
    }
    double t_extract = now() - t0;
    if (est.images < 2) {
        L::fail(Tag::Run, M::run_too_few_images, {(long long)est.images});
        { r.exit_code = 1; return r; }
    }
    warnIfMasksLookInverted(est);

    // What --pairs says, at any image count: a default that changed with the
    // count made two runs of one command line two different pipelines.
    const PairMode mode = cfg.pairMode();
    if (mode == PairMode::Exhaustive && est.images >= 100)
        L::warn(Tag::Match, M::match_exhaustive_quadratic,
                {(long long)est.images, (long long)(est.images * (est.images - 1) / 2)});

    // ---- 2. match + geometric verification ----
    t0 = now();
    std::vector<FeatureSet> feats;
    MatchesDatabase db;
    MatchStats mstats;
    VerifyCalibration calib;
    calib.setup = cfg.camera;
    calib.image_dir = _imagedir;
    const SensorCaptures sensors = loadSensorCaptures(cfg, verbose);
    applyMetricGpsAuto(cfg, sensors, _imagedir);
    calib.sensors = &sensors;
    calib.tracks = &tracks;
    // What this stage's output depends on: its own settings, the extraction
    // that produced its input, and the feature files themselves -- the pair
    // lists and the journal are indices into a particular set of those.
    std::string match_extra = "pairs-resolved=" + std::to_string((int)mode) + "\n";
    if (int expansion = experimentInt("SFM_PAIR_EXPAND", 0, 32))
        match_extra += "pair-expansion=" + std::to_string(expansion) + "\n";
    if (int essential = experimentInt("SFM_ESSENTIAL", 0, 3))
        match_extra += "essential=" + std::to_string(essential) + "\n";
    const std::string match_settings = stageSignature(cfg, CMD_MATCH, _workspace) + match_extra;
    const std::string features_before = "features=" + featureDirDigest(featdir) + "\n";
    const std::string legacy_match =
        legacy_sig ? old_extract + stageSignature(cfg, CMD_MATCH) + match_extra + "features=" +
                         featureDirDigest(featdir, /*legacy_full_paths=*/true) + "\n"
                   : std::string();
    // Kept features older than their image or mask are dated now, so the next
    // run counts them current as well.
    for (const fs::path& p : trusted)
        fs::last_write_time(p, fs::file_time_type::clock::now(), rm_ec);
    MatchResume mres;
    mres.dir = rdir;
    mres.signature =
        extract_sig + match_settings + "features=" + featureDirDigest(featdir) + "\n";
    std::string old_match = resume::recorded(rdir / resume::kMatchSig);
    // From while --prefilter-sequential was a row; "off" matched what runs now.
    const std::string retired = "\nprefilter-sequential=off\n";
    if (const size_t at = old_match.find(retired); at != std::string::npos)
        old_match.erase(at + 1, retired.size() - 1);
    // Recorded when --pairs defaulted to "auto"; the mode it resolved to is the
    // pairs-resolved line, which still has to agree.
    const auto as_auto = [](std::string sig) {
        const size_t at = sig.find("\npairs=prefilter\n");
        if (at != std::string::npos) sig.replace(at, 17, "\npairs=auto\n");
        return sig;
    };
    // Matches over features kept under other extraction settings are still
    // theirs: the digest is of the files they index, as they were then.
    const std::string kept_features_sig = old_extract + match_settings + features_before;
    const bool current = old_match == mres.signature || old_match == kept_features_sig ||
                         old_match == as_auto(mres.signature) ||
                         old_match == as_auto(kept_features_sig) ||
                         (legacy_sig && old_match == legacy_match);
    if (cfg.reuse_matches == "redo") {
        resume::forget(rdir / resume::kMatchSig);
        resume::forget(rdir / resume::kMatchJournal);
        resume::forget(rdir / "pairs.bin");
    }
    // Kept whatever made them only over the very files they index: a feature
    // file this run wrote numbers its keypoints anew.
    const bool keep_matches = cfg.reuse_matches == "keep" && !current &&
                              fs::exists(matchpath, rm_ec);
    if (keep_matches && est.reused != est.images) {
        L::warn(Tag::Match, M::match_keep_refused, {matchpath.string()});
    }
    // A finished matches.bin is the whole of this stage; the mapper wants
    // keypoints and colours, so the descriptors are never read at all.
    bool reused_matches = false;
    if (cfg.reuse && cfg.reuse_matches != "redo" && fs::exists(matchpath, rm_ec) &&
        (current || (keep_matches && est.reused == est.images))) {
        try {
            MatchesDatabase disk = readMatches(matchpath.string());
            bool loaded =
                loadFeatureDir(featdir.string(), cfg, /*with_descriptors=*/false, feats, db) == 0;
            bool same_images = loaded && disk.images.size() == db.images.size();
            for (size_t i = 0; same_images && i < db.images.size(); i++)
                same_images = disk.images[i].name == db.images[i].name &&
                              disk.images[i].num_features == db.images[i].num_features;
            if (loaded && !current && !same_images) {
                L::warn(Tag::Match, M::match_keep_refused, {matchpath.string()});
                feats.clear();
                db = MatchesDatabase();
                loaded = false;
            }
            if (loaded) {
                db.pairs = std::move(disk.pairs);
                db.cameras = std::move(disk.cameras);
                db.camera_ids = std::move(disk.camera_ids);
                db.focal_prior = std::move(disk.focal_prior);
                db.focal_measured = std::move(disk.focal_measured);
                db.sensor_calibration = std::move(disk.sensor_calibration);
                db.sensor_calibration_fingerprint = disk.sensor_calibration_fingerprint;
                loadCameraSetup(db, calib.cameras);
                mstats.images = feats.size();
                mstats.kept = mstats.pairs = db.pairs.size();
                for (const TwoViewMatches& tvm : db.pairs) mstats.inliers += tvm.matches.size();
                reused_matches = true;
                calib.priors = makeSensorPriors(cfg, sensors, db, calib.cameras.ids);
                if (calib.priors)
                    calibrateSensorPriorsFromDatabase(
                        *calib.priors, db, feats, perImageCameras(calib.cameras, feats.size()),
                        cfg.twoview, cfg.threads, verbose);
                else
                    calib.exif_priors = makeExifGpsPriors(cfg, _imagedir, db, calib.cameras, verbose);
                calib.makeTracks(db, verbose);
            }
        } catch (const std::exception& e) {
            L::warn(Tag::Match, M::match_reuse_failed, {e.what()});
            feats.clear();
            db = MatchesDatabase();
        }
    }
    if (reused_matches) {
        if (!current) L::out(Tag::Match, M::match_kept_other_settings, {matchpath.string()});
        L::out(Tag::Match, M::match_reusing_matches,
               {(long long)mstats.kept, matchpath.string()});
        if (cfg.reuse && old_match != mres.signature)
            resume::store(rdir / resume::kMatchSig, mres.signature);
    } else if (int rc = matchFeatureDir(featdir.string(), cfg, mode, /*verify=*/true, feats, db,
                                        mstats, &calib, cfg.reuse ? &mres : nullptr)) {
        r.exit_code = rc;
        return r;
    }
    double t_match = now() - t0;
    if (!reused_matches) {
        writeMatches(matchpath.string(), db);
        // matches.bin says everything the journal and the pair list did, and
        // the journal is the same size again.
        resume::forget(rdir / resume::kMatchJournal);
        resume::forget(rdir / "pairs.bin");
        if (cfg.reuse) resume::store(rdir / resume::kMatchSig, mres.signature);
    }
    // Nothing past this point reads a descriptor -- the mapper works on
    // keypoints, the correspondence graph and the per-keypoint colors -- and on
    // a large capture they are the biggest thing in the process: 8k features
    // per image at 128 bytes is a gigabyte per thousand images, held for the
    // whole of mapping for nothing.
    for (FeatureSet& fs : feats) fs.dropDescriptors();
    // After writeMatches, never before: the file on disk indexes the feature
    // files, which keep every row.
    if (cfg.compact_unused_features) {
        FeatureCompactionPlan plan = buildFeatureCompactionPlan(db);
        for (size_t i = 0; i < feats.size(); i++)
            feats[i] = compactFeatureSet(std::move(feats[i]), plan.old_to_new[i],
                                         plan.compact_counts[i]);
        remapMatches(db, plan, feats);
        if (verbose) reportFeatureCompaction(plan.stats);
    }
    // The pair lists are read a few times a run (seeds, seams, splits) and the
    // graph built from them constantly, so past 256 MB they go to a file, mapped.
    if (mstats.inliers * sizeof(FeatureMatch) > (256ull << 20))
        spillMatches(db, (ws / ".spirula-matches.spill").string());
    cfg.mapper.spill_dir = ws.string();

    // ---- 3. incremental mapping ----
    // The grouping and the focals the two-view stage settled on carry straight
    // into mapping: a focal it measured beats the geometric default the mapper
    // would otherwise start the group from, and every group starting from a
    // measurement is what stops small components inventing their own
    // intrinsics (D45/D46).
    MapperOptions& mapopt = cfg.mapper;
    mapopt.seam_order_by_name = cfg.pairs == "sequential";
    const CameraSetup& cs = calib.cameras;
    mapopt.initial_cameras = cs.cameras;
    mapopt.known_focal_cameras = cs.focal_known;
    mapopt.given_focal_cameras = cs.focal_given;
    mapopt.held_cameras = cs.held;
    mapopt.measured_focal_cameras = cs.focal_measured;

    t0 = now();
    const auto prof_begin = g_map_prof.capture();
    events::stage_begin(Stage::Map, (int64_t)db.images.size());
    events::map_begin(db.images.size());
    RigTable rigs;
    SequenceTable seqs;
    try {
        rigs = buildRigs(db, cfg, verbose);
        seqs = buildSequences(db, cfg, verbose);
    } catch (const std::runtime_error& e) {
        L::fail(Tag::Map, M::rig_bad, {e.what()});
        r.exit_code = 2;
        return r;
    }
    PriorSource* mapped = cfg.sensor_map ? calib.mappingPriors() : nullptr;
    Mapper mapper(db, feats, mapopt, cs.ids, &rigs, &seqs, mapped);
    const bool prof = MapProf::enabled();
    const double map_setup = prof ? now() - t0 : 0;
    AssembleStats ast;
    std::vector<Reconstruction> models = runMapper(
        mapper, db, feats, cfg, ast,
        cfg.track_seed && cfg.sensor_map ? calib.track_priors.get() : nullptr);
    const double map_before_intrinsics = now() - t0;
    if (models.empty()) {
        L::fail(Tag::Map, M::map_no_model_to_work_with);
        events::stage_end(Stage::Map);
        r.exit_code = 1;
        return r;
    }

    events::stage_begin(Stage::Refine);
    try {
        models = finishModels(mapper, models, cfg, verbose);
    } catch (const std::exception& e) {
        L::err_raw(Tag::Map,
                   "[map] finishing passes failed: " + std::string(e.what()) +
                   "; continuing with current model");
    }
    const double t_map = now() - t0;
    events::stage_end(Stage::Refine);
    events::stage_end(Stage::Map);

    resolveImageNames(models, _imagedir);
    std::vector<ModelGauge> gauge;
    const bool auto_metric = fixGauge(models, cfg, _imagedir, verbose, gauge, &sensors, mapped);
    recolorPoints(models, cfg);
    // The gauge is what a screen was missing: every snapshot before this one is
    // in the seed pair's frame, so a run watched to the end left a tilted model
    // on display until the user opened the written one.
    if (!gauge.empty()) progress::gauge(gauge[0].oriented, gauge[0].metric);
    if (!models.empty()) progress::model(models.front(), /*force=*/true);
    // Before the split: the summary reports what was estimated, and the file's
    // one camera per frame size is not that.
    const size_t n_cameras = models.empty() ? 0 : models.front().cameras.size();
    splitCamerasBySize(models, feats);
    writeModels(models, sparsedir, verbose, gauge, &rigs, cfg.point_color);
    // In the mapper's frame, not the gauge's: a scorer that aligns by Sim3 reads both alike.
    if (!ast.pre_weld.empty()) {
        resolveImageNames(ast.pre_weld, _imagedir);
        writeModels(ast.pre_weld, sparsedir / "pre_weld", verbose, {}, &rigs);
    }

    double prof_assembly = 0;
    const bool flat = cfg.mapper_mode == "flat";
    if (prof && flat) {
        const double assembling = ast.t_levels_wall + ast.t_finish_wall;
        prof_assembly = assembling - ast.prof_accounted;
        L::diag(Tag::Map,
                "[prof] map timeline: prepare %.3f s, build models %.3f s, assembly levels %.3f s, "
                "assembly finish %.3f s, intrinsics %.3f s",
                map_setup, map_before_intrinsics - map_setup - assembling,
                ast.t_levels_wall, ast.t_finish_wall, t_map - map_before_intrinsics);
    }
    g_map_prof.report(t_map, prof_begin, flat, "map", map_setup, prof_assembly);

    // ---- report ----
    const Reconstruction& rec = models.front();
    double mean = 0, median = 0;
    size_t nobs = 0;
    reprojStats(rec, feats, mean, median, nobs);
    const uint32_t reg = rec.numRegistered();
    L::out(Tag::Run, M::sum_header);
    L::out(Tag::Run, M::sum_extract,
           {format_duration(t_extract), (long long)est.images,
            (long long)est.features});
    if (est.masked_images) {
        // Over what this run extracted, like the warning above: a reused
        // feature file does not say what a mask took out of it.
        const uint64_t before = est.features_new + est.masked_out;
        L::out(Tag::Run, M::sum_masks,
               {(long long)est.masked_images, (long long)est.images,
                (long long)est.masked_out,
                L::num(before ? 100.0 * est.masked_out / before : 0.0, 1)});
    }
    if (reused_matches)
        L::out(Tag::Run, M::sum_match_reused,
               {(long long)mstats.kept, (long long)mstats.inliers});
    else
        L::out(Tag::Run, M::sum_match,
               {format_duration(t_match), (long long)mstats.kept, (long long)mstats.pairs,
                (long long)mstats.inliers, (long long)mstats.putative});
    L::out(Tag::Run, M::sum_map,
           {format_duration(t_map), (long long)reg, (long long)est.images,
            (long long)rec.points3D.size(), (long long)n_cameras});
    printAssembly(ast, models.size(), Tag::Run);
    printFolderCoverage(models, db);
    writeUnregisteredList(models, db, _imagedir);
    L::out(Tag::Run, M::sum_total,
           {format_duration(t_extract + t_match + t_map)});
    L::out(Tag::Run, M::sum_model_error,
           {L::num(mean, 3), L::num(median, 3), (long long)nobs});
    if (models.size() > 1) {
        // A fragmented capture: sparse/0 is the largest component, the rest are
        // separate reconstructions with no known transform between them (D41).
        L::out(Tag::Run, M::sum_components,
               {(long long)models.size(), (long long)distinctRegistered(models),
                (long long)est.images});
        printExtraModels(models, feats);
    }
    L::out(Tag::Run, M::sum_written,
           {models.size() > 1
                ? sparsedir.string() + "/{0.." + std::to_string(models.size() - 1) + "}"
                : (sparsedir / "0").string()});

    // Verdict, so a batch run can be scanned without reading every number.
    // Thresholds are deliberately loose -- this flags "obviously broken", not
    // "not as good as COLMAP".
    const double frac = est.images ? (double)reg / est.images : 0.0;
    // Everything the exit code says, said as data. A front end reads this
    // instead of the status: 3 and 4 cannot both be reported, and this can.
    auto emitResult = [&](bool part) {
        r.registered = reg;
        r.images = est.images;
        r.points = (int64_t)rec.points3D.size();
        r.models = (int64_t)models.size();
        r.mean_reproj = mean;
        r.median_reproj = median;
        r.partial = part;
        r.metric = auto_metric;
        r.sparse_dir = sparsedir;
        Event ev;
        ev.kind = Event::Kind::Result;
        ev.stage = Stage::Finish;
        ev.registered = reg;
        ev.images = est.images;
        ev.points = (int64_t)rec.points3D.size();
        ev.models = (int64_t)models.size();
        ev.mean_reproj = mean;
        ev.partial = part;
        ev.metric = auto_metric;
        events::emit(ev);
    };
    if (reg < 2 || rec.points3D.empty()) {
        L::out(Tag::Run, M::result_failed);
        emitResult(true);
        { r.exit_code = 2; return r; }
    }
    const bool partial = frac < 0.5 || mean > 2.0;
    emitResult(partial);
    if (partial) L::out(Tag::Run, M::result_partial, {L::num(100 * frac, 0), L::num(mean, 2)});
    // A sound model in the wrong gauge is still a sound model, so the metric
    // verdict takes the exit status only when nothing about the reconstruction
    // itself claims it -- but it is always printed, and the GUI reads the line.
    if (!auto_metric) L::out(Tag::Run, M::result_not_metric);
    if (!partial && auto_metric)
        L::out(Tag::Run, M::result_ok, {L::num(100 * frac, 0), L::num(mean, 2)});
    r.exit_code = partial ? 3 : (auto_metric ? 0 : 4);
    return r;
}

// ---------------------------------------------------------------------------
// RunContext
// ---------------------------------------------------------------------------

// Restoring on destruction is what lets a front end run a second job, and what
// keeps a thrown Cancelled from leaving the sinks pointing at a dead object.
RunContext::~RunContext() {
    slog::set_sink({});
    events::set_sink({});
    cancel::set_token(nullptr);
    progress::set_dir("");
}

void RunContext::set_log(slog::Sink s) { slog::set_sink(std::move(s)); }
void RunContext::set_events(events::Sink s) { events::set_sink(std::move(s)); }
void RunContext::set_cancel(const std::atomic<bool>* flag) { cancel::set_token(flag); }
void RunContext::set_progress_dir(const std::string& dir) { progress::set_dir(dir); }

// ---------------------------------------------------------------------------
// Reading a settings list
// ---------------------------------------------------------------------------

namespace {

// --camera-model / --focal / --distortion / --principal-point: a bare value
// sets the dataset-wide default (a table field), PREFIX=VALUE names one camera
// group (not one).
bool cameraOverrideArg(SfmConfig& cfg, OverrideKind kind, const std::string& v,
                       std::set<std::string>& seen, std::string& err) {
    const char* flag = kind == OverrideKind::Focal            ? "focal"
                       : kind == OverrideKind::Distortion     ? "distortion"
                       : kind == OverrideKind::PrincipalPoint ? "principal-point"
                                                              : "camera-model";
    const char* form = kind == OverrideKind::Focal            ? "F or PREFIX=F"
                       : kind == OverrideKind::Distortion     ? "k1,k2,... or PREFIX=k1,k2,..."
                       : kind == OverrideKind::PrincipalPoint ? "CX,CY or PREFIX=CX,CY"
                                                              : "MODEL or PREFIX=MODEL";
    if (!parseCameraOverride(v, kind, cfg.camera.overrides)) {
        err = std::string("bad --") + flag + " '" + v + "' (" + form + ")";
        return false;
    }
    if (v.find('=') != std::string::npos) return true;  // per-group only
    switch (kind) {
        case OverrideKind::Focal: cfg.focal = std::atof(v.c_str()); break;
        case OverrideKind::Distortion: cfg.distortion = v; break;
        case OverrideKind::PrincipalPoint: cfg.principal_point = v; break;
        case OverrideKind::Model: {
            CamModel m;
            if (!parseCamModelName(v, m)) {
                err = "unknown --camera-model '" + v + "'";
                return false;
            }
            cfg.camera_model = v;
            break;
        }
    }
    seen.insert(flag);
    return true;
}

bool cameraOverrideName(const std::string& a, OverrideKind& kind) {
    if (a == "--camera-model") kind = OverrideKind::Model;
    else if (a == "--focal") kind = OverrideKind::Focal;
    else if (a == "--distortion") kind = OverrideKind::Distortion;
    else if (a == "--principal-point") kind = OverrideKind::PrincipalPoint;
    else return false;
    return true;
}

}  // namespace

std::string finalizeStageConfig(SfmConfig& cfg, uint32_t cmd, const std::set<std::string>& seen,
                                const std::string& manifest_path, AutoInputs* in) {
    if (!in && manifest_path.empty()) return cfg.finalize(cmd);

    // Presets first, the file next, the command line over both. Sequence
    // defaults need the complete list, including declarations in the file.
    std::vector<PresetChange> moved;
    if (std::string err = applyPresets(cfg, seen, moved); !err.empty()) return err;
    if (!manifest_path.empty()) {
        Manifest man;
        try {
            man = manifest_read(manifest_path);
        } catch (const std::exception& e) {
            return e.what();
        }
        std::string& images = in ? in->image_dir : cfg.image_dir;
        if (std::string err = manifest_apply(man, cfg, seen, images); !err.empty())
            return manifest_path + ": " + err;
        if (in && !man.mask_dir.empty()) in->mask_dir_explicit = true;
    }
    applySequenceDefaults(cfg, seen, moved);
    if (in) in->preset_changes = std::move(moved);
    return cfg.finalize(cmd);
}

std::string parse_auto_args(const std::vector<std::string>& args, AutoRequest& out,
                            std::string* finish_command) {
    // setConfigField consumes argv the way main() gets it; this is that view.
    std::vector<char*> argv;
    argv.reserve(args.size());
    for (const std::string& a : args) argv.push_back(const_cast<char*>(a.c_str()));
    const int argc = (int)argv.size();

    SfmConfig& cfg = out.cfg;
    std::set<std::string> seen;
    std::string imagedir, workspace, manifest_path;
    bool maskdir_explicit = false;

    for (int i = 0; i < argc; i++) {
        const std::string a = args[(size_t)i];
        if (a == "--help" || a == "-h") { out.wants_help = true; return {}; }
        if (a == "--output" || a == "-o") {
            if (i + 1 >= argc) return "--output: missing value";
            workspace = args[(size_t)++i];
            continue;
        }
        if (a == "--manifest") {
            if (i + 1 >= argc) return "--manifest: missing value";
            manifest_path = args[(size_t)++i];
            continue;
        }
        if (a == "--rig") {
            if (i + 1 >= argc) return "--rig: missing value";
            RigDef d;
            if (std::string err = parseRigArg(args[(size_t)++i], d); !err.empty()) return err;
            cfg.rigs.push_back(std::move(d));
            continue;
        }
        if (a == "--sequence") {
            if (i + 1 >= argc) return "--sequence: missing value";
            SequenceDef d;
            if (std::string err = parseSequenceArg(args[(size_t)++i], d); !err.empty())
                return err;
            cfg.sequences.push_back(std::move(d));
            continue;
        }
        if (a == "--data-type")
            return "--data-type is retired: declare ordered frames with --sequence, give "
                   "internet photos --camera-mode image, and choose pairing with --pairs";
        if (a == "--progress-dir") {
            if (i + 1 >= argc) return "--progress-dir: missing value";
            out.progress_dir = args[(size_t)++i];
            continue;
        }
        if (finish_command && a == "--finish-command") {
            if (i + 1 >= argc) return "--finish-command: missing value";
            *finish_command = args[(size_t)++i];
            continue;
        }
        // Claimed, not merely cleared: manifest_apply fills in anything the
        // command line did not claim, and a manifest naming a mask_dir would
        // otherwise hand the masks back to a run that just refused them.
        if (a == "--no-masks") {
            cfg.mask_dir.clear();
            maskdir_explicit = true;
            seen.insert("masks");
            continue;
        }
        if (a == "--no-manage") {
            cfg.manager.do_merge = cfg.manager.do_grow = cfg.manager.do_reseed = false;
            cfg.manager.do_audit = cfg.manager.do_split = cfg.manager.do_duplicate_split = false;
            continue;
        }
        if (OverrideKind kind; cameraOverrideName(a, kind)) {
            if (i + 1 >= argc) return a + ": missing value";
            std::string err;
            if (!cameraOverrideArg(cfg, kind, args[(size_t)++i], seen, err)) return err;
            continue;
        }
        std::string err;
        const FieldResult r =
            setConfigField(cfg, CMD_AUTO, a, argc, argv.data(), i, seen, err);
        if (r == FieldResult::Error) return err;
        if (r == FieldResult::Ok) continue;
        if (a[0] == '-') return "unknown option " + a;
        if (!imagedir.empty()) return "unexpected argument '" + a + "'";
        imagedir = a;
    }
    if (workspace.empty()) return "--output WORKSPACE is required";
    maskdir_explicit = maskdir_explicit || seen.count("masks") || seen.count("mask-dir");

    out.in.image_dir = std::move(imagedir);
    out.in.mask_dir_explicit = maskdir_explicit;
    if (std::string err = finalizeStageConfig(cfg, CMD_AUTO, seen, manifest_path, &out.in);
        !err.empty())
        return err;
    if (std::string err = cfg.resolveDevice(); !err.empty()) return err;

    out.workspace = std::move(workspace);
    out.in.explicit_flags = std::move(seen);
    return {};
}

}  // namespace sfm
