#pragma once

#include "data/DatasetParser.h"
#include "data/ImageProbe.h"

namespace app {

inline ParsedDataset parse_geometry_dataset(const std::string& dataset, const std::string& image_dir) {
    DatasetParserConfig cfg;
    cfg.allow_missing_seed_pointcloud = true;
    cfg.require_resolved_metashape_photo = true;
    cfg.probe_image_size = probe_image_size;
    cfg.image_dir = image_dir;
    return parse_dataset(dataset, cfg, "");
}

}  // namespace app
