#include "CameraPrune.h"
#include "tensors.h"
#include "backend/api/Instant.h"
#include "core/Env.h"
#include "training/execution.h"
#include "training/refinement.h"
#include "training/knn.h"
#include "training/storage/storage.h"
#include "training/densification/densification_kernels.h"
#include "rasterizer/buffers.h"
#include "rasterizer/kernels.h"
#include "rasterizer/pairs.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "InstantPruning.h"

namespace instantgs {
void convertPixels(float*, void*, int, int, int, bool);
}

namespace {
template<class T> void put(T* dst, T value) {
    SS_IGS_CUDA(cudaMemcpy(dst, &value, sizeof(T), cudaMemcpyHostToDevice));
}
float get(const float* src) {
    float v;
    SS_IGS_CUDA(cudaMemcpy(&v, src, sizeof(v), cudaMemcpyDeviceToHost));
    return v;
}
void check(const char* name, float actual, double expected) {
    if (!std::isfinite(actual) || std::abs(actual-expected) > 2e-4)
        throw std::runtime_error(std::string(name)+" expected "+std::to_string(expected)+
                                 " got "+std::to_string(actual));
}

void checkDenseRaySegments() {
    using namespace CudaRasterizer;
    // Two partial tiles request eight boundaries in five slots. Both end on a hit.
    constexpr int w=9, h=5, b=2, n=2049, pixels=b*w*h;
    auto geometry = igs::zeros({(int64_t)required<GeometryState>(b*n)},{igs::kByte});
    auto image = igs::zeros({(int64_t)requiredImageStateBytes(b,h,w)},{igs::kByte});
    auto pc = reinterpret_cast<uintptr_t>(geometry.data_ptr());
    auto ic = reinterpret_cast<uintptr_t>(image.data_ptr());
    auto geom = GeometryState::fromChunk(pc,b*n);
    auto img = ImageState::fromChunk(ic,contributorWords(b,w,h),b,false);
    auto ids = igs::zeros({b*n},{igs::kInt});
    BinningState bin{};
    bin.point_list = ids.data_ptr<unsigned>();
    auto xyz = igs::zeros({n,3},{});
    auto opacity = igs::zeros({n},{});
    auto origin = igs::zeros({b,3},{});
    auto bg = igs::tensor(std::vector<float>{.1f,.2f,.3f},{});
    auto incoming = igs::zeros({pixels,3},{});
    auto packed = igs::zeros({b,3,2*w*((h+1)/2)},{igs::kHalf});
    for (int v=0; v<b; ++v) {
        put(img.ranges+v,make_uint2(v*n,(v+1)*n));
        put(incoming.data_ptr<float3>()+v*w*h+4*w+3,float3{.25f,.125f,-.5f});
        // The tenth hit crosses the global cutoff in segment two, but neither segment stops alone.
        put(incoming.data_ptr<float3>()+v*w*h+7,float3{.5f,-.25f,.125f});
        for (int j=0; j<16; ++j) {
            const int k = (j < 8 ? 10 : 530) + j%8;
            const int id = v*n+k;
            put(xyz.data_ptr<float>()+3*k+2,3.f+j);
            put(geom.means2D_conic_opacity+id,Mean2DConicOpacity{make_float2(7.f,0.f),
                __floats2half2_rn(-20.f,0),__floats2half2_rn(-20.f,.625f)});
            put(geom.rgb_opacity+id,RGBOpacity{__floats2half2_rn(.25f,.75f),__floats2half2_rn(.5f,0)});
        }
        for (int k=0; k<n; k+=256) {
            const int id = v*n+k;
            put(xyz.data_ptr<float>()+3*k+2,2.f+k/1024.f);
            put(geom.means2D_conic_opacity+id,Mean2DConicOpacity{make_float2(2.f,3.f),
                __floats2half2_rn(-.5f,0),__floats2half2_rn(-.5f,.125f)});
            put(geom.rgb_opacity+id,RGBOpacity{__floats2half2_rn(.5f,.125f),__floats2half2_rn(.25f,0)});
        }
    }
    std::vector<unsigned> order(b*n);
    for (int i=0; i<b*n; ++i) order[i]=i;
    SS_IGS_CUDA(cudaMemcpy(bin.point_list,order.data(),ids.nbytes(),cudaMemcpyHostToDevice));
    instantgs::convertPixels(incoming.data_ptr<float>(),packed.data_ptr(),h,w,b,true);
    Rasterizer::Cameras cams{};
    cams.B = b;
    cams.campos = origin.data_ptr<float>();
    Rasterizer::GaussianInputs scene{};
    scene.P = n;
    scene.means3D = xyz.data_ptr<float>();
    scene.opacities = opacity.data_ptr<float>();
    auto run = [&](GeometryState storage) {
        auto channels = igs::zeros({7*pixels},{});
        auto grads = igs::zeros({(10*b+4)*n},{});
        float* p = channels.data_ptr<float>();
        float* g = grads.data_ptr<float>();
        RayChannels rays{p,p+pixels,p+2*pixels,p+3*pixels,reinterpret_cast<float3*>(g+(10*b+1)*n)};
        rays.rgb = reinterpret_cast<float3*>(p+4*pixels);
        Rasterizer::ImageSettings settings{w,h,bg.data_ptr<float>(),&rays};
        launch_graph::List list;
        recordFusedForward(cams,scene,settings,storage,bin,img,{},list);
        SS_IGS_CUDA(list.launchDirect(nullptr));
        for (int v=0; v<b; ++v) {
            const int i = v*w*h+4*w+3;
            unsigned hit = 0;
            const int pair = (v*((h+1)/2)*w+7)*2;
            SS_IGS_CUDA(cudaMemcpy(&hit,img.n_contrib+2*pair,sizeof(hit),cudaMemcpyDeviceToHost));
            if (hit != 532) throw std::runtime_error("wrong cutoff contributor");
            put(rays.v_depth+v*w*h+7,.25f);
            put(rays.v_depth+i,.7f);
            put(rays.v_transmission+i,-.3f);
        }
        recordFusedBackward(cams,scene,settings,storage,bin,img,packed.data_ptr<uint32_t>(),
                            g,g+8*b*n,g+10*b*n,nullptr,0,list);
        SS_IGS_CUDA(list.launchDirect(nullptr));
        std::vector<float> out((grads.nbytes()+channels.nbytes())/sizeof(float));
        SS_IGS_CUDA(cudaMemcpy(out.data(),g,grads.nbytes(),cudaMemcpyDeviceToHost));
        SS_IGS_CUDA(cudaMemcpy(out.data()+grads.numel(),p,channels.nbytes(),cudaMemcpyDeviceToHost));
        return out;
    };
    auto serial = geom;
    serial.point_offsets = nullptr;
    const auto expected = run(serial), actual = run(geom);
    unsigned boundaries = 0;
    SS_IGS_CUDA(cudaMemcpy(&boundaries,&bucketStatusTail(img.bucket_scan_status,b)->render_work_counter,
                           sizeof(boundaries),cudaMemcpyDeviceToHost));
    if (boundaries != 8 || expected[8*(b*n-1)+5] == 0.f)
        throw std::runtime_error("dense ray segment coverage");
    for (size_t i=0; i<actual.size(); ++i) check("dense ray output or gradient",actual[i],expected[i]);
}

void checkCameraPruning() {
    const float cams[] = {0,0,0, 2,0,0, 3,0,0, 3,0,0};
    std::vector<float> points(3*256, 1.f);
    std::vector<float> d2(256, .0001f);
    d2[0] = d2[1] = .01f;
    points[0] = points[1] = points[2] = .1f;
    auto dist = igs::tensor(d2,{});
    auto logits = igs::zeros({256},{});
    instantgs::suppressIsolatedSeeds(cams,4,points.data(),256,1.f,dist.data_ptr<float>(),logits.data_ptr<float>());
    check("near isolated seed",get(logits.data_ptr<float>()),-16.);
    check("far isolated seed",get(logits.data_ptr<float>()+1),0.);
    check("ordinary seed",get(logits.data_ptr<float>()+2),0.);
    auto tree = instantgs::cameraTree(cams,4,points.data(),256,1.f);
    if (instantgs::cameraTree(cams,4,points.data(),12,1.f).defined())
        throw std::runtime_error("insufficient seeds must disable camera pruning");
    std::vector<float> x(3*32, 0.f);
    for (int i=0; i<32; ++i) x[3*i] = i == 0 ? .079f : i == 1 ? 3.05f : .081f;
    auto xyz = igs::tensor(x,{});
    auto mask = instantgs::cameraPruneMask(tree, xyz.data_ptr<float>(), 32);
    bool removed[32];
    SS_IGS_CUDA(cudaMemcpy(removed, mask.data_ptr(), sizeof(removed), cudaMemcpyDeviceToHost));
    for (int i=0; i<32; ++i)
        if (removed[i] != (i < 2)) throw std::runtime_error("incorrect camera clearance");
    if (instantgs::cameraPruneMask(tree, xyz.data_ptr<float>(), 8).defined())
        throw std::runtime_error("large clearance intersection must disable pruning");
}

void checkAdamReset() {
    instantgs::MainAdamSteps adam;
    adam.beta1 = .6;
    adam.beta2 = .9985;
    std::vector<double> lr(2002, 1.);
    lr.back() = .25;
    adam.bindLearningRates(lr,.5,.125,.75,lr,lr);
    auto global = adam.ratesAt(2001,0);
    auto fresh = adam.ratesAt(2001,2000);
    check("global learning rate",global.step_sizes[ADAM::kXyz],.25);
    check("reset position",fresh.step_sizes[ADAM::kXyz],.25/.4);
    check("reset color",fresh.step_sizes[ADAM::kDc],.5/.4);
    check("reset SH",fresh.sh_step,.125/.4);
    check("reset variance",fresh.inv_bias_correction2_sqrt,1./std::sqrt(.0015));
    check("raw scale rate",fresh.scale_lr,.25);
    const spirula::InstantSchedule plan("instantgs", 100000);
    for (bool enabled : {false,true}) {
        instantgs::Refinement sparse(plan,enabled,false);
        auto first = sparse.rates(adam,plan,2001,2000);
        check("sparse reset position",first.step_sizes[ADAM::kXyz],.25/.4);
        check("sparse reset variance",first.inv_bias_correction2_sqrt,1./std::sqrt(.0015));
    }
}

void checkRefinement() {
    const spirula::InstantSchedule plan("instantgs",100000);
    instantgs::Refinement sparse(plan,true,false), full(plan,true,true);
    if (!sparse.sample(16) || !sparse.sample(32) || !sparse.sample(48) ||
        !full.sample(16) || !full.sample(17))
        throw std::runtime_error("incorrect early error map cadence");
    for (int i=1; i<=40750; ++i) {
        sparse.advance(plan,i,990,1000);
        if (i==1 && sparse.strength() != 0.) throw std::runtime_error("abrupt refinement change");
    }
    sparse.advance(plan,40751,100,1000);
    if (!sparse.sample(40752)) throw std::runtime_error("lost refinement after prune");
    check("pressure blend",sparse.dcEpsilon(1.f),std::pow(.1,.5));
    instantgs::Refinement timed(plan,true,false);
    for (int i=1; i<=75000; ++i) timed.advance(plan,i,100,1000);
    check("refine underfilled cloud",timed.dcEpsilon(1.f),.1);
    instantgs::MainAdamSteps adam;
    adam.beta1=.6;
    adam.beta2=.9985;
    std::vector<double> lr(100001,1.);
    adam.bindLearningRates(lr,1.,1.,1.,lr,lr);
    auto rates=timed.rates(adam,plan,100000,65000);
    check("final position",rates.step_sizes[ADAM::kXyz],1.);
    check("final opacity",rates.opacity_lr,1.);
    check("final scale",rates.step_sizes[ADAM::kScale],1.);
    check("final DC",rates.step_sizes[ADAM::kDc],1.);
    const spirula::InstantRefine cfg;
    check("split opacity warmup",instantgs::splitOpacity(cfg.split_opacity,7500),.525);
    check("split opacity final",instantgs::splitOpacity(cfg.split_opacity,30000),.55);
    const spirula::InstantSchedule short_run("instantgs",1000);
    instantgs::Refinement fast(short_run,true,true);
    if (fast.sample(400)) throw std::runtime_error("unexpected short-run error map");
    check("short-run opacity",fast.rates(adam,short_run,1000,0).opacity_lr,1.);
}

void checkSupportedSplit() {
    auto input = igs::zeros({3,kDensificationStatsWords},{igs::kInt});
    auto* stats = input.data_ptr<DensificationStats>();
    for (unsigned i=0; i<3; ++i) put(stats+i, DensificationStats{1.f,1.f,3,1,i,0,0});
    auto scale = igs::zeros({9},{});
    auto mask = igs::zeros({3},{igs::kBool});
    for (unsigned minimum : {0u,2u}) {
        DENSIFICATION::selectLongAxisParents({3,stats,.01f,mask.data_ptr<bool>(),nullptr,0.f,0.f,
            {.8f,25.f,1.e-8f},scale.data_ptr<float>(),-1.f,minimum},nullptr);
        bool selected[3];
        SS_IGS_CUDA(cudaMemcpy(selected,mask.data_ptr(),sizeof(selected),cudaMemcpyDeviceToHost));
        for (unsigned i=0; i<3; ++i)
            if (selected[i] != (i >= minimum)) throw std::runtime_error("incorrect split support");
    }
}

void checkLongAxisChildren() {
    auto indices = igs::zeros({2},{igs::kLong});
    auto* count = reinterpret_cast<long long*>(indices.data_ptr());
    put(count,1LL);
    auto xyz = igs::zeros({2,3},{});
    auto scales = igs::zeros({2,3},{});
    auto q = igs::zeros({2,4},{});
    auto dc = igs::zeros({2,3},{});
    auto logits = igs::zeros({2},{});
    put(q.data_ptr<float>(),1.f);
    put(scales.data_ptr<float>(),std::log(2.f));
    DENSIFICATION::longAxisSplit(count,2,count+1,1,.5f,.55f,.5f,.85f,xyz.data_ptr<float>(),
        scales.data_ptr<float>(),q.data_ptr<float>(),dc.data_ptr<float>(),logits.data_ptr<float>(),
        {},nullptr,0,nullptr);
    for (int i=0; i<2; ++i) {
        check("child offset",get(xyz.data_ptr<float>()+3*i),i ? -1. : 1.);
        check("child long axis",std::exp(get(scales.data_ptr<float>()+3*i)),1.);
        for (int k : {1,2}) check("child cross axis",std::exp(get(scales.data_ptr<float>()+3*i+k)),.85);
        check("child alpha",1./(1.+std::exp(-get(logits.data_ptr<float>()+i))),.275);
    }
}

void checkRecycledProbes() {
    // Row 0 splits, row 1 retires. The previous Morton order permuted their slots.
    for (bool matched : {false,true}) {
        auto indices = igs::zeros({4},{igs::kLong});
        auto* count = indices.data_ptr<long long>();
        put(count,1LL);
        put(count+2,1LL);
        put(count+3,matched ? 1LL : 0LL);
        auto slots = igs::zeros({4},{igs::kInt});
        int order[] = {2,0,1,-1};
        SS_IGS_CUDA(cudaMemcpy(slots.data_ptr(),order,sizeof(order),cudaMemcpyHostToDevice));
        auto planes = igs::zeros({2,4,kProbeCells},{igs::kInt});
        SS_IGS_CUDA(cudaMemset(planes.data_ptr(),0xff,planes.nbytes()));
        auto* first = planes.data_ptr<unsigned>();
        DensifyProbeArgs probes{{first,first+4*kProbeCells},{kProbeCells,kProbeCells},2,count+2,count+3};
        auto xyz = igs::zeros({4,3},{});
        auto scales = igs::zeros({4,3},{});
        auto q = igs::zeros({4,4},{});
        auto dc = igs::zeros({4,3},{});
        auto logits = igs::zeros({4},{});
        put(q.data_ptr<float>(),1.f);
        DENSIFICATION::longAxisSplit(count,4,count+1,3,.5f,.55f,.5f,.85f,xyz.data_ptr<float>(),
            scales.data_ptr<float>(),q.data_ptr<float>(),dc.data_ptr<float>(),logits.data_ptr<float>(),
            probes,slots.data_ptr<int>(),matched ? 4 : 3,nullptr);
        SS_IGS_CUDA(cudaMemcpy(order,slots.data_ptr(),sizeof(order),cudaMemcpyDeviceToHost));
        if (order[3] != (matched ? 0 : 3)) throw std::runtime_error("incorrect child probe slot");
        unsigned values[8*kProbeCells];
        SS_IGS_CUDA(cudaMemcpy(values,first,sizeof(values),cudaMemcpyDeviceToHost));
        for (int i=0; i<8*kProbeCells; ++i) {
            const int slot = i/kProbeCells%4;
            const bool reset = slot == 2 || (matched && slot == 0);
            if (values[i] != (reset ? 0u : ~0u)) throw std::runtime_error("incorrect probe reset");
        }
    }
}

void checkDetailSplit() {
    constexpr int n = 4;
    auto input = igs::zeros({n,kDensificationStatsWords},{igs::kInt});
    auto* stats = input.data_ptr<DensificationStats>();
    put(stats,   DensificationStats{1280.f,1280.f,1280,1,2,0,0});
    put(stats+1, DensificationStats{1280.f,1280.f,1280,1,1,8191,0});
    put(stats+2, DensificationStats{1280.f,1280.f,1280,1,2,4096,0});
    put(stats+3, DensificationStats{1280.f,1280.f,1280,1,2,8191,0});
    auto scales = igs::zeros({n,3},{});
    auto mask = igs::zeros({n},{igs::kBool});
    // Disable the oversized shortcut and the separate minimum-support gate.
    constexpr float scores[n] = {1.f,1.f,2.f,3.f};
    for (float threshold : {.99f,1.01f,1.99f,2.01f,2.99f,3.01f}) {
        DENSIFICATION::selectLongAxisParents({n,stats,threshold,mask.data_ptr<bool>(),nullptr,0.f,0.f,
            {1.f,0.f,1.e-8f},scales.data_ptr<float>(),1.f,0},nullptr);
        bool selected[n];
        SS_IGS_CUDA(cudaMemcpy(selected,mask.data_ptr(),sizeof(selected),cudaMemcpyDeviceToHost));
        for (int k=0; k<n; ++k)
            if (selected[k] != (scores[k] >= threshold))
                throw std::runtime_error("incorrect detail split score");
    }
}

void checkIndependentDetail() {
    using instantgs::Refinement;
    check("dead threshold backoff", Refinement::nextWeight(.05f,.005f,.05f,80,1000,.02f),.025);
    check("dead threshold recovery", Refinement::nextWeight(.025f,.005f,.05f,10,1000,.02f),.0275);
    check("dead threshold floor", Refinement::nextWeight(.006f,.005f,.05f,900,1000,.02f),.005);
    constexpr int n = 9;
    auto input = igs::zeros({n,kDensificationStatsWords},{igs::kInt});
    auto scales = igs::zeros({n,3},{});
    auto mask = igs::zeros({n},{igs::kBool});
    auto* stats = input.data_ptr<DensificationStats>();
    DensificationStats s{};
    s.detail_hits = 2;
    s.detail = 3500;
    put(stats,s);
    s.detail_hits = 1;
    put(stats+1,s);
    s.detail = 8191;
    put(stats+2,s);
    s = {};
    s.supported_steps = 2;
    s.screen_sigma = .05f;
    put(stats+4,s);
    put(stats+5,s);
    put(scales.data_ptr<float>()+12,2.f);
    DENSIFICATION::selectLongAxisParents({n,stats,.001f,mask.data_ptr<bool>(),nullptr,0.f,0.f,
        {1.f,0.f,1.e-8f},scales.data_ptr<float>(),3.f,2},nullptr);
    bool selected[n];
    SS_IGS_CUDA(cudaMemcpy(selected,mask.data_ptr(),sizeof(selected),cudaMemcpyDeviceToHost));
    for (int i=0;i<n;++i)
        if (selected[i] != (i==0 || i==4)) throw std::runtime_error("detail or local size split");
}

void checkSplitBudget() {
    constexpr int n = 8;
    auto stats = igs::zeros({n,kDensificationStatsWords},{igs::kInt});
    auto freq = igs::zeros({n,kFreqStatsWords},{igs::kInt});
    auto masks = igs::zeros({3,n},{igs::kBool});
    auto workspace = igs::empty({DENSIFICATION::optimizerPruneWorkspaceWords(n)},{igs::kInt});
    auto* rows = stats.data_ptr<DensificationStats>();
    auto* grids = freq.data_ptr<FreqStats>();
    for (int i=0; i<n; ++i) {
        put(rows+i,DensificationStats{0,float(i+1),1,1,2,0,0});
        FreqStats grid{};
        grid.split_k[0] = i == 6 ? 9 : 2;
        put(grids+i,grid);
    }
    for (bool structure : {false,true}) {
        for (int budget : {0,2,16}) {
            if (!structure && budget > n) continue;
            auto* splits = masks.data_ptr<bool>();
            auto* clones = splits+n;
            SS_IGS_CUDA(cudaMemset(splits,0,3*n));
            SS_IGS_CUDA(cudaMemset(splits,1,7));
            if (structure) {
                put(splits+4,false);
                put(clones+4,true);
            }
            DENSIFICATION::limitSplitParents(n,budget,rows,structure ? grids : nullptr,structure ? clones : nullptr,
                splits,clones+n,workspace.data_ptr<unsigned int>(),nullptr);
            bool result[2*n];
            SS_IGS_CUDA(cudaMemcpy(result,splits,sizeof(result),cudaMemcpyDeviceToHost));
            for (int i=0; i<2*n; ++i) {
                const bool expected = structure ? (budget == 16 && (i == n+4 || i == 5))
                                                : (budget == 2 && (i == 5 || i == 6));
                if (result[i] != expected) throw std::runtime_error("wrong split budget or priority");
            }
        }
    }
}

void checkDetailAccumulation(const ForwardContext& ctx, int pixels, int hit) {
    constexpr int n = 2;
    auto map = igs::tensor(std::vector<float>(pixels,.01f),{});
    put(map.data_ptr<float>()+hit,1.f);
    auto scratch = igs::zeros({n+1,2},{});
    auto input = igs::zeros({n,kDensificationStatsWords},{igs::kInt});
    auto* stats = input.data_ptr<DensificationStats>();
    for (int k=0; k<n; ++k) put(stats+k,DensificationStats{2.f,3.f,47,1,2,0,60000});
    float2 sums[n+1];
    const auto accumulate = [&](DensificationStats* rows) {
        accumulateDetail(ctx,map.data_ptr<float>(),scratch.data_ptr<float2>(),stats);
        SS_IGS_CUDA(cudaMemcpy(sums,scratch.data_ptr(),sizeof(sums),cudaMemcpyDeviceToHost));
        SS_IGS_CUDA(cudaMemcpy(rows,stats,input.nbytes(),cudaMemcpyDeviceToHost));
    };
    DensificationStats first[n], empty[n];
    accumulate(first);
    check("detail error sum",sums[n].x,1.+.01*(pixels-1));
    check("detail pixel count",sums[n].y,pixels);
    for (int k=0; k<n; ++k) {
        const double weight = k == 0 ? .25 : .75*.5;
        check("detail weighted error",sums[k].x,weight);
        check("detail visibility weight",sums[k].y,weight);
        if (!first[k].detail) throw std::runtime_error("missing visible detail");
    }
    SS_IGS_CUDA(cudaMemset(map.data_ptr(),0,map.nbytes()));
    accumulate(empty);
    for (auto sum : sums) {
        check("empty detail sum",sum.x,0.);
        check("empty detail weight",sum.y,0.);
    }
    if (std::memcmp(first,empty,sizeof(first)))
        throw std::runtime_error("empty loss map changed density statistics");
}

void checkRgb(spirula::InstantCore& core) {
    constexpr int w = 33, h = 35, count = w*h*3*2;
    float views[32]{}, intrinsics[] = {10,10,8,8,10,10,8,8};
    core.cameras(2,w,h,views,intrinsics);
    auto gt = igs::zeros({count},{igs::kByte});
    auto grad = igs::zeros({count},{});
    std::vector<float> values(count);
    for (int j=0; j<count; ++j) values[j] = (j%7+1)*.0625f;
    auto pixels = igs::tensor(values,{});
    float metrics[3];
    core.rgb_loss(pixels.data_ptr(),4,gt.data_ptr<uint8_t>(),grad.data_ptr<float>(),.6f,.4f,0.f,metrics);
    double l1=0, l2=0;
    for (float v : values) { l1 += v; l2 += v*v; }
    check("L1",metrics[0],l1/count);
    check("L2",metrics[1],l2/count);
    for (int j : {0,3*28,3*33*16+1,count-1})
        check("RGB gradient",get(grad.data_ptr<float>()+j)*count,.6+.8*values[j]);
    auto half = igs::zeros({count},{igs::kHalf});
    core.rgb_loss(half.data_ptr(),2,gt.data_ptr<uint8_t>(),grad.data_ptr<float>(),0,0,1,metrics);
    check("identity SSIM",metrics[2],1);
    check("identity gradient",get(grad.data_ptr<float>()+count-1),0);
    constexpr int k = count-1;
    put(pixels.data_ptr<float>()+k, .25f);
    SS_IGS_CUDA(cudaMemset(pixels.data_ptr(),0,k*sizeof(float)));
    const auto objective = [&](double x) {
        double loss = 0;
        for (double a : {.384397341753,.307801329123})
            for (double b : {.384397341753,.307801329123}) {
                double mu = a*b*x, var = a*b*x*x-mu*mu;
                loss += 1 - .0001*.0009/((mu*mu+.0001)*(var+.0009));
            }
        return loss;
    };
    core.rgb_loss(pixels.data_ptr(),4,gt.data_ptr<uint8_t>(),grad.data_ptr<float>(),0,0,1,metrics);
    check("corner SSIM",metrics[2],1-objective(.25)/count);
    check("corner gradient",get(grad.data_ptr<float>()+k)*count,
          (objective(.25001)-objective(.24999))/.00002);
}

void checkFrequencyPruning() {
    constexpr int n = 4;
    auto stats = igs::zeros({n,kDensificationStatsWords}, {igs::kInt});
    auto freq = igs::zeros({n,kFreqStatsWords}, {igs::kInt});
    auto scales = igs::zeros({n,3}, {});
    auto masks = igs::zeros({n,3}, {igs::kBool});
    auto* density = reinterpret_cast<DensificationStats*>(stats.data_ptr());
    auto* samples = reinterpret_cast<FreqStats*>(freq.data_ptr());
    for (int i = 0; i < n; ++i) {
        put(density+i, DensificationStats{0,0,0,unsigned(i != 0),0,0,0});
        FreqStats observation{};
        observation.accum_view_count = observation.eta_low_count = i;
        put(samples+i, observation);
    }
    bool* out = masks.data_ptr<bool>();
    for (int minimum : {1,3}) {
        DENSIFICATION::structureDensifySelect({n, density, samples, scales.data_ptr<float>(),
            .01f, .8f, .8f, .01f, .01f, .1f, .5f, minimum, out, out+n, out+2*n}, nullptr);
        bool removed[n];
        SS_IGS_CUDA(cudaMemcpy(removed, out+2*n, sizeof(removed), cudaMemcpyDeviceToHost));
        for (int i = 0; i < n; ++i)
            if (removed[i] != (i == 0 || i >= minimum))
                throw std::runtime_error("incorrect frequency pruning with sparse observations");
    }
    for (int i = 0; i < n; ++i) {
        DensificationStats row{0,0,2,1,2,8191,999};
        row.detail_hits = 2;
        put(density+i, row);
        FreqStats observation{};
        observation.accum_view_count = 4;
        observation.eta_low_count = i == 0 ? 0 : 4;
        put(samples+i, observation);
    }
    DENSIFICATION::structureDensifySelect({n, density, samples, scales.data_ptr<float>(),
        .01f, .8f, .8f, .01f, .01f, .1f, .5f, 3, out, out+n, out+2*n}, nullptr);
    bool result[3*n];
    SS_IGS_CUDA(cudaMemcpy(result, out, sizeof(result), cudaMemcpyDeviceToHost));
    for (int i = 0; i < n; ++i)
        if (result[i] || result[n+i] != (i == 0) || result[2*n+i] != (i != 0))
            throw std::runtime_error("detail votes bypassed pruning or lost a valid split");
}

void checkLongSchedule() {
    auto src = igs::zeros({2, kDensificationStatsWords}, {igs::kInt});
    auto dst = igs::zeros({2, kDensificationStatsWords}, {igs::kInt});
    auto indices = igs::tensor(std::vector<int64_t>{1, ~int64_t(0)}, {igs::kLong});
    put(reinterpret_cast<DensificationStats*>(src.data_ptr()) + 1,
        DensificationStats{2.f, 3.f, 47, 1, 3, 8191, 60000});
    STORAGE::GatherArgs args;
    args.waves.emplace_back().copies.push_back({{src, dst}, GatherMode::ResetGradientWindow});
    args.rounding_step = 100000;
    STORAGE::GatherGaussiansMappedCUDA(args, indices, {});
    DensificationStats rows[2];
    SS_IGS_CUDA(cudaMemcpy(rows, dst.data_ptr(), sizeof(rows), cudaMemcpyDeviceToHost));
    for (const auto& row : rows)
        if (row.denom || row.supported_steps || row.detail || row.xyz_gradient_accum || row.xyz_gradient_accum_abs)
            throw std::runtime_error("density gradient window was not cleared");
    if (!rows[0].ever_visible || rows[0].moment_start_step != 60000 ||
        rows[1].ever_visible || rows[1].moment_start_step != 100000)
        throw std::runtime_error("incorrect long-schedule Adam metadata");
}

void checkCompactStorage() {
    using namespace instantgs;
    constexpr int n = 1280;
    for (bool higher : {false, true}) {
        auto colors = igs::zeros({n,3},{});
        auto attr = STORAGE::CreateFromPcdCUDA(colors,igs::zeros({n},{}),1e-7,.1,.28209479,higher);
        GaussianParameters model{igs::zeros({n,3},{}),attr.opacity_logits,attr.scales,
                                 attr.rotations,attr.features_dc,attr.sh_rest};
        auto store = createTrainingStorage(model,{.6,.6,.9985,1e-8,.01,.001,.05,n+n/10},
                                            {true,true},n,{0,.001},{0,.01},{0,.01});
        if (store->capacity != n+n/10) throw std::runtime_error("dense storage headroom");
        auto validate = [&]() {
            const auto& t = store->tensors;
            if (t[STORAGE::kRest].nbytes() != store->capacity * (higher ? kShRestRows : 0) ||
                t[STORAGE::kShRest].nbytes() != store->capacity * (higher ? 64 : 4))
                throw std::runtime_error("unexpected SH or Adam storage size");
        };
        validate();
        store->capacity = growStorage(*store,store->capacity,2*n,n,n);
        if (store->capacity < 2*n) throw std::runtime_error("split capacity retry failed");
        validate();
    }
}

void checkDenseInitialization() {
    constexpr int n = 4;
    const float points[] = {0,0,2, 1,0,2, 0,1,2, -1,0,2};
    const float colors[3*n]{};
    auto buffer = igs::zeros({14*n}, {});
    auto* ptr = buffer.data_ptr<float>();
    spirula::InstantWorld world{ptr+4*n,ptr,ptr+7*n,ptr+10*n,ptr+11*n,nullptr};
    const auto* flag = spirula::env("INSTANTGS_DETAIL");
    for (int capacity : {n,n*2}) {
        auto core = spirula::make_instant_core(
            {n,capacity,10000,0,10.f,.35f,.2f,.3f,1.f,nullptr,points,colors,42}, world);
        const bool full = capacity == n && (!flag || flag[0] != '0');
        check("initial opacity",1.f/(1.f+std::exp(-get(world.opacity))),full ? .1 : .2);
    }
}

void checkGaussianInitialization(int degree, int n) {
    const int cap = n+3, width = 3*degree*(degree+2);
    std::vector<float> xyz(3*n), scales(3*n), q(4*n), dc(3*n), opacity(n), sh(width*n);
    for (int i=0; i<n; ++i) {
        xyz[3*i] = 3.f*(n-1-i);
        xyz[3*i+2] = 2.f;
        q[4*i] = .8f;
        q[4*i+1+i%3] = .6f;
        opacity[i] = (i == 1) ? -12.f : -.2f+i*.01f;
        for (int j=0; j<3; ++j) {
            scales[3*i+j] = -3.f + .1f*j - .01f*i;
            dc[3*i+j] = .01f*i - .2f*j;
        }
        for (int j=0; j<width; ++j) sh[width*i+j] = ((i*7+j)%25-12)/64.f;
    }
    const int size = cap*(14+width);
    auto buffer = igs::zeros({size+1},{});
    auto* ptr = buffer.data_ptr<float>();
    put(ptr+size,42.f);
    spirula::InstantWorld world{ptr+4*cap,ptr,ptr+7*cap,ptr+10*cap,ptr+11*cap,width ? ptr+14*cap : nullptr};
    spirula::InstantOptions opt{n,cap,100000,degree,10.f,.35f,.3f,.3f,0.f,scales.data(),xyz.data(),nullptr,42};
    opt.gaussians = {q.data(),opacity.data(),dc.data(),sh.data()};
    auto core = spirula::make_instant_core(opt,world);
    auto verify = [&](int count, bool initial) {
        std::vector<float> host(size+1);
        SS_IGS_CUDA(cudaMemcpy(host.data(),ptr,host.size()*sizeof(float),cudaMemcpyDeviceToHost));
        check("Gaussian import guard",host[size],42.f);
        std::vector<bool> seen(n);
        for (int row=0; row<count; ++row) {
            int i = n-1-int(std::lround(host[4*cap+3*row]/3.f));
            if (i<0 || i>=n || seen[i] || (!initial && i==1))
                throw std::runtime_error("unexpected Gaussian after import or prune");
            seen[i] = true;
            auto compare = [&](const char* name, const std::vector<float>& expected, int offset, int stride) {
                for (int j=0; j<stride; ++j)
                    check(name,host[offset+row*stride+j],expected[i*stride+j]);
            };
            if (initial) {
                compare("import xyz",xyz,4*cap,3);
                compare("import quaternion",q,0,4);
                compare("import scale",scales,7*cap,3);
                compare("import opacity",opacity,10*cap,1);
                compare("import DC",dc,11*cap,3);
            }
            compare("import SH",sh,14*cap,width);
        }
    };
    verify(n,true);
    if (n == 1) return;

    // Force compaction with only DC active. Inactive bands must follow their owners.
    const float view[] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    const float intrinsics[] = {10,10,8.5f,8.5f};
    int32_t id = 0;
    auto image = igs::zeros({16,16,3},{});
    core->cameras(1,16,16,view,intrinsics);
    core->views(&id,0,0);
    core->forward(699,0,image.data_ptr(),4,false,false);
    core->gradient(image.data_ptr<float>(),nullptr,nullptr);
    int count = core->update({},nullptr,{},world);
    if (count != n-1) throw std::runtime_error("expected one imported Gaussian pruned, got "+std::to_string(count));
    core->snapshot(world);
    verify(count,false);
}

void checkRgbCache() {
    constexpr int n = 4, b = 8;
    float xyz[3*n] = {0,0,2, 1,0,2, 0,1,2, -1,0,2}, colors[3*n]{};
    auto buffer = igs::zeros({14*n},{});
    auto* ptr = buffer.data_ptr<float>();
    spirula::InstantWorld world{ptr+4*n,ptr,ptr+7*n,ptr+10*n,ptr+11*n,nullptr};
    spirula::InstantOptions opt{n,n,10000,0,10.f,.35f,.2f,.3f,0.f,nullptr,xyz,colors,42};
    opt.rgb_views = b;
    opt.rgb_cache_bytes = 3*b*16*16;
    auto core = spirula::make_instant_core(opt,world);
    auto cam = igs::zeros({29*b},{});
    auto dst = igs::zeros({int64_t(opt.rgb_cache_bytes)},{igs::kByte});
    for (int side : {16,13,17}) for (int pass=0;pass<2;++pass) {
        const int bytes = 3*side*side;
        float vm[16*b]{}, k[4*b]{}, dist[8*b]{};
        int32_t ids[b];
        std::vector<uint8_t> host(b*bytes), result(b*bytes);
        for (int j=0;j<b;++j) {
            ids[j] = 100+(pass ? (j+3)%b : j);
            vm[16*j] = vm[16*j+5] = vm[16*j+10] = vm[16*j+15] = 1.f;
            vm[16*j+3] = ids[j];
            k[4*j] = k[4*j+1] = 10.f+j;
            dist[8*j+7] = j*.25f;
            std::fill_n(host.data()+j*bytes,bytes,ids[j]+side);
        }
        core->cameras(b,side,side,vm,k);
        core->views(ids,0,0);
        auto input = host;
        if (pass) std::fill(input.begin(), input.end(), 0);
        const bool hit = core->stage_rgb(input.data(),dst.data_ptr<uint8_t>(),vm,k,dist,cam.data_ptr<float>());
        if (hit != (side<=16)) throw std::runtime_error("RGB cache budget");
        if (!hit) continue;
        float out[29*b];
        SS_IGS_CUDA(cudaMemcpy(out,cam.data_ptr(),sizeof(out),cudaMemcpyDeviceToHost));
        SS_IGS_CUDA(cudaMemcpy(result.data(),dst.data_ptr(),result.size(),cudaMemcpyDeviceToHost));
        if (host!=result || std::memcmp(out,vm,sizeof(vm)) || std::memcmp(out+16*b,k,sizeof(k)) ||
            std::memcmp(out+20*b,dist,sizeof(dist)) || std::memcmp(out+28*b,ids,sizeof(ids)))
            throw std::runtime_error("wrong RGB batch or camera order");
    }
}

void checkSplitAdam(bool per_splat) {
    constexpr int n = 4, cap = 8, w = 16, split = 91000;
    float points[] = {0,0,2, 20,0,2, 0,20,2, -20,0,2};
    float colors[3*n], scales[3*n];
    std::fill_n(colors,3*n,.7f);
    std::fill_n(scales,3*n,std::log(.08f));
    auto buffer = igs::zeros({14*cap},{});
    auto* ptr = buffer.data_ptr<float>();
    spirula::InstantWorld world{ptr+4*cap,ptr,ptr+7*cap,ptr+10*cap,ptr+11*cap,nullptr};
    spirula::InstantOptions opt{n,cap,100000,0,10.f,.35f,.2f,.3f,0.f,scales,points,colors,42};
    opt.refine.stop = split + 1;
    opt.refine.per_splat_bias = per_splat;
    opt.refine.scale_lr = opt.refine.scale_end = .01f;
    auto core = spirula::make_instant_core(opt,world);
    const float view[] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    const float intrinsics[] = {10,10,8.5f,8.5f};
    auto image = igs::zeros({w,w,3},{});
    auto gradient = igs::zeros({w,w,3},{});
    put(gradient.data_ptr<float>()+3*(8*w+9),1.f);
    auto run = [&](int iteration, const float* pixels, spirula::InstantWorld aux) {
        int32_t id = 0;
        core->cameras(1,w,w,view,intrinsics);
        core->views(&id,0,0);
        core->forward(iteration-1,0,image.data_ptr(),4,false,false);
        core->gradient(pixels,nullptr,nullptr);
        spirula::InstantLoss loss{};
        loss.mean_lr = .001f;
        loss.scale_lr = .01f;
        int count = core->update(aux,nullptr,loss,world);
        core->snapshot(world);
        return count;
    };
    int count = run(split,gradient.data_ptr<float>(),{});
    if (count != n+1) throw std::runtime_error("expected one long-axis split");
    float before[14*cap], after[14*cap];
    SS_IGS_CUDA(cudaMemcpy(before,ptr,sizeof(before),cudaMemcpyDeviceToHost));
    auto ones = igs::tensor(std::vector<float>(4*cap,1.e4f),{});
    auto* g = ones.data_ptr<float>();
    run(split+1,image.data_ptr<float>(),{g,g,g,g,g,nullptr});
    SS_IGS_CUDA(cudaMemcpy(after,ptr,sizeof(after),cudaMemcpyDeviceToHost));
    int control = -1, children = 0;
    auto child = [&](int i) {
        return std::abs(before[4*cap+3*i]) < 1.f && std::abs(before[4*cap+3*i+1]) < 1.f;
    };
    for (int i=0; i<count; ++i)
        if (!child(i)) control = i;
    if (control < 0) throw std::runtime_error("missing unsplit control");
    // A dominant second gradient isolates the bias clock from the parent's first observation.
    int fresh = 0;
    for (int i=0; i<count; ++i) {
        if (!child(i)) continue;
        ++children;
        const int axis = 7*cap+3*i;
        const bool newborn = before[axis]-after[axis] < .02f;
        fresh += newborn;
        const float ratio = newborn ? std::sqrt(.001f)/.1f : 1.f;
        for (const int offset : {4*cap,7*cap,10*cap}) {
            const int width = offset == 10*cap ? 1 : 3;
            for (int c=0; c<width; ++c) {
                int k = offset + width*i+c, j = offset + width*control+c;
                if (!(before[j] > after[j])) throw std::runtime_error("Adam control failed to update");
                check("split Adam correction",before[k]-after[k],ratio*(before[j]-after[j]));
            }
        }
    }
    if (fresh != int(per_splat)) throw std::runtime_error("only the appended row gets a fresh bias clock");
    if (children != 2) throw std::runtime_error("missing long-axis children");
}

void checkSeedShape() {
    const char* detail = spirula::env("INSTANTGS_DETAIL");
    if (detail && detail[0]=='0') return;
    constexpr int n=6;
    const float xyz[3*n] = {0,0,0, 1,0,0, 0,2,0, 0,0,3, -4,0,0, 0,5,0};
    const float colors[3*n]{};
    auto buffer = igs::zeros({14*n},{});
    auto* ptr = buffer.data_ptr<float>();
    spirula::InstantWorld world{ptr+4*n,ptr,ptr+7*n,ptr+10*n,ptr+11*n,nullptr};
    auto core = spirula::make_instant_core({n,n,100000,0,10.f,.35f,2.f,.3f,0.f,nullptr,xyz,colors,42},world);
    int found = 0;
    for (int i=0; i<n; ++i) {
        float norm = 0.f;
        for (int j=0; j<4; ++j) {
            float q = get(world.quats+4*i+j);
            norm += q*q;
        }
        check("unit seed quaternion",norm,1.);
        if (std::abs(get(world.quats+4*i)) == 1.f) throw std::runtime_error("axis-aligned seed");
        if (get(world.xyz+3*i) || get(world.xyz+3*i+1) || get(world.xyz+3*i+2)) continue;
        ++found;
        for (int j=0; j<3; ++j)
            check("seed RMS scale",std::exp(get(world.scales+3*i+j)),.35*std::sqrt(30./4.));
    }
    if (found != 1) throw std::runtime_error("missing reference seed");
}

void checkScaleKnn() {
    constexpr int n = 197;
    std::vector<float3> points(n);
    for (int j=0; j<n; ++j)
        points[j] = make_float3(j%13, (j*17)%23, (j*7)%11);
    points[0] = points[1];
    auto positions = igs::empty({n,3},{});
    auto dist = igs::empty({n},{});
    SS_IGS_CUDA(cudaMemcpy(positions.data_ptr(),points.data(),n*sizeof(float3),cudaMemcpyHostToDevice));
    for (int k : {3,4}) {
        igs::Tensor scratch;
        SimpleKNN::knn(n,positions.data_ptr<float3>(),dist.data_ptr<float>(),[&](size_t bytes) {
            scratch = igs::empty({int64_t(bytes)},{igs::kByte});
            return scratch.data_ptr<char>();
        },nullptr,k==4);
        float result[n];
        SS_IGS_CUDA(cudaMemcpy(result,dist.data_ptr(),sizeof(result),cudaMemcpyDeviceToHost));
        for (int j=0; j<n; ++j) {
            std::vector<float> d;
            for (int m=0; m<n; ++m) if (m!=j) {
                const auto a = points[j], b = points[m];
                const float x=a.x-b.x, y=a.y-b.y, z=a.z-b.z;
                d.push_back(x*x+y*y+z*z);
            }
            std::sort(d.begin(),d.end());
            float sum = 0.f;
            for (int m=0; m<k; ++m) sum += d[m];
            check("initial neighbor distance",result[j],sum/k);
        }
    }
}

void checkScaleAdam(int steps) {
    constexpr int n = 4, w = 16;
    constexpr float lr = .02f, weak = 2.7e-13f;
    const float points[] = {0,0,2, 20,0,2, 0,20,2, -20,0,2};
    const float view[] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    const float intrinsics[] = {10,10,8.5f,8.5f};
    float colors[3*n]{}, scales[3*n];
    std::fill_n(scales,3*n,std::log(.03f));
    auto buffer = igs::zeros({14*n},{});
    auto* ptr = buffer.data_ptr<float>();
    spirula::InstantWorld world{ptr+4*n,ptr,ptr+7*n,ptr+10*n,ptr+11*n,nullptr};
    spirula::InstantOptions opt{n,n,steps,0,10.f,.35f,.2f,.3f,0.f,scales,points,colors,42};
    opt.refine.scale_lr = opt.refine.scale_end = lr * .1f;
    auto core = spirula::make_instant_core(opt,world);
    auto image = igs::zeros({w,w,3},{});
    auto g = igs::zeros({3*n},{});
    for (int i=0; i<n; ++i) {
        put(g.data_ptr<float>()+3*i,weak);
        put(g.data_ptr<float>()+3*i+1,-weak);
    }
    auto run = [&](int iteration, float* scale, float weight = 0.f) {
        int32_t id = 0;
        core->cameras(1,w,w,view,intrinsics);
        core->views(&id,0,0);
        core->forward(iteration,0,image.data_ptr(),4,false,false);
        core->gradient(image.data_ptr<float>(),nullptr,nullptr);
        spirula::InstantWorld aux{};
        aux.scales = scale;
        spirula::InstantLoss loss{};
        loss.scale_lr = lr;
        loss.scale = weight;
        core->update(aux,nullptr,loss,world);
        core->snapshot(world);
    };
    run(0,g.data_ptr<float>());
    float x = get(world.scales), y = get(world.scales+1), z = get(world.scales+2);
    run(1,nullptr);
    const double first = lr*weak/(weak+1e-15);
    check("weak scale shrink",scales[0]-x,first);
    check("weak scale growth",y-scales[1],first);
    check("zero scale gradient",z,scales[2]);
    const double second = lr*(.09*weak/.19)/(std::sqrt(.000999/.001999)*weak+1e-15);
    if (std::abs(x-get(world.scales)-second) > .0015)
        throw std::runtime_error("scale momentum did not advance with no image gradient");
    core.reset();
    for (bool rendered_only : {true,false}) {
        opt.refine.reg_rendered_only = rendered_only;
        core = spirula::make_instant_core(opt,world);
        run(0,nullptr,weak*3*n*100);
        for (int i=0; i<3*n; ++i)
            check("configured scale regularization",scales[i]-get(world.scales+i),rendered_only ? 0. : first);
        core.reset();
    }
}

void checkScreenClip() {
    constexpr int n = 4, w = 16;
    const float points[] = {0,0,2, 20,0,2, 0,20,2, -20,0,2};
    const float view[] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    const float intrinsics[] = {10,10,8.5f,8.5f};
    float colors[3*n]{}, scales[3*n];
    std::fill_n(scales, 3*n, std::log(.1f));
    auto buffer = igs::zeros({14*n}, {});
    auto* ptr = buffer.data_ptr<float>();
    spirula::InstantWorld world{ptr+4*n,ptr,ptr+7*n,ptr+10*n,ptr+11*n,nullptr};
    auto image = igs::zeros({w,w,3}, {});
    auto g = igs::tensor(std::vector<float>(n*3,-1.f), {});
    spirula::InstantWorld aux{};
    aux.scales = g.data_ptr<float>();
    auto measure = [&](int every, float penalty, float limit, bool aux_radius = false,
                       bool rendered_only = false, bool rendered = true, int iteration = 0) {
        spirula::InstantOptions opt{n,n,aux_radius ? 100000 : 1000,0,10.f,.35f,.2f,limit,penalty,
                                    scales,points,colors,42,nullptr,0,every,1.5f};
        opt.refine.reg_rendered_only = rendered_only;
        auto core = spirula::make_instant_core(opt,world);
        int32_t id = 0;
        core->cameras(1,w,w,view,intrinsics);
        core->views(&id,0,0);
        core->forward(iteration,0,image.data_ptr(),4,false,false);
        core->gradient(image.data_ptr<float>(),nullptr,nullptr);
        spirula::InstantLoss loss{};
        auto radii = igs::zeros({n},{});
        if (aux_radius) {
            loss.mean_lr = .000256f;
            loss.scale_agnostic = true;
            loss.radii = radii.data_ptr<float>();
            for (int i=0; i<n; ++i)
                if (get(world.xyz+3*i)==0.f && get(world.xyz+3*i+1)==0.f)
                    put(radii.data_ptr<float>()+i, .4f);
        }
        aux.opacity = rendered ? g.data_ptr<float>() : nullptr;
        core->update(aux,nullptr,loss,world);
        core->snapshot(world);
        float visible = 0.f, hidden = 0.f;
        for (int i=0; i<n; ++i) {
            const bool centre = get(world.xyz+3*i)==0.f && get(world.xyz+3*i+1)==0.f;
            for (int k=0; k<3; ++k)
                (centre ? visible : hidden) += std::exp(get(world.scales+3*i+k));
        }
        return visible * (n-1) / hidden;
    };
    check("screen cap at refinement",measure(1,1.f,.01f),1./1.5);
    check("between refinements",measure(100,1.f,.01f,false,false,true,1),1.);
    check("screen cap without penalty",measure(100,0.f,.01f),1./1.5);
    check("under screen cap",measure(1,1.f,.3f),1.);
    check("auxiliary screen cap",measure(100,1.f,.3f,true,true,true),.75);
    check("unrendered hard clip",measure(100,0.f,.3f,true,false,false),1.);
    check("image-only regularization gate",measure(100,1.f,.3f,true,true,false),1.);
}

void checkSubpixelProjection(bool depth) {
    constexpr int n = 4, w = 16;
    float points[] = {0,0,2, 20,0,2, 0,20,2, -20,0,2};
    float colors[3*n]{}, scales[3*n];
    std::fill_n(colors, 3*n, 1.f);
    std::fill_n(scales, 3*n, std::log(.04f));
    auto buffer = igs::zeros({14*n}, {});
    auto* ptr = buffer.data_ptr<float>();
    spirula::InstantWorld world{ptr+4*n,ptr,ptr+7*n,ptr+10*n,ptr+11*n,nullptr};
    auto core = spirula::make_instant_core(
        {n,n,1000,0,10.f,.35f,.2f,.3f,1.f,scales,points,colors,42}, world);
    const float view[] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    const float intrinsics[] = {10,10,8.5f,8.5f};
    core->cameras(1,w,w,view,intrinsics);
    int32_t id = 0;
    core->views(&id,0,0);
    auto zeros = igs::zeros({w,w,3}, {});
    auto frame = core->forward(0,0,zeros.data_ptr(),4,depth,true);
    // Projected sigma is 0.2 px. Vanilla 3DGS adds 0.3 px^2 without attenuating the peak.
    for (int dx : {0,1}) {
        const int index = 8*w+8+dx;
        const double alpha = .2*std::exp(-.5*dx*dx/(.04+.3));
        check("subpixel RGB", get(frame.rgb+3*index), alpha);
        check("subpixel transmission", get(frame.transmission+index), 1-alpha);
        if (depth) check("pinhole range",get(frame.depth+index),2.);
    }
    core->gradient(zeros.data_ptr<float>(),depth ? zeros.data_ptr<float>() : nullptr,zeros.data_ptr<float>());
    core->update({},nullptr,{},world);
}

void checkFisheyeProjection(bool depth) {
    constexpr int n = 4, w = 64;
    float points[] = {0,0,2, 2,0,-.5f, -2,0,0, 0,2,0};
    float colors[3*n]{}, scales[3*n];
    std::fill_n(colors, 3*n, 1.f);
    std::fill_n(scales, 3*n, std::log(.04f));
    auto buffer = igs::zeros({14*n}, {});
    auto* ptr = buffer.data_ptr<float>();
    spirula::InstantWorld world{ptr+4*n,ptr,ptr+7*n,ptr+10*n,ptr+11*n,nullptr};
    auto core = spirula::make_instant_core(
        {n,n,1000,0,10.f,.35f,.2f,.3f,1.f,scales,points,colors,42}, world);
    const float view[] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    const float k[] = {13,12,30.5f,31.5f};
    const float d[] = {.025f,0,0,0,.005f,0,.01f,0};
    core->cameras(1,w,w,view,k,d);
    int32_t id = 0;
    core->views(&id,0,0);
    auto zeros = igs::zeros({w,w,3}, {});
    auto frame = core->forward(0,0,zeros.data_ptr(),4,depth,true);
    check("fisheye axis", get(frame.rgb+3*(31*w+30)), .2);
    const float theta = std::atan2(2.f,-.5f);
    const float x = 30 + 13*(theta*(1+d[0]*theta*theta)+d[6]*theta*theta);
    const int edge = 31*w+int(std::round(x));
    if (depth) check("ray distance beyond 90 degrees",get(frame.depth+edge),std::sqrt(4.25));
    if (!(get(frame.rgb+3*edge) > .12f && get(frame.rgb+3*(31*w+9)) > .08f))
        throw std::runtime_error("missing fisheye splat at or beyond 90 degrees");
    auto grad = igs::zeros({w,w,3}, {});
    put(grad.data_ptr<float>()+3*(edge+1),1.f);
    core->gradient(grad.data_ptr<float>(),depth ? zeros.data_ptr<float>() : nullptr,zeros.data_ptr<float>());
    core->update({},nullptr,{},world);
    core->snapshot(world);
    bool moved = false;
    for (int i=0; i<n; ++i) {
        const float z = get(world.xyz+3*i+2);
        if (!std::isfinite(z)) throw std::runtime_error("nonfinite fisheye update");
        // Positive loss on the right moves the splat toward the optical axis.
        if (get(world.xyz+3*i) > 1.9f && z > -.5f) moved = true;
    }
    if (!moved) throw std::runtime_error("wrong fisheye gradient behind the camera plane");
}

void checkPosition(bool aux_radius, bool split = false, bool relative = true) {
    constexpr int n = 33, w = 16;
    std::vector<float> xyz(3*n), scales(3*n), q(4*n), dc(3*n), opacity(n), gradients(3*n);
    for (int i=0; i<n; ++i) {
        xyz[3*i+2] = 2.f;
        scales[3*i] = std::log(.03f);
        scales[3*i+1] = std::log(.01f);
        scales[3*i+2] = std::log(.02f);
        q[4*i] = std::cos(.39269908f);
        q[4*i+3] = std::sin(.39269908f);
        gradients[3*i] = 1.f;
        gradients[3*i+1] = i == 2 ? 1.e-10f : (i == 3 ? .05f : (i ? 2.f : 0.f));
        gradients[3*i+2] = 3.f;
    }
    auto buffer = igs::zeros({14*n},{});
    auto* ptr = buffer.data_ptr<float>();
    spirula::InstantWorld world{ptr+4*n,ptr,ptr+7*n,ptr+10*n,ptr+11*n,nullptr};
    spirula::InstantOptions opt{n,n,100000,0,10.f,.35f,.3f,.3f,0.f,scales.data(),xyz.data(),nullptr,42};
    opt.gaussians = {q.data(),opacity.data(),dc.data(),nullptr};
    auto core = spirula::make_instant_core(opt,world);
    float view[16]{}, intr[] = {8,8,8,8};
    for (int j=0;j<4;++j) view[5*j] = 1.f;
    int32_t id = 0;
    auto zero = igs::zeros({w,w,3},{});
    core->cameras(1,w,w,view,intr,nullptr);
    core->views(&id,0,0,0,split ? 2 : 1);
    core->forward(0,0,zero.data_ptr(),4,false,false);
    core->gradient(zero.data_ptr<float>(),nullptr,nullptr);
    if (split) {
        core->accumulate();
        // Only the first pass projects these splats, and its image gradient is zero.
        view[11] = -8.f;
        id = 1;
        core->cameras(1,w,w,view,intr,nullptr);
        core->views(&id,0,0,1,2);
        core->forward(0,0,zero.data_ptr(),4,false,false);
        core->gradient(zero.data_ptr<float>(),nullptr,nullptr);
    }
    auto aux = igs::tensor(gradients,{});
    spirula::InstantWorld g{};
    g.xyz = aux.data_ptr<float>();
    spirula::InstantLoss loss{};
    loss.mean_lr = .000256f;
    loss.scale_agnostic = relative;
    auto radii = igs::zeros({n},{});
    if (aux_radius) {
        loss.mean_lr = .004f;
        loss.radii = radii.data_ptr<float>();
        put(radii.data_ptr<float>()+31,.1f);
        put(radii.data_ptr<float>()+32,.001f);
    }
    core->update(g,nullptr,loss,world);
    core->snapshot(world);
    if (!relative) {
        for (int c=0; c<3; ++c)
            check("absolute position",get(world.xyz+3+c),xyz[3+c]-loss.mean_lr);
        check("absolute zero gradient",get(world.xyz+1),0.);
        return;
    }
    const double r = .03*std::sqrt(2*std::log(127.5));
    const double camera = r/(2+std::sqrt(4-r*r));
    // A 45 degree rotation gives [0.02,0.01; 0.01,0.02] in the XY plane.
    for (int i : {1,31,32}) {
        const double d = loss.mean_lr*r/(.6*(aux_radius && i == 31 ? .1 : camera));
        check("relative x",get(world.xyz+3*i),-d*4./3.);
        check("relative y",get(world.xyz+3*i+1),-d*5./6.);
        check("relative z",get(world.xyz+3*i+2),2.-d*2./3.);
    }
    const double motion = loss.mean_lr*r/(.6*camera);
    check("supported small component",get(world.xyz+10),-motion*(1.+2.*.05)/(.05*3.));
    for (int i : {0,2}) {
        const double gy = gradients[3*i+1];
        const double raw = -loss.mean_lr*r*(1.+2.*gy)/(3.*(.6*camera*gy+1.e-15));
        check("unmodified singular proposal",get(world.xyz+3*i+1)/raw,1.);
        check("preserve supported axis",get(world.xyz+3*i),-motion*(2.+gy)/3.);
    }
    if (split) {
        const float before = get(world.xyz+3);
        core->cameras(1,w,w,view,intr,nullptr);
        core->views(&id,0,0,0,1);
        core->forward(1,0,zero.data_ptr(),4,false,false);
        core->gradient(zero.data_ptr<float>(),nullptr,nullptr);
        loss.radii = nullptr;
        core->update({},nullptr,loss,world);
        core->snapshot(world);
        const double ratio = .9/1.9*std::sqrt(1.999/.999);
        check("unobserved position momentum",get(world.xyz+3),before*(1.+ratio));
    }
}

std::vector<float> batchResult(int degree, bool fish, int total, int limit, bool detail = false, bool isotropic = false, int borrow = 0) {
    constexpr int n = 6, w = 16;
    float xyz[] = {0,0,2, .1f,0,2, 0,.1f,2, 0,0,2.1f, .1f,.1f,2, .1f,0,2.1f};
    float colors[3*n]{};
    const int width = 14 + 3*degree*(degree+2);
    auto storage = igs::zeros({n*width}, {});
    auto* ptr = storage.data_ptr<float>();
    spirula::InstantWorld world{ptr+4*n,ptr,ptr+7*n,ptr+10*n,ptr+11*n,degree ? ptr+14*n : nullptr};
    // Isotropic seeds have no observable rotation. Use distinct axes to test quaternion gradients.
    float scales[3*n];
    for (int i=0; i<3*n; ++i) scales[i] = std::log(.035f + .021f*(i%3));
    spirula::InstantOptions opt{n,n,100000,degree,10.f,.35f,.2f,.3f,0.f,isotropic ? nullptr : scales,xyz,colors,42};
    auto core = spirula::make_instant_core(opt, world);
    auto radii = igs::tensor(std::vector<float>(n,.15f), {});
    auto aux_gradient = igs::tensor(std::vector<float>(3*n,1.e-7f), {});
    float view[15*16]{}, intr[15*4]{}, lens[15*8]{};
    int32_t ids[15]{};
    for (int i = 0; i < total; ++i) {
        ids[i] = i;
        for (int d = 0; d < 4; ++d) view[16*i+5*d] = 1;
        std::fill_n(intr + 4*i, 4, 8.f);
    }
    auto target = igs::zeros({8,w,w,3}, {});
    auto pos = igs::tensor(std::vector<float>(8*w*w*3,1.f/1024), {});
    auto neg = igs::tensor(std::vector<float>(8*w*w*3,-1.f/2048), {});
    std::vector<float> result(n*width);
    for (int step = 38; step <= 40; ++step) {
        for (int i = 0; i < total; ++i)
            view[16*i+11] = step == 39 && i >= (total+1)/2 ? -8.f : 0.f;
        const float before = get(core->parameters().opacity);
        for (int off = 0; off < total; off += limit) {
            const int b = std::min(limit, total-off);
            core->cameras(b,w,w,view+16*off,intr+4*off,fish ? lens+8*off : nullptr);
            core->views(ids+off,0,0,off,total);
            const bool shared = borrow == 1 || (borrow == 2 && !off);
            core->forward(step,degree,target.data_ptr(),4,true,true,shared ? world.sh : nullptr);
            if (borrow == 2 && off) core->snapshot(world);
            auto* grad = (step == 40 ? neg : pos).data_ptr<float>();
            core->gradient(grad,grad,grad,detail ? pos.data_ptr<float>() : nullptr);
            if (off+b < total) {
                core->accumulate();
                if (get(core->parameters().opacity) != before)
                    throw std::runtime_error("partial batch advanced Adam");
            } else {
                spirula::InstantLoss loss{};
                spirula::InstantWorld g{};
                if (total == 15) {
                    loss.mean_lr = .000256f;
                    loss.scale_agnostic = true;
                    loss.radii = radii.data_ptr<float>();
                    g.xyz = aux_gradient.data_ptr<float>();
                }
                core->update(g,nullptr,loss,world);
                if (step == 38 && get(core->parameters().opacity) == before)
                    throw std::runtime_error("missing batch update");
            }
        }
    }
    core->snapshot(world);
    SS_IGS_CUDA(cudaMemcpy(result.data(),ptr,storage.nbytes(),cudaMemcpyDeviceToHost));
    return result;
}

void checkCompact(bool fish, bool rays) {
    constexpr int n = 512, w = 129, h = 97, batch = 8;
    std::vector<float> xyz(3*n), color(3*n), scale(3*n);
    for (int i=0; i<n; ++i) {
        xyz[3*i] = (i%23-11)*.234f;
        xyz[3*i+1] = (i/23-11)*.213f;
        xyz[3*i+2] = 1.5f + (i%43)*.021f;
        for (int j=0; j<3; ++j) {
            color[3*i+j] = ((i*41+j*13)%37)/37.f;
            scale[3*i+j] = std::log(.01f + (i%17)*(.002f + j*j*.002f));
        }
    }
    auto draw = [&](int step) {
        auto storage = igs::zeros({14*n}, {});
        auto* p = storage.data_ptr<float>();
        spirula::InstantWorld world{p+4*n,p,p+7*n,p+10*n,p+11*n,nullptr};
        auto core = spirula::make_instant_core({n,n,1000,0,10.f,.35f,.25f,.3f,0.f,
            scale.data(),xyz.data(),color.data(),42}, world);
        float pose[batch*16]{}, k[batch*4]{}, lens[batch*8]{};
        int32_t ids[batch]{};
        for (int i=0; i<batch; ++i) {
            ids[i] = i;
            for (int j=0; j<4; ++j) pose[16*i+5*j] = 1.f;
            pose[16*i+3] = .031f*i;
            k[4*i] = 66.f;
            k[4*i+1] = 64.f;
            k[4*i+2] = 64.5f;
            k[4*i+3] = 48.5f;
        }
        core->cameras(batch,w,h,pose,k,fish ? lens : nullptr);
        core->views(ids,0,0);
        constexpr int cells = batch*w*h;
        auto zeros = igs::zeros({cells*3},{});
        const auto f = core->forward(step,0,zeros.data_ptr(),4,rays,rays);
        std::vector<float> frame((rays ? 5 : 3)*cells);
        auto copy = [&](int off, const float* src, int size) {
            SS_IGS_CUDA(cudaMemcpy(frame.data()+off,src,size*sizeof(float),cudaMemcpyDeviceToHost));
        };
        copy(0,f.rgb,3*cells);
        if (rays) {
            copy(3*cells,f.transmission,cells);
            copy(4*cells,f.depth,cells);
        }
        core->gradient(zeros.data_ptr<float>(),zeros.data_ptr<float>(),zeros.data_ptr<float>());
        core->update({},nullptr,{},world);
        return frame;
    };
    auto ref = draw(910);
    const auto compact = draw(0);
    float error = 0.f;
    for (size_t i=0; i<ref.size(); ++i) {
        if (!(std::abs(compact[i]-ref[i]) <= (rays ? 2e-5f : .002f)))
            throw std::runtime_error("compact raster pixel mismatch at " + std::to_string(i));
        error = std::max(error,std::abs(compact[i]-ref[i]));
    }
    std::printf("compact fish=%d rays=%d max abs %.6g\n",int(fish),int(rays),error);
}

// Rotations of a sphere are unobservable. Compare the resulting world covariance instead.
void checkSphericalBatch(const std::vector<float>& ref, const std::vector<float>& split) {
    constexpr int n = 6;
    auto covariance = [](const std::vector<float>& data, int i, int j, int k) {
        const auto* q = data.data()+4*i;
        const float w=q[0], x=q[1], y=q[2], z=q[3];
        const float r[3][3] = {{1-2*(y*y+z*z),2*(x*y-w*z),2*(x*z+w*y)},
                               {2*(x*y+w*z),1-2*(x*x+z*z),2*(y*z-w*x)},
                               {2*(x*z-w*y),2*(y*z+w*x),1-2*(x*x+y*y)}};
        float value = 0.f;
        for (int c=0; c<3; ++c) value += r[j][c]*r[k][c]*std::exp(2.f*data[7*n+3*i+c]);
        return value;
    };
    for (int i=0; i<n; ++i) {
        for (int j=0; j<3; ++j) for (int k=0; k<=j; ++k)
            check("split covariance",covariance(split,i,j,k),covariance(ref,i,j,k));
    }
    for (size_t i=4*n; i<ref.size(); ++i) check("isotropic split Adam",split[i],ref[i]);
}

void checkAccumulation() {
    for (int degree : {0,3}) for (bool fish : {false,true}) {
        for (int n : {3,8,15}) {
            const auto sphere = batchResult(degree,fish,n,n <= 8 ? n : 5,false,true);
            checkSphericalBatch(sphere,batchResult(degree,fish,n,n==15 ? 4 : (n+1)/2,false,true));
            if (n == 15) checkSphericalBatch(sphere,batchResult(degree,fish,n,8,true,true));
            const auto ref = batchResult(degree,fish,n,n <= 8 ? n : 5);
            const auto split = batchResult(degree,fish,n,n==15 ? 4 : (n+1)/2);
            for (size_t i = 0; i < ref.size(); ++i) check("split Adam",split[i],ref[i]);
            if (n == 15) {
                for (int borrow : {1,2}) {
                    const auto shared = batchResult(degree,fish,n,6,true,false,borrow);
                    for (size_t i=0; i<ref.size(); ++i) check("shared SH workspace",shared[i],ref[i]);
                }
                const auto serial = batchResult(degree,fish,n,1,true,false,1);
                for (size_t i=0; i<ref.size(); ++i) check("serial batch Adam",serial[i],ref[i]);
                const auto full = batchResult(degree,fish,n,8,true);
                for (size_t i = 0; i < ref.size(); ++i) check("8+7 Adam with error map",full[i],ref[i]);
            }
        }
    }
}

void checkBatchRelease() {
    constexpr int n = 6, w = 16;
    float xyz[] = {0,0,2, .1f,0,2, 0,.1f,2, 0,0,2.1f, .1f,.1f,2, .1f,0,2.1f};
    float colors[3*n]{};
    auto storage = igs::zeros({14*n}, {});
    auto* ptr = storage.data_ptr<float>();
    spirula::InstantWorld world{ptr+4*n,ptr,ptr+7*n,ptr+10*n,ptr+11*n,nullptr};
    auto core = spirula::make_instant_core(
        {n,n,100000,0,10.f,.35f,.2f,.3f,0.f,nullptr,xyz,colors,42}, {});
    core->snapshot(world);
    check("lazy initial snapshot",get(world.xyz+2),2.f);
    float views[64]{}, intrinsics[16]{};
    int32_t ids[] = {0,1,2,3};
    for (int i = 0; i < 4; ++i) {
        for (int d = 0; d < 4; ++d) views[16*i+5*d] = 1;
        std::fill_n(intrinsics + 4*i, 4, 8.f);
    }
    auto image = igs::zeros({4,w,w,3}, {});
    // Warm up two-view emission, then keep the same pass size across a density event.
    for (int step : {39,35000,35039,60000,60001,60098,60099,60100,99999}) {
        const int batch = step < 35000 ? 4 : (step < 60000 ? 3 : 2);
        core->cameras(batch,w,w,views,intrinsics);
        core->views(ids,0,0);
        auto frame = core->forward(step,0,image.data_ptr(),4,false,false);
        if (!std::isfinite(get(frame.rgb))) throw std::runtime_error("invalid batch transition");
        const auto& tracker = pair_capacity::pairTracker(batch);
        if (step == 60099 && !tracker.zeroed_counter)
            throw std::runtime_error("expected cached binning counters before reorder");
        core->gradient(image.data_ptr<float>(),nullptr,nullptr);
        core->update({},nullptr,{},world);
        if (step == 60099 && tracker.zeroed_counter)
            throw std::runtime_error("reorder left binning counters marked zero");
        if (step == 35039) {
            core->trim_for_checkpoint();
            core->snapshot(world);
            if (!std::isfinite(get(world.xyz))) throw std::runtime_error("invalid trimmed checkpoint");
        }
    }
    core->snapshot(world);
    if (core->parameters().xyz != world.xyz || StateBufferBytesCUDA() != 0)
        throw std::runtime_error("retained training buffers after final snapshot");
}

void checkScaleLimits(int degree) {
    constexpr int n = 5, w = 16;
    float points[] = {0,0,2, .1f,0,2, 0,.1f,2, 0,0,2.1f, 50,0,2};
    float colors[3*n]{};
    const int width = 3 * degree * (degree+2);
    auto buffer = igs::zeros({n*(14+width)+1}, {});
    auto* ptr = buffer.data_ptr<float>();
    float* guard = ptr+n*(14+width);
    put(guard,42.f);
    spirula::InstantWorld world{ptr+4*n,ptr,ptr+7*n,ptr+10*n,ptr+11*n,degree ? ptr+14*n : nullptr};
    auto core = spirula::make_instant_core(
        {n,n,1000,degree, 10.f, .35f,.2f,.3f,1.f,nullptr,points,colors,42}, world);
    if (degree == 3) checkRgb(*core);
    // Training storage sorts seeds by Morton code.
    int origin = -1, isolated = -1;
    for (int i = 0; i < n; ++i) {
        float* x = world.xyz+3*i;
        if (get(x) > 40.f) isolated = 3*i;
        if (get(x) == 0 && get(x+1) == 0 && get(x+2) == 2) origin = 3*i;
    }
    if (origin < 0 || isolated < 0) throw std::runtime_error("missing seed");
    for (int k=0; k<3; ++k) {
        check("KNN scale multiplier",std::exp(get(world.scales+origin+k)),.035);
        check("isolated seed cap",std::exp(get(world.scales+isolated+k)),.2);
    }
    const float view[] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    const float intrinsics[] = {10,10,8,8};
    core->cameras(1,w,w,view,intrinsics);
    int32_t id = 7;
    core->views(&id,1,0);
    auto zeros = igs::zeros({w,w,3}, {});
    auto growth = igs::tensor(std::vector<float>(n*3,-1.f), {});
    spirula::InstantWorld aux{};
    aux.scales = growth.data_ptr<float>();
    core->forward(0,0,zeros.data_ptr(),4,false,false);
    core->gradient(zeros.data_ptr<float>(),nullptr,nullptr);
    core->update(aux,nullptr,{},world);
    check("deferred snapshot",std::exp(get(world.scales+origin)),.035);
    core->snapshot(world);
    if (!(std::exp(get(world.scales+origin)) > .035f))
        throw std::runtime_error("scale below the cap should still grow");
    for (int k=0; k<3; ++k)
        check("off-screen Adam cap",std::exp(get(world.scales+isolated+k)),.2);
    core->cameras(1,w,w,view,intrinsics);
    core->views(&id,0,1);
    auto frame = core->forward(19,3,zeros.data_ptr(),4,true,true);
    core->gradient(zeros.data_ptr<float>(),zeros.data_ptr<float>(),zeros.data_ptr<float>());
    if (!std::isfinite(get(frame.depth))) throw std::runtime_error("non-finite depth");
    std::vector<float> values(n*width);
    if (width) values[width*(origin/3)+width-1] = .1f;
    auto external = igs::tensor(values,{});
    aux = {};
    aux.sh = degree ? external.data_ptr<float>() : nullptr;
    core->update(aux,nullptr,{},world);
    core->snapshot(world);
    check("SH snapshot bounds",get(guard),42);
    if (degree && !(std::abs(get(world.sh+width*(origin/3)+width-1)) > 0))
        throw std::runtime_error("missing SH gradient");
}
}

