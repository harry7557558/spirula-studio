// DataManager — see DataManager.h for the public contract.

#include "data/DataManager.h"
#include "core/Env.h"

#include "core/DistanceTransform.h"
#include "core/ExrImage.h"
#include "core/HardwareThreads.h"
#include "core/HostMemory.h"
#include "core/ImageOrient.h"
#include "core/TiffImage.h"
#include "data/DownscaleCache.h"
#include "data/ImageProbe.h"
#include "data/MaskClasses.h"
#include "data/ResolutionSchedule.h"
#include "data/SourceCamera.h"
#include "i18n/catalog/Data.h"

#include "external/stb_image.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <tuple>
#include <type_traits>
#include <future>
#include <numeric>
#include <random>
#include <stdexcept>
#include <thread>
#include <set>
#include <unordered_map>

#ifdef _MSC_VER
#include <windows.h>
#endif

namespace dmsg = spirula::i18n::msg::data;
using spirula::i18n::format;

// ===========================================================================
// Small utilities
// ===========================================================================
namespace {

// Pixels one warp pass may render. A 5.7K panorama's six faces stay one pass;
// a 120 MP one's faces go one at a time.
constexpr int64_t kWarpPassPixelBudget = (int64_t)1 << 24;

// Legacy diagnosis for decoders without a captured open error.
std::string decode_failure(const std::string& path) {
    std::error_code ec;
    return format(std::filesystem::exists(path, ec) ? dmsg::file_unreadable
                                                    : dmsg::file_gone,
                  {path});
}

// Bounded MPMC queue used by the disk-mode prefetch pipeline. One mutex
// guards both ends — this is for low-rate batch coordination (jobs/sec, not
// allocations/sec), so the contention cost is negligible.
template<typename T>
class BoundedQueue {
public:
    explicit BoundedQueue(size_t cap) : _cap(cap) {}

    // Push, blocking while full. Returns false if closed before space is
    // available.
    bool push(T v) {
        std::unique_lock<std::mutex> lk(_m);
        _cv_not_full.wait(lk, [&]{ return _closed || _q.size() < _cap; });
        if (_closed) return false;
        _q.push_back(std::move(v));
        _cv_not_empty.notify_one();
        return true;
    }

    // Pop, blocking while empty. Returns false if closed and drained.
    bool pop(T& out) {
        std::unique_lock<std::mutex> lk(_m);
        _cv_not_empty.wait(lk, [&]{ return _closed || !_q.empty(); });
        if (_q.empty()) return false;  // closed-and-drained
        out = std::move(_q.front());
        _q.pop_front();
        _cv_not_full.notify_one();
        return true;
    }

    enum class Pop { Ok, Timeout, Closed };

    // pop() with a deadline, so a consumer can check on the decode workers
    // instead of blocking forever behind one that is parked on a file error.
    template<class Publish>
    void publish(Publish fn) {
        std::lock_guard<std::mutex> lk(_m);
        fn();
        _cv_not_empty.notify_one();
    }

    template<class Ready>
    Pop pop_for(T& out, std::chrono::milliseconds wait, Ready ready) {
        std::unique_lock<std::mutex> lk(_m);
        if (!_cv_not_empty.wait_for(lk, wait, [&]{ return _closed || (!_q.empty() && ready(_q.front())); }))
            return Pop::Timeout;
        if (_q.empty() || !ready(_q.front())) return Pop::Closed;
        out = std::move(_q.front());
        _q.pop_front();
        _cv_not_full.notify_one();
        return Pop::Ok;
    }

    // Wake everyone; subsequent pop()s drain remaining items then return false.
    void close() {
        {
            std::lock_guard<std::mutex> lk(_m);
            _closed = true;
        }
        _cv_not_empty.notify_all();
        _cv_not_full.notify_all();
    }

private:
    size_t                  _cap;
    std::deque<T>           _q;
    std::mutex              _m;
    std::condition_variable _cv_not_empty;
    std::condition_variable _cv_not_full;
    bool                    _closed = false;
};

// One element of a per-image grouping. Each group is homogeneous in (W,H)
// for RGB and uniform per modality (mask / depth / normal), so a batch
// sampled from a single group has the contiguous shape the engine expects.
//
// Per-modality dims are per-GROUP rather than dataset-wide because a single
// dataset may legitimately contain images of different resolutions (and
// hence different mask / depth / normal resolutions); only within a batch
// (= within a group) do the modality buffers need to be uniform.
struct IndexGroup {
    int32_t              width  = 0;
    int32_t              height = 0;
    CameraModelType      model  = (CameraModelType)-1;  // uniform within a group
    CameraDistortionType distortion = CameraDistortionType::None;  // likewise
    // Whether this group's images must be resampled from a fitted source
    // camera. Part of the group key: the kernels take it as a compile-time
    // axis, so a group that mixes fitted and exact cameras would project the
    // exact ones through source model -1 and blank them.
    bool                 redistort = false;
    int32_t              mask_h   = 0, mask_w   = 0;
    int32_t              depth_h  = 0, depth_w  = 0;
    int32_t              normal_h = 0, normal_w = 0;

    // Warp metadata, part of the group key: the split factor, the first
    // pass's resolution (= the input's when K == 1) and the runs of equal
    // face size the faces fall into.
    int32_t              K        = 1;
    int32_t              out_h    = 0;
    int32_t              out_w    = 0;
    std::vector<WarpFacePass> passes;

    std::vector<int32_t> indices;       // dataset-global indices
};

// ---------------------------------------------------------------------------
// Deterministic per-epoch training schedule
// ---------------------------------------------------------------------------
// One homogeneous sub-batch of a training step: a group index plus the
// dataset-global image indices drawn from that group.
struct SubBatchSpec {
    unsigned precompute_maps = 0, release_maps = 0;
    int32_t              group = 0;   // index into the train IndexGroup vector
    std::vector<int32_t> picks;       // dataset-global image indices
    int32_t              divisor = 1; // progressive resolution of its epoch
};
// One optimizer step = one or more homogeneous sub-batches. Most steps hold a
// single sub-batch; cross-group remainder packing produces multi-sub-batch
// (heterogeneous) steps. See TrainStep in DataManager.h.
using StepSpec = std::vector<SubBatchSpec>;

// InstantGS batches are homogeneous. Keep pixels and heap-backed pick lists out of the plan.
struct PlannedStep {
    static constexpr int max_views = 32;
    std::array<int32_t, max_views> picks{};
    int32_t group, divisor;
    uint8_t count;
    uint32_t precompute_maps = 0, release_maps = 0;

    explicit PlannedStep(const SubBatchSpec& s)
        : group(s.group), divisor(s.divisor), count(static_cast<uint8_t>(s.picks.size())) {
        if (s.picks.size() > picks.size())
            throw std::logic_error("DataManager: camera plan exceeds batch capacity");
        std::copy(s.picks.begin(), s.picks.end(), picks.begin());
    }

    StepSpec unpack() const {
        StepSpec step(1);
        auto& s = step.front();
        s.group = group;
        s.divisor = divisor;
        s.precompute_maps = precompute_maps;
        s.release_maps = release_maps;
        s.picks.assign(picks.begin(), picks.begin() + count);
        return step;
    }
};

// ===========================================================================
// Image decoders
// ===========================================================================
//
// All decoders write directly into a pre-allocated batch slot `dst` (pointer
// to the start of row 0 of this image's slot in the [B,H,W,C] buffer).
//
// `expected_h`, `expected_w` are the IndexGroup's promised dimensions. If the
// decoded image disagrees, the decoder warns (once per IndexGroup, keyed on
// the expected (W,H) pair) and bilinearly resizes the image into the slot,
// matching how mask / depth / normal already handle intra-group shape
// drift. Matches the gsplat / nerfstudio convention of accepting off-by-one
// downscale dims (e.g. Mip-NeRF 360 images_(2|4) round vs. floor).

// ---- CPU resize helpers ---------------------------------------------------
//
// Used by the decoders and the CPU-cache copy path. Mismatched intra-group
// modality shapes are resolved by upsampling smaller files to the group's
// chosen (largest) shape:
//   mask   -> nearest (boolean; bilinear would round badly at edges)
//   depth  -> bilinear (smooth scalar field)
//   normal -> bilinear per channel
// All resizers use half-pixel-center sampling, matching the device-side
// bilinear sampler in Interpolation.cuh.

template<typename T, int C>
inline void cpu_bilinear_resize(const T* src, int sh, int sw,
                                T* dst, int dh, int dw)
{
    const float sx = (float)sw / (float)dw;
    const float sy = (float)sh / (float)dh;
    for (int y = 0; y < dh; ++y) {
        float v  = ((float)y + 0.5f) * sy - 0.5f;
        int   y0 = (int)std::floor(v);
        float fy = v - (float)y0;
        int   y0c = std::max(0, std::min(sh - 1, y0));
        int   y1c = std::max(0, std::min(sh - 1, y0 + 1));
        for (int x = 0; x < dw; ++x) {
            float u  = ((float)x + 0.5f) * sx - 0.5f;
            int   x0 = (int)std::floor(u);
            float fx = u - (float)x0;
            int   x0c = std::max(0, std::min(sw - 1, x0));
            int   x1c = std::max(0, std::min(sw - 1, x0 + 1));
            float w00 = (1.0f - fx) * (1.0f - fy);
            float w10 = fx          * (1.0f - fy);
            float w01 = (1.0f - fx) * fy;
            float w11 = fx          * fy;
            const T* p00 = src + ((size_t)y0c * sw + x0c) * C;
            const T* p10 = src + ((size_t)y0c * sw + x1c) * C;
            const T* p01 = src + ((size_t)y1c * sw + x0c) * C;
            const T* p11 = src + ((size_t)y1c * sw + x1c) * C;
            T*       q   = dst + ((size_t)y   * dw + x  ) * C;
            for (int c = 0; c < C; ++c) {
                float r = w00 * (float)p00[c] + w10 * (float)p10[c]
                        + w01 * (float)p01[c] + w11 * (float)p11[c];
                if constexpr (std::is_integral_v<T>) {
                    r = std::round(r);
                    if (r < 0.0f) r = 0.0f;
                    float hi = (float)std::numeric_limits<T>::max();
                    if (r > hi) r = hi;
                }
                q[c] = (T)r;
            }
        }
    }
}

// Exact box average over the source rectangle each destination pixel covers.
template<typename T, int C>
inline void cpu_area_resize(const T* src, int sh, int sw,
                            T* dst, int dh, int dw)
{
    const double sy = (double)sh / dh, sx = (double)sw / dw;
    for (int y = 0; y < dh; ++y) {
        const double v0 = y * sy, v1 = (y + 1) * sy;
        const int y0 = (int)v0, y1 = std::min(sh, std::max((int)std::ceil(v1), y0 + 1));
        for (int x = 0; x < dw; ++x) {
            const double u0 = x * sx, u1 = (x + 1) * sx;
            const int x0 = (int)u0, x1 = std::min(sw, std::max((int)std::ceil(u1), x0 + 1));
            double acc[C] = {}, wsum = 0.0;
            for (int yy = y0; yy < y1; ++yy) {
                const double wy = std::min((double)yy + 1, v1) - std::max((double)yy, v0);
                for (int xx = x0; xx < x1; ++xx) {
                    const double wx = std::min((double)xx + 1, u1) - std::max((double)xx, u0);
                    const double w = wy * wx;
                    const T* p = src + ((size_t)yy * sw + xx) * C;
                    for (int c = 0; c < C; ++c) acc[c] += w * (double)p[c];
                    wsum += w;
                }
            }
            T* q = dst + ((size_t)y * dw + x) * C;
            for (int c = 0; c < C; ++c) {
                double r = wsum > 0.0 ? acc[c] / wsum : 0.0;
                if constexpr (std::is_integral_v<T>) {
                    r = std::round(r);
                    r = std::min(std::max(r, 0.0), (double)std::numeric_limits<T>::max());
                }
                q[c] = (T)r;
            }
        }
    }
}

// A 2-tap bilinear shrinking 4x reads one source pixel in four and aliases the
// rest away, which is exactly what train_resolution_divisor 4 and 8 ask for.
template<typename T, int C>
inline void cpu_resize(const T* src, int sh, int sw, T* dst, int dh, int dw)
{
    if (dh <= sh && dw <= sw && (dh < sh || dw < sw))
        cpu_area_resize<T, C>(src, sh, sw, dst, dh, dw);
    else
        cpu_bilinear_resize<T, C>(src, sh, sw, dst, dh, dw);
}

inline void cpu_nearest_resize_u8(const uint8_t* src, int sh, int sw,
                                  uint8_t* dst, int dh, int dw)
{
    const float sx = (float)sw / (float)dw;
    const float sy = (float)sh / (float)dh;
    for (int y = 0; y < dh; ++y) {
        float v  = ((float)y + 0.5f) * sy - 0.5f;
        int   ys = std::max(0, std::min(sh - 1, (int)std::floor(v + 0.5f)));
        for (int x = 0; x < dw; ++x) {
            float u  = ((float)x + 0.5f) * sx - 0.5f;
            int   xs = std::max(0, std::min(sw - 1, (int)std::floor(u + 0.5f)));
            dst[(size_t)y * dw + x] = src[(size_t)ys * sw + xs];
        }
    }
}


// One cached RGB row (sh x sw) area-filtered into dst (dh x dw), in its own dtype.
inline void resize_rgb_row(const uint8_t* src, int sh, int sw, uint8_t* dst, int dh, int dw,
                           PixelDType dt) {
    if (dt == PixelDType::FLOAT32)
        cpu_resize<float, 3>((const float*)src, sh, sw, (float*)dst, dh, dw);
    else if (dt == PixelDType::UINT16)
        cpu_resize<uint16_t, 3>((const uint16_t*)src, sh, sw, (uint16_t*)dst, dh, dw);
    else
        cpu_resize<uint8_t, 3>(src, sh, sw, dst, dh, dw);
}

// Modality decoders. `dst_h` / `dst_w` are the BATCH-slot shape (= group
// shape); when the file is smaller it is upsampled (nearest for mask,
// bilinear for depth / normal). The 1x1 mask case is a degenerate
// nearest-neighbor broadcast and falls out for free.

// One warning per group, however many workers decode into it concurrently.
// Only an upsample earns one: the parser fits each camera to its own image, so
// a shrink here is what train_resolution_divisor asked for.
static void _warn_rgb_dim_mismatch_once(
    const std::string& path,
    int actual_w, int actual_h,
    int expected_w, int expected_h)
{
    if (actual_w >= expected_w && actual_h >= expected_h) return;
    static std::mutex                       mu;
    static std::set<std::pair<int, int>>    seen;
    std::lock_guard<std::mutex> lk(mu);
    auto key = std::make_pair(expected_w, expected_h);
    if (seen.insert(key).second) {
        std::fprintf(stderr, "%s %s\n", dmsg::word_warning.get(),
            format(dmsg::rgb_shape_mismatch,
                   {path, actual_w, actual_h, expected_w, expected_h}).c_str());
        std::fflush(stderr);
    }
}

// Turn a just-decoded buffer into `scratch`, so the size the caller then
// compares against the camera's is the one it will train on. `px` ends up
// pointing at the turned pixels (core/ImageOrient.h).
template <typename T>
void turn_decoded(const T*& px, int& w, int& h, int channels, int turns_cw,
                  std::vector<T>& scratch) {
    if ((turns_cw & 3) == 0) return;
    scratch.resize((size_t)w * h * (size_t)channels);
    spirula::orient_pixels(px, w, h, channels, turns_cw, false, scratch.data());
    spirula::oriented_size(turns_cw, w, h);
    px = scratch.data();
}

// A normal lives in the camera frame the turn rotates, so its x and y move with
// the pixels: CW by one quarter takes (nx, ny) to (-ny, nx), and the uint8
// encoding (x/127.5 - 1) negates as 255 - v.
void turn_normal_vectors(uint8_t* px, size_t n, int turns_cw) {
    if ((turns_cw & 3) == 0) return;
    for (size_t i = 0; i < n; i++) {
        uint8_t* p = px + i * 3;
        const uint8_t x = p[0], y = p[1];
        switch (turns_cw & 3) {
            case 1: p[0] = (uint8_t)(255 - y); p[1] = x; break;
            case 2: p[0] = (uint8_t)(255 - x); p[1] = (uint8_t)(255 - y); break;
            case 3: p[0] = y; p[1] = (uint8_t)(255 - x); break;
            default: break;
        }
    }
}

// Straight alpha over `over` (display-referred, 0..1), in the file's own
// encoding: what a transparent pixel looks like rendered on that background.
template <typename T>
std::vector<T> composite_over(const T* rgba, size_t n, const float over[3]) {
    const double top = (double)std::numeric_limits<T>::max();
    std::vector<T> out(n * 3);
    for (size_t i = 0; i < n; ++i) {
        const double a = rgba[i * 4 + 3] / top;
        for (int c = 0; c < 3; ++c)
            out[i * 3 + c] = (T)std::lround(rgba[i * 4 + c] * a +
                                            (double)over[c] * top * (1.0 - a));
    }
    return out;
}

// `src` (w x h, RGB) turned by `turns_cw` and fitted to the camera in `dst`.
template <typename T>
void place_rgb(const std::string& path, const T* src, int w, int h, int turns_cw,
               int expected_h, int expected_w, uint8_t* dst) {
    std::vector<T> turned;
    turn_decoded(src, w, h, 3, turns_cw, turned);
    if (w == expected_w && h == expected_h) {
        std::memcpy(dst, src, (size_t)w * h * 3 * sizeof(T));
    } else {
        _warn_rgb_dim_mismatch_once(path, w, h, expected_w, expected_h);
        cpu_resize<T, 3>(src, h, w, (T*)dst, expected_h, expected_w);
    }
}

// RGBA composited onto `over` when it is set, RGB as it is otherwise.
template <typename T>
void place_rgb_over(const std::string& path, const T* px, int w, int h, const float* over,
                    int turns_cw, int expected_h, int expected_w, uint8_t* dst) {
    std::vector<T> flat;
    if (over) {
        flat = composite_over(px, (size_t)w * h, over);
        px = flat.data();
    }
    place_rgb(path, px, w, h, turns_cw, expected_h, expected_w, dst);
}

bool has_png_suffix(const std::string& path) {
    if (path.size() < 4) return false;
    const char* s = path.data() + path.size() - 4;
    return s[0] == '.' && (s[1] == 'p' || s[1] == 'P') &&
           (s[2] == 'n' || s[2] == 'N') && (s[3] == 'g' || s[3] == 'G');
}

struct PngIoCodes {
    int crt = 0;
    unsigned long dos = 0;

