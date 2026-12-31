#include "engine/Engine.h"
#include "engine/EngineState.h"

#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <stdexcept>

namespace {
constexpr int W = 15, H = 13, N = W*H;
using Planes = std::array<float4,N>;
using Image = std::array<float2,N>;

void check(bool pass, const char* message) {
    if (!pass) throw std::runtime_error(message);
}

template<class T>
void upload(T* dst, const T* src, size_t count) {
    backend::memcpy_sync(dst,src,count*sizeof(T),backend::MemcpyKind::HostToDevice);
}

template<class T>
void download(T* dst, const T* src, size_t count) {
    backend::memcpy_sync(dst,src,count*sizeof(T),backend::MemcpyKind::DeviceToHost);
}

void check_close(float actual, float expected, const char* label) {
    if (!(std::abs(actual-expected) < 0.0003f + 0.015f*std::abs(expected))) {
        std::fprintf(stderr,"%s %.7g vs %.7g\n", label, actual, expected);
        throw std::runtime_error(label);
    }
}

struct Fixture {
    PlanarLoss loss{};
    DeviceVector<float4> planes;
    DeviceVector<float2> reference, neighbor;
    DeviceVector<float> totals, transmittance;
    DeviceVector<float3> colors;
    DeviceVector<uint8_t> mask;
    Planes input{}, gradient{};
    std::array<float3,N> rgb{};
    std::array<uint8_t,N> valid{};
    std::array<float,N> ts{};
    Image other{};
    float values[3]{};

    Fixture() {
        planes.resize(PoolSlot::PlanarPlane,N);
        reference.resize(PoolSlot::PlanarReference,N);
        neighbor.resize(PoolSlot::PlanarNeighbor,N);
        totals.resize(PoolSlot::PlanarTotals,3);
        colors.resize(PoolSlot::GtRgb,N);
        mask.resize(PoolSlot::GtAlpha,N);
        transmittance.resize(PoolSlot::RenderTs,N);
        loss.reference = {{20,19,7.5f,6.5f},{{1,0,0,0},{0,1,0,0},{0,0,1,0}},W,H};
        loss.neighbor = loss.reference;
        loss.relative[0] = {1,0,0,0.12f};
        loss.relative[1] = {0,1,0,0.04f};
        loss.relative[2] = {0,0,1,0};
        loss.image = reference.data_ptr();
        loss.other = neighbor.data_ptr();
        loss.plane = planes.data_ptr();
        loss.totals = totals.data_ptr();
        loss.tau = 2.f;
        valid.fill(1);
        for (int i = 0; i < N; ++i) {
            const int x = i%W, y = i/W;
            float a = 0.4f + 0.2f*std::sin(0.7f*x+0.5f*y);
            rgb[i] = {a,a,a};
            input[i] = {0.1f,-0.05f,-0.8f,1.5f+0.03f*x+0.02f*y};
            other[i] = {2.3f+0.004f*x, 0.5f+0.2f*std::cos(0.65f*x+0.6f*y)};
        }
    }

    float evaluate(bool run_prepare = true) {
        upload(planes.data_ptr(),input.data(),N);
        if (run_prepare) {
            upload(colors.data_ptr(),rgb.data(),N);
            upload(mask.data_ptr(),valid.data(),N);
            upload(transmittance.data_ptr(),ts.data(),N);
            planar_prepare(loss.reference,BufferView<4>(colors.data_ptr(),4,{1,H,W,3}),
                           DeviceTensor3D<uint8_t>(mask.data_ptr(),1,H,W),
                           planes.data_ptr(),transmittance.data_ptr(),reference.data_ptr());
        }
        upload(neighbor.data_ptr(),other.data(),N);
        totals.zero();
        planar_evaluate(loss);
        download(values,totals.data_ptr(),3);
        download(gradient.data(),planes.data_ptr(),N);
        for (auto g : gradient)
            check(std::isfinite(g.x+g.y+g.z+g.w),"nonfinite gradient");
        return values[0]+values[1]+values[2];
    }

    void finite_difference(float3 weights, bool run_prepare = true) {
        loss.weights = weights;
        check(evaluate(true) > 0,"missing loss");
        int center = N/2;
        float4 g = gradient[center];
        const float analytic[] = {g.x,g.y,g.z,g.w};
        float4& plane = input[center];
        float* fields[] = {&plane.x,&plane.y,&plane.z,&plane.w};
        for (int j = 0; j < 4; ++j) {
            float original = *fields[j];
            *fields[j] = original + 0.001f;
            float high = evaluate(run_prepare);
            *fields[j] = original - 0.001f;
            float low = evaluate(run_prepare);
            *fields[j] = original;
            check_close(analytic[j],(high-low)/0.002f,"plane derivative");
        }
    }

