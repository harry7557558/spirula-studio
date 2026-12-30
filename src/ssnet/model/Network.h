#pragma once
// The forward pass on the inference layer. Every size is read off the pack's
// tensor shapes, so a pack of another width or depth runs unchanged.

#include "ssnet/Ssnet.h"

#include "nn/Tensor.h"
#include "nn/WeightStore.h"
#include "nn/vk/Memory.h"

#include <string>
#include <vector>

namespace ssnet {

struct Network {
    nn::WeightStore w;
    nn::vk::Arena arena{"ssnet"};
    Task task = Task::Geometry;
    std::vector<Output> outputs;
    int channels = 0;          // the head's
    int dim = 0, heads = 0, head_dim = 0, depth = 0, prefix = 0, patch = 16;
    int features = 0, fine = 0, neck = 0;
    int out_ch[4] = {};
    std::vector<float> periods;   // RoPE, head_dim / 4 of them
    bool scale_head = false;
    bool loaded = false;
    std::string size;             // the pack's @size

    // A half-resolution pack's head (README.md, "Fast mode"), all FP32: 3x3
    // GELU convs over 2x2-unshuffled pixels, guide logits and `projected`
    // channels of the head's input, then a 1x1 conv and PixelShuffle(2).
    struct Refiner {
        nn::WeightStore w;
        std::vector<int> widths;          // each 3x3 conv's output channels
        int projected = 0, guide_first = 0, guide = 0, inputs = 0;
        std::vector<float> scale, shift;  // guide = raw * scale + shift, per channel
        bool loaded = false;
    } refiner;

    // Throws nn::Error for anything but a version-3 Spirula pack.
    void load(const std::string& path);
    // A refiner pack trained on this one's weights; after load().
    void loadRefiner(const std::string& path);
    void release();

    // `vit`: the normalized encoder input [he, we, 3] on the patch grid; `detail`:
    // the image branch's [h, w, 5]. Writes the head [h, w, channels], the log
    // scale for geometry, and when valid the head's input [h, w, 2 * fine].
    void forward(const nn::Tensor& vit, const nn::Tensor& detail, const nn::Tensor& raw,
                 const nn::Tensor& scale, const nn::Tensor& features = {});
    // With a refiner: `detail` [h2, w2, 5] at half size, `pixels` [h2, w2, 12]
    // and `raw` [h, w, channels], h and w at most 2 * h2 and 2 * w2.
    void forwardHalf(const nn::Tensor& vit, const nn::Tensor& detail,
                     const nn::Tensor& pixels, const nn::Tensor& raw, const nn::Tensor& scale);
    // Bytes forward() needs beyond its three inputs and `raw`; forwardHalf's
    // beyond its four.
    uint64_t planArena(int he, int we, int h, int w) const;
    uint64_t planHalfArena(int he, int we, int h2, int w2, int h, int w) const;

private:
    nn::Tensor get(const std::string& name) const { return w.get(name); }
    void conv(const nn::Tensor& out, const nn::Tensor& in, const std::string& name, int k,
              int stride = 1, const nn::Tensor& residual = {}, bool bias = true,
              bool relu = false);
    void conv_gn(const nn::Tensor& out, const nn::Tensor& in, const std::string& name,
                 int stride = 1, bool gelu = true);
    void block(int b, const nn::Tensor& x, const nn::Tensor& freqs);
    void encode(const nn::Tensor& vit, const nn::Tensor (&taps)[4], const nn::Tensor& cls);
    void rcu(const nn::Tensor& out, const nn::Tensor& x, const nn::Tensor& base,
             const std::string& p);
    void fuse(int i, const nn::Tensor& out, const nn::Tensor& y, const nn::Tensor& skip);
    void dpt(const nn::Tensor& vit, const nn::Tensor& y64, const nn::Tensor& scale);
    uint64_t planRefine(int h2, int w2, int h, int w) const;
};

}  // namespace ssnet
