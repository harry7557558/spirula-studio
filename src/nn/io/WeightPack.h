#pragma once
// Spirula weight packs (.sswp): "SSWP", then u32 version, TOC bytes and tensor
// count, then the TOC as text lines -- "@key value" metadata, and per tensor
// "name f16|f32 d0xd1x... offset bytes" ("-" for a 0-d shape) -- then one zstd
// frame per tensor in TOC order, `offset` bytes past the TOC. A frame holds the
// tensor's little-endian elements grouped by byte: every element's lowest byte,
// then the next. Grouped exponent bytes compress well and mantissa bytes do not,
// so this is ~7% smaller than zstd over plain fp16. Frames carry their content
// size and checksum; anything else throws.

#include "core/MappedFile.h"
#include "nn/io/Onnx.h"

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace nn {

class WeightPack {
public:
    struct Entry {
        bool                 f16 = false;
        std::vector<int64_t> shape;
        uint64_t             offset = 0, bytes = 0;   // the frame, relative to the end of the TOC
        int64_t numel() const;
    };

    // Maps the file and checks the TOC against it; frames are checked as read.
    explicit WeightPack(const std::string& path);

    const std::string& path() const { return path_; }
    bool has(const std::string& name) const { return entries_.count(name) != 0; }
    const Entry& entry(const std::string& name) const;
    std::vector<std::string> names() const { return order_; }   // TOC order
    // The value of an "@key" line; empty when absent.
    std::string meta(const std::string& key) const;

    // Reads are const and share the mapping, so loader threads may call them at once.
    // Converted to f32 on the host; `was_f16` set for an f16 tensor.
    OnnxTensor read(const std::string& name) const;
    // The stored halves, for WeightStore::stage_f16. Throws for an f32 tensor.
    std::vector<uint16_t> read_f16(const std::string& name) const;
    // The decoded little-endian element bytes.
    std::vector<uint8_t> read_bytes(const std::string& name) const;

private:
    std::string path_;
    std::unique_ptr<spirula::MappedFile> file_;
    uint64_t data_offset_ = 0;
    std::vector<std::string> order_;
    std::unordered_map<std::string, Entry> entries_;
    std::unordered_map<std::string, std::string> meta_;
};

}  // namespace nn
