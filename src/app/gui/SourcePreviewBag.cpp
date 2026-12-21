// SourcePreviewBag.cpp -- a ROS bag in the source preview (SourcePreview.h):
// each camera played as a video, with its rig; the sensors on the first
// camera's clock; then the details: the camera topics it writes, picked with
// its IMU, GNSS, calibration and rig, and what reading it found, as tables.
// docs/notes/rosbag.md.

#include "app/gui/SourcePreview.h"

#include "app/gui/Layout.h"
#include "app/gui/Picture.h"
#include "app/gui/SweepPicture.h"
#include "app/gui/Ui.h"
#include "data/rosbag/BagScan.h"
#include "data/rosbag/RosImage.h"
#include "i18n/catalog/Rosbag.h"
#include "i18n/catalog/SourcePreview.h"
#include "sfm/core/Telemetry.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <numeric>

namespace rb = spirula::rosbag;
namespace rmsg = spirula::i18n::msg::rosbag;
namespace pmsg = spirula::i18n::msg::preview;
using spirula::i18n::format;

namespace gui {

namespace {

std::string rate_text(double hz) {
    char b[32];
    std::snprintf(b, sizeof b, "%.1f", hz);
    return b;
}

// A sensor topic as its combo offers it: the name, the rate, and the type of
// one standing in for an IMU.
std::string sensor_label(const rb::TopicScan& t) {
    std::string s = t.topic;
    if (t.timing.rate_hz > 0) s += "  " + rate_text(t.timing.rate_hz) + " Hz";
    if (t.role == rb::Role::Odometry || t.role == rb::Role::Pose) s += "  " + t.type;
    return s;
}

// `want` ("auto", "none" or a topic) as a combo over the topics of `role`;
// the IMU's also offers odometry and poses that turn (BagScan::attitudes).
bool sensor_combo(const spirula::i18n::Msg& label, const rb::BagScan& s, rb::Role role,
                  int automatic, std::string& want, bool allow_attitude = true, bool allow_none = true) {
    const std::string auto_text =
        format(rmsg::gui_auto, {automatic >= 0 ? s.topics[(size_t)automatic].topic : std::string("-")});
    const std::string shown = want == "auto" || want.empty() ? auto_text
                              : want == "none"               ? std::string(rmsg::gui_none.get())
                                                             : want;
    bool changed = false;
    ImGui::SetNextItemWidth(px(kFormFieldMaxW));
    if (ui::BeginCombo(label, shown.c_str())) {
        auto option = [&](const std::string& text, const std::string& value) {
            if (ui::SelectableRaw(text, want == value) && want != value) {
                want = value;
                changed = true;
            }
        };
        option(auto_text, "auto");
        if (allow_none) option(rmsg::gui_none.get(), "none");
        if (role == rb::Role::Lidar || (role == rb::Role::Imu && !allow_attitude)) {
            for (int i : role == rb::Role::Lidar ? s.lidars() : s.imus()) {
                const rb::TopicScan& t = s.topics[(size_t)i];
                option(sensor_label(t), t.topic);
            }
        } else {
            for (const rb::TopicScan& t : s.topics)
                if (t.role == role) option(sensor_label(t), t.topic);
        }
        if (role == rb::Role::Imu && allow_attitude)
            for (int i : s.attitudes()) option(sensor_label(s.topics[(size_t)i]), s.topics[(size_t)i].topic);
        ImGui::EndCombo();
    }
    return changed;
}

int chosen_lidar(const rb::BagScan& scan, const app::BagSelect& sel) {
    return sel.lidar == "auto" ? rb::default_lidar(scan) : scan.topic(sel.lidar);
}

}  // namespace

void SourcePreview::bag_tick() {
    const std::shared_ptr<const rb::BagScan> scan = _in.bag_scan;
    if (!scan) return;
    const app::BagSelect sel = _in.bag_select;
    if (_in.scan_bag) {
        const std::vector<int> lidars = scan->lidars();
        if (lidars.empty()) return;
        if (std::find(lidars.begin(), lidars.end(), _bag_camera) == lidars.end()) {
            const int chosen = chosen_lidar(*scan, sel);
            _bag_camera = chosen >= 0 ? chosen : lidars.front();
        }
        bag_sweeps(_bag_camera, -1);
        return;
    }
    // What the selection groups into, worked out again only when it changes.
    std::string key = sel.rig ? "rig" : "";
    for (const std::string& t : sel.topics) key += '\n' + t;
    if (key != _bag_choice_key) {
        _bag_choice_key = key;
        rb::Choice c;
        _bag_choice_error.clear();
        _bag_chosen.clear();
        _bag_chosen_folders.clear();
        _bag_groups.clear();
        if (rb::choose(*scan, sel.topics, "none", "none", sel.rig, c, _bag_choice_error)) {
            _bag_chosen = c.topics;
            _bag_chosen_folders = c.folders;
            _bag_groups = c.groups;
        }
        _bag_report = rb::scan_report(*scan);
    }
    // The sensors chosen, on the clock of the first camera written.
    const int first = _bag_chosen.empty() ? -1 : _bag_chosen[0];
    _sensors.load_telemetry(_key + "\nsensors\n" + sel.imu + '\n' + sel.gps + '\n' + std::to_string(first),
                            [scan, sel](sfm::Telemetry& t, std::string& err) {
                                rb::Choice c;
                                if (!rb::choose(*scan, sel.topics, sel.imu, sel.gps, false, c, err))
                                    return false;
                                t = rb::bag_telemetry(*scan, c.topics[0], c.imu, c.gps);
                                return true;
                            });
    // What Frames plays: a camera, or a LiDAR's sweeps.
    std::vector<int> cams = scan->cameras();
    const std::vector<int> lidars = scan->lidars();
    cams.insert(cams.end(), lidars.begin(), lidars.end());
    if (cams.empty()) return;
    if (std::find(cams.begin(), cams.end(), _bag_camera) == cams.end())
        _bag_camera = first >= 0 ? first : cams[0];
    if (std::find(lidars.begin(), lidars.end(), _bag_camera) != lidars.end()) {
        bag_sweeps(_bag_camera, first);
        return;
    }
    // The camera and those triggered with it, side by side on the first one's
    // clock, which is the one extraction clips by (app::bag_layout).
    std::vector<int> group{_bag_camera};
    for (const std::vector<int>& g : _bag_groups)
        if (std::find(g.begin(), g.end(), _bag_camera) != g.end()) group = g;
    _bag_on_sensor_clock = group[0] == first;
    std::string frames = _key + "\nframes";
    for (int t : group) frames += ' ' + std::to_string(t);
    if (frames == _bag_frames_key) return;
    _bag_frames_key = frames;
    const rb::TopicScan& ref = scan->topics[(size_t)group[0]];
    auto reader = std::make_shared<PreviewReader>();
    reader->frames = (long long)ref.stamps.size();
    reader->fps = ref.frame_rate_hz();
    reader->seconds = (double)reader->frames / reader->fps;
    for (int t : group) reader->sizes.push_back({scan->topics[(size_t)t].width, scan->topics[(size_t)t].height});
    if (group.size() > 1)
        for (int t : group) reader->labels.push_back(bag_folder_of(t));
    const std::shared_ptr<const rb::Bag> bag = _in.bag;
    reader->read = [bag, scan, group](long long i, int k, PreviewPixels& out, std::string& err) {
        const rb::TopicScan& r = scan->topics[(size_t)group[0]];
        const rb::TopicScan& t = scan->topics[(size_t)group[(size_t)k]];
        if (!bag || i < 0 || (size_t)i >= r.stamps.size() || t.stamps.empty()) return false;
        // Another camera's message is the one nearest in time.
        size_t j = (size_t)i;
        if (k > 0) {
            const int64_t at = r.stamps[(size_t)i];
            j = (size_t)(std::lower_bound(t.stamps.begin(), t.stamps.end(), at) - t.stamps.begin());
            if (j == t.stamps.size() || (j > 0 && at - t.stamps[j - 1] < t.stamps[j] - at)) j--;
        }
        std::vector<uint8_t> bytes;
        if (j >= t.refs.size() || !bag->fetch(t.refs[j], bytes, err)) return false;
        rb::Rgb8 rgb;
        rb::Depth16 depth;
        if (!rb::decode_rgb8(bag->connections()[t.conn], bytes.data(), bytes.size(), rgb, &depth, err))
            return false;
        out.w = rgb.width;
        out.h = rgb.height;
        out.rgb = std::move(rgb.rgb);
        return true;
    };
    PreviewSource src;
    src.input = _in.path;
    src.is_video = true;
    src.builtin_decode = false;
    src.reader = std::move(reader);
    _video.set(frames, src, {}, {});
}

void SourcePreview::bag_sweeps(int lidar, int clock) {
    const std::shared_ptr<const rb::BagScan> scan = _in.bag_scan;
    const std::shared_ptr<const rb::Bag> bag = _in.bag;
    _bag_on_sensor_clock = clock >= 0;
    const std::string frames = _key + "\nsweeps " + std::to_string(lidar) + ' ' + std::to_string(clock);
    if (frames == _bag_frames_key || !bag) return;
    _bag_frames_key = frames;
    const rb::TopicScan& lt = scan->topics[(size_t)lidar];
    // The sweeps in the order they were taken, decoded one at a time.
    struct Sweeps {
        std::mutex mu;
        std::vector<uint32_t> order;
        std::vector<int64_t> stamps;
        rb::LidarLayout layout;
        rb::LidarSweep sweep;
        long long held = -1;
        SweepFraming framing;
    };
    auto sweeps = std::make_shared<Sweeps>();
    sweeps->order.resize(lt.stamps.size());
    std::iota(sweeps->order.begin(), sweeps->order.end(), 0u);
    std::stable_sort(sweeps->order.begin(), sweeps->order.end(),
                     [&](uint32_t a, uint32_t b) { return lt.stamps[a] < lt.stamps[b]; });
    for (uint32_t k : sweeps->order) sweeps->stamps.push_back(lt.stamps[k]);
    const double period = lt.timing.rate_hz > 0 ? 1.0 / lt.timing.rate_hz : 0.1;
    auto fetch = [bag, scan, lidar, sweeps, period](long long j, std::string& err) {
        if (j == sweeps->held) return true;
        const rb::TopicScan& t = scan->topics[(size_t)lidar];
        std::vector<uint8_t> bytes;
        if (j < 0 || (size_t)j >= sweeps->order.size() || !bag->fetch(t.refs[sweeps->order[(size_t)j]], bytes, err))
            return false;
        sweeps->held = -1;
        if (!rb::decode_lidar(bag->connections()[t.conn], bytes.data(), bytes.size(), period, sweeps->layout,
                              sweeps->sweep))
            return false;
        sweeps->held = j;
        return true;
    };
    // Framed by a sweep a second in: the first is often a partial one.
    std::string unused;
    if (fetch(std::min<long long>(10, (long long)sweeps->order.size() - 1), unused))
        sweeps->framing = frame_sweep(sweeps->sweep);
    const rb::TopicScan& ref = scan->topics[(size_t)(clock >= 0 ? clock : lidar)];
    auto reader = std::make_shared<PreviewReader>();
    reader->frames = (long long)ref.stamps.size();
    reader->fps = clock >= 0 ? ref.frame_rate_hz() : 1.0 / period;
    reader->seconds = (double)reader->frames / reader->fps;
    if (clock < 0 && !sweeps->stamps.empty()) {
        reader->frame_times.reserve(sweeps->stamps.size());
        for (int64_t stamp : sweeps->stamps)
            reader->frame_times.push_back((double)(stamp - sweeps->stamps.front()) * 1e-9);
        reader->seconds = reader->frame_times.back() + period;
    }
    constexpr int kWide = 1080;
    reader->sizes = {{kWide, sweeps->framing.height(kWide)}};
    char ring[32];
    std::snprintf(ring, sizeof ring, "%g", sweeps->framing.ring);
    reader->labels = {format(rmsg::gui_sweep_picture, {ring})};
    const int64_t shift = (int64_t)std::llround(rb::clock_shift_s(*scan, lidar, clock) * 1e9);
    reader->read = [scan, clock, shift, sweeps, fetch](long long i, int, PreviewPixels& out, std::string& err) {
        std::lock_guard<std::mutex> lk(sweeps->mu);
        long long j = i;
        if (clock >= 0) {
            // The sweep nearest the camera's frame in time.
            const std::vector<int64_t>& at = scan->topics[(size_t)clock].stamps;
            if (i < 0 || (size_t)i >= at.size() || sweeps->stamps.empty()) return false;
            const std::vector<int64_t>& st = sweeps->stamps;
            const int64_t stamp = at[(size_t)i] + shift;
            j = (long long)(std::lower_bound(st.begin(), st.end(), stamp) - st.begin());
            if (j == (long long)st.size() || (j > 0 && stamp - st[(size_t)j - 1] < st[(size_t)j] - stamp))
                j--;
        }
        if (!fetch(j, err)) return false;
        draw_sweep(sweeps->sweep, sweeps->framing, kWide, out);
        return true;
    };
    PreviewSource src;
    src.input = _in.path;
    src.is_video = true;
    src.builtin_decode = false;
    src.reader = std::move(reader);
    _video.set(frames, src, {}, {});
}

std::string SourcePreview::bag_folder_of(int topic) const {
    for (size_t k = 0; k < _bag_chosen.size() && k < _bag_chosen_folders.size(); k++)
        if (_bag_chosen[k] == topic) return _bag_chosen_folders[k];
    return _in.bag_scan ? _in.bag_scan->topics[(size_t)topic].topic : std::string();
}

void SourcePreview::draw_bag_header() {
    if (!_in.bag_scan) return;
    const size_t eol = _bag_report.find('\n');
    ui::TextDisabledRaw(_bag_report.substr(0, eol));
}

bool SourcePreview::draw_topics(app::BagSelect* bag) {
    const rb::BagScan* s = _in.bag_scan.get();
    if (!s) {
        if (!_in.bag_error.empty()) ui::TextColoredWrappedRaw(kErr, _in.bag_error);
        else ui::TextDisabled(rmsg::gui_reading, {(long long)std::lround(100.0 * _in.bag_progress)});
        return false;
    }
    app::BagSelect sel = bag ? *bag : _in.bag_select;
    bool changed = false;
    ImGui::BeginDisabled(!bag);

    const bool scan_only = _in.scan_bag || s->cameras().empty();
    if (!scan_only) {
        ui::SeparatorText(rmsg::gui_section_cameras);
        rb::Choice suggested;
        std::string unused;
        rb::choose(*s, {}, "none", "none", false, suggested, unused);
        bool any_calib = false, any_sync = false;
        constexpr ImGuiTableFlags kTable = ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit |
                                           ImGuiTableFlags_BordersInnerV;
        if (ImGui::BeginTable("##bagcams", 6, kTable)) {
            ui::TableSetupColumnRaw("##on");
            ui::TableSetupColumn(rmsg::col_topic, ImGuiTableColumnFlags_WidthStretch);
            ui::TableSetupColumn(rmsg::col_count);
            ui::TableSetupColumn(rmsg::col_rate);
            ui::TableSetupColumn(rmsg::gui_col_size);
            ui::TableSetupColumn(rmsg::gui_col_lens);
            ImGui::TableHeadersRow();
            for (size_t i = 0; i < s->topics.size(); i++) {
                const rb::TopicScan& t = s->topics[i];
                if (t.role != rb::Role::Camera && t.role != rb::Role::Video) continue;
                const bool readable = t.unreadable.empty() && !t.stamps.empty();
                const bool on = std::find(_bag_chosen.begin(), _bag_chosen.end(), (int)i) != _bag_chosen.end();
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::PushID((int)i);
                bool v = on;
                // The last camera written stays: a bag of none is no input.
                ImGui::BeginDisabled(!readable || (on && _bag_chosen.size() == 1));
                if (ui::CheckboxRaw("##on", &v) && v != on) {
                    std::vector<int> now = _bag_chosen;
                    if (v) now.push_back((int)i);
                    else now.erase(std::find(now.begin(), now.end(), (int)i));
                    std::sort(now.begin(), now.end());
                    std::vector<int> want = suggested.topics;
                    std::sort(want.begin(), want.end());
                    sel.topics.clear();
                    if (now != want)
                        for (int k : now) sel.topics.push_back(s->topics[(size_t)k].topic);
                    changed = true;
                }
                ImGui::EndDisabled();
                ImGui::PopID();
                ImGui::TableNextColumn();
                if (readable) ui::TextRaw(t.topic);
                else ui::TextDisabledRaw(t.topic);
                if (ImGui::IsItemHovered()) {
                    if (!readable) ui::SetTooltipRaw(t.unreadable);
                    else if (!t.suggested) ui::SetTooltip(rmsg::gui_overlay_help);
                }
                ImGui::TableNextColumn();
                ui::TextRaw(std::to_string(t.stamps.size()));
                ImGui::TableNextColumn();
                ui::TextRaw(t.timing.rate_hz > 0 ? rate_text(t.timing.rate_hz) : std::string("-"));
                ImGui::TableNextColumn();
                if (t.width > 0) ui::TextRaw(std::to_string(t.width) + " x " + std::to_string(t.height));
                ImGui::TableNextColumn();
                std::string lens = t.calib.valid ? rb::cli_model_name(t.calib.model) : std::string();
                if (lens.empty() && !rb::topic_lens_model(t, false).empty())
                    lens = format(rmsg::gui_lens_by_name, {rb::topic_lens_model(t, false)});
                any_calib = any_calib || (on && t.calib.valid);
                any_sync = any_sync || (on && t.sync_group >= 0);
                // Its rig, numbered among the rigs the choice makes.
                int rig = 0;
                for (const std::vector<int>& g : _bag_groups) {
                    if (g.size() < 2) continue;
                    rig++;
                    if (on && sel.rig && std::find(g.begin(), g.end(), (int)i) != g.end()) {
                        lens += (lens.empty() ? "" : ", ") + format(rmsg::gui_rig_member, {(long long)rig});
                        break;
                    }
                }
                if (lens.empty()) ui::TextDisabled(rmsg::gui_uncalibrated);
                else ui::TextRaw(lens);
                // The intrinsics as read, in COLMAP's order; or why a CameraInfo is not used.
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) {
                    if (t.calib.valid) {
                        std::string k = t.calib.model + ":";
                        char b[32];
                        for (double v : t.calib.params) {
                            std::snprintf(b, sizeof b, " %.6g", v);
                            k += b;
                        }
                        ui::SetTooltipRaw(k);
                    } else if (!t.calib.problem.empty()) {
                        ui::SetTooltipRaw(t.calib.problem);
                    }
                }
            }
            ImGui::EndTable();
        }

        // Only what the cameras written have to offer.
        if (any_calib) {
            changed |= ui::Checkbox(rmsg::gui_use_calibration, &sel.calibration);
            ui::help_on_hover(rmsg::gui_use_calibration_help);
        }
        if (any_sync) {
            changed |= ui::Checkbox(rmsg::gui_rig, &sel.rig);
            ui::help_on_hover(rmsg::gui_rig_help);
        }
    }

