#include "backend/api/Instant.h"
#include "backend/api/InstantImage.h"
#include "engine/EngineInternal.h"
#include "kernels/loss/FusedSSIM.cuh"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <vector>

namespace {
using backend::MemcpyKind;

struct Buffers {
    std::vector<void*> ptrs;
    ~Buffers() { for (auto* p : ptrs) backend::device_free(p); }

    template<class T> T* upload(const std::vector<T>& v) {
        auto* p = static_cast<T*>(backend::device_malloc(v.size() * sizeof(T)));
        ptrs.push_back(p);
        backend::memcpy_sync(p, v.data(), v.size() * sizeof(T), MemcpyKind::HostToDevice);
        return p;
    }
};

std::vector<float> read(const float* p, size_t n) {
    std::vector<float> v(n);
    backend::memcpy_sync(v.data(), p, n * sizeof(float), MemcpyKind::DeviceToHost);
    return v;
}

void compare(const char* label, const std::vector<float>& a, const std::vector<float>& b, float eps) {
    float err = 0.f;
    for (size_t i = 0; i < a.size(); ++i) {
        if (!(std::abs(a[i] - b[i]) <= eps)) {
            std::fprintf(stderr, "%s[%zu] %.9g vs %.9g\n", label, i, a[i], b[i]);
            throw std::runtime_error(label);
        }
        err = std::max(err, std::abs(a[i] - b[i]));
    }
    std::printf("%s max abs %.4g\n", label, err);
}

template<class F> void measure(const char* name, F f) {
    using Clock = std::chrono::steady_clock;
    for (int i = 0; i < 5; ++i) f();
    backend::device_synchronize();
    const auto start = Clock::now();
    for (int i = 0; i < 50; ++i) f();
    backend::device_synchronize();
    std::printf("%s %.3f ms\n", name, std::chrono::duration<double, std::milli>(Clock::now()-start).count()/50);
}

void images(int mask_kind, DensifyLossMapMode mode, bool bench = false, int views = 2) {
    Buffers buf;
    const int B = bench ? 4 : views, H = bench ? 640 : 39, W = bench ? 1108 : 53, n = B*H*W;
    std::vector<float> rgb(n*3);
    std::vector<uint8_t> ref(n*3), mask(n);
    std::vector<uint16_t> half(n*3);
    for (int i = 0; i < n*3; ++i) {
        rgb[i] = i%9 ? (i%43)/31.f : 0.f;
        ref[i] = (i*47)%256;
        half[i] = i%9 ? 0x3000 + i%3072 : 0;
    }
    for (int i = 0; i < n; ++i) mask[i] = mask_kind == 2 ? 0 : (i*7)%4;
    BufferView<4> x(buf.upload(rgb), 4, {B,H,W,3});
    BufferView<4> y = mask_kind ? BufferView<4>(buf.upload(half), 2, {B,H,W,3}) :
                                  BufferView<4>(buf.upload(ref), 1, {B,H,W,3});
    DeviceTensor3D<uint8_t> m;
    if (mask_kind) m = DeviceTensor3D<uint8_t>(buf.upload(mask), B,H,W);
    DeviceTensor3D<float> map;
    if (mode != DensifyLossMapMode::None)
        map = DeviceTensor3D<float>(buf.upload(std::vector<float>(n)), B,H,W);
    std::array<float,(int)LossWeightIndex::length> weights{};
    weights[(int)LossWeightIndex::RgbSupL1] = .7f;
    weights[(int)LossWeightIndex::RgbSupL2] = .1f;
    std::vector<float> v((int)LossIndex::length, 1.f);
    v[(int)LossIndex::RgbPSNR] = 0;
    DeviceVector<float> dv(buf.upload(v), (int64_t)v.size());
    std::vector<bool> needs(13, false);
    needs[0] = true;
    PerPixelGrads grads{};
    auto* grad = buf.upload(std::vector<float>(n*3));
    grads.v_render_rgb = DeviceTensor3D<float3>((float3*)grad, B,H,W);
    auto reference = [&](PerceptualLoss term = PerceptualLoss::SsimBlurTolerant) {
        return compute_multi_scale_per_pixel_losses(1,x,y, {},{},{},{},{},{},{},{},{},{},{},
            m, mask_kind != 0, weights, .2f, (int)term, -1.f,
            dv, needs, B, {}, map, (int)mode, .75f, 0.f, grads, false);
    };
    auto fused = [&] {
        return spirula::instant_rgb_bt(x,y,as_view(m),.7f,.1f,.2f,grad,map.data_ptr(),mode);
    };
    if (bench) {
        measure("RGB + BT reference", reference);
        measure("RGB + BT fused", fused);
        return;
    }
    if (map.data_ptr()) {
        reference();
        const auto expected = read(map.data_ptr(), n);
        reference(PerceptualLoss::InstantSsim3);
        compare("staged detail map", expected, read(map.data_ptr(), n), 2e-6f);
    }
    // Compute the RGB objective and derivative independently. Add the original BT term.
    double loss = 0, mse = 0;
    int count = 0;
    std::vector<float> g(3*n), lm(n);
    for (int i = 0; i < n; ++i) {
        if (mask_kind && !(mask[i]&1)) continue;
        ++count;
        float l1 = 0, l2 = 0;
        for (int j = 3*i; j < 3*i+3; ++j) {
            const auto h = half[j];
            const float target = !mask_kind ? ref[j]*(1.f/255) :
                (h ? std::ldexp(float(1024 + (h&1023)), (h>>10)-25) : 0.f);
            const float d = rgb[j] - target;
            l1 += std::abs(d);
            l2 += d*d;
            g[j] = (.7f*((d>0)-(d<0)) + .2f*d)/3;
        }
        const float pixel = (.7f*l1+.1f*l2)/3;
        loss += pixel;
        mse += std::min(1.f, l2/3);
        if (mode == DensifyLossMapMode::LossFull) lm[i] = pixel;
    }
    for (auto& d : g) d /= std::max(count, 1);
    backend::memcpy_sync(grad, g.data(), g.size()*sizeof(float), MemcpyKind::HostToDevice);
    if (map.data_ptr()) backend::memcpy_sync(map.data_ptr(), lm.data(), n*sizeof(float), MemcpyKind::HostToDevice);
    const auto kind = mode == DensifyLossMapMode::SsimContrastStruct ? SsimLossMapMode::SsimCs :
                      mode == DensifyLossMapMode::SsimStructure ? SsimLossMapMode::SsimStr : SsimLossMapMode::SsimFull;
    pool_begin_phase(PoolPhase::Loss);
    const auto ssim = fused_ssim_inplace(x,y,as_view(m),-.2f,as_view(grads.v_render_rgb),true,
        as_view(map),.2f,(int)kind,-1.f,kSsimBlurTolerance,nullptr);
    g = read(grad, n*3);
    if (map.data_ptr()) {
        lm = read(map.data_ptr(), n);
        for (int i = 0; i < n; ++i) if (mask_kind && mask[i] != 1) lm[i] = 0;
    }
    const float psnr = count ? -10.f*std::log10(std::max(1e-10,mse/count)) : 0.f;
    backend::memset_async(grad, 0xff, n*3*sizeof(float));
    fused();
    const auto b = fused();
    compare("loss", {float(loss/std::max(1,count)), psnr, ssim}, {b.rgb_loss, b.rgb_psnr, b.ssim}, 2e-5f);
    compare("gradient", g, read(grad,n*3), 2e-8f);
    spirula::instant_rgb_bt(x,y,as_view(m),.7f,.1f,.2f,grad,map.data_ptr(),mode,7.f/15,1);
    for (float& v : g) v *= 7.f/15;
    compare("weighted gradient", g, read(grad,n*3), 2e-8f);
    if (map.data_ptr()) compare("map", lm, read(map.data_ptr(), n), 2e-6f);
}

void split_mask_losses() {
    constexpr int H = 19, W = 23, n = H*W;
    Buffers buf;
    std::vector<float> rgb(6*n,.25f);
    std::fill(rgb.begin()+3*n,rgb.end(),.75f);
    std::vector<uint8_t> mask(2*n,1);
    std::fill(mask.begin()+n+7,mask.end(),0);
    auto *x = buf.upload(rgb), *grad = buf.upload(std::vector<float>(6*n));
    auto *m = buf.upload(mask), *y = buf.upload(std::vector<uint8_t>(6*n));
    std::array<float,(int)LossWeightIndex::length> weights{};
    weights[(int)LossWeightIndex::RgbSupL1] = 1.f;
    std::vector<float> v((int)LossIndex::length);
    v[(int)LossIndex::RgbLoss] = 1.f;
    DeviceVector<float> dv(buf.upload(v), (int64_t)v.size());
    std::vector<bool> needs(13, false);
    needs[0] = true;
    auto run = [&](int off, int count, int pass) {
        PerPixelGrads grads{};
        grads.instant_pass = pass;
        grads.v_render_rgb = DeviceTensor3D<float3>(reinterpret_cast<float3*>(grad)+off*n,count,H,W);
        return compute_multi_scale_per_pixel_losses(1,{x+3*n*off,4,{count,H,W,3}},{y+3*n*off,1,{count,H,W,3}},
            {},{},{},{},{},{},{},{},{},{},{},DeviceTensor3D<uint8_t>(m+n*off,count,H,W),true,weights,.2f,
            (int)PerceptualLoss::InstantSsim3,-1.f,dv,needs,count,{},{},0,.75f,0.f,grads,true);
    };
    const auto a = run(0,1,0), b = run(1,1,1);
    auto expected = read(grad,6*n);
    for (float& value : expected) value *= .5f;
    const auto joint = run(0,2,2);
    compare("masked pass gradient",expected,read(grad,6*n),2e-7f);
    compare("masked pass metrics",{.5f,-10.f*std::log10(.3125f),.5f*(a.ssim+b.ssim)},
            {joint.rgb_loss,joint.rgb_psnr,joint.ssim},2e-5f);
    compare("independent pass readouts",{.25f,.75f},{run(0,1,0).rgb_loss,run(1,1,1).rgb_loss},2e-6f);
}

void small_window(bool masked) {
    constexpr int H = 27, W = 31, n = H*W;
    Buffers buf;
    std::vector<float> rgb(n*3), expected(n), gradients(n*3, .001f);
    std::vector<uint8_t> mask(n, 1);
    // Cross a tile boundary and include zero-padded windows at the corner.
    const int center = masked ? 24*W+24 : 0;
    if (masked) mask[center-1] = 0;
    rgb[3*center] = .25f;
    BufferView<4> x(buf.upload(rgb), 4, {1,H,W,3});
    BufferView<4> y(buf.upload(std::vector<uint8_t>(3*n)), 1, {1,H,W,3});
    BufferView<4> m;
    if (masked) m = BufferView<4>(buf.upload(mask), 1, {1,H,W,1});
    auto* map = buf.upload(expected);
    auto* grad = buf.upload(gradients);
    auto objective = [&](double value, bool cs) {
        double sum = 0;
        auto tap = [](int d) { return d ? .307801329123 : .384397341753; };
        for (int i = 0; i < n; ++i) {
            const int dx = i%W-center%W, dy = i/W-center/W;
            if (!mask[i] || std::abs(dx)>1 || std::abs(dy)>1) continue;
            const double cov = masked && dx<=0 ? 1-tap(dx+1)*tap(dy) : 1;
            const double w = tap(dx)*tap(dy)/cov;
            const double var = w*(1-w)*value*value;
            const double structure = .0009/(var+.0009);
            const double score = cs ? structure : structure*.0001/(w*w*value*value+.0001);
            expected[i] = float(.2*(1-score)/3);
            sum += (1-score)/(3*n);
        }
        return sum;
    };
    pool_begin_phase(PoolPhase::Loss);
    AsyncReadout<float> score(1);
    auto run = [&](bool report) {
        return instant_ssim3_inplace(x,y,m,-.2f,{grad,4,{1,H,W,3}},{map,4,{1,H,W,1}},
            .2f,(int)SsimLossMapMode::SsimCs,-1.f,report ? &score : nullptr);
    };
    run(true);
    const auto actual = read(grad,3*n);
    const double eps = 1.e-5;
    const double derivative = (objective(.25+eps,false)-objective(.25-eps,false))/(2*eps);
    compare("3x3 gradient", {float(.001+.2*derivative)}, {actual[3*center]}, 2e-8f);
    if (masked) compare("3x3 masked gradient", {.001f}, {actual[3*(center-1)]}, 0.f);
    objective(.25,true);
    compare("3x3 CS map", expected, read(map,n), 2e-6f);
    compare("3x3 score", {float(1-objective(.25,false))}, {run(true)}, 2e-6f);
}

void compact_grid(bool bench) {
    constexpr int S = 16*16*8*9, B = 15;
    const int n = bench ? 11622 : 9;
    Buffers buf;
    std::vector<uint16_t> values(n*S);
    for (int i=0; i<n*S; ++i) values[i] = (i*37u)%65536;
    std::vector<float2> bounds(n*S/256, float2{-.02f,.03f});
    std::vector<float> image(B*S);
    for (int i=0; i<B*S; ++i) image[i] = .0001f * (i%23 - 12);
    auto* gi = buf.upload(image);
    std::vector<int> ids(B);
    for (int i=0; i<B; ++i) ids[i] = i % n;
    auto* gc = buf.upload(ids);
    struct Grid {
        uint16_t* x;
        float2* bounds;
        uint8_t* a;
        float2* logs;
        int* applied;
    };
    auto make_grid = [&] {
        return Grid{buf.upload(values),buf.upload(bounds),buf.upload(std::vector<uint8_t>(n*S)),
            buf.upload(std::vector<float2>(n*S/256)),buf.upload(std::vector<int>(n))};
    };
    auto deferred = make_grid();
    auto run = [&](Grid& g, int target, bool flush, bool add_image) {
        spirula::instant_grid_compact(g.x,g.bounds,g.a,g.logs,add_image ? gi : nullptr,
            gc,n,B,.04f,10.f,.5f,g.applied,target,flush);
    };
    if (bench) {
        auto& g = deferred;
        measure("compact TV reference", [&] {
            fused_bilagrid_tv_adagrad(nullptr,g.x,g.bounds,nullptr,g.a,g.logs,gi,gc,n,B,9,
                8,16,16,.04f,10.f,.5f,true,8,true,nullptr);
        });
        measure("compact TV snapshot", [&] { run(g,1,true,true); });
        int cycle = 0;
        measure("compact TV replay", [&] {
            if (cycle) run(g,cycle,false,false);
            ++cycle;
            run(g,cycle,cycle==8,true);
            if (cycle==8) cycle=0;
        });
        return;
    }
    auto immediate = make_grid();
    for (int step=1; step<=8; ++step) {
        for (int i=0; i<B; ++i) ids[i] = (i%3+step)%n;
        backend::memcpy_sync(gc,ids.data(),B*sizeof(int),MemcpyKind::HostToDevice);
        if (step>1) run(deferred,step-1,false,false);
        run(deferred,step,step==8,true);
        run(immediate,1,true,true);
    }
    auto same = [](const void* a,const void* b,size_t bytes) {
        std::vector<unsigned char> x(bytes),y(bytes);
        backend::memcpy_sync(x.data(),a,bytes,MemcpyKind::DeviceToHost);
        backend::memcpy_sync(y.data(),b,bytes,MemcpyKind::DeviceToHost);
        if (x!=y) throw std::runtime_error("compact grid replay mismatch");
    };
    same(immediate.x,deferred.x,n*S*sizeof(uint16_t));
    same(immediate.bounds,deferred.bounds,n*S/256*sizeof(float2));
    same(immediate.a,deferred.a,n*S);
    same(immediate.logs,deferred.logs,n*S/256*sizeof(float2));
    auto state = read(reinterpret_cast<float*>(deferred.logs),n*S/128);
    if (!(*std::min_element(state.begin(),state.end())>0.f))
        throw std::runtime_error("missing grid history");
    std::puts("Compact grid replay matches per-step updates");

    // With TV off, the reference has no cross-block neighbour reads.
    auto gold = make_grid(), test = make_grid();
    fused_bilagrid_tv_adagrad(nullptr,gold.x,gold.bounds,nullptr,gold.a,gold.logs,gi,gc,n,B,9,
        8,16,16,.04f,0.f,.5f,true,8,true,nullptr);
    spirula::instant_grid_compact(test.x,test.bounds,test.a,test.logs,gi,gc,n,B,.04f,0.f,.5f,
        test.applied,1,true);
    same(gold.x,test.x,n*S*sizeof(uint16_t));
    same(gold.bounds,test.bounds,n*S/256*sizeof(float2));
    same(gold.a,test.a,n*S);
    same(gold.logs,test.logs,n*S/256*sizeof(float2));
    std::puts("Compact grid image update matches reference");
}

void grid(bool bench) {
    constexpr int C = 9, S = 16*16*8*C, B = 15;
    const int N = bench ? 11622 : 5;
    Buffers buf;
    std::vector<float> x(N*S), a(N*S,.001f), image(B*S);
    std::vector<int> ids(B);
    for (int i = 0; i < B; ++i) ids[i] = i % (N-1);
    for (int i = 0; i < (N-1)*S; ++i) x[i] = .002f * (i%61 - 29);
    for (int i = 0; i < B*S; ++i) image[i] = .005f * (i%23 - 12);
    auto* gx = buf.upload(x);
    auto* ga = buf.upload(a);
    auto* gi = buf.upload(image);
    auto* gc = buf.upload(ids);
    auto fused = [&] { spirula::instant_grid_step(gx, ga, gi, gc, N, B, .04f, 10.f, .5f); };
    if (bench) {
        measure("TV + AdaGrad reference", [&] {
            fused_bilagrid_tv_adagrad(gx,nullptr,nullptr,ga,nullptr,nullptr,gi,gc,N,B,C,
                8,16,16,.04f,10.f,.5f,false,32,false,nullptr);
        });
        measure("TV + AdaGrad snapshot", fused);
        measure("TV x8", [&] {
            spirula::instant_grid_step(gx, ga, nullptr, nullptr, N, 0, .04f, 10.f, .5f, nullptr, 8, true);
        });
        return;
    }
    auto out = x;
    auto* applied = buf.upload(std::vector<int>(N));
    int target = 0;
    for (int step = 0; step < 13; ++step) {
        for (int i = 0; i < B; ++i) ids[i] = step%3 == 0 ? (3*i)%4 : (i/2)%2;
        backend::memcpy_sync(gc, ids.data(), B*sizeof(int), MemcpyKind::HostToDevice);
        if (target) {
            spirula::instant_grid_step(gx, ga, nullptr, gc, N, B, .04f, 10.f, 1.f, applied, target, false);
            for (int id : ids) {
                const auto* expected = x.data() + id*S;
                const auto actual = read(gx+id*S,S);
                for (int i = 0; i < S; ++i)
                    if (!(std::abs(actual[i]-expected[i]) < 2e-7f)) throw std::runtime_error("stale grid at forward");
            }
        }
        ++target;
        spirula::instant_grid_step(gx, ga, gi, gc, N, B, .04f, 10.f, .5f, applied, target, target == 8);
        if (target == 8) target = 0;
        for (int i = 0; i < N*S; ++i) {
            float g = 0;
            for (int b = 0; b < B; ++b)
                if (ids[b] == i/S) g += .5f * image[b*S+i%S];
            for (int stride : {C,16*C,256*C}) {
                const int width = stride == 256*C ? 8 : 16;
                const int pos = i/stride % width;
                const float w = 10.f / (6*N) / (2048/width*(width-1));
                if (pos) g += w * (x[i] - x[i-stride]);
                if (pos+1 < width) g += w * (x[i] - x[i+stride]);
            }
            a[i] += g*g;
            out[i] = x[i] - .04f*g/(std::sqrt(a[i])+1e-15f);
        }
        x.swap(out);
    }
    spirula::instant_grid_step(gx, ga, nullptr, nullptr, N, 0, .04f, 10.f, 1.f, applied, target, true);
    compare("grid", x, read(gx,N*S), 2e-7f);
    compare("accum", a, read(ga,N*S), 1e-7f);
}
}

int main(int argc, char**) {
    using M = DensifyLossMapMode;
    split_mask_losses();
    images(0, M::None);
    images(0, M::None, false, 8);
    images(0, M::LossFull);
    images(1, M::LossFull);
    images(1, M::SsimContrastStruct);
    images(2, M::SsimStructure);
    small_window(false);
    small_window(true);
    grid(false);
    compact_grid(false);
    if (argc > 1) {
        images(0, M::None, true);
        images(1, M::None, true);
        grid(true);
        compact_grid(true);
    }
}
