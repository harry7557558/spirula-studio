#include "dense/Reconstruction.h"

#include "core/AtomicFile.h"
#include "core/HardwareThreads.h"
#include "data/SparseEdit.h"
#include "data/Knn.h"
#include "dense/ReferenceSampling.h"
#include "dense/DiskArray.h"
#include "dense/ExternalSort.h"
#include "dense/Fusion.h"
#include "dense/DiskPlan.h"
#include "dense/DiskTable.h"
#include "dense/WorkerPool.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <chrono>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <condition_variable>
#include <future>
#include <mutex>
#include <thread>
#include <map>
#include <set>
#include <tuple>

namespace spirula::dense {
namespace {
namespace fs = std::filesystem;
constexpr int kRows = 16;
struct Record {
    uint32_t pixel = 0, target = 0;
    double anchor[2]{}, target_pixel[2]{}, point[3]{};
    float overlap = 0, precision[3]{}, color[6]{};
};

struct RefinedSurface {
    Surface surface;
    double spacing = 0;
    uint32_t pixel = 0, track_count = 0;
    double error = 0;
};


struct SourceRecord {
    int64_t source;
    Record record;
};

// What a kept reference adds to the run besides its points; written last, so its presence
// with matching sizes is what makes the reference reusable.
struct KeptReference {
    char magic[8];
    uint64_t surfaces, tracks, geometry, triangulated, insufficient_support, imprecise;
};
constexpr char kKeptMagic[8] = {'S','S','D','R','E','F','0','1'};

// One finished pair's share of the run's counters, so a pair that is skipped still counts.
struct KeptPair {
    uint32_t a, b;
    uint64_t tested, masked, low_overlap, cycle, geometry, triangulated;
};

bool sample(const float* data, int w, int h, int c, double px, double py, float* out,
            bool periodic_input = false, bool periodic_output = false) {
    if (!std::isfinite(px) || !std::isfinite(py) || py < 0.5 || py > h - 0.5 ||
        (!periodic_input && (px < 0.5 || px > w - 0.5))) return false;
    if (periodic_input) { px = std::fmod(px,w); if (px < 0) px += w; }
    const double x = px - 0.5, y = py - 0.5;
    const int left = (int)std::floor(x), y0 = (int)y;
    const int x0 = periodic_input ? (left + w) % w : left;
    const int x1 = periodic_input ? (x0 + 1) % w : std::min(x0 + 1,w - 1), y1 = std::min(y0 + 1,h - 1);
    const double dx = x - left, dy = y - y0;
    for (int k = 0; k < c; ++k) {
        double values[4] = {data[((size_t)y0 * w + x0) * c + k],data[((size_t)y0 * w + x1) * c + k],
                            data[((size_t)y1 * w + x0) * c + k],data[((size_t)y1 * w + x1) * c + k]};
        if (periodic_output && k == 0)
            for (int i = 1; i < 4; ++i) values[i] = values[0] + std::remainder(values[i] - values[0],2.0);
        out[k] = (float)((1 - dy) * ((1 - dx) * values[0] + dx * values[1]) +
                           dy * ((1 - dx) * values[2] + dx * values[3]));
        if (!std::isfinite(out[k])) return false;
    }
    return true;
}

bool kept(const ViewPixels& pixels, double x, double y, bool periodic = false) {
    if (!std::isfinite(x) || !std::isfinite(y) || y < 0.5 || y > pixels.height - 0.5 ||
        (!periodic && (x < 0.5 || x > pixels.width - 0.5))) return false;
    if (periodic) { x = std::fmod(x,pixels.width); if (x < 0) x += pixels.width; }
    if (pixels.keep.empty()) return true;
    const int left = (int)std::floor(x - 0.5), y0 = (int)(y - 0.5);
    const int x0 = periodic ? (left + pixels.width) % pixels.width : left;
    const int x1 = periodic ? (x0 + 1) % pixels.width : std::min(x0 + 1,pixels.width - 1);
    for (int j = y0; j <= std::min(y0 + 1, pixels.height - 1); ++j)
        if (!pixels.keep[(size_t)j * pixels.width + x0] || !pixels.keep[(size_t)j * pixels.width + x1]) return false;
    return true;
}

sfm::Vec3 vector(const double p[3]) { return {p[0], p[1], p[2]}; }
void store(double out[3], const sfm::Vec3& p) { out[0] = p.x; out[1] = p.y; out[2] = p.z; }
}  // namespace

struct Reconstruction::Impl {
    fs::path work;
    const std::vector<View>& views;
    DenseConfig config;
    const std::atomic<bool>* cancel;
    ReconstructionStatistics stats;
    bool finished = false;
    int width, height;
    std::map<std::pair<uint32_t, int>, std::vector<Record>> pending;
    uint64_t pending_bytes = 0;
    fs::path preview_dir;
    BufferedOutputFile preview_stream;
    PreviewCheckpoint preview;
    BufferedOutputFile surface_output;
    std::vector<bool> completed;
    std::vector<double> spacings;
    uint64_t run_records = 1, pending_limit = 1;
    struct ReferenceResult { fs::path file, tracks; ReconstructionStatistics statistics; double seconds = 0; bool kept = false; };
    fs::path kept_dir;
    uint64_t kept_reserve = 0;
    std::vector<char> restored;
    std::vector<KeptReference> kept_references;
    std::map<std::pair<uint32_t,uint32_t>, KeptPair> kept_pairs;
    std::ofstream pair_log;
    FilterPlan plan;
    GeometryOptions support_geometry;
    bool two_image_rule = false, keep_tracks = false;
    std::unique_ptr<FreeSpaceGrid> free_space;
    uint64_t long_tracks = 0, kept_points = 0, observation_count = 0;
    BufferedOutputFile two_image_output, observation_output, range_output, error_output;
    unsigned reference_workers = 1;
    uint64_t reference_budget = 1, published_references = 0;
    // Records appended to each tile (view * tile_rows + row): what sorting a reference's largest tile takes.
    int tile_rows = 1;
    std::vector<uint64_t> tile_records;
    std::deque<std::future<ReferenceResult>> references;
    // One row of a pair's matches: `forward` belongs to the anchor view, `reverse` to the target.
    struct RowRecords {
        std::vector<Record> forward, reverse;
        uint64_t tested = 0, low_overlap = 0, masked = 0, cycle = 0, geometry = 0, triangulated = 0;
    };
    std::vector<RowRecords> rows;
    size_t row_batch = 1;
    std::atomic<bool> abandoned{false};
    // References being refined or queued for it, and the memory granted to them. `reference_workers`
    // and `reference_share` bound these, not the results waiting to be published.
    std::mutex refining_mutex;
    std::condition_variable refining_changed;
    unsigned refining = 0;
    uint64_t reference_share = 1, refining_bytes = 0;
    // Last, so it stops before anything its tasks use is destroyed.
    std::unique_ptr<WorkerPool> pool;

