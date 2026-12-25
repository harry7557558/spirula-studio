// SparseEdit.cpp -- see SparseEdit.h.

#include "core/BufferedFile.h"
#include "data/SparseEdit.h"

#include "data/DatasetParser.h"
#include "data/ImageDiscovery.h"
#include "data/Json.h"
#include "data/JsonWrite.h"
#include "data/parsers/ColmapImageText.h"

#include "core/AtomicFile.h"
#include "core/FileLock.h"
#include "dense/Clouds.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cerrno>
#include <chrono>
#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <stdexcept>
#include <unordered_set>

namespace fs = std::filesystem;

namespace spirula {

namespace {

// errno as the failed write left it: whether the volume filled or the folder went away.
std::string os_reason() {
    const int code = errno;
    return code ? std::string(std::strerror(code)) : std::string("stream state failed");
}

std::string read_file(const fs::path& p) {
    BufferedInputFile f(p, std::ios::binary | std::ios::ate);
    if (!f) throw std::runtime_error("cannot read " + p.string());
    const std::streamoff size = f.tellg();
    std::string body;
    if (size < 0 || (uintmax_t)size > body.max_size() ||
        size > (std::numeric_limits<std::streamsize>::max)())
        throw std::runtime_error("cannot size " + p.string());
    body.resize((size_t)size);
    f.seekg(0);
    if (!f.read(body.data(), (std::streamsize)body.size()))
        throw std::runtime_error("cannot read " + p.string());
    return body;
}

void write_file(const fs::path& p, const std::string& body) {
    BufferedOutputFile f(p, std::ios::binary);
    if (!f) throw std::runtime_error("cannot write " + p.string());
    f.write(body.data(), (std::streamsize)body.size());
    close_checked(f, p);
}

// Once, and only once: a second edit must not overwrite the copy of the file
// as it was before any of them.
void keep_original(const fs::path& p) {
    std::error_code ec;
    const fs::path bak = p.string() + ".orig";
    if (fs::exists(bak, ec) || !fs::exists(p, ec)) return;
    fs::copy_file(p, bak, ec);
}

struct ImageDrops {
    fs::path root, image_root;
    std::set<fs::path> names;

    ImageDrops(const std::string& dataset_dir, bool colmap, const std::vector<std::string>& drop) {
        if (drop.empty()) return;
        root = fs::absolute(dataset_dir).lexically_normal();
        image_root = colmap ? root / DatasetParserConfig{}.image_dir : root;
        for (const auto& name : drop) {
            const fs::path path = fs::path(name).lexically_normal();
            names.insert(path);
            if (path.has_parent_path() && path.is_relative())
                names.insert(fs::absolute(path).lexically_normal());
        }
    }

    bool empty() const { return names.empty(); }

