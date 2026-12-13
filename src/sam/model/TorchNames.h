#pragma once
// SAM 3's torch.save names -> the names the ggml checkpoints carry, which are
// the names this port asks for. A port of convert_sam3_to_ggml.py's rename_key
// (sam3.cpp, MIT), rule for rule and in its order.

#include <string>

namespace sam {

// Empty for a training-only tensor the converter drops.
std::string sam3_ggml_name(const std::string& torch_name);

}  // namespace sam