    Impl(const std::string& dir, const std::vector<View>& v, const DenseConfig& c, const std::atomic<bool>* stop,
         const std::string& live_dir)
        : work(dir), views(v), config(c), cancel(stop),
          width(c.match.high_width ? c.match.high_width : c.match.low_width),
          height(c.match.high_height ? c.match.high_height : c.match.low_height),
          preview_dir(live_dir) {
        config.validate();
        config.image_cache_bytes = c.resolved_image_cache_bytes();
        config.geometry = c.resolved_geometry();
        // Without the id, so the spacing sample, and with it the automatic voxel, match a run before ids.
        run_records = std::max<uint64_t>(1, config.image_cache_bytes / (8 * (sizeof(Surface) - sizeof(Surface::id))));
        pending_limit = std::max<uint64_t>(sizeof(Record), config.image_cache_bytes / 8);
        const unsigned hardware = std::max(1u, spirula::hardware_threads());
        const unsigned workers = std::min(c.cpu_workers ? (unsigned)c.cpu_workers : hardware, hardware);
        const uint64_t requested = c.matching_space == "source" && c.samples_per_reference ?
            std::min<uint64_t>(c.samples_per_reference, (uint64_t)width * height) : (uint64_t)width * kRows;
        const uint64_t working_bytes = std::max<uint64_t>(sizeof(Record), requested * 128);
        reference_workers = (unsigned)std::min<uint64_t>(workers, std::max<uint64_t>(1, config.image_cache_bytes / 4 / working_bytes));
        reference_workers = (unsigned)std::min<uint64_t>(reference_workers, std::max<size_t>(1, views.size()));
        reference_budget = std::max<uint64_t>(sizeof(Record), config.image_cache_bytes / 4 / reference_workers);
        reference_share = std::max<uint64_t>(reference_budget, config.image_cache_bytes / 4);
        tile_rows = (height + kRows - 1) / kRows;
        tile_records.assign(views.size() * (size_t)tile_rows, 0);
        stats.refinement_workers = reference_workers;
        // The thread adding pairs works too, so the pool holds the rest. Rows wait in memory
        // for their turn to be appended: a quarter of the pending-tile share bounds a batch.
        pool = std::make_unique<WorkerPool>(std::max(1u, workers - 1));
        const uint64_t row_bytes = 2 * sizeof(Record) * (((uint64_t)width + config.stride - 1) / config.stride);
        row_batch = (size_t)std::clamp<uint64_t>(pending_limit / 4 / row_bytes, 1, 4ull * workers);
        completed.resize(views.size());
        for (const auto& view : views) view.validate();
        fs::create_directories(work);
        two_image_rule = config.two_image_active();
        keep_tracks = two_image_rule || config.reprojection_check;
        support_geometry = config.geometry;
        if (two_image_rule) support_geometry.min_source_images = 2;
        // Sized by the views, never by the budget: a budget must not change the cloud.
        if (two_image_rule && config.free_space_test) {
            free_space = std::make_unique<FreeSpaceGrid>(views);
            stats.free_space_bytes = free_space->bytes();
        }
        if (two_image_rule) {
            two_image_output.open(work / "two-image.bin", std::ios::binary | std::ios::trunc, disk_io_buffer_bytes(config.image_cache_bytes));
            error_output.open(work / "long-track-errors.bin", std::ios::binary | std::ios::trunc, disk_io_buffer_bytes(config.image_cache_bytes));
        }
        if (config.reprojection_check) {
            observation_output.open(work / "observations.bin", std::ios::binary | std::ios::trunc, disk_io_buffer_bytes(config.image_cache_bytes));
            range_output.open(work / "observation-ranges.bin", std::ios::binary | std::ios::trunc, disk_io_buffer_bytes(config.image_cache_bytes));
        }
        if ((two_image_rule && (!two_image_output || !error_output)) ||
            (config.reprojection_check && (!observation_output || !range_output)))
            throw std::runtime_error("cannot open dense point observations in " + quoted_path(work) + ": " + io_error_text());
        surface_output.open(work / "surfaces.bin", std::ios::binary | std::ios::trunc, disk_io_buffer_bytes(config.image_cache_bytes));
        if (!surface_output) throw std::runtime_error("cannot open " + quoted_path(work / "surfaces.bin") + ": " + io_error_text());
        open_preview("filtered");
    }

    ~Impl() { abandoned = true; pool.reset(); }

    void check() const {
        if (abandoned || (cancel && cancel->load())) throw std::runtime_error("dense processing cancelled");
    }

    fs::path tile(uint32_t view, int row) const {
        return work / ("observations-" + std::to_string(view) + "-" + std::to_string(row) + ".bin");
    }

    void append(uint32_t view, const Record& r) {
        if (!restored.empty() && restored[view]) return;
        if (completed.at(view)) throw std::runtime_error("dense reference was completed before its last pair");
        pending[std::make_pair(view, (int)(r.pixel / width) / kRows)].push_back(r);
        pending_bytes += sizeof r;
        if (pending_bytes >= pending_limit) flush();
    }

    void flush() {
        for (auto& [key, records] : pending) {
            if (records.empty()) continue;
            const auto path = tile(key.first, key.second);
            std::ofstream stream(path, std::ios::binary | std::ios::app);
            stream.write(reinterpret_cast<const char*>(records.data()), (std::streamsize)(records.size() * sizeof(Record)));
            if (!stream) throw_write_failure(path, records.size() * sizeof(Record), errno);
            tile_records[(size_t)key.first * tile_rows + key.second] += records.size();
        }
        pending.clear();
        pending_bytes = 0;
    }

    fs::path kept_file(uint32_t v, const char* kind) const {
        return kept_dir / (std::string(kind) + "-" + std::to_string(v) + ".bin");
    }

    void keep_references(const fs::path& directory, uint64_t reserve) {
        kept_dir = directory; kept_reserve = reserve;
        fs::create_directories(kept_dir);
        restored.assign(views.size(), 0); kept_references.assign(views.size(), {});
        for (uint32_t v = 0; v < views.size(); ++v) {
            std::ifstream input(kept_file(v, "done"), std::ios::binary);
            KeptReference kept;
            if (!input.read(reinterpret_cast<char*>(&kept), sizeof kept) || std::memcmp(kept.magic, kKeptMagic, sizeof kKeptMagic)) continue;
            std::error_code error;
            if (fs::file_size(kept_file(v, "reference"), error) != kept.surfaces * sizeof(RefinedSurface) || error) continue;
            if (keep_tracks && (fs::file_size(kept_file(v, "tracks"), error) != kept.tracks * sizeof(TrackObservation) || error)) continue;
            restored[v] = 1; kept_references[v] = kept;
        }
        // A reference is kept only after each of its pairs was logged, so a torn last entry is no loss.
        const auto log = kept_dir / "pairs.log";
        {
            std::ifstream input(log, std::ios::binary);
            KeptPair pair;
            while (input.read(reinterpret_cast<char*>(&pair), sizeof pair)) kept_pairs[{pair.a, pair.b}] = pair;
        }
        std::error_code error;
        const auto bytes = fs::exists(log, error) ? fs::file_size(log, error) : 0;
        if (!error && bytes % sizeof(KeptPair)) fs::resize_file(log, bytes - bytes % sizeof(KeptPair), error);
        pair_log.open(log, std::ios::binary | std::ios::app);
        if (!pair_log) throw std::runtime_error("cannot write dense pair log " + quoted_path(log) + ": " + io_error_text());
    }

    // Kept results only serve a resumed run, so a nearly full disk stops collecting them.
    bool kept_has_room() const {
        std::error_code error;
        const auto space = fs::space(kept_dir, error);
        return !error && space.available > kept_reserve + std::max<uint64_t>(4ull << 30, space.capacity / 20);
    }

    bool pair_restored(uint32_t a, uint32_t b) const {
        return !restored.empty() && restored[a] && (config.matching_space == "source" || restored[b]) && kept_pairs.count({a, b});
    }

    void count(const KeptPair& pair) {
        stats.tested += pair.tested; stats.masked += pair.masked; stats.low_overlap += pair.low_overlap;
        stats.cycle += pair.cycle; stats.geometry += pair.geometry; stats.triangulated += pair.triangulated;
    }

    void skip_pair(uint32_t a, uint32_t b) {
        if (!pair_restored(a, b)) throw std::runtime_error("dense pair has no kept result to skip to");
        count(kept_pairs.at({a, b})); ++stats.restored_pairs;
    }

    void add_pair(uint32_t a, uint32_t b, const ViewPixels& pa, const ViewPixels& pb, const roma::PairPrediction& prediction) {
        const bool source = config.matching_space == "source";
        const bool reverse_anchor = prediction.backward.width == 0 && !source, second = prediction.backward.width && !source;
        // A pair an interrupted run finished keeps its counters; only views without a kept result need its rows again.
        const auto logged = kept_pairs.find({a, b});
        const bool known = logged != kept_pairs.end();
        const KeptPair before{a, b, stats.tested, stats.masked, stats.low_overlap, stats.cycle, stats.geometry, stats.triangulated};
        const bool has_a = !restored.empty() && restored[a], has_b = !restored.empty() && restored[b];
        if (!known || !has_a || (reverse_anchor && !has_b)) direction(a, b, pa, pb, prediction.forward, prediction.backward, reverse_anchor);
        if (second && (!known || !has_b)) direction(b, a, pb, pa, prediction.backward, prediction.forward, false);
        if (known) {
            stats.tested = before.tested; stats.masked = before.masked; stats.low_overlap = before.low_overlap;
            stats.cycle = before.cycle; stats.geometry = before.geometry; stats.triangulated = before.triangulated;
            count(logged->second);
        } else if (pair_log.is_open()) {
            const KeptPair pair{a, b, stats.tested - before.tested, stats.masked - before.masked, stats.low_overlap - before.low_overlap,
                                stats.cycle - before.cycle, stats.geometry - before.geometry, stats.triangulated - before.triangulated};
            pair_log.write(reinterpret_cast<const char*>(&pair), sizeof pair); pair_log.flush();
            if (!pair_log) throw_write_failure(kept_dir / "pairs.log", sizeof pair, errno);
        }
    }

