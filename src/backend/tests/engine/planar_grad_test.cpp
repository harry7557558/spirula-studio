#include "core/Camera.h"
#include "engine/Engine.h"
#include "engine/EngineState.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <vector>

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

void check_close(float actual, float expected, const char* label, float absolute = 0.0003f) {
    if (!(std::abs(actual-expected) < absolute + 0.015f*std::abs(expected))) {
        std::fprintf(stderr,"%s %.7g vs %.7g\n", label, actual, expected);
        throw std::runtime_error(label);
    }
}

struct Lens {
    CameraModelType model;
    CameraDistortionType distortion;
    std::array<float,kCameraDistortionParams> dist, other;
};

const Lens kLenses[] = {
    {CameraModelType::PINHOLE,   CameraDistortionType::None,      {}, {}},
    {CameraModelType::PINHOLE,   CameraDistortionType::OpenCV,
        {-0.2f,0.05f,0.01f,-0.008f}, {-0.1f,0.02f,-0.006f,0.01f}},
    {CameraModelType::PINHOLE,   CameraDistortionType::ThinPrism,
        {-0.2f,0.05f,0.01f,0,0.01f,-0.008f,0.004f,-0.003f}, {-0.1f,0.02f,0,0,0.005f,0.004f,-0.002f,0.003f}},
    {CameraModelType::FISHEYE,   CameraDistortionType::None,      {}, {}},
    {CameraModelType::FISHEYE,   CameraDistortionType::OpenCV,
        {-0.03f,0.01f,0.004f,-0.003f}, {0.02f,-0.01f,-0.002f,0.004f}},
    {CameraModelType::FISHEYE,   CameraDistortionType::ThinPrism,
        {-0.03f,0.01f,-0.002f,0.0005f,0.004f,-0.003f,0.002f,-0.001f}, {0.02f,-0.01f,0,0,-0.002f,0.004f,0.001f,0.002f}},
    {CameraModelType::EQUISOLID, CameraDistortionType::None,      {}, {}},
    {CameraModelType::EQUISOLID, CameraDistortionType::ThinPrism,
        {-0.03f,0.01f,-0.002f,0.0005f,0.004f,-0.003f,0.002f,-0.001f}, {0.02f,-0.01f,0,0,-0.002f,0.004f,0.001f,0.002f}},
};

void apply_lens(PlanarLoss& loss, const Lens& lens) {
    loss.reference.model = loss.neighbor.model = lens.model;
    loss.reference.distortion = loss.neighbor.distortion = lens.distortion;
    std::copy(lens.dist.begin(),lens.dist.end(),loss.reference.dist);
    std::copy(lens.other.begin(),lens.other.end(),loss.neighbor.dist);
}

struct Fixture {
    PlanarLoss loss{};
    DeviceVector<float4> planes;
    DeviceVector<float2> reference, neighbor, rays;
    DeviceVector<float> totals, transmittance;
    DeviceVector<float3> colors;
    DeviceVector<uint8_t> mask;
    Planes input{}, gradient{};
    std::array<float3,N> rgb{};
    std::array<uint8_t,N> valid{};
    std::array<float,N> ts{};
    Image other{};
    float values[3]{};

    explicit Fixture(const Lens& lens) {
        planes.resize(PoolSlot::PlanarPlane,N);
        reference.resize(PoolSlot::PlanarReference,N);
        neighbor.resize(PoolSlot::PlanarNeighbor,N);
        totals.resize(PoolSlot::PlanarTotals,3);
        colors.resize(PoolSlot::GtRgb,N);
        mask.resize(PoolSlot::GtAlpha,N);
        transmittance.resize(PoolSlot::RenderTs,N);
        loss.reference = {{20,19,7.5f,6.5f},{{1,0,0,0},{0,1,0,0},{0,0,1,0}},W,H};
        loss.neighbor = loss.reference;
        apply_lens(loss,lens);
        if (lens.distortion != CameraDistortionType::None) {
            rays.resize(PoolSlot::PlanarRays,N);
            loss.rays = rays.data_ptr();
        }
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
                           planes.data_ptr(),transmittance.data_ptr(),reference.data_ptr(),
                           loss.rays);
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
        int center = N/2;
        // Only the center's patch: a full sum rounds off more than its derivative.
        for (int i = 0; i < N; ++i)
            valid[i] = std::abs(i%W-center%W) <= 2 && std::abs(i/W-center/W) <= 2;
        check(evaluate(true) > 0,"missing loss");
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
            check_close(analytic[j],(high-low)/0.002f,"plane derivative",0.00005f);
        }
        valid.fill(1);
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
            check(evaluate() < 1e-6f*N,"slanted plane loss");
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

