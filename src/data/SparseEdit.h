#pragma once

// Writing an edited sparse reconstruction back where it came from.
//
// The write is a ROW FILTER over the files the reconstruction was read from,
// so everything an edit does not touch -- a COLMAP camera table, the other
// keys of a transforms.json -- survives untouched. A Metashape export is not
// ours to rewrite, so the edit lands beside it as a Nerfstudio dataset, which
// parse_dataset reads first from then on.

#include "core/AtomicFile.h"
#include "core/Similarity.h"
#include "data/DatasetParser.h"

#include <cstdint>
#include <fstream>
#include <map>
#include <string>
#include <vector>

namespace spirula {

enum class SparseFormat { None, Colmap, Nerfstudio, Metashape };

// What `dataset_dir` is, by the same probe order parse_dataset uses.
SparseFormat sparse_format_of(const std::string& dataset_dir);

// The dataset folder a user meant by `path`, or "" when it names no
// reconstruction. The dataset, its `sparse/`, its `sparse/0` and a
// `cameras.bin` inside it all have to arrive at the same folder.
std::string resolve_sparse_dir(const std::string& path);

// What an edit kept. Points are indexed as ParsedDataset::points holds them,
// which is the file's own order; images are NAMED rather than indexed,
// because the parser sorts its camera list by filename and the file does not.
struct SparseKeep {
    std::vector<uint8_t> points;            // 0 = drop
    std::vector<std::string> drop_images;   // model names or resolved image paths
};

// The files as one editing session first found them. `keep` indexes THEIR
// rows and `moved` starts from THEIR poses, so a second save has to filter
// these again rather than the files the first save left behind.
struct SparseBaseline {
    SparseFormat format = SparseFormat::None;
    ColmapModelFiles colmap;
    std::string source_dir;
    std::string images, points, frames;
    std::string meta;                // Nerfstudio / Metashape: the JSON text
    std::string ply_rel;
    ColmapPoints3D cloud;
    bool cloud_double = false;           // its PLY stores double coordinates
    Sim3 saved;                          // the placement last written over the dataset
    bool images_filtered = false;       // deletions in the published image table
    std::map<std::string, Sim3> dense;   // each dense cloud's placement; one not listed is at `saved`
    bool loaded() const { return format != SparseFormat::None; }
};

// Rewrite the reconstruction, keeping each replaced file as `<name>.orig`. `moved` is in the
// RAW frame (COLMAP's world; transforms.json less applied_transform). `base` null re-reads
// disk; `move_dense` carries along the clouds sparse_dense_to_move lists.
std::vector<std::string> sparse_write_filtered(const std::string& dataset_dir,
                                               const SparseKeep& keep,
                                               const Sim3* moved = nullptr,
                                               SparseBaseline* base = nullptr,
                                               bool move_dense = false);

// The dense clouds a save at `moved` would move, as they share the cameras'
// frame: none outside COLMAP and Nerfstudio. Reads only dense/ and `base`.
std::vector<std::string> sparse_dense_to_move(const std::string& dataset_dir,
                                              const Sim3* moved,
                                              const SparseBaseline& base);

// The same edit written as a new COLMAP dataset at `out_dir`/sparse/0, beside
// copies of the model's other files; `dataset_dir` is left alone. Throws when
// it is not a COLMAP model or `out_dir` already holds a sparse/ folder.
std::vector<std::string> sparse_write_copy(const std::string& dataset_dir,
                                           const std::string& out_dir,
                                           const SparseKeep& keep,
                                           const Sim3* moved = nullptr,
                                           SparseBaseline* base = nullptr);

// The same edit written as one more model folder, `model_dir`, usually beside
// the dataset's own in sparse/. Throws when `model_dir` already holds files.
std::vector<std::string> sparse_write_model(const std::string& dataset_dir,
                                            const std::string& model_dir,
                                            const SparseKeep& keep,
                                            const Sim3* moved = nullptr,
                                            SparseBaseline* base = nullptr);

// What a COLMAP model knows about its own quality and the parser does not
// keep: who saw each point, and how well. Points are in the file's order --
// ParsedDataset::points' -- and images are NAMED, as in SparseKeep.
struct SparseStats {
    std::vector<float> error;              // mean reprojection error, pixels
    // Track of point i: track_image[track_beg[i] .. track_beg[i+1]), indices
    // into `image_names`.
    std::vector<int64_t> track_beg;
    std::vector<int32_t> track_image;
    std::vector<std::string> image_names;
    std::vector<int32_t> image_points;     // 2D features that became 3D points
    bool empty() const { return track_beg.empty(); }
};

// Empty for anything that is not a COLMAP model.
SparseStats read_sparse_stats(const std::string& dataset_dir);

// A plain point cloud, for anything that has no reconstruction behind it.
enum class PlyCoordinates { Float32, Float64 };
enum class PlyNonfinite { Reject, Preserve };
class PointCloudWriter {
public:
    PointCloudWriter(const std::string& path, PlyCoordinates coordinates = PlyCoordinates::Float32);
    void append(const double xyz[3], const uint8_t rgb[3], PlyNonfinite nonfinite = PlyNonfinite::Reject);
    void finish();
    uint64_t count() const { return count_; }
private:
    AtomicOutputFile file_;
    std::string path_;
    PlyCoordinates coordinates_;
    std::streampos count_position_;
    uint64_t count_ = 0;
    bool finished_ = false;
};
void write_ply_points(const std::string& path, const double* xyz,
                      const uint8_t* rgb, int64_t n, const uint8_t* keep,
                      const Sim3* moved = nullptr, PlyCoordinates coordinates = PlyCoordinates::Float32,
                      PlyNonfinite nonfinite = PlyNonfinite::Reject);

class LoosePointSave {
public:
    // False means the layout cannot be filtered without data loss.
    bool write(const std::string& source, const std::string& path,
               const std::vector<uint8_t>& keep, const Sim3& placement, bool over_source);
private:
    struct DeletedRow {
        std::string bytes;
        size_t frame;
    };
    // Undo indexes the original IDs; the disk contains only its last keep mask.
    std::vector<uint8_t> on_disk_;
    std::map<size_t, DeletedRow> deleted_;
    std::vector<Sim3> deleted_frames_;
    std::string header_shape_;
    Sim3 saved_;
};

}  // namespace spirula