    void open_preview(const char* phase) {
        if (preview_dir.empty() || !preview.error.empty()) return;
        preview_stream.close();
        preview_stream.clear();
        preview.file = work.filename().string() + "-" + phase + ".points";
        preview.points = 0;
        preview.provisional = std::string(phase) == "observations";
        preview.filtered = std::string(phase) == "filtered";
        std::error_code error;
        fs::create_directories(preview_dir, error);
        preview_stream.open(preview_dir / preview.file, std::ios::binary | std::ios::trunc, disk_io_buffer_bytes(config.image_cache_bytes));
        if (!preview_stream) preview.error = "cannot open dense point checkpoint";
    }

    void remember(const double point[3], const float color[3]) {
        if (preview_dir.empty() || !preview.error.empty()) return;
        float xyz[3]; uint8_t rgb[3];
        for (int c = 0; c < 3; ++c) {
            xyz[c] = (float)point[c];
            rgb[c] = (uint8_t)std::lround(std::clamp(color[c], 0.f, 1.f) * 255);
        }
        preview_stream.write(reinterpret_cast<const char*>(xyz), sizeof xyz);
        preview_stream.write(reinterpret_cast<const char*>(rgb), sizeof rgb);
        if (preview_stream) ++preview.points;
        else preview.error = "cannot write dense point checkpoint";
    }

    void reset_preview() { open_preview("final"); }

    void direction(uint32_t a, uint32_t b, const ViewPixels& pa, const ViewPixels& pb,
                   const roma::Prediction& prediction, const roma::Prediction& reverse, bool reverse_anchor) {
        if (prediction.width != width || prediction.height != height ||
            prediction.warp.size() != (size_t)width * height * 2 ||
            prediction.overlap.size() != (size_t)width * height || prediction.precision.size() != (size_t)width * height * 3)
            throw std::runtime_error("dense prediction dimensions do not match resolved settings");
        const size_t total = ((size_t)height + config.stride - 1) / config.stride;
        // Rows are matched on every thread and appended in row order, so the tiles do not depend on the thread count.
        for (size_t first = 0; first < total; first += row_batch) {
            check();
            const size_t count = std::min(row_batch, total - first);
            if (rows.size() < count) rows.resize(count);
            pool->run(count, [&](size_t i) {
                direction_row(a, b, pa, pb, prediction, reverse, reverse_anchor, (int)(first + i) * config.stride, rows[i]);
            });
            for (size_t i = 0; i < count; ++i) {
                const auto& row = rows[i];
                stats.tested += row.tested; stats.low_overlap += row.low_overlap; stats.masked += row.masked;
                stats.cycle += row.cycle; stats.geometry += row.geometry; stats.triangulated += row.triangulated;
                for (const auto& r : row.forward) append(a, r);
                for (const auto& r : row.reverse) append(b, r);
            }
        }
    }

    void direction_row(uint32_t a, uint32_t b, const ViewPixels& pa, const ViewPixels& pb, const roma::Prediction& prediction,
                       const roma::Prediction& reverse, bool reverse_anchor, int y, RowRecords& out) const {
        out.forward.clear(); out.reverse.clear();
        out.tested = out.low_overlap = out.masked = out.cycle = out.geometry = out.triangulated = 0;
        check();
        const View& va = views.at(a), &vb = views.at(b);
        const bool periodic_a = camhost::full_longitude(va.camera), periodic_b = camhost::full_longitude(vb.camera);
        for (int x = 0; x < width; x += config.stride) {
            const size_t i = (size_t)y * width + x;
            ++out.tested;
            const float overlap = prediction.overlap[i];
            if (!std::isfinite(overlap) || overlap < config.min_overlap || overlap <= 0 || overlap > 1) { ++out.low_overlap; continue; }
            const double ax = (x + 0.5) * pa.width / width, ay = (y + 0.5) * pa.height / height;
            double tx = (prediction.warp[i * 2] + 1.0) * 0.5 * width;
            const double ty = (prediction.warp[i * 2 + 1] + 1.0) * 0.5 * height;
            double target[2] = {tx * pb.width / width,ty * pb.height / height};
            if (!camhost::normalize_pixel(vb.camera,target)) { ++out.masked; continue; }
            const double bx = target[0], by = target[1]; tx = bx * width / pb.width;
            if (!kept(pa,ax,ay,periodic_a) || !kept(pb,bx,by,periodic_b)) { ++out.masked; continue; }
            if (config.effective_cycle_check()) {
                float warp[2], probability;
                if (reverse.width != width || reverse.height != height ||
                    !sample(reverse.warp.data(),width,height,2,tx,ty,warp,periodic_b,periodic_a) ||
                    !sample(reverse.overlap.data(),width,height,1,tx,ty,&probability,periodic_b) || probability < config.min_overlap) {
                    ++out.cycle; continue;
                }
                const auto delta = pixel_residual(va,{(warp[0] + 1) * 0.5 * pa.width,(warp[1] + 1) * 0.5 * pa.height},{ax,ay});
                if (std::hypot(delta.x * width / pa.width,delta.y * height / pa.height) > config.max_cycle_error) {
                    ++out.cycle; continue;
                }
            }
            const double sx = (double)width / pb.width, sy = (double)height / pb.height;
            const float* p = &prediction.precision[i * 3];
            Observation oa{&va, {ax, ay}, overlap}, ob{&vb, {bx, by}, overlap, p[0] * sx * sx, p[1] * sx * sy, p[2] * sy * sy};
            if (config.matching_space == "source" && (!valid_observation(oa) || !valid_observation(ob))) {
                ++out.geometry; continue;
            }
            sfm::Vec3 point;
            if (config.matching_space != "source" && !triangulate(oa, ob, config.geometry, point)) { ++out.geometry; continue; }
            Record r;
            r.pixel = (uint32_t)i; r.target = b;
            r.anchor[0] = ax; r.anchor[1] = ay; r.target_pixel[0] = bx; r.target_pixel[1] = by;
            store(r.point, point); r.overlap = overlap;
            r.precision[0] = (float)ob.precision_xx; r.precision[1] = (float)ob.precision_xy; r.precision[2] = (float)ob.precision_yy;
            if (!sample(pa.rgb.data(),pa.width,pa.height,3,ax,ay,r.color,periodic_a) ||
                !sample(pb.rgb.data(),pb.width,pb.height,3,bx,by,r.color + 3,periodic_b)) { ++out.masked; continue; }
            out.forward.push_back(r);
            if (config.matching_space != "source") ++out.triangulated;
            if (reverse_anchor) {
                r.pixel = (uint32_t)((int)std::floor(ty) * width + (int)std::floor(tx)); r.target = a;
                std::swap(r.anchor[0], r.target_pixel[0]); std::swap(r.anchor[1], r.target_pixel[1]);
                r.precision[0] = r.precision[2] = 1; r.precision[1] = 0;
                for (int k = 0; k < 3; ++k) std::swap(r.color[k], r.color[k + 3]);
                out.reverse.push_back(r);
            }
        }
    }

    // A reference's per-pixel working arrays, reused from pixel to pixel instead of allocated for each.
    struct RefineScratch {
        DiskArray<Record> candidates;
        DiskArray<int64_t> sources;
        DiskArray<SourceRecord> ranked;
        DiskArray<Observation> observations;
        DiskArray<std::array<float,3>> colors;
        DiskArray<uint32_t> retained;
        std::vector<const View*> others;
        RefineScratch(const fs::path& work, uint32_t reference, uint64_t budget)
            : candidates(work / ("candidates-" + std::to_string(reference) + ".bin"), budget / 8),
              sources(work / ("cluster-sources-" + std::to_string(reference) + ".bin"), budget / 16),
              ranked(work / ("support-ranked-" + std::to_string(reference) + ".bin"), budget / 8),
              observations(work / ("point-observations-" + std::to_string(reference) + ".bin"), budget / 8),
              colors(work / ("point-colors-" + std::to_string(reference) + ".bin"), budget / 32),
              retained(work / ("point-retained-" + std::to_string(reference) + ".bin"), budget / 32) {}
    };

