// RenderWorker.cpp -- see RenderWorker.h.

#include "app/webviewer/RenderWorker.h"

#include "backend/api/BackendRuntime.h"
#include "external/stb_image.h"
#include "engine/Engine.h"    // engine render + viewer entry points
#include "core/Camera.h"    // camera_model_from_name
#include "app/DepthColor.h"  // error_scale -- shared with the error pane
#include "data/FrustumSize.h"
#include "app/webviewer/RegionOverlay.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <string_view>
#include <thread>

namespace {

// A viewer frame's background: grey or the base fill for the transparency
// draw, or the draw itself.
struct BackgroundView {
    BackgroundView(bool show_draw, bool show_base) {
        engine_background_view(true, show_draw, show_base);
    }
    ~BackgroundView() { engine_background_view(false, false); }
    BackgroundView(const BackgroundView&) = delete;
    BackgroundView& operator=(const BackgroundView&) = delete;
};


// ---------------------------------------------------------------------------
// The viewport's own background
// ---------------------------------------------------------------------------
namespace {

std::string g_bg_path;        // the pixels g_bg_rgb holds
std::vector<float> g_bg_rgb;  // display sRGB, 3 a texel
int g_bg_w = 0, g_bg_h = 0;
std::string g_bg_uploaded;    // what the bound scene carries
int g_bg_slot = -1;
std::string g_bg_failed;      // a path that failed; not retried

bool load_equirect(const std::string& path, std::vector<float>& rgb, int& w, int& h) {
    int comp = 0;
    if (stbi_is_hdr(path.c_str())) {
        float* px = stbi_loadf(path.c_str(), &w, &h, &comp, 3);
        if (!px) return false;
        // Radiance comes back linear; the scene takes a display-referred
        // picture, so encode it once, here.
        rgb.resize((size_t)w * h * 3);
        const float kInvGamma = 1.0f / 2.2f;
        for (size_t i = 0; i < rgb.size(); i++) {
            const float v = std::clamp(px[i], 0.0f, 1.0f);
            rgb[i] = std::pow(v, kInvGamma);
        }
        stbi_image_free(px);
        return true;
    }
    unsigned char* px = stbi_load(path.c_str(), &w, &h, &comp, 3);
    if (!px) return false;
    rgb.resize((size_t)w * h * 3);
    for (size_t i = 0; i < rgb.size(); i++) rgb[i] = px[i] / 255.0f;
    stbi_image_free(px);
    return true;
}

}  // namespace

// Applied before the scene is bound, so a flip shows on this frame. -1 leaves
// whatever the scene carries (a shot, a pick).
static void apply_background(int slot, const ViewRequest& q) {
    if (q.bg_mode < 0) return;
    if (q.bg_mode == 2) {
        if (q.bg_image != g_bg_path && q.bg_image != g_bg_failed) {
            g_bg_path = q.bg_image;
            g_bg_rgb.clear();
            g_bg_w = g_bg_h = 0;
            if (!load_equirect(q.bg_image, g_bg_rgb, g_bg_w, g_bg_h)) {
                g_bg_failed = q.bg_image;
                g_bg_path.clear();
            }
            g_bg_uploaded.clear();
            g_bg_slot = -1;
        }
        engine_scene_set_background_color(slot, nullptr);
        engine_scene_set_background_heading(slot, q.bg_heading);
        if (g_bg_w > 0 && (g_bg_uploaded != q.bg_image || g_bg_slot != slot)) {
            try {
                engine_scene_set_background_image(slot, g_bg_rgb.data(), g_bg_w, g_bg_h);
                g_bg_uploaded = q.bg_image;
                g_bg_slot = slot;
            } catch (const std::exception&) {
                g_bg_failed = q.bg_image;
                g_bg_uploaded.clear();
                g_bg_slot = -1;
                engine_scene_set_background_image(slot, nullptr, 0, 0);
            }
        }
        return;
    }
    if (!g_bg_uploaded.empty()) {
        engine_scene_set_background_image(slot, nullptr, 0, 0);
        g_bg_uploaded.clear();
        g_bg_slot = -1;
    }
    engine_scene_set_background_color(slot, q.bg_mode == 1 ? q.bg_color : nullptr);
}

// ---------------------------------------------------------------------------
// Small helpers
// ---------------------------------------------------------------------------

TorchTensorView tvp(const void* p, uint32_t elem_size, std::vector<int64_t> shape) {
    return {(uint64_t)(uintptr_t)p, elem_size, std::move(shape)};
}
TorchTensorView tv_null() { return {0, 0, {}}; }

bool remaps(const std::array<float, 16>& T) {
    static const std::array<float, 16> kI{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    return T != kI;
}

// Grow-only device buffer (viewer scratch; a handful per worker, so no pool).
struct DevBuf {
    void* ptr = nullptr;
    size_t cap = 0;
    void* ensure(size_t bytes) {
        if (bytes > cap) {
            if (ptr) backend::device_free(ptr);
            ptr = nullptr;
            cap = 0;
            ptr = backend::device_malloc_checked(bytes, "viewer buffer");
            cap = bytes;
        }
        return ptr;
    }
    void* upload(const void* host, size_t bytes) {
        void* p = ensure(bytes);
        backend::memcpy_sync(p, host, bytes, backend::MemcpyKind::HostToDevice);
        if (backend::last_error())
            throw std::runtime_error("viewer: H2D copy failed");
        return p;
    }
    ~DevBuf() { if (ptr) backend::device_free(ptr); }
};

struct PendingReq {
    uint64_t id = 0;
    ViewRequest q;
};

}  // namespace


// ===========================================================================
// Impl
// ===========================================================================

struct RenderWorker::Impl {
    ViewerRenderConfig cfg;
    ViewerHooks hooks;

