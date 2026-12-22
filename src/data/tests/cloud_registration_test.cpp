// cloud_registration_test -- register_clouds() on scenes made here: two
// samplings of one scene, each with its own density, noise and stray points,
// one of them moved by a known similarity.

#include "data/CloudRegistration.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <limits>
#include <random>
#include <string>
#include <vector>

using spirula::RegisterOptions;
using spirula::RegisterResult;
using spirula::Sim3;

namespace {

int g_failures = 0;

void check(bool ok, const std::string& what) {
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) g_failures++;
}

struct Cloud {
    std::vector<float> xyz;
    std::mt19937 rng;
    double noise = 0.0;
    explicit Cloud(uint32_t seed, double sigma) : rng(seed), noise(sigma) {}

    double uniform(double a, double b) { return std::uniform_real_distribution<double>(a, b)(rng); }
    void add(double x, double y, double z) {
        std::normal_distribution<double> g(0.0, 1.0);
        for (double v : {x, y, z}) xyz.push_back((float)(v + noise * g(rng)));
    }
    // A parallelogram from `o` along `a` and `b`.
    void sheet(int n, std::array<double, 3> o, std::array<double, 3> a, std::array<double, 3> b) {
        for (int i = 0; i < n; i++) {
            const double u = uniform(0, 1), v = uniform(0, 1);
            add(o[0] + u*a[0] + v*b[0], o[1] + u*a[1] + v*b[1], o[2] + u*a[2] + v*b[2]);
        }
    }
    void box(int n, std::array<double, 3> lo, std::array<double, 3> size) {
        const double w = size[0], d = size[1], h = size[2];
        const std::array<double, 3> x{w, 0, 0}, y{0, d, 0}, z{0, 0, h}, hi{lo[0]+w, lo[1]+d, lo[2]+h};
        const double per = n / (2 * (w*d + w*h + d*h));
        sheet((int)(per*w*d), {lo[0], lo[1], hi[2]}, x, y);
        sheet((int)(per*w*h), lo, x, z);
        sheet((int)(per*w*h), {lo[0], hi[1], lo[2]}, x, z);
        sheet((int)(per*d*h), lo, y, z);
        sheet((int)(per*d*h), {hi[0], lo[1], lo[2]}, y, z);
    }
    void strays(int n, double reach) {
        for (int i = 0; i < n; i++) add(uniform(-reach, reach), uniform(-reach, reach), uniform(-reach, reach));
    }
    std::vector<float> moved(const Sim3& T) const {
        std::vector<float> out;
        for (size_t i = 0; i < xyz.size(); i += 3) {
            const double p[3] = {xyz[i], xyz[i+1], xyz[i+2]};
            double q[3];
            T.apply(p, q);
            for (double v : q) out.push_back((float)v);
        }
        return out;
    }
};

Sim3 similarity(double s, std::array<double, 3> axis, double angle, std::array<double, 3> t) {
    const double n = std::sqrt(axis[0]*axis[0] + axis[1]*axis[1] + axis[2]*axis[2]), o[3] = {0, 0, 0};
    const double a[3] = {axis[0]/n, axis[1]/n, axis[2]/n};
    Sim3 T = Sim3::rotation_about(a, angle, o);
    T.s = s;
    std::copy(t.begin(), t.end(), T.t);
    return T;
}

RegisterResult align(const std::vector<float>& src, const std::vector<float>& dst, const RegisterOptions& opt = {}) {
    return spirula::register_clouds(src.data(), (int64_t)src.size() / 3, dst.data(), (int64_t)dst.size() / 3, opt);
}

// `src` should have landed where `truth` puts it: nine points in ten within
// half a percent of their distance from the middle, or of the scene's radius.
void check_recovers(const RegisterResult& r, const std::vector<float>& src, const Sim3& truth, const std::string& what) {
    std::vector<std::array<double, 3>> got, want;
    for (size_t i = 0; i + 2 < src.size(); i += 3) {
        const double p[3] = {src[i], src[i+1], src[i+2]};
        if (!std::isfinite(p[0] + p[1] + p[2])) continue;
        got.emplace_back();
        want.emplace_back();
        r.T.apply(p, got.back().data());
        truth.apply(p, want.back().data());
    }
    auto at = [](std::vector<double> v, double share) {
        std::sort(v.begin(), v.end());
        return v[(size_t)(share * (double)(v.size() - 1))];
    };
    auto distance = [](const std::array<double, 3>& a, const std::array<double, 3>& b) {
        return std::sqrt((a[0]-b[0])*(a[0]-b[0]) + (a[1]-b[1])*(a[1]-b[1]) + (a[2]-b[2])*(a[2]-b[2]));
    };
    std::array<double, 3> middle;
    for (size_t k = 0; k < 3; k++) {
        std::vector<double> v;
        for (const auto& p : want) v.push_back(p[k]);
        middle[k] = at(std::move(v), 0.5);
    }
    std::vector<double> reach, off;
    for (const auto& p : want) reach.push_back(distance(p, middle));
    const double radius = at(reach, 0.5);
    for (size_t i = 0; i < want.size(); i++) off.push_back(distance(got[i], want[i]) / std::max(reach[i], radius));
    const double worst = at(std::move(off), 0.9);
    std::printf("      off by %.3f%%, overlap %.2f\n", worst * 100.0, r.overlap);
    check(r.ok && worst < 0.005, what);
}