    bool refine(uint32_t reference, const DiskArray<Record>& input_records, Surface& surface, double& spacing,
                std::vector<TrackObservation>& track, double& error, ReconstructionStatistics& statistics, uint64_t budget,
                RefineScratch& scratch) {
        const View& view = views[reference];
        sfm::Vec3 reference_ray;
        if (input_records.empty() || (view.source_camera &&
            !bearing(view, {input_records.front().anchor[0], input_records.front().anchor[1]}, reference_ray))) return false;
        // A wide lens spends few matcher cells per radian, so its depths scatter by more
        // than the relative band; whether the point explains the target pixel is model-independent.
        auto consistent = [&](const sfm::Vec3& point, const Record& r) {
            if (!view.source_camera)
                return depth_consistent(view, point, vector(r.point), config.geometry.max_relative_depth_error);
            const Observation target{&views[r.target], {r.target_pixel[0], r.target_pixel[1]}};
            return depth(view, point, &reference_ray) > 0 &&
                reprojection_error(target, point) <= 2 * config.geometry.max_reprojection_error;
        };
        auto& candidates = scratch.candidates; candidates.clear();
        if (config.matching_space == "source") {
            for (auto record : input_records) {
                check();
                sfm::Vec3 point;
                const Observation a{&view, {record.anchor[0],record.anchor[1]}, record.overlap};
                const Observation b{&views[record.target], {record.target_pixel[0],record.target_pixel[1]}, record.overlap,
                                    record.precision[0],record.precision[1],record.precision[2]};
                if (!triangulate(a, b, config.geometry, point)) { ++statistics.geometry; continue; }
                store(record.point, point); candidates.push_back(record); ++statistics.triangulated;
            }
        }
        const auto& records = config.matching_space == "source" ? candidates : input_records;
        if (records.empty()) return false;
        size_t best = 0, best_count = 0;
        auto& sources = scratch.sources;
        for (size_t i = 0; i < records.size(); ++i) {
            check();
            sources.clear(); sources.push_back(view.source_image);
            const sfm::Vec3 point = vector(records[i].point);
            for (const auto& record : records) {
                check();
                if (consistent(point, record))
                    sources.push_back(views[record.target].source_image);
            }
            sources.sort(std::less<int64_t>{},budget / 8,[&] { check(); });
            size_t count = 0; int64_t previous = -1;
            for (const auto source : sources) if (source != previous) { ++count; previous = source; }
            if (count > best_count) { best_count = count; best = i; }
        }
        if (best_count < (size_t)support_geometry.min_source_images) { ++statistics.insufficient_support; return false; }
        const Record seed = records[best];
        auto& ranked = scratch.ranked; ranked.clear();
        auto anchor = seed; anchor.target = reference;
        anchor.target_pixel[0] = seed.anchor[0]; anchor.target_pixel[1] = seed.anchor[1];
        anchor.precision[0] = anchor.precision[2] = 1; anchor.precision[1] = 0;
        for (int c = 0; c < 3; ++c) anchor.color[c + 3] = seed.color[c];
        ranked.push_back({view.source_image,anchor});
        for (const auto& r : records) {
            check();
            if (!consistent(vector(seed.point), r)) continue;
            sfm::Vec2 projected;
            if (!project(view, vector(r.point), projected)) continue;
            const auto residual = pixel_residual(view, projected, {seed.anchor[0],seed.anchor[1]});
            if (residual_length(view, residual) > config.geometry.max_reprojection_error) continue;
            const auto id = views[r.target].source_image;
            if (id != view.source_image) ranked.push_back({id,r});
        }
        ranked.sort([](const SourceRecord& a,const SourceRecord& b) {
            return a.source != b.source ? a.source < b.source : a.record.overlap > b.record.overlap;
        },budget / 8,[&] { check(); });
        auto& observations = scratch.observations; observations.clear();
        auto& colors = scratch.colors; colors.clear();
        uint32_t reference_index = 0;
        sfm::Vec3 initial{}; double total = 0; int64_t previous = -1;
        for (const auto source_record : ranked) {
            check();
            const auto id = source_record.source; const auto& r = source_record.record;
            if (id == previous) continue;
            previous = id;
            if (id == view.source_image) reference_index = (uint32_t)observations.size();
            observations.push_back({&views[r.target], {r.target_pixel[0], r.target_pixel[1]}, r.overlap,
                                    r.precision[0], r.precision[1], r.precision[2]});
            colors.push_back({r.color[3], r.color[4], r.color[5]});
            if (id == view.source_image) continue;
            const auto* ptr = &r;
            sfm::Vec2 a, b;
            if (!project(view, vector(ptr->point), a) || !project(views[ptr->target], vector(ptr->point), b)) continue;
            const auto da = pixel_residual(view, a, {ptr->anchor[0],ptr->anchor[1]});
            const auto db = pixel_residual(views[ptr->target], b, {ptr->target_pixel[0],ptr->target_pixel[1]});
            const double weight = 1 / std::max(1e-8, std::max(residual_length(view, da), residual_length(views[ptr->target], db)));
            initial = initial + vector(ptr->point) * weight; total += weight;
        }
        PointEstimate result;
        auto& retained = scratch.retained;
        if (!refine_unique_point(config.matching_space == "source" && total > 0 ? initial * (1 / total) : vector(seed.point),
                                 observations,support_geometry,retained,result,[&] { check(); })) {
            ++statistics.insufficient_support; return false;
        }
        bool retained_reference = false;
        for (const auto index : retained) retained_reference |= index == reference_index;
        if (!retained_reference) { ++statistics.insufficient_support; return false; }
        track.clear();
        auto& others = scratch.others; others.clear();
        for (const auto index : retained) {
            const auto o = observations[index];
            track.push_back({(uint32_t)(o.view - views.data()), {(float)o.pixel.x, (float)o.pixel.y}});
            if (o.view->source_image != view.source_image) others.push_back(o.view);
        }
        double bar = plan.depth_precision;
        if (two_image_rule && plan.two_image_depth_precision > 0) {
            std::vector<int64_t> sources{view.source_image};
            for (const View* other : others) sources.push_back(other->source_image);
            std::sort(sources.begin(),sources.end());
            if (std::unique(sources.begin(),sources.end()) - sources.begin() == 2) bar = plan.two_image_depth_precision;
        }
        if (bar > 0 && !(best_depth_per_cell(result.position, view, others, width, height) <= bar)) {
            ++statistics.imprecise; return false;
        }
        error = result.max_reprojection_error;
        store(surface.point, result.position);
        surface.support = (uint32_t)retained.size();
        double weight = 0;
        for (uint32_t i : retained) {
            weight += observations[i].overlap;
            for (int c = 0; c < 3; ++c) surface.color[c] += (float)(observations[i].overlap * colors[i][c]);
        }
        for (float& c : surface.color) c /= (float)weight;
        const double z = depth(view, result.position, view.source_camera ? &reference_ray : nullptr);
        spacing = z * config.stride * std::sqrt((double)view.camera.width * view.camera.height /
                  ((double)width * height * view.camera.fx * view.camera.fy));
        if (view.source_camera) {
            sfm::Vec3 ray, rx, ry;
            const sfm::Vec2 px{seed.anchor[0],seed.anchor[1]};
            const double dx = (double)view.camera.width * config.stride / width;
            const double dy = (double)view.camera.height * config.stride / height;
            if (!bearing(view, px, ray)) return false;
            const bool has_x = bearing(view, {px.x + dx <= view.camera.width ? px.x + dx : px.x - dx, px.y}, rx);
            const bool has_y = bearing(view, {px.x, px.y + dy <= view.camera.height ? px.y + dy : px.y - dy}, ry);
            spacing = z * (has_x && has_y ? std::sqrt((ray - rx).norm() * (ray - ry).norm()) :
                            has_x ? (ray - rx).norm() : has_y ? (ray - ry).norm() : 0);
        }
        surface.radius = z * config.geometry.max_relative_depth_error;
        ++statistics.refined;
        return true;
    }

    // A reference's two sort buffers, mapped once for its largest tile and reused by every tile.
    struct TileBuffers {
        detail::RecordBuffer<Record> run, scratch;
        explicit TileBuffers(size_t records) : run(records), scratch(records) {}
    };

    // Twice the bytes of the reference's largest tile: a sort's run and its scratch.
    uint64_t sort_need(uint32_t reference) const {
        const auto first = tile_records.begin() + (size_t)reference * tile_rows;
        return 2 * sizeof(Record) * *std::max_element(first, first + tile_rows);
    }

