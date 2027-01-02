// render_project_test -- the render mode's pure half (app/gui/render/): the
// trajectory through its keys, holds, eased ends, constant speed, C2 joins
// and closed loops; when each key is passed; the lens arithmetic and its
// glide between keys; per-key looks; a project's JSON round trip; moved-
// project copies; a GIF read back through a decoder of its own; how a
// panorama's axes turn into the scene's; and the depth of field's cameras
// and autofocus.

#include "app/gui/render/FlightFit.h"
#include "app/gui/render/KeyClipboard.h"
#include "app/gui/render/GifWriter.h"
#include "app/gui/render/LensPresets.h"
#include "app/gui/render/Panorama.h"
#include "app/gui/render/RenderProject.h"
#include "app/gui/render/ThinLens.h"
#include "app/gui/render/Trajectory.h"
#include "app/gui/render/TransitionFx.h"
#include "checkpoint/BackgroundExport.h"
#include "data/DatasetParser.h"

#include <cstddef>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include "core/AtomicFile.h"
#include <string>
#include <random>
#include <vector>

namespace fs = std::filesystem;
using namespace gui::render;

namespace {

int g_failures = 0;

void check(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) g_failures++;
}

double dist3(const double a[3], const double b[3]) {
    return std::sqrt((a[0]-b[0])*(a[0]-b[0]) + (a[1]-b[1])*(a[1]-b[1]) + (a[2]-b[2])*(a[2]-b[2]));
}

// |dot| of two unit quaternions: 1 when they are the same rotation.
double qsame(const double a[4], const double b[4]) {
    return std::fabs(a[0]*b[0] + a[1]*b[1] + a[2]*b[2] + a[3]*b[3]);
}

Keyframe key(double t, double x, double y, double z) {
    Keyframe k;
    k.time = t;
    k.pos[0] = x;
    k.pos[1] = y;
    k.pos[2] = z;
    return k;
}

RenderProject square() {
    RenderProject p;
    p.keys = {key(0, 0, 0, 0), key(1, 1, 0, 0), key(3, 1, 1, 0), key(4, 0, 1, 0)};
    const double target[3] = {0.5, 0.5, -1.0};
    for (Keyframe& k : p.keys) {
        k.aim = true;
        for (int d = 0; d < 3; d++) k.target[d] = target[d];
        update_aim(k, p.up);
    }
    p.keys[0].own_lens = true;
    return p;
}

void test_keys_are_hit() {
    RenderProject p = square();
    p.keys[2].hold = true;
    const Trajectory tr(p);
    bool through = true;
    for (const Keyframe& k : p.keys) {
        const CameraState c = tr.at(k.time);
        through = through && dist3(c.pos, k.pos) < 1e-9 && qsame(c.rot, k.rot) > 1 - 1e-9;
    }
    check(through, "the path passes through every key, position and rotation");

    // Eased ends and a hold: no motion across a tiny step at each.
    auto speed = [&](double t) {
        const CameraState a = tr.at(t - 1e-4), b = tr.at(t + 1e-4);
        return dist3(a.pos, b.pos) / 2e-4;
    };
    const CameraState s0 = tr.at(0.0), s1 = tr.at(1e-4);
    check(dist3(s0.pos, s1.pos) / 1e-4 < 1e-2, "an eased start starts from rest");
    check(speed(3.0) < 1e-2, "a hold stops the camera");
    check(speed(2.0) > 0.1, "between keys it moves");

    p.motion.ease = false;
    const Trajectory lin(p);
    const CameraState e0 = lin.at(0.0), e1 = lin.at(1e-4);
    check(dist3(e0.pos, e1.pos) / 1e-4 > 0.5, "without easing it leaves at speed");
}

void test_constant_speed() {
    RenderProject p;
    // Uneven spacing: a short hop over one second, a long run over another.
    p.keys = {key(0, 0, 0, 0), key(1, 0.1, 0, 0), key(2, 5, 0, 0)};
    p.keys[0].own_lens = true;
    p.motion.constant_speed = true;
    p.motion.ease = false;
    const Trajectory tr(p);
    double lo = 1e30, hi = 0.0;
    for (int i = 1; i < 19; i++) {
        const double t = 2.0 * i / 20.0;
        const CameraState a = tr.at(t), b = tr.at(t + 0.01);
        const double v = dist3(a.pos, b.pos) / 0.01;
        lo = std::min(lo, v);
        hi = std::max(hi, v);
    }
    check(hi / lo < 1.05, "constant speed holds the speed along the path within 5%");
    const CameraState end = tr.at(2.0);
    check(std::fabs(end.pos[0] - 5.0) < 1e-6, "constant speed still ends on the last key");
}

void test_aim_and_lens() {
    RenderProject p = square();
    const Trajectory tr(p);
    // An aimed camera looks down -z of its own frame at the target.
    bool aimed = true;
    for (double t = 0.0; t <= 4.0; t += 0.25) {
        const CameraState c = tr.at(t);
        double R[9];
        quat_to_matrix3(c.rot, R);
        double f[3] = {-R[2], -R[5], -R[8]};
        double to[3] = {0.5 - c.pos[0], 0.5 - c.pos[1], -1.0 - c.pos[2]};
        const double n = std::sqrt(to[0]*to[0] + to[1]*to[1] + to[2]*to[2]);
        aimed = aimed && (f[0]*to[0] + f[1]*to[1] + f[2]*to[2]) / n > 1.0 - 1e-6;
    }
    check(aimed, "an aimed move keeps its target in the middle of the picture");

    Keyframe k = p.keys[1];
    k.roll = 30.0;
    update_aim(k, p.up);
    check(std::fabs(roll_of(k.rot, k.pos, k.target, p.up) - 30.0) < 1e-6,
          "roll_of reads back the roll aim_rotation was given");

    Lens l;
    bool fov_ok = true;
    for (Projection pr : {Projection::Perspective, Projection::Fisheye, Projection::Equisolid, Projection::Orthographic})
        for (double fov : {30.0, 90.0, 150.0}) {
            l.projection = pr;
            lens_set_fov(l, fov);
            fov_ok = fov_ok && std::fabs(lens_fov(l) - fov) < 1e-6;
        }
    check(fov_ok, "field of view round-trips through the focal ratio, every model");
    l.projection = Projection::Perspective;
    lens_set_fov(l, 2.0 * std::atan(18.0 / 50.0) * 180.0 / 3.14159265358979);
    check(std::fabs(lens_mm(l) - 50.0) < 1e-6, "a 50 mm lens is 50 mm");

    // A zoom glides in log focal length from one key's lens to the next.
    RenderProject z;
    z.keys = {key(0, 0, 0, 0), key(2, 0, 0, 0)};
    z.keys[0].own_lens = true;
    z.keys[0].lens.focal = 1.0;
    z.keys[1].own_lens = true;
    z.keys[1].lens.focal = 4.0;
    z.motion.ease = false;
    const Trajectory zt(z);
    check(std::fabs(zt.at(1.0).lens.focal - 2.0) < 0.2, "halfway through a zoom is near the geometric mean");
}

void test_orthographic_lens() {
    RenderProject p;
    p.keys = {key(0, 0, 0, 0), key(1, 0, 0, -1), key(2, 0, 0, -2)};
    p.motion.ease = false;
    p.motion.curve = Curve::Linear;
    for (int i : {0, 2}) {
        auto& k = p.keys[(size_t)i];
        k.own_lens = true;
        k.lens.projection = Projection::Orthographic;
        lens_set_fov(k.lens, 90);
        k.lens.ortho_distance = i == 0 ? 2.0 : 8.0;
    }
    const Lens middle = p.lens_at(1);
    const CameraState frame = Trajectory(p).at(1.0);
    float intr[4], scaled[4];
    lens_intrinsics(frame.lens, 800, 600, intr);
    lens_intrinsics(frame.lens, 800, 600, scaled, 3.0);
    check(middle.projection == Projection::Orthographic && std::abs(middle.ortho_distance - 4) < 1e-9 &&
          std::abs(frame.lens.ortho_distance - 4) < 1e-9 && std::abs(intr[0] - 100) < 1e-5 &&
          intr[0] == intr[1] && intr[2] == 400 && intr[3] == 300 && scaled[0] == 300,
          "orthographic zoom interpolates and converts world units to renderer units");
    const auto saved = project_from_json(project_to_json(p));
    check(saved.keys[0].lens == p.keys[0].lens && saved.keys[2].lens == p.keys[2].lens,
          "orthographic projection and framing survive a project round trip");
    spirula::Sim3 move;
    move.s = 3.0;
    transform_project(p, move);
    lens_intrinsics(Trajectory(p).at(1).lens, 800, 600, scaled);
    check(std::abs(scaled[0] * move.s - intr[0]) < 1e-5,
          "scaling a project preserves its orthographic framing");
    p.keys[2].lens.projection = Projection::Perspective;
    check(Trajectory(p).at(1.5).lens.projection == Projection::Orthographic &&
          Trajectory(p).at(2).lens.projection == Projection::Perspective,
          "orthographic projection changes at the keyframe");
    Lens distorted = middle;
    distorted.tier = 2;
    distorted.dist[0] = -10;
    check(!lens_needs_ut(distorted, 800, 600) && resolve_primitive("", "3dgs", distorted, 800, 600) == "3dgs",
          "orthographic export uses the native 3DGS forward path");
}

