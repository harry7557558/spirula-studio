// PlayCanvas SOG: a meta.json and lossless WebP textures, loose or in a ZIP
// (.sog). Texel i holds splat i in Morton order. Version 3 stores the rotation
// as an exp map and opacity as (byte / 204)^2; version 2 stores smallest-three
// quaternions, linear opacity and 16-bit palette labels. Follows splat-transform.

#include "checkpoint/SplatCodecs.h"
#include "checkpoint/SplatQuantize.h"
#include "core/HardwareThreads.h"
#include "core/WebpReader.h"
#include "core/WebpWriter.h"
#include "data/Json.h"
#include "data/JsonWrite.h"
#include "external/miniz.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <future>
#include <limits>

namespace fs = std::filesystem;

namespace spirula::codec {
#ifdef SS_SOG_TEST_HOOKS
std::vector<std::string>& sog_texture_decodes_for_test() {
    static thread_local std::vector<std::string> decodes;
    return decodes;
}
#endif

namespace {

constexpr double kHalfPi = 1.5707963267948966;
constexpr const char* kYUpComment = "spirula_coordinate_system supersplat_y_up";
constexpr int64_t kMaxPalette = 64 * 4096;

double log_transform(double v) { return (v < 0 ? -1 : 1) * std::log(std::fabs(v) + 1); }
double inverse_log(double v) { const double e = std::exp(std::fabs(v)) - 1; return v < 0 ? -e : e; }

uint8_t round_byte(double v) {
    const double r = std::round(v);
    return r >= 0 ? uint8_t(std::fmin(r, 255.0)) : 0;
}

// The shortest decimal that reads back as the same float.
std::string float_json(float v) {
    if (!std::isfinite(v)) return v > 0 ? "3.4e38" : v < 0 ? "-3.4e38" : "0";
    char buf[32];
    for (int digits = 6; digits <= 9; ++digits) {
        std::snprintf(buf, sizeof buf, "%.*g", digits, double(v));
        if (std::strtof(buf, nullptr) == v) break;
    }
    return buf;
}

std::string float_list(const std::vector<float>& values) {
    std::string s = "[";
    for (size_t i = 0; i < values.size(); ++i) s += (i ? "," : "") + float_json(values[i]);
    return s + "]";
}

const JsonValue& need(const JsonValue& v, const char* key, const std::string& path) {
    const JsonValue* f = v.find(key);
    if (!f) throw std::runtime_error(path + ": SOG meta.json lacks '" + key + "'");
    return *f;
}

template <class Read>
auto with_sog_input(const std::string& input, Read read) {
    fs::path path(input);
    std::error_code ec;
    if (fs::is_directory(path, ec)) path /= "meta.json";
    const std::string where = path.string();
    std::ifstream head(where, std::ios::binary);
    if (!head) throw std::runtime_error("cannot open " + where);
    char prefix[4];
    const bool bundled = head.read(prefix, sizeof prefix) && prefix[0] == 'P' && prefix[1] == 'K';
    if (head.bad()) throw std::runtime_error("cannot read " + where);
    head.close();

    mz_zip_archive archive{};
    if (bundled && !mz_zip_reader_init_file(&archive, where.c_str(), 0))
        throw std::runtime_error(where + ": not a readable SOG archive");
    const std::unique_ptr<mz_zip_archive, decltype(&mz_zip_reader_end)> close_archive(
        bundled ? &archive : nullptr, mz_zip_reader_end);
    auto load = [&](const std::string& name) -> std::vector<uint8_t> {
        if (name.find("..") != std::string::npos) throw std::runtime_error(where + ": SOG file name '" + name + "' leaves its folder");
        if (!bundled) return read_file(name == "meta.json" ? where : (path.parent_path() / name).string());
        size_t size = 0;
        const std::unique_ptr<void, decltype(&mz_free)> data(
            mz_zip_reader_extract_file_to_heap(&archive, name.c_str(), &size, 0), mz_free);
        if (!data) throw std::runtime_error(where + ": SOG archive lacks " + name);
        const auto* first = static_cast<const uint8_t*>(data.get());
        return {first, first + size};
    };
    const std::vector<uint8_t> text = load("meta.json");
    return read(json_parse(std::string(text.begin(), text.end())), load, where);
}

int sog_version(const JsonValue& meta, const std::string& where) {
    const JsonValue* field = meta.find("version");
    if (!field) throw std::runtime_error(where + ": SOG version 1 is not supported");
    const double version = field->as_double(-1);
    if (version != 2 && version != 3) throw std::runtime_error(where + ": SOG version " + std::to_string(version) + " is not supported");
    return int(version);
}

SplatFileInfo sog_info(const JsonValue& meta, int version, const std::string& where) {
    SplatFileInfo info;
    info.format = SplatFormat::Sog;
    const double count = need(meta, "count", where).as_double(-1);
    if (!(count >= 0 && count < 0x1p63) || std::floor(count) != count)
        throw std::runtime_error(where + ": bad SOG count");
    info.num = int64_t(count);
    for (const char* key : {"means", "scales", "quats", "sh0"})
        if (!need(meta, key, where).is_object())
            throw std::runtime_error(where + ": invalid SOG section " + key);
    if (const JsonValue* model = meta.find("model")) {
        const std::string& m = model->as_string();
        info.primitive = m == "antialiased" ? "mip" : m == "2dgs" ? "2dgs" : "";
    }
    if (const JsonValue* opacity = meta.find("opacity"); opacity && version == 3 && opacity->get_double("max", 1) > 1)
        throw std::runtime_error(where + ": SOG splats with opacity above 1 (an opaque core) are not supported");
    if (const JsonValue* comments = meta.find("comments"))
        for (const JsonValue& c : comments->arr) info.y_up |= c.as_string() == kYUpComment;
    return info;
}

int sog_sh_degree(const JsonValue* shn, int version, const std::string& where) {
    const double bands = shn ? shn->get_double("bands", 0) : 0;
    if (!(bands >= 0 && bands <= (version == 3 ? 4 : 3)) || std::floor(bands) != bands)
        throw std::runtime_error(where + ": unsupported SOG SH band count");
    return int(bands);
}

class SogDecoder : public Decoder {
public:
    explicit SogDecoder(const std::string& input) {
        with_sog_input(input, [&](const JsonValue& meta, auto& load, const std::string& where) {
            read(meta, load, where);
        });
    }

