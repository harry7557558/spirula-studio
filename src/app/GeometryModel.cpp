#include "app/GeometryModel.h"

#include "app/GeometryWarp.h"
#include "marigold/Marigold.h"
#include "marigold/model/Install.h"
#include "metric3d/Metric3D.h"
#include "metric3d/model/Variants.h"
#include "moge/Moge.h"
#include "moge/model/Variants.h"
#include "nn/Device.h"
#include "nn/core/Error.h"
#include "nn/io/Onnx.h"
#include "nn/io/OwnWeights.h"
#include "ssnet/Ssnet.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <limits>

namespace app {
namespace {

// What anchors Marigold v2 and decides its sky: MoGe-2's base model, which is
// metric and quick beside it.
constexpr const char* kAnchorModel = "moge2-vitb";

bool is_marigold(const std::string& id) { return id == marigold::kModelId; }
bool is_ssnet(const std::string& id_or_path) {
    return ssnet::is_task(id_or_path, ssnet::Task::Geometry);
}

// Marigold's depth is log-affine, log z = a + b * rel; MoGe-2's metric depth
// fixes a and b by least squares in log space, refitted on the 90% it fits best
// (MoGe's frayed edges drop out). MoGe's sky stays 0, "no ground truth here".
std::vector<float> anchor_depth(const std::vector<float>& rel, const std::vector<float>& metric) {
    std::vector<float> out(rel.size(), 0.0f);
    std::vector<size_t> idx;
    for (size_t i = 0; i < rel.size(); ++i)
        if (metric[i] > 0.0f) idx.push_back(i);
    if (idx.size() < 256) return out;
    double a = 0.0, b = 0.0;
    for (int pass = 0; pass < 2; ++pass) {
        double sx = 0, sy = 0, sxx = 0, sxy = 0;
        for (size_t i : idx) {
            const double x = rel[i], y = std::log((double)metric[i]);
            sx += x;
            sy += y;
            sxx += x * x;
            sxy += x * y;
        }
        const double n = (double)idx.size(), det = n * sxx - sx * sx;
        if (det <= 1e-12 * n * n) return out;
        b = (n * sxy - sx * sy) / det;
        a = (sy - b * sx) / n;
        if (pass == 1) break;
        std::vector<std::pair<double, size_t>> r;
        r.reserve(idx.size());
        for (size_t i : idx)
            r.emplace_back(std::fabs(std::log((double)metric[i]) - a - b * rel[i]), i);
        const size_t keep = idx.size() * 9 / 10;
        std::nth_element(r.begin(), r.begin() + (long)keep, r.end());
        idx.clear();
        for (size_t k = 0; k < keep; ++k) idx.push_back(r[k].second);
    }
    // Near is -1: a fit with b <= 0 has the scene inside out, and MoGe's own
    // depth is the better answer.
    if (b <= 0.0) return metric;
    for (size_t i = 0; i < rel.size(); ++i)
        if (metric[i] > 0.0f) out[i] = (float)std::exp(a + b * rel[i]);
    return out;
}

// Which family a file is: true for MoGe, false for Metric3D. An ONNX graph is
// told by its node names, so a custom export needs no known tensor.
bool file_is_moge(const std::string& path) {
    if (nn::weight_format(path) == nn::WeightFormat::Onnx) {
        for (const nn::OnnxNode& n : nn::read_onnx_structure(path).nodes) {
            if (n.name.find("/points_head/") != std::string::npos) return true;
            if (n.name.find("/depth_model/") != std::string::npos) return false;
        }
    }
    const nn::WeightsIdentity m = moge::identify(path);
    if (m.family) return true;
    const nn::WeightsIdentity d = metric3d::identify(path);
    if (d.family) return false;
    nn::fail("'%s' is neither a MoGe nor a Metric3D checkpoint: %s (known ids: %s)",
             path.c_str(), m.what.c_str(), geometry_model_ids().c_str());
}

}  // namespace

bool geometry_reads_distorted_frames(const std::string& id_or_path) {
    return is_ssnet(id_or_path);
}

int default_geometry_size(const std::string& id_or_path) {
    return is_ssnet(id_or_path) ? 1008 : 1064;
}

std::string geometry_model_ids() {
    return moge::model_id_list() + ", " + metric3d::model_id_list() + ", " +
           marigold::kModelId + ", " + ssnet::model_id_list(ssnet::Task::Geometry);
}

int geometry_model_preflight(const std::string& id_or_path, bool depth, bool normal,
                             uint64_t& host_bytes) {
    host_bytes = 16ull * 1024 * 1024;
    auto reserve_file = [&](const std::string& path) {
        const auto bytes = std::filesystem::file_size(path);
        NN_CHECK(bytes <= (std::numeric_limits<uint64_t>::max() - host_bytes) / 2,
                 "geometry model memory estimate overflow");
        host_bytes += bytes * 2;
    };
    if (is_marigold(id_or_path)) {
        reserve_file(moge::resolve_model(kAnchorModel));
        reserve_file(marigold::base_path());
        if (depth) reserve_file(marigold::task_path(marigold::Task::Depth));
        if (normal) reserve_file(marigold::task_path(marigold::Task::Normals));
        return 1;
    }
    if (is_ssnet(id_or_path)) {
        const std::string path = ssnet::resolve_model(id_or_path);
        reserve_file(path);
        if (const std::string base = ssnet::resolve_base(path); !base.empty()) reserve_file(base);
        return 1;
    }
    std::string path = id_or_path;
    bool moge_file;
    if (moge::is_model_id(id_or_path)) {
        path = moge::resolve_model(id_or_path);
        moge_file = true;
    } else if (metric3d::is_model_id(id_or_path)) {
        path = metric3d::resolve_model(id_or_path);
        moge_file = false;
    } else {
        moge_file = file_is_moge(path);
    }
    reserve_file(path);
    if (nn::weight_format(path) == nn::WeightFormat::Onnx)
        for (const std::string& payload : nn::read_onnx_structure(path).external_files)
            reserve_file(payload);
    return moge_file ? 1 : metric3d::Predictor::sizeGranularity();
}

GeometryInstall geometry_install_needs(const std::string& id, bool want_depth,
                                       bool want_normal) {
    GeometryInstall g;
    if (!is_marigold(id)) return g;
    const marigold::InstallNeeds n = marigold::install_needs(want_depth, want_normal);
    g.download = n.download;
    g.local = n.local;
    g.disk = n.disk;
    g.free = n.free;
    g.spare = marigold::kDiskSpare;
    g.where = marigold::install_dir();
    return g;
}

void geometry_install(const std::string& id, bool want_depth, bool want_normal,
                      const GeometryInstallProgress& progress,
                      const std::atomic<bool>* cancel) {
    if (is_marigold(id)) marigold::install(want_depth, want_normal, progress, cancel);
}

GeometryRequest face_request(const GeometryWarp& warp, int k, int num_tokens) {
    GeometryRequest r;
    r.num_tokens = num_tokens;
    r.width = warp.faceWidth(k);
    r.height = warp.faceHeight(k);
    r.fx = warp.faceFocal(k);
    r.fy = warp.faceFocalY(k);
    r.cx = warp.faceCx(k);
    r.cy = warp.faceCy(k);
    r.distance = warp.native();
    return r;
}

GeometryRequest turn_request(const GeometryRequest& r, const sfm::ExifTransform& t) {
    GeometryRequest out = r;
    if (t.identity()) return out;
    double w = r.width, h = r.height, fx = r.fx, fy = r.fy, cx = r.cx, cy = r.cy;
    const bool centred = cx >= 0.0 && cy >= 0.0;
    for (int q = 0; q < (t.turns_cw & 3); q++) {
        // One clockwise quarter turn, matching core/ImageOrient.h's mapping of
        // the pixel grid: (x, y) -> (h - 1 - y, x).
        const double ncx = (h - 1.0) - cy;
        cy = cx;
        cx = ncx;
        std::swap(fx, fy);
        std::swap(w, h);
    }
    if (t.mirror) cx = (w - 1.0) - cx;
    out.width = (int)w;
    out.height = (int)h;
    out.fx = fx;
    out.fy = fy;
    if (centred) {
        out.cx = cx;
        out.cy = cy;
    }
    return out;
}

struct GeometryModel::Impl {
    moge::Predictor      moge;
    metric3d::Predictor  metric3d;
    marigold::Predictor  marigold;
    ssnet::Predictor     ssnet;
    bool is_moge = false;
    bool is_marigold = false;
    bool is_ssnet = false;
    bool want_depth = true, want_normal = true;
    int anchor_tokens = 0;

