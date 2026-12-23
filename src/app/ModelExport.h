#pragma once

// A trained model written as another splat format: what `spirula export` and
// the viewer's Export dialog share. Checks, messages and the frame choice live
// here; the formats themselves are checkpoint/SplatFormats.h.

#include "checkpoint/SplatFormats.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace app {

struct ExportSource {
    std::string file;     // the splat file a run, checkpoint or TAR resolves to
    std::string run_dir;
    spirula::SplatFileInfo info;
    std::string primitive;   // "", "mip", "2dgs" or "3dgut"
    bool linear = false;     // the splats hold linear light
    std::string color;       // a colour no format but PLY stores, described; else ""
    bool has_skybox = false;
};

// Throws std::runtime_error, translated, when `input` holds no splat model.
ExportSource inspect_export_source(const std::string& input);

struct ExportOptions {
    std::string output;
    int y_up = -1;        // -1 keeps the source's frame
    int sh_degree = -1;   // -1 keeps every band
    int spz_version = 4;
    int sog_version = 2;  // what SuperSplat's editor reads; 3 keeps SH degree 4
    int sh_palette = 0;   // SOG; 0 sizes it from the splat count
    // 2DGS into SPZ or GLB: the least scale on any axis, times the median disc axis.
    float disc_thickness = 0.01f;
};

// The primitive `format` gets: the source's own, or the nearest one the format
// can tag (3DGUT and 2DGS fall back to mip, mip to "" for plain 3DGS).
std::string export_primitive(const ExportSource& source, spirula::SplatFormat format);
// Why `source` cannot go to `format`, translated; "" when it can.
std::string export_refusal(const ExportSource& source, spirula::SplatFormat format, const ExportOptions& options);
// Why `output` cannot be written: it is the source model itself. "" otherwise.
std::string export_output_refusal(const ExportSource& source, const std::string& output);
// What the export leaves behind or changes, translated.
std::vector<std::string> export_warnings(const ExportSource& source, spirula::SplatFormat format,
                                         const ExportOptions& options);
// What a file says that its reader left out, translated: the model may load wrong.
std::vector<std::string> splat_read_warnings(const spirula::SplatFileInfo& info);
bool export_y_up(const ExportSource& source, const ExportOptions& options);

struct ExportResult {
    spirula::SplatFormat format = spirula::SplatFormat::Ply;
    int64_t splats = 0;
};

// Throws std::runtime_error: translated for the checks above, a codec's own
// message otherwise. `progress` gets the fraction done.
ExportResult export_model(const ExportSource& source, const ExportOptions& options,
                          const std::function<void(double)>& progress = {},
                          const std::function<bool()>& cancelled = {});

}  // namespace app
