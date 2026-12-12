#pragma once

#include <cstddef>
#include <vector>

// The PPISP exposure (log2) of a camera slot: the first of its `P` parameters
// in `params`, 0 without PPISP (P = 0) or for a slot past the table.
inline float ppisp_exposure(const std::vector<float>& params, size_t slot, int P) {
    return P > 0 && (slot + 1) * (size_t)P <= params.size() ? params[slot * (size_t)P] : 0.0f;
}
