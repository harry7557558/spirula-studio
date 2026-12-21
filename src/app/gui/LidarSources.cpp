// Laser scans on the dataset screen: the files, what they hold, and the
// switches a run with them has (app/gui/LidarStep.h does the work).

#include "app/gui/GuiApp.h"

#include "app/LidarDataset.h"
#include "app/gui/Ui.h"
#include "checkpoint/SplatFormats.h"
#include "data/ImageDiscovery.h"
#include "data/PointCloudFile.h"
#include "data/XbinReader.h"
#include "i18n/catalog/Dataset.h"
#include "i18n/catalog/Lidar.h"
#include "i18n/catalog/SourcePreview.h"
#include "mesh/MeshImport.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <optional>

namespace fs = std::filesystem;
namespace dmsg = spirula::i18n::msg::dataset;
namespace ldmsg = spirula::i18n::msg::lidar;
namespace pmsg = spirula::i18n::msg::preview;
using spirula::i18n::format;

namespace gui {
namespace {

std::string lower_ext(const std::string& path) {
    std::string ext = fs::path(path).extension().string();
    for (char& c : ext) c = (char)std::tolower((unsigned char)c);
    return ext;
}

std::vector<std::string> las_files_in(const fs::path& dir) {
    std::vector<std::string> out;
    std::error_code ec;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
        if (it->is_regular_file(ec) && !image_discovery::is_hidden(it->path()) &&
            lower_ext(it->path().string()) == ".las")
            out.push_back(it->path().string());
    std::sort(out.begin(), out.end());
    return out;
}

// LCC Studio's developer_data/ (raw/ and perspective/ COLMAP datasets beside the
// LiDAR map) or nCore_data/ (both under colmap/, the map under lidar/), matched by
// layout since either may be renamed; `dir` is one of them, inside one, or above.
bool find_xgrids_export(const fs::path& dir, fs::path& raw, std::vector<std::string>& clouds) {
    std::error_code ec;
    fs::path at = dir;
    if (at.filename() == "raw" || at.filename() == "perspective") at = at.parent_path();
    std::vector<fs::path> roots{at, at / "colmap"};
    std::vector<fs::path> subs;
    for (fs::directory_iterator it(at, ec), end; !ec && it != end; it.increment(ec))
        if (it->is_directory(ec) && !image_discovery::is_hidden(it->path()))
            subs.push_back(it->path());
    std::sort(subs.begin(), subs.end());
    for (const fs::path& s : subs) {
        roots.push_back(s);
        roots.push_back(s / "colmap");
    }
    for (const fs::path& root : roots) {
        if (!fs::is_directory(root / "raw" / "sparse", ec) ||
            !fs::is_directory(root / "raw" / "images", ec))
            continue;
        clouds = las_files_in(root);
        if (clouds.empty()) clouds = las_files_in(root.parent_path() / "lidar");
        if (clouds.empty()) continue;
        raw = root / "raw";
        return true;
    }
    return false;
}

}  // namespace

bool GuiApp::is_lidar_drop(const std::string& path) {
    if (image_discovery::is_hidden(path)) return false;
    const std::string ext = lower_ext(path);
    return ext == ".e57" || ext == ".las" || ext == ".laz" || ext == ".xbin";
}

int64_t GuiApp::taken_photos(const LidarInput& in) {
    int64_t n = 0;
    for (const LidarInput::Camera& c : in.cameras)
        if (c.pick.taken) n += app::lidar::frames_at_rate(c.frames, c.seconds, c.pick.fps);
    return n;
}

bool GuiApp::ply_is_point_cloud(const std::string& path) {
    if (image_discovery::is_hidden(path)) return false;
    return lower_ext(path) == ".ply" && !spirula::sniff_splat_format(path) &&
           !meshing::ply_is_mesh(path);
}

bool GuiApp::read_lidar_input(const std::string& path, LidarInput& in) {
    std::error_code ec;
    in = LidarInput{};
    in.path = in.edit = fs::absolute(path, ec).string();
    // A trained splat reads as points too, but it holds no scanner position
    // and keeps its colour in f_dc_*: no view of it can place the photos, and
    // the Align step would fail only after the whole reconstruction.
    if (spirula::sniff_splat_format(in.path)) {
        log(format(ldmsg::scan_is_splat, {in.path}));
        return false;
    }
    try {
        spirula::cloud::Reader r(in.path);
        if (r.e57())
            for (const auto& im : r.e57()->images()) in.photos += im.has_pose;
        if (spirula::xbin::Reader* x = r.xbin()) {
            for (const spirula::xbin::Camera& c : x->cameras()) {
                in.cameras.push_back({c.name, c.fisheye, c.frames, c.seconds, c.spare});
                in.cameras.back().pick.taken = !c.spare;
            }
            in.photos = taken_photos(in);
        }
        in.points = r.info().points;
        in.stations = r.info().stations;
    } catch (const std::exception& e) {
        log(format(ldmsg::scan_unreadable, {in.path, std::string(e.what())}));
        return false;
    }
    // A row per camera from the start, its fisheyes cut, as a 360
    // camera's own files are: the lens border is in every one of their frames.
    for (const LidarInput::Camera& c : in.cameras) {
        in.stencil.cameras[c.name].detect_border = c.fisheye;
        _border_enable = _border_enable || c.fisheye;
    }
    return true;
}

void GuiApp::add_lidar_sources(const std::vector<std::string>& paths) {
    const size_t first_new = _lidar.size();
    for (const std::string& p : paths) {
        if (p.empty()) continue;
        LidarInput in;
        if (!read_lidar_input(p, in)) continue;
        if (std::any_of(_lidar.begin(), _lidar.end(),
                        [&](const LidarInput& l) { return l.path == in.path; }))
            continue;
        // A capture's recorded poses carry its cameras' factory mounts. With the box off,
        // a capture alone gets its photographs refined.
        if (spirula::xbin::is_xbin_path(in.path)) _lidar_keep_poses = false;
        _lidar.push_back(std::move(in));
    }
    if (first_new < _lidar.size()) select_source(_lidar[first_new].path, true);
    refresh_sources();
}

void GuiApp::replace_lidar_source(size_t i, const std::string& path) {
    LidarInput in;
    if (i >= _lidar.size()) return;
    if (!read_lidar_input(path, in)) {
        _lidar[i].edit = _lidar[i].path;
        return;
    }
    _lidar[i] = std::move(in);
    refresh_sources();
}

void GuiApp::clear_lidar_sources() {
    _lidar.clear();
    if (_mask_preview_scan >= 0) _segment.close();
    _mask_preview_scan = -1;
    _mask_try_scan = -1;
    _scan_photos_for = SIZE_MAX;
    _lidar_photos = true;
    _lidar_in_frame = false;
    _lidar_keep_poses = true;
}

bool GuiApp::add_xgrids_export(const std::string& dir) {
    fs::path raw;
    std::vector<std::string> clouds;
    if (!find_xgrids_export(fs::path(dir), raw, clouds)) return false;
    add_dataset_folder(raw.string());
    add_lidar_sources(clouds);
    _lidar_in_frame = true;
    _use_found_masks = true;
    _flip_found_masks = true;
    // Nothing may be written into the export: its photos and masks are read
    // where they are (any other import folds the masks into the dataset's
    // masks/, which here is theirs), and no stencil is merged into them.
    _photo_import = PhotoImport::InPlace;
    _border_enable = false;
    log(ldmsg::xgrids_found.get());
    return true;
}

bool GuiApp::scanner_poses_offered() const {
    if (!_sources.empty() || _lidar.empty()) return false;
    std::vector<std::vector<spirula::cloud::Station>> stations;
    bool photos = false;
    for (const LidarInput& l : _lidar) {
        stations.push_back(l.stations);
        photos = photos || l.photos > 0;
    }
    return photos && app::lidar::scans_share_frame(stations);
}

LidarJob GuiApp::lidar_job() const {
    LidarJob j;
    for (const LidarInput& l : _lidar) {
        j.clouds.push_back(l.path);
        if (l.photos > 0) j.with_photos.push_back(l.path);
        for (const LidarInput::Camera& c : l.cameras) j.xbin_cameras[l.path].push_back(c.pick);
        if (!l.cameras.empty() && l.place_only && !_sources.empty()) j.xbin_place_only.insert(l.path);
    }
    j.decoder.ffmpeg_exe = _ffmpeg_exe;
    j.decoder.external = _sfm_job.prep.force_external_decode;
    j.decoder.device = _native_device_uuid;
    // With nothing else, the scans' photographs are the dataset: always used,
    // and there is no other model to be in their frame.
    j.scan_photos = _lidar_photos || _sources.empty();
    j.in_frame = _lidar_in_frame && !_sources.empty();
    j.scanner_only = _lidar_keep_poses && scanner_poses_offered();
    j.flip_masks = _use_found_masks && _flip_found_masks;
    return j;
}

void GuiApp::draw_lidar_rows(float path_w, bool one_line) {
    int remove = -1;
    ImGui::PushID("lidar");
    _lidar_row_h.resize(_lidar.size(), 0.0f);
    const int selected = selected_scan();
    for (size_t i = 0; i < _lidar.size(); i++) {
        ImGui::PushID((int)i);
        const float row_y = ImGui::GetCursorScreenPos().y;
        if (row_select_begin(_lidar_row_h[i], (int)i == selected))
            select_source(_lidar[i].path, true);
        ImGui::SetNextItemWidth(path_w);
        ui::InputTextRaw("##in", &_lidar[i].edit);
        if (ImGui::IsItemActivated()) select_source(_lidar[i].path, true);
        if (ImGui::IsItemDeactivatedAfterEdit() && _lidar[i].edit != _lidar[i].path)
            replace_lidar_source(i, _lidar[i].edit);
        ImGui::SameLine();
        if (ui::IconButton(dmsg::browse, Icon::Folder, ui::Tone::Normal)) {
            _pick_lidar = (int)i;
            open_pick(PickAction::LidarSource, ldmsg::pick_scan.get(), FileDialog::Mode::File,
                      {".e57", ".las", ".ply", ".xbin"});
        }
        ImGui::SameLine();
        if (ui::IconButton(dmsg::remove, Icon::Trash, ui::Tone::Normal)) remove = (int)i;
        // Where a video row has its rate box, which a camera's lines below use too.
        ImGui::SameLine();
        const float rate_x = ImGui::GetCursorScreenPos().x;
        if (!one_line) ImGui::NewLine();
        ui::Text(ldmsg::scan_row, {(long long)_lidar[i].points, (long long)_lidar[i].photos});
        draw_capture_cameras(_lidar[i], rate_x);
        _lidar_row_h[i] = ImGui::GetCursorScreenPos().y - row_y - ImGui::GetStyle().ItemSpacing.y;
        ImGui::PopID();
    }
    ImGui::PopID();
    if (remove >= 0 && !dataset_busy()) {
        _lidar.erase(_lidar.begin() + remove);
        forget_scan((size_t)remove);
        refresh_sources();
    }
}

void GuiApp::draw_capture_cameras(LidarInput& in, float rate_x) {
    int taken = 0;
    for (const LidarInput::Camera& c : in.cameras) taken += c.pick.taken;
    for (size_t k = 0; k < in.cameras.size(); k++) {
        LidarInput::Camera& cam = in.cameras[k];
        ImGui::PushID((int)k);
        // The last camera cannot go too: without photographs the capture has no poses to give.
        ImGui::BeginDisabled(dataset_busy() || (cam.pick.taken && taken == 1));
        if (ui::CheckboxRaw(cam.name.c_str(), &cam.pick.taken)) {
            in.photos = taken_photos(in);
            refresh_sources();
        }
        ImGui::EndDisabled();
        ui::help_on_hover(cam.spare ? ldmsg::capture_camera_spare_help : ldmsg::capture_camera_help);
        ImGui::SameLine();
        ui::TextDisabled(cam.fisheye ? dmsg::lens_fisheye_opencv : dmsg::lens_pinhole);
        ImGui::SameLine();
        ImGui::SetCursorScreenPos({std::max(rate_x, ImGui::GetCursorScreenPos().x),
                                   ImGui::GetCursorScreenPos().y});
        // Its own rate to one decimal, so that typing what the box showed keeps every frame.
        const float own = cam.frames > 1 && cam.seconds > 0
                              ? (float)(std::round((cam.frames - 1) / cam.seconds * 10.0) / 10.0)
                              : 0.0f;
        if (!cam.fps_editing) cam.fps_text = fps_label(cam.pick.fps > 0.0f ? cam.pick.fps : own);
        ImGui::BeginDisabled(dataset_busy() || !cam.pick.taken);
        ImGui::SetNextItemWidth(px(84.0f));
        ui::InputTextRaw("##fps", &cam.fps_text);
        cam.fps_editing = ImGui::IsItemActive();
        if (ImGui::IsItemDeactivatedAfterEdit()) {
            if (const std::optional<float> v = parse_fps(cam.fps_text))
                cam.pick.fps = *v == 0.0f || (own > 0.0f && *v >= own) ? 0.0f : *v;
            in.photos = taken_photos(in);
            refresh_sources();
        }
        ImGui::EndDisabled();
        ui::help_on_hover(ldmsg::capture_camera_fps_help, {fps_label(own)});
        ImGui::PopID();
    }
    // Only beside photographs of the user's own: alone, the capture's are all the dataset has.
    if (!in.cameras.empty() && !_sources.empty() && !_lidar_in_frame) {
        ImGui::BeginDisabled(dataset_busy());
        if (ui::Checkbox(ldmsg::scan_photos_place_only, &in.place_only)) refresh_sources();
        ImGui::EndDisabled();
        ui::help_on_hover(ldmsg::scan_photos_place_only_help);
    }
}

void GuiApp::draw_lidar_options() {
    if (_lidar.empty()) return;
    // The scan-photos box never leaves a capture's photographs out: its points have no colour,
    // so views rendered from them would place nothing. Its row says how they are used.
    bool photos = false;
    for (const LidarInput& l : _lidar) photos = photos || (l.photos > 0 && l.cameras.empty());
    if (scanner_poses_offered()) {
        ui::Checkbox(ldmsg::keep_scanner_poses, &_lidar_keep_poses);
        ui::help_on_hover(ldmsg::keep_scanner_poses_help);
    } else if (photos && !_sources.empty() && !_lidar_in_frame) {
        ui::Checkbox(ldmsg::use_scan_photos, &_lidar_photos);
        ui::help_on_hover(ldmsg::use_scan_photos_help);
    }
    if (!_sources.empty()) {
        ui::Checkbox(ldmsg::scan_in_frame, &_lidar_in_frame);
        ui::help_on_hover(ldmsg::scan_in_frame_help);
    }
    if (effective_engine() != Engine::BuiltIn)
        ui::TextColoredWrapped(kWarn, ldmsg::scan_needs_builtin);
    else
        ui::TextDisabled(ldmsg::scan_replaces_geometry);
}

bool GuiApp::scan_photos_busy() const {
    return _scan_photos.valid() &&
           _scan_photos.wait_for(std::chrono::seconds(0)) != std::future_status::ready;
}

bool GuiApp::scan_preview_needs_workspace(size_t scan) const {
    return scan < _lidar.size() && _lidar[scan].cameras.empty();
}

void GuiApp::open_scan_mask_preview(size_t scan, const std::string& camera, bool edit_camera) {
    if (native_work_busy() || scan >= _lidar.size() ||
        (scan_preview_needs_workspace(scan) && _workspace.empty()))
        return;
    const LidarInput& l = _lidar[scan];
    std::string cam = camera;
    if (!l.cameras.empty() &&
        std::none_of(l.cameras.begin(), l.cameras.end(), [&](const LidarInput::Camera& c) {
            return c.name == cam && c.pick.taken;
        }))
        for (const LidarInput::Camera& c : l.cameras)
            if (c.pick.taken) {
                cam = c.name;
                break;
            }
    _mask_try_camera = cam;
    const LidarJob job = lidar_job();
    const std::string ws = _workspace;
    // The cameras already decoded stay while the panel is on this capture.
    const std::string scratch =
        !_scan_scratch.empty() && _scan_scratch_for == l.path
            ? _scan_scratch
            : (fs::temp_directory_path() /
               ("spirula-scan-preview-" +
                std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())))
                  .string();
    _scan_photos_for = scan;
    _scan_camera = edit_camera ? std::optional<std::string>(cam) : std::nullopt;
    _scan_photos_cancel = false;
    log(format(ldmsg::scan_photos_extracting, {l.path}));
    _scan_photos = std::async(std::launch::async, [this, job, scan, ws, scratch, cam] {
        ScanPhotos out;
        out.scratch = scratch;
        if (!extract_scan_photos(job, scan, ws, scratch, cam, _scan_photos_cancel, out.dir,
                                 out.error) &&
            out.error.empty())
            out.error = "-";
        return out;
    });
}