    void run() {
        // Local plane consistency holds neighbor depths fixed during backprop.
        finite_difference({0.1f,0,0}, false);
        finite_difference({0,0.1f,0});
        finite_difference({0,0,0.1f});
        {
            const auto saved = input;
            input.fill({0.35f,-0.2f,-0.915f,2.0f});
            loss.weights = {1,0,0};
            check(evaluate() == 0.f,"slanted plane loss");
            for (auto g : gradient)
                check(g.x == 0 && g.y == 0 && g.z == 0 && g.w == 0,"slanted plane grad");
            input = saved;
        }
        loss.weights = {};
        check(evaluate() == 0,"zero weights");
        for (auto g : gradient) check(g.x == 0 && g.y == 0 && g.z == 0 && g.w == 0,"zero adjoint");
        loss.weights = {1,1,1};
        input[N/2] = {1,0,0,1};
        valid[0] = 0;
        valid[1] = 2;
        ts[2] = 0.6f;
        evaluate();
        Image prepared;
        download(prepared.data(),reference.data_ptr(),N);
        for (int i : {0,1,2,N/2}) check(prepared[i].x == 0 && gradient[i].w == 0,"invalid pixel");
        loss.weights = {0,0,1};
        for (int i = 0; i < N; ++i) other[i].y = rgb[i].x;
        float textured = evaluate();
        check(textured > 0,"textured patch");
        for (auto& pixel : other) pixel.y = 0.75f*pixel.y + 0.1f;
        check_close(evaluate(), textured, "affine exposure");
        for (int x = 0; x < W; ++x) check(gradient[x].w == 0,"patch border");
        for (auto& pixel : other) pixel.y = 0.5f;
        check(evaluate() == 0,"flat patch");
        for (int i = 0; i < N; ++i) other[i].y = rgb[i].x;
        loss.tau = 1e-6f;
        check(evaluate() == 0,"reprojection gate");
    }
};

void raster(const char* primitive) {
    engine_reset();
    float mean[] = {0.01f,0,2, -0.02f,0,2.4f};
    float quat[] = {1,0,0,0, 1,0,0,0};
    float scale[] = {-0.5f,-0.5f,-3, -0.5f,-0.5f,-3};
    float opacity[] = {0.5f,1.f};
    float dc[] = {0.5f,0.5f,0.5f, 0.3f,0.3f,0.3f};
    float sh[18]{};
    float view[] = {1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    float intr[] = {20,19,7.5f,6.5f};
    float dist[8]{};
    set_data_3dgs(2,{mean,4,{2,3}},{quat,4,{2,4}},{scale,4,{2,3}},
                  {opacity,4,{2,1}},{dc,4,{2,3}},{sh,4,{2,3,3}},0);
    set_camera_params(W,H,"PINHOLE","NONE",{view,4,{1,4,4}},{intr,4,{1,4}},{dist,4,{1,8}});
    auto& e = engine();
    DeviceVector<float4> planes;
    planes.resize(PoolSlot::PlanarPlane,N);
    auto render = [&](bool planar) {
        if (planar) e.fwd.plane = planes;
        forward_3dgs(primitive,0,true,false,0,false);
        std::array<float3,N> pixels;
        download(pixels.data(),std::get<0>(e.fwd.renders).data_ptr(),N);
        return pixels;
    };
    auto plain = render(false);
    auto extra = render(true);
    check(std::memcmp(plain.data(),extra.data(),sizeof(plain)) == 0,"RGB changed");
    const int center = N/2;
    float4 plane;
    download(&plane,planes.data_ptr()+center,1);
    float depth;
    download(&depth,std::get<1>(e.fwd.renders).data_ptr()+center,1);
    check(plane.w/-plane.z > 2.f && plane.w/-plane.z < 2.4f,"blended plane");
    check_close(plane.w/-plane.z,depth,"parallel planes");
    Planes seeds{};
    seeds[center] = {0.2f,0.1f,0.5f,1.f};
    e.fwd.v_plane.resize(PoolSlot::PlanarPlane,N);
    upload(e.fwd.v_plane.data_ptr(),seeds.data(),N);
    float zero[3*N]{};
    engine_backward_from_render_grad(zero,zero,zero);
    float3 v_mean;
    float4 v_quat;
    float v_opacity;
    download(&v_mean,e.grad.means.data_ptr(),1);
    download(&v_quat,e.grad.quats.data_ptr(),1);
    download(&v_opacity,e.grad.opacities.data_ptr(),1);
    auto value = [&]() {
        upload(reinterpret_cast<float*>(e.world.means.data_ptr()),mean,3);
        upload(reinterpret_cast<float*>(e.world.quats.data_ptr()),quat,4);
        upload(e.world.opacities.data_ptr(),opacity,1);
        render(true);
        float4 p;
        download(&p,planes.data_ptr()+center,1);
        return p.x*0.2f+p.y*0.1f+p.z*0.5f+p.w;
    };
    auto difference = [&](float& field) {
        float original = field;
        field = original + 0.001f;
        float high = value();
        field = original - 0.001f;
        float low = value();
        field = original;
        return (high-low)/0.002f;
    };
    check_close(v_mean.z,difference(mean[2]),"mean derivative");
    check_close(v_quat.y,difference(quat[1]),"rotation derivative");
    check_close(v_opacity,difference(opacity[0]),"opacity derivative");
}
}

int main() {
    try {
        Fixture().run();
        raster("3dgut");
        raster("2dgs");
        engine_reset();
        if (const char* error = backend::last_error()) throw std::runtime_error(error);
        std::puts("planar gradients and masks passed");
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr,"%s\n",e.what());
        return 1;
    }
}
