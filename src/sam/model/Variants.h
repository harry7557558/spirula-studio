#pragma once
// The SAM 3 checkpoints a masking run names by id, and how a file the user
// brings is told apart. Nothing is downloaded: an id resolves to the file
// chosen for it (nn::own_weights). SAM 2.1 files are paths, as before.
//
// Read: sam3.cpp's .ggml conversions, and the authors' sam3.pt (or a
// safetensors copy of it). "sam3-q4_0" is any block-quantized full model,
// "sam3-f16" any unquantized one.

#include "nn/io/OwnWeights.h"

#include <cstddef>
#include <string>

namespace sam {

bool is_model_id(const std::string& id);
std::string model_id_list();

const nn::KnownWeights* known_weights(size_t& n);

// Never throws.
nn::WeightsIdentity identify(const std::string& path);

// An id resolves to the file chosen for it, checked; anything else is
// returned as it is, for the loader to open.
std::string resolve_model(const std::string& id_or_path);

// SAM 2.1, which the app downloads and passes by path: sam3.cpp's .ggml
// conversions, told apart by their Hiera trunk. identify_sam2 never throws.
const nn::KnownWeights* sam2_known_weights(size_t& n);
nn::WeightsIdentity identify_sam2(const std::string& path);

}  // namespace sam
