// RAW decode -- see core/RawImage.h.

#include "core/RawImage.h"

#include "core/ColorSpace.h"
#include "core/DecodeGate.h"
#include "core/HardwareThreads.h"
#include "core/HostMemory.h"
#include "core/Parallel.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <mutex>

#if SS_HAVE_LIBRAW
#include <libraw/libraw.h>
#endif

namespace rawimage {
namespace {

constexpr const char* kExtensions[] = {".nef", ".nrw", ".cr2", ".cr3", ".arw",
                                       ".raf", ".orf", ".rw2", ".pef", ".dng"};
constexpr const char* kDng = ".dng";
constexpr float kWhite = 65535.0f;
constexpr int64_t kRowsPerChunk = 16;
// LibRaw's working image and the developed copy, measured on a 45.7 MP file
// (~700 MB); docs/notes/raw.md. Decodes past this budget wait their turn.
constexpr size_t kPeakBytesPerPixel = 16;
constexpr size_t kRamShare = 4;        // a quarter of the machine's RAM
constexpr int kMaxDecodes = 4;         // LibRaw's OpenMP already fills the cores

#if !SS_HAVE_LIBRAW
const char* const kNotBuilt =
    "this is camera RAW data, and this build has no LibRaw to read it";
#endif

}  // namespace

bool available() { return SS_HAVE_LIBRAW != 0; }

bool is_raw_ext(const std::string& ext) {
    std::string e = ext;
    for (char& c : e) c = (char)std::tolower((unsigned char)c);
    for (const char* known : kExtensions) {
        if (e != known) continue;
        return e != kDng || available();
    }
    return false;
}

bool is_raw(const std::string& path) {
    return is_raw_ext(std::filesystem::path(path).extension().string());
}

#if SS_HAVE_LIBRAW

namespace {

// Settings and reasons: docs/notes/raw.md. adjust_maximum_thr 0 is the one that
// matters: LibRaw would otherwise rescale to each file's own brightest value.
void configure(LibRaw& raw) {
    libraw_output_params_t& p = raw.imgdata.params;
    p.use_camera_wb = 1;
    p.output_color = 1;
    p.output_bps = 16;
    p.gamm[0] = p.gamm[1] = 1.0;
    p.no_auto_bright = 1;
    p.adjust_maximum_thr = 0.0f;
    p.highlight = 0;
    p.user_qual = 3;
    p.half_size = 0;
    p.user_flip = 0;
    p.use_fuji_rotate = 0;
}

spirula::DecodeGate& gate() {
    static spirula::DecodeGate g(spirula::totalRamBytes() / kRamShare, kMaxDecodes);
    return g;
}

std::string failure(const char* what, int code) {
    return std::string("LibRaw could not ") + what + " (" + libraw_strerror(code) + ")";
}

std::string open(LibRaw& raw, const std::string& path) {
    configure(raw);
    const int code = raw.open_file(std::filesystem::u8path(path).c_str());
    return code == LIBRAW_SUCCESS ? "" : failure("open the file", code);
}

}  // namespace

std::string probe(const std::string& path, Info& info) {
    LibRaw raw;
    if (const std::string e = open(raw, path); !e.empty()) return e;
    raw.adjust_sizes_info_only();
    info = Info();
    info.width = raw.imgdata.sizes.iwidth;
    info.height = raw.imgdata.sizes.iheight;
    return "";
}

std::string decode(const std::string& path, const Options& opt, Info& info,
                   std::vector<uint16_t>& out) {
    if (opt.channels != 3) return "a RAW file is decoded to 3 channels";
    LibRaw raw;
    if (const std::string e = open(raw, path); !e.empty()) return e;
    const size_t pixels = (size_t)raw.imgdata.sizes.raw_width * (size_t)raw.imgdata.sizes.raw_height;
    spirula::DecodeGate::Hold hold(gate(), pixels * kPeakBytesPerPixel);
    if (const int code = raw.unpack(); code != LIBRAW_SUCCESS) return failure("read the sensor data", code);
    if (const int code = raw.dcraw_process(); code != LIBRAW_SUCCESS) return failure("develop the image", code);

    int code = LIBRAW_SUCCESS;
    libraw_processed_image_t* img = raw.dcraw_make_mem_image(&code);
    if (!img) return failure("build the image", code);
    // The developed copy is all that is left to read; free the rest first.
    raw.recycle();

    std::string err;
    if (img->type != LIBRAW_IMAGE_BITMAP || img->bits != 16 || img->colors != 3) {
        err = "LibRaw returned an unexpected pixel format";
    } else {
        info = Info();
        info.width = img->width;
        info.height = img->height;
        const size_t n = (size_t)img->width * img->height * 3;
        out.resize(n);
        std::memcpy(out.data(), img->data, n * sizeof(uint16_t));
    }
    LibRaw::dcraw_clear_mem(img);
    return err;
}

#else

std::string probe(const std::string&, Info&) { return kNotBuilt; }

std::string decode(const std::string&, const Options&, Info&, std::vector<uint16_t>&) {
    return kNotBuilt;
}

#endif

std::string decode_srgb8(const std::string& path, const Options& opt, Info& info,
                         std::vector<uint8_t>& out, const std::string& gamut,
                         std::optional<bool> is_linear, std::vector<uint8_t>* unexposed) {
    if (opt.channels != 1 && opt.channels != 3 && opt.channels != 4)
        return "a RAW file can be decoded to 1, 3 or 4 channels";
    std::vector<uint16_t> px;
    Options rgb = opt;
    rgb.channels = 3;
    if (const std::string e = decode(path, rgb, info, px); !e.empty()) return e;

    const int nc = opt.channels;
    const size_t w = (size_t)info.width, h = (size_t)info.height;
    const bool linear = is_linear.value_or(true);
    const colorspace::Srgb8Encoder plain(gamut, linear);

    // One pixel as `nc` floats: grey is the Rec.709 luma of the linear colour.
    auto pixel = [&](size_t i, float* s) {
        const uint16_t* p = px.data() + i * 3;
        for (int c = 0; c < 3; c++) s[c] = p[c] / kWhite;
        if (nc == 1) {
            s[0] = colorspace::luma709(s);
        } else if (nc == 4) {
            s[3] = 1.0f;
        }
    };

    std::vector<float> luma;
    if (opt.exposure.automatic) {
        const size_t step = colorspace::exposure_sample_step(w, h);
        for (size_t y = 0; y < h; y += step) {
            for (size_t x = 0; x < w; x += step) {
                float s[4], v[3];
                pixel(y * w + x, s);
                plain.to_linear(s, nc, v);
                luma.push_back(colorspace::luma709(v));
            }
        }
    }
    info.gain = colorspace::exposure_gain(opt.exposure, luma);
    const colorspace::Srgb8Encoder enc(gamut, linear, info.gain);
    const bool both = unexposed && info.gain != 1.0f;
    if (unexposed) unexposed->assign(both ? w * h * (size_t)nc : 0, 0);

    out.resize(w * h * (size_t)nc);
    const unsigned workers = opt.threads > 0 ? (unsigned)opt.threads : std::max(1u, spirula::hardware_threads());
    std::mutex peak_mu;
    float peak_all = 0.0f;
    spirula::parallel_for((int64_t)h, [&](int64_t lo, int64_t hi) {
        std::vector<float> row(w * (size_t)nc);
        float peak = 0.0f;
        for (int64_t y = lo; y < hi; y++) {
            for (size_t x = 0; x < w; x++) {
                float* s = row.data() + x * (size_t)nc;
                pixel((size_t)y * w + x, s);
                for (int c = 0; c < std::min(nc, 3); c++) peak = std::max(peak, s[c]);
            }
            const size_t at = (size_t)y * w * (size_t)nc;
            enc(row.data(), out.data() + at, w, nc);
            if (both) plain(row.data(), unexposed->data() + at, w, nc);
        }
        std::lock_guard<std::mutex> lock(peak_mu);
        peak_all = std::max(peak_all, peak);
    }, workers, kRowsPerChunk);
    info.peak = peak_all;
    return "";
}

}  // namespace rawimage
