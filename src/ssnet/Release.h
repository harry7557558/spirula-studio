#pragma once
// The packs Spirula downloads: release v2026.12.15 of
// github.com/harry7557558/spirula-vision-models. Header-only so the GUI's model
// lists name the same bytes in a build without the inference layer.

#include "nn/io/Fetch.h"

namespace ssnet {

inline constexpr nn::FetchFile kGeometryBaseFile{
    "spirula-geometry-base-v2026.12.15.sswp",
    "https://github.com/harry7557558/spirula-vision-models/releases/download/v2026.12.15/"
    "geometry-base.sswp",
    "a31e9b75d768f1090abd5570541ca3a6339dde5b7a6e9ba75f4b01a120054dd8", 155798370ull};

inline constexpr nn::FetchFile kMasksSmallFile{
    "spirula-masks-small-v2026.12.15.sswp",
    "https://github.com/harry7557558/spirula-vision-models/releases/download/v2026.12.15/"
    "masks-small.sswp",
    "3f1e9b65abfbe493df284b7079071b42ca46851c9228e402eda47d84f874ccb1", 46248736ull};

}  // namespace ssnet
