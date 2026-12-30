// ffmpeg_probe_test -- an ffmpeg that is missing, cannot start (built for
// another processor, a library gone) or cannot read the file is reported as
// that, not as a video with no tracks.

#include "app/FfmpegVideo.h"
#include "app/gui/Subprocess.h"
#include "i18n/Message.h"

#include <atomic>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

namespace fs = std::filesystem;

namespace {

int g_failed = 0;

void check(bool ok, const std::string& what) {
    std::printf("%-4s %s\n", ok ? "ok" : "FAIL", what.c_str());
    if (!ok) g_failed++;
}

}  // namespace

int main() {
    static const std::atomic<bool> never{false};
    app::VideoFacts facts;

    const bool missing =
        app::ffmpeg_probe_video("/nonexistent/dir/ffmpeg", "/dev/null", facts, never);
    check(!missing && facts.tracks.empty(), "a missing ffmpeg probes nothing");
    check(facts.error.empty(), "...and is not an ffmpeg that failed to start");

#ifndef _WIN32
    const fs::path dir = fs::temp_directory_path() / "ss_ffmpeg_probe_test";
    fs::create_directories(dir);
    const fs::path fake = dir / "ffmpeg";
    {
        std::ofstream f(fake);
        f << "#!/nonexistent/interpreter\n";
    }
    fs::permissions(fake, fs::perms::owner_all);
    check(gui::command_exists(fake.string()), "the fake ffmpeg passes command_exists");

    const bool ran = app::ffmpeg_probe_video(fake.string(), "/dev/null", facts, never);
    check(!ran && facts.tracks.empty(), "an ffmpeg that cannot start probes nothing");
    std::printf("      error: <%s>\n", facts.error.c_str());
    check(facts.error.rfind("cannot run ", 0) == 0 &&
              facts.error.find(fake.string()) != std::string::npos,
          "...and says so, naming the executable");

    using app::FfmpegPathAt;
    auto has = [](const std::string& text, const std::string& part) {
        return text.find(part) != std::string::npos;
    };
    std::string text = app::ffmpeg_missing_text("no-such", FfmpegPathAt::Settings, "no queue");
    check(has(text, "'no-such'") && has(text, "Tool locations") && has(text, "no queue") &&
              !has(text, "--ffmpeg"),
          "a missing ffmpeg sends the GUI's user to Tool locations");
    text = app::ffmpeg_missing_text("no-such", FfmpegPathAt::Flag);
    check(has(text, "--ffmpeg") && !has(text, "Tool locations") && !has(text, "Details"),
          "...and the command line's to the flag");

    namespace i18n = spirula::i18n;
    for (unsigned l = 0; l < i18n::kLangCount; l++) {
        i18n::set_current(i18n::Lang(l));
        text = app::ffmpeg_missing_text("/opt/my tools/ffmpeg", FfmpegPathAt::Settings, "why");
        i18n::set_current(i18n::Lang::en);
        check(app::is_ffmpeg_missing_text(text), "the missing message is known in language " +
                                                     std::to_string(l));
    }

    auto script = [&](const std::string& body) {
        std::ofstream(fake) << "#!/bin/sh\n" << body;
        fs::permissions(fake, fs::perms::owner_all);
    };
    auto failure = [&](const std::string& said) {
        return app::ffmpeg_failure_text(fake.string(), said, FfmpegPathAt::Settings, never);
    };
    script("echo 'dyld[1]: Library not loaded: libx265.215.dylib' >&2\nkill -ABRT $$\n");
    text = failure("");
    check(has(text, "does not start (dyld[1]: Library not loaded: libx265.215.dylib)"),
          "an ffmpeg missing a library says which: " + text);
    check(!app::is_ffmpeg_missing_text(text) && !app::is_ffmpeg_missing_text(""),
          "...and is not taken for a missing one");
    script("kill -KILL $$\n");
    text = failure("");
    check(has(text, "does not start (" + fake.string() + ")"), "one killed at once is named");

    script("[ \"$1\" = -version ] && echo 'ffmpeg version 9.1' && exit 0\n"
           "echo '[mov,mp4 @ 0x5581] [x @ 0x1] moov atom not found' >&2\nexit 1\n");
    check(!app::ffmpeg_probe_video(fake.string(), "clip.mp4", facts, never) &&
              facts.error == "moov atom not found",
          "a working one's own complaint is kept: " + facts.error);
    check(failure(facts.error) == "FFmpeg could not read this video: moov atom not found",
          "...and is what the message says");
    check(failure("").empty(), "one that said nothing leaves the words to the caller");
    fs::remove_all(dir);
#endif

    std::printf("%s\n", g_failed ? "FAILED" : "all passed");
    return g_failed ? 1 : 0;
}
