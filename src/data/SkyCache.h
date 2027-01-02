#pragma once

// Starting skies kept in the dataset, `<data>/.spirula-sky/<key>.png` with a
// `<key>.json` beside each, so a run that would build one an earlier run built
// reads it instead. The folder can be deleted at any time.

#include "data/SkyPrior.h"

#include <filesystem>
#include <string>

namespace skycache {

std::filesystem::path folder(const std::filesystem::path& data);

// Names what skyprior::build would make of these inputs: the training photos
// by path under `data`, size and time, their cameras, their masks by content,
// and `p`. `finder` identifies the model behind p.find_sky, "" for none.
std::string key(const ParsedDataset& ds, const std::filesystem::path& data,
                const skyprior::Params& p, const std::string& finder);

// False, `r` untouched, unless a whole map is kept under `key`.
bool load(const std::filesystem::path& data, const std::string& key, skyprior::Result& r);

// Keeps `r`, whose PNG is `png`, and drops all but the latest used. False when
// the dataset cannot be written, which costs only the reuse.
bool store(const std::filesystem::path& data, const std::string& key, const skyprior::Result& r,
           const std::filesystem::path& png);

}  // namespace skycache
