#pragma once
// Which files mark a VideoIMUCapture or AI Capture recording: both keep a
// session folder of their own, which stands for its video wherever a capture
// is picked. Header-only, so the GUI asks without the SfM module linked; the
// reader (AndroidCapture.cpp) goes by the same names.

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <string>
#include <vector>

namespace sfm::android_session {

inline bool is_file(const std::filesystem::path& p) {
    std::error_code ec;
    return std::filesystem::is_regular_file(p, ec);
}

// <stem>_frames.csv beside <stem>.mp4, with the session's sensor or GPS log.
inline bool ai_capture(const std::filesystem::path& video) {
    const std::filesystem::path dir = video.parent_path();
    return is_file(dir / (video.stem().string() + "_frames.csv")) &&
           (is_file(dir / "sensors.csv") || is_file(dir / "location.csv") || is_file(dir / "capture_info.json"));
}

// video_meta.pb3 beside video_recording.mp4.
inline bool videoimucapture(const std::filesystem::path& video) {
    std::string name = video.filename().string();
    for (char& c : name) c = (char)std::tolower((unsigned char)c);
    return name == "video_recording.mp4" && is_file(video.parent_path() / "video_meta.pb3");
}

// The session's videos, sorted; none for any other folder, which costs a few
// stat calls and no listing.
inline std::vector<std::string> videos(const std::string& dir) {
    const std::filesystem::path d(dir);
    std::vector<std::string> out;
    if (!is_file(d / "video_meta.pb3") && !is_file(d / "sensors.csv") && !is_file(d / "location.csv") &&
        !is_file(d / "capture_info.json"))
        return out;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(d, ec), end; !ec && it != end; it.increment(ec)) {
        std::string ext = it->path().extension().string();
        for (char& c : ext) c = (char)std::tolower((unsigned char)c);
        if (ext != ".mp4" || !it->is_regular_file(ec)) continue;
        if (ai_capture(it->path()) || videoimucapture(it->path())) out.push_back(it->path().string());
    }
    std::sort(out.begin(), out.end());
    return out;
}

}  // namespace sfm::android_session