    bool contains(std::string_view name) const {
        if (empty()) return false;
        const fs::path path = fs::path(name).lexically_normal();
        if (names.count(path) || names.count(path.filename())) return true;
        if (path.is_absolute()) return false;
        const auto from_images = (image_root / path).lexically_normal();
        if (names.count(from_images)) return true;
        if (image_root == root || !names.count((root / path).lexically_normal())) return false;
        std::error_code ec;
        return !fs::is_regular_file(from_images, ec);
    }
};

template <typename T>
T read_le(const char*& p) {
    T v;
    std::memcpy(&v, p, sizeof(T));
    p += sizeof(T);
    return v;
}

template <typename T>
void put_le(std::string& out, T v) {
    out.append(reinterpret_cast<const char*>(&v), sizeof(T));
}

// COLMAP's world-to-camera pose (q as w,x,y,z) under x' = s Q x + u. A camera
// is rigid and cannot carry s, so its frame grows instead: R' = R Q^T,
// t' = s t - R' u. docs/notes/scene-transform.md.
void move_w2c(const Sim3& T, double q[4], double t[3]) {
    double qt[4];
    T.quat(qt);
    // q * conj(qt)
    const double aw = q[0], ax = q[1], ay = q[2], az = q[3];
    const double bw = qt[0], bx = -qt[1], by = -qt[2], bz = -qt[3];
    double r[4] = {aw*bw - ax*bx - ay*by - az*bz,
                   aw*bx + ax*bw + ay*bz - az*by,
                   aw*by - ax*bz + ay*bw + az*bx,
                   aw*bz + ax*by - ay*bx + az*bw};
    double n = std::sqrt(r[0]*r[0] + r[1]*r[1] + r[2]*r[2] + r[3]*r[3]);
    if (!(n > 1e-300)) return;
    if (r[0] < 0) n = -n;
    for (int i = 0; i < 4; i++) r[i] /= n;
    const double w = r[0], x = r[1], y = r[2], z = r[3];
    const double R[9] = {1-2*(y*y+z*z), 2*(x*y-z*w), 2*(x*z+y*w),
                         2*(x*y+z*w), 1-2*(x*x+z*z), 2*(y*z-x*w),
                         2*(x*z-y*w), 2*(y*z+x*w), 1-2*(x*x+y*y)};
    for (int i = 0; i < 3; i++)
        t[i] = T.s * t[i] - (R[i*3+0]*T.t[0] + R[i*3+1]*T.t[1] + R[i*3+2]*T.t[2]);
    for (int i = 0; i < 4; i++) q[i] = r[i];
}


using PointIds = std::unordered_set<uint64_t>;
constexpr uint64_t kUnassociatedPointId = uint64_t(-1);

std::string filter_images_bin(const std::string& src,
                              const ImageDrops& drop,
                              std::set<int32_t>& dropped_ids,
                              const Sim3* moved, const PointIds& removed,
                              bool& associations_filtered) {
    const char* p = src.data();
    const char* end = src.data() + src.size();
    if ((size_t)(end - p) < sizeof(uint64_t))
        throw std::runtime_error("images.bin is truncated");
    const uint64_t n = read_le<uint64_t>(p);
    std::string out;
    out.reserve(src.size());
    out.resize(sizeof(uint64_t));
    uint64_t kept = 0;
    for (uint64_t i = 0; i < n; i++) {
        const char* row = p;
        if (end - p < 4 + 8 * 7 + 4) throw std::runtime_error("images.bin is truncated");
        const int32_t id = read_le<int32_t>(p);
        p += 8 * 7 + 4;                              // qvec, tvec, camera_id
        const char* name = p;
        while (p < end && *p) p++;
        if (p >= end) throw std::runtime_error("images.bin is truncated");
        const size_t name_size = (size_t)(p - name);
        p++;                                          // the terminator
        if ((size_t)(end - p) < sizeof(uint64_t))
            throw std::runtime_error("images.bin is truncated");
        const uint64_t pts = read_le<uint64_t>(p);
        constexpr size_t stride = 2 * sizeof(double) + sizeof(uint64_t);
        if (pts > (size_t)(end - p) / stride) throw std::runtime_error("images.bin is truncated");
        const char* observations = p;
        p += pts * stride;
        if (drop.contains(std::string_view(name, name_size))) {
            dropped_ids.insert(id);
            continue;
        }
        const size_t at = out.size();
        out.append(row, (size_t)(p - row));
        if (moved) {
            double pose[7];
            std::memcpy(pose, &out[at + 4], sizeof pose);
            move_w2c(*moved, pose, pose + 4);
            std::memcpy(&out[at + 4], pose, sizeof pose);
        }
        if (!removed.empty()) {
            for (const char* obs = observations; obs != p; obs += stride) {
                const char* id_at = obs + 2 * sizeof(double);
                const char* read_at = id_at;
                if (removed.count(read_le<uint64_t>(read_at))) {
                    std::memcpy(out.data() + at + (id_at - row), &kUnassociatedPointId,
                                sizeof(kUnassociatedPointId));
                    associations_filtered = true;
                }
            }
        }
        kept++;
    }
    std::memcpy(&out[0], &kept, sizeof(uint64_t));
    return out;
}

// frames.bin (COLMAP 3.12+): per frame an id, a rig id, rig_from_world, then its data ids.
// COLMAP refuses a frame naming an image it lacks, so dropped images leave their frames and
// an emptied frame goes. "" when the layout does not account for every byte: keep the file.
std::string filter_frames_bin(const std::string& src, const std::set<int32_t>& dropped_ids,
                              const Sim3* moved) {
    constexpr int32_t kCameraSensor = 0;
    constexpr size_t kDataIdBytes = 4 + 4 + 8;
    const char* p = src.data();
    const char* end = src.data() + src.size();
    if ((size_t)(end - p) < sizeof(uint64_t)) return {};
    const uint64_t n = read_le<uint64_t>(p);
    std::string out(sizeof(uint64_t), '\0');
    out.reserve(src.size());
    uint64_t kept = 0;
    for (uint64_t i = 0; i < n; i++) {
        if (end - p < 4 + 4 + 8 * 7 + 4) return {};
        const char* head = p;
        p += 8;
        double pose[7];
        std::memcpy(pose, p, sizeof pose);
        p += sizeof pose;
        const uint32_t ids = read_le<uint32_t>(p);
        if ((size_t)(end - p) / kDataIdBytes < ids) return {};
        std::string data;
        uint32_t live = 0;
        for (uint32_t k = 0; k < ids; k++, p += kDataIdBytes) {
            int32_t type;
            uint64_t id;
            std::memcpy(&type, p, sizeof type);
            std::memcpy(&id, p + 8, sizeof id);
            if (type == kCameraSensor && id <= UINT32_MAX && dropped_ids.count((int32_t)(uint32_t)id))
                continue;
            data.append(p, kDataIdBytes);
            live++;
        }
        if (ids && !live) continue;
        if (moved) move_w2c(*moved, pose, pose + 4);
        out.append(head, 8);
        out.append(reinterpret_cast<const char*>(pose), sizeof pose);
        put_le<uint32_t>(out, live);
        out += data;
        kept++;
    }
    if (p != end) return {};
    std::memcpy(&out[0], &kept, sizeof kept);
    return out;
}

constexpr size_t kPoint3DBinHeadBytes = 8 + 24 + 3 + 8;

uint64_t skip_point3d_bin_row(const char*& p, const char* end) {
    if ((size_t)(end - p) < kPoint3DBinHeadBytes + sizeof(uint64_t))
        throw std::runtime_error("points3D.bin is truncated");
    p += kPoint3DBinHeadBytes;
    const uint64_t track = read_le<uint64_t>(p);
    if (track > (size_t)(end - p) / (2 * sizeof(int32_t)))
        throw std::runtime_error("points3D.bin is truncated");
    p += track * 2 * sizeof(int32_t);
    return track;
}

size_t point3d_txt_row_start(const std::string& src, size_t b, size_t end) {
    while (b < end && (src[b] == ' ' || src[b] == '\t' || src[b] == '\r')) b++;
    return b < end && src[b] != '#' ? b : std::string::npos;
}

PointIds removed_point_ids(const std::string& src, bool text, const std::vector<uint8_t>& keep) {
    const size_t limit = (size_t)(std::find(keep.rbegin(), keep.rend(), 0).base() - keep.begin());
    PointIds removed;
    if (!limit) return removed;
    if (!text) {
        const char* p = src.data();
        const char* end = p + src.size();
        if (src.size() < sizeof(uint64_t))
            throw std::runtime_error("points3D.bin is truncated");
        const uint64_t count = read_le<uint64_t>(p);
        for (size_t i = 0; i < limit && i < count; i++) {
            const char* row = p;
            skip_point3d_bin_row(p, end);
            if (!keep[i]) removed.insert(read_le<uint64_t>(row));
        }
    } else {
        size_t row = 0;
        for (size_t pos = 0; pos < src.size() && row < limit;) {
            size_t eol = src.find('\n', pos);
            if (eol == std::string::npos) eol = src.size();
            const size_t b = point3d_txt_row_start(src, pos, eol);
            pos = eol + 1;
            if (b == std::string::npos || keep[row++]) continue;
            char* end_id;
            const uint64_t id = std::strtoull(src.data() + b, &end_id, 10);
            if (end_id != src.data() + b &&
                (end_id == src.data() + eol || std::isspace((unsigned char)*end_id)))
                removed.insert(id);
        }
    }
    return removed;
}

std::string filter_points3d_bin(const std::string& src,
                                const std::vector<uint8_t>& keep,
                                const std::set<int32_t>& dropped_ids,
                                const Sim3* moved) {
    const char* p = src.data();
    const char* end = src.data() + src.size();
    if ((size_t)(end - p) < sizeof(uint64_t))
        throw std::runtime_error("points3D.bin is truncated");
    const uint64_t n = read_le<uint64_t>(p);
    std::string out;
    out.reserve(src.size());
    out.resize(sizeof(uint64_t));
    uint64_t kept = 0;
    for (uint64_t i = 0; i < n; i++) {
        const char* head = p;
        const uint64_t track = skip_point3d_bin_row(p, end);
        const char* track_at = head + kPoint3DBinHeadBytes + sizeof(uint64_t);
        const size_t track_bytes = (size_t)(p - track_at);
        if (i < keep.size() && !keep[(size_t)i]) continue;
        const size_t at = out.size();
        out.append(head, kPoint3DBinHeadBytes);
        if (moved) {
            double xyz[3], q[3];
            std::memcpy(xyz, &out[at + 8], sizeof xyz);
            moved->apply(xyz, q);
            std::memcpy(&out[at + 8], q, sizeof q);
        }
        if (dropped_ids.empty()) {
            put_le<uint64_t>(out, track);
            out.append(track_at, track_bytes);
        } else {
            std::string live;
            uint64_t n_live = 0;
            for (uint64_t t = 0; t < track; t++) {
                const char* e = track_at + (size_t)t * 2 * sizeof(int32_t);
                int32_t image_id;
                std::memcpy(&image_id, e, sizeof(int32_t));
                if (dropped_ids.count(image_id)) continue;
                live.append(e, 2 * sizeof(int32_t));
                n_live++;
            }
            put_le<uint64_t>(out, n_live);
            out += live;
        }
        kept++;
    }
    std::memcpy(&out[0], &kept, sizeof(uint64_t));
    return out;
}

void append_colmap_observations_txt(std::string& out, const std::string& src,
                                   size_t begin, size_t end, const PointIds& removed,
                                   bool& associations_filtered) {
    size_t copy = begin;
    if (!removed.empty()) {
        int field = 0;
        for (size_t pos = begin; pos < end;) {
            if (std::isspace((unsigned char)src[pos])) {
                pos++;
                continue;
            }
            const size_t token = pos++;
            while (pos < end && !std::isspace((unsigned char)src[pos])) pos++;
            if (++field != 3) continue;
            field = 0;
            char* id_end;
            const uint64_t id = std::strtoull(src.data() + token, &id_end, 10);
            if (id_end != src.data() + pos || !removed.count(id)) continue;
            out.append(src, copy, token - copy);
            out += "-1";
            copy = pos;
            associations_filtered = true;
        }
    }
    out.append(src, copy, end - copy);
}

std::string filter_images_txt(const std::string& src,
                              const ImageDrops& drop,
                              std::set<int32_t>& dropped_ids,
                              const Sim3* moved, const PointIds& removed,
                              bool& associations_filtered) {
    std::string out;
    out.reserve(src.size());
    size_t pos = 0;
    const auto next_line = [&](size_t at) {
        const size_t eol = src.find('\n', at);
        return eol == std::string::npos ? src.size() : eol + 1;
    };
    while (pos < src.size()) {
        const size_t start = pos;
        pos = next_line(pos);
        const std::string_view line(src.data() + start, pos - start);
        if (!is_colmap_image_text_header(line)) {
            out.append(src, start, pos - start);
            continue;
        }
        // The second line belongs to this image even when it contains no features.
        const size_t obs_start = pos;
        pos = next_line(pos);
        ColmapImageTextRow row;
        const bool parsed = parse_colmap_image_text_row(line, row);
        if (parsed && drop.contains(row.name)) {
            dropped_ids.insert(row.image_id);
            continue;
        }
        if (parsed && moved) {
            move_w2c(*moved, row.qvec.data(), row.tvec.data());
            const auto& q = row.qvec;
            const auto& t = row.tvec;
            char prefix[256];
            std::snprintf(prefix, sizeof prefix,
                          "%" PRIu32 " %.17g %.17g %.17g %.17g %.17g %.17g %.17g %" PRIu32 " ",
                          (uint32_t)row.image_id, q[0], q[1], q[2], q[3], t[0], t[1], t[2],
                          (uint32_t)row.camera_id);
            out += prefix;
            out += row.name;
            out += '\n';
        } else {
            out.append(src, start, obs_start - start);
        }
        if (parsed)
            append_colmap_observations_txt(out, src, obs_start, pos, removed,
                                           associations_filtered);
        else
            out.append(src, obs_start, pos - obs_start);
    }
    return out;
}

std::string filter_points3d_txt(const std::string& src,
                                const std::vector<uint8_t>& keep,
                                const std::set<int32_t>& dropped_ids,
                                const Sim3* moved) {
    std::string out;
    out.reserve(src.size());
    size_t pos = 0, index = 0;
    while (pos < src.size()) {
        size_t eol = src.find('\n', pos);
        if (eol == std::string::npos) eol = src.size();
        const size_t next = eol + 1;
        const size_t b = point3d_txt_row_start(src, pos, eol);
        if (b == std::string::npos) {
            out.append(src, pos, std::min(next, src.size()) - pos);
            pos = next;
            continue;
        }
        const bool take = index >= keep.size() || keep[index] != 0;
        index++;
        if (!take) {
            pos = next;
            continue;
        }
        if (dropped_ids.empty() && !moved) {
            out.append(src, pos, std::min(next, src.size()) - pos);
            pos = next;
            continue;
        }
        // Rewrite the row: the first eight fields are the point -- its id,
        // xyz, rgb and error -- and the rest is (image_id, point2D_idx) pairs.
        std::string line = src.substr(b, eol - b);
        const char* s = line.c_str();
        char* q = nullptr;
        std::string head;
        double xyz[3] = {0, 0, 0};
        size_t xyz_from = 0, xyz_to = 0;
        for (int f = 0; f < 8; f++) {
            const double v = std::strtod(s, &q);
            if (q == s) break;
            if (f == 1) xyz_from = head.size();
            if (f >= 1 && f <= 3) xyz[f - 1] = v;
            head.append(s, (size_t)(q - s));
            if (f == 3) xyz_to = head.size();
            s = q;
        }
        if (moved && xyz_to > xyz_from) {
            double o[3];
            moved->apply(xyz, o);
            char buf[128];
            std::snprintf(buf, sizeof buf, " %.17g %.17g %.17g", o[0], o[1], o[2]);
            head.replace(xyz_from, xyz_to - xyz_from, buf);
        }
        std::string track;
        while (true) {
            const long long a = std::strtoll(s, &q, 10);
            if (q == s) break;
            const char* mid = q;
            const long long bi = std::strtoll(mid, &q, 10);
            if (q == mid) break;
            if (!dropped_ids.count((int32_t)a)) {
                track += " " + std::to_string(a) + " " + std::to_string(bi);
            }
            s = q;
        }
        out += head + track + "\n";
        pos = next;
    }
    return out;
}

bool drop_frames(JsonValue& meta, const ImageDrops& drop) {
    if (drop.empty()) return false;
    JsonValue* frames = nullptr;
    for (auto& [k, v] : meta.obj)
        if (k == "frames") frames = &v;
    if (!frames || !frames->is_array()) return false;
    std::vector<JsonValue> kept;
    kept.reserve(frames->arr.size());
    for (JsonValue& f : frames->arr) {
        const JsonValue* fp = f.find("file_path");
        if (fp && drop.contains(fp->as_string())) continue;
        kept.push_back(std::move(f));
    }
    const bool changed = kept.size() != frames->arr.size();
    frames->arr = std::move(kept);
    return changed;
}

// A transforms.json holds its poses in the frame applied_transform maps the
// raw one INTO, so the same placement there is the conjugate A T A^-1, and
// applied_transform itself is left alone. docs/notes/scene-transform.md.
Sim3 to_json_frame(const JsonValue& meta, const Sim3& T) {
    const JsonValue* at = meta.find("applied_transform");
    if (!at || !at->is_array() || at->arr.size() < 3) return T;
    double A[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    for (int r = 0; r < 3; r++) {
        const JsonValue& row = at->arr[(size_t)r];
        if (!row.is_array() || row.arr.size() < 4) return T;
        for (int c = 0; c < 4; c++) A[r*4+c] = row.arr[(size_t)c].as_double();
    }
    double Ai[16], M[16] = {0}, tmp[16], out[16];
    dsparse::invert_affine4x4(A, Ai);
    double m34[12];
    T.to_3x4(m34);
    for (int i = 0; i < 12; i++) M[i] = m34[i];
    M[15] = 1.0;
    auto mul = [](const double* a, const double* b, double* o) {
        for (int r = 0; r < 4; r++)
            for (int c = 0; c < 4; c++) {
                double v = 0.0;
                for (int k = 0; k < 4; k++) v += a[r*4+k] * b[k*4+c];
                o[r*4+c] = v;
            }
    };
    mul(A, M, tmp);
    mul(tmp, Ai, out);
    return Sim3::from_3x4(out);
}

// Camera-to-world: the position moves with the scene, the axes only turn --
// a transform_matrix whose columns stopped being unit would be a lens.
void move_frames(JsonValue& meta, const Sim3& T) {
    for (auto& [k, frames] : meta.obj) {
        if (k != "frames" || !frames.is_array()) continue;
        for (JsonValue& f : frames.arr)
            for (auto& [fk, tm] : f.obj) {
                if (fk != "transform_matrix" || !tm.is_array() ||
                    tm.arr.size() < 3)
                    continue;
                double m[12];
                bool ok = true;
                for (int r = 0; r < 3 && ok; r++) {
                    ok = tm.arr[(size_t)r].is_array() &&
                         tm.arr[(size_t)r].arr.size() >= 4;
                    for (int c = 0; c < 4 && ok; c++)
                        m[r*4+c] = tm.arr[(size_t)r].arr[(size_t)c].as_double();
                }
                if (!ok) continue;
                double o[12];
                for (int c = 0; c < 3; c++) {
                    const double v[3] = {m[0*4+c], m[1*4+c], m[2*4+c]};
                    double w[3];
                    T.rotate(v, w);
                    for (int r = 0; r < 3; r++) o[r*4+c] = w[r];
                }
                const double pos[3] = {m[3], m[7], m[11]};
                double q[3];
                T.apply(pos, q);
                for (int r = 0; r < 3; r++) o[r*4+3] = q[r];
                for (int r = 0; r < 3; r++)
                    for (int c = 0; c < 4; c++) {
                        JsonValue& cell = tm.arr[(size_t)r].arr[(size_t)c];
                        cell.type = JsonValue::Type::Number;
                        cell.num = o[r*4+c];
                    }
            }
    }
}

void set_string(JsonValue& obj, const char* key, const std::string& value) {
    for (auto& [k, v] : obj.obj)
        if (k == key) {
            v.type = JsonValue::Type::String;
            v.str = value;
            return;
        }
    JsonValue v;
    v.type = JsonValue::Type::String;
    v.str = value;
    obj.obj.emplace_back(key, std::move(v));
}

SparseFormat detect_sparse_format(const std::string& dataset_dir, ColmapModelFiles* colmap) {
    std::error_code ec;
    if (fs::exists(fs::path(dataset_dir) / "transforms.json", ec))
        return SparseFormat::Nerfstudio;
    if (!find_colmap_model(dataset_dir, "", colmap).empty()) return SparseFormat::Colmap;
    for (fs::directory_iterator it(fs::path(dataset_dir), ec), end;
         !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec) || image_discovery::is_hidden(it->path())) continue;
        std::string e = it->path().extension().string();
        for (char& c : e) c = (char)std::tolower((unsigned char)c);
        if (e == ".xml" || e == ".psx") return SparseFormat::Metashape;
    }
    return SparseFormat::None;
}

}  // namespace

