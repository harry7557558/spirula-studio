// The bilagrid depth scalars, on the engine's batch_quantile_masked_radix_select
// from Quantile.cu (declared below).

#include "kernels/bilagrid/BilagridBindings.h"

#include <cstdint>


// Quantile selector (defined in Quantile.cu)
template<bool invert_quantile>
int batch_quantile_masked_radix_select(
    const float* d_x,
    int B,
    int N,
    float q,
    float* d_out,
    uint32_t* temp,
    backend::Stream stream
);


void compute_depth_scalars(const DeviceTensor3D<float>& depth, bool patched,
                           const DeviceVector<float>& output) {
    const int B = patched ? 1 : (int)depth.size<0>();
    const int N = (int)(depth.numel() / B);
    uint32_t* temp = DevicePool::global().acquire<uint32_t>(
        PoolSlot::BilagridQuantileTemp, (size_t)((256+5)*B));
    batch_quantile_masked_radix_select<true>(
        depth.data_ptr(), B, N, 0.5f, output.data_ptr(), temp, backend::kDefaultStream);
}
