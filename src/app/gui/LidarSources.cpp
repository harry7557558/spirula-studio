// Laser scans on the dataset screen: the files, what they hold, and the
// switches a run with them has (app/gui/LidarStep.h does the work).

#include "app/gui/GuiApp.h"

#include "app/LidarDataset.h"
#ifdef SS_TOOL_SFM
#include "app/BagLidar.h"
#endif
#include "app/gui/Ui.h"
#include "checkpoint/SplatFormats.h"
#include "data/ImageDiscovery.h"
#include "data/JsonWrite.h"
#include "data/PointCloudFile.h"
#include "data/rosbag/BagScan.h"
#include "i18n/catalog/Dataset.h"
#include "i18n/catalog/Lidar.h"
#include "i18n/catalog/Rosbag.h"
#include "mesh/MeshImport.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <filesystem>

namespace fs = std::filesystem;
namespace dmsg = spirula::i18n::msg::dataset;
namespace ldmsg = spirula::i18n::msg::lidar;
namespace rmsg = spirula::i18n::msg::rosbag;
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
    return ext == ".e57" || ext == ".las" || ext == ".laz";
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
    if (is_bag_path(in.path)) {
        in.bag = true;
        return true;
    }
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
        in.points = r.info().points;
        in.stations = r.info().stations;
    } catch (const std::exception& e) {
        log(format(ldmsg::scan_unreadable, {in.path, std::string(e.what())}));
        return false;
    }
    return true;
}

void GuiApp::add_lidar_sources(const std::vector<std::string>& paths) {
    const size_t first_new = _lidar.size();
    for (const std::string& p : paths) {
        if (p.empty()) continue;
        LidarInput in;
        if (!read_lidar_input(p, in)) continue;
        if (std::none_of(_lidar.begin(), _lidar.end(),
                         [&](const LidarInput& l) { return l.path == in.path; }))
            _lidar.push_back(std::move(in));
    }
    if (first_new < _lidar.size()) select_source(_lidar[first_new].path, true);
    refresh_sources();
}

void GuiApp::move_scan_bags() {
    bool moved = false;
    for (size_t i = _sources.size(); i-- > 0;) {
        const PrepInput& s = _sources[i];
        if (!s.is_bag || !s.bag_scan || !s.bag_scan->cameras().empty() ||
            spirula::rosbag::default_lidar(*s.bag_scan) < 0)
            continue;
        LidarInput in;
        in.path = in.edit = s.path;
        in.bag = true;
        in.select = s.bag;
        in.clip_start = s.clip_start;
        in.clip_end = s.clip_end;
        const bool selected = _source_sel == s.path && !_source_sel_scan;
        if (std::none_of(_lidar.begin(), _lidar.end(), [&](const LidarInput& l) { return l.path == in.path; }))
            _lidar.push_back(std::move(in));
        if (selected) select_source(s.path, true);
        _sources.erase(_sources.begin() + (ptrdiff_t)i);
        _source_path_edits.erase(_source_path_edits.begin() + (ptrdiff_t)i);
        moved = true;
    }
    if (!moved) return;
    mark_source_metadata_dirty();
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

bool GuiApp::scans_only() const {
    if (!_sources.empty()) return false;
    bool bag = false;
    size_t scans = 0;
    for (const LidarInput& l : _lidar) {
        if (l.photos > 0) return false;
        if (l.bag && l.select.lidar == "none") continue;
        scans++;
        bag = bag || (l.bag && l.select.lidar != "none");
    }
    return bag || scans > 1;
}

LidarJob GuiApp::lidar_job() const {
    LidarJob j;
    JsonWriter bag_settings(false);
    bag_settings.array();
    for (const LidarInput& l : _lidar) {
        if (l.bag) {
            if (l.select.lidar == "none") continue;
#ifdef SS_TOOL_SFM
            ScanBag b;
            b.bag = l.path;
            b.cloud = app::bag_cloud_path(l.path, (fs::path(_workspace) / "lidar").string());
            b.lidar = l.select.lidar;
            b.imu = l.select.lidar_imu;
            b.from = l.clip_start;
            b.to = l.clip_end;
            bag_settings.array().value(b.lidar).value(b.imu)
                .raw(json_number_exact(b.from)).raw(json_number_exact(b.to)).end();
            j.clouds.push_back(b.cloud);
            j.followed.push_back(b.cloud);
            j.bags.push_back(std::move(b));
#endif
            continue;
        }
        j.clouds.push_back(l.path);
        if (l.photos > 0) j.with_photos.push_back(l.path);
    }
    bag_settings.end();
    if (!j.bags.empty()) j.bag_settings = bag_settings.str();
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
                      {".e57", ".las", ".ply", ".bag", ".mcap", ".db3"});
        }
        ImGui::SameLine();
        if (ui::IconButton(dmsg::remove, Icon::Trash, ui::Tone::Normal)) remove = (int)i;
        if (one_line) ImGui::SameLine();
        if (!_lidar[i].readable) {
            ui::TextColoredWrapped(kErr, ldmsg::scan_unavailable);
        } else if (_lidar[i].bag) {
            const BagProbeInfo b = _bag_probe.get(_lidar[i].path);
            const auto& choice = _lidar[i].select.lidar;
            const int topic = !b.scan ? -1 : choice == "auto" ? spirula::rosbag::default_lidar(*b.scan)
                                                              : b.scan->topic(choice);
            if (!b.done) {
                ui::TextDisabled(rmsg::gui_reading, {(long long)std::lround(100.0 * b.progress)});
            } else if (!b.error.empty() || topic < 0) {
                ui::TextColored(kErr, b.error.empty() ? rmsg::gui_no_lidar : rmsg::gui_unreadable);
                if (!b.error.empty() && ImGui::IsItemHovered()) ui::SetTooltipRaw(b.error);
            } else {
                ui::Text(ldmsg::scan_row_bag, {(long long)b.scan->topics[(size_t)topic].stamps.size()});
            }
        } else {
            ui::Text(ldmsg::scan_row, {(long long)_lidar[i].points, (long long)_lidar[i].photos});
        }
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