    ui::SeparatorText(rmsg::gui_section_sensors);
    if (!scan_only) {
        changed |= sensor_combo(rb::default_lidar(*s) >= 0 ? rmsg::gui_camera_imu : rmsg::gui_imu,
                                *s, rb::Role::Imu, rb::default_imu(*s), sel.imu);
        ui::help_on_hover(rmsg::gui_imu_help);
        int first_gps = -1;
        for (size_t i = 0; i < s->topics.size() && first_gps < 0; i++)
            if (s->topics[i].role == rb::Role::Gps && !s->topics[i].gps.empty()) first_gps = (int)i;
        if (std::any_of(s->topics.begin(), s->topics.end(), [](const rb::TopicScan& t) { return t.role == rb::Role::Gps; }))
            changed |= sensor_combo(rmsg::gui_gps, *s, rb::Role::Gps, first_gps, sel.gps);
    }
    // Raw sweeps are followed into a cloud the model is then placed in.
    if (rb::default_lidar(*s) >= 0) {
        const bool lidar_changed = sensor_combo(rmsg::gui_lidar, *s, rb::Role::Lidar, rb::default_lidar(*s), sel.lidar,
                                               /*allow_attitude=*/false, /*allow_none=*/!scan_only);
        changed |= lidar_changed;
        ui::help_on_hover(rmsg::gui_lidar_help);
        const int lidar = chosen_lidar(*s, sel);
        if (lidar_changed && scan_only) _bag_camera = lidar;
        if (lidar >= 0)
            changed |= sensor_combo(rmsg::gui_lidar_imu, *s, rb::Role::Imu,
                                    rb::default_lidar_imu(*s, lidar), sel.lidar_imu, /*allow_attitude=*/false);
        if (lidar >= 0 && !_in.tracking && !scan_only)
            ui::TextColoredWrapped(kWarn, rmsg::gui_lidar_untracked);
    }
    ImGui::EndDisabled();