    std::thread worker;
    std::atomic<bool> running{false};
    std::mutex mu;
    std::condition_variable cv_work, cv_result;
    bool has_pending = false;
    PendingReq pending;
    ViewResult result;
    std::vector<float> raw_rgb, raw_ts;   // the worker thread's own
    std::shared_ptr<const spirula::RegionOverlay> overlay;   // under mu
    uint64_t next_id = 1;

    // Device scratch (worker thread only).
    DevBuf d_buffer, d_depth, d_alpha, d_out;
    DevBuf d_intr, d_vm, d_dist, d_normals, d_depth_in;

    // ---- render worker -----------------------------------------------------

    uint64_t submit(const ViewRequest& q) {
        std::unique_lock<std::mutex> lk(mu);
        pending.q = q;
        pending.id = next_id++;
        has_pending = true;
        uint64_t id = pending.id;
        lk.unlock();
        // Synchronously flip the "render desired" flag so the training loop
        // yields at its next iteration boundary.
        if (hooks.set_render_pending) hooks.set_render_pending(true);
        cv_work.notify_one();
        return id;
    }

    bool wait_result(uint64_t id, ViewResult& out, double timeout_s) {
        std::unique_lock<std::mutex> lk(mu);
        bool ok = cv_result.wait_for(lk, std::chrono::duration<double>(timeout_s),
                                     [&] { return result.id == id; });
        if (ok) out = result;
        return ok;
    }

    bool try_get_result(uint64_t id, ViewResult& out) {
        std::lock_guard<std::mutex> lk(mu);
        if (result.id != id) return false;
        out = result;
        return true;
    }

    bool take_result(uint64_t id, ViewResult& out, double timeout_s) {
        std::unique_lock<std::mutex> lk(mu);
        if (timeout_s > 0.0)
            cv_result.wait_for(lk, std::chrono::duration<double>(timeout_s),
                               [&] { return result.id == id; });
        if (result.id != id) return false;
        out = std::move(result);
        result = ViewResult{};
        return true;
    }

    void worker_loop() {
        while (running) {
            PendingReq p;
            {
                std::unique_lock<std::mutex> lk(mu);
                cv_work.wait(lk, [&] { return has_pending || !running; });
                if (!running) break;
                p = pending;
                has_pending = false;
            }
            ViewResult res;
            res.id = p.id;
            res.W = p.q.W;
            res.H = p.q.H;
            const auto t0 = std::chrono::steady_clock::now();
            try {
#ifndef SS_BACKEND_VULKAN
                // CUDA current-device state is per thread; bind before device work.
                if (!backend::device_bind())
                    throw std::runtime_error(
                        "viewer: the selected GPU is not usable on this thread");
#endif
                if (p.q.raw) res.rgba8 = render_raw(p.q);
                else res.rgb8 = render_once(p.q, res);
            } catch (const std::exception& e) {
                std::fprintf(stderr, "[viewer] render error: %s\n", e.what());
                res.error = e.what();
            }
            res.secs = std::chrono::duration<double>(
                std::chrono::steady_clock::now() - t0).count();
            {
                std::lock_guard<std::mutex> lk(mu);
                result = std::move(res);
            }
            cv_result.notify_all();
            {
                std::lock_guard<std::mutex> lk(mu);
                if (!has_pending && hooks.set_render_pending)
                    hooks.set_render_pending(false);
            }
        }
    }

    // c2w (client frame, OpenGL axes) -> the engine's world-to-camera, with
    // the train-frame remap and the relative scale applied.
    void engine_viewmat(const float in_c2w[12], float vm[16]) const {
        static const float D[3] = {1.f, -1.f, -1.f};
        float c2w[12];
        std::memcpy(c2w, in_c2w, sizeof c2w);
        if (remaps(cfg.train_to_normalized)) {
            const auto& T = cfg.train_to_normalized;
            double s = std::sqrt((double)T[0]*T[0] + (double)T[4]*T[4] + (double)T[8]*T[8]);
            for (int r = 0; r < 3; r++) {
                for (int c = 0; c < 3; c++) {
                    double v = 0.0;
                    for (int m = 0; m < 3; m++) v += (double)T[r*4 + m] / s * in_c2w[m*4 + c];
                    c2w[r*4 + c] = (float)v;
                }
                double t = T[r*4 + 3];
                for (int m = 0; m < 3; m++) t += (double)T[r*4 + m] * in_c2w[m*4 + 3];
                c2w[r*4 + 3] = (float)t;
            }
        }
        double t[3] = {c2w[3], c2w[7], c2w[11]};
        if (cfg.relative_scale.has_value())
            for (auto& v : t) v *= *cfg.relative_scale;
        std::memset(vm, 0, 16 * sizeof(float));
        for (int r = 0; r < 3; r++) {
            double ti = 0.0;
            for (int c = 0; c < 3; c++) {
                const double rf = c2w[c*4 + r] * D[r];
                vm[r*4 + c] = (float)rf;
                ti -= rf * t[c];
            }
            vm[r*4 + 3] = (float)ti;
        }
        vm[15] = 1.f;
    }

