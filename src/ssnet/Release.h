#pragma once
// The packs Spirula downloads: release v2026.12.27 of
// github.com/harry7557558/spirula-vision-models. Header-only so the GUI's model
// lists name the same bytes in a build without the inference layer.

#include "nn/io/Fetch.h"

namespace ssnet {

inline constexpr nn::FetchFile kGeometryBaseFile{
    "spirula-geometry-base-v2026.12.27.sswp",
    "https://github.com/harry7557558/spirula-vision-models/releases/download/v2026.12.27/"
    "geometry-base.sswp",
    "2c81872daade84b98f150ec7c8fba72931c31db1e42c98d785810b00fa1ab04d", 155816412ull};

inline constexpr nn::FetchFile kGeometrySmallFile{
    "spirula-geometry-small-v2026.12.27.sswp",
    "https://github.com/harry7557558/spirula-vision-models/releases/download/v2026.12.27/"
    "geometry-small.sswp",
    "b54b3bd06674040708ed45074c8f91134fed13258ddd37c055d5b632a6b8a31a", 46338373ull};

inline constexpr nn::FetchFile kMasksBaseFile{
    "spirula-masks-base-v2026.12.27.sswp",
    "https://github.com/harry7557558/spirula-vision-models/releases/download/v2026.12.27/"
    "masks-base.sswp",
    "e8a9aed56a2e24425da9619dd2656b281e39de9a28aacbc3d15f1dd1ec5ff5de", 155654063ull};

inline constexpr nn::FetchFile kMasksSmallFile{
    "spirula-masks-small-v2026.12.27.sswp",
    "https://github.com/harry7557558/spirula-vision-models/releases/download/v2026.12.27/"
    "masks-small.sswp",
    "d75c0dd68a03524101541f895699cf782c02c08af9364f91aab26bc8ef212752", 46271239ull};

// Fast mode's refiner packs: each pairs with the pack of its task and size
// (README.md, "Fast mode").
inline constexpr nn::FetchFile kGeometryBaseRefinerFile{
    "spirula-geometry-base-refiner-v2026.12.27.sswp",
    "https://github.com/harry7557558/spirula-vision-models/releases/download/v2026.12.27/"
    "geometry-base-refiner.sswp",
    "9cd6e7be956418607fbfc3f1f48954a0910ecd48706c821f772115e54506c8f9", 38627ull};

inline constexpr nn::FetchFile kGeometrySmallRefinerFile{
    "spirula-geometry-small-refiner-v2026.12.27.sswp",
    "https://github.com/harry7557558/spirula-vision-models/releases/download/v2026.12.27/"
    "geometry-small-refiner.sswp",
    "0485f8a8f8fc83f21ee84b27a66bd0e2f0ea7fd5c0f25e0c790d17d49429ee95", 38526ull};

inline constexpr nn::FetchFile kMasksBaseRefinerFile{
    "spirula-masks-base-refiner-v2026.12.27.sswp",
    "https://github.com/harry7557558/spirula-vision-models/releases/download/v2026.12.27/"
    "masks-base-refiner.sswp",
    "7236d1615f6f538a977d191b7d697f028421eee954ec2adc3cee408af59e2e26", 23646ull};

inline constexpr nn::FetchFile kMasksSmallRefinerFile{
    "spirula-masks-small-refiner-v2026.12.27.sswp",
    "https://github.com/harry7557558/spirula-vision-models/releases/download/v2026.12.27/"
    "masks-small-refiner.sswp",
    "69cad774ecb4544336ce176f73db25c09e6a9dbe154329a9c692ad7a6a96055c", 40501ull};

}  // namespace ssnet