void test_json_and_moves() {
    RenderProject p = square();
    p.keys[1].own_lens = true;
    p.keys[1].lens.projection = Projection::Fisheye;
    p.keys[1].lens.tier = 2;
    p.keys[1].lens.dist[0] = 0.05f;
    p.keys[2].hold = true;
    p.shots = {{0.0, 0, Transition::Crossfade, 0.5}, {2.0, 1, Transition::Sweep, 1.5}};
    p.sources = {{"a.ply", {}}, {"b.ply", {}}};
    p.sources[1].style.point_style = PointStyle::Sphere;
    p.fade_out.colour = FadeColour::White;
    p.output.kind = OutputKind::Frames;
    p.output.codec = Codec::Av1;
    p.output.format = ImageFormat::PngAlpha;
    p.motion.curve = Curve::CatmullRom;
    p.motion.loop = true;
    p.sources[0].style.primitive = "3dgut";
    const RenderProject q = project_from_json(project_to_json(p));
    bool same = q.keys.size() == p.keys.size();
    for (size_t i = 0; same && i < p.keys.size(); i++)
        same = dist3(q.keys[i].pos, p.keys[i].pos) < 1e-12 && q.keys[i].aim == p.keys[i].aim &&
               q.keys[i].hold == p.keys[i].hold && (i == 0 || q.keys[i].own_lens == p.keys[i].own_lens);
    same = same && q.keys[1].lens == p.keys[1].lens && q.shots.size() == 2 &&
           q.shots[1].transition == Transition::Sweep && q.sources[1].style.point_style == PointStyle::Sphere &&
           q.fade_out.colour == FadeColour::None && q.shots[1].exit.own &&
           q.shots[1].exit.transition == Transition::Dip && q.shots[1].exit.colour[0] == 1.0f &&
           q.output.kind == OutputKind::Frames &&
           q.output.codec == Codec::Av1 && q.output.format == ImageFormat::PngAlpha &&
           q.motion.curve == Curve::CatmullRom && q.motion.loop &&
           q.sources[0].style.primitive == "3dgut";
    check(same, "a project survives its JSON, an older fade out as the last shot's dip out");
    const RenderProject old = project_from_json(
        "{\"format\":\"spirula-render\",\"version\":1,\"motion\":{\"smooth\":true},"
        "\"output\":{\"image_format\":\"png\",\"transparent\":true}}");
    check(old.motion.curve == Curve::CatmullRom && old.output.format == ImageFormat::PngAlpha,
          "an older project keeps its curve and its transparency");
    auto backdrop_of = [](const char* fields) {
        return project_from_json(std::string("{\"format\":\"spirula-render\",\"version\":1") +
                                 fields + "}").backdrop;
    };
    check(backdrop_of("") == (int)Backdrop::Sky &&
              backdrop_of(",\"background\":[0,0,0]") == (int)Backdrop::Sky &&
              backdrop_of(",\"background\":[1,1,1]") == (int)Backdrop::Colour &&
              backdrop_of(",\"background\":[0,0,0],\"backdrop\":\"colour\"") == (int)Backdrop::Colour &&
              backdrop_of(",\"background\":[1,1,1],\"backdrop\":\"sky\"") == (int)Backdrop::Sky,
          "an older project's black is the sky and any other colour that colour");
    RenderProject bp;
    bp.backdrop = (int)Backdrop::Colour;
    bp.background_image = "pano.exr";
    const RenderProject bq = project_from_json(project_to_json(bp));
    check(bq.backdrop == (int)Backdrop::Colour && bq.background_image == "pano.exr",
          "a black colour backdrop and its image survive the JSON round trip");
    {
        RenderProject up;
        up.background_image = "sky.png";
        up.background_heading = 137.0f;
        const RenderProject back = project_from_json(project_to_json(up));
        check(std::fabs(back.background_heading - 137.0f) < 1e-3,
              "the panorama's heading survives the JSON round trip");
        RenderProject dflt;
        dflt.background_image = "sky.png";
        const RenderProject dback = project_from_json(project_to_json(dflt));
        check(dback.background_heading == 0.0f, "an unset panorama keeps heading 0");
        const RenderProject wrap = project_from_json(
            std::string("{\"format\":\"spirula-render\",\"version\":1,")
            + "\"background_heading\":-90}");
        check(std::fabs(wrap.background_heading - 270.0f) < 1e-3,
              "a negative heading wraps into 0..360");
    }
    check(project_to_json(project_from_json(project_to_json(q))) == project_to_json(q),
          "and, once read, writes back byte for byte");

    // Turning the whole path keeps every camera aimed at the turned target.
    const double axis[3] = {0, 0, 1}, c[3] = {0, 0, 0};
    const spirula::Sim3 turn = spirula::Sim3::rotation_about(axis, 0.7, c);
    RenderProject t = p;
    transform_project(t, turn);
    const Trajectory a(p), b(t);
    bool rigid = true;
    for (double s = 0.0; s <= 4.0; s += 0.5) {
        const CameraState x = a.at(s), y = b.at(s);
        double moved[3];
        turn.apply(x.pos, moved);
        rigid = rigid && dist3(moved, y.pos) < 1e-9;
    }
    check(rigid, "transform_project moves the whole path rigidly");

    {
        RenderProject library;
        library.library = true;
        library.sources.resize(100);
        library.assign_source_ids();
        library.shots.resize(1);
        library.shots.front().source = 99;
        library.keys.resize(1);
        library.keys.front().looks.push_back({99, SourceStyle{}});
        const int id = library.sources.back().id;
        library.sources.back().path = "replacement.ply";
        auto json = project_to_json(library);
        const auto restored = project_from_json(json);
        check(restored.sources.size() == 100 && restored.sources.back().id == id &&
              restored.shots.front().source == 99 && restored.keys.front().looks.front().source == 99,
              "stable library identities survive relinking and round trip");
        auto pos = json.find("\"source\": 99");
        if (pos != std::string::npos) json.replace(pos, 12, "\"source\": 11");
        check(pos != std::string::npos && project_from_json(json).shots.front().source == 99,
              "stable ID takes priority over legacy position");
        library.timeline.length = 12;
        library.timeline.fps = 24;
        library.timeline.output[0] = 2;
        library.timeline.output[1] = 8;
        library.sources.back().placement.s = 0.25;
        library.sources.back().style.splat_scale = 1.25f;
        const auto combined = project_to_json(library);
        const auto both = project_from_json(combined);
        check(combined.find("\"version\": 2") != std::string::npos && both.library &&
              both.timeline.length == 12 && both.edit_fps() == 24 && both.sample_time(0) == 2 &&
              both.range_end(false) == 8 && both.sources.back().placement.s == 0.25 &&
              both.sources.back().style.splat_scale == 1.25f && both.shots.front().source == 99 &&
              both.keys.front().looks.front().source == 99 && project_to_json(both) == combined,
              "combined v2 keeps ranges, stable references, framing and appearance exactly");
        RenderProject timed;
        timed.timeline.length = 10;
        timed.sources.resize(2);
        check(timed.used_sources() == std::vector<bool>{true, false}, "implicit shot uses only the first model");
        timed.shots.resize(1);
        timed.shots.front().source = -1;
        check(timed.used_sources() == std::vector<bool>{false, false}, "background needs no model");
        timed.shots.front().source = 1;
        check(timed.used_sources() == std::vector<bool>{false, true}, "an unused primary is optional");
        timed.shots.clear();
        const auto plain = project_from_json(project_to_json(timed));
        check(!plain.library && plain.timeline.length == 10 && !both.requires_copy(plain) &&
              !both.requires_copy(restored) && both.requires_copy(RenderProject{}),
              "timeline-only and library-only v2 can both gain the other feature");
        bool rejected = false;
        try { project_from_json(R"({"format":"spirula-render","version":1,"timeline":{}})"); }
        catch (const std::exception&) { rejected = true; }
        check(rejected, "v1 cannot silently discard timeline settings");
        library.sources.back().id = library.sources.front().id;
        bool duplicate = false;
        try { project_from_json(project_to_json(library)); } catch (const std::exception&) { duplicate = true; }
        check(duplicate, "duplicate model identity rejected");
    }
    {
        RenderProject path;
        path.keys.resize(3);
        path.motion.curve = Curve::Linear;
        path.motion.ease = path.motion.constant_speed = false;
        path.keys[1].time = path.keys[1].pos[0] = 2;
        path.keys[2].time = path.keys[2].pos[0] = 6;
        using Mode = RenderProject::Resize;
        const auto cut = Trajectory(path).at(4);
        const auto mid = Trajectory(path).at(3);
        RenderProject trimmed = path;
        check(trimmed.resize_timeline(4, Mode::Trim) && trimmed.keys.size() == 3 &&
              trimmed.keys.back().time == 4 && dist3(trimmed.keys.back().pos, cut.pos) < 1e-9 &&
              dist3(Trajectory(trimmed).at(3).pos, mid.pos) < 1e-9 && mid.pos[0] > 2,
              "trim samples the cut instead of freezing at the preceding key");
        check(trimmed.resize_timeline(2, Mode::Trim) && trimmed.keys.size() == 2,
              "trimming at a key does not duplicate it");
        path.motion.loop = true;
        const auto loop_cut = Trajectory(path).at(7);
        trimmed = path;
        check(trimmed.resize_timeline(7, Mode::Trim) && !trimmed.looped() &&
              dist3(trimmed.keys.back().pos, loop_cut.pos) < 1e-9, "a cut in the return leg opens the loop");
        // At constant speed the middle key is passed at 4.5 s, not at its own 1 s.
        RenderProject steady = path;
        steady.motion.loop = false;
        steady.motion.constant_speed = true;
        steady.keys[1].time = 1;
        steady.keys[1].pos[0] = 6;
        steady.keys[2].pos[1] = 2;
        for (double at : {3.0, 5.0}) {
            trimmed = steady;
            bool same = trimmed.resize_timeline(at, Mode::Trim);
            const Trajectory was(steady), now(trimmed);
            for (double t = 0; t <= at; t += 0.1) same = same && dist3(was.at(t).pos, now.at(t).pos) < 0.05;
            check(same && trimmed.keys.size() == (at < 4 ? 2 : 3),
                  "a cut at constant speed keeps the path before it");
        }
        RenderProject styled = path;
        styled.motion.loop = false;
        styled.sources.resize(1);
        for (Keyframe& k : styled.keys) k.aim = true;
        KeyLook big{0, {}};
        big.style.point_px = 9;
        styled.keys[2].looks = {big};
        for (double at : {2.0, 4.0}) {
            trimmed = styled;
            SourceStyle was, now, next;
            float mix = 0;
            styled.look_at(0, at / 2, Trajectory(styled).key_times(), was, next, mix);
            check(trimmed.resize_timeline(at, Mode::Trim), "trim under a gliding look");
            trimmed.look_at(0, at / 2, Trajectory(trimmed).key_times(), now, next, mix);
            check(was.point_px > 3 && std::fabs(was.point_px - now.point_px) < 1e-5 && trimmed.keys.back().aim,
                  "a cut keeps a gliding look and what the camera aims at");
        }
        path.motion.loop = false;
        check(path.resize_timeline(8, Mode::Retime), "retime sets an explicit duration");
        path.keys.back().time = 5;
        path.keys.front().time = 1;
        check(path.duration() == 8 && path.resize_timeline(8, Mode::Follow) && path.duration() == 5 &&
              !path.timeline.enabled(), "automatic duration follows the last key again");
        path.keys.back().time = 4;
        check(path.range_start(true) == 1 && path.range_start(false) == 1 &&
              path.range_end(true) == 4 && path.sample_time(0) == 1,
              "both default ranges follow nonzero first and moving last keys");
    }
    {
        RenderProject timeline = p;
        timeline.motion.loop = false;
        const double before = timeline.duration();
        const auto original = timeline.keys;
        const auto stop = Trajectory(timeline).at(before);
        using Mode = RenderProject::Resize;
        check(timeline.resize_timeline(before * 2, Mode::Extend) &&
              timeline.keys.size() == original.size() && timeline.motion_end() == before &&
              timeline.duration() == before * 2, "extension leaves camera timing intact");
        const auto extended = project_to_json(timeline);
        check(!timeline.resize_timeline(0, Mode::Trim) && !timeline.resize_timeline(86401, Mode::Retime) &&
              project_to_json(timeline) == extended, "invalid duration leaves the project unchanged");
        const auto held = Trajectory(timeline).at(before * 1.5);
        check(dist3(stop.pos, held.pos) < 1e-9 && qsame(stop.rot, held.rot) > 0.999999,
              "extension holds final pose");
        timeline.timeline.fps = 24;
        timeline.timeline.review[1] = before;
        timeline.timeline.output[0] = 1;
        timeline.timeline.output[1] = before * 2;
        timeline.output.fps = 60;
        auto saved = project_from_json(project_to_json(timeline));
        check(saved.edit_fps() == 24 && saved.range_end(true) == before &&
              saved.sample_time(30) == 1.5 && saved.range_end(false) == before * 2,
              "review and export ranges and rates survive independently");
        check(!saved.resize_timeline(before / 2, Mode::Extend) && saved.motion_end() == before,
              "shortening never silently trims keys");
        check(saved.resize_timeline(before, Mode::Retime) && saved.motion_end() == before / 2 &&
              saved.range_start(false) == 0.5, "explicit retime scales content and ranges");
        check(saved.resize_timeline(before / 4, Mode::Trim) && saved.motion_end() <= before / 4,
              "explicit trim removes later keys");
        timeline.motion.loop = true;
        timeline.end = before + 1;
        const auto seam = Trajectory(timeline).at(before + 1);
        check(dist3(seam.pos, timeline.keys.front().pos) < 1e-8 && timeline.duration() == before * 2,
              "extending a loop keeps the closing segment in place");
    }

    // A model saved moved gets moved copies beside it; the originals stay.
    const fs::path dir = fs::temp_directory_path() / "spirula_render_project_test";
    fs::remove_all(dir);
    fs::create_directories(dir / "old" / "renders");
    fs::create_directories(dir / "new");
    const char* defaults = R"({"format":"spirula-render","version":1,"end":0,"background_heading":0,)"
                           R"("placement":[1,0,0,0,0,1,0,0,0,0,1,0],"keyframes":[{"hold":false,"roll":0}],)"
                           R"("motion":{"smooth":false},"output":{"transparent":true}})";
    {
        double value = 0;
        auto parse = [&](const char* text) { return parse_transition_value(text, 30, -3600, 3600, value); };
        check(parse("2.5s") && value == 2.5 && parse("45f") && value == 1.5 &&
              parse("00:00:03:15") && value == 3.5 && parse("-10") && value == -10 &&
              parse("1f") && value == 1.0/30 && parse("0") && value == 0, "transition units");
        check(!parse("nan") && !parse("inf") && !parse("45ff") && !parse("1.2f") &&
              !parse("00:00:01:30") && !parse("3600.01") && !parse("-3601") &&
              parse("3600") && value == 3600, "transition time limits and malformed input");
        check(parse("+2.5e-1s") && value == 0.25 && parse("-15f") && value == -0.5 &&
              !parse(" 1") && !parse("1 ") && !parse("1,5") && !parse("0x1p0") && !parse("++1") &&
              !parse("1e999") && !parse("1e-999") && value == -0.5,
              "transition decimals use a dot and consume the whole input");
        auto zoom = [&](const char* text) {
            return parse_transition_value(text, 0, kMinTransitionZoom, kMaxTransitionZoom, value);
        };
        check(zoom("0.05") && value == kMinTransitionZoom && zoom("2") &&
              value == kMaxTransitionZoom && !zoom("0.049") && !zoom("2.01") &&
              !zoom("100") && !zoom("1s"), "transition zoom input matches the rendered range");
        bool same = shortest_decimal(0.35f) == 0.35 && shortest_decimal(0.1f) == 0.1 &&
                    shortest_decimal((float)kMinTransitionZoom) == kMinTransitionZoom;
        for (float v = 0.1f; v < 10.0f; v *= 1.0007f) same = same && (float)shortest_decimal(v) == v;
        check(same, "a float shows the decimal that was typed and reads back unchanged");
        bool percents = true;
        for (int v = 0; v <= 1000; v++) percents = percents && shortest_percent((float)(v / 1000.0)) == v / 10.0;
        check(percents, "a percentage shows the decimal that was typed");
        const auto file = dir / "safe.json";
        RenderProject custom = p;
        custom.shots.assign(1, Shot{});
        Shot& sh = custom.shots.front();
        RenderProject still = custom;
        still.keys.resize(1);
        still.keys.front().time = 0;
        still.shots.front().transition = Transition::Rain;
        still.shots.front().duration = 2;
        auto restored = project_from_json(project_to_json(still));
        check(restored.duration() == 0 && restored.shots.front().duration == 2,
              "a preconfigured rain transition keeps a single key at zero");
        restored.keys.push_back(restored.keys.front());
        restored.keys.back().time = 4;
        check(shot_mix(restored.shots, 1, restored.duration()).u_in == 0.5,
              "extending the shot preserves transition timing");
        sh.transition = Transition::Spiral;
        sh.param[0] = 12;
        sh.param[1] = 7;
        sh.duration = 15;
        sh.exit.own = true;
        sh.exit.duration = 3600;
        sh.exit.offset = -3600;
        save_project(custom, file.string());
        const Shot back = load_project(file.string()).shots.front();
        check(back.duration == 15 && back.param[0] == 12 && back.param[1] == 7 &&
              back.exit.duration == 3600 && back.exit.offset == -3600, "custom transition round trip");
        auto read = [&] {
            std::ifstream input(file, std::ios::binary);
            return std::string(std::istreambuf_iterator<char>(input), {});
        };
        save_project(p, file.string());
        save_project(p, file.string());
        const auto good = read();
        RenderProject enhanced = p;
        enhanced.timeline.length = 20;
        enhanced.library = true;
        bool blocked = false;
        try { save_project(enhanced, file.string()); } catch (const std::exception&) { blocked = true; }
        save_project(enhanced, (dir / "enhanced.json").string());
        check(blocked && read() == good && load_project((dir / "enhanced.json").string()).library,
              "v2 requires a new destination and keeps the v1 recovery copy");
#ifdef _WIN32
        HANDLE lock = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                  OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        bool locked = false;
        try { save_project(enhanced, file.string(), ProjectSave::Autosave); } catch (const std::exception&) { locked = true; }
        if (lock != INVALID_HANDLE_VALUE) CloseHandle(lock);
        check(lock != INVALID_HANDLE_VALUE && locked && read() == good, "failed autosave preserves locked recovery data");
#endif
        bool failed = false;
        try {
            spirula::AtomicOutputFile out(file, 0);
            out.stream() << "incomplete";
            out.stream().setstate(std::ios::badbit);
            out.close_checked();
            out.commit();
        } catch (const std::exception&) { failed = true; }
        check(failed && read() == good, "failed stream leaves previous project intact");
        {
            spirula::AtomicOutputFile out(file, 0);
            out.stream() << "interrupted";
        }
        check(read() == good, "abandoned write leaves previous project intact");
        const std::string future = R"({"format":"spirula-render","version":99})";
        std::ofstream(file) << future;
        failed = false;
        try { load_project(file.string()); } catch (const std::exception&) { failed = true; }
        check(failed, "future version is rejected");
        failed = false;
        try {
            project_from_json(R"({"format":"spirula-render","version":2,"timeline":)"
                              R"({"length":4,"fps":24,"review":["bad",1],"export":[0,0]}})");
        } catch (const std::exception&) { failed = true; }
        check(failed, "malformed timeline data is rejected");
        const auto recovery = (dir / "autosave.json").string();
        save_project(p, recovery);
        save_project(enhanced, recovery, ProjectSave::Autosave);
        check(load_project(recovery).library && load_project(recovery).timeline.length == 20,
              "autosave upgrades a v1 recovery file");
        auto styled = p;
        styled.sources[0].style.splat_scale = 1.5f;
        std::ofstream(recovery) << good;
        save_project(styled, recovery, ProjectSave::Autosave);
        check(load_project(recovery).sources[0].style.splat_scale == 1.5f, "style-only autosave upgrades v1");
        std::ofstream(file) << good;
        save_project(enhanced, file.string(), ProjectSave::Replace);
        check(load_project(file.string()).library, "confirmed Save As can replace v1");
        std::ofstream(file) << "{broken";
        save_project(p, file.string(), ProjectSave::Replace);
        check(read() == good, "confirmed Save As can replace a damaged file");
        std::ofstream(file) << defaults;
        bool copy = true;
        auto legacy = load_project(file.string(), &copy);
        check(!copy && legacy.motion.curve == Curve::Linear, "explicit defaults and legacy aliases allow Save");
        save_project(legacy, file.string());
        check(!load_project(file.string()).keys[0].hold, "default key fields survive in-place save");
        std::ofstream(file) << R"({"format":"spirula-render","version":2,"sources":[{"id":1,)"
                               R"("workspace_transform":[1,0,0,3,0,1,0,2,0,0,1,1]}]})";
        auto framed = load_project(file.string(), &copy);
        check(!copy && framed.sources[0].placement.t[0] == 3, "legacy workspace matrix remains editable");
        save_project(framed, file.string());
        check(load_project(file.string()).sources[0].placement.t[1] == 2, "legacy framing survives migration");
        const std::string camera = R"({"format":"spirula-render","version":1,"sources":[)"
                                   R"({"path":"points.ply","style":{"camera_scale":1)";
        std::ofstream(file) << camera << "}}]}";
        auto points = load_project(file.string(), &copy);
        check(!copy, "explicit default camera size allows Save");
        points.sources.at(0).style.point_px = 5;
        save_project(points, file.string());
        check(load_project(file.string()).sources.at(0).style.point_px == 5,
              "a project with explicit camera size one saves in place");
        std::ofstream(file) << camera
                            << R"(,"splat_scale":1,"splat_opacity":1,"subpixel":false,"primitive":""}}]})";
        load_project(file.string(), &copy);
        check(!copy, "explicit default splat and point fields allow Save");
        std::ofstream(file) << camera << R"(,"future":42}}]})";
        load_project(file.string(), &copy);
        check(copy, "default camera size does not hide unknown style fields");
        const std::string extra = R"({"format":"spirula-render","version":1,"output":{"future":42}})";
        std::ofstream(file) << extra;
        failed = false;
        try { save_project(p, file.string()); } catch (const std::exception&) { failed = true; }
        check(failed && read() == extra, "unknown nested fields require Save As");
        failed = false;
        try { save_project(p, file.string(), ProjectSave::Autosave); } catch (const std::exception&) { failed = true; }
        check(failed && read() == extra, "autosave protects unknown nested fields");
        save_project(load_project(file.string()), (dir / "copy.json").string());
        check(read() == extra, "Save As keeps the original");
    }
    { std::FILE* f = std::fopen((dir / "old" / "model.ply").string().c_str(), "wb"); std::fclose(f); }
    { std::FILE* f = std::fopen((dir / "new" / "model.ply").string().c_str(), "wb"); std::fclose(f); }
    const fs::path mine = dir / "old" / "renders" / "shot.json.tmp";
    { std::FILE* f = std::fopen(mine.string().c_str(), "wb"); std::fputs("mine", f); std::fclose(f); }
    save_project(p, (dir / "old" / "renders" / "shot.json").string());
    check(fs::exists(mine) && fs::file_size(mine) == 4, "saving a project leaves a .tmp of the same name alone");
    // Named after a model from a dataset folder named `.scan`, beside a sidecar.
    std::ofstream(dir / "old" / "renders" / ".scan_1.json")
        << defaults;
    { std::FILE* f = std::fopen((dir / "old" / "renders" / "._shot.json").string().c_str(), "wb"); std::fputs("AppleDouble", f); std::fclose(f); }
    std::string where;
    const int n = copy_moved_projects((dir / "old" / "model.ply").string(),
                                      (dir / "new" / "model.ply").string(), turn, where);
    const RenderProject moved = load_project((dir / "new" / "renders" / "shot.json").string());
    const RenderProject kept = load_project((dir / "old" / "renders" / "shot.json").string());
    double m[3];
    turn.apply(p.keys[2].pos, m);
    check(n == 2 && dist3(moved.keys[2].pos, m) < 1e-9 && dist3(kept.keys[2].pos, p.keys[2].pos) < 1e-12,
          "a moved model's projects are copied moved, the originals untouched");
    check(fs::exists(dir / "new" / "renders" / ".scan_1.json") &&
              !fs::exists(dir / "new" / "renders" / "._shot.json"),
          "a dot-named project is copied, an AppleDouble sidecar is not");
    const auto legacy_moved = load_project((dir / "new" / "renders" / ".scan_1.json").string());
    check(legacy_moved.motion.curve == Curve::Linear && legacy_moved.output.format == ImageFormat::PngAlpha &&
          legacy_moved.keys.size() == 1 && !legacy_moved.keys[0].hold,
          "moved projects keep supported defaults and legacy aliases");
    check(default_project_dir((dir / "new" / "model.ply").string()) == (dir / "new" / "renders").string(),
          "the moved copies are what the moved model finds first");
    fs::remove_all(dir);
}

