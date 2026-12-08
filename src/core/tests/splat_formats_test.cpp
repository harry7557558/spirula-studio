// Every splat format of checkpoint/SplatFormats.h written and read back: each
// row within its format's quantization, tags (model, Y-up) kept, sniffing by
// content, and the representations a format cannot hold refused.

#include "checkpoint/SplatCodecs.h"
#include "checkpoint/SplatFormats.h"
#include "checkpoint/SplatYUp.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace spirula;

static int g_failures = 0;
static void check(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) g_failures++;
}

static SplatCloud make_cloud(int64_t n, int sh_degree, const std::string& primitive, uint32_t seed) {
    std::mt19937 rng(seed);
    std::uniform_real_distribution<float> u(-1, 1);
    std::normal_distribution<float> g(0, 1);
    SplatCloud c;
    c.num = n;
    c.sh_degree = sh_degree;
    c.primitive = primitive;
    for (int64_t i = 0; i < n; ++i) {
        for (int a = 0; a < 3; ++a) c.means.push_back(5 * u(rng) + (a == 1 ? 2.0f : 0.0f));
        float q[4] = {g(rng), g(rng), g(rng), g(rng)};
        const float len = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
        const float sign = q[0] < 0 ? -1.0f : 1.0f;
        for (float v : q) c.quats.push_back(sign * v / len);
        for (int a = 0; a < 3; ++a) c.scales.push_back(-3.5f + 2.5f * u(rng));
        c.opacities.push_back(4 * u(rng));
        for (int a = 0; a < 3; ++a) c.features_dc.push_back(u(rng));
    }
    // View-dependent colour in a few hundred looks, as a trained scene has.
    std::vector<float> looks(size_t(200 * c.coeffs() * 3));
    for (float& v : looks) v = 0.3f * u(rng);
    for (int64_t i = 0; i < n; ++i)
        for (int64_t k = 0; k < c.coeffs() * 3; ++k)
            c.features_sh.push_back(looks[size_t((i % 200) * c.coeffs() * 3 + k)] + 0.01f * u(rng));
    return c;
}

struct Tolerance {
    float mean, scale, opacity, dc, sh, quat_dot;
};

static float sigmoid(float x) { return 1 / (1 + std::exp(-x)); }

static void compare(const SplatCloud& want, const SplatCloud& got, const std::vector<uint32_t>& order,
                    const Tolerance& t, const std::string& label) {
    check(got.num == want.num, label + ": count");
    check(got.sh_degree == want.sh_degree, label + ": SH degree " + std::to_string(got.sh_degree));
    if (got.num != want.num || got.sh_degree != want.sh_degree) return;
    float worst[6] = {}, worst_dot = 1;
    double sh_sum = 0;
    for (int64_t i = 0; i < got.num; ++i) {
        const size_t w = order.empty() ? size_t(i) : order[size_t(i)], r = size_t(i);
        for (int a = 0; a < 3; ++a) {
            worst[0] = std::max(worst[0], std::fabs(got.means[r * 3 + a] - want.means[w * 3 + a]));
            worst[1] = std::max(worst[1], std::fabs(got.scales[r * 3 + a] - want.scales[w * 3 + a]));
            worst[3] = std::max(worst[3], std::fabs(got.features_dc[r * 3 + a] - want.features_dc[w * 3 + a]));
        }
        worst[2] = std::max(worst[2], std::fabs(sigmoid(got.opacities[r]) - sigmoid(want.opacities[w])));
        float dot = 0;
        for (int k = 0; k < 4; ++k) dot += got.quats[r * 4 + k] * want.quats[w * 4 + k];
        worst_dot = std::min(worst_dot, std::fabs(dot));
        const size_t K = size_t(got.coeffs()) * 3;
        for (size_t k = 0; k < K; ++k) {
            const float d = std::fabs(got.features_sh[r * K + k] - want.features_sh[w * K + k]);
            worst[4] = std::max(worst[4], d);
            sh_sum += d;
        }
    }
    const double sh_mean = got.coeffs() ? sh_sum / double(got.num * got.coeffs() * 3) : 0;
    char buf[256];
    std::snprintf(buf, sizeof buf, ": mean %.2g scale %.2g alpha %.2g dc %.2g sh %.2g (avg %.2g) |dot| %.6f",
                  worst[0], worst[1], worst[2], worst[3], worst[4], sh_mean, worst_dot);
    check(worst[0] <= t.mean && worst[1] <= t.scale && worst[2] <= t.opacity && worst[3] <= t.dc && worst[4] <= t.sh &&
              worst_dot >= t.quat_dot,
          label + buf);
}

static bool throws(const std::function<void()>& fn) {
    try {
        fn();
    } catch (const std::exception&) {
        return true;
    }
    return false;
}