// Aligns `src`, moved off `dst`'s frame by `moved`, and expects it back.
void check_back(const Cloud& src, const Sim3& moved, const std::vector<float>& dst, const std::string& what,
                const RegisterOptions& opt = {}) {
    const std::vector<float> from = src.moved(moved);
    check_recovers(align(from, dst, opt), from, moved.inverse(), what);
}

// A furnished corner of a room, 4 x 3 x 2.5.
Cloud room(uint32_t seed, double density) {
    Cloud c(seed, 0.006);
    auto n = [density](double v) { return (int)(v * density); };
    c.sheet(n(6000), {0, 0, 0}, {4, 0, 0}, {0, 3, 0});
    c.sheet(n(3500), {0, 0, 0}, {0, 3, 0}, {0, 0, 2.5});
    c.sheet(n(2800), {0, 0, 0}, {4, 0, 0}, {0, 0, 2.5});
    c.box(n(2600), {1.4, 1.1, 0}, {0.6, 0.5, 0.7});
    c.box(n(1500), {3.0, 0.2, 0}, {0.5, 0.9, 1.6});
    c.strays(n(400), 5.0);
    return c;
}

// A subject on open ground among far trunks. `detail` puts more of the points
// on the subject and `far_share` on the background, as photos and splats do.
Cloud outdoors(uint32_t seed, double detail, double far_share) {
    Cloud c(seed, 0.008);
    c.box((int)(9000 * detail), {-0.5, -0.2, 0.0}, {1.0, 0.4, 0.8});
    c.box((int)(4000 * detail), {-0.9, 0.3, 0.0}, {0.3, 0.3, 1.3});
    c.box((int)(3000 * detail), {0.7, -0.9, 0.0}, {0.9, 0.35, 0.3});
    for (int i = 0; i < 9000; i++) {
        const double r = 6.0 * std::pow(c.uniform(0, 1), detail > 1 ? 1.2 : 0.6), a = c.uniform(0, 6.2831853);
        c.add(r * std::cos(a), r * std::sin(a), 0.0);
    }
    std::mt19937 place(5);
    std::uniform_real_distribution<double> u(0, 1);
    for (int k = 0; k < 17; k++) {
        const double a = 6.2831853 * u(place), r = 5.0 + 9.0 * u(place), w = 0.2 + 0.4 * u(place), h = 2.0 + 4.0 * u(place);
        for (int i = 0; i < (int)(600 * far_share); i++) {
            const double b = c.uniform(0, 6.2831853);
            c.add(r * std::cos(a) + w * std::cos(b), r * std::sin(a) + w * std::sin(b), c.uniform(0, h));
        }
    }
    c.strays((int)(1500 * far_share), 20.0);
    return c;
}

// No flat surface anywhere: a lumpy, lopsided ball.
Cloud lump(uint32_t seed) {
    Cloud c(seed, 0.003);
    std::normal_distribution<double> g(0.0, 1.0);
    for (int i = 0; i < 20000; i++) {
        double d[3] = {g(c.rng), g(c.rng), g(c.rng)};
        const double n = std::sqrt(d[0]*d[0] + d[1]*d[1] + d[2]*d[2]);
        for (double& v : d) v /= n;
        const double r = 1.0 + 0.35 * std::sin(2.1 * d[0] + 0.4) * std::cos(3.3 * d[1]) + 0.3 * d[2] * d[0] +
                         0.25 * std::exp(-8.0 * ((d[0]-0.6)*(d[0]-0.6) + (d[1]-0.7)*(d[1]-0.7) + d[2]*d[2]));
        c.add(r * d[0], 0.8 * r * d[1], 1.2 * r * d[2]);
    }
    return c;
}

}  // namespace

