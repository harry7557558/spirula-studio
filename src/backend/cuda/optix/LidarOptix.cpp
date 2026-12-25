#include "backend/cuda/optix/LidarOptix.h"
#include "core/Env.h"
#include "core/Tensor.h"
#include "backend/cuda/optix/LidarCache.h"
#include <algorithm>
#include <cuda_runtime.h>
#include <optix.h>
#include <optix_function_table_definition.h>
#include <optix_stubs.h>
#include <optix_stack_size.h>
#include "backend/cuda/optix/LidarLaunch.h"
#include "lidar_rt_ptx.h"

#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <string>

namespace spirula::lidar {
namespace {

void check(OptixResult result, const char* op, const char* log = "") {
    if (result != OPTIX_SUCCESS)
        throw std::runtime_error(std::string("LiDAR-RT OptiX ") + op + ": " +
                                 optixGetErrorName(result) + " " + log);
}

void check_cuda(cudaError_t result) {
    if (result != cudaSuccess)
        throw std::runtime_error(std::string("LiDAR-RT CUDA: ") + cudaGetErrorString(result));
}

struct alignas(OPTIX_SBT_RECORD_ALIGNMENT) Record {
    char header[OPTIX_SBT_RECORD_HEADER_SIZE];
};
struct LaunchBlock {
    Record raygen, miss, hit;
    LidarLaunch params;
};

size_t align_bytes(size_t n) { return (n + 255) & ~size_t(255); }

struct Pipeline {
    int device = -1;
    OptixDeviceContext context = nullptr;
    OptixModule module = nullptr;
    OptixProgramGroup groups[3]{};
    OptixPipeline pipeline = nullptr;
    OptixAccelBuildOptions build{};
    OptixBuildInput input{};
    OptixAccelBufferSizes sizes{};
    unsigned flags = OPTIX_GEOMETRY_FLAG_REQUIRE_SINGLE_ANYHIT_CALL;
    CUdeviceptr vertices = 0;
    LaunchBlock block{};
    CUdeviceptr last_gas = 0;
    const float* last_means = nullptr;
    uint64_t last_epoch = 0, generation = 0;
    bool allow_update = true;

    ~Pipeline() { reset(); }

    void reset() {
        if (pipeline) optixPipelineDestroy(pipeline);
        pipeline = nullptr;
        for (auto& g : groups) {
            if (g) optixProgramGroupDestroy(g);
            g = nullptr;
        }
        if (module) optixModuleDestroy(module);
        module = nullptr;
        if (context) optixDeviceContextDestroy(context);
        context = nullptr;
        input = {};
        last_gas = 0;
    }

    void init() {
        static const OptixResult initialized = optixInit();
        check(initialized, "init");
        check_cuda(cudaFree(nullptr));
        check(optixDeviceContextCreate(nullptr, nullptr, &context), "context");
        OptixModuleCompileOptions mc{};
        OptixPipelineCompileOptions pc{};
        pc.traversableGraphFlags = OPTIX_TRAVERSABLE_GRAPH_FLAG_ALLOW_SINGLE_GAS;
        pc.numPayloadValues = 3;
        pc.numAttributeValues = 2;
        pc.pipelineLaunchParamsVariableName = "ss_launch";
        pc.usesPrimitiveTypeFlags = OPTIX_PRIMITIVE_TYPE_FLAGS_TRIANGLE;
        char log[4096]{};
        size_t len = sizeof log;
#if OPTIX_VERSION >= 70700
        check(optixModuleCreate(context, &mc, &pc, kLidarPtx, sizeof(kLidarPtx)-1, log, &len, &module), "module", log);
#else
        check(optixModuleCreateFromPTX(context, &mc, &pc, kLidarPtx, sizeof(kLidarPtx)-1, log, &len, &module), "module", log);
#endif
        OptixProgramGroupDesc desc[3]{};
        desc[0].kind = OPTIX_PROGRAM_GROUP_KIND_RAYGEN;
        desc[0].raygen = {module, "__raygen__lidar"};
        desc[1].kind = OPTIX_PROGRAM_GROUP_KIND_MISS;
        desc[1].miss = {module, "__miss__lidar"};
        desc[2].kind = OPTIX_PROGRAM_GROUP_KIND_HITGROUP;
        desc[2].hitgroup.moduleAH = module;
        desc[2].hitgroup.entryFunctionNameAH = "__anyhit__lidar";
        OptixProgramGroupOptions options{};
        len = sizeof log;
        check(optixProgramGroupCreate(context, desc, 3, &options, log, &len, groups), "groups", log);
        OptixPipelineLinkOptions link{};
        link.maxTraceDepth = 1;
        len = sizeof log;
        check(optixPipelineCreate(context, &pc, &link, groups, 3, log, &len, &pipeline), "link", log);
        OptixStackSizes stack{};
        for (auto g : groups) {
#if OPTIX_VERSION >= 70700
            check(optixUtilAccumulateStackSizes(g, &stack, pipeline), "stack");
#else
            check(optixUtilAccumulateStackSizes(g, &stack), "stack");
#endif
        }
        unsigned traversal, state, continuation;
        check(optixUtilComputeStackSizes(&stack, 1, 0, 0, &traversal, &state, &continuation), "stack");
        check(optixPipelineSetStackSize(pipeline, traversal, state, continuation, 1), "stack");
        check(optixSbtRecordPackHeader(groups[0], &block.raygen), "raygen");
        check(optixSbtRecordPackHeader(groups[1], &block.miss), "miss");
        check(optixSbtRecordPackHeader(groups[2], &block.hit), "hit");
        input.type = OPTIX_BUILD_INPUT_TYPE_TRIANGLES;
        auto& tri = input.triangleArray;
        tri.vertexBuffers = &vertices;
        tri.vertexFormat = OPTIX_VERTEX_FORMAT_FLOAT3;
        tri.vertexStrideInBytes = sizeof(float3);
        tri.numSbtRecords = 1;
        tri.flags = &flags;
        build.buildFlags = allow_update ? OPTIX_BUILD_FLAG_ALLOW_UPDATE : OPTIX_BUILD_FLAG_PREFER_FAST_BUILD;
        build.operation = OPTIX_BUILD_OPERATION_BUILD;
    }

