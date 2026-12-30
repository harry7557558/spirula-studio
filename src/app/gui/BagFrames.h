#pragma once

// A ROS bag's cameras as the previews read them (PreviewFrames.h): straight
// from the bag, as published, which is also what extraction writes. So Try the
// mask and Try the geometry need no dataset yet. docs/notes/rosbag.md.

#include "app/BagSelect.h"
#include "app/gui/PreviewFrames.h"

#include <memory>
#include <string>
#include <vector>

namespace spirula::rosbag {
class Bag;
struct BagScan;
}  // namespace spirula::rosbag

namespace gui {

// The topics of `group` (indices into the scan's), on the clock of its first:
// frame i is that topic's i-th, and each other's nearest in time.
std::shared_ptr<PreviewReader> bag_reader(std::shared_ptr<const spirula::rosbag::Bag> bag,
                                          std::shared_ptr<const spirula::rosbag::BagScan> scan,
                                          const std::vector<int>& group);

// Every camera `select` writes, by its folder. A frame's index is the number
// extraction names its file with. Empty, with `error` set, for no camera.
std::vector<PreviewCamera> bag_cameras(const std::shared_ptr<const spirula::rosbag::Bag>& bag,
                                       const std::shared_ptr<const spirula::rosbag::BagScan>& scan,
                                       const app::BagSelect& select, std::string& error);

}  // namespace gui
