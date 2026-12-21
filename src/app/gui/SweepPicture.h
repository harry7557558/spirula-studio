#pragma once

// SweepPicture -- a LiDAR sweep as a picture, for the input preview to play a
// bag's sweeps like a video. Above: seen from over the sensor along its axis,
// walls bright and floors dim, coloured by height, a ring every few metres.
// Below: all around as the sensor sees it, coloured by distance. Both in the
// sensor's own frame: nothing has placed the sweeps yet.

#include "app/gui/PreviewFrames.h"
#include "data/rosbag/RosLidar.h"

namespace gui {

// What both pictures show of every sweep, settled on one of them.
struct SweepFraming {
    float reach = 20.0f;              // metres from the sensor to the top view's upper edge
    float ring = 5.0f;                // metres between rings
    float low = -30.0f, high = 30.0f; // degrees of elevation the panorama spans
    int around_h(int w) const;        // the panorama's height at width `w`
    int height(int w) const;          // ... and the whole picture's
};

SweepFraming frame_sweep(const spirula::rosbag::LidarSweep& s);
void draw_sweep(const spirula::rosbag::LidarSweep& s, const SweepFraming& f, int w, PreviewPixels& out);

}  // namespace gui
