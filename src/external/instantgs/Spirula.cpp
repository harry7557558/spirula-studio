// Native per-step integration of InstantGS. Adapted from the training schedule,
// point initialization and step dispatch of InstantGS (Apache-2.0).
#include "backend/api/Instant.h"
#include "core/Env.h"
#include "common/cuda.h"
#include "data/Knn.h"
#include "CameraPrune.h"
#include "core/HostMemory.h"
#include "config/InstantSchedule.h"
#include "training/training.h"
#include "training/refinement.h"
#include "training/knn.h"
#include "rasterizer/rasterizer.h"
#include "tensors.h"
#include <climits>
#include <new>
#include <optional>
#include <unordered_map>

namespace instantgs {
void suppressIsolatedSeeds(const float* centres, int count, const float* xyz, int n,
                           float extent, const float* mean_d2, float* logits) {
    if (count < 4 || n < 256 || !(extent > 0)) return;
    std::vector<float> distances(n);
    SS_IGS_CUDA(cudaMemcpy(distances.data(), mean_d2, n*sizeof(float), cudaMemcpyDeviceToHost));
    std::vector<float> sample(std::min(n, 8192));
    for (size_t i=0; i<sample.size(); ++i)
        sample[i] = distances[i*size_t(n)/sample.size()];
    std::sort(sample.begin(),sample.end());
    // Require both unusually sparse neighbours and a large angular gap at a training lens.
    const float limit = std::max({.03f*.03f*extent*extent, 36.f*sample[sample.size()/2],
                                  sample[19*sample.size()/20]});
    knn::KdTree3 cameras(centres,count);
    std::vector<int> drop;
    for (int i=0; i<n; ++i) {
        if (distances[i] <= limit) continue;
        float d2;
        if (cameras.nearest_within(xyz+3*i,distances[i]/(.12f*.12f),&d2) >= 0)
            drop.push_back(i);
        if (drop.size() > size_t(n/10)) return;
    }
    if (drop.empty()) return;
    // Keep seed indices aligned until the first density event compacts the model.
    SS_IGS_CUDA(cudaMemcpy(distances.data(), logits, n*sizeof(float), cudaMemcpyDeviceToHost));
    for (int i : drop) distances[i] = -16.f;
    SS_IGS_CUDA(cudaMemcpy(logits, distances.data(), n*sizeof(float), cudaMemcpyHostToDevice));
}

igs::Tensor cameraTree(const float* centres, int count, const float* positions, int n, float extent) {
    if (count < 4 || n < 256 || !(extent > 0)) return {};
    knn::KdTree3 seeds(positions, n);
    std::vector<float4> spheres;
    spheres.reserve(count);
    for (int i = 0; i < count; ++i) {
        const float* p = centres + 3*i;
        float d2[16];
        if (seeds.query(p, -1, 16, d2) != 16) continue;
        // A few bad SfM tracks can sit on the camera path. Bound clearance in scene units.
        const float r = std::min(.45f * std::sqrt(d2[15]), .08f * extent);
        if (r > 0 && std::isfinite(r)) spheres.push_back(make_float4(p[0],p[1],p[2],r));
    }
    if (spheres.empty()) return {};
    std::vector<CameraNode> nodes;
    nodes.reserve(2*spheres.size()-1);
    // Preorder layout lets a GPU thread skip a subtree without a stack.
    auto build = [&](auto& self, int first, int last) -> void {
        const int index = int(nodes.size());
        const float4 s = spheres[first];
        if (last-first == 1) {
            nodes.push_back({{s.x,s.y,s.z},index+1,{},s.w*s.w});
            return;
        }
        float3 lo{s.x,s.y,s.z}, hi = lo;
        for (int j=first; j<last; ++j) {
            const auto v = spheres[j];
            lo = {std::min(lo.x,v.x-v.w),std::min(lo.y,v.y-v.w),std::min(lo.z,v.z-v.w)};
            hi = {std::max(hi.x,v.x+v.w),std::max(hi.y,v.y+v.w),std::max(hi.z,v.z+v.w)};
        }
        const float x = hi.x-lo.x, y = hi.y-lo.y, z = hi.z-lo.z;
        auto key = [&](float4 v) { return x >= y && x >= z ? v.x : y >= z ? v.y : v.z; };
        const int mid = first + (last-first)/2;
        std::nth_element(spheres.begin()+first,spheres.begin()+mid,spheres.begin()+last,
                         [&](float4 a,float4 b) { return key(a)<key(b); });
        nodes.push_back({lo,0,hi,0.f});
        self(self,first,mid);
        self(self,mid,last);
        nodes[index].next = int(nodes.size());
    };
    build(build,0,int(spheres.size()));
    igs::Tensor result({int64_t(nodes.size()*sizeof(CameraNode))}, {igs::kByte});
    SS_IGS_CUDA(cudaMemcpy(result.data_ptr(),nodes.data(),result.nbytes(),cudaMemcpyHostToDevice));
    return result;
}

void boundScales(float*, int, float, float);
void initializeShape(int, float3*, float4*, const float*, float, float, uint64_t);
void recordUnpack(launch_graph::List&, float*, void*, int, int, int);
void convertPixels(float*, void*, int, int, int, bool);
void recordRgbLoss(launch_graph::List&, const void*, int, const uint8_t*, float*, int, int, int,
                   float, float, float, float*);
void gatherBatch(const uint8_t* const*, uint8_t*, int, int, const float*, const float*, const float*,
                 const int32_t*, float*);
void planarTarget(const void*, int, uint8_t*, int, int);
namespace {
using spirula::InstantOptions;
using spirula::InstantWorld;
using igs::Tensor;
static_assert(kShMaxDegree == spirula::InstantSchedule::max_sh_degree);

Tensor upload(const float* host, igs::Shape shape) {
    Tensor t(shape, {});
    SS_IGS_CUDA(cudaMemcpy(t.data_ptr(), host, t.nbytes(), cudaMemcpyHostToDevice));
    return t;
}

std::vector<double> rates(int steps, double first, double last, int horizon = 0, int first_step = 0) {
    std::vector<double> v(steps + 1);
    if (horizon <= 0) horizon = steps;
    for (int i = 0; i <= steps; ++i)
        v[i] = first > 0. && last > 0. ? first * std::pow(last / first, double(std::clamp(i-first_step,0,horizon))/horizon) : first;
    return v;
}

CompiledSchedule compile(const InstantOptions& o) {
    SS_IGS_CHECK(o.steps > 0 && o.steps < INT_MAX, "invalid schedule length");
    // During initialization both schedule copies coexist with the three learning-rate arrays and Adam table.
    constexpr size_t peak_per_step = 2 * (sizeof(DensityStep) + sizeof(IterationSettings))
        + 3 * sizeof(double) + sizeof(AdamStepRates);
    const size_t available = spirula::availableRamBytes();
    if (available && size_t(o.steps + 1) > available / peak_per_step)
        throw std::bad_alloc();
    const spirula::InstantSchedule plan("instantgs", o.steps);
    CompiledSchedule c{};
    auto& d = c.density_plan;
    auto& density = c.density;
    d.steps.resize(o.steps+1);
    c.settings.steps.resize(o.steps+1);
    density.structure = {{1e-5, .8, .8, .0002, .0002, .001*o.extent, .5}, .6, .7, 1., 1.};
    const bool rgb = plan.long_run() && o.rgb_views > 0;
    if (plan.long_run()) density.structure.selection.min_prune_views = rgb ? 2 : 3;
    const float split_scale = std::min(.005f * o.extent, .5f * o.max_scale);
    density.long_axis = {.00075, std::log(split_scale), .45, .8, 1., .005};
    density.opacity_reset_decay = .9;
    density.prune_min_opacity = plan.long_run() ? o.refine.min_opacity : .05;
    const bool wide = o.fisheye_count > 0 && plan.long_run();
    if (plan.long_run()) {
        // One child sigma of offset keeps the parent centre covered on smooth surfaces.
        density.long_axis.densify_child_shrink = .5;
        density.long_axis.densify_child_offset = .5;
        density.long_axis.other_axis_scale = .85;
        density.long_axis.min_parent_opacity = o.refine.min_split_opacity;
        density.long_axis.min_support = wide || rgb ? 2 : 1;
        density.long_axis.densify_prune_min_opacity = density.prune_min_opacity;
        if (wide) density.opacity_reset_decay = .7;
    }
    constexpr int end = 700;
    const int stop = plan.long_run() ? std::min(o.refine.stop,rgb ? plan.at(end) : plan.split_end()) : plan.split_end();
    const int start = plan.long_run() ? std::min(o.refine.start,plan.at(40)-1) : 0;
    const int every = rgb && o.refine_every > 0
        ? 4 * std::min(o.refine_every, plan.at(10)) : std::min(o.refine_every,plan.at(20));
    for (int i = 1; i < stop; ++i) {
        if (!plan.axis_split(i,every,start)) continue;
        d.steps[i].kind = DensityKind::LongAxis;
        density.densification_stats_until_iter = i;
    }
    for (int j = 200; j < end; j += 200) {
        int i = plan.at(j);
        if (!i || i >= stop || i <= start || (plan.long_run() && o.refine_every <= 0)) continue;
        d.steps[i].kind = DensityKind::StructureWithOptimizerPrune;
        d.steps[i].optimizer_prune_fraction = .25;
        d.last_optimizer_prune = density.structure_stats_until_iter = i;
        density.densification_stats_until_iter = std::max<int64_t>(i, density.densification_stats_until_iter);
        if (j+50 < end && plan.at(j+50) < stop) d.steps[plan.at(j+50)].opacity_decay_placement = OpacityDecayPlacement::Standalone;
    }
    for (int j : {500, 750})
        if (plan.at(j)>0 && (!plan.long_run() || (o.refine_every > 0 && plan.at(j)>start && plan.at(j)<(rgb ? o.refine.stop : stop))))
            d.steps[plan.at(j)].opacity_prune = true;
    for (int i=1; i<=o.steps; ++i) {
        auto& ev = d.steps[i];
        const bool structure = isStructure(ev.kind), axis = ev.kind == DensityKind::LongAxis;
        if (axis && (plan.long_run() || ev.opacity_prune)) ev.kind = DensityKind::LongAxisWithOpacityGate;
        if (ev.opacity_decay_placement != OpacityDecayPlacement::None) {
            if (structure) ev.opacity_decay_placement = OpacityDecayPlacement::AfterStructureCap;
            else if (axis) ev.opacity_decay_placement = OpacityDecayPlacement::DuringLongAxisRebind;
        }
        ev.invalidates_tile_order = structure || ev.opacity_prune;
        ev.moves_gaussians = ev.invalidates_tile_order || axis;
        ev.scheduled = ev.moves_gaussians || ev.opacity_decay_placement != OpacityDecayPlacement::None;
        ev.reuse_morton_order_if_unchanged = structure || axis;
        auto& settings = c.settings.steps[i];
        settings.collect_densification_stats = i <= density.densification_stats_until_iter;
        settings.collect_frequency_stats = i <= density.structure_stats_until_iter && i % plan.frequency_period() == 0;
        settings.use_sparse_adam = true;
    }
    return c;
}

class Core final : public spirula::InstantCore {
    InstantOptions options;
    const spirula::InstantSchedule timing;
    const bool warm;
    CompiledSchedule schedule;
    std::unique_ptr<TrainingState> state;
    InstantWorld finished{};
    TrainingDrawArgs draw;
    Tensor clearance;
    Tensor transforms, rgb, transmission, grad, rotation, detail_scratch, detail_pixels;
    Tensor ray_images, ray_xyz, totals, batch_grad, batch_sh;
    Tensor packed_grad, packed_color, camera_storage, projection_slots;
    unsigned projection_peak = 0;
    const int packing = [] {
        const char* v = spirula::env("INSTANTGS_PACKED");
        return v ? int(*v != '0') : -1;
    }();
    int offset = 0, total_views = 0, pending = 0;
    static Tensor prefix(Tensor& storage, int64_t count, igs::TensorOptions opt = {}) {
        if (!storage.defined() || storage.numel() < count) {
            storage.reset();
            storage = Tensor({count}, opt);
        }
        return storage.narrow(0, 0, count);
    }
    std::optional<TrainingForwardResult> frame;
    TrainingCall* call = nullptr;
    FreqCameras freq;
    int current = 0, b = 0, w = 0, h = 0;
    bool changed = false, first_density = true;
    std::vector<float> matrices;
    bool dirty = true;
    std::vector<int32_t> view_ids;
    std::unordered_map<int32_t,Tensor> targets;
    unsigned precompute_mask = 0, release_mask = 0;
    struct Tile {
        int id = -1, epoch = -1, slot = 0;
        Tensor order;
    };
    int epoch = 0;
    std::unordered_map<int,Tile> tiles;
    std::array<Tile*,8> active{};
    struct Map { int id; Tensor data; };
    std::unordered_map<int,Map> structures;

