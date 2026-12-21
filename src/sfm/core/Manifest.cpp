// Manifest.cpp -- see Manifest.h.

#include "sfm/core/Manifest.h"

#include "core/ColorSpace.h"
#include "data/Yaml.h"
#include "sfm/core/CameraSetup.h"

#include <cstdio>
#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;

namespace sfm {

namespace {

[[noreturn]] void bad(const std::string& path, const std::string& why) {
    throw std::runtime_error(path + ": " + why);
}

const JsonValue* want_object(const JsonValue& v, const std::string& path) {
    if (!v.is_object()) bad(path, "a manifest is a mapping of keys to values");
    return &v;
}

std::string str_of(const JsonValue& v, const std::string& path, const char* key) {
    if (v.type == JsonValue::Type::Null) return {};
    if (v.type != JsonValue::Type::String)
        bad(path, std::string(key) + ": expected text");
    return v.str;
}

// An entry's optional true/false; absent is true.
bool flag_of(const JsonValue& entry, const char* key, const std::string& path, const char* list) {
    const JsonValue* v = entry.find(key);
    if (!v) return true;
    if (v->type != JsonValue::Type::Bool)
        bad(path, std::string(list) + ": " + key + ": expected true or false");
    return v->b;
}

// Relative to the manifest, so a capture and the file describing it move
// together; absolute paths are left alone.
std::string resolve(const std::string& p, const fs::path& base) {
    if (p.empty()) return p;
    const fs::path f(p);
    return f.is_absolute() ? p : (base / f).lexically_normal().string();
}

}  // namespace

Manifest manifest_read(const std::string& path) {
    JsonValue root;
    try {
        root = yaml_parse_file(path);
    } catch (const std::exception& e) {
        bad(path, e.what());
    }
    want_object(root, path);

    Manifest m;
    m.base_dir = fs::path(path).parent_path().string();
    if (const JsonValue* v = root.find("image_dir"))
        m.image_dir = str_of(*v, path, "image_dir");
    if (const JsonValue* v = root.find("mask_dir"))
        m.mask_dir = str_of(*v, path, "mask_dir");
    if (const JsonValue* v = root.find("mask_flipped")) {
        if (v->type != JsonValue::Type::Bool) bad(path, "mask_flipped: expected true or false");
        m.mask_flipped = v->b;
        m.has_mask_flipped = true;
    }
    if (const JsonValue* v = root.find("camera_mode")) {
        m.camera_mode = str_of(*v, path, "camera_mode");
        CameraMode parsed;
        if (!m.camera_mode.empty() && !parseCameraMode(m.camera_mode, parsed))
            bad(path, "camera_mode: expected single, folder or image");
    }
    if (const JsonValue* v = root.find("image_colors")) {
        try {
            m.image_colors = spirula::read_image_colors(*v);
        } catch (const std::exception& e) {
            bad(path, e.what());
        }
    }
    if (const JsonValue* v = root.find("point_color")) {
        try {
            m.point_color = spirula::read_image_color(*v);
            if (m.point_color->gamut.empty() || m.point_color->gamut == "none")
                m.point_color->gamut = "Rec.709";
            m.point_color->linear = m.point_color->linear.value_or(false);
            (void)colorspace::gamut_to_rec709(m.point_color->gamut);
        } catch (const std::exception& e) {
            bad(path, e.what());
        }
    }
    if (const JsonValue* v = root.find("image_gamut"))
        m.image_gamut = str_of(*v, path, "image_gamut");
    if (const JsonValue* v = root.find("image_linear")) {
        if (v->type != JsonValue::Type::Bool) bad(path, "image_linear: expected true or false");
        m.image_linear = v->b ? 1 : 0;
    }

    if (const JsonValue* cams = root.find("cameras")) {
        if (!cams->is_array()) bad(path, "cameras: expected a list");
        for (const JsonValue& c : cams->arr) {
            if (!c.is_object()) bad(path, "cameras: each entry is a mapping");
            ManifestCamera mc;
            if (const JsonValue* v = c.find("prefix")) mc.prefix = str_of(*v, path, "prefix");
            if (const JsonValue* v = c.find("model")) {
                mc.model = str_of(*v, path, "model");
                CamModel parsed;
                if (!mc.model.empty() && !parseCamModelName(mc.model, parsed))
                    bad(path, "cameras." + mc.prefix + ".model: unknown camera model '" +
                                  mc.model + "'");
            }
            if (const JsonValue* v = c.find("exact")) {
                if (v->type != JsonValue::Type::Bool) bad(path, "exact: expected true or false");
                mc.exact = v->b;
            }
            if (const JsonValue* v = c.find("factory")) {
                if (v->type != JsonValue::Type::Bool) bad(path, "factory: expected true or false");
                mc.factory = v->b;
            }
            if (const JsonValue* v = c.find("from")) {
                if (str_of(*v, path, "from") != "factory") bad(path, "from: expected factory");
                mc.from_factory = true;
            }
            if (const JsonValue* v = c.find("focal")) {
                if (v->type != JsonValue::Type::Number) bad(path, "focal: expected a number");
                mc.focal = v->num;
            }
            if (const JsonValue* v = c.find("distortion")) {
                if (!v->is_array()) bad(path, "distortion: expected a list of numbers");
                for (const JsonValue& d : v->arr) {
                    if (d.type != JsonValue::Type::Number)
                        bad(path, "distortion: expected a list of numbers");
                    mc.distortion.push_back(d.num);
                }
            }
            if (const JsonValue* v = c.find("principal_point")) {
                if (!v->is_array() || v->arr.size() != 2)
                    bad(path, "principal_point: expected [cx, cy]");
                for (const JsonValue& p : v->arr) {
                    if (p.type != JsonValue::Type::Number || !std::isfinite(p.num))
                        bad(path, "principal_point: expected finite numbers");
                    mc.principal_point.push_back(p.num);
                }
            }
            if (const JsonValue* v = c.find("size")) {
                int w = 0, h = 0;
                char x = 0;
                if (v->type == JsonValue::Type::String) {
                    if (std::sscanf(v->str.c_str(), "%d%c%d", &w, &x, &h) != 3 || x != 'x') w = 0;
                } else if (v->is_array() && v->arr.size() == 2 && v->arr[0].type == JsonValue::Type::Number &&
                           v->arr[1].type == JsonValue::Type::Number) {
                    w = (int)v->arr[0].num;
                    h = (int)v->arr[1].num;
                }
                if (w <= 0 || h <= 0) bad(path, "size: expected WIDTHxHEIGHT");
                mc.size[0] = w;
                mc.size[1] = h;
            }
            if (const JsonValue* v = c.find("exif_camera")) {
                mc.exif_camera = str_of(*v, path, "exif_camera");
                mc.has_exif_camera = true;
            }
            if (const JsonValue* v = c.find("exif_focal")) {
                if (v->type == JsonValue::Type::Number) mc.exif_focal = {v->num, v->num};
                else if (v->is_array() && v->arr.size() == 2 && v->arr[0].type == JsonValue::Type::Number &&
                         v->arr[1].type == JsonValue::Type::Number)
                    mc.exif_focal = {v->arr[0].num, v->arr[1].num};
                if (mc.exif_focal.size() != 2 || mc.exif_focal[0] < 0 || mc.exif_focal[1] < mc.exif_focal[0])
                    bad(path, "exif_focal: expected [low, high] in pixels, or 0 for none");
            }
            if (const JsonValue* v = c.find("params")) {
                CamModel model;
                if (mc.model.empty() || !parseCamModelName(mc.model, model))
                    bad(path, "params: an explicit camera model is required");
                if (c.find("focal") || c.find("distortion"))
                    bad(path, "params: cannot be combined with focal or distortion");
                if (!v->is_array() || v->arr.size() != (size_t)camColmapParams(model))
                    bad(path, "params: expected " + std::to_string(camColmapParams(model)) +
                                  " numbers for " + mc.model);
                for (const JsonValue& p : v->arr) {
                    if (p.type != JsonValue::Type::Number || !std::isfinite(p.num))
                        bad(path, "params: expected finite numbers");
                    mc.params.push_back(p.num);
                }
                for (int i = 0; i < camInfo(model).ba_focal; i++)
                    if (!(mc.params[(size_t)i] > 0))
                        bad(path, "params: focal lengths must be positive");
            }
            m.cameras.push_back(std::move(mc));
        }
    }
    if (const JsonValue* rigs = root.find("rigs")) {
        if (!rigs->is_array()) bad(path, "rigs: expected a list");
        for (const JsonValue& r : rigs->arr) {
            if (!r.is_object()) bad(path, "rigs: each entry is a mapping");
            RigDef d;
            if (const JsonValue* v = r.find("name")) d.name = str_of(*v, path, "name");
            if (const JsonValue* v = r.find("kind")) d.kind = str_of(*v, path, "kind");
            if (const JsonValue* v = r.find("captures")) {
                if (!v->is_array()) bad(path, "rigs: captures: expected a list of prefixes");
                for (const JsonValue& c : v->arr) d.captures.push_back(str_of(c, path, "captures"));
            }
            const JsonValue* mem = r.find("members");
            if (!mem || !mem->is_array()) bad(path, "rigs: each entry lists its members");
            for (const JsonValue& m : mem->arr) {
                RigMemberDef md;
                if (m.type == JsonValue::Type::String) {
                    md.prefix = m.str;
                } else if (m.is_object()) {
                    if (const JsonValue* v = m.find("prefix")) md.prefix = str_of(*v, path, "prefix");
                    auto numbers = [&](const JsonValue& v, size_t n, const char* key,
                                       double* out) {
                        if (!v.is_array() || v.arr.size() != n)
                            bad(path, std::string("rigs: ") + key + ": expected " +
                                          std::to_string(n) + " numbers");
                        for (size_t k = 0; k < n; k++) {
                            if (v.arr[k].type != JsonValue::Type::Number)
                                bad(path, std::string("rigs: ") + key + ": expected numbers");
                            out[k] = v.arr[k].num;
                        }
                    };
                    if (const JsonValue* v = m.find("rotation")) {
                        double q[4];
                        numbers(*v, 4, "rotation", q);
                        md.ext.R = quaternionToRotation({q[0], q[1], q[2], q[3]});
                        md.has_ext = true;
                    }
                    if (const JsonValue* v = m.find("translation")) {
                        double t[3];
                        numbers(*v, 3, "translation", t);
                        md.ext.t = {t[0], t[1], t[2]};
                        md.has_ext = true;
                    }
                    if (const JsonValue* v = m.find("fixed")) {
                        if (v->type != JsonValue::Type::Bool) bad(path, "rigs: fixed: expected true or false");
                        md.ext_fixed = v->b;
                    }
                    if (const JsonValue* v = m.find("refine")) {
                        const std::string s = str_of(*v, path, "refine");
                        if (!parseRigDof(s, md.dof))
                            bad(path, "rigs: refine: '" + s + "' is not one of " + kRigDofNames);
                    }
                } else {
                    bad(path, "rigs: a member is a prefix or a mapping");
                }
                while (!md.prefix.empty() && (md.prefix.back() == '/' || md.prefix.back() == '\\'))
                    md.prefix.pop_back();
                if (md.prefix.empty()) bad(path, "rigs: a member needs a prefix");
                d.members.push_back(std::move(md));
            }
            if (d.members.size() < 2) bad(path, "rigs: a rig needs at least two members");
            if (std::string err = applyRigKind(d); !err.empty()) bad(path, "rigs: " + err);
            m.rigs.push_back(std::move(d));
        }
    }
    if (const JsonValue* seqs = root.find("sequences")) {
        if (!seqs->is_array()) bad(path, "sequences: expected a list");
        for (const JsonValue& e : seqs->arr) {
            if (!e.is_object()) bad(path, "sequences: each entry is a mapping");
            SequenceDef d;
            const JsonValue* mem = e.find("members");
            if (!mem || !mem->is_array()) bad(path, "sequences: an entry needs a members list");
            for (const JsonValue& v : mem->arr) {
                std::string p = str_of(v, path, "members");
                while (!p.empty() && (p.back() == '/' || p.back() == '\\')) p.pop_back();
                d.members.push_back(p == "." ? std::string() : p);
            }
            if (d.members.empty()) bad(path, "sequences: an entry needs at least one member");
            m.sequences.push_back(std::move(d));
        }
    }
    if (const JsonValue* caps = root.find("captures")) {
        if (!caps->is_array()) bad(path, "captures: expected a list");
        for (const JsonValue& c : caps->arr) {
            if (!c.is_object()) bad(path, "captures: each entry is a mapping");
            ManifestCapture mc;
            if (const JsonValue* v = c.find("prefix")) mc.prefix = str_of(*v, path, "prefix");
            if (const JsonValue* v = c.find("telemetry")) mc.telemetry = str_of(*v, path, "telemetry");
            if (const JsonValue* v = c.find("track")) mc.track = str_of(*v, path, "track");
            if (mc.telemetry.empty() && mc.track.empty())
                bad(path, "captures: each entry names its telemetry file or its track");
            if (const JsonValue* v = c.find("fps")) {
                if (v->type != JsonValue::Type::Number || v->num < 0) bad(path, "fps: expected a number");
                mc.fps = v->num;
            }
            if (const JsonValue* v = c.find("time_offset")) {
                if (v->type != JsonValue::Type::Number) bad(path, "time_offset: expected a number");
                mc.time_offset = v->num;
            }
            mc.imu = flag_of(c, "imu", path, "captures");
            mc.gps = flag_of(c, "gps", path, "captures");
            mc.lens = flag_of(c, "lens", path, "captures");
            m.captures.push_back(std::move(mc));
        }
    }
    if (const JsonValue* exif = root.find("exif")) {
        if (!exif->is_array()) bad(path, "exif: expected a list");
        for (const JsonValue& e : exif->arr) {
            if (!e.is_object()) bad(path, "exif: each entry is a mapping");
            ManifestExif me;
            if (const JsonValue* v = e.find("prefix")) me.prefix = str_of(*v, path, "prefix");
            while (!me.prefix.empty() && (me.prefix.back() == '/' || me.prefix.back() == '\\'))
                me.prefix.pop_back();
            if (me.prefix == ".") me.prefix.clear();
            me.gps = flag_of(e, "gps", path, "exif");
            me.attitude = flag_of(e, "attitude", path, "exif");
            m.exif.push_back(std::move(me));
        }
    }
    return m;
}

std::string manifest_write(const Manifest& m, bool json) {
    auto text = [](const std::string& s) {
        JsonValue v;
        v.type = JsonValue::Type::String;
        v.str = s;
        return v;
    };
    auto number = [](double d) {
        JsonValue v;
        v.type = JsonValue::Type::Number;
        v.num = d;
        return v;
    };
    auto boolean = [](bool b) {
        JsonValue v;
        v.type = JsonValue::Type::Bool;
        v.b = b;
        return v;
    };

    JsonValue root;
    root.type = JsonValue::Type::Object;
    if (!m.image_dir.empty()) root.obj.emplace_back("image_dir", text(m.image_dir));
    if (!m.mask_dir.empty()) root.obj.emplace_back("mask_dir", text(m.mask_dir));
    if (m.has_mask_flipped) root.obj.emplace_back("mask_flipped", boolean(m.mask_flipped));
    if (!m.camera_mode.empty()) root.obj.emplace_back("camera_mode", text(m.camera_mode));
    if (!m.image_colors.empty())
        root.obj.emplace_back("image_colors", json_parse(spirula::write_image_colors(m.image_colors)));
    if (m.point_color) {
        JsonWriter point;
        spirula::write_image_color(point, *m.point_color);
        root.obj.emplace_back("point_color", json_parse(point.str()));
    }
    if (!m.image_gamut.empty()) root.obj.emplace_back("image_gamut", text(m.image_gamut));
    if (m.image_linear >= 0) root.obj.emplace_back("image_linear", boolean(m.image_linear != 0));
    if (!m.cameras.empty()) {
        JsonValue cams;
        cams.type = JsonValue::Type::Array;
        for (const ManifestCamera& c : m.cameras) {
            JsonValue e;
            e.type = JsonValue::Type::Object;
            e.obj.emplace_back("prefix", text(c.prefix));
            if (!c.model.empty()) e.obj.emplace_back("model", text(c.model));
            if (c.focal > 0) e.obj.emplace_back("focal", number(c.focal));
            if (c.exact) e.obj.emplace_back("exact", boolean(true));
            if (!c.factory) e.obj.emplace_back("factory", boolean(false));
            if (c.from_factory) e.obj.emplace_back("from", text("factory"));
            if (!c.distortion.empty()) {
                JsonValue d;
                d.type = JsonValue::Type::Array;
                for (double x : c.distortion) d.arr.push_back(number(x));
                e.obj.emplace_back("distortion", std::move(d));
            }
            if (!c.params.empty()) {
                JsonValue p;
                p.type = JsonValue::Type::Array;
                for (double x : c.params) p.arr.push_back(number(x));
                e.obj.emplace_back("params", std::move(p));
            }
            if (c.principal_point.size() == 2) {
                JsonValue p;
                p.type = JsonValue::Type::Array;
                for (double x : c.principal_point) p.arr.push_back(number(x));
                e.obj.emplace_back("principal_point", std::move(p));
            }
            if (c.size[0] > 0)
                e.obj.emplace_back("size", text(std::to_string(c.size[0]) + "x" + std::to_string(c.size[1])));
            if (c.has_exif_camera) e.obj.emplace_back("exif_camera", text(c.exif_camera));
            if (c.exif_focal.size() == 2) {
                JsonValue p;
                p.type = JsonValue::Type::Array;
                for (double x : c.exif_focal) p.arr.push_back(number(x));
                e.obj.emplace_back("exif_focal", std::move(p));
            }
            cams.arr.push_back(std::move(e));
        }
        root.obj.emplace_back("cameras", std::move(cams));
    }
    if (!m.rigs.empty()) {
        JsonValue rigs;
        rigs.type = JsonValue::Type::Array;
        for (const RigDef& d : m.rigs) {
            JsonValue e;
            e.type = JsonValue::Type::Object;
            if (!d.name.empty()) e.obj.emplace_back("name", text(d.name));
            if (!d.kind.empty()) e.obj.emplace_back("kind", text(d.kind));
            if (!d.captures.empty()) {
                JsonValue caps;
                caps.type = JsonValue::Type::Array;
                for (const std::string& c : d.captures) caps.arr.push_back(text(c));
                e.obj.emplace_back("captures", std::move(caps));
            }
            JsonValue mem;
            mem.type = JsonValue::Type::Array;
            for (const RigMemberDef& md : d.members) {
                if (!md.has_ext) {
                    mem.arr.push_back(text(md.prefix));
                    continue;
                }
                JsonValue o;
                o.type = JsonValue::Type::Object;
                o.obj.emplace_back("prefix", text(md.prefix));
                const Quat q = rotationToQuaternion(md.ext.R);
                JsonValue rot, tr;
                rot.type = tr.type = JsonValue::Type::Array;
                for (double v : q) rot.arr.push_back(number(v));
                for (double v : {md.ext.t.x, md.ext.t.y, md.ext.t.z}) tr.arr.push_back(number(v));
                o.obj.emplace_back("rotation", std::move(rot));
                o.obj.emplace_back("translation", std::move(tr));
                if (!md.ext_fixed) o.obj.emplace_back("fixed", boolean(false));
                if (md.dof != kRigDofAll) o.obj.emplace_back("refine", text(rigDofName(md.dof)));
                mem.arr.push_back(std::move(o));
            }
            e.obj.emplace_back("members", std::move(mem));
            rigs.arr.push_back(std::move(e));
        }
        root.obj.emplace_back("rigs", std::move(rigs));
    }
    if (!m.sequences.empty()) {
        JsonValue seqs;
        seqs.type = JsonValue::Type::Array;
        for (const SequenceDef& d : m.sequences) {
            JsonValue mem;
            mem.type = JsonValue::Type::Array;
            for (const std::string& p : d.members) mem.arr.push_back(text(p.empty() ? "." : p));
            JsonValue e;
            e.type = JsonValue::Type::Object;
            e.obj.emplace_back("members", std::move(mem));
            seqs.arr.push_back(std::move(e));
        }
        root.obj.emplace_back("sequences", std::move(seqs));
    }
    if (!m.captures.empty()) {
        JsonValue caps;
        caps.type = JsonValue::Type::Array;
        for (const ManifestCapture& c : m.captures) {
            JsonValue e;
            e.type = JsonValue::Type::Object;
            e.obj.emplace_back("prefix", text(c.prefix));
            if (!c.telemetry.empty()) e.obj.emplace_back("telemetry", text(c.telemetry));
            if (!c.track.empty()) e.obj.emplace_back("track", text(c.track));
            if (c.fps > 0) e.obj.emplace_back("fps", number(c.fps));
            if (c.time_offset != 0) e.obj.emplace_back("time_offset", number(c.time_offset));
            if (!c.imu) e.obj.emplace_back("imu", boolean(false));
            if (!c.gps) e.obj.emplace_back("gps", boolean(false));
            if (!c.lens) e.obj.emplace_back("lens", boolean(false));
            caps.arr.push_back(std::move(e));
        }
        root.obj.emplace_back("captures", std::move(caps));
    }
    if (!m.exif.empty()) {
        JsonValue exif;
        exif.type = JsonValue::Type::Array;
        for (const ManifestExif& x : m.exif) {
            JsonValue e;
            e.type = JsonValue::Type::Object;
            e.obj.emplace_back("prefix", text(x.prefix.empty() ? "." : x.prefix));
            e.obj.emplace_back("gps", boolean(x.gps));
            e.obj.emplace_back("attitude", boolean(x.attitude));
            exif.arr.push_back(std::move(e));
        }
        root.obj.emplace_back("exif", std::move(exif));
    }
    return json ? json_write(root) : yaml_write(root);
}

std::string manifest_apply(const Manifest& m, SfmConfig& cfg,
                           const std::set<std::string>& seen,
                           std::string& image_dir) {
    const fs::path base(m.base_dir);
    if (!m.image_dir.empty() && image_dir.empty()) image_dir = resolve(m.image_dir, base);
    if (!m.mask_dir.empty() && !seen.count("masks") && !seen.count("mask-dir"))
        cfg.mask_dir = resolve(m.mask_dir, base);
    if (m.has_mask_flipped && !seen.count("flip-mask")) cfg.flip_mask = m.mask_flipped;
    if (!m.camera_mode.empty() && !seen.count("camera-mode")) {
        cfg.camera_mode = m.camera_mode;
        cfg.camera_mode_pinned = true;
    }
    cfg.image_colors = m.image_colors;
    if (!seen.count("point-color")) cfg.point_color = m.point_color;
    if (!m.image_gamut.empty() && !seen.count("image-gamut")) cfg.image_gamut = m.image_gamut;
    if (m.image_linear >= 0 && !seen.count("image-linear"))
        cfg.image_is_linear = m.image_linear != 0;

    for (const ManifestCamera& c : m.cameras) {
        // The dataset-wide entry is the same thing --camera-model sets, so it
        // goes to the same field rather than becoming an override of everything.
        if (c.prefix.empty() && !c.selects()) {
            if (!c.model.empty() && !seen.count("camera-model")) cfg.camera_model = c.model;
            if (c.focal > 0 && !seen.count("focal")) cfg.focal = c.focal;
            if (!c.distortion.empty() && !seen.count("distortion"))
                cfg.camera.extra = c.distortion;
            if (!c.params.empty() && cfg.camera_model == c.model)
                cfg.camera.params = c.params;
            if (c.principal_point.size() == 2 && !seen.count("principal-point")) {
                cfg.camera.has_pp = true;
                cfg.camera.cx = c.principal_point[0];
                cfg.camera.cy = c.principal_point[1];
            }
            if (c.exact) cfg.camera.exact = true;
            if (!c.factory) cfg.camera.no_factory = true;
            continue;
        }
        CameraOverride o;
        o.prefix = c.prefix;
        if (!c.model.empty()) {
            CamModel parsed;
            if (!parseCamModelName(c.model, parsed))
                return "unknown camera model '" + c.model + "' for '" + c.prefix + "'";
            o.has_model = true;
            o.model = parsed;
        }
        if (c.focal > 0) {
            o.has_focal = true;
            o.focal = c.focal;
        }
        if (!c.distortion.empty()) {
            o.has_extra = true;
            o.extra = c.distortion;
        }
        o.params = c.params;
        if (c.principal_point.size() == 2) {
            o.has_pp = true;
            o.cx = c.principal_point[0];
            o.cy = c.principal_point[1];
        }
        o.exact = c.exact;
        o.no_factory = !c.factory;
        if (c.from_factory) o.from = FocalFrom::Factory;
        o.has_size = c.size[0] > 0;
        o.width = c.size[0];
        o.height = c.size[1];
        o.has_exif_camera = c.has_exif_camera;
        o.exif_camera = c.exif_camera;
        o.has_exif_focal = c.exif_focal.size() == 2;
        if (o.has_exif_focal) {
            o.exif_focal_lo = c.exif_focal[0];
            o.exif_focal_hi = c.exif_focal[1];
        }
        // Among equal-length prefixes the earliest entry wins
        // (cameraOverrideFor), and the command line's were pushed while argv
        // was parsed -- so appending here is what lets a flag beat the file.
        cfg.camera.overrides.push_back(o);
    }
    for (const ManifestCapture& c : m.captures)
        cfg.telemetry_inputs.push_back(
            {c.prefix, c.telemetry.empty() ? std::string() : resolve(c.telemetry, base), c.fps,
             c.time_offset, c.imu, c.gps, c.track.empty() ? std::string() : resolve(c.track, base),
             c.lens});
    for (const ManifestExif& x : m.exif) {
        if (!x.gps) cfg.exif_gps_off.push_back(x.prefix);
        if (!x.attitude) cfg.exif_attitude_off.push_back(x.prefix);
    }
    for (const RigDef& r : m.rigs) cfg.rigs.push_back(r);
    for (const SequenceDef& d : m.sequences) cfg.sequences.push_back(d);
    return {};
}

}  // namespace sfm