int main() {
    const Sim3 tipped = similarity(1.0 / 1.35, {0.48, -0.60, 0.64}, 2.15, {-4.2, 6.5, -2.3});
    const Sim3 over = similarity(1.0, {1, 0.1, 0}, 3.1, {2.5, -3.0, 4.0});
    const auto t0 = std::chrono::steady_clock::now();
    const Cloud a = room(1, 1.0), b = room(2, 0.7);

    check_back(b, tipped, a.xyz, "a room, tipped and scaled");
    {
        const Sim3 tiny = similarity(0.02, {0, 1, 1}, -1.3, {10, 0, 3});
        check_back(b, tiny, a.xyz, "fifty times smaller");
        const Sim3 away = similarity(1.7, {1, 1, 0}, 0.9, {41000, -25000, 900});
        check_recovers(align(a.xyz, b.moved(away)), a.xyz, away, "tens of kilometres from the origin");
    }
    {
        RegisterOptions rigid;
        rigid.estimate_scale = false;
        check_back(b, over, a.xyz, "upside down, scale locked", rigid);
        check(align(b.moved(over), a.xyz, rigid).T.s == 1.0, "a locked scale stays exactly 1");
        check(!align(b.moved(similarity(1.8, {1, 0, 0}, 0.4, {0, 0, 0})), a.xyz, rigid).ok,
              "locked scale and models of different size: refused");
    }
    {
        // What a sparse cloud and splats of one scene differ by.
        const Cloud sparse = outdoors(3, 1.6, 0.5), dense = outdoors(4, 0.7, 1.0);
        check_back(sparse, tipped, dense.xyz, "subject against background: sparse to dense");
        check_back(dense, tipped, sparse.xyz, "subject against background: dense to sparse");
    }
    check_back(lump(7), tipped, lump(8).xyz, "an object with no flat surface");
    {
        // The floor is two triangles, the box in the middle of it thousands.
        std::vector<std::array<float, 3>> v{{0, 0, 0}, {4, 0, 0}, {4, 3, 0}, {0, 3, 0}, {0, 0, 2.5f}, {4, 0, 2.5f}, {0, 3, 2.5f}};
        std::vector<std::array<int, 3>> f{{0, 1, 2}, {0, 2, 3}, {0, 1, 5}, {0, 5, 4}, {0, 3, 6}, {0, 6, 4}};
        auto grid = [&](std::array<float, 3> o, std::array<float, 3> x, std::array<float, 3> y) {
            const int k = 24, base = (int)v.size();
            for (int i = 0; i <= k; i++)
                for (int j = 0; j <= k; j++) {
                    std::array<float, 3> p;
                    for (size_t c = 0; c < 3; c++) p[c] = o[c] + x[c] * (float)i / k + y[c] * (float)j / k;
                    v.push_back(p);
                }
            for (int i = 0; i < k; i++)
                for (int j = 0; j < k; j++) {
                    const int p = base + i * (k + 1) + j;
                    f.push_back({p, p + 1, p + k + 1});
                    f.push_back({p + 1, p + k + 2, p + k + 1});
                }
        };
        auto solid = [&](std::array<float, 3> lo, std::array<float, 3> s) {
            grid({lo[0], lo[1], lo[2] + s[2]}, {s[0], 0, 0}, {0, s[1], 0});
            grid(lo, {s[0], 0, 0}, {0, 0, s[2]});
            grid({lo[0], lo[1] + s[1], lo[2]}, {s[0], 0, 0}, {0, 0, s[2]});
            grid(lo, {0, s[1], 0}, {0, 0, s[2]});
            grid({lo[0] + s[0], lo[1], lo[2]}, {0, s[1], 0}, {0, 0, s[2]});
        };
        solid({1.4f, 1.1f, 0}, {0.6f, 0.5f, 0.7f});
        solid({3.0f, 0.2f, 0}, {0.5f, 0.9f, 1.6f});
        const std::vector<float> mesh = spirula::surface_samples(v, f, 40000);
        int64_t floor = 0;
        for (size_t i = 0; i < mesh.size(); i += 3) floor += mesh[i + 2] < 1e-6f;
        check(mesh.size() == 120000 && floor > 2000, "two triangles of floor get their share of the samples");
        check_back(b, tipped, mesh, "a cloud to a mesh");
        check(spirula::surface_samples({}, {}, 100).empty(), "no faces, no samples");
        v.assign(3, {1, 1, 1});
        check(spirula::surface_samples(v, {{0, 1, 2}}, 100).size() % 3 == 0, "a mesh of no area does not divide by it");
    }
    check(!align(outdoors(3, 1.0, 1.0).xyz, a.xyz).ok, "two different scenes: refused");
    {
        // Four quarter turns fit equally well, and nothing says which.
        Cloud c(11, 0.004), d(12, 0.004);
        c.box(12000, {-1, -1, 0}, {2, 2, 0.7});
        d.box(12000, {-1, -1, 0}, {2, 2, 0.7});
        check(!align(c.moved(tipped), d.xyz).ok, "a square box, the same from four sides: refused");
    }
    {
        check(!align({}, a.xyz).ok && !align(a.xyz, std::vector<float>(60, 1.0f)).ok, "nothing, or too little: refused");
        check(!align(std::vector<float>(3000, 2.0f), a.xyz).ok, "a thousand copies of one point: refused");
        std::vector<float> holes = b.moved(tipped);
        for (size_t i = 0; i < holes.size(); i += 21) holes[i] = std::numeric_limits<float>::quiet_NaN();
        check_recovers(align(holes, a.xyz), holes, tipped.inverse(), "points that are not numbers are skipped");
        std::atomic<bool> stop{true};
        RegisterOptions opt;
        opt.cancel = &stop;
        check(!align(b.xyz, a.xyz, opt).ok, "cancelled: no answer");
        const RegisterResult p = align(b.xyz, a.xyz), q = align(b.xyz, a.xyz);
        check(p.T.s == q.T.s && std::equal(p.T.t, p.T.t + 3, q.T.t), "the same input gives the same answer");
    }
    std::printf("%s in %.1f s\n", g_failures ? "FAILED" : "all passed",
                std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
    return g_failures ? 1 : 0;
}