    bool not_found() const {
#if defined(_MSC_VER)
        if (dos) return dos == ERROR_FILE_NOT_FOUND || dos == ERROR_PATH_NOT_FOUND;
#endif
        return crt == ENOENT;
    }
};

struct PngFailure {
    const char* op = nullptr;
    int requested = -1;
    int received = -1;
    PngIoCodes codes{};
    int64_t utc_ms = 0;
};

struct PngInput {
    std::FILE* file = nullptr;
    uint64_t callback_bytes = 0;
    PngFailure failure;
    PngFailure last_short;
    int& crt_errno = errno;
#if defined(_MSC_VER)
    unsigned long& dos_errno = _doserrno;
#endif

    void clear_codes() {
        crt_errno = 0;
#if defined(_MSC_VER)
        dos_errno = 0;
#endif
    }

    PngIoCodes codes() const {
#if defined(_MSC_VER)
        return {crt_errno, dos_errno};
#else
        return {crt_errno, 0};
#endif
    }

    static PngFailure issue(const char* op, PngIoCodes codes = {},
                            int requested = -1, int received = -1) {
        using namespace std::chrono;
        return {op, requested, received, codes,
                duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count()};
    }

    void record(const char* op, PngIoCodes codes, int requested = -1, int received = -1) {
        if (!failure.op) failure = issue(op, codes, requested, received);
    }

    static int read(void* user, char* dst, int n) {
        auto& in = *static_cast<PngInput*>(user);
        in.clear_codes();
        const int count = (int)std::fread(dst, 1, n, in.file);
        const auto codes = in.codes();
        in.callback_bytes += count;
        if (std::ferror(in.file)) {
            in.record("read", codes, n, count);
        } else if (!in.failure.op && count < n) {
            in.last_short = issue("short_read", codes, n, count);
        } else {
            in.last_short.op = nullptr;
        }
        return count;
    }

    static void skip(void* user, int n) {
        auto& in = *static_cast<PngInput*>(user);
        in.clear_codes();
        const int seek = std::fseek(in.file, n, SEEK_CUR);
        const auto seek_codes = in.codes();
        if (seek != 0) in.record("seek", seek_codes, n);

        // Match stb's stdio callback: probe EOF after seeking, even on failure.
        in.clear_codes();
        const int ch = std::fgetc(in.file);
        const auto get_codes = in.codes();
        if (ch != EOF) {
            in.clear_codes();
            const int put = std::ungetc(ch, in.file);
            const auto put_codes = in.codes();
            if (put == EOF) in.record("pushback", put_codes, 1, 0);
        } else if (std::ferror(in.file)) {
            in.record("read", get_codes, 1, 0);
        }
    }

    static int eof(void* user) {
        auto* file = static_cast<PngInput*>(user)->file;
        return std::feof(file) || std::ferror(file);
    }
};

[[noreturn]] void throw_png_failure(const std::string& path, int64_t index, const char* modality,
                                    const PngFailure& fail, uint64_t callback_bytes,
                                    const char* reason, bool missing = false) {
    char decoder[97] = "unknown";
    if (reason && *reason) {
        size_t i = 0;
        for (; i + 1 < sizeof decoder && reason[i]; ++i) {
            const unsigned char c = reason[i];
            decoder[i] = c >= 0x20 && c <= 0x7e && c != '"' && c != '\\' &&
                         c != '[' && c != ']' ? (char)c : '?';
        }
        decoder[i] = '\0';
    }
    const auto bytes = [](int n) { return n < 0 ? std::string("unknown") : std::to_string(n); };
    const auto code = [](auto n) { return n == 0 ? std::string("unknown") : std::to_string(n); };
    char suffix[384];
    std::snprintf(suffix, sizeof suffix,
                  " [png utc_ms=%lld index=%lld modality=%s op=%s requested=%s received=%s"
                  " callback_bytes=%llu errno=%s doserrno=%s decoder=\"%s\"]",
                  (long long)fail.utc_ms, (long long)index, modality, fail.op,
                  bytes(fail.requested).c_str(), bytes(fail.received).c_str(),
                  (unsigned long long)callback_bytes, code(fail.codes.crt).c_str(),
                  code(fail.codes.dos).c_str(), decoder);
    throw std::runtime_error(format(missing ? dmsg::file_gone : dmsg::file_unreadable, {path}) + suffix);
}

template<typename T>
T* load_stbi_file(const std::string& path, int64_t index, const char* modality,
                  int& w, int& h, int& ch, int want) {
    if (!has_png_suffix(path)) {
        if constexpr (std::is_same_v<T, stbi_us>)
            return stbi_load_16(path.c_str(), &w, &h, &ch, want);
        else
            return stbi_load(path.c_str(), &w, &h, &ch, want);
    }

    PngInput in;
    const char* name = path.c_str();
    in.clear_codes();
#if defined(_MSC_VER) && _MSC_VER >= 1400
    const errno_t opened = fopen_s(&in.file, name, "rb");
    auto open_codes = in.codes();
    if (open_codes.crt == 0) open_codes.crt = opened;
    if (opened != 0)
#else
    in.file = std::fopen(name, "rb");
    const auto open_codes = in.codes();
    if (!in.file)
#endif
        throw_png_failure(path, index, modality, PngInput::issue("open", open_codes),
                          0, nullptr, open_codes.not_found());

    // Keep default stdio buffering to preserve stb's seek ranges: extra read-ahead can hit
    // a locked chunk stb skips. Large IDAT reads already go directly into the decoder.
    const std::unique_ptr<std::FILE, int (*)(std::FILE*)> file(in.file, std::fclose);

    static constexpr stbi_io_callbacks io{PngInput::read, PngInput::skip, PngInput::eof};
    T* img;
    if constexpr (std::is_same_v<T, stbi_us>)
        img = stbi_load_16_from_callbacks(&io, &in, &w, &h, &ch, want);
    else
        img = stbi_load_from_callbacks(&io, &in, &w, &h, &ch, want);
    if (img) return img;

    const char* reason = stbi_failure_reason();
    if (!in.failure.op) {
        // A short stdio read is normal at EOF unless stb needed more IDAT bytes.
        in.failure = in.last_short.op && reason && std::strcmp(reason, "outofdata") == 0
            ? in.last_short : PngInput::issue("decode");
    }
    throw_png_failure(path, index, modality, in.failure, in.callback_bytes, reason);
}

// The stb_image formats, from `mem` when it is set and from `path` otherwise.
void decode_stbi_rgb_into(const std::string& path, int64_t index, const std::vector<uint8_t>* mem,
                          int expected_h, int expected_w, PixelDType dtype, uint8_t* dst,
                          int turns_cw, const float* over)
{
    int w, h, ch;
    const int want = over ? 4 : 3;
    const int len = mem ? (int)mem->size() : 0;
    if (dtype == PixelDType::UINT16) {
        stbi_us* img = mem ? stbi_load_16_from_memory(mem->data(), len, &w, &h, &ch, want)
                           : load_stbi_file<stbi_us>(path, index, "rgb16", w, h, ch, want);
        if (!img) throw std::runtime_error(decode_failure(path));
        place_rgb_over(path, img, w, h, over, turns_cw, expected_h, expected_w, dst);
        stbi_image_free(img);
    } else if (dtype == PixelDType::UINT8) {
        stbi_uc* img = mem ? stbi_load_from_memory(mem->data(), len, &w, &h, &ch, want)
                           : load_stbi_file<stbi_uc>(path, index, "rgb8", w, h, ch, want);
        if (!img) throw std::runtime_error(decode_failure(path));
        place_rgb_over(path, img, w, h, over, turns_cw, expected_h, expected_w, dst);
        stbi_image_free(img);
    } else {
        throw std::runtime_error("DataManager: unsupported RGB pixel type for '" + path + "'");
    }
}

// `decode_threads` is what an EXR or TIFF may use: 1 on the worker pool, which
// is already 16 wide, and every core for a lone image the viewer asked for.
// `over`, when set, composites the file's alpha onto that colour.
void decode_rgb_into(const std::string& path, int64_t index,
                     int expected_h, int expected_w,
                     PixelDType dtype,
                     uint8_t* dst,
                     int turns_cw = 0,
                     int decode_threads = 1,
                     const float* over = nullptr)
{
    if (tiff::is_tiff(path)) {
        tiff::Info info;
        tiff::Options opt;
        if (dtype == PixelDType::FLOAT32) over = nullptr;
        opt.channels = over ? 4 : 3;
        opt.threads = decode_threads;
        std::vector<uint8_t> px;
        const std::string err = tiff::decode(path, opt, info, px);
        if (!err.empty())
            throw std::runtime_error(decode_failure(path) + " (" + err + ")");
        const int w = info.width, h = info.height;
        if (dtype == PixelDType::FLOAT32 && info.sample == tiff::Sample::F32)
            place_rgb(path, (const float*)px.data(), w, h, turns_cw, expected_h, expected_w, dst);
        else if (dtype == PixelDType::UINT16 && info.sample == tiff::Sample::U16)
            place_rgb_over(path, (const uint16_t*)px.data(), w, h, over, turns_cw,
                           expected_h, expected_w, dst);
        else if (dtype == PixelDType::UINT8 && info.sample == tiff::Sample::U8)
            place_rgb_over(path, px.data(), w, h, over, turns_cw, expected_h, expected_w, dst);
        else
            throw std::runtime_error(decode_failure(path));   // rewritten since the probe
        return;
    }
    if (dtype == PixelDType::FLOAT32) {
        exr::Info info;
        exr::Options opt;
        opt.threads = decode_threads;
        opt.channels = over ? 4 : 3;
        std::vector<float> px;
        const std::string err = exr::decode(path, opt, info, px);
        if (!err.empty())
            throw std::runtime_error(decode_failure(path) + " (" + err + ")");
        if (over) {
            // EXR colour is premultiplied by its alpha, so the background
            // only fills what the alpha leaves.
            const size_t n = (size_t)info.width * info.height;
            std::vector<float> rgb(n * 3);
            for (size_t i = 0; i < n; ++i)
                for (int c = 0; c < 3; ++c)
                    rgb[i * 3 + c] = px[i * 4 + c] + over[c] * (1.0f - px[i * 4 + 3]);
            px.swap(rgb);
        }
        place_rgb(path, px.data(), info.width, info.height, turns_cw, expected_h, expected_w,
                  dst);
    } else {
        decode_stbi_rgb_into(path, index, nullptr, expected_h, expected_w, dtype, dst, turns_cw, over);
    }
}

// Signed dilate (+) / erode (-) of the pixels not ignored, by fraction *
// sqrt(W * H) pixels. Only edges with ignore move: a sky segment's edge with
// keep stays where the file has it, as no halo is being trimmed there.
void apply_boundary_offset(uint8_t* mask, int h, int w, float fraction,
                           bool segment_and_ignore = false) {
    if (fraction == 0.0f || (size_t)h * w <= 1) return;
    const float offset_px = fraction * std::sqrt((float)w * (float)h);
    if (!segment_and_ignore) {
        edt::apply_mask_boundary_offset_in_place(mask, h, w, offset_px);
        return;
    }
    const size_t n = (size_t)h * w;
    std::vector<uint8_t> bin(n);
    if (offset_px < 0.0f) {
        for (size_t i = 0; i < n; ++i) bin[i] = mask[i] != 0;
        edt::apply_mask_boundary_offset_in_place(bin.data(), h, w, offset_px);
        for (size_t i = 0; i < n; ++i)
            if (!bin[i]) mask[i] = 0;
        return;
    }
    // An ignored pixel within reach takes the nearer of keep and segment.
    std::unique_ptr<float[]> to_keep(new float[n]), to_seg(new float[n]);
    for (size_t i = 0; i < n; ++i) bin[i] = mask[i] == 1;
    edt::squared_distance_to(bin.data(), h, w, 1, to_keep.get());
    for (size_t i = 0; i < n; ++i) bin[i] = mask[i] >= 2;
    edt::squared_distance_to(bin.data(), h, w, 1, to_seg.get());
    for (size_t i = 0; i < n; ++i) {
        if (mask[i] != 0) continue;
        const bool keep = to_keep[i] <= to_seg[i];
        if (std::sqrt(keep ? to_keep[i] : to_seg[i]) <= offset_px) mask[i] = keep ? 1 : 2;
    }
}

void decode_mask_into(const std::string& path, int64_t index,
                      int dst_h, int dst_w,
                      bool flip,
                      float boundary_offset_frac,
                      uint8_t* dst,
                      int turns_cw = 0,
                      bool segment_and_ignore = false)
{
    int w, h, ch;
    stbi_uc* img = load_stbi_file<stbi_uc>(path, index, "mask", w, h, ch, 1);
    if (!img) throw std::runtime_error(decode_failure(path));

    // Map raw pixels to class codes before resizing: 0=ignore, 1=keep, 2=segment.
    for (size_t i = 0; i < (size_t)w * h; ++i)
        img[i] = spirula::decode_mask_byte(img[i], segment_and_ignore);

    const stbi_uc* src = img;
    std::vector<stbi_uc> turned;
    turn_decoded(src, w, h, 1, turns_cw, turned);
    if (w == dst_w && h == dst_h) {
        std::memcpy(dst, src, (size_t)w * h);
    } else {
        cpu_nearest_resize_u8(src, h, w, dst, dst_h, dst_w);
    }
    stbi_image_free(img);

    // Flip keep <-> ignore while leaving segment untouched.
    if (flip) {
        for (size_t i = 0; i < (size_t)dst_h * dst_w; i++) {
            if (dst[i] == 0) dst[i] = 1;
            else if (dst[i] == 1) dst[i] = 0;
        }
    }

    apply_boundary_offset(dst, dst_h, dst_w, boundary_offset_frac, segment_and_ignore);
}

// cpu_area_resize with colour weighted by the last channel, alpha: compositing
// the result over a colour equals filtering the composite.
template<typename T, int C>
void cpu_area_resize_alpha(const T* src, int sh, int sw, T* dst, int dh, int dw)
{
    const double top = (double)std::numeric_limits<T>::max();
    const double sy = (double)sh / dh, sx = (double)sw / dw;
    for (int y = 0; y < dh; ++y) {
        const double v0 = y * sy, v1 = (y + 1) * sy;
        const int y0 = (int)v0, y1 = std::min(sh, std::max((int)std::ceil(v1), y0 + 1));
        for (int x = 0; x < dw; ++x) {
            const double u0 = x * sx, u1 = (x + 1) * sx;
            const int x0 = (int)u0, x1 = std::min(sw, std::max((int)std::ceil(u1), x0 + 1));
            double acc[C] = {}, wsum = 0.0;
            for (int yy = y0; yy < y1; ++yy) {
                const double wy = std::min((double)yy + 1, v1) - std::max((double)yy, v0);
                for (int xx = x0; xx < x1; ++xx) {
                    const double w = wy * (std::min((double)xx + 1, u1) - std::max((double)xx, u0));
                    const T* p = src + ((size_t)yy * sw + xx) * C;
                    const double wa = w * (double)p[C - 1];
                    for (int c = 0; c < C - 1; ++c) acc[c] += wa * (double)p[c];
                    acc[C - 1] += wa;
                    wsum += w;
                }
            }
            T* q = dst + ((size_t)y * dw + x) * C;
            for (int c = 0; c < C - 1; ++c)
                q[c] = acc[C - 1] > 0.0
                           ? (T)std::min(top, std::round(acc[c] / acc[C - 1])) : (T)0;
            q[C - 1] = (T)std::min(top, std::round(wsum > 0.0 ? acc[C - 1] / wsum : 0.0));
        }
    }
}

// An image of 1-4 channels area-filtered to dh x dw.
template<typename T>
std::vector<T> shrink_native(const T* src, int sh, int sw, int n, int dh, int dw)
{
    std::vector<T> out((size_t)dh * dw * n);
    switch (n) {
        case 1: cpu_area_resize<T, 1>(src, sh, sw, out.data(), dh, dw); break;
        case 2: cpu_area_resize_alpha<T, 2>(src, sh, sw, out.data(), dh, dw); break;
        case 3: cpu_area_resize<T, 3>(src, sh, sw, out.data(), dh, dw); break;
        default: cpu_area_resize_alpha<T, 4>(src, sh, sw, out.data(), dh, dw); break;
    }
    return out;
}

// One message per cache folder, however many images and workers write into it.
void note_cache_dir_once(const std::string& cached, bool written) {
    static std::mutex mu;
    static std::set<std::string> seen;
    const std::string dir = std::filesystem::path(cached).parent_path().string();
    std::lock_guard<std::mutex> lk(mu);
    if (!seen.insert(dir).second) return;
    if (written)
        std::printf("%s\n", format(dmsg::downscale_cache_writing, {dir}).c_str());
    else
        std::fprintf(stderr, "%s %s\n", dmsg::word_warning.get(),
                     format(dmsg::downscale_cache_unwritable, {dir}).c_str());
    std::fflush(written ? stdout : stderr);
}

// `src` area-filtered to cache_w x cache_h, its native shape, and kept as
// `cached`; then loaded from those bytes, so the run that writes a copy trains
// on what later runs read. False when it cannot be encoded.
bool decode_rgb_via_new_cache(const std::string& src, const std::string& cached, int64_t index,
                              const std::string& folder, int cache_w, int cache_h,
                              int expected_h, int expected_w, PixelDType dtype, uint8_t* dst,
                              int turns_cw, const float* over, bool reserve, bool& stored)
{
    const bool sixteen =
        dscache::format_of(src) == dscache::Format::Png && stbi_is_16_bit(src.c_str());
    int w = 0, h = 0, n = 0;
    std::unique_ptr<void, decltype(&stbi_image_free)> px(
        sixteen ? (void*)stbi_load_16(src.c_str(), &w, &h, &n, 0)
                : (void*)stbi_load(src.c_str(), &w, &h, &n, 0), stbi_image_free);
    if (!px) return false;
    // Alpha stays in a PNG copy, so its pixels do not depend on the composite colour.
    const dscache::Format fmt = dscache::copy_format(n, sixteen ? 16 : 8);
    std::vector<uint8_t> bytes;
    if (sixteen) {
        const std::vector<uint16_t> shrunk =
            shrink_native((const uint16_t*)px.get(), h, w, n, cache_h, cache_w);
        px.reset();
        bytes = dscache::encode(fmt, shrunk.data(), cache_w, cache_h, n, 16);
    } else {
        const std::vector<uint8_t> shrunk =
            shrink_native((const uint8_t*)px.get(), h, w, n, cache_h, cache_w);
        px.reset();
        bytes = dscache::encode(fmt, shrunk.data(), cache_w, cache_h, n, 8);
    }
    if (bytes.empty()) return false;
    stored = (!reserve || dscache::has_room(cached, bytes.size())) &&
             dscache::store(cached, bytes, folder);
    note_cache_dir_once(cached, stored);
    decode_stbi_rgb_into(cached, index, &bytes, expected_h, expected_w, dtype, dst, turns_cw, over);
    return true;
}

// An image's alpha as a 0/1 mask at dst_h x dst_w: area-resampled first, so a
// shrunk mask keeps the pixels at least half covered, then gated at 128.
void decode_alpha_mask_into(const std::string& path, int64_t index,
                            int dst_h, int dst_w,
                            uint8_t* dst,
                            int turns_cw = 0)
{
    int w, h, ch;
    std::vector<stbi_uc> alpha;
    if (exr::is_exr(path)) {
        exr::Info info;
        exr::Options opt;
        opt.channels = 4;
        opt.threads = 1;
        std::vector<float> px;
        const std::string err = exr::decode(path, opt, info, px);
        if (!err.empty())
            throw std::runtime_error(decode_failure(path) + " (" + err + ")");
        w = info.width;
        h = info.height;
        alpha.resize((size_t)w * h);
        for (size_t i = 0; i < alpha.size(); ++i)
            alpha[i] = (stbi_uc)std::lround(std::clamp(px[i * 4 + 3], 0.0f, 1.0f) * 255.0f);
    } else if (tiff::is_tiff(path)) {
        tiff::Info info;
        tiff::Options opt;
        opt.channels = 4;
        opt.threads = 1;
        std::vector<uint8_t> px;
        const std::string err = tiff::decode_srgb8(path, opt, info, px);
        if (!err.empty())
            throw std::runtime_error(decode_failure(path) + " (" + err + ")");
        w = info.width;
        h = info.height;
        alpha.resize((size_t)w * h);
        for (size_t i = 0; i < alpha.size(); ++i) alpha[i] = px[i * 4 + 3];
    } else {
        stbi_uc* img = load_stbi_file<stbi_uc>(path, index, "alpha", w, h, ch, 0);
        if (!img) throw std::runtime_error(decode_failure(path));
        if (ch != 2 && ch != 4) {
            // Replaced by an opaque file since the probe.
            stbi_image_free(img);
            std::memset(dst, 1, (size_t)dst_h * dst_w);
            return;
        }
        alpha.resize((size_t)w * h);
        for (size_t i = 0; i < alpha.size(); ++i) alpha[i] = img[i * ch + ch - 1];
        stbi_image_free(img);
    }

    const stbi_uc* src = alpha.data();
    std::vector<stbi_uc> turned, resized;
    turn_decoded(src, w, h, 1, turns_cw, turned);
    if (w != dst_w || h != dst_h) {
        resized.resize((size_t)dst_h * dst_w);
        cpu_resize<stbi_uc, 1>(src, h, w, resized.data(), dst_h, dst_w);
        src = resized.data();
    }
    for (size_t i = 0; i < (size_t)dst_h * dst_w; ++i)
        dst[i] = (uint8_t)(src[i] >= 128);
}

void decode_depth_into(const std::string& path,
                       int dst_h, int dst_w,
                       PixelDType dtype,
                       uint8_t* dst,
                       int turns_cw = 0)
{
    int w, h, ch;
    if (dtype != PixelDType::UINT16)
        throw std::runtime_error("DataManager: only 16-bit depth PNGs are supported in stb_image path");
    stbi_us* img = stbi_load_16(path.c_str(), &w, &h, &ch, 1);
    if (!img) throw std::runtime_error(decode_failure(path));
    const stbi_us* src = img;
    std::vector<stbi_us> turned;
    turn_decoded(src, w, h, 1, turns_cw, turned);
    if (w == dst_w && h == dst_h) {
        std::memcpy(dst, src, (size_t)w * h * sizeof(stbi_us));
    } else {
        cpu_bilinear_resize<stbi_us, 1>(src, h, w, (stbi_us*)dst, dst_h, dst_w);
    }
    stbi_image_free(img);
}

void decode_normal_into(const std::string& path,
                        int dst_h, int dst_w,
                        uint8_t* dst,
                        int turns_cw = 0)
{
    int w, h, ch;
    stbi_uc* img = stbi_load(path.c_str(), &w, &h, &ch, 3);
    if (!img) throw std::runtime_error(decode_failure(path));
    const stbi_uc* src = img;
    std::vector<stbi_uc> turned;
    turn_decoded(src, w, h, 3, turns_cw, turned);
    if (w == dst_w && h == dst_h) {
        std::memcpy(dst, src, (size_t)w * h * 3);
    } else {
        cpu_bilinear_resize<stbi_uc, 3>(src, h, w, dst, dst_h, dst_w);
    }
    stbi_image_free(img);
    turn_normal_vectors(dst, (size_t)dst_h * dst_w, turns_cw);
}

bool probe_image_shape(const std::string& path, int& w, int& h) {
    return !path.empty() && probe_image_size(path.c_str(), &w, &h);
}

// On-disk RGB dtype. EXR is float32 whatever it stores: half carries values
// above 1, and 16-bit normalized would clip every one of them. A TIFF is what
// it stores, any float width as float32 for the same reason.
PixelDType probe_pixel_dtype(const std::string& path,
                             PixelDType fallback = PixelDType::UINT8)
{
    if (path.empty()) return fallback;
    if (exr::is_exr(path)) return PixelDType::FLOAT32;
    if (tiff::is_tiff(path)) {
        tiff::Info info;
        if (!tiff::probe(path, info).empty()) return fallback;
        return info.sample == tiff::Sample::F32 ? PixelDType::FLOAT32
             : info.sample == tiff::Sample::U16 ? PixelDType::UINT16 : PixelDType::UINT8;
    }
    if (stbi_is_16_bit(path.c_str())) return PixelDType::UINT16;
    return PixelDType::UINT8;
}

} // anonymous namespace


