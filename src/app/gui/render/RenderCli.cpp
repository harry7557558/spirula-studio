// `spirula render <project.json>`: a camera project, mostly one generated
// outside Spirula, rendered with no window through the same frames, renderers
// and sinks as Render mode's export (docs/notes/render-video.md).

#include "app/Tools.h"
#include "app/gui/SplatViewer.h"
#include "app/gui/Subprocess.h"
#include "app/gui/render/FrameRenderer.h"
#include "app/gui/render/HeadlessGl.h"
#include "app/gui/render/ModelSource.h"
#include "app/gui/render/RenderOutput.h"
#include "app/gui/render/RenderProject.h"
#include "app/gui/render/ShotFrames.h"
#include "app/gui/render/Trajectory.h"
#include "engine/Engine.h"
#include "i18n/catalog/Render.h"

#include <atomic>
#include <cctype>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
namespace msg = spirula::i18n::msg::render;
using spirula::i18n::format;

namespace gui::render {
namespace {

std::atomic<bool> g_stop{false};

void on_signal(int) { g_stop = true; }

double now_s() {
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}

void sleep_ms(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

int stopped() {
    std::fprintf(stderr, "%s\n", msg::render_cancelled.get());
    return 130;
}

struct Options {
    std::string project, output, model, ffmpeg = "ffmpeg";
    int kind = -1, width = 0, height = 0, codec = -1, quality = -1;
    double fps = 0.0, time = -1.0;
    bool overwrite = false;
};

// 0 parsed, 1 help shown, 2 a usage error (already printed).
int parse(int argc, char** argv, Options& o) {
    auto bad = [](const std::string& a) {
        std::fprintf(stderr, "%s\n", format(msg::cli_bad_option, {a}).c_str());
        return 2;
    };
    for (int i = 1; i < argc; i++) {
        const std::string a = argv[i];
        const char* v = i + 1 < argc ? argv[i + 1] : nullptr;
        auto take = [&]() { i++; return std::string(v); };
        if (a == "-h" || a == "--help") {
            std::printf("%s\n", format(msg::cli_usage, {app::program_name()}).c_str());
            return 1;
        } else if (a == "--overwrite") {
            o.overwrite = true;
        } else if (a == "-o" || a == "--output" || a == "--model" || a == "--kind" ||
                   a == "--size" || a == "--fps" || a == "--codec" || a == "--quality" ||
                   a == "--time" || a == "--ffmpeg") {
            if (!v) return bad(a);
            const std::string s = take();
            if (a == "-o" || a == "--output") o.output = s;
            else if (a == "--model") o.model = s;
            else if (a == "--ffmpeg") o.ffmpeg = s;
            else if (a == "--kind") {
                o.kind = s == "photo" ? (int)OutputKind::Photo : s == "video" ? (int)OutputKind::Video
                       : s == "frames" ? (int)OutputKind::Frames : -1;
                if (o.kind < 0) return bad(a + " " + s);
            } else if (a == "--size") {
                if (std::sscanf(s.c_str(), "%dx%d", &o.width, &o.height) != 2 || o.width < 16 ||
                    o.height < 16)
                    return bad(a + " " + s);
            } else if (a == "--fps") {
                o.fps = std::atof(s.c_str());
                if (o.fps <= 0.0) return bad(a + " " + s);
            } else if (a == "--codec") {
                o.codec = s == "h264" ? (int)Codec::H264 : s == "h265" ? (int)Codec::H265
                        : s == "av1" ? (int)Codec::Av1 : s == "gif" ? (int)Codec::Gif
                        : s == "av1-webm" || s == "av1_webm" ? (int)Codec::Av1Webm : -1;
                if (o.codec < 0) return bad(a + " " + s);
            } else if (a == "--quality") {
                o.quality = std::atoi(s.c_str());
                if (o.quality < 0 || o.quality > 2 || s.size() != 1) return bad(a + " " + s);
            } else {
                o.time = std::atof(s.c_str());
            }
        } else if (!a.empty() && a[0] != '-' && o.project.empty()) {
            o.project = a;
        } else {
            return bad(a);
        }
    }
    if (o.project.empty()) {
        std::fprintf(stderr, "%s\n", format(msg::cli_usage, {app::program_name()}).c_str());
        return 2;
    }
    return 0;
}

// A model named relative to the project's own folder, when not to the
// working one.
std::string resolve_model(const std::string& path, const std::string& project) {
    std::error_code ec;
    if (path.empty() || fs::exists(fs::u8path(path), ec)) return path;
    const fs::path beside = fs::u8path(project).parent_path() / fs::u8path(path);
    return fs::exists(beside, ec) ? beside.u8string() : path;
}

// What `-o`'s extension says, where no flag did: a photo or a video, the
// image format, the container. Before fit_output_path, which would rename it.
void follow_extension(Output& o, const Options& opt) {
    std::string ext = fs::u8path(opt.output).extension().string();
    for (char& c : ext) c = (char)std::tolower((unsigned char)c);
    const bool jpeg = ext == ".jpg" || ext == ".jpeg";
    const bool image = jpeg || ext == ".png";
    const bool video = ext == ".mp4" || ext == ".gif" || ext == ".webm";
    if (opt.kind < 0 && opt.codec < 0) {
        if (image && o.kind == OutputKind::Video) o.kind = OutputKind::Photo;
        else if (video && o.kind != OutputKind::Video) o.kind = OutputKind::Video;
    }
    if (image && o.kind != OutputKind::Video) {
        if (jpeg) o.format = ImageFormat::Jpeg;
        else if (o.format == ImageFormat::Jpeg) o.format = ImageFormat::Png;
    }
    if (o.kind == OutputKind::Video && opt.codec < 0) {
        if (ext == ".gif") o.codec = Codec::Gif;
        else if (ext == ".webm") o.codec = Codec::Av1Webm;
        else if (ext == ".mp4" && (o.codec == Codec::Gif || o.codec == Codec::Av1Webm))
            o.codec = Codec::H264;
    }
}

struct Models {
    std::mutex engine;
    std::vector<std::unique_ptr<SplatViewer>> viewers;
    ~Models() {
        for (auto& v : viewers) v->close();
    }
};

void remove_partial(const Output& o) {
    if (o.kind != OutputKind::Video) return;
    std::error_code ec;
    fs::remove(fs::u8path(o.path), ec);
}

enum Pass { kWritten = 0, kRenderFailed, kSinkFailed, kStopped };

// Every frame into a fresh sink; `err` says why when it did not finish.
Pass render_all(const RenderProject& p, FrameRenderer& fr, const std::vector<int>& rt,
               const Encoder& e, double photo_time, std::string& err, ModelPool* pool) {
    const Output& o = p.output;
    const bool photo = o.kind == OutputKind::Photo;
    const int frames = frame_count(p);
    int W = 0, H = 0;
    output_size(o, W, H);
    const Trajectory tr(p);
    FocusTrack track;
    if (autofocus(p)) {
        std::printf("%s\n", msg::cli_measuring_focus.get());
        track.plan(p, tr, rt);
        while (pool ? !pool->focus(p, tr, fr, rt, track, err) : !measure_focus(track, fr, 0.25)) {
            if (!err.empty()) return kRenderFailed;
            if (g_stop) return kStopped;
            if (pool && pool->waiting) sleep_ms(5);
        }
    }
    std::unique_ptr<FrameSink> sink = open_output_sink(p, e, frames);
    auto time_of = [&](int i) {
        return photo ? photo_time : p.sample_time(i);
    };
    auto give_up = [&](Pass why) {
        sink->cancel();
        remove_partial(o);
        return why;
    };
    // Each frame goes to the renderers before the one before it is read
    // back and written, so the two overlap as in the mode's export.
    if (!pool) fr.request(frame_spec(p, tr, fr, rt, track, time_of(0), W, H, photo));
    double said = now_s();
    for (int i = 0; i < frames; i++) {
        if (pool) {
            while (!pool->prepare(p, time_of(i), fr, rt, err)) {
                if (!err.empty()) return give_up(kRenderFailed);
                if (g_stop) return give_up(kStopped);
                sleep_ms(5);
            }
            fr.request(frame_spec(p, tr, fr, pool->mapping, track, time_of(i), W, H, photo));
        }
        while (!fr.poll(0.25))
            if (g_stop) return give_up(kStopped);
        err = fr.take_error();
        if (err.empty() && p.backdrop == (int)Backdrop::Sky && !p.background_image.empty())
            err = fr.image_error(p.background_image);
        if (!err.empty()) {
            err = format(msg::render_error, {err});
            return give_up(kRenderFailed);
        }
        if (!pool && i + 1 < frames)
            fr.request(frame_spec(p, tr, fr, rt, track, time_of(i + 1), W, H, photo));
        std::vector<uint8_t> px;
        fr.read(px, sink->channels() == 4);
        if (!sink->push(std::move(px))) {
            err = sink->error();
            return give_up(kSinkFailed);
        }
        if (g_stop) return give_up(kStopped);
        if (frames > 1 && (now_s() - said >= 1.0 || i + 1 == frames)) {
            said = now_s();
            std::printf("%s\n",
                        format(msg::cli_progress, {(long long)(i + 1), (long long)frames}).c_str());
        }
    }
    fr.abandon();
    if (!sink->finish()) {
        err = sink->error();
        remove_partial(o);
        return kSinkFailed;
    }
    return kWritten;
}

int run(const Options& opt) {
    RenderProject p;
    try {
        p = load_project(opt.project);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s\n",
                     format(msg::cli_project_unreadable, {opt.project, e.what()}).c_str());
        return 2;
    }
    // Laid out against a moved model; the models open unmoved, as in the mode.
    if (!p.placement.is_identity(1e-9)) {
        transform_project(p, p.placement.inverse());
        p.placement = spirula::Sim3();
    }
    Output& o = p.output;
    if (opt.kind >= 0) o.kind = (OutputKind)opt.kind;
    if (opt.codec >= 0) {
        o.codec = (Codec)opt.codec;
        if (opt.kind < 0) o.kind = OutputKind::Video;
    }
    if (opt.width > 0) { o.width = opt.width; o.height = opt.height; }
    if (opt.fps > 0.0) o.fps = opt.fps;
    if (opt.quality >= 0) o.quality = opt.quality;
    if (!opt.output.empty()) {
        o.path = opt.output;
        follow_extension(o, opt);
    }
    if (!opt.model.empty() && !p.sources.empty()) p.sources[0].path = opt.model;
    if (p.sources.empty() && !opt.model.empty()) p.sources.push_back(Source{opt.model, {}});
    for (Source& s : p.sources) s.path = resolve_model(s.path, opt.project);

    if (p.keys.empty()) {
        std::fprintf(stderr, "%s\n", msg::cli_no_keys.get());
        return 2;
    }
    const bool photo = o.kind == OutputKind::Photo;
    if (!photo && p.range_end(false) <= p.range_start(false)) {
        std::fprintf(stderr, "%s\n", msg::need_two_keys.get());
        return 2;
    }
    if (o.path.empty()) {
        std::fprintf(stderr, "%s\n", msg::cli_no_output.get());
        return 2;
    }
    fit_output_path(o);
    if (!opt.overwrite && existing_output(o) > 0) {
        std::fprintf(stderr, "%s\n", format(msg::cli_output_exists, {o.path}).c_str());
        return 2;
    }
    const auto used = p.used_sources();
    if (p.sources.empty() || (used[0] && p.sources[0].path.empty())) {
        std::fprintf(stderr, "%s\n", msg::cli_no_model.get());
        return 2;
    }
    if (const auto problem = library_error(p); !problem.empty()) {
        std::fprintf(stderr, "%s\n", format(msg::render_failed, {problem}).c_str());
        return 2;
    }
    const bool stream = p.sources.size() > 4;

    // Asked while the models load; a photo or frames need no encoder.
    std::vector<std::string> ff_encoders;
    int gpu_codecs = 0, gpu_max[3][2] = {};
    std::thread probe;
    const bool mp4 = output_is_mp4(o);
    if (mp4)
        probe = std::thread([&] {
            ff_encoders = probe_ffmpeg_encoders(opt.ffmpeg, g_stop);
            if (!g_stop) gpu_codecs = probe_builtin_encoder(gpu_max, g_stop);
        });
    struct Joiner {
        std::thread& t;
        ~Joiner() { if (t.joinable()) t.join(); }
    } joiner{probe};

    std::string err;
    std::unique_ptr<HeadlessGl> gl = HeadlessGl::create(err);
    if (!gl) {
        std::fprintf(stderr, "%s\n", format(msg::cli_no_gl, {err}).c_str());
        return 1;
    }

    Models models;
    {
        std::lock_guard<std::mutex> lk(models.engine);
        engine_reset();
    }
    ModelPool pool;
    pool.engine = &models.engine;
    std::vector<size_t> indices;
    for (size_t i = 0; !stream && i < p.sources.size(); i++) {
        if (!used[i]) continue;
        indices.push_back(i);
        auto v = std::make_unique<SplatViewer>();
        v->open(p.sources[i].path, (int)i, &models.engine, 0);
        models.viewers.push_back(std::move(v));
    }
    for (size_t i = 0; i < models.viewers.size(); i++) {
        SplatViewer& v = *models.viewers[i];
        while (v.state() == SplatViewer::State::Loading) {
            if (g_stop) return stopped();
            sleep_ms(20);
        }
        for (const std::string& line : v.drain_log()) std::printf("%s\n", line.c_str());
        if (!v.ready()) {
            std::fprintf(stderr, "%s\n",
                         format(msg::cli_model_failed, {p.sources[indices[i]].path, v.error()}).c_str());
            return 1;
        }
    }

    Pass rc = kRenderFailed;
    {
        FrameRenderer fr;
        struct GlRelease {
            FrameRenderer& fr;
            ~GlRelease() { fr.destroy_gl(); }
        } release{fr};
        std::vector<SourceView> views;
        std::vector<int> rt(p.sources.size(), -1);
        for (auto& v : models.viewers) {
            const size_t index = indices[views.size()];
            rt[index] = (int)views.size();
            auto view = source_view_of(*v);
            view.norm_to_world = p.sources[index].placement * view.norm_to_world;
            views.push_back(std::move(view));
        }
        fr.set_sources(views);
        // Effects that rewrite splats need them read first.
        for (bool ready = false; !ready;) {
            ready = true;
            for (int i = 0; i < fr.source_count(); i++) ready = fr.effects_ready(i) && ready;
            if (g_stop) return stopped();
            if (!ready) sleep_ms(20);
        }

        Encoder e;
        if (mp4) {
            if (probe.joinable()) probe.join();
            if (g_stop) return stopped();
            int W = 0, H = 0;
            output_size(o, W, H);
            const bool gpu = builtin_encodes(gpu_codecs, gpu_max, o.codec, W, H);
            e = pick_encoder(o, gpu, opt.ffmpeg, &ff_encoders);
            if (e.kind == Encoder::None) {
                std::fprintf(stderr, "%s\n", msg::no_encoder.get());
                return 1;
            }
        }
        const double photo_time = opt.time >= 0.0 ? opt.time : p.keys.front().time;
        rc = render_all(p, fr, rt, e, photo_time, err, stream ? &pool : nullptr);
        if (rc == kSinkFailed && e.kind == Encoder::BuiltIn && command_exists(opt.ffmpeg)) {
            // The GPU would not do it after all: ffmpeg, from the first frame.
            std::printf("%s\n", format(msg::encoder_fallback,
                                       {err.substr(0, err.find('\n'))}).c_str());
            e = pick_encoder(o, false, opt.ffmpeg, &ff_encoders);
            if (e.kind != Encoder::None) rc = render_all(p, fr, rt, e, photo_time, err, stream ? &pool : nullptr);
        }
    }
    if (rc == kStopped) return stopped();
    if (rc != kWritten) {
        std::fprintf(stderr, "%s\n", format(msg::render_failed, {err}).c_str());
        return 1;
    }
    std::printf("%s\n", format(msg::render_saved, {o.path}).c_str());
    return 0;
}

}  // namespace
}  // namespace gui::render

int spirula_render_main(int argc, char** argv) {
    app::set_program_name(argv[0], "spirula render");
    gui::render::Options o;
    const int parsed = gui::render::parse(argc, argv, o);
    if (parsed) return parsed == 1 ? 0 : 2;
    std::signal(SIGINT, gui::render::on_signal);
    std::signal(SIGTERM, gui::render::on_signal);
    return gui::render::run(o);
}