void test_dataset_lenses() {
    ParsedDataset ds;
    ds.num_cameras = 9;
    for (int i = 0; i < 9; i++) {
        const bool wide = i >= 6;
        ds.widths.push_back(1920);
        ds.heights.push_back(1080);
        ds.camera_models.push_back(0);
        ds.camera_distortions.push_back(0);
        const float f = (wide ? 1000.0f : 1600.0f) + (float)(i % 3);
        ds.intrins.insert(ds.intrins.end(), {f, f, 960.0f, 540.0f});
        for (int d = 0; d < 8; d++) ds.dist_coeffs.push_back(0.0f);
    }
    const std::vector<DatasetLens> l = cluster_dataset_lenses(ds);
    check(l.size() == 2 && l[0].count == 6 && l[1].count == 3 &&
              std::fabs(l[0].lens.focal * 1920.0 - 1601.0) < 0.01,
          "a zoom's two ends come out as two lenses, the common one first");
}

// The second derivative either side of each interior key, by differences.
double accel(const Trajectory& tr, double t, double h, int side) {
    const double a = t + side * 2.0 * h, b = t + side * h;
    const CameraState p0 = tr.at(t), p1 = tr.at(b), p2 = tr.at(a);
    double m = 0.0;
    for (int d = 0; d < 3; d++) m = std::max(m, std::fabs(p2.pos[d] - 2.0 * p1.pos[d] + p0.pos[d]) / (h * h));
    return m;
}

void test_spline_is_c2() {
    RenderProject p;
    p.keys = {key(0, 0, 0, 0), key(1, 1, 0.5, 0), key(2.5, 2, -0.3, 0.4), key(3, 3, 0, 0),
              key(4, 3.5, 1, 0)};
    p.keys[0].own_lens = true;
    p.motion.ease = false;
    const Trajectory tr(p);
    bool c2 = true;
    for (int i = 1; i + 1 < (int)p.keys.size(); i++) {
        const double t = p.keys[(size_t)i].time, h = 1e-3;
        // Second differences from each side, against the pair taken across.
        const CameraState l2 = tr.at(t - 2 * h), l1 = tr.at(t - h), c = tr.at(t),
                          r1 = tr.at(t + h), r2 = tr.at(t + 2 * h);
        for (int d = 0; d < 3; d++) {
            const double left = (c.pos[d] - 2 * l1.pos[d] + l2.pos[d]) / (h * h);
            const double right = (r2.pos[d] - 2 * r1.pos[d] + c.pos[d]) / (h * h);
            c2 = c2 && std::fabs(left - right) < 0.05 * (1.0 + std::fabs(left));
        }
    }
    check(c2, "the spline's acceleration is continuous through every key");

    p.motion.curve = Curve::CatmullRom;
    const Trajectory cr(p);
    bool jumps = false;
    for (int i = 1; i + 1 < (int)p.keys.size(); i++) {
        const double t = p.keys[(size_t)i].time;
        jumps = jumps || std::fabs(accel(cr, t, 1e-3, -1) - accel(cr, t, 1e-3, 1)) > 0.5;
    }
    check(jumps, "Catmull-Rom, for comparison, is only C1");
}

void test_closed_loop() {
    // Eight keys round a circle, aimed at its middle, as a closed loop.
    RenderProject p;
    const double kPi = 3.14159265358979323846;
    for (int i = 0; i < 8; i++) {
        const double a = 2.0 * kPi * i / 8.0;
        Keyframe k = key(1.5 * i, 3.0 * std::cos(a), 3.0 * std::sin(a), 1.0);
        k.aim = true;
        update_aim(k, p.up);
        p.keys.push_back(k);
    }
    p.keys[0].own_lens = true;
    p.motion.loop = true;
    p.motion.ease = false;
    p.end = 12.0;
    const Trajectory tr(p);
    check(std::fabs(p.duration() - 12.0) < 1e-12, "a loop lasts until it is back at the start");
    const CameraState a = tr.at(0.0), b = tr.at(12.0);
    check(dist3(a.pos, b.pos) < 1e-9 && qsame(a.rot, b.rot) > 1 - 1e-9, "and ends where it began");
    const CameraState a1 = tr.at(0.01), b1 = tr.at(11.99);
    double va[3], vb[3];
    for (int d = 0; d < 3; d++) {
        va[d] = (a1.pos[d] - a.pos[d]) / 0.01;
        vb[d] = (b.pos[d] - b1.pos[d]) / 0.01;
    }
    check(dist3(va, vb) < 0.02 * std::sqrt(va[0]*va[0] + va[1]*va[1] + va[2]*va[2]),
          "with no kink in its speed across the seam");
    double r_lo = 1e30, r_hi = 0.0;
    for (int i = 0; i < 120; i++) {
        const CameraState c = tr.at(0.1 * i);
        const double r = std::sqrt(c.pos[0] * c.pos[0] + c.pos[1] * c.pos[1]);
        r_lo = std::min(r_lo, r);
        r_hi = std::max(r_hi, r);
    }
    check(r_hi / r_lo < 1.01, "eight keys on a circle make a circle within 1%");

    // A full turn of rotation, not aimed: the double cover comes back as -q.
    RenderProject t;
    for (int i = 0; i < 4; i++) {
        Keyframe k = key(i, 0, 0, 0);
        const double h = kPi * i / 4.0;   // half of a quarter turn about +Z
        k.rot[0] = std::cos(h);
        k.rot[3] = std::sin(h);
        t.keys.push_back(k);
    }
    t.keys[0].own_lens = true;
    t.motion.loop = true;
    t.motion.ease = false;
    const Trajectory tt(t);
    bool steady = true;
    for (int i = 0; i < 40; i++) {
        const CameraState x = tt.at(0.1 * i), y = tt.at(0.1 * i + 0.1);
        const double step = 2.0 * std::acos(std::min(1.0, qsame(x.rot, y.rot)));
        steady = steady && std::fabs(step - kPi / 20.0) < 0.01;
    }
    check(steady, "a looped full turn keeps turning the same way through the seam");
}

