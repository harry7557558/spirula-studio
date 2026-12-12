#pragma once
// The YOLO26 instance-segmentation exports this port runs, by the id --model
// spells, and how a file the user brings is told apart. Nothing is downloaded:
// an id resolves to the file chosen for it (nn::own_weights).
//
// Read: Ultralytics' end-to-end ONNX exports, `yolo26{n,s,m,l,x}-seg.onnx`.

#include "nn/io/OwnWeights.h"

#include <cstddef>
#include <string>

namespace yolo {

bool is_model_id(const std::string& id);
std::string model_id_list();

const nn::KnownWeights* known_weights(size_t& n);

// Which id the file holds, read off its initializers' shapes. Never throws.
nn::WeightsIdentity identify(const std::string& path);

// An id resolves to the file chosen for it, checked; anything else must be a
// file that exists. Throws nn::Error naming what to do.
std::string resolve_model(const std::string& id_or_path);

}  // namespace yolo
