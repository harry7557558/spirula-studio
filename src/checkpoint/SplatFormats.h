#pragma once

// Splat files other than the training PLY, read and written as
// splat-transform does: compressed PLY, SPZ (read v1-4, write v3/v4), glTF
// binary with KHR_gaussian_splatting, SOG (read v2/v3, write v3), and OpenUSD
// ParticleField3DGaussianSplat (.usdc/.usd/.usdz). Files store the PLY's own
// frame; GLB and a Y-up USD turn it 180 degrees about Z. Readers undo a Y-up
// tag as read_splat_ply does. docs/notes/splat-formats.md.

#include "checkpoint/SplatPly.h"

#include <functional>
#include <optional>
#include <string>
#include <utility>

namespace spirula {

enum class SplatFormat { Ply, CompressedPly, Spz, Glb, Sog, Usd };

const char* splat_format_name(SplatFormat format);

// What a USD stage says that its reader leaves out.
struct UsdIgnored {
    int splat_prims = 1;         // in the file; only `prim` is read
    std::string prim;
    bool transform = false;      // the prim or a parent moves, turns or scales it
    bool up_axis_y = false;
    double meters_per_unit = 1;  // 1 also when the file does not say
};

// What a file says about its splats besides the rows.
struct SplatFileInfo {
    SplatFormat format = SplatFormat::Ply;
    int64_t num = 0;
    int sh_degree = 0;
    int sb_lobes = 0;
    std::string primitive;  // "", "mip" or "2dgs"
    bool y_up = false;      // stored in SuperSplat's Y-up frame (SplatYUp.h)
    bool linear = false;    // linear Rec.709 colour; only GLB can say so
    UsdIgnored usd;
};

// The format a file's bytes hold; nullopt for anything that is not splats.
// A directory or meta.json is SOG when its meta.json is. Never throws.
std::optional<SplatFormat> sniff_splat_format(const std::string& path);
// The format an output name asks for: .ply, .compressed.ply, .spz, .glb, .sog,
// meta.json, .usdc, .usd or .usdz.
std::optional<SplatFormat> splat_format_for_name(const std::string& path);

bool is_splat_file(const std::string& path);
// Throws std::runtime_error naming the file and the problem, as read_splat_ply does.
SplatFileInfo splat_file_info(const std::string& path);
SplatCloud read_splat(const std::string& path, bool want_sh = true);
SplatCloud read_splat_sample(const std::string& path, int limit, bool want_sh = false,
                             const std::function<bool()>& cancelled = {});
SplatCloud splat_shape(const std::string& path);
void read_splat_chunks(
    const std::string& path, int64_t chunk_rows,
    const std::function<void(const SplatCloud& rows, int64_t first, int64_t total)>& fn,
    bool want_sh = true);
// find_splat_ply, plus any file above or a SOG folder: (file, run directory).
std::pair<std::string, std::string> find_splat(const std::string& path);

// Whether a .usdz would reach 4 GiB: OpenUSD reads no Zip64. A .usdc has no limit.
bool usdz_too_large(int64_t num, int sh_degree);

struct SplatWriteOptions {
    SplatFormat format = SplatFormat::Ply;
    bool y_up = false;    // the rows are already turned by SplatYUp; the file says so
    bool linear = false;  // colour is linear Rec.709: GLB says so, PLY cannot
    int spz_version = 4;  // 3 or 4
    int sog_palette = 0;  // SH palette entries; 0 sizes it as splat-transform does
    int sog_version = 3;  // 2 (smallest-three rotations, SH up to 3) or 3
    std::function<void(double)> progress;  // fraction done
    std::function<bool()> cancelled;       // checked between stages; throws when true
};

// Throws when the cloud holds what the format cannot store (spherical-beta
// lobes, too many SH bands, a primitive it has no tag for).
void write_splat(const SplatCloud& cloud, const std::string& path, const SplatWriteOptions& options);

}  // namespace spirula
