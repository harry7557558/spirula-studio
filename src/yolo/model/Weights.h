#pragma once
// The checkpoint's initializers on the device, folded for the forward pass:
// a conv over a concat becomes one matrix per input block, a conv whose output
// is split becomes one matrix per half, and the attention's qkv is re-laid
// out for nn::attention. Everything structural is read off the file.

#include "nn/WeightStore.h"

#include <cstdint>
#include <string>
#include <vector>

namespace yolo {

enum class BlockKind { Bottleneck, C3k, BottleneckPsa };

// One C3k2: `n` inner modules of one kind over a hidden width `c`.
struct C3k2Spec {
    int       n = 0;
    int       c = 0;
    BlockKind kind = BlockKind::Bottleneck;
};

struct PsaSpec {
    int heads = 0, head_dim = 0, key_dim = 0;
};

struct Hparams {
    int nc = 0, nm = 0;
    int ch[3] = {};                 // head inputs: P3, P4, P5
    int widths[24] = {};            // every layer's output width
    C3k2Spec c3k2[24] = {};         // valid at the C3k2 layers
    PsaSpec  psa[24] = {};          // valid at layers holding a PSABlock
};

class Weights {
public:
    ~Weights();
    void load(const std::string& onnx_path);
    void release();

    bool           loaded() const { return loaded_; }
    const Hparams& hp() const { return hp_; }
    uint64_t       deviceBytes() const { return store_.deviceBytes(); }

    nn::Tensor get(const std::string& name) const { return store_.get(name); }
    bool       has(const std::string& name) const { return store_.has(name); }

private:
    nn::WeightStore store_;
    Hparams         hp_;
    bool            loaded_ = false;
};

}  // namespace yolo