int main() {
    constexpr size_t probe_bytes = 128ull << 20;
    static_assert(STORAGE::probeFitsDeviceBudget(probe_bytes, 16 * probe_bytes, 64 * probe_bytes));
    static_assert(!STORAGE::probeFitsDeviceBudget(probe_bytes, 16 * probe_bytes - 1, 64 * probe_bytes));
    static_assert(!STORAGE::probeFitsDeviceBudget(probe_bytes, 16 * probe_bytes, 64 * probe_bytes - 1));
    checkInstantPruning();
    checkCameraPruning();
    checkDenseRaySegments();
    checkCompactStorage();
    checkDenseInitialization();
    checkGaussianInitialization(3,1);
    for (int degree=0; degree<=3; ++degree) checkGaussianInitialization(degree,35);
    checkScreenClip();
    checkSeedShape();
    checkScaleKnn();
    checkScaleAdam(1000);
    checkScaleAdam(100000);
    checkSplitAdam(true);
    checkSplitAdam(false);
    checkAdamReset();
    checkRefinement();
    checkSupportedSplit();
    checkLongAxisChildren();
    checkRecycledProbes();
    checkDetailSplit();
    checkIndependentDetail();
    checkSplitBudget();
    using namespace CudaRasterizer;
    constexpr int w=9, h=5, pixels=w*h, b=2, n=2;
    constexpr int i=pixels+4*w+3;
    TrainingSceneArgs s{};
    TrainingDrawArgs d{};
    d.image_width=w;
    d.image_height=h;
    d.image_indices={0,1};
    s.means3D = igs::tensor(std::vector<float>{0,0,2,0,0,5}, {}).view({n,3});
    s.opacity = igs::zeros({n}, {});
    d.campos = igs::zeros({b,3}, {});
    s.geomBuffer = igs::zeros({(int64_t)required<GeometryState>(b*n)}, {igs::kByte});
    s.imgBuffer = igs::zeros({(int64_t)requiredImageStateBytes(b,h,w)}, {igs::kByte});
    s.binningBuffer = igs::zeros({(int64_t)required<BinningState>(n)}, {igs::kByte});
    auto pc = reinterpret_cast<uintptr_t>(s.geomBuffer.data_ptr());
    auto ic = reinterpret_cast<uintptr_t>(s.imgBuffer.data_ptr());
    auto bc = reinterpret_cast<uintptr_t>(s.binningBuffer.data_ptr());
    auto geom = GeometryState::fromChunk(pc,b*n);
    auto img = ImageState::fromChunk(ic,contributorWords(b,w,h),b,false);
    auto bin = BinningState::fromChunk(bc,n);
    put(img.ranges+1, make_uint2(0,n));
    // One pixel in the final unpaired row of the second view.
    put(img.n_contrib+4*((3+2)*w+3), 2u);
    for (int k=0; k<n; ++k) {
        put(bin.point_list+k, unsigned(n+k));
        Mean2DConicOpacity p{make_float2(2.f+k,3.f+k), __floats2half2_rn(-.5f,0),
                             __floats2half2_rn(-.5f,.5f)};
        put(geom.means2D_conic_opacity+n+k,p);
    }
    auto images = igs::zeros({4*b*pixels},{});
    auto xyz = igs::zeros({n,3},{});
    auto g = igs::zeros({b*n,8},{});
    auto op = igs::zeros({n},{});
    float* data = images.data_ptr<float>();
    d.rays = {data,data+b*pixels,data+2*b*pixels,data+3*b*pixels,xyz.data_ptr<float3>()};
    ForwardContext ctx{s,d};
    ctx.sort_capacity=n;
    renderRayChannels(ctx);
    const double a=.25, t=(1-a)*.5;
    check("empty depth",get(data),0);
    check("empty T",get(d.rays.transmission),1);
    check("depth",get(data+i),(2*a+5*t)/(1-t));
    check("T",get(d.rays.transmission+i),t);
    checkDetailAccumulation(ctx,b*pixels,i);
    {
        // Only the lower half of the second camera tile contributes. The partner warp takes it over.
        auto map = igs::zeros({b*pixels},{});
        auto copy = igs::zeros({b*pixels},{});
        auto sums = igs::zeros({n+1,2},{});
        auto votes = igs::zeros({n,kDensificationStatsWords},{igs::kInt});
        auto words = igs::zeros({8},{igs::kInt});
        auto* q = words.data_ptr<uint32_t>();
        put(q,1u);
        put(q+3,unsigned(kMinBucketShift));
        BACKWARD::BucketQueue queue{q,nullptr,q,words.data_ptr<uint2>()+1,q+4,1};
        put(img.max_contrib+1,2u);
        put(img.n_contrib+4*(5*w+3)+1,unsigned(__half_as_ushort(__float2half(t*kHalfColorScale))));
        for (int k=0; k<n; ++k)
            put(geom.rgb_opacity+n+k,RGBOpacity{__float2half2_rn(0.f),__floats2half2_rn(0.f,-1.f)});
        put(map.data_ptr<float>()+i,2.f);
        put(map.data_ptr<float>(),NAN);
        auto detail = prepareDetail(map.data_ptr<float>(),copy.data_ptr<float>(),b*pixels,
                                    sums.data_ptr<float2>(),votes.data_ptr<DensificationStats>(),n,true);
        auto zero = igs::zeros({3*b*((h+1)/2)*w},{igs::kInt});
        auto abs = igs::zeros({b*n,2},{});
        BACKWARD::render(b,img.ranges,bin.point_list,w,h,queue,kMinBucketShift,n,img.bucket_offsets,q,nullptr,
            ProjectionView{geom.means2D_conic_opacity,{}},geom.rgb_opacity,img.n_contrib,img.max_contrib,
            nullptr,zero.data_ptr<uint32_t>(),g.data_ptr<Mean2DConicColorGrad>(),abs.data_ptr<float2>(),
            op.data_ptr<float>(),nullptr,RenderVariant::kAbsMean,1,0,detail,nullptr,nullptr);
        finishDetail(detail,17);
        check("RGB front coverage",get(sums.data_ptr<float>()+1),a);
        check("RGB occluded coverage",get(sums.data_ptr<float>()+3),t);
        check("RGB weighted error",get(sums.data_ptr<float>()+2),2*t);
        check("RGB finite count",get(sums.data_ptr<float>()+5),1);
        check("RGB peak",get(&detail.stats[1].max_weight),t);
        check("zero RGB gradient",get(op.data_ptr<float>()),0.);
    }
    {
        auto map = igs::zeros({b*pixels},{});
        auto sums = igs::zeros({n+1,2},{});
        auto stats = igs::zeros({n,kDensificationStatsWords},{igs::kInt});
        double coverage = 0., residual = 0.;
        for (int x=0; x<=6; ++x) {
            put(img.n_contrib+4*(5*w+x),1u);
            put(map.data_ptr<float>()+pixels+4*w+x,x==6 ? NAN : float(x+1));
            if (x==6) continue;
            const double weight = .5*std::exp2(-.5*((x-2)*(x-2)+1));
            coverage += weight;
            residual += weight*(x+1);
        }
        accumulateDetail(ctx,map.data_ptr<float>(),sums.data_ptr<float2>(),stats.data_ptr<DensificationStats>());
        check("warp error",get(sums.data_ptr<float>()),residual);
        check("warp coverage",get(sums.data_ptr<float>()+1),coverage);
        for (int x=0; x<=6; ++x) put(img.n_contrib+4*(5*w+x),x==3 ? 2u : 0u);
    }
    put(d.rays.v_depth+i,.7f);
    put(d.rays.v_transmission+i,-.3f);
    auto absolute = igs::zeros({b*n,2},{});
    renderRayChannels(ctx,g.data_ptr<float>(),absolute.data_ptr<float2>(),op.data_ptr<float>());
    const auto loss=[](double x,double o,double z) {
        const double a=o*std::exp2(-.5*((3-x)*(3-x)+1)), t=(1-a)*.5;
        return .7*(z*a+5*t)/(1-t)-.3*t;
    };
    constexpr double e=1e-5;
    check("range",get(xyz.data_ptr<float>()+2),(loss(2,.5,2+e)-loss(2,.5,2-e))/(2*e));
    check("opacity",get(op.data_ptr<float>()),(loss(2,.5+e,2)-loss(2,.5-e,2))/(2*e));
    const double screen = (loss(2+e,.5,2)-loss(2-e,.5,2))/(2*e);
    const double power = .5*(loss(2,.5+e,2)-loss(2,.5-e,2))/(2*e);
    const float* grad = g.data_ptr<float>()+8*n;
    check("screen x",get(grad)*2/w,screen);
    check("screen y",get(grad+1)*2/h,screen);
    for (int k=2; k<5; ++k) check("conic",get(grad+k),-.5*power);
    check("absolute x",get(absolute.data_ptr<float>()+2*n)*2/w,std::abs(screen));
    check("absolute y",get(absolute.data_ptr<float>()+2*n+1)*2/h,std::abs(screen));
    // Opposite y gradients must contribute separately to absolute gradients.
    const int upper = i-2*w;
    put(img.n_contrib+4*((3+1)*w+3), 2u);
    renderRayChannels(ctx);
    const auto collect = [&](float u, float v) {
        for (auto* buf : {&g, &op, &xyz, &absolute})
            SS_IGS_CUDA(cudaMemset(buf->data_ptr(),0,buf->nbytes()));
        put(d.rays.v_depth+upper,u);
        put(d.rays.v_depth+i,v);
        put(d.rays.v_transmission+upper,-.3f*u);
        put(d.rays.v_transmission+i,-.3f*v);
        renderRayChannels(ctx,g.data_ptr<float>(),absolute.data_ptr<float2>(),op.data_ptr<float>());
        std::vector<float> result;
        for (int k=0; k<n; ++k) {
            for (int j=0; j<5; ++j) result.push_back(get(grad+8*k+j));
            for (int j=0; j<2; ++j) result.push_back(get(absolute.data_ptr<float>()+2*(n+k)+j));
            result.push_back(get(op.data_ptr<float>()+k));
            result.push_back(get(xyz.data_ptr<float>()+3*k+2));
        }
        return result;
    };
    const auto top = collect(.7f,0), bottom = collect(0,.8f), both = collect(.7f,.8f);
    if (top[1]*bottom[1] >= 0) throw std::runtime_error("expected opposing gradients");
    for (size_t k=0; k<both.size(); ++k)
        check("combined ray gradients",both[k],top[k]+bottom[k]);
    // A valid final contributor beyond the old 17-bit limit.
    constexpr int many = (1<<17)+1;
    s.binningBuffer = igs::zeros({(int64_t)required<BinningState>(many)}, {igs::kByte});
    bc = reinterpret_cast<uintptr_t>(s.binningBuffer.data_ptr());
    auto large = BinningState::fromChunk(bc,many);
    std::vector<unsigned> ids(many,n);
    ids.back() = n+1;
    SS_IGS_CUDA(cudaMemcpy(large.point_list,ids.data(),many*sizeof(unsigned),cudaMemcpyHostToDevice));
    put(geom.means2D_conic_opacity+n,Mean2DConicOpacity{});
    put(img.ranges+1,make_uint2(0,many));
    put(img.n_contrib+4*((3+2)*w+3),unsigned(many));
    ForwardContext extended{s,d};
    extended.sort_capacity = many;
    renderRayChannels(extended);
    check("long contributor list",get(data+i),5);
    // Carry a nonzero depth prefix and transmittance over two warp boundaries.
    put(geom.means2D_conic_opacity+n,Mean2DConicOpacity{make_float2(3.f,4.f),
        __floats2half2_rn(-.5f,0),__floats2half2_rn(-.5f,.03125f)});
    put(large.point_list+64,unsigned(n+1));
    put(img.ranges+1,make_uint2(0,65));
    put(img.n_contrib+4*((3+1)*w+3),0u);
    put(img.n_contrib+4*((3+2)*w+3),65u);
    renderRayChannels(extended);
    const double prefix = std::pow(1.-.03125,64);
    check("prefix transmission",get(d.rays.transmission+i),prefix*.5);
    const auto objective = [](double a) {
        const double rem = std::pow(1.-a,64);
        return .7*(2*(1-rem)+5*.5*rem)/(1-.5*rem);
    };
    SS_IGS_CUDA(cudaMemset(op.data_ptr(),0,op.nbytes()));
    put(d.rays.v_depth+i,.7f);
    put(d.rays.v_transmission+i,0.f);
    renderRayChannels(extended,g.data_ptr<float>(),nullptr,op.data_ptr<float>());
    check("prefix opacity",get(op.data_ptr<float>()),
          .03125/.5*(objective(.03125+e)-objective(.03125-e))/(2*e));
    // Two views, odd last row, non-black background, and 65 hits across three groups.
    Rasterizer::Cameras cams{};
    cams.B = b;
    cams.campos = d.campos.data_ptr<float>();
    Rasterizer::GaussianInputs scene{};
    scene.P = n;
    scene.means3D = s.means3D.data_ptr<float>();
    scene.opacities = s.opacity.data_ptr<float>();
    auto bg = igs::tensor(std::vector<float>{.125f,.25f,.5f},{});
    auto rgb = igs::zeros({b,pixels,3},{});
    auto stats_fused = igs::zeros({b,n,kCov2DDepthFloats},{});
    constexpr int plane = 2*w*((h+1)/2);
    auto packed = igs::zeros({b,3,plane},{igs::kHalf});
    // Offset the first 64 hits by one pixel in each axis, keeping alpha = 1/32.
    put(geom.means2D_conic_opacity+n,Mean2DConicOpacity{make_float2(2.f,3.f),
        __floats2half2_rn(-.5f,0),__floats2half2_rn(-.5f,.0625f)});
    const float incoming[] = {.5f,-.25f,.125f};
    auto interleaved = igs::zeros({b,pixels,3},{});
    for (int c=0; c<3; ++c)
        put(interleaved.data_ptr<float>()+3*i+c,incoming[c]);
    instantgs::convertPixels(interleaved.data_ptr<float>(),packed.data_ptr(),h,w,b,true);
    put(geom.rgb_opacity+n,RGBOpacity{__floats2half2_rn(.5f,.25f),__floats2half2_rn(.125f,0.f)});
    put(geom.rgb_opacity+n+1,RGBOpacity{__floats2half2_rn(.25f,.5f),__floats2half2_rn(.75f,0.f)});
    for (bool depth : {false,true}) {
        for (auto* buf : {&images,&g,&op,&xyz,&absolute,&stats_fused})
            SS_IGS_CUDA(cudaMemset(buf->data_ptr(),0,buf->nbytes()));
        auto rays = d.rays;
        rays.rgb = rgb.data_ptr<float3>();
        if (!depth) {
            rays.depth = nullptr;
            rays.v_depth = nullptr;
            rays.v_xyz = nullptr;
        }
        Rasterizer::ImageSettings image{w,h,bg.data_ptr<float>(),&rays};
        launch_graph::List list;
        recordFusedForward(cams,scene,image,geom,large,img,{},list);
        SS_IGS_CUDA(list.launchDirect(nullptr));
        check("empty RGB",get(rgb.data_ptr<float>()),.125);
        check("fused red",get(rgb.data_ptr<float>()+3*i),.5*(1-prefix)+.5*prefix*(.25+.125));
        check("fused T",get(rays.transmission+i),.5*prefix);
        put(rays.v_transmission+i,-.3f);
        if (depth) {
            check("fused range",get(rays.depth+i),objective(.03125)/.7);
            put(rays.v_depth+i,.7f);
        }
        auto map = igs::zeros({b*pixels},{});
        auto copy = igs::zeros({b*pixels},{});
        auto votes = igs::zeros({n,kDensificationStatsWords},{igs::kInt});
        auto sums = igs::zeros({n+1,2},{});
        put(map.data_ptr<float>()+i,3.f);
        image.detail = prepareDetail(map.data_ptr<float>(),copy.data_ptr<float>(),b*pixels,
                                     sums.data_ptr<float2>(),votes.data_ptr<DensificationStats>(),n,true);
        recordFusedBackward(cams,scene,image,geom,large,img,packed.data_ptr<uint32_t>(),
            g.data_ptr<float>(),absolute.data_ptr<float>(),op.data_ptr<float>(),
            stats_fused.data_ptr<float>(),__half_as_ushort(__float2half(.5f*kHalfColorScale)),list);
        SS_IGS_CUDA(list.launchDirect(nullptr));
        check("joint error",get(sums.data_ptr<float>()),3*(1-prefix));
        check("joint coverage",get(sums.data_ptr<float>()+3),.5*prefix);
        check("joint peak",get(&image.detail.stats[0].max_weight),.03125);
        const auto photo_loss = [](double a) {
            const double rem = std::pow(1.-a,64);
            const double front = .5*.5-.25*.25+.125*.125;
            const double back = .5*(.25+.125)-.25*(.5+.25)+.125*(.75+.5);
            return front*(1-rem)+.5*rem*back;
        };
        const auto geometry_loss = [&](double a) {
            return -.3*.5*std::pow(1.-a,64)+(depth ? objective(a) : 0.);
        };
        const auto derivative = [&](auto loss_fn) {
            return .03125*(loss_fn(.03125+e)-loss_fn(.03125-e))/(2*e);
        };
        const double photo = derivative(photo_loss), geometry = derivative(geometry_loss);
        check("joint opacity",get(op.data_ptr<float>()),(photo+geometry)/.5);
        for (int k=0; k<2; ++k) {
            const double scale = .5*std::log(2.)*(k ? h : w);
            check("joint screen",get(grad+k),scale*(photo+geometry));
            check("joint absolute",get(absolute.data_ptr<float>()+2*n+k),
                  scale*(std::abs(photo)+std::abs(geometry)));
        }
        for (int k=2; k<5; ++k) check("joint conic",get(grad+k),-.5*(photo+geometry));
        for (int c=0; c<3; ++c) {
            check("front RGB gradient",get(grad+5+c),(1-prefix)*incoming[c]);
            check("back RGB gradient",get(grad+13+c),.5*prefix*incoming[c]);
        }
        check("joint xyz",get(xyz.data_ptr<float>()+2),depth ? .7*(1-prefix)/(1-.5*prefix) : 0.);
        check("frequency hit",get(stats_fused.data_ptr<float>()+n*kCov2DDepthFloats+kCov2DMaxTHit),1.);
    }
    for (int d = 0; d <= 3; ++d) checkScaleLimits(d);
    checkLongSchedule();
    checkRgbCache();
    checkBatchRelease();
    checkPosition(false);
    checkPosition(true);
    checkPosition(true,true);
    checkPosition(false,false,false);
    checkAccumulation();
    for (bool fish : {false,true}) for (bool rays : {false,true}) checkCompact(fish,rays);
    for (bool depth : {false,true}) {
        checkSubpixelProjection(depth);
        checkFisheyeProjection(depth);
    }
    checkFrequencyPruning();
    std::puts("InstantGS SH degrees, ray gradients, scale limits and long schedules passed");
}