    // A hash collision only costs a cache miss. Two views must never write a shared slot.
    void prepareTiles() {
        static const bool reuse = [] {
            const char* v = spirula::env("INSTANTGS_TILE_ORDER");
            return !v || v[0] != '0';
        }();
        const int words = 2*horizontalTiles(w)*verticalTiles(h);
        const int capacity = std::max(1, (32<<20)/(4*words));
        draw.tile_caches.resize(b);
        call->tile_cache_states = {};
        for (int i=0;i<b;++i) {
            const int id = view_ids.empty() || !reuse ? -1 : view_ids[i];
            Tile* t = &tiles[id < 0 ? -1-i : id%capacity];
            if (std::find(active.begin(),active.begin()+i,t)!=active.begin()+i)
                t = &tiles[-1-i];
            active[i] = t;
            if (!t->order.defined()) t->order = Tensor({words},{igs::kInt});
            draw.tile_caches[i] = t->order;
            if (id < 0 || t->id != id) {
                t->id = id;
                t->epoch = -1;
            }
            const int kind = t->epoch < 0 ? kTileOrderNone : t->epoch == epoch ? kTileOrderReady : kTileOrderStale;
            call->tile_cache_states.entries[i] = encodeTileOrder(kind,t->slot);
        }
    }

    void prepareMaps(const void* target, int element_bytes) {
        const int capacity = (64<<20)/(2*h*w);
        // A map evicted before its first probe costs a full pyramid and a transfer.
        if (!draw.freq_statistics && (!precompute_mask || options.refine.training_views > capacity)) return;
        std::array<Tensor,8> available;
        StructureCameraGroups::ImageStack stack;
        for (int i=0;i<b;++i) {
            if (!draw.freq_statistics && (!capacity || !(precompute_mask & (1u<<i)))) continue;
            const int id = view_ids.empty() ? -1 : view_ids[i];
            if (capacity && id >= 0) {
                auto it = structures.find(id%capacity);
                if (it != structures.end() && it->second.id == id) {
                    available[i] = it->second.data;
                    if (release_mask & (1u<<i)) structures.erase(it);
                    continue;
                }
            }
            stack.image_indices.push_back(i);
            stack.cameras.push_back(i);
        }
        if (!stack.cameras.empty()) {
            stack.images = Tensor({b,3,h,w},{igs::kByte});
            planarTarget(target,element_bytes,stack.images.data_ptr<uint8_t>(),h*w,b);
            stack.output = Tensor({int(stack.cameras.size()),h,w},{igs::kHalf});
            StructureCameraGroups groups;
            groups.image_stacks.push_back(std::move(stack));
            for (auto& [i,map] : computeStructureTensors(groups)) {
                available[i] = map;
                const int id = view_ids.empty() ? -1 : view_ids[i];
                if (!capacity || id < 0 || (release_mask & (1u<<i))) continue;
                // Avoid retaining the entire stack for a single camera.
                if (groups.image_stacks.front().cameras.size() > 1) {
                    available[i] = Tensor({h,w},{igs::kHalf});
                    available[i].copy_(map);
                }
                structures[id%capacity] = {id,available[i]};
            }
        }
        if (draw.freq_statistics) {
            freq.centres = draw.centres;
            for (int i=0;i<b;++i) {
                freq.maps.push_back(available[i]);
                freq.seed_hashes.push_back(freqSeedHash(options.seed ^ (uint64_t(current)*std::max(8,total_views)+offset+i)));
                freq.view_rotations.push_back(rotation.select(0,i));
            }
        }
    }