SparseFormat sparse_format_of(const std::string& dataset_dir) {
    return detect_sparse_format(dataset_dir, nullptr);
}


std::string resolve_sparse_dir(const std::string& path) {
    std::error_code ec;
    fs::path p(path);
    if (p.empty()) return {};
    if (fs::is_regular_file(p, ec)) p = p.parent_path();
    if (!fs::is_directory(p, ec)) return {};

    // A folder of models is not a model: `sparse/` holds `0`, `1`, ...
    if (sparse_format_of(p.string()) == SparseFormat::None) {
        std::vector<fs::path> subs;
        for (fs::directory_iterator it(p, fs::directory_options::skip_permission_denied, ec),
             end; !ec && it != end; it.increment(ec))
            if (it->is_directory(ec) && !image_discovery::is_hidden(it->path()))
                subs.push_back(it->path());
        std::sort(subs.begin(), subs.end());
        for (const fs::path& s : subs)
            if (sparse_format_of(s.string()) != SparseFormat::None) {
                p = s;
                break;
            }
    }
    if (sparse_format_of(p.string()) == SparseFormat::None) return {};

    // ... and a model folder is not the dataset: strip the conventional tail
    // so the images beside it are found too.
    auto conventional = [](const std::string& leaf) {
        if (leaf == "sparse" || leaf == "colmap") return true;
        if (leaf.empty()) return false;
        for (char c : leaf)
            if (!std::isdigit((unsigned char)c)) return false;
        return true;
    };
    fs::path q = p;
    for (int i = 0; i < 3; i++) {
        if (!conventional(q.filename().string())) break;
        q = q.parent_path();
        if (q.empty()) break;
        if (sparse_format_of(q.string()) != SparseFormat::None) p = q;
    }
    return p.string();
}