    std::vector<uint8_t> render_raw(const ViewRequest& q) {
        const int W = q.W, H = q.H;
        const int64_t npx = (int64_t)W * H;
        float vm[16];
        engine_viewmat(q.c2w, vm);
        float intr[4] = {q.fx, q.fy, q.cx, q.cy};
        if (q.model == "ORTHOGRAPHIC") {
            const float scale = cfg.train_frame_scale * cfg.relative_scale.value_or(1.0f);
            intr[0] /= scale;
            intr[1] /= scale;
        }
        float dist[8];
        std::memcpy(dist, q.dist, sizeof dist);
        const int sh_deg = q.sh_degree >= 0 ? q.sh_degree : 100;
        const std::string& primitive = q.primitive.empty() ? cfg.primitive : q.primitive;
        // Kept between frames: an export asks for hundreds at one size.
        std::vector<float>& rgb = raw_rgb;
        std::vector<float>& Ts = raw_ts;
        rgb.resize((size_t)npx * 3);
        Ts.resize((size_t)npx);
        {
            std::lock_guard<std::mutex> lk(*hooks.engine_mutex);
            if (cfg.scene_slot >= 0) {
        // Before the activate, so a request that flips the fill shows it on
        // this frame rather than the next.
        apply_background(cfg.scene_slot, q);
        engine_scene_activate(cfg.scene_slot);
    }
            // The restore has to run whatever the render does.
            struct After {
                const std::function<void()>& f;
                ~After() { if (f) f(); }
            } after{q.after_render};
            if (q.before_render) q.before_render();
            BackgroundView view(false, cfg.background_base_view);
            set_camera_params(W, H, q.model, q.distortion,
                              tvp(vm, 4, {1, 4, 4}),
                              tvp(intr, 4, {1, 4}),
                              tvp(dist, 4, {1, 8}));
            forward_3dgs(primitive, sh_deg, cfg.packed, false, 0);
            engine_copy_render_to_host(tvp(rgb.data(), 4, {1, H, W, 3}), tv_null(),
                                       tvp(Ts.data(), 4, {1, H, W, 1}),
                                       tv_null(), tv_null());
        }
        std::vector<uint8_t> out((size_t)npx * 4);
        auto to8 = [](float v) {
            return (uint8_t)(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f);
        };
#pragma omp parallel for schedule(static)
        for (int64_t i = 0; i < npx; i++) {
            const float a = std::clamp(1.0f - Ts[(size_t)i], 0.0f, 1.0f);
            // Premultiplied: a colour brighter than its coverage is clamped
            // to it, or the edge of a faint splat would glow once composited.
            for (int c = 0; c < 3; c++)
                out[(size_t)i * 4 + c] = to8(std::min(rgb[(size_t)i * 3 + c], a));
            out[(size_t)i * 4 + 3] = to8(a);
        }
        return out;
    }

    // ---- the actual render (trainer._render + get_outputs viewer subset) ---