    void views(const int32_t* ids, unsigned precompute, unsigned release,
               int begin, int total) override {
        offset = begin;
        total_views = total ? total : b;
        SS_IGS_CHECK(offset == pending && offset + b <= total_views, "invalid pass range");
        view_ids.assign(ids, ids+b);
        precompute_mask = precompute;
        release_mask = release;
    }
    bool stage_rgb(const uint8_t* host, uint8_t* device, const float* vm, const float* k,
                   const float* distortion, float* cameras) override {
        const uint8_t* images[8];
        const size_t bytes = size_t(w) * h * 3;
        if (!options.rgb_cache_bytes || options.rgb_views <= 0 || view_ids.size() != size_t(b) ||
            bytes > options.rgb_cache_bytes / options.rgb_views) return false;
        for (int i = 0; i < b; ++i) {
            auto it = targets.find(view_ids[i]);
            if (it == targets.end()) {
                if (targets.size() >= size_t(options.rgb_views)) return false;
                Tensor image({int64_t(bytes)}, {igs::kByte});
                SS_IGS_CUDA(cudaMemcpyAsync(image.data_ptr(), host + i*bytes, bytes, cudaMemcpyHostToDevice));
                it = targets.emplace(view_ids[i],std::move(image)).first;
            }
            images[i] = it->second.data_ptr<uint8_t>();
        }
        gatherBatch(images,device,int(bytes),b,vm,k,distortion,view_ids.data(),cameras);
        return true;
    }
    InstantWorld parameters() override {
        if (!state) return finished;
        auto& p = state->parameters;
        return {p.xyz.data_ptr<float>(), p.rotation.data_ptr<float>(), p.scaling.data_ptr<float>(),
                p.opacity.data_ptr<float>(), p.dc.data_ptr<float>(), nullptr};
    }
    void releaseRasterScratch() {
        auto& s = *state;
        launchPendingIteration(s.execution);
        s.execution.graph.clear();
        CudaRasterizer::invalidateSortLookbackReuse();
        auto& r = s.buffers;
        for (auto* t : {&r.geom, &r.projected_grads, &r.cov_buffer, &r.binning, &r.sample})
            t->set_(t->new_empty({0}));
        projection_peak = 0;
    }

