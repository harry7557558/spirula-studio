#pragma once
// Weights the user brings: which container a file is, and whether its bytes
// are a download people commonly use. Nothing here fetches anything; which
// model a file holds is each model's identify(), which reads its tensors.

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace nn {

enum class WeightFormat { Unknown, Torch, Safetensors, Onnx, Ggml, Gguf, Pack };

// By the first bytes, not the extension: a torch ZIP or legacy pickle, a
// safetensors header, GGUF, a weight pack, a sam3.cpp/sam2 ggml magic, else
// protobuf ONNX.
WeightFormat weight_format(const std::string& path);
const char* weight_format_name(WeightFormat f);   // "PyTorch", "ONNX", ...
// Why a file is refused for its container: "a GGUF file; <reads>".
std::string wrong_format(WeightFormat f, const char* reads);

// What a model's identify() makes of a file.
struct WeightsIdentity {
    // Every model id the file can serve, the one it is first: a LoMa bundle is a
    // matcher, its detector and its descriptor; two variants alike in every
    // shape are both. Empty when none of ours.
    std::vector<std::string> ids;
    bool family = false;   // the file is this model's family even when `ids` is empty
    std::string what;      // with `ids` empty: what it is, or why it cannot be read

    bool serves(const std::string& id) const;
};

// One published file and the model id it is.
struct KnownWeights {
    const char* id;
    const char* sha256;
    const char* source;   // where it is published, for a hint; may be null
};

// Lowercase hex, kept by size and mtime in the model cache's hash ledger so a
// large file is read once. Empty when it cannot be read.
std::string weights_sha256(const std::string& path);

// The entries `sha256` names (a bundle is published once under each id it
// serves), first match first; empty for an unknown file.
std::vector<const KnownWeights*> find_known(const KnownWeights* table, size_t n,
                                            const std::string& sha256);

// The file chosen for a model id, by the application's lookup. `required`: it
// throws nn::Error saying how to choose one when there is none, else returns
// empty. With none installed every id is refused, or empty.
using WeightsLookup = std::function<std::string(const std::string& id, bool required)>;
void set_weights_lookup(WeightsLookup lookup);
std::string own_weights(const std::string& id);

// Before a load: refuses a file whose published hash, or failing that whose
// tensors (`who`), say it serves another id, and warns once per file when no
// published download matches it. `tag` prefixes the warning.
void check_own_weights(const std::string& id, const std::string& path,
                       const WeightsIdentity& who, const KnownWeights* table, size_t n,
                       const char* tag);

// A model that is also downloaded: the file (or folder) chosen in place of the
// download, or empty when none is and the caller fetches. The second checks it
// as check_own_weights does.
std::string chosen_weights(const std::string& id);
std::string chosen_weights(const std::string& id,
                           const std::function<WeightsIdentity(const std::string&)>& identify,
                           const KnownWeights* table, size_t n, const char* tag);

}  // namespace nn
