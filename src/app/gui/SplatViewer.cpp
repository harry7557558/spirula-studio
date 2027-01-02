// SplatViewer.cpp -- see SplatViewer.h.

#include "app/gui/SplatViewer.h"
#include "app/gui/SceneFrame.h"
#include "core/Env.h"

#include "backend/api/BackendRuntime.h"
#include "checkpoint/BackgroundExport.h"
#include "checkpoint/Resume.h"
#include "checkpoint/SplatFormats.h"
#include "config/TrainConfig.h"
#include "data/CloudRegistration.h"
#include "data/DatasetParser.h"
#include "data/SparseEdit.h"
#include "dense/Clouds.h"
#include "engine/Engine.h"
#include "i18n/catalog/Gui.h"
#include "app/ModelExport.h"
#include "app/TrainerCore.h"
#include "mesh/MeshImport.h"

#include <algorithm>
#include <cmath>
#include <filesystem>

namespace fs = std::filesystem;
namespace msg = spirula::i18n::msg::gui;
using spirula::i18n::format;

namespace gui {

namespace {

template <size_t R>
BufferView<(int)R> tv(const std::vector<float>& v, const int64_t (&shape)[R]) {
    return BufferView<(int)R>(v.data(), 4, shape);
}

constexpr int64_t kAlignSampleCap = 80000;
// Fewer solid splats than this and the model is taken whole.
constexpr int64_t kMinSolidSplats = 2000;
// Logit of opacity 0.3, matching EditDoc::solidity.
constexpr float kSolidOpacityLogit = -0.84729786f;

template <typename T>
std::vector<float> subsample_xyz(const T* xyz, int64_t n, int64_t cap) {
    std::vector<float> out;
    if (!xyz || n <= 0) return out;
    const int64_t step = std::max<int64_t>(1, n / cap);
    out.reserve((size_t)(n / step + 1) * 3);
    for (int64_t i = 0; i < n; i += step) {
        const T* p = xyz + (size_t)i * 3;
        if (!std::isfinite(p[0]) || !std::isfinite(p[1]) || !std::isfinite(p[2])) continue;
        out.push_back((float)p[0]); out.push_back((float)p[1]); out.push_back((float)p[2]);
    }
    return out;
}

}  // namespace


SplatViewer::~SplatViewer() {
    if (_worker.joinable()) _worker.join();
    close();
}

void SplatViewer::open(const std::string& path, int scene_slot,
                       std::mutex* engine_mutex, int hardware) {
    close();
    {
        std::lock_guard<std::mutex> lk(_mu);
        _error.clear();
        _path = path;
        _file.clear();
    }
    _num_splats = 0;
    _sh_degree = 0;
    _sb_lobes = 0;
    _engine_mutex = engine_mutex;
    _pending_slot = scene_slot;
    _hardware = hardware < 0 ? spirula::env_on("VIEWER_OPENGL") : hardware != 0;
    _hardware_fallback = hardware < 0;
    _hardware_supported = true;
    _state = State::Loading;
    _worker = std::thread([this, path] { run(path); });
}

void SplatViewer::close() {
    if (_worker.joinable()) _worker.join();
    const int slot = _scene_slot.exchange(-1);
    if (slot >= 0) {
        std::lock_guard<std::mutex> lk(*_engine_mutex);
        engine_scene_free(slot);
    }
    _state = State::Idle;
    _num_splats = 0;
    _num_faces = 0;
    std::lock_guard<std::mutex> lk(_mu);
    _path.clear();
    _file.clear();
    _warning.clear();
    // A baked 4096^2 atlas is 48 MB; do not hold it until the next open.
    _mesh = meshing::MeshData();
    _points = ParsedDataset();
    _align_pts.clear();
    _align_pts.shrink_to_fit();
}

std::string SplatViewer::error() {
    std::lock_guard<std::mutex> lk(_mu);
    return _error;
}
std::string SplatViewer::warning() {
    std::lock_guard<std::mutex> lk(_mu);
    return _warning;
}
std::string SplatViewer::path() {
    std::lock_guard<std::mutex> lk(_mu);
    return _path;
}
std::string SplatViewer::file() {
    std::lock_guard<std::mutex> lk(_mu);
    return _file;
}
ViewerRenderConfig SplatViewer::render_config() {
    std::lock_guard<std::mutex> lk(_mu);
    return _cfg;
}
std::string SplatViewer::dataset_dir() {
    std::lock_guard<std::mutex> lk(_mu);
    return _dataset_dir;
}

// normalized = (model - centre) / unit: the inverse of the similarity
// render_config() hands the render worker.
void SplatViewer::to_view_frame(float out[12]) const {
    const float inv = _unit > 1e-20f ? 1.0f / _unit : 1.0f;
    const float t[12] = {inv, 0, 0, -inv * _center[0],
                         0, inv, 0, -inv * _center[1],
                         0, 0, inv, -inv * _center[2]};
    for (int i = 0; i < 12; i++) out[i] = t[i];
}

std::string SplatViewer::scene_key() {
    std::lock_guard<std::mutex> lk(_mu);
    return _file + ":" + std::to_string(_num_splats.load());
}

std::string SplatViewer::gamut() const {
    std::lock_guard<std::mutex> lk(const_cast<std::mutex&>(_mu));
    return _gamut;
}
int SplatViewer::transfer() const {
    std::lock_guard<std::mutex> lk(const_cast<std::mutex&>(_mu));
    return _transfer;
}
bool SplatViewer::linear_color() const {
    std::lock_guard<std::mutex> lk(const_cast<std::mutex&>(_mu));
    return _linear;
}

void SplatViewer::set_color_space(const char* gamut, int transfer, bool linear) {
    const int slot = _scene_slot.load();
    if (slot < 0) return;
    const std::string g = gamut ? gamut : "";
    const bool on = transfer != 0 || linear || !g.empty();
    {
        std::lock_guard<std::mutex> lk(*_engine_mutex);
        // Splat side only: there is no GT image to convert here.
        auto vec = [](const spirula::Mat3f& m) {
            return std::vector<float>(m.begin(), m.end());
        };
        engine_scene_set_color_space(
            slot, on, transfer, linear,
            on ? vec(spirula::gamut_to_rec709(g)) : std::vector<float>{});
    }
    std::lock_guard<std::mutex> lk(_mu);
    _gamut = g;
    _transfer = transfer;
    _linear = linear;
}

void SplatViewer::release_screen_buffers() {
    if (_scene_slot.load() < 0) return;
    std::lock_guard<std::mutex> lk(*_engine_mutex);
    engine_release_screen_buffers();
}

ViewerHooks SplatViewer::make_hooks() {
    ViewerHooks hooks;
    hooks.engine_mutex = _engine_mutex;
    // No training step to warm the SH degree up against: every band the file
    // carries is drawn from the first frame.
    hooks.current_step = [] { return 1 << 20; };
    hooks.set_render_pending = [](bool) {};
    return hooks;
}

void SplatViewer::log(const std::string& s) {
    std::lock_guard<std::mutex> lk(_mu);
    _log.push_back(s);
    if (_log.size() > 2000) _log.erase(_log.begin(), _log.begin() + 500);
}

std::vector<std::string> SplatViewer::drain_log() {
    std::lock_guard<std::mutex> lk(_mu);
    std::vector<std::string> out;
    out.swap(_log);
    return out;
}

void SplatViewer::run(std::string path) {
    auto fail = [&](const std::string& why) {
        std::lock_guard<std::mutex> lk(_mu);
        _error = why;
        _state = State::Failed;
    };
    auto set_frame = [&](const float center[3], float unit) {
        std::lock_guard<std::mutex> lk(_mu);
        for (int i = 0; i < 3; i++) _center[i] = center[i];
        _unit = unit;
    };
    try {
        path = spirula::dense::resolve_dense_file(path);
        // A splat GLB is Gaussians, not a mesh; PLY faces tell meshes from clouds.
        const auto sniffed = spirula::sniff_splat_format(path);
        if (meshing::is_mesh_path(path) && sniffed != spirula::SplatFormat::Glb &&
            (fs::path(path).extension() != ".ply" ||
             meshing::ply_is_mesh(path))) {
            {
                std::lock_guard<std::mutex> lk(_mu);
                _file = path;
            }
            log(format(msg::viewer_reading, {path}));
            meshing::MeshData m;
            std::string err;
            if (!meshing::read_mesh(path, m, err)) return fail(err);
            meshing::mesh_compute_normals(m);

            // The mesh lives in the model's own coordinates; the viewport
            // navigates a normalized frame centred on it and one unit across,
            // exactly as for a splat file.
            std::vector<float> xyz(m.V.size() * 3);
            for (size_t i = 0; i < m.V.size(); i++)
                for (int a = 0; a < 3; a++) xyz[3 * i + a] = m.V[i][a];
            float center[3], radius;
            scene_extent(xyz, (int64_t)m.V.size(), center, radius);
            const float unit = view_distance_for(radius);
            const float inv = unit > 1e-20f ? 1.0f / unit : 1.0f;
            const int64_t nv = (int64_t)m.V.size();
            const int64_t nf = (int64_t)m.F.size();
            std::vector<float> align_pts = spirula::surface_samples(m.V, m.F, kAlignSampleCap);
            set_frame(center, unit);
            {
                std::lock_guard<std::mutex> lk(_mu);
                _mesh = std::move(m);
                _align_pts = std::move(align_pts);
                // model -> normalized: subtract the centre, divide by the
                // unit (the inverse of the train_to_normalized similarity
                // the splat path builds).
                const float t[12] = {inv, 0, 0, -inv * center[0],
                                     0, inv, 0, -inv * center[1],
                                     0, 0, inv, -inv * center[2]};
                for (int i = 0; i < 12; i++) _mesh_t2n[i] = t[i];
            }
            _kind = Kind::Mesh;
            _num_splats = nv;
            _num_faces = nf;
            _sh_degree = 0;
            _sb_lobes = 0;
            log(format(msg::viewer_loaded_mesh,
                       {(long long)nv, (long long)nf}));
            _state = State::Ready;
            return;
        }

        // Probed before find_splat, which would read the directory as a
        // run; a .ply is left to the readers below.
        std::error_code dir_ec;
        const std::string recon =
            fs::path(path).extension() == ".ply" || sniffed
                ? std::string()
                : spirula::resolve_sparse_dir(path);
        if (!recon.empty()) {
            const std::string& dataset = recon;
            log(format(msg::viewer_reading, {dataset}));
            DatasetParserConfig dcfg;
            // Poses and points, not pixels: a reconstruction is worth opening
            // even when its images are somewhere else.
            dcfg.require_image_files = false;
            // A picked Metashape file is the one meant, among its siblings.
            const std::string ext = fs::path(path).extension().string();
            if (ext == ".psx" || ext == ".PSX") dcfg.metashape_psx = path;
            if (ext == ".xml" || ext == ".XML") dcfg.metashape_xml = path;
            ParsedDataset ds = parse_dataset(dataset, dcfg, "");
            PostSplitCameras post = bake_post_split(ds, false, false);
            const int64_t n = ds.points.num();
            float center[3] = {0, 0, 0};
            float unit = ds.train_frame_scale;
            {
                double A[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
                for (int i = 0; i < 16; i++) A[i] = ds.train_to_normalized[i];
                center[0] = (float)A[3];
                center[1] = (float)A[7];
                center[2] = (float)A[11];
                unit = std::sqrt((float)(A[0]*A[0] + A[4]*A[4] + A[8]*A[8]));
                if (!(unit > 1e-20f)) unit = 1.0f;
            }
            std::vector<float> align_pts = subsample_xyz(ds.points.xyz.data(), n, kAlignSampleCap);
            set_frame(center, unit);
            {
                std::lock_guard<std::mutex> lk(_mu);
                _points = std::move(ds);
                _post = std::move(post);
                _align_pts = std::move(align_pts);
                _dataset_dir = dataset;
                _file = dataset;
            }
            _kind = Kind::Points;
            _num_splats = n;
            _sh_degree = 0;
            _sb_lobes = 0;
            log(format(msg::viewer_loaded_points, {(long long)n}));
            _state = State::Ready;
            return;
        }

        auto [ply, run_dir] = spirula::find_splat(path);
        {
            std::lock_guard<std::mutex> lk(_mu);
            _file = ply;
        }
        // A .ply holding points rather than Gaussians -- an SfM cloud, a
        // Metashape export -- is a thing a user reasonably drops here, and
        // the GL preview already draws exactly that.
        if (!spirula::is_splat_file(ply)) {
            log(format(msg::viewer_reading, {ply}));
            ColmapPoints3D pts = read_ply_points(ply);
            if (pts.num() <= 0) return fail(format(msg::viewer_not_a_splat_file, {ply}));
            float center[3], radius;
            scene_extent(pts.xyz, pts.num(), center, radius);
            const float unit = view_distance_for(radius);
            ParsedDataset ds;
            ds.points = std::move(pts);
            ds.num_cameras = 0;
            ds.train_frame_scale = unit;
            ds.train_to_normalized = {unit, 0, 0, center[0],
                                      0, unit, 0, center[1],
                                      0, 0, unit, center[2],
                                      0, 0, 0, 1};
            const int64_t n = ds.points.num();
            std::vector<float> align_pts = subsample_xyz(ds.points.xyz.data(), n, kAlignSampleCap);
            set_frame(center, unit);
            {
                std::lock_guard<std::mutex> lk(_mu);
                _points = std::move(ds);
                _post = PostSplitCameras();
                _align_pts = std::move(align_pts);
            }
            _kind = Kind::Points;
            _num_splats = n;
            _sh_degree = 0;
            _sb_lobes = 0;
            log(format(msg::viewer_loaded_points, {(long long)n}));
            _state = State::Ready;
            return;
        }
        _kind = Kind::Splats;
        log(format(msg::viewer_reading, {ply}));
#ifndef SS_BACKEND_VULKAN
        // CUDA current-device state is per thread; bind before the upload.
        if (!backend::device_bind())
            throw std::runtime_error(
                "could not make the selected GPU current on the viewer "
                "thread; restart the application or choose another GPU");
#endif
        // Streamed straight into the slot: a 60M-splat SH3 file is 14 GB as
        // floats. Of the means, only what scene_extent samples is kept.
        int64_t num = 0, step = 1, solid_step = 1;
        int sh_degree = 0, sb_lobes = 0;
        std::string file_primitive;
        std::vector<float> sampled, solid_sampled;
        const auto shape = _hardware ? spirula::splat_shape(ply) : spirula::SplatCloud{};
        // Only a PLY leans on its run: the other formats carry their own tags.
        const auto file_format = spirula::sniff_splat_format(ply);
        const bool own_tags = file_format && *file_format != spirula::SplatFormat::Ply;
        const int64_t rows = file_format == spirula::SplatFormat::Ply ? 1 << 17 : 1 << 18;
        spirula::read_splat_chunks(ply, rows,
            [&](const spirula::SplatCloud& c, int64_t first, int64_t total) {
                std::lock_guard<std::mutex> lk(*_engine_mutex);
                if (first == 0) {
                    num = total;
                    sh_degree = _hardware ? shape.sh_degree : c.sh_degree;
                    sb_lobes = _hardware ? shape.sb_lobes : c.sb_lobes;
                    file_primitive = c.primitive;
                    step = std::max<int64_t>(1, total / (1 << 20));
                    solid_step = std::max<int64_t>(1, total / (kAlignSampleCap * 4));
                    sampled.reserve((size_t)(total / step + 1) * 3);
                    solid_sampled.reserve((size_t)(total / solid_step + 1) * 3);
                    // Claimed before the upload, not after: an upload that
                    // throws part way still leaves buffers for close() to free.
                    if (!_hardware) _scene_slot = _pending_slot;
                    if (!_hardware) engine_scene_begin_3dgs(_pending_slot, total, (int)c.coeffs(),
                                            c.sb_lobes);
                }
                for (int64_t i = (step - first % step) % step; i < c.num; i += step)
                    sampled.insert(sampled.end(), c.means.begin() + i * 3,
                                   c.means.begin() + i * 3 + 3);
                const bool has_op = (int64_t)c.opacities.size() >= c.num;
                for (int64_t i = (solid_step - first % solid_step) % solid_step; i < c.num; i += solid_step) {
                    if (has_op && c.opacities[(size_t)i] < kSolidOpacityLogit) continue;
                    solid_sampled.insert(solid_sampled.end(), c.means.begin() + i * 3,
                                         c.means.begin() + i * 3 + 3);
                }
                if (!_hardware) engine_scene_upload_3dgs(_pending_slot, first,
                                         tv(c.means, {c.num, 3}),
                                         tv(c.quats, {c.num, 4}),
                                         tv(c.scales, {c.num, 3}),
                                         tv(c.opacities, {c.num, 1}),
                                         tv(c.features_dc, {c.num, 3}),
                                         tv(c.features_sh, {c.num, c.coeffs(), 3}));
            }, !_hardware);
        if (num <= 0) return fail(msg::viewer_no_splats.get());

        TrainConfig cfg;
        if (!file_primitive.empty()) cfg.primitive = file_primitive;
        if (file_format == spirula::SplatFormat::Glb && spirula::splat_file_info(ply).linear)
            cfg.splat_color_is_linear = true;
        const fs::path cfg_path = fs::path(run_dir) / "config.json";
        std::error_code ec;
        if (!own_tags && fs::is_regular_file(cfg_path, ec)) {
            try {
                TrainConfig run_cfg = ckpt::config_from_json(cfg_path, cfg);
                if (run_cfg.primitive.empty()) run_cfg.primitive = cfg.primitive;
                cfg = std::move(run_cfg);
                log(format(msg::viewer_using_run_config, {cfg_path.string()}));
            } catch (const std::exception& e) {
                log(format(msg::viewer_run_config_unreadable, {e.what()}));
            }
        }

        const spirula::ColorResolution color = spirula::resolve_color(cfg);
        int bg_transfer = (int)color.splat_transfer;
        bool bg_is_linear = color.splat_linear;
        ckpt::Skybox sky;
        fs::path ckpt_dir = fs::path(ply).parent_path();
        bool has_bg = !own_tags && ckpt::load_skybox(ckpt_dir, sky, bg_transfer, bg_is_linear);
        _hardware_supported = !has_bg;
        if (_hardware && !_hardware_supported) {
            _hardware = false;
            _hardware_fallback = false;
            run(path);
            return;
        }

        {
            std::lock_guard<std::mutex> lk(_mu);
            _gamut = color.splat_gamut;
            _transfer = (int)color.splat_transfer;
            _linear = color.splat_linear;
        }

        // The stride scene_extent itself samples at, so the same frame.
        float center[3], radius;
        scene_extent(sampled, (int64_t)sampled.size() / 3, center, radius);
        const float unit = view_distance_for(radius);
        set_frame(center, unit);

        ViewerRenderConfig vc;
        vc.primitive = cfg.primitive;
        vc.packed = cfg.packed;
        vc.sh_degree_warmup_every = 1;
        vc.sh_degree = sh_degree;
        vc.sb_lobes = sb_lobes;
        // Median and distortion buffers are training diagnostics computed from
        // regularizers this file has none of, so the viewer does not offer
        // them. rgb / depth / alpha / normals all come from the same render.
        vc.output_median = false;
        vc.distortion_reg_on = false;
        // The client navigates a normalized frame centred on the model, at
        // one unit; train_to_normalized maps that frame back onto the file's
        // own coordinates, which is precisely what it does for a dataset.
        vc.train_frame_scale = unit;
        vc.train_to_normalized = {unit, 0, 0, center[0],
                                  0, unit, 0, center[1],
                                  0, 0, unit, center[2],
                                  0, 0, 0, 1};
        vc.base_camera_size = 0.0f;   // no cameras to draw
        vc.scene_slot = _pending_slot;
        {
            const double inv = unit > 1e-20f ? 1.0 / unit : 1.0;
            const double A[12] = {inv, 0, 0, -inv * center[0],
                                  0, inv, 0, -inv * center[1],
                                  0, 0, inv, -inv * center[2]};
            vc.centers = dsparse::scene_centers(nullptr, 0, sampled.data(),
                                                (int64_t)sampled.size() / 3, 3, A);
        }

        {
            std::lock_guard<std::mutex> lk(*_engine_mutex);
            const bool cs_on = color.splat_on();
            auto vec = [](const spirula::Mat3f& m) {
                return std::vector<float>(m.begin(), m.end());
            };
            if (!_hardware) engine_scene_set_color_space(
                _pending_slot, cs_on, (int)color.splat_transfer,
                color.splat_linear,
                cs_on ? vec(spirula::gamut_to_rec709(color.splat_gamut))
                      : std::vector<float>{});
            if (!_hardware && has_bg && !sky.data.empty()) {
                const int64_t n_bg = (int64_t)sky.data.size();
                if (sky.format == ckpt::Skybox::Format::Sv)
                    engine_scene_set_background_sv(_pending_slot, sky.size, sky.sv_version,
                                                   tv(sky.data, {n_bg}),
                                                   bg_transfer, bg_is_linear);
                else
                    engine_scene_set_background_sh(_pending_slot, sky.size,
                                                   tv(sky.data, {n_bg / 3, 3}),
                                                   bg_transfer, bg_is_linear);
            }
        }

        std::string warning;
        if (file_format == spirula::SplatFormat::Usd)
            for (const std::string& w : app::splat_read_warnings(spirula::splat_file_info(ply))) {
                log(w);
                warning += (warning.empty() ? "" : "\n") + w;
            }
        _num_splats = num;
        _sh_degree = sh_degree;
        _sb_lobes = sb_lobes;
        std::vector<float> align_pts = ((int64_t)solid_sampled.size() >= kMinSolidSplats * 3)
            ? subsample_xyz(solid_sampled.data(), (int64_t)solid_sampled.size() / 3, kAlignSampleCap)
            : subsample_xyz(sampled.data(), (int64_t)sampled.size() / 3, kAlignSampleCap);
        {
            std::lock_guard<std::mutex> lk(_mu);
            _cfg = vc;
            _warning = warning;
            _align_pts = std::move(align_pts);
        }
        if (sb_lobes > 0)
            log(format(msg::viewer_loaded_sb, {(long long)num, (long long)sh_degree,
                                               (long long)sb_lobes}));
        else
            log(format(msg::viewer_loaded, {(long long)num, (long long)sh_degree}));
        _state = State::Ready;
    } catch (const std::exception& e) {
        const std::string error = e.what();
        if (_engine_mutex && _hardware_fallback && !_hardware &&
            (error.find("GPU allocation failed:") == 0 ||
             error.find("out of GPU memory:") == 0 ||
             error.find("out of memory") != std::string::npos ||
             error.find("OUT_OF_DEVICE_MEMORY") != std::string::npos)) {
            const int slot = _scene_slot.exchange(-1);
            if (slot >= 0) {
                std::lock_guard<std::mutex> lk(*_engine_mutex);
                engine_scene_free(slot);
            }
            _hardware = true;
            run(path);
            return;
        }
        fail(error);
    }
}

}  // namespace gui
