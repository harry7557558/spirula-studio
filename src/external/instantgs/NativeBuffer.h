#pragma once

#include <cuda_runtime.h>
#include <cuda_fp16.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <numeric>
#include <sstream>
#include <stdexcept>
#include <vector>

#define SS_IGS_CUDA(call) igs::checkCuda((call), #call)
#define SS_IGS_CHECK(cond, ...) do { if (!(cond)) igs::fail(__VA_ARGS__); } while (0)

inline cudaStream_t cudaStreamDefaultPtr() { return nullptr; }

namespace igs {
template<class... Args> [[noreturn]] void fail(const Args&... args) {
    std::ostringstream message;
    message << "InstantGS: ";
    (message << ... << args);
    throw std::runtime_error(message.str());
}
inline void checkCuda(cudaError_t e, const char* call) {
    if (e != cudaSuccess) fail(call, " - ", cudaGetErrorString(e));
}
inline int deviceIndex() {
    int id;
    SS_IGS_CUDA(cudaGetDevice(&id));
    return id;
}
inline void trimPool() {
    cudaMemPool_t pool;
    SS_IGS_CUDA(cudaDeviceGetMemPool(&pool, deviceIndex()));
    SS_IGS_CUDA(cudaMemPoolTrimTo(pool, 0));
}

using Half = __half;
enum ScalarType { kByte, kChar, kBool, kHalf, kShort, kInt, kFloat, kLong, kDouble };
inline int bytes(ScalarType type) {
    constexpr int sizes[] = {1,1,1,2,2,4,4,8,8};
    return sizes[type];
}
struct TensorOptions {
    ScalarType type = kFloat;
    TensorOptions dtype(ScalarType t) const { return {t}; }
};
using Shape = std::vector<int64_t>;
inline int64_t elements(const Shape& shape) {
    int64_t count = 1;
    for (int64_t v : shape) {
        if (v < 0 || (v && count > INT64_MAX / v)) fail("invalid shape");
        count *= v;
    }
    return count;
}

// Copies share a binding so density events can rebind a live parameter.
// Slices have independent bindings that keep the allocation alive.
class Tensor {
    struct View {
        std::shared_ptr<void> owner;
        char* data = nullptr;
        Shape shape;
        TensorOptions options;
    };
    std::shared_ptr<View> v;
    View& get() const {
        if (!v) fail("unbound buffer");
        return *v;
    }
public:
    Tensor() = default;
    Tensor(const Shape& shape, TensorOptions options) : v(std::make_shared<View>()) {
        v->shape = shape;
        v->options = options;
        if (!numel()) return;
        if (numel() > INT64_MAX / element_size()) fail("oversized allocation");
        SS_IGS_CUDA(cudaMallocAsync(&v->data, nbytes(), nullptr));
        v->owner = std::shared_ptr<void>(v->data, [](void* p){ cudaFreeAsync(p, nullptr); });
    }
    bool defined() const { return bool(v); }
    void reset() { v.reset(); }
    bool is_contiguous() const { return true; }
    const void* identity() const { return v.get(); }
    void* context() const { return get().owner.get(); }
    int get_device() const { return deviceIndex(); }
    int64_t numel() const { return elements(get().shape); }
    int64_t size(int d) const { return get().shape.at(d < 0 ? get().shape.size()+d : d); }
    Shape sizes() const { return get().shape; }
    TensorOptions options() const { return get().options; }
    ScalarType scalar_type() const { return options().type; }
    int element_size() const { return bytes(scalar_type()); }
    int64_t nbytes() const { return numel() * element_size(); }
    template<class T = void> T* data_ptr() const { return reinterpret_cast<T*>(get().data); }
    void adopt(void* p, void* context, void (*release)(void*)) {
        get().owner = std::shared_ptr<void>(context, release);
        get().data = static_cast<char*>(p);
    }
    void resizeMapped(int64_t size) { get().shape = {size}; }
    Tensor detach() const {
        Tensor out;
        out.v = std::make_shared<View>(get());
        return out;
    }
    void set_() const { get() = View{}; }
    void set_(const Tensor& other) const { get() = other.get(); }
    void copy_(const Tensor& source) const {
        if (nbytes() != source.nbytes()) fail("copy size mismatch");
        SS_IGS_CUDA(cudaMemcpyAsync(data_ptr(), source.data_ptr(), nbytes(), cudaMemcpyDeviceToDevice));
    }
    Tensor new_empty(const Shape& shape) const { return Tensor(shape, options()); }
    Tensor slice(int dim, int64_t begin, int64_t end) const {
        if (dim || begin < 0 || begin > end || end > size(0)) fail("invalid slice ", begin, "..", end, " of ", size(0));
        auto out = detach();
        if (begin) out.v->data += begin * (nbytes() / size(0));
        out.v->shape[0] = end - begin;
        return out;
    }
    Tensor narrow(int d, int64_t start, int64_t count) const { return slice(d, start, start + count); }
    Tensor select(int d, int64_t index) const {
        auto out = narrow(d, index, 1);
        out.v->shape.erase(out.v->shape.begin());
        return out;
    }
    Tensor view(Shape shape) const {
        if (elements(shape) != numel()) fail("reshape size mismatch");
        auto out = detach();
        out.v->shape = std::move(shape);
        return out;
    }
    template<size_t N> Tensor view(const std::array<int64_t,N>& shape) const {
        return view(Shape(shape.begin(), shape.end()));
    }
    Tensor view(ScalarType dtype) const {
        if (nbytes() % bytes(dtype)) fail("unaligned buffer");
        auto out = detach();
        out.v->shape = {nbytes() / bytes(dtype)};
        out.v->options.type = dtype;
        return out;
    }
    std::vector<Tensor> split_with_sizes(const Shape& sizes) const {
        std::vector<Tensor> result;
        int64_t start = 0;
        for (auto n : sizes) { result.push_back(narrow(0, start, n)); start += n; }
        return result;
    }
};
inline Tensor empty(const Shape& shape, TensorOptions opt) { return Tensor(shape, opt); }
inline Tensor empty_like(const Tensor& t, TensorOptions opt) { return empty(t.sizes(), opt); }
inline Tensor empty_like(const Tensor& t) { return empty_like(t, t.options()); }
inline Tensor zeros(const Shape& shape, TensorOptions opt) {
    auto t = empty(shape, opt);
    if (t.numel()) SS_IGS_CUDA(cudaMemsetAsync(t.data_ptr(), 0, t.nbytes()));
    return t;
}
template<class T> Tensor tensor(const std::vector<T>& src, TensorOptions opt) {
    Tensor t({int64_t(src.size())}, opt);
    if (sizeof(T) != t.element_size()) fail("upload type mismatch");
    SS_IGS_CUDA(cudaMemcpy(t.data_ptr(), src.data(), t.nbytes(), cudaMemcpyHostToDevice));
    return t;
}
inline void arange_out(const Tensor& t, int64_t n) {
    std::vector<int32_t> host(n);
    std::iota(host.begin(), host.end(), 0);
    if (t.scalar_type() != kInt || t.numel() != n) fail("probe count mismatch");
    SS_IGS_CUDA(cudaMemcpy(t.data_ptr(), host.data(), t.nbytes(), cudaMemcpyHostToDevice));
}
inline Tensor arange(int64_t n, TensorOptions opt) {
    std::vector<int64_t> host(n);
    std::iota(host.begin(), host.end(), int64_t(0));
    return tensor(host, opt);
}
inline Tensor full(const Shape&, int64_t value, TensorOptions opt) {
    return tensor(std::vector<int64_t>{value}, opt);
}
}  // namespace igs
