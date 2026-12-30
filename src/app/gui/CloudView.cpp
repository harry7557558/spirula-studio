#include "app/gui/CloudView.h"

#include "app/E57Dataset.h"
#include "app/gui/Layout.h"
#include "app/gui/SceneFrame.h"
#include "app/gui/Ui.h"
#include "data/PointCloudFile.h"
#include "i18n/catalog/SourcePreview.h"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <thread>

namespace gui {

namespace pmsg = spirula::i18n::msg::preview;

namespace {

constexpr int64_t kCloudPoints = 2000000;
constexpr float kLeastViewH = 80.0f;   // before px(): the least the 3D view is given

std::string count_text(long long v) {
    std::string out;
    ui::detail::group_digits(std::to_string(v).c_str(), 0, out);
    return out;
}

// Blue low, red high: a cloud with no colour of its own reads by its height.
void height_tint(float t, float rgb[3]) {
    t = std::min(1.0f, std::max(0.0f, t));
    rgb[0] = std::min(1.0f, std::max(0.0f, 1.5f - std::fabs(4.0f * t - 3.0f)));
    rgb[1] = std::min(1.0f, std::max(0.0f, 1.5f - std::fabs(4.0f * t - 2.0f)));
    rgb[2] = std::min(1.0f, std::max(0.0f, 1.5f - std::fabs(4.0f * t - 1.0f)));
}

void tint_by_height(ParsedDataset& ds) {
    const int64_t n = ds.points.num();
    if (n == 0) return;
    std::vector<float> z;
    const int64_t step = std::max<int64_t>(1, n / 200000);
    for (int64_t i = 0; i < n; i += step) z.push_back((float)ds.points.xyz[(size_t)i * 3 + 2]);
    std::sort(z.begin(), z.end());
    const float lo = z[z.size() / 50], hi = std::max(lo + 0.5f, z[z.size() - 1 - z.size() / 50]);
    for (int64_t i = 0; i < n; i++) {
        float tint[3];
        height_tint(((float)ds.points.xyz[(size_t)i * 3 + 2] - lo) / (hi - lo), tint);
        uint8_t* c = &ds.points.rgb[(size_t)i * 3];
        const float grey = 0.35f + 0.65f * c[0] / 255.0f;
        for (int k = 0; k < 3; k++) c[k] = (uint8_t)std::lround(255.0f * (0.25f + 0.75f * tint[k]) * grey);
    }
}

// No colour of its own: scans with none, merged, are written grey.
bool grey(const ParsedDataset& ds) {
    const std::vector<uint8_t>& c = ds.points.rgb;
    for (size_t i = 0; i + 2 < c.size(); i += 3 * 97)
        if (c[i] != c[i + 1] || c[i] != c[i + 2]) return false;
    return true;
}

void frame(ParsedDataset& ds) {
    float center[3], radius;
    scene_extent(ds.points.xyz, ds.points.num(), center, radius);
    const float unit = view_distance_for(radius);
    ds.train_frame_scale = unit;
    ds.train_to_normalized = {unit, 0, 0, center[0], 0, unit, 0, center[1], 0, 0, unit, center[2], 0, 0, 0, 1};
}

}  // namespace

void CloudView::set(std::vector<Entry> entries) {
    _entries = std::move(entries);
    if (_entries.empty()) clear();
}

void CloudView::clear() {
    if (_load) _load->cancel = true;
    _load.reset();
    _entries.clear();
    _picked.clear();
    _key.clear();
    if (_attached) _view.detach();
    _attached = false;
}

void CloudView::destroy_gl() {
    _view.destroy_gl();
    _attached = false;
}

void CloudView::start(const Entry& e) {
    if (_load) _load->cancel = true;
    if (_attached) _view.detach();
    _attached = false;
    auto L = std::make_shared<Loaded>();
    _load = L;
    std::thread([L, e] {
        ParsedDataset ds;
        PostSplitCameras post;
        std::string error;
        int64_t total = 0;
        try {
            if (!e.dataset.empty()) {
                DatasetParserConfig cfg;
                cfg.require_image_files = false;
                ds = parse_dataset(e.dataset, cfg, "");
                total = ds.points.num();
            } else {
                const spirula::cloud::Info info = spirula::cloud::Reader(e.cloud).info();
                {
                    std::lock_guard<std::mutex> lk(L->mu);
                    L->total = info.points;
                }
                app::ScanPreview scan = app::read_scan_preview(e.cloud, kCloudPoints, &L->cancel, &L->read);
                if (L->cancel.load()) return;
                ds.points.xyz = std::move(scan.xyz);
                ds.points.rgb = std::move(scan.rgb);
                total = scan.streamed;
                if (!info.has_color || grey(ds)) tint_by_height(ds);
                // A scanner, and a pass with an IMU, level themselves.
                ds.gauge_oriented = true;
                frame(ds);
            }
            post = bake_post_split(ds, false, false);
        } catch (const std::exception& x) {
            error = x.what();
        }
        std::lock_guard<std::mutex> lk(L->mu);
        L->ds = std::move(ds);
        L->post = std::move(post);
        L->total = total;
        L->error = std::move(error);
        L->done = true;
    }).detach();
}

void CloudView::draw(float height) {
    if (_entries.empty()) return;
    size_t at = _entries.size() - 1;
    for (size_t i = 0; i < _entries.size(); i++)
        if (_entries[i].label == _picked) at = i;
    const Entry& e = _entries[at];
    if (_entries.size() > 1) {
        ImGui::SetNextItemWidth(std::min(ImGui::GetContentRegionAvail().x, px(kTextFieldW)));
        if (ui::BeginComboRaw("##cloudpick", e.label.c_str())) {
            for (size_t i = 0; i < _entries.size(); i++)
                if (ui::SelectableRaw(_entries[i].label.c_str(), i == at))
                    _picked = i + 1 == _entries.size() ? std::string() : _entries[i].label;
            ImGui::EndCombo();
        }
        ImGui::SameLine();
    }
    const std::string key = e.label + '\n' + e.stamp;
    if (key != _key) {
        _key = key;
        start(e);
    }
    const std::shared_ptr<Loaded> L = _load;
    if (!L) return;
    bool done;
    std::string error;
    int64_t total;
    {
        std::lock_guard<std::mutex> lk(L->mu);
        done = L->done;
        error = L->error;
        total = L->total;
    }
    if (!done) {
        if (total > 0)
            ui::TextDisabled(pmsg::reading_points_of, {count_text(L->read.load()), count_text(total)});
        else
            ui::TextDisabled(pmsg::reading_points);
        return;
    }
    if (!error.empty()) {
        ui::TextColoredWrappedRaw(kErr, error);
        return;
    }
    if (!_attached) {
        const float up[3] = {0.0f, 0.0f, 1.0f};
        if (L->ds.gauge_oriented) _view.set_nav_up(up);
        _view.attach_preview_data(L->ds, L->post, "cloud:" + e.label, 1.0f, L->ds.num_cameras > 0);
        _attached = true;
    }
    if (L->ds.num_cameras > 0)
        ui::TextDisabled(pmsg::model_shown, {count_text(L->ds.num_cameras), count_text(L->ds.points.num())});
    else
        ui::TextDisabled(pmsg::points_shown, {count_text(L->ds.points.num()), count_text(total)});
    const float h = std::max(px(kLeastViewH), height - ImGui::GetFrameHeightWithSpacing());
    ImGui::BeginChild("##cloudview3d", ImVec2(0, h));
    _view.draw(/*training=*/false);
    ImGui::EndChild();
}

}  // namespace gui
