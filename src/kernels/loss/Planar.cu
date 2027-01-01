#include "kernels/loss/Planar.cuh"
#include "core/Common.cuh"

#include "generated/slang.cuh"
namespace SlangPlanar {
#include "generated/set_namespace.cuh"
#include "generated/planar.cuh"
}

namespace {
__device__ float3 rotate(const PlanarCamera& c, float3 x) {
    return SlangPlanar::planar_rotate(c.rows[0], c.rows[1], c.rows[2], x);
}

__device__ float3 inverse(const PlanarCamera& c, float3 x) {
    return SlangPlanar::planar_inverse(c.rows[0], c.rows[1], c.rows[2], x);
}

__global__ void prepare(PlanarCamera c, const void* rgb, PixelFormat format,
                        const uint8_t* mask, int mw, int mh,
                        const float4* plane, const float* transmittance, float2* image) {
    int i = blockIdx.x * blockDim.x + threadIdx.x;
    if (i >= c.width*c.height) return;
    int x = i%c.width, y = i/c.width;
    bool valid = !mask || mask[(y*mh/c.height)*mw + x*mw/c.width] == 1;
    float3 color = pixel_load3(rgb,format,i);
    float3 ray = SlangPlanar::planar_ray(make_float2(x+0.5f,y+0.5f), c.intrinsics);
    image[i] = SlangPlanar::planar_input(plane[i], inverse(c,ray), 1.f-transmittance[i],
                      dot(color,make_float3(0.2126f,0.7152f,0.0722f)), valid);
}

__global__ void evaluate(PlanarLoss p) {
    __shared__ float3 sums[128];
    int i = blockIdx.x * blockDim.x + threadIdx.x;
    int width = p.reference.width, height = p.reference.height;
    float3 value = make_float3(0.f);
    if (i < width*height) {
        float4 plane = p.plane[i];
        float3 n = rotate(p.reference,make_float3(plane.x,plane.y,plane.z));
        float4 g;
        value = SlangPlanar::planar_loss(p.image,p.other,i,width,height,
                     p.neighbor.width,p.neighbor.height,p.reference.intrinsics,p.neighbor.intrinsics,
                     p.relative[0],p.relative[1],p.relative[2],make_float4(n.x,n.y,n.z,plane.w),
                     p.weights,p.tau,&g);
        float3 world = inverse(p.reference,make_float3(g.x,g.y,g.z));
        p.plane[i] = make_float4(world.x,world.y,world.z,g.w);
    }
    sums[threadIdx.x] = value;
    for (int offset = 64; offset > 0; offset >>= 1) {
        __syncthreads();
        if (threadIdx.x < offset) sums[threadIdx.x] += sums[threadIdx.x+offset];
    }
    if (!threadIdx.x) {
        atomicAdd(p.totals, sums[0].x);
        atomicAdd(p.totals+1, sums[0].y);
        atomicAdd(p.totals+2, sums[0].z);
    }
}
}

/*[AutoHeaderGeneratorExport]*/
void planar_prepare(PlanarCamera camera, BufferView<4> rgb, DeviceTensor3D<uint8_t> mask,
                    const float4* plane, const float* transmittance, float2* image) {
    prepare<<<(camera.width*camera.height+127)/128,128>>>(camera,rgb.data,pixel_format(rgb),
        mask.data_ptr(),(int)mask.size<2>(),(int)mask.size<1>(),plane,transmittance,image);
    CHECK_DEVICE_ERROR(cudaGetLastError());
}

/*[AutoHeaderGeneratorExport]*/
void planar_evaluate(PlanarLoss loss) {
    evaluate<<<(loss.reference.width*loss.reference.height+127)/128,128>>>(loss);
    CHECK_DEVICE_ERROR(cudaGetLastError());
}
