#include "cluster/ProbeTable.h"

#include <cstdio>
#include <stdexcept>

using namespace spirula::cluster;
using namespace spirula::stream_input;

void require(bool ok, const char* what) {
    if (!ok) throw std::runtime_error(what);
}

void reject(const std::string& table, const char* what) {
    try { decode_probes(table); }
    catch (const std::exception&) { return; }
    throw std::runtime_error(what);
}

int main() try {
    const std::string a(64, 'a'), b(64, 'b');
    const ImageFacts full{4032, 3024, 4, PixelDType::UINT16, dscache::Format::None, true, 6,
        Exposure{7, -3.141592653589793}, imagefile::DeclaredColor{"TIFF", "Rec.2020", true, false}, "TIFF"};
    const ImageFacts plain{640, 480, 3, PixelDType::UINT8, dscache::Format::Jpeg, false, 1, {}, {}, "JPEG"};
    const auto bytes = encode_probes({{a, full}, {b, plain}});
    auto decoded = decode_probes(bytes);
    const auto& f = decoded.at(a);
    require(f.width == 4032 && f.height == 3024 && f.channels == 4 && f.has_transparency && f.orientation == 6 &&
            f.dtype == PixelDType::UINT16 && f.exposure && f.exposure->parts == 7 && f.exposure->ev == full.exposure->ev &&
            f.color && f.color->is_linear && !f.color->gamut_known && f.color->gamut == "Rec.2020" && f.format == "TIFF",
            "training metadata changed in transit");
    require(!decoded.at(b).color && !decoded.at(b).exposure && decoded.at(b).cache_format == dscache::Format::Jpeg,
            "missing declarations must stay missing");
    require(decode_probes(encode_probes({})).empty(), "an empty table must be usable");
    reject(bytes + bytes, "duplicate digest accepted");
    reject(bytes.substr(0, bytes.size() - 1), "interrupted table accepted");
    const std::string prefix = "[\"" + a + "\",640,480,3,";
    reject(prefix + "257,1,false,1,\"JPEG\",null,null]\n", "dtype truncated into a valid tag");
    reject(prefix + "1,3,false,1,\"JPEG\",null,null]\n", "unknown cache format accepted");
    reject(prefix + "1,1,false,9,\"JPEG\",null,null]\n", "invalid orientation accepted");
    reject(prefix + "1,1,false,1,\"JPEG\",[7,1e999],null]\n", "nonfinite exposure accepted");
    std::puts("Probe facts preserved; malformed and interrupted tables refused");
    return 0;
} catch (const std::exception& e) {
    std::fprintf(stderr, "%s\n", e.what());
    return 1;
}