int main() {
    const fs::path dir = fs::temp_directory_path() / ("splat_formats_test_" + std::to_string(std::random_device{}()));
    fs::create_directories(dir);
    const SplatCloud cloud = make_cloud(5000, 3, "", 7);
    const std::vector<uint32_t> morton = codec::morton_order(cloud.means.data(), cloud.num);
    const std::vector<uint32_t> none;

    const Tolerance exact{1e-5f, 1e-4f, 1e-5f, 1e-5f, 1e-6f, 0.99999f};
    const Tolerance compressed{0.01f, 0.01f, 0.003f, 0.01f, 0.02f, 0.9995f};
    const Tolerance spz{2.5e-4f, 0.032f, 0.003f, 0.014f, 0.067f, 0.9995f};
    const Tolerance sog{0.002f, 0.02f, 0.005f, 0.01f, 0.03f, 0.998f};

    struct Case {
        std::string name;
        SplatFormat format;
        int version;  // SPZ or SOG; 0 the default
        const std::vector<uint32_t>* order;
        Tolerance tol;
    };
    const Case cases[] = {
        {"model.ply", SplatFormat::Ply, 0, &none, exact},
        {"model.compressed.ply", SplatFormat::CompressedPly, 0, &morton, compressed},
        {"model.spz", SplatFormat::Spz, 0, &none, spz},
        {"model_v3.spz", SplatFormat::Spz, 3, &none, spz},
        {"model.glb", SplatFormat::Glb, 0, &none, exact},
        {"model.sog", SplatFormat::Sog, 0, &morton, sog},
        {"loose/meta.json", SplatFormat::Sog, 0, &morton, sog},
        {"loose_v2/meta.json", SplatFormat::Sog, 2, &morton, sog},
    };
    for (const Case& k : cases) {
        const fs::path path = dir / k.name;
        SplatWriteOptions o;
        o.format = k.format;
        if (k.version && k.format == SplatFormat::Spz) o.spz_version = k.version;
        if (k.version && k.format == SplatFormat::Sog) o.sog_version = k.version;
        try {
            write_splat(cloud, path.string(), o);
        } catch (const std::exception& e) {
            check(false, k.name + ": write: " + e.what());
            continue;
        }
        const auto sniffed = sniff_splat_format(path.string());
        check(sniffed && *sniffed == k.format, k.name + ": sniffed as " + (sniffed ? splat_format_name(*sniffed) : "nothing"));
        try {
            const SplatFileInfo info = splat_file_info(path.string());
            check(info.num == cloud.num && info.sh_degree == 3 && !info.y_up, k.name + ": info");
            compare(cloud, read_splat(path.string()), *k.order, k.tol, k.name);

            SplatCloud joined;
            joined.sh_degree = 3;
            read_splat_chunks(path.string(), 777, [&](const SplatCloud& rows, int64_t first, int64_t total) {
                check(first == joined.num && total == cloud.num, k.name + ": chunk at " + std::to_string(first)) ;
                joined.num += rows.num;
                joined.means.insert(joined.means.end(), rows.means.begin(), rows.means.end());
                joined.quats.insert(joined.quats.end(), rows.quats.begin(), rows.quats.end());
                joined.scales.insert(joined.scales.end(), rows.scales.begin(), rows.scales.end());
                joined.opacities.insert(joined.opacities.end(), rows.opacities.begin(), rows.opacities.end());
                joined.features_dc.insert(joined.features_dc.end(), rows.features_dc.begin(), rows.features_dc.end());
                joined.features_sh.insert(joined.features_sh.end(), rows.features_sh.begin(), rows.features_sh.end());
            });
            compare(cloud, joined, *k.order, k.tol, k.name + " in chunks");
            const SplatCloud sample = read_splat_sample(path.string(), 100);
            check(sample.num == 100 && sample.sh_degree == 0 && sample.features_sh.empty(), k.name + ": sample");
        } catch (const std::exception& e) {
            check(false, k.name + ": read: " + e.what());
        }
    }
    check(sniff_splat_format((dir / "loose").string()) == SplatFormat::Sog, "a SOG folder sniffs as SOG");
    {
        std::ifstream meta(dir / "loose_v2" / "meta.json");
        const std::string text((std::istreambuf_iterator<char>(meta)), std::istreambuf_iterator<char>());
        check(text.rfind("{\"version\":2,", 0) == 0, "SOG version 2 says so");
        SplatWriteOptions o;
        o.format = SplatFormat::Sog;
        o.sog_version = 2;
        check(throws([&] { write_splat(make_cloud(10, 4, "", 1), (dir / "sh4.sog").string(), o); }),
              "SOG version 2 refuses SH degree 4");
    }
    check(find_splat((dir / "loose").string()).first == (dir / "loose" / "meta.json").string(), "find_splat on a SOG folder");

    {
        SplatWriteOptions o;
        o.format = SplatFormat::Sog;
        write_splat(cloud, (dir / "again.sog").string(), o);
        const SplatCloud a = read_splat((dir / "again.sog").string()), b = read_splat((dir / "model.sog").string());
        check(a.means == b.means && a.quats == b.quats && a.scales == b.scales && a.opacities == b.opacities &&
                  a.features_dc == b.features_dc && a.features_sh == b.features_sh,
              "SOG output is deterministic");
        o.sog_palette = int(cloud.num);
        write_splat(cloud, (dir / "exact.sog").string(), o);
        Tolerance tol = sog;
        tol.sh = 0.004f;
        compare(cloud, read_splat((dir / "exact.sog").string()), morton, tol, "SOG with a palette entry per splat");
    }

    // Y-up: the writer gets turned rows and a tag; every reader turns them back.
    SplatCloud turned = cloud;
    const SplatYUp up;
    for (int64_t i = 0; i < turned.num; ++i)
        up.apply(&turned.means[size_t(i) * 3], &turned.quats[size_t(i) * 4], &turned.features_sh[size_t(i) * 45],
                 turned.basis());
    for (const Case& k : {cases[0], cases[1], cases[4], cases[5]}) {
        const fs::path path = dir / ("up_" + fs::path(k.name).filename().string());
        SplatWriteOptions o;
        o.format = k.format;
        o.y_up = true;
        write_splat(turned, path.string(), o);
        check(splat_file_info(path.string()).y_up, k.name + ": Y-up tag");
        Tolerance tol = k.tol;
        tol.sh *= 1.5f;
        const std::vector<uint32_t> order = k.order->empty() ? none : codec::morton_order(turned.means.data(), turned.num);
        compare(cloud, read_splat(path.string()), order, tol, k.name + " Y-up, read back native");
    }

    for (const char* primitive : {"mip", "2dgs"}) {
        const SplatCloud c = make_cloud(300, 1, primitive, 3);
        for (const char* name : {"p.ply", "p.compressed.ply", "p.sog"}) {
            SplatWriteOptions o;
            o.format = *splat_format_for_name(name);
            const fs::path path = dir / (std::string(primitive) + name);
            write_splat(c, path.string(), o);
            check(splat_file_info(path.string()).primitive == primitive, std::string(name) + " keeps " + primitive);
        }
    }
    {
        const SplatCloud c = make_cloud(300, 1, "mip", 3);
        SplatWriteOptions o;
        o.format = SplatFormat::Spz;
        write_splat(c, (dir / "aa.spz").string(), o);
        check(splat_file_info((dir / "aa.spz").string()).primitive == "mip", "SPZ keeps the antialiased flag");
    }

    auto refused = [&](SplatCloud c, SplatFormat format, const std::string& what) {
        SplatWriteOptions o;
        o.format = format;
        check(throws([&] { write_splat(c, (dir / "refused").string(), o); }),
              std::string(splat_format_name(format)) + " refuses " + what);
    };
    refused(make_cloud(10, 0, "2dgs", 1), SplatFormat::Spz, "2DGS");
    refused(make_cloud(10, 0, "2dgs", 1), SplatFormat::Glb, "2DGS");
    refused(make_cloud(10, 0, "mip", 1), SplatFormat::Glb, "mip");
    refused(make_cloud(10, 0, "3dgut", 1), SplatFormat::Sog, "3DGUT");
    refused(make_cloud(10, 4, "", 1), SplatFormat::CompressedPly, "SH degree 4");
    refused(make_cloud(10, 4, "", 1), SplatFormat::Glb, "SH degree 4");
    {
        SplatCloud c = make_cloud(10, 0, "", 1);
        c.means[0] = 3000;
        refused(c, SplatFormat::Spz, "positions past 2048");
        c = make_cloud(10, 0, "", 1);
        c.sb_lobes = 1;
        c.features_sh.assign(10 * size_t(c.coeffs()) * 3, 0.0f);
        refused(c, SplatFormat::Sog, "spherical-beta lobes");
    }
    {
        std::ofstream(dir / "junk.ply") << "ply\nformat ascii 1.0\nelement vertex 1\nproperty float x\nend_header\n0\n";
        std::ofstream(dir / "junk.glb") << "glTF....";
        check(!sniff_splat_format((dir / "junk.ply").string()), "a point cloud PLY is not a splat file");
        check(!sniff_splat_format((dir / "junk.glb").string()), "a GLB without splats is not a splat file");
        check(!sniff_splat_format((dir / "missing.spz").string()), "a missing file is not a splat file");
    }

    std::error_code ec;
    fs::remove_all(dir, ec);
    std::printf("%s\n", g_failures ? "FAILED" : "all passed");
    return g_failures ? 1 : 0;
}