// Two cameras with the same kind of lens view one textured plane, so every loss
// must vanish at the true geometry and return once a coefficient is wrong.
struct TwoViews {
    static constexpr int W = 96, H = 72, N = W*H;
    PlanarLoss loss{};
    DeviceVector<float4> plane, other_plane;
    DeviceVector<float2> reference, neighbor, rays, other_rays;
    DeviceVector<float3> colors;
    DeviceVector<float> ts, totals;

    // `turn` aims both cameras away from the plane, which the shifted image
    // center then sees that far off axis.
    TwoViews(const Lens& lens, float turn) {
        // Wide enough to pass 90 degrees when turned, short of the plane's horizon.
        const bool equisolid = lens.model == CameraModelType::EQUISOLID;
        const float focal = equisolid ? 90.f : 66.f;
        const float shift = focal * (equisolid ? 2.f*std::sin(0.5f*turn) : turn);
        auto camera = [&](float angle, float3 t, float fx, float fy, float cx, float cy) {
            const float c = std::cos(angle+turn), s = std::sin(angle+turn);
            const float ct = std::cos(turn), st = std::sin(turn);
            return PlanarCamera{{fx,fy,cx+shift,cy},
                {{c,0,-s,ct*t.x-st*t.z},{0,1,0,t.y},{s,0,c,st*t.x+ct*t.z}},W,H};
        };
        loss.reference = camera(0,{0,0,0},focal,focal*1.02f,48.3f,35.6f);
        loss.neighbor = camera(0.12f,{-0.25f,0.06f,0.05f},focal*0.97f,focal,47.1f,36.4f);
        auto dot3 = [](float4 a, float4 b) { return a.x*b.x + a.y*b.y + a.z*b.z; };
        const float4* r = loss.reference.rows;
        for (int i = 0; i < 3; ++i) {
            const float4 n = loss.neighbor.rows[i];
            loss.relative[i] = {dot3(n,r[0]),dot3(n,r[1]),dot3(n,r[2]),n.w};
        }
        apply_lens(loss,lens);
        loss.tau = 1e6f;
        plane.resize(PoolSlot::PlanarPlane,N);
        other_plane.resize(PoolSlot::RenderScore,N);
        reference.resize(PoolSlot::PlanarReference,N);
        neighbor.resize(PoolSlot::PlanarNeighbor,N);
        rays.resize(PoolSlot::PlanarRays,N);
        other_rays.resize(PoolSlot::RenderMedian,N);
        colors.resize(PoolSlot::GtRgb,N);
        ts.resize(PoolSlot::RenderTs,N);
        totals.resize(PoolSlot::PlanarTotals,3);
        loss.image = reference.data_ptr();
        loss.other = neighbor.data_ptr();
        loss.plane = plane.data_ptr();
        loss.totals = totals.data_ptr();
        ts.zero();
    }