    // With `memory`, a tile is read once and sorted there; `keep` writes the sorted copy for a
    // second visit. Without it, or for a tile that outgrew the buffers, the sort goes through files.
    void visit_tile(uint32_t reference, int row, uint64_t budget, uint64_t sort_budget, TileBuffers* memory, bool keep,
                    ReconstructionStatistics& statistics, const std::function<void(uint32_t,const DiskArray<Record>&)>& consume) {
        const auto source = tile(reference, row);
        const auto ordered = source.string() + ".ordered";
        auto compare = [](const Record& a, const Record& b) {
            return std::tie(a.pixel,a.target,a.anchor[0],a.anchor[1]) < std::tie(b.pixel,b.target,b.anchor[0],b.anchor[1]);
        };
        DiskArray<Record> records(work / ("support-" + std::to_string(reference) + ".bin"), budget / 4);
        auto publish = [&] { if (!records.empty()) { check(); consume(records.front().pixel,records); records.clear(); } };
        auto add = [&](const Record& record) {
            if (!records.empty() && records.front().pixel != record.pixel) publish();
            records.push_back(record);
        };
        std::error_code absent;
        const uint64_t bytes = memory ? fs::file_size(source, absent) : 0;
        if (memory && !absent && bytes && bytes / sizeof(Record) <= memory->run.capacity()) {
            if (bytes % sizeof(Record)) throw std::runtime_error("truncated dense intermediate");
            const size_t count = (size_t)(bytes / sizeof(Record));
            {
                BufferedInputFile input;
                open_disk_file(input, source, std::ios::binary, disk_io_buffer_bytes(budget), "dense tile");
                input.read(reinterpret_cast<char*>(memory->run.data()), (std::streamsize)bytes);
                if ((uint64_t)input.gcount() != bytes) throw std::runtime_error("truncated dense intermediate");
            }
            fs::remove(source);
            const std::function<void(Record&)> unchanged;
            const Record* sorted = detail::sort_run(memory->run.data(), count, memory->scratch, 1, compare, unchanged);
            ++statistics.memory_tiles;
            if (keep) {
                BufferedOutputFile output;
                open_disk_file(output, ordered, std::ios::binary | std::ios::trunc, disk_io_buffer_bytes(budget), "dense tile");
                output.write(reinterpret_cast<const char*>(sorted), (std::streamsize)bytes);
                if (!output) throw_write_failure(ordered, bytes, errno);
                flush_disk_output(output);
            }
            for (size_t i = 0; i < count; ++i) add(sorted[i]);
            publish();
            return;
        }
        if (!fs::exists(source) && !fs::exists(ordered)) return;
        if (!fs::exists(ordered)) {
            // A tile is a few runs of a worker's share; four at once merges them in one pass, and
            // keeps a machine's workers within its open-file limit.
            // The sorted copy replaces the tile, so a reference never holds its observations twice.
            external_sort<Record>(source, ordered, sort_budget, compare, [&] { check(); }, {}, SortOptions{1, 4, true});
            ++statistics.disk_tiles;
        }
        BufferedInputFile input(ordered,std::ios::binary, disk_io_buffer_bytes(budget));
        Record record;
        while (read_disk_record(input,record)) add(record);
        publish();
    }

    // `sort_share` is the memory this reference was granted for sorting a tile, beyond `reference_budget`.
    ReferenceResult refine_reference(uint32_t v, uint64_t sort_share) {
        const auto started = std::chrono::steady_clock::now();
        ReferenceResult result{work / ("reference-" + std::to_string(v) + ".bin"), work / ("reference-tracks-" + std::to_string(v) + ".bin")};
        result.kept = !kept_dir.empty() && kept_has_room();
        const fs::path final_file = kept_file(v, "reference"), final_tracks = kept_file(v, "tracks");
        if (result.kept) { result.file = final_file.string() + ".part"; result.tracks = final_tracks.string() + ".part"; }
        const uint64_t requested = std::min<uint64_t>(config.samples_per_reference, (uint64_t)width * height);
        std::set<uint32_t> selected;
        BufferedInputFile disk_selection;
        uint32_t selection_pixel = 0; bool selection_available = false;
        // The selection below reads every tile before refinement does, so its sorted tiles are kept.
        const bool selecting = config.matching_space == "source" && requested;
        const uint64_t need = sort_need(v), sort_budget = std::max(reference_budget / 2, sort_share);
        std::unique_ptr<TileBuffers> memory;
        if (need && need <= sort_budget) memory = std::make_unique<TileBuffers>((size_t)(need / (2 * sizeof(Record))));
        if (selecting) {
            auto visit = [&](const std::function<void(uint32_t,float)>& add) {
                for (int t = 0; t * kRows < height; ++t)
                    visit_tile(v,t,reference_budget,sort_budget,memory.get(),true,result.statistics,[&](uint32_t pixel,const auto& records) {
                        float score = 0; for (const auto& r : records) score = std::max(score,r.overlap);
                        add(pixel,score);
                    });
            };
            const auto seed = sampling_hash(config.sampling_seed ^ views[v].source_image);
            if (requested <= reference_budget / 128) {
                ReferenceSampling sampling(width,height,requested,seed);
                visit([&](auto pixel,auto score) { sampling.add(pixel,score); }); selected = sampling.selected();
            } else {
                ExternalReferenceSampling sampling(work / ("sampling-" + std::to_string(v)),width,height,requested,seed,reference_budget / 2);
                visit([&](auto pixel,auto score) { sampling.add(pixel,score); });
                disk_selection.open(sampling.selected([&] { check(); }),std::ios::binary, disk_io_buffer_bytes(reference_budget));
                if (!disk_selection) throw std::runtime_error("cannot read dense reference selection");
                selection_available = read_disk_record(disk_selection,selection_pixel);
            }
        }
        DiskArray<RefinedSurface> accepted(work / ("accepted-" + std::to_string(v) + ".bin"), reference_budget / 4);
        DiskArray<TrackObservation> tracks(work / ("tracks-" + std::to_string(v) + ".bin"), reference_budget / 16);
        std::vector<TrackObservation> track;
        RefineScratch scratch(work, v, reference_budget);
        for (int t = 0; t * kRows < height; ++t) {
            visit_tile(v,t,reference_budget,sort_budget,memory.get(),false,result.statistics,[&](uint32_t pixel,const auto& records) {
                if (selecting) {
                    if (disk_selection.is_open()) {
                        while (selection_available && selection_pixel < pixel)
                            selection_available = read_disk_record(disk_selection,selection_pixel);
                        if (!selection_available || selection_pixel != pixel) return;
                    } else if (!selected.count(pixel)) return;
                }
                RefinedSurface p; p.pixel = pixel;
                if (refine(v,records,p.surface,p.spacing,track,p.error,result.statistics,reference_budget,scratch)) {
                    p.track_count = keep_tracks ? (uint32_t)track.size() : 0;
                    if (keep_tracks) for (const auto& o : track) tracks.push_back(o);
                    accepted.push_back(p);
                }
            });
        }
        // `accepted` is in pixel order and each neighbour's pixel only grows with the scan, so a
        // cursor per neighbour reads forward once; a binary search re-read a spilled array for every point.
        uint64_t right = 0, below = 0;
        auto find = [&](uint64_t& cursor, uint32_t pixel, Surface& surface) {
            RefinedSurface candidate;
            for (; cursor < accepted.size(); ++cursor) {
                candidate = accepted[cursor];
                if (candidate.pixel >= pixel) break;
            }
            if (cursor == accepted.size() || candidate.pixel != pixel) return false;
            surface = candidate.surface; return true;
        };
        BufferedOutputFile output(result.file,std::ios::binary | std::ios::trunc, disk_io_buffer_bytes(reference_budget));
        for (auto entry : accepted) {
            check(); auto& p = entry.surface; Surface px, py;
            const auto pixel = entry.pixel;
            if (pixel % width + config.stride < (uint32_t)width && pixel / width + config.stride < (uint32_t)height &&
                find(right,pixel + config.stride,px) && find(below,pixel + width * config.stride,py) &&
                depth_consistent(views[v],vector(p.point),vector(px.point),config.geometry.max_relative_depth_error) &&
                depth_consistent(views[v],vector(p.point),vector(py.point),config.geometry.max_relative_depth_error)) {
                const auto dx = vector(px.point) - vector(p.point), dy = vector(py.point) - vector(p.point);
                const sfm::Vec3 n{dx.y*dy.z-dx.z*dy.y,dx.z*dy.x-dx.x*dy.z,dx.x*dy.y-dx.y*dy.x};
                if (n.norm() > 1e-20) store(p.normal,n.normalized());
            }
            write_disk_record(output,entry);
        }
        flush_disk_output(output);
        output.close();
        if (keep_tracks) {
            BufferedOutputFile track_output(result.tracks,std::ios::binary | std::ios::trunc, disk_io_buffer_bytes(reference_budget));
            for (const auto o : tracks) write_disk_record(track_output,o);
            flush_disk_output(track_output);
        }
        if (result.kept) {
            replace_file(result.file, final_file); result.file = final_file;
            if (keep_tracks) { replace_file(result.tracks, final_tracks); result.tracks = final_tracks; }
            KeptReference kept{{}, accepted.size(), tracks.size(), result.statistics.geometry, result.statistics.triangulated,
                               result.statistics.insufficient_support, result.statistics.imprecise};
            std::memcpy(kept.magic, kKeptMagic, sizeof kKeptMagic);
            const auto done = kept_file(v, "done"), part = fs::path(done.string() + ".part");
            std::ofstream marker(part, std::ios::binary | std::ios::trunc);
            marker.write(reinterpret_cast<const char*>(&kept), sizeof kept); marker.flush();
            if (!marker) throw_write_failure(part, sizeof kept, errno);
            marker.close(); replace_file(part, done);
        }
        // A completed reference's tiles are never read again, and they hold every observation of its pairs.
        for (int t = 0; t * kRows < height; ++t) {
            std::error_code error;
            const auto source = tile(v, t);
            fs::remove(source, error); fs::remove(source.string() + ".ordered", error);
        }
        result.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
        return result;
    }