// ===========================================================================
// DecodedBatch
// ===========================================================================
void DecodedBatch::post_camera_indices(std::vector<int32_t>& ids) const {
    ids.resize(num);
    for (int j = 0; j < input_num; ++j)
        for (int k = 0; k < K; ++k)
            ids[j * K + k] = post_offsets[j] + k;
}

// The schedule tracks one bit per input. Each rendered face owns a separate map.
unsigned DecodedBatch::face_map_mask(unsigned inputs) const {
    if (K == 1) return inputs;
    unsigned faces = 0;
    for (int j = 0; j < num && j < std::numeric_limits<unsigned>::digits; ++j)
        faces |= ((inputs >> (j / K)) & 1u) << j;
    return faces;
}

void DecodedBatch::build_views() {
    // Start from nothing. A batch is a reused object -- the prefetch pools
    // recycle their slots and the preview keeps one static batch across
    // datasets -- and downstream a non-null view IS the statement that the
    // batch carries that modality. Leaving last time's view standing is how a
    // masked dataset's mask ends up supervising an unmasked one.
    input_intrins_view = input_dist_coeffs_view = input_source_params_view = {};
    input_source_models_view = {};
    face_axes_view = viewmats_view = {};
    intrins_view = dist_coeffs_view = {};
    rgb_view = mask_view = depth_view = normal_view = {};
    // Camera-param views use the POST-split count.
    int64_t B_post = num;
    viewmats_view    = BufferView<3>(viewmats.data(),    4, {B_post, 4, 4});
    intrins_view     = BufferView<2>(intrins.data(),     4, {B_post, 4});
    dist_coeffs_view = BufferView<2>(dist_coeffs.data(), 4, {B_post, kCameraDistortionParams});

    // Per-INPUT intrins / dist_coeffs views (size B_in). Empty when the
    // warp kernel doesn't need them.
    int64_t B_in = input_num;
    if (!input_intrins.empty()) {
        input_intrins_view = BufferView<2>(input_intrins.data(), 4, {B_in, 4});
        input_dist_coeffs_view = BufferView<2>(input_dist_coeffs.data(), 4,
                                               {B_in, kCameraDistortionParams});
        if (!input_source_models.empty()) {
            input_source_models_view = BufferView<1>(input_source_models.data(), 4, {B_in});
            input_source_params_view = BufferView<2>(input_source_params.data(), 4, {B_in, 16});
        }
    }

    if (!face_axes.empty())
        face_axes_view = BufferView<3>(face_axes.data(), 4, {B_post, 3, 3});

    // Image / modality views stay at INPUT shape. The engine warps on the
    // fly when K > 1; when K == 1, input == post by construction.
    int64_t H_in = input_height, W_in = input_width;
    if (B_in > 0 && H_in > 0 && W_in > 0 && !rgb_buffer.empty()) {
        rgb_view = BufferView<4>(rgb_buffer.data(), pixel_dtype_size(rgb_dtype),
                                 {B_in, H_in, W_in, 3});
    }
    if (!mask_buffer.empty()) {
        mask_view = BufferView<4>(mask_buffer.data(), 1,
                                  {B_in, (int64_t)mask_height, (int64_t)mask_width, 1});
    }
    if (!depth_buffer.empty()) {
        depth_view = BufferView<4>(depth_buffer.data(), pixel_dtype_size(depth_dtype),
                                   {B_in, (int64_t)depth_height, (int64_t)depth_width, 1});
    }
    if (!normal_buffer.empty()) {
        normal_view = BufferView<4>(normal_buffer.data(), pixel_dtype_size(normal_dtype),
                                    {B_in, (int64_t)normal_height, (int64_t)normal_width, 3});
    }
}


// ===========================================================================
// DataManagerImpl — PIMPL
// ===========================================================================
class DataManagerImpl {
public:

    DataManagerImpl(
        DataManagerConfig config,
        std::vector<int32_t>     camera_models,       // per-camera enum int
        std::vector<int32_t>     camera_distortions,  // per-camera tier int
        std::vector<std::string> image_filenames,
        std::vector<std::string> mask_filenames,
        std::vector<std::string> depth_filenames,
        std::vector<std::string> normal_filenames,
        std::vector<int32_t>     widths,
        std::vector<int32_t>     heights,
        std::vector<int32_t>     K_per_camera,
        std::vector<int32_t>     post_offsets,
        std::vector<float>       viewmats,        // post-split
        std::vector<float>       intrins,         // post-split
        std::vector<float>       dist_coeffs,     // post-split
        std::vector<int32_t>     post_widths,     // post-split
        std::vector<int32_t>     post_heights,
        std::vector<float>       face_axes,
        std::vector<float>       input_intrins,   // per-input
        std::vector<float>       input_dist_coeffs,
        std::vector<int32_t>     redistort_models,
        std::vector<float>       redistort_params, // per-input
        std::vector<int32_t>     train_indices,
        std::vector<int32_t>     val_indices);

    ~DataManagerImpl();

    const TrainStep&    next_train_step();
    const DecodedBatch& next_train_batch();
    void                fetch_one(int32_t index, DecodedBatch& out);
    void                prefetch_one(int32_t index);
    void                stop_prefetch();

    std::string data_error() const;
    void        resolve_data_error(bool retry);

    std::vector<int32_t> take_empty_masks();

    int64_t num_train()    const { return (int64_t)_train_indices.size(); }
    CacheMode cache_mode() const { return _cfg.cache_mode; }
    void set_view_stats(std::vector<float> cam_sum, std::vector<uint32_t> cam_cnt);

    int last_train_divisor() const { return _last_train_divisor.load(); }
    int planned_camera_steps() const { return int(_plan.size()); }

    int max_face_passes() const {
        int n = 1;
        for (const auto& g : _train_groups) n = std::max(n, (int)g.passes.size());
        for (const auto& g : _val_groups)   n = std::max(n, (int)g.passes.size());
        return n;
    }

    // Largest INPUT-image batch size (pre-split) for a single training step.
    // The engine's split_batch dispatcher carves a sub-batch per INPUT image
    // (the K post-split cameras of one input stay together in one sub-batch,
    // see _engine_train_step_split_warped), so this is what determines
    // whether split_batch is a no-op (==1) vs. whether sub-batching matters
    // (>1). Used by engine_train_step_managed to resolve split_batch vs FPBO
    // when the user enables both.
    int64_t max_input_batch_size() const {
        if (_train_indices.empty()) return 0;
        int64_t bs = (int64_t)std::max(1, _cfg.train_batch_size);
        return std::min(bs, (int64_t)_train_indices.size());
    }

    bool has_masks()   const {
        return (_cfg.load_masks && !_mask_filenames.empty()) || _has_synth_masks;
    }
    bool has_depths()  const { return !_depth_filenames.empty()  && _cfg.load_depths; }
    bool has_normals() const { return !_normal_filenames.empty() && _cfg.load_normals; }

private:

    // ---- Shared input data ------------------------------------------------
    DataManagerConfig         _cfg;
    // Per-camera model enum value. Length matches the dataset N. Groups are
    // partitioned by this so a mixed pinhole + fisheye dataset just yields
    // two extra groups; batches stay homogeneous.
    std::vector<int32_t>      _camera_models;
    std::vector<int32_t>      _camera_distortions;
    std::vector<int32_t>      _redistort_models;
    std::vector<float>        _redistort_params;
    // Per-input K and post-split offset. Length N. K[i] is the split factor
    // for input camera i; post_offsets[i] is the starting index in the
    // POST-split arrays (_viewmats / _intrins / _dist_coeffs / _face_axes).
    std::vector<int32_t>      _K_per_camera;
    std::vector<int32_t>      _post_offsets;
    int64_t                   _n_post = 0;     // total post-split cameras
    std::vector<float>        _view_sum;       // [n_post], under _sampling_mu
    std::vector<uint32_t>     _view_cnt;       // [n_post]
    std::vector<std::string>  _image_filenames;
    std::vector<std::string>  _mask_filenames;
    // Per-image synthetic-mask flag: load_masks is on and no real mask file
    // is supplied. The decode paths treat these slots as an all-white mask,
    // which the warp kernel projects into a post-split FOV mask.
    std::vector<uint8_t>      _synth_white_mask;
    bool                      _has_synth_masks = false;
    bool                      _has_alpha_masks = false;
    std::vector<std::string>  _depth_filenames;
    std::vector<std::string>  _normal_filenames;
    std::vector<int32_t>      _widths, _heights;
    std::vector<float>        _viewmats;     // [N_post,4,4] flat
    std::vector<float>        _intrins;      // [N_post,4]
    std::vector<float>        _dist_coeffs;  // [N_post,8]
    std::vector<int32_t>      _post_widths;  // [N_post]; empty = input sizes
    std::vector<int32_t>      _post_heights;
    std::vector<float>        _face_axes;    // [N_post,3,3]; empty = identity
    // Per-INPUT intrins / dist_coeffs (length N each).  Empty when no
    // fisheye-warp camera is present.
    std::vector<float>        _input_intrins;
    std::vector<float>        _input_dist_coeffs;
    std::vector<int32_t>      _train_indices;

    // Per-image detected RGB / depth / normal dtypes. Cached at construction
    // so the disk path doesn't re-probe headers on every fetch.
    std::vector<PixelDType>   _rgb_dtype;
    // Each image file's native size when its colour can be copied to
    // <image_dir>_<f>/, else 0; `_copies_closed` once a copy could not be
    // written, so the run stops encoding them.
    std::vector<int32_t>      _source_w, _source_h;
    mutable std::atomic<bool> _copies_closed{false};
    std::vector<PixelDType>   _depth_dtype;
    std::vector<PixelDType>   _normal_dtype;