    // No camera is no fault in a bag whose LiDAR is the scan.
    if (!_bag_choice_error.empty() && !scan_only) ui::TextColoredWrappedRaw(kErr, _bag_choice_error);
    if (changed && bag) *bag = sel;
    return changed && bag;
}

VideoBrowser::Result SourcePreview::draw_bag_frames(float height, double* clip_start, double* clip_end) {
    const rb::BagScan* s = _in.bag_scan.get();
    if (!s) return {};
    const float y0 = ImGui::GetCursorPosY();
    // One entry a picture group as written -- a rig's cameras side by side,
    // named by their folders -- then each camera not written, alone.
    std::vector<std::vector<int>> entries;
    if (!_in.scan_bag) {
        entries = _bag_groups;
        for (int c : s->cameras())
            if (std::find(_bag_chosen.begin(), _bag_chosen.end(), c) == _bag_chosen.end()) entries.push_back({c});
    }
    for (int l : s->lidars()) entries.push_back({l});
    auto name = [&](const std::vector<int>& g) {
        if (s->topics[(size_t)g[0]].role == rb::Role::Lidar)
            return format(rmsg::gui_sweeps_of, {s->topics[(size_t)g[0]].topic});
        if (g.size() == 1) return s->topics[(size_t)g[0]].topic;
        std::string out;
        for (int t : g) out += (out.empty() ? "" : " + ") + bag_folder_of(t);
        return out;
    };
    std::string current;
    for (const std::vector<int>& g : entries)
        if (std::find(g.begin(), g.end(), _bag_camera) != g.end()) current = name(g);
    // A bag of one LiDAR and no camera has nothing to choose between.
    const bool sweeps_only = _in.scan_bag || s->cameras().empty();
    if (!(sweeps_only && entries.size() == 1)) ImGui::SetNextItemWidth(px(kFormFieldMaxW));
    if (!(sweeps_only && entries.size() == 1) &&
        ui::BeginCombo(sweeps_only ? rmsg::gui_lidar : rmsg::gui_camera, current.c_str())) {
        for (size_t i = 0; i < entries.size(); i++) {
            const std::vector<int>& g = entries[i];
            const bool on = std::find(g.begin(), g.end(), _bag_camera) != g.end();
            ImGui::PushID((int)i);
            if (ui::SelectableRaw(name(g), on)) _bag_camera = g[0];
            if (on) ImGui::SetItemDefaultFocus();
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    bag_tick();
    double unused_start = 0.0, unused_end = 0.0;
    return _video.draw(std::max(px(80.0f), height - (ImGui::GetCursorPosY() - y0)),
                       clip_start ? *clip_start : unused_start, clip_end ? *clip_end : unused_end,
                       _in.clip_locked || !clip_start ||
                           (sweeps_only && _bag_camera != chosen_lidar(*s, _in.bag_select)),
                       _in.kept_fps);
}

// What reading the bag found, as tables: every topic, the clocks, the fixed
// transforms and the notes (BagScan::scan_report is the CLI's text of it).
void SourcePreview::draw_bag_details() {
    const rb::BagScan* s = _in.bag_scan.get();
    if (!s) return;
    constexpr ImGuiTableFlags kTable = ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit |
                                       ImGuiTableFlags_BordersInnerV;
    auto cell = [](const std::string& text, bool dim = false) {
        ImGui::TableNextColumn();
        if (dim) ui::TextDisabledRaw(text);
        else ui::TextRaw(text);
    };
    char b[64];

    ui::SeparatorText(rmsg::gui_section_topics);
    if (ImGui::BeginTable("##bagtopics", 6, kTable)) {
        ui::TableSetupColumn(rmsg::col_topic);
        ui::TableSetupColumn(rmsg::gui_col_type);
        ui::TableSetupColumn(rmsg::col_count);
        ui::TableSetupColumn(rmsg::col_rate);
        ui::TableSetupColumn(rmsg::gui_col_frame);
        ui::TableSetupColumn(rmsg::col_about, ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableHeadersRow();
        for (const rb::TopicScan& t : s->topics) {
            ImGui::TableNextRow();
            cell(t.topic);
            // "sensor_msgs/msg/Imu" reads as ROS 1 spells it.
            std::string type = t.type;
            if (const size_t m = type.find("/msg/"); m != std::string::npos) type.erase(m, 4);
            cell(type, true);
            cell(std::to_string(t.timing.kept ? t.timing.kept : t.messages));
            cell(t.timing.rate_hz > 0 ? rate_text(t.timing.rate_hz) : std::string("-"));
            cell(t.frame_id, true);
            std::vector<std::string> about;
            if (t.role == rb::Role::Camera || t.role == rb::Role::Video || t.role == rb::Role::Depth) {
                if (t.unreadable.empty() && !t.encoding.empty())
                    about.push_back(t.encoding + (t.width > 0 ? " " + std::to_string(t.width) + " x " +
                                                                    std::to_string(t.height)
                                                              : std::string()));
                if (t.calib.valid) about.push_back(rb::cli_model_name(t.calib.model));
                else if (!t.calib.problem.empty()) about.push_back(t.calib.problem);
                if (!t.unreadable.empty()) about.push_back(t.unreadable);
            } else if (t.role == rb::Role::Imu) {
                if (t.has_gyro) about.push_back(rmsg::gui_has_gyro.get());
                if (t.has_accel) about.push_back(rmsg::gui_has_accel.get());
                if (t.has_orientation) about.push_back(rmsg::gui_has_orientation.get());
                if (t.imu_in_g) about.push_back(rmsg::gui_accel_in_g.get());
            } else if (t.role == rb::Role::Lidar) {
                about.push_back(t.lidar_points == 0
                                    ? std::string(rmsg::lidar_unread.get())
                                    : spirula::i18n::format(t.lidar_timed ? rmsg::lidar_about_timed
                                                                          : rmsg::lidar_about,
                                                            {(long long)t.lidar_points}));
            }
            std::string text;
            for (const std::string& a : about) text += (text.empty() ? "" : ", ") + a;
            ImGui::TableNextColumn();
            ImGui::PushTextWrapPos(0.0f);
            ui::TextRaw(text);
            ImGui::PopTextWrapPos();
        }
        ImGui::EndTable();
    }

    // Each sensor's stamp against the bag's record time.
    const bool clocks = std::any_of(s->topics.begin(), s->topics.end(), [](const rb::TopicScan& t) {
        return (t.role == rb::Role::Camera || t.role == rb::Role::Imu || t.role == rb::Role::Gps) &&
               !t.stamps.empty();
    });
    if (clocks) {
        ui::SeparatorText(rmsg::gui_section_clocks);
        ui::help_on_hover(rmsg::gui_clocks_help);
        if (ImGui::BeginTable("##bagclocks", 4, kTable)) {
            ui::TableSetupColumn(rmsg::col_topic);
            ui::TableSetupColumn(rmsg::gui_col_offset);
            ui::TableSetupColumn(rmsg::gui_col_spread);
            ui::TableSetupColumnRaw("##clocknote", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableHeadersRow();
            for (const rb::TopicScan& t : s->topics) {
                if (t.role != rb::Role::Camera && t.role != rb::Role::Imu && t.role != rb::Role::Gps) continue;
                if (t.stamps.empty()) continue;
                ImGui::TableNextRow();
                cell(t.topic);
                std::snprintf(b, sizeof b, "%+.3f", (double)t.timing.offset_ns * 1e-9);
                cell(b);
                std::snprintf(b, sizeof b, "%.4f", t.timing.jitter_s);
                cell(b);
                cell(t.timing.record_time ? std::string(rmsg::gui_clock_record.get()) : std::string(), true);
            }
            ImGui::EndTable();
        }
    }

    const bool fixed = std::any_of(s->tf.begin(), s->tf.end(), [](const rb::TfEdge& e) { return e.fixed; });
    if (fixed) {
        ui::SeparatorText(rmsg::gui_section_tf);
        if (ImGui::BeginTable("##bagtf", 3, kTable)) {
            ui::TableSetupColumn(rmsg::gui_col_parent);
            ui::TableSetupColumn(rmsg::gui_col_child);
            ui::TableSetupColumn(rmsg::gui_col_translation, ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableHeadersRow();
            for (const rb::TfEdge& e : s->tf) {
                if (!e.fixed) continue;
                ImGui::TableNextRow();
                cell(e.parent);
                cell(e.child);
                std::snprintf(b, sizeof b, "%.4f  %.4f  %.4f", e.transform.t[0], e.transform.t[1], e.transform.t[2]);
                cell(b);
            }
            ImGui::EndTable();
        }
    }

    if (!s->notes.empty()) {
        ui::SeparatorText(rmsg::gui_section_notes);
        for (const std::string& n : s->notes) {
            ImGui::Bullet();
            ui::TextWrappedRaw(n);
        }
    }
}

}  // namespace gui
