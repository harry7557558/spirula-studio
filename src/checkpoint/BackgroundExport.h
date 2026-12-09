#pragma once

#include "backend/api/BackendTypes.h"

#include <cstdint>
#include <filesystem>
#include <iosfwd>
#include <vector>

namespace ckpt {

float3 eval_sh_direction(int degree, float3 dir, float3 dc, const float3* coeffs);

// color_matrix is an optional row-major working-gamut to Rec.709 transform.
// The image is in the training axes (+Y up, +Z at the centre), or with y_up
// upright as SuperSplat shows the Y-up PLY: native +Z up, -Y at the centre.
bool render_background_sh_equirectangular(const float3* coeffs, int degree,
                                          int width, int height,
                                          std::vector<uint8_t>& out_rgb8,
                                          int transfer = 0,
                                          bool is_linear = false,
                                          const float* color_matrix = nullptr,
                                          bool y_up = false);

bool export_background_sh_webp(const std::filesystem::path& out_path,
                               const float3* coeffs, int degree,
                               int width = 1024, int height = 512,
                               int transfer = 0, bool is_linear = false,
                               const float* color_matrix = nullptr);

bool export_background_sh_webp(std::ostream& out, const float3* coeffs, int degree,
                               int width, int height, int transfer, bool is_linear,
                               const float* color_matrix);

// Missing color metadata leaves the caller's transfer and linear defaults intact.
bool load_background_sh(const std::filesystem::path& ckpt_dir,
                        int& out_degree,
                        std::vector<float3>& out_coeffs,
                        int& out_transfer,
                        bool& out_is_linear,
                        std::vector<float>* out_color_matrix = nullptr);

// A trained skybox as a checkpoint stores it: SH coefficient rows, or the
// spherical Voronoi parameters (core/SphericalVoronoi.h).
struct Skybox {
    enum class Format { Sh, Sv } format = Format::Sh;
    int size = 0;             // SH degree, or SV cell count
    int sv_version = 0;       // sv_version_of(state.json's background mode)
    std::vector<float> data;  // SH: (degree + 1)^2 RGB rows; SV: 7 floats a cell
};

bool render_skybox_equirectangular(const Skybox& sky, int width, int height,
                                   std::vector<uint8_t>& out_rgb8, int transfer = 0,
                                   bool is_linear = false, const float* color_matrix = nullptr,
                                   bool y_up = false);

// A y_up image carries this chunk, so viewers can tell the two frames apart
// (viewer/js/main.js reads it).
inline constexpr char kSkyFrameTag[4] = {'S', 'P', 'R', 'L'};
inline constexpr const char* kSkyFrameYUp = "sky_frame supersplat_y_up";

// How a sky image Spirula wrote is laid out, from the bytes of `file`: y_up by
// its tag, else training axes if named background.webp. Other: not ours.
enum class SkyImageFrame { Other, Training, YUp };
SkyImageFrame sky_image_frame(const std::filesystem::path& file, const uint8_t* data,
                              size_t size);

bool export_skybox_webp(std::ostream& out, const Skybox& sky, int width, int height,
                        int transfer, bool is_linear, const float* color_matrix,
                        bool y_up = false);

// Either format; the same colour metadata rules as load_background_sh.
bool load_skybox(const std::filesystem::path& ckpt_dir, Skybox& out, int& out_transfer,
                 bool& out_is_linear, std::vector<float>* out_color_matrix = nullptr);

bool export_background_from_checkpoint(const std::filesystem::path& ckpt_dir,
                                       const std::filesystem::path& out_path = "",
                                       int width = 1024, int height = 512,
                                       bool y_up = false);

}  // namespace ckpt