    // Per-image on-disk modality shape (W, H). 0 when the image has no
    // file for that modality, or the modality is disabled. Probed in
    // probe_dtypes() via stb_image's header-only reader; cost is ~one
    // small open() per file.
    //
    // Uniformity is enforced PER-GROUP (see build_index_groups) rather than
    // dataset-wide: a single dataset may legitimately mix image resolutions,
    // and as long as a group is internally uniform the batch buffers work.
    std::vector<int32_t> _mask_h_per,   _mask_w_per;
    std::vector<int32_t> _depth_h_per,  _depth_w_per;
    std::vector<int32_t> _normal_h_per, _normal_w_per;

    // Quarter turns image `i` is loaded with (DataManagerConfig).
    int turns_of(int64_t i) const {
        return i >= 0 && (size_t)i < _cfg.exif_quarter_turns.size()
                   ? (int)_cfg.exif_quarter_turns[(size_t)i] : 0;
    }

    // ---- CPU mode preloaded buffers --------------------------------------
    //
    // Per-image, the decoded payload. Empty for images that don't have the
    // modality on disk. For DISK mode these stay empty.
    std::vector<std::vector<uint8_t>> _rgb_cache;
    // The same rows area-filtered per progressive divisor, built at preload so
    // the step does not pay for the filter; a stage's rows go once it is passed.
    std::map<int, std::vector<std::vector<uint8_t>>> _rgb_cache_scaled;
    std::vector<std::vector<uint8_t>> _mask_cache;
    std::vector<std::vector<uint8_t>> _depth_cache;
    std::vector<std::vector<uint8_t>> _normal_cache;

    // ---- Batch sampling state --------------------------------------------
    std::mutex                _sampling_mu;
    std::mt19937_64           _rng;
    std::vector<IndexGroup>   _train_groups;
    std::vector<IndexGroup>   _val_groups;

    // Deterministic per-epoch training schedule. Every training image appears
    // exactly once per pass over `_train_schedule`; when the cursor reaches the
    // end the schedule is rebuilt (reshuffled) for the next epoch. Built by
    // build_train_schedule_locked() under _sampling_mu.
    std::vector<StepSpec>     _train_schedule;
    std::vector<PlannedStep>  _plan;
    size_t                    _train_sched_cursor = 0;
    int64_t                   _issued = 0;   // steps handed out since first_step
    std::atomic<int>          _last_train_divisor{1};

    // ---- CPU mode: one step filled ahead --------------------------------
    // _cpu_filler fills slot _cpu_front ^ 1 while the caller trains on slot
    // _cpu_front. Specs are drawn on the caller's thread while the filler idles.
    TrainStep                 _cpu_steps[2];
    int                       _cpu_front   = 0;
    StepSpec                  _cpu_spec;
    bool                      _cpu_pending = false;   // the back slot holds the next step
    bool                      _cpu_busy    = false;   // ... and it is still being filled
    bool                      _cpu_quit    = false;
    std::exception_ptr        _cpu_error;
    std::mutex                _cpu_mu;
    std::condition_variable   _cpu_cv;
    std::thread               _cpu_filler;

    // ---- DISK mode: prefetch pipeline ------------------------------------
    struct DiskStep : TrainStep { bool ready = false; };
    using StepQueue = BoundedQueue<std::shared_ptr<DiskStep>>;
    struct DecodeJob {
        int64_t              batch_id   = 0;
        int32_t              slot       = 0;   // row inside batch buffer
        int32_t              ds_index   = 0;   // dataset-global image index
        std::shared_ptr<DecodedBatch>     batch;
        std::shared_ptr<std::atomic<int>> remaining;  // decrement on done
        // The last completing job publishes the step.
        std::shared_ptr<DiskStep> step;
    };

    bool _disk_started = false;

    // prefetch_one: the image decoded ahead on a thread of its own, which the
    // next fetch_one of that index takes instead of decoding it again.
    std::thread        _ahead;
    int32_t            _ahead_index = -1;
    DecodedBatch       _ahead_batch;
    std::exception_ptr _ahead_error;
    void               fetch_now(int32_t index, DecodedBatch& out);

    std::unique_ptr<BoundedQueue<DecodeJob>> _q_rgb;
    std::unique_ptr<BoundedQueue<DecodeJob>> _q_mask;
    std::unique_ptr<BoundedQueue<DecodeJob>> _q_depth;
    std::unique_ptr<BoundedQueue<DecodeJob>> _q_normal;
    std::unique_ptr<StepQueue> _q_ready_train;

    std::vector<std::thread> _workers;
    std::thread              _scheduler;
    std::atomic<bool>        _stop{false};
    std::atomic<int64_t>     _next_batch_id{0};

    // A decode that threw. The worker parks here rather than letting the
    // exception escape its thread (which is std::terminate), so a dataset
    // moved mid-run pauses the pipeline instead of killing the process.
    std::mutex               _fault_mu;
    std::condition_variable  _fault_cv;
    std::string              _fault_msg;
    bool                     _fault_parked  = false;
    bool                     _fault_give_up = false;

    // Per image: kEmptyUntracked unless it trains, then whether its decoded
    // mask was found to keep no pixel and whether take_empty_masks gave it out.
    enum : uint8_t { kEmptyNo, kEmptyFound, kEmptyTaken, kEmptyUntracked };
    mutable std::mutex           _empty_mask_mu;
    mutable std::vector<uint8_t> _empty_mask;

    std::shared_ptr<TrainStep> _last_train_step_held;

    // Decrement the shared counter and publish the step when all jobs are done.
    void publish_if_done(DecodeJob& job);

    // The colour image i's alpha is composited onto at decode, or null.
    const float* composite_of(int64_t i) const {
        return (size_t)i < _cfg.composite_alpha.size() && _cfg.composite_alpha[(size_t)i]
                   ? _cfg.composite_color.data() : nullptr;
    }
    bool alpha_mask(int64_t i) const {
        return _has_alpha_masks && _cfg.alpha_masks[(size_t)i];
    }
    bool mask_present(int64_t i) const {
        return !_mask_filenames[(size_t)i].empty() || alpha_mask(i) ||
               (!_synth_white_mask.empty() && _synth_white_mask[(size_t)i]);
    }
    // Image i's mask at dst_h x dst_w, from whichever of mask_present's
    // sources it has.
    void decode_mask_of(int64_t i, int dst_h, int dst_w, uint8_t* dst) const;
    void decode_mask_classes(int64_t i, int dst_h, int dst_w, uint8_t* dst) const;
    // Image i's colour at dst_h x dst_w, through the downscale cache when the
    // run has one.
    void decode_rgb_of(int64_t i, int dst_h, int dst_w, PixelDType dt, uint8_t* dst,
                       int decode_threads) const;
    // From the coarsest <image_dir>_<f>/ copy that still covers dst, written
    // when absent. False when none applies or none could be read.
    bool decode_rgb_via_copy(int64_t i, int dst_h, int dst_w, PixelDType dt, uint8_t* dst,
                             int decode_threads) const;

    // ---- Setup helpers ---------------------------------------------------
    void probe_dtypes();
    // A mask file shaped unlike its image is stretched onto it, which is only
    // right if it was drawn for a resized copy.
    void warn_mask_aspect() const;
    // Build (W,H)-keyed groups, enforcing per-modality uniformity WITHIN
    // each group (allowing 1x1 broadcast for mask). Throws on intra-group
    // shape mismatch. Inter-group differences are fine.
    std::vector<IndexGroup> build_index_groups_member(
        const std::vector<int32_t>& flat_indices) const;
    void preload_cpu_cache();
    // Without `zero_pixels` the pixel buffers keep their old bytes, for a
    // caller that overwrites every row (fill_batch_from_cache).
    void allocate_batch(DecodedBatch& b,
                        const IndexGroup& g,
                        const std::vector<int32_t>& ds_indices,
                        int divisor = 1,
                        bool zero_pixels = true);
    // Scale a filled batch's sizes and cameras down by `divisor`.
    void scale_batch(DecodedBatch& b, const IndexGroup& g, int divisor) const;
    void fill_camera_params(DecodedBatch& b);

    void fill_batch_from_cache(DecodedBatch& b);

    // ---- Deterministic epoch schedule (training) -------------------------
    // Rebuild _train_schedule for a fresh epoch: shuffle each group, emit full
    // B-image chunks as single-sub-batch steps, and pack sub-B remainders
    // (non-warp groups only) across resolutions into <=B-image steps. Caller
    // must hold _sampling_mu.
    void build_train_schedule_locked();
    void plan_train_steps();
    std::vector<float> view_weights_locked() const;
    // Return the next scheduled step, rebuilding the schedule at epoch
    // boundaries. Thread-safe (locks _sampling_mu).
    StepSpec next_train_step_spec();
    // CPU-mode: hand out the filled step and start filling the one after it.
    const TrainStep& next_step_cpu();
    void post_cpu_step_locked();
    void cpu_fill_loop();
    void fill_cpu_step(TrainStep& st, const StepSpec& spec);

    // Disk-mode helpers.
    void start_disk_pipeline();
    void stop_disk_pipeline();
    void scheduler_loop();
    void worker_loop_rgb();
    void worker_loop_mask();
    void worker_loop_depth();
    void worker_loop_normal();
    // Run `decode`, parking the thread on a throw until the front end answers
    // resolve_data_error(). False means abandon the job and exit the worker.
    bool decode_or_park(const std::function<void()>& decode);
    // decode_or_park, with bad_alloc restated as something a reader can act on.
    bool stage_or_park(const std::function<void()>& stage);
    // Disk-mode: allocate + enqueue decode jobs for a whole training step
    // (one or more sub-batches), publishing the TrainStep when all decode.
    void enqueue_step(const StepSpec& spec);
};


// ===========================================================================
// Construction
// ===========================================================================
DataManagerImpl::DataManagerImpl(
    DataManagerConfig          config,
    std::vector<int32_t>       camera_models,
    std::vector<int32_t>       camera_distortions,
    std::vector<std::string>   image_filenames,
    std::vector<std::string>   mask_filenames,
    std::vector<std::string>   depth_filenames,
    std::vector<std::string>   normal_filenames,
    std::vector<int32_t>       widths,
    std::vector<int32_t>       heights,
    std::vector<int32_t>       K_per_camera,
    std::vector<int32_t>       post_offsets,
    std::vector<float>         viewmats,
    std::vector<float>         intrins,
    std::vector<float>         dist_coeffs,
    std::vector<int32_t>       post_widths,
    std::vector<int32_t>       post_heights,
    std::vector<float>         face_axes,
    std::vector<float>         input_intrins,
    std::vector<float>         input_dist_coeffs,
    std::vector<int32_t>       redistort_models,
    std::vector<float>         redistort_params,
    std::vector<int32_t>       train_indices,
    std::vector<int32_t>       val_indices)
    : _cfg(config),
      _camera_models(std::move(camera_models)),
      _camera_distortions(std::move(camera_distortions)),
      _redistort_models(std::move(redistort_models)),
      _redistort_params(std::move(redistort_params)),
      _K_per_camera(std::move(K_per_camera)),
      _post_offsets(std::move(post_offsets)),
      _image_filenames(std::move(image_filenames)),
      _mask_filenames(std::move(mask_filenames)),
      _depth_filenames(std::move(depth_filenames)),
      _normal_filenames(std::move(normal_filenames)),
      _widths(std::move(widths)), _heights(std::move(heights)),
      _viewmats(std::move(viewmats)),
      _intrins(std::move(intrins)),
      _dist_coeffs(std::move(dist_coeffs)),
      _post_widths(std::move(post_widths)),
      _post_heights(std::move(post_heights)),
      _face_axes(std::move(face_axes)),
      _input_intrins(std::move(input_intrins)),
      _input_dist_coeffs(std::move(input_dist_coeffs)),
      _train_indices(std::move(train_indices))
{
    int64_t N = (int64_t)_image_filenames.size();
    _empty_mask.assign((size_t)N, kEmptyUntracked);
    for (int32_t i : _train_indices)
        if (i >= 0 && i < N) _empty_mask[(size_t)i] = kEmptyNo;
    if ((int64_t)_camera_models.size() != N)
        throw std::runtime_error("DataManager: camera_models length mismatch");
    // Default K + offsets if caller passed empty vectors (legacy no-warp use).
    if (_K_per_camera.empty()) {
        _K_per_camera.assign((size_t)N, 1);
    }
    if (_post_offsets.empty()) {
        _post_offsets.assign((size_t)N, 0);
        for (int64_t i = 0; i < N; ++i) _post_offsets[i] = (int32_t)i;
    }
    if ((int64_t)_K_per_camera.size() != N ||
        (int64_t)_post_offsets.size() != N)
        throw std::runtime_error("DataManager: K_per_camera / post_offsets length mismatch");
    int64_t n_post = 0;
    for (int64_t i = 0; i < N; ++i) {
        if (_K_per_camera[i] <= 0)
            throw std::runtime_error("DataManager: K_per_camera must be >= 1");
        if (_post_offsets[i] != (int32_t)n_post)
            throw std::runtime_error("DataManager: post_offsets must be exclusive prefix-sum of K");
        n_post += _K_per_camera[i];
    }
    _n_post = n_post;
    if ((int64_t)_widths.size()  != N ||
        (int64_t)_heights.size() != N ||
        (int64_t)_viewmats.size()    != n_post * 16 ||
        (int64_t)_intrins.size()     != n_post * 4 ||
        (int64_t)_dist_coeffs.size() != n_post * kCameraDistortionParams) {
        throw std::runtime_error(
            "DataManager: per-camera array length mismatch (expected widths/heights "
            "of length N and viewmats/intrins/dist_coeffs of length N_post = sum(K))");
    }
    if (!_input_intrins.empty() &&
        ((int64_t)_input_intrins.size() != N * 4 ||
         (int64_t)_input_dist_coeffs.size() != N * kCameraDistortionParams)) {
        throw std::runtime_error(
            "DataManager: input_intrins / input_dist_coeffs length mismatch "
            "(expected length 4*N / 8*N respectively, or both empty)");
    }
    if (!_post_widths.empty() &&
        ((int64_t)_post_widths.size() != n_post ||
         (int64_t)_post_heights.size() != n_post ||
         (int64_t)_face_axes.size() != n_post * 9))
        throw std::runtime_error(
            "DataManager: post_widths / post_heights / face_axes length "
            "mismatch (expected N_post, N_post and 9*N_post, or all empty)");
    for (int64_t i = 0; i < N; ++i)
        if (_K_per_camera[i] > 1 && _post_widths.empty())
            throw std::runtime_error(
                "DataManager: a split camera needs post_widths / post_heights / face_axes");
    if (!_mask_filenames.empty()   && (int64_t)_mask_filenames.size()   != N)
        throw std::runtime_error("DataManager: mask_filenames length mismatch");

    // Synthesize a full-white mask for every image without a real mask
    // file when load_masks is enabled. Two reasons:
    //   1) warp_to_pinhole on fisheye/equisolid needs an in-FOV mask so
    //      the unseen cubemap-face regions outside the lens get masked
    //      out (warp_mask_wide projects the all-ones input -> FOV mask).
    //   2) Once (1) flips on load_masks for the run, EVERY group has a
    //      mask buffer allocated. Pinhole images in a mixed dataset
    //      that don't have a real mask file would otherwise get the
    //      default all-zero slot -- every pixel marked invalid, the
    //      per-pixel loss kernels skip them, and they're effectively
    //      never trained on (also why their thumbnail rendered as a
    //      solid gray panel). Synthesizing all-ones for them makes the
    //      "no mask file" case equivalent to "every pixel valid", which
    //      is the conventional NeRF/3DGS interpretation.
    // The equirectangular warp kernel projects an all-ones input to
    // all-ones too (it covers the full sphere), so this is also
    // correct for equirect inputs.
    if (!_cfg.alpha_masks.empty() && (int64_t)_cfg.alpha_masks.size() != N)
        throw std::runtime_error("DataManager: alpha_masks length mismatch");
    _synth_white_mask.assign((size_t)N, 0);
    if (_cfg.load_masks) {
        for (int64_t i = 0; i < N; ++i) {
            const bool alpha = !_cfg.alpha_masks.empty() && _cfg.alpha_masks[i];
            bool has_real = (!_mask_filenames.empty() &&
                             !_mask_filenames[i].empty()) || alpha;
            _has_alpha_masks = _has_alpha_masks || alpha;
            if (!has_real) {
                _synth_white_mask[i] = 1;
                _has_synth_masks = true;
            }
        }
        // Ensure _mask_filenames is sized to N so per-image lookups below
        // are valid (entries for synthesized slots stay empty strings,
        // which the probe / decode paths special-case).
        if ((_has_synth_masks || _has_alpha_masks) && _mask_filenames.empty()) {
            _mask_filenames.assign((size_t)N, std::string());
        }
    }

    if (!_depth_filenames.empty()  && (int64_t)_depth_filenames.size()  != N)
        throw std::runtime_error("DataManager: depth_filenames length mismatch");
    if (!_normal_filenames.empty() && (int64_t)_normal_filenames.size() != N)
        throw std::runtime_error("DataManager: normal_filenames length mismatch");

    uint64_t seed = _cfg.seed != 0 ? _cfg.seed
        : (uint64_t)std::chrono::steady_clock::now().time_since_epoch().count();
    _rng.seed(seed);

    probe_dtypes();

    _train_groups = build_index_groups_member(_train_indices);
    _val_groups   = build_index_groups_member(val_indices);
    for (auto& g : _train_groups)
        std::shuffle(g.indices.begin(), g.indices.end(), _rng);

    // Build the first epoch's deterministic training schedule (once-per-epoch
    // traversal + cross-group remainder packing). The DISK scheduler thread
    // started below draws from it, so build before spinning threads up.
    {
        std::lock_guard<std::mutex> lk(_sampling_mu);
        build_train_schedule_locked();
        if (!_cfg.deficit_sampling && !_cfg.fetch_only && _cfg.planned_steps > 0)
            plan_train_steps();
    }

    if (_cfg.fetch_only) return;
    if (_cfg.cache_mode == CacheMode::CPU) {
        preload_cpu_cache();
    } else {
        start_disk_pipeline();
    }
}