void GuiApp::draw_lidar_options() {
    if (_lidar.empty() || scans_only()) return;
    bool photos = false;
    for (const LidarInput& l : _lidar) photos = photos || l.photos > 0;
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

void GuiApp::open_scan_mask_preview(size_t scan, std::optional<std::string> camera) {
    if (native_work_busy() || scan >= _lidar.size() || _workspace.empty()) return;
    const std::string cloud = _lidar[scan].path;
    std::string& into = _scan_photo_dirs[cloud];
    if (into.empty()) {
        std::error_code ec;
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        into = (fs::temp_directory_path(ec) / ("spirula-scan-photos-" + std::to_string(stamp))).string();
    }
    _scan_photos_for = scan;
    _scan_camera = std::move(camera);
    log(format(ldmsg::scan_photos_extracting, {cloud}));
    _scan_photos = std::async(std::launch::async, [cloud, into = into] {
        std::string dir, err;
        if (!extract_scan_photos(cloud, into, dir, err) && err.empty()) err = "-";
        return std::make_pair(dir, err);
    });
}

void GuiApp::pump_scan_photos() {
    if (!_scan_photos.valid() || scan_photos_busy()) return;
    const auto [dir, err] = _scan_photos.get();
    const std::optional<SegmentPanel::EditRequest> edit = std::exchange(_scan_edit, std::nullopt);
    const std::optional<std::string> camera = std::exchange(_scan_camera, std::nullopt);
    const size_t scan = _scan_photos_for;
    if (scan >= _lidar.size()) return;   // removed meanwhile (forget_scan)
    if (!err.empty()) {
        log(format(ldmsg::scan_photos_failed, {_lidar[scan].path, err}));
        return;
    }
    if (native_work_busy()) return;
    stop_inference_users();
    close_splat();
    if (!freeze_native_device()) return;
    _mask_preview_scan = (int)scan;
    PrepInput photos;
    photos.path = dir;
    PreviewSource src = preview_source_for(photos, "");
    std::vector<std::string> clouds;
    for (const LidarInput& l : _lidar) clouds.push_back(l.path);
    src.click_source = scan_photo_dir(clouds, scan, _workspace);
    open_segment(src);
    if (camera) _segment.edit_camera(*camera);
    if (edit) _segment.edit_saved(*edit);
}

void GuiApp::remove_scan_photos() {
    if (_scan_photos.valid()) _scan_photos.wait();
    std::error_code ec;
    for (const auto& [cloud, dir] : _scan_photo_dirs) fs::remove_all(dir, ec);
    _scan_photo_dirs.clear();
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
    if (_scan_photos_for == scan) _scan_photos_for = SIZE_MAX;
    else if (_scan_photos_for > scan && _scan_photos_for != SIZE_MAX) _scan_photos_for--;
}

}  // namespace gui