    void publish_reference(const ReferenceResult& result) {
        stats.geometry += result.statistics.geometry;
        stats.triangulated += result.statistics.triangulated;
        stats.insufficient_support += result.statistics.insufficient_support;
        stats.reference_work_seconds += result.seconds;
        stats.imprecise += result.statistics.imprecise;
        stats.memory_tiles += result.statistics.memory_tiles;
        stats.disk_tiles += result.statistics.disk_tiles;
        {
            BufferedInputFile input(result.file,std::ios::binary, disk_io_buffer_bytes(config.image_cache_bytes)), track_input;
            if (keep_tracks) track_input.open(result.tracks,std::ios::binary, disk_io_buffer_bytes(config.image_cache_bytes));
            if (!input || (keep_tracks && !track_input)) throw std::runtime_error("cannot read refined dense reference");
            RefinedSurface entry; std::vector<TrackObservation> track;
            while (read_disk_record(input,entry)) {
                check();
                read_track(track_input,entry,track);
                const auto sources = track_sources(track);
                if (two_image_rule && sources.size() == 2) {
                    write_disk_record(two_image_output,entry);
                    for (const auto& o : track) write_disk_record(two_image_output,o);
                    ++stats.two_image_candidates;
                    continue;
                }
                if (sources.size() >= 3 && two_image_rule) {
                    write_disk_record(error_output,entry.error); ++long_tracks;
                    if (free_space) free_space->observe(vector(entry.surface.point),sources);
                }
                emit(entry,track);
            }
        }
        if (!result.kept) { fs::remove(result.file); if (keep_tracks) fs::remove(result.tracks); }
        ++published_references;
    }

    void read_track(std::istream& input, const RefinedSurface& entry, std::vector<TrackObservation>& track) {
        track.resize(entry.track_count);
        for (auto& o : track)
            if (!read_disk_record(input,o) || o.view >= views.size()) throw std::runtime_error("truncated dense point track");
    }

    std::vector<int64_t> track_sources(const std::vector<TrackObservation>& track) const {
        std::vector<int64_t> sources;
        for (const auto& o : track) sources.push_back(views[o.view].source_image);
        std::sort(sources.begin(),sources.end());
        sources.erase(std::unique(sources.begin(),sources.end()),sources.end());
        return sources;
    }

    // Quality statistics describe what is published, so a dropped two-image candidate never enters them.
    void emit(RefinedSurface entry, const std::vector<TrackObservation>& track) {
        entry.surface.id = kept_points++; ++stats.refined;
        if (config.reprojection_check) {
            write_disk_record(range_output,ObservationRange{observation_count,track.size()});
            for (const auto& o : track) write_disk_record(observation_output,o);
            observation_count += track.size();
        }
        stats.max_reference_reprojection_error = std::max(stats.max_reference_reprojection_error,entry.error);
        stats.sum_reference_max_reprojection_error += entry.error;
        const uint64_t support = entry.surface.support;
        stats.min_reference_support = stats.min_reference_support ? std::min(stats.min_reference_support,support) : support;
        stats.max_reference_support = std::max(stats.max_reference_support,support);
        stats.sum_reference_support += support;
        const auto bin = std::min<size_t>(stats.reference_reprojection_histogram.size() - 1,
            (size_t)(entry.error / config.geometry.max_reprojection_error * stats.reference_reprojection_histogram.size()));
        ++stats.reference_reprojection_histogram[bin];
        if (entry.spacing > 0 && std::isfinite(entry.spacing)) {
            if (spacings.size() < run_records) spacings.push_back(entry.spacing);
            else { const auto index = sampling_hash(kept_points) % kept_points; if (index < spacings.size()) spacings[index] = entry.spacing; }
        }
        write_disk_record(surface_output,entry.surface); remember(entry.surface.point,entry.surface.color);
    }

    // Exact, from disk: a sample sized by the budget would let the budget change the cloud.
    double long_track_median() {
        flush_disk_output(error_output); error_output.close();
        const double median = external_median(work / "long-track-errors.bin", long_tracks, config.image_cache_bytes / 8, [&] { check(); });
        fs::remove(work / "long-track-errors.bin");
        return median;
    }

    // The bar is the median error of the run's three-image points, so it waits for every reference.
    void admit_two_image_points() {
        flush_disk_output(two_image_output);
        two_image_output.close();
        stats.two_image_bar = long_track_median();
        BufferedInputFile input(work / "two-image.bin",std::ios::binary, disk_io_buffer_bytes(config.image_cache_bytes));
        struct Candidate { RefinedSurface entry; std::vector<TrackObservation> track; std::vector<int64_t> sources; char verdict = 0; };
        std::vector<Candidate> block;
        const unsigned workers = std::max(1u,std::min(config.cpu_workers ? (unsigned)config.cpu_workers : spirula::hardware_threads(),
                                                      std::max(1u,spirula::hardware_threads())));
        auto judge = [&] {
            std::atomic<size_t> next{0};
            auto work_on = [&] {
                for (size_t i; (i = next.fetch_add(1)) < block.size();) {
                    auto& c = block[i];
                    if (!(c.entry.error <= stats.two_image_bar)) c.verdict = 'e';
                    else if (free_space && free_space->sees_through(vector(c.entry.surface.point),c.sources)) c.verdict = 's';
                    else c.verdict = 'k';
                }
            };
            std::vector<std::future<void>> tasks;
            for (unsigned w = 1; w < workers; ++w) tasks.push_back(std::async(std::launch::async,work_on));
            work_on(); for (auto& t : tasks) t.get();
            for (auto& c : block) {
                if (c.verdict == 'e') ++stats.two_image_over_bar;
                else if (c.verdict == 's') ++stats.seen_through;
                else { ++stats.two_image_admitted; emit(c.entry,c.track); }
            }
            block.clear();
        };
        Candidate c;
        while (read_disk_record(input,c.entry)) {
            check();
            read_track(input,c.entry,c.track);
            c.sources = track_sources(c.track);
            block.push_back(c);
            if (block.size() == 65536) judge();
        }
        judge();
        input.close(); fs::remove(work / "two-image.bin");
    }

    void drain_references(bool wait) {
        while (!references.empty()) {
            if (!wait && references.front().wait_for(std::chrono::seconds(0)) != std::future_status::ready) break;
            auto result = references.front().get(); references.pop_front(); publish_reference(result);
            if (wait) break;
        }
    }