// Aimed keys whose rolls straddle 180 degrees, in every curve and in a loop.
void test_roll_turns_the_short_way() {
    const double kPi = 3.14159265358979323846;
    // One spot, one aim: all the turning is roll. Degrees turned from t0 to t1.
    auto rolling = [](const std::vector<double>& rolls) {
        RenderProject p;
        for (size_t i = 0; i < rolls.size(); i++) {
            Keyframe k = key((double)i, 3, 0, 1);
            k.aim = true;
            k.roll = rolls[i];
            update_aim(k, p.up);
            p.keys.push_back(k);
        }
        p.keys[0].own_lens = true;
        p.motion.ease = false;
        return p;
    };
    auto turned = [&](const Trajectory& tr, double t0, double t1) {
        double sum = 0.0;
        for (int i = 0; i < 200; i++) {
            const CameraState a = tr.at(t0 + (t1 - t0) * i / 200.0);
            const CameraState b = tr.at(t0 + (t1 - t0) * (i + 1) / 200.0);
            sum += 2.0 * std::acos(std::min(1.0, qsame(a.rot, b.rot))) * 180.0 / kPi;
        }
        return sum;
    };
    const struct { Curve curve; const char* name; } curves[] = {
        {Curve::Spline, "spline"}, {Curve::CatmullRom, "Catmull-Rom"}, {Curve::Linear, "lines"}};
    for (const auto& c : curves) {
        const std::string name = c.name;
        RenderProject p = rolling({150, -120});
        p.motion.curve = c.curve;
        check(std::fabs(turned(Trajectory(p), 0, 1) - 90) < 1, name + ": 150 to -120 degrees of roll is a quarter turn");
        p = rolling({0, 180});
        p.motion.curve = c.curve;
        check(std::fabs(turned(Trajectory(p), 0, 1) - 180) < 1 &&
              std::fabs(roll_of(Trajectory(p).at(0.5).rot, p.keys[0].pos, p.keys[0].target, p.up) - 90) < 1,
              name + ": half a turn goes the way its sign says");

        p = rolling({0, 120, -120});
        p.motion.curve = c.curve;
        p.motion.loop = true;
        p.end = 3.0;
        const Trajectory loop(p);
        bool steady = true;
        for (int i = 0; i < 30; i++)
            steady = steady && std::fabs(turned(loop, 0.1 * i, 0.1 * i + 0.1) - 12) < 0.1;
        check(steady, name + ": a looped barrel roll keeps its rate through the seam");
        p.keys[1].hold = true;
        const Trajectory stop(p);
        check(std::fabs(turned(stop, 0, 3) - 360) < 1, name + ": and with a stop on the way is still one turn");
    }

    // An orbit tilted onto its side as the viewport's R does it: up stays.
    RenderProject orbit;
    for (int i = 0; i < 8; i++) {
        const double a = 2.0 * kPi * i / 8.0;
        Keyframe k = key(i, 3.0 * std::cos(a), 3.0 * std::sin(a), 1.0);
        k.aim = true;
        update_aim(k, orbit.up);
        orbit.keys.push_back(k);
    }
    orbit.keys[0].own_lens = true;
    orbit.motion.ease = false;
    orbit.motion.loop = true;
    orbit.end = 8.0;
    RenderProject tilted = orbit;
    const double axis[3] = {1, 0, 0}, zero[3] = {0, 0, 0};
    transform_project(tilted, spirula::Sim3::rotation_about(axis, kPi / 2, zero));
    for (int d = 0; d < 3; d++) tilted.up[d] = orbit.up[d];
    for (Keyframe& k : tilted.keys) k.roll = roll_of(k.rot, k.pos, k.target, tilted.up);
    const Trajectory level(orbit), side(tilted);
    double worst = 0.0;
    for (int i = 0; i < 8; i++)
        worst = std::max(worst, turned(side, i, i + 1) - turned(level, i, i + 1));
    std::printf("     tilted orbit: at most %.1f degrees more turning between two keys\n", worst);
    check(worst < 45.0, "an orbit tilted 90 degrees does not spin between its keys");
}

void test_lens_kept_on_sort() {
    RenderProject p;
    p.keys = {key(1, 0, 0, 0), key(2, 1, 0, 0), key(0.5, 2, 0, 0)};
    p.keys[0].own_lens = true;
    lens_set_fov(p.keys[0].lens, 90.0);
    p.sort_keys();
    check(std::fabs(lens_fov(p.keys[0].lens) - 90.0) < 1e-9 && p.keys[0].own_lens,
          "a key that becomes the first keeps the lens it was seen through");
}

void test_lens_glides() {
    RenderProject p;
    p.keys = {key(0, 0, 0, 0), key(1, 1, 0, 0), key(3, 2, 0, 0), key(4, 3, 0, 0)};
    p.keys[0].own_lens = true;
    p.keys[0].lens.focal = 1.0;
    p.keys[2].own_lens = true;
    p.keys[2].lens.focal = 9.0;
    check(std::fabs(p.lens_at(1).focal - std::cbrt(9.0)) < 1e-9,
          "a key with no lens of its own glides in log focal between the keys around it");
    check(p.lens_at(3).focal == 9.0, "past the last key with a lens, that lens is held");
    p.motion.loop = true;
    p.end = 6.0;
    check(std::fabs(p.lens_at(3).focal - std::pow(9.0, 2.0 / 3.0)) < 1e-9,
          "a loop glides back to the first key's lens");
    p.motion.loop = false;
    p.keys[0].lens.tier = p.keys[2].lens.tier = 1;
    p.keys[2].lens.dist[0] = 0.3f;
    check(std::fabs(p.lens_at(1).dist[0] - 0.1f) < 1e-6, "distortion glides with the zoom");
    p.keys[2].lens.projection = Projection::Fisheye;
    const Lens held = p.lens_at(1);
    check(held.projection == Projection::Perspective && held.focal == 1.0,
          "across a change of projection the lens before is held");
}

void test_key_clipboard() {
    {
        RenderProject original;
        original.sources.resize(2);
        original.sources[0].path = "a";
        original.sources[1].path = "b";
        original.keys.resize(3);
        original.keys[0].own_lens = true;
        original.keys[0].lens.focal = 2;
        original.keys[1].time = 2;
        original.keys[1].hold = true;
        original.keys[1].aim = true;
        original.keys[1].target[0] = 4;
        original.keys[1].roll = 15;
        original.keys[1].pos[1] = 2;
        original.keys[1].looks.push_back({1, SourceStyle{}});
        original.keys[2].time = 5;
        KeyClipboard clip;
        using Action = KeyClipboard::Action;
        using Result = KeyClipboard::Result;
        std::vector<uint8_t> mask{0, 1, 1};
        clip.copy(original, mask);
        RenderProject dest = original;
        std::swap(dest.sources[0], dest.sources[1]);
        check(clip.paste(dest, 6, mask, Action::Ask) == Result::Applied && dest.duration() == 9 &&
              dest.keys[3].hold && !dest.keys[3].own_lens && dest.keys[3].looks[0].source == 0 &&
              mask == std::vector<uint8_t>({0,0,0,1,1}), "paste remaps looks and preserves spacing and inheritance");
        check(dest.keys[3].aim && dest.keys[3].target[0] == 4 && dest.keys[3].roll == 15 &&
              dest.keys[3].pos[1] == 2, "paste preserves an aimed pose and roll");
        const auto old = project_to_json(dest);
        const auto selection = mask;
        check(!clip.copy(dest, {}) && clip.paste(dest, -1, mask, Action::Ask) == Result::Empty &&
              project_to_json(dest) == old && mask == selection, "empty copy and invalid paste leave state intact");
        check(clip.paste(dest, 2, mask, Action::Ask) == Result::Conflict && project_to_json(dest) == old &&
              mask == selection,
              "collision is atomic before choice");
        check(clip.paste(dest, 2, mask, Action::Replace) == Result::Applied && dest.keys.size() == 5,
              "replace only overlapping keys");
        check(clip.paste(dest, 2, mask, Action::Insert) == Result::Applied && dest.keys.size() == 7 &&
              dest.keys[3].time > 5, "insert moves later keys");
        dest.keys.clear();
        clip.paste(dest, 0, mask, Action::Ask);
        check(dest.keys.front().own_lens && dest.keys.front().lens.focal == 2,
              "inherited lens resolved when pasted first");
        dest.sources.clear();
        check(clip.paste(dest, 8, mask, Action::Ask) == Result::MissingSource && dest.keys.size() == 2,
              "missing model leaves paste unapplied");
        dest = original;
        dest.output.fps = 24;
        dest.keys[1].time = 1;
        check(clip.paste(dest, 0, mask, Action::Replace) == Result::Applied && dest.keys.size() == 4 &&
              dest.keys[1].time == 1 && !mask[1], "replace preserves keys between copied timestamps");
        check(clip.paste(dest, 3, mask, Action::Insert) == Result::Applied &&
              std::abs(dest.keys[4].time - (6.0 + 1.0 / 24)) < 1e-8,
              "insert leaves one output frame after the copied span");
    }

    using Action = KeyClipboard::Action;
    using Result = KeyClipboard::Result;
    RenderProject p;
    p.keys = {key(0, 0, 0, 0), key(2, 3, 0, 0), key(4, 3.5, 0, 0), key(6, 5, 0, 0)};
    p.keys[0].own_lens = true;
    p.output.fps = 30;
    p.shots.resize(3);
    p.shots[1].start = 2;
    p.shots[2].start = 4;
    KeyClipboard clip;
    std::vector<uint8_t> mask{1, 0, 0, 0};
    clip.copy(p, mask);
    for (double offset : {-0.5, -0.1, 0.0, 0.1, 0.5}) {
        auto copy = p;
        check(clip.paste(copy, 2 + offset / 30, mask, Action::Ask) == Result::Conflict &&
              project_to_json(copy) == project_to_json(p), "half-frame collision keeps the project intact");
    }
    auto copy = p;
    check(clip.paste(copy, 2.02, mask, Action::Ask) == Result::Applied && copy.keys.size() == 5,
          "more than half a frame apart does not collide");
    copy = p;
    check(clip.paste(copy, 2, mask, Action::Insert) == Result::Applied && copy.keys[2].time == 3 &&
          copy.keys.back().time == 7 && copy.shots[0].start == 0 && copy.shots[1].start == 3 &&
          copy.shots[2].start == 5, "one-key insert makes one second of room and carries shot starts");
    copy = p;
    clip.copy(copy, {1,1,0,0});
    check(clip.paste(copy, 7, mask, Action::Ask) == Result::Applied && copy.keys[3].time == 6 &&
          copy.keys[4].time == 7 && copy.keys[5].time == 9, "appending preserves the final key");
    RenderProject zoomed = p;
    zoomed.keys[0].lens.focal = 1;
    zoomed.keys[1].own_lens = true;
    zoomed.keys[1].lens.focal = 3;
    auto focals = [](const RenderProject& r) {
        std::vector<double> f;
        for (size_t i = 0; i < r.keys.size(); ++i) f.push_back(std::round(r.lens_at((int)i).focal * 1e6) / 1e6);
        return f;
    };
    clip.copy(zoomed, {1,0,0,0});
    copy = zoomed;
    check(clip.paste(copy, 5, mask, Action::Ask) == Result::Applied &&
          focals(copy) == std::vector<double>({1,3,3,1,3}), "a pasted zoom leaves the other keys' zoom alone");
    clip.copy(zoomed, {0,0,1,0});
    copy = zoomed;
    check(clip.paste(copy, 1, mask, Action::Ask) == Result::Applied &&
          focals(copy) == std::vector<double>({1,3,3,3,3}), "a pasted key keeps the zoom it was copied with");
    copy = zoomed;
    copy.keys.erase(copy.keys.begin() + 1);
    check(keep_lenses(copy, {copy.keys[0].lens, zoomed.lens_at(2), zoomed.lens_at(3)}) ==
              std::vector<uint8_t>({0,1,0}) && focals(copy) == std::vector<double>({1,3,3}),
          "keys left by a cut keep their zoom, and only one needs a lens for it");
    p.motion.constant_speed = true;
    p.motion.ease = false;
    p.motion.curve = Curve::Linear;
    const auto visits = Trajectory(p).key_times();
    clip.copy(p, {0,1,1,0});
    check(std::abs(clip.keys.back().time - (visits[2] - visits[1])) < 1e-9,
          "copy preserves displayed constant-speed spacing");
    const auto before = project_to_json(p);
    check(clip.paste(p, visits[1], mask, Action::Ask) == Result::Conflict && before == project_to_json(p),
          "cancelled paste keeps constant speed and original times");
    clip.copy(p, {1,0,0,0});
    check(clip.paste(p, 5, mask, Action::Ask) == Result::Applied && !p.motion.constant_speed &&
          p.keys[1].time == visits[1] && p.keys[2].time == visits[2] && p.keys[3].time == 5,
          "constant-speed paste keeps visible times and lands on the playhead");
}

