#pragma once

// A camera-tracking pass brought back for a viewer from what it left on disk:
// the path from its track file (sfm/slam/Trajectory.h), the map points from a
// file beside that, the pictures from the frames the dataset kept.

#include "app/TrackLive.h"

#include <string>
#include <vector>

namespace app {

std::string track_map_file(const std::string& track_file);

// The map points `live` ended with, beside the track they belong to.
bool write_track_map(const std::string& track_file, const TrackLive& live);

// `pictures` are the kept frames in source order, which are also the plan. A
// track whose map file is missing or of another pass comes back as a path alone.
bool read_track_live(const std::string& track_file, std::vector<TrackLivePicture> pictures,
                     TrackLive& out, std::string& error);

}  // namespace app