SparseStats read_sparse_stats(const std::string& dataset_dir) {
    SparseStats out;
    ColmapModelFiles files;
    if (detect_sparse_format(dataset_dir, &files) != SparseFormat::Colmap) return out;
    std::map<int32_t, int32_t> index_of_id;

    if (!files.images.text) {
        const std::string im = read_file(files.images.path);
        const char* p = im.data();
        const char* end = p + im.size();
        if ((size_t)(end - p) < 8) return out;
        const uint64_t n = read_le<uint64_t>(p);
        for (uint64_t i = 0; i < n; i++) {
            if (end - p < 4 + 8 * 7 + 4) return SparseStats{};
            const int32_t id = read_le<int32_t>(p);
            p += 8 * 7 + 4;
            const char* name = p;
            while (p < end && *p) p++;
            if (p >= end) return SparseStats{};
            index_of_id[id] = (int32_t)out.image_names.size();
            out.image_names.emplace_back(name, (size_t)(p - name));
            p++;
            if ((size_t)(end - p) < 8) return SparseStats{};
            const uint64_t pts = read_le<uint64_t>(p);
            if (pts > (size_t)(end - p) / 24) return SparseStats{};
            int32_t seen = 0;
            for (uint64_t k = 0; k < pts; k++) {
                uint64_t point_id;
                std::memcpy(&point_id, p + k * 24 + 16, 8);
                seen += point_id != kUnassociatedPointId ? 1 : 0;
            }
            out.image_points.push_back(seen);
            p += pts * 24;
        }
    } else {
        BufferedInputFile f(files.images.path);
        std::string line, obs;
        while (std::getline(f, line)) {
            if (!is_colmap_image_text_header(line)) continue;
            std::getline(f, obs);
            ColmapImageTextRow row;
            if (!parse_colmap_image_text_row(line, row)) continue;
            index_of_id[row.image_id] = (int32_t)out.image_names.size();
            out.image_names.emplace_back(row.name);
            // x y point3D_id triples; -1 marks a feature that matched nothing.
            int32_t seen = 0;
            const char* q = obs.c_str();
            char* e = nullptr;
            while (true) {
                std::strtod(q, &e);
                if (e == q) break;
                q = e;
                std::strtod(q, &e);
                if (e == q) break;
                q = e;
                const uint64_t pid = std::strtoull(q, &e, 10);
                if (e == q) break;
                q = e;
                seen += pid != kUnassociatedPointId ? 1 : 0;
            }
            out.image_points.push_back(seen);
        }
    }
    if (!files.points.text) {
        const std::string pt = read_file(files.points.path);
        const char* p = pt.data();
        const char* end = p + pt.size();
        if ((size_t)(end - p) < 8) return SparseStats{};
        const uint64_t m = read_le<uint64_t>(p);
        out.track_beg.push_back(0);
        for (uint64_t i = 0; i < m; i++) {
            if (end - p < 8 + 24 + 3 + 8 + 8) return SparseStats{};
            p += 8 + 24 + 3;
            out.error.push_back((float)read_le<double>(p));
            const uint64_t track = read_le<uint64_t>(p);
            if (track > (size_t)(end - p) / 8) return SparseStats{};
            for (uint64_t t = 0; t < track; t++) {
                int32_t image_id;
                std::memcpy(&image_id, p + t * 8, 4);
                const auto it = index_of_id.find(image_id);
                if (it != index_of_id.end()) out.track_image.push_back(it->second);
            }
            p += track * 8;
            out.track_beg.push_back((int64_t)out.track_image.size());
        }
        return out;
    }
    BufferedInputFile f(files.points.path);
    std::string line;
    out.track_beg.push_back(0);
    while (std::getline(f, line)) {
        size_t b = 0;
        while (b < line.size() && std::isspace((unsigned char)line[b])) b++;
        if (b >= line.size() || line[b] == '#') continue;
        const char* q = line.c_str() + b;
        char* e = nullptr;
        double field[8] = {0};
        for (int k = 0; k < 8; k++) {
            field[k] = std::strtod(q, &e);
            q = e;
        }
        out.error.push_back((float)field[7]);
        while (true) {
            const long long a = std::strtoll(q, &e, 10);
            if (e == q) break;
            q = e;
            std::strtol(q, &e, 10);
            if (e == q) break;
            q = e;
            const auto it = index_of_id.find((int32_t)a);
            if (it != index_of_id.end()) out.track_image.push_back(it->second);
        }
        out.track_beg.push_back((int64_t)out.track_image.size());
    }
    return out;
}

static bool finite3(const double v[3], int bytes = 8) {
    return std::all_of(v, v + 3, [=](double x) {
        return std::isfinite(x) && (bytes == 8 || std::abs(x) <= std::numeric_limits<float>::max());
    });
}

PointCloudWriter::PointCloudWriter(const std::string& path, PlyCoordinates coordinates)
    : file_(resolve_output_symlink(path)), path_(path), coordinates_(coordinates) {
    auto& f = file_.stream();
    f << "ply\nformat binary_little_endian 1.0\n";
    f << "element vertex ";
    count_position_ = f.tellp();
    f << "00000000000000000000\n";
    const char* type = coordinates == PlyCoordinates::Float64 ? "double" : "float";
    f << "property " << type << " x\nproperty " << type << " y\nproperty " << type << " z\n";
    f << "property uchar red\nproperty uchar green\nproperty uchar blue\n";
    f << "end_header\n";
}

void PointCloudWriter::append(const double xyz[3], const uint8_t rgb[3], PlyNonfinite nonfinite) {
    if (finished_) throw std::runtime_error("point cloud writer is finished");
    auto& f = file_.stream();
    if (nonfinite == PlyNonfinite::Reject && !finite3(xyz))
        throw std::runtime_error("nonfinite point in " + path_);
    if (coordinates_ == PlyCoordinates::Float64)
        f.write(reinterpret_cast<const char*>(xyz), 3 * sizeof(double));
    else {
        const float p[3] = {(float)xyz[0], (float)xyz[1], (float)xyz[2]};
        for (int i = 0; i < 3; ++i)
            if (!std::isfinite(p[i]) && std::isfinite(xyz[i]))
                throw std::runtime_error("point exceeds float range in " + path_);
        f.write(reinterpret_cast<const char*>(p), sizeof p);
    }
    const uint8_t fallback[3] = {200, 200, 200};
    f.write(reinterpret_cast<const char*>(rgb ? rgb : fallback), 3);
    if (!f) throw std::runtime_error("write failed: " + path_ + ": " + os_reason());
    ++count_;
}

void PointCloudWriter::finish() {
    if (finished_) return;
    auto& f = file_.stream();
    const std::string count = std::to_string(count_);
    f.seekp(count_position_);
    f << std::string(20 - count.size(), '0') << count;
    file_.close_checked();
    file_.commit();
    finished_ = true;
}