void test_key_times() {
    RenderProject p;
    p.keys = {key(0, 0, 0, 0), key(1, 0.1, 0, 0), key(2, 5, 0, 0)};
    p.keys[0].own_lens = true;
    const Trajectory plain(p);
    check(plain.key_times() == std::vector<double>({0.0, 1.0, 2.0}),
          "without constant speed a key is passed at its own time");
    p.motion.constant_speed = true;
    for (bool ease : {false, true}) {
        p.motion.ease = ease;
        const Trajectory tr(p);
        const std::vector<double>& v = tr.key_times();
        const bool ends = v.size() == 3 && v[0] == 0.0 && std::fabs(v[2] - 2.0) < 1e-9;
        const bool on = ends && dist3(tr.at(v[1]).pos, p.keys[1].pos) < 1e-3;
        check(on && v[1] < 0.5, std::string("at constant speed the camera is on each key at its "
                                            "passing time") + (ease ? ", eased" : ""));
    }
}

void test_looks() {
    RenderProject p;
    p.sources.resize(1);
    p.sources[0].style.colour = false;
    p.sources[0].style.point_px = 2.0f;
    p.keys = {key(0, 0, 0, 0), key(2, 1, 0, 0), key(4, 2, 0, 0)};
    p.keys[0].own_lens = true;
    KeyLook l;
    l.style = p.sources[0].style;
    l.style.colour = true;
    l.style.point_px = 6.0f;
    l.style.camera_scale = 3.0f;
    l.style.camera_opacity = 0.0f;
    p.keys[2].looks.push_back(l);
    const std::vector<double> times = {0.0, 2.0, 4.0};
    SourceStyle a, b;
    float mix = -1.0f;
    p.look_at(0, 1.0, times, a, b, mix);
    check(!a.colour && b.colour && std::fabs(mix - 0.25f) < 1e-6,
          "between two looks the picture is mixed by how far along it is");
    check(a.camera_opacity == 0.75f && b.camera_opacity == 0.75f, "camera opacity fades between looks");
    check(a.camera_scale == 1.5f && b.camera_scale == 1.5f, "camera markers glide between looks");
    check(a.point_px == 3.0f && b.point_px == 3.0f, "a size glides instead of being mixed");
    p.look_at(0, 5.0, times, a, b, mix);
    check(a == l.style && b == l.style && mix == 0.0f, "after the last look it is held");
    p.look_at(0, 0.0, times, a, b, mix);
    check(a == p.sources[0].style && mix == 0.0f, "the model's own style is the look at the start");

    const RenderProject q = project_from_json(project_to_json(p));
    check(q.keys.size() == 3 && q.keys[2].looks.size() == 1 && q.keys[2].looks[0].style == l.style,
          "a keyframe's looks survive the JSON round trip");
    check(!q.enhanced() && !q.sources[0].style.subpixel && a.splat_scale == 1.0f &&
          a.splat_opacity == 1.0f, "legacy looks retain their original footprint and opacity");
    auto edited = p;
    auto& look = edited.keys[2].looks[0].style;
    look.splat_scale = 2.0f;
    look.splat_opacity = 0.0f;
    check(edited.enhanced(), "keyed splat edits alone require an enhanced copy");
    edited.look_at(0, 1.0, times, a, b, mix);
    check(a.splat_scale == 1.25f && b.splat_scale == a.splat_scale &&
          a.splat_opacity == 0.75f && b.splat_opacity == a.splat_opacity,
          "splat size and opacity interpolate across keys");
    edited.sources[0].style.subpixel = true;
    const auto saved = project_from_json(project_to_json(edited));
    check(saved.library && saved.sources[0].style.subpixel &&
          saved.keys[2].looks[0].style == look, "subpixel points and splat edits round trip");
    auto placed = p;
    placed.sources[0].placement.s = 0.25;
    placed.sources[0].placement.t[2] = 17.5;
    const auto moved = project_from_json(project_to_json(placed));
    check(moved.library && moved.sources[0].placement.s == 0.25 &&
          moved.sources[0].placement.t[2] == 17.5 && moved.keys[1].pos[0] == p.keys[1].pos[0],
          "workspace framing survives save without moving camera keys");
    bool stable = true;
    for (int i = 1; i <= 2000; ++i) {
        auto sample = placed;
        auto& frame = sample.sources[0].placement;
        frame.s = 0.1 + i * 0.003;
        frame.R[0] = frame.R[4] = std::cos(i * 0.01);
        frame.R[1] = -(frame.R[3] = std::sin(i * 0.01));
        const auto snapshot = project_to_json(sample);
        if (project_to_json(project_from_json(snapshot)) != snapshot) stable = false;
    }
    check(stable, "framed history snapshots round trip without creating a new edit");
    auto carried = placed;
    spirula::Sim3 shift;
    shift.s = 2;
    shift.t[2] = -3;
    transform_project(carried, shift);
    check(carried.sources[0].placement.s == 0.5 && carried.sources[0].placement.t[2] == 32,
          "framed sources follow the same move as the camera");
    auto& style = placed.sources[0].style;
    style.splat_scale = 0;
    style.splat_opacity = 1.5f;
    style.point_px = 85.125f;
    style.sphere_radius = 0;
    check(project_from_json(project_to_json(placed)).sources[0].style == style,
          "typed zero and above-slider model properties survive save");
    style.splat_scale = 12.125f;
    style.point_px = 0;
    style.sphere_radius = 2;
    style.splat_opacity = 0;
    check(project_from_json(project_to_json(placed)).sources[0].style == style,
          "zero point size and above-slider splat size survive save");
    p.keys[1].looks.push_back({3, l.style});
    check(project_from_json(project_to_json(p)).keys[1].looks.empty(),
          "a look for a model the project does not have is dropped on reading");
    check(q.sources[0].style.camera_scale == 1 && q.keys[2].looks[0].style.camera_scale == 3,
          "missing camera scale defaults to one and keyed scale survives");
    check(q.sources[0].style.camera_opacity == 1 && q.keys[2].looks[0].style.camera_opacity == 0,
          "missing opacity defaults to opaque and a keyed zero survives");
    RenderProject separate = q;
    separate.sources[0].style.camera_opacity = 0.35f;
    separate.sources.resize(2);
    separate.sources[0].style.camera_scale = 0.25f;
    separate.sources[1].style.camera_scale = 10;
    const auto models = project_from_json(project_to_json(separate));
    check(models.sources[0].style.camera_opacity == 0.35f && models.sources[1].style.camera_opacity == 1,
          "hidden cameras retain separate opacity per model");
    check(models.sources[0].style.camera_scale == 0.25f && models.sources[1].style.camera_scale == 10,
          "hidden cameras retain separate sizes per model");
}

void test_refit_after_delete() {
    // A wobbly path: deleting a key straightens it; the refit should bring
    // the camera back near where it went and where it looked.
    RenderProject before;
    for (int i = 0; i < 8; i++) {
        Keyframe k = key(i, i, 0.4 * std::sin(1.3 * i), 0.2 * std::cos(0.7 * i));
        k.aim = i % 2 == 0;
        k.target[0] = i;
        k.target[1] = 3.0;
        update_aim(k, before.up);
        before.keys.push_back(k);
    }
    before.keys[0].own_lens = true;
    before.keys[0].lens.focal = 1.3;
    auto error = [&](const RenderProject& now) {
        const Trajectory a(before), b(now);
        double worst = 0.0;
        for (int j = 0; j <= 200; j++) {
            const double t = before.duration() * j / 200.0;
            const CameraState ca = a.at(t), cb = b.at(t);
            const double turn = 2.0 * std::acos(std::min(1.0, qsame(ca.rot, cb.rot)));
            worst = std::max(worst, dist3(ca.pos, cb.pos) + turn);
        }
        return worst;
    };
    RenderProject p = before;
    p.keys.erase(p.keys.begin() + 3);
    const double plain = error(p);
    const Lens lens = p.keys[0].lens;
    refit_keys(p, before, 1.0);
    const double fitted = error(p);
    check(fitted < 0.6 * plain, "a key deleted and the rest refitted: the path moves back toward the old one");
    check(p.keys.size() == 7 && p.keys[0].lens == lens && p.keys[0].time == 0.0 &&
              p.keys[6].time == 7.0,
          "the refit leaves the keys' times and lenses alone");

    // An aimed orbit, as the preset makes one, missing a key.
    RenderProject orbit;
    for (int i = 0; i < 8; i++) {
        const double a = 2.0 * 3.14159265358979 * i / 8.0;
        Keyframe k = key(1.5 * i, 2.0 * std::cos(a), 2.0 * std::sin(a), 0.8);
        k.aim = true;
        update_aim(k, orbit.up);
        orbit.keys.push_back(k);
    }
    orbit.keys[0].own_lens = true;
    orbit.motion.loop = true;
    orbit.end = 12.0;
    before = orbit;
    p = orbit;
    p.keys.erase(p.keys.begin() + 5);
    const double gap = error(p);
    refit_keys(p, before, 2.0);
    check(error(p) < 0.5 * gap, "an orbit missing a key is refitted back toward its circle");
}

void test_transitions() {
    // Settings survive the file; a file from before the dips and wipes each
    // became one comes in as the same thing.
    RenderProject p;
    p.sources.resize(2);
    Shot a;
    a.transition = Transition::Spiral;
    shot_defaults(a);
    a.param[0] = 2.5f;
    Shot b;
    b.start = 3.0;
    b.transition = Transition::Dip;
    shot_defaults(b);
    b.colour[0] = 0.25f;
    p.shots = {a, b};
    const RenderProject q = project_from_json(project_to_json(p));
    check(q.shots.size() == 2 && q.shots[0].transition == Transition::Spiral &&
              q.shots[0].param[0] == 2.5f && q.shots[1].transition == Transition::Dip &&
              q.shots[1].colour[0] == 0.25f,
          "a transition's settings survive the JSON round trip");
    const RenderProject old = project_from_json(
        R"({"format":"spirula-render","version":1,"shots":[)"
        R"({"start":0,"source":0,"transition":"dip_white","duration":1},)"
        R"({"start":2,"source":0,"transition":"wipe_right","duration":1}]})");
    check(old.shots.size() == 2 && old.shots[0].transition == Transition::Dip &&
              old.shots[0].colour[0] == 1.0f && old.shots[1].transition == Transition::Wipe &&
              old.shots[1].param[0] == 180.0f,
          "an older file's dip to white and wipe right read as a white dip and a 180-degree wipe");

    // A way out of its own, and which way a 3D one goes, survive too.
    {
        RenderProject r;
        r.sources.resize(2);
        Shot x;
        x.transition = Transition::Ripple;
        shot_defaults(x);
        x.camera = true;
        x.exit.own = true;
        x.exit.transition = Transition::Dust;
        exit_defaults(x.exit);
        x.exit.offset = -0.5;
        x.exit.duration = 2.0;
        Shot y;
        y.start = 4.0;
        r.shots = {x, y};
        const RenderProject back = project_from_json(project_to_json(r));
        check(back.shots.size() == 2 && back.shots[0].camera && back.shots[0].exit.own &&
                  back.shots[0].exit.transition == Transition::Dust &&
                  back.shots[0].exit.offset == -0.5 && back.shots[0].exit.duration == 2.0 &&
                  back.shots[0].exit.camera && !back.shots[1].exit.own,
              "a shot's own way out, its offset and its camera setting survive the file");
        Shot d;
        d.transition = Transition::Dust;
        shot_defaults(d);
        Shot w;
        w.transition = Transition::Sweep;
        shot_defaults(w);
        check(d.camera && !w.camera, "dust falls down the picture, a sweep keeps the world's level");
    }

    // Quantiles and the share below a value undo each other.
    FxGeo g;
    g.radius = 2.0f;
    for (int i = 0; i < kFxQuantiles; i++) {
        const float f = (float)i / (kFxQuantiles - 1);
        g.qh[i] = f * f * 3.0f - 1.0f;
    }
    bool inverse = true;
    for (float f = 0.0f; f <= 1.0f; f += 0.01f)
        inverse = inverse && std::fabs(fx_cdf(g.qh, fx_quantile(g.qh, f)) - f) < 1e-4f;
    check(inverse && fx_cdf(g.qh, -5.0f) == 0.0f && fx_cdf(g.qh, 50.0f) == 1.0f,
          "a share of the elements and where it lies are each other's inverse");

    // Every 3D transition starts with the old model as it was and ends with
    // the new one as it is -- out to the scene's outliers too.
    std::vector<std::array<float, 3>> pts;
    for (uint32_t i = 0; i < 400; i++) {
        float r1, r2;
        fx_random(i, r1, r2);
        const float reach = i % 10 == 0 ? 3.0f : 1.0f;
        pts.push_back({(r1 - 0.5f) * 4.0f * reach, (r2 - 0.5f) * 4.0f * reach,
                       (r1 * r2 - 0.3f) * 3.0f});
    }
    {
        std::vector<float> h, a, r;
        for (const auto& q : pts) {
            h.push_back(q[2]);
            a.push_back(q[0]);
            r.push_back(std::sqrt(q[0] * q[0] + q[1] * q[1]));
        }
        auto table = [&](std::vector<float>& v, float* out) {
            std::sort(v.begin(), v.end());
            for (int i = 0; i < kFxQuantiles; i++)
                out[i] = v[(size_t)std::lround((double)i / (kFxQuantiles - 1) * (v.size() - 1))];
        };
        table(h, g.qh);
        table(a, g.qa);
        table(r, g.qr);
    }
    bool ends = true;
    std::string bad;
    for (int kind = (int)Transition::Dust; kind <= (int)Transition::Ripple; kind++) {
        Shot sh;
        sh.transition = (Transition)kind;
        shot_defaults(sh);
        for (uint32_t i = 0; i < 400; i++) {
            float r1, r2;
            fx_random(i, r1, r2);
            const float* pos = pts[i].data();
            float d[3], al, sz;
            auto still = [&](float want_alpha) {
                return std::fabs(d[0]) + std::fabs(d[1]) + std::fabs(d[2]) < 1e-3f &&
                       std::fabs(al - want_alpha) < 1e-3f && (want_alpha == 0.0f || std::fabs(sz - 1.0f) < 1e-3f);
            };
            fx_apply(kind, false, 0.0f, sh.param, g, pos, r1, r2, d, al, sz);
            bool ok = still(1.0f);
            fx_apply(kind, true, 1.0f, sh.param, g, pos, r1, r2, d, al, sz);
            ok = ok && still(1.0f);
            fx_apply(kind, true, 0.0f, sh.param, g, pos, r1, r2, d, al, sz);
            ok = ok && al < 1e-3f;
            fx_apply(kind, false, 1.0f, sh.param, g, pos, r1, r2, d, al, sz);
            ok = ok && al < 1e-3f;
            if (!ok) { ends = false; bad = std::to_string(kind); }
        }
    }
    // With nothing on the other side a transition has the whole change: from
    // its first moment nothing waits, and it ends where its half would.
    bool solo = true;
    for (int kind = (int)Transition::Dust; kind <= (int)Transition::Ripple; kind++) {
        Shot sh;
        sh.transition = (Transition)kind;
        shot_defaults(sh);
        float moved_in = 0.0f;
        for (uint32_t i = 0; i < 400; i++) {
            float r1, r2, d[3], al, sz;
            fx_random(i, r1, r2);
            const float* pos = pts[i].data();
            fx_apply(kind, true, fx_solo_time(kind, true, 0.0f, sh.param), sh.param, g, pos, r1, r2, d, al, sz);
            solo = solo && al < 1e-3f;
            fx_apply(kind, true, fx_solo_time(kind, true, 1.0f, sh.param), sh.param, g, pos, r1, r2, d, al, sz);
            solo = solo && std::fabs(al - 1.0f) < 1e-3f;
            fx_apply(kind, false, fx_solo_time(kind, false, 1.0f, sh.param), sh.param, g, pos, r1, r2, d, al, sz);
            solo = solo && al < 1e-3f;
            fx_apply(kind, true, fx_solo_time(kind, true, 0.2f, sh.param), sh.param, g, pos, r1, r2, d, al, sz);
            moved_in = std::max(moved_in, al);
        }
        if (kind != (int)Transition::Sweep && kind != (int)Transition::Grow) solo = solo && moved_in > 0.05f;
    }
    check(solo, "with nothing on the other side, a 3D transition starts at once and still ends at rest");
    check(ends, "every 3D transition begins and ends where the models rest" +
                    (bad.empty() ? std::string() : " (fails: " + bad + ")"));
}