    void trim_for_checkpoint() override {
        if (!state || frame || pending) return;
        // No camera gradients are live between optimizer steps.
        for (auto* t : {&batch_grad, &batch_sh, &projection_slots, &detail_scratch, &detail_pixels})
            t->reset();
        releaseRasterScratch();
        igs::trimPool();
    }

    void snapshot(InstantWorld world) override {
        if (!dirty) return;
        const auto& p = state->parameters;
        const int n = int(p.xyz.size(0));
        SS_IGS_CHECK(n > 0 && n <= options.capacity, "invalid Gaussian count ", n);
        auto copy = [](float* dst, const Tensor& t) {
            SS_IGS_CUDA(cudaMemcpyAsync(dst, t.data_ptr(), t.nbytes(), cudaMemcpyDeviceToDevice));
        };
        copy(world.xyz, p.xyz);
        copy(world.quats, p.rotation);
        copy(world.scales, p.scaling);
        copy(world.opacity, p.opacity);
        copy(world.dc, p.dc);
        if (options.degree > 0)
            STORAGE::readFeatures(p.sh_rest.data_ptr<int8_t>(), nullptr, n, world.sh, nullptr,
                                  shRestCoefficients(options.degree));
        dirty = false;
    }

    const bool detail = [] {
        const char* v = spirula::env("INSTANTGS_DETAIL");
        return !v || v[0] != '0';
    }();
    Refinement refinement;
    float dead_weight = options.refine.min_weight;

    const bool compact = [] {
        const char* v = spirula::env("INSTANTGS_COMPACT");
        return !v || v[0] != '0';
    }();

