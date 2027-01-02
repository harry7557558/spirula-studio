#include "app/gui/Subprocess.h"
#include <vulkan/vulkan.h>

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <thread>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

namespace fs = std::filesystem;

static int ffmpeg(const std::string& last) {
    const bool pano = fs::exists("panorama");
    const int width = pano ? 144 : 64;
    if (last != "-") {
        std::fprintf(stderr, "Input #0, mov, from '%s':\n  Duration: 00:00:01.00\n", last.c_str());
        for (int i = 0; i < (pano ? 2 : 1); ++i)
            std::fprintf(stderr, "  Stream #0:%d: Video: rawvideo, rgb24, %dx48, 3 fps\n", i, width);
        return 1;
    }
#ifdef _WIN32
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    std::ofstream("decoded").put('1');
    std::string target;
    if (std::getline(std::ifstream("retouch"), target)) {
        std::ofstream(target, std::ios::binary) << "edited";
        fs::remove("retouch");
    }
    std::string pixels(width * 48 * 3, 'x');
    for (int y = 0; y < 48; ++y) pixels.replace(y * width * 3, width, width, 'z');
    for (int i = 0; i < 3; ++i) {
        std::printf("P6\n%d 48\n255\n", width);
        if (i == 1 && fs::exists("fail-decode")) return 1;
        std::fwrite(pixels.data(), 1, pixels.size(), stdout);
    }
    std::fflush(stdout);
    if (fs::exists("stall")) std::this_thread::sleep_for(std::chrono::seconds(30));
    return 0;
}

static std::string bytes(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), {}};
}

