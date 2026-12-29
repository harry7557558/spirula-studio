#pragma once

#include "data/StreamInput.h"

#include <map>
#include <string>
#include <string_view>

namespace spirula::cluster {

// A digest can occur at many paths; size, time and directory membership belong to the manifest.
using ProbeTable = std::map<std::string, stream_input::ImageFacts>;

std::string encode_probes(const ProbeTable& probes);
ProbeTable decode_probes(std::string_view bytes);

}  // namespace spirula::cluster
