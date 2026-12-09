#pragma once
// The flight log a DJI drone writes beside each video as SubRip subtitles
// (DJI_..._D.SRT): per cue, the position, altitudes and exposure. Every
// dialect from the 2016 Phantom's `GPS(lon,lat,sats)` lines to the bracketed
// `[latitude: ...]` of current bodies; keys, units and sources are tabled in
// docs/notes/imu-gps-for-sfm.md section 2.7.

#include <cstddef>
#include <cstdint>
#include <string>

#include "sfm/core/Telemetry.h"

namespace sfm {

// Whether a file's first bytes open as SubRip: a cue number, then a time range.
bool srt_detect(const uint8_t* head, size_t n);

// The GPS and exposure in an SRT of `size` bytes, each sample at its cue's
// start (frame 0 at 0, the video's clock). A subtitle file with no telemetry
// reads as empty, carrier None. False with `error` only when a read fails.
bool srt_read(uint64_t size, const TelemetryRead& read, Telemetry& out, std::string& error);

}  // namespace sfm
