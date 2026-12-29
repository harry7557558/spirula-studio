// MetashapeParser.cpp -- Agisoft Metashape dataset reader for DatasetParser.h.
//
// Inputs: a camera-export .xml (+ a point-export .ply), and an optional .psx
// project whose camera_id -> photo-path table disambiguates image filenames
// (several image subdirectories sharing basenames, e.g. multi-lens rigs).
// Without an .xml the .psx project is read instead: its chunk document is the
// same <chunk> an export writes, and its tie points are the cloud.
// The cameras become a transforms.json-shaped meta for parse_nerfstudio_meta.

#include "data/ImageDiscovery.h"
#include "data/DatasetParser.h"
#include "i18n/catalog/Data.h"
#include "data/Json.h"
#include "data/Xml.h"
#include "data/parsers/DatasetPaths.h"

#include "external/miniz.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace dmsg = spirula::i18n::msg::data;
using spirula::i18n::format;

namespace fs = std::filesystem;

namespace {

// ===========================================================================
// JsonValue construction helpers
// ===========================================================================

JsonValue jnum(double v) {
    JsonValue j; j.type = JsonValue::Type::Number; j.num = v; return j;
}
JsonValue jstr(std::string s) {
    JsonValue j; j.type = JsonValue::Type::String; j.str = std::move(s); return j;
}
JsonValue jarr() { JsonValue j; j.type = JsonValue::Type::Array;  return j; }
JsonValue jobj() { JsonValue j; j.type = JsonValue::Type::Object; return j; }

void jset(JsonValue& obj, const char* key, JsonValue v) {
    obj.obj.emplace_back(key, std::move(v));
}


// ===========================================================================
// Camera-label / photo-path -> image-filename matching
// Partial matches for training retain the metashape_utils.py behavior.
// ===========================================================================

std::string norm_slashes(std::string s) {
    std::replace(s.begin(), s.end(), '\\', '/');
    return s;
}

std::string_view photo_basename(std::string_view path) {
    const size_t slash = path.rfind('/');
    return slash == std::string_view::npos ? path : path.substr(slash + 1);
}

using PhotoIndex = std::map<std::string_view, std::vector<std::string_view>>;

size_t common_suffix_len(std::string_view a, std::string_view b) {
    size_t n = std::min(a.size(), b.size()), i = 0;
    while (i < n && a[a.size()-1-i] == b[b.size()-1-i]) i++;
    return i;
}

std::vector<std::string> match_suffix(const std::vector<std::string>& names,
                                      const std::string& s) {
    std::string q = norm_slashes(s);
    size_t best = 0;
    std::vector<std::string> matches;
    for (const std::string& name : names) {
        const size_t l = common_suffix_len(q, name);
        if (l > best) { best = l; matches.clear(); }
        if (l == best && l > 0) matches.push_back(name);
    }
    return matches;
}

bool ends_with_path(std::string_view path, std::string_view suffix) {
    if (suffix.size() > path.size()) return false;
    const size_t pos = path.size() - suffix.size();
    return (pos == 0 || path[pos-1] == '/') && path.substr(pos) == suffix;
}

std::string_view match_declared_photo(const PhotoIndex& names,
                                      std::string_view declared,
                                      const fs::path& absolute_root,
                                      const std::vector<std::string_view>& claims) {
    const auto named = names.find(photo_basename(declared));
    if (named == names.end()) return {};
    const fs::path declared_path(declared);
    const bool absolute = declared_path.is_absolute();
    const std::string relative = absolute
        ? declared_path.lexically_relative(absolute_root).generic_string() : std::string{};
    const std::string_view exact = absolute ? std::string_view(relative) : declared;
    size_t best = 0;
    std::string_view match;
    for (const auto name : named->second) {
        if (name == exact) return name;
        size_t len = common_suffix_len(name, declared);
        while (len != 0 &&
               ((len != declared.size() && declared[declared.size() - len - 1] != '/') ||
                (len != name.size() && name[name.size() - len - 1] != '/')))
            --len;
        if (len > best) {
            best = len;
            match = name;
        } else if (len == best) {
            match = {};
        }
    }
    if (match.empty()) return {};
    const auto suffix = declared.substr(declared.size() - best);
    // A single surviving photo does not settle competing declarations.
    for (const auto other : claims)
        if (other != declared && ends_with_path(other, suffix))
            return {};
    return match;
}

std::string_view photo_stem(std::string_view path) {
    const auto base = photo_basename(path);
    const size_t dot = base.rfind('.');
    if (dot == std::string_view::npos || dot == 0) return path;
    return path.substr(0, path.size() - base.size() + dot);
}

std::vector<std::string> match_full_label(const PhotoIndex& names, const std::string& s) {
    const std::string label = norm_slashes(s);
    const auto named = names.find(photo_basename(label));
    if (named == names.end()) return {};
    std::vector<std::string> matches;
    for (const auto path : named->second)
        if (ends_with_path(path, label) || ends_with_path(photo_stem(path), label))
            matches.emplace_back(path);
    return matches;
}

std::vector<std::string> match_partial_label(const std::vector<std::string>& names,
                                             const std::string& s) {
    const std::string q = norm_slashes(s);
    for (size_t len = q.size(); len > 0; len--) {
        const std::string_view needle(q.data(), len);
        std::vector<std::string> matches;
        for (const std::string& name : names)
            if (name.find(needle) != std::string::npos) matches.push_back(name);
        if (!matches.empty()) return matches;
    }
    return {};
}


// ===========================================================================
// find_metashape_cameras_dict: camera_id -> photo path from the .psx
// project's .files tree (plain XMLs and doc.xml inside zips)
// ===========================================================================

bool cameras_dict_from_xml(const XmlNode& root,
                           std::map<std::string, std::string>& out) {
    const XmlNode* cameras = root.find("cameras");
    if (!cameras) return false;
    std::map<std::string, std::string> d;
    for (const XmlNode* cam : cameras->findall("camera")) {
        const std::string* cid = cam->attr("camera_id");
        const XmlNode* photo = cam->find("photo");
        if (!cid || !photo) continue;
        if (const std::string* path = photo->attr("path")) d[*cid] = *path;
    }
    if (d.empty()) return false;
    out = std::move(d);
    return true;
}

bool ends_with_ci(const std::string& s, const char* suffix) {
    size_t n = std::strlen(suffix);
    if (s.size() < n) return false;
    for (size_t i = 0; i < n; i++)
        if (std::tolower((unsigned char)s[s.size()-n+i]) != suffix[i]) return false;
    return true;
}

bool is_photo_candidate(const fs::path& path) {
    const auto extension = path.extension().string();
    for (const char* ext : {".jpg", ".jpeg", ".jfif", ".insp", ".png", ".bmp",
                           ".tif", ".tiff", ".exr", ".hdr", ".tga", ".psd",
                           ".gif", ".pic", ".ppm", ".pgm", ".pnm", ".webp"}) {
        if (extension.size() == std::strlen(ext) && ends_with_ci(extension, ext))
            return true;
    }
    return false;
}

bool find_metashape_cameras_dict(const fs::path& root_dir,
                                 std::map<std::string, std::string>& out) {
    if (!dsparse::paths::directory(root_dir)) return false;
    const auto* input = spirula::stream_input::active();
    const auto inspect = [&](const fs::path& file) {
        const auto path = file.string();
        const bool xml = ends_with_ci(path, ".xml");
        if (!xml && !ends_with_ci(path, ".zip")) return false;
        if (input) input->reference(root_dir, file.lexically_relative(root_dir).generic_u8string());
        if (xml) {
            try {
                if (cameras_dict_from_xml(xml_parse_file(path), out)) return true;
            } catch (const std::exception&) {}
            return false;
        }

        mz_zip_archive za;
        std::memset(&za, 0, sizeof(za));
        if (!mz_zip_reader_init_file(&za, path.c_str(), 0)) return false;
        int n = (int)mz_zip_reader_get_num_files(&za);
        for (int i = 0; i < n; i++) {
            mz_zip_archive_file_stat st;
            if (!mz_zip_reader_file_stat(&za, i, &st)) continue;
            if (!ends_with_ci(st.m_filename, ".xml")) continue;
            size_t size = 0;
            void* data = mz_zip_reader_extract_to_heap(&za, i, &size, 0);
            if (!data) continue;
            std::string content((const char*)data, size);
            mz_free(data);
            try {
                if (cameras_dict_from_xml(xml_parse(content), out)) {
                    mz_zip_reader_end(&za);
                    return true;
                }
            } catch (const std::exception&) {}
        }
        mz_zip_reader_end(&za);
        return false;
    };
    if (input) {
        for (const auto& file : input->list(root_dir, true))
            if (inspect(file)) return true;
    } else {
        for (fs::recursive_directory_iterator it(root_dir), end; it != end; ++it)
            if (!image_discovery::skip_hidden(it) && it->is_regular_file() && inspect(it->path()))
                return true;
    }
    return false;
}


// ===========================================================================
// .psx project: <name>.files/project.zip -> chunk.zip -> frame.zip ->
// point_cloud.zip, each a doc.xml naming the next by a path relative to the
// directory of the zip it is in.
// ===========================================================================

std::string zip_entry(const fs::path& zip, const char* name) {
    mz_zip_archive za;
    std::memset(&za, 0, sizeof(za));
    if (!mz_zip_reader_init_file(&za, zip.string().c_str(), 0))
        throw std::runtime_error("MetashapeParser: cannot open " + zip.string());
    size_t size = 0;
    void* data = mz_zip_reader_extract_file_to_heap(&za, name, &size, 0);
    mz_zip_reader_end(&za);
    if (!data)
        throw std::runtime_error("MetashapeParser: " + zip.string() + " has no " + name);
    std::string out((const char*)data, size);
    mz_free(data);
    return out;
}

const std::string* child_path(const XmlNode& doc, const char* tag) {
    const XmlNode* n = doc.find(tag);
    return n ? n->attr("path") : nullptr;
}

// path="{projectname}.files/project.zip"; empty when the .psx names none.
fs::path psx_project_zip(const fs::path& psx_path) {
    XmlNode psx = xml_parse_file(psx_path.string());
    const std::string* rel = psx.attr("path");
    if (!rel) return {};
    std::string expanded = *rel;
    const std::string token = "{projectname}";
    if (size_t pos = expanded.find(token); pos != std::string::npos)
        expanded.replace(pos, token.size(), psx_path.stem().string());
    return dsparse::paths::reference(psx_path.parent_path(), expanded);
}

struct PsxProject {
    XmlNode chunk;
    std::map<std::string, std::string> photos;   // camera_id -> photo path
    fs::path cloud_zip;                          // empty: no tie points
    XmlNode cloud;
};

PsxProject read_psx_project(const fs::path& psx_path) {
    const fs::path project_zip = psx_project_zip(psx_path);
    if (project_zip.empty())
        throw std::runtime_error("MetashapeParser: " + psx_path.string() +
                                 " names no project archive");
    XmlNode project = xml_parse(zip_entry(project_zip, "doc.xml"));
    const XmlNode* chunks = project.find("chunks");
    if (!chunks || chunks->findall("chunk").empty())
        throw std::runtime_error("MetashapeParser: " + psx_path.string() +
                                 " has no chunks");
    const XmlNode* chunk_ref = chunks->findall("chunk")[0];
    if (const std::string* active = chunks->attr("active_id"))
        for (const XmlNode* c : chunks->findall("chunk"))
            if (const std::string* id = c->attr("id"); id && *id == *active) chunk_ref = c;
    const std::string* chunk_rel = chunk_ref->attr("path");
    if (!chunk_rel)
        throw std::runtime_error("MetashapeParser: " + psx_path.string() +
                                 " has a chunk without a path");

    PsxProject out;
    const auto chunk_zip = dsparse::paths::reference(project_zip.parent_path(), *chunk_rel);
    out.chunk = xml_parse(zip_entry(chunk_zip, "doc.xml"));

    // Photos and tie points live in the chunk's first frame; more than one is
    // a 4D (time-sequence) chunk, whose later frames reuse the same cameras.
    const XmlNode* frames = out.chunk.find("frames");
    const XmlNode* frame_ref = frames ? frames->find("frame") : nullptr;
    const std::string* frame_rel = frame_ref ? frame_ref->attr("path") : nullptr;
    if (!frame_rel) return out;
    const auto frame_zip = dsparse::paths::reference(chunk_zip.parent_path(), *frame_rel);
    XmlNode frame = xml_parse(zip_entry(frame_zip, "doc.xml"));
    cameras_dict_from_xml(frame, out.photos);
    if (const std::string* cloud_rel = child_path(frame, "point_cloud")) {
        out.cloud_zip = dsparse::paths::reference(frame_zip.parent_path(), *cloud_rel);
        out.cloud = xml_parse(zip_entry(out.cloud_zip, "doc.xml"));
    }
    return out;
}

// The tie points of one component (all of them for "") through `xf`, a
// row-major similarity, coloured by their track.
ColmapPoints3D psx_tie_points(const PsxProject& project, const std::string& component,
                              const std::array<double, 16>& xf) {
    ColmapPoints3D pts;
    if (project.cloud_zip.empty()) return pts;

    std::vector<uint8_t> track_rgb;
    if (const std::string* rel = child_path(project.cloud, "tracks")) {
        PlyVertexReader tracks(zip_entry(project.cloud_zip, rel->c_str()), *rel);
        int ir = tracks.column("red"), ig = tracks.column("green"), ib = tracks.column("blue");
        if (ir >= 0 && ig >= 0 && ib >= 0) {
            track_rgb.reserve(tracks.count() * 3);
            tracks.each({ir, ig, ib}, [&](const double* v) {
                for (int k = 0; k < 3; k++)
                    track_rgb.push_back((uint8_t)std::min(std::max(v[k], 0.0), 255.0));
            });
        }
    }

    for (const XmlNode* points : project.cloud.findall("points")) {
        const std::string* comp = points->attr("component_id");
        const std::string* rel = points->attr("path");
        if (!rel || (!component.empty() && comp && *comp != component)) continue;
        PlyVertexReader ply(zip_entry(project.cloud_zip, rel->c_str()), *rel);
        int ix = ply.column("x"), iy = ply.column("y"), iz = ply.column("z");
        int id = ply.column("id"), valid = ply.column("valid");
        if (ix < 0 || iy < 0 || iz < 0)
            throw std::runtime_error("MetashapeParser: " + *rel + " has no x/y/z");
        std::vector<int> cols = {ix, iy, iz, id < 0 ? ix : id, valid < 0 ? ix : valid};
        pts.xyz.reserve(pts.xyz.size() + ply.count() * 3);
        pts.rgb.reserve(pts.rgb.size() + ply.count() * 3);
        ply.each(cols, [&](const double* v) {
            if (valid >= 0 && v[4] == 0.0) return;
            for (int r = 0; r < 3; r++)
                pts.xyz.push_back(xf[r*4]*v[0] + xf[r*4 + 1]*v[1] +
                                  xf[r*4 + 2]*v[2] + xf[r*4 + 3]);
            const size_t t = id < 0 ? SIZE_MAX : (size_t)v[3];
            for (int k = 0; k < 3; k++)
                pts.rgb.push_back(t < track_rgb.size() / 3 ? track_rgb[t*3 + k] : 128);
        });
    }
    return pts;
}


// ===========================================================================
// Input-file discovery.
// Relative paths resolve against the dataset dir; empty = the unique
// candidate with that extension in the dataset dir.
// ===========================================================================

fs::path resolve_input(const fs::path& root, const std::string& configured,
                       const char* ext, bool required, const char* flag) {
    const auto* input = spirula::stream_input::active();
    if (!configured.empty()) {
        fs::path p = input ? input->reference(root, configured) : fs::path(configured);
        if (p.is_relative()) p = root / p;
        if (!input && !fs::exists(p))
            throw std::runtime_error("MetashapeParser: " + p.string() +
                                     " does not exist");
        if (!ends_with_ci(p.string(), ext))
            throw std::runtime_error("MetashapeParser: " + p.string() +
                                     " must have a " + ext + " extension");
        return p;
    }
    std::vector<fs::path> found;
    if (input) {
        for (const auto& file : input->list(root, false))
            if (ends_with_ci(file.string(), ext))
                found.push_back(input->reference(root, file.filename().generic_u8string()));
    } else {
        for (const auto& entry : fs::directory_iterator(root))
            if (entry.is_regular_file() && !image_discovery::is_hidden(entry.path()) &&
                ends_with_ci(entry.path().string(), ext))
                found.push_back(entry.path());
    }
    if (found.size() > 1)
        throw std::runtime_error(std::string("MetashapeParser: multiple ") + ext +
                                 " files found in dataset dir; specify using --" + flag);
    if (found.empty()) {
        if (required)
            throw std::runtime_error(std::string("MetashapeParser: no ") + ext +
                                     " file found in dataset dir; specify using --" + flag);
        return {};
    }
    std::printf("%s\n",
                format(dmsg::ms_using_file, {ext, found[0].string()}).c_str());
    return found[0];
}


double attr_double(const XmlNode& node, const char* name, double def) {
    const std::string* v = node.attr(name);
    return v ? std::atof(v->c_str()) : def;
}

// _find_param: child element text as double, 0 when absent.
double child_double(const XmlNode& node, const char* tag) {
    const XmlNode* c = node.find(tag);
    return c ? std::atof(c->text.c_str()) : 0.0;
}

std::vector<double> split_doubles(const std::string& text) {
    std::vector<double> out;
    const char* p = text.c_str();
    char* end = nullptr;
    for (;;) {
        double v = std::strtod(p, &end);
        if (end == p) break;
        out.push_back(v);
        p = end;
    }
    return out;
}

std::vector<std::string> split_tokens(const std::string& text) {
    std::vector<std::string> out;
    size_t i = 0;
    while (i < text.size()) {
        while (i < text.size() && std::isspace((unsigned char)text[i])) i++;
        size_t j = i;
        while (j < text.size() && !std::isspace((unsigned char)text[j])) j++;
        if (j > i) out.push_back(text.substr(i, j - i));
        i = j;
    }
    return out;
}

}  // namespace


