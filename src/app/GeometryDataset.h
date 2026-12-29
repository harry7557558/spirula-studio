#pragma once

#include "data/DatasetParser.h"
#include "data/ImageProbe.h"

#include <set>
#include <stdexcept>
#include <utility>

namespace app {

inline ParsedDataset parse_geometry_dataset(const std::string& dataset, const std::string& image_dir,
                                            std::set<std::string> image_names = {}) {
    DatasetParserConfig cfg;
    cfg.allow_missing_seed_pointcloud = true;
    cfg.require_resolved_metashape_photo = true;
    cfg.probe_image_size = probe_image_size;
    cfg.image_dir = image_dir;
    cfg.image_names = std::move(image_names);
    auto ds = parse_dataset(dataset, cfg, "");
    if (!cfg.image_names.empty()) {
        const auto base = (std::filesystem::path(dataset) / image_dir).string();
        for (const auto& path : ds.image_filenames) {
            const auto name = dsparse::relative_under(path, base);
            if (!cfg.image_names.erase(name))
                throw std::runtime_error("--file-list: ambiguous or unexpected camera for " + path);
        }
        if (!cfg.image_names.empty())
            throw std::runtime_error("--file-list: no usable camera for " + *cfg.image_names.begin());
    }
    return ds;
}

}  // namespace app
