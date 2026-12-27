#include "app/gui/Subprocess.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace {

void set_env(const char* key, const std::string& value) {
#ifdef _WIN32
    const int rc = _putenv_s(key, value.c_str());
#else
    const int rc = setenv(key, value.c_str(), 1);
#endif
    if (rc) throw std::runtime_error(key);
}

void write(const fs::path& path, std::string_view bytes) {
    fs::create_directories(path.parent_path());
    std::ofstream f(path, std::ios::binary);
    f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    f.close();
    if (!f) throw std::runtime_error(path.string());
}

bool has_bytes(const fs::path& path, std::string_view expected) {
    std::ifstream f(path, std::ios::binary);
    return f && std::string(std::istreambuf_iterator<char>(f), {}) == expected;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 2) return 1;
    const auto nonce = std::chrono::steady_clock::now().time_since_epoch().count();
    const fs::path root = fs::temp_directory_path() / ("spirula-feature-files-" + std::to_string(nonce));
    if (!fs::create_directory(root)) return 1;
    struct Cleanup {
        const fs::path& root;
        ~Cleanup() { std::error_code ec; fs::remove_all(root, ec); }
    } cleanup{root};

    for (const char* key : {"APPDATA", "LOCALAPPDATA", "XDG_CONFIG_HOME", "XDG_CACHE_HOME"})
        set_env(key, (root / "config").string());
    for (const char* key : {"VK_DRIVER_FILES", "VK_ICD_FILENAMES", "VK_ADD_DRIVER_FILES"})
        set_env(key, (root / "missing-vulkan-driver.json").string());

    const std::string exe = fs::absolute(argv[1]).string();
    const std::string image = "P6\n16 16\n255\n" + std::string(16 * 16 * 3, 'a');
    const std::string foreign = "saved by another app\n";
    const std::string magic = "VKFT";
    const std::string contains_images = "contains your images. Choose another folder.";
    const std::string collision = "is not a feature file, so it was not replaced.";
    std::string log;
    int rc = 0, failures = 0;
    const auto run = [&](const char* command, const fs::path& input,
                         std::vector<std::string> options) {
        log.clear();
        std::vector<std::string> args{exe, "--lang", "en", "sfm", command, input.string()};
        args.insert(args.end(), options.begin(), options.end());
        rc = gui::run_process(args, root.string(), [&](const std::string& line) {
            log += line + '\n';
        }, false);
    };
    const auto check = [&](bool ok, const char* label) {
        std::printf("%s %s (child exit %d)\n", ok ? "PASS" : "FAIL", label, rc);
        if (!ok) {
            std::fputs(log.c_str(), stdout);
            ++failures;
        }
    };

    const fs::path capture = root / "capture", images = capture / "images";
    const fs::path shot = images / "shot.ppm";
    const fs::path output = root / "output";
    write(shot, image);
    write(output / "photo.dng", foreign);
    write(output / "notes.txt", foreign);
    write(output / "foreign.bin", foreign);
    write(output / "nested" / "old.bin", magic);
    run("extract", images, {"-o", output.string()});
    check(rc == 1 && log.find("VK_ERROR_INCOMPATIBLE_DRIVER") != std::string::npos &&
          has_bytes(output / "photo.dng", foreign) && has_bytes(output / "notes.txt", foreign) &&
          has_bytes(output / "foreign.bin", foreign) && !fs::exists(output / "nested" / "old.bin"),
          "directory extract keeps unrelated files and removes stale features");

    const fs::path empty_output = root / "empty-output";
    write(empty_output / "old.bin", magic);
    run("extract", images, {"-o", (empty_output / ".").string()});
    check(rc == 1 && log.find("VK_ERROR_INCOMPATIBLE_DRIVER") != std::string::npos &&
          fs::is_directory(empty_output) && !fs::exists(empty_output / "old.bin"),
          "extract accepts an output ending in dot after removing its stale features");

    for (const auto& target : {images / ".." / "images" / ".", capture}) {
        write(shot, image);
        write(images / "existing.bin", magic);
        run("extract", images, {"-o", target.string()});
        check(rc == 1 && log.find(contains_images) != std::string::npos &&
              has_bytes(shot, image) && has_bytes(images / "existing.bin", magic),
              target == capture ? "extract refuses the parent of the image folder"
                                : "extract refuses a canonical alias of the image folder");
    }

    const fs::path blocked = output / "shot.bin";
    write(shot, image);
    write(output / "stale.bin", magic);
    write(blocked, foreign);
    run("extract", images, {"-o", output.string()});
    check(rc == 1 && log.find(collision) != std::string::npos && has_bytes(blocked, foreign) &&
          has_bytes(output / "stale.bin", magic), "directory extract refuses before cleanup");
    run("extract", shot, {"-o", blocked.string()});
    check(rc == 1 && log.find(collision) != std::string::npos && has_bytes(blocked, foreign),
          "single-image extract refuses to replace a foreign file");

    const fs::path workspace = root / "workspace", features = workspace / "features";
    const fs::path pairs = workspace / ".resume" / "pairs.bin", matches = workspace / "matches.bin";
    write(features / "foreign.bin", foreign);
    write(features / "old.bin", magic);
    run("auto", images, {"-o", workspace.string()});
    check(rc == 1 && log.find("VK_ERROR_INCOMPATIBLE_DRIVER") != std::string::npos &&
          has_bytes(features / "foreign.bin", foreign) && !fs::exists(features / "old.bin"),
          "auto resets only owned features");

    const fs::path extract_sig = workspace / ".resume" / "extract.sig";
    for (bool overlap : {false, true}) {
        write(matches, "previous matches");
        write(pairs, "previous pairs");
        write(extract_sig, "previous extraction settings");
        write(features / "old.bin", magic);
        write(features / "shot.bin", foreign);
        write(features / "shot.ppm", image);
        run("auto", overlap ? features : images, {"-o", workspace.string(), "--reuse-features", "redo"});
        check(rc == 1 && log.find(overlap ? contains_images : collision) != std::string::npos &&
              has_bytes(matches, "previous matches") && has_bytes(pairs, "previous pairs") &&
              has_bytes(extract_sig, "previous extraction settings") &&
              has_bytes(features / "old.bin", magic) && has_bytes(features / "shot.bin", foreign) &&
              has_bytes(features / "shot.ppm", image),
              overlap ? "auto rejects an overlapping image folder before resetting caches"
                      : "auto rejects a foreign output file before resetting caches");
    }

    const fs::path prior = features / "shot.bin";
    fs::remove(features / "shot.ppm");
    write(prior, magic);
    run("auto", images, {"-o", workspace.string(), "--reuse-features", "redo"});
    check(rc == 1 && log.find("VK_ERROR_INCOMPATIBLE_DRIVER") != std::string::npos &&
          !fs::exists(prior) && !fs::exists(pairs) && !fs::exists(matches) &&
          !has_bytes(extract_sig, "previous extraction settings"),
          "forced regeneration discards the old mapped feature only after validation");

    const fs::path linked_workspace = root / "linked-workspace";
    const fs::path linked = linked_workspace / "features", linked_store = root / "linked-store";
    fs::create_directory(linked_workspace);
    write(linked_store / "nested" / "old.bin", magic);
    write(linked_store / "notes.txt", foreign);
    std::error_code link_ec;
    fs::create_directory_symlink(linked_store, linked, link_ec);
