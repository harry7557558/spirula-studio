// Engine setup entrypoints: copy splat/camera/GT inputs to device-resident pool.

#include "engine/Engine.h"
#include "engine/EngineCommon.h"
#include "engine/EngineInternal.h"
#include "engine/EngineState.h"

#include <stdexcept>


void set_data_3dgs(
    int64_t num_splats,
    BufferView<2> means,
    BufferView<2> quats,
    BufferView<2> scales,
    BufferView<2> opacities,
    BufferView<2> features_dc,
    BufferView<3> features_sh,
    int sb_lobes
) {
    ++engine().stochastic.revision;
    int64_t max_num_splats = means.shape[0];
    if (quats.shape[0] != max_num_splats ||
        scales.shape[0] != max_num_splats ||
        opacities.shape[0] != max_num_splats ||
        features_dc.shape[0] != max_num_splats ||
        features_sh.shape[0] != max_num_splats)
        throw std::runtime_error("setData3DGS: max_num_splats mismatch across splat tensors");
    if (max_num_splats < num_splats)
        throw std::runtime_error("setData3DGS: tensor size smaller than num_splats");

    engine().cur_num_splats = num_splats;
    engine().max_num_splats = max_num_splats;
    DevicePool::global().set_splat_counts(engine().cur_num_splats, engine().max_num_splats);

    engine().num_sh = (int)features_sh.shape[1];
    if (sb_lobes < 0 || 2 * sb_lobes > engine().num_sh)
        throw std::runtime_error("setData3DGS: a features_sh row of " +
                                 std::to_string(engine().num_sh) +
                                 " coefficients cannot hold " +
                                 std::to_string(sb_lobes) + " lobes");
    engine().sb_lobes = sb_lobes;

    // Splats are set once and persist on device; subsequent calls are no-ops.
    if (engine().world.initialized) return;

    engine().world.means       = _hv_to_dv<float3>(PoolSlot::WorldMeans, means);
    engine().world.quats       = _hv_to_dv<float4>(PoolSlot::WorldQuats, quats);
    engine().world.scales      = _hv_to_dv<float3>(PoolSlot::WorldScales, scales);
    engine().world.opacities   = _hv_to_dv<float>(PoolSlot::WorldOpacities, opacities);
    engine().world.features_dc = _hv_to_dv<float3>(PoolSlot::WorldFeaturesDc, features_dc);
    engine().world.features_sh = _hv_to_dt2d<float3>(PoolSlot::WorldFeaturesSh, features_sh);
    engine().world.features_sh_seeded = false;
    if (const float* h = (const float*)features_sh.data;
        h && !backend::is_device_pointer(h)) {
        const int64_t n = max_num_splats * 3 * (int64_t)engine().num_sh;
        for (int64_t i = 0; i < n && !engine().world.features_sh_seeded; i++)
            engine().world.features_sh_seeded = h[i] != 0.0f;
    }

    engine().world.initialized = true;
}


void engine_set_region(BufferView<2> program, BufferView<2> field_bvh,
                       BufferView<2> field_seeds, BufferView<2> camera_bvh,
                       BufferView<2> camera_seeds, BufferView<2> pattern,
                       float outside_weight, float outside_opacity_decay) {
    auto& r = engine().region;
    r = EngineState::Region{};
    if (program.data == nullptr) return;
    r.program = _hv_to_dv<float4>(PoolSlot::EngRegionProgram, program);
    r.field_bvh = _hv_to_dv<float4>(PoolSlot::EngRegionFieldBvh, field_bvh);
    r.field_seeds = _hv_to_dv<float4>(PoolSlot::EngRegionFieldSeeds, field_seeds);
    r.camera_bvh = _hv_to_dv<float4>(PoolSlot::EngRegionCameraBvh, camera_bvh);
    r.camera_seeds = _hv_to_dv<float4>(PoolSlot::EngRegionCameraSeeds, camera_seeds);
    r.pattern = _hv_to_dv<float4>(PoolSlot::EngRegionPattern, pattern);
    r.outside = outside_weight;
    r.opacity_decay = outside_opacity_decay;
}