// Which lenses want 3DGUT: the sphere, and a distortion that folds in frame.
void test_auto_primitive() {
    Lens pin;
    pin.focal = 0.5;
    Lens sphere;
    sphere.projection = Projection::Equirect;
    Lens mild = pin, folding = pin;
    mild.tier = folding.tier = 1;
    mild.dist[0] = -0.05f;
    folding.dist[0] = -0.3f;
    check(!lens_needs_ut(pin, 1920, 1080) && lens_needs_ut(sphere, 1920, 960) &&
              !lens_needs_ut(mild, 1920, 1080) && lens_needs_ut(folding, 1920, 1080),
          "3DGUT for the sphere and a lens folding in frame, 3DGS for the rest");
    check(resolve_primitive("", "3dgs", folding, 1920, 1080) == "3dgut" &&
              resolve_primitive("", "3dgs", pin, 1920, 1080) == "3dgs" &&
              resolve_primitive("", "mip", pin, 1920, 1080) == "mip" &&
              resolve_primitive("", "3dgut", pin, 1920, 1080) == "3dgs" &&
              resolve_primitive("mip", "3dgs", sphere, 1920, 960) == "mip" &&
              resolve_primitive("", "2dgs", folding, 1920, 1080) == "2dgs" &&
              resolve_primitive("3dgs", "2dgs", pin, 1920, 1080) == "3dgs",
          "the automatic primitive: 2DGS as trained, else 3DGUT for the lens that needs it, "
          "else as trained; a chosen one stays");
}

// Who is on screen when, and how far each is through its way in or out.
void test_shot_mix() {
    auto close_to = [](double a, double b) { return std::fabs(a - b) < 1e-9; };
    Shot a, b;
    b.start = 4.0;
    b.transition = Transition::Crossfade;
    b.duration = 2.0;
    ShotMix m = shot_mix({a, b}, 5.0, 10.0);
    check(m.in == 1 && m.out == 0 && close_to(m.u_in, 0.5) && !m.own,
          "a crossfade takes the one before out as the next comes in");
    Shot first;
    first.transition = Transition::Crossfade;
    first.duration = 2.0;
    m = shot_mix({first}, 1.0, 10.0);
    check(m.in == 0 && m.out == -1 && close_to(m.u_in, 0.5) && !m.own,
          "the first shot can arrive from nothing");
    m = shot_mix({first}, 5.0, 10.0);
    check(m.in == 0 && m.out == -1 && close_to(m.u_in, 1.0), "and is there once it has");

    // Leaving a second early, over two, as the next rains in over two.
    a.exit.own = true;
    a.exit.transition = Transition::Dust;
    a.exit.duration = 2.0;
    a.exit.offset = -1.0;
    b.transition = Transition::Rain;
    const std::vector<Shot> shots = {a, b};
    m = shot_mix(shots, 2.9, 10.0);
    check(m.in == 0 && m.out == -1 && !m.own, "before it leaves, the shot is simply there");
    m = shot_mix(shots, 3.5, 10.0);
    check(m.in == -1 && m.out == 0 && close_to(m.u_out, 0.25) && m.own,
          "leaving early, it goes before the next arrives");
    m = shot_mix(shots, 4.5, 10.0);
    check(m.in == 1 && m.out == 0 && close_to(m.u_in, 0.25) && close_to(m.u_out, 0.75) && m.own,
          "then the two overlap, each through its own");
    m = shot_mix(shots, 5.5, 10.0);
    check(m.in == 1 && m.out == -1 && close_to(m.u_in, 0.75) && m.own,
          "gone, while the next is still arriving");
    // Leaving a second after the next has come, at once: both whole meanwhile.
    Shot c = a, d = b;
    c.exit.transition = Transition::Cut;
    c.exit.offset = 1.0;
    d.transition = Transition::Cut;
    m = shot_mix({c, d}, 4.5, 10.0);
    check(m.in == 1 && m.out == 0 && close_to(m.u_in, 1.0) && close_to(m.u_out, 0.0) && m.own,
          "a later way out keeps both on screen");
    m = shot_mix({c, d}, 5.5, 10.0);
    check(m.in == 1 && m.out == -1, "and a cut out takes it at once");

    // The last shot leaves by its own way at the end: a dip into black a
    // second before the end, over two.
    Shot only;
    only.exit.own = true;
    only.exit.transition = Transition::Dip;
    only.exit.duration = 2.0;
    only.exit.offset = -1.0;
    m = shot_mix({only}, 6.0, 10.0);
    check(m.in == 0 && m.out == -1 && !m.own, "the last shot is simply there before it leaves");
    m = shot_mix({only}, 8.0, 10.0);
    check(m.in == -1 && m.out == 0 && close_to(m.u_out, 0.5) && m.own,
          "then it leaves by its own way, ending at the end less the offset");
    m = shot_mix({only}, 9.5, 10.0);
    check(m.out == 0 && close_to(m.u_out, 1.0), "and stays gone, into its colour, to the end");

    // Whether a transition is said to fit against what plays: every moment of
    // it on screen. Quarter seconds, so the times are exact.
    std::mt19937 rng(1);
    auto quarters = [&](int lo, int hi) { return (lo + (int)(rng() % (unsigned)(hi - lo + 1))) * 0.25; };
    int wrong = 0, seen[6]{};
    for (int round = 0; round < 6000; round++) {
        std::vector<Shot> some((size_t)(1 + round % 4));
        const int n = (int)some.size();
        const double end = quarters(0, 32);
        double start = 0.0;
        for (int i = 0; i < n; i++, start += quarters(0, 12)) {
            Shot& s = some[(size_t)i];
            s.start = start;
            s.transition = Transition::Rain;
            s.duration = quarters(1, 10);
            s.exit.own = rng() % 2 != 0;
            s.exit.transition = rng() % 4 ? Transition::Dust : Transition::Cut;
            s.exit.duration = quarters(1, 10);
            s.exit.offset = quarters(-6, i + 1 < n ? 6 : 0);
        }
        for (int i = 0; i < n; i++)
            for (int out = 0; out < 2; out++) {
                const Shot& s = some[(size_t)i];
                if (out && (!s.exit.own || s.exit.transition == Transition::Cut)) continue;
                const double len = out ? s.exit.duration : s.duration;
                const double from = !out ? s.start : i + 1 < n ? some[(size_t)i + 1].start + s.exit.offset
                                                               : end - len + s.exit.offset;
                bool whole = true;
                for (double at = 1.0 / 16; at < len; at += 0.125) {
                    const ShotMix now = shot_mix(some, from + at, end);
                    whole = whole && from + at >= 0.0 && from + at <= end && (out ? now.out : now.in) == i &&
                            close_to(out ? now.u_out : now.u_in, at / len);
                }
                const TransitionFit fit = transition_fit(some, i, out != 0, end);
                seen[3 * out + (int)fit]++;
                wrong += whole != (fit == TransitionFit::Whole);
            }
    }
    check(wrong == 0, "a transition is said to fit exactly when all of it plays");
    check(*std::min_element(seen, seen + 6) > 100, "with every answer met, both ways");
    // One key: a later one makes room, whatever else is in the way.
    Shot rain;
    rain.transition = Transition::Rain;
    rain.exit.own = true;
    check(transition_fit({rain}, 0, false, 0.0) == TransitionFit::NoTime &&
              transition_fit({rain}, 0, true, 0.0) == TransitionFit::NoTime &&
              transition_fit({rain}, 0, false, 4.0) == TransitionFit::Whole,
          "a lone key has no time for a transition until another follows");

    rain.duration = rain.exit.duration = 3;
    rain.exit.transition = Transition::Dust;
    check(transition_fit({rain}, 0, false, 4) == TransitionFit::CutOff &&
              transition_fit({rain}, 0, true, 4) == TransitionFit::Whole,
          "an overlapping exit cuts the entrance short");
    Shot second, third;
    second.start = 2;
    third.start = 4;
    rain.exit.duration = 4;
    check(transition_fit({rain, second}, 0, true, 5) == TransitionFit::NoTime &&
              transition_fit({rain, second, third}, 0, true, 8) == TransitionFit::CutOff,
          "an exit can run out of video or be interrupted by a third shot");

    // An older file's fades become the first shot's dip in and the last's dip out.
    RenderProject old;
    old.fade_in.colour = FadeColour::White;
    old.fade_in.seconds = 1.5;
    old.fade_out.colour = FadeColour::Black;
    old.fade_out.seconds = 2.0;
    settle_shots(old);
    check(old.shots.size() == 1 && old.shots[0].transition == Transition::Dip &&
              old.shots[0].colour[0] == 1.0f && close_to(old.shots[0].duration, 1.5) &&
              old.shots[0].exit.own && old.shots[0].exit.transition == Transition::Dip &&
              old.shots[0].exit.colour[0] == 0.0f && close_to(old.shots[0].exit.duration, 2.0) &&
              old.fade_in.colour == FadeColour::None && old.fade_out.colour == FadeColour::None,
          "the old fades in and out become the shots' own");
    RenderProject kept;
    kept.shots.resize(2);
    kept.shots[0].transition = Transition::Rain;
    kept.shots[0].exit.own = true;
    kept.shots[0].exit.transition = Transition::Dip;
    kept.fade_in.colour = FadeColour::Black;
    settle_shots(kept);
    check(kept.fade_in.colour == FadeColour::Black && kept.shots[0].transition == Transition::Rain &&
              kept.shots[0].exit.transition == Transition::Crossfade,
          "a fade that has no free place stays, and only the last shot ends in a dip");
}

