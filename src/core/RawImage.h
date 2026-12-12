#pragma once

// Camera RAW reader (NEF, CR2, CR3, ARW, RAF, ORF, RW2, PEF, NRW, DNG) over
// LibRaw: demosaiced at full size, white balance as shot, linear Rec.709
// primaries, 16 bit. The sensor's white point is 1.0 for every file, so
// exposures stay comparable between photos. Without LibRaw (SS_LIBRAW,
// cmake/SsLibRaw.cmake) every call but `is_raw` names that in its message.
// docs/notes/raw.md has the settings and what they cost.

#include "core/ColorSpace.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace rawimage {

struct Info {
    int width = 0;
    int height = 0;
    int channels = 3;
    // Set by decode_srgb8.
    float peak = 0.0f;     // largest colour value; 1.0 is white
    float gain = 1.0f;     // the exposure applied, in linear light
};

struct Options {
    int channels = 3;      // 1, 3 or 4 wanted, interleaved in that order
    int threads = 0;       // 0 = all cores
    colorspace::Exposure exposure;   // decode_srgb8 only
};

// True when this build reads RAW files.
bool available();

// By lower-case extension with its dot. ".dng" counts only when `available`:
// without LibRaw the TIFF reader gives its own message for it.
bool is_raw_ext(const std::string& ext);
bool is_raw(const std::string& path);

// Header only. Returns "" on success, else one sentence naming the problem.
// The size is the stored one: the EXIF Orientation is not applied, as for a TIFF.
std::string probe(const std::string& path, Info& info);

// Interleaved RGB, `info.width * info.height * 3` samples, linear Rec.709,
// 65535 = the sensor's white point.
std::string decode(const std::string& path, const Options& opt, Info& info,
                   std::vector<uint16_t>& out);

// Interleaved 8-bit sRGB with `opt.exposure` applied. An unset half of the
// colour space is the file's: linear Rec.709. `unexposed` as in core/TiffImage.h.
std::string decode_srgb8(const std::string& path, const Options& opt, Info& info,
                         std::vector<uint8_t>& out, const std::string& gamut = "",
                         std::optional<bool> is_linear = std::nullopt,
                         std::vector<uint8_t>* unexposed = nullptr);

}  // namespace rawimage