#ifdef _WIN32
    if (link_ec && gui::run_process({"cmd.exe", "/d", "/c", "mklink", "/J",
                                    linked.string(), linked_store.string()},
                                   root.string(), [](const std::string&) {}, false) == 0)
        link_ec.clear();
#endif
    if (!link_ec) {
        run("extract", images, {"-o", linked.string()});
        check(rc == 1 && log.find("VK_ERROR_INCOMPATIBLE_DRIVER") != std::string::npos &&
              has_bytes(linked_store / "notes.txt", foreign) &&
              !fs::exists(linked_store / "nested" / "old.bin"),
              "extract sweeps stale features through a linked output directory");
        fs::remove_all(linked_store / "nested");
        fs::remove(linked_store / "notes.txt");
        run("extract", images, {"-o", linked.string()});
        check(rc == 1 && fs::equivalent(linked, linked_store, link_ec),
              "an emptied linked output stays linked to its original directory");

        write(linked_store / "old.bin", magic);
        run("auto", images, {"-o", linked_workspace.string(), "--reuse-features", "redo"});
        check(rc == 1 && log.find("VK_ERROR_INCOMPATIBLE_DRIVER") != std::string::npos &&
              has_bytes(linked_store / "old.bin", magic) && fs::is_directory(linked) &&
              !fs::equivalent(linked, linked_store, link_ec),
              "forced regeneration replaces a workspace link without clearing its target");
    } else {
        std::printf("SKIP linked output: %s\n", link_ec.message().c_str());
    }

    const fs::path locked = features / "locked.bin";
    write(locked, magic);
    write(matches, "previous matches");
    write(pairs, "previous pairs");
    write(extract_sig, "previous extraction settings");
#ifdef _WIN32
    const HANDLE handle = CreateFileW(locked.c_str(), GENERIC_READ, FILE_SHARE_READ,
                                      nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) throw std::runtime_error("Cannot lock stale test feature");
    const bool deny_removal = true;
#else
    const bool deny_removal = geteuid() != 0;
    if (deny_removal)
        fs::permissions(features, fs::perms::owner_read | fs::perms::owner_exec);
#endif
    if (deny_removal) {
        run("auto", images, {"-o", workspace.string(), "--reuse-features", "redo"});
        check(rc == 1 && log.find("locked.bin failed:") != std::string::npos &&
              log.find("VK_ERROR_INCOMPATIBLE_DRIVER") == std::string::npos &&
              has_bytes(locked, magic) && has_bytes(matches, "previous matches") &&
              has_bytes(pairs, "previous pairs") &&
              has_bytes(extract_sig, "previous extraction settings"),
              "auto reports failed stale removal without changing resume state");
    } else {
        std::puts("SKIP failed removal: filesystem permissions do not restrict root");
    }
#ifdef _WIN32
    CloseHandle(handle);
#else
    if (deny_removal) fs::permissions(features, fs::perms::owner_all);
#endif

    const fs::path load = root / "load";
    const std::string feature = magic +
        std::string("\x01\0\0\0\x10\0\0\0\x10\0\0\0\x01\0\0\0\x80\0\0\0\0\0\0\0", 24) +
        std::string(16 + 128, '\0');
    write(load / "first.bin", feature);
    write(load / "second.bin", feature);
    write(load / "foreign.bin", foreign);
    run("match", load, {"--pairs", "exhaustive", "-o", (root / "matched.bin").string()});
    check(log.find("Images: 2   Pairs: 1") != std::string::npos &&
          has_bytes(load / "foreign.bin", foreign), "matching loads both features and skips foreign BIN");
    return failures != 0;
}