static void write_ply_points_masked(const std::string& path, const double* xyz,
                                    const uint8_t* rgb, size_t n, const uint8_t* keep, size_t mask_size,
                                    const Sim3* moved, PlyCoordinates coordinates,
                                    PlyNonfinite nonfinite = PlyNonfinite::Reject) {
    PointCloudWriter writer(path, coordinates);
    for (size_t i = 0; i < n; i++) {
        const double* p = xyz + i * 3;
        const bool pinned = nonfinite == PlyNonfinite::Preserve && !finite3(p);
        if (i < mask_size && !keep[i] && !pinned) continue;
        double q[3];
        if (moved && !pinned) {
            moved->apply(p, q);
            p = q;
        }
        writer.append(p, rgb ? &rgb[i * 3] : nullptr, pinned ? PlyNonfinite::Preserve : PlyNonfinite::Reject);
    }
    writer.finish();
}

void write_ply_points(const std::string& path, const double* xyz,
                      const uint8_t* rgb, int64_t n, const uint8_t* keep,
                      const Sim3* moved, PlyCoordinates coordinates, PlyNonfinite nonfinite) {
    if (n < 0 || (n > 0 && !xyz)) throw std::runtime_error("invalid point cloud for " + path);
    write_ply_points_masked(path, xyz, rgb, (size_t)n, keep, keep ? (size_t)n : 0, moved, coordinates, nonfinite);
}

namespace {

bool ply_coordinates_double(const fs::path& p);

// Read everything an edit of `dataset_dir` starts from.
SparseBaseline load_baseline(const std::string& dataset_dir) {
    SparseBaseline b;
    b.source_dir = dataset_dir;
    b.format = detect_sparse_format(dataset_dir, &b.colmap);
    std::error_code ec;
    switch (b.format) {
        case SparseFormat::Colmap: {
            b.images = read_file(b.colmap.images.path);
            b.points = read_file(b.colmap.points.path);
            const fs::path frames = b.colmap.images.path.parent_path() / "frames.bin";
            if (fs::exists(frames, ec)) b.frames = read_file(frames);
            break;
        }
        case SparseFormat::Nerfstudio: {
            const fs::path root(dataset_dir);
            b.meta = read_file(root / "transforms.json");
            const JsonValue meta = json_parse(b.meta);
            std::string source = dsparse::nerfstudio_ply_path(meta, root);
            if (!source.empty()) {
                const fs::path ply = root / source;
                if (fs::exists(ply, ec)) {
                    b.cloud = read_ply_points(ply.string());
                    b.cloud_double = ply_coordinates_double(ply);
                }
            }
            // Implicit inputs can carry properties the edited PLY writer does not keep.
            if (meta.has("ply_file_path")) b.ply_rel = std::move(source);
            break;
        }
        case SparseFormat::Metashape: {
            DatasetParserConfig cfg;
            ColmapPoints3D psx_points;
            const JsonValue meta = metashape_meta(dataset_dir, cfg, &psx_points);
            const JsonValue* ply = meta.find("ply_file_path");
            if (ply && !ply->as_string().empty()) {
                const fs::path path = fs::path(dataset_dir) / ply->as_string();
                b.cloud = read_ply_points(path.string());
                b.cloud_double = ply_coordinates_double(path);
            } else {
                b.cloud = std::move(psx_points);
            }
            JsonWriter w;
            json_write(w, meta);
            b.meta = w.str();
            break;
        }
        default:
            throw std::runtime_error("no reconstruction to write back in " +
                                     dataset_dir);
    }
    return b;
}

// A dense seed cloud is in the cameras' frame, so a saved move carries it along.
int ply_bytes(const std::string& t) {
    if (t == "char" || t == "uchar" || t == "int8" || t == "uint8") return 1;
    if (t == "short" || t == "ushort" || t == "int16" || t == "uint16") return 2;
    if (t == "int" || t == "uint" || t == "int32" || t == "uint32" || t == "float" ||
        t == "float32") return 4;
    if (t == "double" || t == "float64") return 8;
    return 0;
}

// Where x,y,z (and nx,ny,nz) sit in one vertex: byte offsets, and token indices for ASCII.
struct PlyLayout {
    uint64_t header = 0, count = 0;
    size_t stride = 0, count_at = 0, count_size = 0;
    int props = 0;
    int pos[3] = {0, 0, 0}, nrm[3] = {0, 0, 0};
    int pos_at[3] = {0, 0, 0}, nrm_at[3] = {0, 0, 0};
    int pos_bytes = 0, nrm_bytes = 0;
    bool has_nrm = false, ascii = false, swap = false;
};

PlyLayout read_ply_layout(std::istream& in, const fs::path& p, bool loose = false) {
    const auto fail = [&](const char* why) { throw std::runtime_error(p.string() + ": " + why); };
    std::string line, format, element;
    PlyLayout L;
    int elements = 0, seen_pos = 0, seen_nrm = 0;
    bool vertex_first = false;
    for (auto offset = in.tellg(); std::getline(in, line); offset = in.tellg()) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::istringstream f(line);
        std::string word, type, name;
        f >> word;
        if (word == "format") {
            f >> format;
        } else if (word == "element") {
            std::string count;
            f >> element >> std::ws;
            const auto at = f.tellg();
            f >> count;
            uint64_t n = 0;
            const auto end = count.data() + count.size();
            const auto parsed = std::from_chars(count.data(), end, n);
            if (parsed.ec != std::errc() || parsed.ptr != end) fail("invalid element count");
            if (element == "vertex") {
                vertex_first = elements == 0;
                L.count = n;
                L.count_at = static_cast<size_t>(offset + static_cast<std::streamoff>(at));
                L.count_size = count.size();
            } else if (loose && n) {
                fail("non-vertex elements may refer to vertex indices");
            }
            elements++;
        } else if (word == "property" && element == "vertex") {
            f >> type;
            if (type == "list") fail("list property on vertices");
            f >> name;
            const int bytes = ply_bytes(type);
            if (!bytes) fail("unknown property type");
            const bool real = type == "float" || type == "float32" || type == "double" || type == "float64";
            const int axis = name == "x" ? 0 : name == "y" ? 1 : name == "z" ? 2 : -1;
            const int nax = name == "nx" ? 0 : name == "ny" ? 1 : name == "nz" ? 2 : -1;
            if (axis >= 0) {
                if (loose && (seen_pos & (1 << axis))) fail("duplicate coordinate property");
                if (!real || (L.pos_bytes && L.pos_bytes != bytes)) fail("coordinates must be float or double");
                L.pos[axis] = (int)L.stride, L.pos_at[axis] = L.props, L.pos_bytes = bytes;
                seen_pos |= 1 << axis;
            }
            if (nax >= 0) {
                if (loose && (seen_nrm & (1 << nax))) fail("duplicate normal property");
                if (!real || (L.nrm_bytes && L.nrm_bytes != bytes)) fail("normals must be float or double");
                L.nrm[nax] = (int)L.stride, L.nrm_at[nax] = L.props, L.nrm_bytes = bytes;
                seen_nrm |= 1 << nax;
            }
            L.stride += (size_t)bytes;
            L.props++;
        } else if (word == "end_header") {
            const auto end = in.tellg();
            if (end >= 0) L.header = static_cast<uint64_t>(end);
            break;
        }
    }
    if (!L.header) fail("no end_header");
    L.ascii = format == "ascii";
    L.swap = format == "binary_big_endian";
    if (!L.ascii && !L.swap && format != "binary_little_endian") fail("unknown PLY format");
    if (!vertex_first || (!loose && !L.count) || seen_pos != 7)
        fail("vertices must come first and carry x, y, z");
    if (loose && seen_nrm && seen_nrm != 7) fail("incomplete normal properties");
    L.has_nrm = seen_nrm == 7;
    return L;
}

PlyLayout read_ply_layout(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return read_ply_layout(in, p);
}

// Kept on rewrite: a geo-referenced cloud (an E57 import) sits millions of metres out.
bool ply_coordinates_double(const fs::path& p) {
    try {
        return read_ply_layout(p).pos_bytes == 8;
    } catch (const std::exception&) {
        return false;
    }
}