DataManagerImpl::~DataManagerImpl() {
    if (_ahead.joinable()) _ahead.join();
    if (_cpu_filler.joinable()) {
        {
            std::lock_guard<std::mutex> lk(_cpu_mu);
            _cpu_quit = true;
        }
        _cpu_cv.notify_all();
        _cpu_filler.join();
    }
    stop_prefetch();
}

void DataManagerImpl::stop_prefetch() {
    if (!_disk_started) return;
    stop_disk_pipeline();
    _disk_started = false;
}


// ---- Probe per-file dtypes (cheap; only reads PNG headers) -----------------
void DataManagerImpl::probe_dtypes() {
    int64_t N = (int64_t)_image_filenames.size();
    _rgb_dtype.assign((size_t)N, PixelDType::UINT8);
    for (int64_t i = 0; i < N; ++i) {
        _rgb_dtype[i] = probe_pixel_dtype(_image_filenames[i], PixelDType::UINT8);
    }
    _source_w.assign((size_t)N, 0);
    _source_h.assign((size_t)N, 0);
    for (int64_t i = 0; _cfg.cache_downscaled_images && i < N; ++i) {
        const std::string& src = _image_filenames[i];
        int w = 0, h = 0;
        if (_rgb_dtype[i] == PixelDType::FLOAT32 ||
            dscache::format_of(src) == dscache::Format::None || !probe_image_shape(src, w, h))
            continue;
        _source_w[i] = w;
        _source_h[i] = h;
    }
    if (has_depths()) {
        _depth_dtype.assign((size_t)N, PixelDType::UINT16);
        // depth assumed 16-bit grayscale PNG everywhere — we don't auto-detect
        // float because stb_image doesn't carry float PNG anyway.
    }
    if (has_normals()) {
        _normal_dtype.assign((size_t)N, PixelDType::UINT8);
    }

    // Probe per-image on-disk modality shape. Uniformity is enforced later
    // in build_index_groups_member, per-group rather than dataset-wide --
    // mixed-resolution datasets are OK as long as each (W,H) group is
    // internally consistent.
    auto probe_per_image = [&](const std::vector<std::string>& fns,
                               const char* name,
                               std::vector<int32_t>& out_h,
                               std::vector<int32_t>& out_w) {
        if (fns.empty()) return;
        out_h.assign((size_t)N, 0);
        out_w.assign((size_t)N, 0);
        for (int64_t i = 0; i < N; ++i) {
            if (fns[i].empty()) continue;
            int wi, hi;
            if (!probe_image_shape(fns[i], wi, hi))
                throw std::runtime_error(std::string("DataManager: failed to probe ")
                    + name + " '" + fns[i] + "'");
            // The shape these are decoded AT, which a turn transposes.
            spirula::oriented_size(turns_of(i), wi, hi);
            out_h[i] = (int32_t)hi;
            out_w[i] = (int32_t)wi;
        }
    };
    if (has_masks())   probe_per_image(_mask_filenames,   "mask",   _mask_h_per,   _mask_w_per);
    // Synthesized white masks: match the per-input image shape exactly.
    // The wide-warp mask kernel projects post-split pixels into the input
    // (fisheye/equisolid) image with the original intrins, then does an
    // (xs >= 0 && xs < W && ys >= 0 && ys < H) bounds check against the
    // input mask shape -- so a 1x1 broadcast would fail for every pixel
    // except (uv ~= 0,0) (i.e. the single center pixel of the front
    // face). We therefore allocate a full-size all-ones mask at the
    // input image's (H, W) so the projection's bounds check uses the
    // real lens FOV (valid -> in-bounds -> 1, otherwise 0).
    if (_has_synth_masks) {
        if (_mask_h_per.empty()) _mask_h_per.assign((size_t)N, 0);
        if (_mask_w_per.empty()) _mask_w_per.assign((size_t)N, 0);
        for (int64_t i = 0; i < N; ++i) {
            if (_synth_white_mask[(size_t)i]) {
                _mask_h_per[(size_t)i] = _heights[(size_t)i];
                _mask_w_per[(size_t)i] = _widths[(size_t)i];
            }
        }
    }
    if (has_masks()) warn_mask_aspect();
    // An alpha mask is made at the size the image trains at, or at its mask
    // file's when that is larger, so the AND loses neither.
    if (_has_alpha_masks) {
        for (int64_t i = 0; i < N; ++i) {
            if (!alpha_mask(i)) continue;
            const int64_t file_area = (int64_t)_mask_h_per[(size_t)i] * _mask_w_per[(size_t)i];
            if (file_area >= (int64_t)_heights[(size_t)i] * _widths[(size_t)i]) continue;
            _mask_h_per[(size_t)i] = _heights[(size_t)i];
            _mask_w_per[(size_t)i] = _widths[(size_t)i];
        }
    }
    if (has_depths())  probe_per_image(_depth_filenames,  "depth",  _depth_h_per,  _depth_w_per);
    if (has_normals()) probe_per_image(_normal_filenames, "normal", _normal_h_per, _normal_w_per);
}

void DataManagerImpl::warn_mask_aspect() const {
    static std::mutex mu;
    static std::set<std::array<int32_t, 4>> seen;
    for (size_t i = 0; i < _mask_filenames.size(); ++i) {
        if (_mask_filenames[i].empty()) continue;
        const int32_t mw = _mask_w_per[i], mh = _mask_h_per[i];
        const int32_t w = _widths[i], h = _heights[i];
        if (mw <= 1 || mh <= 1 || w <= 0 || h <= 0) continue;
        // Allow one pixel of rounding in the coarser grid.
        if (std::fabs((double)mw * h - (double)mh * w) <= std::max({w, h, mw, mh})) continue;
        std::lock_guard<std::mutex> lk(mu);
        if (!seen.insert({mw, mh, w, h}).second) continue;
        std::fprintf(stderr, "%s %s\n", dmsg::word_warning.get(),
                     format(dmsg::mask_image_aspect,
                            {_mask_filenames[i], std::to_string(mw) + "x" + std::to_string(mh),
                             std::to_string(w) + "x" + std::to_string(h)}).c_str());
        std::fflush(stderr);
    }
}

void DataManagerImpl::decode_rgb_of(int64_t i, int dst_h, int dst_w, PixelDType dt,
                                    uint8_t* dst, int decode_threads) const {
    if (decode_rgb_via_copy(i, dst_h, dst_w, dt, dst, decode_threads)) return;
    decode_rgb_into(_image_filenames[(size_t)i], i, dst_h, dst_w, dt, dst, turns_of(i),
                    decode_threads, composite_of(i));
}

bool DataManagerImpl::decode_rgb_via_copy(int64_t i, int dst_h, int dst_w, PixelDType dt,
                                          uint8_t* dst, int decode_threads) const {
    const int sw = _source_w.empty() ? 0 : _source_w[(size_t)i];
    const int sh = _source_h.empty() ? 0 : _source_h[(size_t)i];
    if (sw <= 0 || sh <= 0 || dt == PixelDType::FLOAT32) return false;
    const std::string& src = _image_filenames[(size_t)i];
    const bool turned = (turns_of(i) & 1) != 0;
    const int need_w = turned ? dst_h : dst_w, need_h = turned ? dst_w : dst_h;
    // Factor d is the divisor's own size; each factor after it halves that.
    const int d = _cfg.downscale_cache_divisor >= 2 ? _cfg.downscale_cache_divisor : 0;
    const int base_w = d ? dscache::scaled_side(sw, d, _cfg.downscale_rounding_mode) : sw;
    const int base_h = d ? dscache::scaled_side(sh, d, _cfg.downscale_rounding_mode) : sh;
    const auto side = [d](int base, int f) { return progressive::scaled_extent(base, d ? f / d : f); };
    std::vector<int> factors;
    for (int f = d ? d : 2; f <= (1 << 20) && side(base_w, f) >= need_w && side(base_h, f) >= need_h;
         f *= 2)
        factors.push_back(f);
    for (auto f = factors.rbegin(); f != factors.rend(); ++f) {
        std::string folder;
        const std::string cached = dscache::path_for(src, _cfg.image_dir, *f, &folder);
        if (cached.empty()) return false;
        std::error_code ec;
        bool fits = dscache::usable(cached, src, *f);
        bool absent = false;
        if (!fits) {
            absent = !std::filesystem::exists(cached, ec);
            // Absent at the first look, here now: another load stored it, whole.
            if (!absent) fits = dscache::usable(cached, src, *f);
        }
        if (fits) {
            try {
                decode_rgb_into(cached, i, dst_h, dst_w, dt, dst, turns_of(i), decode_threads,
                                composite_of(i));
                return true;
            } catch (const std::exception&) {
                return false;   // a damaged copy: the original
            }
        }
        if (!absent) continue;   // a file that is not a copy of this one stays untouched
        if (_copies_closed.load()) return false;
        bool stored = false;
        try {
            if (!decode_rgb_via_new_cache(src, cached, i, folder, side(base_w, *f), side(base_h, *f),
                                          dst_h, dst_w, dt, dst, turns_of(i), composite_of(i),
                                          _cfg.cache_disk_reserve, stored))
                return false;
        } catch (const std::exception&) {
            return false;   // a cache failure must not stop a load
        }
        if (!stored) _copies_closed.store(true);
        return true;
    }
    return false;
}

void DataManagerImpl::decode_mask_of(int64_t i, int dst_h, int dst_w,
                                     uint8_t* dst) const {
    decode_mask_classes(i, dst_h, dst_w, dst);
    const size_t n = (size_t)dst_h * dst_w;
    if (_cfg.segment_masks && !_cfg.segment_and_ignore_masks)
        for (size_t k = 0; k < n; ++k) dst[k] = dst[k] ? 1 : 2;
    if (_cfg.segment_rgb)
        for (size_t k = 0; k < n; ++k) dst[k] |= (uint8_t)(dst[k] >> 1);
    // Class 0 everywhere: no loss term reads the image.
    if (n > 0 && std::find_if(dst, dst + n, [](uint8_t v) { return v != 0; }) == dst + n) {
        std::lock_guard<std::mutex> lk(_empty_mask_mu);
        if (_empty_mask[(size_t)i] == kEmptyNo) _empty_mask[(size_t)i] = kEmptyFound;
    }
}

std::vector<int32_t> DataManagerImpl::take_empty_masks() {
    std::vector<int32_t> out;
    std::lock_guard<std::mutex> lk(_empty_mask_mu);
    for (size_t i = 0; i < _empty_mask.size(); ++i)
        if (_empty_mask[i] == kEmptyFound) {
            _empty_mask[i] = kEmptyTaken;
            out.push_back((int32_t)i);
        }
    return out;
}

void DataManagerImpl::decode_mask_classes(int64_t i, int dst_h, int dst_w,
                                          uint8_t* dst) const {
    const std::string& file = _mask_filenames[(size_t)i];
    const int turns = turns_of(i);
    const bool seg_ign = _cfg.segment_and_ignore_masks;
    if (!alpha_mask(i)) {
        if (file.empty()) std::memset(dst, 1, (size_t)dst_h * dst_w);
        else decode_mask_into(file, i, dst_h, dst_w, _cfg.flip_mask,
                              _cfg.mask_boundary_offset, dst, turns, seg_ign);
        return;
    }
    decode_alpha_mask_into(_image_filenames[(size_t)i], i, dst_h, dst_w, dst, turns);
    if (!file.empty()) {
        std::vector<uint8_t> other((size_t)dst_h * dst_w);
        decode_mask_into(file, i, dst_h, dst_w, _cfg.flip_mask, 0.0f, other.data(), turns, seg_ign);
        if (seg_ign) {
            for (size_t k = 0; k < other.size(); ++k)
                dst[k] = other[k] == 0 ? 0 : ((dst[k] == 0 || other[k] == 2) ? 2 : 1);
        } else {
            for (size_t k = 0; k < other.size(); ++k) dst[k] &= other[k];
        }
    } else if (seg_ign) {
        for (size_t k = 0; k < (size_t)dst_h * dst_w; ++k) dst[k] = dst[k] ? 1 : 2;
    }
    apply_boundary_offset(dst, dst_h, dst_w, _cfg.mask_boundary_offset, seg_ign);
}



// Build per-image-shape groups (homogeneous (RGB W, H)) and pick each
// group's modality shape as the LARGEST (by area) on-disk shape across
// the group's images. Smaller modality files are upsampled at decode time
// (nearest for mask, bilinear for depth/normal). Prints a single warning
// per modality the first time a group requires upsampling.
std::vector<IndexGroup> DataManagerImpl::build_index_groups_member(
    const std::vector<int32_t>& flat_indices) const
{
    // Group key: (W, H, model, tier, redistort, K, out_W, out_H, size run).
    // std::map handles tuple keys natively, and group build happens once at
    // construction, so we don't need an unordered_map's hash machinery here.
    std::map<std::tuple<int32_t, int32_t, int32_t, int32_t, int32_t,
                        int32_t, int32_t, int32_t, int32_t>,
             IndexGroup> by_shape;

    // Track first per-modality mismatch for a one-shot warning. Mutable so
    // this const method can update them; semantically they're cache.
    static bool warned_mask = false, warned_depth = false, warned_normal = false;

    for (int32_t i : flat_indices) {
        const bool redistort_i =
            !_redistort_models.empty() && _redistort_models[i] >= 0;
        const int32_t K_i = _K_per_camera[i];
        const int32_t out_w = K_i > 1 ? _post_widths[_post_offsets[i]]  : _widths[i];
        const int32_t out_h = K_i > 1 ? _post_heights[_post_offsets[i]] : _heights[i];
        // The whole size sequence keys the group, not just the first face:
        // per-image intrinsics give two cameras of one shape different crops,
        // and a batch renders its faces run by run.
        int32_t sig = 0;
        for (int k = 0; K_i > 1 && k < K_i; ++k) {
            const int64_t o = _post_offsets[i] + k;
            sig = sig * 31 + _post_widths[o] * 7919 + _post_heights[o];
        }
        auto key = std::make_tuple(_widths[i], _heights[i], _camera_models[i],
                                   _camera_distortions[i],
                                   (int32_t)redistort_i, K_i, out_w, out_h, sig);
        auto& g = by_shape[key];
        if (g.indices.empty()) {
            g.width  = _widths[i];
            g.height = _heights[i];
            g.model  = (CameraModelType)_camera_models[i];
            g.distortion = (CameraDistortionType)_camera_distortions[i];
            g.redistort  = redistort_i;
            g.K      = K_i;
            g.out_w  = out_w;
            g.out_h  = out_h;
            for (int32_t k = 0; k < K_i; ++k) {
                const int64_t o = _post_offsets[i] + k;
                const int32_t w = K_i > 1 ? _post_widths[o]  : out_w;
                const int32_t h = K_i > 1 ? _post_heights[o] : out_h;
                // A pass renders its faces at once, so every per-pixel buffer
                // of the step is sized by the pass; the split's weighting keeps
                // the loss independent of where a run is cut.
                const bool fits = !g.passes.empty() &&
                    (int64_t)(g.passes.back().k1 - g.passes.back().k0 + 1) * w * h <=
                        kWarpPassPixelBudget;
                if (!g.passes.empty() && g.passes.back().width == w &&
                    g.passes.back().height == h && fits)
                    g.passes.back().k1 = k + 1;
                else
                    g.passes.push_back(WarpFacePass{k, k + 1, w, h});
            }
        }

        // Take the max-area shape across the group. We compare by area so
        // mismatched aspect ratios collapse to a single (w, h) instead of
        // arbitrarily picking one dim's max and stretching everything.
        auto merge_max_area = [](int32_t h_i, int32_t w_i,
                                 int32_t& g_h, int32_t& g_w,
                                 bool& did_mismatch) {
            if (h_i == 0 || w_i == 0) return;        // image lacks this modality
            if (g_h == 0) { g_h = h_i; g_w = w_i; return; }
            if (g_h == h_i && g_w == w_i) return;    // already matches
            did_mismatch = true;
            int64_t cur_area = (int64_t)g_h * g_w;
            int64_t new_area = (int64_t)h_i * w_i;
            if (new_area > cur_area) { g_h = h_i; g_w = w_i; }
        };

        bool mask_mm = false, depth_mm = false, normal_mm = false;
        if (!_mask_h_per.empty()) {
            // 1x1 mask is a known broadcast case (all-white / all-black). It
            // contributes nothing to the max-area picker, so we just skip it
            // and don't count it as a mismatch.
            int32_t h_i = _mask_h_per[i], w_i = _mask_w_per[i];
            if (!(h_i == 1 && w_i == 1)) {
                merge_max_area(h_i, w_i, g.mask_h, g.mask_w, mask_mm);
            }
        }
        if (!_depth_h_per.empty())
            merge_max_area(_depth_h_per[i],  _depth_w_per[i],  g.depth_h,  g.depth_w,  depth_mm);
        if (!_normal_h_per.empty())
            merge_max_area(_normal_h_per[i], _normal_w_per[i], g.normal_h, g.normal_w, normal_mm);

        if (mask_mm && !warned_mask) {
            std::fprintf(stderr, "%s %s\n", dmsg::word_warning.get(),
                format(dmsg::mask_shape_mismatch,
                       {g.width, g.height, g.mask_w, g.mask_h}).c_str());
            std::fflush(stderr);
            warned_mask = true;
        }
        if (depth_mm && !warned_depth) {
            std::fprintf(stderr, "%s %s\n", dmsg::word_warning.get(),
                format(dmsg::depth_shape_mismatch,
                       {g.width, g.height, g.depth_w, g.depth_h}).c_str());
            std::fflush(stderr);
            warned_depth = true;
        }
        if (normal_mm && !warned_normal) {
            std::fprintf(stderr, "%s %s\n", dmsg::word_warning.get(),
                format(dmsg::normal_shape_mismatch,
                       {g.width, g.height, g.normal_w, g.normal_h}).c_str());
            std::fflush(stderr);
            warned_normal = true;
        }

        g.indices.push_back(i);
    }

    std::vector<IndexGroup> out;
    out.reserve(by_shape.size());
    for (auto& kv : by_shape) {
        auto& g = kv.second;
        // Warp groups (K>1) sample the mask with the INPUT-image intrinsics
        // (warp_mask_wide_to_pinhole_kernel projects post-split pixels through
        // fx/fy/cx/cy into image-pixel space), then index the mask buffer at
        // its own resolution. If the mask buffer isn't at the input image
        // resolution, those image-space coords land in the wrong place -- and
        // when the mask is smaller than the image they fall out of bounds for
        // most pixels, zeroing the FOV mask and masking the lens out of the
        // loss. Pin the mask buffer to (height, width); per-image masks are
        // nearest-resized to this shape at decode / fill time. (Synth white
        // masks are already image-sized, so this is a no-op for them.)
        if (has_masks() && g.K > 1 && g.mask_h > 0) {
            g.mask_h = g.height;
            g.mask_w = g.width;
        }
        // Mask-only fallback: every mask in the group was 1x1 (or absent).
        // Settle the batch shape at 1x1 -- one byte per image, the per-pixel
        // kernel will read it as a scalar broadcast.
        if (has_masks() && g.mask_h == 0) { g.mask_h = 1; g.mask_w = 1; }
        out.emplace_back(std::move(g));
    }
    return out;
}


