// The camera tracker's keypoints from the reconstruction's GPU SIFT.
#pragma once

#include <string>

#include "sfm/slam/FrameKeys.h"

namespace sfm::slam {

// Empty, and `error` why, where no Vulkan device runs it: the tracker then
// follows corners alone. A frame costs one or two milliseconds a lens.
KeySource siftKeySource(int max_keys, std::string& error);

}  // namespace sfm::slam