void load3(const char* r, const int o[3], int bytes, bool swap, double v[3]) {
    for (int k = 0; k < 3; k++) {
        char b[8];
        const int n = bytes == 8 ? 8 : 4;
        std::memcpy(b, r + o[k], (size_t)n);
        if (swap) std::reverse(b, b + n);
        float f;
        if (n == 8) std::memcpy(&v[k], b, 8);
        else std::memcpy(&f, b, 4), v[k] = f;
    }
}

void store3(char* r, const int o[3], int bytes, bool swap, const double v[3]) {
    for (int k = 0; k < 3; k++) {
        char b[8];
        const int n = bytes == 8 ? 8 : 4;
        if (n == 8) {
            std::memcpy(b, &v[k], 8);
        } else {
            const float f = static_cast<float>(v[k]);
            std::memcpy(b, &f, 4);
        }
        if (swap) std::reverse(b, b + n);
        std::memcpy(r + o[k], b, (size_t)n);
    }
}

struct PointMove {
    Sim3 delta;
    bool moves = false;
    bool rotates = false;

    PointMove(const Sim3& from, const Sim3& to) {
        const bool same_rotation = std::equal(from.R, from.R + 9, to.R);
        if (same_rotation) {
            delta.s = to.s / from.s;
            for (int i = 0; i < 3; ++i) delta.t[i] = to.t[i] - delta.s * from.t[i];
        } else {
            delta = to * from.inverse();
        }
        moves = !delta.is_identity(0);
        rotates = !same_rotation;
    }

    void apply(double v[3], int bytes, bool normal) const {
        if (normal) delta.rotate(v, v);
        else delta.apply(v, v);
        if (!finite3(v, bytes)) throw std::runtime_error("transformed point cloud exceeds its coordinate range");
    }
};

using PointTokens = std::array<std::pair<size_t, size_t>, 6>;

bool point_tokens(const std::string& row, const PlyLayout& layout, PointTokens& tokens) {
    auto space = [](char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; };
    size_t cur = 0;
    for (int i = 0; i < layout.props; ++i) {
        while (cur < row.size() && space(row[cur])) ++cur;
        const size_t start = cur;
        while (cur < row.size() && !space(row[cur])) ++cur;
        if (start == cur) return false;
        for (int k = 0; k < 3; ++k) {
            if (i == layout.pos_at[k]) tokens[k] = {start, cur - start};
            if (layout.has_nrm && i == layout.nrm_at[k]) tokens[k + 3] = {start, cur - start};
        }
    }
    while (cur < row.size() && space(row[cur])) ++cur;
    return cur == row.size();
}

bool load_ascii3(const std::string& row, const PointTokens& tokens, int first, double v[3]) {
    for (int i = 0; i < 3; ++i) {
        const auto [begin, size] = tokens[first + i];
        char* end = nullptr;
        v[i] = std::strtod(row.data() + begin, &end);
        if (end != row.data() + begin + size) return false;
    }
    return true;
}

bool move_point_row(std::string& row, const PlyLayout& layout, const PointMove& move) {
    if (!move.moves) return true;
    const bool rotate = layout.has_nrm && move.rotates;
    double p[3], n[3];
    if (!layout.ascii) {
        load3(row.data(), layout.pos, layout.pos_bytes, layout.swap, p);
        if (!finite3(p, 8)) return true;
        move.apply(p, layout.pos_bytes, false);
        store3(row.data(), layout.pos, layout.pos_bytes, layout.swap, p);
        if (rotate) {
            load3(row.data(), layout.nrm, layout.nrm_bytes, layout.swap, n);
            if (finite3(n, 8)) {
                move.apply(n, layout.nrm_bytes, true);
                store3(row.data(), layout.nrm, layout.nrm_bytes, layout.swap, n);
            }
        }
        return true;
    }
    PointTokens tokens{};
    if (!point_tokens(row, layout, tokens) || !load_ascii3(row, tokens, 0, p)) return false;
    if (!finite3(p)) return true;
    if (rotate && !load_ascii3(row, tokens, 3, n)) return false;
    move.apply(p, layout.pos_bytes, false);
    const bool write_normal = rotate && finite3(n, 8);
    if (write_normal) move.apply(n, layout.nrm_bytes, true);
    std::array<int, 6> order{0, 1, 2, 3, 4, 5};
    const auto end = order.begin() + (write_normal ? 6 : 3);
    std::sort(order.begin(), end, [&](int a, int b) { return tokens[a].first > tokens[b].first; });
    for (auto i = order.begin(); i != end; ++i) {
        const auto [begin, size] = tokens[*i];
        const auto v = *i < 3 ? p[*i] : n[*i - 3];
        const auto bytes = *i < 3 ? layout.pos_bytes : layout.nrm_bytes;
        char text[40];
        const int len = std::snprintf(text, sizeof text, bytes == 8 ? "%.17g" : "%.9g",
                                      bytes == 8 ? v : static_cast<double>(static_cast<float>(v)));
        row.replace(begin, size, text, static_cast<size_t>(len));
    }
    return true;
}

}  // namespace

bool LoosePointSave::write(const std::string& source, const std::string& path,
                           const std::vector<uint8_t>& keep, const Sim3& placement, bool over_source) {
    BufferedInputFile in(source, std::ios::binary);
    if (!in) {
        if (!over_source) return false;
        throw std::runtime_error("cannot read " + source);
    }
    PlyLayout layout;
    try {
        layout = read_ply_layout(in, source, true);
    } catch (const std::runtime_error&) {
        return false;
    }
    const auto live = [](const std::vector<uint8_t>& mask) {
        return static_cast<size_t>(std::count_if(mask.begin(), mask.end(), [](uint8_t b) { return b != 0; }));
    };
    if (layout.count != (on_disk_.empty() ? keep.size() : live(on_disk_))) return false;

    in.seekg(0);
    std::string header(static_cast<size_t>(layout.header), '\0');
    if (!in.read(header.data(), static_cast<std::streamsize>(header.size()))) return false;
    header.erase(layout.count_at, layout.count_size);
    if (!header_shape_.empty() && header != header_shape_) return false;

    AtomicOutputFile output(resolve_output_symlink(path));
    auto& out = output.stream();
    out.write(header.data(), static_cast<std::streamsize>(layout.count_at));
    // Keep the original width so an undo can restore the original header.
    out << std::string(layout.count_size, '0');
    out.write(header.data() + layout.count_at, static_cast<std::streamsize>(header.size() - layout.count_at));

    size_t written = 0;
    std::vector<uint8_t> next_disk;
    if (over_source) next_disk = keep;
    const PointMove disk_move(saved_, placement);
    std::vector<PointMove> deleted_moves;
    deleted_moves.reserve(deleted_frames_.size());
    for (const Sim3& frame : deleted_frames_) deleted_moves.emplace_back(frame, placement);
    std::map<size_t, DeletedRow> newly_deleted;
    std::string row(layout.ascii ? 0 : layout.stride, '\0');
    for (size_t i = 0; i < keep.size(); ++i) {
        const bool on_disk = on_disk_.empty() || on_disk_[i];
        const std::string* bytes = &row;
        const PointMove* move = &disk_move;
        bool keep_row = keep[i] != 0;
        if (on_disk) {
            PointTokens tokens{};
            if (layout.ascii) {
                if (!std::getline(in, row) || !point_tokens(row, layout, tokens)) return false;
                if (!in.eof()) row += '\n';
            } else if (!in.read(row.data(), static_cast<std::streamsize>(row.size()))) {
                return false;
            }
            if (!keep_row) {
                double p[3];
                if (layout.ascii) {
                    if (!load_ascii3(row, tokens, 0, p)) return false;
                } else {
                    load3(row.data(), layout.pos, layout.pos_bytes, layout.swap, p);
                }
                keep_row = !finite3(p);
                if (over_source) {
                    next_disk[i] = keep_row;
                    if (!keep_row && deleted_.find(i) == deleted_.end())
                        newly_deleted.emplace(i, DeletedRow{row, deleted_frames_.size()});
                }
            }
        } else if (keep_row) {
            const auto& deleted = deleted_.at(i);
            bytes = &deleted.bytes;
            move = &deleted_moves[deleted.frame];
        }
        if (!keep_row) continue;
        if (move->moves) {
            if (bytes != &row) row = *bytes;
            if (!move_point_row(row, layout, *move)) return false;
            bytes = &row;
        }
        out.write(bytes->data(), static_cast<std::streamsize>(bytes->size()));
        ++written;
    }
    for (int ch; (ch = in.get()) != std::char_traits<char>::eof();) {
        if (!layout.ascii || !std::isspace(ch)) return false;
        out.put(static_cast<char>(ch));
    }
    if (!in.eof() || in.bad()) throw std::runtime_error("read failed: " + source);
    in.close();

    const std::string count = std::to_string(written);
    if (count.size() > layout.count_size) return false;
    out.seekp(static_cast<std::streamoff>(layout.count_at));
    out << std::string(layout.count_size - count.size(), '0') << count;
    if (!newly_deleted.empty()) deleted_frames_.reserve(deleted_frames_.size() + 1);
    output.close_checked();
    output.commit();
    if (over_source) {
        if (!newly_deleted.empty()) {
            deleted_frames_.push_back(saved_);
            deleted_.merge(newly_deleted);
        }
        on_disk_.swap(next_disk);
        header_shape_.swap(header);
        saved_ = placement;
    }
    return true;
}

