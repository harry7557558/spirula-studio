#pragma once
// The LoMa checkpoints this port runs, by the id --features and --matcher
// spell, and how a file the user brings is told apart. Nothing is downloaded:
// an id resolves to the file chosen for it (nn::own_weights).
//
// Read: the per-network ONNX exports (f32 or bf16), and the authors' torch.save
// bundles (.pt / .pth, or a safetensors copy), which carry a matcher with the
// detector and descriptor it was trained with. BatchNorm is folded on load.

#include "nn/io/Onnx.h"
#include "nn/io/OwnWeights.h"

#include <cstddef>
#include <string>

namespace loma {

enum class Role { Detector, Descriptor, Matcher };

bool is_model_id(const std::string& id);
// The role an id plays; Matcher for an unknown id.
Role role_of(const std::string& id);
std::string model_id_list();
const char* model_name(const std::string& id);   // "LoMa-B128 matcher"

const nn::KnownWeights* known_weights(size_t& n);

// Every id the file serves, the matcher first for a bundle. Never throws.
nn::WeightsIdentity identify(const std::string& path);

// An id resolves to the file chosen for it, checked; anything else must be a
// file that exists. Throws nn::Error naming what to do.
std::string resolve_model(const std::string& id_or_path, Role role);

// The tensors `role` loads from `path`, under the ONNX exports' names whatever
// the container: a bundle's are renamed and its BatchNorms folded.
nn::OnnxFile read_role(const std::string& path, Role role);

}  // namespace loma