    // Two passes: the first finds each pixel's ray, the second its texture color.
    void view(const PlanarCamera& camera, DeviceVector<float4>& planes, DeviceVector<float2>& image,
              DeviceVector<float2>& codes) {
        const float3 n{0.15f,-0.1f,-std::sqrt(1.f-0.0325f)};   // plane n.x + 2.2 = 0
        const float4* r = camera.rows;
        const float3 o{-(r[0].x*r[0].w+r[1].x*r[1].w+r[2].x*r[2].w),
                       -(r[0].y*r[0].w+r[1].y*r[1].w+r[2].y*r[2].w),
                       -(r[0].z*r[0].w+r[1].z*r[1].w+r[2].z*r[2].w)};
        const float distance = 2.2f + n.x*o.x + n.y*o.y + n.z*o.z;
        std::vector<float4> p(N,float4{n.x,n.y,n.z,distance});
        std::vector<float3> rgb(N,float3{0.5f,0.5f,0.5f});
        std::vector<float2> depth(N), code(N);
        upload(planes.data_ptr(),p.data(),N);
        auto run = [&] {
            upload(colors.data_ptr(),rgb.data(),N);
            planar_prepare(camera,BufferView<4>(colors.data_ptr(),4,{1,H,W,3}),{},
                           planes.data_ptr(),ts.data_ptr(),image.data_ptr(),codes.data_ptr());
        };
        run();
        download(depth.data(),image.data_ptr(),N);
        download(code.data(),codes.data_ptr(),N);
        int seen = 0;
        for (int i = 0; i < N; ++i) {
            if (!(depth[i].x > 0)) continue;
            ++seen;
            const float u = code[i].x, v = code[i].y, rr = u*u + v*v;
            const bool pinhole = camera.model == CameraModelType::PINHOLE;
            const float k = pinhole ? 1.f : std::sqrt(1.f-0.25f*rr), z = pinhole ? 1.f : 1.f-0.5f*rr;
            const float3 d{u*k*depth[i].x,v*k*depth[i].x,z*depth[i].x};
            const float x = o.x + r[0].x*d.x + r[1].x*d.y + r[2].x*d.z;
            const float y = o.y + r[0].y*d.x + r[1].y*d.y + r[2].y*d.z;
            const float g = 0.5f + 0.2f*std::sin(2.f*x+0.7f*y) + 0.2f*std::cos(1.6f*y-0.9f*x);
            rgb[i] = {g,g,g};
        }
        check(seen > N/2,"plane out of view");
        run();
    }

    std::array<float,3> evaluate() {
        view(loss.reference,plane,reference,rays);
        totals.zero();
        planar_evaluate(loss);
        std::array<float,3> out;
        download(out.data(),totals.data_ptr(),3);
        return out;
    }

    void run(const Lens& lens, float turn) {
        const bool distorted = lens.distortion != CameraDistortionType::None;
        loss.rays = distorted ? rays.data_ptr() : nullptr;
        loss.weights = {1.f/N,1.f/N,1.f/N};
        view(loss.neighbor,other_plane,neighbor,other_rays);
        const auto good = evaluate();
        // A wrong focal length or coefficient must show, or the gate proves nothing.
        if (distorted) loss.neighbor.dist[0] += 0.1f;
        else loss.neighbor.intrinsics.x *= 1.05f;
        const auto bad = evaluate();
        std::printf("  model %d tier %d turn %.1f: smooth %.2g  geo %.3g -> %.3g px  ncc %.3g -> %.3g\n",
                    (int)lens.model,(int)lens.distortion,turn,good[0],good[1],bad[1],good[2],bad[2]);
        check(good[0] < 1e-5f,"smooth loss on a true plane");
        check(good[1] < 0.01f && bad[1] > 10*good[1],"reprojection of a true plane");
        check(good[2] < 1e-4f && bad[2] > 10*good[2],"patch match of a true plane");
    }
};

void raster(const char* primitive, const Lens& lens) {
    engine_reset();
    float mean[] = {0.01f,0,2, -0.02f,0,2.4f};
    float quat[] = {1,0,0,0, 1,0,0,0};
    float scale[] = {-0.5f,-0.5f,-3, -0.5f,-0.5f,-3};
    float opacity[] = {0.5f,1.f};
    float dc[] = {0.5f,0.5f,0.5f, 0.3f,0.3f,0.3f};
    float sh[18]{};
    float view[] = {1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    float intr[] = {20,19,7.5f,6.5f};
    float dist[8];
    std::copy(lens.dist.begin(),lens.dist.end(),dist);
    set_data_3dgs(2,{mean,4,{2,3}},{quat,4,{2,4}},{scale,4,{2,3}},
                  {opacity,4,{2,1}},{dc,4,{2,3}},{sh,4,{2,3,3}},0);
    set_camera_params(W,H,camera_model_to_string(lens.model),
                      camera_distortion_to_string(lens.distortion),{view,4,{1,4,4}},{intr,4,{1,4}},{dist,4,{1,8}});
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
        for (const Lens& lens : kLenses) {
            Fixture(lens).run();
            TwoViews(lens,0.f).run(lens,0.f);
            if (lens.model != CameraModelType::PINHOLE) TwoViews(lens,1.2f).run(lens,1.2f);
            raster("3dgut",lens);
            raster("2dgs",lens);
        }
        engine_reset();
        if (const char* error = backend::last_error()) throw std::runtime_error(error);
        std::puts("planar gradients and masks passed");
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr,"%s\n",e.what());
        return 1;
    }
}