namespace {

// One vertex per line, the way every writer lays them out.
void move_ascii_vertices(std::istream& in, std::ostream& out, const PlyLayout& L, const Sim3& d,
                         const fs::path& src) {
    std::string line, word;
    std::vector<std::string> tok;
    char num[40];
    const auto edit = [&](const int at[3], int bytes, bool normal) {
        double p[3], q[3];
        for (int k = 0; k < 3; k++) {
            char* end = nullptr;
            p[k] = std::strtod(tok[(size_t)at[k]].c_str(), &end);
            if (!end || *end) throw std::runtime_error(src.string() + ": a vertex value is not a number");
        }
        if (normal) d.rotate(p, q);
        else d.apply(p, q);
        for (int k = 0; k < 3; k++) {
            std::snprintf(num, sizeof num, bytes == 8 ? "%.17g" : "%.9g", q[k]);
            tok[(size_t)at[k]] = num;
        }
    };
    for (uint64_t i = 0; i < L.count; i++) {
        if (!std::getline(in, line)) throw std::runtime_error(src.string() + " is truncated");
        std::istringstream f(line);
        tok.clear();
        while (f >> word) tok.push_back(word);
        if ((int)tok.size() != L.props)
            throw std::runtime_error(src.string() + ": a vertex is not one line");
        edit(L.pos_at, L.pos_bytes, false);
        if (L.has_nrm) edit(L.nrm_at, L.nrm_bytes, true);
        for (size_t k = 0; k < tok.size(); k++) out << (k ? " " : "") << tok[k];
        out << '\n';
    }
}

// Every other property of a vertex is kept as it was.
void write_moved_cloud(const fs::path& src, const fs::path& dst, const PlyLayout& L,
                       const Sim3& d) {
    BufferedInputFile in(src, std::ios::binary);
    BufferedOutputFile out(dst, std::ios::binary);
    if (!in || !out) throw std::runtime_error("cannot move " + src.string());
    std::vector<char> head((size_t)L.header);
    in.read(head.data(), (std::streamsize)head.size());
    out.write(head.data(), (std::streamsize)head.size());
    const size_t per = std::max<size_t>(1, kFileBufferBytes / L.stride);
    std::vector<char> buf(per * L.stride);
    if (L.ascii) move_ascii_vertices(in, out, L, d, src);
    for (uint64_t left = L.ascii ? 0 : L.count; left;) {
        const size_t n = (size_t)std::min<uint64_t>(per, left);
        const size_t bytes = n * L.stride;
        in.read(buf.data(), (std::streamsize)bytes);
        if ((size_t)in.gcount() != bytes) throw std::runtime_error(src.string() + " is truncated");
        for (size_t i = 0; i < n; i++) {
            char* rec = buf.data() + i * L.stride;
            double p[3], q[3];
            load3(rec, L.pos, L.pos_bytes, L.swap, p);
            d.apply(p, q);
            store3(rec, L.pos, L.pos_bytes, L.swap, q);
            if (!L.has_nrm) continue;
            load3(rec, L.nrm, L.nrm_bytes, L.swap, p);
            d.rotate(p, q);
            store3(rec, L.nrm, L.nrm_bytes, L.swap, q);
        }
        out.write(buf.data(), (std::streamsize)bytes);
        left -= n;
    }
    while (in.read(buf.data(), (std::streamsize)buf.size()) || in.gcount() > 0)
        out.write(buf.data(), in.gcount());
    close_checked(out, dst);
}

struct DenseCloud { fs::path ply; std::string key; Sim3 at; };

// Newest first, as dense::clouds orders them; backups never move.
std::vector<DenseCloud> dense_clouds_of(const std::string& dataset_dir, const SparseBaseline& b) {
    std::vector<DenseCloud> out;
    for (const dense::Cloud& c : dense::clouds(dataset_dir)) {
        const std::string name = c.ply.filename().string();
        if (name.size() >= 13 && name.compare(name.size() - 13, 13, ".original.ply") == 0) continue;
        DenseCloud d{c.ply, c.ply.generic_string(), b.saved};
        const auto it = b.dense.find(d.key);
        if (it != b.dense.end()) d.at = it->second;
        out.push_back(std::move(d));
    }
    return out;
}

bool dense_follows(SparseFormat f) { return f == SparseFormat::Colmap || f == SparseFormat::Nerfstudio; }

// A file of the save, written beside its target before anything is renamed.
struct Staged { fs::path part, target; const DenseCloud* cloud = nullptr; };

fs::path part_of(const fs::path& p) { return p.string() + ".edit.part"; }
}  // namespace

std::vector<std::string> sparse_dense_to_move(const std::string& dataset_dir, const Sim3* moved,
                                              const SparseBaseline& base) {
    const SparseFormat f = base.loaded() ? base.format : sparse_format_of(dataset_dir);
    std::vector<std::string> out;
    if (!dense_follows(f)) return out;
    const Sim3 to = moved ? *moved : Sim3();
    for (const DenseCloud& c : dense_clouds_of(dataset_dir, base))
        if (!(to * c.at.inverse()).is_identity(1e-10)) out.push_back(c.ply.string());
    return out;
}

