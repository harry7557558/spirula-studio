#pragma once
// The RoMa v2 checkpoint, by the id --checkpoint spells, and how a file the
// user brings is told apart. Nothing is downloaded: the id resolves to the
// file chosen for it (nn::own_weights). Read: the authors' .pt or a
// safetensors copy of it.

#include "nn/io/OwnWeights.h"

#include <cstddef>
#include <string>

namespace spirula::roma {

inline constexpr const char* kModelId = "romav2.0.1";

const nn::KnownWeights* known_weights(size_t& n);

// Never throws.
nn::WeightsIdentity identify(const std::string& path);

// kModelId resolves to the file chosen for it, checked; anything else must be
// a file that exists. Throws nn::Error naming what to do.
std::string resolve_checkpoint(const std::string& id_or_path);

}  // namespace spirula::roma