// ===========================================================================
// CPU mode — preload everything in parallel
// ===========================================================================
void DataManagerImpl::preload_cpu_cache() {
    int64_t N = (int64_t)_image_filenames.size();
    _rgb_cache.resize(N);
    if (has_masks())   _mask_cache.resize(N);
    if (has_depths())  _depth_cache.resize(N);
    if (has_normals()) _normal_cache.resize(N);

    // Every coarser stage this run will still reach, filtered once here.
    std::vector<int> coarse;
    const auto& stages = _cfg.resolution_stages;
    for (size_t k = 0; k < stages.size(); ++k)
        if (stages[k].second > 1 && (k + 1 == stages.size() || stages[k + 1].first > _cfg.first_step))
            coarse.push_back(stages[k].second);
    for (int d : coarse) _rgb_cache_scaled[d].resize(N);

    // Pick a sensible worker count for the preload sweep — capped by the
    // number of images, so we don't spawn 32 threads to decode 4 images.
    int n_threads = (int)std::max(1u, spirula::hardware_threads());
    n_threads = std::min(n_threads, (int)N);

    std::atomic<int64_t> next_idx{0};
    std::atomic<int64_t> done_count{0};
    std::mutex           print_mu;
    // A decode that throws must not escape its thread. Latch the first one,
    // abandon the sweep, and rethrow it from the constructor after the join.
    std::mutex           err_mu;
    std::exception_ptr   first_err;
    std::vector<std::thread> ts;
    ts.reserve(n_threads);
    for (int t = 0; t < n_threads; ++t) {
        ts.emplace_back([&]() {
          try {
            for (;;) {
                {
                    std::lock_guard<std::mutex> lk(err_mu);
                    if (first_err) return;
                }
                int64_t i = next_idx.fetch_add(1);
                if (i >= N) return;
                int W = _widths[i], H = _heights[i];

                // RGB.
                {
                    PixelDType dt = _rgb_dtype[i];
                    size_t bytes = (size_t)W * H * 3 * pixel_dtype_size(dt);
                    _rgb_cache[i].assign(bytes, 0);
                    decode_rgb_of(i, H, W, dt, _rgb_cache[i].data(), 1);
                    for (int d : coarse) {
                        const int w = progressive::scaled_extent(W, d), h = progressive::scaled_extent(H, d);
                        auto& row = _rgb_cache_scaled[d][i];
                        row.assign((size_t)w * h * 3 * pixel_dtype_size(dt), 0);
                        resize_rgb_row(_rgb_cache[i].data(), H, W, row.data(), h, w, dt);
                    }
                }
                // Per-image shape; a 1x1 mask is broadcast at batch-fill time.
                // A synthesized one is image-sized: a 1x1 broadcast fails the
                // warp kernel's bounds check everywhere but the centre pixel.
                if (has_masks() && mask_present(i)) {
                    int32_t mh = _mask_h_per[i], mw = _mask_w_per[i];
                    _mask_cache[i].assign((size_t)mw * mh, 0);
                    decode_mask_of(i, mh, mw, _mask_cache[i].data());
                }
                if (has_depths() && !_depth_filenames[i].empty()) {
                    PixelDType dt = _depth_dtype[i];
                    int32_t dh = _depth_h_per[i], dw = _depth_w_per[i];
                    size_t bytes = (size_t)dw * dh * pixel_dtype_size(dt);
                    _depth_cache[i].assign(bytes, 0);
                    decode_depth_into(_depth_filenames[i], dh, dw,
                                      dt, _depth_cache[i].data(), turns_of(i));
                }
                if (has_normals() && !_normal_filenames[i].empty()) {
                    int32_t nh = _normal_h_per[i], nw = _normal_w_per[i];
                    _normal_cache[i].assign((size_t)nw * nh * 3, 0);
                    decode_normal_into(_normal_filenames[i], nh, nw,
                                       _normal_cache[i].data(), turns_of(i));
                }

                int64_t d = done_count.fetch_add(1) + 1;
                {
                    std::lock_guard<std::mutex> lk(print_mu);
                    std::fprintf(stderr, "\r%s",
                                 format(dmsg::loading_images,
                                        {(long long)d, (long long)N}).c_str());
                    std::fflush(stderr);
                }
            }
          } catch (...) {
            std::lock_guard<std::mutex> lk(err_mu);
            if (!first_err) first_err = std::current_exception();
          }
        });
    }
    for (auto& th : ts) th.join();
    if (first_err) std::rethrow_exception(first_err);
    std::fprintf(stderr, "\n");
    std::fflush(stderr);
}


// ===========================================================================
// Batch allocation + camera params + cache gather
// ===========================================================================
static void size_pixels(std::vector<uint8_t>& v, size_t bytes, bool zero) {
    if (zero) v.assign(bytes, 0);
    else      v.resize(bytes);
}

void DataManagerImpl::allocate_batch(
    DecodedBatch& b,
    const IndexGroup& g,
    const std::vector<int32_t>& ds_indices,
    int divisor,
    bool zero_pixels)
{
    int B   = (int)ds_indices.size();
    int H   = g.height, W = g.width;
    int K   = g.K;
    int B_post = B * K;

    // POST-split camera setup: when K > 1, the engine sees PINHOLE sub-cameras
    // at (g.out_h, g.out_w), B*K of them. When K == 1, post == input.
    b.width  = g.out_w;
    b.height = g.out_h;
    b.num    = B_post;
    b.model  = (K > 1) ? CameraModelType::PINHOLE : g.model;
    b.distortion = (K > 1) ? CameraDistortionType::None : g.distortion;

    b.indices      = ds_indices;
    b.post_offsets.assign((size_t)B, 0);

    // Warp metadata so downstream (engine) knows how to dispatch the warp.
    b.input_width  = W;
    b.input_height = H;
    b.input_num    = B;
    b.K            = K;
    b.input_model  = g.model;
    b.input_distortion = g.distortion;
    b.face_passes  = g.passes;

    b.viewmats.assign((size_t)B_post * 16, 0.0f);
    if (K > 1) b.face_axes.assign((size_t)B_post * 9, 0.0f);
    else       b.face_axes.clear();
    b.intrins.assign((size_t)B_post * 4, 0.0f);
    b.dist_coeffs.assign((size_t)B_post * kCameraDistortionParams, 0.0f);

    // Per-INPUT intrins / dist_coeffs (needed by the wide warp kernel for
    // fisheye / equisolid). Allocate only when K > 1 and the source arrays
    // are present.
    const bool want_input = (K > 1 || g.redistort) && !_input_intrins.empty();
    if (want_input) {
        b.input_intrins.assign((size_t)B * 4, 0.0f);
        b.input_dist_coeffs.assign((size_t)B * kCameraDistortionParams, 0.0f);
    } else {
        b.input_intrins.clear();
        b.input_dist_coeffs.clear();
    }
    if (want_input && g.redistort) {
        b.input_source_models.assign((size_t)B, -1);
        b.input_source_params.assign((size_t)B * 16, 0.0f);
    } else {
        b.input_source_models.clear();
        b.input_source_params.clear();
    }

    // RGB is sized below at INPUT shape, after any progressive scaling -- the
    // warp kernel reads it there. dtype follows the first image in the batch.
    b.rgb_dtype = _rgb_dtype.empty() ? PixelDType::UINT8 : _rgb_dtype[ds_indices[0]];

    // Modality shapes are PER-GROUP -- different (W,H) groups may have
    // different mask / depth / normal resolutions. allocate_batch reads
    // them off the IndexGroup the batch was sampled from.
    if (has_masks() && g.mask_h > 0 && g.mask_w > 0) {
        b.mask_height = g.mask_h;
        b.mask_width  = g.mask_w;
        size_pixels(b.mask_buffer, (size_t)B * g.mask_h * g.mask_w, zero_pixels);
    } else {
        b.mask_buffer.clear();
        b.mask_height = b.mask_width = 0;
    }

    if (has_depths() && g.depth_h > 0 && g.depth_w > 0) {
        PixelDType d_dt = PixelDType::UINT16;
        b.depth_dtype  = d_dt;
        b.depth_height = g.depth_h;
        b.depth_width  = g.depth_w;
        size_pixels(b.depth_buffer, (size_t)B * g.depth_h * g.depth_w * pixel_dtype_size(d_dt),
                    zero_pixels);
    } else {
        b.depth_buffer.clear();
        b.depth_height = b.depth_width = 0;
    }

    if (has_normals() && g.normal_h > 0 && g.normal_w > 0) {
        b.normal_dtype  = PixelDType::UINT8;
        b.normal_height = g.normal_h;
        b.normal_width  = g.normal_w;
        size_pixels(b.normal_buffer, (size_t)B * g.normal_h * g.normal_w * 3, zero_pixels);
    } else {
        b.normal_buffer.clear();
        b.normal_height = b.normal_width = 0;
    }

    fill_camera_params(b);
    b.resolution_divisor = 1;
    if (divisor > 1) scale_batch(b, g, divisor);
    size_pixels(b.rgb_buffer, (size_t)B * b.input_height * b.input_width * 3 *
                                  pixel_dtype_size(b.rgb_dtype), zero_pixels);
}

void DataManagerImpl::scale_batch(DecodedBatch& b, const IndexGroup& g, int divisor) const {
    const int in_w = progressive::scaled_extent(g.width, divisor);
    const int in_h = progressive::scaled_extent(g.height, divisor);
    // The input image is resampled exactly onto in_w x in_h, so its cameras take
    // the realized ratio; split faces are rendered, so theirs take 1 / divisor.
    const float rx = (float)in_w / (float)g.width, ry = (float)in_h / (float)g.height;
    const float face = 1.0f / (float)divisor;
    const bool split = g.K > 1;
    b.resolution_divisor = divisor;
    b.input_width = in_w;
    b.input_height = in_h;
    b.width  = split ? progressive::scaled_extent(g.out_w, divisor) : in_w;
    b.height = split ? progressive::scaled_extent(g.out_h, divisor) : in_h;
    for (auto& pass : b.face_passes) {
        pass.width  = progressive::scaled_extent(pass.width, divisor);
        pass.height = progressive::scaled_extent(pass.height, divisor);
    }
    const float sx = split ? face : rx, sy = split ? face : ry;
    for (size_t c = 0; c < b.intrins.size(); c += 4) {
        b.intrins[c] *= sx; b.intrins[c + 2] *= sx;
        b.intrins[c + 1] *= sy; b.intrins[c + 3] *= sy;
    }
    for (size_t c = 0; c < b.input_intrins.size(); c += 4) {
        b.input_intrins[c] *= rx; b.input_intrins[c + 2] *= rx;
        b.input_intrins[c + 1] *= ry; b.input_intrins[c + 3] *= ry;
    }
    for (size_t j = 0; j < b.input_source_models.size(); ++j)
        if (b.input_source_models[j] >= 0)
            srccam::rescale(b.input_source_models[j], &b.input_source_params[j * 16], rx, ry);
}

void DataManagerImpl::fill_camera_params(DecodedBatch& b) {
    // b.num is the POST-split count (= input_num * K). For each input camera
    // j, copy its K post-split rows out of the impl-level arrays. Stamps the
    // batch's post_offsets so downstream can build bilagrid_cam_indices.
    int B_in = b.input_num;
    int K    = b.K;
    bool have_in = !b.input_intrins.empty();
    for (int j = 0; j < B_in; ++j) {
        int32_t i_in = b.indices[j];
        int32_t off  = _post_offsets[i_in];
        b.post_offsets[j] = off;
        std::memcpy(&b.viewmats[(size_t)j * K * 16],
                    &_viewmats[(size_t)off * 16],
                    (size_t)K * 16 * sizeof(float));
        std::memcpy(&b.intrins[(size_t)j * K * 4],
                    &_intrins[(size_t)off * 4],
                    (size_t)K * 4 * sizeof(float));
        std::memcpy(&b.dist_coeffs[(size_t)j * K * kCameraDistortionParams],
                    &_dist_coeffs[(size_t)off * kCameraDistortionParams],
                    (size_t)K * kCameraDistortionParams * sizeof(float));
        if (!b.face_axes.empty())
            std::memcpy(&b.face_axes[(size_t)j * K * 9],
                        &_face_axes[(size_t)off * 9],
                        (size_t)K * 9 * sizeof(float));
        if (have_in) {
            std::memcpy(&b.input_intrins[(size_t)j * 4],
                        &_input_intrins[(size_t)i_in * 4],
                        4 * sizeof(float));
            std::memcpy(&b.input_dist_coeffs[(size_t)j * kCameraDistortionParams],
                        &_input_dist_coeffs[(size_t)i_in * kCameraDistortionParams],
                        kCameraDistortionParams * sizeof(float));
            if (!b.input_source_models.empty()) {
                b.input_source_models[j] = _redistort_models[i_in];
                std::memcpy(&b.input_source_params[(size_t)j * 16],
                            &_redistort_params[(size_t)i_in * 16],
                            16 * sizeof(float));
            }
        }
    }
}

// Writes every byte of the batch's pixel rows; a row with no cached modality is
// zeroed. RGB / mask stay at INPUT shape, where the engine's warp reads them.
void DataManagerImpl::fill_batch_from_cache(DecodedBatch& b) {
    int B = b.input_num, H = b.input_height, W = b.input_width;
    size_t rgb_row    = (size_t)H * W * 3 * pixel_dtype_size(b.rgb_dtype);
    size_t mask_row   = (size_t)b.mask_height   * b.mask_width;
    size_t depth_row  = (size_t)b.depth_height  * b.depth_width * pixel_dtype_size(b.depth_dtype);
    size_t normal_row = (size_t)b.normal_height * b.normal_width * 3;

    const auto scaled = b.resolution_divisor > 1 ? _rgb_cache_scaled.find(b.resolution_divisor)
                                                  : _rgb_cache_scaled.end();
    for (int j = 0; j < B; ++j) {
        int32_t i = b.indices[j];
        uint8_t* rgb_dst = b.rgb_buffer.data() + (size_t)j * rgb_row;
        if (b.resolution_divisor <= 1)
            std::memcpy(rgb_dst, _rgb_cache[i].data(), rgb_row);
        else if (scaled != _rgb_cache_scaled.end() && scaled->second[i].size() == rgb_row)
            std::memcpy(rgb_dst, scaled->second[i].data(), rgb_row);
        else   // a stage the preload did not build
            resize_rgb_row(_rgb_cache[i].data(), _heights[i], _widths[i], rgb_dst, H, W, b.rgb_dtype);

        // Mask: cache row at per-image on-disk shape, batch slot at group
        // shape. If equal, memcpy. If cache is 1x1, broadcast (memset).
        // Otherwise nearest-resize up to the group shape (binary preserving).
        if (!b.mask_buffer.empty()) {
            uint8_t* dst_row = b.mask_buffer.data() + (size_t)j * mask_row;
            const bool have = !_mask_cache.empty() && !_mask_cache[i].empty();
            int32_t  ih = have ? _mask_h_per[i] : 0, iw = have ? _mask_w_per[i] : 0;
            if (!have) {
                std::memset(dst_row, 0, mask_row);
            } else if (ih == 1 && iw == 1) {
                std::memset(dst_row, _mask_cache[i][0], mask_row);
            } else if (ih == b.mask_height && iw == b.mask_width) {
                std::memcpy(dst_row, _mask_cache[i].data(), mask_row);
            } else {
                cpu_nearest_resize_u8(_mask_cache[i].data(), ih, iw,
                                      dst_row, b.mask_height, b.mask_width);
            }
        }

        // Depth: bilinear resize when per-image shape != group shape.
        if (!b.depth_buffer.empty()) {
            uint8_t* dst_row = b.depth_buffer.data() + (size_t)j * depth_row;
            const bool have = !_depth_cache.empty() && !_depth_cache[i].empty();
            int32_t  ih = have ? _depth_h_per[i] : 0, iw = have ? _depth_w_per[i] : 0;
            if (!have) {
                std::memset(dst_row, 0, depth_row);
            } else if (ih == b.depth_height && iw == b.depth_width) {
                std::memcpy(dst_row, _depth_cache[i].data(), depth_row);
            } else {
                // 16-bit, single channel.
                cpu_bilinear_resize<stbi_us, 1>(
                    (const stbi_us*)_depth_cache[i].data(), ih, iw,
                    (stbi_us*)dst_row, b.depth_height, b.depth_width);
            }
        }

        // Normal: bilinear per channel.
        if (!b.normal_buffer.empty()) {
            uint8_t* dst_row = b.normal_buffer.data() + (size_t)j * normal_row;
            const bool have = !_normal_cache.empty() && !_normal_cache[i].empty();
            int32_t  ih = have ? _normal_h_per[i] : 0, iw = have ? _normal_w_per[i] : 0;
            if (!have) {
                std::memset(dst_row, 0, normal_row);
            } else if (ih == b.normal_height && iw == b.normal_width) {
                std::memcpy(dst_row, _normal_cache[i].data(), normal_row);
            } else {
                cpu_bilinear_resize<stbi_uc, 3>(
                    _normal_cache[i].data(), ih, iw,
                    dst_row, b.normal_height, b.normal_width);
            }
        }
    }
}


