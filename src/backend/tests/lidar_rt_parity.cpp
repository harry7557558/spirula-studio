// Analytic LiDAR-RT fixtures, including the reference Python scale=2 example.
#include "kernels/loss/LidarRt.cuh"
#include "backend/api/BackendRuntime.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <memory>
#include <stdexcept>
#include <vector>

namespace {
using backend::MemcpyKind;

void check(float v, float want, float tol = 2e-5f) {
    if (!(std::abs(v - want) <= tol)) {
        std::fprintf(stderr, "got %.8g, expected %.8g\n", v, want);
        throw std::runtime_error("LiDAR-RT mismatch");
    }
}

template<uint N>
struct Fixture {
    static constexpr uint capacity = N;
    struct Storage {
        float4 boxes[2*N], rays[1+capacity];
        float m[3*capacity], q[4*capacity], s[3*capacity], o[capacity];
        float gm[3*capacity], gq[4*capacity], gs[3*capacity], go[capacity];
        float radii[capacity], sums[3];
        int order[capacity];
    };
    Storage h{}, out{};
    uint64_t epoch = 0;
    bool rebuilt = false, hardware = false;
    Storage* d = (Storage*)backend::device_malloc(sizeof(Storage));
    ~Fixture() { backend::device_free(d); }

    Fixture() {
        h.rays[0] = {0,0,0,2};
        h.rays[1] = {0,0,1,3};
        h.rays[2] = {1,0,0,4};
        for (uint i = 0; i < capacity; ++i) {
            h.order[i] = (int)i;
            h.m[3*i+2] = 6;
            h.q[4*i] = 1;
            h.s[3*i+2] = -1;
        }
    }

    float run(float weight = 0.5f, uint n = 1, uint count = 1) {
        backend::memcpy_sync(d,&h,sizeof h,MemcpyKind::HostToDevice);
        uint leaves = 1;
        while (leaves*SS_LIDAR_LEAF < n) leaves *= 2;
        LidarParams p{d->m,d->q,d->s,d->o,d->order,d->boxes,d->rays,(uint*)d->radii,
                      d->gm,d->gq,d->gs,d->go,d->sums,n,leaves,count,0,weight,1.f};
        const size_t bytes = lidar_rt_accel_bytes(n, count);
        auto* scratch = bytes ? backend::device_malloc(bytes) : nullptr;
        hardware = bytes != 0;
        rebuilt = lidar_rt_tensor(p, scratch, epoch);
        backend::memcpy_sync(&out,d,sizeof out,MemcpyKind::DeviceToHost);
        if (scratch) backend::device_free(scratch);
        return out.sums[0];
    }
};
}

int main() try {
    using Case = Fixture<320>;
    Case c;
    check(c.run(),0.75f);
    if (!c.rebuilt) throw std::runtime_error("first GAS build missing");
    check(c.out.sums[1],1.5f);
    check(c.out.sums[2],1.f);
    check(c.out.gm[2],-0.125f);
    check(c.out.go[0],-0.375f);
    if (!(c.out.radii[0] > 0)) throw std::runtime_error("missing angular footprint");
    c.h.o[0] = -12.f;
    check(c.run(), 1.5f);
    const bool refit = !c.rebuilt;
    c.h.o[0] = 0;
    check(c.run(), 0.75f);
    ++c.epoch;
    check(c.run(), 0.75f);
    if (!c.rebuilt) throw std::runtime_error("relocation did not rebuild GAS");
    std::printf("tracer=%s refit=%d\n", c.hardware ? "OptiX" : "software", refit);
    check(c.run(-0.5f),0.5f*std::log1p(1.5f));
    check(c.out.gm[2],-0.05f);
    check(c.run(-0.5f,1,2),0.25f*(std::log1p(1.5f)+std::log1p(4.f)));
    check(c.out.sums[1],2.75f);
    check(c.out.sums[2],1.f);
    c.h.m[2] = 0.3f;
    check(c.run(),1.5f);
    check(c.out.sums[2],0);
    check(c.out.go[0],0);
    c.h.m[2] = 6;
    for (uint j = 0; j < Case::capacity; ++j) {
        c.h.o[j] = std::log(0.01f / 0.99f);
    }
    // Exercise partial warps, a full candidate buffer and ordered overflow.
    for (unsigned n : {3u, 33u, 40u, 127u, 256u, 257u, Case::capacity}) {
        for (unsigned i = 0; i < n; ++i) c.h.order[i] = (int)(n-1-i);
        check(c.run(1,n),3.f*std::pow(0.99f,(float)n));
        check(c.out.gm[3*n-1],-0.005f*std::pow(0.99f,(float)n-1),1e-6f);
    }
    c.h.m[0] = 0.31f;
    c.h.m[1] = -0.15f;
    c.h.q[1] = 0.15f;
    c.h.q[2] = -0.1f;
    c.h.q[3] = 0.3f;
    c.h.s[1] = -0.4f;
    c.h.o[0] = 0.1f;
    c.h.o[1] = -0.4f;
    c.h.m[5] = 7;
    c.h.order[0] = 1;
    c.h.order[1] = 0;
    c.run(-0.7f,2);
    auto ref = c.out;
    auto derivative = [&](float& x, float g) {
        const float v = x, eps = 1e-3f;
        x = v + eps;
        float a = c.run(-0.7f,2);
        x = v - eps;
        float b = c.run(-0.7f,2);
        x = v;
        check(g,(a-b)/(2*eps),3e-4f);
    };
    for (int j = 0; j < 6; ++j) derivative(c.h.m[j],ref.gm[j]);
    for (int j = 0; j < 4; ++j) derivative(c.h.q[j],ref.gq[j]);
    for (int j = 0; j < 3; ++j) derivative(c.h.s[j],ref.gs[j]);
    for (int j = 0; j < 2; ++j) derivative(c.h.o[j],ref.go[j]);
    // One disjoint surfel per ray forces divergent sibling jumps within a warp.
    Case fan;
    for (uint i = 0; i < Case::capacity; ++i) {
        const float x = 0.25f * ((int)i - (int)Case::capacity/2);
        const float t = std::sqrt(x*x + 36.f);
        fan.h.m[3*i] = x;
        fan.h.s[3*i] = fan.h.s[3*i+1] = -3.f;
        fan.h.s[3*i+2] = -4.f;
        fan.h.rays[i+1] = {x/t,0,6.f/t,0.25f*t+1};
    }
    check(fan.run(1, Case::capacity, Case::capacity), 1.f);
    check(fan.out.sums[2], (float)Case::capacity);
    for (float g : fan.out.go)
        if (!(g < 0)) throw std::runtime_error("missing divergent ray gradient");
    // A low-opacity stack keeps the last layer visible beyond the cache.
    auto deep = std::make_unique<Fixture<2049>>();
    for (auto& logit : deep->h.o) logit = std::log(0.004f / 0.996f);
    check(deep->run(1, 2049), 3.f*std::pow(0.996f, 2049.f), 3e-5f);
    if (!(deep->out.gm[3*2049-1] < 0)) throw std::runtime_error("truncated ray");
    if (const char* e = backend::last_error()) throw std::runtime_error(e);
    std::puts("LiDAR-RT: scale, misses, 2049 layers and finite differences passed");
    return 0;
} catch (const std::exception& e) {
    std::fprintf(stderr,"%s\n",e.what());
    return 1;
}
