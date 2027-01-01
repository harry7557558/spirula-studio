#include "core/Camera.h"
#include "data/DataManager.h"
#include "engine/Engine.h"
#include "engine/EngineCommon.h"
#include "engine/EngineState.h"

#include <cstring>
#include <utility>

namespace {
PlanarCamera camera_for(const DecodedBatch& batch) {
    PlanarCamera camera{};
    std::memcpy(&camera.intrinsics, batch.intrins.data(), sizeof(camera.intrinsics));
    std::memcpy(camera.rows, batch.viewmats.data(), sizeof(camera.rows));
    std::memcpy(camera.dist, batch.dist_coeffs.data(), sizeof(camera.dist));
    camera.width = batch.width;
    camera.height = batch.height;
    camera.model = batch.model;
    camera.distortion = batch.distortion;
    return camera;
}

float dot3(float4 a, float4 b) {
    return a.x*b.x + a.y*b.y + a.z*b.z;
}

void relative_pose(PlanarLoss& loss) {
    const auto& r = loss.reference.rows;
    for (int j = 0; j < 3; ++j) {
        const float4 n = loss.neighbor.rows[j];
        float4& row = loss.relative[j];
        row = {dot3(n,r[0]), dot3(n,r[1]), dot3(n,r[2]), n.w};
        row.w -= row.x*r[0].w + row.y*r[1].w + row.z*r[2].w;
    }
}

struct NeighborForwardGuard {
    EngineState& s;
    bool view_active, view_draw, view_base, match_luma;
    bool appearance_allow, score_pending;
    bool ppisp_pending, ppisp_after;
    PixelFormat image_fmt;
    float kernel_cut;

    explicit NeighborForwardGuard(EngineState& st)
        : s(st),
          view_active(st.background.view_active),
          view_draw(st.background.view_draw),
          view_base(st.background.view_base),
          match_luma(st.background.match_luma_pending),
          appearance_allow(st.appearance.allow),
          score_pending(st.fwd.score_pending),
          ppisp_pending(st.ppisp.forward_pending),
          ppisp_after(st.ppisp.forward_pending_after_encode),
          image_fmt(st.fwd.image_fmt_pending),
          kernel_cut(st.fwd.kernel_cut) {
        s.background.view_active = false;
        s.background.view_draw = false;
        s.background.view_base = false;
        s.background.match_luma_pending = false;
        s.appearance.allow = false;
        s.fwd.score_pending = false;
        s.fwd.kernel_cut = 0.0f;
        s.fwd.image_fmt_pending = PixelFormat::F32;
        s.ppisp.forward_pending = false;
        s.ppisp.forward_pending_after_encode = false;
        s.fwd.tile_active = DeviceVector<int32_t>();
    }

    ~NeighborForwardGuard() {
        s.background.view_active = view_active;
        s.background.view_draw = view_draw;
        s.background.view_base = view_base;
        s.background.match_luma_pending = match_luma;
        s.appearance.allow = appearance_allow;
        s.fwd.score_pending = score_pending;
        s.fwd.kernel_cut = kernel_cut;
        s.fwd.image_fmt_pending = image_fmt;
        s.ppisp.forward_pending = ppisp_pending;
        s.ppisp.forward_pending_after_encode = ppisp_after;
    }
};

void prepare(const PlanarCamera& camera, BufferView<4> raw, const float4* plane, float2* image) {
    auto& e = engine();
    const auto rgb = e.color_space.image_enabled ? _on_device(PoolSlot::PlanarRaw, raw) : e.gt.rgb;
    planar_prepare(camera, rgb, e.gt.alpha, plane,
                   e.fwd.render_Ts.data_ptr(), image, nullptr);
}
}

void engine_planar_setup(const DecodedBatch& batch, const DecodedBatch* neighbor,
                         const EngineStepConfig& cfg, const std::string& primitive, bool packed) {
    auto& e = engine();
    auto& loss = e.planar;
    loss = {};
    loss.reference = camera_for(batch);
    if (cfg.planar.weights.y > 0 || cfg.planar.weights.z > 0) {
        if (neighbor) {
            const auto& b = *neighbor;
            loss.neighbor = camera_for(b);
            relative_pose(loss);
            set_camera_params(b.width, b.height, camera_model_to_string(b.model),
                              camera_distortion_to_string(b.distortion),
                              b.viewmats_view, b.intrins_view, b.dist_coeffs_view);
            set_training_data(b.rgb_view, {}, {}, b.mask_view, true);
            const int64_t pixels = int64_t(b.width)*b.height;
            e.fwd.plane.resize(PoolSlot::PlanarPlane, pixels);
            // Forward consumes the one-shot view. The pool owns the pixels.
            const float4* plane = e.fwd.plane.data_ptr();
            {
                NeighborForwardGuard guard(e);
                e.fwd.skip_depth_pending = true;
                forward_3dgs(primitive, /*sh_degree=*/0, packed, false, 0, false);
            }
            e.planar_other.resize(PoolSlot::PlanarNeighbor, pixels);
            loss.other = e.planar_other.data_ptr();
            prepare(loss.neighbor, b.rgb_view, plane, loss.other);
        }
    }

    const int64_t pixels = int64_t(batch.width)*batch.height;
    e.fwd.plane.resize(PoolSlot::PlanarPlane, pixels);
    e.planar_plane = e.fwd.plane;
    loss.plane = e.planar_plane.data_ptr();
    e.planar_image.resize(PoolSlot::PlanarReference, pixels);
    loss.image = e.planar_image.data_ptr();
    if (loss.reference.distortion != CameraDistortionType::None) {
        e.planar_rays.resize(PoolSlot::PlanarRays, pixels);
        loss.rays = e.planar_rays.data_ptr();
    }
    if (e.color_space.image_enabled) {
        e.planar_raw = _on_device(PoolSlot::PlanarRaw, batch.rgb_view);
    }
}

void engine_planar_loss(const EngineStepConfig& cfg) {
    auto& e = engine();
    auto& loss = e.planar;
    const int64_t pixels = int64_t(loss.reference.width)*loss.reference.height;
    const auto rgb = e.color_space.image_enabled ? e.planar_raw : e.gt.rgb;
    planar_prepare(loss.reference, rgb, e.gt.alpha, loss.plane,
                   e.fwd.render_Ts.data_ptr(), loss.image, loss.rays);
    e.planar_totals.resize(PoolSlot::PlanarTotals, 3);
    e.planar_totals.zero();
    loss.totals = e.planar_totals.data_ptr();
    const auto w = cfg.planar.weights;
    const float inv = 1.f / float(pixels);
    loss.weights = {w.x*inv, w.y*inv, w.z*inv};
    loss.tau = cfg.planar.tau;
    planar_evaluate(loss);
    // The kernel overwrote planar_plane in place with its adjoint gradient.
    e.fwd.v_plane = std::exchange(e.planar_plane, {});
}

void engine_planar_report(std::map<std::string, float>& losses) {
    const auto& loss = engine().planar;
    if (!loss.totals) return;
    float sums[3];
    backend::memcpy_sync(sums, loss.totals, sizeof(sums),
                         backend::MemcpyKind::DeviceToHost);
    if (loss.weights.x > 0.f) losses["pgsr_smooth"] = sums[0];
    if (loss.weights.y > 0.f) losses["pgsr_geo"] = sums[1];
    if (loss.weights.z > 0.f) losses["pgsr_ncc"] = sums[2];
}