    // MoGe's working memory grows on demand and Marigold plans around what is
    // in use, so MoGe runs once at the largest budget before Marigold plans.
    void warm_anchor(int num_tokens) {
        if (anchor_tokens >= num_tokens) return;
        const int side = (int)std::ceil(std::sqrt((double)num_tokens)) * moge::Predictor::patchSize();
        const std::vector<float> grey((size_t)side * side * 3, 0.5f);
        moge::PredictOptions po;
        po.num_tokens = num_tokens;
        po.want_normal = false;
        po.want_mask = true;
        moge.predict(grey.data(), side, side, po);
        anchor_tokens = num_tokens;
    }
};

struct GeometryInputs::Data {
    std::vector<ssnet::Input> ssnet;   // one per face
};

GeometryInputs::GeometryInputs() = default;
GeometryInputs::~GeometryInputs() = default;
GeometryInputs::GeometryInputs(GeometryInputs&&) noexcept = default;
GeometryInputs& GeometryInputs::operator=(GeometryInputs&&) noexcept = default;

struct GeometryPending::Data {
    std::vector<ssnet::Pending> ssnet;      // one per face, or
    std::vector<GeometryPrediction> made;   // a family's whole answer
};

GeometryPending::GeometryPending() = default;
GeometryPending::~GeometryPending() = default;
GeometryPending::GeometryPending(GeometryPending&&) noexcept = default;
GeometryPending& GeometryPending::operator=(GeometryPending&&) noexcept = default;

GeometryModel::GeometryModel() : impl_(new Impl) {}
GeometryModel::~GeometryModel() { delete impl_; }

void GeometryModel::load(const std::string& id_or_path, const std::string& selector,
                         bool want_depth, bool want_normal) {
    // Freeze before model allocation; empty uses SS_VK_DEVICE then Auto.
    if (!selector.empty()) nn::configure_device(selector);

    impl_->is_ssnet = is_ssnet(id_or_path);
    if (!impl_->is_ssnet) impl_->ssnet.unload();
    if (is_marigold(id_or_path)) {
        impl_->is_marigold = true;
        impl_->want_depth = want_depth;
        impl_->want_normal = want_normal;
        if (!impl_->moge.loaded()) impl_->moge.load(kAnchorModel);
        impl_->marigold.load(want_depth, want_normal);
        return;
    }
    impl_->is_marigold = false;
    if (impl_->is_ssnet) {
        impl_->is_moge = false;
        impl_->ssnet.load(id_or_path);
        return;
    }
    if (moge::is_model_id(id_or_path)) impl_->is_moge = true;
    else if (metric3d::is_model_id(id_or_path)) impl_->is_moge = false;
    else impl_->is_moge = file_is_moge(id_or_path);

    if (impl_->is_moge) impl_->moge.load(id_or_path);
    else impl_->metric3d.load(id_or_path);
}

int GeometryModel::sizeGranularity() const {
    return impl_->is_moge || impl_->is_marigold || impl_->is_ssnet
               ? 1
               : metric3d::Predictor::sizeGranularity();
}


// Metric3D publishes no token range and shares MoGe's floor.
int64_t GeometryModel::minFacePixels() {
    const int64_t p = moge::Predictor::patchSize();
    return 1200 * p * p;
}

double GeometryModel::depthToMillimetres(double face_focal_px) const {
    return impl_->is_moge || impl_->is_marigold || impl_->is_ssnet ? 1000.0 : face_focal_px;
}

bool GeometryModel::cheapWarmup() const { return !impl_->is_marigold; }

void GeometryModel::prepare(const GeometryRequest& req) {
    if (!impl_->is_marigold) return;
    impl_->warm_anchor(req.num_tokens);
    impl_->marigold.prepare(req.width, req.height, req.num_tokens);
}

int GeometryModel::batchCapacity(const GeometryRequest& req) {
    if (!impl_->is_marigold) return 1;
    impl_->warm_anchor(req.num_tokens);
    return impl_->marigold.batchCapacity(req.width, req.height, req.num_tokens);
}

namespace {

// The token budget is MoGe's; this network sets its own size.
ssnet::GeometryOptions ssnet_options(const GeometryRequest& req) {
    ssnet::GeometryOptions go;
    go.want_depth = req.want_depth;
    go.want_normal = req.want_normal;
    go.distance = req.distance;
    go.fx = req.fx;
    go.fy = req.fy;
    go.cx = req.cx;
    go.cy = req.cy;
    go.normal_bytes = req.normal_bytes;
    return go;
}

GeometryPrediction ssnet_prediction(ssnet::Geometry g) {
    GeometryPrediction out;
    out.width = g.width;
    out.height = g.height;
    out.depth = std::move(g.depth);
    out.normal = std::move(g.normal);
    out.mask = std::move(g.mask);
    out.normal_bytes = std::move(g.normal_bytes);
    return out;
}

}  // namespace

GeometryPending GeometryModel::submitBatch(const std::vector<const float*>& rgb,
                                           const std::vector<GeometryRequest>& reqs,
                                           GeometryInputs* prepared) {
    GeometryPending p;
    p.d_.reset(new GeometryPending::Data());
    if (!impl_->is_ssnet) {
        p.d_->made = predictBatch(rgb, reqs, prepared);
        return p;
    }
    const bool ready = prepared && prepared->d_ && prepared->d_->ssnet.size() == rgb.size();
    for (size_t i = 0; i < rgb.size() && i < reqs.size(); ++i) {
        const GeometryRequest& r = reqs[i];
        ssnet::Input in = ready ? std::move(prepared->d_->ssnet[i])
                                : impl_->ssnet.prepare(rgb[i], r.width, r.height, r.width, r.height);
        p.d_->ssnet.push_back(impl_->ssnet.submitGeometry(in, ssnet_options(r)));
    }
    return p;
}

std::vector<GeometryPrediction> GeometryModel::collectBatch(GeometryPending&& pending) const {
    GeometryPending p = std::move(pending);
    if (!p.d_) return {};
    if (p.d_->ssnet.empty()) return std::move(p.d_->made);
    std::vector<GeometryPrediction> out;
    for (ssnet::Pending& face : p.d_->ssnet)
        out.push_back(ssnet_prediction(impl_->ssnet.geometry(std::move(face))));
    return out;
}

GeometryInputs GeometryModel::prepareInputs(const std::vector<const float*>& rgb,
                                            const std::vector<GeometryRequest>& reqs) const {
    GeometryInputs in;
    if (!impl_->is_ssnet) return in;
    in.d_.reset(new GeometryInputs::Data());
    for (size_t i = 0; i < rgb.size() && i < reqs.size(); ++i)
        in.d_->ssnet.push_back(impl_->ssnet.prepare(rgb[i], reqs[i].width, reqs[i].height,
                                                    reqs[i].width, reqs[i].height));
    return in;
}

std::vector<GeometryPrediction> GeometryModel::predictBatch(
    const std::vector<const float*>& rgb, const std::vector<GeometryRequest>& reqs,
    GeometryInputs* prepared) {
    std::vector<GeometryPrediction> out(rgb.size());
    if (impl_->is_ssnet && prepared && prepared->d_ && prepared->d_->ssnet.size() == rgb.size())
        return collectBatch(submitBatch(rgb, reqs, prepared));
    if (!impl_->is_marigold) {
        for (size_t i = 0; i < rgb.size(); ++i) out[i] = predict(rgb[i], reqs[i]);
        return out;
    }
    for (const GeometryRequest& r : reqs) impl_->warm_anchor(r.num_tokens);
    for (size_t i = 0; i < rgb.size(); ++i) {
        const GeometryRequest& r = reqs[i];
        moge::PredictOptions po;
        po.want_depth = r.want_depth;
        po.want_normal = false;
        po.want_mask = true;
        po.num_tokens = r.num_tokens;
        po.fx = (float)r.fx;
        po.fy = (float)r.fy;
        po.cx = (float)r.cx;
        po.cy = (float)r.cy;
        moge::Prediction p = impl_->moge.predict(rgb[i], r.width, r.height, po);
        out[i].width = p.width;
        out[i].height = p.height;
        out[i].depth = std::move(p.depth);
        out[i].mask = std::move(p.mask);
    }
    marigold::PredictOptions mo;
    mo.want_depth = reqs[0].want_depth;
    mo.want_normal = reqs[0].want_normal;
    mo.num_tokens = reqs[0].num_tokens;
    std::vector<marigold::Predictor::Image> imgs;
    for (size_t i = 0; i < rgb.size(); ++i) imgs.push_back({rgb[i], reqs[i].width, reqs[i].height});
    std::vector<marigold::Prediction> mp = impl_->marigold.predict(imgs, mo);
    for (size_t i = 0; i < rgb.size(); ++i) {
        GeometryPrediction& g = out[i];
        if (mo.want_depth) g.depth = anchor_depth(mp[i].depth_log, g.depth);
        if (mo.want_normal) {
            g.normal = std::move(mp[i].normal);
            for (size_t p = 0; p < g.mask.size(); ++p)
                if (g.mask[p] <= 0.5f) g.normal[p * 3] = g.normal[p * 3 + 1] = g.normal[p * 3 + 2] = 0.0f;
        }
    }
    return out;
}

GeometryPrediction GeometryModel::predict(const float* rgb, const GeometryRequest& req) {
    if (impl_->is_marigold) return std::move(predictBatch({rgb}, {req})[0]);
    GeometryPrediction out;
    if (impl_->is_ssnet)
        return ssnet_prediction(impl_->ssnet.geometry(
            impl_->ssnet.prepare(rgb, req.width, req.height, req.width, req.height),
            ssnet_options(req)));
    if (impl_->is_moge) {
        moge::PredictOptions po;
        po.want_depth = req.want_depth;
        po.want_normal = req.want_normal;
        po.want_mask = true;
        po.num_tokens = req.num_tokens;
        po.refine_steps = req.refine_steps;
        po.fx = (float)req.fx;
        po.fy = (float)req.fy;
        po.cx = (float)req.cx;
        po.cy = (float)req.cy;
        moge::Prediction p = impl_->moge.predict(rgb, req.width, req.height, po);
        out.width = p.width;
        out.height = p.height;
        out.depth = std::move(p.depth);
        out.normal = std::move(p.normal);
        out.mask = std::move(p.mask);
        return out;
    }
    metric3d::PredictOptions po;
    po.want_depth = req.want_depth;
    po.want_normal = req.want_normal;
    metric3d::Prediction p = impl_->metric3d.predict(rgb, req.width, req.height, po);
    out.width = p.width;
    out.height = p.height;
    out.depth = std::move(p.depth);
    out.normal = std::move(p.normal);
    return out;
}

}  // namespace app
