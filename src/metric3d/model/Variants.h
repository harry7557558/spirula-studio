#pragma once
// The Metric3D v2 checkpoints this port runs, by the id --model spells, and how
// a file the user brings is told apart. Nothing is downloaded: an id resolves
// to the file chosen for it (nn::own_weights).
//
// Read: the ONNX exports (fp16 or fp32; giant2's needs its `.onnx_data` beside
// it, under the name the graph gives), the authors' .pth, and a safetensors
// copy of the .pth.

#include "nn/io/OwnWeights.h"

#include <cstddef>
#include <string>

namespace metric3d {

bool is_model_id(const std::string& id);
std::string model_id_list();
const char* model_name(const std::string& id);   // "Metric3D v2 ViT-L"

const nn::KnownWeights* known_weights(size_t& n);

// Which id the file holds, read off its tensors. Never throws.
nn::WeightsIdentity identify(const std::string& path);

// An id resolves to the file chosen for it, checked; anything else must be a
// file that exists. Throws nn::Error naming what to do.
std::string resolve_model(const std::string& id_or_path);

}  // namespace metric3d
