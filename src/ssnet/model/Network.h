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

    // Throws nn::Error for anything but a version-3 Spirula pack.
    void load(const std::string& path);
    void release();

    // `vit` is the normalized encoder input [he, we, 3], he and we multiples of
    // the patch; `detail` the image branch's [h, w, 5]. Writes the head's
    // [h, w, channels] into `raw` and, for geometry, the log scale into `scale`.
    void forward(const nn::Tensor& vit, const nn::Tensor& detail, const nn::Tensor& raw,
                 const nn::Tensor& scale);
    // Bytes forward() needs beyond its three inputs and `raw`.
    uint64_t planArena(int he, int we, int h, int w) const;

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
};

}  // namespace ssnet
