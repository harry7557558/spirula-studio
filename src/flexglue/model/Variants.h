#pragma once
// The FlexGlue checkpoint, by the id --matcher spells, and how a file the user
// brings is told apart. Nothing is downloaded: the id resolves to the file
// chosen for it (nn::own_weights). Read: the authors' .pth or a safetensors
// copy of it.

#include "nn/io/OwnWeights.h"

#include <cstddef>
#include <string>

namespace flexglue {

inline constexpr const char* kModelId = "flexglue";

const nn::KnownWeights* known_weights(size_t& n);

// Never throws.
nn::WeightsIdentity identify(const std::string& path);

// "flexglue" (or empty) resolves to the file chosen for it, checked; anything
// else must be a file that exists. Throws nn::Error naming what to do.
std::string resolve_checkpoint(const std::string& id_or_path);

}  // namespace flexglue