    size_t build_bytes(unsigned n, unsigned count) const {
        const size_t bytes = align_bytes(3ull*n*sizeof(float3)) + align_bytes(std::max(sizes.tempSizeInBytes, sizes.tempUpdateSizeInBytes));
        // The trace reuses the vertex and build buffers after GAS construction.
        return std::max(bytes, align_bytes(count * candidate_stride(n, count) * sizeof(int)));
    }

    size_t prepare(unsigned n, unsigned count) {
        int current;
        check_cuda(cudaGetDevice(&current));
        if (device != current) {
            reset();
            const char* choice = env("LIDAR_TRACER");
            if (choice && std::strcmp(choice, "software") == 0) {
                device = current;
                return 0;
            }
            const char* mode = env("LIDAR_BVH_MODE");
            allow_update = !mode || std::strcmp(mode, "rebuild") != 0;
            try {
                init();
            } catch (const std::exception& e) {
                reset();
                if (choice && std::strcmp(choice, "optix") == 0) throw;
                std::fprintf(stderr, "%s (LiDAR-RT: software)\n", e.what());
            }
            device = current;
        }
        if (!pipeline) return 0;
        if (input.triangleArray.numVertices != 3*n) {
            last_gas = 0;
            build.operation = OPTIX_BUILD_OPERATION_BUILD;
            input.triangleArray.numVertices = 3*n;
            check(optixAccelComputeMemoryUsage(context, &build, &input, 1, &sizes), "GAS sizing");
        }
        return build_bytes(n, count) + sizeof(LaunchBlock);
    }

    bool trace(LidarParams p, void* scratch, uint64_t epoch) {
        vertices = reinterpret_cast<CUdeviceptr>(scratch);
        const auto temp = vertices + align_bytes(3ull*p.n*sizeof(float3));
        const auto sbt = vertices + build_bytes(p.n, p.count);
        const auto gas = reinterpret_cast<CUdeviceptr>(DevicePool::global().acquire<uint8_t>(
            PoolSlot::LidarRtGas, sizes.outputSizeInBytes));
        // A relocation can change primitive identity even at a constant count.
        const bool update = allow_update && gas == last_gas && p.means == last_means &&
                            epoch == last_epoch && generation == async_readout_generation();
        last_gas = 0;
        block.params.p = p;
        build.operation = update ? OPTIX_BUILD_OPERATION_UPDATE : OPTIX_BUILD_OPERATION_BUILD;
        const size_t bytes = update ? sizes.tempUpdateSizeInBytes : sizes.tempSizeInBytes;
        check(optixAccelBuild(context, nullptr, &build, &input, 1, temp, bytes, gas,
                              sizes.outputSizeInBytes, &block.params.gas, nullptr, 0), update ? "refit" : "build");
        check_cuda(cudaMemcpyAsync(reinterpret_cast<void*>(sbt), &block, sizeof block, cudaMemcpyHostToDevice));
        OptixShaderBindingTable table{};
        table.raygenRecord = sbt + offsetof(LaunchBlock, raygen);
        table.missRecordBase = sbt + offsetof(LaunchBlock, miss);
        table.hitgroupRecordBase = sbt + offsetof(LaunchBlock, hit);
        table.missRecordStrideInBytes = table.hitgroupRecordStrideInBytes = sizeof(Record);
        table.missRecordCount = table.hitgroupRecordCount = 1;
        check(optixLaunch(pipeline, nullptr, sbt + offsetof(LaunchBlock, params), sizeof(LidarLaunch),
                          &table, p.count, 1, 1), "trace");
        last_gas = gas;
        last_means = p.means;
        last_epoch = epoch;
        generation = async_readout_generation();
        return !update;
    }
};

thread_local Pipeline tracer;
}  // namespace

size_t optix_bytes(uint32_t n, uint32_t count) { return tracer.prepare(n, count); }
bool optix_trace(LidarParams p, void* scratch, uint64_t epoch) { return tracer.trace(p, scratch, epoch); }

}  // namespace spirula::lidar
