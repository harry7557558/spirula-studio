// Which way is up along a followed track, read off the accelerometer against
// the track's own changes of speed: one answer for the whole recording, then
// how far each stretch leans from it, and the submaps turned back upright.
// docs/notes/lidar-slam.md.
#pragma once

#include <atomic>
#include <vector>

#include "sfm/lidar/Odometry.h"
#include "sfm/lidar/PoseGraph.h"

namespace sfm::lidar {

// Gravity in the track's world from the whole recording rather than as the
// filter ended with it; `fallback` where the recording does not say.
Vec3 pullOver(const Track& track, const std::vector<ImuSample>& imu, const Vec3& fallback);

// In a world level over all of the recording, the tilt that brings each
// submap's start (and the track's end) upright. Empty where it cannot tell.
std::vector<Tilt> leanOver(const Track& track, const std::vector<OdometryMap::Submap>& submaps,
                           const std::vector<ImuSample>& imu, double pull, const GraphOptions& opt = {});

// Submaps turned upright by `lean` where it is surer than it is small, and
// chained again: track.closed_R / closed_p. The most taken out, radians.
double levelTrack(Track& track, const std::vector<OdometryMap::Submap>& submaps, const std::vector<Tilt>& lean,
                  const GraphOptions& opt = {});

}  // namespace sfm::lidar
