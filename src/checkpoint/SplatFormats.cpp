// SplatFormats.cpp -- see SplatFormats.h. Format sniffing and the shared
// row loop over a decoder.

#include "checkpoint/SplatFormats.h"

#include "checkpoint/SplatCodecs.h"
#include "checkpoint/SplatYUp.h"
#include "core/AtomicFile.h"
#include "core/HardwareThreads.h"
#include "data/Json.h"
#include "external/miniz.h"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;

namespace spirula {
namespace {

std::string lower(std::string s) {
    for (char& c : s) c = char(std::tolower((unsigned char)c));
    return s;
}

bool ends_with(const std::string& s, const std::string& tail) {
    return s.size() >= tail.size() && s.compare(s.size() - tail.size(), tail.size(), tail) == 0;
}

std::vector<uint8_t> head_of(std::istream& f, size_t bytes) {
    std::vector<uint8_t> out(bytes);
    f.read((char*)out.data(), std::streamsize(bytes));
    out.resize(f ? bytes : size_t(std::max<std::streamsize>(0, f.gcount())));
    return out;
}

// The first bytes a gzip stream holds, without inflating the rest.
std::vector<uint8_t> gunzip_head(const std::vector<uint8_t>& gz, size_t want) {
    if (gz.size() < 18 || gz[0] != 0x1f || gz[1] != 0x8b || gz[2] != 8) return {};
    size_t at = 10;
    if (gz[3] & 4) at += 2 + size_t(gz[10] | (gz[11] << 8));
    for (int bit : {8, 16})
        if (gz[3] & bit) {
            while (at < gz.size() && gz[at]) ++at;
            ++at;
        }
    if (gz[3] & 2) at += 2;
    if (at >= gz.size()) return {};
    std::vector<uint8_t> dict(TINFL_LZ_DICT_SIZE);
    tinfl_decompressor inflator;
    tinfl_init(&inflator);
    size_t in = gz.size() - at, out = dict.size();
    tinfl_decompress(&inflator, gz.data() + at, &in, dict.data(), dict.data(), &out, TINFL_FLAG_HAS_MORE_INPUT);
    dict.resize(std::min(out, want));
    return dict;
}

bool is_sog_meta(const std::string& path) {
    try {
        std::ifstream f(path, std::ios::binary);
        f.seekg(0, std::ios::end);
        const std::streamoff size = f.tellg();
        if (size < 0 || size > (64u << 20)) return false;
        std::string text(size_t(size), '\0');
        f.seekg(0);
        if (!f.read(text.data(), size)) return false;
        const JsonValue meta = json_parse(text);
        const JsonValue* version = meta.find("version");
        const double v = version ? version->as_double() : 0;
        return (v == 2 || v == 3) && meta.find("means") && meta.find("count");
    } catch (const std::exception&) {
        return false;
    }
}

std::unique_ptr<codec::Decoder> open_decoder(const std::string& path, SplatFormat format) {
    switch (format) {
    case SplatFormat::CompressedPly: return codec::open_compressed_ply(path);
    case SplatFormat::Spz: return codec::open_spz(path);
    case SplatFormat::Glb: return codec::open_glb(path);
    case SplatFormat::Sog: return codec::open_sog(path);
    case SplatFormat::Usd: return codec::open_usd(path);
    case SplatFormat::Ply: break;
    }
    throw std::runtime_error(path + ": not a splat file");
}

SplatFileInfo decoder_info(const std::string& path, SplatFormat format) {
    if (format == SplatFormat::Sog) return codec::sog_file_info(path);
    if (format == SplatFormat::Usd) return codec::usd_file_info(path);
    SplatFileInfo info = open_decoder(path, format)->info;
    info.format = format;
    return info;
}

SplatFormat format_or_throw(const std::string& path) {
    const auto format = sniff_splat_format(path);
    if (!format) throw std::runtime_error(path + ": not a splat file in a supported format");
    return *format;
}

SplatCloud shape_of(const SplatFileInfo& info, bool want_sh) {
    SplatCloud c;
    c.num = info.num;
    c.sh_degree = want_sh ? info.sh_degree : 0;
    c.primitive = info.primitive;
    return c;
}

void size_rows(SplatCloud& c, int64_t n) {
    c.num = n;
    c.means.resize(size_t(n) * 3);
    c.quats.resize(size_t(n) * 4);
    c.scales.resize(size_t(n) * 3);
    c.opacities.resize(size_t(n));
    c.features_dc.resize(size_t(n) * 3);
    c.features_sh.resize(size_t(n) * size_t(c.coeffs()) * 3);
}

// Rows `rows[0..n)` of the file into dst, with a Y-up tag undone.
void decode_rows(const codec::Decoder& d, SplatCloud& dst, const int64_t* rows, int64_t first, int64_t n,
                 bool want_sh) {
    const SplatYUp turn;
    const int64_t K = dst.coeffs();
#pragma omp parallel for schedule(static) if (n >= 4096) num_threads(spirula::omp_threads())
    for (int64_t i = 0; i < n; ++i) {
        d.read_row(rows ? rows[i] : first + i, dst, i, want_sh);
        if (d.info.y_up)
            turn.apply(&dst.means[size_t(i) * 3], &dst.quats[size_t(i) * 4],
                       K ? &dst.features_sh[size_t(i * K) * 3] : nullptr, dst.basis(), true);
    }
}

}  // namespace

const char* splat_format_name(SplatFormat format) {
    switch (format) {
    case SplatFormat::Ply: return "PLY";
    case SplatFormat::CompressedPly: return "compressed PLY";
    case SplatFormat::Spz: return "SPZ";
    case SplatFormat::Glb: return "GLB";
    case SplatFormat::Sog: return "SOG";
    case SplatFormat::Usd: return "USD";
    }
    return "";
}

std::optional<SplatFormat> splat_format_for_name(const std::string& path) {
    const std::string name = lower(fs::path(path).filename().string());
    if (ends_with(name, ".compressed.ply")) return SplatFormat::CompressedPly;
    if (ends_with(name, ".ply")) return SplatFormat::Ply;
    if (ends_with(name, ".spz")) return SplatFormat::Spz;
    if (ends_with(name, ".glb")) return SplatFormat::Glb;
    if (ends_with(name, ".sog") || name == "meta.json") return SplatFormat::Sog;
    if (ends_with(name, ".usdc") || ends_with(name, ".usd") || ends_with(name, ".usdz")) return SplatFormat::Usd;
    return std::nullopt;
}

std::optional<SplatFormat> sniff_splat_format(const std::string& path) {
    try {
        std::error_code ec;
        if (fs::is_directory(path, ec)) {
            const fs::path meta = fs::path(path) / "meta.json";
            if (fs::is_regular_file(meta, ec) && is_sog_meta(meta.string())) return SplatFormat::Sog;
            return std::nullopt;
        }
        if (!fs::is_regular_file(path, ec)) return std::nullopt;
        std::ifstream file(path, std::ios::binary);
        char prefix[4];
        if (!file.read(prefix, sizeof prefix)) return std::nullopt;
        file.seekg(0);
        if (std::memcmp(prefix, "glTF", sizeof prefix) == 0) {
            if (codec::glb_has_gaussian_primitive(file)) return SplatFormat::Glb;
            return std::nullopt;
        }
        if (prefix[0] == 'P' && prefix[1] == 'K') {
            mz_zip_archive zip{};
            if (!mz_zip_reader_init_file(&zip, path.c_str(), 0)) return std::nullopt;
            const bool sog = mz_zip_reader_locate_file(&zip, "meta.json", nullptr, 0) >= 0;
            mz_zip_reader_end(&zip);
            if (sog) return SplatFormat::Sog;
            if (codec::usd_has_gaussian_splat(path)) return SplatFormat::Usd;
            return std::nullopt;
        }
        const std::vector<uint8_t> head = head_of(file, 1u << 16);
        auto starts = [&](const char* magic) {
            const size_t n = std::strlen(magic);
            return head.size() >= n && std::memcmp(head.data(), magic, n) == 0;
        };
        if (starts("PXR-USDC")) {
            if (codec::usd_has_gaussian_splat(path)) return SplatFormat::Usd;
            return std::nullopt;
        }
        if (starts("ply")) {
            const std::string text(head.begin(), head.end());
            const size_t end = text.find("end_header");
            const std::string header = text.substr(0, end);
            if (header.find("element chunk ") != std::string::npos &&
                header.find("packed_position") != std::string::npos)
                return SplatFormat::CompressedPly;
            if (is_splat_ply(path)) return SplatFormat::Ply;
            return std::nullopt;
        }
        uint32_t magic = 0, version = 0;
        if (head.size() >= 8) {
            std::memcpy(&magic, head.data(), 4);
            std::memcpy(&version, head.data() + 4, 4);
        }
        if (magic == 0x5053474e && version >= 4) return SplatFormat::Spz;
        if (head.size() >= 2 && head[0] == 0x1f && head[1] == 0x8b) {
            const std::vector<uint8_t> inner = gunzip_head(head, 8);
            if (inner.size() >= 4 && std::memcmp(inner.data(), "NGSP", 4) == 0) return SplatFormat::Spz;
            return std::nullopt;
        }
        if (lower(fs::path(path).extension().string()) == ".json" && is_sog_meta(path)) return SplatFormat::Sog;
    } catch (const std::exception&) {
    }
    return std::nullopt;
}

bool is_splat_file(const std::string& path) { return sniff_splat_format(path).has_value(); }

SplatFileInfo splat_file_info(const std::string& path) {
    const SplatFormat format = format_or_throw(path);
    if (format != SplatFormat::Ply) return decoder_info(path, format);
    const SplatCloud shape = splat_ply_shape(path);
    SplatFileInfo info;
    info.num = shape.num;
    info.sh_degree = shape.sh_degree;
    info.sb_lobes = shape.sb_lobes;
    info.primitive = shape.primitive;
    info.y_up = splat_ply_y_up(path);
    return info;
}

SplatCloud splat_shape(const std::string& path) {
    const SplatFormat format = format_or_throw(path);
    if (format == SplatFormat::Ply) return splat_ply_shape(path);
    return shape_of(decoder_info(path, format), true);
}

void read_splat_chunks(const std::string& path, int64_t chunk_rows,
                       const std::function<void(const SplatCloud&, int64_t, int64_t)>& fn, bool want_sh) {
    const SplatFormat format = format_or_throw(path);
    if (format == SplatFormat::Ply) return read_splat_ply_chunks(path, chunk_rows, fn, want_sh);
    if (chunk_rows <= 0) throw std::runtime_error("read_splat_chunks: chunk_rows <= 0");
    const auto decoder = open_decoder(path, format);
    SplatCloud c = shape_of(decoder->info, want_sh);
    const int64_t total = c.num;
    for (int64_t first = 0; first < total; first += chunk_rows) {
        size_rows(c, std::min(chunk_rows, total - first));
        decode_rows(*decoder, c, nullptr, first, c.num, want_sh);
        fn(c, first, total);
    }
}

SplatCloud read_splat(const std::string& path, bool want_sh) {
    const SplatFormat format = format_or_throw(path);
    if (format == SplatFormat::Ply) return read_splat_ply(path, want_sh);
    const auto decoder = open_decoder(path, format);
    SplatCloud c = shape_of(decoder->info, want_sh);
    size_rows(c, c.num);
    decode_rows(*decoder, c, nullptr, 0, c.num, want_sh);
    return c;
}

SplatCloud read_splat_sample(const std::string& path, int limit, bool want_sh,
                             const std::function<bool()>& cancelled) {
    const SplatFormat format = format_or_throw(path);
    if (format == SplatFormat::Ply) return read_splat_ply_sample(path, limit, want_sh, cancelled);
    if (cancelled && cancelled()) return {};
    const auto decoder = open_decoder(path, format);
    SplatCloud c = shape_of(decoder->info, want_sh);
    const int64_t total = c.num, n = std::min<int64_t>(total, std::max(0, limit));
    std::vector<int64_t> rows((size_t)n);
    for (int64_t i = 0; i < n; ++i) rows[size_t(i)] = (total / n) * i + (total % n) * i / n;
    size_rows(c, n);
    decode_rows(*decoder, c, rows.data(), 0, n, want_sh);
    if (cancelled && cancelled()) return {};
    return c;
}

std::pair<std::string, std::string> find_splat(const std::string& path) {
    const fs::path p(path);
    std::error_code ec;
    if (fs::is_regular_file(p, ec) && sniff_splat_format(path)) {
        const fs::path parent = p.parent_path();
        return {p.string(), parent.extension() == ".ckpt" ? parent.parent_path().string() : parent.string()};
    }
    if (fs::is_directory(p, ec) && fs::is_regular_file(p / "meta.json", ec) && is_sog_meta((p / "meta.json").string()))
        return {(p / "meta.json").string(), p.string()};
    return find_splat_ply(path);
}

void write_splat(const SplatCloud& c, const std::string& path, const SplatWriteOptions& o) {
    if (c.sb_lobes > 0 && o.format != SplatFormat::Ply)
        throw std::runtime_error(std::string(splat_format_name(o.format)) + " cannot store spherical-beta lobes");
    if (c.primitive == "3dgut" && o.format != SplatFormat::Ply)
        throw std::runtime_error(std::string(splat_format_name(o.format)) + " cannot store 3DGUT splats");
    if (c.primitive == "2dgs" &&
        (o.format == SplatFormat::Spz || o.format == SplatFormat::Glb || o.format == SplatFormat::Usd))
        throw std::runtime_error(std::string(splat_format_name(o.format)) + " cannot mark splats as 2DGS");
    if (c.primitive == "mip" && (o.format == SplatFormat::Glb || o.format == SplatFormat::Usd))
        throw std::runtime_error(std::string(splat_format_name(o.format)) + " cannot mark splats as anti-aliased (mip)");
    if (o.linear && o.format != SplatFormat::Glb && o.format != SplatFormat::Ply)
        throw std::runtime_error(std::string(splat_format_name(o.format)) + " cannot store linear colour");
    std::error_code ec;
    if (fs::path(path).has_parent_path()) fs::create_directories(fs::path(path).parent_path(), ec);
    switch (o.format) {
    case SplatFormat::Ply: {
        const std::string tmp_header = splat_ply_header(c.num, c.basis(), c.primitive, o.y_up, c.region_camera_hash, false,
                                                          c.has_up ? c.up : nullptr);
        AtomicOutputFile file(path, 0);
        file.stream() << tmp_header;
        std::vector<float> buffer;
        write_splat_ply_rows(c, file.stream(), buffer);
        codec::check_cancel(o);
        file.close_checked();
        file.commit();
        return;
    }
    case SplatFormat::CompressedPly: return codec::write_compressed_ply(c, path, o);
    case SplatFormat::Spz: return codec::write_spz(c, path, o);
    case SplatFormat::Glb: return codec::write_glb(c, path, o);
    case SplatFormat::Sog: return codec::write_sog(c, path, o);
    case SplatFormat::Usd: return codec::write_usd(c, path, o);
    }
}

}  // namespace spirula
