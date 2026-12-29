#include "cluster/ProbeTable.h"

#include "cluster/jobs/TaskFields.h"
#include "data/JsonWrite.h"

#include <climits>
#include <cmath>
#include <stdexcept>

namespace spirula::cluster {
namespace {
using Type = JsonValue::Type;
using stream_input::ImageFacts;

void require(bool ok) {
    if (!ok) throw std::invalid_argument("invalid image probe table");
}

void check(const std::string& hash, const ImageFacts& f) {
    validate_blob({hash});
    require(f.width > 0 && f.height > 0 && f.channels >= 1 && f.channels <= 4);
    require(f.dtype == PixelDType::UINT8 || f.dtype == PixelDType::UINT16 || f.dtype == PixelDType::FLOAT32);
    require(f.cache_format >= dscache::Format::None && f.cache_format <= dscache::Format::Png);
    require(f.orientation >= 1 && f.orientation <= 8 && !f.format.empty() && f.format.size() <= 32);
    if (f.exposure) require(f.exposure->parts && f.exposure->parts <= 7 && std::isfinite(f.exposure->ev));
    if (f.color) require(f.color->format.size() <= 32 && f.color->gamut.size() <= 128);
}

int integer(const JsonValue& v) {
    require(v.type == Type::Number);
    return static_cast<int>(jobs_detail::count(v, INT_MAX));
}

}  // namespace

std::string encode_probes(const ProbeTable& probes) {
    std::string bytes;
    for (const auto& [hash, f] : probes) {
        check(hash, f);
        JsonWriter w(false);
        w.array().value(hash).value(f.width).value(f.height).value(f.channels).value(static_cast<int>(f.dtype))
            .value(static_cast<int>(f.cache_format)).value(f.has_transparency).value(f.orientation).value(f.format);
        if (f.exposure)
            w.array().value(static_cast<int>(f.exposure->parts)).raw(json_number_exact(f.exposure->ev)).end();
        else w.raw("null");
        if (f.color)
            w.array().value(f.color->format).value(f.color->gamut).value(f.color->is_linear).value(f.color->gamut_known).end();
        else w.raw("null");
        bytes += w.end().str();
        bytes += '\n';
    }
    return bytes;
}

ProbeTable decode_probes(std::string_view bytes) {
    ProbeTable probes;
    // Parse a row at a time: the per-value JSON tree can dwarf a large capture.
    while (!bytes.empty()) {
        const auto length = bytes.find('\n');
        require(length != std::string_view::npos);
        const auto row = jobs_detail::parse_record(bytes.substr(0, length), 2048);
        bytes.remove_prefix(length + 1);
        const auto& a = row.arr;
        require(a.size() == 11 && a[0].type == Type::String && a[6].type == Type::Bool && a[8].type == Type::String);
        ImageFacts f{};
        f.width = integer(a[1]);
        f.height = integer(a[2]);
        f.channels = integer(a[3]);
        const int dtype = integer(a[4]);
        require(dtype <= UINT8_MAX);
        f.dtype = static_cast<PixelDType>(dtype);
        f.cache_format = static_cast<dscache::Format>(integer(a[5]));
        f.has_transparency = a[6].b;
        f.orientation = integer(a[7]);
        f.format = a[8].str;
        if (!a[9].is_null()) {
            const auto& exposure = a[9].arr;
            require(exposure.size() == 2 && exposure[1].type == Type::Number);
            f.exposure = stream_input::Exposure{static_cast<unsigned>(integer(exposure[0])), exposure[1].num};
        }
        if (!a[10].is_null()) {
            const auto& color = a[10].arr;
            require(color.size() == 4 && color[0].type == Type::String && color[1].type == Type::String &&
                    color[2].type == Type::Bool && color[3].type == Type::Bool);
            f.color = imagefile::DeclaredColor{color[0].str, color[1].str, color[2].b, color[3].b};
        }
        check(a[0].str, f);
        require(probes.emplace(a[0].str, std::move(f)).second);
    }
    return probes;
}

}  // namespace spirula::cluster
