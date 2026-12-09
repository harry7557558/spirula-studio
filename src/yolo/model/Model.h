#pragma once
// The loaded network and its forward pass, from a letterboxed canvas to the
// three per-anchor head buffers and the mask prototypes.

#include "nn/Tensor.h"
#include "nn/vk/Memory.h"
#include "yolo/model/Weights.h"

#include <cstdint>

namespace yolo {

// Device tensors inside the caller's ArenaScope. Anchors run level by level,
// P3 then P4 then P5, row-major within each, which is the order the head
// buffers are written in.
struct HeadOutputs {
    nn::Tensor boxes;    // [A, 4]  left, top, right, bottom in grid units
    nn::Tensor scores;   // [A, nc] logits
    nn::Tensor coeff;    // [A, nm]
    nn::Tensor protos;   // [hp, wp, nm]
    int level_h[3] = {}, level_w[3] = {};
    int anchors = 0, hp = 0, wp = 0;
};

inline constexpr int kStrides[3] = {8, 16, 32};

struct Model {
    Weights       w;
    nn::vk::Arena arena{"yolo"};

    // `image` is [H, W, 3] f32 in 0..1 with both sides multiples of 32.
    HeadOutputs forward(const nn::Tensor& image, int H, int W);
    // Workspace the pass needs at this canvas, masks excluded.
    uint64_t planArena(int H, int W) const;
};

}  // namespace yolo