    std::vector<uint8_t> render_once(const ViewRequest& q, ViewResult& res) {
        const int W = q.W, H = q.H;
        const int64_t npx = (int64_t)W * H;
        static const float D[3] = {1.f, -1.f, -1.f};

        // Client c2w is in the legacy normalized frame; remap to the training
        // frame. T is a similarity (scale*R | t): full similarity on the
        // position, unit rotation on the basis.
        float c2w[12];
        std::memcpy(c2w, q.c2w, sizeof c2w);
        if (remaps(cfg.train_to_normalized)) {
            const auto& T = cfg.train_to_normalized;
            double s = std::sqrt((double)T[0]*T[0] + (double)T[4]*T[4] + (double)T[8]*T[8]);
            float out[12];
            for (int r = 0; r < 3; r++) {
                for (int c = 0; c < 3; c++) {
                    double v = 0.0;
                    for (int m = 0; m < 3; m++)
                        v += (double)T[r*4 + m] / s * q.c2w[m*4 + c];
                    out[r*4 + c] = (float)v;
                }
                double t = T[r*4 + 3];
                for (int m = 0; m < 3; m++) t += (double)T[r*4 + m] * q.c2w[m*4 + 3];
                out[r*4 + 3] = (float)t;
            }
            std::memcpy(c2w, out, sizeof c2w);
        }
        // Grid overlay inputs, mapped like the c2w: distance scales by the
        // similarity, the orbit target maps through it.
        float grid_dist = q.grid_dist * cfg.train_frame_scale;
        float grid_target[3] = {q.grid_target[0], q.grid_target[1],
                                q.grid_target[2]};
        if (remaps(cfg.train_to_normalized)) {
            const auto& T = cfg.train_to_normalized;
            for (int r = 0; r < 3; r++)
                grid_target[r] = T[r*4+0]*q.grid_target[0] +
                                 T[r*4+1]*q.grid_target[1] +
                                 T[r*4+2]*q.grid_target[2] + T[r*4+3];
        }

        // c2w -> engine viewmat.
        double t[3] = {c2w[3], c2w[7], c2w[11]};
        if (cfg.relative_scale.has_value())
            for (auto& v : t) v *= *cfg.relative_scale;
        double Rf[3][3];
        for (int r = 0; r < 3; r++)
            for (int c = 0; c < 3; c++)
                Rf[r][c] = c2w[r*4 + c] * D[c];
        float vm[16] = {0};
        for (int r = 0; r < 3; r++) {
            double ti = 0.0;
            for (int c = 0; c < 3; c++) {
                vm[r*4 + c] = (float)Rf[c][r];
                ti -= Rf[c][r] * t[c];
            }
            vm[r*4 + 3] = (float)ti;
        }
        vm[15] = 1.f;

        float intr[4] = {q.fx, q.fy, q.cx, q.cy};
        if (q.model == "ORTHOGRAPHIC") {
            const float scale = cfg.train_frame_scale * cfg.relative_scale.value_or(1.0f);
            intr[0] /= scale;
            intr[1] /= scale;
        }
        float dist0[8] = {0};
        // Distortion images are FULL render resolution (never-freed pool
        // slots) -- emit them only when the user is actually LOOKING at a
        // distortion buffer, and only offer those buffers when a distortion
        // regularizer is configured (buffer_keys). Zero reg weights = zero
        // extra VRAM.
        bool want_dist = cfg.distortion_reg_on &&
                         q.key.find("distortion") != std::string::npos;
        bool want_median = cfg.output_median;
        int sh_deg = q.sh_degree >= 0
            ? q.sh_degree
            : (hooks.current_step
                   ? hooks.current_step() / std::max(cfg.sh_degree_warmup_every, 1)
                   : 100);
        const std::string& primitive =
            q.primitive.empty() ? cfg.primitive : q.primitive;

        const bool want_raw = cfg.color_space_on && q.key == "rgb_raw";
        std::shared_ptr<const spirula::RegionOverlay> ov;
        if (q.show_roi && (q.model == "PINHOLE" || q.model == "ORTHOGRAPHIC")) {
            std::lock_guard<std::mutex> lk(mu);
            ov = overlay;
        }
        // Double-click pick: the 3D point under the requested pixel. depth_ray
        // is ray depth in TRAIN units, alpha-premultiplied as the blit reads it.
        auto pick = [&](float a, float depth_ray) {
            const float d = depth_ray / std::min(std::max(a, 1e-6f) / 0.5f, 1.0f);
            float dcv[3];
            if (!(a > 0.1f && d > 0.0f &&
                  viewer_pixel_ray((int)camera_model_from_name(q.model),
                                   ((float)q.pick_px + 0.5f - q.cx) / q.fx,
                                   ((float)q.pick_py + 0.5f - q.cy) / q.fy,
                                   dcv)))
                return;
            // CV ray -> train frame through the remapped c2w (the
            // y/z column flip turns CV into the OpenGL basis).
            float p[3];
            for (int r = 0; r < 3; r++)
                p[r] = c2w[r*4+3] + d * (c2w[r*4+0]*dcv[0] -
                                         c2w[r*4+1]*dcv[1] -
                                         c2w[r*4+2]*dcv[2]);
            if (q.model == "ORTHOGRAPHIC") {
                const float u = ((float)q.pick_px + 0.5f - q.cx) / intr[0];
                const float v = ((float)q.pick_py + 0.5f - q.cy) / intr[1];
                for (int r = 0; r < 3; r++)
                    p[r] += c2w[r*4] * u - c2w[r*4+1] * v;
            }
            // Train -> client normalized frame (inverse similarity,
            // same gating as the forward remap above).
            if (remaps(cfg.train_to_normalized)) {
                const auto& T = cfg.train_to_normalized;
                double s2 = (double)T[0]*T[0] + (double)T[4]*T[4] +
                            (double)T[8]*T[8];
                float e[3] = {p[0]-T[3], p[1]-T[7], p[2]-T[11]};
                for (int r = 0; r < 3; r++)
                    p[r] = (float)((T[0*4+r]*e[0] + T[1*4+r]*e[1] +
                                    T[2*4+r]*e[2]) / s2);
            }
            res.pick_hit = true;
            for (int r = 0; r < 3; r++) res.pick_point[r] = p[r];
        };

        std::vector<uint8_t> out_host(npx * 3);
        // The plain view is blitted where the engine rendered it; the host
        // path moves 48 bytes a pixel across the bus and back, 13 ms of a
        // 1600x800 frame.
        auto draw_on_device = [&]() {
            if (q.key != "rgb" || want_dist || ov || cfg.relative_scale.has_value())
                return false;
            if (q.show_cams && cfg.base_camera_size > 0.0f)
                engine_viewer_set_camera_size(
                    cfg.base_camera_size * std::max(q.cam_size_scale, 1e-3f));
            float* di = (float*)d_intr.upload(intr, sizeof intr);
            float* dv = (float*)d_vm.upload(vm, sizeof vm);
            float* dc = (float*)d_dist.upload(dist0, sizeof dist0);
            uint8_t* dout = (uint8_t*)d_out.ensure(npx * 3);
            if (!engine_blit_render((int)camera_model_from_name(q.model), "NONE",
                                    tvp(di, 4, {1, 4}), tvp(dv, 4, {4, 4}),
                                    tvp(dc, 4, {1, kCameraDistortionParams}),
                                    q.show_cams, q.show_grid, grid_dist,
                                    grid_target[0], grid_target[1], grid_target[2],
                                    tvp(dout, 1, {H, W, 3})))
                return false;
            backend::memcpy_sync(out_host.data(), dout, npx * 3,
                                 backend::MemcpyKind::DeviceToHost);
            if (backend::last_error())
                throw std::runtime_error("viewer: blit D2H failed");
            float d = 0.0f, a = 0.0f;
            if (q.pick_px >= 0 && engine_render_sample(q.pick_px, q.pick_py, d, a))
                pick(a, d);
            return true;
        };
        auto draw_on_host = [&]() {
            std::vector<float> rgb(npx * 3), depth(npx), Ts(npx);
            std::vector<float> median(want_median ? npx : 0);
            std::vector<float> rgbd, depthd;
            std::vector<float> rgb_raw(want_raw ? npx * 3 : 0);
            engine_copy_render_to_host(
                tvp(rgb.data(), 4, {1, H, W, 3}),
                tvp(depth.data(), 4, {1, H, W, 1}),
                tvp(Ts.data(), 4, {1, H, W, 1}),
                want_raw ? tvp(rgb_raw.data(), 4, {1, H, W, 3}) : tv_null(),
                want_median ? tvp(median.data(), 4, {1, H, W, 1}) : tv_null());
            if (want_dist) {
                rgbd.resize(npx * 3);
                depthd.resize(npx);
                engine_copy_distortion_to_host(
                    tvp(rgbd.data(), 4, {1, H, W, 3}),
                    tvp(depthd.data(), 4, {1, H, W, 1}));
            }

            // Display transforms.
            float inv_rs = cfg.relative_scale.has_value() ? 1.0f / *cfg.relative_scale : 1.0f;
            for (auto& v : depth) v *= inv_rs;
            if (want_median) for (auto& v : median) v *= inv_rs;
            auto dist_display = [](std::vector<float>& v) {
                constexpr float e = 1.0f / 255.0f;
                for (auto& x : v) x = std::sqrt(x + e * e) - e;
            };
            if (want_dist) { dist_display(rgbd); dist_display(depthd); }

            std::vector<float> alpha3(npx * 3);
            for (int64_t i = 0; i < npx; i++) {
                float a = 1.0f - Ts[i];
                alpha3[i*3] = alpha3[i*3+1] = alpha3[i*3+2] = a;
            }

            if (q.pick_px >= 0 && q.pick_px < W &&
                q.pick_py >= 0 && q.pick_py < H) {
                const int64_t pi = (int64_t)q.pick_py * W + q.pick_px;
                pick(alpha3[pi * 3], depth[pi]);
            }

            // depth -> normal display (0.5 + 0.5n), via the engine kernel on
            // device copies.
            auto depth_normal_display = [&](const std::vector<float>& d_host) {
                float* dd = (float*)d_depth_in.upload(d_host.data(), npx * 4);
                float* dn = (float*)d_normals.ensure(npx * 12);
                float* di = (float*)d_intr.upload(intr, sizeof intr);
                float* dc = (float*)d_dist.upload(dist0, sizeof dist0);
                depth_to_normal_forward_tv(
                    q.model, "NONE", tvp(di, 4, {1, 4}), tvp(dc, 4, {1, 8}),
                    /*is_ray_depth=*/true,
                    tvp(dd, 4, {1, H, W, 1}), tvp(dn, 4, {1, H, W, 3}));
                std::vector<float> n_host(npx * 3);
                backend::memcpy_sync(n_host.data(), dn, npx * 12,
                                     backend::MemcpyKind::DeviceToHost);
                if (backend::last_error())
                    throw std::runtime_error("viewer: normal D2H failed");
                for (auto& v : n_host) v = 0.5f + 0.5f * v;
                return n_host;
            };

            // Debug renders: re-run the forward with overridden splat DC
            // colors. engine_debug_forward requires the forward_3dgs above
            // and copies the result to host.
            auto debug_render = [&](const std::vector<float>& dc, int deg) {
                std::vector<float> out(npx * 3);
                int64_t nsp = (int64_t)dc.size() / 3;
                engine_debug_forward(tvp(dc.data(), 4, {nsp, 3}), deg,
                                     tvp(out.data(), 4, {1, H, W, 3}));
                return out;
            };

            // Select the display buffer for the requested key.
            std::vector<float> local;
            const std::vector<float>* buf = nullptr;
            int C = 3;
            if (q.key == "rgb")               { buf = &rgb; }
            else if (q.key == "rgb_raw")      { buf = want_raw ? &rgb_raw : &rgb; }
            else if (q.key == "depth")        { buf = &depth; C = 1; }
            else if (q.key == "alpha")        { buf = &alpha3; }
            else if (q.key == "depth_normal") { local = depth_normal_display(depth); buf = &local; }
            else if (q.key == "render_normal") {
                // Zero, so mid-grey, when a viewer primitive override renders no normal.
                local.assign((size_t)npx * 3, 0.0f);
                engine_copy_render_normal_to_host(tvp(local.data(), 4, {1, H, W, 3}));
                for (auto& v : local) v = 0.5f + 0.5f * v;
                buf = &local;
            }
            else if (q.key == "depth_median" && want_median)
                { buf = &median; C = 1; }
            else if (q.key == "normal_median" && want_median)
                { local = depth_normal_display(median); buf = &local; }
            else if (q.key == "rgb_distortion" && want_dist)   { buf = &rgbd; }
            else if (q.key == "depth_distortion" && want_dist) { buf = &depthd; C = 1; }
            else if (q.key == "sh") {
                // SH-only view: render with the DC color zeroed. The
                // override must be MAX-splat sized (the engine validates
                // world-buffer sizes against max_num_splats).
                int64_t nmax = engine_get_max_num_splats();
                std::vector<float> zero_dc((size_t)nmax * 3, 0.0f);
                local = debug_render(zero_dc, sh_deg);
                buf = &local;
            }
            else if (q.key == "refinement_score") {
                // Per-splat accum weight as a flat colour, single-channel
                // (turbo), padded to max splats. app::error_scale is the
                // error pane's normalizer: one scale across both views.
                int64_t nsp = engine_get_cur_num_splats();
                int64_t nmax = engine_get_max_num_splats();
                std::vector<float> aw((size_t)nsp * 2, 0.0f);
                engine_copy_accum_buffer(tvp(aw.data(), 4, {nsp, 2}));
                std::vector<float> score((size_t)nsp);
                for (int64_t i = 0; i < nsp; i++) score[i] = aw[i*2];
                const float hi = app::error_scale(score.data(), (size_t)nsp);
                std::vector<float> dc((size_t)nmax * 3, 0.0f);
                for (int64_t i = 0; i < nsp; i++) {
                    float x = (score[i] / hi - 0.5f) / 0.28f;
                    dc[i*3] = dc[i*3+1] = dc[i*3+2] = x;
                }
                std::vector<float> vis = debug_render(dc, 0);
                local.resize(npx);
                for (int64_t i = 0; i < npx; i++)
                    local[i] = (vis[i*3] + vis[i*3+1] + vis[i*3+2]) / 3.0f;
                buf = &local;
                C = 1;
            }
            else throw std::runtime_error("unsupported buffer_key: " + q.key);

            // Live frustum-size control: cheap host-side set, serialized by
            // the engine's internal viewer mutex.
            if (q.show_cams && cfg.base_camera_size > 0.0f)
                engine_viewer_set_camera_size(
                    cfg.base_camera_size * std::max(q.cam_size_scale, 1e-3f));

            // Annotate + colormap on GPU (annotation.annotate_train_cameras).
            float* db = (float*)d_buffer.upload(buf->data(), npx * C * 4);
            float* dz = (float*)d_depth.upload(depth.data(), npx * 4);
            float* da = (float*)d_alpha.upload(alpha3.data(), npx * 12);
            float* di = (float*)d_intr.upload(intr, sizeof intr);
            float* dv = (float*)d_vm.upload(vm, sizeof vm);
            float* dc = (float*)d_dist.upload(dist0, sizeof dist0);
            uint8_t* dout = (uint8_t*)d_out.ensure(npx * 3);
            engine_blit_view(
                q.key,
                tvp(db, 4, {H, W, C}),
                tvp(dz, 4, {H, W, 1}),
                tvp(da, 4, {H, W, 3}), /*alpha_is_transmittance=*/false,
                (int)camera_model_from_name(q.model), "NONE",
                tvp(di, 4, {1, 4}),
                tvp(dv, 4, {4, 4}),
                tvp(dc, 4, {1, kCameraDistortionParams}),
                q.show_cams,
                q.show_grid,
                grid_dist,
                grid_target[0], grid_target[1], grid_target[2],
                tvp(dout, 1, {H, W, 3}));
            backend::memcpy_sync(out_host.data(), dout, npx * 3,
                                 backend::MemcpyKind::DeviceToHost);
            if (backend::last_error())
                throw std::runtime_error("viewer: blit D2H failed");
            if (ov) {
                std::vector<float> scene((size_t)npx);
                for (int64_t i = 0; i < npx; i++) {
                    const float a = alpha3[(size_t)i * 3];
                    scene[(size_t)i] = a > 0.1f ? depth[(size_t)i] / std::min(a / 0.5f, 1.0f) : 0.0f;
                }
                spirula::draw_region_overlay(*ov, out_host.data(), W, H, scene.data(), c2w, intr[0], intr[1], q.cx, q.cy,
                                             q.model == "ORTHOGRAPHIC");
            }
        };
        {
            // Engine access: exclusive with the training step. Everything up
            // to the annotated-u8 download stays under the lock, mirroring
            // Trainer.render's "post-processor + D->H inside the lock".
            std::lock_guard<std::mutex> lk(*hooks.engine_mutex);

            // Several models can be resident at once (a comparison viewer);
            // binding one is a pointer swap, so it is done per render rather
            // than by whoever last touched the engine.
            if (cfg.scene_slot >= 0) {
        // Before the activate, so a request that flips the fill shows it on
        // this frame rather than the next.
        apply_background(cfg.scene_slot, q);
        engine_scene_activate(cfg.scene_slot);
    }

            set_camera_params(W, H, q.model, "NONE",
                              tvp(vm, 4, {1, 4, 4}),
                              tvp(intr, 4, {1, 4}),
                              tvp(dist0, 4, {1, 8}));
            // A frame for a file, or one an effect rewrites the splats for,
            // renders sorted: it gets one pass, not a running average.
            const bool stochastic = engine_stochastic_enabled() && !q.raw &&
                                    !q.before_render && !q.after_render;
            if (stochastic) {
                uint64_t key = std::hash<std::string>{}(q.model + '\n' + primitive);
                auto mix = [&key](const void* p, size_t n) {
                    key ^= std::hash<std::string_view>{}(
                               std::string_view((const char*)p, n)) +
                           0x9e3779b97f4a7c15ull + (key << 6) + (key >> 2);
                };
                const int step = hooks.current_step ? hooks.current_step() : 0;
                mix(vm, sizeof vm);
                mix(intr, sizeof intr);
                mix(&sh_deg, sizeof sh_deg);
                mix(&step, sizeof step);
                engine_arm_stochastic(cfg.scene_slot + 1, key);
            }
            BackgroundView view(cfg.background_draw_on && q.key == "rgb_raw",
                                cfg.background_base_view);
            forward_3dgs(primitive, sh_deg, cfg.packed,
                         want_median, want_dist ? 2 : 0,
                         q.key == "render_normal");
            if (!draw_on_device()) draw_on_host();
            if (stochastic)
                res.refining = engine_stochastic_frames() < engine_stochastic_frame_target();
        }
        if (q.show_cams && !cfg.held_out_cameras.empty()) {
            auto project = [&](const std::array<float, 3>& origin, const std::array<float, 3>& offset, double pixel[2]) {
                double p[3], ray[3];
                for (int k = 0; k < 3; k++) p[k] = origin[k] + cfg.base_camera_size*q.cam_size_scale*offset[k] - c2w[k*4+3];
                for (int k = 0; k < 3; k++) ray[k] = (k ? -1 : 1)*(c2w[k]*p[0]+c2w[4+k]*p[1]+c2w[8+k]*p[2]);
                const float dist[8] = {};
                if (!camhost::project_ray(ray, (int)camera_model_from_name(q.model), 0, dist, pixel)) return false;
                pixel[0] = pixel[0]*q.fx + q.cx;
                pixel[1] = pixel[1]*q.fy + q.cy;
                return std::isfinite(pixel[0]) && std::isfinite(pixel[1]);
            };
            for (const auto& line : cfg.held_out_cameras) {
                double a[2], b[2];
                if (!project(line.origin, line.a, a) || !project(line.origin, line.b, b)) continue;
                double dx = b[0]-a[0], dy = b[1]-a[1];
                if (std::abs(dx) > W/2 || std::abs(dy) > H/2) continue;
                int steps = (int)std::ceil(std::max(std::abs(dx), std::abs(dy)));
                for (int j = 0; j <= steps; j++) {
                    double t = steps ? (double)j/steps : 0;
                    double x = a[0]+t*dx, y = a[1]+t*dy;
                    if (x < 0 || y < 0 || x >= W || y >= H) continue;
                    size_t pixel = ((size_t)y*W+(size_t)x)*3;
                    out_host[pixel] = 255; out_host[pixel+1] = 89; out_host[pixel+2] = 166;
                }
            }
        }
        return out_host;
    }
};


// ===========================================================================
// RenderWorker
// ===========================================================================

RenderWorker::RenderWorker() : _impl(new Impl) {}
RenderWorker::~RenderWorker() { stop(); }

void RenderWorker::start(ViewerRenderConfig cfg, ViewerHooks hooks) {
    Impl& im = *_impl;
    im.cfg = std::move(cfg);
    im.hooks = std::move(hooks);
    im.running = true;
    im.worker = std::thread([&im] { im.worker_loop(); });
}

void RenderWorker::stop() {
    Impl& im = *_impl;
    if (!im.running.exchange(false)) return;
    im.cv_work.notify_all();
    if (im.worker.joinable()) im.worker.join();
}

uint64_t RenderWorker::submit(const ViewRequest& q) { return _impl->submit(q); }

bool RenderWorker::wait_result(uint64_t id, ViewResult& out, double timeout_s) {
    return _impl->wait_result(id, out, timeout_s);
}

bool RenderWorker::try_get_result(uint64_t id, ViewResult& out) {
    return _impl->try_get_result(id, out);
}

bool RenderWorker::take_result(uint64_t id, ViewResult& out, double timeout_s) {
    return _impl->take_result(id, out, timeout_s);
}

const ViewerRenderConfig& RenderWorker::config() const { return _impl->cfg; }

void RenderWorker::set_region_overlay(std::shared_ptr<const spirula::RegionOverlay> ov) {
    std::lock_guard<std::mutex> lk(_impl->mu);
    _impl->overlay = std::move(ov);
}

std::vector<std::string> RenderWorker::buffer_keys(const std::string& primitive) const {
    return viewer_buffer_keys(_impl->cfg, primitive);
}

std::vector<std::string> viewer_buffer_keys(const ViewerRenderConfig& cfg,
                                            const std::string& primitive) {
    // A stochastic depth's finite differences are noise, and its renders carry
    // no median or distortion.
    const bool stochastic = engine_stochastic_enabled();
    std::vector<std::string> keys;
    keys.reserve(16);
    keys.push_back("rgb");
    if (cfg.color_space_on || cfg.background_draw_on) keys.push_back("rgb_raw");
    keys.push_back("depth");
    keys.push_back("alpha");
    if (!stochastic) keys.push_back("depth_normal");
    if (engine_primitive_renders_normal(primitive.empty() ? cfg.primitive : primitive))
        keys.push_back("render_normal");
    if (cfg.output_median && !stochastic) {
        keys.push_back("depth_median");
        keys.push_back("normal_median");
    }
    // Distortion buffers only when a distortion regularizer is configured:
    // they are full-resolution never-freed pool allocations, so with zero
    // reg weights they are neither offered nor computed (no VRAM).
    if (cfg.distortion_reg_on && !stochastic) {
        keys.push_back("rgb_distortion");
        keys.push_back("depth_distortion");
    }
    if (cfg.sh_degree != 0 || cfg.sb_lobes > 0) keys.push_back("sh");
    if (cfg.refinement_score) keys.push_back("refinement_score");
    return keys;
}

float viewer_camera_size_heuristic(const PostSplitCameras& post) {
    return (float)camhost::frustum_display_size(post.c2w_flip.data(), post.n_post);
}

float viewer_upload_cameras(const PostSplitCameras& post) {
    // No training cameras is a legitimate state: serving a bare PLY has none.
    // Skip the upload rather than initializing an empty camera table -- the
    // frustum overlay and the thumbnail cache simply have nothing to draw,
    // and engine_viewer_init rejects N_post=0.
    if (post.n_post <= 0) return 0.0f;
    float camera_size = viewer_camera_size_heuristic(post);
    engine_viewer_init(
        tvp(post.post_models.data(), 4, {post.n_post}),
        tvp(post.intrins.data(), 4, {post.n_post, 4}),
        tvp(post.dist_coeffs.data(), 4, {post.n_post, kCameraDistortionParams}),
        tvp(post.post_distortions.data(), 4, {post.n_post}),
        tvp(post.c2w_flip.data(), 4, {post.n_post, 3, 4}),
        tvp(post.post_widths.data(), 4, {post.n_post}),
        tvp(post.post_heights.data(), 4, {post.n_post}),
        camera_size);
    return camera_size;
}

bool viewer_pixel_ray(int camera_model, float u, float v, float dir[3]) {
    constexpr float kPi = 3.14159265358979323846f;
    if (camera_model == 4) {
        dir[0] = dir[1] = 0.0f;
        dir[2] = 1.0f;
        return true;
    }
    if (camera_model == 3) {                       // equirectangular
        if (std::abs(u) > kPi || std::abs(v) > 0.5f * kPi) return false;
        float cl = std::cos(v);
        dir[0] = cl * std::sin(u);
        dir[1] = std::sin(v);
        dir[2] = cl * std::cos(u);
        return true;
    }
    if (camera_model == 1) {                       // fisheye (equidistant)
        float r = std::sqrt(u*u + v*v);
        if (r >= kPi) return false;
        float s = r < 1e-3f ? 1.0f - r*r/6.0f : std::sin(r) / r;
        dir[0] = u * s;
        dir[1] = v * s;
        dir[2] = std::cos(r);
        return true;
    }
    if (camera_model == 2) {                       // equisolid
        float r2 = u*u + v*v;
        if (r2 >= 4.0f) return false;
        float s = std::sqrt(std::max(0.0f, 1.0f - 0.25f * r2));
        dir[0] = u * s;
        dir[1] = v * s;
        dir[2] = 1.0f - 0.5f * r2;
        return true;
    }
    float n = std::sqrt(u*u + v*v + 1.0f);         // pinhole
    dir[0] = u / n;
    dir[1] = v / n;
    dir[2] = 1.0f / n;
    return true;
}

bool viewer_ray_pixel(int camera_model, const float dir[3], float& u, float& v) {
    constexpr float kPi = 3.14159265358979323846f;
    const float x = dir[0], y = dir[1], z = dir[2];
    if (camera_model == 4) {
        u = x;
        v = y;
        return z > 0.0f;
    }
    const float len = std::sqrt(x*x + y*y + z*z);
    if (!(len > 0.0f)) return false;
    if (camera_model == 3) {                       // equirectangular
        u = std::atan2(x, z);
        v = std::asin(std::clamp(y / len, -1.0f, 1.0f));
        return true;
    }
    if (camera_model == 0) {                       // pinhole
        if (z <= 1e-9f) return false;
        u = x / z;
        v = y / z;
        return true;
    }
    const float r_xy = std::sqrt(x*x + y*y);
    const float theta = std::atan2(r_xy, z);       // angle off the axis
    float r;
    if (camera_model == 1) {                       // fisheye (equidistant)
        if (theta >= kPi) return false;
        r = theta;
    } else {                                       // equisolid
        r = 2.0f * std::sin(0.5f * theta);
        if (r >= 2.0f) return false;
    }
    const float s = r_xy > 1e-12f ? r / r_xy : 0.0f;
    u = x * s;
    v = y * s;
    return true;
}

void viewer_upload_grid(const PostSplitCameras& post) {
    // Scene radius in the engine (training/saved) frame = max camera |p|;
    // camera positions are the translation column of c2w (the y/z flip
    // leaves it untouched).
    double radius = 0.0;
    for (int64_t i = 0; i < post.n_post; i++) {
        const float* M = &post.c2w_flip[i*12];
        radius = std::max(radius,
                          std::sqrt((double)M[3]*M[3] + (double)M[7]*M[7] +
                                    (double)M[11]*M[11]));
    }
    engine_viewer_set_grid((float)std::max(radius, 1e-6), 0.0f);
}
