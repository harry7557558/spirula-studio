// Every splat format of checkpoint/SplatFormats.h written and read back: each
// row within its format's quantization, tags (model, Y-up) kept, sniffing by
// content, and the representations a format cannot hold refused.

#include "app/ModelExport.h"
#include "checkpoint/SplatCodecs.h"
#include "checkpoint/SplatFormats.h"
#include "checkpoint/SplatPly.h"
#include "checkpoint/SplatTransform.h"
#include "checkpoint/SplatYUp.h"
#include "core/WebpReader.h"
#include "core/WebpWriter.h"
#include "core/tests/usd_fixtures.h"
#include "data/JsonWrite.h"
#include "i18n/catalog/Data.h"
#include "mesh/MeshImport.h"
#include "external/miniz.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <random>
#include <string>
#include <string_view>
#include <vector>

namespace fs = std::filesystem;
using namespace spirula;

static int g_failures = 0;
#ifdef SS_SOG_TEST_HOOKS
namespace spirula::codec {
std::vector<std::string>& sog_texture_decodes_for_test();
}
#endif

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

// The rows tools/gen_usd_fixtures.py writes.
static SplatCloud fixture_cloud(int sh_degree, const std::function<float(int)>& opacity) {
    SplatCloud c;
    c.num = 32;
    c.sh_degree = sh_degree;
    for (int i = 0; i < 32; ++i) {
        const float x = float(i);
        c.means.insert(c.means.end(), {x / 8, x / 4, -x / 8});
        c.quats.insert(c.quats.end(), {0.5f, 0.5f, -0.5f, 0.5f});
        c.scales.insert(c.scales.end(), {float(i % 4) * std::log(0.5f), std::log(0.25f), std::log(0.125f)});
        c.opacities.push_back(codec::logit(opacity(i)));
        c.features_dc.insert(c.features_dc.end(), {x / 32, 0.0f, -0.5f});
        for (int k = 1; k <= int(c.coeffs()); ++k)
            c.features_sh.insert(c.features_sh.end(), {x / 32, float(k) / 16, -0.5f});
    }
    return c;
}

static std::vector<uint8_t> inflate_fixture(const UsdFixture& f) {
    std::vector<uint8_t> out(f.size);
    mz_ulong size = mz_ulong(f.size);
    if (mz_uncompress(out.data(), &size, f.packed, mz_ulong(f.packed_size)) != MZ_OK || size != f.size)
        throw std::runtime_error("damaged USD fixture");
    return out;
}