// ===========================================================================
// metashape_meta / parse_metashape_dataset
// ===========================================================================

JsonValue metashape_meta(const std::string& dataset_dir,
                         const DatasetParserConfig& cfg,
                         ColmapPoints3D* psx_points) {
    fs::path root(dataset_dir);
    const auto* input = spirula::stream_input::active();
    if (!dsparse::paths::directory(root))
        throw std::runtime_error("MetashapeParser: dataset dir " + dataset_dir +
                                 " not found");

    fs::path xml_path = resolve_input(root, cfg.metashape_xml, ".xml", false,
                                      "metashape-xml");
    fs::path psx_path = resolve_input(root, cfg.metashape_psx, ".psx", false,
                                      "metashape-psx");
    if (xml_path.empty() && psx_path.empty())
        throw std::runtime_error("MetashapeParser: no camera-export .xml or .psx "
                                 "project found in dataset dir; specify using "
                                 "--metashape-xml or --metashape-psx");
    const bool project_only = xml_path.empty();
    // Optional: an XML alone is poses, which the trainer seeds at random
    // (--random-init) and the viewer draws as frustums. A project has its own
    // tie points, so only a .ply named outright replaces them.
    fs::path ply_path;
    if (!project_only || !cfg.metashape_ply.empty())
        ply_path = resolve_input(root, cfg.metashape_ply, ".ply", false,
                                 "metashape-ply");

    // ---- .psx camera_id -> photo path table --------------------------------
    std::map<std::string, std::string> camera_dict;
    bool have_camera_dict = false;
    PsxProject project;
    if (project_only) {
        project = read_psx_project(psx_path);
        camera_dict = project.photos;
        have_camera_dict = !camera_dict.empty();
    } else if (!psx_path.empty()) {
        const fs::path project_zip = psx_project_zip(psx_path);
        if (!project_zip.empty())
            have_camera_dict =
                find_metashape_cameras_dict(project_zip.parent_path(), camera_dict);
        if (!have_camera_dict)
            std::fprintf(stderr, "%s %s\n", dmsg::word_warning.get(),
                         format(dmsg::ms_no_camera_table,
                                {psx_path.string()}).c_str());
    }

    // Fuzzy substring/suffix fallback could silently bind an undeclared path
    // to a different image on a worker. Resolve explicit photo claims exactly.
    const auto image_dir = dsparse::paths::candidate(root, cfg.image_dir);
    const bool whole_names = input || !cfg.require_image_files || cfg.require_resolved_metashape_photo;
    const fs::path absolute_root = !input && whole_names && have_camera_dict
        ? fs::absolute(root).lexically_normal() : fs::path{};
    PhotoIndex claims_by_basename;
    if (whole_names) {
        for (auto& [_, path] : camera_dict) {
            if (input) {
                const auto candidate = dsparse::paths::candidate(root, path);
                const auto& base = dsparse::paths::regular(candidate) ? root : image_dir;
                path = input->reference(base, path).lexically_relative(root).generic_u8string();
            } else {
                path = fs::path(norm_slashes(std::move(path))).lexically_normal().generic_string();
                claims_by_basename[photo_basename(path)].push_back(path);
            }
        }
    }

    // ---- Image file list (relative to the dataset dir) ---------------------
    const bool have_images = dsparse::paths::directory(image_dir);
    if (!have_images && cfg.require_image_files)
        throw std::runtime_error("MetashapeParser: image directory " +
                                 image_dir.string() +
                                 " does not exist; specify using --image-dir");
    std::vector<std::string> image_filenames;
    if (have_images && !cfg.image_names.empty()) {
        for (const auto& name : cfg.image_names) {
            const auto path = dsparse::paths::candidate(image_dir, name).lexically_normal();
            if (have_camera_dict || is_photo_candidate(path))
                image_filenames.push_back(path.lexically_relative(root).generic_u8string());
        }
    } else if (have_images && input) {
        if (!have_camera_dict)
            for (const auto& file : input->list(image_dir, true))
                if (!image_discovery::ignored_relative(file.lexically_relative(image_dir)) &&
                    is_photo_candidate(file))
                    image_filenames.push_back(file.lexically_relative(root).generic_u8string());
    } else if (have_images) {
        for (fs::recursive_directory_iterator it(image_dir), end; it != end; ++it) {
            if (image_discovery::skip_ignored(it)) continue;
            if (it->is_regular_file() &&
                (!whole_names || have_camera_dict || is_photo_candidate(it->path())))
                image_filenames.push_back(fs::relative(it->path(), root).generic_string());
        }
    }

    PhotoIndex image_index;
    if (whole_names) {
        for (const std::string_view path : image_filenames) {
            image_index[photo_basename(path)].push_back(path);
            if (!have_camera_dict) {
                const auto stem = photo_stem(path);
                if (stem != path) image_index[photo_basename(stem)].push_back(path);
            }
        }
    }

    // ---- The <chunk>: an export's first child, or the project's own --------
    const std::string source = project_only ? psx_path.string() : xml_path.string();
    XmlNode doc;
    if (!project_only) {
        doc = xml_parse_file(xml_path.string());
        if (doc.children.empty())
            throw std::runtime_error("MetashapeParser: empty document in " + source);
    }
    const XmlNode& chunk = project_only ? project.chunk : doc.children[0];

    const XmlNode* sensors = chunk.find("sensors");
    if (!sensors)
        throw std::runtime_error("MetashapeParser: no sensors found");

    // Sensor id -> transforms.json-style intrinsics fields.
    std::map<std::string, JsonValue> sensor_dict;
    for (const XmlNode* sensor : sensors->iter("sensor")) {
        const std::string* idp = sensor->attr("id");
        if (!idp) continue;
        std::string type = sensor->attr("type") ? *sensor->attr("type") : "";

        // Calibrated sensors only (spherical/cylindrical need none).
        bool intrinsic_free = (type == "spherical" || type == "cylindrical");
        if (!intrinsic_free && !sensor->find("calibration")) continue;

        std::string camera_model;
        if (type == "frame")                camera_model = "PINHOLE";
        else if (type == "fisheye" ||
                 type == "equidistant_fisheye") camera_model = "FISHEYE";
        else if (type == "equisolid_fisheye")   camera_model = "EQUISOLID";
        else if (type == "spherical")           camera_model = "EQUIRECTANGULAR";
        else
            // cylindrical, RPC, ...
            throw std::runtime_error(
                "MetashapeParser: unsupported Metashape sensor type '" + type + "'");

        const XmlNode* resolution = sensor->find("resolution");
        if (!resolution)
            throw std::runtime_error("MetashapeParser: sensor " + *idp +
                                     " has no resolution");
        double w = attr_double(*resolution, "width", 0);
        double h = attr_double(*resolution, "height", 0);

        // First calibration whose class attribute exists and != "initial"
        // (ElementTree calibration[@class!='initial'] semantics).
        const XmlNode* calib = nullptr;
        for (const XmlNode* c : sensor->findall("calibration")) {
            const std::string* cls = c->attr("class");
            if (cls && *cls != "initial") { calib = c; break; }
        }

        JsonValue s = jobj();
        jset(s, "camera_model", jstr(camera_model));
        jset(s, "w", jnum(w));
        jset(s, "h", jnum(h));
        if (!calib) {
            if (!intrinsic_free)
                throw std::runtime_error("MetashapeParser: sensor " + *idp +
                                         " has no adjusted calibration");
            jset(s, "fl_x", jnum(w / 2.0));
            jset(s, "fl_y", jnum(h));
            jset(s, "cx", jnum(w / 2.0));
            jset(s, "cy", jnum(h / 2.0));
        } else {
            const XmlNode* f = calib->find("f");
            if (!f)
                throw std::runtime_error("MetashapeParser: focal length not "
                                         "found for sensor " + *idp);
            double fl = std::atof(f->text.c_str());
            jset(s, "fl_x", jnum(fl));
            jset(s, "fl_y", jnum(fl));
            jset(s, "cx", jnum(child_double(*calib, "cx") + w / 2.0));
            jset(s, "cy", jnum(child_double(*calib, "cy") + h / 2.0));
            jset(s, "k1", jnum(child_double(*calib, "k1")));
            jset(s, "k2", jnum(child_double(*calib, "k2")));
            jset(s, "k3", jnum(child_double(*calib, "k3")));
            jset(s, "k4", jnum(child_double(*calib, "k4")));
            // Metashape p1/p2 are swapped relative to OpenCV; b1/b2 are in
            // pixels, ours are relative to f (metashape_utils.py:259-262).
            jset(s, "p1", jnum(child_double(*calib, "p2")));
            jset(s, "p2", jnum(child_double(*calib, "p1")));
            jset(s, "b1", jnum(child_double(*calib, "b1") / fl));
            jset(s, "b2", jnum(child_double(*calib, "b2") / fl));
            // Metashape's k4 is the 4th RADIAL term, not OpenCV's first
            // rational denominator, so say so rather than let the nerfstudio
            // back end guess from which keys are present.
            jset(s, "camera_distortion", jstr("THIN_PRISM"));
            // PhotoScan <= 1.5 multiplied the tangential terms by
            // (1 + P3 r^2 + P4 r^4); nothing here carries that.
            if (child_double(*calib, "p3") != 0.0 ||
                child_double(*calib, "p4") != 0.0)
                throw std::runtime_error(
                    "MetashapeParser: sensor " + *idp + " has nonzero p3/p4 "
                    "(the pre-1.6 tangential scaling), which no supported "
                    "distortion model carries");
        }
        sensor_dict.emplace(*idp, std::move(s));
    }

    // ---- Components: alignment transforms + camera-id groups ----------------
    std::map<std::string, std::array<double, 16>> component_transforms;
    std::vector<std::pair<std::string, std::vector<std::string>>> component_groups;
    if (const XmlNode* components = chunk.find("components")) {
        for (const XmlNode* component : components->iter("component")) {
            const std::string* cidp = component->attr("id");
            std::string cid = cidp ? *cidp : "";
            if (const XmlNode* transform = component->find("transform")) {
                std::array<double, 16> m = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
                double s = 1.0;
                if (const XmlNode* scale = transform->find("scale"))
                    s = std::atof(scale->text.c_str());
                if (const XmlNode* rotation = transform->find("rotation")) {
                    std::vector<double> r = split_doubles(rotation->text);
                    if (r.size() >= 9)
                        for (int i = 0; i < 3; i++)
                            for (int j = 0; j < 3; j++)
                                m[i*4 + j] = r[i*3 + j];
                }
                for (int i = 0; i < 3; i++)
                    for (int j = 0; j < 3; j++) m[i*4 + j] *= s;
                if (const XmlNode* translation = transform->find("translation")) {
                    std::vector<double> t = split_doubles(translation->text);
                    if (t.size() >= 3)
                        for (int i = 0; i < 3; i++) m[i*4 + 3] = t[i];
                }
                component_transforms[cid] = m;
            }
            // camera_ids live inside <partition>, hence the recursive iter.
            std::vector<std::string> ids;
            for (const XmlNode* ci : component->iter("camera_ids")) {
                std::vector<std::string> toks = split_tokens(ci->text);
                ids.insert(ids.end(), toks.begin(), toks.end());
            }
            if (!ids.empty()) component_groups.emplace_back(cid, std::move(ids));
        }
    }

    // ---- Cameras: filename match + sensor + transform ------------------------
    const XmlNode* cameras = chunk.find("cameras");
    if (!cameras)
        throw std::runtime_error("MetashapeParser: cameras not found in " + source);
    // Rather than one missing-transform warning per photo of an unaligned project.
    const std::vector<const XmlNode*> all_cameras = cameras->iter("camera");
    if (std::none_of(all_cameras.begin(), all_cameras.end(),
                     [](const XmlNode* c) { return c->find("transform") != nullptr; }))
        throw std::runtime_error("MetashapeParser: no camera in " + source +
                                 " is aligned; align the photos in Metashape first");

    struct ValidCamera {
        std::vector<double> transform;   // 16, row-major
        std::string component_id;
        JsonValue frame;                 // file_path + sensor fields
    };
    std::map<std::string, ValidCamera> valid_cameras;
    std::vector<std::string> valid_order;
    int64_t num_skipped = 0;

    // <camera> elements can be nested inside <group>, hence the recursive iter.
    for (const XmlNode* camera : all_cameras) {
        const std::string* cam_id = camera->attr("id");
        if (!cam_id) continue;
        const std::string* label = camera->attr("label");
        std::string label_s = label ? *label : ("camera " + *cam_id);

        const auto photo = camera_dict.find(*cam_id);
        std::string_view resolved;
        std::vector<std::string> matches;
        if (photo != camera_dict.end()) {
            if (input) {
                resolved = photo->second;
            } else if (whole_names) {
                const auto& path = photo->second;
                if (!path.empty())
                    resolved = match_declared_photo(
                        image_index, path, absolute_root,
                        claims_by_basename.at(photo_basename(path)));
            } else {
                matches = match_suffix(image_filenames, photo->second);
            }
        } else if (!have_camera_dict) {
            if (input) label_s = dsparse::paths::candidate({}, label_s).generic_u8string();
            matches = whole_names ? match_full_label(image_index, label_s)
                                  : match_partial_label(image_filenames, label_s);
            if (input && matches.empty())
                throw std::invalid_argument("Metashape photo is not in the task manifest: " + label_s);
        } else if (cfg.require_image_files) {
            std::fprintf(stderr, "%s %s\n", dmsg::word_warning.get(),
                         format(dmsg::ms_camera_not_in_table, {label_s}).c_str());
            num_skipped++;
            continue;
        }
        if (cfg.require_image_files && resolved.empty() && matches.size() != 1) {
            // The hint lands in a different place in a verb-final language.
            std::fprintf(stderr, "%s %s\n", dmsg::word_warning.get(),
                         format(have_camera_dict ? dmsg::ms_ambiguous
                                                 : dmsg::ms_ambiguous_psx,
                                {label_s, (long long)matches.size()}).c_str());
            num_skipped++;
            continue;
        }

        const std::string* sensor_id = camera->attr("sensor_id");
        auto sit = sensor_id ? sensor_dict.find(*sensor_id) : sensor_dict.end();
        if (sit == sensor_dict.end()) {
            std::fprintf(stderr, "%s %s\n", dmsg::word_warning.get(),
                         format(dmsg::ms_missing_sensor, {label_s}).c_str());
            num_skipped++;
            continue;
        }

        const XmlNode* transform = camera->find("transform");
        if (!transform) {
            std::fprintf(stderr, "%s %s\n", dmsg::word_warning.get(),
                         format(dmsg::ms_missing_transform, {label_s}).c_str());
            num_skipped++;
            continue;
        }
        std::vector<double> t = split_doubles(transform->text);
        if (t.size() < 16) {
            std::fprintf(stderr, "%s %s\n", dmsg::word_warning.get(),
                         format(dmsg::ms_malformed_transform, {label_s}).c_str());
            num_skipped++;
            continue;
        }

        ValidCamera vc;
        vc.transform = std::move(t);
        if (const std::string* comp = camera->attr("component_id"))
            vc.component_id = *comp;
        vc.frame = jobj();
        if (resolved.empty()) {
            if (matches.size() == 1) resolved = matches.front();
            else if (photo != camera_dict.end() && !photo->second.empty()) resolved = photo->second;
            else resolved = label_s;
        }
        if (input && photo == camera_dict.end()) input->reference(root, std::string(resolved));
        jset(vc.frame, "file_path", jstr(std::string(resolved)));
        for (const auto& [k, v] : sit->second.obj)
            vc.frame.obj.emplace_back(k, v);

        valid_order.push_back(*cam_id);
        valid_cameras.emplace(*cam_id, std::move(vc));
    }

    // ---- Pick the camera group to train on ----------------------------------
    std::vector<std::string> group;
    std::string group_component;
    if (component_groups.empty()) {
        group = valid_order;
    } else {
        size_t best = 0, best_count = 0;
        std::vector<size_t> counts(component_groups.size(), 0);
        for (size_t g = 0; g < component_groups.size(); g++) {
            for (const std::string& id : component_groups[g].second)
                if (valid_cameras.count(id)) counts[g]++;
            if (counts[g] > best_count) { best_count = counts[g]; best = g; }
        }
        // Explicit component selection (viewer component picker) overrides the
        // largest-group default.
        if (cfg.metashape_component >= 0 &&
            (size_t)cfg.metashape_component < component_groups.size()) {
            best = (size_t)cfg.metashape_component;
            best_count = counts[best];
        }
        if (component_groups.size() > 1)
            std::fprintf(stderr, "%s %s\n", dmsg::word_warning.get(),
                         format(dmsg::ms_components,
                                {(long long)component_groups.size(),
                                 (long long)best_count,
                                 (long long)valid_cameras.size()}).c_str());
        group_component = component_groups[best].first;
        // Keep document order within the group.
        std::vector<std::string> ids = component_groups[best].second;
        std::sort(ids.begin(), ids.end());
        for (const std::string& id : valid_order)
            if (std::binary_search(ids.begin(), ids.end(), id)) group.push_back(id);
    }

    // ---- Build the transforms.json-shaped meta -------------------------------
    JsonValue frames = jarr();
    for (const std::string& id : group) {
        ValidCamera& vc = valid_cameras.at(id);
        std::array<double, 16> m;
        std::copy(vc.transform.begin(), vc.transform.begin() + 16, m.begin());

        auto cit = component_transforms.find(vc.component_id);
        if (!vc.component_id.empty() && cit != component_transforms.end()) {
            const std::array<double, 16>& c = cit->second;
            std::array<double, 16> out;
            for (int r = 0; r < 4; r++)
                for (int col = 0; col < 4; col++) {
                    double v = 0.0;
                    for (int k = 0; k < 4; k++) v += c[r*4 + k] * m[k*4 + col];
                    out[r*4 + col] = v;
                }
            m = out;
            // De-scale the rotation block (metashape_utils.py:367).
            double det =
                m[0]*(m[5]*m[10] - m[6]*m[9]) -
                m[1]*(m[4]*m[10] - m[6]*m[8]) +
                m[2]*(m[4]*m[9]  - m[5]*m[8]);
            double s = std::cbrt(det);
            if (s != 0.0)
                for (int r = 0; r < 3; r++)
                    for (int col = 0; col < 3; col++) m[r*4 + col] /= s;
        }

        // Metashape camera frame is OpenCV (+Z forward); ours is OpenGL --
        // negate columns 1 and 2 (metashape_utils.py:373).
        for (int r = 0; r < 4; r++) { m[r*4 + 1] = -m[r*4 + 1]; m[r*4 + 2] = -m[r*4 + 2]; }

        JsonValue tm = jarr();
        for (int r = 0; r < 4; r++) {
            JsonValue row = jarr();
            for (int col = 0; col < 4; col++) row.arr.push_back(jnum(m[r*4 + col]));
            tm.arr.push_back(std::move(row));
        }
        jset(vc.frame, "transform_matrix", std::move(tm));
        frames.arr.push_back(std::move(vc.frame));
    }
    if (frames.arr.empty())
        throw std::runtime_error("MetashapeParser: no usable aligned cameras in " +
                                 source);

    JsonValue meta = jobj();
    jset(meta, "frames", std::move(frames));
    if (!ply_path.empty()) {
        jset(meta, "ply_file_path",
             jstr(input ? ply_path.lexically_relative(root).generic_u8string()
                        : fs::relative(ply_path, root).generic_string()));
    } else if (project_only && psx_points) {
        std::array<double, 16> xf = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
        if (auto it = component_transforms.find(group_component);
            !group_component.empty() && it != component_transforms.end())
            xf = it->second;
        *psx_points = psx_tie_points(project, group_component, xf);
    }

    if (num_skipped > 0)
        std::printf("%s\n",
                    format(dmsg::ms_skipped, {(long long)num_skipped}).c_str());
    std::printf("%s\n",
                format(dmsg::final_frames,
                       {(long long)meta.find("frames")->arr.size()}).c_str());

    return meta;
}


ParsedDataset parse_metashape_dataset(const std::string& dataset_dir,
                                      const DatasetParserConfig& cfg) {
    ColmapPoints3D psx_points;
    const JsonValue meta = metashape_meta(dataset_dir, cfg, &psx_points);
    const bool from_project = !meta.find("ply_file_path") && psx_points.num() > 0;
    return parse_nerfstudio_meta(meta, dataset_dir, cfg,
                                 from_project ? &psx_points : nullptr);
}