std::vector<std::string> sparse_write_filtered(const std::string& dataset_dir,
                                               const SparseKeep& keep,
                                               const Sim3* moved,
                                               SparseBaseline* base,
                                               bool move_dense) {
    if (moved && moved->is_identity()) moved = nullptr;
    SparseBaseline local;
    if (!base) base = &local;
    if (!base->loaded()) *base = load_baseline(dataset_dir);
    const SparseBaseline& b = *base;
    const Sim3 to = moved ? *moved : Sim3();

    const std::vector<DenseCloud> clouds = dense_follows(b.format)
        ? dense_clouds_of(dataset_dir, b) : std::vector<DenseCloud>();
    std::vector<const DenseCloud*> moving;
    if (move_dense)
        for (const DenseCloud& c : clouds)
            if (!(to * c.at.inverse()).is_identity(1e-10)) moving.push_back(&c);
    // A dense run publishes in the frame it started from, so none may run while its clouds move.
    std::unique_ptr<FileLock> run_lock;
    if (!moving.empty()) {
        const fs::path work = dense::work_root(dataset_dir);
        fs::create_directories(work);
        try {
            run_lock = std::make_unique<FileLock>(work / "run.lock");
        } catch (const FileLock::Busy&) {
            throw std::runtime_error("a dense run is using " + dataset_dir + "; save when it ends");
        }
    }

    std::vector<std::string> written;
    std::vector<Staged> staged;
    std::vector<fs::path> backups;
    size_t images_stage = size_t(-1);
    bool images_filtered = false;
    const auto stage = [&](const fs::path& target, const std::string& body, bool backup = true) {
        if (backup) keep_original(target);
        staged.push_back({part_of(target), target});
        write_file(staged.back().part, body);
        written.push_back(target.string());
    };
    std::error_code ec;
    const auto drop_parts = [&](size_t from) {
        for (size_t i = from; i < staged.size(); i++) fs::remove(staged[i].part, ec);
    };
    try {
        const ImageDrops drop(b.source_dir, b.format == SparseFormat::Colmap, keep.drop_images);
        switch (b.format) {
            case SparseFormat::Colmap: {
                const auto& images_file = b.colmap.images;
                const auto& points_file = b.colmap.points;
                std::set<int32_t> dropped_ids;
                // A file an earlier save of the session moved has to be written back too.
                const bool undo = !moved && !b.saved.is_identity();
                const auto removed = removed_point_ids(b.points, points_file.text, keep.points);
                const bool edit_images = !drop.empty() || moved || undo;
                const auto stage_images = [&](const std::string& images) {
                    images_stage = staged.size();
                    stage(images_file.path, images);
                };
                if (edit_images || !removed.empty()) {
                    bool associations_filtered = false;
                    const auto images = images_file.text
                        ? filter_images_txt(b.images, drop, dropped_ids, moved, removed,
                                            associations_filtered)
                        : filter_images_bin(b.images, drop, dropped_ids, moved, removed,
                                            associations_filtered);
                    images_filtered = !dropped_ids.empty() || associations_filtered;
                    if (edit_images || images_filtered || b.images_filtered)
                        stage_images(images);
                } else if (b.images_filtered) {
                    stage_images(b.images);
                }
                // COLMAP itself reads rig_from_world in preference to the image's
                // own pose, so a model that has the file has to have it moved.
                if (!b.frames.empty() && (edit_images || b.images_filtered)) {
                    const std::string body = filter_frames_bin(b.frames, dropped_ids, moved);
                    if (!body.empty()) stage(images_file.path.parent_path() / "frames.bin", body);
                }
                stage(points_file.path,
                      points_file.text ? filter_points3d_txt(b.points, keep.points, dropped_ids, moved)
                                       : filter_points3d_bin(b.points, keep.points, dropped_ids, moved));
                break;
            }
            case SparseFormat::Nerfstudio:
            case SparseFormat::Metashape: {
                // A Metashape export is not ours to rewrite: the edit lands beside
                // it as the Nerfstudio dataset the parser reads first from then on.
                const bool ours = b.format == SparseFormat::Nerfstudio;
                JsonValue meta = json_parse(b.meta);
                std::string rel = ours ? b.ply_rel : std::string("points3D_edited.ply");
                if (rel.empty()) rel = "points3D.ply";
                Sim3 in_json;
                if (moved) in_json = to_json_frame(meta, *moved);
                const fs::path ply = fs::path(dataset_dir) / rel;
                if (ours) keep_original(ply);
                staged.push_back({part_of(ply), ply});
                write_ply_points_masked(staged.back().part.string(), b.cloud.xyz.data(),
                                        b.cloud.rgb.empty() ? nullptr : b.cloud.rgb.data(),
                                        (size_t)b.cloud.num(), keep.points.data(), keep.points.size(),
                                        moved ? &in_json : nullptr,
                                        b.cloud_double ? PlyCoordinates::Float64 : PlyCoordinates::Float32);
                written.push_back(ply.string());
                drop_frames(meta, drop);
                if (moved) move_frames(meta, in_json);
                set_string(meta, "ply_file_path", rel);
                const fs::path meta_path = fs::path(dataset_dir) / "transforms.json";
                JsonWriter w;
                json_write(w, meta);
                stage(meta_path, w.str(), ours);
                break;
            }
            default:
                throw std::runtime_error("no reconstruction to write back in " + dataset_dir);
        }
        // Dense clouds are written in the file's frame, transforms.json's applied_transform.
        const JsonValue meta = b.format == SparseFormat::Nerfstudio ? json_parse(b.meta) : JsonValue();
        for (const DenseCloud* c : moving) {
            Sim3 d = to * c->at.inverse();
            if (b.format == SparseFormat::Nerfstudio) d = to_json_frame(meta, d);
            const PlyLayout L = read_ply_layout(c->ply);
            staged.push_back({part_of(c->ply), c->ply, c});
            write_moved_cloud(c->ply, staged.back().part, L, d);
            written.push_back(c->ply.string());
            fs::path backup = c->ply;
            backup.replace_extension(".original.ply");
            if (fs::exists(backup, ec)) continue;
            const auto before = fs::last_write_time(c->ply);
            fs::copy_file(c->ply, backup);
            backups.push_back(backup);
            fs::last_write_time(backup, before, ec);
        }
    } catch (...) {
        drop_parts(0);
        for (const fs::path& p : backups) fs::remove(p, ec);
        throw;
    }

    // Where every cloud is now, before `saved` changes what an unlisted one means.
    for (const DenseCloud& c : clouds) base->dense[c.key] = c.at;
    // Sparse files first: a retry rewrites them all from the baseline, and each cloud
    // from the placement recorded once its own rename lands.
    const size_t sparse = staged.size() - moving.size();
    const auto now = fs::file_time_type::clock::now();
    for (size_t i = 0; i < staged.size(); i++) {
        try {
            replace_file(staged[i].part, staged[i].target);
        } catch (...) {
            drop_parts(i);
            throw;
        }
        if (i == images_stage) base->images_filtered = images_filtered;
        if (i + 1 == sparse) base->saved = to;
        const DenseCloud* c = staged[i].cloud;
        if (!c) continue;
        base->dense[c->key] = to;
        // Stamped by age rank, newest now, so the default seed stays the same cloud.
        const auto rank = (int64_t)(c - clouds.data());
        fs::last_write_time(c->ply, now - std::chrono::seconds(rank), ec);
    }
    return written;
}

std::vector<std::string> sparse_write_copy(const std::string& dataset_dir,
                                           const std::string& out_dir,
                                           const SparseKeep& keep,
                                           const Sim3* moved,
                                           SparseBaseline* loaded) {
    std::error_code ec;
    const fs::path sparse = fs::path(out_dir) / "sparse";
    if (fs::exists(sparse, ec))
        throw std::runtime_error(sparse.string() + " already exists");
    return sparse_write_model(dataset_dir, (sparse / "0").string(), keep, moved, loaded);
}

std::vector<std::string> sparse_write_model(const std::string& dataset_dir,
                                            const std::string& model_dir,
                                            const SparseKeep& keep,
                                            const Sim3* moved,
                                            SparseBaseline* loaded) {
    SparseBaseline local;
    if (!loaded) loaded = &local;
    if (!loaded->loaded()) *loaded = load_baseline(dataset_dir);
    const SparseBaseline& base = *loaded;
    if (base.format != SparseFormat::Colmap)
        throw std::runtime_error("only a COLMAP reconstruction can be saved as a copy");
    std::error_code ec;
    const fs::path model(model_dir);
    if (fs::exists(model, ec) && !fs::is_empty(model, ec))
        throw std::runtime_error(model.string() + " already exists");
    fs::create_directories(model, ec);
    if (ec) throw std::runtime_error("cannot create " + model.string());
    const fs::path images = model / base.colmap.images.path.filename();
    const fs::path points = model / base.colmap.points.path.filename();
    const fs::path frames = model / "frames.bin";
    for (fs::directory_iterator it(base.colmap.images.path.parent_path(), ec), end; !ec && it != end;
         it.increment(ec)) {
        const fs::path name = it->path().filename();
        if (!it->is_regular_file(ec) || it->path().extension() == ".orig" ||
            name == images.filename() || name == points.filename() ||
            name == frames.filename())
            continue;
        fs::copy_file(it->path(), model / name, ec);
        if (ec) throw std::runtime_error("cannot copy " + it->path().string());
    }
    SparseBaseline b = base;
    b.colmap.cameras.path = model / base.colmap.cameras.path.filename();
    b.colmap.images.path = images;
    b.colmap.points.path = points;
    b.images_filtered = false;
    std::vector<std::string> written = sparse_write_filtered(model_dir, keep, moved, &b);
    // Only what the edit changed was written; the rest is the model as found.
    if (!fs::exists(images, ec)) write_file(images, b.images);
    if (!b.frames.empty() && !fs::exists(frames, ec)) write_file(frames, b.frames);
    return written;
}

}  // namespace spirula