    const bool fuse_rays = [] {
        const char* v = spirula::env("INSTANTGS_FUSED_RAYS");
        return !v || v[0] != '0';
    }();

public:
    Core(const InstantOptions& o, InstantWorld world) : options(o),
        timing("instantgs", o.steps), warm(o.gaussians.dc != nullptr), schedule(compile(o)),
        refinement(timing, detail, warm || o.count >= o.capacity) {
        const int n = o.count;
        SS_IGS_CHECK(n >= (warm ? 1 : 4) && n <= o.capacity && o.positions &&
                     o.degree >= 0 && o.degree <= kShMaxDegree, "invalid InstantGS seed count or degree");
        SS_IGS_CHECK(warm ? o.initial_log_scales && o.gaussians.quats && o.gaussians.opacity &&
                     (!o.degree || (o.gaussians.sh && world.sh)) : o.colors != nullptr, "incomplete InstantGS seed");
        CudaRasterizer::resetRasterizerState();
        const auto device = igs::deviceIndex();
        CudaRasterizer::setRenderBackground(device, 0, 0, 0);
        std::vector<CudaRasterizer::BackwardVariant> routes;
        for (int v=1; v<=8; ++v)
            for (bool abs : {false,true})
                for (bool stats : {false,true}) if (!stats || abs) routes.push_back({v,abs,stats});
        CudaRasterizer::prepareTrainingRoutes(device, routes);
        clearance = cameraTree(o.fisheye_centres, o.fisheye_count, o.positions, n, o.extent);
        options.fisheye_centres = nullptr;
        auto xyz = upload(o.positions, {n,3});
        const bool use_config = timing.long_run() && detail;
        STORAGE::InitialAttributes init;
        if (warm) {
            init.features_dc = upload(o.gaussians.dc, {n,1,3});
            init.opacity_logits = upload(o.gaussians.opacity, {n,1});
            init.rotations = upload(o.gaussians.quats, {n,4});
            init.scales = upload(o.initial_log_scales, {n,3});
            boundScales(init.scales.data_ptr<float>(), n, 0.f, std::log(o.max_scale));
            init.sh_rest = igs::zeros({wholeExponentBlocks(n),o.degree ? kShRestRows : 0}, {igs::kChar});
            const int coefficients = shRestCoefficients(o.degree);
            if (coefficients) {
                // The snapshot buffer is available as upload scratch until the first snapshot.
                SS_IGS_CUDA(cudaMemcpyAsync(world.sh, o.gaussians.sh, size_t(n)*coefficients*3*sizeof(float),
                                           cudaMemcpyHostToDevice));
                STORAGE::packFeatures(world.sh, init.sh_rest.data_ptr<int8_t>(), n, coefficients, nullptr);
            }
        } else {
            auto colors = upload(o.colors, {n,3});
            Tensor dist({n}, {}), scratch;
            SimpleKNN::knn(n, xyz.data_ptr<float3>(), dist.data_ptr<float>(), [&](size_t size) {
                scratch = Tensor({(int64_t)size}, {igs::kByte});
                return scratch.data_ptr<char>();
            }, nullptr, use_config);
            const bool full_seed = detail && timing.long_run() && n >= o.capacity;
            init = STORAGE::CreateFromPcdCUDA(colors,dist,1e-7,full_seed ? .1 : .2,0.28209479177387814,o.degree > 0);
            if (clearance.defined())
                suppressIsolatedSeeds(o.fisheye_centres,o.fisheye_count,o.positions,n,o.extent,
                                      dist.data_ptr<float>(),init.opacity_logits.data_ptr<float>());
            if (o.initial_log_scales) init.scales = upload(o.initial_log_scales, {n,3});
            if (use_config)
                initializeShape(n, init.scales.data_ptr<float3>(), init.rotations.data_ptr<float4>(),
                                o.initial_log_scales ? nullptr : dist.data_ptr<float>(),
                                o.scale_init, std::log(o.max_scale), o.seed);
            else
                boundScales(init.scales.data_ptr<float>(), n, o.initial_log_scales ? 0.f : std::log(o.scale_init),
                            std::log(o.max_scale));
        }
        GaussianParameters p{xyz,init.opacity_logits,init.scales,init.rotations,init.features_dc,
                             init.sh_rest.slice(0,0,n)};
        TrainingInputs in{};
        in.extent = o.extent;
        in.compact_box_mult = 1.f;
        in.freq_transmittance_threshold = .9;
        in.freq = {.4, .00002, .75, .1, 1.};
        in.schedule = schedule;
        in.sh_degree = std::make_shared<ActiveShDegree>();
        in.background = igs::zeros({3}, {});
        const auto& r = o.refine;
        const double dc = use_config ? r.dc_lr : .0025, sh = use_config ? r.sh_lr : .00065;
        const double opacity = r.opacity_lr;
        in.storage = createTrainingStorage(p, {.6,.6,.9985,1e-8,dc,sh,opacity,
            timing.long_run() ? int64_t(o.capacity) + o.capacity/10 : 0}, {true,true},
            std::min(o.capacity, std::max(65536, n*2)), rates(o.steps,1.6e-4*o.extent,5e-6*o.extent),
            rates(o.steps,r.scale_lr,r.scale_end,r.lr_steps,1),
            std::vector<double>(o.steps+1,r.rotation_lr));
        addInitialGaussians(*in.storage,warm ? o.degree : 0,false,o.positions);
        auto tail = std::make_shared<EmaSchedule>(schedule.ema_decay,schedule.density_plan.window_steps,256.);
        state = std::make_unique<TrainingState>(in,trainingGaussians(*in.storage),tail);
        state->optimizer.registerSh(state->sh_adam,n,state->adam);

        if (world.xyz) snapshot(world);
        options.positions = options.colors = options.initial_log_scales = nullptr;
        options.gaussians = {};
    }
    void cameras(int count, int width, int height, const float* vm, const float* k,
                 const float* fisheye) override {
        SS_IGS_CHECK(count > 0 && count <= 8 && width >= 8 && height >= 8, "invalid batch");
        if (width!=w || height!=h) {
            targets.clear();
            tiles.clear();
            structures.clear();
            draw.tile_caches.clear();
        }
        view_ids.clear();
        precompute_mask = release_mask = 0;
        w=width; h=height; b=count;
        offset = 0;
        total_views = b;
        auto& d = draw;
        d.image_height = h; d.image_width = w;
        matrices.assign(28*b, 0.f);
        d.image_indices.resize(b);
        d.tan_fovx.resize(b); d.tan_fovy.resize(b); d.centres.resize(b);
        d.fisheye.clear();
        if (fisheye) d.fisheye.assign(fisheye, fisheye + 8*b);
        for (int i=0;i<b;++i, vm+=16,k+=4) {
            SS_IGS_CHECK(k[0] > 0 && k[1] > 0 && std::isfinite(k[2]) && std::isfinite(k[3]), "invalid intrinsics");
            // Spirula locates pixel centres at i+0.5, InstantGS at i.
            d.centres[i] = make_float2(k[2]-.5f, k[3]-.5f);
            d.image_indices[i] = i;
            d.tan_fovx[i] = w/(2*k[0]); d.tan_fovy[i] = h/(2*k[1]);
            for (int r=0;r<4;++r) for (int c=0;c<4;++c)
                matrices[16*i+c*4+r] = vm[r*4+c];
            for (int r=0;r<3;++r) for (int c=0;c<3;++c) {
                matrices[16*b+3*i+c] -= vm[4*r+c]*vm[4*r+3];
                matrices[19*b+9*i+3*r+c] = vm[r*4+c];
            }
        }
        transforms = prefix(camera_storage, 28*b);
        SS_IGS_CUDA(cudaMemcpyAsync(transforms.data_ptr(),matrices.data(),transforms.nbytes(),cudaMemcpyHostToDevice));
        d.viewmatrix = transforms.slice(0,0,16*b);
        d.campos = transforms.slice(0,16*b,19*b);
        rotation = transforms.slice(0,19*b,28*b).view({b,3,3});
    }
    spirula::InstantFrame forward(int step, int degree, const void* target, int element_bytes,
                                  bool depth, bool alpha, float* sh_workspace) override {
        SS_IGS_CHECK(state, "training already completed");
        auto& s = *state;
        current = step+1;
        // Mapped buffers grow in place. Retire their old high water only at stage boundaries.
        const bool shrink = !offset && timing.long_run() &&
            (step == timing.at(200) || step == timing.full_resolution() || step == timing.structure_end());
        if (shrink) {
            releaseRasterScratch();
            igs::trimPool();
        } else if (!offset && step == schedule.density.structure_stats_until_iter && s.buffers.cov_buffer.numel()) {
            launchPendingIteration(s.execution);
            s.execution.graph.clear();
            s.buffers.cov_buffer.set_(s.buffers.cov_buffer.new_empty({0}));
        }
        auto& settings = schedule.settings.steps.at(current);
        const int n = s.parameters.xyz.size(0);
        const int cells = b*w*h;
        // Keep full bounds for structure measurements and final refinement.
        s.scene_args.compact_box_mult = !compact || settings.collect_frequency_stats || step >= timing.at(900)
            ? 1.f : step < timing.at(200) ? .5f : step < timing.full_resolution() ? .7f : .85f;
        draw.degree = std::clamp(degree, 0, options.degree);
        draw.abs_grad = settings.collect_densification_stats;
        draw.detail = {};
        draw.freq_statistics = settings.collect_frequency_stats;
        const int64_t packed = int64_t(b)*3*((h+1)/2)*w*2;
        const int64_t color_words = fuse_rays && (depth || alpha) ? 0 : packed;
        if (!rgb.defined() || rgb.numel()<3*cells) {
            rgb = Tensor({3*cells}, {});
            transmission = igs::zeros({cells}, {});
        }
        grad = prefix(packed_grad, packed, {igs::kHalf});
        draw.color_buffer = prefix(packed_color, color_words, {igs::kHalf});
        auto& rays = draw.rays;
        rays = {};
        if (depth || alpha) {
            const int64_t size = int64_t(cells)*(depth ? 3 : 1);
            if (!ray_images.defined() || ray_images.numel() < size) ray_images = Tensor({size}, {});
            rays.transmission = transmission.data_ptr<float>();
            rays.v_transmission = ray_images.data_ptr<float>();
            if (depth) {
                rays.depth = rays.v_transmission + cells;
                rays.v_depth = rays.depth + cells;
                if (!ray_xyz.defined() || ray_xyz.numel() < 3*n) ray_xyz = Tensor({3*n}, {});
                rays.v_xyz = ray_xyz.data_ptr<float3>();
                SS_IGS_CUDA(cudaMemsetAsync(rays.v_xyz, 0, sizeof(float3)*n));
            }
            if (fuse_rays) rays.rgb = rgb.data_ptr<float3>();
        }
        prepareMaps(target,element_bytes);
        if (s.adam.registered_model != &s.adam_tensors || s.adam.registered_gaussians != n)
            s.optimizer.registerGaussians(s.adam_tensors,n,s.adam);
        if (!offset) {
            // The engine can discard or borrow the previous snapshot at the first pass.
            dirty = true;
            refinement.advance(timing, current, n, options.capacity);
            call = &bindTrainingStep(s.execution,s.optimizer,{true,current,settings.entropy_weight,
                draw.abs_grad ? s.statistics.densification_statistics : Tensor{}, 0.f,
                refinement.rates(s.adam, timing, current, s.storage.moments_zeroed_step)});
            call->scene = &s.scene_args;
            call->draw = &draw;
            auto& adam = s.optimizer.step;
            adam.total_views = total_views;
            if (total_views > b) {
                int64_t grad_words = 15LL*n + (n+3)/4;
                if (options.degree && !sh_workspace && draw.degree < 2) {
                    // Reuse the allocation for the paired SH moment and exponent gather.
                    constexpr int bytes = ADAM::sh_rest::kStateRows * sizeof(int) + ADAM::sh_rest::kExponentRows;
                    grad_words = std::max<int64_t>(grad_words, wholeExponentBlocks<int64_t>(n) * bytes / sizeof(float));
                }
                auto* data = prefix(batch_grad, grad_words).data_ptr<float>();
                auto* planes = reinterpret_cast<float4*>(data);
                adam.batch = {planes, planes+n, planes+2*n, data+12*n,
                              reinterpret_cast<unsigned char*>(data+15*n)};
                if (draw.degree) {
                    const int64_t words = int64_t(n)*3*shRestCoefficients(draw.degree);
                    if (sh_workspace) batch_sh.reset();
                    adam.batch_sh = sh_workspace ? reinterpret_cast<float3*>(sh_workspace)
                                                 : prefix(batch_sh, words).data_ptr<float3>();
                }
            }
        }
        auto& adam = s.optimizer.step;
        // A later pass that needs a decoded snapshot must first preserve earlier SH contributions.
        if (offset && draw.degree && !sh_workspace && adam.batch_sh !=
            (batch_sh.defined() ? batch_sh.data_ptr<float3>() : nullptr)) {
            const int64_t words = int64_t(n)*3*shRestCoefficients(draw.degree);
            auto* dst = prefix(batch_sh, words).data_ptr<float3>();
            SS_IGS_CUDA(cudaMemcpyAsync(dst, adam.batch_sh, words*sizeof(float), cudaMemcpyDeviceToDevice));
            adam.batch_sh = dst;
            dirty = true;
        }
        adam.first = offset == 0;
        adam.partial = offset + b < total_views;
        prepareTiles();
        // Resolve pair capacity before handing color to the external loss. Never replay a loss or Adam update.
        auto& rows = s.scene_args.rows;
        rows = {};
        const unsigned dense = unsigned(b)*n;
        if (packing > 0 || (packing < 0 && dense >= 65536)) {
            auto* slots = prefix(projection_slots, int64_t(dense)+1, {igs::kInt}).data_ptr<unsigned>();
            rows = {slots, slots+dense, std::min(dense,std::max(1u+dense/64, projection_peak))};
        }
        bool unpacked = false;
        for (int retry=0;;++retry) {
            if (rows.slots) SS_IGS_CUDA(cudaMemsetAsync(rows.counter,0,sizeof(unsigned)));
            SS_IGS_CHECK(retry<8, "pair capacity did not converge");
            frame.emplace(trainingForward(s.execution,*call,false));
            auto& list = s.execution.list;
            unpacked = !rays.rgb && !list.empty() && list.count < launch_graph::kMaxRecords;
            if (unpacked) {
                const int first = list.count;
                recordUnpack(list,rgb.data_ptr<float>(),draw.color_buffer.data_ptr(),h,w,b);
                list.setDependencies(first, launch_graph::recordBit(frame->context.render_record));
            }
            launchPendingIteration(s.execution);
            const bool pair_overflow = CudaRasterizer::checkPairOverflow() >= 0;
            if (pair_overflow) CudaRasterizer::clearPairOverflow(nullptr);
            if (rows.slots) {
                const unsigned visible = CudaRasterizer::visibleProjections(b,frame->context.pair_slot);
                if (visible > rows.capacity) {
                    SS_IGS_CHECK(visible <= dense, "invalid visible projection count");
                    rows.capacity = std::min(dense,visible + visible/8);
                    projection_peak = std::max(projection_peak,rows.capacity);
                    continue;
                }
            }
            if (!pair_overflow) break;
        }
        for (int i=0;i<b;++i) {
            auto& tile = *active[i];
            if (tile.epoch != epoch) {
                tile.slot ^= 1;
                tile.epoch = epoch;
            }
        }
        if (!rays.rgb) {
            if (!unpacked) convertPixels(rgb.data_ptr<float>(),draw.color_buffer.data_ptr(),h,w,b,false);
            if (rays.transmission) renderRayChannels(frame->context);
        }
        return {rgb.data_ptr<float>(), transmission.data_ptr<float>(), rays.depth};
    }