void set_camera_params(
    int width,
    int height,
    std::string camera_model,
    std::string distortion,
    BufferView<3> viewmats,
    BufferView<2> intrins,
    BufferView<2> dist_coeffs
) {
    engine().camera.width = width;
    engine().camera.height = height;
    engine().camera.model = cmt(camera_model);
    engine().camera.model_str = camera_model;
    engine().camera.distortion = cdt(distortion);
    engine().camera.distortion_str = distortion;
    engine().camera.num = viewmats.shape[0];

    if (intrins.shape[0] != engine().camera.num ||
        dist_coeffs.shape[0] != engine().camera.num)
        throw std::runtime_error("setCameraParams: num_cameras mismatch");

    // [C, 4, 4] floats are [C, 4] float4 rows.
    engine().camera.viewmats = _hv_to_dt2d<float4>(PoolSlot::CamViewmats, viewmats);
    engine().camera.intrins     = _hv_to_dv<float4>(PoolSlot::CamIntrins, intrins);
    engine().camera.dist_coeffs = _hv_to_dt2d<float>(PoolSlot::CamDistCoeffs, dist_coeffs);
}


// An 8-bit image the loss can read as it is stays 8-bit on the device, a
// quarter of the float copy. A device source is copied too: the data
// manager may reuse its buffer for the next batch while this one trains.
static BufferView<4> _upload_gt_rgb(const BufferView<4>& src) {
    if (src.data == nullptr) return {};
    if (src.elem_size != 1 || engine().color_space.image_enabled)
        return as_view(_hv_to_dt3d_gt<float3>(src, PoolSlot::GtRgb, "rgb"));
    BufferView<4> dev = src;
    dev.data = DevicePool::global().acquire<uint8_t>(PoolSlot::GtRgb, dev.numel());
    backend::memcpy_sync(dev.data, src.data, dev.bytes(), backend::MemcpyKind::Auto);
    return dev;
}

void set_training_data(
    BufferView<4> gt_rgb,
    BufferView<4> gt_depth,
    BufferView<4> gt_normal,
    BufferView<4> gt_alpha,
    bool input_depth_is_ray_depth
) {
    StepTimingScope timing(StepPart::Loading, StepScale::Pixels);
    engine().gt.rgb    = _upload_gt_rgb(gt_rgb);
    engine().gt.depth  = _hv_to_dt3d_gt<float>(gt_depth,   PoolSlot::GtDepth,  "depth");
    engine().gt.normal = _hv_to_dt3d_gt<float3>(gt_normal, PoolSlot::GtNormal, "normal");
    // gt_alpha: uint8 mask (0=ignore, 1=keep, 2=segment). Drives has_mask.
    engine().gt.alpha  = _hv_to_dt3d<uint8_t>(PoolSlot::GtAlpha, gt_alpha);
    engine().gt.has_gt    = (gt_rgb.data != nullptr);
    engine().gt.has_mask  = (gt_alpha.data != nullptr);

    // Linear (z) depth -> ray depth, in place on the GPU buffer, before the
    // depth bilateral grid / loss consume it. The rasterizer renders ray
    // depth, so linear supervision depth must be converted to match. Uses the
    // current camera intrinsics (set by set_camera_params just before this),
    // rescaled inside the kernel to the depth map resolution.
    if (!input_depth_is_ray_depth && engine().gt.depth.data_ptr() != nullptr) {
        linear_depth_to_ray_depth_inplace(
            engine().camera.model_str,
        engine().camera.distortion_str,
            engine().camera.intrins,
            engine().camera.dist_coeffs,
            engine().camera.width, engine().camera.height,
            engine().gt.depth
        );
    }

    // Apply image-side color space conversion (linear / wide-gamut -> sRGB)
    // in place on the freshly uploaded GT. No-op when no image color space
    // was configured.
    _engine_color_space_apply_to_gt();
}
