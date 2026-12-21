// splat_bridge.cpp -- compressed PLY, SPZ, KHR GLB and SOG for the web viewer.
// The desktop app's decoders (src/checkpoint/SplatCodecs.h), compiled in place,
// read a file JS wrote to MEMFS; the rows go to viewer.cpp's store (splat_store.h).

#include "checkpoint/SplatCodecs.h"
#include "splat_store.h"

#include <emscripten.h>

#include <algorithm>
#include <cstring>
#include <exception>
#include <string>

namespace codec = spirula::codec;

static std::string g_error;
static bool g_linear = false;

// format: "compressed", "spz", "glb" or "sog" (a .sog, or a loose SOG's
// meta.json). Returns 1 with the model loaded, else 0 and ssv_splat_error().
extern "C" EMSCRIPTEN_KEEPALIVE int ssv_load_splat(const char* path, const char* format) {
    g_error.clear();
    g_linear = false;
    try {
        std::unique_ptr<codec::Decoder> d;
        if (!std::strcmp(format, "compressed")) d = codec::open_compressed_ply(path);
        else if (!std::strcmp(format, "spz")) d = codec::open_spz(path);
        else if (!std::strcmp(format, "glb")) d = codec::open_glb(path);
        else if (!std::strcmp(format, "sog")) d = codec::open_sog(path);
        else throw std::runtime_error(std::string("unknown splat format ") + format);
        const spirula::SplatFileInfo& info = d->info;
        const int64_t n = info.num;
        const int K = (info.sh_degree + 1) * (info.sh_degree + 1) - 1;
        constexpr int64_t kBlock = 1 << 16;
        spirula::SplatCloud rows;
        rows.sh_degree = info.sh_degree;
        rows.num = kBlock;
        rows.means.resize(kBlock * 3);
        rows.quats.resize(kBlock * 4);
        rows.scales.resize(kBlock * 3);
        rows.opacities.resize(kBlock);
        rows.features_dc.resize(kBlock * 3);
        rows.features_sh.resize(size_t(kBlock) * K * 3);
        ssv::splat_begin(uint64_t(n), info.sh_degree, ssv::primitive_code(info.primitive), info.y_up);
        for (int64_t first = 0; first < n; first += kBlock) {
            const int64_t count = std::min(kBlock, n - first);
            for (int64_t j = 0; j < count; ++j) d->read_row(first + j, rows, j, K > 0);
            for (int64_t j = 0; j < count; ++j)
                ssv::splat_put(uint64_t(first + j), &rows.means[j * 3], &rows.quats[j * 4], &rows.scales[j * 3],
                               rows.opacities[j], &rows.features_dc[j * 3],
                               K > 0 ? &rows.features_sh[size_t(j) * K * 3] : nullptr);
        }
        ssv::splat_end();
        g_linear = info.linear;
        return 1;
    } catch (const std::exception& e) {
        g_error = e.what();
        ssv::splat_abandon();
        return 0;
    }
}

extern "C" EMSCRIPTEN_KEEPALIVE const char* ssv_splat_error() { return g_error.c_str(); }
// Whether the loaded file says its colour is linear Rec.709 (a GLB can).
extern "C" EMSCRIPTEN_KEEPALIVE int ssv_splat_linear() { return g_linear ? 1 : 0; }