// A hand-flown move: still for a second, round a quarter circle, a two
// second stop half way, the rest of the half circle, still again.
void test_flight() {
    std::vector<FlightSample> fl;
    const double pi = 3.14159265358979;
    auto at = [&](double t, double a) {
        FlightSample s;
        s.t = t;
        s.pos[0] = 4.0 * std::cos(a);
        s.pos[1] = 4.0 * std::sin(a);
        s.pos[2] = 1.0;
        // Facing the middle as it goes: a yaw about +Z.
        const double yaw = a + pi / 2.0;
        s.rot[0] = std::cos(yaw / 2.0);
        s.rot[3] = std::sin(yaw / 2.0);
        // A hand's wobble, a millimetre.
        s.pos[2] += 0.001 * std::sin(t * 37.0);
        fl.push_back(s);
    };
    double t = 0.0;
    for (; t < 1.0; t += 1.0 / 60.0) at(t, 0.0);
    for (double a = 0.0; a < pi / 4.0; a += pi / 4.0 / 120.0, t += 1.0 / 60.0) at(t, a);
    for (double e = t + 2.0; t < e; t += 1.0 / 60.0) at(t, pi / 4.0);
    for (double a = pi / 4.0; a < pi / 2.0; a += pi / 4.0 / 120.0, t += 1.0 / 60.0) at(t, a);
    for (double e = t + 1.0; t < e; t += 1.0 / 60.0) at(t, pi / 2.0);

    RenderProject p;
    FlightFit fit;
    fit.timing = 1.0;
    const int keys = fit_flight(fl, fit, 4.0, Lens{}, p);
    const double flown = p.keys.empty() ? 0.0 : p.keys.back().time;
    check(keys >= 2 && keys < 40 && std::fabs(flown - 6.0) < 0.1,
          "as flown, the still ends go and the stop in the middle stays: " +
              std::to_string(keys) + " keys, " + std::to_string(flown) + " s");
    // Where it rests half way, the camera is still for most of two seconds.
    {
        const Trajectory tr(p);
        double moved = 0.0;
        CameraState last = tr.at(2.4);
        for (double x = 2.5; x < 3.6; x += 0.1) {
            const CameraState c = tr.at(x);
            moved += std::hypot(c.pos[0] - last.pos[0], c.pos[1] - last.pos[1]);
            last = c;
        }
        check(moved < 0.05, "as flown, a stop is kept: moved " + std::to_string(moved));
    }
    fit.timing = 0.5;
    const double cut = flight_length(fl, fit, 4.0);
    fit_flight(fl, fit, 4.0, Lens{}, p);
    check(p.keys.size() >= 2 && std::fabs(p.keys.back().time - cut) < 1e-6 && cut < 4.4 && cut > 3.6,
          "between the two, the stop drops out and the flying stays: " + std::to_string(cut) + " s");
    {
        // Every tenth of a second the camera is on its way: nowhere still.
        const Trajectory tr(p);
        double least = 1e9;
        for (double x = 0.2; x + 0.2 < cut; x += 0.1) {
            const CameraState a = tr.at(x), b = tr.at(x + 0.1);
            least = std::min(least, std::hypot(a.pos[0] - b.pos[0], a.pos[1] - b.pos[1]));
        }
        check(least > 0.02, "with the stop dropped, the camera never halts: " + std::to_string(least));
        // And it passes within the tolerance of where it was flown.
        double worst = 0.0;
        for (const FlightSample& s : fl) {
            double best = 1e9;
            for (double x = 0.0; x <= cut; x += 0.01) {
                const CameraState c = tr.at(x);
                best = std::min(best, std::hypot(c.pos[0] - s.pos[0], c.pos[1] - s.pos[1]));
            }
            worst = std::max(worst, best);
        }
        check(worst < 0.05, "the fit passes where the flight went: off by " + std::to_string(worst));
    }
    fit.detail = 1.0;
    const int close = fit_flight(fl, fit, 4.0, Lens{}, p);
    fit.detail = 0.0;
    const int loose = fit_flight(fl, fit, 4.0, Lens{}, p);
    check(close > loose, "more detail keeps more keys: " + std::to_string(loose) + " then " +
                             std::to_string(close));
    fit.length = 10.0;
    fit_flight(fl, fit, 4.0, Lens{}, p);
    check(std::fabs(p.keys.back().time - 10.0) < 1e-6, "a length asked for is the length");
    // Smoothing the timing makes the speed between keys change gradually: a
    // crawl through one gap of a straight run goes, and a fitted flight comes
    // out smoother than spacing its keys evenly in time makes it.
    {
        RenderProject run;
        run.motion.ease = false;
        for (int i = 0; i < 7; i++) {
            Keyframe k;
            k.pos[0] = i;
            k.time = i < 3 ? i : i + 2.0;          // the gap from 2 to 3 takes 3 s
            run.keys.push_back(k);
        }
        run.keys[0].own_lens = true;
        const double before = motion_energy(run, 1.0);
        RenderProject once = run;
        smooth_key_speeds(once, std::vector<uint8_t>(7, 1), 0.5, 1.0);
        check(motion_energy(once, 1.0) < 0.8 * before && once.keys.front().time == 0.0 &&
                  once.keys.back().time == run.keys.back().time,
              "smoothing the timing evens a crawl out of a straight run, the ends kept");
        fit.length = 0.0;
        fit.timing = 0.5;
        fit.detail = 0.5;
        RenderProject flown;
        fit_flight(fl, fit, 4.0, Lens{}, flown);
        const double e0 = motion_energy(flown, 4.0);
        RenderProject speeds = flown, even = flown;
        smooth_key_speeds(speeds, std::vector<uint8_t>(flown.keys.size(), 1), 0.5, 4.0);
        const int n = (int)even.keys.size();
        const double t0 = even.keys.front().time, t1 = even.keys.back().time;
        for (int i = 1; i + 1 < n; i++)
            even.keys[(size_t)i].time += 0.5 * (t0 + (t1 - t0) * i / (n - 1) - even.keys[(size_t)i].time);
        check(motion_energy(speeds, 4.0) <= e0 * 1.001 &&
                  motion_energy(speeds, 4.0) < motion_energy(even, 4.0),
              "on a fitted flight, smoothing the speeds lowers the acceleration to " +
                  std::to_string(motion_energy(speeds, 4.0) / e0) + " (evening the gaps: " +
                  std::to_string(motion_energy(even, 4.0) / e0) + ")");
    }
    std::vector<FlightSample> still(30);
    for (int i = 0; i < 30; i++) still[(size_t)i].t = i / 30.0;
    check(fit_flight(still, fit, 4.0, Lens{}, p) == 0, "a flight that never moved makes no keys");
}

// ---- a GIF decoder, just enough to read back what GifWriter wrote ----

struct Gif {
    int w = 0, h = 0;
    std::vector<std::vector<uint8_t>> frames;   // RGB
    std::vector<int> delays;
    bool ok = false;
};

Gif read_gif(const std::vector<uint8_t>& b) {
    Gif g;
    size_t at = 6;
    auto u16 = [&](size_t i) { return b[i] | (b[i + 1] << 8); };
    if (b.size() < 13 || std::string(b.begin(), b.begin() + 6) != "GIF89a") return g;
    g.w = u16(6);
    g.h = u16(8);
    at = 13;
    int delay = 0;
    while (at < b.size()) {
        const uint8_t tag = b[at++];
        if (tag == 0x3B) { g.ok = true; break; }
        if (tag == 0x21) {
            const uint8_t label = b[at++];
            if (label == 0xF9) delay = u16(at + 2);
            while (b[at]) at += b[at] + 1;
            at++;
            continue;
        }
        if (tag != 0x2C) return g;
        const int fw = u16(at + 4), fh = u16(at + 6), packed = b[at + 8];
        at += 9;
        std::vector<uint8_t> pal;
        if (packed & 0x80) {
            const int n = 3 << ((packed & 7) + 1);
            pal.assign(b.begin() + (ptrdiff_t)at, b.begin() + (ptrdiff_t)(at + n));
            at += (size_t)n;
        }
        const int min = b[at++];
        std::vector<uint8_t> data;
        while (b[at]) {
            data.insert(data.end(), b.begin() + (ptrdiff_t)at + 1, b.begin() + (ptrdiff_t)(at + 1 + b[at]));
            at += b[at] + 1;
        }
        at++;
        // LZW, the reader's way round.
        const int clear = 1 << min, eoi = clear + 1;
        std::vector<std::vector<uint8_t>> table;
        auto reset = [&] {
            table.assign((size_t)eoi + 1, {});
            for (int i = 0; i < clear; i++) table[(size_t)i] = {(uint8_t)i};
        };
        reset();
        int width = min + 1, prev = -1;
        size_t bit = 0;
        std::vector<uint8_t> idx;
        for (;;) {
            if (bit + width > data.size() * 8) break;
            int code = 0;
            for (int k = 0; k < width; k++, bit++)
                code |= ((data[bit >> 3] >> (bit & 7)) & 1) << k;
            if (code == clear) { reset(); width = min + 1; prev = -1; continue; }
            if (code == eoi) break;
            std::vector<uint8_t> entry;
            if (code < (int)table.size() && !table[(size_t)code].empty()) entry = table[(size_t)code];
            else if (prev >= 0) { entry = table[(size_t)prev]; entry.push_back(table[(size_t)prev][0]); }
            else return g;
            idx.insert(idx.end(), entry.begin(), entry.end());
            if (prev >= 0 && table.size() < 4096) {
                std::vector<uint8_t> e = table[(size_t)prev];
                e.push_back(entry[0]);
                table.push_back(e);
                if ((int)table.size() == (1 << width) && width < 12) width++;
            }
            prev = code;
        }
        if ((int)idx.size() != fw * fh) return g;
        std::vector<uint8_t> rgb((size_t)fw * fh * 3);
        for (size_t i = 0; i < idx.size(); i++)
            for (int c = 0; c < 3; c++) rgb[i * 3 + c] = pal[(size_t)idx[i] * 3 + c];
        g.frames.push_back(rgb);
        g.delays.push_back(delay);
    }
    return g;
}

void test_gif() {
    const int W = 97, H = 61;
    const fs::path path = fs::temp_directory_path() / "spirula_render_test.gif";
    std::vector<std::vector<uint8_t>> frames;
    for (int f = 0; f < 3; f++) {
        std::vector<uint8_t> rgb((size_t)W * H * 3);
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++) {
                uint8_t* p = &rgb[((size_t)y * W + x) * 3];
                p[0] = (uint8_t)(x * 255 / (W - 1));
                p[1] = (uint8_t)(y * 255 / (H - 1));
                p[2] = (uint8_t)((x + y + 40 * f) % 256);
            }
        frames.push_back(rgb);
    }
    {
        GifWriter w;
        bool ok = w.open(path.string(), W, H);
        for (int f = 0; f < 3 && ok; f++)
            ok = w.write(gif_encode_frame(frames[(size_t)f].data(), W, H, 256, gif_delay_cs(f, 3, 30.0)));
        ok = w.close() && ok;
        check(ok, "a GIF is written");
    }
    std::FILE* fp = std::fopen(path.string().c_str(), "rb");
    std::vector<uint8_t> bytes;
    if (fp) {
        int c;
        while ((c = std::fgetc(fp)) != EOF) bytes.push_back((uint8_t)c);
        std::fclose(fp);
    }
    fs::remove(path);
    const Gif g = read_gif(bytes);
    bool close = g.ok && g.w == W && g.h == H && g.frames.size() == 3;
    double err = 0.0;
    for (size_t f = 0; close && f < 3; f++)
        for (size_t i = 0; i < frames[f].size(); i++)
            err += std::fabs((double)g.frames[f][i] - frames[f][i]);
    err /= 3.0 * W * H * 3;
    check(close && err < 12.0, "and read back frame for frame, near the original colours");
    check(g.delays.size() == 3 && g.delays[0] + g.delays[1] + g.delays[2] >= 9 &&
              g.delays[0] + g.delays[1] + g.delays[2] <= 11,
          "at 30 frames a second, a tenth of a second for three frames");
    int kept = 0, total = 0, shortest = 100;
    for (int f = 0; f < 60; f++) {
        const int d = gif_delay_cs(f, 60, 60.0);
        if (d <= 0) continue;
        kept++;
        total += d;
        shortest = std::min(shortest, d);
    }
    check(kept < 60 && shortest >= 2 && total == 100,
          "at 60 frames a second it drops frames to keep every delay playable, and the time right");
}

}  // namespace