    void rgb_loss(const void* pixels, int bytes, const uint8_t* target, float* gradient,
                  float l1, float l2, float ssim, float* metrics) override {
        SS_IGS_CHECK(bytes == 2 || bytes == 4, "unsupported RGB format");
        if (!totals.defined()) totals = Tensor({3},{});
        SS_IGS_CUDA(cudaMemsetAsync(totals.data_ptr(),0,totals.nbytes()));
        auto& execution = state->execution;
        SS_IGS_CHECK(execution.list.empty(), "pending kernels before image loss");
        recordRgbLoss(execution.list,pixels,bytes,target,gradient,b,h,w,l1,l2,ssim,totals.data_ptr<float>());
        launchIteration(execution);
        SS_IGS_CUDA(cudaMemcpy(metrics,totals.data_ptr(),totals.nbytes(),cudaMemcpyDeviceToHost));
        for (int i=0;i<3;++i) metrics[i] /= float(b*h*w*3);
    }

    bool wants_error_map() const override {
        return draw.abs_grad && refinement.sample(current);
    }

    void gradient(const float* g, const float* depth, const float* t, const float* error_map) override {
        if (error_map && draw.abs_grad) {
            auto scratch = prefix(detail_scratch, 2*(state->parameters.xyz.size(0)+1));
            auto* stats = state->statistics.densification_statistics.data_ptr<DensificationStats>();
            static const bool reference = spirula::env_on("INSTANTGS_REFERENCE_DETAIL");
            if (reference) {
                accumulateDetail(frame->context,error_map,scratch.data_ptr<float2>(),stats,
                                 offset == 0,offset+b == total_views,current);
            } else {
                auto pixels = prefix(detail_pixels,int64_t(b)*w*h);
                draw.detail = prepareDetail(error_map,pixels.data_ptr<float>(),b*w*h,scratch.data_ptr<float2>(),
                                            stats,state->parameters.xyz.size(0),offset == 0);
            }
        }
        convertPixels(const_cast<float*>(g),grad.data_ptr(),h,w,b,true);
        // The engine can reuse its image gradient arena during PCA.
        const size_t bytes = size_t(b)*h*w*sizeof(float);
        if (draw.rays.transmission)
            SS_IGS_CUDA(cudaMemcpyAsync(draw.rays.v_transmission, t, bytes, cudaMemcpyDeviceToDevice));
        if (draw.rays.depth)
            SS_IGS_CUDA(cudaMemcpyAsync(draw.rays.v_depth, depth, bytes, cudaMemcpyDeviceToDevice));
    }