// ===========================================================================
// Deterministic epoch schedule (training)
// ===========================================================================
void DataManagerImpl::build_train_schedule_locked() {
    _train_schedule.clear();
    _train_sched_cursor = 0;
    if (_train_groups.empty()) return;

    const int64_t at = _cfg.first_step + _issued;
    const int B = std::max(1, _cfg.batch_stages.empty() ? _cfg.train_batch_size
        : progressive::divisor_at(_cfg.batch_stages, at));

    // Fresh shuffle of every group for this epoch.
    for (auto& g : _train_groups)
        std::shuffle(g.indices.begin(), g.indices.end(), _rng);

    // Deficit sampling replaces a group's once-each pass by a multiset of the
    // same size, images drawn in proportion to their weight.
    std::vector<float> view_w;
    if (_cfg.deficit_sampling) view_w = view_weights_locked();
    // SS_VIEW_SAMPLING_LOG=1: the draw weights each epoch, in English like
    // the other deep diagnostics.
    static const bool log_view = [] {
        const char* v = spirula::env("VIEW_SAMPLING_LOG");
        return v && *v && v[0] != '0';
    }();
    if (log_view && !view_w.empty()) {
        std::vector<float> w;
        for (const auto& g : _train_groups)
            for (int32_t i : g.indices) w.push_back(view_w[(size_t)i]);
        std::sort(w.begin(), w.end());
        const size_t n = w.size();
        std::fprintf(stderr,
                     "[view-sampling] %zu images: weight min %.3f p10 %.3f median %.3f "
                     "p90 %.3f max %.3f\n", n, w[0], w[n / 10], w[n / 2],
                     w[(9 * n) / 10], w[n - 1]);
    }
    std::vector<std::vector<int32_t>> epoch_lists(_train_groups.size());
    for (size_t gi = 0; gi < _train_groups.size(); ++gi) {
        const auto& idx = _train_groups[gi].indices;
        auto& out = epoch_lists[gi];
        if (view_w.empty()) { out = idx; continue; }
        double wsum = 0.0;
        for (int32_t i : idx) wsum += view_w[(size_t)i];
        std::uniform_real_distribution<double> u01(0.0, 1.0);
        for (int32_t i : idx) {
            double expect = (double)idx.size() * view_w[(size_t)i] / std::max(wsum, 1e-30);
            int n = (int)std::floor(expect);
            if (u01(_rng) < expect - (double)n) ++n;
            for (int r = 0; r < n; ++r) out.push_back(i);
        }
        if (out.empty()) out = idx;
        std::shuffle(out.begin(), out.end(), _rng);
    }

    // Full B-image chunks become their own single-sub-batch (homogeneous)
    // steps. Sub-B remainders are collected for cross-group packing; groups
    // that need the warp path -- K > 1, and K == 1 re-distort -- are never
    // packed with other resolutions (the engine's heterogeneous accumulation
    // path is non-warp only, and would take their images unresampled), so
    // their remainder is emitted as its own step.
    std::vector<SubBatchSpec> remainders;
    for (size_t gi = 0; gi < _train_groups.size(); ++gi) {
        const auto& idx = epoch_lists[gi];
        const size_t n  = idx.size();
        size_t off = 0;
        for (; off + (size_t)B <= n; off += (size_t)B) {
            SubBatchSpec s;
            s.group = (int32_t)gi;
            // Indexed push_back rather than assign(iter, iter): the latter's
            // bulk memmove trips GCC 14's -Wnonnull on the zero-size edge case.
            s.picks.reserve((size_t)B);
            for (size_t t = off; t < off + (size_t)B; ++t) s.picks.push_back(idx[t]);
            _train_schedule.push_back(StepSpec{ std::move(s) });
        }
        if (off < n) {  // remainder of size n - off (in [1, B-1])
            SubBatchSpec s;
            s.group = (int32_t)gi;
            s.picks.reserve(n - off);
            for (size_t t = off; t < n; ++t) s.picks.push_back(idx[t]);
            if (!_cfg.batch_stages.empty() || _train_groups[gi].K > 1 || _train_groups[gi].redistort)
                _train_schedule.push_back(StepSpec{ std::move(s) });
            else
                remainders.push_back(std::move(s));
        }
    }

    // First-fit-decreasing bin packing of the non-warp remainders into steps
    // of at most B images. Packing only combines fragments that fit, so large
    // fragments end up alone (a homogeneous step) and only genuinely small
    // fragments share a heterogeneous step -- minimizing the number of steps
    // that need the (grad-accumulator) non-fused path.
    std::sort(remainders.begin(), remainders.end(),
              [](const SubBatchSpec& a, const SubBatchSpec& b) {
                  return a.picks.size() > b.picks.size();
              });
    std::vector<StepSpec> bins;
    std::vector<size_t>   fills;
    for (auto& frag : remainders) {
        const size_t fs = frag.picks.size();
        int placed = -1;
        for (size_t bi = 0; bi < bins.size(); ++bi) {
            if (fills[bi] + fs <= (size_t)B) { placed = (int)bi; break; }
        }
        if (placed < 0) {
            bins.emplace_back();
            fills.push_back(0);
            placed = (int)bins.size() - 1;
        }
        bins[placed].push_back(std::move(frag));
        fills[placed] += fs;
    }
    for (auto& bin : bins)
        _train_schedule.push_back(std::move(bin));

    // Interleave step order so full-chunk and mixed steps don't cluster.
    std::shuffle(_train_schedule.begin(), _train_schedule.end(), _rng);

    // One divisor per epoch, so each image trains equally often at each size. An
    // epoch that would cross a stage switch ends at it, which keeps the switch on
    // its planned step after a mid-epoch resume or a pass of uneven length.
    const int divisor = progressive::divisor_at(_cfg.resolution_stages, at);
    for (const auto& [first, batch] : _cfg.batch_stages)
        if (first > at && (int64_t)_train_schedule.size() > first - at)
            _train_schedule.resize((size_t)(first - at));
    for (const auto& [first, d] : _cfg.resolution_stages)
        if (first > at) {
            if ((int64_t)_train_schedule.size() > first - at) _train_schedule.resize((size_t)(first - at));
            break;
        }
    for (auto& step : _train_schedule)
        for (auto& sub : step) sub.divisor = divisor;
}

// Preplan indices only. Pixel storage stays in the bounded CPU/disk pipeline.
void DataManagerImpl::plan_train_steps() {
    const auto count = int64_t(_cfg.planned_steps) - _cfg.first_step;
    if (count <= 0 || _train_schedule.empty()) return;
    if (_cfg.batch_stages.empty()) {
        if (_cfg.train_batch_size > PlannedStep::max_views ||
            (_cfg.train_batch_size > 1 && _train_groups.size() > 1)) return;
    }
    for (const auto& stage : _cfg.batch_stages)
        if (stage.second > PlannedStep::max_views) return;

    struct Use { int first = -1, last = -1; };
    const size_t views = _cfg.frequency_period > 0 ? _image_filenames.size() : 0;
    const size_t available = spirula::availableRamBytes();
    const size_t budget = available ? std::min<size_t>(256ull << 20, available / 8) : 32ull << 20;
    if (views > budget / sizeof(Use) ||
        uint64_t(count) > (budget - views * sizeof(Use)) / sizeof(PlannedStep)) return;

    _plan.reserve(count);
    for (;;) {
        for (const auto& step : _train_schedule) {
            if (step.size() != 1)
                throw std::logic_error("DataManager: expected a homogeneous camera batch");
            _plan.emplace_back(step.front());
            if (int64_t(_plan.size()) == count) break;
        }
        if (int64_t(_plan.size()) == count) break;
        _issued = _plan.size();
        build_train_schedule_locked();
    }
    _issued = 0;
    _train_schedule.clear();
    _train_sched_cursor = 0;
    if (!views) return;

    // Map lifetimes end at resolution switches. The frequency probe uses one-based steps.
    std::vector<Use> uses(views);
    const int end = int(std::min(count, int64_t(_cfg.frequency_end) - _cfg.first_step));
    for (int begin = 0; begin < end;) {
        int next = begin;
        while (next < end && _plan[next].divisor == _plan[begin].divisor) {
            const auto& s = _plan[next];
            const bool probe = (_cfg.first_step + next + 1) % _cfg.frequency_period == 0;
            for (int j = 0; j < s.count; ++j) {
                auto& use = uses[s.picks[j]];
                if (use.first < begin) use = {next, -1};
                if (probe) use.last = next;
            }
            ++next;
        }
        for (int i = begin; i < next; ++i) {
            auto& s = _plan[i];
            for (int j = 0; j < s.count; ++j) {
                const auto& use = uses[s.picks[j]];
                if (i == use.first && i < use.last) s.precompute_maps |= 1u << j;
                if (i == use.last) s.release_maps |= 1u << j;
            }
        }
        begin = next;
    }
}

// One draw weight per input image from the post-split view stats; empty when
// no camera has stats yet. Faces of one input are pooled.
std::vector<float> DataManagerImpl::view_weights_locked() const {
    const size_t N = _image_filenames.size();
    if (_view_cnt.empty() || (int64_t)_view_cnt.size() < _n_post) return {};
    std::vector<float> mean(N, -1.0f);
    std::vector<float> known;
    known.reserve(N);
    for (size_t i = 0; i < N; ++i) {
        const int K = _K_per_camera.empty() ? 1 : _K_per_camera[i];
        const int off = _post_offsets.empty() ? (int)i : _post_offsets[i];
        double s = 0.0; uint64_t c = 0;
        for (int k = 0; k < K; ++k) { s += _view_sum[(size_t)off + k]; c += _view_cnt[(size_t)off + k]; }
        if (c == 0) continue;
        mean[i] = (float)(s / (double)c);
        known.push_back(mean[i]);
    }
    if (known.empty()) return {};
    std::nth_element(known.begin(), known.begin() + known.size() / 2, known.end());
    const float ref = known[known.size() / 2];
    const float R = std::max(_cfg.deficit_max_ratio, 1.0f);
    std::vector<float> w(N, 1.0f);
    for (size_t i = 0; i < N; ++i) {
        if (mean[i] < 0.0f) continue;
        float ratio = (ref + 1.0f) / (mean[i] + 1.0f);
        ratio = std::min(std::max(ratio, 1.0f / R), R);
        w[i] = std::pow(ratio, _cfg.deficit_power);
    }
    return w;
}

void DataManagerImpl::set_view_stats(std::vector<float> cam_sum, std::vector<uint32_t> cam_cnt) {
    std::lock_guard<std::mutex> lk(_sampling_mu);
    _view_sum = std::move(cam_sum);
    _view_cnt = std::move(cam_cnt);
}

StepSpec DataManagerImpl::next_train_step_spec() {
    std::lock_guard<std::mutex> lk(_sampling_mu);
    if (_train_groups.empty())
        throw std::runtime_error("DataManager: no training indices configured");
    StepSpec spec;
    if (_issued < int64_t(_plan.size())) {
        spec = _plan[_issued].unpack();
    } else {
        if (_train_sched_cursor >= _train_schedule.size())
            build_train_schedule_locked();
        spec = _train_schedule[_train_sched_cursor++];
    }
    ++_issued;
    if (_cfg.cache_mode == CacheMode::CPU && !spec.empty()) {
        for (auto it = _rgb_cache_scaled.begin(); it != _rgb_cache_scaled.end();)
            it = it->first > spec.front().divisor ? _rgb_cache_scaled.erase(it) : std::next(it);
    }
    return spec;
}

// The step after the one handed out is filled while the caller trains on it.
// Specs are drawn here, in order, so the schedule is the synchronous one.
const TrainStep& DataManagerImpl::next_step_cpu() {
    std::unique_lock<std::mutex> lk(_cpu_mu);
    if (!_cpu_pending) post_cpu_step_locked();   // nothing was filled ahead
    if (!_cpu_filler.joinable()) _cpu_filler = std::thread(&DataManagerImpl::cpu_fill_loop, this);
    _cpu_cv.wait(lk, [&] { return !_cpu_busy; });
    _cpu_pending = false;
    if (_cpu_error) std::rethrow_exception(std::exchange(_cpu_error, nullptr));
    _cpu_front ^= 1;
    // A deficit-sampled epoch reads the view stats the caller pushes before
    // asking, so its first step is drawn then.
    bool new_epoch;
    {
        std::lock_guard<std::mutex> sl(_sampling_mu);
        new_epoch = _train_sched_cursor >= _train_schedule.size();
    }
    if (!(_cfg.deficit_sampling && new_epoch)) post_cpu_step_locked();
    const TrainStep& st = _cpu_steps[_cpu_front];
    if (!st.subs.empty()) _last_train_divisor = st.subs[0]->resolution_divisor;
    return st;
}

// Only while the filler is idle: a schedule rebuild drops scaled cache rows.
void DataManagerImpl::post_cpu_step_locked() {
    _cpu_spec = next_train_step_spec();
    _cpu_pending = _cpu_busy = true;
    _cpu_cv.notify_all();
}

void DataManagerImpl::cpu_fill_loop() {
    std::unique_lock<std::mutex> lk(_cpu_mu);
    for (;;) {
        _cpu_cv.wait(lk, [&] { return _cpu_busy || _cpu_quit; });
        if (_cpu_quit) return;
        TrainStep& st = _cpu_steps[_cpu_front ^ 1];
        const StepSpec spec = std::move(_cpu_spec);
        lk.unlock();
        std::exception_ptr err;
        try {
            fill_cpu_step(st, spec);
        } catch (...) {
            err = std::current_exception();
        }
        lk.lock();
        _cpu_error = err;
        _cpu_busy = false;
        _cpu_cv.notify_all();
    }
}

void DataManagerImpl::fill_cpu_step(TrainStep& st, const StepSpec& spec) {
    st.subs.resize(spec.size());
    for (size_t i = 0; i < spec.size(); ++i) {
        if (!st.subs[i]) st.subs[i] = std::make_shared<DecodedBatch>();
        DecodedBatch& b = *st.subs[i];
        allocate_batch(b, _train_groups[spec[i].group], spec[i].picks, spec[i].divisor,
                       /*zero_pixels=*/false);
        b.precompute_maps = spec[i].precompute_maps;
        b.release_maps = spec[i].release_maps;
        fill_batch_from_cache(b);
        b.build_views();
    }
}