// Each choice of axes as rows; Spirula's two sky layouts of one sky must
// sample the same direction at any up and heading.
void test_panorama_axes() {
    const double A[9] = {-1, 0, 0, 0, 0, 1, 0, -1, 0};  // equirect_dir's y_up, inverted
    auto near9 = [](const double* a, const double* b) {
        for (int i = 0; i < 9; i++)
            if (std::fabs(a[i] - b[i]) > 1e-9) return false;
        return true;
    };
    auto apply = [](const double* m, const double v[3], double o[3]) {
        for (int r = 0; r < 3; r++) o[r] = m[r * 3] * v[0] + m[r * 3 + 1] * v[1] + m[r * 3 + 2] * v[2];
    };
    const double z[3] = {0, 0, 1}, I[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    const double At[9] = {A[0], A[3], A[6], A[1], A[4], A[7], A[2], A[5], A[8]};
    double y2z[9], z2y[9], same[9];
    panorama_rows(PanoramaAxes::YUpToZUp, z, 0.0, y2z);
    panorama_rows(PanoramaAxes::ZUpToYUp, z, 0.0, z2y);
    panorama_rows(PanoramaAxes::Unchanged, z, 0.0, same);
    check(near9(y2z, A) && near9(z2y, At) && near9(same, I),
          "on a Z-up scene the choices are Spirula's Y-up layout, its inverse and none");
    const double ups[][3] = {{0, 0, 1}, {0, -1, 0}, {0.3, 0.2, 0.9}, {1, 0, 0}, {0, 0, -1}};
    bool top_on_up = true, layouts_agree = true, heading_keeps_up = true;
    for (const auto& up : ups)
        for (double h : {0.0, 45.0, 200.0}) {
            double a[9], b[9], t[3], u[3], pre[9];
            panorama_rows(PanoramaAxes::YUpToZUp, up, h, a);
            panorama_rows(PanoramaAxes::Unchanged, up, h, b);
            const double n = std::sqrt(up[0] * up[0] + up[1] * up[1] + up[2] * up[2]);
            for (int k = 0; k < 3; k++) u[k] = up[k] / n;
            apply(a, u, t);
            top_on_up &= std::fabs(t[0]) < 1e-9 && std::fabs(t[1] - 1.0) < 1e-9 && std::fabs(t[2]) < 1e-9;
            for (int r = 0; r < 3; r++)
                for (int k = 0; k < 3; k++)
                    pre[r * 3 + k] = At[r * 3] * a[k] + At[r * 3 + 1] * a[3 + k] + At[r * 3 + 2] * a[6 + k];
            layouts_agree &= near9(pre, b);
            double c[9], tc[3], t0[3];
            panorama_rows(PanoramaAxes::ZUpToYUp, up, h, c);
            panorama_rows(PanoramaAxes::ZUpToYUp, up, 0.0, pre);
            apply(c, u, tc);
            apply(pre, u, t0);
            heading_keeps_up &= std::fabs(tc[0] - t0[0]) + std::fabs(tc[1] - t0[1]) +
                                    std::fabs(tc[2] - t0[2]) < 1e-9;
        }
    check(top_on_up, "Y-up to Z-up puts the top row on any up");
    check(layouts_agree, "a training-axes sky and its Y-up copy sample alike at any up and heading");
    check(heading_keeps_up, "the heading turns about up");
    check(detected_axes(ckpt::SkyImageFrame::Training) == PanoramaAxes::Unchanged &&
              detected_axes(ckpt::SkyImageFrame::YUp) == PanoramaAxes::YUpToZUp &&
              detected_axes(ckpt::SkyImageFrame::Other) == PanoramaAxes::YUpToZUp,
          "a file's frame picks its axes");

    RenderProject p;
    p.background_image = "sky.webp";
    check(project_from_json(project_to_json(p)).background_axes == -1,
          "unset axes stay what the file names");
    for (int a = 0; a < kNumPanoramaAxes; a++) {
        p.background_axes = a;
        check(project_from_json(project_to_json(p)).background_axes == a,
              "a chosen axes survives the JSON round trip");
    }
    check(project_from_json("{\"format\":\"spirula-render\",\"version\":1,"
                            "\"background_axes\":\"sideways\"}").background_axes == -1,
          "an unknown axes name is what the file names");
}

// Where `p` lands in `c`'s picture, fractions of its width off the middle.
void picture_of(const CameraState& c, const double p[3], double out[2]) {
    double R[9], v[3], q[3];
    quat_to_matrix3(c.rot, R);
    for (int k = 0; k < 3; k++) v[k] = p[k] - c.pos[k];
    for (int k = 0; k < 3; k++) q[k] = R[k] * v[0] + R[3 + k] * v[1] + R[6 + k] * v[2];
    out[0] = c.shift[0] + c.lens.focal * q[0] / -q[2];
    out[1] = c.shift[1] - c.lens.focal * q[1] / -q[2];
}

void test_lens_views() {
    CameraState c;
    c.pos[0] = 1.0;
    const double axis[3] = {0.3, 0.9, -0.2}, zero[3] = {0, 0, 0};
    spirula::Sim3::rotation_about(axis, 0.8, zero).quat(c.rot);
    double R[9];
    quat_to_matrix3(c.rot, R);
    auto at = [&](double x, double y, double z, double out[3]) {
        for (int k = 0; k < 3; k++) out[k] = c.pos[k] + x * R[k*3] + y * R[k*3 + 1] - z * R[k*3 + 2];
    };
    DepthOfField d;
    d.fstop = 1.4;
    const double r = aperture_radius(d, c.lens), focus = 2.0;
    check(std::fabs(2.0 * r - lens_mm(c.lens) * 1e-3 / 1.4) < 1e-12, "the aperture is the focal length over the f-number");
    const std::vector<CameraState> views = lens_views(c, r, focus, 64);

    double p[3], q[2], q0[2], off_plane = 0.0;
    for (const double x : {-1.0, 0.0, 0.7})
        for (const CameraState& v : views) {
            at(x, 0.4, focus, p);
            picture_of(c, p, q0);
            picture_of(v, p, q);
            off_plane = std::max(off_plane, std::hypot(q[0] - q0[0], q[1] - q0[1]));
        }
    check(views.size() == 64 && off_plane < 1e-12, "every view agrees over the whole focus plane");

    double blur = 0.0;
    at(0.0, 0.0, 6.0, p);
    picture_of(c, p, q0);
    for (const CameraState& v : views) {
        picture_of(v, p, q);
        blur = std::max(blur, 2.0 * std::hypot(q[0] - q0[0], q[1] - q0[1]));
    }
    const double want = 2.0 * r * c.lens.focal * (1.0 / focus - 1.0 / 6.0);
    check(blur > 0.95 * want && blur < 1.001 * want, "a point behind it spreads over the lens's blur disc");
    const double edge = 1.0 / (1.0 / focus - sharp_dioptres(d, c.lens));
    check(std::fabs(2.0 * r * c.lens.focal * (1.0 / focus - 1.0 / edge) - 1.0 / 1500.0) < 1e-12,
          "and what looks sharp ends where that disc is 1/1500 of the width");

    double mean[3] = {0, 0, 0}, reach = 0.0;
    for (int i = 0; i < 8; i++)
        for (int k = 0; k < 3; k++) mean[k] += (views[(size_t)i].pos[k] - c.pos[k]) / 8.0;
    for (int i = 0; i < 8; i++) reach = std::max(reach, dist3(views[(size_t)i].pos, c.pos));
    check(dist3(mean, zero) < 0.25 * r && reach > 0.7 * r, "the first few views already cover the aperture");

    c.lens.projection = Projection::Fisheye;
    at(0.0, 0.0, focus, p);
    double turned = 0.0;
    for (const CameraState& v : lens_views(c, r, focus, 16)) {
        picture_of(v, p, q);
        turned = std::max(turned, std::hypot(q[0], q[1]));
    }
    check(turned < 1e-12, "a fisheye turns to keep the focus point in the middle");
    c.lens.projection = Projection::Orthographic;
    check(lens_views(c, r, focus, 16).empty(), "an orthographic lens has no aperture");
}

void test_autofocus() {
    // Three metres off for ten seconds, then one: `depth_of` is the scene.
    RenderProject p;
    p.keys = {key(0, 0, 0, 0), key(20, 20, 0, 0)};
    p.motion.ease = false;
    p.dof.on = true;
    auto depth_of = [](const FocusRay& r) { return r.pos[0] < 10.0 ? 3.0 : 1.0; };
    FocusTrack track;
    const std::vector<int> rt = {0};
    auto measure = [&](auto&& depth) {
        FocusRay r;
        int n = 0;
        for (; track.next(r); n++) track.answer(depth(r));
        return n;
    };
    track.plan(p, Trajectory(p), rt);
    FocusRay first, second;
    track.next(first);
    track.answer(0.0);
    track.next(second);
    check(second.pos[0] - first.pos[0] > 2.0 && track.at(5.0, 1.0) == 0.0,
          "the move is measured coarse to fine, and unknown until something is hit");
    track.reset();
    track.plan(p, Trajectory(p), rt);
    check(measure(depth_of) == 201 && track.done(), "ten moments a second");
    check(std::fabs(track.at(5.0, 1.0) - 3.0) < 1e-9 && std::fabs(track.at(15.0, 1.0) - 1.0) < 1e-9,
          "the focus is what the camera points at");
    double most = 0.0;
    for (double t = 8.0; t < 12.0; t += 0.05)
        most = std::max(most, std::fabs(1.0 / track.at(t + 0.05, 1.0) - 1.0 / track.at(t, 1.0)));
    check(most < 0.05 && track.at(9.5, 1.0) < 3.0 && track.at(10.5, 1.0) > 1.0,
          "a jump is eased over the smoothing time, before and after it");

    track.reset();
    track.plan(p, Trajectory(p), rt);
    measure([](const FocusRay& r) { return r.pos[0] > 4.95 && r.pos[0] < 5.25 ? 0.2 : r.pos[0] > 15.0 ? 0.0 : 3.0; });
    check(std::fabs(track.at(5.1, 1.0) - 3.0) < 1e-9 && track.at(5.1, 0.0) < 0.21,
          "something crossing the view for a moment does not pull the focus");
    check(std::fabs(track.at(18.0, 1.0) - 3.0) < 1e-9, "with nothing ahead the last distance holds");

    p.keys.push_back(key(25, 20, 5, 0));
    p.motion.curve = Curve::Linear;
    track.plan(p, Trajectory(p), rt);
    const bool kept = std::fabs(track.at(5.0, 1.0) - 3.0) < 1e-9;
    check(kept && !track.done(), "an edited move keeps its old focus while it is measured again");
    p.shots = {Shot{}, Shot{}};
    p.shots[0].source = 0;
    p.shots[1].source = 1;
    p.shots[1].start = 12.5;
    measure(depth_of);
    track.plan(p, Trajectory(p), {0, -1});
    const int again = measure(depth_of);
    check(again == 126, "and only the moments that look at something else are");
    track.remeasure();
    track.next(first);
    track.remeasure();
    track.answer(9.0);
    check(!track.done() && std::fabs(track.at(5.0, 1.0) - 3.0) < 1e-9,
          "a model that changed is measured again, its old focus standing until then");
    check(measure(depth_of) == 251 && track.done(), "all along the move");
}

void test_surface_depth() {
    auto picture = [](std::vector<std::pair<int, float>> parts) {
        std::vector<float> d;
        for (const auto& [n, z] : parts) d.insert(d.end(), (size_t)n, z);
        d.resize(1024, 0.0f);
        return d;
    };
    check(surface_depth(picture({{600, 4.0f}, {300, 2.0f}}), false) == 4.0, "a surface is what most of the picture shows");
    check(surface_depth(picture({{100, 2.0f}}), false) == 0.0, "and nothing is there with too little of one");
    check(surface_depth(picture({{700, 4.0f}, {200, 2.0f}}), true) == 2.0,
          "a cloud's near side counts, though more of its far side shows");
    check(surface_depth(picture({{50, 0.5f}, {700, 4.0f}, {200, 2.0f}}), true) == 2.0, "a stray point before it does not");
    check(surface_depth(picture({{50, 3.0f}}), true) == 3.0, "a point on its own is found");
    check(surface_depth({}, true) == 0.0 && surface_depth({}, false) == 0.0, "no picture is no distance");
}

void test_depth_of_field_json() {
    RenderProject p = square();
    p.dof.on = true;
    p.dof.fstop = 1.8;
    p.dof.samples = 48;
    p.dof.mode = FocusMode::Point;
    p.dof.point[1] = 0.25;
    p.dof.point[2] = -3.0;
    p.dof.smooth = 2.5;
    check(project_from_json(project_to_json(p)).dof == p.dof, "the depth of field survives the JSON");
    check(!project_from_json("{\"format\":\"spirula-render\",\"version\":1}").dof.on,
          "an older project has none");
    const double axis[3] = {0, 1, 0}, c[3] = {0, 0, 0};
    spirula::Sim3 move = spirula::Sim3::rotation_about(axis, 0.5, c);
    move.s = 2.0;
    const double before = focus_distance(Trajectory(p).at(1.0), p.dof.point);
    transform_project(p, move);
    check(std::fabs(focus_distance(Trajectory(p).at(1.0), p.dof.point) - 2.0 * before) < 1e-9,
          "and its point moves with the model");
}

int main() {
    test_panorama_axes();
    test_lens_views();
    test_autofocus();
    test_surface_depth();
    test_depth_of_field_json();
    test_keys_are_hit();
    test_constant_speed();
    test_aim_and_lens();
    test_orthographic_lens();
    test_json_and_moves();
    test_dataset_lenses();
    test_spline_is_c2();
    test_closed_loop();
    test_roll_turns_the_short_way();
    test_lens_kept_on_sort();
    test_lens_glides();
    test_key_clipboard();
    test_key_times();
    test_looks();
    test_refit_after_delete();
    test_transitions();
    test_shot_mix();
    test_auto_primitive();
    test_flight();
    test_gif();
    if (g_failures) {
        std::printf("%d FAILED\n", g_failures);
        return 1;
    }
    std::printf("PASS\n");
    return 0;
}