    void read_row(int64_t g, SplatCloud& dst, int64_t at, bool want_sh) const override {
        const size_t t = size_t(g) * 4, o = size_t(at);
        for (int a = 0; a < 3; ++a) {
            const double q = double(_means_l[t + size_t(a)] | (_means_u[t + size_t(a)] << 8)) / 65535;
            dst.means[o * 3 + size_t(a)] = float(inverse_log(_mins[a] + _spans[a] * q));
            dst.scales[o * 3 + size_t(a)] = _scale_book[_scales[t + size_t(a)]];
            dst.features_dc[o * 3 + size_t(a)] = _color_book[_sh0[t + size_t(a)]];
        }
        const uint8_t b = _sh0[t + 3];
        dst.opacities[o] = logit(_version == 3 ? std::fmin(1.0f, float(b) * b / (204.0f * 204.0f)) : b / 255.0f);
        float* q = &dst.quats[o * 4];
        const uint8_t* r = &_quats[t];
        if (_version == 3) {
            const double p[3] = {(r[0] - 128) / 127.0, (r[1] - 128) / 127.0, (r[2] - 128) / 127.0};
            const double len = std::sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]), angle = kHalfPi * len;
            const double k = len > 1e-12 ? std::sin(angle) / len : kHalfPi;
            q[0] = float(std::cos(angle));
            for (int a = 0; a < 3; ++a) q[a + 1] = float(p[a] * k);
        } else if (r[3] < 252) {
            q[0] = 1; q[1] = q[2] = q[3] = 0;
        } else {
            const int largest = r[3] - 252;
            float sum = 0;
            for (int k = 0, j = 0; k < 4; ++k) {
                if (k == largest) continue;
                q[k] = (r[j++] / 255.0f * 2 - 1) / std::sqrt(2.0f);
                sum += q[k] * q[k];
            }
            q[largest] = std::sqrt(std::max(0.0f, 1 - sum));
        }
        if (!want_sh || !_coeffs) return;
        const uint32_t label = _labels[t] | (_labels[t + 1] << 8) | (_version == 3 ? _labels[t + 2] << 16 : 0);
        float* rest = &dst.features_sh[o * size_t(_coeffs) * 3];
        for (int j = 0; j < _coeffs; ++j) {
            const size_t x = size_t(label % 64) * size_t(_coeffs) + size_t(j), y = label / 64;
            const bool ok = int64_t(label) < _palette && y < size_t(_centroid_h) && x < size_t(_centroid_w);
            for (int ch = 0; ch < 3; ++ch)
                rest[j * 3 + ch] = ok ? _sh_book[_centroids[(y * size_t(_centroid_w) + x) * 4 + size_t(ch)]] : 0.0f;
        }
    }

private:
    template <class Load>
    void read(const JsonValue& meta, Load& load, const std::string& where) {
        _version = sog_version(meta, where);
        info = sog_info(meta, _version, where);

        auto texture = [&](const JsonValue& section, size_t file, int* w = nullptr, int* h = nullptr) {
            const JsonValue& files = need(section, "files", where);
            if (file >= files.arr.size()) throw std::runtime_error(where + ": SOG meta.json lists too few files");
            const std::string name = files.arr[file].as_string();
            const std::vector<uint8_t> bytes = load(name);
            std::vector<uint8_t> rgba;
            int width = 0, height = 0;
            std::string error;
#ifdef SS_SOG_TEST_HOOKS
            sog_texture_decodes_for_test().push_back(name);
#endif
            if (!decode_webp_lossless(bytes.data(), bytes.size(), rgba, width, height, &error))
                throw std::runtime_error(where + ": " + name + ": " + error);
            if (!w && int64_t(width) * height < info.num) throw std::runtime_error(where + ": " + name + " is smaller than the splat count");
            if (w) { *w = width; *h = height; }
            return rgba;
        };
        auto book = [&](const JsonValue& section) {
            std::vector<float> values(256, 0.0f);
            const JsonValue& codebook = need(section, "codebook", where);
            for (size_t k = 0; k < std::min<size_t>(256, codebook.arr.size()); ++k) values[k] = float(codebook.arr[k].as_double());
            return values;
        };
        const JsonValue& means = need(meta, "means", where);
        for (int a = 0; a < 3; ++a) {
            const JsonValue& lo = need(means, "mins", where), &hi = need(means, "maxs", where);
            if (lo.arr.size() < 3 || hi.arr.size() < 3) throw std::runtime_error(where + ": bad SOG means bounds");
            _mins[a] = lo.arr[size_t(a)].as_double();
            _spans[a] = hi.arr[size_t(a)].as_double() - _mins[a];
            if (_spans[a] == 0) _spans[a] = 1;
        }
        _means_l = texture(means, 0);
        _means_u = texture(means, 1);
        _quats = texture(need(meta, "quats", where), 0);
        const JsonValue& scales = need(meta, "scales", where);
        _scales = texture(scales, 0);
        _scale_book = book(scales);
        const JsonValue& sh0 = need(meta, "sh0", where);
        _sh0 = texture(sh0, 0);
        _color_book = book(sh0);
        const JsonValue* shn = meta.find("shN");
        const int bands = info.sh_degree = sog_sh_degree(shn, _version, where);
        if (bands > 0) {
            _coeffs = (bands + 1) * (bands + 1) - 1;
            const double count = shn->get_double("count", 0);
            if (!(count >= 0 && count < 0x1p63) || std::floor(count) != count)
                throw std::runtime_error(where + ": bad SOG SH palette count");
            _palette = int64_t(count);
            _sh_book = book(*shn);
            _centroids = texture(*shn, 0, &_centroid_w, &_centroid_h);
            if (_centroid_w != 64 * _coeffs) throw std::runtime_error(where + ": SOG SH palette width does not match its bands");
            _labels = texture(*shn, 1);
        }
    }

