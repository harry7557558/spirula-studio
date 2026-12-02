#pragma once

// Training images downscaled by an integer train_resolution_divisor, kept on
// disk beside the originals (<image_dir>_<d>/, the Mip-NeRF 360 layout) so a
// later load decodes the small file instead of the full one. JPEG and PNG
// only; an existing file there is used when it fits and never replaced.

#include <cstdint>
#include <string>
#include <vector>

namespace dscache {

enum class Format { None, Jpeg, Png };

// By the file's first bytes, not its name.
Format format_of(const std::string& path);

// Where `image` caches at divisor `d`: its path under `image_dir` moved to
// `<image_dir>_<d>`, or `<parent>_<d>/<name>` when it is not under `image_dir`.
// "" when its format is not cached.
std::string path_for(const std::string& image, const std::string& image_dir, int d);

// `full` divided by `d` under `mode` (floor | ceil | round), never below 1.
int scaled_side(int full, int d, const std::string& mode);

// Lossless progressive levels, keyed by native size and source revision.
std::string path_for_size(const std::string& image, int width, int height,
                          const std::string& image_dir = "");
bool usable_size(const std::string& cached, int width, int height);

// Where a file larger than its camera keeps the pixels it loads as: `width` x
// `height` after `turns_cw` quarter turns, its alpha composited onto `over`
// when that is set. Beside the levels, so those of the same size stay apart.
std::string path_for_fitted(const std::string& image, int width, int height,
                            const std::string& image_dir, int turns_cw, const float* over);

// Whether `cached`'s volume keeps its reserve after `bytes` more. These copies
// only save decoding, so a nearly full disk stops collecting them.
bool has_room(const std::string& cached, uint64_t bytes);

// True when `cached` is the size `image` divided by `d` gives under any of the
// rounding modes, and ends the way a complete file of its format does.
bool usable(const std::string& cached, const std::string& image, int d);

// `px` (w x h x channels, uint8 or host-order uint16 by `bits`) as a file of
// `fmt`; empty when that format cannot hold it. `fast` deflates a PNG at the
// least effort: a fifth of the time on a photo, for 3% more bytes.
std::vector<uint8_t> encode(Format fmt, const void* px, int w, int h, int channels,
                            int bits, bool fast = false);

// Writes `bytes` to `cached` unless a file is already there; true when one is
// there afterwards. A concurrent writer of the same file is harmless.
bool store(const std::string& cached, const std::vector<uint8_t>& bytes);

}  // namespace dscache