    void complete_reference(uint32_t v, bool background = false) {
        if (v >= views.size() || completed[v]) throw std::runtime_error("invalid or repeated dense reference completion");
        flush(); completed[v] = true;
        if (!restored.empty() && restored[v]) {
            const auto& kept = kept_references[v];
            ReferenceResult result{kept_file(v, "reference"), kept_file(v, "tracks")};
            result.kept = true;
            result.statistics.geometry = kept.geometry; result.statistics.triangulated = kept.triangulated;
            result.statistics.insufficient_support = kept.insufficient_support; result.statistics.imprecise = kept.imprecise;
            ++stats.restored_references;
            // Through the same queue as the others, so points are published in the order of an uninterrupted run.
            std::promise<ReferenceResult> ready; ready.set_value(std::move(result));
            references.push_back(ready.get_future());
            if (!background) while (!references.empty()) drain_references(true);
            else drain_references(false);
        } else if (!background) {
            while (!references.empty()) drain_references(true);
            publish_reference(refine_reference(v, reference_share - reference_budget));
        } else {
            // Results are published in order, so a slow reference holds back those behind it. They wait
            // on disk; only past four times the workers does this thread wait for the slow one.
            while (references.size() >= 4 * (size_t)reference_workers) drain_references(true);
            // Each reference is granted its arrays and room to sort its largest tile in memory, so as
            // many run at once as the share holds. One whose tile cannot fit sorts through files, on
            // half its budget as before, and so does not hold the others back.
            const uint64_t need = sort_need(v);
            const uint64_t granted = reference_budget + (reference_budget + need <= reference_share ? need : reference_budget / 2);
            {
                std::unique_lock<std::mutex> lock(refining_mutex);
                refining_changed.wait(lock, [&] {
                    return refining < reference_workers && (!refining || refining_bytes + granted <= reference_share);
                });
                ++refining; refining_bytes += granted;
            }
            references.push_back(pool->submit([this,v,granted] {
                struct Finished {
                    Impl& impl; uint64_t granted;
                    ~Finished() {
                        { std::lock_guard<std::mutex> lock(impl.refining_mutex); --impl.refining; impl.refining_bytes -= granted; }
                        impl.refining_changed.notify_all();
                    }
                } finished{*this, granted};
                return refine_reference(v, granted - reference_budget);
            }));
            drain_references(false);
        }
    }

    void surfaces(const DenseProgress& progress) {
        for (uint32_t v = 0; v < views.size(); ++v) {
            if (!completed[v]) complete_reference(v,true);
            if (progress) progress("refine",published_references,views.size());
        }
        while (!references.empty()) { drain_references(true); if (progress) progress("refine",published_references,views.size()); }
        if (two_image_rule) admit_two_image_points();
        if (config.reprojection_check) {
            flush_disk_output(observation_output); flush_disk_output(range_output);
            observation_output.close(); range_output.close();
        }
        flush_disk_output(surface_output);
        surface_output.close();
        if (!kept_points) throw std::runtime_error("dense filtering produced no points; check overlap, baseline, masks and distinct-image support");
        if (config.voxel_size > 0) stats.resolved_voxel_size = config.voxel_size;
        else {
            if (spacings.empty()) throw std::runtime_error("cannot determine dense point spacing");
            const auto median = spacings.begin() + spacings.size() / 2;
            std::nth_element(spacings.begin(), median, spacings.end());
            stats.resolved_voxel_size = *median;
        }
        std::vector<double>().swap(spacings);
    }

    void fuse(const std::string& ply, const ParsedDataset& dataset, const DenseProgress& progress) {
        const auto fused = work / "fused.bin";
        // Fusion's sort needs the surfaces once more. Stopping here, with what is short and where,
        // beats a failed write an hour in; with kept references the next run is back here in minutes.
        std::error_code space_error;
        const uint64_t need = fusion_disk_bytes(fs::file_size(work / "surfaces.bin"));
        const auto room = fs::space(work, space_error);
        if (!space_error && room.available < need)
            throw std::runtime_error("dense fusion needs about " + byte_text(need) + " of free space in " + quoted_path(work) +
                " and its volume has " + byte_text(room.available) + "; free space there and run again" +
                (kept_dir.empty() ? "" : " (the references already kept are not refined again)") +
                ", or move the cache folder to a larger volume and set temp_dir to it");
        const auto result = fuse_surfaces(work / "surfaces.bin",fused,work,stats.resolved_voxel_size,
            config.image_cache_bytes,(unsigned)config.cpu_workers,[&] { check(); },
            [&](uint64_t done,uint64_t total) { if (progress) progress("fuse",done,total); },true);
        stats.fused = result.surfaces;
        stats.fusion_workers = result.workers; stats.fusion_partitions = result.partitions;
        stats.fusion_boundary_candidates = result.boundary_candidates;
        const uint64_t records = drop_far_isolated(fused, dataset);
        BufferedOutputFile exported_ids;
        if (config.reprojection_check) exported_ids.open(work / "exported-ids.bin", std::ios::binary | std::ios::trunc, disk_io_buffer_bytes(config.image_cache_bytes));
        PointCloudWriter writer(ply, PlyCoordinates::Float64);
        reset_preview();
        if (!config.remove_outliers) {
            BufferedInputFile input(fused,std::ios::binary, disk_io_buffer_bytes(config.image_cache_bytes)); Surface p;
            uint64_t read = 0;
            while (read_disk_record(input,p)) {
                check();
                if (progress && ++read % 65536 == 0) progress("export",read,records);
                if (config.point_limit && writer.count() >= config.point_limit) continue;
                double raw[3], xyz[3];
                for (int c = 0; c < 3; ++c) raw[c] = p.point[c] + dataset.center[c];
                for (int c = 0; c < 3; ++c) {
                    xyz[c] = dataset.raw_to_file[c * 4 + 3];
                    for (int k = 0; k < 3; ++k) xyz[c] += dataset.raw_to_file[c * 4 + k] * raw[k];
                }
                uint8_t rgb[3];
                for (int c = 0; c < 3; ++c) rgb[c] = (uint8_t)std::lround(std::clamp(p.color[c], 0.f, 1.f) * 255);
                writer.append(xyz, rgb); if (exported_ids.is_open()) write_disk_record(exported_ids, p.id);
                remember(p.point, p.color);
            }
        }
        if (config.remove_outliers) {
            if (records > INT32_MAX) throw std::runtime_error("dense exact outlier index exceeds its int32 address range");
            const uint64_t index_bytes = records * (4 * sizeof(float) + sizeof(int32_t) + sizeof(uint8_t));
            const int neighbors = (int)std::min<uint64_t>(config.outlier_neighbors, records - 1);
            const uint64_t query_bytes = (uint64_t)neighbors * sizeof(float);
            const uint64_t required = index_bytes + query_bytes;
            if (required > config.image_cache_bytes)
                throw std::runtime_error("dense exact outlier filtering requires " + std::to_string(required) +
                    " bytes; host cache budget is " + std::to_string(config.image_cache_bytes) + " bytes");
            const unsigned hardware = std::max(1u, spirula::hardware_threads());
            const unsigned workers = (unsigned)std::min<uint64_t>(std::min(config.cpu_workers ? (unsigned)config.cpu_workers : hardware, hardware),
                std::min<uint64_t>((records + 255) / 256, std::max<uint64_t>(1,(config.image_cache_bytes - index_bytes) / std::max<uint64_t>(1,query_bytes))));
            BufferedInputFile input(work / "fused.bin", std::ios::binary, disk_io_buffer_bytes(config.image_cache_bytes));
            std::vector<float> xyz;
            xyz.reserve((size_t)records * 3);
            sfm::Vec3 origin;
            Surface p;
            while (read_disk_record(input, p)) {
                if (xyz.empty()) origin = vector(p.point);
                const auto delta = vector(p.point) - origin;
                for (double coordinate : {delta.x, delta.y, delta.z}) {
                    if (!std::isfinite((float)coordinate)) throw std::runtime_error("dense outlier query exceeds coordinate range");
                    xyz.push_back((float)coordinate);
                }
            }
            knn::KdTree3 tree(xyz.data(), (int64_t)records);
            std::vector<float> means((size_t)records);
            std::atomic<uint64_t> next{0};
            std::mutex report;
            auto query = [&] {
                if (!neighbors) return;
                std::vector<float> distances((size_t)neighbors);
                for (;;) {
                    const auto begin = next.fetch_add(256);
                    if (begin >= records) return;
                    if (progress && begin % 65536 == 0) {
                        std::lock_guard<std::mutex> lock(report);
                        progress("outliers",begin,records);
                    }
                    for (uint64_t i = begin; i < std::min(begin + 256, records); ++i) {
                        check();
                        const int count = tree.query(&xyz[(size_t)i * 3], (int32_t)i, neighbors, distances.data());
                        double sum = 0;
                        for (int j = 0; j < count; ++j) sum += std::sqrt(distances[j]);
                        means[(size_t)i] = (float)(count ? sum / count : 0);
                    }
                }
            };
            std::vector<std::future<void>> queries;
            for (unsigned i = 1; i < workers; ++i) queries.push_back(std::async(std::launch::async, query));
            query();
            for (auto& task : queries) task.get();
            double mean = 0, moment = 0;
            for (uint64_t i = 0; i < records; ++i) {
                const double value = means[(size_t)i];
                const double delta = value - mean; mean += delta / (i + 1); moment += delta * (value - mean);
            }
            const double threshold = mean + config.outlier_stddev * std::sqrt(moment / std::max<uint64_t>(1, records));
            input.clear(); input.seekg(0);
            uint64_t index = 0;
            while (read_disk_record(input, p)) {
                check();
                if (progress && (index + 1) % 65536 == 0) progress("export",index + 1,records);
                if (means[(size_t)index++] > threshold || (config.point_limit && writer.count() >= config.point_limit)) continue;
                double raw[3], xyz_source[3];
                for (int c = 0; c < 3; ++c) raw[c] = p.point[c] + dataset.center[c];
                for (int c = 0; c < 3; ++c) {
                    xyz_source[c] = dataset.raw_to_file[c * 4 + 3];
                    for (int k = 0; k < 3; ++k) xyz_source[c] += dataset.raw_to_file[c * 4 + k] * raw[k];
                }
                uint8_t rgb[3];
                for (int c = 0; c < 3; ++c) rgb[c] = (uint8_t)std::lround(std::clamp(p.color[c], 0.f, 1.f) * 255);
                writer.append(xyz_source, rgb); if (exported_ids.is_open()) write_disk_record(exported_ids, p.id);
                remember(p.point, p.color);
            }
        }
        writer.finish();
        if (exported_ids.is_open()) { flush_disk_output(exported_ids); exported_ids.close(); }
        stats.exported = writer.count();
        if (!stats.exported) throw std::runtime_error("dense fusion and outlier filtering produced an empty cloud");
        if (config.reprojection_check) stats.reprojection = check_written(ply, dataset);
        if (progress) progress("export", records, records);
    }

