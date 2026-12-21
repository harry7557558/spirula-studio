// SplatCodecs.cpp -- the helpers SplatCodecs.h declares. Apart from
// SplatFormats.cpp so the web viewer can link the decoders without the PLY reader.

#include "checkpoint/SplatCodecs.h"

#include "core/AtomicFile.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <functional>
#include <numeric>

namespace spirula {
namespace codec {

std::vector<uint8_t> read_file(const std::string& path) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) throw std::runtime_error("cannot open " + path);
    const std::streamsize size = f.tellg();
    std::vector<uint8_t> bytes(size_t(std::max<std::streamsize>(size, 0)));
    f.seekg(0);
    if (size > 0 && !f.read((char*)bytes.data(), size)) throw std::runtime_error("cannot read " + path);
    return bytes;
}

void write_file(const std::string& path, const std::vector<uint8_t>& bytes) {
    if (!write_file_atomic(path, bytes.data(), bytes.size())) throw std::runtime_error("cannot write " + path);
}

std::vector<uint32_t> morton_order(const float* means, int64_t n) {
    std::vector<uint32_t> order((size_t)n);
    std::iota(order.begin(), order.end(), 0u);
    std::vector<uint32_t> code, scratch_index, scratch_code;
    auto spread = [](uint32_t v) {
        v &= 0x3ff;
        v = (v ^ (v << 16)) & 0xff0000ff;
        v = (v ^ (v << 8)) & 0x0300f00f;
        v = (v ^ (v << 4)) & 0x030c30c3;
        return (v ^ (v << 2)) & 0x09249249;
    };
    // A run sharing one code past 256 splats is sorted again within its own bounds.
    std::function<void(uint32_t*, size_t)> sort = [&](uint32_t* idx, size_t count) {
        float lo[3], hi[3];
        bool any = false;
        for (size_t i = 0; i < count; ++i)
            for (int a = 0; a < 3; ++a) {
                const float v = means[size_t(idx[i]) * 3 + size_t(a)];
                if (!std::isfinite(v)) continue;
                lo[a] = any ? std::min(lo[a], v) : v;
                hi[a] = any ? std::max(hi[a], v) : v;
                if (a == 2) any = true;
            }
        if (!any || (lo[0] == hi[0] && lo[1] == hi[1] && lo[2] == hi[2])) return;
        double mul[3];
        for (int a = 0; a < 3; ++a) mul[a] = hi[a] > lo[a] ? 1024.0 / (double(hi[a]) - lo[a]) : 0;
        std::vector<uint32_t> keys(count), out_idx(count), out_keys(count);
        for (size_t i = 0; i < count; ++i) {
            uint32_t q[3];
            for (int a = 0; a < 3; ++a) {
                const float v = means[size_t(idx[i]) * 3 + size_t(a)];
                const double t = std::isfinite(v) ? (double(v) - lo[a]) * mul[a] : 0;
                q[a] = uint32_t(std::clamp(t, 0.0, 1023.0));
            }
            keys[i] = (spread(q[2]) << 2) | (spread(q[1]) << 1) | spread(q[0]);
        }
        uint32_t* src_i = idx;
        uint32_t* src_k = keys.data();
        uint32_t* dst_i = out_idx.data();
        uint32_t* dst_k = out_keys.data();
        for (int shift = 0; shift < 30; shift += 10) {
            uint32_t counts[1024] = {};
            for (size_t i = 0; i < count; ++i) ++counts[(src_k[i] >> shift) & 1023];
            uint32_t sum = 0;
            for (uint32_t& c : counts) { const uint32_t v = c; c = sum; sum += v; }
            for (size_t i = 0; i < count; ++i) {
                const uint32_t at = counts[(src_k[i] >> shift) & 1023]++;
                dst_i[at] = src_i[i];
                dst_k[at] = src_k[i];
            }
            std::swap(src_i, dst_i);
            std::swap(src_k, dst_k);
        }
        // Three passes leave the result in the scratch arrays.
        std::copy(src_i, src_i + count, idx);
        const std::vector<uint32_t> sorted(src_k, src_k + count);
        for (size_t start = 0, end = 1; start < count; start = end) {
            while (end < count && sorted[end] == sorted[start]) ++end;
            if (end - start > 256) sort(idx + start, end - start);
            end = std::max(end, start + 1);
        }
    };
    if (n) sort(order.data(), size_t(n));
    return order;
}

void normalize_quat(const float* in, float out[4]) {
    const double len = std::sqrt(double(in[0]) * in[0] + double(in[1]) * in[1] + double(in[2]) * in[2] +
                                 double(in[3]) * in[3]);
    if (!(len > 0) || !std::isfinite(len)) {
        out[0] = 1; out[1] = out[2] = out[3] = 0;
        return;
    }
    for (int k = 0; k < 4; ++k) out[k] = float(in[k] / len);
}

void check_cancel(const SplatWriteOptions& o) {
    if (o.cancelled && o.cancelled()) throw std::runtime_error("export cancelled");
}

void report(const SplatWriteOptions& o, double fraction) {
    if (o.progress) o.progress(fraction);
}

}  // namespace codec
}  // namespace spirula