    int _version = 3, _coeffs = 0, _centroid_w = 0, _centroid_h = 0;
    int64_t _palette = 0;
    double _mins[3] = {}, _spans[3] = {};
    std::vector<uint8_t> _means_l, _means_u, _quats, _scales, _sh0, _centroids, _labels;
    std::vector<float> _scale_book, _color_book, _sh_book;
};

std::vector<float> column(const std::vector<float>& rows, int stride, int k) {
    std::vector<float> out(rows.size() / size_t(stride));
    for (size_t i = 0; i < out.size(); ++i) out[i] = rows[i * size_t(stride) + size_t(k)];
    return out;
}

}  // namespace

SplatFileInfo sog_file_info(const std::string& path) {
    return with_sog_input(path, [](const JsonValue& meta, auto&, const std::string& where) {
        const int version = sog_version(meta, where);
        SplatFileInfo info = sog_info(meta, version, where);
        info.sh_degree = sog_sh_degree(meta.find("shN"), version, where);
        return info;
    });
}

std::unique_ptr<Decoder> open_sog(const std::string& path) { return std::make_unique<SogDecoder>(path); }

void write_sog(const SplatCloud& c, const std::string& path, const SplatWriteOptions& o) {
    const bool v2 = o.sog_version == 2;
    if (o.sog_version != 2 && o.sog_version != 3) throw std::runtime_error("SOG version must be 2 or 3");
    if (c.sh_degree > (v2 ? 3 : 4)) throw std::runtime_error(v2 ? "SOG version 2 stores at most 3 SH bands" : "SOG stores at most 4 SH bands");
    if (c.num <= 0) throw std::runtime_error("a SOG cannot hold zero splats");
    const int64_t n = c.num;
    const int width = int(std::ceil(std::sqrt(double(n)) / 4) * 4);
    const int height = int(std::ceil(double(n) / width / 4) * 4);
    if (width > 16383 || height > 16383) throw std::runtime_error("SOG holds at most 16383 x 16383 splats");
    const size_t texels = size_t(width) * size_t(height);
    const std::vector<uint32_t> order = morton_order(c.means.data(), n);
    report(o, 0.05);

    // Each texture encodes on its own thread as soon as it is filled, beside the
    // thread filling the next, within the CPU thread limit.
    std::vector<std::pair<std::string, std::future<std::vector<uint8_t>>>> files;
    size_t waited = 0;
    auto encode = [&](const std::string& name, std::vector<uint8_t> rgba, int w, int h) {
        const size_t most = std::max(1u, spirula::hardware_threads() - 1);
        while (files.size() - waited >= most) files[waited++].second.wait();
        files.emplace_back(name, std::async(std::launch::async, [rgba = std::move(rgba), w, h, name] {
            std::vector<uint8_t> out;
            if (!encode_webp_lossless(rgba.data(), rgba.size(), w, h, 4, out))
                throw std::runtime_error("SOG: cannot encode " + name);
            return out;
        }));
    };
    auto opaque = [&] {
        std::vector<uint8_t> rgba(texels * 4, 0);
        for (size_t i = 3; i < rgba.size(); i += 4) rgba[i] = 255;
        return rgba;
    };

    double lo[3], hi[3];
    for (int a = 0; a < 3; ++a) {
        lo[a] = std::numeric_limits<double>::infinity();
        hi[a] = -lo[a];
        for (int64_t i = 0; i < n; ++i) {
            const float v = c.means[size_t(i) * 3 + size_t(a)];
            if (!std::isfinite(v)) continue;
            lo[a] = std::min(lo[a], log_transform(v));
            hi[a] = std::max(hi[a], log_transform(v));
        }
        if (!(lo[a] <= hi[a])) lo[a] = hi[a] = 0;
    }
    {
        std::vector<uint8_t> low = opaque(), high = opaque();
        for (int64_t i = 0; i < n; ++i) {
            const size_t g = order[size_t(i)];
            for (int a = 0; a < 3; ++a) {
                const double span = hi[a] - lo[a];
                const double v = span > 0 ? 65535 * (log_transform(c.means[g * 3 + size_t(a)]) - lo[a]) / span : 0;
                const uint32_t q = v >= 0 ? uint32_t(std::fmin(std::round(v), 65535.0)) : 0;
                low[size_t(i) * 4 + size_t(a)] = uint8_t(q);
                high[size_t(i) * 4 + size_t(a)] = uint8_t(q >> 8);
            }
        }
        encode("means_l.webp", std::move(low), width, height);
        encode("means_u.webp", std::move(high), width, height);
    }
    {
        std::vector<uint8_t> quats = opaque();
        for (int64_t i = 0; i < n; ++i) {
            const float* r = &c.quats[size_t(order[size_t(i)]) * 4];
            const double len = std::sqrt(double(r[0]) * r[0] + double(r[1]) * r[1] + double(r[2]) * r[2] + double(r[3]) * r[3]);
            uint8_t* out = &quats[size_t(i) * 4];
            if (v2) {
                // The largest component is dropped, made positive, and its index tags alpha.
                double q[4] = {1, 0, 0, 0};
                if (len > 0) for (int k = 0; k < 4; ++k) q[k] = r[k] / len;
                int largest = 0;
                for (int k = 1; k < 4; ++k) if (std::fabs(q[k]) > std::fabs(q[largest])) largest = k;
                const double sign = q[largest] < 0 ? -1 : 1;
                for (int k = 0, j = 0; k < 4; ++k)
                    if (k != largest) out[j++] = round_byte((q[k] * sign * std::sqrt(2.0) + 1) * 0.5 * 255);
                out[3] = uint8_t(252 + largest);
                continue;
            }
            if (!(len > 0)) { out[0] = out[1] = out[2] = 128; continue; }
            const double s = (r[0] < 0 ? -1 : 1) / len, w = r[0] * s;
            const double v[3] = {r[1] * s, r[2] * s, r[3] * s};
            const double sv = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
            const double k = sv > 1e-12 ? std::atan2(sv, w) / sv / kHalfPi : 1 / kHalfPi;
            for (int a = 0; a < 3; ++a) out[a] = round_byte(v[a] * k * 127 + 128);
        }
        encode("quats.webp", std::move(quats), width, height);
    }
    report(o, 0.1);
    check_cancel(o);

    std::vector<float> scale_cols[3], dc_cols[3];
    for (int a = 0; a < 3; ++a) {
        scale_cols[a] = column(c.scales, 3, a);
        dc_cols[a] = column(c.features_dc, 3, a);
    }
    const Codebook scales = quantize_1d({scale_cols[0].data(), scale_cols[1].data(), scale_cols[2].data()}, n, 0.5f, 0.25f);
    const Codebook colors = quantize_1d({dc_cols[0].data(), dc_cols[1].data(), dc_cols[2].data()}, n);
    std::vector<float> opacity((size_t)n);
    for (int64_t i = 0; i < n; ++i) opacity[size_t(i)] = sigmoid(c.opacities[size_t(i)]);
    {
        std::vector<uint8_t> s = opaque(), sh0(texels * 4, 0);
        for (int64_t i = 0; i < n; ++i) {
            const size_t g = order[size_t(i)];
            for (int a = 0; a < 3; ++a) {
                s[size_t(i) * 4 + size_t(a)] = scales.labels[size_t(a) * size_t(n) + g];
                sh0[size_t(i) * 4 + size_t(a)] = colors.labels[size_t(a) * size_t(n) + g];
            }
            const float alpha = opacity[g];
            sh0[size_t(i) * 4 + 3] = !(alpha > 0) ? 0
                                     : v2 ? round_byte(double(alpha) * 255)
                                          : uint8_t(std::min(255.0f, std::round(std::sqrt(alpha) * 204)));
        }
        encode("scales.webp", std::move(s), width, height);
        encode("sh0.webp", std::move(sh0), width, height);
    }
    report(o, 0.2);
    check_cancel(o);

    const int K = int(c.dim_sh()) - 1, dims = 3 * K;
    int64_t palette_count = 0;
    std::vector<float> sh_book;
    if (K) {
        if (int(c.coeffs()) != K) throw std::runtime_error("SOG cannot store spherical-beta lobes");
        int64_t size = o.sog_palette;
        if (v2 && size > (int64_t(1) << 16)) throw std::runtime_error("SOG version 2 stores at most 65536 SH palette entries");
        if (size <= 0) size = int64_t(std::min(64.0, std::exp2(std::floor(std::log2(double(n) / 1024)))) * 1024);
        size = std::clamp<int64_t>(size, 1, v2 ? int64_t(1) << 16 : kMaxPalette);
        const std::vector<float> weights = sh_palette_weights(opacity.data(), c.scales.data(), n);
        const Palette palette = kmeans_palette(c.features_sh.data(), n, dims, weights.data(), size, 10, o.cancelled);
        report(o, 0.8);
        check_cancel(o);
        palette_count = palette.count;
        const Codebook book = quantize_1d({palette.centroids.data()}, int64_t(palette.centroids.size()));
        sh_book = book.centroids;
        const int cw = 64 * K, ch = int((palette.count + 63) / 64);
        std::vector<uint8_t> centroids(size_t(cw) * size_t(ch) * 4, 0);
        for (int64_t e = 0; e < palette.count; ++e)
            for (int j = 0; j < K; ++j) {
                uint8_t* px = &centroids[(size_t(e) * size_t(K) + size_t(j)) * 4];
                for (int k = 0; k < 3; ++k) px[k] = book.labels[size_t(e) * size_t(dims) + size_t(j) * 3 + size_t(k)];
                px[3] = 255;
            }
        std::vector<uint8_t> labels = opaque();
        for (int64_t i = 0; i < n; ++i) {
            const uint32_t l = palette.labels[order[size_t(i)]];
            for (int k = 0; k < (v2 ? 2 : 3); ++k) labels[size_t(i) * 4 + size_t(k)] = uint8_t(l >> (8 * k));
        }
        encode("shN_centroids.webp", std::move(centroids), cw, ch);
        encode("shN_labels.webp", std::move(labels), width, height);
    }

    std::string meta = "{\"version\":" + std::to_string(o.sog_version) + ",\"asset\":{\"generator\":\"Spirula Studio\"},\"count\":" + std::to_string(n);
    if (c.primitive == "mip") meta += ",\"model\":\"antialiased\"";
    if (c.primitive == "2dgs") meta += ",\"model\":\"2dgs\"";
    meta += ",\"means\":{\"mins\":[" + json_number_exact(lo[0]) + "," + json_number_exact(lo[1]) + "," +
            json_number_exact(lo[2]) + "],\"maxs\":[" + json_number_exact(hi[0]) + "," + json_number_exact(hi[1]) +
            "," + json_number_exact(hi[2]) + "],\"files\":[\"means_l.webp\",\"means_u.webp\"]}";
    meta += ",\"scales\":{\"codebook\":" + float_list(scales.centroids) + ",\"files\":[\"scales.webp\"]}";
    meta += ",\"quats\":{\"files\":[\"quats.webp\"]}";
    meta += ",\"sh0\":{\"codebook\":" + float_list(colors.centroids) + ",\"files\":[\"sh0.webp\"]}";
    if (K)
        meta += ",\"shN\":{\"count\":" + std::to_string(palette_count) + ",\"bands\":" + std::to_string(c.sh_degree) +
                ",\"codebook\":" + float_list(sh_book) + ",\"files\":[\"shN_centroids.webp\",\"shN_labels.webp\"]}";
    if (o.y_up) meta += std::string(",\"comments\":[\"") + kYUpComment + "\"]";
    meta += "}";

    std::vector<std::pair<std::string, std::vector<uint8_t>>> encoded;
    for (auto& [name, future] : files) encoded.emplace_back(name, future.get());
    report(o, 0.95);
    check_cancel(o);
    const bool loose = fs::path(path).filename() == "meta.json";
    if (loose) {
        for (const auto& [name, bytes] : encoded) write_file((fs::path(path).parent_path() / name).string(), bytes);
        write_file(path, std::vector<uint8_t>(meta.begin(), meta.end()));
        return;
    }
    mz_zip_archive zip{};
    if (!mz_zip_writer_init_heap(&zip, 0, 0)) throw std::runtime_error("SOG: cannot start the archive");
    bool ok = true;
    for (const auto& [name, bytes] : encoded)
        ok = ok && mz_zip_writer_add_mem(&zip, name.c_str(), bytes.data(), bytes.size(), MZ_NO_COMPRESSION);
    ok = ok && mz_zip_writer_add_mem(&zip, "meta.json", meta.data(), meta.size(), MZ_NO_COMPRESSION);
    void* data = nullptr;
    size_t size = 0;
    ok = ok && mz_zip_writer_finalize_heap_archive(&zip, &data, &size);
    std::vector<uint8_t> bytes;
    if (ok) bytes.assign((uint8_t*)data, (uint8_t*)data + size);
    mz_free(data);
    mz_zip_writer_end(&zip);
    if (!ok) throw std::runtime_error("SOG: cannot build the archive");
    write_file(path, bytes);
}

}  // namespace spirula::codec