    void finishPass() {
        auto& s = *state;
        s.optimizer.step.ray_xyz = draw.rays.v_xyz;
        backwardAndApplyAdam(s.execution,frame->context,frame->projected_grads,grad,s.optimizer);
        if (draw.detail.errors && offset + b == total_views) finishDetail(draw.detail,current);
        if (draw.freq_statistics) {
            int n = s.parameters.xyz.size(0);
            auto stats = geometryStatistics(s.scene_args.geomBuffer,frame->context.cov2D_depth,b,n);
            auto projected = projectedGradTensor(frame->projected_grads,1,s.scene_args.rows.size(b*n));
            UpdateFreqStatsCUDA(*call,freq,draw.tan_fovx,draw.tan_fovy,s.freq_settings,
                                stats,s.parameters,projected,grad,s.statistics,s.probes,total_views);
        }
        freq = {};
        if (current >= schedule.density.structure_stats_until_iter) structures.clear();
        if (s.optimizer.step.partial) launchPendingIteration(s.execution);
        else completeTrainingStep(s.execution,s.optimizer);
        frame.reset();
    }
    void accumulate() override {
        SS_IGS_CHECK(state->optimizer.step.partial, "expected another camera pass");
        finishPass();
        pending = offset + b;
    }

    bool topology_changed() const override { return changed; }

