#include "NativeBuffer.h"
#include "CameraPrune.h"
#include "common/radix_sort.h"
#include "training/densification/densification_kernels.h"

namespace instantgs {

igs::Tensor opacityPruneMask(const float* opacity, int n, int capacity) {
    SS_IGS_CHECK(n > capacity && capacity > 0 && n <= radix_sort::kMaxItems, "invalid pruning count");
    igs::Tensor scratch({DENSIFICATION::optimizerPruneWorkspaceWords(n)}, {igs::kInt});
    auto mask = igs::zeros({n}, {igs::kBool});
    DENSIFICATION::markOpacityPrune(n, n-capacity, opacity, mask.data_ptr<bool>(),
                                   scratch.data_ptr<unsigned int>(), cudaStreamDefaultPtr());
    SS_IGS_CUDA(cudaGetLastError());
    return mask;
}

namespace {
__global__ void markCameraOutliers(const CameraNode* nodes, int size, const float3* xyz, int n,
                                   bool* drop, int* removed) {
    const int i = blockIdx.x * blockDim.x + threadIdx.x;
    if (i >= n) return;
    const float3 p = xyz[i];
    bool inside = false;
    for (int k = 0; k < size;) {
        const CameraNode node = nodes[k];
        if (node.radius2 > 0.f) {
            const float x = p.x-node.lo.x, y = p.y-node.lo.y, z = p.z-node.lo.z;
            inside = x*x + y*y + z*z < node.radius2;
            if (inside) break;
            ++k;
        } else {
            const bool hit = p.x >= node.lo.x && p.y >= node.lo.y && p.z >= node.lo.z &&
                             p.x <= node.hi.x && p.y <= node.hi.y && p.z <= node.hi.z;
            k = hit ? k+1 : node.next;
        }
    }
    drop[i] = inside;
    if (inside) atomicAdd(removed, 1);
}
}

igs::Tensor cameraPruneMask(const igs::Tensor& tree, const float* xyz, int n) {
    if (!tree.defined() || n < 4) return {};
    auto count = igs::zeros({1}, {igs::kInt});
    auto mask = igs::empty({n}, {igs::kBool});
    markCameraOutliers<<<(n+255)/256,256>>>(tree.data_ptr<CameraNode>(), tree.nbytes()/sizeof(CameraNode),
        reinterpret_cast<const float3*>(xyz), n, mask.data_ptr<bool>(), count.data_ptr<int>());
    SS_IGS_CUDA(cudaGetLastError());
    int removed;
    SS_IGS_CUDA(cudaMemcpy(&removed, count.data_ptr(), sizeof(int), cudaMemcpyDeviceToHost));
    // A large intersection suggests unreliable clearance estimates, e.g. a sparse close-up.
    if (removed == 0 || removed > n/10) return {};
    return mask;
}
}  // namespace instantgs