int main(int argc, char** argv) {
    if (argc > 2 && std::string(argv[argc - 2]) == "gray") return 0;  // 360 layout probe
    if (argc != 2) return ffmpeg(argv[argc - 1]);
    VkInstanceCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    VkInstance instance;
    if (vkCreateInstance(&info, nullptr, &instance) != VK_SUCCESS) return 77;
    uint32_t count = 0;
    const auto result = vkEnumeratePhysicalDevices(instance, &count, nullptr);
    vkDestroyInstance(instance, nullptr);
    if (result != VK_SUCCESS || !count) return 77;

    struct Scratch {
        fs::path root;
        ~Scratch() { std::error_code ec; fs::remove_all(root, ec); }
    };
    const auto root = fs::temp_directory_path() / ("sam-extract-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    if (!fs::create_directory(root)) return 1;
    Scratch scratch{root};
    for (auto name : {"a.mp4", "b.mp4"}) std::ofstream(root / name).put('x');
    std::string log;
    auto run = [&](bool multi, std::vector<std::string> flags = {}, bool kill = false) {
        std::vector<std::string> args{argv[1], "sam", "extract", "a.mp4"};
        if (multi) args.push_back("b.mp4");
        args.insert(args.end(), {"-o", "out", "--decoder", "ffmpeg", "--ffmpeg",
                                 fs::absolute(argv[0]).string(), "--360", "off", "--threads", "1"});
        args.insert(args.end(), flags.begin(), flags.end());
        fs::remove(root / "decoded");
        log.clear();
        std::atomic<bool> stop{false};
        return gui::run_process(args, root.string(), [&](const std::string& s) { log += s + "\n"; },
                                stop, [&] { if (kill && fs::exists(root / "out/00000.jpg")) stop = true; });
    };
    auto refused = [&](bool multi, const fs::path& path, std::vector<std::string> flags = {}) {
        fs::create_directories(path.parent_path());
        std::ofstream(path, std::ios::binary) << "original";
        const bool ok = run(multi, flags) == 1 && bytes(path) == "original" &&
                        log.find(path.filename().string()) != std::string::npos && !fs::exists(root / "decoded");
        if (!ok) std::fprintf(stderr, "Expected refusal: %s\n%s", path.string().c_str(), log.c_str());
        fs::remove(path);
        return ok;
    };
    const auto out = root / "out";
    for (bool multi : {false, true})
        for (auto name : {"00000.jpg", "99999.jpg"})
            if (!refused(multi, (multi ? out / "b" : out) / name)) return 1;
    if (!refused(false, root / "skipped/00001.jpg", {"--similar", "1", "--skipped-dir", "skipped"})) return 1;
    if (!refused(false, out / "00000.JPG")) return 1;
    if (run(false, {"--model", "m", "-q", "-1", "--mask-out", "out"}) != 1 ||
        log.find("cannot safely replace") == std::string::npos || fs::exists(root / "decoded"))
        return std::fprintf(stderr, "Expected PNG conflict: %s", log.c_str()), 1;
    std::ofstream(root / "stall").put('1');
    if (run(false, {}, true) != gui::kCancelled) return std::fprintf(stderr, "Kill failed: %s", log.c_str()), 1;
    fs::remove(root / "stall");
    const auto leftover = bytes(out / "00000.jpg");
    if (leftover.empty() || run(false) != 1 || bytes(out / "00000.jpg") != leftover ||
        log.find(".jpg") == std::string::npos || fs::exists(root / "decoded")) {
        std::fprintf(stderr, "Expected refusal after interruption: %s", log.c_str());
        return 1;
    }
    fs::remove_all(out);
    const std::vector<std::string> skip{"--similar", "1", "--skipped-dir", "skipped"};
    if (run(false, skip) || bytes(root / "skipped/00002.jpg").empty() || run(false, skip))
        return std::fprintf(stderr, "Skipped rerun: %s", log.c_str()), 1;
    fs::remove_all(out);
    auto alias = skip;
    alias.back() = out.string();
    if (run(false, alias) || bytes(out / "00002.jpg").empty() || run(false, alias))
        return std::fprintf(stderr, "Shared skipped folder: %s", log.c_str()), 1;
    fs::remove_all(out);
    std::ofstream(root / "retouch") << "out/99999.jpg";
    if (run(false) != 1 || bytes(out / "99999.jpg") != "edited" ||
        bytes(out / ".spirula-extracted").find("99999.jpg") != std::string::npos)
        return std::fprintf(stderr, "Late original: %s", log.c_str()), 1;
    fs::remove(out / "99999.jpg");
    if (run(false) || run(false, {"-n", "1"}) || bytes(out / "00002.jpg").empty() || run(false))
        return std::fprintf(stderr, "%s", log.c_str()), 1;
    auto retouched = [&](const std::vector<std::string>& flags, const std::string& path) {
        if (run(true, flags) || bytes(root / path).empty()) return false;
        std::ofstream(root / "retouch") << path;
        return run(true, flags) == 1 && bytes(root / path) == "edited" &&
               log.find(fs::path(path).filename().string()) != std::string::npos;
    };
    if (!retouched(skip, "skipped/b/00001.jpg"))
        return std::fprintf(stderr, "Late skipped edit: %s", log.c_str()), 1;
    std::ofstream(root / "panorama").put('1');
    std::ofstream(out / "cam1") << "not a directory";
    if (run(false) != 1 || bytes(out / "cam0/00002.jpg").empty())
        return std::fprintf(stderr, "Expected second camera error: %s", log.c_str()), 1;
    fs::remove(out / "cam1");
    if (run(false) || bytes(out / "cam1/00002.jpg").empty() || run(false) ||
        !refused(false, out / "cam1/12345.jpg")) return std::fprintf(stderr, "%s", log.c_str()), 1;
    const std::vector<std::string> lens{"--360", "equirect", "--360-lenses", "front", "--360-size", "96"};
    if (!retouched(lens, "masks/b/00001.png"))
        return std::fprintf(stderr, "Late mask edit: %s", log.c_str()), 1;
    if (!refused(false, root / "masks/00000.png", lens)) return 1;
    fs::copy_file(out / "00000.jpg", out / "portrait.jpg");
    std::ofstream(root / "masks/portrait.png") << "original";
    if (run(false, lens) || run(false, lens) || bytes(root / "masks/00002.png").empty() ||
        bytes(root / "masks/portrait.png") != "original") return std::fprintf(stderr, "%s", log.c_str()), 1;
    for (bool fail : {true, false}) {
        std::ofstream(root / "retouch") << "masks/00000.png";
        if (fail) std::ofstream(root / "fail-decode").put('1');
        if (run(false, lens) != 1) return std::fprintf(stderr, "Expected mask conflict or decode error: %s", log.c_str()), 1;
        fs::remove(root / "fail-decode");
        if (run(false, lens) != 1 || fs::exists(root / "decoded") || bytes(root / "masks/00000.png") != "edited")
            return std::fprintf(stderr, "Claimed a mask edited during decoding: %s", log.c_str()), 1;
        fs::remove(root / "masks/00000.png");
        if (run(false, lens)) return std::fprintf(stderr, "%s", log.c_str()), 1;
    }
    auto shared = lens;
    shared.insert(shared.end(), {"--mask-out", "out"});
    if (run(false, shared) || run(false, shared) || bytes(out / "00002.png").empty() ||
        fs::exists(out / "portrait.png")) return std::fprintf(stderr, "%s", log.c_str()), 1;
    fs::remove(root / "panorama");
    if (!refused(false, out / "00000.jpg") || !refused(false, out / "12345.jpg")) return 1;
    fs::create_directories(out / "a");
    std::ofstream(out / "a/photo.jpg") << "portrait";
    if (run(true) || bytes(out / "a/00002.jpg").empty() || run(true, {"-n", "1"}) ||
        fs::exists(out / "a/00002.jpg") || bytes(out / "b/00000.jpg").empty() ||
        bytes(out / "a/photo.jpg") != "portrait") return std::fprintf(stderr, "%s", log.c_str()), 1;
    if (!refused(true, out / "a/00000.jpg") || !refused(true, out / "b/12345.jpg")) return 1;
    if (!refused(true, out / "a/.spirula-extracted")) return 1;
    return 0;
}