static void add_glb_description(const std::string& path, const std::string& description) {
    auto bytes = codec::read_file(path);
    uint32_t json_size;
    std::memcpy(&json_size, bytes.data() + 12, sizeof json_size);
    const std::string_view json(reinterpret_cast<const char*>(bytes.data() + 20), json_size);
    constexpr std::string_view asset = "\"asset\":{";
    const size_t at = json.find(asset);
    if (at == std::string_view::npos) throw std::runtime_error("test GLB has no asset object");
    std::string field = "\"extras\":{\"description\":" + json_quote(description) + "},";
    field.append((4 - field.size() % 4) % 4, ' ');
    bytes.insert(bytes.begin() + 20 + at + asset.size(), field.begin(), field.end());
    json_size += uint32_t(field.size());
    const uint32_t file_size = uint32_t(bytes.size());
    std::memcpy(bytes.data() + 8, &file_size, sizeof file_size);
    std::memcpy(bytes.data() + 12, &json_size, sizeof json_size);
    codec::write_file(path, bytes);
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
        {"model.usdc", SplatFormat::Usd, 0, &none, exact},
        {"model.usdz", SplatFormat::Usd, 0, &none, exact},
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
            check(app::splat_read_warnings(info).empty(), k.name + ": nothing left out");
            compare(cloud, read_splat(path.string()), *k.order, k.tol, k.name);

            if (k.format == SplatFormat::Ply) {
                check(throws([&] {
                    read_splat_ply_chunks(path.string(), 4096, [](const SplatCloud&, int64_t, int64_t) {
                        throw std::runtime_error("cancel");
                    });
                }), "cancel a PLY read with a pending block");
            }
            SplatCloud joined;
            joined.sh_degree = 3;
            const int chunk = k.format == SplatFormat::Ply ? 4096 : 777;
            read_splat_chunks(path.string(), chunk, [&](const SplatCloud& rows, int64_t first, int64_t total) {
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
    for (const char* name : {"tiny.sog", "tiny/meta.json"}) {
        const std::string path = (dir / name).string();
        const SplatCloud tiny = make_cloud(3, 1, "mip", 11);
        SplatWriteOptions write;
        write.format = SplatFormat::Sog;
        write.sog_version = fs::path(path).extension() == ".sog" ? 3 : 2;
        write_splat(tiny, path, write);
        const SplatCloud decoded = read_splat(path);

#ifdef SS_SOG_TEST_HOOKS
        auto& sog_texture_decodes = codec::sog_texture_decodes_for_test();
        sog_texture_decodes.clear();
#endif
        const auto source = app::inspect_export_source(path);
        const std::string label = name;
        check(source.info.format == SplatFormat::Sog && source.info.num == 3 && source.info.sh_degree == 1 &&
                  source.primitive == "mip",
              label + ": inspection fields");
#ifdef SS_SOG_TEST_HOOKS
        check(sog_texture_decodes.empty(), label + ": metadata inspection decodes " +
                                                std::to_string(sog_texture_decodes.size()) + " textures (expected 0)");

        sog_texture_decodes.clear();
#endif
        const auto shape = splat_shape(path);
        check(shape.num == 3 && shape.sh_degree == 1, label + ": shape fields");
#ifdef SS_SOG_TEST_HOOKS
        check(sog_texture_decodes.empty(),
              label + ": shape query decodes " + std::to_string(sog_texture_decodes.size()) + " textures (expected 0)");
#endif

#ifdef SS_SOG_TEST_HOOKS
        sog_texture_decodes.clear();
#endif
        app::ExportOptions export_options;
        export_options.output = (dir / "exported.ply").string();
        const auto exported = app::export_model(source, export_options);
#ifdef SS_SOG_TEST_HOOKS
        std::sort(sog_texture_decodes.begin(), sog_texture_decodes.end());
        const std::vector<std::string> expected_textures = {
            "means_l.webp", "means_u.webp", "quats.webp", "scales.webp", "sh0.webp",
            "shN_centroids.webp", "shN_labels.webp",
        };
        check(sog_texture_decodes == expected_textures, label + ": export decodes " +
                                                         std::to_string(sog_texture_decodes.size()) +
                                                         " textures (expected each of 7 once)");
#endif

        const SplatCloud rows = read_splat(export_options.output);
        check(exported.splats == decoded.num && rows.num == decoded.num && rows.sh_degree == decoded.sh_degree &&
                  rows.primitive == decoded.primitive && rows.means == decoded.means && rows.quats == decoded.quats &&
                  rows.scales == decoded.scales && rows.opacities == decoded.opacities &&
                  rows.features_dc == decoded.features_dc && rows.features_sh == decoded.features_sh,
              label + ": exported rows match decoded SOG exactly");
    }
    {
        const fs::path loose = dir / "tiny" / "meta.json";
        const fs::path missing_texture = loose.parent_path() / "means_l.webp";
        fs::remove(missing_texture);
        const std::string bundled = (dir / "metadata_only.sog").string();
        const auto meta = codec::read_file(loose.string());
        mz_zip_archive zip{};
        if (!mz_zip_writer_init_heap(&zip, 0, 0)) throw std::runtime_error("cannot create test SOG archive");
        void* data = nullptr;
        size_t size = 0;
        const bool ok = mz_zip_writer_add_mem(&zip, "meta.json", meta.data(), meta.size(), MZ_NO_COMPRESSION) &&
                        mz_zip_writer_finalize_heap_archive(&zip, &data, &size);
        mz_zip_writer_end(&zip);
        const std::unique_ptr<void, decltype(&mz_free)> bytes(data, mz_free);
        if (!ok) throw std::runtime_error("cannot bundle test SOG metadata");
        const auto* first = static_cast<const uint8_t*>(bytes.get());
        codec::write_file(bundled, {first, first + size});

        for (const std::string& path : {loose.string(), bundled}) {
            const std::string label = fs::path(path).filename().string();
            try {
                const auto source = app::inspect_export_source(path);
                check(source.info.num == 3 && source.info.sh_degree == 1 && source.primitive == "mip",
                      label + ": inspection works without required textures");
            } catch (const std::exception& e) {
                check(false, label + ": inspection works without required textures: " + e.what());
            }
            const std::string expected = path == bundled ? bundled + ": SOG archive lacks means_l.webp"
                                                        : "cannot open " + missing_texture.string();
            try {
                read_splat_chunks(path, 3, [](const SplatCloud&, int64_t, int64_t) {});
                check(false, label + ": row read did not report the missing texture");
            } catch (const std::exception& e) {
                check(expected == e.what(), label + ": row read reports the missing texture");
            }
        }
    }
    {
        const std::string path = (dir / "late_gaussians.glb").string();
        const SplatCloud expected = make_cloud(3, 1, "", 11);
        SplatWriteOptions o;
        o.format = SplatFormat::Glb;
        o.linear = true;
        write_splat(expected, path, o);
        std::string description;
        while (description.size() <= 64 * 1024)
            description += "The scene records a survey of the gallery and its display cases. ";
        add_glb_description(path, description);
        try {
            compare(expected, read_splat(path), none, exact, "Gaussian GLB after long asset metadata");
            check(splat_file_info(path).linear, "Gaussian GLB after long asset metadata keeps linear colour");
        } catch (const std::exception& e) {
            check(false, std::string("Gaussian GLB after long asset metadata: ") + e.what());
        }
    }
    {
        const std::string base = (dir / "triangle").string();
        const std::string path = base + ".glb";
        meshing::MeshData expected;
        expected.V = {{0, 0, 0}, {2, 0, 0}, {0, 3, 0}};
        expected.F = {{0, 1, 2}};
        meshing::write_mesh(expected, meshing::MeshColorMode::None, {"glb"}, base, false);
        auto check_triangle = [&](const std::string& label) {
            if (sniff_splat_format(path) == SplatFormat::Glb) {
                check(false, label + ": routed to the Gaussian reader");
                return;
            }
            meshing::MeshData got;
            std::string error;
            check(meshing::read_mesh(path, got, error) && got.V == expected.V && got.F == expected.F,
                  label + ": mesh geometry" + (error.empty() ? "" : ": " + error));
        };
        check_triangle("Plain triangle GLB");
        add_glb_description(path, "This triangle mesh illustrates the KHR_gaussian_splatting documentation.");
        check_triangle("Triangle GLB with the extension name in its description");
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
    refused(make_cloud(10, 0, "2dgs", 1), SplatFormat::Usd, "2DGS");
    refused(make_cloud(10, 0, "mip", 1), SplatFormat::Glb, "mip");
    refused(make_cloud(10, 0, "mip", 1), SplatFormat::Usd, "mip");
    refused(make_cloud(10, 0, "3dgut", 1), SplatFormat::Sog, "3DGUT");
    refused(make_cloud(10, 0, "3dgut", 1), SplatFormat::Usd, "3DGUT");
    refused(make_cloud(10, 4, "", 1), SplatFormat::CompressedPly, "SH degree 4");
    refused(make_cloud(10, 4, "", 1), SplatFormat::Glb, "SH degree 4");
    {
        const SplatCloud sh4 = make_cloud(12, 4, "", 19);
        const fs::path path = dir / "sh4.usdz";
        SplatWriteOptions o;
        o.format = SplatFormat::Usd;
        write_splat(sh4, path.string(), o);
        check(splat_file_info(path.string()).sh_degree == 4, "USDZ keeps SH degree 4");
        compare(sh4, read_splat(path.string()), none, exact, "USDZ SH degree 4");
        // Verify USDZ entry is uncompressed and its payload is 64-byte aligned.
        const auto bytes = codec::read_file(path.string());
        uint16_t method = 0, name_len = 0, extra_len = 0;
        std::memcpy(&method, bytes.data() + 8, 2);
        std::memcpy(&name_len, bytes.data() + 26, 2);
        std::memcpy(&extra_len, bytes.data() + 28, 2);
        const size_t payload = 30 + size_t(name_len) + size_t(extra_len);
        check(bytes.size() > payload + 8 && method == 0 && (payload % 64) == 0 &&
                  std::memcmp(bytes.data() + payload, "PXR-USDC", 8) == 0,
              "USDZ uses STORE and 64-byte-aligned PXR-USDC payload");
    }
    {
        // upAxis = Y has to mean Y up: +Z of the training frame lands on +Y.
        SplatCloud turned = cloud, upright = cloud;
        const SplatYUp to_file;
        const size_t rest = size_t(cloud.coeffs()) * 3;
        for (size_t i = 0; i < size_t(turned.num); ++i)
            to_file.apply(&turned.means[i * 3], &turned.quats[i * 4], &turned.features_sh[i * rest], turned.basis());
        Sim3 z_to_y;
        const double r[9] = {1, 0, 0, 0, 0, 1, 0, -1, 0};
        std::copy(r, r + 9, z_to_y.R);
        transform_splats(upright, z_to_y);
        const std::string path = (dir / "y_up.usdc").string();
        SplatWriteOptions o;
        o.format = SplatFormat::Usd;
        o.y_up = true;
        write_splat(turned, path, o);
        check(splat_file_info(path).usd.up_axis_y, "a Y-up USD says so");
        compare(upright, read_splat(path), none, exact, "a Y-up USD is upright");
    }
    {
        // Only the count is looked at, so the rows need not exist.
        SplatCloud big;
        big.num = 20'000'000;
        big.sh_degree = 3;
        SplatWriteOptions o;
        o.format = SplatFormat::Usd;
        const fs::path path = dir / "big.usdz";
        check(throws([&] { write_splat(big, path.string(), o); }) && !fs::exists(path), "USDZ refuses 4 GiB");
        check(usdz_too_large(18'200'000, 3) && !usdz_too_large(18'190'000, 3), "USDZ limit is at 4 GiB");
        app::ExportSource source;
        source.info.num = big.num;
        source.info.sh_degree = 3;
        app::ExportOptions e;
        auto refusal = [&](const char* name, int degree) {
            e.output = name;
            e.sh_degree = degree;
            return !app::export_refusal(source, SplatFormat::Usd, e).empty();
        };
        check(refusal("big.USDZ", -1) && !refusal("big.usdc", -1) && !refusal("big.usdz", 1),
              "export refuses only a USDZ past 4 GiB");
    }
    {
        const std::string packed = (dir / "openusd_packed.usdc").string();
        codec::write_file(packed, inflate_fixture(kUsdPacked));
        const SplatFileInfo info = splat_file_info(packed);
        check(info.num == 32 && info.sh_degree == 3, "OpenUSD file without an SH degree takes 3");
        check(app::splat_read_warnings(info).empty(), "OpenUSD file with an identity transform warns of nothing");
        compare(fixture_cloud(3, [](int i) { return float(i % 5 + 1) / 10; }), read_splat(packed), none, exact,
                "OpenUSD table-coded opacities");

        const std::string ignored = (dir / "openusd_ignored.usdc").string();
        const std::vector<uint8_t> bytes = inflate_fixture(kUsdIgnored);
        codec::write_file(ignored, bytes);
        const UsdIgnored usd = splat_file_info(ignored).usd;
        check(usd.splat_prims == 2 && usd.prim == "/World/A" && usd.transform && usd.up_axis_y &&
                  std::fabs(usd.meters_per_unit - 0.01) < 1e-9,
              "OpenUSD file reports what is left out");
        check(app::splat_read_warnings(splat_file_info(ignored)).size() == 4, "each gets a warning");
        compare(fixture_cloud(0, [](int) { return 1.0f; }), read_splat(ignored), none, exact,
                "OpenUSD integer-coded half opacities");

        // Damage anywhere in the file is an error or other values, never a crash.
        std::mt19937 rng(5);
        const std::string bad = (dir / "damaged.usdc").string();
        for (int k = 0; k < 300; ++k) {
            auto damaged = bytes;
            for (int j = 0; j < 3; ++j) damaged[rng() % damaged.size()] = uint8_t(rng());
            codec::write_file(bad, damaged);
            throws([&] { read_splat(bad); });
        }
        check(true, "damaged OpenUSD files are survived");
    }
    {
        const SplatCloud sh0 = make_cloud(8, 0, "", 23);
        const fs::path path = dir / "sh0.usdc";
        SplatWriteOptions o;
        o.format = SplatFormat::Usd;
        write_splat(sh0, path.string(), o);
        check(splat_file_info(path.string()).sh_degree == 0, "USDC keeps SH degree 0");
        compare(sh0, read_splat(path.string()), none, exact, "USDC SH degree 0");
        // Truncated USDC and non-splat USDZ must be refused cleanly.
        auto trunc = codec::read_file(path.string());
        trunc.resize(trunc.size() / 2);
        const fs::path bad = dir / "trunc.usdc";
        codec::write_file(bad.string(), trunc);
        check(!sniff_splat_format(bad.string()) && throws([&] { read_splat(bad.string()); }),
              "truncated USDC is refused");
        mz_zip_archive zip{};
        if (!mz_zip_writer_init_heap(&zip, 0, 0)) throw std::runtime_error("cannot create test zip");
        const char msg[] = "not a usd layer";
        void* zdata = nullptr;
        size_t zsize = 0;
        const bool zok = mz_zip_writer_add_mem(&zip, "scene.txt", msg, sizeof(msg) - 1, MZ_NO_COMPRESSION) &&
                         mz_zip_writer_finalize_heap_archive(&zip, &zdata, &zsize);
        mz_zip_writer_end(&zip);
        const std::unique_ptr<void, decltype(&mz_free)> zbuf(zdata, mz_free);
        if (!zok) throw std::runtime_error("cannot finalize test zip");
        const fs::path not_usd = dir / "plain.usdz";
        const auto* zfirst = static_cast<const uint8_t*>(zbuf.get());
        codec::write_file(not_usd.string(), {zfirst, zfirst + zsize});
        check(!sniff_splat_format(not_usd.string()), "non-USD zip archive is not sniffed as USD");
    }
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
        for (bool binary : {false, true}) {
            const auto path = dir / (binary ? "linear_binary.ply" : "linear_ascii.ply");
            std::ofstream f(path, std::ios::binary);
            f << "ply\nformat " << (binary ? "binary_little_endian" : "ascii")
              << " 1.0\nelement vertex 4\n";
            for (const char* p : {"x", "y", "z", "opacity_linear", "scale_0", "scale_1", "scale_2",
                                  "rot_0", "rot_1", "rot_2", "rot_3", "f_dc_0", "f_dc_1", "f_dc_2"})
                f << "property float " << p << "\n";
            if (binary) f << "property float opacity\n";
            f << "end_header\n";
            for (float alpha : {0.f, 0.25f, 1.f, 1.4f}) {
                const float row[] = {0, 0, 0, alpha, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0};
                if (binary) f.write(reinterpret_cast<const char*>(row), sizeof row);
                else { for (float v : row) f << v << ' '; f << '\n'; }
                if (binary) { const float opacity = -4; f.write(reinterpret_cast<const char*>(&opacity), sizeof opacity); }
            }
            f.close();
            check(is_splat_ply(path.string()) && sniff_splat_format(path.string()) == SplatFormat::Ply,
                  "linear opacity PLY detection");
            auto verify = [&](const SplatCloud& c) {
                const float expected[] = {0.f, 0.25f, 1.f, 1.f};
                bool ok = c.num == 4;
                for (int i = 0; ok && i < 4; ++i)
                    ok = std::isfinite(c.opacities[i]) && std::fabs(sigmoid(c.opacities[i]) - expected[i]) < 1e-6f;
                return ok;
            };
            check(verify(read_splat(path.string())), "linear opacity PLY values and precedence");
            check(verify(read_splat_ply_sample(path.string(), 4)), "linear opacity PLY preview");
            int rows = 0;
            read_splat_ply_chunks(path.string(), 2, [&](const SplatCloud& c, int64_t first, int64_t) {
                const float expected[] = {0.f, 0.25f, 1.f, 1.f};
                for (int i = 0; i < c.num; ++i)
                    if (std::fabs(sigmoid(c.opacities[i]) - expected[first + i]) < 1e-6f) ++rows;
            });
            check(rows == 4, "linear opacity PLY chunks");
        }
    }
    {
        // splat-transform's decimated SOG v3: bytes past 204 and meta.opacity.max read as opacity 1.
        const fs::path meta = dir / "over_one" / "meta.json", sh0 = meta.parent_path() / "sh0.webp";
        SplatWriteOptions o;
        o.format = SplatFormat::Sog;
        o.sog_version = 3;
        write_splat(make_cloud(4, 0, "", 3), meta.string(), o);
        const auto webp = codec::read_file(sh0.string());
        std::vector<uint8_t> rgba, encoded;
        int w = 0, h = 0;
        const uint8_t bytes[] = {102, 204, 230, 255};
        bool ok = decode_webp_lossless(webp.data(), webp.size(), rgba, w, h) && w * h >= 4;
        for (int i = 0; ok && i < 4; ++i) rgba[size_t(i) * 4 + 3] = bytes[i];
        ok = ok && encode_webp_lossless(rgba.data(), rgba.size(), w, h, 4, encoded);
        if (!ok) throw std::runtime_error("cannot rewrite the test SOG's sh0.webp");
        codec::write_file(sh0.string(), encoded);
        auto text = codec::read_file(meta.string());
        const std::string max = "\"opacity\":{\"max\":1.5625},";
        text.insert(text.begin() + 1, max.begin(), max.end());
        codec::write_file(meta.string(), text);
        try {
            check(splat_file_info(meta.string()).num == 4, "SOG opacity above 1: inspection");
            const SplatCloud c = read_splat(meta.string());
            const float expected[] = {0.25f, 1.f, 1.f, 1.f};
            bool clamped = c.num == 4;
            for (int i = 0; clamped && i < 4; ++i)
                clamped = std::isfinite(c.opacities[i]) && std::fabs(sigmoid(c.opacities[i]) - expected[i]) < 1e-6f;
            check(clamped, "SOG opacity above 1 reads clamped to 1");
        } catch (const std::exception& e) {
            check(false, std::string("SOG opacity above 1: ") + e.what());
        }
    }
    {
        // A count past the file's end is named before anything is sized by it.
        auto refused = [&](const fs::path& path, const char* count, const char* fits, const std::string& name) {
            auto named = [&](const std::function<void()>& read) {
                std::vector<std::string> got;
                try { read(); } catch (const std::exception& e) {
                    return i18n::scan(i18n::msg::data::splat_file_cut_short, e.what(), got) &&
                           got[1] == count && got[2] == fits;
                }
                return false;
            };
            check(named([&] { read_splat(path.string()); }), name + ": load");
            check(named([&] { read_splat_sample(path.string(), 1); }), name + ": preview");
            check(named([&] { read_splat_chunks(path.string(), 1, [](const SplatCloud&, int64_t, int64_t) {}); }),
                  name + ": chunks");
            check(named([&] { splat_shape(path.string()); }), name + ": inspection");
        };
        const fs::path path = dir / "cut.ply";
        write_splat(make_cloud(4, 1, "", 8), path.string(), {});
        const auto whole = codec::read_file(path.string());
        fs::resize_file(path, whole.size() - 1);
        refused(path, "4", "3", "splat PLY cut short");
        std::string text(whole.begin(), whole.end());
        text.replace(text.find("element vertex ") + 15, 20, "04611686018427387904");
        codec::write_file(path.string(), std::vector<uint8_t>(text.begin(), text.end()));
        refused(path, "4611686018427387904", "4", "splat PLY with a huge count");

        const fs::path ascii = dir / "cut_ascii.ply";
        for (const char* count : {"1", "1000000000000"}) {
            std::ofstream f(ascii, std::ios::binary);
            f << "ply\nformat ascii 1.0\nelement vertex " << count << "\n";
            for (const char* p : {"x", "y", "z", "opacity", "scale_0", "scale_1", "scale_2",
                                  "rot_0", "rot_1", "rot_2", "rot_3", "f_dc_0", "f_dc_1", "f_dc_2"})
                f << "property float " << p << "\n";
            f << "end_header\n0 0 0 1 0 0 0 1 0 0 0 0 0 0";
            f.close();
            if (std::string(count) == "1") check(read_splat(ascii.string()).num == 1, "tightest ascii splat PLY reads");
            else refused(ascii, count, "1", "ascii splat PLY with a huge count");
        }
    }
    {
        std::ofstream(dir / "junk.ply") << "ply\nformat ascii 1.0\nelement vertex 1\nproperty float x\nend_header\n0\n";
        check(!sniff_splat_format((dir / "junk.ply").string()), "a point cloud PLY is not a splat file");
        check(!sniff_splat_format((dir / "missing.spz").string()), "a missing file is not a splat file");
    }
    {
        // A run of a dataset folder named `.scan` writes `.scan_<date>.ply`.
        const fs::path dotted = dir / "dotted";
        fs::create_directories(dotted);
        write_splat(make_cloud(3, 0, "", 5), (dotted / ".scan_1.ply").string(), {});
        std::ofstream(dotted / "._.scan_1.ply", std::ios::binary) << "AppleDouble";
        std::string found;
        try { found = find_splat(dotted.string()).first; } catch (const std::exception&) {}
        check(fs::path(found).filename() == ".scan_1.ply",
              "a dot-named model is found beside its AppleDouble sidecar");
    }

    {
        // A save puts a new file in place; the old one is never written into.
        const fs::path target = dir / "replace.ply", link = dir / "replace.link";
        write_splat_ply(cloud, target.string());
        fs::create_hard_link(target, link);
        auto bytes = [](const fs::path& path) {
            std::ifstream in(path, std::ios::binary);
            return std::string(std::istreambuf_iterator<char>(in), {});
        };
        const std::string old = bytes(target);
        write_splat_ply(make_cloud(7, 1, "", 3), target.string());
        check(bytes(link) == old && bytes(target) != old, "ply save replaces the file");
    }

    std::error_code ec;
    fs::remove_all(dir, ec);
    std::printf("%s\n", g_failures ? "FAILED" : "all passed");
    return g_failures ? 1 : 0;
}
