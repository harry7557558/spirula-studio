#include "nn/io/OwnWeights.h"

#include "core/HashLedger.h"
#include "nn/core/Error.h"
#include "nn/core/Log.h"
#include "nn/io/Fetch.h"

#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <set>
#include <utility>

namespace fs = std::filesystem;

namespace nn {

WeightFormat weight_format(const std::string& path) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) return WeightFormat::Unknown;
    const uint64_t size = (uint64_t)f.tellg();
    uint8_t head[16] = {};
    f.seekg(0);
    f.read((char*)head, sizeof head);
    const size_t got = (size_t)f.gcount();
    if (got < 8) return WeightFormat::Unknown;
    if (head[0] == 'P' && head[1] == 'K' && head[2] == 3 && head[3] == 4) return WeightFormat::Torch;
    // A legacy torch.save starts with a protocol-2 pickle of a long magic number.
    if (head[0] == 0x80 && head[1] == 0x02 && head[2] == 0x8a) return WeightFormat::Torch;
    if (std::memcmp(head, "GGUF", 4) == 0) return WeightFormat::Gguf;
    if (std::memcmp(head, "SSWP", 4) == 0) return WeightFormat::Pack;
    uint32_t magic = 0;
    std::memcpy(&magic, head, 4);
    if (magic == 0x73616D33u || magic == 0x73616D32u) return WeightFormat::Ggml;   // "sam3", "sam2"
    uint64_t n = 0;
    std::memcpy(&n, head, 8);
    if (got > 8 && head[8] == '{' && n >= 2 && n <= size - 8) return WeightFormat::Safetensors;
    // ModelProto's first field is ir_version (1, varint) in every exporter's output;
    // a hand-built graph without one is taken at its name, and the parser judges it.
    if (head[0] == 0x08 || fs::path(path).extension() == ".onnx") return WeightFormat::Onnx;
    return WeightFormat::Unknown;
}

const char* weight_format_name(WeightFormat f) {
    switch (f) {
        case WeightFormat::Torch:       return "PyTorch";
        case WeightFormat::Safetensors: return "safetensors";
        case WeightFormat::Onnx:        return "ONNX";
        case WeightFormat::Ggml:        return "ggml";
        case WeightFormat::Gguf:        return "GGUF";
        case WeightFormat::Pack:        return "Spirula weight pack";
        case WeightFormat::Unknown:     break;
    }
    return "unknown";
}

std::string wrong_format(WeightFormat f, const char* reads) {
    const std::string what = f == WeightFormat::Unknown
                                 ? std::string("not a weights file")
                                 : std::string("a ") + weight_format_name(f) + " file";
    return what + "; " + reads;
}

std::string weights_sha256(const std::string& path) {
    spirula::HashLedger ledger(fs::path(model_cache_dir()) / ".spirula-model-hashes");
    const std::string sha = ledger.get(path);
    ledger.save();
    return sha;
}

bool WeightsIdentity::serves(const std::string& id) const {
    for (const std::string& i : ids)
        if (i == id) return true;
    return false;
}

std::vector<const KnownWeights*> find_known(const KnownWeights* table, size_t n,
                                            const std::string& sha256) {
    std::vector<const KnownWeights*> out;
    if (sha256.empty()) return out;
    for (size_t i = 0; i < n; ++i)
        if (sha256 == table[i].sha256) out.push_back(&table[i]);
    return out;
}

namespace {
WeightsLookup g_lookup;
}

void set_weights_lookup(WeightsLookup lookup) { g_lookup = std::move(lookup); }

std::string own_weights(const std::string& id) {
    NN_CHECK(g_lookup, "'%s' needs a weights file of your own, and this program has no "
             "way to look one up.", id.c_str());
    return g_lookup(id, true);
}

void check_own_weights(const std::string& id, const std::string& path,
                       const WeightsIdentity& who, const KnownWeights* table, size_t n,
                       const char* tag) {
    const std::string sha = weights_sha256(path);
    const std::vector<const KnownWeights*> known = find_known(table, n, sha);
    bool served = known.empty() ? who.ids.empty() || who.serves(id) : false;
    for (const KnownWeights* k : known) served |= id == k->id;
    const std::string is = !known.empty() ? known[0]->id : who.ids.empty() ? "" : who.ids[0];
    NN_CHECK(served, "'%s' holds %s, not %s. Choose the weights for %s again, or use %s "
             "instead.", path.c_str(), is.c_str(), id.c_str(), id.c_str(), is.c_str());
    if (!known.empty()) return;
    static std::mutex mu;
    static std::set<std::string> warned;
    {
        std::lock_guard<std::mutex> lock(mu);
        if (!warned.insert(path).second) return;
    }
    NN_LOG_WARN("[%s] %s matches no published download of %s (SHA-256 %s); using it as "
                "it is\n", tag, path.c_str(), id.c_str(), sha.empty() ? "?" : sha.c_str());
}

std::string chosen_weights(const std::string& id) {
    return g_lookup ? g_lookup(id, false) : std::string();
}

std::string chosen_weights(const std::string& id,
                           const std::function<WeightsIdentity(const std::string&)>& identify,
                           const KnownWeights* table, size_t n, const char* tag) {
    const std::string path = chosen_weights(id);
    if (!path.empty()) check_own_weights(id, path, identify(path), table, n, tag);
    return path;
}

}  // namespace nn