void GuiApp::drop_scan_scratch() {
    std::error_code ec;
    if (!_scan_scratch.empty()) fs::remove_all(_scan_scratch, ec);
    _scan_scratch.clear();
    _scan_scratch_for.clear();
}

void GuiApp::pump_scan_photos() {
    if (!_scan_photos.valid() || scan_photos_busy()) return;
    ScanPhotos got = _scan_photos.get();
    // Removed on every way out but the panel opening on them, which takes the
    // ones it showed until now instead: opening joins the threads reading them.
    struct Drop {
        std::string dir;
        ~Drop() { std::error_code ec; if (!dir.empty()) fs::remove_all(dir, ec); }
    } drop{got.scratch == _scan_scratch ? std::string() : got.scratch};
    const std::optional<SegmentPanel::EditRequest> edit = std::exchange(_scan_edit, std::nullopt);
    const std::optional<std::string> camera = std::exchange(_scan_camera, std::nullopt);
    const size_t scan = _scan_photos_for;
    if (scan >= _lidar.size()) return;   // removed meanwhile (forget_scan)
    if (!got.error.empty()) {
        log(format(ldmsg::scan_photos_failed, {_lidar[scan].path, got.error}));
        return;
    }
    if (native_work_busy()) return;
    stop_inference_users();
    close_splat();
    if (!freeze_native_device()) return;
    _mask_preview_scan = (int)scan;
    PrepInput photos;
    photos.path = got.dir;
    open_segment(preview_source_for(photos, ""));
    if (camera) _segment.edit_camera(*camera);
    drop.dir = got.scratch == _scan_scratch ? std::string() : std::exchange(_scan_scratch, got.scratch);
    _scan_scratch_for = _lidar[scan].path;
    if (edit) _segment.edit_saved(*edit);
}

void GuiApp::forget_scan(size_t scan) {
    auto shift = [&](int& row) {
        if (row == (int)scan) row = -1;
        else if (row > (int)scan) row--;
    };
    if (_mask_preview_scan == (int)scan) _segment.close();
    shift(_mask_preview_scan);
    shift(_mask_try_scan);
    // Its photographs, still being taken out, open nothing.
    if (_scan_photos_for == scan) {
        _scan_photos_for = SIZE_MAX;
        _scan_photos_cancel = true;
    }
    else if (_scan_photos_for > scan && _scan_photos_for != SIZE_MAX) _scan_photos_for--;
}

}  // namespace gui