    // Rewrites `fused` without the far isolated points; returns the records left.
    uint64_t drop_far_isolated(const fs::path& fused, const ParsedDataset& dataset) {
        if (!config.far_isolated) return stats.fused;
        stats.far_filter = resolve_far_filter(dataset.points.xyz, dataset.gauge_metric);
        if (!stats.far_filter.active()) return stats.fused;
        // Only points beyond margin - radius can neighbour a far point, so only they are held.
        const double reach = stats.far_filter.margin - stats.far_filter.radius;
        std::vector<sfm::Vec3> outer; std::vector<uint64_t> index;
        {
            BufferedInputFile input(fused,std::ios::binary, disk_io_buffer_bytes(config.image_cache_bytes)); Surface p; uint64_t i = 0;
            while (read_disk_record(input,p)) {
                check();
                if (box_excess(stats.far_filter,vector(p.point)) > reach) { outer.push_back(vector(p.point)); index.push_back(i); }
                ++i;
            }
        }
        std::vector<uint64_t> drop;
        for (const auto i : far_isolated(outer,stats.far_filter,&stats.far_beyond)) drop.push_back(index[i]);
        stats.far_isolated = drop.size();
        if (drop.empty()) return stats.fused;
        std::sort(drop.begin(),drop.end());
        const auto kept_path = work / "fused-kept.bin";
        {
            BufferedInputFile input(fused,std::ios::binary, disk_io_buffer_bytes(config.image_cache_bytes)); BufferedOutputFile output(kept_path,std::ios::binary | std::ios::trunc, disk_io_buffer_bytes(config.image_cache_bytes));
            Surface p; uint64_t i = 0; size_t next = 0;
            while (read_disk_record(input,p)) {
                check();
                if (next < drop.size() && drop[next] == i) ++next; else write_disk_record(output,p);
                ++i;
            }
            flush_disk_output(output);
        }
        fs::rename(kept_path,fused);
        return stats.fused - drop.size();
    }

    ReprojectionSummary check_written(const std::string& ply, const ParsedDataset& dataset) {
        return reproject_written(ply, work / "exported-ids.bin", work / "observation-ranges.bin", work / "observations.bin",
                                 views, dataset.raw_to_file, dataset.center, width, height, config.image_cache_bytes / 16,
                                 [&] { check(); });
    }
};

Reconstruction::Reconstruction(const std::string& dir, const std::vector<View>& views, const DenseConfig& config,
                               const std::atomic<bool>* cancel, const std::string& preview_dir)
    : impl_(std::make_unique<Impl>(dir, views, config, cancel, preview_dir)) {}
Reconstruction::~Reconstruction() = default;

void Reconstruction::add_pair(uint32_t a, uint32_t b, const ViewPixels& pa, const ViewPixels& pb, const roma::PairPrediction& prediction) {
    if (impl_->finished) throw std::runtime_error("dense reconstruction is already finished");
    if (a >= impl_->views.size() || b >= impl_->views.size() || impl_->views[a].source_image == impl_->views[b].source_image)
        throw std::runtime_error("dense pair must name two distinct source images");
    auto validate = [](const ViewPixels& p, const View& v) {
        if (p.width != v.camera.width || p.height != v.camera.height || p.rgb.size() != (size_t)p.width * p.height * 3 ||
            (!p.keep.empty() && p.keep.size() != (size_t)p.width * p.height)) throw std::runtime_error("invalid dense view pixels");
    };
    validate(pa, impl_->views[a]); validate(pb, impl_->views[b]);
    if (impl_->config.effective_cycle_check() &&
        (prediction.backward.warp.size() != prediction.forward.warp.size() || prediction.backward.overlap.size() != prediction.forward.overlap.size()))
        throw std::runtime_error("dense cycle checking requires a reverse prediction");
    impl_->add_pair(a, b, pa, pb, prediction);
}

void Reconstruction::keep_references(const std::string& directory, uint64_t reserve) {
    if (impl_->finished || impl_->stats.tested || impl_->stats.restored_pairs) throw std::runtime_error("kept dense references must be set before the first pair");
    impl_->keep_references(directory, reserve);
}

bool Reconstruction::pair_restored(uint32_t a, uint32_t b) const {
    return a < impl_->views.size() && b < impl_->views.size() && impl_->pair_restored(a, b);
}

void Reconstruction::skip_pair(uint32_t a, uint32_t b) {
    if (impl_->finished) throw std::runtime_error("dense reconstruction is already finished");
    impl_->skip_pair(a, b);
}

void Reconstruction::set_filter_plan(const FilterPlan& plan) {
    if (impl_->finished || impl_->stats.tested) throw std::runtime_error("dense filter plan must precede the first pair");
    impl_->plan = plan;
    impl_->stats.depth_precision = plan.depth_precision;
}

uint64_t Reconstruction::filter_bytes() const { return impl_->stats.free_space_bytes; }

void Reconstruction::complete_reference(uint32_t reference, bool background) {
    if (impl_->finished) throw std::runtime_error("dense reconstruction is already finished");
    impl_->complete_reference(reference, background);
}

PreviewCheckpoint Reconstruction::checkpoint() {
    impl_->drain_references(false);
    if (impl_->preview_stream.is_open() && impl_->preview.error.empty()) {
        impl_->preview_stream.flush();
        if (!impl_->preview_stream) impl_->preview.error = "cannot flush dense point checkpoint";
    }
    return impl_->preview;
}

ReconstructionStatistics Reconstruction::finish(const std::string& path, const ParsedDataset& dataset, const DenseProgress& progress) {
    if (impl_->finished) throw std::runtime_error("dense reconstruction is already finished");
    impl_->finished = true;
    // Windows requires the pair log to be closed before cache cleanup.
    if (impl_->pair_log.is_open()) {
        impl_->pair_log.close();
        if (!impl_->pair_log) throw std::runtime_error("cannot close dense pair log " + quoted_path(impl_->kept_dir / "pairs.log") + ": " + io_error_text());
    }
    impl_->surfaces(progress);
    impl_->fuse(path, dataset, progress);
    return impl_->stats;
}

}  // namespace spirula::dense
