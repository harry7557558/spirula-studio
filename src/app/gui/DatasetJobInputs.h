#pragma once

// Settings shared by the screen and an unattended capture, after source probing.
#include "app/gui/LensTable.h"
#include "app/gui/LidarStep.h"
#include "app/gui/MaskSettings.h"
#include "app/gui/ModelCache.h"
#ifdef SS_TOOL_SFM
#include "app/BagLidar.h"
#include "data/rosbag/BagScan.h"
#endif

#include <filesystem>

namespace gui {

inline void apply_mask_settings(PrepJob& prep, const MaskSettings& settings,
                                const MaskModelFiles& model) {
    // A click-only pick hides the prompt boxes, so what is left in them is not run.
    const MaskSettings m = model.kind == MaskModelKind::Classes ? settings.as_classes() : settings;
    prep.mask_prompt = model.text ? m.prompt : "";
    prep.mask_negative_prompt = model.text ? m.negative_prompt : "";
    prep.mask_feature_prompt = model.text ? m.feature_prompt : "";
    prep.mask_keep_subject = m.keep_subject;
    prep.mask_max_image_size = m.max_image_size;
    prep.mask_dilate_ratio = m.boundary_ratio();
    prep.mask_threshold = m.threshold;
    prep.mask_nms = m.nms;
    prep.mask_memory = prep.mask_memory && model.kind != MaskModelKind::Classes;
    prep.mask_clicks = m.clicks;
    prep.mask_model_path = model.model;
    prep.mask_detector_path = model.detector;
    prep.mask_detector_threshold = settings.box_threshold;
}

// A camera track starts from its input's first lens row. A factory focal
// the track reads itself.
inline void apply_track_lenses(PrepJob& prep, const std::vector<LensRow>& rows,
                               const std::vector<LensResolved>& res) {
    std::vector<bool> seen(prep.inputs.size(), false);
    for (size_t k = 0; k < rows.size(); k++) {
        if (seen[rows[k].input]) continue;
        seen[rows[k].input] = true;
        PrepInput& in = prep.inputs[rows[k].input];
        in.track_factory = !res[k].factory_off;
        if (!res[k].focal.error.empty() || res[k].focal_ref_w > 0) continue;
        in.track_focal_px = (float)res[k].focal_px;
        in.track_focal_exact = res[k].exact;
    }
}

#ifdef SS_TOOL_SFM
// A bag's LiDAR becomes a scan of the run in its frames step.
inline void add_bag_clouds(const PrepJob& prep, LidarJob& lidar) {
    for (const PrepInput& in : prep.inputs) {
        if (!in.is_bag || in.bag.lidar == "none" || !in.bag_scan) continue;
        if (in.bag.lidar == "auto" && spirula::rosbag::default_lidar(*in.bag_scan) < 0) continue;
        const std::string cloud =
            app::bag_cloud_path(in.path, (std::filesystem::path(prep.workspace) / "lidar").string(),
                                /*with_frames=*/true);
        lidar.clouds.push_back(cloud);
        lidar.followed.push_back(cloud);
    }
}
#endif

}  // namespace gui