// ===========================================================================
// DISK mode pipeline
// ===========================================================================
void DataManagerImpl::start_disk_pipeline() {
    int prefetch = _cfg.prefetch_batches > 0 ? _cfg.prefetch_batches : 4;
    if (!_plan.empty() && _cfg.prefetch_batches == 0) {
        // Ordered slots include work still decoding. Leave enough slots for the RGB workers.
        const int batch = std::max(1, _cfg.train_batch_size);
        const int lanes = std::min(_cfg.workers_rgb, int(spirula::hardware_threads()));
        const int target = (lanes + batch - 1) / batch;
        size_t largest = 1;
        for (const auto& g : _train_groups) {
            size_t component = 1;
            for (int i : g.indices)
                component = std::max(component, size_t(pixel_dtype_size(_rgb_dtype[i])));
            const size_t rgb = size_t(g.width) * g.height * 3 * component;
            const size_t aux = size_t(g.mask_w) * g.mask_h + 2ull * g.depth_w * g.depth_h +
                               3ull * g.normal_w * g.normal_h;
            // Full images, decode scratch and buffers across the modality pools.
            largest = std::max(largest, (3 * rgb + 2 * aux) * batch);
        }
        const size_t budget = std::min<size_t>(size_t(3) << 30, spirula::availableRamBytes() / 8);
        prefetch = std::max(prefetch, int(std::min<size_t>(target, budget / largest)));
    }
    // Job queues are sized generously — each batch enqueues B jobs per
    // modality so cap = prefetch * batch_size keeps the scheduler from
    // running ahead of the consumer.
    int job_cap = std::max(1, prefetch * _cfg.train_batch_size);
    _q_rgb    = std::make_unique<BoundedQueue<DecodeJob>>((size_t)job_cap);
    _q_mask   = std::make_unique<BoundedQueue<DecodeJob>>((size_t)job_cap);
    _q_depth  = std::make_unique<BoundedQueue<DecodeJob>>((size_t)job_cap);
    _q_normal = std::make_unique<BoundedQueue<DecodeJob>>((size_t)job_cap);
    _q_ready_train = std::make_unique<StepQueue>((size_t)prefetch);

    int n_rgb_workers = std::max(1, _cfg.workers_rgb);
    for (int t = 0; t < n_rgb_workers; ++t)
        _workers.emplace_back(&DataManagerImpl::worker_loop_rgb, this);

    if (has_masks()) {
        int n_mask = std::max(1, n_rgb_workers / 2);
        for (int t = 0; t < n_mask; ++t)
            _workers.emplace_back(&DataManagerImpl::worker_loop_mask, this);
    }

    if (has_depths()) {
        int n = std::max(1, _cfg.workers_depth);
        for (int t = 0; t < n; ++t)
            _workers.emplace_back(&DataManagerImpl::worker_loop_depth, this);
    }
    if (has_normals()) {
        int n = std::max(1, _cfg.workers_normal);
        for (int t = 0; t < n; ++t)
            _workers.emplace_back(&DataManagerImpl::worker_loop_normal, this);
    }

    _scheduler = std::thread(&DataManagerImpl::scheduler_loop, this);
    _disk_started = true;
}

void DataManagerImpl::stop_disk_pipeline() {
    _stop.store(true);
    _fault_cv.notify_all();          // parked workers must leave before join
    _q_rgb->close();
    _q_mask->close();
    _q_depth->close();
    _q_normal->close();
    _q_ready_train->close();
    if (_scheduler.joinable()) _scheduler.join();
    for (auto& th : _workers) if (th.joinable()) th.join();
    _workers.clear();
}


// A decode threw: the first worker to arrive latches the message, the rest
// wait behind it, and everyone re-runs the same job once the front end says
// retry. Returning false means give up -- the caller must not publish.
bool DataManagerImpl::decode_or_park(const std::function<void()>& decode) {
    for (;;) {
        try {
            decode();
            return true;
        } catch (const std::exception& e) {
            std::unique_lock<std::mutex> lk(_fault_mu);
            if (_fault_give_up || _stop.load()) return false;
            if (!_fault_parked) {
                _fault_parked = true;
                _fault_msg    = e.what();
            }
            _fault_cv.wait(lk, [&]{
                return !_fault_parked || _fault_give_up || _stop.load();
            });
            if (_fault_give_up || _stop.load()) return false;
        }
    }
}

std::string DataManagerImpl::data_error() const {
    std::lock_guard<std::mutex> lk(const_cast<std::mutex&>(_fault_mu));
    return _fault_parked ? _fault_msg : std::string();
}

void DataManagerImpl::resolve_data_error(bool retry) {
    {
        std::lock_guard<std::mutex> lk(_fault_mu);
        _fault_parked = false;
        if (!retry) _fault_give_up = true;
    }
    _fault_cv.notify_all();
    // Nothing will finish the parked batches, so let the consumer's pop fail
    // instead of blocking on a pipeline that has stopped producing.
    if (!retry) _q_ready_train->close();
}


void DataManagerImpl::worker_loop_rgb() {
    DecodeJob job;
    while (_q_rgb->pop(job)) {
        if (_stop.load()) return;
        DecodedBatch& b = *job.batch;
        // RGB byte buffer is at INPUT shape; warp (if any) happens on engine side.
        int H = b.input_height, W = b.input_width;
        size_t row = (size_t)H * W * 3 * pixel_dtype_size(b.rgb_dtype);
        uint8_t* dst = b.rgb_buffer.data() + (size_t)job.slot * row;
        if (!decode_or_park([&]{
                decode_rgb_of(job.ds_index, H, W, b.rgb_dtype, dst, 1); }))
            return;
        publish_if_done(job);
    }
}

void DataManagerImpl::worker_loop_mask() {
    DecodeJob job;
    while (_q_mask->pop(job)) {
        if (_stop.load()) return;
        DecodedBatch& b = *job.batch;
        int H = b.mask_height, W = b.mask_width;
        size_t row = (size_t)H * W;
        uint8_t* dst = b.mask_buffer.data() + (size_t)job.slot * row;
        if (!decode_or_park([&]{ decode_mask_of(job.ds_index, H, W, dst); }))
            return;
        publish_if_done(job);
    }
}

void DataManagerImpl::worker_loop_depth() {
    DecodeJob job;
    while (_q_depth->pop(job)) {
        if (_stop.load()) return;
        DecodedBatch& b = *job.batch;
        int H = b.depth_height, W = b.depth_width;
        size_t row = (size_t)H * W * pixel_dtype_size(b.depth_dtype);
        uint8_t* dst = b.depth_buffer.data() + (size_t)job.slot * row;
        if (!decode_or_park([&]{
                decode_depth_into(_depth_filenames[job.ds_index], H, W,
                                  b.depth_dtype, dst, turns_of(job.ds_index)); }))
            return;
        publish_if_done(job);
    }
}

void DataManagerImpl::worker_loop_normal() {
    DecodeJob job;
    while (_q_normal->pop(job)) {
        if (_stop.load()) return;
        DecodedBatch& b = *job.batch;
        int H = b.normal_height, W = b.normal_width;
        size_t row = (size_t)H * W * 3;
        uint8_t* dst = b.normal_buffer.data() + (size_t)job.slot * row;
        if (!decode_or_park([&]{
                decode_normal_into(_normal_filenames[job.ds_index], H, W, dst,
                                   turns_of(job.ds_index)); }))
            return;
        publish_if_done(job);
    }
}


// bad_alloc::what() is "bad allocation", and this string is shown to a person.
bool DataManagerImpl::stage_or_park(const std::function<void()>& stage) {
    return decode_or_park([&] {
        try {
            stage();
        } catch (const std::bad_alloc&) {
            throw std::runtime_error(dmsg::batch_out_of_memory.get());
        }
    });
}

void DataManagerImpl::scheduler_loop() {
    // Staging a step is the largest allocation the pipeline makes, and an
    // exception leaving a thread entry point calls terminate() instead of
    // reaching anyone -- so park on it, as the decode workers do.
    if (_train_groups.empty()) return;
    while (!_stop.load()) {
        if (!stage_or_park([&] {
                StepSpec spec = next_train_step_spec();
                enqueue_step(spec);
            }))
            return;
    }
}

void DataManagerImpl::publish_if_done(DecodeJob& job) {
    // fetch_sub returns the value BEFORE the subtract, so == 1 means this call
    // took the counter to zero: we own publishing.
    if (job.remaining->fetch_sub(1) != 1) return;
    for (auto& sub : job.step->subs) sub->build_views();
    if (!_plan.empty())
        _q_ready_train->publish([&]{ job.step->ready = true; });
    else {
        job.step->ready = true;
        _q_ready_train->push(std::move(job.step));
    }
}


// One `remaining` counter spans every sub-batch's decode jobs; the worker that
// drives it to zero publishes the TrainStep. RGB is always queued, so it cannot
// reach zero before every job is queued.
void DataManagerImpl::enqueue_step(const StepSpec& spec) {
    auto stepp = std::make_shared<DiskStep>();
    stepp->subs.resize(spec.size());

    int per_image = 1;
    if (has_masks())   per_image += 1;
    if (has_depths())  per_image += 1;
    if (has_normals()) per_image += 1;

    int total_jobs = 0;
    for (const auto& s : spec) total_jobs += (int)s.picks.size() * per_image;
    auto remaining = std::make_shared<std::atomic<int>>(total_jobs);

    // Allocate every sub-batch shell up front so stepp->subs is complete
    // before any job runs.
    for (size_t i = 0; i < spec.size(); ++i) {
        stepp->subs[i] = std::make_shared<DecodedBatch>();
        allocate_batch(*stepp->subs[i], _train_groups[spec[i].group], spec[i].picks, spec[i].divisor);
        stepp->subs[i]->precompute_maps = spec[i].precompute_maps;
        stepp->subs[i]->release_maps = spec[i].release_maps;
    }

    auto decrement_absent = [&]() {
        DecodeJob j;
        j.remaining = remaining;
        j.step      = stepp;
        publish_if_done(j);
    };

    std::vector<DecodeJob> rgb_jobs, mask_jobs, depth_jobs, normal_jobs;
    for (size_t i = 0; i < spec.size(); ++i) {
        auto& sub = stepp->subs[i];
        const auto& picks = spec[i].picks;
        for (int j = 0; j < (int)picks.size(); ++j) {
            int32_t idx = picks[j];

            DecodeJob jb;
            jb.slot      = j;
            jb.ds_index  = idx;
            jb.batch     = sub;
            jb.remaining = remaining;
            jb.step      = stepp;
            jb.batch_id  = _next_batch_id.fetch_add(1);

            rgb_jobs.push_back(jb);
            if (has_masks()) {
                if (mask_present(idx)) mask_jobs.push_back(jb);
                else                   decrement_absent();
            }
            if (has_depths()) {
                if (!_depth_filenames[idx].empty()) depth_jobs.push_back(jb);
                else                                 decrement_absent();
            }
            if (has_normals()) {
                if (!_normal_filenames[idx].empty()) normal_jobs.push_back(jb);
                else                                  decrement_absent();
            }
        }
    }

    for (auto& jb : rgb_jobs)    if (!_q_rgb->push(std::move(jb))) return;
    for (auto& jb : mask_jobs)   if (!_q_mask->push(std::move(jb))) return;
    for (auto& jb : depth_jobs)  if (!_q_depth->push(std::move(jb))) return;
    for (auto& jb : normal_jobs) if (!_q_normal->push(std::move(jb))) return;
    // Planned statistics belong to a specific iteration, regardless of decode order.
    if (!_plan.empty()) _q_ready_train->push(std::move(stepp));
}


// ===========================================================================
// CPU vs DISK dispatch — public-facing fetch
// ===========================================================================
const TrainStep& DataManagerImpl::next_train_step() {
    if (_cfg.fetch_only)
        throw std::logic_error("DataManager: a fetch_only manager hands out no training steps");
    if (_cfg.cache_mode == CacheMode::CPU) {
        return next_step_cpu();
    }
    std::shared_ptr<DiskStep> s;
    for (;;) {
        auto r = _q_ready_train->pop_for(s, std::chrono::milliseconds(100),
                                          [](const auto& step){ return step->ready; });
        if (r == StepQueue::Pop::Ok) break;
        std::string err = data_error();
        if (!err.empty()) throw DataDecodeError(err);
        if (r == StepQueue::Pop::Closed)
            throw std::runtime_error("DataManager: train prefetch queue closed");
    }
    _last_train_step_held = s;
    if (!s->subs.empty()) _last_train_divisor = s->subs[0]->resolution_divisor;
    return *_last_train_step_held;
}

const DecodedBatch& DataManagerImpl::next_train_batch() {
    // Convenience wrapper: valid only when the schedule yields single
    // sub-batch steps (the common single-resolution / B==1 case).
    const TrainStep& s = next_train_step();
    if (s.subs.empty())
        throw std::runtime_error("DataManager: empty training step");
    return *s.subs.front();
}

void DataManagerImpl::fetch_one(int32_t index, DecodedBatch& out) {
    if (_ahead.joinable()) _ahead.join();
    const bool ready = _ahead_index == index && !_ahead_error;
    _ahead_index = -1;
    _ahead_error = nullptr;
    if (!ready) return fetch_now(index, out);
    std::swap(out, _ahead_batch);
    out.build_views();
}

void DataManagerImpl::prefetch_one(int32_t index) {
    if (_ahead.joinable()) _ahead.join();
    if (index < 0 || (size_t)index >= _image_filenames.size()) return;
    _ahead_index = index;
    _ahead_error = nullptr;
    // A failure resurfaces from fetch_one, which decodes the image again.
    _ahead = std::thread([this, index] {
        try {
            fetch_now(index, _ahead_batch);
        } catch (...) {
            _ahead_error = std::current_exception();
        }
    });
}

void DataManagerImpl::fetch_now(int32_t index, DecodedBatch& out) {
    const int64_t N = (int64_t)_image_filenames.size();
    if (index < 0 || (int64_t)index >= N)
        throw std::runtime_error("DataManager::fetch_one: index out of range");

    // A group of one, built by the same code the training groups come from, so
    // the batch gets the shapes and the K a training batch over this image
    // would get.
    const std::vector<int32_t> one{index};
    std::vector<IndexGroup> g = build_index_groups_member(one);
    const bool cached = _cfg.cache_mode == CacheMode::CPU && !_cfg.fetch_only;
    allocate_batch(out, g.front(), one, 1, /*zero_pixels=*/!cached);

    if (cached) {
        fill_batch_from_cache(out);
    } else {
        decode_rgb_of(index, out.input_height, out.input_width, out.rgb_dtype,
                      out.rgb_buffer.data(), /*decode_threads=*/0);
        // No mask of its own: the row stays zero, as the training path
        // leaves it.
        if (!out.mask_buffer.empty() && mask_present(index))
            decode_mask_of(index, out.mask_height, out.mask_width,
                           out.mask_buffer.data());
        if (!out.depth_buffer.empty() && !_depth_filenames[index].empty())
            decode_depth_into(_depth_filenames[index], out.depth_height,
                              out.depth_width, out.depth_dtype,
                              out.depth_buffer.data(), turns_of(index));
        if (!out.normal_buffer.empty() && !_normal_filenames[index].empty())
            decode_normal_into(_normal_filenames[index], out.normal_height,
                               out.normal_width, out.normal_buffer.data(),
                               turns_of(index));
    }
    out.build_views();
}


// ===========================================================================
// Public DataManager thin facade
// ===========================================================================
DataManager::DataManager(
    DataManagerConfig          config,
    std::vector<int32_t>       camera_models,
    std::vector<int32_t>       camera_distortions,
    std::vector<std::string>   image_filenames,
    std::vector<std::string>   mask_filenames,
    std::vector<std::string>   depth_filenames,
    std::vector<std::string>   normal_filenames,
    std::vector<int32_t>       widths,
    std::vector<int32_t>       heights,
    std::vector<int32_t>       K_per_camera,
    std::vector<int32_t>       post_offsets,
    std::vector<float>         viewmats,
    std::vector<float>         intrins,
    std::vector<float>         dist_coeffs,
    std::vector<int32_t>       post_widths,
    std::vector<int32_t>       post_heights,
    std::vector<float>         face_axes,
    std::vector<float>         input_intrins,
    std::vector<float>         input_dist_coeffs,
    std::vector<int32_t>       redistort_models,
    std::vector<float>         redistort_params,
    std::vector<int32_t>       train_indices,
    std::vector<int32_t>       val_indices)
{
    _impl = std::make_unique<DataManagerImpl>(
        std::move(config), std::move(camera_models),
        std::move(camera_distortions),
        std::move(image_filenames), std::move(mask_filenames),
        std::move(depth_filenames), std::move(normal_filenames),
        std::move(widths), std::move(heights),
        std::move(K_per_camera), std::move(post_offsets),
        std::move(viewmats), std::move(intrins), std::move(dist_coeffs),
        std::move(post_widths), std::move(post_heights), std::move(face_axes),
        std::move(input_intrins), std::move(input_dist_coeffs),
        std::move(redistort_models), std::move(redistort_params),
        std::move(train_indices), std::move(val_indices));
}

DataManager::~DataManager() = default;

const TrainStep&    DataManager::next_train_step()         { return _impl->next_train_step(); }
const DecodedBatch& DataManager::next_train_batch()        { return _impl->next_train_batch(); }
void      DataManager::fetch_one(int32_t i, DecodedBatch& o) { _impl->fetch_one(i, o); }
void      DataManager::prefetch_one(int32_t i) { _impl->prefetch_one(i); }
void      DataManager::stop_prefetch() { _impl->stop_prefetch(); }
std::string DataManager::data_error() const { return _impl->data_error(); }
void      DataManager::resolve_data_error(bool r) { _impl->resolve_data_error(r); }
std::vector<int32_t> DataManager::take_empty_masks() { return _impl->take_empty_masks(); }
int64_t   DataManager::num_train()      const              { return _impl->num_train(); }
CacheMode DataManager::cache_mode()     const              { return _impl->cache_mode(); }
bool      DataManager::has_masks()      const              { return _impl->has_masks(); }
bool      DataManager::has_depths()     const              { return _impl->has_depths(); }
bool      DataManager::has_normals()    const              { return _impl->has_normals(); }
int64_t   DataManager::max_input_batch_size() const         { return _impl->max_input_batch_size(); }
int       DataManager::max_face_passes() const              { return _impl->max_face_passes(); }
int       DataManager::last_train_divisor() const           { return _impl->last_train_divisor(); }
int       DataManager::planned_camera_steps() const         { return _impl->planned_camera_steps(); }
void      DataManager::set_view_stats(std::vector<float> cam_sum, std::vector<uint32_t> cam_cnt) {
    _impl->set_view_stats(std::move(cam_sum), std::move(cam_cnt));
}
