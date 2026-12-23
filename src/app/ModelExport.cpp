// ModelExport.cpp -- see ModelExport.h.

#include "app/ModelExport.h"

#include "app/TrainerCore.h"
#include "checkpoint/BackgroundExport.h"
#include "checkpoint/Resume.h"
#include "checkpoint/SplatYUp.h"
#include "core/ColorSpace.h"
#include "core/HardwareThreads.h"
#include "i18n/catalog/ModelExport.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <stdexcept>
#include <tuple>

namespace fs = std::filesystem;
namespace M = spirula::i18n::msg::model_export;
using spirula::SplatCloud;
using spirula::SplatFormat;
using spirula::i18n::format;

namespace app {
namespace {

int max_sh_degree(SplatFormat f, const ExportOptions& o) {
    const bool three = f == SplatFormat::CompressedPly || f == SplatFormat::Glb ||
                       (f == SplatFormat::Sog && o.sog_version == 2);
    return three ? 3 : ColorBasis::kMaxShDegree;
}

std::string format_label(SplatFormat f, const ExportOptions& o) {
    const std::string name = spirula::splat_format_name(f);
    return f == SplatFormat::Sog && o.sog_version == 2 ? name + " v2" : name;
}

const char* primitive_label(const std::string& p) {
    return p == "3dgut" ? "3DGUT" : p == "2dgs" ? "2DGS" : p == "mip" ? "mip" : "3DGS";
}

std::string number(float v) {
    char text[32];
    std::snprintf(text, sizeof text, "%g", double(v));
    return text;
}

// 2DGS keeps its discs' normal axis near zero (log scale -20): a 3D splat of
// one would vanish, so every axis is raised to `thickness` x the median disc axis.
void thicken_discs(SplatCloud& c, float thickness) {
    if (!(thickness > 0) || c.num == 0) return;
    std::vector<float> axes;
    axes.reserve(size_t(c.num) * 2);
    for (int64_t i = 0; i < c.num; ++i)
        for (int a = 0; a < 2; ++a)
            if (std::isfinite(c.scales[size_t(i) * 3 + size_t(a)])) axes.push_back(c.scales[size_t(i) * 3 + size_t(a)]);
    if (axes.empty()) return;
    std::nth_element(axes.begin(), axes.begin() + axes.size() / 2, axes.end());
    const float least = axes[axes.size() / 2] + std::log(thickness);
    for (float& v : c.scales)
        if (!(v >= least)) v = least;
}

// Rows of `from` (SH bands then lobes) into `to`'s basis, which may hold fewer bands.
void copy_rest(const float* from, const ColorBasis& a, float* to, const ColorBasis& b) {
    std::copy(from, from + 3 * b.sh_coeffs(), to);
    std::copy(from + 3 * a.sh_coeffs(), from + 3 * a.coeffs(), to + 3 * b.sh_coeffs());
}

std::string describe_color(const ExportSource& s) {
    return s.linear ? (s.color.empty() ? "linear" : "linear, " + s.color) : s.color;
}

}  // namespace

ExportSource inspect_export_source(const std::string& input) {
    ExportSource s;
    try {
        std::tie(s.file, s.run_dir) = spirula::find_splat(input);
        s.info = spirula::splat_file_info(s.file);
    } catch (const std::exception&) {
        throw std::runtime_error(format(M::err_no_model, {input}));
    }
    s.primitive = s.info.primitive;
    s.linear = s.info.linear;
    if (s.info.format != SplatFormat::Ply) return s;

    // A PLY from a run: its config says what the file cannot (3DGUT, colour).
    TrainConfig cfg;
    if (!s.primitive.empty()) cfg.primitive = s.primitive;
    const fs::path cfg_path = fs::path(s.run_dir) / "config.json";
    std::error_code ec;
    if (fs::is_regular_file(cfg_path, ec)) {
        try {
            TrainConfig run = ckpt::config_from_json(cfg_path, cfg);
            if (run.primitive.empty()) run.primitive = cfg.primitive;
            cfg = std::move(run);
        } catch (const std::exception&) {
        }
    }
    s.primitive = cfg.primitive == "3dgs" ? "" : cfg.primitive;
    const spirula::ColorResolution color = spirula::resolve_color(cfg);
    s.linear = color.splat_linear;
    std::string note;
    if (!color.splat_gamut.empty()) note = "gamut " + color.splat_gamut;
    if (color.splat_transfer != colorspace::Transfer::Srgb && color.splat_transfer != colorspace::Transfer::SrgbClamped)
        note += std::string(note.empty() ? "" : ", ") + "transfer " + colorspace::transfer_name(color.splat_transfer);
    s.color = note;

    ckpt::Skybox sky;
    int transfer = 0;
    bool linear = false;
    s.has_skybox = ckpt::load_skybox(fs::path(s.file).parent_path(), sky, transfer, linear);
    return s;
}

std::string export_primitive(const ExportSource& s, SplatFormat f) {
    std::string p = s.primitive;
    if (f == SplatFormat::Ply) return p;
    if (p == "3dgut" ||
        (p == "2dgs" && (f == SplatFormat::Spz || f == SplatFormat::Glb || f == SplatFormat::Usd)))
        p = "mip";
    if (p == "mip" && (f == SplatFormat::Glb || f == SplatFormat::Usd)) p.clear();
    return p;
}

std::string export_refusal(const ExportSource& s, SplatFormat f, const ExportOptions& o) {
    if (f == SplatFormat::Ply) return {};
    const std::string name = format_label(f, o);
    if (s.info.sb_lobes > 0) return format(M::err_spherical_beta, {name});
    if (!s.color.empty() || (s.linear && f != SplatFormat::Glb)) return format(M::err_color, {name, describe_color(s)});
    const int degree = o.sh_degree < 0 ? s.info.sh_degree : std::min(o.sh_degree, s.info.sh_degree);
    if (degree > max_sh_degree(f, o))
        return f == SplatFormat::Sog ? M::err_sog_v2_sh.get() : format(M::err_sh_degree, {name, max_sh_degree(f, o)});
    std::string ext = fs::u8path(o.output).extension().string();
    for (char& ch : ext) ch = char(std::tolower((unsigned char)ch));
    if (ext == ".usdz" && spirula::usdz_too_large(s.info.num, degree)) return M::err_usdz_size.get();
    return {};
}

std::vector<std::string> splat_read_warnings(const spirula::SplatFileInfo& info) {
    std::vector<std::string> out;
    const spirula::UsdIgnored& usd = info.usd;
    if (usd.splat_prims > 1) out.push_back(format(M::warn_usd_prims, {usd.splat_prims, usd.prim}));
    if (usd.transform) out.push_back(M::warn_usd_transform.get());
    if (usd.up_axis_y) out.push_back(M::warn_usd_up_axis.get());
    if (usd.meters_per_unit != 1) out.push_back(format(M::warn_usd_units, {number(float(usd.meters_per_unit))}));
    return out;
}

bool export_y_up(const ExportSource& s, const ExportOptions& o) { return o.y_up < 0 ? s.info.y_up : o.y_up != 0; }

std::vector<std::string> export_warnings(const ExportSource& s, SplatFormat f, const ExportOptions& o) {
    std::vector<std::string> out = splat_read_warnings(s.info);
    const std::string name = format_label(f, o);
    const std::string written = export_primitive(s, f);
    if (written != s.primitive) {
        if (s.primitive == "2dgs")
            out.push_back(format(M::warn_2dgs_discs, {name, primitive_label(written), number(o.disc_thickness)}));
        else
            out.push_back(format(M::warn_primitive, {name, primitive_label(s.primitive), primitive_label(written)}));
    }
    if (s.has_skybox) out.push_back(format(M::warn_skybox, {name}));
    if (export_y_up(s, o) && f == SplatFormat::Spz) out.push_back(M::warn_spz_y_up.get());
    if (export_y_up(s, o) && f == SplatFormat::Usd) out.push_back(M::warn_usd_y_up.get());
    if (f == SplatFormat::Ply && (s.linear || !s.color.empty()))
        out.push_back(format(M::warn_ply_color, {describe_color(s)}));
    return out;
}

std::string export_output_refusal(const ExportSource& s, const std::string& output) {
    std::error_code ec;
    const fs::path out = fs::u8path(output);
    // A loose SOG's meta.json stands for the folder that holds it.
    const fs::path src = fs::u8path(s.file);
    if (fs::equivalent(out, src, ec) ||
        (out.filename() == "meta.json" && fs::is_directory(src, ec) && fs::equivalent(out.parent_path(), src, ec)))
        return format(M::err_same_file, {output});
    return {};
}

ExportResult export_model(const ExportSource& s, const ExportOptions& o, const std::function<void(double)>& progress,
                          const std::function<bool()>& cancelled) {
    const auto f = spirula::splat_format_for_name(o.output);
    if (!f) throw std::runtime_error(format(M::err_format, {o.output}));
    if (const std::string why = export_refusal(s, *f, o); !why.empty()) throw std::runtime_error(why);
    if (const std::string why = export_output_refusal(s, o.output); !why.empty()) throw std::runtime_error(why);
    auto stop = [&] {
        if (cancelled && cancelled()) throw std::runtime_error(M::cancelled.get());
    };

    SplatCloud c;
    c.sh_degree = o.sh_degree < 0 ? s.info.sh_degree : std::min(o.sh_degree, s.info.sh_degree);
    c.sb_lobes = s.info.sb_lobes;
    c.primitive = export_primitive(s, *f);
    const ColorBasis basis = c.basis();
    const size_t K = size_t(c.coeffs()) * 3;
    spirula::read_splat_chunks(s.file, int64_t(1) << 18, [&](const SplatCloud& rows, int64_t first, int64_t total) {
        stop();
        if (first == 0) {
            c.means.reserve(size_t(total) * 3);
            c.quats.reserve(size_t(total) * 4);
            c.scales.reserve(size_t(total) * 3);
            c.opacities.reserve(size_t(total));
            c.features_dc.reserve(size_t(total) * 3);
            c.features_sh.reserve(size_t(total) * K);
        }
        c.means.insert(c.means.end(), rows.means.begin(), rows.means.end());
        c.quats.insert(c.quats.end(), rows.quats.begin(), rows.quats.end());
        c.scales.insert(c.scales.end(), rows.scales.begin(), rows.scales.end());
        c.opacities.insert(c.opacities.end(), rows.opacities.begin(), rows.opacities.end());
        c.features_dc.insert(c.features_dc.end(), rows.features_dc.begin(), rows.features_dc.end());
        if (K) {
            const size_t at = c.features_sh.size(), stride = size_t(rows.coeffs()) * 3;
            c.features_sh.resize(at + size_t(rows.num) * K);
            for (int64_t i = 0; i < rows.num; ++i)
                copy_rest(&rows.features_sh[size_t(i) * stride], rows.basis(), &c.features_sh[at + size_t(i) * K], basis);
        }
        c.num += rows.num;
        if (progress) progress(0.3 * double(first + rows.num) / double(std::max<int64_t>(total, 1)));
    }, K > 0);
    if (c.num == 0) throw std::runtime_error(M::err_empty.get());
    stop();
    if (s.primitive == "2dgs" && c.primitive != "2dgs") thicken_discs(c, o.disc_thickness);

    const bool y_up = export_y_up(s, o);
    if (y_up) {
        const spirula::SplatYUp turn;
#pragma omp parallel for schedule(static) num_threads(spirula::omp_threads())
        for (int64_t i = 0; i < c.num; ++i)
            turn.apply(&c.means[size_t(i) * 3], &c.quats[size_t(i) * 4], K ? &c.features_sh[size_t(i) * K] : nullptr,
                       basis);
    }
    if (*f == SplatFormat::Spz) {
        float reach = 0;
        for (float v : c.means)
            if (std::isfinite(v)) reach = std::max(reach, std::fabs(v));
        if (double(reach) * 4096 >= double(1 << 23) - 0.5) {
            char text[32];
            std::snprintf(text, sizeof text, "%.1f", double(reach));
            throw std::runtime_error(format(M::err_spz_range, {std::string(text)}));
        }
    }

    spirula::SplatWriteOptions w;
    w.format = *f;
    w.y_up = y_up;
    w.linear = s.linear;
    w.spz_version = o.spz_version;
    w.sog_version = o.sog_version;
    w.sog_palette = o.sh_palette;
    w.progress = [&](double done) {
        if (progress) progress(0.3 + 0.7 * done);
    };
    w.cancelled = cancelled;
    try {
        spirula::write_splat(c, o.output, w);
    } catch (const std::exception&) {
        stop();
        throw;
    }
    if (progress) progress(1.0);
    return {*f, c.num};
}

}  // namespace app