    int update(InstantWorld g, const float* extra_opacity, spirula::InstantLoss loss,
               InstantWorld world) override {
        auto& s = *state;
        auto& step = s.optimizer.step;
        const int64_t count = s.parameters.xyz.size(0);
        // Per-pixel normalization can put fine DC gradients below the geometry Adam epsilon.
        step.dc_eps = refinement.dcEpsilon(step.eps);
        step.moment_history = options.refine.per_splat_bias
            ? s.statistics.densification_statistics.data_ptr<DensificationStats>() : nullptr;
        step.moments_zeroed_step = static_cast<unsigned>(s.storage.moments_zeroed_step);
        step.reg_rendered_only = options.refine.reg_rendered_only;
        if (loss.scale_lr >= 0.f) step.scale_step = loss.scale_lr;
        if (loss.mean_lr >= 0.f) step.xyz_step = loss.mean_lr;
        if (loss.rotation_lr >= 0.f) step.rotation_step = loss.rotation_lr;
        if (loss.opacity_lr >= 0.f) step.opacity_step = loss.opacity_lr;
        step.screen_limit = options.screen_limit;
        step.screen_penalty = std::max(0.f, options.screen_penalty);
        const int clip_step = current - 1;
        const bool clip = !step.screen_penalty || options.refine_every <= 0 || clip_step % options.refine_every == 0;
        step.max_log_scale = clip ? std::log(options.max_scale) : INFINITY;
        step.max_log_screen_shrink = clip ? std::log(std::max(1.f, options.screen_clip_hardness)) : 0.f;
        const float n = float(count);
        loss.opacity /= n;
        loss.scale /= n;
        loss.shape /= n;
        loss.rank /= n;
        loss.rank3 /= n;
        loss.quat /= n;
        step.reg = loss;
        SS_IGS_CHECK(!step.partial, "incomplete camera batch");
        pending = 0;
        step.dc_reg = 2.f * loss.dc / 3.f;
        step.sh_reg = 2.f * loss.sh / (3.f * count);
        step.aux_xyz = g.xyz;
        step.aux_rot = g.quats;
        step.aux_scale = g.scales;
        step.aux_opacity = extra_opacity;
        step.geometry_opacity = g.opacity;
        step.aux_dc = g.dc;
        step.aux_sh = g.sh;
        step.aux_sh_stride = shRestCoefficients(options.degree);
        step.dc_only = options.degree == 0;
        finishPass();
        const auto& plan = schedule.density_plan;
        // Imported coefficients above the active warmup degree must follow every reorder.
        const int stored_degree = warm ? options.degree : draw.degree;
        auto event = plan.event(current,stored_degree,s.density_settings);
        changed = event && event->plan.moves_gaussians;
        if (event) {
            // The default stream has consumed all gradients before Morton reordering.
            auto& workspace = s.storage.reorder_workspace;
            workspace = batch_grad;
            if (batch_sh.defined() && (!workspace.defined() || batch_sh.numel() > workspace.numel()))
                workspace = batch_sh;
            if (s.buffers.binning.nbytes() > (workspace.defined() ? workspace.nbytes() : 0)) {
                // Reordering writes from byte zero, including the pair and large-splat counters.
                CudaRasterizer::invalidateBinningCounterReuse();
                workspace = s.buffers.binning;
            }
            const int64_t words = int64_t(options.capacity)*3*shRestCoefficients(options.degree);
            if (world.sh && words && (!workspace.defined() || words*4 > workspace.nbytes())) {
                workspace = Tensor({0}, {});
                workspace.adopt(world.sh, nullptr, [](void*) {});
                workspace.resizeMapped(words);
            }
            // The last split still reorders Adam history, even after gradient collection ends.
            event->retained_statistics.densification = true;
            auto density = s.density_settings;
            if (timing.long_run()) {
                const auto& r = options.refine;
                const int epoch_steps = (r.training_views + total_views - 1) / total_views;
                density.relocation = {int(std::round(double(r.dead_epochs)*epoch_steps)),
                    r.max_dead_fraction > 0 ? int(count*r.max_dead_fraction) : int(count),
                    detail && r.by_weight ? dead_weight : 0.f, r.by_opacity || !detail};
                const double blend = refinement.strength();
                density.long_axis.densify_child_opacity_scale =
                    std::lerp(.9, double(splitOpacity(options.refine.split_opacity, current)), blend);
                density.long_axis.min_parent_opacity *= blend;
                const double pressure = timing.budget_pressure(s.storage.gaussian_count, options.capacity);
                if (options.rgb_views) {
                    // Rank candidates within each round. Structure probes get more room than axial splits.
                    const int divisor = isStructure(event->plan.kind) ? 5 : 16;
                    density.max_new_splats = std::max(1024, int(count) / divisor);
                } else {
                    event->plan.optimizer_prune_fraction *= .1;
                }
                // Relocation replaces dead rows one for one. Only net growth consumes free slots.
                const int room = std::max(0, options.capacity - int(count));
                density.max_new_splats = density.max_new_splats < 0 ? room : std::min(density.max_new_splats,room);
                if (pressure > 0.) {
                    density.structure.selection.importance_score_threshold = 1.;
                    density.structure.structure_child_scale_power = .5;
                    density.long_axis.min_support = 2;
                }
                if (!options.rgb_views && current > timing.full_resolution())
                    density.long_axis.densify_split_threshold *= .5 + .5 * pressure;
            }
            const int dead = densifyAndPruneGaussians(s.storage,s.probes,density,*event);
            const auto& policy = options.refine;
            if (density.relocation.min_weight > 0.f)
                dead_weight = Refinement::nextWeight(dead_weight,policy.min_opacity,policy.min_weight,
                                                      dead,int(count),policy.max_dead_fraction);
            const bool check_camera = isStructure(event->plan.kind) || event->plan.opacity_prune ||
                first_density || current == schedule.density.densification_stats_until_iter;
            first_density = false;
            if (clearance.defined() && check_camera) {
                auto drop = cameraPruneMask(clearance, s.parameters.xyz.data_ptr<float>(), s.storage.gaussian_count);
                if (drop.defined()) {
                    gatherMortonOrderedGaussians(s.storage,event->retained_statistics,shRestCoefficients(stored_degree),
                        drop,false,current);
                    ++epoch;
                }
            }
            if (event->plan.invalidates_tile_order || s.storage.gaussian_count > options.capacity) ++epoch;
            if (s.storage.gaussian_count > options.capacity) {
                const int n = s.storage.gaussian_count;
                auto drop = opacityPruneMask(s.parameters.opacity.data_ptr<float>(), n, options.capacity);
                gatherMortonOrderedGaussians(s.storage,event->retained_statistics,shRestCoefficients(stored_degree),
                    drop,false,current);
            }
            if (isStructure(event->plan.kind)) finishStructurePruning(s.storage, density, *event);
            workspace.reset();
            if (changed) s.optimizer.registerSh(s.sh_adam,s.parameters.xyz.size(0),s.adam);
        }
        dirty = true;
        const int live = int(s.parameters.xyz.size(0));
        if (current == options.steps) {
            SS_IGS_CHECK(world.xyz && (!options.degree || world.sh), "missing final snapshot storage");
            snapshot(world);
            // Keep the final image and world for GUI queries, release training-only allocations.
            finished = world;
            finished.sh = nullptr;
            state.reset();
            call = nullptr;
            draw = {};
            tiles.clear();
            structures.clear();
            targets.clear();
            for (auto* t : {&batch_grad, &batch_sh, &projection_slots, &detail_scratch, &detail_pixels,
                            &ray_xyz, &clearance, &packed_grad, &packed_color, &grad})
                t->reset();
            SS_IGS_CUDA(cudaStreamSynchronize(nullptr));
            igs::trimPool();
        }
        return live;
    }
};
}  // namespace
}  // namespace instantgs

std::shared_ptr<spirula::InstantCore> spirula::make_instant_core(const InstantOptions& options, InstantWorld world) {
    return std::make_shared<instantgs::Core>(options,world);
}
