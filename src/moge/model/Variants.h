#pragma once
// The MoGe checkpoints this port runs, by the id --model spells, and how a file
// the user brings is told apart. Nothing is downloaded: an id resolves to the
// file chosen for it (nn::own_weights).
//
// Read: MoGe-2's ONNX exports and torch.save .pt, MoGe-3's .pt (its refiner's
// sparse convolution has no ONNX operator), and a safetensors file holding the
// .pt's state dict. All are rounded to f16 matrices on the way to the device.

#include "nn/io/OwnWeights.h"

#include <cstddef>
#include <string>

namespace moge {

bool is_model_id(const std::string& id);
// Comma-separated known ids, for a usage message.
std::string model_id_list();
// "MoGe-2 ViT-B", for messages.
const char* model_name(const std::string& id);

// Files people commonly download, for nn::check_own_weights.
const nn::KnownWeights* known_weights(size_t& n);

// Which id the file holds, read off its tensors. Never throws.
nn::WeightsIdentity identify(const std::string& path);

// An id resolves to the file chosen for it, checked; anything else must be a
// file that exists. Throws nn::Error naming what to do.
std::string resolve_model(const std::string& id_or_path);

}  // namespace moge
